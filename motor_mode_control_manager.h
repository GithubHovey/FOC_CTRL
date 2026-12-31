#ifndef MOTOR_MODE_CONTROL_MANAGER_H
#define MOTOR_MODE_CONTROL_MANAGER_H

#include <QObject>
#include <QString>

class MotorModeControlManager : public QObject
{
    Q_OBJECT

public:
    // 电机控制模式枚举
    enum ControlMode {
        TORQUE_MODE = 0,    // 力矩模式
        SPEED_MODE = 1,     // 速度模式
        POSITION_MODE = 2   // 位置模式
    };
    Q_ENUM(ControlMode)

    static MotorModeControlManager* getInstance();

    // 属性声明
    Q_PROPERTY(ControlMode currentMode READ currentMode WRITE setCurrentMode NOTIFY currentModeChanged)
    Q_PROPERTY(double targetTorque READ targetTorque WRITE setTargetTorque NOTIFY targetTorqueChanged)
    Q_PROPERTY(double targetSpeed READ targetSpeed WRITE setTargetSpeed NOTIFY targetSpeedChanged)
    Q_PROPERTY(double targetPosition READ targetPosition WRITE setTargetPosition NOTIFY targetPositionChanged)
    Q_PROPERTY(bool isEnabled READ isEnabled WRITE setIsEnabled NOTIFY isEnabledChanged)
    Q_PROPERTY(double parameterValue READ parameterValue WRITE setParameterValue NOTIFY parameterValueChanged)
    Q_PROPERTY(double torqueParameter READ torqueParameter WRITE setTorqueParameter NOTIFY torqueParameterChanged)
    Q_PROPERTY(double speedParameter READ speedParameter WRITE setSpeedParameter NOTIFY speedParameterChanged)
    Q_PROPERTY(double positionParameter READ positionParameter WRITE setPositionParameter NOTIFY positionParameterChanged)

public:
    explicit MotorModeControlManager(QObject *parent = nullptr);

    // 属性读取方法
    ControlMode currentMode() const;
    double targetTorque() const;
    double targetSpeed() const;
    double targetPosition() const;
    bool isEnabled() const;
    double parameterValue() const;
    double torqueParameter() const;
    double speedParameter() const;
    double positionParameter() const;

    // 属性设置方法
    void setCurrentMode(ControlMode mode);
    void setTargetTorque(double torque);
    void setTargetSpeed(double speed);
    void setTargetPosition(double position);
    void setIsEnabled(bool enabled);
    void setParameterValue(double value);
    void setTorqueParameter(double value);
    void setSpeedParameter(double value);
    void setPositionParameter(double value);

    // QML可调用方法
    Q_INVOKABLE void toggleEnable();
    Q_INVOKABLE void setModeFromString(const QString &modeString);
    Q_INVOKABLE QString getModeString() const;
    Q_INVOKABLE void sendControlCommand();

signals:
    void currentModeChanged();
    void targetTorqueChanged();
    void targetSpeedChanged();
    void targetPositionChanged();
    void isEnabledChanged();
    void parameterValueChanged();
    void torqueParameterChanged();
    void speedParameterChanged();
    void positionParameterChanged();
    void controlCommandSent(ControlMode mode, double value);
    void logMessage(const QString &message);

private:
    // 根据当前模式更新参数值到对应的目标值
    void updateTargetValueFromParameter();

    // 记录日志
    void log(const QString &message);

    // 向串口发送命令（返回是否成功加入发送队列）
    bool sendModeSetCommand();
    bool sendStartStopCommand(bool start);

    ControlMode m_currentMode;      // 当前控制模式
    double m_targetTorque;          // 目标力矩 (mA，协议 0x0A int16)
    double m_targetSpeed;           // 目标速度 (RPM，协议 0x0B int16)
    double m_targetPosition;        // 目标位置 (度，协议 0x0C 以 0.1 度发送)
    bool m_isEnabled;               // 使能状态
    double m_parameterValue;        // 当前模式参数值
    double m_torqueParameter;       // 力矩模式参数值 (mA, -3000~3000)
    double m_speedParameter;        // 速度模式参数值 (RPM, -3000~3000)
    double m_positionParameter;     // 位置模式参数值 (度, -360~360)
};

#endif // MOTOR_MODE_CONTROL_MANAGER_H
