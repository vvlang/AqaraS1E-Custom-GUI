#include "rsd_gfx.h"
#include "rsd_font_zh.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void gfx_init(rsd_canvas *cv, uint8_t *buf, int w, int h)
{
    cv->buf = buf;
    cv->w = w;
    cv->h = h;
}

void gfx_clear(rsd_canvas *cv, rsd_rgb col)
{
    int n = cv->w * cv->h;
    uint8_t *p = cv->buf;
    for (int i = 0; i < n; i++) {
        p[0] = col.r;
        p[1] = col.g;
        p[2] = col.b;
        p += 3;
    }
}

void gfx_blend_px(rsd_canvas *cv, int x, int y, rsd_rgb col, uint8_t alpha)
{
    if (x < 0 || y < 0 || x >= cv->w || y >= cv->h || alpha == 0)
        return;
    uint8_t *p = cv->buf + ((size_t)y * (size_t)cv->w + (size_t)x) * 3;
    if (alpha == 255) {
        p[0] = col.r;
        p[1] = col.g;
        p[2] = col.b;
    } else {
        unsigned a = alpha, ia = 255u - a;
        p[0] = (uint8_t)((col.r * a + p[0] * ia + 127u) / 255u);
        p[1] = (uint8_t)((col.g * a + p[1] * ia + 127u) / 255u);
        p[2] = (uint8_t)((col.b * a + p[2] * ia + 127u) / 255u);
    }
}

static float sd_rrect(float px, float py, float cx, float cy,
                      float hx, float hy, float r)
{
    float dx = fabsf(px - cx) - (hx - r);
    float dy = fabsf(py - cy) - (hy - r);
    float ox = dx > 0.0f ? dx : 0.0f;
    float oy = dy > 0.0f ? dy : 0.0f;
    float in = (dx > dy ? dx : dy);
    if (in > 0.0f) in = 0.0f;
    return sqrtf(ox * ox + oy * oy) + in - r;
}

void gfx_fill_rrect(rsd_canvas *cv, float x, float y, float w, float h,
                    float r, rsd_rgb col, uint8_t alpha)
{
    float hx = w * 0.5f, hy = h * 0.5f;
    float cx = x + hx, cy = y + hy;
    if (r > hx) r = hx;
    if (r > hy) r = hy;

    int x0 = (int)floorf(x - 1.0f), x1 = (int)ceilf(x + w + 1.0f);
    int y0 = (int)floorf(y - 1.0f), y1 = (int)ceilf(y + h + 1.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= cv->w) x1 = cv->w - 1;
    if (y1 >= cv->h) y1 = cv->h - 1;

    /* 内部核心矩形区域跳过 SDF/sqrtf，速度提升 ~8x */
    int ix0 = (int)ceilf(x + r);
    int ix1 = (int)floorf(x + w - r);
    int iy0 = (int)ceilf(y + r);
    int iy1 = (int)floorf(y + h - r);

    for (int py = y0; py <= y1; py++) {
        int in_mid_y = (py >= iy0 && py <= iy1);
        for (int px = x0; px <= x1; px++) {
            if (in_mid_y && px >= ix0 && px <= ix1) {
                gfx_blend_px(cv, px, py, col, alpha);
                continue;
            }
            float d = sd_rrect((float)px + 0.5f, (float)py + 0.5f,
                               cx, cy, hx, hy, r);
            if (d < 0.75f) {
                float cov = clampf(0.5f - d, 0.0f, 1.0f);
                gfx_blend_px(cv, px, py, col, (uint8_t)(cov * (float)alpha));
            }
        }
    }
}

void gfx_stroke_rrect(rsd_canvas *cv, float x, float y, float w, float h,
                      float r, float thickness, rsd_rgb col, uint8_t alpha)
{
    float hx = w * 0.5f, hy = h * 0.5f;
    float cx = x + hx, cy = y + hy;
    float ht = thickness * 0.5f;
    if (r > hx) r = hx;
    if (r > hy) r = hy;

    int x0 = (int)floorf(x - ht - 2.0f), x1 = (int)ceilf(x + w + ht + 2.0f);
    int y0 = (int)floorf(y - ht - 2.0f), y1 = (int)ceilf(y + h + ht + 2.0f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= cv->w) x1 = cv->w - 1;
    if (y1 >= cv->h) y1 = cv->h - 1;

    /* 描边跳过远离边框的内部空白区，避免 95% 无效 sqrtf */
    float pad = r + ht + 2.0f;
    int skip_x0 = (int)ceilf(x + pad), skip_x1 = (int)floorf(x + w - pad);
    int skip_y0 = (int)ceilf(y + pad), skip_y1 = (int)floorf(y + h - pad);

    for (int py = y0; py <= y1; py++) {
        int in_skip_y = (py >= skip_y0 && py <= skip_y1);
        for (int px = x0; px <= x1; px++) {
            if (in_skip_y && px >= skip_x0 && px <= skip_x1) {
                px = skip_x1;
                continue;
            }
            float d = fabsf(sd_rrect((float)px + 0.5f, (float)py + 0.5f,
                                     cx, cy, hx, hy, r)) - ht;
            if (d < 0.75f) {
                float cov = clampf(0.5f - d, 0.0f, 1.0f);
                gfx_blend_px(cv, px, py, col, (uint8_t)(cov * (float)alpha));
            }
        }
    }
}

