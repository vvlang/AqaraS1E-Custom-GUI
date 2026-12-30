/*
 * standby_rsd — Aqara S1E 的 StandByRSD 可交互主界面（方案 A 共存架构）
 *
 * 架构要点：
 *   - 不暂停 s1e_standalone_app：http://<S1E_IP>:8080 网页控制台、HA 守护与推送通知
 *     全程 100% 实时可用（配合关闭原生锁屏 lockscreen_enable=0，零花屏零冲突）。
 *   - 激活期间通过 Linux EVIOCGRAB 独占 /dev/input/event1：卡片点击绝不穿透误触原屏；
 *     左右横滑或点击「NATIVE GUI」立即释放 EVIOCGRAB 归还原生界面（atexit/信号兜底释放）。
 *   - 同步输出 /tmp/fb_stream.bin：网页控制台实时投屏也能直接看到 StandByRSD 画面。
 *
 * 6 个交互视图（上下滑动切换，双击切 Classic/Red Dark，左右横滑切回原版界面）：
 *   0. Digital              超大圆角粗体时钟 + 日期 + 秒进度条 + 天气/功率胶囊
 *   1. Rectangular Analogue 480x480 贴边 60 刻度方形圆角指针表盘
 *   2. Dual-Column Widgets  2x2 圆角卡片（直接点 1/2/3 控制 3 路物理继电器）
 *   3. Media Player         黑胶唱片 HA 媒体卡片（点 |< / >|| / >| 控制播放）
 *   4. HA Smart Tiles       2x2 HA 快捷灯光/开关磁贴（点击直接 toggle）
 *   5. Quick Controls       背光亮度条 + 主题切换 + 蜂鸣器 + 一键切回原版主界面
 */

#include "rsd_data.h"
#include "rsd_gfx.h"
#include "rsd_ha_views.h"
#include "rsd_pages.h"
#include "rsd_photo.h"
#include "rsd_overlay.h"
#include "rsd_settings.h"
#include "rsd_worldmap.h"

#ifdef __linux__
#include "s1e_fb.h"
#include <linux/input.h>
#include <pthread.h>
#include <sys/ioctl.h>
#endif

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* 5 种可设置的待机画面模板（存在 pr.default_view 中） */
enum {
    TPL_WORLD    = 0,  /* 世界地图 + 实时晨昏线 */
    TPL_PHOTO    = 1,  /* 自定义照片 + 悬浮时钟 */
    TPL_DIGITAL  = 2,  /* 超大数字时钟 */
    TPL_ANALOGUE = 3,  /* 方形圆角指针表盘 */
    TPL_CALENDAR = 4,  /* 时钟日历双栏卡片 */
    TPL_COUNT    = 5
};

/*
 * 动态页面索引体系：
 *   page == 0                     -> 待机画面（按 pr.default_view 选 5 种模板之一）
 *   page == 1 .. ly.screen_count  -> 可视化排版编辑器保存的 layout_p0.json 各屏（热更新）
 *   page == base .. base + 5      -> 6 个 StandByRSD HA 专精控制页（空调/窗帘/风扇/除湿/场景/媒体）
 *   特殊覆盖页：PAGE_CONTROLS = 100, PAGE_SETTINGS = 101
 */
#define PAGE_STANDBY  0
#define PAGE_CONTROLS 100
#define PAGE_SETTINGS 101
#define PAGE_PIN      102

static rsd_notify    g_nf;
static rsd_pin       g_pin;
static rsd_pages_cfg g_pages_cfg;
static uint8_t       g_cam_rgb[RSD_CAM_VIEW_W * RSD_CAM_VIEW_H * 3];
static int           g_cam_has_frame = 0;
static int           g_cam_err = 0;
static volatile int  g_on_camera_page = 0;
static volatile int  g_cam_refresh_now = 0;
static char          g_cam_last_eid[64] = "";

static int total_main_pages(const rsd_pages_cfg *cfg, const rsd_state *st)
{
    int kinds[RSD_PAGE_MAX];
    int n = rsd_pages_build_active(cfg, st, kinds, RSD_PAGE_MAX);
    return 1 + n;
}

#define RSD_CFG_PATH "/data/scripts/dev/standby_config.json"

typedef struct {
    int default_view;   /* 0..5 */
    int idle_sec;       /* 15 / 30 / 45 / 60 / 120 */
    int theme;          /* 0=classic, 1=red, 2=auto */
    int beep_on;        /* 0 / 1 */
    int world_city;     /* 0..WMAP_CITY_COUNT-1 */
} rsd_prefs;

static void prefs_load(rsd_prefs *pr)
{
    char buf[512];
    FILE *f;
    size_t n;

    pr->default_view = TPL_WORLD;
    pr->idle_sec = 45;
    pr->theme = 2; /* THEME_AUTO */
    pr->beep_on = 1;
    pr->world_city = 0;

    f = fopen(RSD_CFG_PATH, "r");
    if (!f) return;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    {
        const char *p;
        if ((p = strstr(buf, "\"default_view\"")) && (p = strchr(p, ':')))
            pr->default_view = atoi(p + 1);
        if ((p = strstr(buf, "\"idle_sec\"")) && (p = strchr(p, ':')))
            pr->idle_sec = atoi(p + 1);
        if ((p = strstr(buf, "\"theme\"")) && (p = strchr(p, ':')))
            pr->theme = atoi(p + 1);
        if ((p = strstr(buf, "\"beep_on\"")) && (p = strchr(p, ':')))
            pr->beep_on = atoi(p + 1);
        if ((p = strstr(buf, "\"world_city\"")) && (p = strchr(p, ':')))
            pr->world_city = atoi(p + 1);
    }
    if (pr->default_view < 0 || pr->default_view >= TPL_COUNT) pr->default_view = TPL_WORLD;
    if (pr->idle_sec < 10 || pr->idle_sec > 300) pr->idle_sec = 45;
    if (pr->theme < 0 || pr->theme > 2) pr->theme = 2;
    pr->beep_on = pr->beep_on ? 1 : 0;
    if (pr->world_city < 0 || pr->world_city >= WMAP_CITY_COUNT) pr->world_city = 0;
}

#ifdef __linux__
static time_t g_cfg_mtime = 0;
#endif

static void prefs_save(const rsd_prefs *pr)
{
    FILE *f = fopen(RSD_CFG_PATH, "w");
    if (!f) return;
    fprintf(f,
            "{\n"
            "  \"default_view\": %d,\n"
            "  \"idle_sec\": %d,\n"
            "  \"theme\": %d,\n"
            "  \"beep_on\": %d,\n"
            "  \"world_city\": %d\n"
            "}\n",
            pr->default_view, pr->idle_sec, pr->theme, pr->beep_on, pr->world_city);
    fclose(f);
#ifdef __linux__
    {
        struct stat csb;
        if (stat(RSD_CFG_PATH, &csb) == 0) g_cfg_mtime = csb.st_mtime;
    }
#endif
}

enum {
    THEME_CLASSIC = 0,
    THEME_RED     = 1,
    THEME_AUTO    = 2
};

static const rsd_palette PAL_CLASSIC = {
    .bg        = {   0,   0,   0 },
    .card      = {  20,  22,  27 },
    .border    = {  42,  46,  56 },
    .primary   = { 245, 247, 250 },
    .secondary = { 142, 149, 162 },
    .accent    = { 255, 159,  10 },
    .alert     = { 255,  69,  58 },
    .ok        = {  48, 209,  88 },
    .cool      = {  90, 200, 250 },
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
    .cool      = { 230,  58,  48 },
    .muted     = {  76,  16,  16 },
};

static uint8_t g_canvas_buf[RSD_W * RSD_H * 3];
typedef struct {
    const rsd_pages_cfg *cfg;
    rsd_state           *st;
    long                 now_ms;
    int                  beep_on;
} ha_cb_ctx;

static void on_ha_states_cb(const char *json, void *ud)
{
    ha_cb_ctx *ctx = (ha_cb_ctx *)ud;
    if (ctx && ctx->cfg && ctx->st) {
        rsd_pages_apply_to_state(ctx->cfg, ctx->st, json);
        if (ctx->now_ms > 0) {
            rsd_notify_watch_doorbell(&g_nf, json, ctx->now_ms, ctx->beep_on);
        }
    }
}

#ifdef __linux__
static uint8_t g_prev_buf[RSD_W * RSD_H * 3];
static uint8_t g_next_buf[RSD_W * RSD_H * 3];
#endif

#ifdef __linux__
static volatile sig_atomic_t g_stop = 0;
static int g_grab_fd = -1;
static int g_grabbed = 0;

/* 后台异步采集线程共享状态（主循环 30 FPS 绝不阻塞在 HTTP/ubus 上） */
static pthread_mutex_t g_st_mtx = PTHREAD_MUTEX_INITIALIZER;
static rsd_state g_shared_st;
static rsd_pages_cfg g_shared_pg;
static rsd_prefs g_shared_pr;
static volatile int g_pr_updated = 0;
static volatile int g_poll_now = 1;
static volatile int g_data_ver = 0;

