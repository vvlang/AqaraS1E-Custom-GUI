#include "rsd_ha_views.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void fit_label(const char *src, char *out, size_t out_sz,
                      int max_px, int max_scale, int *out_scale)
{
    if (!src || !*src || out_sz == 0) {
        if (out_sz > 0) out[0] = '\0';
        *out_scale = max_scale;
        return;
    }
    if (max_scale >= 2 && gfx_text_width(src, 2) <= max_px) {
        snprintf(out, out_sz, "%s", src);
        *out_scale = 2;
        return;
    }
    if (gfx_text_width(src, 1) <= max_px) {
        snprintf(out, out_sz, "%s", src);
        *out_scale = 1;
        return;
    }
    *out_scale = 1;
    const char *ell = "…";
    int ell_w = gfx_text_width(ell, 1);
    size_t len = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p) {
        size_t clen = 1;
        if ((*p & 0xE0u) == 0xC0u) clen = 2;
        else if ((*p & 0xF0u) == 0xE0u) clen = 3;
        else if ((*p & 0xF8u) == 0xF0u) clen = 4;
        if (len + clen + 4 >= out_sz) break;
        char tmp[96];
        if (len + clen >= sizeof(tmp)) break;
        memcpy(tmp, src, len + clen);
        tmp[len + clen] = '\0';
        if (gfx_text_width(tmp, 1) + ell_w > max_px) break;
        len += clen;
        p += clen;
    }
    memcpy(out, src, len);
    memcpy(out + len, ell, strlen(ell) + 1);
}

static void draw_header(rsd_canvas *cv, const char *title, const struct tm *t,
                        const rsd_palette *p)
{
    char tb[16];
    snprintf(tb, sizeof(tb), "%02d:%02d", t->tm_hour, t->tm_min);
    gfx_draw_text(cv, 26, 16, title, 2, p->secondary, 230);
    gfx_draw_text(cv, RSD_W - 26 - gfx_text_width(tb, 2), 16, tb, 2, p->secondary, 210);
}

static void draw_card_box(rsd_canvas *cv, float x, float y, float w, float h,
                          float r, rsd_rgb bg, rsd_rgb bd, uint8_t alpha)
{
    gfx_fill_rrect(cv, x, y, w, h, r, bg, alpha);
    gfx_stroke_rrect(cv, x, y, w, h, r, 1.5f, bd, 220);
}

/* 统一多设备切换胶囊栏 (y=50..86)，count <= 1 时仅显示居中设备名 */
static void draw_device_bar(rsd_canvas *cv, const char * const *names,
                            int count, int cur_idx, rsd_rgb accent,
                            const rsd_palette *p)
{
    if (count <= 0) return;
    if (count == 1) {
        char lbl[64];
        int sc = 2;
        fit_label(names[0], lbl, sizeof(lbl), 380, 2, &sc);
        gfx_draw_text_center(cv, 240, 56, lbl, sc, p->primary, 240);
        return;
    }

    if (count <= 3) {
        float gap = 10.0f;
        float w = (432.0f - gap * (float)(count - 1)) / (float)count;
        for (int i = 0; i < count; i++) {
            float x = 24.0f + (float)i * (w + gap);
            int sel = (i == cur_idx);
            draw_card_box(cv, x, 50.0f, w, 36.0f, 18.0f,
                          sel ? accent : p->card, sel ? accent : p->border,
                          sel ? 235 : 255);
            char lbl[48];
            int sc = 1;
            fit_label(names[i], lbl, sizeof(lbl), (int)w - 16, 1, &sc);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), 60, lbl, sc,
                                 sel ? p->bg : p->secondary, 255);
        }
    } else {
        /* 4+ 设备：左侧 <，中间 2 个设备胶囊（含当前选中），右侧 > */
        draw_card_box(cv, 24.0f, 50.0f, 44.0f, 36.0f, 18.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 46, 58, "<", 2, p->primary, 240);

        int idx0 = (cur_idx / 2) * 2;
        for (int k = 0; k < 2; k++) {
            int idx = idx0 + k;
            if (idx >= count) break;
            float x = 76.0f + (float)k * 168.0f;
            float w = 158.0f;
            int sel = (idx == cur_idx);
            draw_card_box(cv, x, 50.0f, w, 36.0f, 18.0f,
                          sel ? accent : p->card, sel ? accent : p->border,
                          sel ? 235 : 255);
            char lbl[48];
            int sc = 1;
            fit_label(names[idx], lbl, sizeof(lbl), (int)w - 14, 1, &sc);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), 60, lbl, sc,
                                 sel ? p->bg : p->secondary, 255);
        }

        draw_card_box(cv, 412.0f, 50.0f, 44.0f, 36.0f, 18.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 434, 58, ">", 2, p->primary, 240);
    }
}

/* 返回 1 表示切换了设备索引 */
static int tap_device_bar(int x, int y, int count, int *cur_idx, int beep_on)
{
    if (count <= 1 || y < 44 || y > 94) return 0;
    if (count <= 3) {
        float gap = 10.0f;
        float w = (432.0f - gap * (float)(count - 1)) / (float)count;
        for (int i = 0; i < count; i++) {
            float bx = 24.0f + (float)i * (w + gap);
            if (x >= (int)bx && x <= (int)(bx + w)) {
                if (*cur_idx != i) {
                    *cur_idx = i;
                    if (beep_on) rsd_beep();
                    return 1;
                }
                return 0;
            }
        }
        return 0;
    }
    if (x >= 20 && x <= 72) {
        *cur_idx = (*cur_idx + count - 1) % count;
        if (beep_on) rsd_beep();
        return 1;
    }
    if (x >= 408 && x <= 460) {
        *cur_idx = (*cur_idx + 1) % count;
        if (beep_on) rsd_beep();
        return 1;
    }
    int idx0 = (*cur_idx / 2) * 2;
    for (int k = 0; k < 2; k++) {
        int idx = idx0 + k;
        if (idx >= count) break;
        int bx = 76 + k * 168;
        if (x >= bx && x <= bx + 158) {
            if (*cur_idx != idx) {
                *cur_idx = idx;
                if (beep_on) rsd_beep();
                return 1;
            }
            return 0;
        }
    }
    return 0;
}

/* ======================== 0. 全屋用电面板 (Power / Voltage / Current / Today) ======================== */