void gfx_fill_circle(rsd_canvas *cv, float cx, float cy, float r,
                     rsd_rgb col, uint8_t alpha)
{
    int x0 = (int)floorf(cx - r - 1.5f), x1 = (int)ceilf(cx + r + 1.5f);
    int y0 = (int)floorf(cy - r - 1.5f), y1 = (int)ceilf(cy + r + 1.5f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= cv->w) x1 = cv->w - 1;
    if (y1 >= cv->h) y1 = cv->h - 1;

    for (int py = y0; py <= y1; py++) {
        float dy = (float)py + 0.5f - cy;
        for (int px = x0; px <= x1; px++) {
            float dx = (float)px + 0.5f - cx;
            float d = sqrtf(dx * dx + dy * dy) - r;
            if (d < 0.75f) {
                float cov = clampf(0.5f - d, 0.0f, 1.0f);
                gfx_blend_px(cv, px, py, col, (uint8_t)(cov * (float)alpha));
            }
        }
    }
}

void gfx_stroke_circle(rsd_canvas *cv, float cx, float cy, float r,
                       float thickness, rsd_rgb col, uint8_t alpha)
{
    float ht = thickness * 0.5f;
    float outer = r + ht + 1.5f;
    int x0 = (int)floorf(cx - outer), x1 = (int)ceilf(cx + outer);
    int y0 = (int)floorf(cy - outer), y1 = (int)ceilf(cy + outer);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= cv->w) x1 = cv->w - 1;
    if (y1 >= cv->h) y1 = cv->h - 1;

    for (int py = y0; py <= y1; py++) {
        float dy = (float)py + 0.5f - cy;
        for (int px = x0; px <= x1; px++) {
            float dx = (float)px + 0.5f - cx;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - r) - ht;
            if (d < 0.75f) {
                float cov = clampf(0.5f - d, 0.0f, 1.0f);
                gfx_blend_px(cv, px, py, col, (uint8_t)(cov * (float)alpha));
            }
        }
    }
}

void gfx_capsule(rsd_canvas *cv, float x0, float y0, float x1, float y1,
                 float radius, rsd_rgb col, uint8_t alpha)
{
    float minx = (x0 < x1 ? x0 : x1) - radius - 1.5f;
    float maxx = (x0 > x1 ? x0 : x1) + radius + 1.5f;
    float miny = (y0 < y1 ? y0 : y1) - radius - 1.5f;
    float maxy = (y0 > y1 ? y0 : y1) + radius + 1.5f;

    int ix0 = (int)floorf(minx), ix1 = (int)ceilf(maxx);
    int iy0 = (int)floorf(miny), iy1 = (int)ceilf(maxy);
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 >= cv->w) ix1 = cv->w - 1;
    if (iy1 >= cv->h) iy1 = cv->h - 1;

    float vx = x1 - x0, vy = y1 - y0;
    float vv = vx * vx + vy * vy;

    for (int py = iy0; py <= iy1; py++) {
        float fy = (float)py + 0.5f - y0;
        for (int px = ix0; px <= ix1; px++) {
            float fx = (float)px + 0.5f - x0;
            float t = (vv > 1e-6f) ? clampf((fx * vx + fy * vy) / vv, 0.0f, 1.0f) : 0.0f;
            float dx = fx - vx * t;
            float dy = fy - vy * t;
            float d = sqrtf(dx * dx + dy * dy) - radius;
            if (d < 0.75f) {
                float cov = clampf(0.5f - d, 0.0f, 1.0f);
                gfx_blend_px(cv, px, py, col, (uint8_t)(cov * (float)alpha));
            }
        }
    }
}

/*
 * Apple StandBy 风格的圆角粗体大数字：
 * 用抗锯齿胶囊段组合 7 段几何（带圆润拐角与倾斜修正），
 * 在 480x480 屏幕上非常饱满且完全无锯齿。
 */
