/*
 * standby_rsd — Aqara S1E 的 StandByRSD（iOS StandBy）风格待机界面
 *
 * 视觉体系参考 gurbbanov/standbyrsd 与 Apple iOS StandBy：
 *   双主题：
 *     - Classic  纯黑 OLED + 高对比纯白 + 苹果橙/红点缀
 *     - Red Dark 夜间护眼暗红模式（支持 22:00-07:00 自动切换或双击手动切换）
 *   4 种表盘视图（上下滑动切换）：
 *     0. Digital             超大圆角粗体数字时钟 + 日期 + 秒进度条 + 天气/功率胶囊
 *     1. Rectangular Analogue贴合 480x480 边框的方形圆角指针表盘（60 刻度 + 平滑指针）
 *     2. Dual-Column Widgets 2x2 圆角卡片（时钟 / 日历 / HA 天气 / S1E 功率与 3 路继电器）
 *     3. Media Player        黑胶唱片样式媒体播放卡片（对接 HA media_player.*）
 *
 * 待机共存模式：
 *   - 监听 /dev/input/event1（非独占），无操作达到 --idle 秒自动接管 /dev/fb0
 *   - 激活期间：上下滑切换表盘，双击切换 Classic / Red Dark，单击或横滑立即退出归还主界面
 *   - 支持 --preview <out.bmp> 在本机离线渲染任意表盘与主题
 */

#include "rsd_data.h"
#include "rsd_gfx.h"

#ifdef __linux__
#include "s1e_fb.h"
#endif

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum {
    VIEW_DIGITAL  = 0,
    VIEW_ANALOGUE = 1,
    VIEW_WIDGETS  = 2,
    VIEW_MEDIA    = 3,
    VIEW_COUNT    = 4
};

enum {
    THEME_CLASSIC = 0,
    THEME_RED     = 1,
    THEME_AUTO    = 2
};

typedef struct {
    rsd_rgb bg;
    rsd_rgb card;
    rsd_rgb border;
    rsd_rgb primary;
    rsd_rgb secondary;
    rsd_rgb accent;      /* 橙/红主强调色 */
    rsd_rgb alert;       /* 日历头 / 秒针红 */
    rsd_rgb ok;          /* 继电器开启绿（夜间红模式下转为亮红） */
    rsd_rgb muted;
} rsd_palette;

static const rsd_palette PAL_CLASSIC = {
    .bg        = {   0,   0,   0 },
    .card      = {  20,  22,  27 },
    .border    = {  42,  46,  56 },
    .primary   = { 245, 247, 250 },
    .secondary = { 142, 149, 162 },
    .accent    = { 255, 159,  10 },
    .alert     = { 255,  69,  58 },
    .ok        = {  48, 209,  88 },
    .muted     = {  58,  62,  72 },
};

static const rsd_palette PAL_RED = {
    .bg        = {   0,   0,   0 },
    .card      = {  26,   4,   4 },
    .border    = {  68,  12,  12 },
    .primary   = { 235,  42,  42 },
    .secondary = { 145,  28,  28 },
    .accent    = { 255,  59,  48 },
    .alert     = { 255,  72,  60 },
    .ok        = { 225,  55,  45 },
    .muted     = {  76,  16,  16 },
};

#ifdef __linux__
static volatile sig_atomic_t g_stop = 0;
static int g_gui_paused = 0;

static void on_sig(int s) { (void)s; g_stop = 1; }

/*
 * 通过 SIGSTOP / SIGCONT 暂停与恢复作者主引擎 s1e_standalone_app：
 *   - 暂停期间：主引擎不写 /dev/fb0、不翻双缓冲页，彻底杜绝花屏与闪切；
 *     同时进程 PID 仍在，post_init.sh 看门狗不会误重启它。
 *   - 唤醒或退出时：立即 SIGCONT 恢复，主引擎毫秒级接回屏幕。
 */
