/*
 * rsd_ha_views — StandByRSD 全套固定美学域模板视图集
 *
 * 覆盖：
 *   - 灯控 (lights)          自适应 2/4/6 卡片网格 + 分页 + 全开/全关
 *   - 窗帘 (covers)          顶部多设备切换胶囊 + 可视化开合轨 + 开/停/关
 *   - 空调 (climate)         顶部多设备切换胶囊 + 超大温度 + 制冷/制热/除湿/关闭
 *   - 地暖 (floor_heat)      暖琥珀色系 + 多房间切换胶囊 + 设定/室温 + 采暖/节能/关闭
 *   - 除湿/加湿 (humidifier) 顶部多设备切换胶囊 + 水滴环 + 湿度 +/- + 开关
 *   - 净化/新风 (purifier)   顶部多设备切换胶囊 + 旋转扇叶 + 风速进度 + 开关/摇头
 *   - 扫地机 (vacuum)        顶部多设备切换胶囊 + 雷达状态环 + 电量 + 清扫/回充/定位
 *   - 场景/脚本 (scenes)     3x2 大圆角触发卡片 + 分页 + 高亮反馈
 */

#ifndef RSD_HA_VIEWS_H
#define RSD_HA_VIEWS_H

#include "rsd_data.h"
#include "rsd_gfx.h"
#include <time.h>

void rsd_render_energy(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p);
void rsd_render_lights(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p);
void rsd_render_climate(rsd_canvas *cv, const struct tm *t,
                        const rsd_state *st, const rsd_palette *p);
void rsd_render_floor_heat(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p);
void rsd_render_cover(rsd_canvas *cv, const struct tm *t,
                      const rsd_state *st, const rsd_palette *p);
void rsd_render_fan(rsd_canvas *cv, const struct tm *t, float anim_t,
                    const rsd_state *st, const rsd_palette *p);
void rsd_render_humidifier(rsd_canvas *cv, const struct tm *t,
                           const rsd_state *st, const rsd_palette *p);
void rsd_render_vacuum(rsd_canvas *cv, const struct tm *t, float anim_t,
                       const rsd_state *st, const rsd_palette *p);
#define RSD_CAM_VIEW_W 432
#define RSD_CAM_VIEW_H 296

void rsd_render_camera(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const uint8_t *cam_rgb,
                       int cam_has_frame, int cam_err, int is_red, const rsd_palette *p);
void rsd_render_scenes(rsd_canvas *cv, const struct tm *t,
                       const rsd_state *st, const rsd_palette *p);

/* 点击处理：返回 2 表示已响应需重绘，0 表示未命中 */
int rsd_tap_lights(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_climate(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_floor_heat(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_cover(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_fan(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_humidifier(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_vacuum(int x, int y, rsd_state *st, int beep_on);
/* 返回: 0=无, 2=切摄像头/刷新（需立刻拉帧） */
int rsd_tap_camera(int x, int y, rsd_state *st, int beep_on);
int rsd_tap_scenes(int x, int y, rsd_state *st, int beep_on);

#endif /* RSD_HA_VIEWS_H */