static void *bg_poller_thread(void *arg)
{
    int use_demo = *(int *)arg;
    long last_poll = 0;

    while (!g_stop) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        long now = ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;

        /* 每秒检查 rsd_pages.json、standby_config.json 与自定义待机照片是否有更新（热重载） */
        if (!use_demo) {
            rsd_pages_cfg pg_tmp;
            pthread_mutex_lock(&g_st_mtx);
            pg_tmp = g_shared_pg;
            pthread_mutex_unlock(&g_st_mtx);
            if (rsd_pages_reload_if_changed(&pg_tmp, NULL)) {
                pthread_mutex_lock(&g_st_mtx);
                g_shared_pg = pg_tmp;
                g_data_ver++;
                g_poll_now = 1;
                pthread_mutex_unlock(&g_st_mtx);
            }
            if (rsd_photo_check_reload()) {
                pthread_mutex_lock(&g_st_mtx);
                g_data_ver++;
                pthread_mutex_unlock(&g_st_mtx);
            }
            struct stat csb;
            if (stat(RSD_CFG_PATH, &csb) == 0 && csb.st_mtime != g_cfg_mtime) {
                rsd_prefs pr_tmp;
                prefs_load(&pr_tmp);
                pthread_mutex_lock(&g_st_mtx);
                g_cfg_mtime = csb.st_mtime;
                g_shared_pr = pr_tmp;
                g_pr_updated = 1;
                g_data_ver++;
                pthread_mutex_unlock(&g_st_mtx);
                fprintf(stderr, "[rsd] 热重载配置 tpl=%d theme=%d idle=%d city=%d\n",
                        pr_tmp.default_view, pr_tmp.theme, pr_tmp.idle_sec, pr_tmp.world_city);
            }
        }

        if (!use_demo && (g_poll_now || now - last_poll >= 5000L)) {
            rsd_state tmp;
            rsd_pages_cfg pg_tmp;
            int beep_on = 1;
            g_poll_now = 0;
            last_poll = now;

            pthread_mutex_lock(&g_st_mtx);
            tmp = g_shared_st;
            pg_tmp = g_shared_pg;
            beep_on = g_shared_pr.beep_on;
            pthread_mutex_unlock(&g_st_mtx);

            rsd_state_poll_local(&tmp);
            ha_cb_ctx hctx = { &pg_tmp, &tmp, now, beep_on };
            rsd_state_poll_ha_cb(&tmp, on_ha_states_cb, &hctx);

            pthread_mutex_lock(&g_st_mtx);
            tmp.light_page      = g_shared_st.light_page;
            tmp.climate_idx     = g_shared_st.climate_idx;
            tmp.floor_heat_idx  = g_shared_st.floor_heat_idx;
            tmp.cover_idx       = g_shared_st.cover_idx;
            tmp.fan_idx         = g_shared_st.fan_idx;
            tmp.hum_idx         = g_shared_st.hum_idx;
            tmp.vacuum_idx      = g_shared_st.vacuum_idx;
            tmp.camera_idx      = g_shared_st.camera_idx;
            tmp.scene_page      = g_shared_st.scene_page;
            tmp.scene_flash_idx = g_shared_st.scene_flash_idx;
            g_shared_st = tmp;
            g_data_ver++;
            pthread_mutex_unlock(&g_st_mtx);
        }

        /* 仅当处于摄像头页面时，后台按秒拉取 HA camera_proxy 实时画面 */
        if (!use_demo && g_on_camera_page) {
            static long last_cam_ms = 0;
            if (g_cam_refresh_now || now - last_cam_ms >= 1200L) {
                char ceid[64] = "";
                g_cam_refresh_now = 0;
                last_cam_ms = now;
                pthread_mutex_lock(&g_st_mtx);
                if (g_shared_st.camera_count > 0) {
                    int ci = g_shared_st.camera_idx % g_shared_st.camera_count;
                    snprintf(ceid, sizeof(ceid), "%s", g_shared_st.cameras[ci].entity_id);
                }
                pthread_mutex_unlock(&g_st_mtx);
                if (ceid[0]) {
                    static uint8_t cam_tmp[RSD_CAM_VIEW_W * RSD_CAM_VIEW_H * 3];
                    int rc = rsd_fetch_camera_rgb(ceid, cam_tmp, RSD_CAM_VIEW_W, RSD_CAM_VIEW_H);
                    pthread_mutex_lock(&g_st_mtx);
                    if (rc == 0) {
                        memcpy(g_cam_rgb, cam_tmp, sizeof(g_cam_rgb));
                        g_cam_has_frame = 1;
                        g_cam_err = 0;
                        snprintf(g_cam_last_eid, sizeof(g_cam_last_eid), "%s", ceid);
                    } else {
                        g_cam_err = rc;
                        if (strcmp(g_cam_last_eid, ceid) != 0) g_cam_has_frame = 0;
                    }
                    g_data_ver++;
                    pthread_mutex_unlock(&g_st_mtx);
                }
            }
        }
        usleep(100000);
    }
    return NULL;
}

/* 30 FPS 滑动过渡合成：dir_x/dir_y 表示新页面滑入方向（-1/0/+1），prog 为 [0..1] */
static void compose_slide(uint8_t *dst, const uint8_t *prev, const uint8_t *next,
                          int dir_x, int dir_y, float prog)
{
    /* cubic ease-out: 1 - (1 - t)^3 */
    float inv = 1.0f - prog;
    float e = 1.0f - inv * inv * inv;
    int ox = (int)(e * (float)RSD_W) * dir_x;
    int oy = (int)(e * (float)RSD_H) * dir_y;

    if (dir_x != 0) {
        int shift = (dir_x < 0) ? -ox : ox; /* 0..RSD_W */
        if (shift < 0) shift = 0;
        if (shift > RSD_W) shift = RSD_W;
        for (int y = 0; y < RSD_H; y++) {
            uint8_t *dr = dst + (size_t)y * RSD_W * 3;
            const uint8_t *pr = prev + (size_t)y * RSD_W * 3;
            const uint8_t *nr = next + (size_t)y * RSD_W * 3;
            if (dir_x < 0) {
                /* 左滑（下一页）：旧页向左退，新页从右进 */
                int remain = RSD_W - shift;
                if (remain > 0) memcpy(dr, pr + (size_t)shift * 3, (size_t)remain * 3);
                if (shift > 0)  memcpy(dr + (size_t)remain * 3, nr, (size_t)shift * 3);
            } else {
                /* 右滑（上一页）：旧页向右退，新页从左进 */
                int remain = RSD_W - shift;
                if (shift > 0)  memcpy(dr, nr + (size_t)remain * 3, (size_t)shift * 3);
                if (remain > 0) memcpy(dr + (size_t)shift * 3, pr, (size_t)remain * 3);
            }
        }
    } else if (dir_y != 0) {
        int shift = (dir_y < 0) ? -oy : oy;
        if (shift < 0) shift = 0;
        if (shift > RSD_H) shift = RSD_H;
        int remain = RSD_H - shift;
        if (dir_y < 0) {
            if (remain > 0) memcpy(dst, prev + (size_t)shift * RSD_W * 3, (size_t)remain * RSD_W * 3);
            if (shift > 0)  memcpy(dst + (size_t)remain * RSD_W * 3, next, (size_t)shift * RSD_W * 3);
        } else {
            if (shift > 0)  memcpy(dst, next + (size_t)remain * RSD_W * 3, (size_t)shift * RSD_W * 3);
            if (remain > 0) memcpy(dst + (size_t)shift * RSD_W * 3, prev, (size_t)remain * RSD_W * 3);
        }
    } else {
        memcpy(dst, next, RSD_W * RSD_H * 3);
    }
}

static void on_sig(int s) { (void)s; g_stop = 1; }

static void set_touch_grab(int fd, int grab)
{
    if (fd < 0 || grab == g_grabbed) return;
    if (ioctl(fd, EVIOCGRAB, grab ? 1 : 0) == 0) {
        g_grab_fd = fd;
        g_grabbed = grab;
    }
}

static void release_grab_atexit(void)
{
    if (g_grabbed && g_grab_fd >= 0) {
        (void)ioctl(g_grab_fd, EVIOCGRAB, 0);
        g_grabbed = 0;
    }
}

static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

/* 防止 s1e_standalone_app 在 standby_sec 超时后把背光 PWM 关掉导致黑屏，并支持夜间自动降亮 */
static int is_night_dim(int theme_mode, const struct tm *tm_now)
{
    if (theme_mode == THEME_RED) return 1;
    if (theme_mode == THEME_AUTO && tm_now && (tm_now->tm_hour >= 22 || tm_now->tm_hour < 7))
        return 1;
    return 0;
}

static void ensure_backlight_on(int day_pct, int night_dim)
{
    static int last_dim = -1;
    static int saved_day_pct = 50;
    if (!night_dim && day_pct > 15) saved_day_pct = day_pct;
    int target = night_dim ? 2 : saved_day_pct;

    FILE *f = fopen("/sys/class/pwm/pwmchip0/pwm0/enable", "r");
    int en = 1;
    if (f) {
        if (fscanf(f, "%d", &en) != 1) en = 1;
        fclose(f);
    }
    if (en == 0 || access("/tmp/screen_is_off", F_OK) == 0 || last_dim != night_dim) {
        last_dim = night_dim;
        rsd_set_backlight(target);
        unlink("/tmp/screen_is_off");
    }
}

/* 当网页控制台开启实时投屏（/tmp/fb_stream_req 存在）时，同步输出 BGRA32 到 /tmp/fb_stream.bin */
static void sync_web_fb_stream(const uint8_t *rgb)
{
    static uint8_t row_bgra[RSD_W * 4];
    if (access("/tmp/fb_stream_req", F_OK) != 0)
        return;
    FILE *f = fopen("/tmp/fb_stream.bin.rsd", "wb");
    if (!f) return;
    for (int y = 0; y < RSD_H; y++) {
        const uint8_t *sr = rgb + (size_t)y * RSD_W * 3;
        for (int x = 0; x < RSD_W; x++) {
            row_bgra[x * 4 + 0] = sr[x * 3 + 2]; /* B */
            row_bgra[x * 4 + 1] = sr[x * 3 + 1]; /* G */
            row_bgra[x * 4 + 2] = sr[x * 3 + 0]; /* R */
            row_bgra[x * 4 + 3] = 0xFF;          /* A */
        }
        fwrite(row_bgra, 1, sizeof(row_bgra), f);
    }
    fclose(f);
    rename("/tmp/fb_stream.bin.rsd", "/tmp/fb_stream.bin");
}
#endif