static void set_main_gui_paused(int pause)
{
    DIR *dir;
    struct dirent *de;

    if (pause == g_gui_paused)
        return;

    dir = opendir("/proc");
    if (!dir) return;
    while ((de = readdir(dir)) != NULL) {
        if (!isdigit((unsigned char)de->d_name[0]))
            continue;
        char path[320], comm[64];
        snprintf(path, sizeof(path), "/proc/%s/comm", de->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        size_t n = fread(comm, 1, sizeof(comm) - 1, f);
        fclose(f);
        comm[n] = '\0';
        while (n > 0 && (comm[n - 1] == '\n' || comm[n - 1] == '\r'))
            comm[--n] = '\0';
        /* /proc/pid/comm 最多 15 字节，"s1e_standalone_app" 截断为 "s1e_standalone_" */
        if (strncmp(comm, "s1e_standalone", 14) == 0) {
            pid_t pid = (pid_t)atoi(de->d_name);
            if (pid > 1)
                kill(pid, pause ? SIGSTOP : SIGCONT);
        }
    }
    closedir(dir);
    g_gui_paused = pause;
}

static void resume_gui_atexit(void)
{
    if (g_gui_paused)
        set_main_gui_paused(0);
}

/*
 * post_init.sh 的看门狗监控 /tmp/app_heartbeat（内容为 /proc/uptime 整数秒）：
 * 超过 45 秒未更新会 kill -9 并重启 s1e_standalone_app，超过 120 秒会重启整机。
 * 当我们 SIGSTOP 暂停主引擎独占屏幕期间，由 standby_rsd 定时喂狗，确保可长时间稳定常亮。
 */
static void feed_app_heartbeat(void)
{
    FILE *f = fopen("/proc/uptime", "r");
    long up = 0;
    if (!f) return;
    if (fscanf(f, "%ld", &up) == 1 && up > 0) {
        FILE *hf = fopen("/tmp/app_heartbeat", "w");
        if (hf) {
            fprintf(hf, "%ld\n", up);
            fclose(hf);
        }
    }
    fclose(f);
}

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}
#endif

static uint8_t g_canvas_buf[RSD_W * RSD_H * 3];

static const char *WEEKDAYS[7] = {
    "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"
};
static const char *MONTHS[12] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
};

static const rsd_palette *pick_palette(int theme_mode, const struct tm *tm_now)
{
    if (theme_mode == THEME_RED)
        return &PAL_RED;
    if (theme_mode == THEME_AUTO && (tm_now->tm_hour >= 22 || tm_now->tm_hour < 7))
        return &PAL_RED;
    return &PAL_CLASSIC;
}

/* 顶部/底部轻微的视图页码点指示器（右侧竖排，呼应 iOS StandBy 上下切换） */
static void draw_view_dots(rsd_canvas *cv, int active_view, const rsd_palette *p)
{
    float cx = 466.0f;
    float y0 = 216.0f;
    for (int i = 0; i < VIEW_COUNT; i++) {
        float cy = y0 + (float)i * 16.0f;
        if (i == active_view)
            gfx_fill_circle(cv, cx, cy, 3.6f, p->accent, 230);
        else
            gfx_fill_circle(cv, cx, cy, 2.3f, p->muted, 160);
    }
}

/* ======================== View 0: Digital ======================== */

static void render_digital(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p)
{
    char date_buf[48], pill[64];

    gfx_clear(cv, p->bg);

    /* 顶部日期 + 星期 */
    snprintf(date_buf, sizeof(date_buf), "%s  %s %d",
             WEEKDAYS[t->tm_wday % 7], MONTHS[t->tm_mon % 12], t->tm_mday);
    gfx_draw_text_center(cv, 240, 42, date_buf, 3, p->accent, 245);

    /* 超大圆角粗体时间 HH:MM */
    {
        char hm[16];
        snprintf(hm, sizeof(hm), "%02d%c%02d",
                 t->tm_hour, (t->tm_sec & 1) ? ' ' : ':', t->tm_min);
        /* 冒号在奇数秒降透明度呼吸感 */
        gfx_draw_big_string(cv, hm, 238.0f, 134.0f, 82.0f, 168.0f, 12.5f, 16.0f, p->primary);
        if (t->tm_sec & 1) {
            gfx_fill_circle(cv, 238.0f, 134.0f + 168.0f * 0.32f, 12.5f * 1.15f, p->primary, 75);
            gfx_fill_circle(cv, 238.0f, 134.0f + 168.0f * 0.68f, 12.5f * 1.15f, p->primary, 75);
        }
    }

    /* 细长秒进度条（居中） */
    {
        float bx = 90.0f, by = 336.0f, bw = 300.0f;
        float prog = ((float)t->tm_sec + 1.0f) / 60.0f;
        gfx_capsule(cv, bx, by, bx + bw, by, 3.0f, p->card, 255);
        gfx_capsule(cv, bx, by, bx + bw * prog, by, 3.0f, p->accent, 230);
    }

    /* 底部信息胶囊：天气 + S1E 实时功率 */
    gfx_fill_rrect(cv, 56.0f, 382.0f, 368.0f, 54.0f, 27.0f, p->card, 255);
    gfx_stroke_rrect(cv, 56.0f, 382.0f, 368.0f, 54.0f, 27.0f, 1.5f, p->border, 220);

    if (st->has_weather && st->has_power) {
        snprintf(pill, sizeof(pill), "%d^C  |  %.1fW  |  %d^C CPU",
                 st->weather_temp, st->power_w, st->cpu_temp_c);
    } else if (st->has_power) {
        snprintf(pill, sizeof(pill), "POWER %.1fW  |  CPU %d^C",
                 st->power_w, st->cpu_temp_c);
    } else if (st->has_weather) {
        snprintf(pill, sizeof(pill), "WEATHER %d^C  %s",
                 st->weather_temp, st->weather_state);
    } else {
        snprintf(pill, sizeof(pill), "STANDBYRSD  |  %02d:%02d:%02d",
                 t->tm_hour, t->tm_min, t->tm_sec);
    }
    gfx_draw_text_center(cv, 240, 402, pill, 2, p->secondary, 245);

    draw_view_dots(cv, VIEW_DIGITAL, p);
}

