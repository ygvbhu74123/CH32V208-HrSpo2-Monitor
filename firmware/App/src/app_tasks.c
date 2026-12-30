#include "app_tasks.h"
#include "bsp_conf.h"
#include "max30102.h"
#include "ppg_algo.h"
#include "w25q32.h"
#include <string.h>

/* ============================================================
 * 裸机协作式五任务调度（无 RTOS 依赖，可直接烧录运行）
 * 保留与总体方案一致的任务划分和队列，后续如要迁 FreeRTOS
 * 只需把主循环换成 xTaskCreate，业务函数基本可原样复用。
 * ============================================================ */

volatile uint8_t  g_acq_running    = 1;
volatile uint8_t  g_upload_enabled = 1;
volatile uint16_t g_hr_high        = 120;
volatile uint8_t  g_spo2_low       = 94;
volatile uint32_t g_mcu_epoch_s    = 0;
volatile uint32_t g_sync_millis    = 0;
result_msg_t      g_latest_result  = {0};

/* ---------- 轻量环形队列 ---------- */
#define SAMPLE_Q_CAP   128
#define RESULT_Q_CAP   8
#define STORAGE_Q_CAP  16
#define ALARM_Q_CAP    8

typedef struct {
    sensor_sample_t buf[SAMPLE_Q_CAP];
    uint16_t head, tail;
} sample_q_t;

typedef struct {
    result_msg_t buf[RESULT_Q_CAP];
    uint16_t head, tail;
} result_q_t;

typedef struct {
    storage_event_t buf[STORAGE_Q_CAP];
    uint16_t head, tail;
} storage_q_t;

typedef struct {
    flash_event_t buf[ALARM_Q_CAP];
    uint16_t head, tail;
} alarm_q_t;

static sample_q_t s_sample_q, s_upload_q;
static result_q_t s_result_q;
static storage_q_t s_storage_q;
static alarm_q_t   s_alarm_q;

static int sample_push(sample_q_t *q, const sensor_sample_t *v)
{
    uint16_t next = (uint16_t)((q->head + 1U) % SAMPLE_Q_CAP);
    if (next == q->tail) return 0;
    q->buf[q->head] = *v;
    q->head = next;
    return 1;
}
static int sample_pop(sample_q_t *q, sensor_sample_t *v)
{
    if (q->head == q->tail) return 0;
    *v = q->buf[q->tail];
    q->tail = (uint16_t)((q->tail + 1U) % SAMPLE_Q_CAP);
    return 1;
}
static int result_push(const result_msg_t *v)
{
    uint16_t next = (uint16_t)((s_result_q.head + 1U) % RESULT_Q_CAP);
    if (next == s_result_q.tail) return 0;
    s_result_q.buf[s_result_q.head] = *v;
    s_result_q.head = next;
    return 1;
}
static int result_pop(result_msg_t *v)
{
    if (s_result_q.head == s_result_q.tail) return 0;
    *v = s_result_q.buf[s_result_q.tail];
    s_result_q.tail = (uint16_t)((s_result_q.tail + 1U) % RESULT_Q_CAP);
    return 1;
}
static int storage_push(const storage_event_t *v)
{
    uint16_t next = (uint16_t)((s_storage_q.head + 1U) % STORAGE_Q_CAP);
    if (next == s_storage_q.tail) return 0;
    s_storage_q.buf[s_storage_q.head] = *v;
    s_storage_q.head = next;
    return 1;
}
static int storage_pop(storage_event_t *v)
{
    if (s_storage_q.head == s_storage_q.tail) return 0;
    *v = s_storage_q.buf[s_storage_q.tail];
    s_storage_q.tail = (uint16_t)((s_storage_q.tail + 1U) % STORAGE_Q_CAP);
    return 1;
}
static int alarm_push(const flash_event_t *v)
{
    uint16_t next = (uint16_t)((s_alarm_q.head + 1U) % ALARM_Q_CAP);
    if (next == s_alarm_q.tail) return 0;
    s_alarm_q.buf[s_alarm_q.head] = *v;
    s_alarm_q.head = next;
    return 1;
}
static int alarm_pop(flash_event_t *v)
{
    if (s_alarm_q.head == s_alarm_q.tail) return 0;
    *v = s_alarm_q.buf[s_alarm_q.tail];
    s_alarm_q.tail = (uint16_t)((s_alarm_q.tail + 1U) % ALARM_Q_CAP);
    return 1;
}

/* ---------- 后台清空事件（避免 CMD_CLEAR_EVENTS 等 ACK 超时）---------- */
static volatile uint8_t s_bg_clearing = 0;
static uint32_t s_bg_sector = 0;

void app_start_bg_clear(void)
{
    flash_event_clear_begin();   /* 立即让逻辑计数归零 */
    s_bg_sector = 0;
    s_bg_clearing = 1;
}
int app_is_clearing(void) { return s_bg_clearing ? 1 : 0; }

