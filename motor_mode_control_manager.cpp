#include "motor_mode_control_manager.h"
#include "serial_communication_manager.h"
#include <QDebug>
#include <QByteArray>
#include <cmath>
#include <cstring>

MotorModeControlManager* MotorModeControlManager::getInstance()
{
    static MotorModeControlManager instance;
    return &instance;
}

MotorModeControlManager::MotorModeControlManager(QObject *parent)
    : QObject(parent)
    , m_currentMode(TORQUE_MODE)
    , m_targetTorque(0.0)
    , m_targetSpeed(0.0)
    , m_targetPosition(0.0)
    , m_isEnabled(false)
    , m_parameterValue(0.0)
    , m_torqueParameter(0.0)
    , m_speedParameter(0.0)
    , m_positionParameter(0.0)
{
    log("电机模式控制管理器初始化完成");
}

// 属性读取方法
MotorModeControlManager::ControlMode MotorModeControlManager::currentMode() const
{
    return m_currentMode;
}

double MotorModeControlManager::targetTorque() const
{
    return m_targetTorque;
}

double MotorModeControlManager::targetSpeed() const
{
    return m_targetSpeed;
}

double MotorModeControlManager::targetPosition() const
{
    return m_targetPosition;
}

bool MotorModeControlManager::isEnabled() const
{
    return m_isEnabled;
}

double MotorModeControlManager::parameterValue() const
{
    return m_parameterValue;
}

double MotorModeControlManager::torqueParameter() const
{
    return m_torqueParameter;
}

double MotorModeControlManager::speedParameter() const
{
    return m_speedParameter;
}

double MotorModeControlManager::positionParameter() const
{
    return m_positionParameter;
}

void MotorModeControlManager::setCurrentMode(ControlMode mode)
{
    if (m_currentMode != mode) {
        // 需求：每次切换控制模式时自动取消使能（会向下位机发送停止命令）
        if (m_isEnabled) {
            m_isEnabled = false;
            log("切换控制模式，自动取消使能");
            sendStartStopCommand(false);
            emit isEnabledChanged();
        }

        m_currentMode = mode;
        switch (mode) {
        case TORQUE_MODE:
            m_parameterValue = m_torqueParameter;
            break;
        case SPEED_MODE:
            m_parameterValue = m_speedParameter;
            break;
        case POSITION_MODE:
            m_parameterValue = m_positionParameter;
            break;
        }

        updateTargetValueFromParameter();
        log(QString("控制模式切换为: %1 (参数值: %2)").arg(getModeString()).arg(m_parameterValue));
        sendModeSetCommand();

        emit currentModeChanged();
        emit parameterValueChanged();
    }
}

void MotorModeControlManager::setTargetTorque(double torque)
{
    if (qFuzzyCompare(m_targetTorque, torque)) {
        return;
    }
    // 力矩命令 0x0A 为 int16 电流值（mA）
    if (torque < -3000.0) torque = -3000.0;
    if (torque > 3000.0) torque = 3000.0;

    m_targetTorque = torque;
    log(QString("目标力矩设置为: %1 mA").arg(torque));
    emit targetTorqueChanged();
}

void MotorModeControlManager::setTargetSpeed(double speed)
{
    if (qFuzzyCompare(m_targetSpeed, speed)) {
        return;
    }
    // 速度命令 0x0B 为 int16，单位 RPM
    if (speed < -3000.0) speed = -3000.0;
    if (speed > 3000.0) speed = 3000.0;

    m_targetSpeed = speed;
    log(QString("目标速度设置为: %1 RPM").arg(speed));
    emit targetSpeedChanged();
}

void MotorModeControlManager::setTargetPosition(double position)
{
    if (qFuzzyCompare(m_targetPosition, position)) {
        return;
    }
    // 位置命令 0x0C 为 int16，单位 0.1 度，目标范围 ±360 度
    if (position < -360.0) position = -360.0;
    if (position > 360.0) position = 360.0;

    m_targetPosition = position;
    log(QString("目标位置设置为: %1 度").arg(position));
    emit targetPositionChanged();
}

void MotorModeControlManager::setIsEnabled(bool enabled)
{
    if (m_isEnabled == enabled) {
        return;
    }
    if (enabled) {
        auto* serialManager = SerialCommunicationManager::getInstance();
        if (!serialManager->isConnected()) {
            log("串口未连接，无法使能电机");
            emit logMessage("enable failed: serial not connected");
            return;
        }
    }

    m_isEnabled = enabled;
    log(QString("电机%1").arg(enabled ? "使能" : "禁能"));
    sendStartStopCommand(enabled);
    if (enabled) {
        // 使能后立即按当前模式与参数下发一次目标值
        sendControlCommand();
    }
    emit isEnabledChanged();
}

void MotorModeControlManager::setParameterValue(double value)
{
    if (qFuzzyCompare(m_parameterValue, value)) {
        return;
    }

    switch (m_currentMode) {
    case TORQUE_MODE:
        setTorqueParameter(value);
        return;
    case SPEED_MODE:
        setSpeedParameter(value);
        return;
    case POSITION_MODE:
        setPositionParameter(value);
        return;
    }
}

