#ifndef __MAX30102_H
#define __MAX30102_H

#include <stdint.h>
#include <stdbool.h>

/* ---------- MAX30102 寄存器（已按 datasheet 核对）---------- */
#define MAX30102_REG_INT_STATUS_1   0x00
#define MAX30102_REG_INT_STATUS_2   0x01
#define MAX30102_REG_INT_ENABLE_1   0x02
#define MAX30102_REG_INT_ENABLE_2   0x03
#define MAX30102_REG_FIFO_WR_PTR    0x04
#define MAX30102_REG_OVF_COUNTER    0x05
#define MAX30102_REG_FIFO_RD_PTR    0x06
#define MAX30102_REG_FIFO_DATA      0x07
#define MAX30102_REG_FIFO_CONFIG    0x08
#define MAX30102_REG_MODE_CONFIG    0x09
#define MAX30102_REG_SPO2_CONFIG    0x0A
#define MAX30102_REG_LED1_PA        0x0C    /* Red */
#define MAX30102_REG_LED2_PA        0x0D    /* IR  */
#define MAX30102_REG_PILOT_PA       0x10    /* Proximity LED */
#define MAX30102_REG_REV_ID         0xFE
#define MAX30102_REG_PART_ID        0xFF    /* 应为 0x15 */

/* MODE_CONFIG 位定义 */
#define MAX30102_MODE_SHDN          0x80
#define MAX30102_MODE_RESET         0x40
#define MAX30102_MODE_HR_ONLY       0x02
#define MAX30102_MODE_SPO2          0x03    /* Red + IR */
#define MAX30102_MODE_MULTI_LED     0x07

/* SPO2_CONFIG 位定义 */
#define MAX30102_ADC_RGE_2048       0x00
#define MAX30102_ADC_RGE_4096       0x20
#define MAX30102_ADC_RGE_8192       0x40
#define MAX30102_ADC_RGE_16384      0x60
#define MAX30102_SR_50              0x00
#define MAX30102_SR_100             0x04
#define MAX30102_SR_200             0x08
#define MAX30102_SR_400             0x0C
#define MAX30102_PW_69              0x00
#define MAX30102_PW_118             0x01
#define MAX30102_PW_215             0x02
#define MAX30102_PW_411             0x03

/* 本工程配置：4096nA / 100Hz / 411us(18bit) = 0x27（官方经典配置）
 * 2048nA + 19.2mA 在手指压紧时会让 18bit ADC 直接饱和(262143)，波形削顶成直线；
 * 4096nA + 7.2mA 留出约 5 倍动态余量，再由自动增益按实际 DC 微调 LED 电流。 */
#define MAX30102_CFG_SPO2           (MAX30102_ADC_RGE_4096 | MAX30102_SR_100 | MAX30102_PW_411)  /* 0x27 */

#define MAX30102_LED_CURRENT        0x24    /* ~7.2mA，自动增益在此基础上微调 */
#define MAX30102_PART_ID_EXPECT     0x15

/* 1Hz 诊断快照 */
extern volatile uint8_t  g_m30102_pid;
extern volatile uint8_t  g_m30102_mode;
extern volatile uint8_t  g_m30102_spo2_cfg;
extern volatile uint8_t  g_m30102_wr;
extern volatile uint8_t  g_m30102_rd;
extern volatile uint8_t  g_m30102_ovf;
extern volatile uint8_t  g_m30102_depth;
extern volatile uint16_t g_m30102_i2c_err;
extern volatile uint32_t g_m30102_samples;
extern volatile uint32_t g_m30102_last_red;
extern volatile uint32_t g_m30102_last_ir;
extern volatile uint8_t  g_m30102_led_pa;

typedef struct {
    uint32_t red;
    uint32_t ir;
} max30102_sample_t;

int  max30102_init(void);
void max30102_diag_regs(void);
int  max30102_read_part_id(void);
int  max30102_soft_reset(void);
int  max30102_clear_fifo(void);
int  max30102_get_fifo_count(void);
int  max30102_read_fifo(max30102_sample_t *samples, int max_count);
void max30102_set_led_current(uint8_t red_ma_code, uint8_t ir_ma_code);
void max30102_auto_gain(uint32_t red, uint32_t ir);  /* 每秒调用，防 ADC 饱和/信号过弱 */
int  max30102_set_mode(uint8_t mode);   /* 0=关断, 1=SpO2测量 */

#endif /* __MAX30102_H */
