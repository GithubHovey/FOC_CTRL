#include <QtTest>
#include <QSignalSpy>
#include <QTimer>
#include <QVector>
#include <functional>
#include <cstring>

#include "serial_transport.h"
#include "serial_communication_manager.h"
#include "foc_chart_manager.h"
#include "command_control_manager.h"
#include "motor_mode_control_manager.h"
#include "log_manager.h"

namespace {

QByteArray makeFrame(int cmd, const QByteArray &payload = QByteArray(10, '\0'))
{
    QByteArray p = payload.left(10);
    while (p.size() < 10) {
        p.append('\0');
    }
    QByteArray f;
    f.append(static_cast<char>(0xAA));
    f.append(static_cast<char>(cmd));
    f.append(p);
    quint32 sum = 0;
    for (int i = 0; i < 12; ++i) {
        sum += static_cast<quint8>(f[i]);
    }
    f.append(static_cast<char>(sum & 0xFF));
    f.append(static_cast<char>(0x55));
    return f;
}

void packFloat(QByteArray &payload, int offset, float v)
{
    quint32 bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    payload[offset + 0] = static_cast<char>(bits & 0xFF);
    payload[offset + 1] = static_cast<char>((bits >> 8) & 0xFF);
    payload[offset + 2] = static_cast<char>((bits >> 16) & 0xFF);
    payload[offset + 3] = static_cast<char>((bits >> 24) & 0xFF);
}

void packI16(QByteArray &payload, int offset, qint16 v)
{
    payload[offset + 0] = static_cast<char>(v & 0xFF);
    payload[offset + 1] = static_cast<char>((v >> 8) & 0xFF);
}

float unpackFloat(const quint8 *p)
{
    const quint32 bits = static_cast<quint32>(p[0]) |
                         (static_cast<quint32>(p[1]) << 8) |
                         (static_cast<quint32>(p[2]) << 16) |
                         (static_cast<quint32>(p[3]) << 24);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

} // namespace

// 模拟串口传输层：记录写出的帧，并把请求交给 MockMotor 生成应答
class MockTransport : public SerialTransport
{
public:
    using Handler = std::function<QByteArray(const QByteArray &)>;

    Handler handler;
    QList<QByteArray> written;
    int latencyMs = 0;

    bool open(const QString &portName, int baudRate) override
    {
        Q_UNUSED(baudRate)
        m_portName = portName;
        m_opened = true;
        return true;
    }
    void close() override { m_opened = false; }
    bool isOpen() const override { return m_opened; }
    qint64 write(const QByteArray &data) override
    {
        written.append(data);
        if (handler) {
            const QByteArray resp = handler(data);
            if (!resp.isEmpty()) {
                QTimer::singleShot(latencyMs, this, [this, resp]() {
                    emit dataReceived(resp);
                });
            }
        }
        return data.size();
    }
    bool flush() override { return true; }
    QString portName() const override { return m_portName; }
    QString errorString() const override { return QStringLiteral("mock error"); }

    void inject(const QByteArray &data) { emit dataReceived(data); }

private:
    bool m_opened = false;
    QString m_portName;
};

// 模拟下位机电机固件（协议层面）
class MockMotor
{
public:
    float busVoltage = 6.7f;
    float maxCurrent = 10.0f;
    float mechZero = 0.0f;
    float mechAngle = 123.4f;
    float elecAngle = 456.7f;
    quint8 polePairs = 7;
    quint8 controlMode = 0;
    quint8 interfaceMode = 0;
    quint8 state = MOTOR_STATE_IDLE;
    quint8 calibrated = 1;
    quint16 hallX = 2048;
    quint16 hallY = 2001;
    quint32 canId = 1;
    float speedFloat = 42.5f;

    qint16 statusIu = 1234;
    qint16 statusIv = -234;
    qint16 statusIw = -1000;
    qint16 statusSpeed = 1500;
    qint16 statusPos = 900;

