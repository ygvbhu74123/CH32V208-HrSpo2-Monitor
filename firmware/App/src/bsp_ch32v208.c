#include "bsp_conf.h"
#include "debug.h"
#include "cn_font16.h"
#include <string.h>

/* ============================================================
 * CH32V208 板级驱动（WCH 官方外设库，裸机）
 *
 * 接线依据「完整接线表」：
 *   MAX30102 软件 I2C  PB6(SCL) / PB7(SDA)
 *   W25Q32   软件 SPI  PB12(CS) / PB13(SCK) / PB14(MISO) / PB15(MOSI)
 *   ST7789   硬件 SPI1 PA5(SCK) / PA7(MOSI) / PA4(CS) / PA1(DC) / PC4(RST) / PA0(BLK)
 *   USART1   PA9(TX) / PA10(RX) 115200 8N1
 *   按键     PC13 / PC0 / PC1 / PC3（低有效）
 *   LED/BUZZ PB1 / PB2（高有效）
 *
 * 注意：USART1 承载 AA55 二进制协议帧，运行时禁止 printf 到 USART1。
 * ============================================================ */

/* ---------- 1ms 系统时基（TIM2 中断每 1ms 调 bsp_tick_inc）---------- */
static volatile uint32_t s_millis = 0;

void bsp_tick_inc(void) { s_millis++; }
uint32_t bsp_millis(void) { return s_millis; }
void bsp_delay_ms(uint32_t ms) { Delay_Ms(ms); }
void bsp_delay_us(uint32_t us) { Delay_Us(us); }

static void tim2_tick_init(void)
{
    TIM_TimeBaseInitTypeDef tim;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    /* CH32V208: APB1 分频为 2 时 TIM2 时钟自动 ×2 补偿，等于 SystemCoreClock(96MHz) */
    tim.TIM_Period        = 1000 - 1;                            /* 1ms */
    tim.TIM_Prescaler     = (uint16_t)(SystemCoreClock / 1000000UL) - 1;
    tim.TIM_ClockDivision = TIM_CKD_DIV1;
    tim.TIM_CounterMode   = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM2, &tim);

    TIM_ClearITPendingBit(TIM2, TIM_IT_Update);
    TIM_ITConfig(TIM2, TIM_IT_Update, ENABLE);
    NVIC_SetPriority(TIM2_IRQn, 2);
    NVIC_EnableIRQ(TIM2_IRQn);
    TIM_Cmd(TIM2, ENABLE);
}

/* ---------- 软件 I2C（PB6=SCL, PB7=SDA）----------
 * 该实验板 PB6/PB7 未引出排针、外部上拉可能不足，读 SDA 时必须切到
 * GPIO_Mode_IPU 借 MCU 内部上拉，否则总线浮空导致全 0xFF / ACK 超时。
 */
#if BSP_I2C_USE_SW

#define SCL_H()  GPIO_SetBits(BSP_SW_I2C_SCL_PORT, BSP_SW_I2C_SCL_PIN)
#define SCL_L()  GPIO_ResetBits(BSP_SW_I2C_SCL_PORT, BSP_SW_I2C_SCL_PIN)
#define SDA_H()  GPIO_SetBits(BSP_SW_I2C_SDA_PORT, BSP_SW_I2C_SDA_PIN)
#define SDA_L()  GPIO_ResetBits(BSP_SW_I2C_SDA_PORT, BSP_SW_I2C_SDA_PIN)
#define SDA_IN() GPIO_ReadInputDataBit(BSP_SW_I2C_SDA_PORT, BSP_SW_I2C_SDA_PIN)

static void sda_out(void)
{
    GPIO_InitTypeDef gi;
    gi.GPIO_Pin   = BSP_SW_I2C_SDA_PIN;
    gi.GPIO_Mode  = GPIO_Mode_Out_OD;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BSP_SW_I2C_SDA_PORT, &gi);
}
static void sda_in(void)
{
    GPIO_InitTypeDef gi;
    gi.GPIO_Pin   = BSP_SW_I2C_SDA_PIN;
    gi.GPIO_Mode  = GPIO_Mode_IPU;      /* 内部上拉，保证释放时为高 */
    GPIO_Init(BSP_SW_I2C_SDA_PORT, &gi);
}

static void sw_i2c_init(void)
{
    GPIO_InitTypeDef gi;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB | RCC_APB2Periph_AFIO, ENABLE);
    gi.GPIO_Pin   = BSP_SW_I2C_SCL_PIN;
    gi.GPIO_Mode  = GPIO_Mode_Out_OD;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BSP_SW_I2C_SCL_PORT, &gi);
    sda_out();
    SCL_H(); SDA_H();
}

/* 总线被从机拉死时发最多 9 个 SCL 脉冲解锁 */
void bsp_i2c_recover(void)
{
    uint8_t i;
    sda_in();
    if (SDA_IN()) return;
    sda_out();
    SDA_H(); Delay_Us(4);
    SCL_H(); Delay_Us(4);
    SCL_L(); Delay_Us(4);
    for (i = 0; i < 9; ++i) {
        SCL_H(); Delay_Us(4);
        SCL_L(); Delay_Us(4);
        sda_in();
        if (SDA_IN()) break;
        sda_out();
    }
    sda_out();
    SDA_L(); Delay_Us(4);
    SCL_H(); Delay_Us(4);
    SDA_H(); Delay_Us(4);
}