/* ======================== View 1: Rectangular Analogue ======================== */

/* 沿矩形外框投影极角，使刻度紧贴 480x480 方形表盘边缘（StandBy Rectangular 标志性设计） */
static void rect_perimeter_pt(float angle_rad, float half_x, float half_y,
                              float *ox, float *oy)
{
    float dx = sinf(angle_rad);
    float dy = -cosf(angle_rad);
    float tx = (fabsf(dx) > 1e-5f) ? (half_x / fabsf(dx)) : 1e9f;
    float ty = (fabsf(dy) > 1e-5f) ? (half_y / fabsf(dy)) : 1e9f;
    float t = tx < ty ? tx : ty;
    /* 边角轻微向内收圆 */
    float px = dx * t, py = dy * t;
    float corner_r = 52.0f;
    float ix = half_x - corner_r, iy = half_y - corner_r;
    if (fabsf(px) > ix && fabsf(py) > iy) {
        float sx = px > 0 ? 1.0f : -1.0f;
        float sy = py > 0 ? 1.0f : -1.0f;
        float vx = fabsf(px) - ix, vy = fabsf(py) - iy;
        float len = sqrtf(vx * vx + vy * vy);
        if (len > corner_r) {
            px = sx * (ix + vx * (corner_r / len));
            py = sy * (iy + vy * (corner_r / len));
        }
    }
    *ox = 240.0f + px;
    *oy = 240.0f + py;
}

