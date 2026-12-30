#include "serialmanager.h"
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QDebug>

static const int ACK_TIMEOUT_MS = 800;
static const int MAX_RETRIES = 3;
static const int RECONNECT_MS = 2000;

SerialManager::SerialManager(QObject *parent)
    : QObject(parent)
{
    m_port = new QSerialPort(this);
    m_reconnectTimer = new QTimer(this);
    m_ackTimer = new QTimer(this);
    m_ackTimer->setSingleShot(true);
    m_ackTimer->setInterval(ACK_TIMEOUT_MS);

    connect(m_port, &QSerialPort::readyRead, this, &SerialManager::onReadyRead);
    connect(m_reconnectTimer, &QTimer::timeout, this, &SerialManager::onReconnectTimer);
    connect(m_ackTimer, &QTimer::timeout, this, &SerialManager::onAckTimer);
}

SerialManager::~SerialManager()
{
    closePort();
}

bool SerialManager::isConnected() const
{
    return m_port && m_port->isOpen();
}

bool SerialManager::openPort(const QString &name)
{
    if (name.isEmpty()) return false;
    m_portName = name;
    m_manualClosed = false;

    if (m_port->isOpen()) m_port->close();
    m_port->setPortName(name);
    m_port->setBaudRate(115200);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);
    m_port->setFlowControl(QSerialPort::NoFlowControl);

    bool ok = m_port->open(QIODevice::ReadWrite);
    m_parser.reset();
    m_rxBuffer.clear();
    m_lastRxSeq = 0xFFFF;   /* 重连后重置上传帧去重序号 */

    if (ok) {
        m_reconnectTimer->stop();
        emit logMessage(QString("串口已连接: %1 @115200 8N1").arg(name));
    } else {
        m_reconnectTimer->start(RECONNECT_MS);
        emit logMessage(QString("串口打开失败: %1 (%2)，将在 %3ms 后重试")
                        .arg(name, m_port->errorString()).arg(RECONNECT_MS));
    }
    emit connectionChanged(ok);
    return ok;
}

void SerialManager::closePort()
{
    m_manualClosed = true;
    m_reconnectTimer->stop();
    m_ackTimer->stop();
    if (m_port && m_port->isOpen()) m_port->close();
    emit connectionChanged(false);
}

quint16 SerialManager::send(quint8 cmd, const QByteArray &payload)
{
    if (!isConnected()) return 0;
    quint16 seq = m_txSeq++;
    if (m_txSeq == 0) m_txSeq = 1;
    QByteArray frame = HostProto::buildFrame(cmd, seq, payload);
    m_port->write(frame);
    m_port->flush();

    Pending p;
    p.cmd = cmd;
    p.payload = payload;
    p.retries = 0;
    m_pending.insert(seq, p);
    if (!m_ackTimer->isActive()) m_ackTimer->start();

    QString detail;
    if (cmd == 0x0a && payload.size() >= 2) {   /* 采集/上传控制：把开关值直接打出来便于排查 */
        detail = QString(" (upload=%1 acq=%2)")
                 .arg(quint8(payload.at(0))).arg(quint8(payload.at(1)));
    }
    emit logMessage(QString("TX seq=%1 cmd=0x%2 len=%3%4")
                    .arg(seq).arg(cmd, 2, 16, QChar('0')).arg(frame.size()).arg(detail));
    return seq;
}

void SerialManager::onReadyRead()
{
    if (!m_port) return;
    m_rxBuffer.append(m_port->readAll());
    while (!m_rxBuffer.isEmpty()) {
        quint8 b = quint8(m_rxBuffer.at(0));
        m_rxBuffer.remove(0, 1);
        HostProto::Frame f;
        if (!m_parser.feed(b, f)) continue;

        QString detail;
        if (f.cmd == 0x03) {   /* 结果帧：直接显示解析出的 HR/SpO2/PI/质量/有效位，便于定位 */
            HostProto::ResultData r;
            if (HostProto::parseResult(f.payload, r)) {
                detail = QString(" [HR=%1 SP=%2 PI=%3 Q=%4 V=%5]")
                         .arg(double(r.hr), 0, 'f', 1)
                         .arg(double(r.spo2), 0, 'f', 1)
                         .arg(double(r.pi), 0, 'f', 2)
                         .arg(int(r.quality))
                         .arg(int(r.valid));
            }
        } else if (f.cmd == 0x8a && f.payload.size() >= 4) {   /* 控制 ACK：传感器诊断 */
            detail = QString(" [ID=%1 OK=%2 FIFO=%3 RUN=%4]")
                     .arg(quint8(f.payload.at(0)), 2, 16, QChar('0'))
                     .arg(quint8(f.payload.at(1)))
                     .arg(quint8(f.payload.at(2)))
                     .arg(quint8(f.payload.at(3)));
        }
        emit logMessage(QString("RX seq=%1 cmd=0x%2 len=%3%4")
                        .arg(f.seq).arg(f.cmd, 2, 16, QChar('0')).arg(f.payload.size()).arg(detail));

        if (HostProto::isAck(f.cmd)) {
            quint8 origin = HostProto::ackToCmd(f.cmd);
            auto it = m_pending.find(f.seq);
            if (it != m_pending.end()) {
                m_pending.remove(it.key());
                emit ackReceived(origin, f.payload, false);
                if (m_pending.isEmpty()) m_ackTimer->stop();
            } else {
                emit ackReceived(origin, f.payload, false);   /* 未匹配的 ACK 也上报 */
            }
        } else {
            if (f.seq == m_lastRxSeq) continue;   /* 上传帧 SEQ 去重（ACK 不参与） */
            m_lastRxSeq = f.seq;
            emit frameReceived(f);
        }
    }
}

void SerialManager::onReconnectTimer()
{
    if (m_manualClosed || m_portName.isEmpty()) return;
    if (!m_port->isOpen()) openPort(m_portName);
}

void SerialManager::onAckTimer()
{
    if (m_pending.isEmpty()) { m_ackTimer->stop(); return; }
    QList<quint16> timedOut;
    for (auto it = m_pending.begin(); it != m_pending.end(); ++it) {
        if (it->retries >= MAX_RETRIES) {
            timedOut.append(it.key());
            continue;
        }
        ++it->retries;
        QByteArray frame = HostProto::buildFrame(it->cmd, it.key(), it->payload);
        if (isConnected()) m_port->write(frame);
        emit logMessage(QString("ACK 超时重发 seq=%1 第 %2 次").arg(it.key()).arg(it->retries));
    }
    for (quint16 seq : timedOut) {
        Pending p = m_pending.take(seq);
        emit ackReceived(p.cmd, QByteArray(), true);
    }
    if (m_pending.isEmpty()) m_ackTimer->stop();
}