int app_uart_tx(const uint8_t *buf, uint16_t len)
{
    return bsp_uart_send(buf, len);
}

/* ---------- TaskSensor：10ms 周期读 FIFO ---------- */
static void TaskSensor(void)
{
    if (!g_acq_running) return;

    max30102_sample_t buf[16];
    int n = max30102_read_fifo(buf, 16);   /* 裸机单线程，I2C 无需加锁 */
    if (n <= 0) return;

    uint32_t now = bsp_millis();
    for (int i = 0; i < n; ++i) {
        sensor_sample_t s = { .ts_ms = now, .red = buf[i].red, .ir = buf[i].ir };
        sample_push(&s_sample_q, &s);
        if (g_upload_enabled) sample_push(&s_upload_q, &s);
    }
}

/* ---------- 实时波形缓冲（供 LCD 示波器区显示，每 4 个样本取 1 点） ---------- */
#define WAVE_LEN        56
#define WAVE_DECIMATE   4
static uint32_t s_wave_ir[WAVE_LEN];
static uint8_t  s_wave_head = 0;
static uint8_t  s_wave_filled = 0;
static uint8_t  s_wave_div = 0;

/* ---------- TaskProcess：滤波/峰值/HR/SpO2/PI + 越限报警 ---------- */
static uint32_t s_last_algo_ms = 0;
static uint32_t s_last_sample_ms = 0;
static uint32_t s_last_result_ms = 0;
static uint8_t  s_last_alarm = 0;
static uint32_t s_flash_id = 0;
static int      s_sensor_init_rc = -99;
int app_sensor_ok(void) { return (s_sensor_init_rc == 0) ? 1 : 0; }

/* 最近 60 秒心率统计（LCD 历史页） */
static float    s_hr_max = 0, s_hr_min = 0, s_hr_sum = 0;
static uint16_t s_hr_cnt = 0;
static uint32_t s_stat_start_ms = 0;

static void TaskProcess(void)
{
    uint32_t now = bsp_millis();
    sensor_sample_t s;

    /* 以 100Hz 节奏把样本喂给算法，并每 4 点抽样供 LCD 实时波形显示 */
    while (sample_pop(&s_sample_q, &s)) {
        ppg_algo_push(s.red, s.ir);
        if (++s_wave_div >= WAVE_DECIMATE) {
            s_wave_div = 0;
            s_wave_ir[s_wave_head] = s.ir;
            s_wave_head = (uint8_t)((s_wave_head + 1U) % WAVE_LEN);
            if (s_wave_filled < WAVE_LEN) s_wave_filled++;
        }
        s_last_algo_ms = now;
        s_last_sample_ms = now;
    }

    if (now - s_last_result_ms < 1000) return;
    s_last_result_ms = now;

    ppg_result_t r;
    /* 超过 1.5s 没有新样本，或算法尚未准备好时，也照常上报一帧全零结果：
       保证上位机每秒都能收到 CMD_RESULT(0x03)，而不是长时间一帧没有 */
    if ((s_last_sample_ms == 0) || (now - s_last_sample_ms > 1500)) {
        r.hr = 0.0f; r.spo2 = 0.0f; r.pi = 0.0f;
        r.quality = 0; r.valid = 0;
    } else if (!ppg_algo_get_result(&r)) {
        r.hr = 0.0f; r.spo2 = 0.0f; r.pi = 0.0f;
        r.quality = 0; r.valid = 0;
    }

    result_msg_t m = {
        .ts_ms   = now,
        .hr      = r.hr,
        .spo2    = r.spo2,
        .pi      = r.pi,
        .quality = r.quality,
        .valid   = r.valid,
    };
    g_latest_result = m;
    (void)result_push(&m);

    /* 60 秒滚动统计 */
    if (now - s_stat_start_ms >= 60000) {
        s_stat_start_ms = now;
        s_hr_max = s_hr_min = s_hr_sum = 0;
        s_hr_cnt = 0;
    }
    if (r.valid) {
        if (s_hr_cnt == 0) { s_hr_max = s_hr_min = r.hr; }
        else {
            if (r.hr > s_hr_max) s_hr_max = r.hr;
            if (r.hr < s_hr_min) s_hr_min = r.hr;
        }
        s_hr_sum += r.hr;
        s_hr_cnt++;
    }

    /* 越限报警：只在状态由正常变为报警时写 Flash + 推 Qt，避免频繁写 */
    uint8_t alarm = (r.valid && (r.hr > g_hr_high || r.spo2 < g_spo2_low)) ? 1 : 0;
    if (alarm && !s_last_alarm) {
        storage_event_t e = {
            .type  = (r.hr > g_hr_high) ? 1 : 2,
            .ts_ms = now,
            .hr    = r.hr,
            .spo2  = r.spo2,
            .pi    = r.pi,
        };
        (void)storage_push(&e);
    }
    s_last_alarm = alarm;
    (void)s_last_algo_ms;
}