static const char *WEEKDAYS[7] = { "周日", "周一", "周二", "周三", "周四", "周五", "周六" };
static const char *MONTHS[12]  = {
    "1月", "2月", "3月", "4月", "5月", "6月",
    "7月", "8月", "9月", "10月", "11月", "12月"
};

static const char *weather_zh(const char *cond)
{
    if (!cond || !*cond) return "未知";
    if (strstr(cond, "partly")) return "多云";
    if (strstr(cond, "rain") || strstr(cond, "pour")) return "有雨";
    if (strstr(cond, "snow")) return "降雪";
    if (strstr(cond, "fog")) return "有雾";
    if (strstr(cond, "cloud")) return "阴天";
    if (strstr(cond, "night")) return "晴夜";
    if (strstr(cond, "sun") || strstr(cond, "clear")) return "晴朗";
    return cond;
}

static const rsd_palette *pick_palette(int theme_mode, const struct tm *tm_now)
{
    /* 夜间模式通过降低背光亮度实现，全天候保持经典深黑原色（无诡异红屏） */
    (void)theme_mode;
    (void)tm_now;
    return &PAL_CLASSIC;
}

static void draw_view_dots(rsd_canvas *cv, int active_idx, int total, const rsd_palette *p)
{
    if (active_idx < 0 || active_idx >= total || total <= 1) return;
    if (total > 12) total = 12;
    float cx = 470.0f;
    float step = 12.0f;
    float y0 = 240.0f - ((float)(total - 1) * step) * 0.5f;
    for (int i = 0; i < total; i++) {
        float cy = y0 + (float)i * step;
        if (i == active_idx)
            gfx_fill_circle(cv, cx, cy, 3.3f, p->accent, 235);
        else
            gfx_fill_circle(cv, cx, cy, 1.9f, p->muted, 150);
    }
}

static void draw_card(rsd_canvas *cv, float x, float y, float w, float h,
                      const rsd_palette *p)
{
    gfx_fill_rrect(cv, x, y, w, h, 36.0f, p->card, 255);
    gfx_stroke_rrect(cv, x, y, w, h, 36.0f, 1.5f, p->border, 220);
}

/* ======================== View 0: Digital ======================== */

static void render_digital(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p)
{
    char date_buf[48], pill[64];

    gfx_clear(cv, p->bg);

    snprintf(date_buf, sizeof(date_buf), "%s%d日  %s",
             MONTHS[t->tm_mon % 12], t->tm_mday, WEEKDAYS[t->tm_wday % 7]);
    gfx_draw_text_center(cv, 240, 42, date_buf, 3, p->accent, 245);

    {
        char hm[16];
        snprintf(hm, sizeof(hm), "%02d%c%02d",
                 t->tm_hour, (t->tm_sec & 1) ? ' ' : ':', t->tm_min);
        gfx_draw_big_string(cv, hm, 238.0f, 134.0f, 82.0f, 168.0f, 12.5f, 16.0f, p->primary);
        if (t->tm_sec & 1) {
            gfx_fill_circle(cv, 238.0f, 134.0f + 168.0f * 0.32f, 12.5f * 1.15f, p->primary, 75);
            gfx_fill_circle(cv, 238.0f, 134.0f + 168.0f * 0.68f, 12.5f * 1.15f, p->primary, 75);
        }
    }

    {
        float bx = 90.0f, by = 336.0f, bw = 300.0f;
        float prog = ((float)t->tm_sec + 1.0f) / 60.0f;
        gfx_capsule(cv, bx, by, bx + bw, by, 3.0f, p->card, 255);
        gfx_capsule(cv, bx, by, bx + bw * prog, by, 3.0f, p->accent, 230);
    }

    gfx_fill_rrect(cv, 56.0f, 382.0f, 368.0f, 54.0f, 27.0f, p->card, 255);
    gfx_stroke_rrect(cv, 56.0f, 382.0f, 368.0f, 54.0f, 27.0f, 1.5f, p->border, 220);

    if (st->has_weather && st->has_power) {
        snprintf(pill, sizeof(pill), "%d°C  |  %.1fW  |  核心 %d°C",
                 st->weather_temp, st->power_w, st->cpu_temp_c);
    } else if (st->has_power) {
        snprintf(pill, sizeof(pill), "功率 %.1fW  |  核心 %d°C",
                 st->power_w, st->cpu_temp_c);
    } else if (st->has_weather) {
        snprintf(pill, sizeof(pill), "天气 %d°C  %s",
                 st->weather_temp, weather_zh(st->weather_state));
    } else {
        snprintf(pill, sizeof(pill), "StandByRSD  |  %02d:%02d:%02d",
                 t->tm_hour, t->tm_min, t->tm_sec);
    }
    gfx_draw_text_center(cv, 240, 399, pill, 2, p->secondary, 245);
}

/* ======================== View 1: Rectangular Analogue ======================== */