static void render_analogue(rsd_canvas *cv, const struct tm *t,
                            const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);

    /* 外框圆角表盘底板 */
    gfx_fill_rrect(cv, 16.0f, 16.0f, 448.0f, 448.0f, 64.0f, p->card, 235);
    gfx_stroke_rrect(cv, 16.0f, 16.0f, 448.0f, 448.0f, 64.0f, 2.0f, p->border, 220);

    /* 60 个矩形贴边刻度 */
    for (int i = 0; i < 60; i++) {
        float a = (float)i * (float)(2.0 * M_PI / 60.0);
        int is_hr = (i % 5 == 0);
        int is_q  = (i % 15 == 0);
        float x1, y1, x0, y0;
        rect_perimeter_pt(a, 204.0f, 204.0f, &x1, &y1);
        float inset = is_q ? 26.0f : (is_hr ? 18.0f : 9.0f);
        rect_perimeter_pt(a, 204.0f - inset, 204.0f - inset, &x0, &y0);
        gfx_capsule(cv, x0, y0, x1, y1,
                    is_q ? 3.5f : (is_hr ? 2.4f : 1.1f),
                    is_hr ? p->primary : p->muted,
                    is_hr ? 245 : 170);
    }

    /* 12 / 3 / 6 / 9 标记 */
    gfx_draw_text_center(cv, 240,  76, "12", 3, p->primary, 240);
    gfx_draw_text_center(cv, 392, 230, "3",  3, p->primary, 240);
    gfx_draw_text_center(cv, 240, 384, "6",  3, p->primary, 240);
    gfx_draw_text_center(cv,  88, 230, "9",  3, p->primary, 240);

    /* 表盘内右侧小日期窗（如 SAT 27） */
    {
        char dwin[16];
        snprintf(dwin, sizeof(dwin), "%s %d", WEEKDAYS[t->tm_wday % 7], t->tm_mday);
        gfx_fill_rrect(cv, 276.0f, 224.0f, 92.0f, 32.0f, 10.0f, p->bg, 220);
        gfx_stroke_rrect(cv, 276.0f, 224.0f, 92.0f, 32.0f, 10.0f, 1.2f, p->border, 200);
        gfx_draw_text_center(cv, 322, 233, dwin, 2, p->accent, 250);
    }

    /* 底部小温度/功率标 */
    if (st->has_weather || st->has_power) {
        char sub[24];
        if (st->has_weather)
            snprintf(sub, sizeof(sub), "%d^C", st->weather_temp);
        else
            snprintf(sub, sizeof(sub), "%.0fW", st->power_w);
        gfx_draw_text_center(cv, 240, 336, sub, 2, p->secondary, 220);
    }

    /* 时针、分针、秒针 */
    float sec_a  = (float)t->tm_sec * (float)(2.0 * M_PI / 60.0);
    float min_a  = ((float)t->tm_min + (float)t->tm_sec / 60.0f) * (float)(2.0 * M_PI / 60.0);
    float hour_a = ((float)(t->tm_hour % 12) + (float)t->tm_min / 60.0f) * (float)(2.0 * M_PI / 12.0);

    /* 时针（粗白圆端） */
    gfx_capsule(cv, 240.0f, 240.0f,
                240.0f + sinf(hour_a) * 112.0f,
                240.0f - cosf(hour_a) * 112.0f,
                7.0f, p->primary, 255);

    /* 分针（修长白圆端） */
    gfx_capsule(cv, 240.0f, 240.0f,
                240.0f + sinf(min_a) * 164.0f,
                240.0f - cosf(min_a) * 164.0f,
                4.8f, p->primary, 255);

    /* 秒针（带尾部配重的苹果橙/红针） */
    gfx_capsule(cv,
                240.0f - sinf(sec_a) * 32.0f,
                240.0f + cosf(sec_a) * 32.0f,
                240.0f + sinf(sec_a) * 182.0f,
                240.0f - cosf(sec_a) * 182.0f,
                2.0f, p->alert, 255);

    /* 中心表轴帽 */
    gfx_fill_circle(cv, 240.0f, 240.0f, 9.5f, p->alert, 255);
    gfx_fill_circle(cv, 240.0f, 240.0f, 4.0f, p->bg, 255);

    draw_view_dots(cv, VIEW_ANALOGUE, p);
}

/* ======================== View 2: Dual-Column Widgets ======================== */

static void draw_card(rsd_canvas *cv, float x, float y, float w, float h,
                      const rsd_palette *p)
{
    gfx_fill_rrect(cv, x, y, w, h, 36.0f, p->card, 255);
    gfx_stroke_rrect(cv, x, y, w, h, 36.0f, 1.5f, p->border, 220);
}

