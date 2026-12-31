#include <QtTest>
#include <QGuiApplication>
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickStyle>
#include <qqml.h>

#include "serial_transport.h"
#include "serial_communication_manager.h"
#include "motor_mode_control_manager.h"
#include "command_control_manager.h"
#include "foc_chart_manager.h"
#include "log_manager.h"

extern "C" {
#include "DOC/motor_protocol.h"
}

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

class CaptureTransport : public SerialTransport
{
public:
    QList<QByteArray> written;
    bool open(const QString &portName, int baudRate) override
    {
        Q_UNUSED(portName)
        Q_UNUSED(baudRate)
        m_opened = true;
        return true;
    }
    void close() override { m_opened = false; }
    bool isOpen() const override { return m_opened; }
    qint64 write(const QByteArray &data) override
    {
        written.append(data);
        return data.size();
    }
    bool flush() override { return true; }
    QString portName() const override { return QStringLiteral("MOCK"); }
    QString errorString() const override { return QString(); }

private:
    bool m_opened = false;
};

} // namespace

class TestFocQml : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();
    void testParameterSyncAndEnableButton();

private:
    SerialCommunicationManager *m_serial = nullptr;
    MotorModeControlManager *m_mode = nullptr;
    CaptureTransport *m_transport = nullptr;
};

void TestFocQml::initTestCase()
{
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    m_serial = SerialCommunicationManager::getInstance();
    m_mode = MotorModeControlManager::getInstance();

    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "SerialCommManager", m_serial);
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "CommandControlManager", CommandControlManager::getInstance());
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "FOCChartManager", FOCChartManager::getInstance());
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "MotorModeControlManager", m_mode);
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "LogManager", LogManager::getInstance());
}

void TestFocQml::init()
{
    m_transport = new CaptureTransport();
    m_serial->setTransport(m_transport);
    QVERIFY(m_serial->connectPort(QStringLiteral("MOCK"), 115200));
    if (m_mode->isEnabled()) {
        m_mode->setIsEnabled(false);
    }
    m_mode->setCurrentMode(MotorModeControlManager::TORQUE_MODE);
    m_mode->setTorqueParameter(0);
    QTest::qWait(50);
    m_transport->written.clear();
}

void TestFocQml::cleanup()
{
    if (m_serial) {
        m_serial->disconnectPort();
        m_serial->setTransport(nullptr);
    }
    m_transport = nullptr;
    QTest::qWait(20);
}

void TestFocQml::testParameterSyncAndEnableButton()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(QStringLiteral(FOC_CTRL_SRC_DIR "/qml/MotorModeControlModule.qml")));
    QVERIFY2(component.status() == QQmlComponent::Ready, qPrintable(component.errorString()));

    QScopedPointer<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));

    QObject *button = root->findChild<QObject *>(QStringLiteral("enableButton"));
    QObject *textField = root->findChild<QObject *>(QStringLiteral("parameterTextField"));
    QObject *slider = root->findChild<QObject *>(QStringLiteral("parameterSlider"));
    QObject *unitText = root->findChild<QObject *>(QStringLiteral("unitText"));
    QVERIFY(button && textField && slider && unitText);

    // 初始值同步
    QCOMPARE(textField->property("text").toString(), QStringLiteral("0"));
    QCOMPARE(slider->property("value").toDouble(), 0.0);
    QCOMPARE(unitText->property("text").toString(), QStringLiteral("mA"));

    // 模拟“输入了 1000 但没有按回车/失焦”就直接点 ▶：
    // 点击处理里必须先提交输入框文本，再切换使能并发出 0x03 + 0x0A(1000mA)
    textField->setProperty("text", QStringLiteral("1000"));
    QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();

    QCOMPARE(m_mode->isEnabled(), true);
    QTRY_VERIFY_WITH_TIMEOUT(m_transport->written.size() >= 2, 1000);
    QVERIFY(m_transport->written.contains(makeFrame(CMD_MOTOR_START)));

    QByteArray torquePayload(10, '\0');
    torquePayload[0] = static_cast<char>(1000 & 0xFF);
    torquePayload[1] = static_cast<char>((1000 >> 8) & 0xFF);
    QVERIFY(m_transport->written.contains(makeFrame(CMD_TORQUE_CONTROL, torquePayload)));

    // 输入框与滑块同步到 1000
    QTRY_COMPARE_WITH_TIMEOUT(slider->property("value").toDouble(), 1000.0, 1000);
    QCOMPARE(textField->property("text").toString(), QStringLiteral("1000"));

    // 再模拟用户输入 500（textEdited 信号由输入法/键盘触发），后端和滑块都应同步
    textField->setProperty("text", QStringLiteral("500"));
    QVERIFY(QMetaObject::invokeMethod(textField, "textEdited"));
    QCoreApplication::processEvents();
    QCOMPARE(m_mode->torqueParameter(), 500.0);
    QTRY_COMPARE_WITH_TIMEOUT(slider->property("value").toDouble(), 500.0, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(m_transport->written.contains(makeFrame(CMD_TORQUE_CONTROL, QByteArray(10, '\0').replace(0, 2, QByteArray::fromHex("F401")))), 1000);

    // 再次点击 ▶：取消使能并发送停止命令
    m_transport->written.clear();
    QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();
    QCOMPARE(m_mode->isEnabled(), false);
    QTRY_VERIFY_WITH_TIMEOUT(m_transport->written.contains(makeFrame(CMD_MOTOR_STOP)), 1000);
}

QTEST_MAIN(TestFocQml)
#include "tst_foc_qml.moc"
