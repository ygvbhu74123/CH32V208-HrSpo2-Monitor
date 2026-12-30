#ifndef __APP_PROTOCOL_H
#define __APP_PROTOCOL_H

#include <stdint.h>

/* ============================================================
 * 串口协议帧：AA 55 | VER | CMD | SEQ(2) | LEN(2) | PAYLOAD | CRC16(2)
 * CRC16-CCITT: poly 0x1021, init 0xFFFF, 覆盖 VER..PAYLOAD
 * ============================================================ */

#define PROTO_VER           0x01
#define PROTO_HDR0          0xAA
#define PROTO_HDR1          0x55
#define PROTO_MAX_PAYLOAD   256

/* 命令字（与方案表格一致） */
#define CMD_DEV_INFO        0x01
#define CMD_PPGBatch        0x02
#define CMD_RESULT          0x03
#define CMD_TIME_SYNC       0x04
#define CMD_READ_CFG        0x05
#define CMD_WRITE_CFG       0x06
#define CMD_READ_STORAGE    0x07
#define CMD_CLEAR_EVENTS    0x08
#define CMD_RESET_DEFAULT   0x09
#define CMD_CONTROL         0x0A
#define CMD_ALARM_EVENT     0x0B
#define CMD_ACK_FLAG        0x80

typedef struct {
    uint32_t ts_ms;
    uint32_t red;
    uint32_t ir;
} sensor_sample_t;

typedef struct {
    uint32_t    ts_ms;
    float       hr;
    float       spo2;
    float       pi;
    uint8_t     quality;
    uint8_t     valid;
} result_msg_t;

typedef struct {
    uint8_t  ver;
    uint8_t  cmd;
    uint16_t seq;
    uint16_t len;
    uint8_t  payload[PROTO_MAX_PAYLOAD];
} protocol_frame_t;

uint16_t proto_crc16(const uint8_t *data, uint16_t len);

/* 字节流解析：返回 1 表示已收齐一帧 */
int  proto_feed_byte(uint8_t b, protocol_frame_t *out);

/* 组帧：返回写入 out 的字节数，<=0 表示失败 */
int  proto_build_frame(uint8_t cmd, uint16_t seq, const uint8_t *payload,
                       uint16_t len, uint8_t *out, int out_size);
int  proto_build_ppg(const sensor_sample_t *s, int n, uint16_t seq,
                     uint8_t *out, int out_size);
int  proto_build_result(const result_msg_t *r, uint16_t seq,
                        uint8_t *out, int out_size);

/* 命令处理（由 TaskComm 调用；内部负责 ACK/配置/存储/时间同步） */
void proto_handle_frame(const protocol_frame_t *f);

#endif /* __APP_PROTOCOL_H */
