/*
 * rsd_data — StandByRSD 数据采集层
 *
 * 从三个来源周期性拉取轻量状态（低频，默认每 20 秒一次）：
 *   1. 本机 sysfs：实时功率(mW)、CPU 温度
 *   2. 本机 ubus：3 路物理继电器开关状态
 *   3. Home Assistant（复用 ha_config.json）：weather.* 天气与 media_player.* 媒体状态
 */

#ifndef RSD_DATA_H
#define RSD_DATA_H

typedef struct {
    /* 本机硬件 */
    int   has_power;
    float power_w;
    int   cpu_temp_c;
    int   relays[3];          /* 0=关, 1=开, -1=未知 */

    /* HA 天气 */
    int   has_weather;
    char  weather_state[32];  /* sunny / cloudy / partlycloudy / rainy ... */
    int   weather_temp;
    int   weather_humidity;

    /* HA 媒体播放器 */
    int   has_media;
    char  media_state[24];    /* playing / paused / idle / off */
    char  media_title[64];
    char  media_artist[64];
    char  media_source[48];
} rsd_state;

void rsd_state_init(rsd_state *st);
void rsd_state_fill_demo(rsd_state *st);
void rsd_state_poll_local(rsd_state *st);
void rsd_state_poll_ha(rsd_state *st);

#endif /* RSD_DATA_H */