static void rect_perimeter_pt(float angle_rad, float half_x, float half_y,
                              float *ox, float *oy)
{
    float dx = sinf(angle_rad);
    float dy = -cosf(angle_rad);
    float tx = (fabsf(dx) > 1e-5f) ? (half_x / fabsf(dx)) : 1e9f;
    float ty = (fabsf(dy) > 1e-5f) ? (half_y / fabsf(dy)) : 1e9f;
    float t = tx < ty ? tx : ty;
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

static void render_analogue(rsd_canvas *cv, const struct tm *t, float sub_sec,
                            const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    gfx_fill_rrect(cv, 16.0f, 16.0f, 448.0f, 448.0f, 64.0f, p->card, 235);
    gfx_stroke_rrect(cv, 16.0f, 16.0f, 448.0f, 448.0f, 64.0f, 2.0f, p->border, 220);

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

    gfx_draw_text_center(cv, 240,  76, "12", 3, p->primary, 240);
    gfx_draw_text_center(cv, 392, 230, "3",  3, p->primary, 240);
    gfx_draw_text_center(cv, 240, 384, "6",  3, p->primary, 240);
    gfx_draw_text_center(cv,  88, 230, "9",  3, p->primary, 240);

    {
        char dwin[16];
        snprintf(dwin, sizeof(dwin), "%s %d", WEEKDAYS[t->tm_wday % 7], t->tm_mday);
        gfx_fill_rrect(cv, 276.0f, 224.0f, 92.0f, 32.0f, 10.0f, p->bg, 220);
        gfx_stroke_rrect(cv, 276.0f, 224.0f, 92.0f, 32.0f, 10.0f, 1.2f, p->border, 200);
        gfx_draw_text_center(cv, 322, 233, dwin, 2, p->accent, 250);
    }

    if (st->has_weather || st->has_power) {
        char sub[24];
        if (st->has_weather) snprintf(sub, sizeof(sub), "%d^C", st->weather_temp);
        else snprintf(sub, sizeof(sub), "%.0fW", st->power_w);
        gfx_draw_text_center(cv, 240, 336, sub, 2, p->secondary, 220);
    }

    float sec_f  = (float)t->tm_sec + sub_sec;
    float sec_a  = sec_f * (float)(2.0 * M_PI / 60.0);
    float min_a  = ((float)t->tm_min + sec_f / 60.0f) * (float)(2.0 * M_PI / 60.0);
    float hour_a = ((float)(t->tm_hour % 12) + (float)t->tm_min / 60.0f) * (float)(2.0 * M_PI / 12.0);

    gfx_capsule(cv, 240.0f, 240.0f,
                240.0f + sinf(hour_a) * 112.0f, 240.0f - cosf(hour_a) * 112.0f,
                7.0f, p->primary, 255);
    gfx_capsule(cv, 240.0f, 240.0f,
                240.0f + sinf(min_a) * 164.0f, 240.0f - cosf(min_a) * 164.0f,
                4.8f, p->primary, 255);
    gfx_capsule(cv, 240.0f - sinf(sec_a) * 32.0f, 240.0f + cosf(sec_a) * 32.0f,
                240.0f + sinf(sec_a) * 182.0f, 240.0f - cosf(sec_a) * 182.0f,
                2.0f, p->alert, 255);
    gfx_fill_circle(cv, 240.0f, 240.0f, 9.5f, p->alert, 255);
    gfx_fill_circle(cv, 240.0f, 240.0f, 4.0f, p->bg, 255);
}

/* ======================== View 2: Dual-Column Widgets ======================== */

static void render_widgets(rsd_canvas *cv, const struct tm *t, float sub_sec,
                           const rsd_state *st, const rsd_palette *p)
{
    const float M = 20.0f, G = 16.0f, S = 212.0f;
    float x0 = M, x1 = M + S + G;
    float y0 = M, y1 = M + S + G;

    gfx_clear(cv, p->bg);

    /* 左上：迷你圆表盘 */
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
        float sec_f  = (float)t->tm_sec + sub_sec;
        float sec_a  = sec_f * (float)(2.0 * M_PI / 60.0);
        float min_a  = ((float)t->tm_min + sec_f / 60.0f) * (float)(2.0 * M_PI / 60.0);
        float hour_a = ((float)(t->tm_hour % 12) + (float)t->tm_min / 60.0f) * (float)(2.0 * M_PI / 12.0);
        gfx_capsule(cv, cx, cy, cx + sinf(hour_a) * 44.0f, cy - cosf(hour_a) * 44.0f, 4.2f, p->primary, 255);
        gfx_capsule(cv, cx, cy, cx + sinf(min_a)  * 64.0f, cy - cosf(min_a)  * 64.0f, 3.0f, p->primary, 255);
        gfx_capsule(cv, cx - sinf(sec_a) * 14.0f, cy + cosf(sec_a) * 14.0f,
                    cx + sinf(sec_a) * 70.0f, cy - cosf(sec_a) * 70.0f, 1.4f, p->alert, 255);
        gfx_fill_circle(cv, cx, cy, 5.0f, p->alert, 255);
    }

    /* 右上：日历 */
    draw_card(cv, x1, y0, S, S, p);
    {
        char hdr[24], day_s[8];
        snprintf(hdr, sizeof(hdr), "%s %s", WEEKDAYS[t->tm_wday % 7], MONTHS[t->tm_mon % 12]);
        gfx_draw_text_center(cv, (int)(x1 + S * 0.5f), (int)y0 + 26, hdr, 2, p->alert, 255);

        snprintf(day_s, sizeof(day_s), "%d", t->tm_mday);
        gfx_draw_big_string(cv, day_s, x1 + S * 0.5f, y0 + 62.0f, 52.0f, 94.0f, 7.5f, 12.0f, p->primary);

        for (int d = 0; d < 7; d++) {
            float dx = x1 + 36.0f + (float)d * 23.3f;
            float dy = y0 + 184.0f;
            if (d == t->tm_wday) gfx_fill_circle(cv, dx, dy, 5.5f, p->accent, 255);
            else gfx_fill_circle(cv, dx, dy, 3.0f, p->muted, 190);
        }
    }

    /* 左下：HA 天气 */
    draw_card(cv, x0, y1, S, S, p);
    {
        gfx_draw_weather_icon(cv, st->weather_state, x0 + 54.0f, y1 + 66.0f, 58.0f,
                              p->primary, p->accent, p->card);
        if (st->has_weather) {
            char tbuf[16];
            snprintf(tbuf, sizeof(tbuf), "%do", st->weather_temp);
            gfx_draw_big_string(cv, tbuf, x0 + 148.0f, y1 + 42.0f, 30.0f, 58.0f, 4.6f, 6.0f, p->primary);
            gfx_draw_text(cv, (int)x0 + 24, (int)y1 + 134, weather_zh(st->weather_state), 2, p->secondary, 240);
            if (st->weather_humidity >= 0) {
                char hbuf[24];
                snprintf(hbuf, sizeof(hbuf), "湿度 %d%%", st->weather_humidity);
                gfx_draw_text(cv, (int)x0 + 24, (int)y1 + 166, hbuf, 2, p->accent, 235);
            }
        } else {
            gfx_draw_text_center(cv, (int)(x0 + S * 0.5f), (int)y1 + 132, "暂无天气数据", 2, p->secondary, 200);
        }
    }

    /* 右下：S1E 功率 + 3 路可点击物理继电器开关 */
    draw_card(cv, x1, y1, S, S, p);
    {
        char pbuf[24], cbuf[24];
        gfx_draw_text(cv, (int)x1 + 24, (int)y1 + 20, "实时功率", 2, p->secondary, 220);
        if (st->has_power) snprintf(pbuf, sizeof(pbuf), "%.1fW", st->power_w);
        else snprintf(pbuf, sizeof(pbuf), "--W");
        gfx_draw_text(cv, (int)x1 + 24, (int)y1 + 52, pbuf, 4, p->primary, 255);

        snprintf(cbuf, sizeof(cbuf), "核心 %d°C", st->cpu_temp_c);
        gfx_draw_text(cv, (int)x1 + 24, (int)y1 + 98, cbuf, 2, p->accent, 235);

        for (int i = 0; i < 3; i++) {
            float rx = x1 + 20.0f + (float)i * 60.0f;
            float ry = y1 + 138.0f;
            int on = (st->relays[i] == 1);
            gfx_fill_rrect(cv, rx, ry, 52.0f, 50.0f, 16.0f,
                           on ? p->ok : p->bg, on ? 235 : 220);
            gfx_stroke_rrect(cv, rx, ry, 52.0f, 50.0f, 16.0f, 1.5f,
                             on ? p->ok : p->border, 220);
            char lbl[4];
            snprintf(lbl, sizeof(lbl), "%d", i + 1);
            gfx_draw_text_center(cv, (int)(rx + 26.0f), (int)(ry + 18.0f),
                                 lbl, 2, on ? p->bg : p->secondary, 255);
        }
    }
}

/* ======================== View 3: Media Player (可触控) ======================== */

static void render_media(rsd_canvas *cv, const struct tm *t, float anim_t,
                         const rsd_state *st, const rsd_palette *p)
{
    char tbuf[16];
    int playing = (strcmp(st->media_state, "playing") == 0);

    gfx_clear(cv, p->bg);

    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", t->tm_hour, t->tm_min);
    gfx_fill_rrect(cv, 176.0f, 20.0f, 128.0f, 36.0f, 18.0f, p->card, 255);
    gfx_stroke_rrect(cv, 176.0f, 20.0f, 128.0f, 36.0f, 18.0f, 1.2f, p->border, 210);
    gfx_draw_text_center(cv, 240, 31, tbuf, 2, p->primary, 245);

    gfx_fill_rrect(cv, 32.0f, 72.0f, 416.0f, 384.0f, 40.0f, p->card, 255);
    gfx_stroke_rrect(cv, 32.0f, 72.0f, 416.0f, 384.0f, 40.0f, 1.8f, p->border, 220);

    /* 黑胶唱片 */
    {
        float cx = 240.0f, cy = 176.0f;
        gfx_fill_circle(cv, cx, cy, 74.0f, p->bg, 255);
        gfx_stroke_circle(cv, cx, cy, 74.0f, 2.0f, playing ? p->accent : p->border, 230);
        gfx_stroke_circle(cv, cx, cy, 56.0f, 1.2f, p->muted, 150);
        gfx_stroke_circle(cv, cx, cy, 40.0f, 1.2f, p->muted, 130);
        gfx_fill_circle(cv, cx, cy, 22.0f, playing ? p->accent : p->muted, 245);
        gfx_fill_circle(cv, cx, cy, 7.0f, p->bg, 255);
        if (playing) {
            float a = anim_t * (float)(2.0 * M_PI / 12.0);
            gfx_fill_circle(cv, cx + cosf(a) * 48.0f, cy + sinf(a) * 48.0f, 4.0f, p->primary, 220);
        }
    }

    {
        char title[24], artist[32];
        snprintf(title, sizeof(title), "%.18s", st->media_title);
        snprintf(artist, sizeof(artist), "%.26s", st->media_artist);
        gfx_draw_text_center(cv, 240, 270, title, 3, p->primary, 255);
        gfx_draw_text_center(cv, 240, 304, artist, 2, p->secondary, 235);
    }

    /* 3 个触控播放按钮：PREV / PLAY-PAUSE / NEXT */
    {
        float by = 354.0f, bh = 68.0f;
        /* Prev */
        gfx_fill_rrect(cv, 64.0f, by, 96.0f, bh, 24.0f, p->bg, 230);
        gfx_stroke_rrect(cv, 64.0f, by, 96.0f, bh, 24.0f, 1.5f, p->border, 210);
        gfx_draw_text_center(cv, 112, 378, "上一曲", 2, p->primary, 235);

        /* Play / Pause */
        gfx_fill_rrect(cv, 178.0f, by, 124.0f, bh, 26.0f, p->accent, 245);
        gfx_draw_text_center(cv, 240, 378, playing ? "暂停" : "播放", 2, p->bg, 255);

        /* Next */
        gfx_fill_rrect(cv, 320.0f, by, 96.0f, bh, 24.0f, p->bg, 230);
        gfx_stroke_rrect(cv, 320.0f, by, 96.0f, bh, 24.0f, 1.5f, p->border, 210);
        gfx_draw_text_center(cv, 368, 378, "下一曲", 2, p->primary, 235);
    }
}

/* ======================== View 4: HA Smart Tiles (2x2 可点击) ======================== */

static void render_tiles(rsd_canvas *cv, const struct tm *t,
                         const rsd_state *st, const rsd_palette *p)
{
    const float M = 20.0f, G = 16.0f, S = 212.0f;
    float xs[2] = { M, M + S + G };
    float ys[2] = { 64.0f, 64.0f + 188.0f + G };
    char hdr[32];

    gfx_clear(cv, p->bg);
    snprintf(hdr, sizeof(hdr), "家居控制  %02d:%02d", t->tm_hour, t->tm_min);
    gfx_draw_text_center(cv, 240, 22, hdr, 2, p->secondary, 235);

    for (int i = 0; i < 4; i++) {
        float x = xs[i % 2], y = ys[i / 2], w = S, h = 188.0f;
        if (i < st->tile_count) {
            const rsd_ha_tile *tl = &st->tiles[i];
            int on = tl->is_on;
            gfx_fill_rrect(cv, x, y, w, h, 34.0f, on ? p->accent : p->card, on ? 235 : 255);
            gfx_stroke_rrect(cv, x, y, w, h, 34.0f, 1.5f, on ? p->accent : p->border, 220);

            /* 图标圆点 */
            gfx_fill_circle(cv, x + 46.0f, y + 48.0f, 20.0f,
                            on ? p->bg : p->bg, on ? 55 : 220);
            gfx_fill_circle(cv, x + 46.0f, y + 48.0f, 10.0f,
                            on ? p->bg : p->muted, 245);

            /* 域标签 */
            gfx_draw_text(cv, (int)x + 80, (int)y + 39,
                          strcmp(tl->domain, "light") == 0 ? "灯光" : "开关",
                          2, on ? p->bg : p->secondary, 230);

            /* 实体名 */
            char name[14];
            snprintf(name, sizeof(name), "%.12s", tl->label);
            gfx_draw_text(cv, (int)x + 24, (int)y + 100, name, 2,
                          on ? p->bg : p->primary, 255);

            /* 开启 / 关闭 状态 */
            gfx_draw_text(cv, (int)x + 24, (int)y + 138,
                          on ? "已开启" : "已关闭", 3, on ? p->bg : p->secondary, 245);
        } else {
            draw_card(cv, x, y, w, h, p);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.5f - 10),
                                 "暂无设备", 2, p->muted, 180);
        }
    }
}

