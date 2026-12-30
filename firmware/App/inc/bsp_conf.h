#ifndef __BSP_CONF_H
#define __BSP_CONF_H

#include "ch32v20x.h"     /* WCH 官方 CH32V20x 外设库 */
#include <stdint.h>
#include <stdbool.h>

/* ============================================================
 * CH32V208 板级引脚配置（与 Qt 上位机 HrSpo2Host 配套）
 * 严格依据「完整接线表」两张图接线：
 *
 *  MAX30102 : VIN->3.3V GND->GND SCL->PB6 SDA->PB7 INT不接
 *             软件 I2C，7位地址 0x57，SCL/SDA 各 4.7k 上拉到 3.3V
 *  W25Q32   : CS->PB12 SCK->PB13 MISO(SDO)->PB14 MOSI->PB15
 *             软件 SPI（PB 口），WP/HOLD->3.3V，JEDEC ID 应为 0xEF4016
 *  ST7789   : SCL->PA5 SDA->PA7 (硬件 SPI1)，MISO->PA6 可不接
 *             CS->PA4 DC->PA1 RST->PC4 BLK->PA0（高电平亮）
 *             VCC->3.3V GND->GND
 *  USART1   : TX->PA9 RX->PA10，115200 8N1，接板载 USB 转串口
 *             或外接 USB-TTL（TXD->PA10, RXD->PA9, GND->GND，H7 跳线 3-4 与 1-6）
 *  按键     : KEY1~4 -> PC13 / PC0 / PC1 / PC3，另一端接 GND，低电平有效
 *  LED/蜂鸣 : LED->PB1 BUZZER->PB2，高电平有效（外部 LED 串 1kΩ）
 *  烧录     : WCH-Link SWDIO->PA13 SWCLK->PA14 3V3->3.3V GND->GND
 * ============================================================ */

/* ---------- 功能开关 ---------- */
#define BSP_I2C_USE_SW          1       /* 1=软件 I2C(PB6/PB7) */
#define BSP_LCD_ENABLE          1       /* 1=启用 ST7789 LCD 显示 */
#define BSP_DIAG_ENABLE         1       /* 1=每秒输出一行 [DIAG] 传感器诊断，定位完成后可改 0 */
#define BSP_LCD_W               240U    /* ST7789 常见分辨率 240x320；若模块为 135x240 改这里 */
#define BSP_LCD_H               320U

#define BSP_MAX30102_I2C_ADDR   0x57U

/* ---------- MAX30102 软件 I2C：PB6=SCL, PB7=SDA ---------- */
#define BSP_SW_I2C_SCL_PORT     GPIOB
#define BSP_SW_I2C_SCL_PIN      GPIO_Pin_6
#define BSP_SW_I2C_SDA_PORT     GPIOB
#define BSP_SW_I2C_SDA_PIN      GPIO_Pin_7

/* ---------- W25Q32 软件 SPI：PB12~PB15 ---------- */
#define BSP_W25Q32_CS_PORT      GPIOB
#define BSP_W25Q32_CS_PIN       GPIO_Pin_12
#define BSP_W25Q32_SCK_PORT     GPIOB
#define BSP_W25Q32_SCK_PIN      GPIO_Pin_13
#define BSP_W25Q32_MISO_PORT    GPIOB
#define BSP_W25Q32_MISO_PIN     GPIO_Pin_14   /* W25Q32 的 DO/SDO */
#define BSP_W25Q32_MOSI_PORT    GPIOB
#define BSP_W25Q32_MOSI_PIN     GPIO_Pin_15

/* ---------- ST7789 LCD：硬件 SPI1 PA5/PA7 + 独立控制脚 ---------- */
#define BSP_LCD_SPI             SPI1
#define BSP_LCD_SCK_PORT        GPIOA
#define BSP_LCD_SCK_PIN         GPIO_Pin_5
#define BSP_LCD_MOSI_PORT       GPIOA
#define BSP_LCD_MOSI_PIN        GPIO_Pin_7
#define BSP_LCD_CS_PORT         GPIOA
#define BSP_LCD_CS_PIN          GPIO_Pin_4
#define BSP_LCD_DC_PORT         GPIOA
#define BSP_LCD_DC_PIN          GPIO_Pin_1
#define BSP_LCD_RST_PORT        GPIOC
#define BSP_LCD_RST_PIN         GPIO_Pin_4
#define BSP_LCD_BLK_PORT        GPIOA
#define BSP_LCD_BLK_PIN         GPIO_Pin_0     /* 高电平点亮背光 */

