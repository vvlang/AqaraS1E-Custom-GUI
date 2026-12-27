#include "rsd_ha_views.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void card_box(rsd_canvas *cv, float x, float y, float w, float h,
                     float r, const rsd_palette *p)
{
    gfx_fill_rrect(cv, x, y, w, h, r, p->card, 255);
    gfx_stroke_rrect(cv, x, y, w, h, r, 1.5f, p->border, 220);
}

static void draw_header(rsd_canvas *cv, const char *title, const struct tm *t,
                        const rsd_palette *p)
{
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "%.18s  %02d:%02d", title, t->tm_hour, t->tm_min);
    gfx_draw_text_center(cv, 240, 22, hdr, 2, p->secondary, 235);
}

/* ======================== 1. 空调 Climate ======================== */

void rsd_render_climate(rsd_canvas *cv, const struct tm *t,
                        const rsd_state *st, const rsd_palette *p)
{
    const rsd_climate *cl = &st->climate;
    int is_cool = (strcmp(cl->hvac_mode, "cool") == 0);
    int is_heat = (strcmp(cl->hvac_mode, "heat") == 0);
    int is_dry  = (strcmp(cl->hvac_mode, "dry") == 0);
    int is_off  = (strcmp(cl->hvac_mode, "off") == 0);
    rsd_rgb active_col = is_cool ? p->cool : (is_heat ? p->alert : (is_dry ? p->accent : p->muted));

    gfx_clear(cv, p->bg);
    draw_header(cv, cl->label[0] ? cl->label : "CLIMATE", t, p);

    /* 主温控卡片 (y=58..336) */
    card_box(cv, 24.0f, 58.0f, 432.0f, 276.0f, 40.0f, p);
    if (!is_off)
        gfx_stroke_rrect(cv, 24.0f, 58.0f, 432.0f, 276.0f, 40.0f, 2.0f, active_col, 160);

    /* 顶部状态与室温 */
    {
        char sub[64];
        if (cl->valid)
            snprintf(sub, sizeof(sub), "INDOOR %d^C  |  %s", cl->current_temp,
                     is_cool ? "COOLING" : (is_heat ? "HEATING" : (is_dry ? "DRY" : "OFF")));
        else
            snprintf(sub, sizeof(sub), "NO HA CLIMATE ENTITY");
        gfx_draw_text_center(cv, 240, 82, sub, 2, is_off ? p->secondary : active_col, 240);
    }

    /* 居中超大目标温度 */
    {
        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%do", cl->target_temp);
        gfx_draw_big_string(cv, tbuf, 246.0f, 134.0f, 58.0f, 114.0f, 9.0f, 10.0f,
                            is_off ? p->secondary : p->primary);
    }

    /* 左右圆形 - / + 按钮 */
    gfx_fill_circle(cv, 76.0f, 196.0f, 36.0f, p->bg, 240);
    gfx_stroke_circle(cv, 76.0f, 196.0f, 36.0f, 1.8f, p->border, 220);
    gfx_capsule(cv, 62.0f, 196.0f, 90.0f, 196.0f, 3.2f, p->primary, 245);

    gfx_fill_circle(cv, 404.0f, 196.0f, 36.0f, p->bg, 240);
    gfx_stroke_circle(cv, 404.0f, 196.0f, 36.0f, 1.8f, p->border, 220);
    gfx_capsule(cv, 390.0f, 196.0f, 418.0f, 196.0f, 3.2f, p->primary, 245);
    gfx_capsule(cv, 404.0f, 182.0f, 404.0f, 210.0f, 3.2f, p->primary, 245);

    /* 底部温区刻度条 */
    {
        float bx = 76.0f, by = 294.0f, bw = 328.0f;
        float frac = (float)(cl->target_temp - 16) / 14.0f;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        gfx_capsule(cv, bx, by, bx + bw, by, 5.0f, p->bg, 255);
        gfx_capsule(cv, bx, by, bx + bw * frac, by, 5.0f, active_col, 235);
    }

    /* 底部 4 个模式按钮：COOL / HEAT / DRY / OFF (y=354..446) */
    {
        const char *modes[4] = { "cool", "heat", "dry", "off" };
        const char *lbls[4]  = { "COOL", "HEAT", "DRY", "OFF" };
        rsd_rgb cols[4]      = { p->cool, p->alert, p->accent, p->muted };
        for (int i = 0; i < 4; i++) {
            float x = 24.0f + (float)i * 111.0f;
            int on = (strcmp(cl->hvac_mode, modes[i]) == 0);
            gfx_fill_rrect(cv, x, 354.0f, 99.0f, 92.0f, 28.0f,
                           on ? cols[i] : p->card, on ? 235 : 255);
            gfx_stroke_rrect(cv, x, 354.0f, 99.0f, 92.0f, 28.0f, 1.5f,
                             on ? cols[i] : p->border, 220);
            gfx_draw_text_center(cv, (int)(x + 49.5f), 393, lbls[i], 2,
                                 on ? p->bg : p->secondary, 255);
        }
    }
}