static void i2c_start(void)
{
    sda_out();
    SDA_H(); SCL_H(); Delay_Us(4);
    SDA_L(); Delay_Us(4);
    SCL_L();
}
static void i2c_stop(void)
{
    sda_out();
    SCL_L(); SDA_L(); Delay_Us(3);
    SCL_H(); Delay_Us(4);
    SDA_H(); Delay_Us(2);
}
static void i2c_send_byte(uint8_t d)
{
    sda_out();
    for (int i = 0; i < 8; ++i) {
        if (d & 0x80) SDA_H(); else SDA_L();
        Delay_Us(2);
        SCL_H(); Delay_Us(3);
        SCL_L(); Delay_Us(1);
        d <<= 1;
    }
}
static uint8_t i2c_wait_ack(void)
{
    uint16_t timeout = 0;
    sda_in();
    SDA_H(); Delay_Us(2);
    SCL_H(); Delay_Us(2);
    while (SDA_IN()) {
        if (++timeout > 500) { SCL_L(); return 1; }
        Delay_Us(1);
    }
    SCL_L(); Delay_Us(2);
    return 0;
}
static uint8_t i2c_read_byte(uint8_t send_ack)
{
    uint8_t d = 0;
    sda_in();
    SDA_H();
    for (int i = 0; i < 8; ++i) {
        SCL_H(); Delay_Us(3);
        d = (uint8_t)((d << 1) | (SDA_IN() ? 1u : 0u));
        SCL_L(); Delay_Us(2);
    }
    sda_out();
    if (send_ack) SDA_L(); else SDA_H();
    Delay_Us(2);
    SCL_H(); Delay_Us(3); SCL_L(); Delay_Us(1);
    SDA_H();
    return d;
}

int bsp_i2c_init(void) { sw_i2c_init(); return 0; }

int bsp_i2c_write_reg(uint8_t addr7, uint8_t reg, uint8_t val)
{
    i2c_start();
    i2c_send_byte((uint8_t)(addr7 << 1));
    if (i2c_wait_ack()) { i2c_stop(); return -1; }
    i2c_send_byte(reg);
    if (i2c_wait_ack()) { i2c_stop(); return -2; }
    i2c_send_byte(val);
    if (i2c_wait_ack()) { i2c_stop(); return -3; }
    i2c_stop();
    return 0;
}

int bsp_i2c_read_regs(uint8_t addr7, uint8_t reg, uint8_t *buf, uint16_t len)
{
    if (!buf || len == 0) return -1;
    i2c_start();
    i2c_send_byte((uint8_t)(addr7 << 1));
    if (i2c_wait_ack()) { i2c_stop(); return -1; }
    i2c_send_byte(reg);
    if (i2c_wait_ack()) { i2c_stop(); return -2; }
    i2c_start();
    i2c_send_byte((uint8_t)((addr7 << 1) | 1));
    if (i2c_wait_ack()) { i2c_stop(); return -3; }
    for (uint16_t i = 0; i < len; ++i)
        buf[i] = i2c_read_byte(i == (uint16_t)(len - 1) ? 0 : 1);
    i2c_stop();
    return 0;
}

#else
int bsp_i2c_init(void) { return -1; }
void bsp_i2c_recover(void) { }
int bsp_i2c_write_reg(uint8_t a, uint8_t r, uint8_t v) { (void)a;(void)r;(void)v; return -1; }
int bsp_i2c_read_regs(uint8_t a, uint8_t r, uint8_t *b, uint16_t n) { (void)a;(void)r;(void)b;(void)n; return -1; }
#endif

/* ---------- W25Q32：软件 SPI（PB12 CS / PB13 SCK / PB14 MISO / PB15 MOSI）---------- */
#define F_CS_H()    GPIO_SetBits(BSP_W25Q32_CS_PORT, BSP_W25Q32_CS_PIN)
#define F_CS_L()    GPIO_ResetBits(BSP_W25Q32_CS_PORT, BSP_W25Q32_CS_PIN)
#define F_SCK_H()   GPIO_SetBits(BSP_W25Q32_SCK_PORT, BSP_W25Q32_SCK_PIN)
#define F_SCK_L()   GPIO_ResetBits(BSP_W25Q32_SCK_PORT, BSP_W25Q32_SCK_PIN)
#define F_MOSI_H()  GPIO_SetBits(BSP_W25Q32_MOSI_PORT, BSP_W25Q32_MOSI_PIN)
#define F_MOSI_L()  GPIO_ResetBits(BSP_W25Q32_MOSI_PORT, BSP_W25Q32_MOSI_PIN)
#define F_MISO_IN() GPIO_ReadInputDataBit(BSP_W25Q32_MISO_PORT, BSP_W25Q32_MISO_PIN)