void gfx_draw_big_glyph(rsd_canvas *cv, char ch, float x, float y,
                        float w, float h, float sr, rsd_rgb col)
{
    float l = x + sr;
    float r = x + w - sr;
    float t = y + sr;
    float m = y + h * 0.5f;
    float b = y + h - sr;

    if (ch == ':') {
        float cx = x + w * 0.5f;
        gfx_fill_circle(cv, cx, y + h * 0.32f, sr * 1.15f, col, 255);
        gfx_fill_circle(cv, cx, y + h * 0.68f, sr * 1.15f, col, 255);
        return;
    }
    if (ch == '-') {
        gfx_capsule(cv, l, m, r, m, sr, col, 255);
        return;
    }
    if (ch == '.') {
        gfx_fill_circle(cv, x + w * 0.5f, b, sr * 1.05f, col, 255);
        return;
    }
    if (ch == 'o') { /* 度数符号 ° */
        gfx_stroke_circle(cv, x + w * 0.5f, t + sr * 1.5f, sr * 1.5f, sr * 1.1f, col, 255);
        return;
    }
    if (ch == '1') {
        float cx = x + w * 0.62f;
        gfx_capsule(cv, cx, t, cx, b, sr, col, 255);
        gfx_capsule(cv, cx - w * 0.24f, t + h * 0.13f, cx, t, sr * 0.92f, col, 255);
        return;
    }

    /* 7 段掩码: bit0=top, 1=tr, 2=br, 3=bot, 4=bl, 5=tl, 6=mid */
    static const uint8_t segs[10] = {
        0x3F, /* 0 */
        0x06, /* 1 */
        0x5B, /* 2 */
        0x4F, /* 3 */
        0x66, /* 4 */
        0x6D, /* 5 */
        0x7D, /* 6 */
        0x07, /* 7 */
        0x7F, /* 8 */
        0x6F  /* 9 */
    };
    if (ch < '0' || ch > '9') return;
    uint8_t mask = segs[ch - '0'];

    if (mask & 0x01) gfx_capsule(cv, l, t, r, t, sr, col, 255);
    if (mask & 0x02) gfx_capsule(cv, r, t, r, m, sr, col, 255);
    if (mask & 0x04) gfx_capsule(cv, r, m, r, b, sr, col, 255);
    if (mask & 0x08) gfx_capsule(cv, l, b, r, b, sr, col, 255);
    if (mask & 0x10) gfx_capsule(cv, l, m, l, b, sr, col, 255);
    if (mask & 0x20) gfx_capsule(cv, l, t, l, m, sr, col, 255);
    if (mask & 0x40) gfx_capsule(cv, l, m, r, m, sr, col, 255);
}

static float big_glyph_adv(char ch, float dw)
{
    if (ch == ':' || ch == '.') return dw * 0.38f;
    if (ch == 'o') return dw * 0.45f;
    if (ch == ' ') return dw * 0.35f;
    return dw;
}

void gfx_draw_big_string(rsd_canvas *cv, const char *s, float cx, float y,
                         float digit_w, float digit_h, float stroke_r,
                         float gap, rsd_rgb col)
{
    float total = 0.0f;
    size_t len = strlen(s);
    for (size_t i = 0; i < len; i++) {
        total += big_glyph_adv(s[i], digit_w);
        if (i + 1 < len) total += gap;
    }
    float x = cx - total * 0.5f;
    for (size_t i = 0; i < len; i++) {
        float adv = big_glyph_adv(s[i], digit_w);
        if (s[i] != ' ')
            gfx_draw_big_glyph(cv, s[i], x, y, adv, digit_h, stroke_r, col);
        x += adv + gap;
    }
}

/* ---------------- UTF-8 抗锯齿中英文字库渲染（Hiragino Sans GB） ---------------- */

