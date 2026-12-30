#ifndef __PPG_ALGO_H
#define __PPG_ALGO_H

#include <stdint.h>

#define PPG_SAMPLE_RATE_HZ      100
#define PPG_WINDOW_SEC          3
#define PPG_WINDOW_LEN          (PPG_SAMPLE_RATE_HZ * PPG_WINDOW_SEC)   /* 300 */

typedef struct {
    float    hr;          /* 心率 bpm */
    float    spo2;        /* 血氧估算值 % */
    float    pi;          /* 灌注指数 % */
    uint8_t  quality;     /* 0=差 1=一般 2=良好 */
    uint8_t  valid;       /* 1=本次结果有效 */
} ppg_result_t;

void     ppg_algo_init(void);
void     ppg_algo_push(uint32_t red, uint32_t ir);   /* 100Hz 调用 */
int      ppg_algo_get_result(ppg_result_t *out);      /* 每 1s 取一次 */
void     ppg_algo_diag(float *ac_red, float *ac_ir, float *thresh, float *pi);

#endif /* __PPG_ALGO_H */