void rsd_render_energy(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "全屋用电", t, p);

    const rsd_energy *en = &st->energy;
    if (!en->valid) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现全屋电表传感器", 2, p->secondary, 220);
        return;
    }

    float pw = (en->power_w >= 0.0f) ? en->power_w : 0.0f;
    rsd_rgb pcol = (pw >= 2500.0f) ? p->alert : ((pw >= 1000.0f) ? p->accent : p->ok);

    /* 上半主卡：全屋实时功率 + 负载进度条 + 功率因数/昨日用电 (y=56..256) */
    draw_card_box(cv, 24.0f, 56.0f, 432.0f, 200.0f, 30.0f, p->card, pcol, 255);

    gfx_fill_circle(cv, 50.0f, 84.0f, 5.5f, pcol, 255);
    gfx_draw_text(cv, 64, 74, "全屋实时功率", 2, p->secondary, 240);

    if (en->yesterday_kwh >= 0.0f) {
        char yb[32];
        snprintf(yb, sizeof(yb), "昨日 %.1f度", en->yesterday_kwh);
        gfx_draw_text(cv, 434 - gfx_text_width(yb, 1), 77, yb, 1, p->muted, 230);
    }

    {
        char pbuf[24];
        snprintf(pbuf, sizeof(pbuf), "%.0f", pw);
        gfx_draw_big_string(cv, pbuf, 222.0f, 108.0f, 54.0f, 88.0f, 8.2f, 10.0f, p->primary);
        gfx_draw_text(cv, 336, 162, "W", 3, pcol, 255);
    }

    /* 负载水平指示条（以 4000W 满载为参考） */
    {
        float bx = 44.0f, by = 212.0f, bw = 392.0f, bh = 12.0f;
        float frac = pw / 4000.0f;
        if (frac < 0.04f && pw > 0.0f) frac = 0.04f;
        if (frac > 1.0f) frac = 1.0f;
        gfx_fill_rrect(cv, bx, by, bw, bh, 6.0f, p->bg, 240);
        gfx_fill_rrect(cv, bx, by, bw * frac, bh, 6.0f, pcol, 235);
    }

    if (en->power_factor >= 0.0f) {
        char fb[32];
        snprintf(fb, sizeof(fb), "功率因数 %.2f", en->power_factor);
        gfx_draw_text_center(cv, 240, 231, fb, 1, p->secondary, 220);
    }

    /* 下半三卡：电压 (V) | 电流 (A) | 今日用电 (kWh) (y=270..458) */
    const float cy = 270.0f, ch = 188.0f, cw = 136.0f;

    /* 卡 1：电压 */
    draw_card_box(cv, 24.0f, cy, cw, ch, 26.0f, p->card, p->border, 255);
    gfx_draw_text_center(cv, 92, (int)cy + 22, "电压", 2, p->cool, 245);
    {
        char vb[16];
        if (en->voltage_v >= 0.0f) snprintf(vb, sizeof(vb), "%.0f", en->voltage_v);
        else snprintf(vb, sizeof(vb), "--");
        gfx_draw_text_center(cv, 92, (int)cy + 78, vb, 3, p->primary, 255);
        gfx_draw_text_center(cv, 92, (int)cy + 136, "V", 2, p->secondary, 230);
    }

    /* 卡 2：电流 */
    draw_card_box(cv, 172.0f, cy, cw, ch, 26.0f, p->card, p->border, 255);
    gfx_draw_text_center(cv, 240, (int)cy + 22, "电流", 2, p->ok, 245);
    {
        char ab[16];
        if (en->current_a >= 0.0f) snprintf(ab, sizeof(ab), "%.2f", en->current_a);
        else snprintf(ab, sizeof(ab), "--");
        gfx_draw_text_center(cv, 240, (int)cy + 78, ab, 3, p->primary, 255);
        gfx_draw_text_center(cv, 240, (int)cy + 136, "A", 2, p->secondary, 230);
    }

    /* 卡 3：今日用电 */
    draw_card_box(cv, 320.0f, cy, cw, ch, 26.0f, p->card, p->accent, 255);
    gfx_draw_text_center(cv, 388, (int)cy + 22, "今日用电", 2, p->accent, 250);
    {
        char kb[16];
        if (en->today_kwh >= 0.0f) snprintf(kb, sizeof(kb), "%.1f", en->today_kwh);
        else snprintf(kb, sizeof(kb), "--");
        gfx_draw_text_center(cv, 388, (int)cy + 78, kb, 3, p->primary, 255);
        gfx_draw_text_center(cv, 388, (int)cy + 136, "kWh", 2, p->accent, 235);
    }
}

/* ======================== 1. 灯控页面 (Adaptive Multi-Light Grid) ======================== */

static void light_grid_geom(int n_show, int idx_in_page,
                            float *ox, float *oy, float *ow, float *oh)
{
    if (n_show <= 2) {
        float w = (n_show == 1) ? 432.0f : 210.0f;
        float h = 306.0f;
        *ox = 24.0f + (float)idx_in_page * (w + 12.0f);
        *oy = 72.0f;
        *ow = w;
        *oh = h;
    } else if (n_show <= 4) {
        int col = idx_in_page % 2, row = idx_in_page / 2;
        *ow = 210.0f;
        *oh = 148.0f;
        *ox = 24.0f + (float)col * 222.0f;
        *oy = 72.0f + (float)row * 160.0f;
    } else {
        int col = idx_in_page % 3, row = idx_in_page / 3;
        *ow = 136.0f;
        *oh = 148.0f;
        *ox = 24.0f + (float)col * 148.0f;
        *oy = 72.0f + (float)row * 160.0f;
    }
}

void rsd_render_lights(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);

    int pages = (st->light_count + 5) / 6;
    if (pages < 1) pages = 1;
    int pg = st->light_page % pages;
    if (pg < 0) pg = 0;

    char hdr[40];
    if (pages > 1) snprintf(hdr, sizeof(hdr), "灯控  %d/%d", pg + 1, pages);
    else snprintf(hdr, sizeof(hdr), "灯控");
    draw_header(cv, hdr, t, p);

    if (st->light_count == 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未配置灯光设备", 2, p->secondary, 220);
        return;
    }

    int start = pg * 6;
    int remain = st->light_count - start;
    int n_show = (remain > 6) ? 6 : remain;

    for (int i = 0; i < n_show; i++) {
        const rsd_ha_tile *tl = &st->lights[start + i];
        int on = tl->is_on;
        float x, y, w, h;
        light_grid_geom(n_show, i, &x, &y, &w, &h);
        float rad = (n_show <= 4) ? 26.0f : 22.0f;

        draw_card_box(cv, x, y, w, h, rad,
                      on ? p->accent : p->card,
                      on ? p->accent : p->border,
                      on ? 235 : 255);

        /* 灯泡光点图标 */
        float icx = x + w * 0.5f;
        float icy = y + (n_show <= 2 ? h * 0.34f : h * 0.28f);
        gfx_fill_circle(cv, icx, icy, n_show <= 2 ? 26.0f : 18.0f,
                        p->bg, on ? 50 : 210);
        gfx_fill_circle(cv, icx, icy, n_show <= 2 ? 12.0f : 8.0f,
                        on ? p->bg : p->muted, 250);

        char lbl[64];
        int sc = 2;
        fit_label(tl->label, lbl, sizeof(lbl), (int)w - 16, 2, &sc);
        gfx_draw_text_center(cv, (int)(x + w * 0.5f),
                             (int)(y + (n_show <= 2 ? h * 0.58f : h * 0.52f)),
                             lbl, sc, on ? p->bg : p->primary, 255);
        gfx_draw_text_center(cv, (int)(x + w * 0.5f),
                             (int)(y + h - 32.0f),
                             on ? "已开启" : "已关闭", 1,
                             on ? p->bg : p->muted, 235);
    }

    /* 底部快捷操作栏：全开 / 分页切换 / 全关 */
    if (pages > 1) {
        draw_card_box(cv, 24.0f, 400.0f, 114.0f, 56.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 81, 419, "全开", 2, p->accent, 245);

        draw_card_box(cv, 148.0f, 400.0f, 86.0f, 56.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 191, 419, "上页", 2, p->primary, 235);

        draw_card_box(cv, 246.0f, 400.0f, 86.0f, 56.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 289, 419, "下页", 2, p->primary, 235);

        draw_card_box(cv, 342.0f, 400.0f, 114.0f, 56.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 399, 419, "全关", 2, p->secondary, 240);
    } else {
        draw_card_box(cv, 24.0f, 400.0f, 208.0f, 56.0f, 24.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 128, 419, "全部开启", 2, p->accent, 245);

        draw_card_box(cv, 248.0f, 400.0f, 208.0f, 56.0f, 24.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 352, 419, "全部关闭", 2, p->secondary, 240);
    }
}

