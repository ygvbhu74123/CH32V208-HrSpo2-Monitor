#ifndef HOSTPROTOCOL_H
#define HOSTPROTOCOL_H

#include <QtGlobal>
#include <QByteArray>
#include <QVector>
#include <QObject>
#include <QMetaType>

/* ============================================================
 * Qt 上位机协议层 —— 与 mcu/src/app_protocol.c 严格对齐
 * 帧: AA 55 | VER | CMD | SEQ(2) | LEN(2) | PAYLOAD | CRC16(2)
 * CRC16-CCITT poly 0x1021 init 0xFFFF，覆盖 VER..PAYLOAD
 * ============================================================ */

namespace HostProto {

constexpr quint8 HDR0 = 0xAA;
constexpr quint8 HDR1 = 0x55;
constexpr quint8 VER  = 0x01;
constexpr int MAX_PAYLOAD = 256;

enum Command : quint8 {
    CmdDevInfo     = 0x01,
    CmdPpgBatch    = 0x02,
    CmdResult      = 0x03,
    CmdTimeSync    = 0x04,
    CmdReadCfg     = 0x05,
    CmdWriteCfg    = 0x06,
    CmdReadStorage = 0x07,
    CmdClearEvents = 0x08,
    CmdResetDefault= 0x09,
    CmdControl     = 0x0A,
    CmdAlarmEvent  = 0x0B,
    AckFlag        = 0x80
};

struct Frame {
    quint8  ver = 0;
    quint8  cmd = 0;
    quint16 seq = 0;
    QByteArray payload;
};

quint16 crc16(const QByteArray &data);
QByteArray buildFrame(quint8 cmd, quint16 seq, const QByteArray &payload);
bool isAck(quint8 cmd);
quint8 ackToCmd(quint8 ackCmd);

/* 字节流增量解析器，语义与 MCU 端 proto_feed_byte 一致 */
class Parser {
public:
    void reset();
    bool feed(quint8 b, Frame &out);
private:
    enum State { Hdr0, Hdr1, Ver, Cmd, SeqLo, SeqHi, LenLo, LenHi, Payload, CrcLo, CrcHi };
    State st = Hdr0;
    QByteArray buf;      /* VER..PAYLOAD */
    quint16 expect = 0;
    quint16 crcRecv = 0;
    quint8 ver = 0, cmd = 0;
    quint16 seq = 0;
};

/* PPG 批次：ts_ms(u32) + n(u8) + n×[red(u32), ir(u32)] */
struct PpgSample { quint32 red = 0, ir = 0; };
struct PpgBatch  { quint32 tsMs = 0; QVector<PpgSample> samples; };
bool parsePpg(const QByteArray &payload, PpgBatch &out);

/* 结果帧：ts_ms(u32) + hr(f32) + spo2(f32) + pi(f32) + quality(u8) + valid(u8) */
struct ResultData {
    quint32 tsMs = 0;
    float hr = 0, spo2 = 0, pi = 0;
    quint8 quality = 0, valid = 0;
};
bool parseResult(const QByteArray &payload, ResultData &out);

/* 配置 ACK: hr_high(u16) + spo2_low(u8) */
bool parseConfig(const QByteArray &payload, quint16 &hrHigh, quint8 &spo2Low);

/* 事件 ACK: 每 12B = ts_sec(u32) + type(u8) + hr_x10(u16) + spo2_x10(u16) + pi_x100(u16) */
struct EventRecord {
    quint32 tsSec = 0;
    quint8  type = 0;
    quint16 hrX10 = 0, spo2X10 = 0, piX100 = 0;
};
QVector<EventRecord> parseEvents(const QByteArray &payload);

} // namespace HostProto

Q_DECLARE_METATYPE(HostProto::Frame)

#endif // HOSTPROTOCOL_H
