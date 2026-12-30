#include "ppg_algo.h"
#include <string.h>
#include <stdlib.h>

/* ============================================================
 * PPG 实时算法（教学演示用，非医疗器械算法）
 *  3 秒/300 点滑动窗 DC -> IIR 带通(高通去基线漂移 + 低通抑高频噪声)
 *  -> 自适应包络阈值检峰 -> 最近 8 个 RR 间隔中值求心率
 *  -> 带通后 Red/IR 的 AC/DC 比值经验公式估算 SpO2 -> PI
 *  SpO2 = 110 - 25R 为经验公式，实际值需标定
 * ============================================================ */

typedef struct {
    uint32_t red[PPG_WINDOW_LEN];
    uint32_t ir[PPG_WINDOW_LEN];
    float    f_red[PPG_WINDOW_LEN];   /* 带通滤波后的 Red（去直流） */
    float    f_ir[PPG_WINDOW_LEN];    /* 带通滤波后的 IR（去直流） */
    int      head;
    int      count;

    uint32_t tick_ms;
    uint32_t last_peak_ms;
    uint32_t peak_time[8];
    int      peak_cnt;

    float    bp_red, bp_ir;           /* 去直流 + 低通后的 AC 波形 */
    float    hp_red, hp_ir;           /* 再经一阶高通去呼吸/移动慢漂移 */
    float    hp_red_prev, hp_ir_prev;
    float    prev, prev2;
    uint32_t prev_ir;
    float    peak_env;                /* 峰值包络 */
    float    sum_red, sum_ir;         /* 滑动窗口增量和，O(1) 维护 DC */
    float    last_ac_red, last_ac_ir, last_thresh;  /* 诊断快照 */
    float    hr_smooth, spo2_smooth;  /* 平滑后的实时值 */
    uint8_t  has_hr;

    ppg_result_t result;
} ppg_ctx_t;

static ppg_ctx_t s_ctx;

#define LP_ALPHA        0.18f        /* 一阶低通，fc≈3.2Hz@100Hz，抑制高频噪声 */
#define HP_ALPHA        0.95f        /* 一阶高通，fc≈0.8Hz@100Hz，抑制呼吸/手指慢漂移 */
#define REFRACTORY_MS   350U         /* 不应期 350ms，抑制重搏波重复计数 */
#define RR_MIN_MS       350U         /* 有效 RR 间隔 350~2000ms (30~171bpm) */
#define RR_MAX_MS       2000U
#define HR_MIN          30.0f
#define HR_MAX          200.0f
#define PI_MIN_VALID    0.05f        /* AC_ir/DC_ir < 0.05% 视为无有效信号 */
#define PEAK_TIMEOUT_MS 3000U        /* 超过 3s 无新峰则 HR 归零，避免旧值冻结 */
#define HR_SMOOTH_ALPHA 0.30f        /* 心率平滑系数 */
#define SP_SMOOTH_ALPHA 0.25f        /* 血氧平滑系数 */

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
static float sqrtf_local(float x)
{
    if (x <= 0.0f) return 0.0f;
    float g = x > 1.0f ? x * 0.5f : 1.0f;
    for (int i = 0; i < 8; ++i) g = 0.5f * (g + x / g);
    return g;
}
static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

/* 一阶低通：抑制高频噪声，输入已由滑动窗 DC 去直流，无 IIR 高通阶跃瞬态 */
static float lowpass(float ac, float *bp)
{
    *bp += LP_ALPHA * (ac - *bp);
    return *bp;
}

void ppg_algo_init(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));
}

/* 以当前样本为基准立即重建 3 秒窗口：窗口内历史值全部填成当前值，DC 立刻等于
   当前光强，滤波/包络/峰值状态清零。用于上电首帧、手指放上/拿开造成的 DC 阶跃，
   不需要再干等 3 秒窗口填满，也不会因反复清空而永远凑不满窗口。 */
static void ctx_rebase(ppg_ctx_t *c, uint32_t red, uint32_t ir)
{
    for (int i = 0; i < PPG_WINDOW_LEN; ++i) {
        c->red[i] = red;
        c->ir[i]  = ir;
        c->f_red[i] = 0.0f;
        c->f_ir[i]  = 0.0f;
    }
    c->head = 0;
    c->count = PPG_WINDOW_LEN;
    c->sum_red = (float)red * (float)PPG_WINDOW_LEN;
    c->sum_ir  = (float)ir  * (float)PPG_WINDOW_LEN;
    c->bp_red = 0.0f;
    c->bp_ir = 0.0f;
    c->hp_red = 0.0f;
    c->hp_ir = 0.0f;
    c->hp_red_prev = 0.0f;
    c->hp_ir_prev = 0.0f;
    c->prev = 0.0f;
    c->prev2 = 0.0f;
    c->peak_env = 0.0f;
    c->peak_cnt = 0;
    c->last_peak_ms = c->tick_ms;
    c->has_hr = 0;
    c->hr_smooth = 0.0f;
    c->spo2_smooth = 0.0f;
    c->result.hr = 0.0f;
    c->result.spo2 = 0.0f;
    c->result.pi = 0.0f;
    c->result.quality = 0;
    c->result.valid = 0;
}

