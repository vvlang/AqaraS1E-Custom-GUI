/*
 * rsd_ha_views — Home Assistant 全域 StandByRSD 风格 UI 视图集
 *
 * 覆盖：
 *   - 空调 (climate.*)       目标温度 +/-、室温显示、COOL/HEAT/DRY/OFF 模式切换
 *   - 窗帘 (cover.*)         可视化开合度预览、OPEN/STOP/CLOSE、多窗帘切换
 *   - 风扇 (fan.*)           3 叶动态扇叶、风速滑条、开关/摇头、多风扇切换
 *   - 除湿/加湿 (humidifier.*) 水滴图标、目标湿度 +/-、当前湿度、开关与模式
 *   - 场景/脚本 (scene/script) 2x2 快捷触发卡片（含高亮反馈）
 */

#ifndef RSD_HA_VIEWS_H
#define RSD_HA_VIEWS_H

#include "rsd_data.h"
#include "rsd_gfx.h"
#include <time.h>

void rsd_render_climate(rsd_canvas *cv, const struct tm *t,
                        const rsd_state *st, const rsd_palette *p);
void rsd_render_cover(rsd_canvas *cv, const struct tm *t,
                      const rsd_state *st, const rsd_palette *p);
void rsd_render_fan(rsd_canvas *cv, const struct tm *t, float anim_t,
                    const rsd_state *st, const rsd_palette *p);
void rsd_render_humidifier(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p);
void rsd_render_scenes(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p);

/* 点击处理：返回 2 表示已响应需重绘，0 表示未命中 */
int rsd_tap_climate(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_cover(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_fan(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_humidifier(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_scenes(int x, int y, rsd_state *st, int beep_on);

#endif /* RSD_HA_VIEWS_H */
