#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include "serial_communication_manager.h"
#include "command_control_manager.h"
#include "foc_chart_manager.h"
#include "motor_mode_control_manager.h"
#include "log_manager.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // 设置应用样式为Basic，支持控件自定义
    QQuickStyle::setStyle("Basic");

    // 日志系统：先安装消息处理器，捕获后续所有 qDebug/qWarning/qCritical 输出
    LogManager *logManager = LogManager::getInstance();
    logManager->installHandler();

    // 所有模块统一使用同一组单例实例，并交给 QML 注册（不转移所有权）
    SerialCommunicationManager *serialManager = SerialCommunicationManager::getInstance();
    FOCChartManager *chartManager = FOCChartManager::getInstance();
    CommandControlManager *commandManager = CommandControlManager::getInstance();
    MotorModeControlManager *modeManager = MotorModeControlManager::getInstance();

    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "SerialCommManager", serialManager);
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "CommandControlManager", commandManager);
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "FOCChartManager", chartManager);
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "MotorModeControlManager", modeManager);
    qmlRegisterSingletonInstance("FOC_CTRL", 1, 0, "LogManager", logManager);

    // 串口接收到的数据分发给图表管理器（同一实例）
    QObject::connect(serialManager,
                     &SerialCommunicationManager::cmdReadDataReceived,
                     chartManager,
                     &FOCChartManager::onReadDataReceived);
    QObject::connect(serialManager,
                     &SerialCommunicationManager::cmdStatusReportReceived,
                     chartManager,
                     &FOCChartManager::onStatusReportReceived);

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("FOC_CTRL", "Main");

    return app.exec();
}
