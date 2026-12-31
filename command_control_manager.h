#ifndef COMMAND_CONTROL_MANAGER_H
#define COMMAND_CONTROL_MANAGER_H

#include <QObject>
#include <QByteArray>
#include <QTimer>
#include <QString>
#include "DOC/motor_protocol.h"

class SerialCommunicationManager;

/**
 * @brief 命令控制管理器 - 处理各种电机控制命令
 * 对应QML中的CommandControlModule，提供一键校准、启动、停止等功能
 */
class CommandControlManager : public QObject
{
    Q_OBJECT

public:
    ~CommandControlManager() override;

    /**
     * @brief 获取单例实例
     */
    static CommandControlManager* getInstance();

    /**
     * @brief 执行一键校准
     * @return 是否成功发送校准命令
     */
    Q_INVOKABLE bool performCalibration();

    /**
     * @brief 执行电机启动
     * @return 是否成功发送启动命令
     */
    Q_INVOKABLE bool startMotor();

    /**
     * @brief 执行电机停止
     * @return 是否成功发送停止命令
     */
    Q_INVOKABLE bool stopMotor();

    /**
     * @brief 执行快速停止（当前复用停止命令）
     * @return 是否成功发送快速停止命令
     */
    Q_INVOKABLE bool emergencyStop();

    /**
     * @brief 清除错误状态（协议暂不支持）
     * @return 是否成功发送清除错误命令
     */
    Q_INVOKABLE bool clearErrors();

    /**
     * @brief 复位系统（协议暂不支持）
     * @return 是否成功发送复位命令
     */
    Q_INVOKABLE bool resetSystem();

signals:
    /**
     * @brief 命令执行完成信号
     */
    void commandCompleted(const QString &commandName, bool success);

    /**
     * @brief 错误发生信号
     */
    void errorOccurred(const QString &error);

    /**
     * @brief 校准状态更新信号
     */
    void calibrationStatusChanged(const QString &status, const QString &color);

public slots:
    /**
     * @brief 处理电机校准应答
     */
    void onCmdMotorCalibrateReceived(uint8_t status, uint8_t state);

    /**
     * @brief 处理读数据应答（校准过程轮询 0x25 / 0x34）
     */
    void onReadDataReceived(uint8_t dataId, uint32_t dataValue);

    void onCmdMotorStartReceived(uint8_t status, uint8_t state);
    void onCmdMotorStopReceived(uint8_t status, uint8_t state);

private:
    explicit CommandControlManager(QObject *parent = nullptr);

    static CommandControlManager* m_instance;

    CommandControlManager(const CommandControlManager&) = delete;
    CommandControlManager& operator=(const CommandControlManager&) = delete;

    void finishCalibration(bool ok, const QString &status);
    bool sendStopLike(const QString &commandName);

    // 超时机制相关
    QTimer* m_calibrationTimeoutTimer;      //!< 校准命令应答超时（2 秒）
    QTimer* m_calibrationPollTimer;         //!< 校准过程轮询 0x25 状态（500 ms）
    QTimer* m_calibrationTotalTimer;        //!< 校准总超时（30 秒）
    bool m_calibrationInProgress;           //!< 校准是否正在进行中
    bool m_waitingCalibrationFlag;          //!< 已回到 IDLE，正在读 0x34 确认标志

    QString m_pendingCommandName;           //!< 等待应答的启停类命令名

private slots:
    /**
     * @brief 校准应答超时处理槽函数
     */
    void onCalibrationTimeout();
    void onCalibrationPoll();
    void onCalibrationTotalTimeout();
};

#endif // COMMAND_CONTROL_MANAGER_H