void ppg_algo_push(uint32_t red, uint32_t ir)
{
    ppg_ctx_t *c = &s_ctx;
    const uint32_t step_ms = 1000U / PPG_SAMPLE_RATE_HZ;

    /* 首帧，或相邻样本跳变 >20% DC 且 >500（手指放上/拿开/明显移动）：立即重定基线 */
    int first = (c->count == 0);
    int jump = 0;
    if (!first && c->prev_ir > 0) {
        float cur = (float)ir;
        float prev = (float)c->prev_ir;
        float diff = cur > prev ? cur - prev : prev - cur;
        float dc_ref = c->sum_ir / (float)c->count;
        jump = (diff > dc_ref * 0.20f && diff > 500.0f);
    }
    if (first || jump) {
        ctx_rebase(c, red, ir);
        c->prev_ir = ir;
        c->tick_ms += step_ms;
        return;                         /* 本帧只建立基线，下一帧开始输出 AC */
    }
    c->prev_ir = ir;

    int pos = c->head;
    uint32_t old_r = c->red[pos], old_i = c->ir[pos];
    c->red[pos] = red;
    c->ir[pos]  = ir;
    c->head = (pos + 1) % PPG_WINDOW_LEN;
    c->sum_red += (float)red - (float)old_r;
    c->sum_ir  += (float)ir  - (float)old_i;
    c->tick_ms += step_ms;

    /* 当前窗口 DC 均值（3 秒滑动窗，O(1) 增量维护，count 恒为 300） */
    float ir_dc = c->sum_ir / (float)c->count;
    float red_dc = c->sum_red / (float)c->count;
    if (ir_dc < 1.0f) ir_dc = 1.0f;
    if (red_dc < 1.0f) red_dc = 1.0f;

    /* 滑动窗 DC 去直流 + 一阶低通抑高频 + 一阶高通抑呼吸/移动慢漂移。
       DC 阶跃已在 rebase 时消除，高通不会再产生大幅瞬态 */
    float ac_r = lowpass((float)red - red_dc, &c->bp_red);
    float ac_i = lowpass((float)ir  - ir_dc,  &c->bp_ir);
    c->hp_red = HP_ALPHA * (c->hp_red + ac_r - c->hp_red_prev);
    c->hp_red_prev = ac_r;
    c->hp_ir  = HP_ALPHA * (c->hp_ir  + ac_i - c->hp_ir_prev);
    c->hp_ir_prev  = ac_i;
    float f_r = c->hp_red;
    float f_i = c->hp_ir;
    c->f_red[pos] = f_r;
    c->f_ir[pos]  = f_i;

    /* 包络跟踪：上升快、下降慢（0.996^100≈0.67/秒）；上限 8% DC，
       任何瞬态都不能把阈值推到正常脉搏幅度之上 */
    if (f_i > c->peak_env) {
        float step = (f_i - c->peak_env) * 0.30f;
        float cap  = ir_dc * 0.02f;            /* 每样本最多上升 2% DC */
        if (cap < 20.0f) cap = 20.0f;
        if (step > cap) step = cap;
        c->peak_env += step;
    } else {
        c->peak_env *= 0.996f;
    }
    float env_cap = ir_dc * 0.08f;
    if (c->peak_env > env_cap) c->peak_env = env_cap;

    float thresh = c->peak_env * 0.38f;
    float floor  = ir_dc * 0.0005f;            /* 噪声底按 DC 0.05% 自适应，兼顾弱脉搏 */
    if (floor < 5.0f) floor = 5.0f;
    if (thresh < floor) thresh = floor;

    /* 局部峰值：超过自适应阈值、幅度不超过 15% DC（排除运动伪迹）、满足不应期 */
    if (c->prev2 < c->prev && c->prev > f_i && c->prev > thresh &&
        c->prev < ir_dc * 0.15f &&
        (c->tick_ms - c->last_peak_ms) >= REFRACTORY_MS) {
        c->last_peak_ms = c->tick_ms;
        c->peak_time[c->peak_cnt % 8] = c->tick_ms;
        c->peak_cnt++;
    }
    c->prev2 = c->prev;
    c->prev  = f_i;
    c->last_thresh = thresh;
}

