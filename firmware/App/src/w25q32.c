#include "w25q32.h"
#include "bsp_conf.h"
#include "app_protocol.h"     /* 复用 proto_crc16，保持 CRC 口径一致 */
#include <string.h>

/* ============================================================
 * W25Q32 底层 + SPI Flash 模拟 EEPROM
 * 注意：调用方必须持有 bsp_spi_lock()（LCD 与 Flash 各自独立 SPI，仍保留锁）
 * ============================================================ */

#define CMD_WRITE_ENABLE   0x06
#define CMD_READ_SR        0x05
#define CMD_READ_DATA      0x03
#define CMD_PAGE_PROGRAM   0x02
#define CMD_SECTOR_ERASE   0x20
#define CMD_JEDEC_ID       0x9F

#define SR_BUSY            0x01

#define CFG_MAGIC_0  0x43   /* 'C' */
#define CFG_MAGIC_1  0x46   /* 'F' */
#define CFG_MAGIC_2  0x47   /* 'G' */
#define CFG_MAGIC_3  0x31   /* '1' */
#define EVT_MAGIC_0  0xA5
#define EVT_MAGIC_1  0x5A

static void put_u16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }
static void put_u32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = v >> 24; }
static uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get_u32(const uint8_t *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

static void flash_write_enable(void)
{
    bsp_spi_cs_low(0);
    bsp_spi_xfer_byte(CMD_WRITE_ENABLE);
    bsp_spi_cs_high(0);
}

static int flash_wait_busy(uint32_t timeout_ms)
{
    uint32_t t0 = bsp_millis();
    for (;;) {
        bsp_spi_cs_low(0);
        bsp_spi_xfer_byte(CMD_READ_SR);
        uint8_t sr = bsp_spi_xfer_byte(0xFF);
        bsp_spi_cs_high(0);
        if ((sr & SR_BUSY) == 0) return 0;
        if (bsp_millis() - t0 > timeout_ms) return -1;
        bsp_delay_ms(1);
    }
}

uint32_t w25q32_read_id(void)
{
    uint8_t id[3] = {0};
    bsp_spi_cs_low(0);
    bsp_spi_xfer_byte(CMD_JEDEC_ID);
    id[0] = bsp_spi_xfer_byte(0xFF);
    id[1] = bsp_spi_xfer_byte(0xFF);
    id[2] = bsp_spi_xfer_byte(0xFF);
    bsp_spi_cs_high(0);
    return ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];
}

int w25q32_init(void)
{
    bsp_spi_init();
    uint32_t id = w25q32_read_id();
    return (id == W25Q32_ID_EXPECT) ? 0 : -1;   /* 读不到 EF4016 先查 PB13/PB14/PB15 */
}

int w25q32_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    bsp_spi_cs_low(0);
    bsp_spi_xfer_byte(CMD_READ_DATA);
    bsp_spi_xfer_byte((addr >> 16) & 0xFF);
    bsp_spi_xfer_byte((addr >> 8)  & 0xFF);
    bsp_spi_xfer_byte(addr & 0xFF);
    for (uint32_t i = 0; i < len; i++) buf[i] = bsp_spi_xfer_byte(0xFF);
    bsp_spi_cs_high(0);
    return 0;
}

int w25q32_program_page(uint32_t addr, const uint8_t *buf, uint32_t len)
{
    if (len == 0 || len > W25Q32_PAGE_SIZE) return -1;
    flash_write_enable();
    bsp_spi_cs_low(0);
    bsp_spi_xfer_byte(CMD_PAGE_PROGRAM);
    bsp_spi_xfer_byte((addr >> 16) & 0xFF);
    bsp_spi_xfer_byte((addr >> 8)  & 0xFF);
    bsp_spi_xfer_byte(addr & 0xFF);
    for (uint32_t i = 0; i < len; i++) bsp_spi_xfer_byte(buf[i]);
    bsp_spi_cs_high(0);
    return flash_wait_busy(1000);
}

int w25q32_erase_sector(uint32_t addr)
{
    addr &= ~(W25Q32_SECTOR_SIZE - 1);
    flash_write_enable();
    bsp_spi_cs_low(0);
    bsp_spi_xfer_byte(CMD_SECTOR_ERASE);
    bsp_spi_xfer_byte((addr >> 16) & 0xFF);
    bsp_spi_xfer_byte((addr >> 8)  & 0xFF);
    bsp_spi_xfer_byte(addr & 0xFF);
    bsp_spi_cs_high(0);
    return flash_wait_busy(1000);
}