/* ======================== View 5: World Clock (点阵世界地图 + 晨昏线) ======================== */

static float wmap_lon_to_x(float lon)
{
    /* [-180, +180] -> [16, 464] */
    return 16.0f + (lon + 180.0f) * (448.0f / 360.0f);
}

static float wmap_lat_to_y(float lat)
{
    /* [+78, -60] -> [52, 268] */
    return 52.0f + (78.0f - lat) * (216.0f / 138.0f);
}

static void render_world(rsd_canvas *cv, time_t now_utc,
                         const rsd_prefs *pr, const rsd_palette *p)
{
    struct tm utc_tm, city_tm;
    gmtime_r(&now_utc, &utc_tm);

    int cidx = pr->world_city;
    if (cidx < 0 || cidx >= WMAP_CITY_COUNT) cidx = 0;
    const rsd_city *city = &WMAP_CITIES[cidx];

    time_t city_t = now_utc + (time_t)city->tz_offset_m * 60;
    gmtime_r(&city_t, &city_tm);

    gfx_clear(cv, p->bg);

    /* 天文太阳赤纬 δ 与直射经度 λ_sun */
    float doy = (float)(utc_tm.tm_yday + 1);
    float decl_deg = -23.44f * cosf((float)(2.0 * M_PI / 365.0) * (doy + 10.0f));
    float decl = decl_deg * (float)(M_PI / 180.0);
    if (fabsf(decl) < 0.015f) decl = (decl >= 0.0f) ? 0.015f : -0.015f;
    float utc_h = (float)utc_tm.tm_hour + (float)utc_tm.tm_min / 60.0f + (float)utc_tm.tm_sec / 3600.0f;
    float sun_lon = 180.0f - 15.0f * utc_h;

    /* 1. 绘制 56x24 世界大陆点阵（白昼高亮，黑夜暗淡） */
    for (int r = 0; r < WMAP_ROWS; r++) {
        float lat = 78.0f - (float)r * (138.0f / (float)(WMAP_ROWS - 1));
        float lat_r = lat * (float)(M_PI / 180.0);
        float py = wmap_lat_to_y(lat);
        for (int c = 0; c < WMAP_COLS; c++) {
            if (WMAP_GRID[r][c] != '#') continue;
            float lon = -180.0f + ((float)c + 0.5f) * (360.0f / (float)WMAP_COLS);
            float dlon = (lon - sun_lon) * (float)(M_PI / 180.0);
            float sin_alt = sinf(lat_r) * sinf(decl) + cosf(lat_r) * cosf(decl) * cosf(dlon);
            float px = wmap_lon_to_x(lon);
            if (sin_alt >= 0.0f) {
                gfx_fill_circle(cv, px, py, 2.55f, p->primary, 200);
            } else {
                gfx_fill_circle(cv, px, py, 2.55f, p->muted, 185);
            }
        }
    }

    /* 2. 绘制平滑抗锯齿晨昏线（Solar Terminator Curve） */
    {
        float prev_x = -1.0f, prev_y = 0.0f;
        float tan_d = tanf(decl);
        for (int ix = 0; ix <= 480; ix += 4) {
            float lon = -180.0f + ((float)ix - 16.0f) * (360.0f / 448.0f);
            float dlon = (lon - sun_lon) * (float)(M_PI / 180.0);
            float lat_r = atanf(-cosf(dlon) / tan_d);
            float lat_deg = lat_r * (float)(180.0 / M_PI);
            float py = wmap_lat_to_y(lat_deg);
            if (prev_x >= 0.0f) {
                gfx_capsule(cv, prev_x, prev_y, (float)ix, py, 1.35f, p->secondary, 165);
            }
            prev_x = (float)ix;
            prev_y = py;
        }
    }

    /* 3. 城市橙色发光定位点（白环 + 橙芯） */
    {
        float pin_x = wmap_lon_to_x(city->lon);
        float pin_y = wmap_lat_to_y(city->lat);
        gfx_fill_circle(cv, pin_x, pin_y, 8.2f, p->primary, 255);
        gfx_fill_circle(cv, pin_x, pin_y, 5.6f, p->accent, 255);
    }

    /* 4. 左下角：橙色城市名 + 超大白色粗体 HH:MM */
    {
        char hm[16], tz[16];
        int hrs = city->tz_offset_m / 60;
        gfx_draw_text(cv, 32, 300, city->name, 3, p->accent, 255);
        snprintf(tz, sizeof(tz), "UTC%+d", hrs);
        gfx_draw_text(cv, 368, 306, tz, 2, p->secondary, 200);

        snprintf(hm, sizeof(hm), "%02d:%02d", city_tm.tm_hour, city_tm.tm_min);
        gfx_draw_big_string(cv, hm, 214.0f, 340.0f, 68.0f, 108.0f, 11.0f, 14.0f, p->primary);
    }
}

/* ======================== View 6: StandByRSD 控制中心与兜底设置 ======================== */

static void render_controls(rsd_canvas *cv, const struct tm *t,
                            const rsd_state *st, int theme_mode,
                            int reboot_armed, const rsd_palette *p)
{
    char hdr[32], bbuf[24], net_line[32], mem_line[32];
    gfx_clear(cv, p->bg);

    snprintf(hdr, sizeof(hdr), "控制中心  %02d:%02d", t->tm_hour, t->tm_min);
    gfx_draw_text_center(cv, 240, 20, hdr, 2, p->secondary, 235);

    /* 1. 顶部：背光亮度条卡片 (y=56..168) */
    draw_card(cv, 20.0f, 56.0f, 440.0f, 112.0f, p);
    gfx_draw_text(cv, 44, 74, "屏幕亮度", 2, p->secondary, 235);
    snprintf(bbuf, sizeof(bbuf), "%d%%", st->backlight_pct);
    gfx_draw_text(cv, 376, 74, bbuf, 2, p->accent, 255);
    {
        float sx = 46.0f, sy = 128.0f, sw = 388.0f;
        float fill = sw * (float)st->backlight_pct / 100.0f;
        gfx_capsule(cv, sx, sy, sx + sw, sy, 13.0f, p->bg, 255);
        gfx_capsule(cv, sx, sy, sx + (fill < 24.0f ? 24.0f : fill), sy, 13.0f, p->accent, 240);
        gfx_fill_circle(cv, sx + fill, sy, 16.0f, p->primary, 255);
    }

    /* 2. 中间双卡：夜间降亮模式 (左) + 系统/网络信息 (右) (y=184..332) */
    draw_card(cv, 20.0f, 184.0f, 212.0f, 148.0f, p);
    gfx_draw_text(cv, 42, 204, "夜间模式", 2, p->secondary, 230);
    {
        const char *tn = (theme_mode == THEME_RED) ? "低亮护眼" :
                         (theme_mode == THEME_CLASSIC ? "正常亮度" : "22-07自动");
        gfx_draw_text(cv, 42, 244, tn, 3, p->accent, 255);
        gfx_draw_text(cv, 42, 294, "点击切换降亮", 2, p->muted, 220);
    }

    draw_card(cv, 248.0f, 184.0f, 212.0f, 148.0f, p);
    gfx_draw_text(cv, 270, 204, "系统状态", 2, p->secondary, 230);
    snprintf(net_line, sizeof(net_line), "%.14s", st->ip_addr[0] ? st->ip_addr : "离线");
    gfx_draw_text(cv, 270, 240, net_line, 2, p->primary, 250);
    snprintf(mem_line, sizeof(mem_line), "内存%dM %d°C", st->mem_avail_mb, st->cpu_temp_c);
    gfx_draw_text(cv, 270, 270, mem_line, 2, p->accent, 235);
    gfx_draw_text(cv, 270, 300, st->wifi_ssid[0] ? st->wifi_ssid : "无线网络", 2, p->muted, 220);

    /* 3. 底部三键：蜂鸣 / 重启(双击确认) / 系统设置 (y=348..452) */
    draw_card(cv, 20.0f, 348.0f, 136.0f, 104.0f, p);
    gfx_draw_text_center(cv, 88, 380, "提示音", 2, p->primary, 245);
    gfx_draw_text_center(cv, 88, 412, "点击测试", 2, p->muted, 210);

    gfx_fill_rrect(cv, 172.0f, 348.0f, 136.0f, 104.0f, 32.0f,
                   reboot_armed ? p->alert : p->card, reboot_armed ? 235 : 255);
    gfx_stroke_rrect(cv, 172.0f, 348.0f, 136.0f, 104.0f, 32.0f, 1.6f, p->alert, 220);
    gfx_draw_text_center(cv, 240, 380, reboot_armed ? "确认重启" : "重启设备", 2,
                         reboot_armed ? p->bg : p->alert, 255);
    gfx_draw_text_center(cv, 240, 412, reboot_armed ? "再次点击" : "安全重启", 2,
                         reboot_armed ? p->bg : p->muted, 220);

    draw_card(cv, 324.0f, 348.0f, 136.0f, 104.0f, p);
    gfx_draw_text_center(cv, 392, 380, "系统设置", 2, p->accent, 250);
    gfx_draw_text_center(cv, 392, 412, "配网/HK", 2, p->muted, 210);
}