int rsd_tap_climate(int x, int y, rsd_state *st, int beep_on)
{
    rsd_climate *cl = &st->climate;
    char body[192];

    /* 减温 / 加温 */
    if (y >= 145 && y <= 245) {
        int delta = 0;
        if (x >= 28 && x <= 124) delta = -1;
        else if (x >= 356 && x <= 452) delta = +1;
        if (delta != 0) {
            cl->target_temp += delta;
            if (cl->target_temp < 16) cl->target_temp = 16;
            if (cl->target_temp > 30) cl->target_temp = 30;
            if (cl->valid) {
                snprintf(body, sizeof(body),
                         "{\"entity_id\":\"%s\",\"temperature\":%d}",
                         cl->entity_id, cl->target_temp);
                rsd_ha_call_service_json("climate", "set_temperature", body);
            }
            if (beep_on) rsd_beep();
            return 2;
        }
    }

    /* 模式按钮 */
    if (y >= 350 && y <= 450) {
        const char *modes[4] = { "cool", "heat", "dry", "off" };
        for (int i = 0; i < 4; i++) {
            int bx = 24 + i * 111;
            if (x >= bx && x <= bx + 99) {
                snprintf(cl->hvac_mode, sizeof(cl->hvac_mode), "%s", modes[i]);
                if (cl->valid) {
                    snprintf(body, sizeof(body),
                             "{\"entity_id\":\"%s\",\"hvac_mode\":\"%s\"}",
                             cl->entity_id, modes[i]);
                    rsd_ha_call_service_json("climate", "set_hvac_mode", body);
                }
                if (beep_on) rsd_beep();
                return 2;
            }
        }
    }
    return 0;
}

/* ======================== 2. 窗帘 Cover ======================== */

