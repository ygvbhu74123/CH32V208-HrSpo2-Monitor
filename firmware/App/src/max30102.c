#include "max30102.h"
#include "bsp_conf.h"

/* ============================================================
 * MAX30102 驱动
 * - I2C 7位地址 0x57；bsp_i2c_* 内部负责左移补 R/W 位
 * - FIFO 每样本 6 字节：RED[23:16] RED[15:8] RED[7:0] IR[23:16] IR[15:8] IR[7:0]
 * - 本驱动不使用 INT 引脚，轮询 FIFO_WR_PTR/FIFO_RD_PTR
 * ============================================================ */

/* 1Hz 诊断快照（由 app_tasks.c 通过串口输出） */
volatile uint8_t  g_m30102_pid      = 0;
volatile uint8_t  g_m30102_mode     = 0;
volatile uint8_t  g_m30102_spo2_cfg = 0;
volatile uint8_t  g_m30102_wr       = 0;
volatile uint8_t  g_m30102_rd       = 0;
volatile uint8_t  g_m30102_ovf      = 0;
volatile uint8_t  g_m30102_depth    = 0;
volatile uint16_t g_m30102_i2c_err  = 0;
volatile uint32_t g_m30102_samples  = 0;
volatile uint32_t g_m30102_last_red = 0;
volatile uint32_t g_m30102_last_ir  = 0;
volatile uint8_t  g_m30102_led_pa   = MAX30102_LED_CURRENT;

static inline int m_write(uint8_t reg, uint8_t val)
{
    return bsp_i2c_write_reg(BSP_MAX30102_I2C_ADDR, reg, val);
}

static inline int m_read(uint8_t reg, uint8_t *val)
{
    return bsp_i2c_read_regs(BSP_MAX30102_I2C_ADDR, reg, val, 1);
}

int max30102_read_part_id(void)
{
    uint8_t id = 0;
    if (m_read(MAX30102_REG_PART_ID, &id) != 0) return -1;
    g_m30102_pid = id;
    return id;   /* 正常应为 0x15 */
}

int max30102_soft_reset(void)
{
    /* 与官方 STM32 例程一致：向 MODE_CONFIG 连写两次 0x40 (RESET 位) */
    if (m_write(MAX30102_REG_MODE_CONFIG, MAX30102_MODE_RESET) != 0) return -1;
    if (m_write(MAX30102_REG_MODE_CONFIG, MAX30102_MODE_RESET) != 0) return -1;
    bsp_delay_ms(10);   /* 复位完成 + 内部 32.768kHz 振荡器起振 */
    return 0;
}

int max30102_clear_fifo(void)
{
    if (m_write(MAX30102_REG_FIFO_WR_PTR, 0x00) != 0) return -1;
    if (m_write(MAX30102_REG_OVF_COUNTER, 0x00) != 0) return -1;
    if (m_write(MAX30102_REG_FIFO_RD_PTR, 0x00) != 0) return -1;
    return 0;
}

void max30102_set_led_current(uint8_t red_code, uint8_t ir_code)
{
    (void)m_write(MAX30102_REG_LED1_PA, red_code);
    (void)m_write(MAX30102_REG_LED2_PA, ir_code);
    g_m30102_led_pa = red_code;
}

/* 自动增益：按 DC 光强缓慢调整 LED 电流，避免 18bit ADC 饱和(262143)或信号过弱。
 * 每秒调用一次、每次只调 4 档(0.8mA)，不会造成波形突变。 */
void max30102_auto_gain(uint32_t red, uint32_t ir)
{
    uint32_t dc = red > ir ? red : ir;
    uint8_t cur = g_m30102_led_pa;
    uint8_t next = cur;

    if (dc >= 180000U) {                 /* 接近满量程 262143，降 LED 电流 */
        if (cur > 0x10) {
            next = (uint8_t)(cur - 4);
            if (next < 0x10) next = 0x10;
        }
    } else if (dc <= 6000U && dc > 0U) { /* 信号偏弱，升 LED 电流 */
        if (cur < 0x50) {
            next = (uint8_t)(cur + 4);
            if (next > 0x50) next = 0x50;
        }
    }
    if (next != cur) max30102_set_led_current(next, next);
}

int max30102_set_mode(uint8_t mode)
{
    uint8_t v = 0;
    if (m_read(MAX30102_REG_MODE_CONFIG, &v) != 0) return -1;
    v &= 0xF8;              /* 清 MODE[2:0]，保留 ADC_RGE 等其它位 */
    if (mode) v |= MAX30102_MODE_SPO2;
    else      v |= MAX30102_MODE_SHDN;
    return m_write(MAX30102_REG_MODE_CONFIG, v);
}