static void flash_spi_init(void)
{
    GPIO_InitTypeDef gi;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    gi.GPIO_Pin   = BSP_W25Q32_SCK_PIN | BSP_W25Q32_MOSI_PIN | BSP_W25Q32_CS_PIN;
    gi.GPIO_Mode  = GPIO_Mode_Out_PP;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOB, &gi);

    gi.GPIO_Pin  = BSP_W25Q32_MISO_PIN;
    gi.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &gi);

    F_CS_H(); F_SCK_L(); F_MOSI_L();   /* SPI Mode 0：CPOL=0, CPHA=0 */
}

/* Mode 0：SCK 上升沿采样；每次约 0.3us，等效 ~1.5MHz，足够稳定 */
static uint8_t flash_spi_xfer(uint8_t tx)
{
    uint8_t rx = 0;
    for (int i = 0; i < 8; ++i) {
        if (tx & 0x80) F_MOSI_H(); else F_MOSI_L();
        F_SCK_L();
        __asm volatile ("nop");
        F_SCK_H();
        rx = (uint8_t)((rx << 1) | (F_MISO_IN() ? 1u : 0u));
        F_SCK_L();
        tx <<= 1;
    }
    return rx;
}

/* ---------- ST7789 LCD：硬件 SPI1（PA5 SCK / PA7 MOSI）---------- */
#if BSP_LCD_ENABLE
#define LCD_CS_H()  GPIO_SetBits(BSP_LCD_CS_PORT, BSP_LCD_CS_PIN)
#define LCD_CS_L()  GPIO_ResetBits(BSP_LCD_CS_PORT, BSP_LCD_CS_PIN)
#define LCD_DC_CMD() GPIO_ResetBits(BSP_LCD_DC_PORT, BSP_LCD_DC_PIN)
#define LCD_DC_DAT() GPIO_SetBits(BSP_LCD_DC_PORT, BSP_LCD_DC_PIN)

static void lcd_hw_init(void)
{
    GPIO_InitTypeDef gi;
    SPI_InitTypeDef  si;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOC |
                           RCC_APB2Periph_SPI1 | RCC_APB2Periph_AFIO, ENABLE);

    gi.GPIO_Pin   = BSP_LCD_SCK_PIN | BSP_LCD_MOSI_PIN;
    gi.GPIO_Mode  = GPIO_Mode_AF_PP;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BSP_LCD_SCK_PORT, &gi);   /* PA5/PA7 同属 GPIOA */
    GPIO_Init(BSP_LCD_MOSI_PORT, &gi);

    gi.GPIO_Pin   = BSP_LCD_CS_PIN | BSP_LCD_DC_PIN | BSP_LCD_BLK_PIN;
    gi.GPIO_Mode  = GPIO_Mode_Out_PP;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gi);
    LCD_CS_H();
    GPIO_SetBits(BSP_LCD_BLK_PORT, BSP_LCD_BLK_PIN);  /* BLK 高电平亮 */

    gi.GPIO_Pin   = BSP_LCD_RST_PIN;
    gi.GPIO_Mode  = GPIO_Mode_Out_PP;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BSP_LCD_RST_PORT, &gi);
    GPIO_SetBits(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN);

    si.SPI_Direction         = SPI_Direction_2Lines_FullDuplex;
    si.SPI_Mode              = SPI_Mode_Master;
    si.SPI_DataSize          = SPI_DataSize_8b;
    si.SPI_CPOL              = SPI_CPOL_Low;      /* Mode 0 */
    si.SPI_CPHA              = SPI_CPHA_1Edge;
    si.SPI_NSS               = SPI_NSS_Soft;
    si.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_8;  /* 96/8 = 12MHz，杜邦线更稳 */
    si.SPI_FirstBit          = SPI_FirstBit_MSB;
    si.SPI_CRCPolynomial     = 7;
    SPI_Init(BSP_LCD_SPI, &si);
    SPI_Cmd(BSP_LCD_SPI, ENABLE);
}

static uint8_t lcd_hw_xfer(uint8_t tx)
{
    while (SPI_I2S_GetFlagStatus(BSP_LCD_SPI, SPI_I2S_FLAG_TXE) == RESET) { }
    SPI_I2S_SendData(BSP_LCD_SPI, tx);
    while (SPI_I2S_GetFlagStatus(BSP_LCD_SPI, SPI_I2S_FLAG_RXNE) == RESET) { }
    return (uint8_t)SPI_I2S_ReceiveData(BSP_LCD_SPI);
}

static void lcd_cmd(uint8_t c)
{
    LCD_DC_CMD(); LCD_CS_L();
    (void)lcd_hw_xfer(c);
    LCD_CS_H();
}
static void lcd_dat(uint8_t d)
{
    LCD_DC_DAT(); LCD_CS_L();
    (void)lcd_hw_xfer(d);
    LCD_CS_H();
}
static void lcd_cmd_args(uint8_t c, const uint8_t *args, uint8_t n)
{
    LCD_DC_CMD(); LCD_CS_L();
    (void)lcd_hw_xfer(c);
    LCD_DC_DAT();
    for (uint8_t i = 0; i < n; ++i) (void)lcd_hw_xfer(args[i]);
    LCD_CS_H();
}
static void lcd_dat16(uint16_t d)
{
    (void)lcd_hw_xfer((uint8_t)(d >> 8));
    (void)lcd_hw_xfer((uint8_t)d);
}
#endif /* BSP_LCD_ENABLE */

