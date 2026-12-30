#ifndef __APP_TASKS_H
#define __APP_TASKS_H

#include <stdint.h>
#include "app_protocol.h"
#include "w25q32.h"

/* ============================================================
 * 应用层任务调度（裸机协作式，等价于方案的五个 FreeRTOS 任务）
 *   TaskSensor   : 10ms  读 MAX30102 FIFO
 *   TaskProcess  : 10ms  滤波/峰值/HR/SpO2/PI，1s 出结果
 *   TaskComm     : 5ms   解析下行命令 + 100ms 批量上传 + 报警推送
 *   TaskUI       : 100ms 按键 + LCD + 蜂鸣器/LED
 *   TaskStorage  : 事件触发写 W25Q32 + 后台分扇区擦除
 * ============================================================ */

typedef struct {
    uint8_t  type;        /* 1=心率越限 2=血氧越限 3=开机 4=恢复默认 */
    uint32_t ts_ms;
    float    hr;
    float    spo2;
    float    pi;
} storage_event_t;

extern volatile uint8_t  g_acq_running;      /* 1=采集中 */
extern volatile uint8_t  g_upload_enabled;   /* 1=允许上传 PPG */
extern volatile uint16_t g_hr_high;          /* 心率上限报警阈值 */
extern volatile uint8_t  g_spo2_low;         /* 血氧下限报警阈值 */
extern volatile uint32_t g_mcu_epoch_s;      /* 软件时钟：Unix 秒基准，Qt 同步 */
extern volatile uint32_t g_sync_millis;      /* 最近一次对时对应的 bsp_millis() */
extern result_msg_t      g_latest_result;    /* 最近一次测量结果快照 */

/* app_protocol.c 调用 */
int  app_uart_tx(const uint8_t *buf, uint16_t len);
void app_start_bg_clear(void);       /* 启动后台分扇区擦除（先回 ACK 再擦） */
int  app_is_clearing(void);
int  app_sensor_ok(void);            /* 1=MAX30102 初始化成功 */

/* 初始化外设并进入主循环（永不返回） */
void app_tasks_start(void);

#endif /* __APP_TASKS_H */
