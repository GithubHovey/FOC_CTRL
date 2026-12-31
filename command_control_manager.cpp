#include "command_control_manager.h"
#include "serial_communication_manager.h"
#include <QDebug>

namespace {

QString responseStatusName(uint8_t status)
{
    switch (status) {
    case RESPONSE_OK: return QStringLiteral("RESPONSE_OK");
    case RESPONSE_INVALID_CANID: return QStringLiteral("INVALID_CANID");
    case RESPONSE_MODE_SET_FAILED: return QStringLiteral("MODE_SET_FAILED");
    case RESPONSE_INTERFACE_SET_FAILED: return QStringLiteral("INTERFACE_SET_FAILED");
    case RESPONSE_MOTOR_START_FAILED: return QStringLiteral("MOTOR_START_FAILED");
    case RESPONSE_MOTOR_STOP_FAILED: return QStringLiteral("MOTOR_STOP_FAILED");
    case RESPONSE_ZERO_SET_FAILED: return QStringLiteral("ZERO_SET_FAILED");
    default: return QStringLiteral("未知状态");
    }
}

} // namespace

CommandControlManager* CommandControlManager::m_instance = nullptr;

CommandControlManager* CommandControlManager::getInstance()
{
    if (!m_instance) {
        m_instance = new CommandControlManager();
    }
    return m_instance;
}

CommandControlManager::CommandControlManager(QObject *parent)
    : QObject(parent)
    , m_calibrationTimeoutTimer(new QTimer(this))
    , m_calibrationPollTimer(new QTimer(this))
    , m_calibrationTotalTimer(new QTimer(this))
    , m_calibrationInProgress(false)
    , m_waitingCalibrationFlag(false)
{
    auto* serialManager = SerialCommunicationManager::getInstance();
    connect(serialManager, &SerialCommunicationManager::cmdMotorCalibrateReceived,
            this, &CommandControlManager::onCmdMotorCalibrateReceived);
    connect(serialManager, &SerialCommunicationManager::cmdReadDataReceived,
            this, &CommandControlManager::onReadDataReceived);
    connect(serialManager, &SerialCommunicationManager::cmdMotorStartReceived,
            this, &CommandControlManager::onCmdMotorStartReceived);
    connect(serialManager, &SerialCommunicationManager::cmdMotorStopReceived,
            this, &CommandControlManager::onCmdMotorStopReceived);

    // 校准命令应答超时（下位机应很快回复“已进入校准”）
    m_calibrationTimeoutTimer->setSingleShot(true);
    m_calibrationTimeoutTimer->setInterval(2000);
    connect(m_calibrationTimeoutTimer, &QTimer::timeout,
            this, &CommandControlManager::onCalibrationTimeout);

    // 校准过程每 500ms 轮询一次电机状态 0x25
    m_calibrationPollTimer->setInterval(500);
    connect(m_calibrationPollTimer, &QTimer::timeout,
            this, &CommandControlManager::onCalibrationPoll);

    // 校准总超时
    m_calibrationTotalTimer->setSingleShot(true);
    m_calibrationTotalTimer->setInterval(30000);
    connect(m_calibrationTotalTimer, &QTimer::timeout,
            this, &CommandControlManager::onCalibrationTotalTimeout);
}

CommandControlManager::~CommandControlManager()
{
}