/* ---------- 统一 SPI 接口：按当前片选分发到不同总线 ---------- */
static uint8_t s_cur_cs = 0;

int bsp_spi_init(void)
{
    flash_spi_init();
#if BSP_LCD_ENABLE
    lcd_hw_init();
#endif
    return 0;
}

/* 裸机单线程：中断不访问 SPI；保留挂钩便于以后迁 FreeRTOS */
void bsp_spi_lock(void)   { }
void bsp_spi_unlock(void) { }

void bsp_spi_cs_low(uint8_t cs_id)
{
    s_cur_cs = cs_id;
#if BSP_LCD_ENABLE
    if (cs_id == 1) { LCD_CS_L(); return; }
#endif
    (void)cs_id;
    F_CS_L();
}

void bsp_spi_cs_high(uint8_t cs_id)
{
#if BSP_LCD_ENABLE
    if (cs_id == 1) { LCD_CS_H(); return; }
#endif
    (void)cs_id;
    F_CS_H();
}

uint8_t bsp_spi_xfer_byte(uint8_t tx)
{
#if BSP_LCD_ENABLE
    if (s_cur_cs == 1) return lcd_hw_xfer(tx);
#endif
    return flash_spi_xfer(tx);
}

/* ---------- USART1：PA9 TX / PA10 RX，中断接收 ---------- */
#define UART_RX_BUF_SIZE  512U
static volatile uint8_t  s_rx_buf[UART_RX_BUF_SIZE];
static volatile uint16_t s_rx_head = 0, s_rx_tail = 0;
static volatile uint32_t s_rx_overrun = 0;

int bsp_uart_init(uint32_t baudrate)
{
    GPIO_InitTypeDef  gi;
    USART_InitTypeDef ui;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1 |
                           RCC_APB2Periph_AFIO, ENABLE);

    gi.GPIO_Pin   = GPIO_Pin_9;              /* PA9 = USART1_TX */
    gi.GPIO_Mode  = GPIO_Mode_AF_PP;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gi);

    gi.GPIO_Pin  = GPIO_Pin_10;              /* PA10 = USART1_RX */
    gi.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gi);

    ui.USART_BaudRate            = baudrate;
    ui.USART_WordLength          = USART_WordLength_8b;
    ui.USART_StopBits            = USART_StopBits_1;
    ui.USART_Parity              = USART_Parity_No;
    ui.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    ui.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART1, &ui);

    USART_ClearITPendingBit(USART1, USART_IT_RXNE);
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    NVIC_SetPriority(USART1_IRQn, 0);        /* 高于 TIM2，避免丢帧 */
    NVIC_EnableIRQ(USART1_IRQn);
    USART_Cmd(USART1, ENABLE);
    return 0;
}

int bsp_uart_send(const uint8_t *buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; ++i) {
        uint32_t wait = 0;
        while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET) {
            if (++wait > 200000UL) return -1;
        }
        USART_SendData(USART1, (uint16_t)buf[i]);
    }
    return 0;
}

void bsp_uart_on_rx_byte(uint8_t b)
{
    uint16_t next = (uint16_t)((s_rx_head + 1U) % UART_RX_BUF_SIZE);
    if (next == s_rx_tail) { s_rx_overrun++; return; }  /* 满则丢弃 newest */
    s_rx_buf[s_rx_head] = b;
    s_rx_head = next;
}

int bsp_uart_read_byte(uint8_t *b)
{
    if (s_rx_tail == s_rx_head) return 0;
    *b = s_rx_buf[s_rx_tail];
    s_rx_tail = (uint16_t)((s_rx_tail + 1U) % UART_RX_BUF_SIZE);
    return 1;
}

/* ---------- 按键 / 蜂鸣器 / LED ---------- */
static void gpio_out_init(GPIO_TypeDef *port, uint16_t pin)
{
    GPIO_InitTypeDef gi;
    gi.GPIO_Pin   = pin;
    gi.GPIO_Mode  = GPIO_Mode_Out_PP;
    gi.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(port, &gi);
}

static void keys_init(void)
{
    GPIO_InitTypeDef gi;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    gi.GPIO_Pin  = BSP_KEY1_PIN | BSP_KEY2_PIN | BSP_KEY3_PIN | BSP_KEY4_PIN;
    gi.GPIO_Mode = GPIO_Mode_IPU;      /* 按键另一端接 GND，低电平有效 */
    GPIO_Init(GPIOC, &gi);
}

int bsp_key_read(uint8_t key_id)
{
    uint16_t pin = 0;
    switch (key_id) {
    case 1: pin = BSP_KEY1_PIN; break;
    case 2: pin = BSP_KEY2_PIN; break;
    case 3: pin = BSP_KEY3_PIN; break;
    case 4: pin = BSP_KEY4_PIN; break;
    default: return 0;
    }
#if BSP_KEY_ACTIVE_LEVEL == 0
    return GPIO_ReadInputDataBit(GPIOC, pin) == Bit_RESET ? 1 : 0;
#else
    return GPIO_ReadInputDataBit(GPIOC, pin) == Bit_SET ? 1 : 0;
#endif
}

