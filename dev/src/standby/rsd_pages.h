/*
 * rsd_pages.h — StandByRSD 固定美学模板页面管理器
 *
 * 取代自由像素排版，采用 10 套统一审美的 StandByRSD 域模板：
 *   dashboard / lights / covers / climate / floor_heat /
 *   humidifier / purifier / vacuum / scenes / media
 *
 * 支持 /data/scripts/dev/rsd_pages.json 热重载：
 *   - 每页模式：auto（有实体才显示，默认） / show（始终显示） / hide（隐藏）
 *   - 自定义页面顺序
 *   - 每页可选指定实体列表与自定义中文名（覆盖自动发现）
 */
#ifndef RSD_PAGES_H
#define RSD_PAGES_H

#include <time.h>
#include "rsd_data.h"

#define RSD_PAGES_CFG "/data/scripts/dev/rsd_pages.json"
#define RSD_PAGE_MAX  12
#define RSD_PAGE_MAX_ENTS 18

enum {
    PG_DASHBOARD  = 0,
    PG_ENERGY     = 1,
    PG_LIGHTS     = 2,
    PG_COVERS     = 3,
    PG_CLIMATE    = 4,
    PG_FLOOR_HEAT = 5,
    PG_HUMIDIFIER = 6,
    PG_PURIFIER   = 7,
    PG_VACUUM     = 8,
    PG_SCENES     = 9,
    PG_MEDIA      = 10,
    PG_CAMERA     = 11
};

enum {
    PMODE_AUTO = 0, /* 有实体才显示（空页自动隐藏） */
    PMODE_SHOW = 1, /* 始终显示 */
    PMODE_HIDE = 2  /* 强制隐藏 */
};

typedef struct {
    char entity_id[64];
    char name[48];
} rsd_ent_ref;

typedef struct {
    int  kind;   /* PG_DASHBOARD .. PG_MEDIA */
    int  mode;   /* PMODE_AUTO / PMODE_SHOW / PMODE_HIDE */
    int  ent_count;
    rsd_ent_ref ents[RSD_PAGE_MAX_ENTS];
} rsd_page_rule;

typedef struct {
    int  rule_count;
    rsd_page_rule rules[RSD_PAGE_MAX];
    time_t mtime;
} rsd_pages_cfg;

void rsd_pages_init_defaults(rsd_pages_cfg *cfg);
/* 若 /data/scripts/dev/rsd_pages.json 有变化则重新加载，返回 1 表示有更新 */
int  rsd_pages_reload_if_changed(rsd_pages_cfg *cfg, const char *path_override);
/* 将 rsd_pages.json 中的自定义实体分配与名称覆盖应用到 rsd_state */
void rsd_pages_apply_to_state(const rsd_pages_cfg *cfg, rsd_state *st, const char *states_json);
/* 根据 mode 与当前实体数，输出实际激活的页面顺序（不含待机页），返回页面数量 */
int  rsd_pages_build_active(const rsd_pages_cfg *cfg, const rsd_state *st,
                            int *out_kinds, int max_out);
const char *rsd_page_kind_name(int kind);

#endif /* RSD_PAGES_H */