static uint32_t utf8_next(const char **sp)
{
    const unsigned char *s = (const unsigned char *)*sp;
    uint32_t cp;
    if (*s == 0) return 0;
    if (*s < 0x80) {
        cp = *s;
        *sp += 1;
        if (cp == '^') cp = 0x00B0u; /* 兼容 '^' -> '°' */
        return cp;
    } else if ((*s & 0xE0) == 0xC0 && s[1]) {
        cp = ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        *sp += 2;
        return cp;
    } else if ((*s & 0xF0) == 0xE0 && s[1] && s[2]) {
        cp = ((uint32_t)(s[0] & 0x0F) << 12) |
             ((uint32_t)(s[1] & 0x3F) << 6) |
             (uint32_t)(s[2] & 0x3F);
        *sp += 3;
        return cp;
    } else if ((*s & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) {
        cp = ((uint32_t)(s[0] & 0x07) << 18) |
             ((uint32_t)(s[1] & 0x3F) << 12) |
             ((uint32_t)(s[2] & 0x3F) << 6) |
             (uint32_t)(s[3] & 0x3F);
        *sp += 4;
        return cp;
    }
    *sp += 1;
    return '?';
}

static const rsd_glyph *find_glyph(uint32_t cp)
{
    int lo = 0, hi = RSD_FONT_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint32_t cur = RSD_GLYPHS[mid].cp;
        if (cur == cp) return &RSD_GLYPHS[mid];
        if (cur < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static float scale_factor(int scale)
{
    switch (scale) {
    case 1:  return 0.75f;
    case 2:  return 1.00f;
    case 3:  return 1.32f;
    case 4:  return 1.72f;
    default: return scale > 4 ? 2.0f : 1.0f;
    }
}

static inline uint8_t glyph_px4(const rsd_glyph *g, int x, int y)
{
    if (x < 0 || y < 0 || x >= g->w || y >= g->h) return 0;
    uint32_t idx = (uint32_t)y * (uint32_t)g->w + (uint32_t)x;
    uint8_t byte = RSD_FONT_DATA[g->off + (idx >> 1)];
    uint8_t v4 = (idx & 1u) ? (byte & 0x0Fu) : (byte >> 4);
    return (uint8_t)(v4 * 17u); /* 0..15 -> 0..255 */
}

int gfx_text_width(const char *s, int scale)
{
    float k = scale_factor(scale);
    float total = 0.0f;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        const rsd_glyph *g = find_glyph(cp);
        if (!g) g = find_glyph('?');
        total += (g ? (float)g->adv : 10.0f) * k;
    }
    return (int)(total + 0.5f);
}

void gfx_draw_text(rsd_canvas *cv, int x, int y, const char *s,
                   int scale, rsd_rgb col, uint8_t alpha)
{
    float k = scale_factor(scale);
    float cx = (float)x;
    /* 垂直微调使基线与原 5x7 坐标对齐 */
    float base_y = (float)y - 3.0f * k;

    while (*s) {
        uint32_t cp = utf8_next(&s);
        const rsd_glyph *g = find_glyph(cp);
        if (!g) g = find_glyph('?');
        if (!g) continue;

        if (g->w > 0 && g->h > 0) {
            if (scale == 2) {
                /* 1:1 原生 20px 零缩放，最锐利 */
                int ox = (int)(cx + 0.5f) + g->xoff;
                int oy = (int)(base_y + 0.5f) + g->yoff;
                for (int gy = 0; gy < g->h; gy++) {
                    for (int gx = 0; gx < g->w; gx++) {
                        uint8_t ga = glyph_px4(g, gx, gy);
                        if (ga) {
                            uint8_t a = (uint8_t)(((unsigned)ga * alpha + 127u) / 255u);
                            gfx_blend_px(cv, ox + gx, oy + gy, col, a);
                        }
                    }
                }
            } else {
                /* 双线性平滑缩放 */
                int dw = (int)ceilf((float)g->w * k);
                int dh = (int)ceilf((float)g->h * k);
                int ox = (int)(cx + (float)g->xoff * k + 0.5f);
                int oy = (int)(base_y + (float)g->yoff * k + 0.5f);
                for (int dy = 0; dy < dh; dy++) {
                    float fy = ((float)dy + 0.5f) / k - 0.5f;
                    int y0 = (int)floorf(fy);
                    float ty = fy - (float)y0;
                    for (int dx = 0; dx < dw; dx++) {
                        float fx = ((float)dx + 0.5f) / k - 0.5f;
                        int x0 = (int)floorf(fx);
                        float tx = fx - (float)x0;
                        float v00 = (float)glyph_px4(g, x0,     y0);
                        float v10 = (float)glyph_px4(g, x0 + 1, y0);
                        float v01 = (float)glyph_px4(g, x0,     y0 + 1);
                        float v11 = (float)glyph_px4(g, x0 + 1, y0 + 1);
                        float v = (v00 * (1.0f - tx) + v10 * tx) * (1.0f - ty) +
                                  (v01 * (1.0f - tx) + v11 * tx) * ty;
                        if (v > 1.0f) {
                            uint8_t a = (uint8_t)((v * (float)alpha + 127.0f) / 255.0f);
                            gfx_blend_px(cv, ox + dx, oy + dy, col, a);
                        }
                    }
                }
            }
        }
        cx += (float)g->adv * k;
    }
}

void gfx_draw_text_center(rsd_canvas *cv, int cx, int y, const char *s,
                          int scale, rsd_rgb col, uint8_t alpha)
{
    int w = gfx_text_width(s, scale);
    gfx_draw_text(cv, cx - w / 2, y, s, scale, col, alpha);
}

/* ---------------- 矢量天气图标 ---------------- */

void gfx_draw_weather_icon(rsd_canvas *cv, const char *cond,
                           float cx, float cy, float sz,
                           rsd_rgb primary, rsd_rgb accent, rsd_rgb dim)
{
    int is_rain  = cond && (strstr(cond, "rain") || strstr(cond, "pour") || strstr(cond, "lightn"));
    int is_cloud = cond && (strstr(cond, "cloud") || strstr(cond, "fog") || is_rain);
    int is_part  = cond && strstr(cond, "partly");
    int is_night = cond && strstr(cond, "night");

    if (!is_cloud || is_part) {
        float sx = is_part ? cx - sz * 0.18f : cx;
        float sy = is_part ? cy - sz * 0.14f : cy;
        float sr = is_part ? sz * 0.24f : sz * 0.28f;
        if (is_night && !is_part) {
            gfx_fill_circle(cv, sx, sy, sr * 1.15f, accent, 255);
            gfx_fill_circle(cv, sx + sr * 0.45f, sy - sr * 0.25f, sr * 0.95f, dim, 255);
        } else {
            gfx_fill_circle(cv, sx, sy, sr, accent, 255);
            for (int i = 0; i < 8; i++) {
                float a = (float)i * (float)(M_PI / 4.0);
                float r0 = sr * 1.38f, r1 = sr * 1.78f;
                gfx_capsule(cv, sx + cosf(a) * r0, sy + sinf(a) * r0,
                            sx + cosf(a) * r1, sy + sinf(a) * r1,
                            sz * 0.045f, accent, 230);
            }
        }
    }

    if (is_cloud) {
        float oy = is_rain ? cy - sz * 0.08f : cy + sz * 0.06f;
        gfx_fill_circle(cv, cx - sz * 0.20f, oy + sz * 0.06f, sz * 0.22f, primary, 240);
        gfx_fill_circle(cv, cx + sz * 0.02f, oy - sz * 0.06f, sz * 0.26f, primary, 245);
        gfx_fill_circle(cv, cx + sz * 0.24f, oy + sz * 0.08f, sz * 0.20f, primary, 240);
        gfx_fill_rrect(cv, cx - sz * 0.36f, oy + sz * 0.04f, sz * 0.76f, sz * 0.24f,
                       sz * 0.12f, primary, 245);
    }

    if (is_rain) {
        for (int i = -1; i <= 1; i++) {
            float rx = cx + (float)i * sz * 0.22f;
            gfx_capsule(cv, rx + 2.0f, cy + sz * 0.26f, rx - 3.0f, cy + sz * 0.44f,
                        sz * 0.042f, accent, 235);
        }
    }
}

/* ---------------- BMP 导出 ---------------- */

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

int gfx_save_bmp(const rsd_canvas *cv, const char *path)
{
    uint32_t row_bytes = ((uint32_t)cv->w * 3u + 3u) & ~3u;
    uint32_t pix_sz = row_bytes * (uint32_t)cv->h;
    uint8_t hdr[54];
    uint8_t row[RSD_W * 3 + 4];
    FILE *f = fopen(path, "wb");
    if (!f) return -1;

    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    put_u32(hdr + 2, 54u + pix_sz);
    put_u32(hdr + 10, 54u);
    put_u32(hdr + 14, 40u);
    put_u32(hdr + 18, (uint32_t)cv->w);
    put_u32(hdr + 22, (uint32_t)(-(int32_t)cv->h)); /* 自上而下 */
    put_u16(hdr + 26, 1);
    put_u16(hdr + 28, 24);
    put_u32(hdr + 34, pix_sz);

    fwrite(hdr, 1, sizeof(hdr), f);
    for (int y = 0; y < cv->h; y++) {
        memset(row, 0, row_bytes);
        const uint8_t *src = cv->buf + (size_t)y * (size_t)cv->w * 3;
        for (int x = 0; x < cv->w; x++) {
            row[x * 3 + 0] = src[x * 3 + 2]; /* B */
            row[x * 3 + 1] = src[x * 3 + 1]; /* G */
            row[x * 3 + 2] = src[x * 3 + 0]; /* R */
        }
        fwrite(row, 1, row_bytes, f);
    }
    fclose(f);
    return 0;
}