void rsd_render_cover(rsd_canvas *cv, const struct tm *t,
                      const rsd_state *st, const rsd_palette *p)
{
    char title[48];
    const rsd_cover *c = (st->cover_count > 0) ? &st->covers[st->cover_idx % st->cover_count] : NULL;
    int pos = c ? c->position : 0;

    gfx_clear(cv, p->bg);
    if (c && st->cover_count > 1)
        snprintf(title, sizeof(title), "%.12s %d/%d", c->label, st->cover_idx + 1, st->cover_count);
    else if (c)
        snprintf(title, sizeof(title), "%.16s", c->label);
    else
        snprintf(title, sizeof(title), "CURTAINS");
    draw_header(cv, title, t, p);

    /* 居中窗帘可视化开合预览卡片 (y=58..336) */
    card_box(cv, 24.0f, 58.0f, 432.0f, 276.0f, 40.0f, p);

    /* 窗框与左右对开布帘动画图形 (x=64..416, y=94..252) */
    {
        float wx = 64.0f, wy = 92.0f, ww = 352.0f, wh = 160.0f;
        /* 窗外微光背景 */
        gfx_fill_rrect(cv, wx, wy, ww, wh, 22.0f, p->bg, 255);
        gfx_stroke_rrect(cv, wx, wy, ww, wh, 22.0f, 1.8f, p->border, 220);

        /* 根据开合度绘制左右两扇窗帘（pos=100 全开，布帘收在两侧；pos=0 全闭） */
        float closed_frac = (float)(100 - pos) / 100.0f;
        float leaf_w = (ww * 0.48f) * closed_frac;
        if (leaf_w < 22.0f) leaf_w = 22.0f;

        gfx_fill_rrect(cv, wx + 4.0f, wy + 4.0f, leaf_w, wh - 8.0f, 16.0f, p->accent, 215);
        gfx_fill_rrect(cv, wx + ww - 4.0f - leaf_w, wy + 4.0f, leaf_w, wh - 8.0f, 16.0f, p->accent, 215);

        /* 窗帘褶皱竖线 */
        for (float px = wx + 16.0f; px < wx + leaf_w - 6.0f; px += 16.0f)
            gfx_capsule(cv, px, wy + 18.0f, px, wy + wh - 18.0f, 1.5f, p->bg, 70);
        for (float px = wx + ww - 16.0f; px > wx + ww - leaf_w + 6.0f; px -= 16.0f)
            gfx_capsule(cv, px, wy + 18.0f, px, wy + wh - 18.0f, 1.5f, p->bg, 70);
    }

    /* 开合度数值 + 提示 */
    {
        char pbuf[32];
        if (c)
            snprintf(pbuf, sizeof(pbuf), "POSITION  %d%%", pos);
        else
            snprintf(pbuf, sizeof(pbuf), "NO HA COVER ENTITY");
        gfx_draw_text_center(cv, 240, 276, pbuf, 3, p->primary, 250);
        if (st->cover_count > 1)
            gfx_draw_text_center(cv, 240, 308, "TAP WINDOW TO SWITCH", 2, p->muted, 210);
    }

    /* 底部三键：OPEN / STOP / CLOSE (y=354..448) */
    {
        gfx_fill_rrect(cv, 24.0f, 354.0f, 134.0f, 94.0f, 28.0f, p->accent, 235);
        gfx_draw_text_center(cv, 91, 394, "OPEN", 2, p->bg, 255);

        card_box(cv, 173.0f, 354.0f, 134.0f, 94.0f, 28.0f, p);
        gfx_draw_text_center(cv, 240, 394, "STOP", 2, p->primary, 245);

        card_box(cv, 322.0f, 354.0f, 134.0f, 94.0f, 28.0f, p);
        gfx_draw_text_center(cv, 389, 394, "CLOSE", 2, p->secondary, 245);
    }
}