    int calPolls = 0;
    int calPollsNeeded = 2;
    QVector<quint8> commands;
    QVector<QByteArray> controlPayloads;

    QByteArray handle(const QByteArray &frame)
    {
        if (frame.size() != 14 || static_cast<quint8>(frame[0]) != 0xAA ||
            static_cast<quint8>(frame[13]) != 0x55) {
            return QByteArray();
        }
        quint32 sum = 0;
        for (int i = 0; i < 12; ++i) {
            sum += static_cast<quint8>(frame[i]);
        }
        if (static_cast<quint8>(sum & 0xFF) != static_cast<quint8>(frame[12])) {
            return QByteArray();
        }

        const quint8 cmd = static_cast<quint8>(frame[1]);
        commands.append(cmd);
        quint8 data[10];
        std::memcpy(data, frame.constData() + 2, 10);
        QByteArray payload(10, '\0');

        switch (cmd) {
        case CMD_READ_DATA: {
            const quint8 id = data[0];
            payload[0] = static_cast<char>(id);
            switch (id) {
            case DATA_ID_BUS_VOLTAGE: packFloat(payload, 1, busVoltage); break;
            case DATA_ID_MAX_CURRENT_LIMIT: packFloat(payload, 1, maxCurrent); break;
            case DATA_ID_MECHANICAL_ANGLE_CURRENT: packFloat(payload, 1, mechAngle); break;
            case DATA_ID_ELECTRICAL_ANGLE_CURRENT: packFloat(payload, 1, elecAngle); break;
            case DATA_ID_SPEED_CURRENT:
            case DATA_ID_SPEED_TARGET: packFloat(payload, 1, speedFloat); break;
            case DATA_ID_MECHANICAL_ZERO_POSITION: packFloat(payload, 1, mechZero); break;
            case DATA_ID_MOTOR_STATE:
                if (state == MOTOR_STATE_CALIBRATING) {
                    ++calPolls;
                    if (calPolls >= calPollsNeeded) {
                        state = MOTOR_STATE_IDLE;
                        calibrated = 1;
                    }
                }
                payload[1] = static_cast<char>(state);
                break;
            case DATA_ID_HALL_CALIBRATION_STATUS:
                payload[1] = static_cast<char>(calibrated);
                break;
            case DATA_ID_HALL_X_DC_OFFSET:
                payload[1] = static_cast<char>(hallX & 0xFF);
                payload[2] = static_cast<char>((hallX >> 8) & 0xFF);
                break;
            case DATA_ID_HALL_Y_DC_OFFSET:
                payload[1] = static_cast<char>(hallY & 0xFF);
                payload[2] = static_cast<char>((hallY >> 8) & 0xFF);
                break;
            case DATA_ID_CONTROL_MODE: payload[1] = static_cast<char>(controlMode); break;
            case DATA_ID_INTERFACE_MODE: payload[1] = static_cast<char>(interfaceMode); break;
            case DATA_ID_POLE_PAIRS: payload[1] = static_cast<char>(polePairs); break;
            case DATA_ID_CAN_ID:
                payload[1] = static_cast<char>(canId & 0xFF);
                payload[2] = static_cast<char>((canId >> 8) & 0xFF);
                payload[3] = static_cast<char>((canId >> 16) & 0xFF);
                payload[4] = static_cast<char>((canId >> 24) & 0xFF);
                break;
            default: break;
            }
            return makeFrame(CMD_READ_DATA, payload);
        }

        case CMD_WRITE_DATA: {
            const quint8 id = data[0];
            const float v = unpackFloat(data + 1);
            switch (id) {
            case DATA_ID_MAX_CURRENT_LIMIT: maxCurrent = v; break;
            case DATA_ID_BUS_VOLTAGE: busVoltage = v; break;
            case DATA_ID_CONTROL_MODE: controlMode = static_cast<quint8>(v); break;
            case DATA_ID_INTERFACE_MODE: interfaceMode = static_cast<quint8>(v); break;
            case DATA_ID_MECHANICAL_ZERO_POSITION: mechZero = v; break;
            case DATA_ID_POLE_PAIRS: polePairs = static_cast<quint8>(v); break;
            default: break;
            }
            payload[0] = static_cast<char>(id);
            packFloat(payload, 1, v);
            return makeFrame(CMD_WRITE_DATA, payload);
        }

        case CMD_MOTOR_START:
            state = MOTOR_STATE_WORKING;
            payload[0] = 0;
            payload[1] = static_cast<char>(state);
            return makeFrame(CMD_MOTOR_START, payload);

        case CMD_MOTOR_STOP:
            state = MOTOR_STATE_IDLE;
            payload[0] = 0;
            payload[1] = 0;
            return makeFrame(CMD_MOTOR_STOP, payload);

        case CMD_MOTOR_CALIBRATE:
            state = MOTOR_STATE_CALIBRATING;
            calPolls = 0;
            calibrated = 0;
            payload[0] = 0;
            payload[1] = static_cast<char>(state);
            return makeFrame(CMD_MOTOR_CALIBRATE, payload);

        case CMD_MODE_SET:
            controlMode = data[0];
            payload[0] = 0;
            payload[1] = static_cast<char>(controlMode);
            return makeFrame(CMD_MODE_SET, payload);

        case CMD_STATUS_REPORT:
            packI16(payload, 0, statusIu);
            packI16(payload, 2, statusIv);
            packI16(payload, 4, statusIw);
            packI16(payload, 6, statusSpeed);
            packI16(payload, 8, statusPos);
            return makeFrame(CMD_STATUS_REPORT, payload);

        case CMD_TORQUE_CONTROL:
        case CMD_SPEED_CONTROL:
        case CMD_POSITION_CONTROL:
            controlPayloads.append(QByteArray(frame.constData() + 2, 10));
            return makeFrame(cmd, payload);

        default:
            return makeFrame(cmd, payload);
        }
    }
};

class TestFocCtrl : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void testFrameBuildAndChecksum();
    void testCoalesceDuplicateReads();
    void testStickyFramesAndResync();
    void testChartDecodesProtocolTypes();
    void testTypedReadWrite();
    void testCalibrationFlow();
    void testModeControlSendsFrames();
    void testStartStopCommands();
    void testModeSetReplyParsing();
    void testLogManager();

private:
    MockTransport *m_mock = nullptr;
    MockMotor *m_motor = nullptr;
    SerialCommunicationManager *m_serial = nullptr;
    FOCChartManager *m_chart = nullptr;
    CommandControlManager *m_cmd = nullptr;
    MotorModeControlManager *m_mode = nullptr;
};

