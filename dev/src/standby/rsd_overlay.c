#include "rsd_overlay.h"
#include "s1e_conf.h"
#include "rsd_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* 复用 rsd_photo.c 中已编译的 stb_image 实现 */
extern unsigned char *stbi_load(char const *filename, int *x, int *y,
                                int *comp, int req_comp);
extern void stbi_image_free(void *retval_from_stbi_load);

/* 将 JSON 字符串中的 \uXXXX（含常见汉字）解码为 UTF-8，原样保留已是 UTF-8 的字符 */
static void unescape_u_utf8(char *s)
{
    char *r = s, *w = s;
    while (*r) {
        if (r[0] == '\\' && r[1] == 'u' &&
            r[2] && r[3] && r[4] && r[5]) {
            unsigned int cp = 0;
            int ok = 1;
            for (int i = 0; i < 4; i++) {
                char c = r[2 + i];
                cp <<= 4;
                if (c >= '0' && c <= '9') cp |= (unsigned)(c - '0');
                else if (c >= 'a' && c <= 'f') cp |= (unsigned)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') cp |= (unsigned)(c - 'A' + 10);
                else { ok = 0; break; }
            }
            if (ok) {
                if (cp < 0x80u) {
                    *w++ = (char)cp;
                } else if (cp < 0x800u) {
                    *w++ = (char)(0xC0u | (cp >> 6));
                    *w++ = (char)(0x80u | (cp & 0x3Fu));
                } else {
                    *w++ = (char)(0xE0u | (cp >> 12));
                    *w++ = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                    *w++ = (char)(0x80u | (cp & 0x3Fu));
                }
                r += 6;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

static int load_notify_img(rsd_notify *nf, const char *path)
{
    int iw = 0, ih = 0, ch = 0;
    unsigned char *raw = stbi_load(path, &iw, &ih, &ch, 3);
    if (!raw || iw <= 0 || ih <= 0) {
        if (raw) stbi_image_free(raw);
        nf->has_img = 0;
        return 0;
    }
    /* 居中裁剪缩放到 NOTIFY_IMG_W x NOTIFY_IMG_H */
    float dst_ar = (float)NOTIFY_IMG_W / (float)NOTIFY_IMG_H;
    float src_ar = (float)iw / (float)ih;
    int sx0 = 0, sy0 = 0, sw = iw, sh = ih;
    if (src_ar > dst_ar) {
        sw = (int)((float)ih * dst_ar);
        sx0 = (iw - sw) / 2;
    } else {
        sh = (int)((float)iw / dst_ar);
        sy0 = (ih - sh) / 2;
    }
    for (int y = 0; y < NOTIFY_IMG_H; y++) {
        int sy = sy0 + y * sh / NOTIFY_IMG_H;
        if (sy >= ih) sy = ih - 1;
        for (int x = 0; x < NOTIFY_IMG_W; x++) {
            int sx = sx0 + x * sw / NOTIFY_IMG_W;
            if (sx >= iw) sx = iw - 1;
            const unsigned char *sp = raw + ((size_t)sy * (size_t)iw + (size_t)sx) * 3;
            uint8_t *dp = nf->img_rgb + ((size_t)y * NOTIFY_IMG_W + (size_t)x) * 3;
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
        }
    }
    stbi_image_free(raw);
    nf->has_img = 1;
    return 1;
}

int rsd_notify_poll(rsd_notify *nf, long now_ms, int beep_on)
{
    if (!nf) return 0;

    /* 1. 超时自动关闭 */
    if (nf->active && !nf->is_temp_alarm && nf->expire_ms > 0 && now_ms >= nf->expire_ms) {
        nf->active = 0;
        return 1;
    }

    /* 2. 检查高温保护告警标志 */
    struct stat asb;
    int has_alarm = (stat("/tmp/temp_alarm_active", &asb) == 0 ||
                     stat("/tmp/simulate_temp_alarm", &asb) == 0);
    if (has_alarm && !nf->is_temp_alarm) {
        nf->active = 1;
        nf->urgent = 1;
        nf->is_temp_alarm = 1;
        nf->has_img = 0;
        nf->expire_ms = 0;
        snprintf(nf->title, sizeof(nf->title), "设备高温告警");
        snprintf(nf->msg, sizeof(nf->msg), "检测到核心温度异常，请检查负载与通风");
        if (beep_on) { rsd_beep(); usleep(120000); rsd_beep(); }
        return 1;
    } else if (!has_alarm && nf->is_temp_alarm) {
        nf->is_temp_alarm = 0;
        nf->active = 0;
        return 1;
    }

    /* 3. 检查 /tmp/sys_notify.json 更新 */
    struct stat sb;
    int flag_hit = (access(RSD_NOTIFY_FLAG, F_OK) == 0);
    if (stat(RSD_NOTIFY_JSON, &sb) != 0) return 0;
    if (!flag_hit && sb.st_mtime == nf->last_mtime) return 0;

    nf->last_mtime = sb.st_mtime;
    if (flag_hit) unlink(RSD_NOTIFY_FLAG);

    FILE *f = fopen(RSD_NOTIFY_JSON, "r");
    if (!f) return 0;
    char buf[1024];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    char title[64] = "", msg[192] = "", style[24] = "";
    s1e_json_get_string(buf, "title", title, sizeof(title));
    if (s1e_json_get_string(buf, "msg", msg, sizeof(msg)) != 0)
        s1e_json_get_string(buf, "message", msg, sizeof(msg));
    s1e_json_get_string(buf, "style", style, sizeof(style));
    unescape_u_utf8(title);
    unescape_u_utf8(msg);

    if (!title[0] && !msg[0]) return 0;

    snprintf(nf->title, sizeof(nf->title), "%s", title[0] ? title : "系统通知");
    snprintf(nf->msg, sizeof(nf->msg), "%s", msg[0] ? msg : "收到新消息提醒");

    int urgent = 0;
    if (strstr(buf, "\"urgent\":true") || strstr(buf, "\"urgent\": true") ||
        strstr(buf, "\"urgent\":1") || strstr(buf, "\"urgent\": 1") ||
        strcmp(style, "urgent") == 0 || strcmp(style, "alarm") == 0) {
        urgent = 1;
    }
    int dur_s = urgent ? 25 : 12;
    const char *dp = strstr(buf, "\"duration\"");
    if (dp && (dp = strchr(dp, ':'))) {
        int v = atoi(dp + 1);
        if (v >= 3 && v <= 120) dur_s = v;
    }

    nf->urgent = urgent;
    nf->is_temp_alarm = 0;
    nf->active = 1;
    nf->expire_ms = now_ms + (long)dur_s * 1000L;

    /* 优先支持 JSON 中的 camera_entity 或 stream_url 里的 camera.xxx（直接走 HA camera_proxy 拉 JPEG/PNG） */
    nf->has_img = 0;
    {
        char cam_eid[64] = "", surl[192] = "";
        s1e_json_get_string(buf, "camera_entity", cam_eid, sizeof(cam_eid));
        if (!cam_eid[0]) {
            s1e_json_get_string(buf, "stream_url", surl, sizeof(surl));
            if (strncmp(surl, "camera.", 7) == 0) {
                snprintf(cam_eid, sizeof(cam_eid), "%s", surl);
            } else {
                const char *cp = strstr(surl, "/api/camera_proxy/");
                if (cp) {
                    cp += 18;
                    size_t l = strcspn(cp, "?&# \t\r\n");
                    if (l > 0 && l < sizeof(cam_eid)) {
                        memcpy(cam_eid, cp, l);
                        cam_eid[l] = '\0';
                    }
                }
            }
        }
        if (cam_eid[0] &&
            rsd_fetch_camera_rgb(cam_eid, nf->img_rgb, NOTIFY_IMG_W, NOTIFY_IMG_H) == 0) {
            nf->has_img = 1;
        }
    }

    /* 若未通过 HA 实体拉图，则检查 15 秒内新抓拍的 /tmp/notify_image.png */
    if (!nf->has_img) {
        struct stat isb;
        if (stat(RSD_NOTIFY_IMG, &isb) == 0 && (sb.st_mtime - isb.st_mtime) <= 15 &&
            (isb.st_mtime - sb.st_mtime) <= 15) {
            load_notify_img(nf, RSD_NOTIFY_IMG);
        }
    }

    if (beep_on) {
        rsd_beep();
        if (urgent) { usleep(120000); rsd_beep(); usleep(120000); rsd_beep(); }
    }
    fprintf(stderr, "[notify] 收到通知: %s | %s (img=%d urgent=%d)\n",
            nf->title, nf->msg, nf->has_img, nf->urgent);
    return 1;
}

int rsd_notify_watch_doorbell(rsd_notify *nf, const char *states_json,
                              long now_ms, int beep_on)
{
    static char last_mvt[48] = "";
    static int  inited = 0;

    if (!nf || !states_json || !*states_json) return 0;

    /* 查找带 motion_video_time 属性的智能猫眼实体 */
    const char *p = strstr(states_json, "\"motion_video_time\"");
    if (!p) return 0;

    /* 向前找到所属 entity_id */
    const char *scan = p;
    const char *eid_pos = NULL;
    while (scan > states_json && (p - scan) < 1500) {
        if (strncmp(scan, "\"entity_id\"", 11) == 0) {
            eid_pos = scan;
            break;
        }
        scan--;
    }
    if (!eid_pos) return 0;

    char eb[1600];
    const char *next = strstr(eid_pos + 11, "\"entity_id\"");
    size_t n = next ? (size_t)(next - eid_pos) : strlen(eid_pos);
    if (n >= sizeof(eb)) n = sizeof(eb) - 1;
    memcpy(eb, eid_pos, n);
    eb[n] = '\0';

    char eid[64] = "", mvt[48] = "", mtype[32] = "";
    s1e_json_get_string(eb, "entity_id", eid, sizeof(eid));
    s1e_json_get_string(eb, "motion_video_time", mvt, sizeof(mvt));
    s1e_json_get_string(eb, "motion_video_type", mtype, sizeof(mtype));
    if (!eid[0] || strncmp(eid, "camera.", 7) != 0 || !mvt[0]) return 0;

    if (!inited) {
        snprintf(last_mvt, sizeof(last_mvt), "%s", mvt);
        inited = 1;
        fprintf(stderr, "[doorbell] 已绑定自动监听 %s (基线时间: %s)\n", eid, last_mvt);
        return 0;
    }

    if (strcmp(mvt, last_mvt) == 0) return 0;
    snprintf(last_mvt, sizeof(last_mvt), "%s", mvt);

    snprintf(nf->title, sizeof(nf->title), "智能猫眼提醒");
    if (strcmp(mtype, "Ring") == 0 || strcmp(mtype, "Doorbell") == 0)
        snprintf(nf->msg, sizeof(nf->msg), "有人按门铃 (%s)", mvt + (strlen(mvt) > 11 ? 11 : 0));
    else if (strcmp(mtype, "Pass") == 0)
        snprintf(nf->msg, sizeof(nf->msg), "门口有人经过 (%s)", mvt + (strlen(mvt) > 11 ? 11 : 0));
    else if (strcmp(mtype, "Stay") == 0)
        snprintf(nf->msg, sizeof(nf->msg), "门口有人停留 (%s)", mvt + (strlen(mvt) > 11 ? 11 : 0));
    else
        snprintf(nf->msg, sizeof(nf->msg), "门口检测到动态 (%s)", mvt + (strlen(mvt) > 11 ? 11 : 0));

    nf->urgent = 1;
    nf->is_temp_alarm = 0;
    nf->active = 1;
    nf->expire_ms = now_ms + 15000L;
    nf->has_img = (rsd_fetch_camera_rgb(eid, nf->img_rgb, NOTIFY_IMG_W, NOTIFY_IMG_H) == 0) ? 1 : 0;

    if (beep_on) {
        rsd_beep(); usleep(120000); rsd_beep(); usleep(120000); rsd_beep();
    }
    fprintf(stderr, "[doorbell] 触发自动抓拍弹窗: %s | %s (img=%d)\n", eid, nf->msg, nf->has_img);
    return 1;
}

void rsd_notify_dismiss(rsd_notify *nf)
{
    if (!nf) return;
    if (nf->is_temp_alarm) {
        unlink("/tmp/simulate_temp_alarm");
        unlink("/tmp/temp_alarm_active");
    }
    nf->active = 0;
    nf->is_temp_alarm = 0;
}

void rsd_render_notify(rsd_canvas *cv, const rsd_notify *nf,
                       float anim_t, const rsd_palette *p)
{
    if (!nf || !nf->active) return;

    /* 半透明暗幕压暗底层画面 */
    for (int i = 0; i < RSD_W * RSD_H * 3; i++) {
        cv->buf[i] = (uint8_t)((unsigned)cv->buf[i] * 45u / 255u);
    }

    float pulse = nf->urgent ? (0.65f + 0.35f * (float)(((int)(anim_t * 4.0f)) & 1)) : 1.0f;
    rsd_rgb bcol = nf->urgent ? p->alert : p->accent;
    uint8_t balpha = (uint8_t)(235.0f * pulse);

    /* StandByRSD 主弹窗卡片 */
    gfx_fill_rrect(cv, 16.0f, 24.0f, 448.0f, 432.0f, 32.0f, p->card, 250);
    gfx_stroke_rrect(cv, 16.0f, 24.0f, 448.0f, 432.0f, 32.0f,
                     nf->urgent ? 3.0f : 1.8f, bcol, balpha);

    /* 顶部徽章 + 标题 */
    gfx_fill_rrect(cv, 36.0f, 44.0f, 84.0f, 30.0f, 15.0f, bcol, 235);
    gfx_draw_text_center(cv, 78, 52, nf->urgent ? "告警" : "通知", 1, p->bg, 255);
    gfx_draw_text(cv, 132, 48, nf->title, 2, p->primary, 255);

    int msg_y = 104;
    if (nf->has_img) {
        /* 门铃/摄像头抓拍图像（居中圆角裁切） */
        int ox = (RSD_W - NOTIFY_IMG_W) / 2;
        int oy = 92;
        for (int y = 0; y < NOTIFY_IMG_H; y++) {
            const uint8_t *sr = nf->img_rgb + (size_t)y * NOTIFY_IMG_W * 3;
            uint8_t *dr = cv->buf + ((size_t)(oy + y) * RSD_W + (size_t)ox) * 3;
            memcpy(dr, sr, NOTIFY_IMG_W * 3);
        }
        gfx_stroke_rrect(cv, (float)ox, (float)oy, (float)NOTIFY_IMG_W, (float)NOTIFY_IMG_H,
                         16.0f, 2.0f, p->border, 220);
        msg_y = 308;
    }

    /* 消息正文（自动按行折行，最多 3 行） */
    {
        const char *s = nf->msg;
        int line = 0;
        while (*s && line < (nf->has_img ? 2 : 4)) {
            char lbuf[64];
            size_t len = 0;
            const unsigned char *u = (const unsigned char *)s;
            while (*u) {
                if (*u == '\n') { u++; break; }
                size_t clen = 1;
                if ((*u & 0xE0u) == 0xC0u) clen = 2;
                else if ((*u & 0xF0u) == 0xE0u) clen = 3;
                else if ((*u & 0xF8u) == 0xF0u) clen = 4;
                if (len + clen >= sizeof(lbuf) - 1) break;
                memcpy(lbuf + len, u, clen);
                lbuf[len + clen] = '\0';
                if (gfx_text_width(lbuf, 2) > 400) {
                    lbuf[len] = '\0';
                    break;
                }
                len += clen;
                u += clen;
            }
            if (len == 0) break;
            lbuf[len] = '\0';
            gfx_draw_text_center(cv, 240, msg_y + line * 30, lbuf, 2, p->primary, 240);
            s = (const char *)u;
            line++;
        }
    }

    /* 底部「知道了」大圆角关闭按钮 */
    gfx_fill_rrect(cv, 120.0f, 382.0f, 240.0f, 54.0f, 27.0f, bcol, 235);
    gfx_draw_text_center(cv, 240, 399, "知道了", 2, p->bg, 255);
}

int rsd_tap_notify(int x, int y, rsd_notify *nf, int beep_on)
{
    if (!nf || !nf->active) return 0;
    /* 点击底部按钮或弹窗任意处关闭 */
    (void)x; (void)y;
    rsd_notify_dismiss(nf);
    if (beep_on) rsd_beep();
    return 1;
}

/* ======================== 4 位 PIN 安全密码锁 ======================== */

int rsd_pin_reload_if_changed(rsd_pin *pin)
{
    if (!pin) return 0;
    struct stat sb;
    if (stat(RSD_SYS_CFG, &sb) != 0) return 0;
    if (sb.st_mtime == pin->cfg_mtime) return 0;
    pin->cfg_mtime = sb.st_mtime;

    FILE *f = fopen(RSD_SYS_CFG, "r");
    if (!f) return 0;
    char buf[1024];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    int en = 0;
    const char *p = strstr(buf, "\"pin_enabled\"");
    if (p && (p = strchr(p, ':'))) en = atoi(p + 1) ? 1 : 0;

    char code[16] = "1234";
    s1e_json_get_string(buf, "pin_code", code, sizeof(code));
    if (strlen(code) != 4) snprintf(code, sizeof(code), "1234");

    pin->enabled = en;
    snprintf(pin->code, sizeof(pin->code), "%.4s", code);
    return 1;
}

void rsd_pin_reset_input(rsd_pin *pin)
{
    if (!pin) return;
    pin->entered[0] = '\0';
    pin->len = 0;
    pin->err_flash = 0;
}

static const char *PIN_KEYS[12] = {
    "1", "2", "3",
    "4", "5", "6",
    "7", "8", "9",
    "取消", "0", "退格"
};

void rsd_render_pin(rsd_canvas *cv, const rsd_pin *pin, const rsd_palette *p)
{
    gfx_clear(cv, p->bg);

    gfx_draw_text_center(cv, 240, 26,
                         pin->err_flash ? "密码错误，请重试" : "请输入 4 位访问密码",
                         2, pin->err_flash ? p->alert : p->primary, 255);

    /* 4 位圆点指示器 */
    for (int i = 0; i < 4; i++) {
        float cx = 165.0f + (float)i * 50.0f;
        float cy = 76.0f;
        if (i < pin->len) {
            gfx_fill_circle(cv, cx, cy, 9.0f, p->accent, 255);
        } else {
            gfx_stroke_circle(cv, cx, cy, 9.0f, 2.0f, p->border, 230);
        }
    }

    /* 3x4 StandByRSD 大圆角数字键盘 */
    const float W = 128.0f, H = 74.0f, GX = 14.0f, GY = 12.0f;
    const float X0 = 34.0f, Y0 = 116.0f;

    for (int i = 0; i < 12; i++) {
        int col = i % 3;
        int row = i / 3;
        float x = X0 + (float)col * (W + GX);
        float y = Y0 + (float)row * (H + GY);
        int is_act = (i == 9 || i == 11);

        gfx_fill_rrect(cv, x, y, W, H, 22.0f, is_act ? p->bg : p->card, 255);
        gfx_stroke_rrect(cv, x, y, W, H, 22.0f, 1.5f,
                         is_act ? p->border : p->border, 220);
        gfx_draw_text_center(cv, (int)(x + W * 0.5f), (int)(y + H * 0.5f - 10.0f),
                             PIN_KEYS[i], is_act ? 2 : 3,
                             is_act ? p->secondary : p->primary, 255);
    }
}

int rsd_tap_pin(int x, int y, rsd_pin *pin, int beep_on)
{
    const float W = 128.0f, H = 74.0f, GX = 14.0f, GY = 12.0f;
    const float X0 = 34.0f, Y0 = 116.0f;

    for (int i = 0; i < 12; i++) {
        int col = i % 3;
        int row = i / 3;
        float kx = X0 + (float)col * (W + GX);
        float ky = Y0 + (float)row * (H + GY);
        if (x >= (int)kx && x <= (int)(kx + W) && y >= (int)ky && y <= (int)(ky + H)) {
            if (beep_on) rsd_beep();
            if (i == 9) { /* 取消 */
                rsd_pin_reset_input(pin);
                return 3;
            }
            if (i == 11) { /* 退格 */
                if (pin->len > 0) {
                    pin->len--;
                    pin->entered[pin->len] = '\0';
                }
                pin->err_flash = 0;
                return 1;
            }
            char ch = PIN_KEYS[i][0];
            if (pin->len < 4) {
                pin->entered[pin->len++] = ch;
                pin->entered[pin->len] = '\0';
                pin->err_flash = 0;
            }
            if (pin->len == 4) {
                if (strcmp(pin->entered, pin->code) == 0) {
                    rsd_pin_reset_input(pin);
                    return 2; /* 验证通过 */
                } else {
                    pin->entered[0] = '\0';
                    pin->len = 0;
                    pin->err_flash = 1;
                    if (beep_on) { usleep(90000); rsd_beep(); }
                    return 1;
                }
            }
            return 1;
        }
    }
    return 0;
}