bool CommandControlManager::performCalibration()
{
    auto* serialManager = SerialCommunicationManager::getInstance();

    if (!serialManager->isConnected()) {
        emit errorOccurred("串口未连接");
        emit calibrationStatusChanged("串口未连接", "#FF0000");
        return false;
    }
    if (m_calibrationInProgress) {
        qWarning() << "校准已在进行中，忽略重复请求";
        return false;
    }

    m_calibrationInProgress = true;
    m_waitingCalibrationFlag = false;
    emit calibrationStatusChanged("正在发送校准命令...", "#FFA500");

    QByteArray data(10, 0);
    const bool success = serialManager->pushCmd(data, CMD_MOTOR_CALIBRATE);
    if (success) {
        qDebug() << "校准命令已加入发送队列";
        emit calibrationStatusChanged("校准命令已发送，等待应答...", "#FFA500");
        m_calibrationTimeoutTimer->start();
    } else {
        m_calibrationInProgress = false;
        qWarning() << "校准命令发送失败";
        emit errorOccurred("校准命令发送失败");
        emit calibrationStatusChanged("校准命令发送失败", "#FF0000");
        emit commandCompleted("calibration", false);
    }
    return success;
}

void CommandControlManager::finishCalibration(bool ok, const QString &status)
{
    m_calibrationInProgress = false;
    m_waitingCalibrationFlag = false;
    m_calibrationTimeoutTimer->stop();
    m_calibrationPollTimer->stop();
    m_calibrationTotalTimer->stop();

    if (ok) {
        qDebug() << status;
        emit calibrationStatusChanged(status, "#00FF00");
    } else {
        qWarning() << status;
        emit calibrationStatusChanged(status, "#FF0000");
        emit errorOccurred(status);
    }
    emit commandCompleted("calibration", ok);
}

void CommandControlManager::onCalibrationTimeout()
{
    if (!m_calibrationInProgress) {
        return;
    }
    finishCalibration(false, "校准超时：2秒内未收到下位机应答");
}

void CommandControlManager::onCalibrationTotalTimeout()
{
    if (!m_calibrationInProgress) {
        return;
    }
    finishCalibration(false, "校准超时：30秒内未完成校准");
}

void CommandControlManager::onCalibrationPoll()
{
    if (!m_calibrationInProgress || m_waitingCalibrationFlag) {
        return;
    }
    auto* serialManager = SerialCommunicationManager::getInstance();
    if (!serialManager->isConnected()) {
        finishCalibration(false, "校准失败：串口已断开");
        return;
    }
    QByteArray data(10, 0);
    data[0] = static_cast<char>(DATA_ID_MOTOR_STATE);
    serialManager->pushCmd(data, CMD_READ_DATA);
}

void CommandControlManager::onCmdMotorCalibrateReceived(uint8_t status, uint8_t state)
{
    qDebug() << "收到校准应答 - 状态:" << status << "电机状态:" << state;

    if (!m_calibrationInProgress) {
        qWarning() << "收到未预期的校准应答，忽略";
        return;
    }
    m_calibrationTimeoutTimer->stop();

    if (status != RESPONSE_OK) {
        finishCalibration(false, QString("校准失败：下位机拒绝校准命令（状态码 %1 %2）")
                                     .arg(status).arg(responseStatusName(status)));
        return;
    }

    // 下位机已接受校准命令并进入校准状态，继续轮询直到回到 IDLE 并确认校准标志
    qDebug() << "校准确认开始，轮询电机状态等待完成...";
    emit calibrationStatusChanged("校准进行中，等待完成...", "#FFA500");
    m_calibrationPollTimer->start();
    m_calibrationTotalTimer->start();
}

void CommandControlManager::onReadDataReceived(uint8_t dataId, uint32_t dataValue)
{
    if (!m_calibrationInProgress) {
        return;
    }
    auto* serialManager = SerialCommunicationManager::getInstance();

    if (dataId == DATA_ID_MOTOR_STATE && !m_waitingCalibrationFlag) {
        const uint8_t state = static_cast<uint8_t>(dataValue & 0xFF);
        if (state == MOTOR_STATE_IDLE) {
            // 校准流程结束，读取 0x34 确认校准标志是否置位
            m_calibrationPollTimer->stop();
            m_waitingCalibrationFlag = true;
            QByteArray data(10, 0);
            data[0] = static_cast<char>(DATA_ID_HALL_CALIBRATION_STATUS);
            serialManager->pushCmd(data, CMD_READ_DATA);
        } else if (state == MOTOR_STATE_CALIBRATING) {
            emit calibrationStatusChanged("校准进行中，等待完成...", "#FFA500");
        }
        // 其他状态忽略，继续轮询
    } else if (dataId == DATA_ID_HALL_CALIBRATION_STATUS && m_waitingCalibrationFlag) {
        m_waitingCalibrationFlag = false;
        const uint8_t calibrated = static_cast<uint8_t>(dataValue & 0xFF);
        if (calibrated == 1) {
            finishCalibration(true, "校准成功完成：霍尔校准标志已置位");
        } else {
            finishCalibration(false, "校准失败：校准流程结束但校准标志未置位");
        }
    }
}