/* ============================================================
 * 配置 A/B 双备份：magic + seq + payload + CRC16
 * ============================================================ */

static int      s_cfg_slot   = 0;      /* 当前有效槽：0=A 1=B */
static uint32_t s_cfg_seq    = 0;

static int cfg_record_valid(const uint8_t *r)
{
    if (!(r[0] == CFG_MAGIC_0 && r[1] == CFG_MAGIC_1 &&
          r[2] == CFG_MAGIC_2 && r[3] == CFG_MAGIC_3)) return 0;
    return proto_crc16(r, 12) == get_u16(&r[12]);
}

static void cfg_record_build(uint8_t *r, uint32_t seq, const flash_config_t *cfg)
{
    memset(r, 0xFF, FLASH_EVENT_REC_SIZE);
    r[0] = CFG_MAGIC_0; r[1] = CFG_MAGIC_1; r[2] = CFG_MAGIC_2; r[3] = CFG_MAGIC_3;
    put_u32(&r[4], seq);
    put_u16(&r[8], cfg->hr_high);
    r[10] = cfg->spo2_low;
    put_u16(&r[12], proto_crc16(r, 12));
}

int flash_config_load(flash_config_t *cfg)
{
    static const uint32_t addr[2] = {FLASH_CFG_A_ADDR, FLASH_CFG_B_ADDR};
    uint8_t r[FLASH_EVENT_REC_SIZE];
    uint32_t best_seq = 0;
    int best = -1;

    for (int i = 0; i < 2; i++) {
        w25q32_read(addr[i], r, FLASH_EVENT_REC_SIZE);
        if (cfg_record_valid(r)) {
            uint32_t seq = get_u32(&r[4]);
            if (best < 0 || seq > best_seq) { best = i; best_seq = seq; }
        }
    }

    if (best < 0) {                 /* 两槽都无效：恢复默认 */
        cfg->hr_high = 120;
        cfg->spo2_low = 94;
        s_cfg_slot = 0;
        s_cfg_seq = 0;
        return -1;
    }

    w25q32_read(addr[best], r, FLASH_EVENT_REC_SIZE);
    cfg->hr_high  = get_u16(&r[8]);
    cfg->spo2_low = r[10];
    s_cfg_slot = best;
    s_cfg_seq  = best_seq;
    return 0;
}

int flash_config_save(const flash_config_t *cfg)
{
    static const uint32_t addr[2] = {FLASH_CFG_A_ADDR, FLASH_CFG_B_ADDR};
    uint8_t r[FLASH_EVENT_REC_SIZE];
    int target = 1 - s_cfg_slot;      /* 写到另一槽，实现磨损均衡 */
    uint32_t seq = s_cfg_seq + 1;

    cfg_record_build(r, seq, cfg);
    if (w25q32_erase_sector(addr[target]) != 0) return -1;
    if (w25q32_program_page(addr[target], r, FLASH_EVENT_REC_SIZE) != 0) return -2;

    s_cfg_slot = target;
    s_cfg_seq  = seq;
    return 0;
}

int flash_config_reset_default(void)
{
    flash_config_t cfg = { .hr_high = 120, .spo2_low = 94 };
    return flash_config_save(&cfg);
}

/* ============================================================
 * 事件环形日志：Sector 2~129，每条 32B，满扇区换下一个并环形覆盖
 * ============================================================ */

static uint32_t s_event_next_seq = 0;
static uint32_t s_event_valid    = 0;

static int evt_record_valid(const uint8_t *r)
{
    if (!(r[0] == EVT_MAGIC_0 && r[1] == EVT_MAGIC_1)) return 0;
    return proto_crc16(r, 17) == get_u16(&r[17]);
}

static void evt_record_build(uint8_t *r, uint32_t seq, const flash_event_t *e)
{
    memset(r, 0xFF, FLASH_EVENT_REC_SIZE);
    r[0] = EVT_MAGIC_0; r[1] = EVT_MAGIC_1;
    put_u32(&r[2],  seq);
    put_u32(&r[6],  e->ts_sec);
    r[10] = e->type;
    put_u16(&r[11], e->hr_x10);
    put_u16(&r[13], e->spo2_x10);
    put_u16(&r[15], e->pi_x10);
    put_u16(&r[17], proto_crc16(r, 17));
}

