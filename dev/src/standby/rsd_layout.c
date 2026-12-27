#include "rsd_layout.h"
#include "s1e_conf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

/* 跳过一个完整的 JSON 值（支持嵌套对象/数组/转义字符串） */
static const char *skip_val(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') {
        p++;
        while (*p) {
            if (*p == '\\' && p[1]) { p += 2; continue; }
            if (*p == '"') return p + 1;
            p++;
        }
        return p;
    }
    if (*p == '{' || *p == '[') {
        char o = *p, c = (o == '{') ? '}' : ']';
        int depth = 0;
        while (*p) {
            if (*p == '"') { p = skip_val(p); continue; }
            if (*p == o) depth++;
            else if (*p == c) { depth--; if (depth == 0) return p + 1; }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        p++;
    return p;
}

static const char *obj_find(const char *obj, const char *key)
{
    const char *p = skip_ws(obj);
    size_t kl = strlen(key);
    if (*p != '{') return NULL;
    p++;
    for (;;) {
        p = skip_ws(p);
        if (*p == '}' || *p == '\0') return NULL;
        if (*p == ',') { p++; continue; }
        if (*p != '"') return NULL;
        const char *ks = p + 1;
        const char *ke = skip_val(p);
        if (ke <= ks) return NULL;
        size_t cur_l = (size_t)((ke - 1) - ks);
        p = skip_ws(ke);
        if (*p != ':') return NULL;
        p = skip_ws(p + 1);
        if (cur_l == kl && memcmp(ks, key, kl) == 0) return p;
        p = skip_val(p);
    }
}

static int obj_get_str(const char *obj, const char *key, char *out, size_t cap)
{
    const char *v = obj_find(obj, key);
    if (!v || *v != '"' || cap == 0) return -1;
    v++;
    size_t o = 0;
    while (*v && *v != '"') {
        if (*v == '\\' && v[1]) { v++; }
        if (o + 1 < cap) out[o++] = *v;
        v++;
    }
    out[o] = '\0';
    return 0;
}

static int obj_get_int(const char *obj, const char *key, int def)
{
    const char *v = obj_find(obj, key);
    if (!v) return def;
    char *end = NULL;
    long n = strtol(v, &end, 10);
    return (end == v) ? def : (int)n;
}

static int obj_get_bool(const char *obj, const char *key, int def)
{
    const char *v = obj_find(obj, key);
    if (!v) return def;
    if (strncmp(v, "true", 4) == 0) return 1;
    if (strncmp(v, "false", 5) == 0) return 0;
    return def;
}

static void parse_layout_json(rsd_layout *ly, const char *json)
{
    const char *scrs = obj_find(json, "screens");
    ly->screen_count = 0;
    if (!scrs || *scrs != '[') return;

    const char *p = scrs + 1;
    while (*p && ly->screen_count < RSD_MAX_SCREENS) {
        p = skip_ws(p);
        if (*p == ']') break;
        if (*p == ',') { p++; continue; }
        if (*p != '{') break;

        rsd_screen *sc = &ly->screens[ly->screen_count];
        memset(sc, 0, sizeof(*sc));
        sc->cols = 3;
        sc->rows = 3;
        obj_get_str(p, "name", sc->name, sizeof(sc->name));
        if (!sc->name[0]) snprintf(sc->name, sizeof(sc->name), "屏幕%d", ly->screen_count + 1);

        const char *grid = obj_find(p, "grid");
        if (grid && *grid == '{') {
            sc->cols = obj_get_int(grid, "cols", 3);
            sc->rows = obj_get_int(grid, "rows", 3);
            if (sc->cols < 1 || sc->cols > 4) sc->cols = 3;
            if (sc->rows < 1 || sc->rows > 4) sc->rows = 3;
        }

        const char *comps = obj_find(p, "components");
        if (comps && *comps == '[') {
            const char *cp = comps + 1;
            while (*cp && sc->comp_count < RSD_MAX_COMPS) {
                cp = skip_ws(cp);
                if (*cp == ']') break;
                if (*cp == ',') { cp++; continue; }
                if (*cp != '{') break;

                if (obj_get_bool(cp, "enabled", 1)) {
                    char type[24] = "", dom[24] = "", eid[64] = "", nm[36] = "";
                    obj_get_str(cp, "type", type, sizeof(type));
                    obj_get_str(cp, "domain", dom, sizeof(dom));
                    obj_get_str(cp, "entity_id", eid, sizeof(eid));
                    obj_get_str(cp, "name", nm, sizeof(nm));

                    rsd_comp *c = &sc->comps[sc->comp_count];
                    memset(c, 0, sizeof(*c));
                    c->col = obj_get_int(cp, "col", 0);
                    c->row = obj_get_int(cp, "row", 0);
                    c->w   = obj_get_int(cp, "w", 1);
                    c->h   = obj_get_int(cp, "h", 1);
                    if (c->w < 1) c->w = 1;
                    if (c->h < 1) c->h = 1;
                    c->relay_idx = obj_get_int(cp, "relay_idx", 1);
                    snprintf(c->entity_id, sizeof(c->entity_id), "%s", eid);
                    snprintf(c->name, sizeof(c->name), "%s", nm);

                    if (strcmp(type, "clock") == 0) {
                        c->kind = COMP_CLOCK;
                    } else if (strcmp(type, "weather") == 0) {
                        c->kind = COMP_WEATHER;
                    } else if (strcmp(dom, "relay") == 0 || !eid[0]) {
                        c->kind = COMP_RELAY;
                        snprintf(c->domain, sizeof(c->domain), "relay");
                        if (!c->name[0])
                            snprintf(c->name, sizeof(c->name), "开关 %d", c->relay_idx);
                    } else {
                        c->kind = COMP_ENTITY;
                        const char *dot = strchr(eid, '.');
                        if (dot && (size_t)(dot - eid) < sizeof(c->domain)) {
                            memcpy(c->domain, eid, (size_t)(dot - eid));
                            c->domain[dot - eid] = '\0';
                        } else {
                            snprintf(c->domain, sizeof(c->domain), "%.15s", dom[0] ? dom : "switch");
                        }
                        if (!c->name[0])
                            snprintf(c->name, sizeof(c->name), "%.16s", dot ? dot + 1 : eid);
                    }
                    sc->comp_count++;
                }
                cp = skip_val(cp);
            }
        }

        if (sc->comp_count > 0)
            ly->screen_count++;
        p = skip_val(p);
    }
}

int rsd_layout_reload_if_changed(rsd_layout *ly, const char *path)
{
    static char buf[64 * 1024];
    const char *p = path ? path : RSD_LAYOUT_PATH;
    struct stat st;
    FILE *f;
    size_t n;

    if (stat(p, &st) != 0)
        return 0;
    if (st.st_mtime == ly->mtime && ly->screen_count > 0)
        return 0;

    f = fopen(p, "r");
    if (!f) return 0;
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    ly->mtime = st.st_mtime;
    parse_layout_json(ly, buf);
    fprintf(stderr, "[layout] 已加载 %s（共 %d 屏）\n", p, ly->screen_count);
    return 1;
}

void rsd_layout_sync_ha_states(rsd_layout *ly, const char *states_json)
{
    if (!ly || !states_json || !*states_json) return;
    for (int s = 0; s < ly->screen_count; s++) {
        rsd_screen *sc = &ly->screens[s];
        for (int i = 0; i < sc->comp_count; i++) {
            rsd_comp *c = &sc->comps[i];
            if (c->kind != COMP_ENTITY || !c->entity_id[0]) continue;
            char pat[80];
            snprintf(pat, sizeof(pat), "\"%s\"", c->entity_id);
            const char *hit = strstr(states_json, pat);
            if (hit) {
                char sv[24] = "";
                if (s1e_json_get_string(hit, "state", sv, sizeof(sv)) == 0) {
                    c->is_on = (strcmp(sv, "on") == 0 ||
                                strcmp(sv, "open") == 0 ||
                                strcmp(sv, "cool") == 0 ||
                                strcmp(sv, "heat") == 0 ||
                                strcmp(sv, "playing") == 0) ? 1 : 0;
                }
            }
        }
    }
}

/* 计算网格单元在 480x480 画布上的坐标 */
static void cell_rect(const rsd_screen *sc, const rsd_comp *c,
                      float *ox, float *oy, float *ow, float *oh)
{
    const float M = 18.0f, TOP = 46.0f, G = 12.0f;
    float usable_w = (float)RSD_W - M * 2.0f - G * (float)(sc->cols - 1);
    float usable_h = (float)RSD_H - TOP - M - G * (float)(sc->rows - 1);
    float cw = usable_w / (float)sc->cols;
    float ch = usable_h / (float)sc->rows;

    *ox = M + (float)c->col * (cw + G);
    *oy = TOP + (float)c->row * (ch + G);
    *ow = cw * (float)c->w + G * (float)(c->w - 1);
    *oh = ch * (float)c->h + G * (float)(c->h - 1);
}

static const char *domain_zh(const char *d)
{
    if (strcmp(d, "light") == 0)      return "灯光";
    if (strcmp(d, "switch") == 0)     return "开关";
    if (strcmp(d, "fan") == 0)        return "风扇";
    if (strcmp(d, "cover") == 0)      return "窗帘";
    if (strcmp(d, "climate") == 0)    return "空调";
    if (strcmp(d, "humidifier") == 0) return "除湿";
    if (strcmp(d, "scene") == 0)      return "场景";
    if (strcmp(d, "script") == 0)     return "脚本";
    return "设备";
}

/* 自适应字号 + UTF-8 像素宽度截断，避免长名称溢出网格卡片 */
static void fit_label(const char *src, char *out, size_t out_sz,
                      int max_px, int *out_scale)
{
    if (!src || !*src || out_sz == 0) {
        if (out_sz > 0) out[0] = '\0';
        *out_scale = 2;
        return;
    }
    if (gfx_text_width(src, 2) <= max_px) {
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
    /* 逐 UTF-8 字符累加，留出省略号 "…" 的宽度 */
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

void rsd_render_layout_screen(rsd_canvas *cv, const rsd_layout *ly, int scr_idx,
                              const struct tm *t, const rsd_state *st,
                              const rsd_palette *p)
{
    if (scr_idx < 0 || scr_idx >= ly->screen_count) return;
    const rsd_screen *sc = &ly->screens[scr_idx];

    gfx_clear(cv, p->bg);

    /* 顶部极简标题栏 */
    {
        char hdr[48];
        snprintf(hdr, sizeof(hdr), "%s  %02d:%02d", sc->name, t->tm_hour, t->tm_min);
        gfx_draw_text_center(cv, 240, 14, hdr, 2, p->secondary, 225);
    }

    for (int i = 0; i < sc->comp_count; i++) {
        const rsd_comp *c = &sc->comps[i];
        float x, y, w, h;
        cell_rect(sc, c, &x, &y, &w, &h);
        float r = (w < 160.0f || h < 140.0f) ? 26.0f : 32.0f;

        if (c->kind == COMP_CLOCK) {
            char hm[16], dt[24];
            gfx_fill_rrect(cv, x, y, w, h, r, p->card, 255);
            gfx_stroke_rrect(cv, x, y, w, h, r, 1.5f, p->border, 220);
            snprintf(hm, sizeof(hm), "%02d:%02d", t->tm_hour, t->tm_min);
            gfx_draw_big_string(cv, hm, x + w * 0.5f, y + h * 0.16f,
                                w > 220.0f ? 42.0f : 26.0f,
                                h * 0.46f, 6.2f, 8.0f, p->primary);
            snprintf(dt, sizeof(dt), "%d月%d日", t->tm_mon + 1, t->tm_mday);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h - 30.0f),
                                 dt, 2, p->accent, 235);
        } else if (c->kind == COMP_WEATHER) {
            gfx_fill_rrect(cv, x, y, w, h, r, p->card, 255);
            gfx_stroke_rrect(cv, x, y, w, h, r, 1.5f, p->border, 220);
            gfx_draw_weather_icon(cv, st->weather_state,
                                  x + w * 0.5f, y + h * 0.38f,
                                  (w < h ? w : h) * 0.44f,
                                  p->primary, p->accent, p->card);
            char tb[16];
            snprintf(tb, sizeof(tb), "%d°C", st->weather_temp);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h - 32.0f),
                                 tb, 2, p->primary, 245);
        } else if (c->kind == COMP_RELAY) {
            int ridx = c->relay_idx - 1;
            int on = (ridx >= 0 && ridx < 3 && st->relays[ridx] == 1);
            gfx_fill_rrect(cv, x, y, w, h, r, on ? p->ok : p->card, on ? 230 : 255);
            gfx_stroke_rrect(cv, x, y, w, h, r, 1.6f, on ? p->ok : p->border, 220);

            /* 顶部状态圆点 */
            gfx_fill_circle(cv, x + w * 0.5f, y + h * 0.28f, 20.0f, p->bg, on ? 55 : 225);
            gfx_fill_circle(cv, x + w * 0.5f, y + h * 0.28f, 9.0f,
                            on ? p->bg : p->muted, 250);

            char lbl[64];
            int lsc = 2;
            fit_label(c->name, lbl, sizeof(lbl), (int)w - 16, &lsc);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.56f),
                                 lbl, lsc, on ? p->bg : p->primary, 255);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.74f),
                                 on ? "已开启" : "已关闭", 2,
                                 on ? p->bg : p->secondary, 235);
        } else {
            int on = c->is_on;
            rsd_rgb col = (strcmp(c->domain, "fan") == 0 || strcmp(c->domain, "climate") == 0)
                          ? p->cool : p->accent;
            gfx_fill_rrect(cv, x, y, w, h, r, on ? col : p->card, on ? 235 : 255);
            gfx_stroke_rrect(cv, x, y, w, h, r, 1.5f, on ? col : p->border, 220);

            char lbl[64];
            int lsc = 2;
            fit_label(c->name, lbl, sizeof(lbl), (int)w - 16, &lsc);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.18f),
                                 domain_zh(c->domain), 1, on ? p->bg : p->secondary, 220);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.46f),
                                 lbl, lsc, on ? p->bg : p->primary, 255);
            gfx_draw_text_center(cv, (int)(x + w * 0.5f), (int)(y + h * 0.72f),
                                 on ? "开启" : "关闭", 1, on ? p->bg : p->muted, 230);
        }
    }
}

