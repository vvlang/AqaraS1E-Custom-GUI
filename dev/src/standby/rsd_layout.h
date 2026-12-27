/*
 * rsd_layout — 解析并渲染可视化排版编辑器保存的 /data/scripts/layout_p0.json
 *
 * 特性：
 *   - 监听 layout_p0.json 的 mtime，网页编辑器点保存后 1 秒内自动热重载
 *   - 按每屏的 grid(cols x rows) 与每个组件的 (col, row, w, h) 以纯 StandByRSD 风格渲染
 *   - 支持 clock / weather / relay(1-3) / 任意 HA 实体(light/switch/fan/cover/climate/scene/script)
 *   - 点击任意磁贴直接控制对应继电器或调用 HA 服务
 */

#ifndef RSD_LAYOUT_H
#define RSD_LAYOUT_H

#include "rsd_data.h"
#include "rsd_gfx.h"
#include <time.h>

#define RSD_LAYOUT_PATH     "/data/scripts/layout_p0.json"
#define RSD_MAX_SCREENS     8
#define RSD_MAX_COMPS       12

enum {
    COMP_CLOCK   = 1,
    COMP_WEATHER = 2,
    COMP_RELAY   = 3,
    COMP_ENTITY  = 4
};

typedef struct {
    int  kind;            /* COMP_* */
    int  col, row, w, h;
    int  relay_idx;       /* 1..3 */
    char entity_id[64];
    char domain[16];      /* 从 entity_id 前缀或 domain 字段解析 */
    char name[36];        /* 网页编辑器填写的中文/英文名称 */
    int  is_on;           /* HA 实时开关态（由 HA 状态表同步） */
} rsd_comp;

typedef struct {
    char     name[32];
    int      cols, rows;
    int      comp_count;
    rsd_comp comps[RSD_MAX_COMPS];
} rsd_screen;

typedef struct {
    int        screen_count;
    time_t     mtime;
    rsd_screen screens[RSD_MAX_SCREENS];
} rsd_layout;

/* 检查文件 mtime，有变化时重新加载；返回 1 表示已重载 */
int  rsd_layout_reload_if_changed(rsd_layout *ly, const char *path);

/* 用 /api/states 返回的 JSON 同步布局中所有 HA 实体的 on/off 状态 */
void rsd_layout_sync_ha_states(rsd_layout *ly, const char *states_json);

/* 以 StandByRSD 风格渲染第 scr_idx 屏 */
void rsd_render_layout_screen(rsd_canvas *cv, const rsd_layout *ly, int scr_idx,
                              const struct tm *t, const rsd_state *st,
                              const rsd_palette *p);

/* 处理点击：命中继电器或 HA 实体磁贴直接控制，返回 2 表示已响应需重绘 */
int  rsd_tap_layout_screen(int x, int y, rsd_layout *ly, int scr_idx,
                           rsd_state *st, int beep_on);

#endif /* RSD_LAYOUT_H */