/* ---------- TaskComm：下行解析 + 100ms PPG 批量 + 1Hz 结果 + 报警推送 ---------- */
static uint32_t s_last_upload_ms = 0;
/* 上行帧 SEQ 从 0x8000 起，与 Qt 下行命令 SEQ(从 0 递增) 错开，
   避免上位机单序列 dedup 把 ACK 与上传帧误判为重复帧 */
static uint16_t s_tx_seq = 0x8000;
static uint8_t  s_frame_buf[PROTO_MAX_PAYLOAD + 16];

static void send_alarm_frame(const flash_event_t *e)
{
    uint8_t p[12];
    p[0] = (uint8_t)(e->ts_sec & 0xFF);
    p[1] = (uint8_t)(e->ts_sec >> 8);
    p[2] = (uint8_t)(e->ts_sec >> 16);
    p[3] = (uint8_t)(e->ts_sec >> 24);
    p[4] = e->type;
    p[5] = (uint8_t)(e->hr_x10 & 0xFF);     p[6]  = (uint8_t)(e->hr_x10 >> 8);
    p[7] = (uint8_t)(e->spo2_x10 & 0xFF);   p[8]  = (uint8_t)(e->spo2_x10 >> 8);
    p[9] = (uint8_t)(e->pi_x10 & 0xFF);     p[10] = (uint8_t)(e->pi_x10 >> 8);
    p[11] = 0;  /* 保留：Qt parseEvents 严格按 12B/条切分 */
    int n = proto_build_frame(CMD_ALARM_EVENT, s_tx_seq++, p, 12, s_frame_buf, sizeof(s_frame_buf));
    if (n > 0) (void)app_uart_tx(s_frame_buf, (uint16_t)n);
}

static void TaskComm(void)
{
    /* 1) 解析所有已收到的下行字节 */
    uint8_t b;
    static protocol_frame_t frame;
    while (bsp_uart_read_byte(&b)) {
        if (proto_feed_byte(b, &frame)) {
            proto_handle_frame(&frame);
        }
    }

    /* 2) 报警事件实时推送 */
    flash_event_t ae;
    if (alarm_pop(&ae)) send_alarm_frame(&ae);

    /* 3) 100ms 批量上传 PPG + 1Hz 结果 */
    uint32_t now = bsp_millis();
    if (now - s_last_upload_ms < 100) return;
    s_last_upload_ms = now;

    if (g_upload_enabled) {
        sensor_sample_t batch[10];
        int n = 0;
        while (n < 10 && sample_pop(&s_upload_q, &batch[n])) n++;
        if (n > 0) {
            int len = proto_build_ppg(batch, n, s_tx_seq++, s_frame_buf, sizeof(s_frame_buf));
            if (len > 0) (void)app_uart_tx(s_frame_buf, (uint16_t)len);
        }
    } else {
        /* 关闭上传时也要排空队列，防止恢复上传时发旧波形 */
        sensor_sample_t dummy;
        while (sample_pop(&s_upload_q, &dummy)) { }
    }

    result_msg_t r;
    if (result_pop(&r)) {
        int len = proto_build_result(&r, s_tx_seq++, s_frame_buf, sizeof(s_frame_buf));
        if (len > 0) (void)app_uart_tx(s_frame_buf, (uint16_t)len);
    }
}

/* ---------- TaskUI：100ms 按键 + LCD + 蜂鸣器/LED ---------- */
static uint8_t s_page = 0;
#define UI_PAGE_COUNT   3
#define UI_PAGE_MAIN    0
#define UI_PAGE_STATS   1
#define UI_PAGE_SET     2
static uint8_t s_set_sel = 0;          /* 设置页当前选中项：0=心率报警上限 1=血氧报警下限 */
static uint32_t s_cfg_dirty_ms = 0;
static uint32_t s_last_ui_ms = 0;

/* ============================================================
 * ST7789 卡片式 UI：深色底 + 卡片 + 大号数值 + 实时波形
 * 文本槽缓存：内容/颜色不变时零 SPI；变化时只重绘该槽并铺同色底，
 * 位数变化不留残影，也不会整屏清屏导致闪烁。
 * ============================================================ */
#define C_BG        0x0841U   /* 全局背景：近黑 */
#define C_BAR       0x10A2U   /* 顶栏 / 波形区底 */
#define C_CARD      0x18C3U   /* 卡片底 */
#define C_LINE      0x2945U   /* 卡片边框 */
#define C_TEXT      0xFFFFU   /* 主文字：白 */
#define C_DIM       0x8410U   /* 次要文字：灰 */
#define C_MUTED     0x52AAU   /* 无效数值：暗灰 */
#define C_RED       0xF800U   /* 心率主题：红 */
#define C_CYAN      0x07FFU   /* 血氧主题：青 */
#define C_GREEN     0x07E0U
#define C_YELLOW    0xFFE0U