static void render_widgets(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p)
{
    const float M = 20.0f, G = 16.0f, S = 212.0f;
    float x0 = M, x1 = M + S + G;
    float y0 = M, y1 = M + S + G;

    gfx_clear(cv, p->bg);

    /* --- 左上：迷你圆表盘 Widget --- */
    draw_card(cv, x0, y0, S, S, p);
    {
        float cx = x0 + S * 0.5f, cy = y0 + S * 0.5f;
        gfx_stroke_circle(cv, cx, cy, 82.0f, 2.0f, p->border, 210);
        for (int i = 0; i < 12; i++) {
            float a = (float)i * (float)(2.0 * M_PI / 12.0);
            float r0 = (i % 3 == 0) ? 67.0f : 72.0f;
            gfx_capsule(cv, cx + sinf(a) * r0, cy - cosf(a) * r0,
                        cx + sinf(a) * 78.0f, cy - cosf(a) * 78.0f,
                        (i % 3 == 0) ? 2.4f : 1.4f, p->primary, 230);
        }
        float sec_a  = (float)t->tm_sec * (float)(2.0 * M_PI / 60.0);
        float min_a  = ((float)t->tm_min + (float)t->tm_sec / 60.0f) * (float)(2.0 * M_PI / 60.0);
        float hour_a = ((float)(t->tm_hour % 12) + (float)t->tm_min / 60.0f) * (float)(2.0 * M_PI / 12.0);
        gfx_capsule(cv, cx, cy, cx + sinf(hour_a) * 44.0f, cy - cosf(hour_a) * 44.0f, 4.2f, p->primary, 255);
        gfx_capsule(cv, cx, cy, cx + sinf(min_a)  * 64.0f, cy - cosf(min_a)  * 64.0f, 3.0f, p->primary, 255);
        gfx_capsule(cv, cx - sinf(sec_a) * 14.0f, cy + cosf(sec_a) * 14.0f,
                    cx + sinf(sec_a) * 70.0f, cy - cosf(sec_a) * 70.0f, 1.4f, p->alert, 255);
        gfx_fill_circle(cv, cx, cy, 5.0f, p->alert, 255);
    }

    /* --- 右上：日历 Widget --- */
    draw_card(cv, x1, y0, S, S, p);
    {
        char hdr[24], day_s[8];
        snprintf(hdr, sizeof(hdr), "%s %s", WEEKDAYS[t->tm_wday % 7], MONTHS[t->tm_mon % 12]);
        gfx_draw_text_center(cv, (int)(x1 + S * 0.5f), (int)y0 + 26, hdr, 2, p->alert, 255);

        snprintf(day_s, sizeof(day_s), "%d", t->tm_mday);
        gfx_draw_big_string(cv, day_s, x1 + S * 0.5f, y0 + 62.0f, 52.0f, 94.0f, 7.5f, 12.0f, p->primary);

        /* 7 天圆点条，当天高亮 */
        for (int d = 0; d < 7; d++) {
            float dx = x1 + 36.0f + (float)d * 23.3f;
            float dy = y0 + 184.0f;
            if (d == t->tm_wday)
                gfx_fill_circle(cv, dx, dy, 5.5f, p->accent, 255);
            else
                gfx_fill_circle(cv, dx, dy, 3.0f, p->muted, 190);
        }
    }

    /* --- 左下：HA 天气 Widget --- */
    draw_card(cv, x0, y1, S, S, p);
    {
        gfx_draw_weather_icon(cv, st->weather_state, x0 + 54.0f, y1 + 66.0f, 58.0f,
                              p->primary, p->accent, p->card);
        if (st->has_weather) {
            char tbuf[16], cond_up[32];
            snprintf(tbuf, sizeof(tbuf), "%do", st->weather_temp);
            gfx_draw_big_string(cv, tbuf, x0 + 148.0f, y1 + 42.0f, 30.0f, 58.0f, 4.6f, 6.0f, p->primary);

            size_t cl = strlen(st->weather_state);
            if (cl > 12) cl = 12;
            memcpy(cond_up, st->weather_state, cl);
            cond_up[cl] = '\0';
            gfx_draw_text(cv, (int)x0 + 24, (int)y1 + 138, cond_up, 2, p->secondary, 240);
            if (st->weather_humidity >= 0) {
                char hbuf[24];
                snprintf(hbuf, sizeof(hbuf), "HUM %d%%", st->weather_humidity);
                gfx_draw_text(cv, (int)x0 + 24, (int)y1 + 166, hbuf, 2, p->accent, 235);
            }
        } else {
            gfx_draw_text_center(cv, (int)(x0 + S * 0.5f), (int)y1 + 132, "NO HA WEATHER", 2, p->secondary, 200);
        }
    }

    /* --- 右下：S1E 功率 / 温度 / 3 路继电器 Widget --- */
    draw_card(cv, x1, y1, S, S, p);
    {
        char pbuf[24], cbuf[24];
        gfx_draw_text(cv, (int)x1 + 24, (int)y1 + 24, "S1E POWER", 2, p->secondary, 220);
        if (st->has_power)
            snprintf(pbuf, sizeof(pbuf), "%.1fW", st->power_w);
        else
            snprintf(pbuf, sizeof(pbuf), "--W");
        gfx_draw_text(cv, (int)x1 + 24, (int)y1 + 56, pbuf, 4, p->primary, 255);

        snprintf(cbuf, sizeof(cbuf), "CPU %d^C", st->cpu_temp_c);
        gfx_draw_text(cv, (int)x1 + 24, (int)y1 + 102, cbuf, 2, p->accent, 235);

        /* 3 路物理继电器状态胶囊 */
        for (int i = 0; i < 3; i++) {
            float rx = x1 + 22.0f + (float)i * 58.0f;
            float ry = y1 + 142.0f;
            int on = (st->relays[i] == 1);
            gfx_fill_rrect(cv, rx, ry, 48.0f, 44.0f, 14.0f,
                           on ? p->ok : p->bg, on ? 235 : 220);
            gfx_stroke_rrect(cv, rx, ry, 48.0f, 44.0f, 14.0f, 1.5f,
                             on ? p->ok : p->border, 220);
            char lbl[4];
            snprintf(lbl, sizeof(lbl), "%d", i + 1);
            gfx_draw_text_center(cv, (int)(rx + 24.0f), (int)(ry + 15.0f),
                                 lbl, 2, on ? p->bg : p->secondary, 255);
        }
    }

    draw_view_dots(cv, VIEW_WIDGETS, p);
}