int rsd_tap_cover(int x, int y, rsd_state *st, int beep_on)
{
    if (st->cover_count <= 0) return 0;
    rsd_cover *c = &st->covers[st->cover_idx % st->cover_count];

    /* 点击上方窗帘预览区：切换下一个窗帘 */
    if (y >= 58 && y <= 334 && st->cover_count > 1) {
        st->cover_idx = (st->cover_idx + 1) % st->cover_count;
        if (beep_on) rsd_beep();
        return 2;
    }

    if (y >= 350 && y <= 452) {
        if (x >= 24 && x <= 158) {
            rsd_ha_call_service("cover", "open_cover", c->entity_id);
            c->position = 100;
            if (beep_on) rsd_beep();
            return 2;
        }
        if (x >= 173 && x <= 307) {
            rsd_ha_call_service("cover", "stop_cover", c->entity_id);
            if (beep_on) rsd_beep();
            return 2;
        }
        if (x >= 322 && x <= 456) {
            rsd_ha_call_service("cover", "close_cover", c->entity_id);
            c->position = 0;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 3. 风扇 Fan ======================== */

void rsd_render_fan(rsd_canvas *cv, const struct tm *t,
                    const rsd_state *st, const rsd_palette *p)
{
    char title[48];
    const rsd_fan *fn = (st->fan_count > 0) ? &st->fans[st->fan_idx % st->fan_count] : NULL;
    int on = fn ? fn->is_on : 0;
    int pct = fn ? fn->percentage : 0;

    gfx_clear(cv, p->bg);
    if (fn && st->fan_count > 1)
        snprintf(title, sizeof(title), "%.12s %d/%d", fn->label, st->fan_idx + 1, st->fan_count);
    else if (fn)
        snprintf(title, sizeof(title), "%.16s", fn->label);
    else
        snprintf(title, sizeof(title), "FAN");
    draw_header(cv, title, t, p);

    /* 主风扇卡片 (y=58..336) */
    card_box(cv, 24.0f, 58.0f, 432.0f, 276.0f, 40.0f, p);

    /* 左侧 3 叶矢量风扇动画 */
    {
        float cx = 132.0f, cy = 166.0f;
        float base_a = on ? (float)t->tm_sec * 0.9f : 0.3f;
        gfx_fill_circle(cv, cx, cy, 74.0f, p->bg, 255);
        gfx_stroke_circle(cv, cx, cy, 74.0f, 2.0f, on ? p->cool : p->border, 220);
        for (int i = 0; i < 3; i++) {
            float a = base_a + (float)i * (float)(2.0 * M_PI / 3.0);
            gfx_capsule(cv, cx + cosf(a) * 14.0f, cy + sinf(a) * 14.0f,
                        cx + cosf(a) * 52.0f, cy + sinf(a) * 52.0f,
                        13.0f, on ? p->cool : p->muted, 230);
        }
        gfx_fill_circle(cv, cx, cy, 13.0f, p->primary, 250);
    }

    /* 右侧风速百分比 */
    {
        char sbuf[16];
        if (on) snprintf(sbuf, sizeof(sbuf), "%d", pct);
        else snprintf(sbuf, sizeof(sbuf), "0");
        gfx_draw_big_string(cv, sbuf, 326.0f, 114.0f, 46.0f, 88.0f, 7.5f, 8.0f,
                            on ? p->primary : p->secondary);
        gfx_draw_text_center(cv, 326, 214, on ? "SPEED %" : "STANDBY", 2,
                             on ? p->cool : p->muted, 240);
    }

    /* 底部风速滑条 (x=54..426, y=286) */
    {
        float sx = 54.0f, sy = 286.0f, sw = 372.0f;
        float fill = sw * (float)pct / 100.0f;
        gfx_capsule(cv, sx, sy, sx + sw, sy, 12.0f, p->bg, 255);
        if (fill > 8.0f)
            gfx_capsule(cv, sx, sy, sx + fill, sy, 12.0f, on ? p->cool : p->muted, 240);
        gfx_fill_circle(cv, sx + fill, sy, 15.0f, p->primary, 255);
    }

    /* 底部三键：POWER / OSC / NEXT (y=354..448) */
    {
        gfx_fill_rrect(cv, 24.0f, 354.0f, 134.0f, 94.0f, 28.0f,
                       on ? p->ok : p->card, on ? 235 : 255);
        gfx_stroke_rrect(cv, 24.0f, 354.0f, 134.0f, 94.0f, 28.0f, 1.5f,
                         on ? p->ok : p->border, 220);
        gfx_draw_text_center(cv, 91, 394, on ? "ON" : "OFF", 2,
                             on ? p->bg : p->secondary, 255);

        int osc = fn ? fn->oscillating : 0;
        gfx_fill_rrect(cv, 173.0f, 354.0f, 134.0f, 94.0f, 28.0f,
                       osc ? p->accent : p->card, osc ? 235 : 255);
        gfx_stroke_rrect(cv, 173.0f, 354.0f, 134.0f, 94.0f, 28.0f, 1.5f,
                         osc ? p->accent : p->border, 220);
        gfx_draw_text_center(cv, 240, 394, "OSC", 2,
                             osc ? p->bg : p->secondary, 255);

        card_box(cv, 322.0f, 354.0f, 134.0f, 94.0f, 28.0f, p);
        gfx_draw_text_center(cv, 389, 394, "NEXT", 2, p->primary, 240);
    }
}

int rsd_tap_fan(int x, int y, rsd_state *st, int beep_on)
{
    if (st->fan_count <= 0) return 0;
    rsd_fan *fn = &st->fans[st->fan_idx % st->fan_count];
    char body[192];

    /* 风速滑条 (y=254..324) */
    if (y >= 254 && y <= 324 && x >= 36 && x <= 444) {
        int pct = (x - 54) * 100 / 372;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        fn->percentage = pct;
        fn->is_on = (pct > 0) ? 1 : 0;
        snprintf(body, sizeof(body),
                 "{\"entity_id\":\"%s\",\"percentage\":%d}", fn->entity_id, pct);
        rsd_ha_call_service_json("fan", "set_percentage", body);
        if (beep_on) rsd_beep();
        return 2;
    }

    if (y >= 350 && y <= 452) {
        if (x >= 24 && x <= 158) {
            rsd_ha_call_service("fan", "toggle", fn->entity_id);
            fn->is_on = !fn->is_on;
            if (fn->is_on && fn->percentage == 0) fn->percentage = 50;
            if (beep_on) rsd_beep();
            return 2;
        }
        if (x >= 173 && x <= 307) {
            fn->oscillating = !fn->oscillating;
            snprintf(body, sizeof(body),
                     "{\"entity_id\":\"%s\",\"oscillating\":%s}",
                     fn->entity_id, fn->oscillating ? "true" : "false");
            rsd_ha_call_service_json("fan", "oscillate", body);
            if (beep_on) rsd_beep();
            return 2;
        }
        if (x >= 322 && x <= 456 && st->fan_count > 1) {
            st->fan_idx = (st->fan_idx + 1) % st->fan_count;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}

/* ======================== 4. 除湿/加湿 Humidifier ======================== */

void rsd_render_humidifier(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p)
{
    const rsd_humidifier *hm = &st->hum;
    int on = hm->is_on;

    gfx_clear(cv, p->bg);
    draw_header(cv, hm->label[0] ? hm->label : "DEHUMIDIFIER", t, p);

    /* 主除湿卡片 (y=58..336) */
    card_box(cv, 24.0f, 58.0f, 432.0f, 276.0f, 40.0f, p);
    if (on)
        gfx_stroke_rrect(cv, 24.0f, 58.0f, 432.0f, 276.0f, 40.0f, 2.0f, p->cool, 160);

    {
        char sub[64];
        if (hm->valid && hm->current_hum >= 0)
            snprintf(sub, sizeof(sub), "CURRENT %d%%  |  %s", hm->current_hum, hm->mode);
        else if (hm->valid)
            snprintf(sub, sizeof(sub), "TARGET HUMIDITY  |  %s", hm->mode);
        else
            snprintf(sub, sizeof(sub), "NO HA HUMIDIFIER ENTITY");
        gfx_draw_text_center(cv, 240, 82, sub, 2, on ? p->cool : p->secondary, 240);
    }

    /* 目标湿度大数字 */
    {
        char hbuf[16];
        snprintf(hbuf, sizeof(hbuf), "%d", hm->target_hum);
        gfx_draw_big_string(cv, hbuf, 230.0f, 134.0f, 62.0f, 114.0f, 9.5f, 12.0f,
                            on ? p->primary : p->secondary);
        gfx_draw_text(cv, 308, 224, "%", 3, on ? p->cool : p->muted, 240);
    }

    /* 左右圆形 - / + 按钮 */
    gfx_fill_circle(cv, 76.0f, 196.0f, 36.0f, p->bg, 240);
    gfx_stroke_circle(cv, 76.0f, 196.0f, 36.0f, 1.8f, p->border, 220);
    gfx_capsule(cv, 62.0f, 196.0f, 90.0f, 196.0f, 3.2f, p->primary, 245);

    gfx_fill_circle(cv, 404.0f, 196.0f, 36.0f, p->bg, 240);
    gfx_stroke_circle(cv, 404.0f, 196.0f, 36.0f, 1.8f, p->border, 220);
    gfx_capsule(cv, 390.0f, 196.0f, 418.0f, 196.0f, 3.2f, p->primary, 245);
    gfx_capsule(cv, 404.0f, 182.0f, 404.0f, 210.0f, 3.2f, p->primary, 245);

    /* 底部湿度进度条 (30%..80%) */
    {
        float bx = 76.0f, by = 294.0f, bw = 328.0f;
        float frac = (float)(hm->target_hum - 30) / 50.0f;
        if (frac < 0.0f) frac = 0.0f;
        if (frac > 1.0f) frac = 1.0f;
        gfx_capsule(cv, bx, by, bx + bw, by, 5.0f, p->bg, 255);
        gfx_capsule(cv, bx, by, bx + bw * frac, by, 5.0f, on ? p->cool : p->muted, 235);
    }

    /* 底部双键：POWER / MODE (y=354..448) */
    gfx_fill_rrect(cv, 24.0f, 354.0f, 208.0f, 94.0f, 28.0f,
                   on ? p->ok : p->card, on ? 235 : 255);
    gfx_stroke_rrect(cv, 24.0f, 354.0f, 208.0f, 94.0f, 28.0f, 1.5f,
                     on ? p->ok : p->border, 220);
    gfx_draw_text_center(cv, 128, 394, on ? "POWER ON" : "POWER OFF", 2,
                         on ? p->bg : p->secondary, 255);

    card_box(cv, 248.0f, 354.0f, 208.0f, 94.0f, 28.0f, p);
    gfx_draw_text_center(cv, 352, 394, hm->mode[0] ? hm->mode : "AUTO", 2, p->cool, 245);
}

int rsd_tap_humidifier(int x, int y, rsd_state *st, int beep_on)
{
    rsd_humidifier *hm = &st->hum;
    char body[192];

    if (y >= 145 && y <= 245) {
        int delta = 0;
        if (x >= 28 && x <= 124) delta = -5;
        else if (x >= 356 && x <= 452) delta = +5;
        if (delta != 0) {
            hm->target_hum += delta;
            if (hm->target_hum < 30) hm->target_hum = 30;
            if (hm->target_hum > 80) hm->target_hum = 80;
            if (hm->valid) {
                snprintf(body, sizeof(body),
                         "{\"entity_id\":\"%s\",\"humidity\":%d}",
                         hm->entity_id, hm->target_hum);
                rsd_ha_call_service_json("humidifier", "set_humidity", body);
            }
            if (beep_on) rsd_beep();
            return 2;
        }
    }

    if (y >= 350 && y <= 452 && x >= 24 && x <= 232) {
        hm->is_on = !hm->is_on;
        if (hm->valid)
            rsd_ha_call_service("humidifier", "toggle", hm->entity_id);
        if (beep_on) rsd_beep();
        return 2;
    }
    return 0;
}

/* ======================== 5. 场景 / 脚本 Scenes ======================== */

void rsd_render_scenes(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p)
{
    const float M = 20.0f, G = 16.0f, S = 212.0f;
    float xs[2] = { M, M + S + G };
    float ys[2] = { 64.0f, 64.0f + 188.0f + G };

    gfx_clear(cv, p->bg);
    draw_header(cv, "SCENES", t, p);

    for (int i = 0; i < 4; i++) {
        float x = xs[i % 2], y = ys[i / 2], w = S, h = 188.0f;
        if (i < st->scene_count) {
            const rsd_ha_tile *sc = &st->scenes[i];
            int flash = (st->scene_flash_idx == i);
            gfx_fill_rrect(cv, x, y, w, h, 34.0f, flash ? p->accent : p->card, flash ? 240 : 255);
            gfx_stroke_rrect(cv, x, y, w, h, 34.0f, 1.6f, flash ? p->accent : p->border, 220);

            /* 场景闪光星芒圆标 */
            gfx_fill_circle(cv, x + 46.0f, y + 48.0f, 20.0f, p->bg, flash ? 55 : 225);
            gfx_fill_circle(cv, x + 46.0f, y + 48.0f, 8.0f, flash ? p->bg : p->accent, 250);

            gfx_draw_text(cv, (int)x + 78, (int)y + 41,
                          strcmp(sc->domain, "scene") == 0 ? "SCENE" : "SCRIPT",
                          2, flash ? p->bg : p->secondary, 230);

            char name[14];
            snprintf(name, sizeof(name), "%.12s", sc->label);
            gfx_draw_text(cv, (int)x + 24, (int)y + 102, name, 2,
                          flash ? p->bg : p->primary, 255);

            gfx_draw_text(cv, (int)x + 24, (int)y + 142,
                          flash ? "TRIGGERED" : "TAP TO RUN", 2,
                          flash ? p->bg : p->accent, 235);
        } else {
            card_box(cv, x, y, w, h, 34.0f, p);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.5f - 7),
                                 "EMPTY", 2, p->muted, 180);
        }
    }
}

int rsd_tap_scenes(int x, int y, rsd_state *st, int beep_on)
{
    int xs[2] = { 20, 248 }, ys[2] = { 64, 268 };
    for (int i = 0; i < st->scene_count && i < 4; i++) {
        int tx = xs[i % 2], ty = ys[i / 2];
        if (x >= tx && x <= tx + 212 && y >= ty && y <= ty + 188) {
            const rsd_ha_tile *sc = &st->scenes[i];
            rsd_ha_call_service(sc->domain, "turn_on", sc->entity_id);
            st->scene_flash_idx = i;
            if (beep_on) rsd_beep();
            return 2;
        }
    }
    return 0;
}
