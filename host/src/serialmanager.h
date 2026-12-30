#ifndef SERIALMANAGER_H
#define SERIALMANAGER_H

#include <QObject>
#include <QHash>
#include <QTimer>
#include "protocol.h"

class QSerialPort;

/* ============================================================
 * 串口管理：QSerialPort 收发 + 自动重连 + ACK 匹配/超时重发
 * ============================================================ */
class SerialManager : public QObject
{
    Q_OBJECT
public:
    explicit SerialManager(QObject *parent = nullptr);
    ~SerialManager() override;

    bool openPort(const QString &name);
    void closePort();
    bool isConnected() const;

    /* 发送命令帧，返回分配的 SEQ（0 表示串口未连接） */
    quint16 send(quint8 cmd, const QByteArray &payload = QByteArray());

signals:
    void frameReceived(const HostProto::Frame &frame);
    void ackReceived(quint8 originalCmd, const QByteArray &payload, bool timeout);
    void connectionChanged(bool connected);
    void logMessage(const QString &text);

private slots:
    void onReadyRead();
    void onReconnectTimer();
    void onAckTimer();

private:
    struct Pending {
        quint8 cmd = 0;
        QByteArray payload;
        int retries = 0;
    };

    QSerialPort *m_port = nullptr;
    QTimer *m_reconnectTimer = nullptr;
    QTimer *m_ackTimer = nullptr;
    HostProto::Parser m_parser;
    QByteArray m_rxBuffer;
    QString m_portName;
    quint16 m_txSeq = 1;
    quint16 m_lastRxSeq = 0xFFFF;
    bool m_manualClosed = false;
    QHash<quint16, Pending> m_pending;
};

#endif // SERIALMANAGER_H