int rsd_tap_lights(int x, int y, rsd_state *st, int beep_on)
{
    if (st->light_count == 0) return 0;
    int pages = (st->light_count + 5) / 6;
    if (pages < 1) pages = 1;
    int pg = st->light_page % pages;
    if (pg < 0) pg = 0;

    int start = pg * 6;
    int remain = st->light_count - start;
    int n_show = (remain > 6) ? 6 : remain;

    /* 命中灯光卡片 */
    for (int i = 0; i < n_show; i++) {
        float bx, by, bw, bh;
        light_grid_geom(n_show, i, &bx, &by, &bw, &bh);
        if (x >= (int)bx && x <= (int)(bx + bw) && y >= (int)by && y <= (int)(by + bh)) {
            rsd_ha_tile *tl = &st->lights[start + i];
            int next = !tl->is_on;
            if (tl->relay_idx >= 1 && tl->relay_idx <= 3) {
                if (rsd_set_relay(tl->relay_idx, next) == 0) {
                    tl->is_on = next;
                    st->relays[tl->relay_idx - 1] = next;
                    if (beep_on) rsd_beep();
                    return 2;
                }
            } else if (rsd_ha_call_service(tl->domain, "toggle", tl->entity_id) == 0) {
                tl->is_on = next;
                if (beep_on) rsd_beep();
                return 2;
            }
            return 0;
        }
    }

    /* 底部操作栏 */
    if (y >= 396 && y <= 462) {
        if (pages > 1) {
            if (x >= 146 && x <= 236) {
                st->light_page = (pg + pages - 1) % pages;
                if (beep_on) rsd_beep();
                return 2;
            }
            if (x >= 244 && x <= 334) {
                st->light_page = (pg + 1) % pages;
                if (beep_on) rsd_beep();
                return 2;
            }
        }
        int turn_on = (pages > 1) ? (x >= 20 && x <= 140) : (x >= 20 && x <= 234);
        int turn_off = (pages > 1) ? (x >= 340 && x <= 460) : (x >= 246 && x <= 460);
        if (turn_on || turn_off) {
            int val = turn_on ? 1 : 0;
            const char *svc = val ? "turn_on" : "turn_off";
            for (int i = 0; i < n_show; i++) {
                rsd_ha_tile *tl = &st->lights[start + i];
                if (tl->relay_idx >= 1 && tl->relay_idx <= 3) {
                    rsd_set_relay(tl->relay_idx, val);
                    st->relays[tl->relay_idx - 1] = val;
                } else {
                    rsd_ha_call_service(tl->domain, svc, tl->entity_id);
                }
                tl->is_on = val;
            }
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 2. 空调页面 (Multi-AC StandByRSD) ======================== */

static const char *AC_MODES[4] = { "cool", "heat", "dry", "off" };
static const char *AC_LABELS[4] = { "制冷", "制热", "除湿", "关闭" };

static rsd_rgb ac_mode_color(const char *m, const rsd_palette *p)
{
    if (strcmp(m, "cool") == 0) return p->cool;
    if (strcmp(m, "heat") == 0) return p->alert;
    if (strcmp(m, "dry") == 0)  return p->accent;
    return p->secondary;
}

void rsd_render_climate(rsd_canvas *cv, const struct tm *t,
                        const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "空调", t, p);

    if (st->climate_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现空调实体", 2, p->secondary, 220);
        return;
    }

    int idx = st->climate_idx % st->climate_count;
    const rsd_climate *cl = &st->climates[idx];
    const char *names[RSD_MAX_CLIMATES];
    for (int i = 0; i < st->climate_count; i++) names[i] = st->climates[i].label;

    rsd_rgb mcol = ac_mode_color(cl->hvac_mode, p);
    int is_off = (strcmp(cl->hvac_mode, "off") == 0);

    draw_device_bar(cv, names, st->climate_count, idx, is_off ? p->cool : mcol, p);

    /* 中央大温控卡片 */
    draw_card_box(cv, 24.0f, 100.0f, 432.0f, 260.0f, 32.0f, p->card,
                  is_off ? p->border : mcol, 255);

    char tbuf[16], rbuf[32];
    snprintf(tbuf, sizeof(tbuf), "%do", cl->target_temp);
    gfx_draw_big_string(cv, tbuf, 240.0f, 148.0f, 68.0f, 124.0f, 10.0f, 12.0f,
                        is_off ? p->secondary : p->primary);

    snprintf(rbuf, sizeof(rbuf), "当前室温 %d°C", cl->current_temp);
    gfx_draw_text_center(cv, 240, 312, rbuf, 2, is_off ? p->muted : mcol, 240);

    /* 左右 - / + 圆形按钮 */
    gfx_fill_circle(cv, 76.0f, 226.0f, 36.0f, p->bg, 235);
    gfx_stroke_circle(cv, 76.0f, 226.0f, 36.0f, 2.0f, p->border, 240);
    gfx_capsule(cv, 62.0f, 226.0f, 90.0f, 226.0f, 3.0f, p->primary, 255);

    gfx_fill_circle(cv, 404.0f, 226.0f, 36.0f, p->bg, 235);
    gfx_stroke_circle(cv, 404.0f, 226.0f, 36.0f, 2.0f, p->border, 240);
    gfx_capsule(cv, 390.0f, 226.0f, 418.0f, 226.0f, 3.0f, p->primary, 255);
    gfx_capsule(cv, 404.0f, 212.0f, 404.0f, 240.0f, 3.0f, p->primary, 255);

    /* 底部 4 个模式胶囊 */
    for (int i = 0; i < 4; i++) {
        float bx = 24.0f + (float)i * 111.0f;
        int active = (strcmp(cl->hvac_mode, AC_MODES[i]) == 0);
        rsd_rgb c = ac_mode_color(AC_MODES[i], p);
        draw_card_box(cv, bx, 380.0f, 100.0f, 76.0f, 24.0f,
                      active ? c : p->card, active ? c : p->border,
                      active ? 235 : 255);
        gfx_draw_text_center(cv, (int)(bx + 50.0f), 409, AC_LABELS[i], 2,
                             active ? p->bg : p->primary, 255);
    }
}

int rsd_tap_climate(int x, int y, rsd_state *st, int beep_on)
{
    if (st->climate_count <= 0) return 0;
    if (tap_device_bar(x, y, st->climate_count, &st->climate_idx, beep_on)) {
        st->climate = st->climates[st->climate_idx];
        return 2;
    }
    rsd_climate *cl = &st->climates[st->climate_idx % st->climate_count];

    if (y >= 170 && y <= 286) {
        int delta = 0;
        if (x >= 28 && x <= 126) delta = -1;
        else if (x >= 354 && x <= 452) delta = 1;
        if (delta != 0) {
            int nt = cl->target_temp + delta;
            if (nt < 16) nt = 16;
            if (nt > 32) nt = 32;
            char body[192];
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"temperature\":%d}",
                     cl->entity_id, nt);
            if (rsd_ha_call_service_json("climate", "set_temperature", body) == 0) {
                cl->target_temp = nt;
                st->climate = *cl;
                if (beep_on) rsd_beep();
                return 2;
            }
        }
    }
    if (y >= 376 && y <= 462) {
        for (int i = 0; i < 4; i++) {
            int bx = 24 + i * 111;
            if (x >= bx && x <= bx + 100) {
                char body[192];
                snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"hvac_mode\":\"%s\"}",
                         cl->entity_id, AC_MODES[i]);
                if (rsd_ha_call_service_json("climate", "set_hvac_mode", body) == 0) {
                    snprintf(cl->hvac_mode, sizeof(cl->hvac_mode), "%s", AC_MODES[i]);
                    st->climate = *cl;
                    if (beep_on) rsd_beep();
                    return 2;
                }
            }
        }
    }
    return 0;
}