static uint32_t event_slot_addr(uint32_t idx)
{
    return FLASH_EVENT_BASE + idx * FLASH_EVENT_REC_SIZE;
}

int flash_store_init(void)
{
    if (w25q32_init() != 0) return -1;   /* JEDEC ID 不对，先查 PB13/PB14/PB15 */

    s_event_next_seq = 0;
    s_event_valid = 0;

    /* 快速掉电恢复：先扫 128 个扇区首记录（4KB）定位最新扇区，
       再扫该扇区全部 128 条（4KB），避免上电全扫 512KB 造成长等待。 */
    uint8_t sector_buf[W25Q32_SECTOR_SIZE];
    uint32_t newest_sector = 0, max_seq = 0;
    int found = 0;

    for (uint32_t s = 0; s < FLASH_EVENT_SECTORS; s++) {
        uint8_t r[FLASH_EVENT_REC_SIZE];
        w25q32_read(FLASH_EVENT_BASE + s * W25Q32_SECTOR_SIZE, r, FLASH_EVENT_REC_SIZE);
        if (evt_record_valid(r)) {
            uint32_t seq = get_u32(&r[2]);
            if (!found || seq > max_seq) { found = 1; max_seq = seq; newest_sector = s; }
        }
    }
    if (found) {
        w25q32_read(FLASH_EVENT_BASE + newest_sector * W25Q32_SECTOR_SIZE,
                    sector_buf, W25Q32_SECTOR_SIZE);
        for (uint32_t k = 0; k < FLASH_EVENT_PER_SECTOR; k++) {
            const uint8_t *r = &sector_buf[k * FLASH_EVENT_REC_SIZE];
            if (evt_record_valid(r)) {
                uint32_t seq = get_u32(&r[2]);
                if (seq > max_seq) max_seq = seq;
                s_event_valid++;
            }
        }
        s_event_next_seq = max_seq + 1;
    }
    return 0;
}

int flash_event_append(const flash_event_t *e)
{
    uint32_t idx = s_event_next_seq % FLASH_EVENT_TOTAL;
    uint32_t addr = event_slot_addr(idx);
    uint8_t r[FLASH_EVENT_REC_SIZE];

    /* 每个扇区第一条记录写入前先擦除整个扇区 */
    if ((idx % FLASH_EVENT_PER_SECTOR) == 0) {
        if (w25q32_erase_sector(addr) != 0) return -1;
    }

    evt_record_build(r, s_event_next_seq, e);
    if (w25q32_program_page(addr, r, FLASH_EVENT_REC_SIZE) != 0) return -2;

    s_event_next_seq++;
    if (s_event_valid < FLASH_EVENT_TOTAL) s_event_valid++;
    return 0;
}

int flash_event_read(uint32_t phys_index, flash_event_t *out)
{
    if (phys_index >= FLASH_EVENT_TOTAL) return -1;
    uint8_t r[FLASH_EVENT_REC_SIZE];
    w25q32_read(event_slot_addr(phys_index), r, FLASH_EVENT_REC_SIZE);
    if (!evt_record_valid(r)) return -1;   /* CRC 错误：Qt 端跳过该条 */

    out->type     = r[10];
    out->ts_sec   = get_u32(&r[6]);
    out->hr_x10   = get_u16(&r[11]);
    out->spo2_x10 = get_u16(&r[13]);
    out->pi_x10   = get_u16(&r[15]);
    return 0;
}

uint32_t flash_event_valid_count(void)
{
    return s_event_valid;
}

/* 一次性全擦（阻塞数秒，仅保留给不关心 ACK 超时的场景） */
int flash_event_clear(void)
{
    for (uint32_t s = 0; s < FLASH_EVENT_SECTORS; s++) {
        if (w25q32_erase_sector(FLASH_EVENT_BASE + s * W25Q32_SECTOR_SIZE) != 0)
            return -1;
    }
    s_event_next_seq = 0;
    s_event_valid = 0;
    return 0;
}

/* 后台分扇区擦除：先回 ACK，再由 TaskStorage 每次擦 1 个扇区 */
void flash_event_clear_begin(void)
{
    s_event_next_seq = 0;
    s_event_valid = 0;
}

int flash_event_clear_sector(uint32_t sector)
{
    if (sector >= FLASH_EVENT_SECTORS) return -1;
    return w25q32_erase_sector(FLASH_EVENT_BASE + sector * W25Q32_SECTOR_SIZE);
}