/* ======================== View 3: Media Player ======================== */

static void render_media(rsd_canvas *cv, const struct tm *t,
                         const rsd_state *st, const rsd_palette *p)
{
    char tbuf[16];
    int playing = (strcmp(st->media_state, "playing") == 0);

    gfx_clear(cv, p->bg);

    /* 顶部时间胶囊 */
    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", t->tm_hour, t->tm_min);
    gfx_fill_rrect(cv, 176.0f, 24.0f, 128.0f, 38.0f, 19.0f, p->card, 255);
    gfx_stroke_rrect(cv, 176.0f, 24.0f, 128.0f, 38.0f, 19.0f, 1.2f, p->border, 210);
    gfx_draw_text_center(cv, 240, 36, tbuf, 2, p->primary, 245);

    /* 主播放卡片 */
    gfx_fill_rrect(cv, 34.0f, 82.0f, 412.0f, 364.0f, 42.0f, p->card, 255);
    gfx_stroke_rrect(cv, 34.0f, 82.0f, 412.0f, 364.0f, 42.0f, 1.8f, p->border, 220);

    /* 居中黑胶唱片 / 频谱视觉区 */
    {
        float cx = 240.0f, cy = 204.0f;
        gfx_fill_circle(cv, cx, cy, 86.0f, p->bg, 255);
        gfx_stroke_circle(cv, cx, cy, 86.0f, 2.0f, playing ? p->accent : p->border, 230);
        gfx_stroke_circle(cv, cx, cy, 66.0f, 1.2f, p->muted, 150);
        gfx_stroke_circle(cv, cx, cy, 48.0f, 1.2f, p->muted, 130);
        gfx_fill_circle(cv, cx, cy, 26.0f, playing ? p->accent : p->muted, 245);
        gfx_fill_circle(cv, cx, cy, 8.0f, p->bg, 255);

        /* 动态旋转高光点（播放时随秒旋转） */
        float a = (float)t->tm_sec * (float)(2.0 * M_PI / 15.0);
        if (playing) {
            gfx_fill_circle(cv, cx + cosf(a) * 58.0f, cy + sinf(a) * 58.0f,
                            4.5f, p->primary, 220);
        }
    }

    /* 曲名与艺术家（截断适应宽度） */
    {
        char title[24], artist[32], badge[24];
        snprintf(title, sizeof(title), "%.20s", st->media_title);
        snprintf(artist, sizeof(artist), "%.26s", st->media_artist);
        gfx_draw_text_center(cv, 240, 314, title, 3, p->primary, 255);
        gfx_draw_text_center(cv, 240, 350, artist, 2, p->secondary, 235);

        snprintf(badge, sizeof(badge), "%s",
                 playing ? "PLAYING" : (strcmp(st->media_state, "paused") == 0 ? "PAUSED" : "STANDBY"));
        gfx_fill_rrect(cv, 168.0f, 388.0f, 144.0f, 32.0f, 16.0f,
                       playing ? p->accent : p->bg, playing ? 235 : 220);
        gfx_draw_text_center(cv, 240, 397, badge, 2,
                             playing ? p->bg : p->secondary, 255);
    }

    draw_view_dots(cv, VIEW_MEDIA, p);
}

