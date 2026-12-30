#ifndef __W25Q32_H
#define __W25Q32_H

#include <stdint.h>

/* ============================================================
 * W25Q32 (4MB) 分区
 * Sector 0      0x000000  配置 A
 * Sector 1      0x001000  配置 B
 * Sector 2~129  0x002000  事件环形区（128 × 4KB = 512KB，16384 条 × 32B）
 * 其余                     预留
 * ============================================================ */

#define W25Q32_SECTOR_SIZE      4096U
#define W25Q32_PAGE_SIZE        256U
#define W25Q32_TOTAL_BYTES      (4U * 1024U * 1024U)

#define FLASH_CFG_A_ADDR        0x000000U
#define FLASH_CFG_B_ADDR        0x001000U
#define FLASH_EVENT_BASE        0x002000U
#define FLASH_EVENT_SECTORS     128U
#define FLASH_EVENT_REC_SIZE    32U
#define FLASH_EVENT_PER_SECTOR  (W25Q32_SECTOR_SIZE / FLASH_EVENT_REC_SIZE)  /* 128 */
#define FLASH_EVENT_TOTAL       (FLASH_EVENT_SECTORS * FLASH_EVENT_PER_SECTOR) /* 16384 */

#define W25Q32_ID_EXPECT        0xEF4016U   /* EF=Winbond, 40=W25Qxx, 16=32Mbit */

typedef struct {
    uint16_t hr_high;     /* 心率上限，单位 bpm */
    uint8_t  spo2_low;    /* 血氧下限，单位 % */
} flash_config_t;

typedef struct {
    uint8_t  type;        /* 1=心率越限 2=血氧越限 3=开机 4=恢复默认 */
    uint32_t ts_sec;      /* Unix 秒 */
    uint16_t hr_x10;      /* 心率 ×10 */
    uint16_t spo2_x10;    /* 血氧 ×10 */
    uint16_t pi_x10;      /* PI ×100（字段名沿用上位机协议） */
} flash_event_t;

int      w25q32_init(void);
uint32_t w25q32_read_id(void);
int      w25q32_erase_sector(uint32_t addr);
int      w25q32_read(uint32_t addr, uint8_t *buf, uint32_t len);
int      w25q32_program_page(uint32_t addr, const uint8_t *buf, uint32_t len);

/* EEPROM 模拟层 */
int      flash_store_init(void);
int      flash_config_load(flash_config_t *cfg);       /* 读 A/B 中 seq 大且 CRC 正确的 */
int      flash_config_save(const flash_config_t *cfg); /* A/B 轮换写 */
int      flash_config_reset_default(void);
int      flash_event_append(const flash_event_t *e);   /* 扇区轮换环形覆盖 */
int      flash_event_read(uint32_t phys_index, flash_event_t *out);
uint32_t flash_event_valid_count(void);
int      flash_event_clear(void);                      /* 一次性全擦（阻塞数秒） */
void     flash_event_clear_begin(void);                /* 逻辑清零，配合后台分扇区擦 */
int      flash_event_clear_sector(uint32_t sector);    /* 后台逐扇区擦除 */

#endif /* __W25Q32_H */