/* ======================== 3. 地暖页面 (Warm Amber Floor Heating) ======================== */

void rsd_render_floor_heat(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "地暖", t, p);

    if (st->floor_heat_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现地暖实体", 2, p->secondary, 220);
        return;
    }

    int idx = st->floor_heat_idx % st->floor_heat_count;
    const rsd_climate *fh = &st->floor_heats[idx];
    const char *names[RSD_MAX_CLIMATES];
    for (int i = 0; i < st->floor_heat_count; i++) names[i] = st->floor_heats[i].label;

    int on = (strcmp(fh->hvac_mode, "off") != 0);
    rsd_rgb warm = p->accent;

    draw_device_bar(cv, names, st->floor_heat_count, idx, warm, p);

    /* 中央暖色地暖温控卡 */
    draw_card_box(cv, 24.0f, 100.0f, 432.0f, 260.0f, 32.0f, p->card,
                  on ? warm : p->border, 255);

    /* 顶部波浪热流装饰条 */
    for (int k = 0; k < 3; k++) {
        float wx = 196.0f + (float)k * 44.0f;
        gfx_capsule(cv, wx, 122.0f, wx, 136.0f, 2.5f, on ? warm : p->muted, on ? 230 : 120);
    }

    char tbuf[16], rbuf[32];
    snprintf(tbuf, sizeof(tbuf), "%do", fh->target_temp);
    gfx_draw_big_string(cv, tbuf, 240.0f, 154.0f, 66.0f, 118.0f, 9.8f, 12.0f,
                        on ? p->primary : p->secondary);

    snprintf(rbuf, sizeof(rbuf), "地面室温 %d°C · %s", fh->current_temp, on ? "采暖中" : "已关闭");
    gfx_draw_text_center(cv, 240, 314, rbuf, 2, on ? warm : p->muted, 240);

    /* 左右 - / + */
    gfx_fill_circle(cv, 76.0f, 226.0f, 36.0f, p->bg, 235);
    gfx_stroke_circle(cv, 76.0f, 226.0f, 36.0f, 2.0f, p->border, 240);
    gfx_capsule(cv, 62.0f, 226.0f, 90.0f, 226.0f, 3.0f, p->primary, 255);

    gfx_fill_circle(cv, 404.0f, 226.0f, 36.0f, p->bg, 235);
    gfx_stroke_circle(cv, 404.0f, 226.0f, 36.0f, 2.0f, p->border, 240);
    gfx_capsule(cv, 390.0f, 226.0f, 418.0f, 226.0f, 3.0f, p->primary, 255);
    gfx_capsule(cv, 404.0f, 212.0f, 404.0f, 240.0f, 3.0f, p->primary, 255);

    /* 底部三键：开启采暖 / 节能18° / 关闭 */
    draw_card_box(cv, 24.0f, 380.0f, 136.0f, 76.0f, 24.0f,
                  on ? warm : p->card, on ? warm : p->border, on ? 235 : 255);
    gfx_draw_text_center(cv, 92, 409, "开启采暖", 2, on ? p->bg : p->primary, 255);

    draw_card_box(cv, 172.0f, 380.0f, 136.0f, 76.0f, 24.0f, p->card, p->border, 255);
    gfx_draw_text_center(cv, 240, 409, "节能 18°", 2, p->primary, 240);

    draw_card_box(cv, 320.0f, 380.0f, 136.0f, 76.0f, 24.0f,
                  !on ? p->secondary : p->card, p->border, !on ? 180 : 255);
    gfx_draw_text_center(cv, 388, 409, "关闭", 2, !on ? p->bg : p->primary, 255);
}

int rsd_tap_floor_heat(int x, int y, rsd_state *st, int beep_on)
{
    if (st->floor_heat_count <= 0) return 0;
    if (tap_device_bar(x, y, st->floor_heat_count, &st->floor_heat_idx, beep_on))
        return 2;
    rsd_climate *fh = &st->floor_heats[st->floor_heat_idx % st->floor_heat_count];

    if (y >= 170 && y <= 286) {
        int delta = 0;
        if (x >= 28 && x <= 126) delta = -1;
        else if (x >= 354 && x <= 452) delta = 1;
        if (delta != 0) {
            int nt = fh->target_temp + delta;
            if (nt < 12) nt = 12;
            if (nt > 32) nt = 32;
            char body[192];
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"temperature\":%d}",
                     fh->entity_id, nt);
            if (rsd_ha_call_service_json("climate", "set_temperature", body) == 0) {
                fh->target_temp = nt;
                if (beep_on) rsd_beep();
                return 2;
            }
        }
    }
    if (y >= 376 && y <= 462) {
        char body[192];
        if (x >= 24 && x <= 160) {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"hvac_mode\":\"heat\"}", fh->entity_id);
            if (rsd_ha_call_service_json("climate", "set_hvac_mode", body) == 0) {
                snprintf(fh->hvac_mode, sizeof(fh->hvac_mode), "heat");
                if (beep_on) rsd_beep();
                return 2;
            }
        } else if (x >= 172 && x <= 308) {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"temperature\":18}", fh->entity_id);
            if (rsd_ha_call_service_json("climate", "set_temperature", body) == 0) {
                fh->target_temp = 18;
                if (beep_on) rsd_beep();
                return 2;
            }
        } else if (x >= 320 && x <= 456) {
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"hvac_mode\":\"off\"}", fh->entity_id);
            if (rsd_ha_call_service_json("climate", "set_hvac_mode", body) == 0) {
                snprintf(fh->hvac_mode, sizeof(fh->hvac_mode), "off");
                if (beep_on) rsd_beep();
                return 2;
            }
        }
    }
    return 0;
}