int rsd_tap_layout_screen(int x, int y, rsd_layout *ly, int scr_idx,
                          rsd_state *st, int beep_on)
{
    if (scr_idx < 0 || scr_idx >= ly->screen_count) return 0;
    rsd_screen *sc = &ly->screens[scr_idx];

    for (int i = 0; i < sc->comp_count; i++) {
        rsd_comp *c = &sc->comps[i];
        float cx, cy, cw, ch;
        cell_rect(sc, c, &cx, &cy, &cw, &ch);
        if (x >= (int)cx && x <= (int)(cx + cw) &&
            y >= (int)cy && y <= (int)(cy + ch)) {
            if (c->kind == COMP_RELAY) {
                int ridx = c->relay_idx - 1;
                if (ridx >= 0 && ridx < 3) {
                    int next = (st->relays[ridx] == 1) ? 0 : 1;
                    if (rsd_set_relay(c->relay_idx, next) == 0) {
                        st->relays[ridx] = next;
                        if (beep_on) rsd_beep();
                        return 2;
                    }
                }
            } else if (c->kind == COMP_ENTITY && c->entity_id[0]) {
                const char *svc = (strcmp(c->domain, "scene") == 0 ||
                                   strcmp(c->domain, "script") == 0) ? "turn_on" : "toggle";
                if (rsd_ha_call_service(c->domain, svc, c->entity_id) == 0) {
                    c->is_on = !c->is_on;
                    if (beep_on) rsd_beep();
                    return 2;
                }
            }
        }
    }
    return 0;
}