void bsp_buzzer_set(int on)
{
#if BSP_BUZZER_ACTIVE_LEVEL
    if (on) GPIO_SetBits(BSP_BUZZER_PORT, BSP_BUZZER_PIN);
    else    GPIO_ResetBits(BSP_BUZZER_PORT, BSP_BUZZER_PIN);
#else
    if (on) GPIO_ResetBits(BSP_BUZZER_PORT, BSP_BUZZER_PIN);
    else    GPIO_SetBits(BSP_BUZZER_PORT, BSP_BUZZER_PIN);
#endif
}

void bsp_led_set(int on)
{
#if BSP_LED_ACTIVE_LEVEL
    if (on) GPIO_SetBits(BSP_LED_PORT, BSP_LED_PIN);
    else    GPIO_ResetBits(BSP_LED_PORT, BSP_LED_PIN);
#else
    if (on) GPIO_ResetBits(BSP_LED_PORT, BSP_LED_PIN);
    else    GPIO_SetBits(BSP_LED_PORT, BSP_LED_PIN);
#endif
}

/* ============================================================
 * ST7789 最小绘图层（240x320 RGB565，硬件 SPI1）
 * 5x7 列优先字模：每个字符 5 列，每列 1 字节，bit0=最上一行
 * ============================================================ */
#if BSP_LCD_ENABLE

typedef struct { char ch; uint8_t col[5]; } glyph_t;
static const glyph_t s_font[] = {
    {' ', {0x00,0x00,0x00,0x00,0x00}}, {'!', {0x00,0x00,0x5F,0x00,0x00}},
    {'"', {0x00,0x07,0x00,0x07,0x00}}, {'#', {0x14,0x7F,0x14,0x7F,0x14}},
    {'$', {0x24,0x2A,0x7F,0x2A,0x12}}, {'%', {0x23,0x13,0x08,0x64,0x62}},
    {'&', {0x36,0x49,0x55,0x22,0x50}}, {'\'',{0x00,0x05,0x03,0x00,0x00}},
    {'(', {0x00,0x1C,0x22,0x41,0x00}}, {')', {0x00,0x41,0x22,0x1C,0x00}},
    {'*', {0x14,0x08,0x3E,0x08,0x14}}, {'+', {0x08,0x08,0x3E,0x08,0x08}},
    {',', {0x00,0x50,0x30,0x00,0x00}}, {'-', {0x08,0x08,0x08,0x08,0x08}},
    {'.', {0x00,0x60,0x60,0x00,0x00}}, {'/', {0x20,0x10,0x08,0x04,0x02}},
    {'0', {0x3E,0x51,0x49,0x45,0x3E}}, {'1', {0x00,0x42,0x7F,0x40,0x00}},
    {'2', {0x42,0x61,0x51,0x49,0x46}}, {'3', {0x21,0x41,0x45,0x4B,0x31}},
    {'4', {0x18,0x14,0x12,0x7F,0x10}}, {'5', {0x27,0x45,0x45,0x45,0x39}},
    {'6', {0x3C,0x4A,0x49,0x49,0x30}}, {'7', {0x01,0x71,0x09,0x05,0x03}},
    {'8', {0x36,0x49,0x49,0x49,0x36}}, {'9', {0x06,0x49,0x49,0x29,0x1E}},
    {':', {0x00,0x36,0x36,0x00,0x00}}, {';', {0x00,0x56,0x36,0x00,0x00}},
    {'<', {0x08,0x14,0x22,0x41,0x00}}, {'=', {0x14,0x14,0x14,0x14,0x14}},
    {'>', {0x00,0x41,0x22,0x14,0x08}}, {'?', {0x02,0x01,0x51,0x09,0x06}},
    {'@', {0x32,0x49,0x79,0x41,0x3E}},
    {'A', {0x7E,0x11,0x11,0x11,0x7E}}, {'B', {0x7F,0x49,0x49,0x49,0x36}},
    {'C', {0x3E,0x41,0x41,0x41,0x22}}, {'D', {0x7F,0x41,0x41,0x22,0x1C}},
    {'E', {0x7F,0x49,0x49,0x49,0x41}}, {'F', {0x7F,0x09,0x09,0x01,0x01}},
    {'G', {0x3E,0x41,0x49,0x49,0x7A}}, {'H', {0x7F,0x08,0x08,0x08,0x7F}},
    {'I', {0x00,0x41,0x7F,0x41,0x00}}, {'J', {0x20,0x40,0x41,0x3F,0x01}},
    {'K', {0x7F,0x08,0x14,0x22,0x41}}, {'L', {0x7F,0x40,0x40,0x40,0x40}},
    {'M', {0x7F,0x02,0x04,0x02,0x7F}}, {'N', {0x7F,0x04,0x08,0x10,0x7F}},
    {'O', {0x3E,0x41,0x41,0x41,0x3E}}, {'P', {0x7F,0x09,0x09,0x09,0x06}},
    {'Q', {0x3E,0x41,0x51,0x21,0x5E}}, {'R', {0x7F,0x09,0x19,0x29,0x46}},
    {'S', {0x46,0x49,0x49,0x49,0x31}}, {'T', {0x01,0x01,0x7F,0x01,0x01}},
    {'U', {0x3F,0x40,0x40,0x40,0x3F}}, {'V', {0x1F,0x20,0x40,0x20,0x1F}},
    {'W', {0x3F,0x40,0x38,0x40,0x3F}}, {'X', {0x63,0x14,0x08,0x14,0x63}},
    {'Y', {0x03,0x04,0x78,0x04,0x03}}, {'Z', {0x61,0x51,0x49,0x45,0x43}},
    {'[', {0x00,0x7F,0x41,0x41,0x00}}, {'\\',{0x02,0x04,0x08,0x10,0x20}},
    {']', {0x00,0x41,0x41,0x7F,0x00}}, {'^', {0x04,0x02,0x01,0x02,0x04}},
    {'_', {0x40,0x40,0x40,0x40,0x40}}, {'`', {0x00,0x01,0x02,0x04,0x00}},
    {'a', {0x20,0x54,0x54,0x54,0x78}}, {'b', {0x7F,0x48,0x44,0x44,0x38}},
    {'c', {0x38,0x44,0x44,0x44,0x20}}, {'d', {0x38,0x44,0x44,0x48,0x7F}},
    {'e', {0x38,0x54,0x54,0x54,0x18}}, {'f', {0x08,0x7E,0x09,0x01,0x02}},
    {'g', {0x0C,0x52,0x52,0x52,0x3E}}, {'h', {0x7F,0x08,0x04,0x04,0x78}},
    {'i', {0x00,0x44,0x7D,0x40,0x00}}, {'j', {0x20,0x40,0x44,0x3D,0x00}},
    {'k', {0x7F,0x10,0x28,0x44,0x00}}, {'l', {0x00,0x41,0x7F,0x40,0x00}},
    {'m', {0x7C,0x04,0x18,0x04,0x78}}, {'n', {0x7C,0x08,0x04,0x04,0x78}},
    {'o', {0x38,0x44,0x44,0x44,0x38}}, {'p', {0x7C,0x14,0x14,0x14,0x08}},
    {'q', {0x08,0x14,0x14,0x18,0x7C}}, {'r', {0x7C,0x08,0x04,0x04,0x08}},
    {'s', {0x48,0x54,0x54,0x54,0x20}}, {'t', {0x04,0x3F,0x44,0x40,0x20}},
    {'u', {0x3C,0x40,0x40,0x20,0x7C}}, {'v', {0x1C,0x20,0x40,0x20,0x1C}},
    {'w', {0x3C,0x40,0x30,0x40,0x3C}}, {'x', {0x44,0x28,0x10,0x28,0x44}},
    {'y', {0x0C,0x50,0x50,0x50,0x3C}}, {'z', {0x44,0x64,0x54,0x4C,0x44}},
    {'{', {0x00,0x08,0x36,0x41,0x00}}, {'|', {0x00,0x00,0x7F,0x00,0x00}},
    {'}', {0x00,0x41,0x36,0x08,0x00}}, {'~', {0x10,0x08,0x08,0x10,0x08}},
};

