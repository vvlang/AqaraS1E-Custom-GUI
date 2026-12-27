/*
 * rsd_gfx — 480x480 轻量抗锯齿软件渲染器（零外部字体/图片依赖）
 *
 * 面向 Aqara S1E（480x480 方形屏、14MB 内存约束）：
 *   - 静态单块 RGB888 离屏画布（691 KB），无动态堆碎片、无撕裂
 *   - SDF 抗锯齿圆角矩形 / 圆 / 胶囊线段，支持半透明 alpha 混合
 *   - 矢量圆角粗体大数字（Apple StandBy 风格），任意字号平滑缩放
 *   - 内置 5x7 清晰点阵字体（ASCII）与矢量天气图标
 */

#ifndef RSD_GFX_H
#define RSD_GFX_H

#include <stdint.h>

#define RSD_W 480
#define RSD_H 480

typedef struct {
    uint8_t r, g, b;
} rsd_rgb;

typedef struct {
    rsd_rgb bg;
    rsd_rgb card;
    rsd_rgb border;
    rsd_rgb primary;
    rsd_rgb secondary;
    rsd_rgb accent;      /* 苹果橙 / 夜间亮红 */
    rsd_rgb alert;       /* 警示红 */
    rsd_rgb ok;          /* 开启绿 / 夜间红 */
    rsd_rgb cool;        /* 制冷/湿度青蓝 / 夜间红 */
    rsd_rgb muted;
} rsd_palette;

typedef struct {
    uint8_t *buf;   /* RSD_W * RSD_H * 3 (RGB888) */
    int w;
    int h;
} rsd_canvas;

static inline rsd_rgb rsd_c(uint8_t r, uint8_t g, uint8_t b)
{
    rsd_rgb c = { r, g, b };
    return c;
}

void gfx_init(rsd_canvas *cv, uint8_t *buf, int w, int h);
void gfx_clear(rsd_canvas *cv, rsd_rgb col);
void gfx_blend_px(rsd_canvas *cv, int x, int y, rsd_rgb col, uint8_t alpha);

/* 抗锯齿圆角矩形填充与描边 */
void gfx_fill_rrect(rsd_canvas *cv, float x, float y, float w, float h,
                    float r, rsd_rgb col, uint8_t alpha);
void gfx_stroke_rrect(rsd_canvas *cv, float x, float y, float w, float h,
                      float r, float thickness, rsd_rgb col, uint8_t alpha);

/* 抗锯齿圆与圆环 */
void gfx_fill_circle(rsd_canvas *cv, float cx, float cy, float r,
                     rsd_rgb col, uint8_t alpha);
void gfx_stroke_circle(rsd_canvas *cv, float cx, float cy, float r,
                       float thickness, rsd_rgb col, uint8_t alpha);

/* 抗锯齿圆端胶囊线段（用于指针、进度条与大号矢量数字） */
void gfx_capsule(rsd_canvas *cv, float x0, float y0, float x1, float y1,
                 float radius, rsd_rgb col, uint8_t alpha);

/* 矢量圆角粗体数字（'0'-'9', ':', '-', '.', '°'） */
void gfx_draw_big_glyph(rsd_canvas *cv, char ch, float x, float y,
                        float w, float h, float stroke_r, rsd_rgb col);
void gfx_draw_big_string(rsd_canvas *cv, const char *s, float cx, float y,
                         float digit_w, float digit_h, float stroke_r,
                         float gap, rsd_rgb col);

/* 清晰等宽点阵文字（支持 ASCII，scale=1..6） */
int  gfx_text_width(const char *s, int scale);
void gfx_draw_text(rsd_canvas *cv, int x, int y, const char *s,
                   int scale, rsd_rgb col, uint8_t alpha);
void gfx_draw_text_center(rsd_canvas *cv, int cx, int y, const char *s,
                          int scale, rsd_rgb col, uint8_t alpha);

/* 矢量天气图标（sunny / partlycloudy / cloudy / rainy / snowy / night） */
void gfx_draw_weather_icon(rsd_canvas *cv, const char *cond,
                           float cx, float cy, float size,
                           rsd_rgb primary, rsd_rgb accent, rsd_rgb dim);

/* 导出 24-bit BMP（供本机预览与视觉检查） */
int gfx_save_bmp(const rsd_canvas *cv, const char *path);

#endif /* RSD_GFX_H */