#define UI_SLOT_N   24
#define UI_TEXT_MAX 48
typedef struct {
    uint8_t  valid;
    char     text[UI_TEXT_MAX];      /* UTF-8，一个汉字 3 字节 */
    uint16_t fg, bg;
    int16_t  x, y, maxw;
    uint8_t  scale;
} ui_slot_t;

static ui_slot_t s_slots[UI_SLOT_N];
static uint8_t   s_lcd_page_drawn = 0xFF;
static uint16_t  s_ui_dot_color = 0;

static void ui_draw_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color)
{
    bsp_lcd_fill_rect(x, y, w, 1, color);
    bsp_lcd_fill_rect(x, (int16_t)(y + h - 1), w, 1, color);
    bsp_lcd_fill_rect(x, y, 1, h, color);
    bsp_lcd_fill_rect((int16_t)(x + w - 1), y, 1, h, color);
}

/* 卡片：底色 + 左侧主题色竖条 + 1px 边框 */
static void ui_card(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t accent)
{
    bsp_lcd_fill_rect(x, y, w, h, C_CARD);
    bsp_lcd_fill_rect(x, y, 5, h, accent);
    ui_draw_rect(x, y, w, h, C_LINE);
}

/* 文本槽：变化才刷 SPI；先铺同色底再写字，文本变短不会残留旧字。
   支持 UTF-8 中文；清洗宽度不足时自动扩展到实际文字宽度，避免截断 */
static void ui_text(int id, int16_t x, int16_t y, int16_t maxw, uint8_t scale,
                    const char *text, uint16_t fg, uint16_t bg)
{
    if (id < 0 || id >= UI_SLOT_N) return;
    ui_slot_t *s = &s_slots[id];
    int16_t tw = (int16_t)bsp_lcd_text_width(text, scale);
    int16_t ew = tw > maxw ? tw : maxw;
    if (x + ew > (int16_t)BSP_LCD_W) ew = (int16_t)((int16_t)BSP_LCD_W - x);
    if (s->valid && s->x == x && s->y == y && s->maxw == ew && s->scale == scale &&
        s->fg == fg && s->bg == bg && strcmp(s->text, text) == 0)
        return;
    /* 居中/动态定位的文字宽度变化时起始 x 会移动：先把旧位置整块擦掉，
       否则旧像素残留会叠成“灌灌注%”这类重影 */
    if (s->valid && (s->x != x || s->y != y || s->maxw != ew || s->scale != scale || s->bg != bg)) {
        bsp_lcd_fill_rect(s->x, s->y, s->maxw, (int16_t)bsp_lcd_text_height(s->scale), s->bg);
    }
    s->valid = 1;
    s->x = x; s->y = y; s->maxw = ew; s->scale = scale;
    s->fg = fg; s->bg = bg;
    strncpy(s->text, text, sizeof(s->text) - 1);
    s->text[sizeof(s->text) - 1] = '\0';

    bsp_lcd_fill_rect(x, y, ew, (int16_t)bsp_lcd_text_height(scale), bg);
    bsp_lcd_show_text_ex(x, y, text, fg, bg, scale);
}

static void ui_time_str(uint32_t now, char *buf, int n)
{
    if (g_mcu_epoch_s) {
        uint32_t epoch = g_mcu_epoch_s + (now - g_sync_millis) / 1000U + 8U * 3600U;
        snprintf(buf, (size_t)n, "%02u:%02u:%02u",
                 (unsigned)((epoch / 3600U) % 24U),
                 (unsigned)((epoch / 60U) % 60U),
                 (unsigned)(epoch % 60U));
    } else {
        snprintf(buf, (size_t)n, "--:--:--");
    }
}

