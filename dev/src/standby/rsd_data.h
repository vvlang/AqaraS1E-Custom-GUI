/*
 * rsd_data — StandByRSD 全量 Home Assistant 与本机硬件数据层
 *
 * 自动发现并支持以下 HA 域（全部支持多设备切换 + UTF-8 中文 friendly_name）：
 *   - weather.*           天气
 *   - media_player.*      媒体播放器
 *   - light.* / switch.*  灯控（最多 18 盏，支持分页 + 全开/全关）
 *   - climate.*           空调 & 地暖（最多各 6 台）
 *   - cover.*             窗帘（最多 6 台）
 *   - fan.*               净化器 / 新风 / 风扇（最多 8 台）
 *   - humidifier.*        除湿 / 加湿器（最多 6 台）
 *   - vacuum.*            扫地机器人（最多 4 台，含电量与清扫/回充/定位）
 *   - scene.* / script.*  场景与脚本（最多 12 个，支持分页）
 */

#ifndef RSD_DATA_H
#define RSD_DATA_H

#include <stdint.h>

#define RSD_MAX_LIGHTS   18
#define RSD_MAX_TILES    4
#define RSD_MAX_CLIMATES 6
#define RSD_MAX_COVERS   6
#define RSD_MAX_FANS     8
#define RSD_MAX_HUMS     6
#define RSD_MAX_VACUUMS  4
#define RSD_MAX_CAMERAS  6
#define RSD_MAX_SCENES   12

typedef struct {
    char entity_id[64];
    char domain[16];     /* "light" / "switch" / "relay" / "scene" / "script" */
    char label[48];
    int  is_on;
    int  relay_idx;      /* 1..3 若绑定物理继电器，否则 0 */
} rsd_ha_tile;

typedef struct {
    int  valid;
    char entity_id[64];
    char label[48];
    char hvac_mode[16];  /* cool / heat / dry / fan_only / auto / off */
    int  target_temp;
    int  current_temp;
} rsd_climate;

typedef struct {
    char entity_id[64];
    char label[48];
    char state[16];      /* open / closed / opening / closing */
    int  position;       /* 0..100 */
} rsd_cover;

typedef struct {
    char entity_id[64];
    char label[48];
    int  is_on;
    int  percentage;     /* 0..100 */
    int  oscillating;    /* 0 / 1 */
    int  is_purifier;    /* 1=净化器/新风, 0=普通风扇 */
} rsd_fan;

typedef struct {
    int  valid;
    char entity_id[64];
    char label[48];
    int  is_on;
    int  target_hum;     /* 30..80 */
    int  current_hum;    /* 0..100, -1=未知 */
    char mode[20];
} rsd_humidifier;

typedef struct {
    char entity_id[64];
    char label[48];
    char state[24];      /* cleaning / docked / returning / paused / idle / error */
    int  battery;        /* 0..100, -1=未知 */
} rsd_vacuum;

typedef struct {
    char entity_id[64];
    char label[48];
    char state[24];
} rsd_camera;

typedef struct {
    int   valid;
    float power_w;
    float voltage_v;
    float current_a;
    float today_kwh;
    float yesterday_kwh;
    float power_factor;
} rsd_energy;

typedef struct {
    /* 本机硬件 */
    int   has_power;
    float power_w;
    int   cpu_temp_c;
    int   backlight_pct;
    int   mem_avail_mb;
    char  ip_addr[24];
    char  mac_addr[24];
    char  wifi_ssid[24];
    char  cloud_mode[16];     /* "aiot" (Aqara) or "miot" (Mijia) */
    int   hk_running;         /* ha_master running */
    int   hk_paired;          /* /data/storage/hap non-empty */
    char  ha_host[64];
    int   relays[3];

    /* HA 天气 */
    int   has_weather;
    char  weather_state[32];
    int   weather_temp;
    int   weather_humidity;

    /* HA 媒体播放器 */
    int   has_media;
    char  media_entity[64];
    char  media_state[24];
    char  media_title[64];
    char  media_artist[64];
    char  media_source[48];

    /* HA 灯光（灯控模板页） */
    int         light_count;
    int         light_page;
    rsd_ha_tile lights[RSD_MAX_LIGHTS];

    /* 兼容旧 tiles 快捷引用 */
    int         tile_count;
    rsd_ha_tile tiles[RSD_MAX_TILES];

    /* HA 空调（支持多台切换） */
    int         climate_count;
    int         climate_idx;
    rsd_climate climates[RSD_MAX_CLIMATES];
    rsd_climate climate; /* 兼容：指向 climates[0] */

    /* HA 地暖（支持多房间切换） */
    int         floor_heat_count;
    int         floor_heat_idx;
    rsd_climate floor_heats[RSD_MAX_CLIMATES];

    /* HA 窗帘（支持多台切换） */
    int       cover_count;
    int       cover_idx;
    rsd_cover covers[RSD_MAX_COVERS];

    /* HA 净化器 / 新风 / 风扇（支持多台切换） */
    int     fan_count;
    int     fan_idx;
    rsd_fan fans[RSD_MAX_FANS];

    /* HA 除湿 / 加湿器（支持多台切换） */
    int            hum_count;
    int            hum_idx;
    rsd_humidifier hums[RSD_MAX_HUMS];
    rsd_humidifier hum; /* 兼容 */

    /* HA 扫地机器人（支持多台切换） */
    int        vacuum_count;
    int        vacuum_idx;
    rsd_vacuum vacuums[RSD_MAX_VACUUMS];

    /* HA 摄像头（支持多路切换） */
    int        camera_count;
    int        camera_idx;
    rsd_camera cameras[RSD_MAX_CAMERAS];

    /* HA 全屋用电（功率 / 电压 / 电流 / 今日用电） */
    rsd_energy energy;

    /* HA 场景 / 脚本（支持分页） */
    int         scene_count;
    int         scene_page;
    int         scene_flash_idx;
    rsd_ha_tile scenes[RSD_MAX_SCENES];
} rsd_state;

void rsd_state_init(rsd_state *st);
void rsd_state_fill_demo(rsd_state *st);
void rsd_state_poll_local(rsd_state *st);
void rsd_state_poll_ha(rsd_state *st);
void rsd_state_poll_ha_cb(rsd_state *st, void (*on_states)(const char *json, void *ud), void *ud);

/* 公共 JSON \uXXXX -> UTF-8 解码 */
void rsd_unescape_json_utf8(char *s);

/* 拉取 HA /api/camera_proxy/<entity_id> 并居中裁剪解码为 out_w x out_h RGB888，成功返回 0 */
int  rsd_fetch_camera_rgb(const char *entity_id, uint8_t *out_rgb, int out_w, int out_h);

/* 硬件与 HA 交互控制 */
int  rsd_set_relay(int id, int state);
int  rsd_set_backlight(int pct);
void rsd_beep(void);
int  rsd_set_cloud_mode(const char *mode);
int  rsd_wifi_reconnect(void);
int  rsd_homekit_reset(void);
int  rsd_ha_call_service(const char *domain, const char *service, const char *entity_id);
int  rsd_ha_call_service_json(const char *domain, const char *service, const char *json_body);

#endif /* RSD_DATA_H */