/* ======================== 4. 窗帘页面 (Multi-Cover StandByRSD) ======================== */

void rsd_render_cover(rsd_canvas *cv, const struct tm *t,
                      const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "窗帘", t, p);

    if (st->cover_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现窗帘实体", 2, p->secondary, 220);
        return;
    }

    int idx = st->cover_idx % st->cover_count;
    const rsd_cover *c = &st->covers[idx];
    const char *names[RSD_MAX_COVERS];
    for (int i = 0; i < st->cover_count; i++) names[i] = st->covers[i].label;

    draw_device_bar(cv, names, st->cover_count, idx, p->accent, p);

    /* 中央窗帘开合可视化卡片 */
    draw_card_box(cv, 24.0f, 100.0f, 432.0f, 260.0f, 32.0f, p->card, p->border, 255);

    float wx = 60.0f, wy = 128.0f, ww = 360.0f, wh = 166.0f;
    gfx_fill_rrect(cv, wx, wy, ww, wh, 16.0f, p->bg, 245);
    gfx_stroke_rrect(cv, wx, wy, ww, wh, 16.0f, 2.0f, p->border, 220);
    gfx_capsule(cv, wx - 8.0f, wy - 4.0f, wx + ww + 8.0f, wy - 4.0f, 3.0f, p->secondary, 230);

    float closed_frac = (float)(100 - c->position) / 100.0f;
    if (closed_frac < 0.0f) closed_frac = 0.0f;
    if (closed_frac > 1.0f) closed_frac = 1.0f;
    float half_w = (ww * 0.5f) * closed_frac;
    if (half_w > 6.0f) {
        gfx_fill_rrect(cv, wx + 4.0f, wy + 4.0f, half_w - 4.0f, wh - 8.0f, 10.0f, p->accent, 195);
        gfx_fill_rrect(cv, wx + ww - half_w, wy + 4.0f, half_w - 4.0f, wh - 8.0f, 10.0f, p->accent, 195);
    }

    char pbuf[32];
    snprintf(pbuf, sizeof(pbuf), "开合度 %d%%", c->position);
    gfx_draw_text_center(cv, 240, 316, pbuf, 2, p->primary, 245);

    /* 底部三键：全开 / 暂停 / 全关 */
    const char *btns[3] = { "全开", "暂停", "全关" };
    for (int i = 0; i < 3; i++) {
        float bx = 24.0f + (float)i * 148.0f;
        int hi = (i == 0 && c->position >= 90) || (i == 2 && c->position <= 10);
        draw_card_box(cv, bx, 380.0f, 136.0f, 76.0f, 24.0f,
                      hi ? p->accent : p->card, hi ? p->accent : p->border,
                      hi ? 235 : 255);
        gfx_draw_text_center(cv, (int)(bx + 68.0f), 409, btns[i], 2,
                             hi ? p->bg : p->primary, 255);
    }
}