void TestFocCtrl::initTestCase()
{
    LogManager::getInstance()->installHandler();
    m_serial = SerialCommunicationManager::getInstance();
    m_chart = FOCChartManager::getInstance();
    m_cmd = CommandControlManager::getInstance();
    m_mode = MotorModeControlManager::getInstance();
}

void TestFocCtrl::init()
{
    m_motor = new MockMotor();
    m_mock = new MockTransport();
    m_mock->handler = [this](const QByteArray &frame) { return m_motor->handle(frame); };
    m_serial->setTransport(m_mock);
    QVERIFY(m_serial->connectPort(QStringLiteral("MOCK"), 115200));

    m_chart->setIsCollecting(false);
    const QStringList selected = m_chart->selectedVariables();
    for (const QString &v : selected) {
        m_chart->removeVariable(v);
    }
    if (m_mode->isEnabled()) {
        m_mode->setIsEnabled(false);
    }
    m_mode->setCurrentMode(MotorModeControlManager::TORQUE_MODE);
    m_mode->setTorqueParameter(0);
    m_mode->setSpeedParameter(0);
    m_mode->setPositionParameter(0);

    QTest::qWait(40); // 排空残留队列
    m_mock->written.clear();
    m_motor->commands.clear();
    m_motor->controlPayloads.clear();
    LogManager::getInstance()->clear();
}