/* ======================== View 6: StandByRSD 设置页 ======================== */

static const char *tpl_name(int tpl)
{
    switch (tpl) {
    case TPL_WORLD:    return "世界地图";
    case TPL_PHOTO:    return "自定义照片";
    case TPL_DIGITAL:  return "数字时钟";
    case TPL_ANALOGUE: return "方形表盘";
    case TPL_CALENDAR: return "时钟日历";
    default:           return "世界地图";
    }
}

static void render_frame(rsd_canvas *cv, int page, const rsd_prefs *pr,
                         const rsd_set_ctx *sctx, const rsd_pages_cfg *pg,
                         int reboot_armed, time_t now_utc, const struct tm *t,
                         float sub_sec, float anim_t, const rsd_state *st)
{
    const rsd_palette *p = pick_palette(pr->theme, t);
    int is_red = (p == &PAL_RED);
    int kinds[RSD_PAGE_MAX];
    int active_n = rsd_pages_build_active(pg, st, kinds, RSD_PAGE_MAX);
    int total = 1 + active_n;

    if (page == PAGE_CONTROLS) {
        render_controls(cv, t, st, pr->theme, reboot_armed, p);
        if (g_nf.active) rsd_render_notify(cv, &g_nf, anim_t, p);
        return;
    }
    if (page == PAGE_PIN) {
        rsd_render_pin(cv, &g_pin, p);
        if (g_nf.active) rsd_render_notify(cv, &g_nf, anim_t, p);
        return;
    }
    if (page == PAGE_SETTINGS) {
        rsd_render_settings_suite(cv, t, st, sctx, pr->default_view, pr->theme, pr->beep_on, p);
        if (g_nf.active) rsd_render_notify(cv, &g_nf, anim_t, p);
        return;
    }
    if (page == PAGE_STANDBY) {
        switch (pr->default_view % TPL_COUNT) {
        case TPL_PHOTO:    rsd_render_photo_standby(cv, t, st, is_red, p); break;
        case TPL_DIGITAL:  render_digital(cv, t, st, p);                   break;
        case TPL_ANALOGUE: render_analogue(cv, t, sub_sec, st, p);         break;
        case TPL_CALENDAR: render_widgets(cv, t, sub_sec, st, p);          break;
        default:           render_world(cv, now_utc, pr, p);               break;
        }
        draw_view_dots(cv, 0, total, p);
        if (g_nf.active) rsd_render_notify(cv, &g_nf, anim_t, p);
        return;
    }

    int idx = page - 1;
    if (idx < 0 || idx >= active_n) idx = 0;
    int kind = kinds[idx];
    switch (kind) {
    case PG_DASHBOARD:  render_widgets(cv, t, sub_sec, st, p);       break;
    case PG_ENERGY:     rsd_render_energy(cv, t, st, p);             break;
    case PG_LIGHTS:     rsd_render_lights(cv, t, st, p);             break;
    case PG_COVERS:     rsd_render_cover(cv, t, st, p);              break;
    case PG_CLIMATE:    rsd_render_climate(cv, t, st, p);            break;
    case PG_FLOOR_HEAT: rsd_render_floor_heat(cv, t, st, p);         break;
    case PG_HUMIDIFIER: rsd_render_humidifier(cv, t, st, p);         break;
    case PG_PURIFIER:   rsd_render_fan(cv, t, anim_t, st, p);        break;
    case PG_VACUUM:     rsd_render_vacuum(cv, t, anim_t, st, p);     break;
    case PG_CAMERA:     rsd_render_camera(cv, t, st, g_cam_rgb, g_cam_has_frame, g_cam_err, is_red, p); break;
    case PG_SCENES:     rsd_render_scenes(cv, t, st, p);             break;
    case PG_MEDIA:      render_media(cv, t, anim_t, st, p);          break;
    default:            render_widgets(cv, t, sub_sec, st, p);       break;
    }
    draw_view_dots(cv, idx + 1, total, p);
    if (g_nf.active) rsd_render_notify(cv, &g_nf, anim_t, p);
}

/* ======================== 触摸输入与点击命中判定 ======================== */

#ifdef __linux__
#define EV_SIZE   16
#define MY_EV_KEY 1
#define MY_EV_ABS 3
#define MY_BTN_TOUCH 330
#define MY_ABS_X  53
#define MY_ABS_Y  54

enum {
    ACT_NONE      = 0,
    ACT_TOGGLE_CC = 1,   /* 左滑 / 右滑 / 顶边下拉：打开或关闭 StandByRSD 控制中心 */
    ACT_NEXT_VIEW = 2,   /* 中部上滑下一视图 */
    ACT_PREV_VIEW = 3,   /* 中部下滑上一视图 */
    ACT_DBL_TAP   = 4,   /* 双击切换主题 */
    ACT_TAP       = 5    /* 单击（携带坐标 tap_x, tap_y） */
};

typedef struct {
    int fd;
    int touching;
    int cur_x, cur_y;
    int start_x, start_y;
    int tap_x, tap_y;
    long last_activity_ms;
    long last_tap_ms;
} rsd_input;

static int input_open(rsd_input *in)
{
    memset(in, 0, sizeof(*in));
    in->fd = open("/dev/input/event1", O_RDONLY | O_NONBLOCK);
    in->last_activity_ms = now_ms();
    return in->fd >= 0 ? 0 : -1;
}

static int input_poll(rsd_input *in, int active)
{
    unsigned char buf[2048];
    ssize_t n;
    long now = now_ms();
    int action = ACT_NONE;

    if (in->fd < 0) return ACT_NONE;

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

            if (type == MY_EV_ABS && code == MY_ABS_X) in->cur_x = val;
            else if (type == MY_EV_ABS && code == MY_ABS_Y) in->cur_y = val;
            else if (type == MY_EV_KEY && code == MY_BTN_TOUCH) {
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

                    if (in->start_y < 100 && dy >= 80 && ady > adx) {
                        /* 从顶部区域下拉：打开 StandByRSD 控制中心 */
                        action = ACT_TOGGLE_CC;
                    } else if (adx >= 100 && adx > ady) {
                        /* 左滑下一页、右滑上一页（符合 S1E 与手机横向翻页直觉） */
                        action = (dx < 0) ? ACT_NEXT_VIEW : ACT_PREV_VIEW;
                    } else if (ady >= 100 && ady > adx) {
                        /* 上滑下一视图（在控制中心/设置页里上滑即关闭返回）；中部下滑上一视图 */
                        action = (dy < 0) ? ACT_NEXT_VIEW : ACT_PREV_VIEW;
                    } else if (adx < 45 && ady < 45) {
                        in->tap_x = in->cur_x;
                        in->tap_y = in->cur_y;
                        if (now - in->last_tap_ms <= 360) {
                            in->last_tap_ms = 0;
                            action = ACT_DBL_TAP;
                        } else {
                            in->last_tap_ms = now;
                            action = ACT_TAP;
                        }
                    }
                }
            }
        }
    }
    return action;
}

static int tap_widgets_relays(int x, int y, rsd_state *st, int beep_on)
{
    if (y >= 376 && y <= 448 && x >= 258 && x <= 452) {
        for (int i = 0; i < 3; i++) {
            int rx = 268 + i * 60;
            if (x >= rx - 6 && x <= rx + 58) {
                int next = (st->relays[i] == 1) ? 0 : 1;
                if (rsd_set_relay(i + 1, next) == 0) {
                    st->relays[i] = next;
                    if (beep_on) rsd_beep();
                    return 2;
                }
            }
        }
    }
    return 0;
}

