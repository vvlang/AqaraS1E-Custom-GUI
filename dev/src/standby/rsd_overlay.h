/*
 * rsd_overlay.h — StandByRSD 屏幕通知/门铃抓拍弹窗 + 4 位 PIN 安全密码锁
 */
#ifndef RSD_OVERLAY_H
#define RSD_OVERLAY_H

#include <time.h>
#include "rsd_gfx.h"

#define RSD_NOTIFY_JSON  "/tmp/sys_notify.json"
#define RSD_NOTIFY_FLAG  "/tmp/notify_updated"
#define RSD_NOTIFY_IMG   "/tmp/notify_image.png"
#define RSD_SYS_CFG      "/data/scripts/sys_settings.json"

#define NOTIFY_IMG_W 420
#define NOTIFY_IMG_H 200

typedef struct {
    int  active;
    int  urgent;
    int  is_temp_alarm;
    long expire_ms;
    time_t last_mtime;
    char title[64];
    char msg[192];
    int  has_img;
    uint8_t img_rgb[NOTIFY_IMG_W * NOTIFY_IMG_H * 3];
} rsd_notify;

typedef struct {
    int  enabled;
    char code[8];
    time_t cfg_mtime;
    /* 交互输入态 */
    char entered[8];
    int  len;
    int  err_flash;
} rsd_pin;

/* 检查 /tmp/sys_notify.json 与高温告警文件，返回 1 表示有新通知触发 */
int  rsd_notify_poll(rsd_notify *nf, long now_ms, int beep_on);
/* 自动监听 HA 智能猫眼 (camera.* 带 motion_video_time 属性) 新动态并自动弹窗抓拍 */
int  rsd_notify_watch_doorbell(rsd_notify *nf, const char *states_json,
                               long now_ms, int beep_on);
void rsd_notify_dismiss(rsd_notify *nf);
void rsd_render_notify(rsd_canvas *cv, const rsd_notify *nf,
                       float anim_t, const rsd_palette *p);
/* 返回 1 表示已点击关闭 */
int  rsd_tap_notify(int x, int y, rsd_notify *nf, int beep_on);

/* 检查 /data/scripts/sys_settings.json 热加载 PIN 配置 */
int  rsd_pin_reload_if_changed(rsd_pin *pin);
void rsd_pin_reset_input(rsd_pin *pin);
void rsd_render_pin(rsd_canvas *cv, const rsd_pin *pin, const rsd_palette *p);
/* 返回: 0=无变化, 1=重绘, 2=验证通过解锁, 3=取消返回 */
int  rsd_tap_pin(int x, int y, rsd_pin *pin, int beep_on);

#endif /* RSD_OVERLAY_H */