void TestFocCtrl::cleanup()
{
    if (m_chart) {
        m_chart->setIsCollecting(false);
    }
    if (m_serial) {
        m_serial->disconnectPort();
        m_serial->setTransport(nullptr);
    }
    QTest::qWait(20);
    delete m_motor;
    m_motor = nullptr;
    m_mock = nullptr;
    LogManager::getInstance()->clear();
}

void TestFocCtrl::testFrameBuildAndChecksum()
{
    m_mock->handler = nullptr;
    QByteArray data(10, '\0');
    data[0] = 0x25;
    QVERIFY(m_serial->pushCmd(data, CMD_READ_DATA));
    QTRY_COMPARE_WITH_TIMEOUT(m_mock->written.size(), 1, 1000);
    QCOMPARE(m_mock->written.first(), QByteArray::fromHex("AA0225000000000000000000D155"));
    QTest::qWait(30);
    QCOMPARE(m_mock->written.size(), 1);
}

void TestFocCtrl::testCoalesceDuplicateReads()
{
    m_mock->handler = nullptr;
    QByteArray data(10, '\0');
    data[0] = 0x1D;
    for (int i = 0; i < 5; ++i) {
        QVERIFY(m_serial->pushCmd(data, CMD_READ_DATA));
    }
    QTest::qWait(90);
    QCOMPARE(m_mock->written.size(), 1);
    QCOMPARE(m_mock->written.first(), makeFrame(CMD_READ_DATA, data));
}

void TestFocCtrl::testStickyFramesAndResync()
{
    m_mock->handler = nullptr;
    QSignalSpy spy(m_serial, &SerialCommunicationManager::cmdReadDataReceived);

    QByteArray p1(10, '\0');
    p1[0] = static_cast<char>(DATA_ID_BUS_VOLTAGE);
    packFloat(p1, 1, 3.5f);
    const QByteArray f1 = makeFrame(CMD_READ_DATA, p1);

    QByteArray p2(10, '\0');
    p2[0] = static_cast<char>(DATA_ID_MOTOR_STATE);
    p2[1] = 2;
    const QByteArray f2 = makeFrame(CMD_READ_DATA, p2);

    // 前导垃圾字节 + 两帧粘在一起一次到达
    m_mock->inject(QByteArray::fromHex("00112255") + f1 + f2);
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.at(0).at(0).toUInt(), static_cast<uint>(DATA_ID_BUS_VOLTAGE));
    QCOMPARE(spy.at(0).at(1).toUInt(), static_cast<uint>(0x40600000u)); // 3.5f
    QCOMPARE(spy.at(1).at(0).toUInt(), static_cast<uint>(DATA_ID_MOTOR_STATE));
    QCOMPARE(spy.at(1).at(1).toUInt(), 2u);

    // 坏校验帧应被丢弃，后续好帧仍能解析
    spy.clear();
    QByteArray bad = f1;
    bad[12] = static_cast<char>(static_cast<quint8>(bad[12]) ^ 0xFF);
    m_mock->inject(bad + f2);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toUInt(), static_cast<uint>(DATA_ID_MOTOR_STATE));
}

