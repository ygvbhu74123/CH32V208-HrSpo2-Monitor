#include "app_protocol.h"
#include "app_tasks.h"
#include "bsp_conf.h"
#include "w25q32.h"
#include "max30102.h"
#include <string.h>

/* ============================================================
 * 串口协议：AA55 VER CMD SEQ(2) LEN(2) PAYLOAD CRC16(2)
 * CRC16-CCITT (poly 0x1021, init 0xFFFF)，覆盖 VER..PAYLOAD
 * 与 Qt 上位机 qt/protocol.cpp 严格逐字段对齐
 * ============================================================ */

static void put_u16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static void put_u32(uint8_t *p, uint32_t v)
{ p[0] = v; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = v >> 24; }
static uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get_u32(const uint8_t *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

uint16_t proto_crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    while (len--) {
        crc ^= (uint16_t)(*data++) << 8;
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

/* ---------- 收帧状态机 ---------- */
typedef enum {
    ST_HDR0, ST_HDR1, ST_VER, ST_CMD, ST_SEQ_LO, ST_SEQ_HI,
    ST_LEN_LO, ST_LEN_HI, ST_PAYLOAD, ST_CRC_LO, ST_CRC_HI
} parse_state_t;

int proto_feed_byte(uint8_t b, protocol_frame_t *out)
{
    static parse_state_t st = ST_HDR0;
    static uint8_t raw[PROTO_MAX_PAYLOAD + 8];   /* VER..PAYLOAD */
    static uint16_t idx = 0;
    static uint16_t expect_len = 0;
    static uint16_t crc_recv = 0;
    static uint8_t ver, cmd;
    static uint16_t seq;

    switch (st) {
    case ST_HDR0: if (b == PROTO_HDR0) st = ST_HDR1; break;
    case ST_HDR1: if (b == PROTO_HDR1) st = ST_VER; else st = (b == PROTO_HDR0) ? ST_HDR1 : ST_HDR0; break;
    case ST_VER:
        ver = b; raw[idx++] = b; st = ST_CMD; break;
    case ST_CMD:
        cmd = b; raw[idx++] = b; st = ST_SEQ_LO; break;
    case ST_SEQ_LO:
        seq = b; raw[idx++] = b; st = ST_SEQ_HI; break;
    case ST_SEQ_HI:
        seq |= (uint16_t)b << 8; raw[idx++] = b; st = ST_LEN_LO; break;
    case ST_LEN_LO:
        expect_len = b; raw[idx++] = b; st = ST_LEN_HI; break;
    case ST_LEN_HI:
        expect_len |= (uint16_t)b << 8;
        raw[idx++] = b;
        if (expect_len > PROTO_MAX_PAYLOAD) { st = ST_HDR0; idx = 0; return 0; }
        st = expect_len ? ST_PAYLOAD : ST_CRC_LO;
        break;
    case ST_PAYLOAD:
        raw[idx++] = b;
        if (idx >= 6 + expect_len) st = ST_CRC_LO;   /* VER1+CMD1+SEQ2+LEN2 = 6 */
        break;
    case ST_CRC_LO:
        crc_recv = b; st = ST_CRC_HI; break;
    case ST_CRC_HI:
        crc_recv |= (uint16_t)b << 8;
        if (proto_crc16(raw, idx) == crc_recv) {
            out->ver = ver;
            out->cmd = cmd;
            out->seq = seq;
            out->len = expect_len;
            memcpy(out->payload, &raw[6], expect_len);
            st = ST_HDR0; idx = 0;
            return 1;                 /* CRC 通过，产出完整帧 */
        }
        st = ST_HDR0; idx = 0;        /* CRC 错误：丢弃整帧 */
        break;
    }
    return 0;
}

/* ---------- 组帧 ---------- */
int proto_build_frame(uint8_t cmd, uint16_t seq, const uint8_t *payload,
                      uint16_t len, uint8_t *out, int out_size)
{
    if (len > PROTO_MAX_PAYLOAD || out_size < (int)len + 12) return -1;
    int p = 0;
    out[p++] = PROTO_HDR0;
    out[p++] = PROTO_HDR1;
    uint8_t *crc_start = &out[p];
    out[p++] = PROTO_VER;
    out[p++] = cmd;
    put_u16(&out[p], seq); p += 2;
    put_u16(&out[p], len); p += 2;
    if (len && payload) { memcpy(&out[p], payload, len); p += len; }
    put_u16(&out[p], proto_crc16(crc_start, (uint16_t)(p - (crc_start - out)))); p += 2;
    return p;
}

int proto_build_ppg(const sensor_sample_t *s, int n, uint16_t seq,
                    uint8_t *out, int out_size)
{
    uint8_t payload[PROTO_MAX_PAYLOAD];
    if (n <= 0 || n > 10) return -1;
    int p = 0;
    put_u32(&payload[p], s[0].ts_ms); p += 4;   /* 批次起始时间 */
    payload[p++] = (uint8_t)n;
    for (int i = 0; i < n; i++) {
        put_u32(&payload[p], s[i].red); p += 4;
        put_u32(&payload[p], s[i].ir);  p += 4;
    }
    return proto_build_frame(CMD_PPGBatch, seq, payload, (uint16_t)p, out, out_size);
}

int proto_build_result(const result_msg_t *r, uint16_t seq,
                       uint8_t *out, int out_size)
{
    uint8_t payload[32];
    int p = 0;
    put_u32(&payload[p], r->ts_ms); p += 4;
    memcpy(&payload[p], &r->hr,    sizeof(float)); p += 4;
    memcpy(&payload[p], &r->spo2,  sizeof(float)); p += 4;
    memcpy(&payload[p], &r->pi,    sizeof(float)); p += 4;
    payload[p++] = r->quality;
    payload[p++] = r->valid;
    return proto_build_frame(CMD_RESULT, seq, payload, (uint16_t)p, out, out_size);
}

/* ---------- 命令处理 ---------- */
static void send_ack(uint8_t cmd, uint16_t seq, const uint8_t *payload, uint16_t len)
{
    static uint8_t ack[PROTO_MAX_PAYLOAD + 16];
    int n = proto_build_frame((uint8_t)(cmd | CMD_ACK_FLAG), seq, payload, len,
                              ack, sizeof(ack));
    if (n > 0) (void)app_uart_tx(ack, (uint16_t)n);
}

void proto_handle_frame(const protocol_frame_t *f)
{
    static uint16_t last_seq = 0xFFFF;
    if (f->seq == last_seq) return;      /* SEQ 去重（重发帧） */
    last_seq = f->seq;

    switch (f->cmd) {
    case CMD_TIME_SYNC: {
        if (f->len >= 4) {
            g_mcu_epoch_s = get_u32(f->payload);
            g_sync_millis = bsp_millis();   /* 记录对时基准，供 LCD 时钟与事件时间戳走时 */
            uint8_t echo[4];
            put_u32(echo, g_mcu_epoch_s);
            send_ack(f->cmd, f->seq, echo, 4);   /* 回读当前时间供 Qt 算偏差 */
        }
        break;
    }
    case CMD_WRITE_CFG: {
        if (f->len >= 3) {
            g_hr_high  = get_u16(&f->payload[0]);
            g_spo2_low = f->payload[2];
            flash_config_t cfg = { .hr_high = g_hr_high, .spo2_low = g_spo2_low };
            bsp_spi_lock();
            (void)flash_config_save(&cfg);
            bsp_spi_unlock();
        }
        uint8_t echo[3];
        put_u16(echo, g_hr_high);
        echo[2] = g_spo2_low;
        send_ack(f->cmd, f->seq, echo, 3);   /* 回读实际配置供 Qt 存快照 */
        break;
    }
    case CMD_READ_CFG: {
        uint8_t p[3];
        put_u16(p, g_hr_high);
        p[2] = g_spo2_low;
        send_ack(f->cmd, f->seq, p, 3);
        break;
    }
    case CMD_READ_STORAGE: {
        /* payload: page(2) + count(1)，每条事件 12B，最多 8 条/页 */
        if (f->len >= 3) {
            uint16_t page = get_u16(&f->payload[0]);
            uint8_t want = f->payload[2];
            if (want > 8) want = 8;
            uint8_t p[96];
            int len = 0;
            for (uint8_t i = 0; i < want; i++) {
                uint32_t idx = (uint32_t)page * 8 + i;
                flash_event_t e;
                bsp_spi_lock();
                int rc = flash_event_read(idx, &e);
                bsp_spi_unlock();
                if (rc != 0) break;
                put_u32(&p[len], e.ts_sec);      len += 4;
                p[len++] = e.type;
                put_u16(&p[len], e.hr_x10);      len += 2;
                put_u16(&p[len], e.spo2_x10);    len += 2;
                put_u16(&p[len], e.pi_x10);      len += 2;
                p[len++] = 0;   /* 保留字节：每条事件固定 12B，与 Qt parseEvents 对齐 */
            }
            send_ack(f->cmd, f->seq, p, (uint16_t)len);
        }
        break;
    }
    case CMD_CLEAR_EVENTS: {
        /* 先回 ACK，再由 TaskStorage 后台逐扇区擦除，避免 Qt 800ms 超时 */
        app_start_bg_clear();
        send_ack(f->cmd, f->seq, NULL, 0);
        break;
    }
    case CMD_RESET_DEFAULT: {
        bsp_spi_lock();
        (void)flash_config_reset_default();
        bsp_spi_unlock();
        g_hr_high = 120; g_spo2_low = 94;
        send_ack(f->cmd, f->seq, NULL, 0);
        break;
    }
    case CMD_CONTROL: {
        if (f->len >= 1) {
            g_upload_enabled = f->payload[0] ? 1 : 0;
            g_acq_running    = (f->len >= 2 && f->payload[1] == 0) ? 0 : 1;
        }
        /* ACK 顺带回传传感器诊断：[PART_ID, INIT_OK, FIFO_COUNT, ACQ_RUN]，
           Qt 日志直接显示 [ID=.. OK=.. FIFO=.. RUN=..]，无需额外明文输出 */
        uint8_t p[4];
        p[0] = g_m30102_pid;
        p[1] = (uint8_t)app_sensor_ok();
        p[2] = (uint8_t)(g_m30102_depth < 32U ? g_m30102_depth : 32U);
        p[3] = (uint8_t)(g_acq_running ? 1 : 0);
        send_ack(f->cmd, f->seq, p, sizeof(p));
        break;
    }
    case CMD_DEV_INFO: {
        const char info[] = "CH32V208-HR-SPO2 V1.0";
        send_ack(f->cmd, f->seq, (const uint8_t *)info, sizeof(info) - 1);
        break;
    }
    default:
        send_ack(f->cmd, f->seq, NULL, 0);   /* 未知命令也回 ACK，便于调试 */
        break;
    }
}