/* 处理各视图上的卡片点击，返回: 0=无, 1=息屏, 2=重绘, 3=打开设置页, 4=返回控制中心, 5=刷新HA, 6=进第1控制页 */
static int handle_tap(int page, int x, int y, rsd_state *st, rsd_prefs *pr,
                      rsd_set_ctx *sctx, const rsd_pages_cfg *pg, int *reboot_armed)
{
    if (page == PAGE_STANDBY) {
        if ((pr->default_view % TPL_COUNT) == TPL_CALENDAR) {
            int r = tap_widgets_relays(x, y, st, pr->beep_on);
            if (r) return r;
        }
        if (pr->beep_on) rsd_beep();
        return 6;
    }

    if (page == PAGE_CONTROLS) {
        if (y >= 88 && y <= 168 && x >= 30 && x <= 450) {
            int pct = (x - 46) * 100 / 388;
            if (pct < 5) pct = 5;
            if (pct > 100) pct = 100;
            *reboot_armed = 0;
            if (rsd_set_backlight(pct) == 0) {
                st->backlight_pct = pct;
                return 2;
            }
        }
        if (x >= 20 && x <= 232 && y >= 184 && y <= 332) {
            *reboot_armed = 0;
            pr->theme = (pr->theme + 1) % 3;
            prefs_save(pr);
            if (pr->beep_on) rsd_beep();
            return 2;
        }
        if (x >= 20 && x <= 156 && y >= 348 && y <= 452) {
            *reboot_armed = 0;
            rsd_beep();
            return 2;
        }
        if (x >= 172 && x <= 308 && y >= 348 && y <= 452) {
            if (*reboot_armed) {
                rsd_beep();
                sync();
                execl("/sbin/reboot", "reboot", (char *)NULL);
                (void)system("reboot");
            } else {
                *reboot_armed = 1;
                if (pr->beep_on) rsd_beep();
                return 2;
            }
        }
        if (x >= 324 && x <= 460 && y >= 348 && y <= 452) {
            *reboot_armed = 0;
            if (pr->beep_on) rsd_beep();
            return 3;
        }
        *reboot_armed = 0;
        return 0;
    }

    if (page == PAGE_SETTINGS) {
        int r = rsd_tap_settings_suite(x, y, st, sctx, &pr->default_view, &pr->theme, &pr->beep_on);
        if (r == 2) prefs_save(pr);
        return r;
    }

    /* StandByRSD 固定模板域页面点击分发 */
    int kinds[RSD_PAGE_MAX];
    int active_n = rsd_pages_build_active(pg, st, kinds, RSD_PAGE_MAX);
    int idx = page - 1;
    if (idx < 0 || idx >= active_n) return 0;
    switch (kinds[idx]) {
    case PG_DASHBOARD:  return tap_widgets_relays(x, y, st, pr->beep_on);
    case PG_ENERGY:     return 5; /* 点击全屋用电页任意处立即刷新电表读数 */
    case PG_LIGHTS:     return rsd_tap_lights(x, y, st, pr->beep_on);
    case PG_COVERS:     return rsd_tap_cover(x, y, st, pr->beep_on);
    case PG_CLIMATE:    return rsd_tap_climate(x, y, st, pr->beep_on);
    case PG_FLOOR_HEAT: return rsd_tap_floor_heat(x, y, st, pr->beep_on);
    case PG_HUMIDIFIER: return rsd_tap_humidifier(x, y, st, pr->beep_on);
    case PG_PURIFIER:   return rsd_tap_fan(x, y, st, pr->beep_on);
    case PG_VACUUM:     return rsd_tap_vacuum(x, y, st, pr->beep_on);
    case PG_CAMERA: {
        int r = rsd_tap_camera(x, y, st, pr->beep_on);
        if (r == 2) {
            if (st->camera_count > 0 &&
                strcmp(g_cam_last_eid, st->cameras[st->camera_idx % st->camera_count].entity_id) != 0)
                g_cam_has_frame = 0;
            g_cam_err = 0;
            g_cam_refresh_now = 1;
        }
        return r;
    }
    case PG_SCENES:     return rsd_tap_scenes(x, y, st, pr->beep_on);
    case PG_MEDIA:
        if (y >= 344 && y <= 432 && st->media_entity[0]) {
            if (x >= 60 && x <= 164) {
                rsd_ha_call_service("media_player", "media_previous_track", st->media_entity);
                if (pr->beep_on) rsd_beep();
                return 2;
            } else if (x >= 174 && x <= 306) {
                rsd_ha_call_service("media_player", "media_play_pause", st->media_entity);
                snprintf(st->media_state, sizeof(st->media_state),
                         strcmp(st->media_state, "playing") == 0 ? "paused" : "playing");
                if (pr->beep_on) rsd_beep();
                return 2;
            } else if (x >= 316 && x <= 420) {
                rsd_ha_call_service("media_player", "media_next_track", st->media_entity);
                if (pr->beep_on) rsd_beep();
                return 2;
            }
        }
        return 0;
    default:
        return 0;
    }
}
#endif

static void usage(const char *p)
{
    fprintf(stderr,
        "用法: %s [选项]\n"
        "  --idle N                  退出到原生界面后无操作 N 秒自动回到 StandBy（默认 45）\n"
        "  --start-active            启动后立即进入 StandBy（默认开启）\n"
        "  --wait-idle               启动后先停在原生界面，等空闲后再进入 StandBy\n"
        "  --view 0..5               0=digital 1=analogue 2=widgets 3=media 4=tiles 5=controls\n"
        "  --theme classic|red|auto  主题模式（默认 auto，22:00-07:00 自动夜间红）\n"
        "  --preview PATH.bmp        离线渲染一帧到 BMP 并退出\n"
        "  --demo                    使用内置演示数据\n", p);
}

int main(int argc, char **argv)
{
    rsd_prefs pr;
    int start_active = 1;
    int view = -1;
    const char *preview_path = NULL;
    int use_demo = 0;

    prefs_load(&pr);

    rsd_set_ctx sctx;
    memset(&sctx, 0, sizeof(sctx));
    sctx.main_view_cnt = TPL_COUNT;
    sctx.view_name_fn = tpl_name;

    const char *layout_arg = NULL;
    int tpl_arg = -1;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--sub") && i + 1 < argc)
            sctx.subpage = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--tpl") && i + 1 < argc)
            tpl_arg = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--layout") && i + 1 < argc)
            layout_arg = argv[++i];
        else if (!strcmp(argv[i], "--idle") && i + 1 < argc)
            pr.idle_sec = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--start-active"))
            start_active = 1;
        else if (!strcmp(argv[i], "--wait-idle"))
            start_active = 0;
        else if (!strcmp(argv[i], "--view") && i + 1 < argc)
            view = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) {
            const char *tv = argv[++i];
            if (!strcmp(tv, "red")) pr.theme = THEME_RED;
            else if (!strcmp(tv, "classic")) pr.theme = THEME_CLASSIC;
            else pr.theme = THEME_AUTO;
        } else if (!strcmp(argv[i], "--preview") && i + 1 < argc)
            preview_path = argv[++i];
        else if (!strcmp(argv[i], "--demo"))
            use_demo = 1;
        else {
            usage(argv[0]);
            return 1;
        }
    }
    if (tpl_arg >= 0 && tpl_arg < TPL_COUNT) pr.default_view = tpl_arg;
    if (view < 0) view = PAGE_STANDBY;
    if (pr.idle_sec < 5) pr.idle_sec = 5;
    (void)start_active;

    rsd_canvas cv;
    gfx_init(&cv, g_canvas_buf, RSD_W, RSD_H);

    rsd_pages_init_defaults(&g_pages_cfg);
    rsd_pages_reload_if_changed(&g_pages_cfg, layout_arg);
    rsd_photo_check_reload();

    rsd_state st;
    if (use_demo) {
        rsd_state_fill_demo(&st);
    } else {
        rsd_state_init(&st);
        rsd_state_poll_local(&st);
        ha_cb_ctx hctx = { &g_pages_cfg, &st, 0, pr.beep_on };
        rsd_state_poll_ha_cb(&st, on_ha_states_cb, &hctx);
    }

    if (preview_path) {
        time_t now = time(NULL);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        render_frame(&cv, view, &pr, &sctx, &g_pages_cfg, 0, now, &tm_now, 0.0f, 0.0f, &st);
        if (gfx_save_bmp(&cv, preview_path) != 0) {
            fprintf(stderr, "[rsd] 写入 %s 失败\n", preview_path);
            return 2;
        }
        return 0;
    }