void TestFocCtrl::testChartDecodesProtocolTypes()
{
    // 使用独立的图表实例，避免影响单例状态
    FOCChartManager chartLocal;
    QObject::connect(m_serial, &SerialCommunicationManager::cmdReadDataReceived,
                     &chartLocal, &FOCChartManager::onReadDataReceived);
    QObject::connect(m_serial, &SerialCommunicationManager::cmdStatusReportReceived,
                     &chartLocal, &FOCChartManager::onStatusReportReceived);

    m_motor->busVoltage = 6.7f;
    m_motor->state = MOTOR_STATE_WORKING; // 2
    m_motor->hallX = 2048;
    m_motor->statusSpeed = 1500;

    chartLocal.addVariable(QStringLiteral("母线电压"));
    chartLocal.addVariable(QStringLiteral("工作状态"));
    chartLocal.addVariable(QStringLiteral("霍尔X偏"));
    chartLocal.addVariable(QStringLiteral("转速"));
    chartLocal.setIsCollecting(true);

    QTRY_VERIFY_WITH_TIMEOUT(qAbs(chartLocal.getVariableValue(QStringLiteral("母线电压")) - 6.7) < 0.001, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(qRound(chartLocal.getVariableValue(QStringLiteral("工作状态"))), 2, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(qRound(chartLocal.getVariableValue(QStringLiteral("霍尔X偏"))), 2048, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(qRound(chartLocal.getVariableValue(QStringLiteral("转速"))), 1500, 2000);

    // 确认图表轮询没有读取有缺陷的 0x17，而是发送 0x09 状态上报
    QVERIFY(m_motor->commands.contains(CMD_STATUS_REPORT));

    // 速度不再轮询有缺陷的 0x17
    QVERIFY(!m_motor->commands.contains(0x17));
    chartLocal.setIsCollecting(false);
}

void TestFocCtrl::testTypedReadWrite()
{
    QSignalSpy readSpy(m_serial, &SerialCommunicationManager::readDataResult);
    QSignalSpy writeSpy(m_serial, &SerialCommunicationManager::writeDataResult);

    QVERIFY(m_serial->requestReadDataTyped(DATA_ID_BUS_VOLTAGE, QStringLiteral("float")));
    QTRY_COMPARE_WITH_TIMEOUT(readSpy.count(), 1, 1000);
    QCOMPARE(readSpy.at(0).at(0).toInt(), int(DATA_ID_BUS_VOLTAGE));
    QCOMPARE(readSpy.at(0).at(1).toString(), QStringLiteral("float"));
    QVERIFY(qAbs(readSpy.at(0).at(2).toDouble() - 6.7) < 0.001);
    QCOMPARE(readSpy.at(0).at(3).toString(), QStringLiteral("6.7"));

    QVERIFY(m_serial->requestWriteData(DATA_ID_MAX_CURRENT_LIMIT, 2.5));
    QTRY_COMPARE_WITH_TIMEOUT(writeSpy.count(), 1, 1000);
    QCOMPARE(writeSpy.at(0).at(0).toInt(), int(DATA_ID_MAX_CURRENT_LIMIT));
    QVERIFY(qAbs(writeSpy.at(0).at(1).toDouble() - 2.5) < 0.001);
    QCOMPARE(writeSpy.at(0).at(2).toString(), QStringLiteral("2.5"));
    QVERIFY(qAbs(m_motor->maxCurrent - 2.5f) < 0.001f);

    QByteArray wp(10, '\0');
    wp[0] = static_cast<char>(DATA_ID_MAX_CURRENT_LIMIT);
    packFloat(wp, 1, 2.5f);
    QVERIFY(m_mock->written.contains(makeFrame(CMD_WRITE_DATA, wp)));

    // 自动类型读回
    readSpy.clear();
    QVERIFY(m_serial->requestReadData(DATA_ID_MAX_CURRENT_LIMIT));
    QTRY_COMPARE_WITH_TIMEOUT(readSpy.count(), 1, 1000);
    QCOMPARE(readSpy.at(0).at(1).toString(), QStringLiteral("auto"));
    QVERIFY(qAbs(readSpy.at(0).at(2).toDouble() - 2.5) < 0.001);

    // uint8 / uint16 自动类型
    readSpy.clear();
    QVERIFY(m_serial->requestReadData(DATA_ID_HALL_X_DC_OFFSET));
    QTRY_COMPARE_WITH_TIMEOUT(readSpy.count(), 1, 1000);
    QCOMPARE(qRound(readSpy.at(0).at(2).toDouble()), 2048);

    // 串口未连接时拒绝读取
    m_serial->disconnectPort();
    QVERIFY(!m_serial->requestReadDataTyped(DATA_ID_BUS_VOLTAGE, QStringLiteral("float")));
}

void TestFocCtrl::testCalibrationFlow()
{
    QSignalSpy statusSpy(m_cmd, &CommandControlManager::calibrationStatusChanged);
    QSignalSpy doneSpy(m_cmd, &CommandControlManager::commandCompleted);

    m_motor->state = MOTOR_STATE_IDLE;
    m_motor->calibrated = 1;
    m_motor->calPolls = 0;

    QVERIFY(m_cmd->performCalibration());
    QTRY_VERIFY_WITH_TIMEOUT(m_motor->commands.contains(CMD_MOTOR_CALIBRATE), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(doneSpy.count() == 1, 8000);

    QCOMPARE(doneSpy.at(0).at(0).toString(), QStringLiteral("calibration"));
    QCOMPARE(doneSpy.at(0).at(1).toBool(), true);

    const QString finalStatus = statusSpy.last().at(0).toString();
    QVERIFY2(finalStatus.contains(QStringLiteral("成功")), qPrintable(finalStatus));
    QVERIFY2(finalStatus.contains(QStringLiteral("完成")), qPrintable(finalStatus));
    // 应答到达时不能立即提示成功
    for (int i = 0; i + 1 < statusSpy.count(); ++i) {
        QVERIFY2(!statusSpy.at(i).at(0).toString().contains(QStringLiteral("成功")),
                 qPrintable(statusSpy.at(i).at(0).toString()));
    }
    QCOMPARE(int(m_motor->state), int(MOTOR_STATE_IDLE));
    QCOMPARE(int(m_motor->calibrated), 1);

    // 不应答时的超时路径
    m_mock->handler = nullptr;
    QTest::qWait(30);
    doneSpy.clear();
    statusSpy.clear();
    QVERIFY(m_cmd->performCalibration());
    QTRY_VERIFY_WITH_TIMEOUT(doneSpy.count() == 1, 4000);
    QCOMPARE(doneSpy.at(0).at(1).toBool(), false);
    QVERIFY(statusSpy.last().at(0).toString().contains(QStringLiteral("超时")));
}

void TestFocCtrl::testModeControlSendsFrames()
{
    m_mock->written.clear();
    m_mode->setCurrentMode(MotorModeControlManager::SPEED_MODE);
    QByteArray modePayload(10, '\0');
    modePayload[0] = 1;
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_MODE_SET, modePayload)), 1000);

    // 未使能时改参数不应发控制命令
    m_mock->written.clear();
    m_mode->setSpeedParameter(1500);
    QTest::qWait(60);
    QVERIFY(m_mock->written.isEmpty());

    // 使能：先发启动，再按当前模式下发速度命令 1500 RPM
    m_mode->toggleEnable();
    QVERIFY(m_mode->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_MOTOR_START)), 1000);
    QByteArray speedPayload(10, '\0');
    packI16(speedPayload, 0, 1500);
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_SPEED_CONTROL, speedPayload)), 1000);

    // 使能状态下修改参数自动下发
    m_mock->written.clear();
    m_mode->setSpeedParameter(-100);
    QByteArray speedPayload2(10, '\0');
    packI16(speedPayload2, 0, -100);
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_SPEED_CONTROL, speedPayload2)), 1000);

    // 切换模式自动取消使能并发送停止命令
    m_mock->written.clear();
    m_mode->setCurrentMode(MotorModeControlManager::TORQUE_MODE);
    QVERIFY(!m_mode->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_MOTOR_STOP)), 1000);
    QByteArray torqueModePayload(10, '\0');
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_MODE_SET, torqueModePayload)), 1000);

    // 力矩模式：使能后发送 mA 负载
    m_mode->setTorqueParameter(750);
    QTest::qWait(40);
    m_mode->toggleEnable();
    QByteArray torquePayload(10, '\0');
    packI16(torquePayload, 0, 750);
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_TORQUE_CONTROL, torquePayload)), 1500);

    // 位置模式：度数按 0.1 度下发
    m_mode->setCurrentMode(MotorModeControlManager::POSITION_MODE);
    QTRY_VERIFY_WITH_TIMEOUT(!m_mode->isEnabled(), 500);
    m_mode->setPositionParameter(-12.5);
    QTest::qWait(40);
    m_mode->toggleEnable();
    QByteArray posPayload(10, '\0');
    packI16(posPayload, 0, -125);
    QTRY_VERIFY_WITH_TIMEOUT(m_mock->written.contains(makeFrame(CMD_POSITION_CONTROL, posPayload)), 1500);

    // 关闭使能后断开串口，此时不允许再使能
    m_mode->toggleEnable();
    QTRY_VERIFY_WITH_TIMEOUT(!m_mode->isEnabled(), 500);
    m_serial->disconnectPort();
    m_mode->toggleEnable();
    QCOMPARE(m_mode->isEnabled(), false);
}

