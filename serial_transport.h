#ifndef SERIAL_TRANSPORT_H
#define SERIAL_TRANSPORT_H

#include <QObject>
#include <QByteArray>
#include <QString>

class QSerialPort;

/**
 * @brief 串口传输抽象接口
 *
 * SerialCommunicationManager 只依赖该接口，默认实现为 QSerialPortTransport。
 * 测试时可注入 MockTransport 在进程内模拟电机板串口收发。
 */
class SerialTransport : public QObject
{
    Q_OBJECT
public:
    explicit SerialTransport(QObject *parent = nullptr) : QObject(parent) {}
    ~SerialTransport() override = default;

    virtual bool open(const QString &portName, int baudRate) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual qint64 write(const QByteArray &data) = 0;
    virtual bool flush() = 0;
    virtual QString portName() const = 0;
    virtual QString errorString() const = 0;

signals:
    void dataReceived(const QByteArray &data);
    void errorOccurred(const QString &error);
};

/**
 * @brief 基于 QSerialPort 的真实串口实现
 */
class QSerialPortTransport : public SerialTransport
{
    Q_OBJECT
public:
    explicit QSerialPortTransport(QObject *parent = nullptr);
    ~QSerialPortTransport() override;

    bool open(const QString &portName, int baudRate) override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray &data) override;
    bool flush() override;
    QString portName() const override;
    QString errorString() const override;

private:
    QSerialPort *m_serialPort;
};

#endif // SERIAL_TRANSPORT_H