/* 实时 PPG 波形区：只清内部小矩形后画最近 56 点 IR 曲线，不碰文字与卡片 */
static void ui_draw_wave(int x, int y, int w, int h)
{
    bsp_lcd_fill_rect((int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, C_BAR);
    bsp_lcd_fill_rect((int16_t)x, (int16_t)(y + h / 2), (int16_t)w, 1, 0x2104); /* 中线 */
    if (s_wave_filled < 8) {
        const char *wt = "等待波形";
        int tw = bsp_lcd_text_width(wt, 2);
        int th = bsp_lcd_text_height(2);
        bsp_lcd_show_text_ex(x + (w - tw) / 2, y + (h - th) / 2, wt, 0x8410, C_BAR, 2);
        return;
    }
    uint32_t mn = 0xFFFFFFFFU, mx = 0;
    for (int i = 0; i < WAVE_LEN; ++i) {
        if (s_wave_ir[i] < mn) mn = s_wave_ir[i];
        if (s_wave_ir[i] > mx) mx = s_wave_ir[i];
    }
    uint32_t span = mx - mn;
    if (span < 20U) span = 20U;   /* 平线时不把噪声放大成假脉搏 */
    int16_t prev_y = -1;
    for (int i = 0; i < s_wave_filled; ++i) {
        int idx = (s_wave_head - s_wave_filled + i + WAVE_LEN) % WAVE_LEN;
        int px = x + (i * w) / WAVE_LEN;
        int py = y + h - 3 - (int)(((s_wave_ir[idx] - mn) * (uint32_t)(h - 6)) / span);
        if (prev_y >= 0) {
            int top = py < prev_y ? py : prev_y;
            int bot = py > prev_y ? py : prev_y;
            bsp_lcd_fill_rect((int16_t)px, (int16_t)top, 2, (int16_t)(bot - top + 2), C_GREEN);
        }
        prev_y = (int16_t)py;
    }
}

static void ui_key_handler(void)
{
    uint8_t changed = 0;
    if (bsp_key_read(1)) { s_page = (uint8_t)((s_page + 1) % UI_PAGE_COUNT); while (bsp_key_read(1)) bsp_delay_ms(5); }
    if (bsp_key_read(2)) {
        if (s_page == UI_PAGE_SET) s_set_sel ^= 1;          /* 设置页：KEY2 切换要调整的阈值 */
        else                       g_acq_running = !g_acq_running;   /* 其他页：KEY2 仍为采集开关 */
        while (bsp_key_read(2)) bsp_delay_ms(5);
    }
    if (bsp_key_read(3)) {
        if (s_page == UI_PAGE_SET && s_set_sel == 0) {
            if (g_hr_high > 30) g_hr_high--;
        } else {
            if (g_spo2_low > 70) g_spo2_low--;
        }
        while (bsp_key_read(3)) bsp_delay_ms(5);
        changed = 1;
    }
    if (bsp_key_read(4)) {
        if (s_page == UI_PAGE_SET && s_set_sel == 0) {
            if (g_hr_high < 200) g_hr_high++;
        } else {
            if (g_spo2_low < 100) g_spo2_low++;
        }
        while (bsp_key_read(4)) bsp_delay_ms(5);
        changed = 1;
    }
    if (changed) s_cfg_dirty_ms = bsp_millis();

    /* 按键调阈值 2s 后统一写一次 Flash，避免频繁擦写 */
    if (s_cfg_dirty_ms && (bsp_millis() - s_cfg_dirty_ms > 2000)) {
        s_cfg_dirty_ms = 0;
        flash_config_t cfg = { .hr_high = g_hr_high, .spo2_low = g_spo2_low };
        bsp_spi_lock();
        (void)flash_config_save(&cfg);
        bsp_spi_unlock();
    }
}

static const char *const s_page_names[UI_PAGE_COUNT] = { "主页", "统计", "设置" };
static uint8_t s_set_sel_drawn = 0xFF;

/* ---------------- 页面框架：切页时才清屏并绘制静态卡片，运行中不碰 ---------------- */
static void ui_draw_page_frame(int page)
{
    char pb[32];
    bsp_lcd_clear(C_BG);
    memset(s_slots, 0, sizeof(s_slots));
    s_ui_dot_color = 0;

    /* 顶栏 */
    bsp_lcd_fill_rect(0, 0, (int16_t)BSP_LCD_W, 26, C_BAR);
    ui_text(0, 22, 5, 102, 2, "心率血氧监测", C_TEXT, C_BAR);

    switch (page) {
    case 0:   /* 主页：心率 / 血氧 / 灌注指数 / 信号质量 + 波形 */
        ui_card(8, 30, 224, 82, C_RED);
        ui_card(8, 116, 224, 84, C_CYAN);
        ui_text(2, 20, 38, 80, 2, "心率", C_DIM, C_CARD);
        ui_text(4, 160, 88, 40, 2, "bpm", C_DIM, C_CARD);
        ui_text(5, 20, 124, 80, 2, "血氧", C_DIM, C_CARD);
        ui_text(7, 160, 176, 20, 2, "%", C_DIM, C_CARD);
        bsp_lcd_fill_rect(8, 204, 110, 26, C_CARD);
        bsp_lcd_fill_rect(122, 204, 110, 26, C_CARD);
        bsp_lcd_fill_rect(8, 234, 224, 62, C_BAR);
        ui_draw_rect(8, 234, 224, 62, C_LINE);
        break;

    case 1:   /* 最近 60 秒心率统计 */
        ui_card(8, 32, 224, 82, C_RED);
        ui_card(8, 118, 224, 82, C_RED);
        ui_card(8, 204, 224, 86, C_GREEN);
        ui_text(2, 22, 38, 70, 2, "心率最高", C_DIM, C_CARD);
        ui_text(3, 22, 124, 70, 2, "心率最低", C_DIM, C_CARD);
        ui_text(4, 22, 210, 70, 2, "平均心率", C_DIM, C_CARD);
        ui_text(5, 160, 90, 40, 2, "bpm", C_DIM, C_CARD);
        ui_text(6, 160, 174, 40, 2, "bpm", C_DIM, C_CARD);
        ui_text(7, 160, 260, 40, 2, "bpm", C_DIM, C_CARD);
        break;

    case 2: { /* 阈值设置：心率上限 / 血氧下限，KEY2 切换选中项 */
        ui_card(8, 34, 224, 100, C_RED);
        ui_card(8, 140, 224, 100, C_CYAN);
        ui_text(2, 22, 42, 154, 2, "心率报警上限", C_DIM, C_CARD);
        ui_text(4, 160, 90, 40, 2, "bpm", C_DIM, C_CARD);
        ui_text(5, 22, 148, 166, 2, "血氧报警下限", C_DIM, C_CARD);
        ui_text(7, 160, 198, 20, 2, "%", C_DIM, C_CARD);
        const char *h1 = "KEY3:减  KEY4:加";
        int w1 = bsp_lcd_text_width(h1, 2);
        ui_text(10, (int16_t)((240 - w1) / 2), 252, (int16_t)w1, 2, h1, C_DIM, C_BG);
        const char *h2 = "KEY2:切换 KEY1:切页";
        int w2 = bsp_lcd_text_width(h2, 2);
        ui_text(11, (int16_t)((240 - w2) / 2), 274, (int16_t)w2, 2, h2, C_DIM, C_BG);
        break;
    }

    default:
        break;
    }

    /* 底栏：4 个页码圆点 + “页面名 第几页/共几页”，切页立即可见 */
    bsp_lcd_fill_rect(0, 300, (int16_t)BSP_LCD_W, 20, C_BAR);
    bsp_lcd_fill_rect(0, 300, (int16_t)BSP_LCD_W, 1, C_LINE);
    for (uint8_t i = 0; i < UI_PAGE_COUNT; ++i) {
        uint16_t dc = (i == page) ? C_YELLOW : 0x52AAU;
        bsp_lcd_fill_rect((int16_t)(12 + i * 14), 307, 6, 6, dc);
    }
    snprintf(pb, sizeof(pb), "%s %u/%u",
             s_page_names[page], (unsigned)(page + 1), (unsigned)UI_PAGE_COUNT);
    ui_text(20, 130, 303, 102, 2, pb, C_TEXT, C_BAR);
}

/* 顶栏动态：时钟 + 状态点（绿=正常 红=报警 灰=无有效信号） */
static void ui_update_header(uint32_t now, int alarm)
{
    char tb[16];
    ui_time_str(now, tb, sizeof(tb));
    ui_text(1, 142, 6, 94, 2, tb, C_YELLOW, C_BAR);

    uint16_t dot = alarm ? C_RED : (g_latest_result.valid ? C_GREEN : C_DIM);
    if (dot != s_ui_dot_color) {
        s_ui_dot_color = dot;
        bsp_lcd_fill_rect(8, 9, 8, 8, dot);
    }
}

/* 主页动态：HR / SpO2 大数字 + PI + 质量胶囊 + 波形 */
static void ui_update_live(const result_msg_t *r, int alarm, uint32_t now)
{
    char b[24];
    const char *qt;
    uint16_t qc;

    if (r->valid) {
        int hr = (int)(r->hr + 0.5f);
        if (hr > 999) hr = 999;
        snprintf(b, sizeof(b), "%03d", hr);
        ui_text(3, 22, 58, 125, 7, b, C_RED, C_CARD);
    } else {
        ui_text(3, 22, 58, 125, 7, "---", C_MUTED, C_CARD);
    }

    if (r->valid) {
        int sp = (int)(r->spo2 + 0.5f);
        if (sp > 100) sp = 100;
        snprintf(b, sizeof(b), "%03d", sp);
        ui_text(6, 22, 150, 125, 7, b, C_CYAN, C_CARD);
    } else {
        ui_text(6, 22, 150, 125, 7, "---", C_MUTED, C_CARD);
    }

    {
        /* newlib-nano 默认不支持 %f（会丢失小数部分只剩“灌注%”），
           这里改用整数定点：PI×100 后按 整数.%02u 拼接 */
        float pi = r->pi;
        if (!(pi >= 0.0f)) pi = 0.0f;                          /* NaN / 负值归零 */
        if (pi > 99.99f) {
            snprintf(b, sizeof(b), "灌注>99%%");
        } else {
            unsigned x100 = (unsigned)(pi * 100.0f + 0.5f);
            if (x100 > 9999U) x100 = 9999U;
            snprintf(b, sizeof(b), "灌注%u.%02u%%", x100 / 100U, x100 % 100U);
        }
    }
    {
        int tw = bsp_lcd_text_width(b, 2);
        int px = 8 + (110 - tw) / 2;
        if (px < 10) px = 10;
        ui_text(8, (int16_t)px, 209, 100, 2, b, C_YELLOW, C_CARD);
    }

    if (alarm) {
        qt = "报警!";                                  /* 红白交替闪烁提示 */
        qc = ((now / 400U) & 1U) ? C_RED : C_TEXT;
    } else if (!r->valid) {
        qt = "等待信号"; qc = C_DIM;
    } else if (r->quality >= 2) {
        qt = "信号优"; qc = C_GREEN;
    } else if (r->quality == 1) {
        qt = "信号良"; qc = C_YELLOW;
    } else {
        qt = "等待信号"; qc = C_DIM;
    }
    {
        int tw = bsp_lcd_text_width(qt, 2);
        int qx = 122 + (110 - tw) / 2;
        if (qx < 124) qx = 124;
        ui_text(9, (int16_t)qx, 209, 82, 2, qt, qc, C_CARD);
    }

    ui_draw_wave(10, 236, 220, 58);
}

static void ui_update_stats(void)
{
    char b[8];
    int v;

    if (s_hr_cnt == 0) {
        ui_text(10, 24, 58, 125, 7, "---", C_MUTED, C_CARD);
        ui_text(11, 24, 142, 125, 7, "---", C_MUTED, C_CARD);
        ui_text(12, 24, 228, 125, 7, "---", C_MUTED, C_CARD);
        return;
    }
    v = (int)(s_hr_max + 0.5f); if (v > 999) v = 999;
    snprintf(b, sizeof(b), "%03d", v);
    ui_text(10, 24, 58, 125, 7, b, C_RED, C_CARD);

    v = (int)(s_hr_min + 0.5f); if (v > 999) v = 999;
    snprintf(b, sizeof(b), "%03d", v);
    ui_text(11, 24, 142, 125, 7, b, C_RED, C_CARD);

    v = (int)(s_hr_sum / (float)s_hr_cnt + 0.5f); if (v > 999) v = 999;
    snprintf(b, sizeof(b), "%03d", v);
    ui_text(12, 24, 228, 125, 7, b, C_GREEN, C_CARD);
}

static void ui_update_settings(void)
{
    char b[8];
    unsigned v;

    /* 选中项：标签高亮为黄色 + 左侧黄色指示条，切换选中时只重绘这两处 */
    if (s_set_sel_drawn != s_set_sel) {
        s_set_sel_drawn = s_set_sel;
        ui_text(14, 22, 42, 154, 2, "心率报警上限",
                s_set_sel == 0 ? C_YELLOW : C_DIM, C_CARD);
        ui_text(15, 22, 148, 166, 2, "血氧报警下限",
                s_set_sel == 1 ? C_YELLOW : C_DIM, C_CARD);
        bsp_lcd_fill_rect(15, 44, 4, 12, s_set_sel == 0 ? C_YELLOW : C_CARD);
        bsp_lcd_fill_rect(15, 150, 4, 12, s_set_sel == 1 ? C_YELLOW : C_CARD);
    }

    v = (unsigned)g_hr_high; if (v > 999U) v = 999U;
    snprintf(b, sizeof(b), "%03u", v);
    ui_text(12, 22, 62, 125, 7, b, s_set_sel == 0 ? C_RED : C_DIM, C_CARD);

    v = (unsigned)g_spo2_low; if (v > 100U) v = 100U;
    snprintf(b, sizeof(b), "%03u", v);
    ui_text(13, 22, 168, 125, 7, b, s_set_sel == 1 ? C_CYAN : C_DIM, C_CARD);
}

static void TaskUI(void)
{
    uint32_t now = bsp_millis();
    if (now - s_last_ui_ms < 250) return;   /* 4Hz：卡片只重绘变化区域，不再整屏闪 */
    s_last_ui_ms = now;

    ui_key_handler();

    result_msg_t r = g_latest_result;
    int alarm = r.valid && (r.hr > g_hr_high || r.spo2 < g_spo2_low);

    /* LED 运行心跳 / 报警常亮，蜂鸣器越限响 */
    static uint8_t led_phase = 0;
    led_phase ^= 1;
    bsp_led_set(alarm ? 1 : led_phase);
    bsp_buzzer_set(alarm ? 1 : 0);

#if BSP_LCD_ENABLE
    bsp_spi_lock();

    if (s_lcd_page_drawn != s_page) {   /* 仅切页时清屏重画静态框架 */
        s_lcd_page_drawn = s_page;
        s_set_sel_drawn = 0xFF;
        ui_draw_page_frame(s_page);
    }
    ui_update_header(now, alarm);
    switch (s_page) {
    case UI_PAGE_MAIN:  ui_update_live(&r, alarm, now); break;
    case UI_PAGE_STATS: ui_update_stats(); break;
    default:            ui_update_settings(); break;
    }
    bsp_spi_unlock();
#endif
}

/* ---------- TaskStorage：事件落盘 + 后台分扇区擦除 ---------- */
static void TaskStorage(void)
{
    /* 后台擦除每次只做 1 个扇区，避免主循环长时间阻塞 */
    if (s_bg_clearing) {
        bsp_spi_lock();
        int rc = flash_event_clear_sector(s_bg_sector);
        bsp_spi_unlock();
        if (rc == 0) {
            s_bg_sector++;
            if (s_bg_sector >= FLASH_EVENT_SECTORS) s_bg_clearing = 0;
        } else {
            s_bg_clearing = 0;
        }
        return;
    }

    storage_event_t e;
    if (!storage_pop(&e)) return;

    flash_event_t fe = {
        .type     = e.type,
        .ts_sec   = g_mcu_epoch_s ? (g_mcu_epoch_s + (bsp_millis() - g_sync_millis) / 1000U)
                                  : (e.ts_ms / 1000U),
        .hr_x10   = (uint16_t)(e.hr * 10.0f),
        .spo2_x10 = (uint16_t)(e.spo2 * 10.0f),
        .pi_x10   = (uint16_t)(e.pi * 100.0f),
    };
    bsp_spi_lock();
    (void)flash_event_append(&fe);
    bsp_spi_unlock();
    (void)alarm_push(&fe);
}

/* ---------- 启动：外设自检 + 进入主循环 ---------- */
void app_tasks_start(void)
{
    bsp_init();

    /* 检查 W25Q32，加载 A/B 配置；Flash 异常时继续用默认阈值运行 */
    bsp_spi_lock();
    s_flash_id = w25q32_read_id();
    int flash_ok = (flash_store_init() == 0);
    if (flash_ok) {
        flash_config_t cfg;
        if (flash_config_load(&cfg) == 0) {
            g_hr_high  = cfg.hr_high;
            g_spo2_low = cfg.spo2_low;
        }
    }
    bsp_spi_unlock();

    /* 检查 MAX30102；失败时 LED 快闪提示，仍保持串口协议可响应 */
    s_sensor_init_rc = max30102_init();
    int sensor_ok = (s_sensor_init_rc == 0);
    ppg_algo_init();

    if (!sensor_ok) {
        for (int i = 0; i < 10; ++i) {
            bsp_led_set(0); bsp_delay_ms(80);
            bsp_led_set(1); bsp_delay_ms(80);
        }
    }

    uint32_t t_sensor = bsp_millis(), t_comm = t_sensor, t_ui = t_sensor;
    uint32_t t_agc = t_sensor;
#if BSP_DIAG_ENABLE
    uint32_t t_diag = t_sensor;
    char diag[256];
#endif
    for (;;) {
        uint32_t now = bsp_millis();
        if (now - t_sensor >= 10) { t_sensor = now; TaskSensor(); TaskProcess(); }
        if (now - t_comm   >= 5)  { t_comm   = now; TaskComm(); }
        if (now - t_ui     >= 100){ t_ui     = now; TaskUI(); }
        if (now - t_agc    >= 1000){ t_agc    = now; max30102_auto_gain(g_m30102_last_red, g_m30102_last_ir); }
        TaskStorage();
#if BSP_DIAG_ENABLE
        if (now - t_diag >= 1000) {
            int n;
            t_diag = now;
            float ac_r = 0, ac_i = 0, th_v = 0, pi_v = 0;
            max30102_diag_regs();
            ppg_algo_diag(&ac_r, &ac_i, &th_v, &pi_v);
            n = snprintf(diag, sizeof(diag),
                "[DIAG] INIT=%d PID=0x%02X MODE=0x%02X SPO2=0x%02X LED=0x%02X WR=%u RD=%u OVF=%u "
                "Q=%u I2CERR=%u N=%lu RED=%lu IR=%lu RUN=%d UP=%d HR=%.1f SP=%.1f PI=%.2f V=%d "
                "ACR=%.0f ACI=%.0f TH=%.0f W=%d\r\n",
                s_sensor_init_rc, (unsigned)g_m30102_pid,
                (unsigned)g_m30102_mode, (unsigned)g_m30102_spo2_cfg,
                (unsigned)g_m30102_led_pa,
                (unsigned)g_m30102_wr, (unsigned)g_m30102_rd,
                (unsigned)g_m30102_ovf, (unsigned)g_m30102_depth,
                (unsigned)g_m30102_i2c_err,
                (unsigned long)g_m30102_samples,
                (unsigned long)g_m30102_last_red, (unsigned long)g_m30102_last_ir,
                (int)g_acq_running, (int)g_upload_enabled,
                g_latest_result.hr, g_latest_result.spo2,
                g_latest_result.pi, (int)g_latest_result.valid,
                ac_r, ac_i, th_v, (pi_v < 0.30f) ? 1 : 0);
            if (n > 0) (void)app_uart_tx((const uint8_t *)diag, (uint16_t)n);
        }
#endif
    }
}