#ifdef __linux__
    s1e_fb fb;
    rsd_input in;

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    atexit(release_grab_atexit);

    if (s1e_fb_open(&fb) != 0) {
        fprintf(stderr, "[rsd] 打不开 /dev/fb0\n");
        return 3;
    }
    if (input_open(&in) != 0) {
        fprintf(stderr, "[rsd] 打不开 /dev/input/event1\n");
        s1e_fb_close(&fb);
        return 4;
    }

    int sleeping = 0;
    int last_sec = -1;
    int seen_ver = -1;
    int dirty = 1;
    int prev_view = view;
    int reboot_armed = 0;
    long last_web_ms = 0;
    long last_ov_ms = 0;
    rsd_pin_reload_if_changed(&g_pin);

    /* 30 FPS 滑动过渡动画状态 */
    int trans_active = 0;
    int trans_dx = 0, trans_dy = 0;
    long trans_start_ms = 0;
    const long TRANS_DUR_MS = 200;

    g_shared_st = st;
    g_shared_pg = g_pages_cfg;
    g_shared_pr = pr;
    {
        struct stat csb;
        if (stat(RSD_CFG_PATH, &csb) == 0) g_cfg_mtime = csb.st_mtime;
    }
    pthread_t poller_tid;
    pthread_attr_t pattr;
    pthread_attr_init(&pattr);
    pthread_attr_setstacksize(&pattr, 64 * 1024);
    int has_poller = (pthread_create(&poller_tid, &pattr, bg_poller_thread, &use_demo) == 0);
    pthread_attr_destroy(&pattr);

    set_touch_grab(in.fd, 1);

    fprintf(stderr, "[rsd] 启动完成 (30FPS + StandByRSD 模板页) page=%d tpl=%d active=%d\n",
            view, pr.default_view, total_main_pages(&g_pages_cfg, &st));

    rsd_canvas next_cv;
    gfx_init(&next_cv, g_next_buf, RSD_W, RSD_H);

    while (!g_stop) {
        long t0 = now_ms();
        int act = input_poll(&in, 1);

        if (t0 - last_ov_ms >= 300) {
            last_ov_ms = t0;
            rsd_pin_reload_if_changed(&g_pin);
            if (rsd_notify_poll(&g_nf, t0, pr.beep_on)) {
                if (sleeping && g_nf.active) {
                    sleeping = 0;
                    rsd_set_backlight(st.backlight_pct > 5 ? st.backlight_pct : 30);
                }
                dirty = 1;
            }
        }

        if (sleeping) {
            if (act != ACT_NONE) {
                sleeping = 0;
                rsd_set_backlight(st.backlight_pct > 5 ? st.backlight_pct : 30);
                view = PAGE_STANDBY;
                dirty = 1;
                fprintf(stderr, "[rsd] 触摸唤醒屏幕\n");
            } else {
                usleep(80000);
                continue;
            }
        } else {
            if (g_data_ver != seen_ver) {
                pthread_mutex_lock(&g_st_mtx);
                st = g_shared_st;
                g_pages_cfg = g_shared_pg;
                if (g_pr_updated) {
                    pr = g_shared_pr;
                    g_pr_updated = 0;
                    view = PAGE_STANDBY;
                }
                seen_ver = g_data_ver;
                pthread_mutex_unlock(&g_st_mtx);
                dirty = 1;
            }

            int total = total_main_pages(&g_pages_cfg, &st);
            if (view < PAGE_CONTROLS && view >= total) view = PAGE_STANDBY;
            int old_view = view;
            int sdx = 0, sdy = 0;

            if (act == ACT_TOGGLE_CC) {
                reboot_armed = 0;
                if (view < PAGE_CONTROLS) {
                    prev_view = view;
                    view = PAGE_CONTROLS;
                    sdy = 1;
                } else {
                    view = prev_view;
                    sdy = -1;
                }
                dirty = 1;
            } else if (act == ACT_NEXT_VIEW) {
                reboot_armed = 0;
                if (view >= PAGE_CONTROLS) { view = prev_view; sdy = -1; }
                else { view = (view + 1) % total; sdx = -1; }
                dirty = 1;
            } else if (act == ACT_PREV_VIEW) {
                reboot_armed = 0;
                if (view >= PAGE_CONTROLS) { view = prev_view; sdy = -1; }
                else { view = (view + total - 1) % total; sdx = 1; }
                dirty = 1;
            } else if (act == ACT_DBL_TAP) {
                reboot_armed = 0;
                pr.theme = (pr.theme == THEME_RED) ? THEME_CLASSIC : THEME_RED;
                prefs_save(&pr);
                dirty = 1;
            } else if (act == ACT_TAP) {
                if (g_nf.active) {
                    rsd_tap_notify(in.tap_x, in.tap_y, &g_nf, pr.beep_on);
                    dirty = 1;
                } else if (view == PAGE_PIN) {
                    int pr_res = rsd_tap_pin(in.tap_x, in.tap_y, &g_pin, pr.beep_on);
                    if (pr_res == 2) {
                        sctx.subpage = SET_SUB_GRID;
                        sctx.confirm_arm = 0;
                        view = PAGE_SETTINGS;
                        sdx = -1;
                        dirty = 1;
                    } else if (pr_res == 3) {
                        view = PAGE_CONTROLS;
                        sdx = 1;
                        dirty = 1;
                    } else if (pr_res == 1) {
                        dirty = 1;
                    }
                } else {
                int r = handle_tap(view, in.tap_x, in.tap_y, &st, &pr, &sctx, &g_pages_cfg, &reboot_armed);
                if (r == 1) {
                    int fd = open("/sys/class/pwm/pwmchip0/pwm0/enable", O_WRONLY);
                    if (fd >= 0) { (void)write(fd, "0", 1); close(fd); }
                    sleeping = 1;
                    fprintf(stderr, "[rsd] 进入手动息屏，轻触唤醒\n");
                    usleep(250000);
                    continue;
                } else if (r == 2) {
                    pthread_mutex_lock(&g_st_mtx);
                    g_shared_st = st;
                    pthread_mutex_unlock(&g_st_mtx);
                    dirty = 1;
                } else if (r == 3) {
                    if (g_pin.enabled) {
                        rsd_pin_reset_input(&g_pin);
                        view = PAGE_PIN;
                        sdx = -1;
                        dirty = 1;
                    } else {
                        sctx.subpage = SET_SUB_GRID;
                        sctx.confirm_arm = 0;
                        view = PAGE_SETTINGS;
                        sdx = -1;
                        dirty = 1;
                    }
                } else if (r == 4) {
                    view = PAGE_CONTROLS;
                    sdx = 1;
                    dirty = 1;
                } else if (r == 5) {
                    g_poll_now = 1;
                    dirty = 1;
                } else if (r == 6) {
                    view = 1; /* 直达经典综合卡片页 */
                    sdx = -1;
                    dirty = 1;
                }
                }
            }

            /* 处于非待机页且超过 idle_sec 秒无触摸时，自动平滑滑回待机页 */
            if (act == ACT_NONE && view != PAGE_STANDBY &&
                (t0 - in.last_activity_ms) >= (long)pr.idle_sec * 1000L) {
                view = PAGE_STANDBY;
                sdx = 1;
                dirty = 1;
            }

            if (view != old_view && (sdx != 0 || sdy != 0)) {
                struct timespec rt;
                struct tm tm_now;
                clock_gettime(CLOCK_REALTIME, &rt);
                localtime_r(&rt.tv_sec, &tm_now);
                float sub = (float)rt.tv_nsec / 1e9f;
                float anim_t = (float)t0 / 1000.0f;

                memcpy(g_prev_buf, g_canvas_buf, sizeof(g_prev_buf));
                render_frame(&next_cv, view, &pr, &sctx, &g_pages_cfg, reboot_armed,
                             rt.tv_sec, &tm_now, sub, anim_t, &st);
                trans_active = 1;
                trans_dx = sdx;
                trans_dy = sdy;
                trans_start_ms = t0;
            }
        }

        if (trans_active) {
            float prog = (float)(t0 - trans_start_ms) / (float)TRANS_DUR_MS;
            if (prog >= 1.0f) {
                prog = 1.0f;
                trans_active = 0;
                memcpy(g_canvas_buf, g_next_buf, sizeof(g_canvas_buf));
            } else {
                compose_slide(g_canvas_buf, g_prev_buf, g_next_buf,
                              trans_dx, trans_dy, prog);
            }
            s1e_fb_blit_rgb(&fb, g_canvas_buf, RSD_W, RSD_H);
            if (t0 - last_web_ms >= 80) {
                last_web_ms = t0;
                sync_web_fb_stream(g_canvas_buf);
            }
            long spent = now_ms() - t0;
            if (spent < 33) usleep((useconds_t)((33 - spent) * 1000));
            continue;
        }

        int cur_kind = -1;
        if (view >= 1 && view < PAGE_CONTROLS) {
            int kinds[RSD_PAGE_MAX];
            int an = rsd_pages_build_active(&g_pages_cfg, &st, kinds, RSD_PAGE_MAX);
            if (view - 1 < an) cur_kind = kinds[view - 1];
        }
        if (cur_kind == PG_CAMERA && !g_on_camera_page) {
            g_on_camera_page = 1;
            g_cam_refresh_now = 1;
        } else if (cur_kind != PG_CAMERA && g_on_camera_page) {
            g_on_camera_page = 0;
        }
        int is_anim_view = (cur_kind == PG_DASHBOARD) ||
                           (view == PAGE_STANDBY && (pr.default_view == TPL_ANALOGUE || pr.default_view == TPL_CALENDAR)) ||
                           (cur_kind == PG_PURIFIER && st.fan_count > 0 && st.fans[st.fan_idx % st.fan_count].is_on) ||
                           (cur_kind == PG_VACUUM && st.vacuum_count > 0 && strcmp(st.vacuums[st.vacuum_idx % st.vacuum_count].state, "cleaning") == 0) ||
                           (cur_kind == PG_MEDIA && strcmp(st.media_state, "playing") == 0) ||
                           (g_nf.active && g_nf.urgent);

        struct timespec rt;
        struct tm tm_now;
        clock_gettime(CLOCK_REALTIME, &rt);
        localtime_r(&rt.tv_sec, &tm_now);
        float sub = (float)rt.tv_nsec / 1e9f;
        float anim_t = (float)t0 / 1000.0f;

        if (is_anim_view || dirty || tm_now.tm_sec != last_sec) {
            int ndim = is_night_dim(pr.theme, &tm_now);
            if (tm_now.tm_sec != last_sec) {
                last_sec = tm_now.tm_sec;
                if (st.scene_flash_idx >= 0) st.scene_flash_idx = -1;
                ensure_backlight_on(st.backlight_pct, ndim);
            }
            dirty = 0;
            render_frame(&cv, view, &pr, &sctx, &g_pages_cfg, reboot_armed,
                         rt.tv_sec, &tm_now, sub, anim_t, &st);
            if (ndim && !g_nf.active) {
                /* 夜间在 2% 硬件背光基础上再叠 50% 等比软件压暗，纯原色且真正不刺眼 */
                for (int i = 0; i < RSD_W * RSD_H * 3; i++)
                    cv.buf[i] = (uint8_t)(cv.buf[i] >> 1);
            }
            s1e_fb_blit_rgb(&fb, cv.buf, RSD_W, RSD_H);
            if (t0 - last_web_ms >= 100) {
                last_web_ms = t0;
                sync_web_fb_stream(cv.buf);
            }
        }

        long spent = now_ms() - t0;
        long target = is_anim_view ? 33 : 40;
        if (spent < target) usleep((useconds_t)((target - spent) * 1000));
    }

    if (has_poller) pthread_join(poller_tid, NULL);
    set_touch_grab(in.fd, 0);
    if (in.fd >= 0) close(in.fd);
    s1e_fb_close(&fb);
    return 0;
#else
    fprintf(stderr, "[rsd] 非 Linux 环境请使用 --preview <out.bmp> 进行离线预览\n");
    return 1;
#endif
}
