#include "serial_transport.h"
#include <QSerialPort>

QSerialPortTransport::QSerialPortTransport(QObject *parent)
    : SerialTransport(parent)
    , m_serialPort(new QSerialPort(this))
{
    connect(m_serialPort, &QSerialPort::readyRead, this, [this]() {
        const QByteArray data = m_serialPort->readAll();
        if (!data.isEmpty()) {
            emit dataReceived(data);
        }
    });
    connect(m_serialPort, QOverload<QSerialPort::SerialPortError>::of(&QSerialPort::errorOccurred),
            this, [this](QSerialPort::SerialPortError error) {
        if (error == QSerialPort::NoError) {
            return;
        }
        const QString message = m_serialPort->errorString();
        if (error == QSerialPort::ResourceError) {
            // 设备被拔出 / 端口失效：关闭端口并通知上层断开
            m_serialPort->close();
        }
        emit errorOccurred(message);
    });
}

QSerialPortTransport::~QSerialPortTransport()
{
    if (m_serialPort->isOpen()) {
        m_serialPort->close();
    }
}

bool QSerialPortTransport::open(const QString &portName, int baudRate)
{
    if (m_serialPort->isOpen()) {
        m_serialPort->close();
    }
    m_serialPort->setPortName(portName);
    m_serialPort->setBaudRate(baudRate);
    m_serialPort->setDataBits(QSerialPort::Data8);
    m_serialPort->setParity(QSerialPort::NoParity);
    m_serialPort->setStopBits(QSerialPort::OneStop);
    m_serialPort->setFlowControl(QSerialPort::NoFlowControl);
    return m_serialPort->open(QIODevice::ReadWrite);
}

void QSerialPortTransport::close()
{
    if (m_serialPort->isOpen()) {
        m_serialPort->close();
    }
}

bool QSerialPortTransport::isOpen() const
{
    return m_serialPort->isOpen();
}

qint64 QSerialPortTransport::write(const QByteArray &data)
{
    return m_serialPort->write(data);
}

bool QSerialPortTransport::flush()
{
    return m_serialPort->flush();
}

QString QSerialPortTransport::portName() const
{
    return m_serialPort->portName();
}

QString QSerialPortTransport::errorString() const
{
    return m_serialPort->errorString();
}
