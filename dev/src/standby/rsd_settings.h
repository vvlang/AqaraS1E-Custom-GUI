/*
 * rsd_settings — StandByRSD 风格完整系统设置套件
 *
 * 包含：
 *   - 4x2 风格统一的系统设置网格（HomeKit / Cloud / Wi-Fi / HA / 首页 / 夜间红 / 声音 / 电源）
 *   - HomeKit 子页（查看 ha_master 与 HAP 配对状态、双击重置 HomeKit 配对）
 *   - Wi-Fi 与网络子页（查看 SSID / IP / MAC / 8080 Web / MCP 地址、一键重连 Wi-Fi）
 *   - 电源子页（手动息屏 SLEEP / 刷新 HA 实体 / 双击重启系统）
 */

#ifndef RSD_SETTINGS_H
#define RSD_SETTINGS_H

#include "rsd_data.h"
#include "rsd_gfx.h"
#include <time.h>

enum {
    SET_SUB_GRID    = 0,
    SET_SUB_HOMEKIT = 1,
    SET_SUB_NETWORK = 2,
    SET_SUB_POWER   = 3
};

typedef struct {
    int subpage;        /* SET_SUB_* */
    int confirm_arm;    /* 二次确认标记（重置 HomeKit / 重启设备） */
    int main_view_cnt;
    const char *(*view_name_fn)(int v);
} rsd_set_ctx;

void rsd_render_settings_suite(rsd_canvas *cv, const struct tm *t,
                               const rsd_state *st, const rsd_set_ctx *ctx,
                               int default_view, int theme, int beep_on,
                               const rsd_palette *p);

/*
 * 返回值：
 *   0 = 未命中
 *   1 = 进入手动息屏 SLEEP
 *   2 = 已响应需重绘（含偏好变化，调用方应保存配置）
 *   4 = 返回控制中心
 *   5 = 立即刷新 HA 数据
 */
int rsd_tap_settings_suite(int x, int y, rsd_state *st, rsd_set_ctx *ctx,
                           int *default_view, int *theme, int *beep_on);

#endif /* RSD_SETTINGS_H */
