#include "rsd_photo.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#include "third_party/stb_image.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static uint8_t g_photo_rgb[RSD_W * RSD_H * 3];
static int     g_photo_loaded = 0;
static time_t  g_photo_mtime = 0;
static char    g_photo_path[128] = "";

static const char *const PHOTO_PATHS[] = {
    "/data/scripts/dev/standby_photo.jpg",
    "/data/scripts/dev/standby_photo.png",
    "/data/scripts/dev%2Fstandby_photo.jpg",
    "/data/scripts/dev%2Fstandby_photo.png",
};

static int load_photo_file(const char *path)
{
    int sw = 0, sh = 0, ch = 0;
    unsigned char *raw = stbi_load(path, &sw, &sh, &ch, 3);
    if (!raw || sw <= 0 || sh <= 0)
        return 0;

    /* 居中等比裁剪铺满 480x480（object-fit: cover） */
    int crop_w = sw, crop_h = sh, off_x = 0, off_y = 0;
    if (sw > sh) {
        crop_w = sh;
        off_x = (sw - sh) / 2;
    } else if (sh > sw) {
        crop_h = sw;
        off_y = (sh - sw) / 2;
    }

    for (int y = 0; y < RSD_H; y++) {
        int sy = off_y + (int)((int64_t)y * crop_h / RSD_H);
        const unsigned char *srow = raw + (size_t)sy * (size_t)sw * 3;
        uint8_t *drow = g_photo_rgb + (size_t)y * RSD_W * 3;
        for (int x = 0; x < RSD_W; x++) {
            int sx = off_x + (int)((int64_t)x * crop_w / RSD_W);
            const unsigned char *sp = srow + (size_t)sx * 3;
            drow[x * 3 + 0] = sp[0];
            drow[x * 3 + 1] = sp[1];
            drow[x * 3 + 2] = sp[2];
        }
    }

    stbi_image_free(raw);
    return 1;
}

int rsd_photo_check_reload(void)
{
    const char *env_p = getenv("S1E_T_PHOTO");
    if (env_p && *env_p) {
        struct stat st;
        if (stat(env_p, &st) == 0 && (st.st_mtime != g_photo_mtime || strcmp(g_photo_path, env_p) != 0)) {
            if (load_photo_file(env_p)) {
                g_photo_loaded = 1;
                g_photo_mtime = st.st_mtime;
                snprintf(g_photo_path, sizeof(g_photo_path), "%s", env_p);
            }
        }
        return g_photo_loaded;
    }

    for (size_t i = 0; i < sizeof(PHOTO_PATHS) / sizeof(PHOTO_PATHS[0]); i++) {
        struct stat st;
        if (stat(PHOTO_PATHS[i], &st) == 0 && st.st_size > 128) {
            if (!g_photo_loaded || st.st_mtime != g_photo_mtime ||
                strcmp(g_photo_path, PHOTO_PATHS[i]) != 0) {
                if (load_photo_file(PHOTO_PATHS[i])) {
                    g_photo_loaded = 1;
                    g_photo_mtime = st.st_mtime;
                    snprintf(g_photo_path, sizeof(g_photo_path), "%s", PHOTO_PATHS[i]);
                    fprintf(stderr, "[photo] 已加载自定义待机照片: %s\n", g_photo_path);
                }
            }
            return g_photo_loaded;
        }
    }
    return g_photo_loaded;
}

void rsd_render_photo_standby(rsd_canvas *cv, const struct tm *t,
                              const rsd_state *st, int is_red_mode,
                              const rsd_palette *p)
{
    static const char *WDS[7] = { "周日", "周一", "周二", "周三", "周四", "周五", "周六" };

    if (g_photo_loaded) {
        /* 铺底照片 + 顶部/底部渐变暗幕保证文字清晰 + 夜间红滤镜 */
        for (int y = 0; y < RSD_H; y++) {
            const uint8_t *sp = g_photo_rgb + (size_t)y * RSD_W * 3;
            uint8_t *dp = cv->buf + (size_t)y * RSD_W * 3;
            /* 底部渐变加深（y=260..480）让时钟大字清晰突出 */
            int dim = 215;
            if (y < 90) dim = 155 + (y * 60) / 90;
            else if (y > 260) dim = 215 - ((y - 260) * 125) / 220;
            for (int x = 0; x < RSD_W; x++) {
                if (is_red_mode) {
                    unsigned lum = ((unsigned)sp[0] * 77 + sp[1] * 150 + sp[2] * 29) >> 8;
                    dp[0] = (uint8_t)((lum * (unsigned)dim) >> 8);
                    dp[1] = (uint8_t)((lum * (unsigned)dim) >> 11);
                    dp[2] = (uint8_t)((lum * (unsigned)dim) >> 11);
                } else {
                    dp[0] = (uint8_t)(((unsigned)sp[0] * (unsigned)dim) >> 8);
                    dp[1] = (uint8_t)(((unsigned)sp[1] * (unsigned)dim) >> 8);
                    dp[2] = (uint8_t)(((unsigned)sp[2] * (unsigned)dim) >> 8);
                }
                sp += 3;
                dp += 3;
            }
        }
    } else {
        /* 未上传照片时的内置极光暮色渐变背景 */
        for (int y = 0; y < RSD_H; y++) {
            uint8_t *dp = cv->buf + (size_t)y * RSD_W * 3;
            for (int x = 0; x < RSD_W; x++) {
                if (is_red_mode) {
                    dp[0] = (uint8_t)(16 + (y * 36) / RSD_H);
                    dp[1] = 3;
                    dp[2] = 3;
                } else {
                    dp[0] = (uint8_t)(12 + (x * 26) / RSD_W + ((RSD_H - y) * 14) / RSD_H);
                    dp[1] = (uint8_t)(18 + ((RSD_H - y) * 28) / RSD_H);
                    dp[2] = (uint8_t)(34 + ((RSD_H - y) * 44) / RSD_H);
                }
                dp += 3;
            }
        }
        gfx_fill_rrect(cv, 54.0f, 118.0f, 372.0f, 74.0f, 24.0f, p->bg, 150);
        gfx_stroke_rrect(cv, 54.0f, 118.0f, 372.0f, 74.0f, 24.0f, 1.2f, p->border, 180);
        gfx_draw_text_center(cv, 240, 134, "可上传自定义待机照片", 2, p->primary, 235);
        gfx_draw_text_center(cv, 240, 162, "standby_photo.jpg / .png", 1, p->accent, 230);
    }

    /* 顶部日期 + 天气胶囊 */
    {
        char top[48];
        if (st->has_weather)
            snprintf(top, sizeof(top), "%d月%d日 %s  ·  %d°C",
                     t->tm_mon + 1, t->tm_mday, WDS[t->tm_wday % 7], st->weather_temp);
        else
            snprintf(top, sizeof(top), "%d月%d日  %s",
                     t->tm_mon + 1, t->tm_mday, WDS[t->tm_wday % 7]);
        gfx_fill_rrect(cv, 92.0f, 26.0f, 296.0f, 40.0f, 20.0f, p->bg, 145);
        gfx_draw_text_center(cv, 240, 36, top, 2, p->primary, 245);
    }

    /* 底部 Apple StandBy 悬浮粗体大时钟 */
    {
        char hm[16];
        snprintf(hm, sizeof(hm), "%02d:%02d", t->tm_hour, t->tm_min);
        gfx_draw_big_string(cv, hm, 240.0f, 326.0f, 72.0f, 116.0f, 11.5f, 14.0f, p->primary);
    }
}
