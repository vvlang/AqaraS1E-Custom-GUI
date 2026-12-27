#include "rsd_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void scard(rsd_canvas *cv, float x, float y, float w, float h,
                  float r, const rsd_palette *p)
{
    gfx_fill_rrect(cv, x, y, w, h, r, p->card, 255);
    gfx_stroke_rrect(cv, x, y, w, h, r, 1.4f, p->border, 220);
}

static void draw_top_bar(rsd_canvas *cv, const char *title, const struct tm *t,
                         const rsd_palette *p)
{
    char tbuf[12];
    /* 左上 BACK 胶囊 */
    gfx_fill_rrect(cv, 18.0f, 14.0f, 88.0f, 34.0f, 17.0f, p->card, 255);
    gfx_stroke_rrect(cv, 18.0f, 14.0f, 88.0f, 34.0f, 17.0f, 1.3f, p->border, 220);
    gfx_draw_text_center(cv, 62, 24, "BACK", 2, p->primary, 245);

    gfx_draw_text_center(cv, 244, 24, title, 2, p->primary, 245);

    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", t->tm_hour, t->tm_min);
    gfx_draw_text(cv, 398, 24, tbuf, 2, p->secondary, 220);
}

/* 4x2 设置网格单元格（带圆角彩色图标徽章 + 主标题 + 状态副标题） */
static void draw_grid_tile(rsd_canvas *cv, int idx, const char *title,
                           const char *sub, const char *glyph,
                           rsd_rgb badge_col, const rsd_palette *p)
{
    int col = idx % 2, row = idx / 2;
    float x = 18.0f + (float)col * 228.0f;
    float y = 62.0f + (float)row * 102.0f;
    float w = 216.0f, h = 90.0f;

    scard(cv, x, y, w, h, 24.0f, p);

    /* 左侧彩色圆角图标徽章 */
    gfx_fill_rrect(cv, x + 14.0f, y + 21.0f, 48.0f, 48.0f, 14.0f, badge_col, 225);
    gfx_draw_text_center(cv, (int)(x + 38.0f), (int)(y + 38.0f), glyph, 2, p->bg, 255);

    /* 右侧主标题 + 状态值 */
    gfx_draw_text(cv, (int)x + 74, (int)y + 23, title, 2, p->primary, 250);
    gfx_draw_text(cv, (int)x + 74, (int)y + 52, sub, 2, badge_col, 235);
}

static void render_grid(rsd_canvas *cv, const struct tm *t,
                        const rsd_state *st, const rsd_set_ctx *ctx,
                        int default_view, int theme, int beep_on,
                        const rsd_palette *p)
{
    char sub[24];
    draw_top_bar(cv, "SETTINGS", t, p);

    /* 0: HomeKit */
    draw_grid_tile(cv, 0, "HOMEKIT",
                   st->hk_paired ? "PAIRED >" : (st->hk_running ? "READY >" : "OFF >"),
                   "HK", p->alert, p);

    /* 1: Cloud Mode (Aqara AIOT / Mijia MIOT) */
    draw_grid_tile(cv, 1, "CLOUD",
                   strcmp(st->cloud_mode, "aiot") == 0 ? "AQARA AIOT" : "MIJIA MIOT",
                   "CL", p->cool, p);

    /* 2: Wi-Fi & Network */
    snprintf(sub, sizeof(sub), "%.10s >", st->wifi_ssid[0] ? st->wifi_ssid : "WIFI");
    draw_grid_tile(cv, 2, "WIFI NET", sub, "WF", p->ok, p);

    /* 3: Home Assistant */
    draw_grid_tile(cv, 3, "HA SYNC",
                   st->ha_host[0] ? "ONLINE" : "OFFLINE",
                   "HA", p->accent, p);

    /* 4: Default Home View */
    {
        const char *vn = ctx->view_name_fn ? ctx->view_name_fn(default_view) : "WORLD";
        draw_grid_tile(cv, 4, "HOME VIEW", vn, "UI", p->accent, p);
    }

    /* 5: Night Mode */
    draw_grid_tile(cv, 5, "NIGHT RED",
                   theme == 2 ? "22-07 AUTO" : (theme == 1 ? "ALWAYS ON" : "CLASSIC"),
                   "NM", p->alert, p);

    /* 6: Touch Sound */
    draw_grid_tile(cv, 6, "SOUND",
                   beep_on ? "BEEP ON" : "MUTED",
                   "BP", p->ok, p);

    /* 7: Power / Sleep / Reboot */
    draw_grid_tile(cv, 7, "POWER", "SLEEP/RBT >", "PW", p->secondary, p);
}

