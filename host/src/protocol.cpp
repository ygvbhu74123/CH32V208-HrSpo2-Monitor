#include "protocol.h"
#include <QDataStream>
#include <cstring>

namespace HostProto {

static quint32 rdU32Le(const QByteArray &p, int off)
{
    return quint32(quint8(p.at(off))) |
           (quint32(quint8(p.at(off + 1))) << 8) |
           (quint32(quint8(p.at(off + 2))) << 16) |
           (quint32(quint8(p.at(off + 3))) << 24);
}

/* 下位机按 IEEE754 小端 4 字节发送 float；不能用 QDataStream>>float：
   Qt5 默认 DoublePrecision 会把 float 当 8 字节 double 读，18B 结果帧直接 ReadPastEnd */
static float rdF32Le(const QByteArray &p, int off)
{
    const quint32 u = rdU32Le(p, off);
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

static void put16(QByteArray &b, quint16 v)
{ b.append(char(v & 0xFF)); b.append(char((v >> 8) & 0xFF)); }

quint16 crc16(const QByteArray &data)
{
    quint16 crc = 0xFFFF;
    for (int i = 0; i < data.size(); ++i) {
        crc ^= quint16(quint8(data.at(i))) << 8;
        for (int k = 0; k < 8; ++k)
            crc = (crc & 0x8000) ? quint16((crc << 1) ^ 0x1021) : quint16(crc << 1);
    }
    return crc;
}

QByteArray buildFrame(quint8 cmd, quint16 seq, const QByteArray &payload)
{
    QByteArray out;
    out.append(char(HDR0));
    out.append(char(HDR1));
    const int crcStart = out.size();
    out.append(char(VER));
    out.append(char(cmd));
    put16(out, seq);
    put16(out, quint16(qMin(payload.size(), MAX_PAYLOAD)));
    out.append(payload.left(MAX_PAYLOAD));
    put16(out, crc16(out.mid(crcStart)));
    return out;
}

bool isAck(quint8 cmd) { return (cmd & AckFlag) != 0; }
quint8 ackToCmd(quint8 ackCmd) { return quint8(ackCmd & ~AckFlag); }

void Parser::reset()
{
    st = Hdr0; buf.clear(); expect = 0; crcRecv = 0; ver = 0; cmd = 0; seq = 0;
}

bool Parser::feed(quint8 b, Frame &out)
{
    switch (st) {
    case Hdr0:
        if (b == HDR0) st = Hdr1;
        break;
    case Hdr1:
        if (b == HDR1) st = Ver;
        else st = (b == HDR0) ? Hdr1 : Hdr0;
        break;
    case Ver:
        ver = b; buf.append(char(b)); st = Cmd;
        break;
    case Cmd:
        cmd = b; buf.append(char(b)); st = SeqLo;
        break;
    case SeqLo:
        seq = b; buf.append(char(b)); st = SeqHi;
        break;
    case SeqHi:
        seq |= quint16(b) << 8; buf.append(char(b)); st = LenLo;
        break;
    case LenLo:
        expect = b; buf.append(char(b)); st = LenHi;
        break;
    case LenHi:
        expect |= quint16(b) << 8; buf.append(char(b));
        if (expect > MAX_PAYLOAD) { reset(); return false; }
        st = expect ? Payload : CrcLo;
        if (st == Payload && buf.size() >= 6 + expect) st = CrcLo;
        break;
    case Payload:
        buf.append(char(b));
        if (buf.size() >= 6 + expect) st = CrcLo;
        break;
    case CrcLo:
        crcRecv = b; st = CrcHi;
        break;
    case CrcHi:
        crcRecv |= quint16(b) << 8;
        if (crc16(buf) == crcRecv) {
            out.ver = ver; out.cmd = cmd; out.seq = seq;
            out.payload = buf.mid(6, expect);
            reset();
            return true;
        }
        reset();                      /* CRC 错丢弃整帧 */
        break;
    }
    return false;
}

bool parsePpg(const QByteArray &p, PpgBatch &out)
{
    if (p.size() < 5) return false;
    QDataStream ds(p);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds >> out.tsMs;
    quint8 n = 0;
    ds >> n;
    if (n == 0 || n > 10) return false;
    if (p.size() < 5 + int(n) * 8) return false;
    out.samples.clear();
    for (quint8 i = 0; i < n; ++i) {
        PpgSample s;
        ds >> s.red >> s.ir;
        out.samples.append(s);
    }
    return ds.status() == QDataStream::Ok;
}

bool parseResult(const QByteArray &p, ResultData &out)
{
    /* 18B: ts_ms(u32) + hr(f32) + spo2(f32) + pi(f32) + quality(u8) + valid(u8) */
    if (p.size() < 18) return false;
    out.tsMs    = rdU32Le(p, 0);
    out.hr      = rdF32Le(p, 4);
    out.spo2    = rdF32Le(p, 8);
    out.pi      = rdF32Le(p, 12);
    out.quality = quint8(p.at(16));
    out.valid   = quint8(p.at(17));
    return true;
}

bool parseConfig(const QByteArray &p, quint16 &hrHigh, quint8 &spo2Low)
{
    if (p.size() < 3) return false;
    QDataStream ds(p);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds >> hrHigh >> spo2Low;
    return ds.status() == QDataStream::Ok;
}

QVector<EventRecord> parseEvents(const QByteArray &p)
{
    QVector<EventRecord> list;
    if (p.size() < 11) return list;
    /* 每条 12B：ts(u32)+type(u8)+hr(u16)+spo2(u16)+pi(u16)+保留(1)。
       旧固件每条只发 11B，不识别会从第 2 条起整体错位成垃圾数值，这里自动兼容。 */
    const int stride = (p.size() % 12 != 0 && p.size() % 11 == 0) ? 11 : 12;
    const int n = p.size() / stride;
    const quint8 *d = reinterpret_cast<const quint8 *>(p.constData());
    for (int i = 0; i < n; ++i) {
        const quint8 *r = d + i * stride;
        EventRecord e;
        e.tsSec   = quint32(r[0]) | (quint32(r[1]) << 8) |
                    (quint32(r[2]) << 16) | (quint32(r[3]) << 24);
        e.type    = r[4];
        e.hrX10   = quint16(quint16(r[5]) | (quint16(r[6]) << 8));
        e.spo2X10 = quint16(quint16(r[7]) | (quint16(r[8]) << 8));
        e.piX100  = quint16(quint16(r[9]) | (quint16(r[10]) << 8));
        list.append(e);
    }
    return list;
}

} // namespace HostProto