static const uint8_t *font_glyph(char c)
{
    for (uint32_t i = 0; i < sizeof(s_font) / sizeof(s_font[0]); ++i)
        if (s_font[i].ch == c) return s_font[i].col;
    return s_font[0].col;   /* 未知字符按空格 */
}

static void lcd_set_window(int16_t x, int16_t y, int16_t w, int16_t h)
{
    uint8_t a[4];
    a[0] = (uint8_t)(x >> 8);       a[1] = (uint8_t)x;
    a[2] = (uint8_t)((x + w - 1) >> 8); a[3] = (uint8_t)(x + w - 1);
    lcd_cmd_args(0x2A, a, 4);       /* CASET */
    a[0] = (uint8_t)(y >> 8);       a[1] = (uint8_t)y;
    a[2] = (uint8_t)((y + h - 1) >> 8); a[3] = (uint8_t)(y + h - 1);
    lcd_cmd_args(0x2B, a, 4);       /* RASET */
    lcd_cmd(0x2C);                  /* RAMWR */
}

void bsp_lcd_clear(uint16_t color)
{
    bsp_lcd_fill_rect(0, 0, (int16_t)BSP_LCD_W, (int16_t)BSP_LCD_H, color);
}

void bsp_lcd_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    if (x < 0) { w = (int16_t)(w + x); x = 0; }
    if (y < 0) { h = (int16_t)(h + y); y = 0; }
    if (x + w > (int16_t)BSP_LCD_W) w = (int16_t)BSP_LCD_W - x;
    if (y + h > (int16_t)BSP_LCD_H) h = (int16_t)BSP_LCD_H - y;
    if (w <= 0 || h <= 0) return;

    lcd_set_window(x, y, w, h);
    LCD_DC_DAT(); LCD_CS_L();
    for (int32_t i = 0; i < (int32_t)w * h; ++i) lcd_dat16(color);
    LCD_CS_H();
}