int ppg_algo_get_result(ppg_result_t *out)
{
    ppg_ctx_t *c = &s_ctx;
    if (c->count < PPG_WINDOW_LEN) return 0;   /* 窗口未满不出结果 */

    float red_dc = c->sum_red / (float)c->count;
    float ir_dc  = c->sum_ir  / (float)c->count;
    if (red_dc < 1.0f || ir_dc < 1.0f) return 0;

    /* AC 用带通滤波后的 RMS：已剔除基线漂移与高频噪声，比原始窗口 RMS 稳定 */
    float red_ac2 = 0, ir_ac2 = 0;
    for (int i = 0; i < c->count; i++) {
        red_ac2 += c->f_red[i] * c->f_red[i];
        ir_ac2  += c->f_ir[i]  * c->f_ir[i];
    }
    float red_ac = sqrtf_local(red_ac2 / (float)c->count);
    float ir_ac  = sqrtf_local(ir_ac2 / (float)c->count);
    c->last_ac_red = red_ac;
    c->last_ac_ir  = ir_ac;
    /* PI 始终输出实测值，即使尚未判定有效，也便于界面实时观察信号强弱 */
    c->result.pi = (ir_ac / ir_dc) * 100.0f;

    /* 心率：最近 8 个峰的 RR 间隔中值，剔除异常间隔；超过 3s 无峰归零 */
    float hr_now = 0.0f;
    if (c->peak_cnt >= 3 && (c->tick_ms - c->last_peak_ms) <= PEAK_TIMEOUT_MS) {
        uint32_t rr[8];
        int n = 0;
        int total = c->peak_cnt > 8 ? 8 : c->peak_cnt;
        for (int k = 1; k < total; k++) {
            uint32_t t1 = c->peak_time[(c->peak_cnt - k - 1 + 8) % 8];
            uint32_t t2 = c->peak_time[(c->peak_cnt - k + 8) % 8];
            uint32_t d = t2 > t1 ? (t2 - t1) : 0;
            if (d >= RR_MIN_MS && d <= RR_MAX_MS) rr[n++] = d;
        }
        if (n > 0) {
            qsort(rr, (size_t)n, sizeof(uint32_t), cmp_u32);
            hr_now = clampf(60000.0f / (float)rr[n / 2], HR_MIN, HR_MAX);
        }
    }

    if (hr_now > 0.0f) {
        if (c->has_hr) c->hr_smooth += HR_SMOOTH_ALPHA * (hr_now - c->hr_smooth);
        else           { c->hr_smooth = hr_now; c->has_hr = 1; }
    } else {
        c->has_hr = 0;
        c->hr_smooth = 0.0f;
    }
    c->result.hr = c->hr_smooth;

    /* 血氧：经验公式 R=(AC_red/DC_red)/(AC_ir/DC_ir), SpO2=110-25R */
    if (c->result.hr >= HR_MIN && red_ac > 1.0f && ir_ac > 1.0f) {
        float R = (red_ac / red_dc) / (ir_ac / ir_dc);
        float sp_now = clampf(110.0f - 25.0f * R, 70.0f, 100.0f);
        if (c->result.spo2 >= 70.0f) c->spo2_smooth += SP_SMOOTH_ALPHA * (sp_now - c->spo2_smooth);
        else                          c->spo2_smooth = sp_now;
        c->result.spo2 = c->spo2_smooth;
    } else {
        c->result.spo2 = 0.0f;
        c->spo2_smooth = 0.0f;
    }

    /* 信号质量：PI 过低或没有有效心率时判定无效，不参与报警 */
    if (c->result.pi < PI_MIN_VALID || c->result.hr < HR_MIN) {
        c->result.quality = 0;
        c->result.valid = 0;
    } else {
        c->result.quality = (c->result.pi > 0.5f) ? 2 : 1;
        c->result.valid = 1;
    }

    *out = c->result;
    return 1;
}

void ppg_algo_diag(float *ac_red, float *ac_ir, float *thresh, float *pi)
{
    if (ac_red) *ac_red = s_ctx.last_ac_red;
    if (ac_ir)  *ac_ir  = s_ctx.last_ac_ir;
    if (thresh) *thresh = s_ctx.last_thresh;
    if (pi)     *pi     = s_ctx.result.pi;
}