static void render_homekit_sub(rsd_canvas *cv, const struct tm *t,
                               const rsd_state *st, const rsd_set_ctx *ctx,
                               const rsd_palette *p)
{
    draw_top_bar(cv, "HOMEKIT", t, p);

    scard(cv, 20.0f, 66.0f, 440.0f, 264.0f, 34.0f, p);
    gfx_fill_rrect(cv, 44.0f, 92.0f, 64.0f, 64.0f, 18.0f, p->alert, 230);
    gfx_draw_text_center(cv, 76, 114, "HK", 3, p->bg, 255);

    gfx_draw_text(cv, 128, 98, "APPLE HOMEKIT", 2, p->primary, 255);
    gfx_draw_text(cv, 128, 128, st->hk_paired ? "STATUS: PAIRED" : "STATUS: READY TO PAIR",
                  2, st->hk_paired ? p->ok : p->accent, 245);

    gfx_draw_text(cv, 44, 188, st->hk_running ? "DAEMON: HA_MASTER RUNNING" : "DAEMON: STOPPED",
                  2, p->secondary, 235);
    gfx_draw_text(cv, 44, 222, "STORAGE: /DATA/STORAGE/HAP", 2, p->muted, 220);
    gfx_draw_text(cv, 44, 260, "SCAN DEVICE QR IN APPLE HOME", 2, p->secondary, 220);
    gfx_draw_text(cv, 44, 290, "RESET CLEARS PAIRING KEYS", 2, p->muted, 210);

    /* 底部双击确认重置按钮 (y=354..450) */
    gfx_fill_rrect(cv, 20.0f, 354.0f, 440.0f, 96.0f, 30.0f,
                   ctx->confirm_arm ? p->alert : p->card,
                   ctx->confirm_arm ? 240 : 255);
    gfx_stroke_rrect(cv, 20.0f, 354.0f, 440.0f, 96.0f, 30.0f, 1.8f, p->alert, 230);
    gfx_draw_text_center(cv, 240, 392,
                         ctx->confirm_arm ? "TAP AGAIN TO RESET HOMEKIT" : "RESET HOMEKIT PAIRING",
                         2, ctx->confirm_arm ? p->bg : p->alert, 255);
}

static void render_network_sub(rsd_canvas *cv, const struct tm *t,
                               const rsd_state *st, const rsd_palette *p)
{
    char line[48];
    draw_top_bar(cv, "WIFI & NET", t, p);

    scard(cv, 20.0f, 66.0f, 440.0f, 264.0f, 34.0f, p);
    snprintf(line, sizeof(line), "SSID: %.20s", st->wifi_ssid[0] ? st->wifi_ssid : "DISCONNECTED");
    gfx_draw_text(cv, 44, 94, line, 2, p->primary, 255);

    snprintf(line, sizeof(line), "IP  : %.20s", st->ip_addr[0] ? st->ip_addr : "0.0.0.0");
    gfx_draw_text(cv, 44, 130, line, 2, p->ok, 250);

    snprintf(line, sizeof(line), "MAC : %.20s", st->mac_addr[0] ? st->mac_addr : "N/A");
    gfx_draw_text(cv, 44, 166, line, 2, p->secondary, 235);

    snprintf(line, sizeof(line), "HA  : %.22s", st->ha_host[0] ? st->ha_host : "NOT SET");
    gfx_draw_text(cv, 44, 202, line, 2, p->accent, 240);

    gfx_draw_text(cv, 44, 244, "WEB : HTTP://<IP>:8080/", 2, p->muted, 225);
    gfx_draw_text(cv, 44, 276, "MCP : /CGI-BIN/MCP_CGI", 2, p->muted, 225);

    /* 底部按钮：重连 Wi-Fi */
    gfx_fill_rrect(cv, 20.0f, 354.0f, 440.0f, 96.0f, 30.0f, p->accent, 235);
    gfx_draw_text_center(cv, 240, 392, "RECONNECT WIFI", 3, p->bg, 255);
}

static void render_power_sub(rsd_canvas *cv, const struct tm *t,
                             const rsd_set_ctx *ctx, const rsd_palette *p)
{
    draw_top_bar(cv, "POWER", t, p);

    /* 1. SLEEP (y=76..184) */
    scard(cv, 24.0f, 76.0f, 432.0f, 108.0f, 32.0f, p);
    gfx_draw_text_center(cv, 240, 112, "SLEEP SCREEN", 3, p->primary, 255);
    gfx_draw_text_center(cv, 240, 148, "TAP ANYWHERE TO WAKE", 2, p->muted, 220);

    /* 2. SYNC HA (y=204..312) */
    scard(cv, 24.0f, 204.0f, 432.0f, 108.0f, 32.0f, p);
    gfx_draw_text_center(cv, 240, 240, "REFRESH HA DATA", 3, p->accent, 255);
    gfx_draw_text_center(cv, 240, 276, "RELOAD ALL ENTITIES", 2, p->muted, 220);

    /* 3. REBOOT (y=332..444) */
    gfx_fill_rrect(cv, 24.0f, 332.0f, 432.0f, 112.0f, 32.0f,
                   ctx->confirm_arm ? p->alert : p->card,
                   ctx->confirm_arm ? 240 : 255);
    gfx_stroke_rrect(cv, 24.0f, 332.0f, 432.0f, 112.0f, 32.0f, 1.8f, p->alert, 230);
    gfx_draw_text_center(cv, 240, 370,
                         ctx->confirm_arm ? "CONFIRM REBOOT" : "REBOOT S1E",
                         3, ctx->confirm_arm ? p->bg : p->alert, 255);
    gfx_draw_text_center(cv, 240, 408,
                         ctx->confirm_arm ? "TAP AGAIN NOW" : "SAFE SYSTEM RESTART",
                         2, ctx->confirm_arm ? p->bg : p->muted, 220);
}