bool CommandControlManager::sendStopLike(const QString &commandName)
{
    auto* serialManager = SerialCommunicationManager::getInstance();
    if (!serialManager->isConnected()) {
        emit errorOccurred("串口未连接");
        return false;
    }
    QByteArray data(10, 0);
    const bool ok = serialManager->pushCmd(data, CMD_MOTOR_STOP);
    if (ok) {
        m_pendingCommandName = commandName;
        qDebug() << "停止命令已加入发送队列:" << commandName;
    } else {
        emit errorOccurred("停止命令发送失败");
        emit commandCompleted(commandName, false);
    }
    return ok;
}

bool CommandControlManager::startMotor()
{
    auto* serialManager = SerialCommunicationManager::getInstance();
    if (!serialManager->isConnected()) {
        emit errorOccurred("串口未连接");
        return false;
    }
    QByteArray data(10, 0);
    const bool ok = serialManager->pushCmd(data, CMD_MOTOR_START);
    if (ok) {
        m_pendingCommandName = QStringLiteral("startMotor");
        qDebug() << "启动命令已加入发送队列";
    } else {
        emit errorOccurred("启动命令发送失败");
        emit commandCompleted("startMotor", false);
    }
    return ok;
}

bool CommandControlManager::stopMotor()
{
    return sendStopLike(QStringLiteral("stopMotor"));
}

bool CommandControlManager::emergencyStop()
{
    return sendStopLike(QStringLiteral("emergencyStop"));
}

void CommandControlManager::onCmdMotorStartReceived(uint8_t status, uint8_t state)
{
    qDebug() << "收到启动应答 - 状态:" << status << "电机状态:" << state;
    if (m_pendingCommandName == QLatin1String("startMotor")) {
        const bool ok = (status == RESPONSE_OK);
        m_pendingCommandName.clear();
        if (!ok) {
            emit errorOccurred(QString("启动失败：状态码 %1 (%2)").arg(status).arg(responseStatusName(status)));
        }
        emit commandCompleted("startMotor", ok);
    }
}

void CommandControlManager::onCmdMotorStopReceived(uint8_t status, uint8_t state)
{
    qDebug() << "收到停止应答 - 状态:" << status << "电机状态:" << state;
    if (m_pendingCommandName == QLatin1String("stopMotor") ||
        m_pendingCommandName == QLatin1String("emergencyStop")) {
        const QString name = m_pendingCommandName;
        m_pendingCommandName.clear();
        const bool ok = (status == RESPONSE_OK);
        if (!ok) {
            emit errorOccurred(QString("停止失败：状态码 %1 (%2)").arg(status).arg(responseStatusName(status)));
        }
        emit commandCompleted(name, ok);
    }
}

bool CommandControlManager::clearErrors()
{
    qWarning() << "clearErrors: 协议暂不支持清除错误命令";
    emit errorOccurred("清错：协议暂不支持该命令");
    emit commandCompleted("clearErrors", false);
    return false;
}

bool CommandControlManager::resetSystem()
{
    qWarning() << "resetSystem: 协议暂不支持复位命令";
    emit errorOccurred("复位：协议暂不支持该命令");
    emit commandCompleted("resetSystem", false);
    return false;
}