void bsp_lcd_draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color)
{
    int16_t dx = x1 > x0 ? (int16_t)(x1 - x0) : (int16_t)(x0 - x1);
    int16_t dy = y1 > y0 ? (int16_t)(y1 - y0) : (int16_t)(y0 - y1);
    int16_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int16_t err = (int16_t)(dx - dy);
    for (;;) {
        bsp_lcd_fill_rect(x0, y0, 2, 2, color);
        if (x0 == x1 && y0 == y1) break;
        int16_t e2 = (int16_t)(2 * err);
        if (e2 > -dy) { err = (int16_t)(err - dy); x0 = (int16_t)(x0 + sx); }
        if (e2 <  dx) { err = (int16_t)(err + dx); y0 = (int16_t)(y0 + sy); }
    }
}

/* 汉字点阵查找（表按码点升序，二分查找）；未收录返回 NULL */
static const uint16_t *cn_glyph(uint16_t cp)
{
    int lo = 0, hi = CN_FONT_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (s_cn_font[mid].cp == cp) return s_cn_font[mid].row;
        if (s_cn_font[mid].cp < cp) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

/* 汉字放大倍率：16x16 点阵与 ASCII(7*scale) 视觉高度对齐，scale<=3 用 1 倍 */
static uint8_t cjk_scale(uint8_t scale)
{
    if (scale <= 3) return 1;
    if (scale <= 5) return 2;
    return 3;
}

/* 解码一个 UTF-8 字符，返回 Unicode 码点并前移指针 */
static uint16_t utf8_decode(const char **pp)
{
    const uint8_t *p = (const uint8_t *)*pp;
    uint16_t cp;
    if (p[0] < 0x80) {
        cp = p[0];
        *pp += 1;
    } else if ((p[0] & 0xE0) == 0xC0 && p[1] != 0) {
        cp = (uint16_t)(((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu));
        *pp += 2;
    } else if ((p[0] & 0xF0) == 0xE0 && p[1] != 0 && p[2] != 0) {
        cp = (uint16_t)(((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu));
        *pp += 3;
    } else {
        cp = '?';
        *pp += 1;
    }
    return cp;
}

int bsp_lcd_text_height(uint8_t scale)
{
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    int ah = 7 * scale;
    int ch = 16 * (int)cjk_scale(scale);
    return ah > ch ? ah : ch;
}

int bsp_lcd_text_width(const char *text, uint8_t scale)
{
    if (!text) return 0;
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    uint8_t cs = cjk_scale(scale);
    int w = 0, last_sp = 0;
    const char *p = text;
    while (*p) {
        uint16_t cp = utf8_decode(&p);
        if (cp >= 0x80 && cn_glyph(cp)) {
            w += 16 * cs;
            last_sp = cs;
        } else {
            w += 5 * scale;
            last_sp = scale;
        }
        w += last_sp;   /* 字间距 */
    }
    return w > last_sp ? w - last_sp : w;
}

void bsp_lcd_show_text_ex(int x, int y, const char *text, uint16_t fg, uint16_t bg, uint8_t scale)
{
    if (!text) return;
    if (scale < 1) scale = 1;
    if (scale > 8) scale = 8;
    uint8_t cs = cjk_scale(scale);
    int ah = 7 * scale, ch = 16 * (int)cs;
    int h  = ah > ch ? ah : ch;
    int cx = x;
    const char *p = text;

    while (*p) {
        uint16_t cp = utf8_decode(&p);
        const uint16_t *g = (cp >= 0x80) ? cn_glyph(cp) : 0;
        if (g) {
            /* 汉字 16x16 点阵，bit15=最左列 */
            int w  = 16 * (int)cs;
            int ty = y + (h - ch) / 2;
            if (cx >= 0 && ty >= 0 && cx + w <= (int)BSP_LCD_W && ty + ch <= (int)BSP_LCD_H) {
                lcd_set_window((int16_t)cx, (int16_t)ty, (int16_t)w, (int16_t)ch);
                LCD_DC_DAT(); LCD_CS_L();
                for (int row = 0; row < 16; ++row) {
                    uint16_t bits = g[row];
                    for (int sr = 0; sr < cs; ++sr) {
                        for (int col = 0; col < 16; ++col) {
                            uint16_t px = (bits & (uint16_t)(0x8000u >> col)) ? fg : bg;
                            for (int sc = 0; sc < cs; ++sc) lcd_dat16(px);
                        }
                    }
                }
                LCD_CS_H();
            }
            cx += w + cs;
        } else {
            /* ASCII 5x7 字模，垂直居中于行高 */
            char c = (cp < 0x80) ? (char)cp : '?';
            int w  = 5 * scale;
            int ty = y + (h - ah) / 2;
            if (cx >= 0 && ty >= 0 && cx + w <= (int)BSP_LCD_W && ty + ah <= (int)BSP_LCD_H) {
                const uint8_t *fg_glyph = font_glyph(c);
                lcd_set_window((int16_t)cx, (int16_t)ty, (int16_t)w, (int16_t)ah);
                LCD_DC_DAT(); LCD_CS_L();
                for (int row = 0; row < 7; ++row) {
                    for (int sr = 0; sr < scale; ++sr) {
                        for (int col = 0; col < 5; ++col) {
                            uint16_t px = (fg_glyph[col] & (1u << row)) ? fg : bg;
                            for (int sc = 0; sc < scale; ++sc) lcd_dat16(px);
                        }
                    }
                }
                LCD_CS_H();
            }
            cx += 6 * scale;
        }
    }
}

void bsp_lcd_show_text(int x, int y, const char *text, uint16_t color)
{
    bsp_lcd_show_text_ex(x, y, text, color, 0x0000U, 2);
}

void bsp_lcd_init(void)
{
    GPIO_ResetBits(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN);
    bsp_delay_ms(20);
    GPIO_SetBits(BSP_LCD_RST_PORT, BSP_LCD_RST_PIN);
    bsp_delay_ms(120);

    /* ST7789 240x320 常用初始化序列（SPI Mode 0，RGB565） */
    lcd_cmd(0x01); bsp_delay_ms(150);                     /* SWRESET */
    lcd_cmd(0x11); bsp_delay_ms(120);                     /* SLPOUT */

    const uint8_t porctrl[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
    lcd_cmd_args(0xB2, porctrl, sizeof(porctrl));
    lcd_cmd_args(0xB7, (const uint8_t[]){0x35}, 1);
    lcd_cmd_args(0xBB, (const uint8_t[]){0x19}, 1);
    lcd_cmd_args(0xC0, (const uint8_t[]){0x2C}, 1);
    lcd_cmd_args(0xC2, (const uint8_t[]){0x01}, 1);
    lcd_cmd_args(0xC3, (const uint8_t[]){0x12}, 1);
    lcd_cmd_args(0xC4, (const uint8_t[]){0x20}, 1);
    lcd_cmd_args(0xC6, (const uint8_t[]){0x0F}, 1);
    lcd_cmd_args(0xD0, (const uint8_t[]){0xA4, 0xA1}, 2);

    const uint8_t pvgamma[] = {0xD0,0x04,0x0D,0x11,0x13,0x2B,0x3F,
                               0x54,0x4C,0x18,0x0D,0x0B,0x1F,0x23};
    lcd_cmd_args(0xE0, pvgamma, sizeof(pvgamma));
    const uint8_t nvgamma[] = {0xD0,0x04,0x0C,0x11,0x13,0x2C,0x3F,
                               0x44,0x51,0x2F,0x1F,0x1F,0x20,0x23};
    lcd_cmd_args(0xE1, nvgamma, sizeof(nvgamma));

    lcd_cmd_args(0x3A, (const uint8_t[]){0x55}, 1);       /* COLMOD: RGB565 */
    lcd_cmd_args(0x36, (const uint8_t[]){0x00}, 1);       /* MADCTL: 左上原点, RGB */
    lcd_cmd(0x21);                                        /* INVON */
    lcd_cmd(0x13);                                        /* NORON */
    lcd_cmd(0x29); bsp_delay_ms(120);                     /* DISPON */
    bsp_lcd_clear(0x0000);
}

#else
void bsp_lcd_init(void) { }
void bsp_lcd_clear(uint16_t c) { (void)c; }
void bsp_lcd_fill_rect(int16_t a, int16_t b, int16_t c, int16_t d, uint16_t e)
{ (void)a;(void)b;(void)c;(void)d;(void)e; }
void bsp_lcd_draw_line(int16_t a, int16_t b, int16_t c, int16_t d, uint16_t e)
{ (void)a;(void)b;(void)c;(void)d;(void)e; }
void bsp_lcd_show_text(int x, int y, const char *t, uint16_t c)
{ (void)x;(void)y;(void)t;(void)c; }
void bsp_lcd_show_text_ex(int x, int y, const char *t, uint16_t fg, uint16_t bg, uint8_t s)
{ (void)x;(void)y;(void)t;(void)fg;(void)bg;(void)s; }
int bsp_lcd_text_width(const char *t, uint8_t s) { (void)t;(void)s; return 0; }
int bsp_lcd_text_height(uint8_t s) { (void)s; return 0; }
#endif

/* ---------- 总初始化 ---------- */
void bsp_init(void)
{
    Delay_Init();           /* SysTick 轮询延时，给软件 I2C 用 */
    tim2_tick_init();       /* TIM2 中断 1ms 时基 */
    bsp_uart_init(BSP_UART_BAUDRATE);
    bsp_i2c_init();         /* PB6/PB7 软件 I2C */
    bsp_spi_init();         /* W25Q32 软件 SPI + ST7789 硬件 SPI1 */

    gpio_out_init(BSP_BUZZER_PORT, BSP_BUZZER_PIN);
    gpio_out_init(BSP_LED_PORT, BSP_LED_PIN);
    bsp_buzzer_set(0);
    bsp_led_set(1);         /* 开机点亮 LED 表示运行 */
    keys_init();

#if BSP_LCD_ENABLE
    bsp_lcd_init();
#endif
}