int rsd_tap_cover(int x, int y, rsd_state *st, int beep_on)
{
    if (st->cover_count <= 0) return 0;
    if (tap_device_bar(x, y, st->cover_count, &st->cover_idx, beep_on))
        return 2;
    rsd_cover *c = &st->covers[st->cover_idx % st->cover_count];

    if (y >= 376 && y <= 462) {
        const char *svc = NULL;
        int npos = c->position;
        if (x >= 24 && x <= 160) { svc = "open_cover"; npos = 100; }
        else if (x >= 172 && x <= 308) { svc = "stop_cover"; }
        else if (x >= 320 && x <= 456) { svc = "close_cover"; npos = 0; }
        if (svc && rsd_ha_call_service("cover", svc, c->entity_id) == 0) {
            c->position = npos;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 5. 净化 / 新风 / 风扇页面 ======================== */

void rsd_render_fan(rsd_canvas *cv, const struct tm *t, float anim_t,
                    const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "净化新风", t, p);

    if (st->fan_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现净化或风扇设备", 2, p->secondary, 220);
        return;
    }

    int idx = st->fan_idx % st->fan_count;
    const rsd_fan *fn = &st->fans[idx];
    const char *names[RSD_MAX_FANS];
    for (int i = 0; i < st->fan_count; i++) names[i] = st->fans[i].label;

    draw_device_bar(cv, names, st->fan_count, idx, p->cool, p);

    /* 中央大卡片：左侧旋转扇叶 + 右侧风速大数字 */
    draw_card_box(cv, 24.0f, 100.0f, 432.0f, 200.0f, 32.0f, p->card,
                  fn->is_on ? p->cool : p->border, 255);

    float fx = 128.0f, fy = 200.0f;
    gfx_stroke_circle(cv, fx, fy, 64.0f, 2.2f, fn->is_on ? p->cool : p->border, 220);
    float base_a = fn->is_on ? (anim_t * (2.5f + (float)fn->percentage * 0.05f)) : 0.3f;
    for (int b = 0; b < 3; b++) {
        float a = base_a + (float)b * (float)(2.0 * M_PI / 3.0);
        gfx_capsule(cv, fx + sinf(a) * 14.0f, fy - cosf(a) * 14.0f,
                    fx + sinf(a) * 52.0f, fy - cosf(a) * 52.0f,
                    8.5f, fn->is_on ? p->cool : p->muted, 245);
    }
    gfx_fill_circle(cv, fx, fy, 11.0f, p->primary, 255);

    char pbuf[16];
    snprintf(pbuf, sizeof(pbuf), "%d", fn->is_on ? fn->percentage : 0);
    gfx_draw_big_string(cv, pbuf, 318.0f, 142.0f, 48.0f, 92.0f, 7.5f, 8.0f,
                        fn->is_on ? p->primary : p->secondary);
    gfx_draw_text_center(cv, 318, 252, fn->is_on ? "运行中 · 风速 %" : "已关闭", 2,
                         fn->is_on ? p->cool : p->muted, 240);

    /* 风速滑条 (y=316..364) */
    draw_card_box(cv, 24.0f, 316.0f, 432.0f, 50.0f, 25.0f, p->card, p->border, 255);
    float fw = 412.0f * (float)(fn->is_on ? fn->percentage : 0) / 100.0f;
    if (fw > 12.0f)
        gfx_fill_rrect(cv, 34.0f, 326.0f, fw, 30.0f, 15.0f, p->cool, 225);

    /* 底部两键：电源开关 + 摇头/循环 */
    draw_card_box(cv, 24.0f, 382.0f, 208.0f, 74.0f, 24.0f,
                  fn->is_on ? p->ok : p->card, fn->is_on ? p->ok : p->border,
                  fn->is_on ? 235 : 255);
    gfx_draw_text_center(cv, 128, 410, fn->is_on ? "关闭设备" : "开启设备", 2,
                         fn->is_on ? p->bg : p->primary, 255);

    draw_card_box(cv, 248.0f, 382.0f, 208.0f, 74.0f, 24.0f,
                  fn->oscillating ? p->accent : p->card,
                  fn->oscillating ? p->accent : p->border,
                  fn->oscillating ? 235 : 255);
    gfx_draw_text_center(cv, 352, 410, fn->oscillating ? "摇头已开" : "摇头模式", 2,
                         fn->oscillating ? p->bg : p->primary, 255);
}

int rsd_tap_fan(int x, int y, rsd_state *st, int beep_on)
{
    if (st->fan_count <= 0) return 0;
    if (tap_device_bar(x, y, st->fan_count, &st->fan_idx, beep_on))
        return 2;
    rsd_fan *fn = &st->fans[st->fan_idx % st->fan_count];

    if (y >= 310 && y <= 370 && x >= 24 && x <= 456) {
        int pct = (x - 34) * 100 / 412;
        if (pct < 10) pct = 10;
        if (pct > 100) pct = 100;
        pct = ((pct + 5) / 10) * 10;
        char body[192];
        snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"percentage\":%d}",
                 fn->entity_id, pct);
        if (rsd_ha_call_service_json("fan", "set_percentage", body) == 0) {
            fn->percentage = pct;
            fn->is_on = 1;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    if (y >= 378 && y <= 462) {
        if (x >= 24 && x <= 232) {
            const char *svc = fn->is_on ? "turn_off" : "turn_on";
            if (rsd_ha_call_service("fan", svc, fn->entity_id) == 0) {
                fn->is_on = !fn->is_on;
                if (beep_on) rsd_beep();
                return 2;
            }
        } else if (x >= 248 && x <= 456) {
            int next = !fn->oscillating;
            char body[192];
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"oscillating\":%s}",
                     fn->entity_id, next ? "true" : "false");
            if (rsd_ha_call_service_json("fan", "oscillate", body) == 0) {
                fn->oscillating = next;
                if (beep_on) rsd_beep();
                return 2;
            }
        }
    }
    return 0;
}

/* ======================== 6. 除湿 / 加湿页面 ======================== */

void rsd_render_humidifier(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "除湿加湿", t, p);

    if (st->hum_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现除湿或加湿设备", 2, p->secondary, 220);
        return;
    }

    int idx = st->hum_idx % st->hum_count;
    const rsd_humidifier *hm = &st->hums[idx];
    const char *names[RSD_MAX_HUMS];
    for (int i = 0; i < st->hum_count; i++) names[i] = st->hums[i].label;

    draw_device_bar(cv, names, st->hum_count, idx, p->cool, p);

    draw_card_box(cv, 24.0f, 100.0f, 432.0f, 260.0f, 32.0f, p->card,
                  hm->is_on ? p->cool : p->border, 255);

    /* 水滴图标 */
    gfx_fill_circle(cv, 240.0f, 134.0f, 11.0f, hm->is_on ? p->cool : p->muted, 240);
    gfx_capsule(cv, 240.0f, 118.0f, 240.0f, 132.0f, 5.0f, hm->is_on ? p->cool : p->muted, 240);

    char hbuf[16], cbuf[32];
    snprintf(hbuf, sizeof(hbuf), "%d", hm->target_hum);
    gfx_draw_big_string(cv, hbuf, 240.0f, 160.0f, 68.0f, 118.0f, 10.0f, 12.0f,
                        hm->is_on ? p->primary : p->secondary);
    gfx_draw_text(cv, 324, 246, "%", 3, hm->is_on ? p->cool : p->muted, 240);

    if (hm->current_hum >= 0)
        snprintf(cbuf, sizeof(cbuf), "当前湿度 %d%%", hm->current_hum);
    else
        snprintf(cbuf, sizeof(cbuf), "目标湿度 %d%%", hm->target_hum);
    gfx_draw_text_center(cv, 240, 314, cbuf, 2, hm->is_on ? p->cool : p->muted, 240);

    /* 左右 -5 / +5 */
    gfx_fill_circle(cv, 76.0f, 226.0f, 36.0f, p->bg, 235);
    gfx_stroke_circle(cv, 76.0f, 226.0f, 36.0f, 2.0f, p->border, 240);
    gfx_capsule(cv, 62.0f, 226.0f, 90.0f, 226.0f, 3.0f, p->primary, 255);

    gfx_fill_circle(cv, 404.0f, 226.0f, 36.0f, p->bg, 235);
    gfx_stroke_circle(cv, 404.0f, 226.0f, 36.0f, 2.0f, p->border, 240);
    gfx_capsule(cv, 390.0f, 226.0f, 418.0f, 226.0f, 3.0f, p->primary, 255);
    gfx_capsule(cv, 404.0f, 212.0f, 404.0f, 240.0f, 3.0f, p->primary, 255);

    /* 底部电源开关大胶囊 */
    draw_card_box(cv, 24.0f, 380.0f, 432.0f, 76.0f, 26.0f,
                  hm->is_on ? p->cool : p->card,
                  hm->is_on ? p->cool : p->border,
                  hm->is_on ? 235 : 255);
    gfx_draw_text_center(cv, 240, 409, hm->is_on ? "运行中 · 点击关闭" : "已关闭 · 点击开启", 2,
                         hm->is_on ? p->bg : p->primary, 255);
}

int rsd_tap_humidifier(int x, int y, rsd_state *st, int beep_on)
{
    if (st->hum_count <= 0) return 0;
    if (tap_device_bar(x, y, st->hum_count, &st->hum_idx, beep_on)) {
        st->hum = st->hums[st->hum_idx];
        return 2;
    }
    rsd_humidifier *hm = &st->hums[st->hum_idx % st->hum_count];

    if (y >= 170 && y <= 286) {
        int delta = 0;
        if (x >= 28 && x <= 126) delta = -5;
        else if (x >= 354 && x <= 452) delta = 5;
        if (delta != 0) {
            int nh = hm->target_hum + delta;
            if (nh < 30) nh = 30;
            if (nh > 80) nh = 80;
            char body[192];
            snprintf(body, sizeof(body), "{\"entity_id\":\"%s\",\"humidity\":%d}",
                     hm->entity_id, nh);
            if (rsd_ha_call_service_json("humidifier", "set_humidity", body) == 0) {
                hm->target_hum = nh;
                st->hum = *hm;
                if (beep_on) rsd_beep();
                return 2;
            }
        }
    }
    if (y >= 376 && y <= 462 && x >= 24 && x <= 456) {
        const char *svc = hm->is_on ? "turn_off" : "turn_on";
        if (rsd_ha_call_service("humidifier", svc, hm->entity_id) == 0) {
            hm->is_on = !hm->is_on;
            st->hum = *hm;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 7. 扫地机器人页面 (Multi-Vacuum) ======================== */

static const char *vacuum_state_zh(const char *s)
{
    if (strcmp(s, "cleaning") == 0)  return "清扫中";
    if (strcmp(s, "returning") == 0) return "回充中";
    if (strcmp(s, "docked") == 0)    return "充电中";
    if (strcmp(s, "paused") == 0)    return "已暂停";
    if (strcmp(s, "error") == 0)     return "异常告警";
    return "待机中";
}

void rsd_render_vacuum(rsd_canvas *cv, const struct tm *t, float anim_t,
                       const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "扫地机", t, p);

    if (st->vacuum_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现扫地机器人", 2, p->secondary, 220);
        return;
    }

    int idx = st->vacuum_idx % st->vacuum_count;
    const rsd_vacuum *vc = &st->vacuums[idx];
    const char *names[RSD_MAX_VACUUMS];
    for (int i = 0; i < st->vacuum_count; i++) names[i] = st->vacuums[i].label;

    int cleaning = (strcmp(vc->state, "cleaning") == 0);
    int returning = (strcmp(vc->state, "returning") == 0);
    rsd_rgb scol = cleaning ? p->ok : (returning ? p->accent : p->cool);

    draw_device_bar(cv, names, st->vacuum_count, idx, scol, p);

    /* 中央扫地机圆形雷达状态卡 */
    draw_card_box(cv, 24.0f, 100.0f, 432.0f, 260.0f, 32.0f, p->card,
                  cleaning ? p->ok : p->border, 255);

    float cx = 148.0f, cy = 230.0f;
    gfx_fill_circle(cv, cx, cy, 74.0f, p->bg, 240);
    gfx_stroke_circle(cv, cx, cy, 74.0f, 2.5f, scol, 235);
    gfx_stroke_circle(cv, cx, cy, 46.0f, 1.5f, p->border, 200);
    gfx_fill_circle(cv, cx, cy - 18.0f, 14.0f, p->card, 255);
    gfx_stroke_circle(cv, cx, cy - 18.0f, 14.0f, 1.5f, scol, 230);
    if (cleaning) {
        float a = anim_t * 2.2f;
        gfx_capsule(cv, cx, cy, cx + sinf(a) * 66.0f, cy - cosf(a) * 66.0f, 3.0f, p->ok, 230);
    }

    gfx_draw_text_center(cv, 336, 178, vacuum_state_zh(vc->state), 3,
                         cleaning ? p->ok : p->primary, 255);
    if (vc->battery >= 0) {
        char bbuf[24];
        snprintf(bbuf, sizeof(bbuf), "电量 %d%%", vc->battery);
        draw_card_box(cv, 266.0f, 234.0f, 140.0f, 40.0f, 20.0f, p->bg, scol, 245);
        gfx_draw_text_center(cv, 336, 245, bbuf, 2, scol, 255);
    }

    /* 底部三键：清扫/暂停 | 回充 | 定位 */
    draw_card_box(cv, 24.0f, 380.0f, 176.0f, 76.0f, 24.0f,
                  cleaning ? p->accent : p->ok, cleaning ? p->accent : p->ok, 235);
    gfx_draw_text_center(cv, 112, 409, cleaning ? "暂停清扫" : "开始清扫", 2, p->bg, 255);

    draw_card_box(cv, 212.0f, 380.0f, 118.0f, 76.0f, 24.0f,
                  returning ? p->accent : p->card, returning ? p->accent : p->border, 255);
    gfx_draw_text_center(cv, 271, 409, "回充", 2, returning ? p->bg : p->primary, 255);

    draw_card_box(cv, 342.0f, 380.0f, 114.0f, 76.0f, 24.0f, p->card, p->border, 255);
    gfx_draw_text_center(cv, 399, 409, "定位", 2, p->secondary, 245);
}

int rsd_tap_vacuum(int x, int y, rsd_state *st, int beep_on)
{
    if (st->vacuum_count <= 0) return 0;
    if (tap_device_bar(x, y, st->vacuum_count, &st->vacuum_idx, beep_on))
        return 2;
    rsd_vacuum *vc = &st->vacuums[st->vacuum_idx % st->vacuum_count];

    if (y >= 376 && y <= 462) {
        if (x >= 24 && x <= 200) {
            int cleaning = (strcmp(vc->state, "cleaning") == 0);
            const char *svc = cleaning ? "pause" : "start";
            if (rsd_ha_call_service("vacuum", svc, vc->entity_id) == 0) {
                snprintf(vc->state, sizeof(vc->state), "%s", cleaning ? "paused" : "cleaning");
                if (beep_on) rsd_beep();
                return 2;
            }
        } else if (x >= 212 && x <= 330) {
            if (rsd_ha_call_service("vacuum", "return_to_base", vc->entity_id) == 0) {
                snprintf(vc->state, sizeof(vc->state), "returning");
                if (beep_on) rsd_beep();
                return 2;
            }
        } else if (x >= 342 && x <= 456) {
            rsd_ha_call_service("vacuum", "locate", vc->entity_id);
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 8. 监控摄像头页面 (Multi-Camera Live) ======================== */

void rsd_render_camera(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const uint8_t *cam_rgb,
                       int cam_has_frame, int cam_err, int is_red, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    draw_header(cv, "监控摄像头", t, p);

    if (st->camera_count <= 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现摄像头实体", 2, p->secondary, 220);
        return;
    }

    int idx = st->camera_idx % st->camera_count;
    const char *names[RSD_MAX_CAMERAS];
    for (int i = 0; i < st->camera_count; i++) names[i] = st->cameras[i].label;

    draw_device_bar(cv, names, st->camera_count, idx, p->ok, p);

    /* 实时画面画框 (x=24, y=96, w=432, h=296) */
    const int ox = 24, oy = 96;
    draw_card_box(cv, (float)ox, (float)oy, (float)RSD_CAM_VIEW_W, (float)RSD_CAM_VIEW_H,
                  22.0f, p->card, p->border, 255);

    if (cam_has_frame && cam_rgb) {
        for (int y = 0; y < RSD_CAM_VIEW_H; y++) {
            const uint8_t *sr = cam_rgb + (size_t)y * RSD_CAM_VIEW_W * 3;
            uint8_t *dr = cv->buf + ((size_t)(oy + y) * RSD_W + (size_t)ox) * 3;
            if (is_red) {
                for (int x = 0; x < RSD_CAM_VIEW_W; x++) {
                    int lum = (sr[x * 3] * 77 + sr[x * 3 + 1] * 150 + sr[x * 3 + 2] * 29) >> 8;
                    dr[x * 3 + 0] = (uint8_t)(lum * 220 / 255);
                    dr[x * 3 + 1] = (uint8_t)(lum * 22 / 255);
                    dr[x * 3 + 2] = (uint8_t)(lum * 22 / 255);
                }
            } else {
                memcpy(dr, sr, RSD_CAM_VIEW_W * 3);
            }
        }
        gfx_stroke_rrect(cv, (float)ox, (float)oy, (float)RSD_CAM_VIEW_W, (float)RSD_CAM_VIEW_H,
                         18.0f, 2.0f, p->border, 235);
        /* 左上角 LIVE 浮窗徽章 */
        gfx_fill_rrect(cv, 36.0f, 108.0f, 88.0f, 28.0f, 14.0f, p->bg, 195);
        gfx_fill_circle(cv, 52.0f, 122.0f, 5.0f, p->ok, 255);
        gfx_draw_text(cv, 64, 114, "实时", 1, p->primary, 250);
    } else if (cam_err == 500) {
        gfx_draw_text_center(cv, 240, 206, "摄像头休眠或离线 (HA 500)", 2, p->alert, 240);
        gfx_draw_text_center(cv, 240, 244, "可切换其他摄像头或点击刷新", 1, p->secondary, 220);
    } else if (cam_err != 0) {
        char ebuf[48];
        snprintf(ebuf, sizeof(ebuf), "画面拉取失败 (%d)", cam_err);
        gfx_draw_text_center(cv, 240, 206, ebuf, 2, p->alert, 240);
        gfx_draw_text_center(cv, 240, 244, "点击下方刷新或切换摄像头", 1, p->secondary, 220);
    } else {
        gfx_draw_text_center(cv, 240, 224, "正在拉取实时画面…", 2, p->secondary, 230);
    }

    /* 底部三键：上一路 | 刷新画面 | 下一路 */
    if (st->camera_count > 1) {
        draw_card_box(cv, 24.0f, 404.0f, 132.0f, 56.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 90, 423, "上一路", 2, p->primary, 240);

        draw_card_box(cv, 168.0f, 404.0f, 144.0f, 56.0f, 22.0f, p->ok, p->ok, 235);
        gfx_draw_text_center(cv, 240, 423, "刷新画面", 2, p->bg, 255);

        draw_card_box(cv, 324.0f, 404.0f, 132.0f, 56.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 390, 423, "下一路", 2, p->primary, 240);
    } else {
        draw_card_box(cv, 24.0f, 404.0f, 432.0f, 56.0f, 24.0f, p->ok, p->ok, 235);
        gfx_draw_text_center(cv, 240, 423, "刷新实时画面", 2, p->bg, 255);
    }
}

int rsd_tap_camera(int x, int y, rsd_state *st, int beep_on)
{
    if (st->camera_count <= 0) return 0;
    if (tap_device_bar(x, y, st->camera_count, &st->camera_idx, beep_on))
        return 2;
    if (y >= 400 && y <= 466) {
        if (st->camera_count > 1) {
            if (x >= 24 && x <= 156) {
                st->camera_idx = (st->camera_idx + st->camera_count - 1) % st->camera_count;
                if (beep_on) rsd_beep();
                return 2;
            }
            if (x >= 324 && x <= 456) {
                st->camera_idx = (st->camera_idx + 1) % st->camera_count;
                if (beep_on) rsd_beep();
                return 2;
            }
        }
        if (x >= 24 && x <= 456) {
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 9. 场景 / 脚本页面 (3x2 Grid + Pagination) ======================== */

void rsd_render_scenes(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    int pages = (st->scene_count + 5) / 6;
    if (pages < 1) pages = 1;
    int pg = st->scene_page % pages;
    if (pg < 0) pg = 0;

    char hdr[40];
    if (pages > 1) snprintf(hdr, sizeof(hdr), "场景  %d/%d", pg + 1, pages);
    else snprintf(hdr, sizeof(hdr), "场景");
    draw_header(cv, hdr, t, p);

    if (st->scene_count == 0) {
        draw_card_box(cv, 24.0f, 96.0f, 432.0f, 290.0f, 28.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 240, 224, "未发现场景或脚本", 2, p->secondary, 220);
        return;
    }

    int start = pg * 6;
    int remain = st->scene_count - start;
    int n_show = (remain > 6) ? 6 : remain;

    for (int i = 0; i < n_show; i++) {
        const rsd_ha_tile *sc = &st->scenes[start + i];
        int col = i % 2, row = i / 2;
        float x = 24.0f + (float)col * 222.0f;
        float y = 70.0f + (float)row * 116.0f;
        float w = 210.0f, h = 104.0f;
        int flash = (st->scene_flash_idx == start + i);

        draw_card_box(cv, x, y, w, h, 26.0f,
                      flash ? p->accent : p->card,
                      flash ? p->accent : p->border,
                      flash ? 235 : 255);

        char lbl[64];
        int lsc = 2;
        fit_label(sc->label, lbl, sizeof(lbl), (int)w - 24, 2, &lsc);
        gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + 28.0f),
                             lbl, lsc, flash ? p->bg : p->primary, 255);
        gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + 66.0f),
                             flash ? "已触发" : "一键执行", 1,
                             flash ? p->bg : p->secondary, 230);
    }

    if (pages > 1) {
        draw_card_box(cv, 24.0f, 418.0f, 208.0f, 44.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 128, 431, "上一页", 1, p->primary, 235);
        draw_card_box(cv, 248.0f, 418.0f, 208.0f, 44.0f, 22.0f, p->card, p->border, 255);
        gfx_draw_text_center(cv, 352, 431, "下一页", 1, p->primary, 235);
    }
}

int rsd_tap_scenes(int x, int y, rsd_state *st, int beep_on)
{
    if (st->scene_count == 0) return 0;
    int pages = (st->scene_count + 5) / 6;
    if (pages < 1) pages = 1;
    int pg = st->scene_page % pages;
    if (pg < 0) pg = 0;

    int start = pg * 6;
    int remain = st->scene_count - start;
    int n_show = (remain > 6) ? 6 : remain;

    for (int i = 0; i < n_show; i++) {
        int col = i % 2, row = i / 2;
        int bx = 24 + col * 222;
        int by = 70 + row * 116;
        if (x >= bx && x <= bx + 210 && y >= by && y <= by + 104) {
            const rsd_ha_tile *sc = &st->scenes[start + i];
            if (rsd_ha_call_service(sc->domain, "turn_on", sc->entity_id) == 0) {
                st->scene_flash_idx = start + i;
                if (beep_on) rsd_beep();
                return 2;
            }
            return 0;
        }
    }
    if (pages > 1 && y >= 414 && y <= 466) {
        if (x >= 24 && x <= 232) {
            st->scene_page = (pg + pages - 1) % pages;
            if (beep_on) rsd_beep();
            return 2;
        }
        if (x >= 248 && x <= 456) {
            st->scene_page = (pg + 1) % pages;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}
