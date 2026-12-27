/*
 * rsd_data — StandByRSD 数据采集与设备/HA 控制层
 *
 * 采集：
 *   1. 本机 sysfs：实时功率(mW)、CPU 温度、背光亮度(%)
 *   2. 本机 ubus：3 路物理继电器开关状态
 *   3. Home Assistant（复用 ha_config.json）：weather.*、media_player.*、前 4 个 light/switch 实体
 * 控制：
 *   - rsd_toggle_relay(id, new_state)
 *   - rsd_set_backlight(pct)
 *   - rsd_beep()
 *   - rsd_ha_call_service(domain, service, entity_id)
 */

#ifndef RSD_DATA_H
#define RSD_DATA_H

#define RSD_MAX_TILES 4

typedef struct {
    char entity_id[64];
    char domain[16];     /* "light" or "switch" */
    char label[24];      /* 适合 5x7 显示的简短名称 */
    int  is_on;
} rsd_ha_tile;

typedef struct {
    /* 本机硬件 */
    int   has_power;
    float power_w;
    int   cpu_temp_c;
    int   backlight_pct;
    int   mem_avail_mb;
    char  ip_addr[24];
    char  wifi_ssid[24];
    int   relays[3];          /* 0=关, 1=开, -1=未知 */

    /* HA 天气 */
    int   has_weather;
    char  weather_state[32];  /* sunny / cloudy / partlycloudy / rainy ... */
    int   weather_temp;
    int   weather_humidity;

    /* HA 媒体播放器 */
    int   has_media;
    char  media_entity[64];
    char  media_state[24];    /* playing / paused / idle / off */
    char  media_title[64];
    char  media_artist[64];
    char  media_source[48];

    /* HA 快捷灯光/开关磁贴（最多 4 个） */
    int         tile_count;
    rsd_ha_tile tiles[RSD_MAX_TILES];
} rsd_state;

void rsd_state_init(rsd_state *st);
void rsd_state_fill_demo(rsd_state *st);
void rsd_state_poll_local(rsd_state *st);
void rsd_state_poll_ha(rsd_state *st);

/* 硬件与 HA 交互控制 */
int  rsd_set_relay(int id, int state);
int  rsd_set_backlight(int pct);
void rsd_beep(void);
int  rsd_ha_call_service(const char *domain, const char *service, const char *entity_id);

#endif /* RSD_DATA_H */