static void render_frame(rsd_canvas *cv, int view, int theme_mode,
                         const struct tm *t, const rsd_state *st)
{
    const rsd_palette *p = pick_palette(theme_mode, t);
    switch (view % VIEW_COUNT) {
    case VIEW_ANALOGUE: render_analogue(cv, t, st, p); break;
    case VIEW_WIDGETS:  render_widgets(cv, t, st, p);  break;
    case VIEW_MEDIA:    render_media(cv, t, st, p);    break;
    default:            render_digital(cv, t, st, p);  break;
    }
}

/* ======================== 触摸输入与待机状态机 ======================== */

#ifdef __linux__
#define EV_SIZE   16
#define EV_KEY    1
#define EV_ABS    3
#define BTN_TOUCH 330
#define ABS_X     53
#define ABS_Y     54

typedef struct {
    int fd;
    int touching;
    int cur_x, cur_y;
    int start_x, start_y;
    long last_activity_ms;
    long last_tap_ms;
    int pending_single_tap;
} rsd_input;

static int input_open(rsd_input *in)
{
    memset(in, 0, sizeof(*in));
    in->fd = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
    in->last_activity_ms = now_ms();
    return in->fd >= 0 ? 0 : -1;
}

/*
 * 返回值：
 *   0 = 无手势
 *   1 = 退出待机（单击或横滑）
 *   2 = 上滑（下一表盘）
 *   3 = 下滑（上一表盘）
 *   4 = 双击（切换 Classic / Red Dark）
 */
static int input_poll(rsd_input *in, int active)
{
    unsigned char buf[2048];
    ssize_t n;
    long now = now_ms();
    int action = 0;

    if (in->fd < 0) return 0;

    for (;;) {
        n = read(in->fd, buf, sizeof(buf));
        if (n <= 0) break;
        in->last_activity_ms = now;

        for (ssize_t i = 0; i + EV_SIZE <= n; i += EV_SIZE) {
            const unsigned char *e = buf + i;
            int type = e[8] | (e[9] << 8);
            int code = e[10] | (e[11] << 8);
            int val  = (int)((unsigned)e[12] | ((unsigned)e[13] << 8) |
                             ((unsigned)e[14] << 16) | ((unsigned)e[15] << 24));

            if (type == EV_ABS && code == ABS_X) in->cur_x = val;
            else if (type == EV_ABS && code == ABS_Y) in->cur_y = val;
            else if (type == EV_KEY && code == BTN_TOUCH) {
                if (val == 1) {
                    in->touching = 1;
                    in->start_x = in->cur_x;
                    in->start_y = in->cur_y;
                } else if (in->touching) {
                    in->touching = 0;
                    if (!active) continue;

                    int dx = in->cur_x - in->start_x;
                    int dy = in->cur_y - in->start_y;
                    int adx = dx < 0 ? -dx : dx;
                    int ady = dy < 0 ? -dy : dy;

                    if (ady >= 120 && ady > adx * 2) {
                        in->pending_single_tap = 0;
                        action = (dy < 0) ? 2 : 3;
                    } else if (adx >= 120 && adx > ady * 2) {
                        in->pending_single_tap = 0;
                        action = 1;
                    } else if (adx < 40 && ady < 40) {
                        if (in->pending_single_tap && (now - in->last_tap_ms) <= 450) {
                            in->pending_single_tap = 0;
                            action = 4; /* 双击切主题 */
                        } else {
                            in->pending_single_tap = 1;
                            in->last_tap_ms = now;
                        }
                    }
                }
            }
        }
    }

    if (active && in->pending_single_tap && (now - in->last_tap_ms) > 450) {
        in->pending_single_tap = 0;
        if (action == 0) action = 1; /* 单击退出待机 */
    }
    return action;
}
#endif

static void usage(const char *p)
{
    fprintf(stderr,
        "用法: %s [选项]\n"
        "  --idle N              无操作 N 秒后进入待机（默认 30；0=立即进入）\n"
        "  --view 0..3           初始视图: 0=digital 1=analogue 2=widgets 3=media\n"
        "  --theme classic|red|auto  主题模式（默认 auto，22:00-07:00 自动夜间红）\n"
        "  --preview PATH.bmp    离线渲染一帧到 BMP 并退出（支持演示数据）\n"
        "  --demo                使用内置演示数据（配 --preview 方便本机预览）\n", p);
}