/* 按 datasheet 顺序完整配置：SHDN=1 下配完所有寄存器，最后启动转换 */
static int max30102_setup(void)
{
    int id = -1, i;

    bsp_i2c_recover();
    if (max30102_soft_reset() != 0) return -1;

    for (i = 0; i < 5; ++i) {
        id = max30102_read_part_id();
        if (id == MAX30102_PART_ID_EXPECT) break;
        g_m30102_i2c_err++;
        bsp_delay_ms(5);
    }
    if (id != MAX30102_PART_ID_EXPECT) return -2;

    /* 先进入 shutdown，配置期间采样状态机保持停止 */
    if (m_write(MAX30102_REG_MODE_CONFIG, MAX30102_MODE_SHDN) != 0) return -3;
    bsp_delay_ms(2);

    max30102_clear_fifo();

    /* FIFO_CONFIG=0x1F: SMP_AVE=1, ROLLOVER_EN=1(满时覆盖不卡死), A_FULL=17 */
    if (m_write(MAX30102_REG_FIFO_CONFIG, 0x1F) != 0) return -4;
    /* SPO2_CONFIG=0x27: ADC 4096nA + 100Hz + 411us(18bit)，避免高灵敏度下 ADC 饱和 */
    if (m_write(MAX30102_REG_SPO2_CONFIG, MAX30102_CFG_SPO2) != 0) return -5;
    /* LED 电流 0x24 (~7.2mA)，由自动增益按实际 DC 微调 */
    max30102_set_led_current(MAX30102_LED_CURRENT, MAX30102_LED_CURRENT);
    (void)m_write(MAX30102_REG_PILOT_PA, 0x7F);

    /* 本工程轮询 FIFO，INT 引脚不接；仍清中断标志 */
    (void)m_write(MAX30102_REG_INT_ENABLE_1, 0x00);
    (void)m_write(MAX30102_REG_INT_ENABLE_2, 0x00);
    {
        uint8_t dummy;
        (void)m_read(MAX30102_REG_INT_STATUS_1, &dummy);
    }

    /* 最后一步：退出 shutdown，启动 SpO2 双波长采样 */
    if (m_write(MAX30102_REG_MODE_CONFIG, MAX30102_MODE_SPO2) != 0) return -6;
    bsp_delay_ms(5);
    return 0;
}

int max30102_init(void)
{
    int rc = max30102_setup();
    if (rc == 0) {
        /* 启动自检：100Hz 下等 150ms，WR_PTR 应至少增长到 ~15 */
        uint8_t wr = 0;
        bsp_delay_ms(150);
        if (m_read(MAX30102_REG_FIFO_WR_PTR, &wr) == 0) g_m30102_wr = wr;
        if (g_m30102_wr == 0) rc = max30102_setup();
    }
    max30102_diag_regs();
    return rc;
}

void max30102_diag_regs(void)
{
    uint8_t v;
    if (m_read(MAX30102_REG_MODE_CONFIG, &v) == 0)   g_m30102_mode = v;
    if (m_read(MAX30102_REG_SPO2_CONFIG, &v) == 0)   g_m30102_spo2_cfg = v;
    if (m_read(MAX30102_REG_FIFO_WR_PTR, &v) == 0)   g_m30102_wr = v;
    if (m_read(MAX30102_REG_FIFO_RD_PTR, &v) == 0)   g_m30102_rd = v;
    if (m_read(MAX30102_REG_OVF_COUNTER, &v) == 0)   g_m30102_ovf = v;
    if (m_read(MAX30102_REG_PART_ID, &v) == 0)       g_m30102_pid = v;
}

int max30102_get_fifo_count(void)
{
    uint8_t wr = 0, rd = 0;
    if (m_read(MAX30102_REG_FIFO_WR_PTR, &wr) != 0) { g_m30102_i2c_err++; return -1; }
    if (m_read(MAX30102_REG_FIFO_RD_PTR, &rd) != 0) { g_m30102_i2c_err++; return -1; }
    g_m30102_wr = wr;
    g_m30102_rd = rd;
    int n = (int)wr - (int)rd;
    if (n < 0) n += 32;      /* FIFO 深度 32，回卷 */
    if (n > 32) n = 0;
    g_m30102_depth = (uint8_t)n;
    return n;
}

int max30102_read_fifo(max30102_sample_t *samples, int max_count)
{
    int n = max30102_get_fifo_count();
    if (n <= 0) return 0;
    if (n > max_count) n = max_count;
    if (n > 32) n = 32;

    /* 一次连续读 n×6 字节：读 FIFO_DATA 时寄存器地址不递增，
     * 但 FIFO_RD_PTR 会随每个样本自动前进 */
    uint8_t raw[32 * 6];
    if (bsp_i2c_read_regs(BSP_MAX30102_I2C_ADDR, MAX30102_REG_FIFO_DATA,
                          raw, (uint16_t)(n * 6)) != 0) {
        g_m30102_i2c_err++;
        return -1;
    }
    for (int i = 0; i < n; ++i) {
        const uint8_t *p = raw + (i * 6);
        samples[i].red = ((((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2])) & 0x03FFFFU;
        samples[i].ir  = ((((uint32_t)p[3] << 16) | ((uint32_t)p[4] << 8) | p[5])) & 0x03FFFFU;
    }
    g_m30102_samples  += (uint32_t)n;
    g_m30102_last_red  = samples[n - 1].red;
    g_m30102_last_ir   = samples[n - 1].ir;
    return n;
}
