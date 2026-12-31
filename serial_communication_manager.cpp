#include "serial_communication_manager.h"
#include <QSerialPortInfo>
#include <QRegularExpression>
#include <cstring>

namespace {

inline quint16 readLe16(const uint8_t *p)
{
    return static_cast<quint16>(static_cast<quint16>(p[0]) |
                                (static_cast<quint16>(p[1]) << 8));
}

inline uint32_t readLe32(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline float bitsToFloat(uint32_t bits)
{
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

inline uint32_t floatToBits(float f)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    return bits;
}

// 按协议数据 ID 的既定类型解析 4 字节数据区（Byte3~6，小端）
double decodeAuto(quint8 dataId, uint32_t raw)
{
    switch (dataId) {
    case DATA_ID_POLE_PAIRS:
    case DATA_ID_CONTROL_MODE:
    case DATA_ID_INTERFACE_MODE:
    case DATA_ID_MOTOR_STATE:
    case DATA_ID_HALL_CALIBRATION_STATUS:
        return static_cast<double>(raw & 0xFFu);
    case DATA_ID_HALL_X_DC_OFFSET:
    case DATA_ID_HALL_Y_DC_OFFSET:
        return static_cast<double>(raw & 0xFFFFu);
    case DATA_ID_CAN_ID:
    case DATA_ID_TORQUE_LOOP_EXECUTION_TIME:
    case DATA_ID_SPEED_LOOP_EXECUTION_TIME:
    case DATA_ID_POSITION_LOOP_EXECUTION_TIME:
        return static_cast<double>(raw);
    default:
        // 其余数据 ID 协议定义为 float（含 0x16/0x17 速度目标/当前）
        return static_cast<double>(bitsToFloat(raw));
    }
}

double decodeByType(const QString &type, quint8 dataId, uint32_t raw)
{
    if (type == QLatin1String("float")) {
        return static_cast<double>(bitsToFloat(raw));
    }
    if (type == QLatin1String("int")) {
        return static_cast<double>(static_cast<qint32>(raw));
    }
    if (type == QLatin1String("short")) {
        return static_cast<double>(static_cast<qint16>(raw & 0xFFFFu));
    }
    return decodeAuto(dataId, raw);
}

QString formatNumber(double value)
{
    return QString::number(value, 'g', 7);
}

bool isZeroPayloadCommand(int cmd)
{
    return cmd == CMD_MOTOR_START || cmd == CMD_MOTOR_STOP || cmd == CMD_MOTOR_CALIBRATE
           || cmd == CMD_STATUS_REPORT;
}

} // namespace

SerialCommunicationManager::SerialCommunicationManager(QObject *parent, SerialTransport *transport)
    : QObject(parent)
    , m_transport(nullptr)
    , m_isConnected(false)
    , m_connectionStatus("未连接")
    , m_showTx(true)
    , m_showRx(true)
    , m_hexDisplay(true)
    , m_bytesReceived(0)
    , m_bytesSent(0)
    , m_cmdTimer(new QTimer(this))
    , m_rxRingbuf(nullptr)
    , m_updateTimer(new QTimer(this))
{
    if (transport == nullptr) {
        transport = new QSerialPortTransport(this);
    } else {
        transport->setParent(this);
    }
    m_transport = transport;

    connect(m_transport, &SerialTransport::dataReceived,
            this, &SerialCommunicationManager::onTransportData);
    connect(m_transport, &SerialTransport::errorOccurred,
            this, &SerialCommunicationManager::onTransportError);

    // 命令发送节拍：主线程每 10ms 发一条，避免阻塞界面且保证线程安全
    m_cmdTimer->setInterval(CMD_INTERVAL_MS);
    connect(m_cmdTimer, &QTimer::timeout, this, &SerialCommunicationManager::processCmdQueue);

    // 设置定时器，每100ms更新一次字节计数显示
    connect(m_updateTimer, &QTimer::timeout, this, [this]() {
        emit bytesReceivedChanged();
        emit bytesSentChanged();
    });
    m_updateTimer->start(100);

    // 初始化协议接收环形缓冲区
    m_rxRingbuf = ringbuf_alloc(1024); // 创建1KB的接收缓冲区

    // 初始化可用端口列表
    scanAvailablePorts();
}

SerialCommunicationManager::~SerialCommunicationManager()
{
    m_cmdTimer->stop();
    m_updateTimer->stop();
    if (m_transport && m_transport->isOpen()) {
        m_transport->close();
    }
    if (m_rxRingbuf) {
        ringbuf_free(m_rxRingbuf);
        m_rxRingbuf = nullptr;
    }
}

void SerialCommunicationManager::setTransport(SerialTransport *transport)
{
    if (transport == m_transport) {
        return;
    }
    if (m_isConnected) {
        disconnectPort();
    }
    m_cmdTimer->stop();
    m_cmdList.clear();
    m_pendingReadTypes.clear();
    if (m_transport) {
        m_transport->disconnect(this);
        m_transport->close();
        m_transport->deleteLater();
    }
    m_transport = transport;
    if (m_transport) {
        m_transport->setParent(this);
        connect(m_transport, &SerialTransport::dataReceived,
                this, &SerialCommunicationManager::onTransportData);
        connect(m_transport, &SerialTransport::errorOccurred,
                this, &SerialCommunicationManager::onTransportError);
    }
}

void SerialCommunicationManager::setShowTx(bool show)
{
    if (m_showTx != show) {
        m_showTx = show;
        emit showTxChanged();
    }
}

void SerialCommunicationManager::setShowRx(bool show)
{
    if (m_showRx != show) {
        m_showRx = show;
        emit showRxChanged();
    }
}

void SerialCommunicationManager::setHexDisplay(bool hex)
{
    if (m_hexDisplay != hex) {
        m_hexDisplay = hex;
        emit hexDisplayChanged();
        updateDisplayData();
    }
}

bool SerialCommunicationManager::connectPort(const QString &portName, int baudRate)
{
    if (m_isConnected) {
        disconnectPort();
    }
    if (!m_transport) {
        m_connectionStatus = QString("连接失败: 无可用串口实现");
        emit connectionStatusChanged();
        emit errorOccurred(m_connectionStatus);
        return false;
    }

    if (m_transport->open(portName, baudRate)) {
        m_isConnected = true;
        m_connectionStatus = QString("已连接到 %1 (%2)").arg(portName).arg(baudRate);
        emit connectionStateChanged();
        emit connectionStatusChanged();
        if (!m_cmdList.isEmpty() && !m_cmdTimer->isActive()) {
            m_cmdTimer->start();
        }
        return true;
    }

    const QString error = m_transport->errorString();
    m_connectionStatus = QString("连接失败: %1").arg(error);
    emit connectionStatusChanged();
    emit errorOccurred(error);
    return false;
}

void SerialCommunicationManager::disconnectPort()
{
    if (m_transport && m_transport->isOpen()) {
        m_transport->close();
    }
    m_cmdTimer->stop();
    if (m_isConnected) {
        m_isConnected = false;
        m_connectionStatus = "未连接";
        emit connectionStateChanged();
        emit connectionStatusChanged();
    }
}

bool SerialCommunicationManager::sendData(const QString &data)
{
    if (!m_isConnected) {
        emit errorOccurred("串口未连接");
        return false;
    }

    const QByteArray bytes = parseInputString(data);
    if (bytes.isEmpty()) {
        emit errorOccurred("发送数据为空或格式错误");
        return false;
    }
    const qint64 bytesWritten = m_transport->write(bytes);
    if (bytesWritten > 0) {
        m_bytesSent += bytesWritten;
        emit bytesSentChanged();

        const QString formattedData = formatData(bytes, true);
        if (m_showTx) {
            appendToDataList(formattedData, true);
        }
        const QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
        emit dataSent(formattedData, timestamp);
        return true;
    }

    const QString error = "发送数据失败: " + m_transport->errorString();
    emit errorOccurred(error);
    return false;
}

void SerialCommunicationManager::clearData()
{
    m_dataList.clear();
    m_displayData.clear();
    m_bytesReceived = 0;
    m_bytesSent = 0;
    emit displayDataChanged();
    emit bytesReceivedChanged();
    emit bytesSentChanged();
}

void SerialCommunicationManager::refreshPorts()
{
    scanAvailablePorts();
}

void SerialCommunicationManager::onTransportError(const QString &error)
{
    if (!m_transport) {
        return;
    }
    if (m_isConnected && !m_transport->isOpen()) {
        // 设备被拔出等导致端口已关闭
        m_cmdTimer->stop();
        m_isConnected = false;
        m_connectionStatus = QString("连接已断开: %1").arg(error);
        emit connectionStateChanged();
        emit connectionStatusChanged();
        emit errorOccurred(error);
        return;
    }
    m_connectionStatus = QString("错误: %1").arg(error);
    emit connectionStatusChanged();
    emit errorOccurred(error);
}

void SerialCommunicationManager::onTransportData(const QByteArray &data)
{
    handleIncomingData(data);
}

void SerialCommunicationManager::handleIncomingData(const QByteArray &data)
{
    if (data.isEmpty()) {
        return;
    }
    m_bytesReceived += data.size();
    emit bytesReceivedChanged();

    if (m_rxRingbuf) {
        ringbuf_push(m_rxRingbuf, reinterpret_cast<const uint8_t*>(data.constData()),
                     static_cast<uint16_t>(data.size()));
        parseProtocol();
    }

    const QString formattedData = formatData(data, false);
    if (m_showRx) {
        appendToDataList(formattedData, false);
    }
    const QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    emit dataReceived(formattedData, timestamp);
}

void SerialCommunicationManager::scanAvailablePorts()
{
    m_availablePorts.clear();
    m_availablePortDetails.clear();

    const auto ports = QSerialPortInfo::availablePorts();
    qDebug() << "Total ports found by QSerialPortInfo::availablePorts():" << ports.count();

    for (const QSerialPortInfo &info : ports) {
        m_availablePorts.append(info.portName());

        QString detail = info.portName();
        if (!info.description().isEmpty()) {
            detail += " - " + info.description();
        }
        if (!info.manufacturer().isEmpty()) {
            detail += " (" + info.manufacturer() + ")";
        }
        m_availablePortDetails.append(detail);
    }

    emit availablePortsChanged();
    emit availablePortDetailsChanged();
}

QString SerialCommunicationManager::formatData(const QByteArray &data, bool isTx)
{
    Q_UNUSED(isTx)
    QString result;
    if (m_hexDisplay) {
        result = byteArrayToHex(data);
    } else {
        result = QString::fromLatin1(data);
        result.replace('\r', "\\r");
        result.replace('\n', "\\n");
        result.replace('\t', "\\t");
    }
    return result;
}

QByteArray SerialCommunicationManager::parseInputString(const QString &input)
{
    if (m_hexDisplay) {
        QString hexString = input.simplified().replace(" ", "");
        hexString.remove(QRegularExpression("[^0-9a-fA-F]"));
        return QByteArray::fromHex(hexString.toLatin1());
    }
    return input.toLatin1();
}

QString SerialCommunicationManager::byteArrayToHex(const QByteArray &data)
{
    QString hex;
    for (int i = 0; i < data.size(); ++i) {
        hex.append(QString("%1 ").arg((unsigned char)data[i], 2, 16, QChar('0')).toUpper());
    }
    return hex.trimmed();
}

void SerialCommunicationManager::appendToDataList(const QString &data, bool isTx)
{
    DataItem item;
    item.data = data;
    item.timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    item.isTx = isTx;

    m_dataList.append(item);
    if (m_dataList.size() > MAX_LINES) {
        m_dataList.removeFirst();
    }
    updateDisplayData();
}

void SerialCommunicationManager::updateDisplayData()
{
    QString display;
    for (const DataItem &item : m_dataList) {
        const QString prefix = item.isTx ? "[发送] " : "[接收] ";
        display.append(QString("%1 %2: %3\n").arg(item.timestamp, prefix, item.data));
    }
    if (m_displayData != display) {
        m_displayData = display;
        emit displayDataChanged();
    }
}

void SerialCommunicationManager::updateAvailablePorts()
{
    scanAvailablePorts();
}

void SerialCommunicationManager::resetByteCounters()
{
    m_bytesReceived = 0;
    m_bytesSent = 0;
    emit bytesReceivedChanged();
    emit bytesSentChanged();
}

void SerialCommunicationManager::processCmdQueue()
{
    if (!m_isConnected || !m_transport || m_cmdList.isEmpty()) {
        m_cmdTimer->stop();
        return;
    }

    const QByteArray cmd = m_cmdList.takeFirst();
    const qint64 bytesWritten = m_transport->write(cmd);
    if (bytesWritten > 0) {
        m_transport->flush();
        m_bytesSent += bytesWritten;
        emit bytesSentChanged();

        const QString formattedData = formatData(cmd, true);
        const QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
        if (m_showTx) {
            appendToDataList(formattedData, true);
        }
        emit dataSent(formattedData, timestamp);
    } else {
        const QString error = "发送命令失败: " + m_transport->errorString();
        emit errorOccurred(error);
    }

    if (m_cmdList.isEmpty()) {
        m_cmdTimer->stop();
    }
}

bool SerialCommunicationManager::pushCmd(const QByteArray &data, int cmd)
{
    // 验证数据长度是否为10字节
    if (data.size() != 10) {
        qDebug() << "数据长度错误：期望10字节，实际" << data.size() << "字节";
        return false;
    }
    if (cmd < 0 || cmd > 0xFF) {
        return false;
    }

    // 构建完整的14字节命令包
    QByteArray fullCmd;
    fullCmd.resize(PROTOCOL_LENGTH);
    fullCmd[0] = static_cast<char>(PROTOCOL_HEADER);
    fullCmd[1] = static_cast<char>(static_cast<uint8_t>(cmd));
    for (int i = 0; i < 10; i++) {
        fullCmd[2 + i] = data[i];
    }
    uint16_t checksum = 0;
    for (int i = 0; i < 12; i++) {
        checksum += static_cast<uint8_t>(fullCmd[i]);
    }
    fullCmd[12] = static_cast<char>(checksum & 0xFF);
    fullCmd[13] = static_cast<char>(PROTOCOL_FOOTER);

    // 读类请求合并：同一数据 ID 的旧读请求（以及重复的状态上报请求）若尚未发出，
    // 在队列原位置用新请求替换（保持轮询公平性，避免后面的变量被饿死），
    // 防止高频轮询在队列中无限积压。
    bool merged = false;
    if (cmd == CMD_READ_DATA) {
        const char dataId = fullCmd[2];
        for (int i = 0; i < m_cmdList.size(); ++i) {
            if (static_cast<quint8>(m_cmdList[i][1]) == CMD_READ_DATA &&
                m_cmdList[i][2] == dataId) {
                m_cmdList[i] = fullCmd;
                merged = true;
                break;
            }
        }
    } else if (cmd == CMD_STATUS_REPORT) {
        for (int i = 0; i < m_cmdList.size(); ++i) {
            if (static_cast<quint8>(m_cmdList[i][1]) == CMD_STATUS_REPORT) {
                m_cmdList[i] = fullCmd;
                merged = true;
                break;
            }
        }
    }

    if (!merged) {
        m_cmdList.append(fullCmd);
    }
    while (m_cmdList.size() > MAX_CMD_QUEUE) {
        m_cmdList.removeFirst();
    }

    if (m_isConnected && !m_cmdTimer->isActive()) {
        m_cmdTimer->start();
    }
    return true;
}

bool SerialCommunicationManager::requestReadData(int dataId)
{
    return requestReadDataTyped(dataId, QStringLiteral("auto"));
}

bool SerialCommunicationManager::requestReadDataTyped(int dataId, const QString &type)
{
    if (dataId < 0 || dataId > 0xFF) {
        return false;
    }
    if (!m_isConnected) {
        emit errorOccurred("串口未连接");
        return false;
    }
    QString normalized = type.trimmed().toLower();
    if (normalized.isEmpty()) {
        normalized = QStringLiteral("auto");
    }
    if (normalized != QLatin1String("auto") && normalized != QLatin1String("float") &&
        normalized != QLatin1String("int") && normalized != QLatin1String("short")) {
        normalized = QStringLiteral("auto");
    }
    m_pendingReadTypes.insert(dataId, normalized);
    QByteArray data(10, 0);
    data[0] = static_cast<char>(static_cast<uint8_t>(dataId));
    bool ok = pushCmd(data, CMD_READ_DATA);
    if (!ok) {
        m_pendingReadTypes.remove(dataId);
    }
    return ok;
}

bool SerialCommunicationManager::requestWriteData(int dataId, double value)
{
    if (dataId < 0 || dataId > 0xFF) {
        return false;
    }
    if (!m_isConnected) {
        emit errorOccurred("串口未连接");
        return false;
    }
    // 下位机 CMD_WRITE_DATA 统一按 float 解析 Byte3~6，所以写入值始终编码为 float 位模式
    const float f = static_cast<float>(value);
    const uint32_t bits = floatToBits(f);
    QByteArray data(10, 0);
    data[0] = static_cast<char>(static_cast<uint8_t>(dataId));
    data[1] = static_cast<char>(bits & 0xFF);
    data[2] = static_cast<char>((bits >> 8) & 0xFF);
    data[3] = static_cast<char>((bits >> 16) & 0xFF);
    data[4] = static_cast<char>((bits >> 24) & 0xFF);
    return pushCmd(data, CMD_WRITE_DATA);
}

void SerialCommunicationManager::parseProtocol()
{
    ringbuf_t *cmd_rb = m_rxRingbuf;
    if (!cmd_rb) {
        return;
    }

    // 循环解析缓冲区中所有完整帧（处理粘包/多帧同时到达）
    while (ringbuf_len(cmd_rb) >= PROTOCOL_LENGTH) {
        if (ringbuf_get_at(cmd_rb, 0) != PROTOCOL_HEADER) {
            ringbuf_remove(cmd_rb, 1);
            continue;
        }
        if (ringbuf_get_at(cmd_rb, PROTOCOL_LENGTH - 1) != PROTOCOL_FOOTER) {
            ringbuf_remove(cmd_rb, 1);
            continue;
        }
        const uint16_t calc_checksum_full = ringbuf_checksum(cmd_rb, 0, PROTOCOL_LENGTH - 3);
        const uint8_t calc_checksum = static_cast<uint8_t>(calc_checksum_full & 0xFF);
        const uint8_t recv_checksum = ringbuf_get_at(cmd_rb, PROTOCOL_LENGTH - 2);
        if (calc_checksum != recv_checksum) {
            ringbuf_remove(cmd_rb, 1);
            continue;
        }

        for (int i = 0; i < PROTOCOL_LENGTH; i++) {
            m_parseBuffer[i] = ringbuf_get_at(cmd_rb, i);
        }
        ringbuf_remove(cmd_rb, PROTOCOL_LENGTH);

        dispatchFrame(m_parseBuffer);
    }
}

void SerialCommunicationManager::dispatchFrame(const uint8_t *frame)
{
    const uint8_t cmd = frame[1];

    switch (cmd) {
    case CMD_READ_DATA:
        {
            const uint8_t dataId = frame[2];
            const uint32_t dataValue = readLe32(&frame[3]);
            emit cmdReadDataReceived(dataId, dataValue);

            if (m_pendingReadTypes.contains(dataId)) {
                const QString type = m_pendingReadTypes.take(dataId);
                const double value = decodeByType(type, dataId, dataValue);
                emit readDataResult(dataId, type, value, formatNumber(value));
            }
        }
        break;

    case CMD_WRITE_DATA:
        {
            const uint8_t dataId = frame[2];
            const uint32_t dataValue = readLe32(&frame[3]);
            emit cmdWriteDataReceived(dataId, dataValue);

            const double value = static_cast<double>(bitsToFloat(dataValue));
            emit writeDataResult(dataId, value, formatNumber(value));
        }
        break;

    case CMD_MOTOR_START:
        emit cmdMotorStartReceived(frame[2], frame[3]);
        break;

    case CMD_MOTOR_STOP:
        emit cmdMotorStopReceived(frame[2], frame[3]);
        break;

    case CMD_MOTOR_CALIBRATE:
        emit cmdMotorCalibrateReceived(frame[2], frame[3]);
        break;

    case CMD_MODE_SET:
        emit cmdModeSetReceived(frame[2], frame[3]);
        break;

    case CMD_STATUS_REPORT:
        {
            const qint16 iu = static_cast<qint16>(readLe16(&frame[2]));
            const qint16 iv = static_cast<qint16>(readLe16(&frame[4]));
            const qint16 iw = static_cast<qint16>(readLe16(&frame[6]));
            const qint16 speed = static_cast<qint16>(readLe16(&frame[8]));
            const qint16 position = static_cast<qint16>(readLe16(&frame[10]));
            emit cmdStatusReportReceived(iu, iv, iw, speed, position);
        }
        break;

    case CMD_TORQUE_CONTROL:
    case CMD_SPEED_CONTROL:
    case CMD_POSITION_CONTROL:
    case CMD_MOTION_CONTROL:
        // 运动控制命令的应答为实时状态帧，当前界面未使用，静默忽略避免刷日志
        break;

    default:
        qDebug() << "收到未知命令字:" << QString("0x%1").arg(cmd, 2, 16, QChar('0'));
        break;
    }
}
