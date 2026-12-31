#ifndef SERIAL_COMMUNICATION_MANAGER_H
#define SERIAL_COMMUNICATION_MANAGER_H

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QDateTime>
#include <QDebug>
#include <QHash>
#include <QList>
#include <QByteArray>

// 包含电机协议头文件和环形缓冲区
#include "ringbuf.h"
#include "serial_transport.h"
extern "C" {
#include "DOC/motor_protocol.h"
}

class SerialCommunicationManager : public QObject
{
    Q_OBJECT

public:
    // 获取单例实例
    static SerialCommunicationManager* getInstance() {
        static SerialCommunicationManager instance;
        return &instance;
    }

    // 构造/析构（transport 为空时默认使用真实串口 QSerialPortTransport；测试可注入 MockTransport）
    explicit SerialCommunicationManager(QObject *parent = nullptr, SerialTransport *transport = nullptr);
    ~SerialCommunicationManager() override;

    // 删除拷贝构造函数和赋值运算符
    SerialCommunicationManager(const SerialCommunicationManager&) = delete;
    SerialCommunicationManager& operator=(const SerialCommunicationManager&) = delete;

    // 暴露给QML的属性
    Q_PROPERTY(bool isConnected READ isConnected NOTIFY connectionStateChanged)
    Q_PROPERTY(QStringList availablePorts READ availablePorts NOTIFY availablePortsChanged)
    Q_PROPERTY(QStringList availablePortDetails READ availablePortDetails NOTIFY availablePortDetailsChanged)
    Q_PROPERTY(QString connectionStatus READ connectionStatus NOTIFY connectionStatusChanged)
    Q_PROPERTY(QString displayData READ displayData NOTIFY displayDataChanged)
    Q_PROPERTY(bool showTx READ showTx WRITE setShowTx NOTIFY showTxChanged)
    Q_PROPERTY(bool showRx READ showRx WRITE setShowRx NOTIFY showRxChanged)
    Q_PROPERTY(bool hexDisplay READ hexDisplay WRITE setHexDisplay NOTIFY hexDisplayChanged)
    Q_PROPERTY(qint64 bytesReceived READ bytesReceived NOTIFY bytesReceivedChanged)
    Q_PROPERTY(qint64 bytesSent READ bytesSent NOTIFY bytesSentChanged)

    // Getter方法 - QML读取属性
    bool isConnected() const { return m_isConnected; }
    QStringList availablePorts() const { return m_availablePorts; }
    QStringList availablePortDetails() const { return m_availablePortDetails; }
    QString connectionStatus() const { return m_connectionStatus; }
    QString displayData() const { return m_displayData; }
    bool showTx() const { return m_showTx; }
    bool showRx() const { return m_showRx; }
    bool hexDisplay() const { return m_hexDisplay; }
    qint64 bytesReceived() const { return m_bytesReceived; }
    qint64 bytesSent() const { return m_bytesSent; }

    // 运行时替换底层传输（主要用于测试注入）
    void setTransport(SerialTransport *transport);

public slots:
    // Setter方法 - QML设置属性
    void setShowTx(bool show);
    void setShowRx(bool show);
    void setHexDisplay(bool hex);

    // QML可调用的方法
    Q_INVOKABLE bool connectPort(const QString &portName, int baudRate);
    Q_INVOKABLE void disconnectPort();
    Q_INVOKABLE bool sendData(const QString &data);
    Q_INVOKABLE void clearData();
    Q_INVOKABLE void refreshPorts();
    Q_INVOKABLE void resetByteCounters();
    Q_INVOKABLE bool pushCmd(const QByteArray &data, int cmd); // 推送命令到队列，自动添加包头包尾和校验和

    // 按协议读写单个数据 ID（供“电机变量读写”面板使用）
    Q_INVOKABLE bool requestReadData(int dataId);
    Q_INVOKABLE bool requestReadDataTyped(int dataId, const QString &type);
    Q_INVOKABLE bool requestWriteData(int dataId, double value);
    Q_INVOKABLE bool requestWriteFloat(int dataId, double value) { return requestWriteData(dataId, value); }

signals:
    // 属性变化通知
    void connectionStateChanged();
    void availablePortsChanged();
    void availablePortDetailsChanged();
    void connectionStatusChanged();
    void displayDataChanged();
    void showTxChanged();
    void showRxChanged();
    void hexDisplayChanged();
    void bytesReceivedChanged();
    void bytesSentChanged();

    // 数据更新信号
    void dataReceived(const QString &data, const QString &timestamp);
    void dataSent(const QString &data, const QString &timestamp);
    void errorOccurred(const QString &error);

    // 协议命令分发信号
    void cmdReadDataReceived(uint8_t dataId, uint32_t dataValue);
    void cmdWriteDataReceived(uint8_t dataId, uint32_t dataValue);
    void cmdMotorStartReceived(uint8_t status, uint8_t state);
    void cmdMotorStopReceived(uint8_t status, uint8_t state);
    void cmdMotorCalibrateReceived(uint8_t status, uint8_t state);
    void cmdModeSetReceived(uint8_t status, uint8_t mode);
    void cmdStatusReportReceived(int currentU_mA, int currentV_mA, int currentW_mA,
                                 int speed_rpm, int position_0p1deg);

    // 带类型解析的读写结果（QML“电机变量读写”面板使用）
    void readDataResult(int dataId, const QString &type, double value, const QString &formatted);
    void writeDataResult(int dataId, double value, const QString &formatted);

private slots:
    void onTransportData(const QByteArray &data);
    void onTransportError(const QString &error);
    void updateAvailablePorts();
    void processCmdQueue(); // 处理命令队列（主线程定时器驱动）
    void parseProtocol();   // 协议解包函数

private:
    void scanAvailablePorts();
    QString formatData(const QByteArray &data, bool isTx);
    QByteArray parseInputString(const QString &input);
    void appendToDataList(const QString &data, bool isTx);
    void updateDisplayData();
    QString byteArrayToHex(const QByteArray &data);
    void handleIncomingData(const QByteArray &data);
    void dispatchFrame(const uint8_t *frame);

    SerialTransport *m_transport;
    bool m_isConnected;
    QString m_connectionStatus;
    QStringList m_availablePorts;
    QStringList m_availablePortDetails;
    QString m_displayData;

    // 显示设置
    bool m_showTx;
    bool m_showRx;
    bool m_hexDisplay;

    // 字节计数
    qint64 m_bytesReceived;
    qint64 m_bytesSent;

    // 数据存储
    struct DataItem {
        QString data;
        QString timestamp;
        bool isTx;
    };
    QList<DataItem> m_dataList;
    static const int MAX_LINES = 1000;

    // 命令队列 - 每条命令14字节（仅主线程访问）
    QList<QByteArray> m_cmdList;
    QTimer *m_cmdTimer;
    static const int CMD_INTERVAL_MS = 10;
    static const int MAX_CMD_QUEUE = 512;

    // 等待应答的数据读取请求类型：dataId -> "auto"/"float"/"int"/"short"
    QHash<int, QString> m_pendingReadTypes;

    // 协议接收缓冲区
    ringbuf_t *m_rxRingbuf; // 接收环形缓冲区
    uint8_t m_parseBuffer[PROTOCOL_LENGTH]; // 协议解析临时缓冲区

    // 定时器
    QTimer *m_updateTimer;
};

#endif // SERIAL_COMMUNICATION_MANAGER_H