void TestFocCtrl::testStartStopCommands()
{
    QSignalSpy doneSpy(m_cmd, &CommandControlManager::commandCompleted);
    QVERIFY(m_cmd->startMotor());
    QTRY_VERIFY_WITH_TIMEOUT(doneSpy.count() >= 1, 1000);
    QCOMPARE(doneSpy.at(0).at(0).toString(), QStringLiteral("startMotor"));
    QCOMPARE(doneSpy.at(0).at(1).toBool(), true);
    QVERIFY(m_mock->written.contains(makeFrame(CMD_MOTOR_START)));

    doneSpy.clear();
    QVERIFY(m_cmd->stopMotor());
    QTRY_VERIFY_WITH_TIMEOUT(doneSpy.count() >= 1, 1000);
    QCOMPARE(doneSpy.at(0).at(0).toString(), QStringLiteral("stopMotor"));
    QCOMPARE(doneSpy.at(0).at(1).toBool(), true);
    QVERIFY(m_mock->written.contains(makeFrame(CMD_MOTOR_STOP)));

    QVERIFY(!m_cmd->clearErrors());
    QVERIFY(!m_cmd->resetSystem());
}

void TestFocCtrl::testModeSetReplyParsing()
{
    QSignalSpy spy(m_serial, &SerialCommunicationManager::cmdModeSetReceived);
    QByteArray data(10, '\0');
    data[0] = 1;
    QVERIFY(m_serial->pushCmd(data, CMD_MODE_SET));
    QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 1000);
    QCOMPARE(spy.at(0).at(0).toUInt(), 0u); // status
    QCOMPARE(spy.at(0).at(1).toUInt(), 1u); // current mode from byte3
}

void TestFocCtrl::testLogManager()
{
    LogManager *log = LogManager::getInstance();
    const int before = log->errorCount();
    qDebug() << "unit-test-debug-message";
    qWarning() << "unit-test-warning-message";
    qCritical() << "unit-test-error-message";

    QVERIFY(log->errorCount() >= before + 1);
    const QString debugText = log->text(true, true, true, false);
    QVERIFY(debugText.contains(QStringLiteral("unit-test-debug-message")));
    QVERIFY(debugText.contains(QStringLiteral("unit-test-warning-message")));
    QVERIFY(!debugText.contains(QStringLiteral("unit-test-error-message")));

    const QString errorText = log->text(false, false, false, true);
    QVERIFY(errorText.contains(QStringLiteral("unit-test-error-message")));
    QVERIFY(!errorText.contains(QStringLiteral("unit-test-debug-message")));

    log->clear();
    QCOMPARE(log->errorCount(), 0);
    QVERIFY(log->text(true, true, true, true).isEmpty());
}

QTEST_MAIN(TestFocCtrl)
#include "tst_foc_ctrl.moc"