void rsd_render_settings_suite(rsd_canvas *cv, const struct tm *t,
                               const rsd_state *st, const rsd_set_ctx *ctx,
                               int default_view, int theme, int beep_on,
                               const rsd_palette *p)
{
    gfx_clear(cv, p->bg);
    switch (ctx->subpage) {
    case SET_SUB_HOMEKIT: render_homekit_sub(cv, t, st, ctx, p); break;
    case SET_SUB_NETWORK: render_network_sub(cv, t, st, p);      break;
    case SET_SUB_POWER:   render_power_sub(cv, t, ctx, p);       break;
    default:              render_grid(cv, t, st, ctx, default_view, theme, beep_on, p); break;
    }
}

int rsd_tap_settings_suite(int x, int y, rsd_state *st, rsd_set_ctx *ctx,
                           int *default_view, int *theme, int *beep_on)
{
    /* 左上角 BACK 按钮 (10..118, 8..54) */
    if (x >= 10 && x <= 118 && y >= 8 && y <= 54) {
        ctx->confirm_arm = 0;
        if (*beep_on) rsd_beep();
        if (ctx->subpage != SET_SUB_GRID) {
            ctx->subpage = SET_SUB_GRID;
            return 2;
        }
        return 4; /* 返回控制中心 */
    }

    if (ctx->subpage == SET_SUB_GRID) {
        for (int idx = 0; idx < 8; idx++) {
            int col = idx % 2, row = idx / 2;
            int tx = 18 + col * 228;
            int ty = 62 + row * 102;
            if (x >= tx && x <= tx + 216 && y >= ty && y <= ty + 90) {
                ctx->confirm_arm = 0;
                switch (idx) {
                case 0: /* HOMEKIT */
                    ctx->subpage = SET_SUB_HOMEKIT;
                    if (*beep_on) rsd_beep();
                    return 2;
                case 1: /* CLOUD MODE */
                    {
                        const char *next = (strcmp(st->cloud_mode, "aiot") == 0) ? "miot" : "aiot";
                        rsd_set_cloud_mode(next);
                        snprintf(st->cloud_mode, sizeof(st->cloud_mode), "%s", next);
                        if (*beep_on) rsd_beep();
                        return 2;
                    }
                case 2: /* WIFI & NET */
                    ctx->subpage = SET_SUB_NETWORK;
                    if (*beep_on) rsd_beep();
                    return 2;
                case 3: /* HOME ASSISTANT REFRESH */
                    if (*beep_on) rsd_beep();
                    return 5;
                case 4: /* HOME VIEW */
                    *default_view = (*default_view + 1) % (ctx->main_view_cnt > 0 ? ctx->main_view_cnt : 1);
                    if (*beep_on) rsd_beep();
                    return 2;
                case 5: /* NIGHT MODE */
                    *theme = (*theme + 1) % 3;
                    if (*beep_on) rsd_beep();
                    return 2;
                case 6: /* TOUCH SOUND */
                    *beep_on = !(*beep_on);
                    if (*beep_on) rsd_beep();
                    return 2;
                case 7: /* POWER */
                    ctx->subpage = SET_SUB_POWER;
                    if (*beep_on) rsd_beep();
                    return 2;
                }
            }
        }
        return 0;
    }

    if (ctx->subpage == SET_SUB_HOMEKIT) {
        if (x >= 20 && x <= 460 && y >= 354 && y <= 450) {
            if (ctx->confirm_arm) {
                ctx->confirm_arm = 0;
                rsd_homekit_reset();
                st->hk_paired = 0;
                rsd_beep();
                return 2;
            }
            ctx->confirm_arm = 1;
            if (*beep_on) rsd_beep();
            return 2;
        }
        ctx->confirm_arm = 0;
        return 2;
    }

    if (ctx->subpage == SET_SUB_NETWORK) {
        if (x >= 20 && x <= 460 && y >= 354 && y <= 450) {
            rsd_wifi_reconnect();
            if (*beep_on) rsd_beep();
            return 5;
        }
        return 0;
    }

    if (ctx->subpage == SET_SUB_POWER) {
        if (x >= 24 && x <= 456 && y >= 76 && y <= 184) {
            ctx->confirm_arm = 0;
            if (*beep_on) rsd_beep();
            return 1; /* SLEEP */
        }
        if (x >= 24 && x <= 456 && y >= 204 && y <= 312) {
            ctx->confirm_arm = 0;
            if (*beep_on) rsd_beep();
            return 5; /* REFRESH HA */
        }
        if (x >= 24 && x <= 456 && y >= 332 && y <= 444) {
            if (ctx->confirm_arm) {
                rsd_beep();
                sync();
                execl("/sbin/reboot", "reboot", (char *)NULL);
                (void)system("reboot");
            }
            ctx->confirm_arm = 1;
            if (*beep_on) rsd_beep();
            return 2;
        }
        ctx->confirm_arm = 0;
        return 2;
    }

    return 0;
}