void MotorModeControlManager::setTorqueParameter(double value)
{
    if (qFuzzyCompare(m_torqueParameter, value)) {
        return;
    }
    if (value < -3000.0) value = -3000.0;
    if (value > 3000.0) value = 3000.0;

    m_torqueParameter = value;
    if (m_currentMode == TORQUE_MODE) {
        m_parameterValue = value;
        updateTargetValueFromParameter();
        emit parameterValueChanged();
        if (m_isEnabled) {
            sendControlCommand();
        }
    }
    emit torqueParameterChanged();
}

void MotorModeControlManager::setSpeedParameter(double value)
{
    if (qFuzzyCompare(m_speedParameter, value)) {
        return;
    }
    if (value < -3000.0) value = -3000.0;
    if (value > 3000.0) value = 3000.0;

    m_speedParameter = value;
    if (m_currentMode == SPEED_MODE) {
        m_parameterValue = value;
        updateTargetValueFromParameter();
        emit parameterValueChanged();
        if (m_isEnabled) {
            sendControlCommand();
        }
    }
    emit speedParameterChanged();
}

void MotorModeControlManager::setPositionParameter(double value)
{
    if (qFuzzyCompare(m_positionParameter, value)) {
        return;
    }
    if (value < -360.0) value = -360.0;
    if (value > 360.0) value = 360.0;

    m_positionParameter = value;
    if (m_currentMode == POSITION_MODE) {
        m_parameterValue = value;
        updateTargetValueFromParameter();
        emit parameterValueChanged();
        if (m_isEnabled) {
            sendControlCommand();
        }
    }
    emit positionParameterChanged();
}

// QML可调用方法
void MotorModeControlManager::toggleEnable()
{
    setIsEnabled(!m_isEnabled);
}

void MotorModeControlManager::setModeFromString(const QString &modeString)
{
    if (modeString == "力矩模式") {
        setCurrentMode(TORQUE_MODE);
    } else if (modeString == "速度模式") {
        setCurrentMode(SPEED_MODE);
    } else if (modeString == "位置模式") {
        setCurrentMode(POSITION_MODE);
    } else {
        log(QString("未知的控制模式: %1").arg(modeString));
    }
}

QString MotorModeControlManager::getModeString() const
{
    switch (m_currentMode) {
    case TORQUE_MODE: return "力矩模式";
    case SPEED_MODE: return "速度模式";
    case POSITION_MODE: return "位置模式";
    default: return "未知模式";
    }
}

bool MotorModeControlManager::sendModeSetCommand()
{
    auto* serialManager = SerialCommunicationManager::getInstance();
    if (!serialManager->isConnected()) {
        log("串口未连接，模式设置未发送");
        return false;
    }
    QByteArray data(10, 0);
    data[0] = static_cast<char>(static_cast<int>(m_currentMode));
    return serialManager->pushCmd(data, CMD_MODE_SET);
}

bool MotorModeControlManager::sendStartStopCommand(bool start)
{
    auto* serialManager = SerialCommunicationManager::getInstance();
    if (!serialManager->isConnected()) {
        log("串口未连接，启停命令未发送");
        return false;
    }
    QByteArray data(10, 0);
    return serialManager->pushCmd(data, start ? CMD_MOTOR_START : CMD_MOTOR_STOP);
}

void MotorModeControlManager::sendControlCommand()
{
    auto* serialManager = SerialCommunicationManager::getInstance();
    if (!m_isEnabled) {
        log("电机未使能，无法发送控制命令");
        return;
    }
    if (!serialManager->isConnected()) {
        log("串口未连接，控制命令未发送");
        return;
    }

    QByteArray data(10, 0);
    qint16 payload = 0;
    motor_command_t cmd;
    double targetValue = 0.0;
    QString valueUnit;

    switch (m_currentMode) {
    case TORQUE_MODE:
        targetValue = m_targetTorque;
        payload = static_cast<qint16>(std::lround(targetValue));
        cmd = CMD_TORQUE_CONTROL;
        valueUnit = "mA";
        break;
    case SPEED_MODE:
        targetValue = m_targetSpeed;
        payload = static_cast<qint16>(std::lround(targetValue));
        cmd = CMD_SPEED_CONTROL;
        valueUnit = "RPM";
        break;
    case POSITION_MODE:
    default:
        targetValue = m_targetPosition;
        payload = static_cast<qint16>(std::lround(targetValue * 10.0)); // 0.1 度
        cmd = CMD_POSITION_CONTROL;
        valueUnit = "度";
        break;
    }

    data[0] = static_cast<char>(payload & 0xFF);
    data[1] = static_cast<char>((payload >> 8) & 0xFF);

    if (!serialManager->pushCmd(data, cmd)) {
        log("控制命令发送失败");
        return;
    }

    log(QString("发送控制命令 - 模式: %1, 目标值: %2 %3")
            .arg(getModeString())
            .arg(targetValue)
            .arg(valueUnit));
    emit controlCommandSent(m_currentMode, targetValue);
}

// 私有方法
void MotorModeControlManager::updateTargetValueFromParameter()
{
    switch (m_currentMode) {
    case TORQUE_MODE:
        setTargetTorque(m_torqueParameter);
        break;
    case SPEED_MODE:
        setTargetSpeed(m_speedParameter);
        break;
    case POSITION_MODE:
        setTargetPosition(m_positionParameter);
        break;
    }
}

void MotorModeControlManager::log(const QString &message)
{
    QString formattedMessage = QString("[电机模式控制] %1").arg(message);
    qDebug() << formattedMessage;
    emit logMessage(formattedMessage);
}