int main(int argc, char **argv)
{
    int idle_sec = 30;
    int view = VIEW_DIGITAL;
    int theme = THEME_AUTO;
    const char *preview_path = NULL;
    int use_demo = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--idle") && i + 1 < argc)
            idle_sec = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--view") && i + 1 < argc)
            view = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) {
            const char *tv = argv[++i];
            if (!strcmp(tv, "red")) theme = THEME_RED;
            else if (!strcmp(tv, "classic")) theme = THEME_CLASSIC;
            else theme = THEME_AUTO;
        } else if (!strcmp(argv[i], "--preview") && i + 1 < argc)
            preview_path = argv[++i];
        else if (!strcmp(argv[i], "--demo"))
            use_demo = 1;
        else {
            usage(argv[0]);
            return 1;
        }
    }
    if (view < 0 || view >= VIEW_COUNT) view = VIEW_DIGITAL;
    (void)idle_sec;

    rsd_canvas cv;
    gfx_init(&cv, g_canvas_buf, RSD_W, RSD_H);

    rsd_state st;
    if (use_demo) {
        rsd_state_fill_demo(&st);
    } else {
        rsd_state_init(&st);
        rsd_state_poll_local(&st);
        rsd_state_poll_ha(&st);
    }

    if (preview_path) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        render_frame(&cv, view, theme, &tm_now, &st);
        if (gfx_save_bmp(&cv, preview_path) != 0) {
            fprintf(stderr, "[rsd] 写入 %s 失败\n", preview_path);
            return 2;
        }
        fprintf(stderr, "[rsd] 预览已导出到 %s (view=%d theme=%d)\n",
                preview_path, view, theme);
        return 0;
    }

#ifdef __linux__
    s1e_fb fb;
    rsd_input in;

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    atexit(resume_gui_atexit);

    if (s1e_fb_open(&fb) != 0) {
        fprintf(stderr, "[rsd] 打不开 /dev/fb0\n");
        return 3;
    }
    if (input_open(&in) != 0) {
        fprintf(stderr, "[rsd] 打不开 /dev/input/event1\n");
        s1e_fb_close(&fb);
        return 4;
    }

    int active = (idle_sec <= 0) ? 1 : 0;
    int last_sec = -1;
    long last_data_ms = 0;

    if (active) {
        set_main_gui_paused(1);
        usleep(40000);
    }

    fprintf(stderr, "[rsd] 启动完成 idle=%ds view=%d theme=%d\n",
            idle_sec, view, theme);

    while (!g_stop) {
        long now = now_ms();
        int act = input_poll(&in, active);

        if (!active) {
            if (idle_sec >= 0 && (now - in.last_activity_ms) >= (long)idle_sec * 1000L) {
                active = 1;
                last_sec = -1;
                set_main_gui_paused(1);
                usleep(40000);
                fprintf(stderr, "[rsd] 空闲超时，进入 StandByRSD (view=%d)\n", view);
            } else {
                usleep(80000);
                continue;
            }
        } else {
            if (act == 1) {
                active = 0;
                in.last_activity_ms = now;
                set_main_gui_paused(0);
                fprintf(stderr, "[rsd] 触摸唤醒，退出 StandByRSD\n");
                usleep(80000);
                continue;
            } else if (act == 2) {
                view = (view + 1) % VIEW_COUNT;
                last_sec = -1;
            } else if (act == 3) {
                view = (view + VIEW_COUNT - 1) % VIEW_COUNT;
                last_sec = -1;
            } else if (act == 4) {
                theme = (theme == THEME_RED) ? THEME_CLASSIC : THEME_RED;
                last_sec = -1;
            }
        }

        if (now - last_data_ms >= 20000L) {
            last_data_ms = now;
            if (!use_demo) {
                rsd_state_poll_local(&st);
                rsd_state_poll_ha(&st);
            }
        }

        time_t tnow = time(NULL);
        struct tm tm_now;
        localtime_r(&tnow, &tm_now);
        if (tm_now.tm_sec != last_sec) {
            last_sec = tm_now.tm_sec;
            feed_app_heartbeat();
            render_frame(&cv, view, theme, &tm_now, &st);
            s1e_fb_blit_rgb(&fb, cv.buf, RSD_W, RSD_H);
        }

        usleep(50000);
    }

    set_main_gui_paused(0);
    if (in.fd >= 0) close(in.fd);
    s1e_fb_close(&fb);
    return 0;
#else
    fprintf(stderr, "[rsd] 非 Linux 环境请使用 --preview <out.bmp> 进行离线预览\n");
    return 1;
#endif
}