/* ---------- 按键 / 蜂鸣器 / LED ---------- */
#define BSP_KEY1_PORT           GPIOC
#define BSP_KEY1_PIN            GPIO_Pin_13
#define BSP_KEY2_PORT           GPIOC
#define BSP_KEY2_PIN            GPIO_Pin_0
#define BSP_KEY3_PORT           GPIOC
#define BSP_KEY3_PIN            GPIO_Pin_1
#define BSP_KEY4_PORT           GPIOC
#define BSP_KEY4_PIN            GPIO_Pin_3
#define BSP_KEY_ACTIVE_LEVEL    0               /* 低电平有效（内部上拉） */

#define BSP_BUZZER_PORT         GPIOB
#define BSP_BUZZER_PIN          GPIO_Pin_2
#define BSP_BUZZER_ACTIVE_LEVEL 1               /* 高电平响 */
#define BSP_LED_PORT            GPIOB
#define BSP_LED_PIN             GPIO_Pin_1
#define BSP_LED_ACTIVE_LEVEL    1               /* 按接线表高电平亮；若用板载 LED4 低有效则改 0 */

#define BSP_UART_BAUDRATE       115200U

/* ============================================================
 * BSP 接口
 * ============================================================ */

/* 系统时基（TIM2 中断每 1ms 调 bsp_tick_inc） */
void     bsp_init(void);
uint32_t bsp_millis(void);
void     bsp_tick_inc(void);
void     bsp_delay_ms(uint32_t ms);
void     bsp_delay_us(uint32_t us);

/* I2C：addr7 为 7 位地址，如 0x57 */
int      bsp_i2c_init(void);
void     bsp_i2c_recover(void);
int      bsp_i2c_write_reg(uint8_t addr7, uint8_t reg, uint8_t val);
int      bsp_i2c_read_regs(uint8_t addr7, uint8_t reg, uint8_t *buf, uint16_t len);

/* SPI：cs_id=0 W25Q32 软件 SPI(PB12~15)；cs_id=1 ST7789 硬件 SPI1(PA5/PA7) */
int      bsp_spi_init(void);
void     bsp_spi_lock(void);
void     bsp_spi_unlock(void);
void     bsp_spi_cs_low(uint8_t cs_id);
void     bsp_spi_cs_high(uint8_t cs_id);
uint8_t  bsp_spi_xfer_byte(uint8_t tx);

/* USART1 */
int      bsp_uart_init(uint32_t baudrate);
int      bsp_uart_send(const uint8_t *buf, uint16_t len);
void     bsp_uart_on_rx_byte(uint8_t b);   /* 由 USART1_IRQHandler 调用 */
int      bsp_uart_read_byte(uint8_t *b);   /* 主循环非阻塞取字节 */

/* 杂项 */
int      bsp_key_read(uint8_t key_id);     /* 1=按下 */
void     bsp_buzzer_set(int on);
void     bsp_led_set(int on);

/* LCD 绘图接口（BSP_LCD_ENABLE=1 时生效） */
void     bsp_lcd_init(void);
void     bsp_lcd_clear(uint16_t color);
void     bsp_lcd_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void     bsp_lcd_draw_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);
void     bsp_lcd_show_text(int x, int y, const char *text, uint16_t color);
/* 增强版文字：前/背景色 + 整数倍放大；UTF-8，ASCII 用 5x7 字模，汉字用 16x16 点阵 */
void     bsp_lcd_show_text_ex(int x, int y, const char *text, uint16_t fg, uint16_t bg, uint8_t scale);
int      bsp_lcd_text_width(const char *text, uint8_t scale);
int      bsp_lcd_text_height(uint8_t scale);

#endif /* __BSP_CONF_H */
