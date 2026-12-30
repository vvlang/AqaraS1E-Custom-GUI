#include "rsd_data.h"
#include "s1e_conf.h"
#include "s1e_http.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

void rsd_state_init(rsd_state *st)
{
    memset(st, 0, sizeof(*st));
    st->relays[0] = st->relays[1] = st->relays[2] = -1;
    st->backlight_pct = 50;
    st->weather_humidity = -1;
    st->scene_flash_idx = -1;
    st->climate.target_temp = 24;
    st->climate.current_temp = 25;
    snprintf(st->climate.hvac_mode, sizeof(st->climate.hvac_mode), "off");
    snprintf(st->climate.label, sizeof(st->climate.label), "CLIMATE");
    st->hum.target_hum = 50;
    st->hum.current_hum = -1;
    snprintf(st->hum.label, sizeof(st->hum.label), "DEHUMIDIFIER");
    snprintf(st->hum.mode, sizeof(st->hum.mode), "AUTO");
    snprintf(st->weather_state, sizeof(st->weather_state), "clear");
    snprintf(st->media_state, sizeof(st->media_state), "idle");
    snprintf(st->media_title, sizeof(st->media_title), "NOT PLAYING");
    snprintf(st->media_artist, sizeof(st->media_artist), "HOME ASSISTANT");
}

void rsd_state_fill_demo(rsd_state *st)
{
    rsd_state_init(st);
    st->has_power = 1;
    st->power_w = 19.9f;
    st->cpu_temp_c = 36;
    st->backlight_pct = 65;
    st->mem_avail_mb = 18;
    snprintf(st->ip_addr, sizeof(st->ip_addr), "10.0.0.119");
    snprintf(st->mac_addr, sizeof(st->mac_addr), "54:EF:44:41:E4:20");
    snprintf(st->wifi_ssid, sizeof(st->wifi_ssid), "LEDE");
    snprintf(st->cloud_mode, sizeof(st->cloud_mode), "aiot");
    st->hk_running = 1;
    st->hk_paired = 1;
    snprintf(st->ha_host, sizeof(st->ha_host), "10.0.0.4:8123");
    st->relays[0] = 0; st->relays[1] = 1; st->relays[2] = 1;

    st->has_weather = 1;
    snprintf(st->weather_state, sizeof(st->weather_state), "partlycloudy");
    st->weather_temp = 23;
    st->weather_humidity = 58;

    st->has_media = 1;
    snprintf(st->media_entity, sizeof(st->media_entity), "media_player.living_room");
    snprintf(st->media_state, sizeof(st->media_state), "playing");
    snprintf(st->media_title, sizeof(st->media_title), "MIDNIGHT CITY");
    snprintf(st->media_artist, sizeof(st->media_artist), "M83");
    snprintf(st->media_source, sizeof(st->media_source), "LIVING ROOM");

    st->light_count = 6;
    snprintf(st->lights[0].entity_id, 64, "light.ke_ting_deng");
    snprintf(st->lights[0].domain, 16, "light");
    snprintf(st->lights[0].label, 48, "客厅主灯");
    st->lights[0].is_on = 1;
    snprintf(st->lights[1].entity_id, 64, "light.ke_ting_deng_2");
    snprintf(st->lights[1].domain, 16, "light");
    snprintf(st->lights[1].label, 48, "筒灯");
    st->lights[1].is_on = 1;
    snprintf(st->lights[2].entity_id, 64, "light.ke_ting_deng_3");
    snprintf(st->lights[2].domain, 16, "light");
    snprintf(st->lights[2].label, 48, "飘窗灯带");
    st->lights[2].is_on = 0;
    snprintf(st->lights[3].entity_id, 64, "light.wo_shi_bi_deng_2");
    snprintf(st->lights[3].domain, 16, "light");
    snprintf(st->lights[3].label, 48, "卧室壁灯");
    st->lights[3].is_on = 0;
    snprintf(st->lights[4].entity_id, 64, "light.men_ting_deng");
    snprintf(st->lights[4].domain, 16, "light");
    snprintf(st->lights[4].label, 48, "玄关灯");
    st->lights[4].is_on = 1;
    snprintf(st->lights[5].entity_id, 64, "light.wei_sheng_jian_deng");
    snprintf(st->lights[5].domain, 16, "light");
    snprintf(st->lights[5].label, 48, "卫生间灯");
    st->lights[5].is_on = 0;

    st->tile_count = 4;
    for (int i = 0; i < 4; i++) st->tiles[i] = st->lights[i];

    st->climate_count = 2;
    st->climates[0].valid = 1;
    snprintf(st->climates[0].entity_id, 64, "climate.living_room_ac");
    snprintf(st->climates[0].label, 48, "客厅空调");
    snprintf(st->climates[0].hvac_mode, 16, "cool");
    st->climates[0].target_temp = 24;
    st->climates[0].current_temp = 26;
    st->climates[1].valid = 1;
    snprintf(st->climates[1].entity_id, 64, "climate.bedroom_ac");
    snprintf(st->climates[1].label, 48, "主卧空调");
    snprintf(st->climates[1].hvac_mode, 16, "off");
    st->climates[1].target_temp = 25;
    st->climates[1].current_temp = 24;
    st->climate = st->climates[0];

    st->floor_heat_count = 2;
    st->floor_heats[0].valid = 1;
    snprintf(st->floor_heats[0].entity_id, 64, "climate.living_floor_heat");
    snprintf(st->floor_heats[0].label, 48, "客厅地暖");
    snprintf(st->floor_heats[0].hvac_mode, 16, "heat");
    st->floor_heats[0].target_temp = 22;
    st->floor_heats[0].current_temp = 21;
    st->floor_heats[1].valid = 1;
    snprintf(st->floor_heats[1].entity_id, 64, "climate.bedroom_floor_heat");
    snprintf(st->floor_heats[1].label, 48, "主卧地暖");
    snprintf(st->floor_heats[1].hvac_mode, 16, "off");
    st->floor_heats[1].target_temp = 20;
    st->floor_heats[1].current_temp = 19;

    st->cover_count = 3;
    snprintf(st->covers[0].entity_id, 64, "cover.ke_ting_chuang_lian");
    snprintf(st->covers[0].label, 48, "客厅窗帘");
    snprintf(st->covers[0].state, 16, "open");
    st->covers[0].position = 68;
    snprintf(st->covers[1].entity_id, 64, "cover.ke_ting_sha_lian");
    snprintf(st->covers[1].label, 48, "客厅纱帘");
    snprintf(st->covers[1].state, 16, "open");
    st->covers[1].position = 100;
    snprintf(st->covers[2].entity_id, 64, "cover.wo_shi_da_yi_ju");
    snprintf(st->covers[2].label, 48, "大衣柜");
    snprintf(st->covers[2].state, 16, "closed");
    st->covers[2].position = 0;

    st->fan_count = 2;
    snprintf(st->fans[0].entity_id, 64, "fan.zhimi_ua1_f980_air_fresh");
    snprintf(st->fans[0].label, 48, "新风机");
    st->fans[0].is_on = 1;
    st->fans[0].percentage = 60;
    st->fans[0].oscillating = 0;
    st->fans[0].is_purifier = 1;
    snprintf(st->fans[1].entity_id, 64, "fan.zhimi_ja2_6bef_air_purifier");
    snprintf(st->fans[1].label, 48, "消毒空气净化器");
    st->fans[1].is_on = 1;
    st->fans[1].percentage = 40;
    st->fans[1].is_purifier = 1;

    st->hum_count = 1;
    st->hums[0].valid = 1;
    snprintf(st->hums[0].entity_id, 64, "humidifier.dmaker_22l_d8c6_dehumidifier");
    snprintf(st->hums[0].label, 48, "除湿机");
    st->hums[0].is_on = 1;
    st->hums[0].target_hum = 50;
    st->hums[0].current_hum = 58;
    snprintf(st->hums[0].mode, 20, "DRY");
    st->hum = st->hums[0];

    st->vacuum_count = 2;
    snprintf(st->vacuums[0].entity_id, 64, "vacuum.roborock_a23_085f_robot_cleaner");
    snprintf(st->vacuums[0].label, 48, "石头扫地机");
    snprintf(st->vacuums[0].state, 24, "cleaning");
    st->vacuums[0].battery = 82;
    snprintf(st->vacuums[1].entity_id, 64, "vacuum.shi_tou_sao_tuo_ji_qi_ren_t7s_plus");
    snprintf(st->vacuums[1].label, 48, "二楼扫地机");
    snprintf(st->vacuums[1].state, 24, "docked");
    st->vacuums[1].battery = 100;

    st->camera_count = 2;
    snprintf(st->cameras[0].entity_id, 64, "camera.chuangmi_ipc018_acd6_video_doorbell");
    snprintf(st->cameras[0].label, 48, "智能猫眼");
    snprintf(st->cameras[0].state, 24, "idle");
    snprintf(st->cameras[1].entity_id, 64, "camera.k2_pro_printer_camera");
    snprintf(st->cameras[1].label, 48, "K2 Pro 打印机");
    snprintf(st->cameras[1].state, 24, "streaming");

    st->energy.valid = 1;
    st->energy.power_w = 457.0f;
    st->energy.voltage_v = 223.0f;
    st->energy.current_a = 2.77f;
    st->energy.today_kwh = 9.30f;
    st->energy.yesterday_kwh = 20.67f;
    st->energy.power_factor = 0.74f;

    st->scene_count = 6;
    snprintf(st->scenes[0].entity_id, 64, "scene.movie_night");
    snprintf(st->scenes[0].domain, 16, "scene");
    snprintf(st->scenes[0].label, 48, "观影模式");
    snprintf(st->scenes[1].entity_id, 64, "scene.good_morning");
    snprintf(st->scenes[1].domain, 16, "scene");
    snprintf(st->scenes[1].label, 48, "早安唤醒");
    snprintf(st->scenes[2].entity_id, 64, "scene.leave_home");
    snprintf(st->scenes[2].domain, 16, "scene");
    snprintf(st->scenes[2].label, 48, "离家布防");
    snprintf(st->scenes[3].entity_id, 64, "script.all_lights_off");
    snprintf(st->scenes[3].domain, 16, "script");
    snprintf(st->scenes[3].label, 48, "全屋关灯");
    snprintf(st->scenes[4].entity_id, 64, "script.yuba_heat");
    snprintf(st->scenes[4].domain, 16, "script");
    snprintf(st->scenes[4].label, 48, "浴霸取暖");
    snprintf(st->scenes[5].entity_id, 64, "script.yuba_vent");
    snprintf(st->scenes[5].domain, 16, "script");
    snprintf(st->scenes[5].label, 48, "浴霸换气");
}

static int read_first_line(const char *path, char *buf, size_t cap)
{
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f) return -1;
    n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    return 0;
}

static int write_str_file(const char *path, const char *val)
{
    int fd = open(path, O_WRONLY | O_TRUNC);
    if (fd < 0) return -1;
    size_t n = strlen(val);
    ssize_t w = write(fd, val, n);
    close(fd);
    return (w == (ssize_t)n) ? 0 : -1;
}

static int run_argv_quiet(char *const argv[], char *out, size_t cap)
{
    int pfd[2];
    pid_t pid;
    size_t got = 0;
    int status = 0;

    if (out && cap > 0) out[0] = '\0';
    if (pipe(pfd) != 0) return -1;
    pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) { dup2(dn, STDIN_FILENO); if (dn > 2) close(dn); }
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        execv(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    while (out && got + 1 < cap) {
        ssize_t n = read(pfd[0], out + got, cap - 1 - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    if (out && cap > 0) out[got] = '\0';
    close(pfd[0]);
    if (waitpid(pid, &status, 0) < 0) return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

int rsd_set_relay(int id, int state)
{
    if (id < 1 || id > 3 || (state != 0 && state != 1)) return -1;
    char payload[64], out[128];
    snprintf(payload, sizeof(payload), "{\"id\":%d,\"state\":%d}", id, state);
    char *argv[] = { "/bin/ubus", "call", "switch", "set.state", payload, NULL };
    return run_argv_quiet(argv, out, sizeof(out));
}

int rsd_set_backlight(int pct)
{
    char s_per[64], s_val[64];
    long period = 200000;
    if (pct < 5) pct = 5;
    if (pct > 100) pct = 100;
    if (read_first_line("/sys/class/pwm/pwmchip0/pwm0/period", s_per, sizeof(s_per)) == 0 &&
        atol(s_per) > 0)
        period = atol(s_per);
    long duty = (period * pct) / 100L;
    snprintf(s_val, sizeof(s_val), "%ld", duty);
    write_str_file("/sys/class/pwm/pwmchip0/pwm0/enable", "1");
    return write_str_file("/sys/class/pwm/pwmchip0/pwm0/duty_cycle", s_val);
}

void rsd_beep(void)
{
    (void)write_str_file("/sys/devices/soc0/soc/soc:beeper/play", "1");
}

int rsd_set_cloud_mode(const char *mode)
{
    char out[64];
    if (!mode || (strcmp(mode, "aiot") != 0 && strcmp(mode, "miot") != 0))
        return -1;
    char *argv[] = { "/bin/asetprop", "persist.sys.cloud", (char *)mode, NULL };
    if (run_argv_quiet(argv, out, sizeof(out)) != 0) {
        char *argv2[] = { "/usr/bin/asetprop", "persist.sys.cloud", (char *)mode, NULL };
        return run_argv_quiet(argv2, out, sizeof(out));
    }
    return 0;
}

int rsd_wifi_reconnect(void)
{
    char out[128];
    char *argv[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "reconnect", NULL };
    if (run_argv_quiet(argv, out, sizeof(out)) != 0) {
        char *argv2[] = { "/bin/wpa_cli", "-i", "wlan0", "reconnect", NULL };
        return run_argv_quiet(argv2, out, sizeof(out));
    }
    return 0;
}

int rsd_homekit_reset(void)
{
    DIR *d = opendir("/data/storage/hap");
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            char p[320];
            snprintf(p, sizeof(p), "/data/storage/hap/%s", de->d_name);
            unlink(p);
        }
        closedir(d);
    }
    char out[64];
    char *argv[] = { "/usr/bin/killall", "ha_master", NULL };
    if (run_argv_quiet(argv, out, sizeof(out)) != 0) {
        char *argv2[] = { "/bin/killall", "ha_master", NULL };
        (void)run_argv_quiet(argv2, out, sizeof(out));
    }
    return 0;
}

void rsd_state_poll_local(rsd_state *st)
{
    char buf[512], s_per[64], s_dut[64];

    if (read_first_line("/sys/devices/soc0/soc/soc:hlw8012/power_mw",
                        buf, sizeof(buf)) == 0) {
        st->power_w = (float)atol(buf) / 1000.0f;
        st->has_power = 1;
    }

    if (read_first_line("/sys/devices/system/cpu/cpufreq/temp_out",
                        buf, sizeof(buf)) == 0) {
        const char *p = buf;
        while (*p && !isdigit((unsigned char)*p) && *p != '-') p++;
        if (*p) {
            int t = atoi(p);
            if (t > 1000) t /= 1000;
            st->cpu_temp_c = t;
        }
    }

    if (read_first_line("/sys/class/pwm/pwmchip0/pwm0/period", s_per, sizeof(s_per)) == 0 &&
        read_first_line("/sys/class/pwm/pwmchip0/pwm0/duty_cycle", s_dut, sizeof(s_dut)) == 0) {
        long per = atol(s_per), dut = atol(s_dut);
        if (per > 0) {
            int pct = (int)((dut * 100L + per / 2) / per);
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            st->backlight_pct = pct;
        }
    }

    {
        FILE *f = fopen("/proc/meminfo", "r");
        if (f) {
            char line[128];
            while (fgets(line, sizeof(line), f)) {
                if (strncmp(line, "MemAvailable:", 13) == 0) {
                    st->mem_avail_mb = (int)(atol(line + 13) / 1024L);
                    break;
                }
            }
            fclose(f);
        }
    }

    /* IP 与 MAC：直接读 ifconfig wlan0（避免 S1E 自定义 wpa_cli ctrl 路径导致报错显示离线） */
    {
        char *if_argv[] = { "/sbin/ifconfig", "wlan0", NULL };
        char *if_argv2[] = { "/bin/ifconfig", "wlan0", NULL };
        buf[0] = '\0';
        if (run_argv_quiet(if_argv, buf, sizeof(buf)) != 0 || !buf[0])
            run_argv_quiet(if_argv2, buf, sizeof(buf));
        if (buf[0]) {
            const char *p = strstr(buf, "inet addr:");
            if (p) {
                p += 10;
                size_t n = strcspn(p, " \t\r\n");
                if (n >= sizeof(st->ip_addr)) n = sizeof(st->ip_addr) - 1;
                memcpy(st->ip_addr, p, n);
                st->ip_addr[n] = '\0';
            }
            p = strstr(buf, "HWaddr ");
            if (p) {
                p += 7;
                size_t n = strcspn(p, " \t\r\n");
                if (n >= sizeof(st->mac_addr)) n = sizeof(st->mac_addr) - 1;
                memcpy(st->mac_addr, p, n);
                st->mac_addr[n] = '\0';
            }
        }
        /* Wi-Fi SSID：从 /tmp/wpa_supplicant.conf 读取 */
        FILE *wf = fopen("/tmp/wpa_supplicant.conf", "r");
        if (!wf) wf = fopen("/data/etc/wpa_supplicant.conf", "r");
        if (wf) {
            char line[128];
            while (fgets(line, sizeof(line), wf)) {
                const char *sp = strstr(line, "ssid=\"");
                if (sp) {
                    sp += 6;
                    size_t n = strcspn(sp, "\"\r\n");
                    if (n >= sizeof(st->wifi_ssid)) n = sizeof(st->wifi_ssid) - 1;
                    memcpy(st->wifi_ssid, sp, n);
                    st->wifi_ssid[n] = '\0';
                    break;
                }
            }
            fclose(wf);
        }
    }

    /* Cloud mode (aiot / miot) */
    {
        char *c_argv[] = { "/bin/agetprop", "persist.sys.cloud", NULL };
        char *c_argv2[] = { "/usr/bin/agetprop", "persist.sys.cloud", NULL };
        buf[0] = '\0';
        if (run_argv_quiet(c_argv, buf, sizeof(buf)) != 0)
            run_argv_quiet(c_argv2, buf, sizeof(buf));
        size_t n = strcspn(buf, " \r\n\t");
        buf[n] = '\0';
        snprintf(st->cloud_mode, sizeof(st->cloud_mode), "%s",
                 strcmp(buf, "aiot") == 0 ? "aiot" : "miot");
    }

    /* HomeKit 状态：ha_master 进程 + /data/storage/hap 配对文件 */
    {
        char *p_argv[] = { "/bin/pidof", "ha_master", NULL };
        buf[0] = '\0';
        st->hk_running = (run_argv_quiet(p_argv, buf, sizeof(buf)) == 0 && buf[0] != '\0');
        st->hk_paired = 0;
        DIR *d = opendir("/data/storage/hap");
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (de->d_name[0] != '.') { st->hk_paired = 1; break; }
            }
            closedir(d);
        }
    }

    {
        char *argv[] = { "/bin/ubus", "call", "switch", "state", NULL };
        if (run_argv_quiet(argv, buf, sizeof(buf)) == 0) {
            const char *p = buf;
            while ((p = strstr(p, "\"id\"")) != NULL) {
                int id = s1e_json_get_int(p, "id", 0);
                int sv = s1e_json_get_int(p, "state", -1);
                if (id >= 1 && id <= 3 && (sv == 0 || sv == 1))
                    st->relays[id - 1] = sv;
                p += 4;
            }
        }
    }
}

void rsd_unescape_json_utf8(char *s)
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

static void sanitize_ascii(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    if (!cap) return;
    for (; *in && o + 1 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '_' || c == '-')
            out[o++] = ' ';
        else if (c >= 0x20 && c <= 0x7E)
            out[o++] = (char)toupper(c);
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = '\0';
}

/* 优先提取 UTF-8 中文 friendly_name，缺失时退回实体后缀 */
static void extract_label(const char *ent_buf, const char *eid_suffix,
                          char *out, size_t cap, const char *fallback)
{
    char fn[96] = "";
    if (s1e_json_get_string(ent_buf, "friendly_name", fn, sizeof(fn)) == 0 && fn[0]) {
        rsd_unescape_json_utf8(fn);
        if (cap > 0) {
            strncpy(out, fn, cap - 1);
            out[cap - 1] = '\0';
        }
        return;
    }
    sanitize_ascii(eid_suffix, out, cap);
    if (!out[0] && fallback) snprintf(out, cap, "%s", fallback);
}

static int str_contains_ci(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return 0;
    size_t nl = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == nl) return 1;
    }
    return 0;
}

static int extract_eid(const char *p, char *out, size_t cap)
{
    const char *q = strchr(p, ':');
    if (!q) return -1;
    q++;
    while (*q == ' ' || *q == '\t') q++;
    if (*q != '"') return -1;
    q++;
    const char *end = strchr(q, '"');
    if (!end) return -1;
    size_t n = (size_t)(end - q);
    if (n == 0 || n >= cap) n = cap - 1;
    memcpy(out, q, n);
    out[n] = '\0';
    return 0;
}

/* 截断到当前实体对象末尾（下一个 "entity_id" 之前），防止属性串读到下一个实体 */
static void slice_entity(const char *p, char *buf, size_t cap)
{
    const char *next = strstr(p + 11, "\"entity_id\"");
    size_t n = next ? (size_t)(next - p) : strlen(p);
    if (n >= cap) n = cap - 1;
    memcpy(buf, p, n);
    buf[n] = '\0';
}

static const char *find_entity_block(const char *json, const char *domain,
                                     int prefer_playing)
{
    const char *p = json;
    const char *first_hit = NULL;
    size_t dlen = strlen(domain);

    while ((p = strstr(p, "\"entity_id\"")) != NULL) {
        char eid[64];
        if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
            strncmp(eid, domain, dlen) == 0 && eid[dlen] == '.') {
            if (!first_hit) first_hit = p;
            if (!prefer_playing) return p;
            char st[24] = "";
            if (s1e_json_get_string(p, "state", st, sizeof(st)) == 0 &&
                strcmp(st, "playing") == 0)
                return p;
        }
        p += 11;
    }
    return first_hit;
}

/* 当米家/HA 给出通用占位名（如 "灯 灯光 (3)"）时，从 entity_id 拼音自动还原清晰中文房间+灯名 */
static void smart_light_label(const char *eid, const char *fn, char *out, size_t cap)
{
    int is_generic = (!fn || !*fn ||
                      strncmp(fn, "灯 灯光", strlen("灯 灯光")) == 0 ||
                      strncmp(fn, "灯光", strlen("灯光")) == 0 ||
                      strcmp(fn, "灯") == 0);
    if (!is_generic) {
        if (cap > 0) {
            strncpy(out, fn, cap - 1);
            out[cap - 1] = '\0';
        }
        return;
    }

    static const struct { const char *py; const char *zh; } ROOMS[] = {
        { "wei_sheng_jian", "卫生间" },
        { "ke_ting",        "客厅" },
        { "men_ting",       "门厅" },
        { "xuan_guan",      "玄关" },
        { "zhu_wo",         "主卧" },
        { "ci_wo",          "次卧" },
        { "wo_shi",         "卧室" },
        { "chu_fang",       "厨房" },
        { "can_ting",       "餐厅" },
        { "yang_tai",       "阳台" },
        { "shu_fang",       "书房" },
        { "zou_lang",       "走廊" },
        { "yi_mao_jian",    "衣帽间" },
    };
    static const struct { const char *py; const char *zh; } KINDS[] = {
        { "bi_deng",    "壁灯" },
        { "tong_deng",  "筒灯" },
        { "she_deng",   "射灯" },
        { "deng_dai",   "灯带" },
        { "xi_ding",    "吸顶灯" },
        { "diao_deng",  "吊灯" },
        { "zhu_deng",   "主灯" },
        { "deng",       "灯" },
    };

    const char *room = "";
    for (size_t i = 0; i < sizeof(ROOMS) / sizeof(ROOMS[0]); i++) {
        if (str_contains_ci(eid, ROOMS[i].py)) { room = ROOMS[i].zh; break; }
    }
    const char *kind = "灯";
    for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
        if (str_contains_ci(eid, KINDS[i].py)) { kind = KINDS[i].zh; break; }
    }

    char num[8] = "";
    size_t elen = strlen(eid);
    if (elen >= 2 && isdigit((unsigned char)eid[elen - 1])) {
        size_t j = elen - 1;
        while (j > 0 && isdigit((unsigned char)eid[j - 1])) j--;
        if (j > 0 && eid[j - 1] == '_') {
            snprintf(num, sizeof(num), "%.4s", eid + j);
        }
    }

    if (room[0]) {
        snprintf(out, cap, "%s%s%s", room, kind, num);
    } else if (fn && *fn) {
        if (cap > 0) { strncpy(out, fn, cap - 1); out[cap - 1] = '\0'; }
    } else {
        snprintf(out, cap, "%s%s", kind, num);
    }
}

void rsd_state_poll_ha(rsd_state *st)
{
    rsd_state_poll_ha_cb(st, NULL, NULL);
}

void rsd_state_poll_ha_cb(rsd_state *st, void (*on_states)(const char *json, void *ud), void *ud)
{
    s1e_ha_conf conf;
    char host[128];
    int port = 8123;
    s1e_http_resp r;
    static char ent_buf[2048];

    if (s1e_conf_load(&conf, NULL) != 0)
        return;
    if (s1e_conf_split_url(conf.url, host, sizeof(host), &port, 8123) != 0)
        return;
    snprintf(st->ha_host, sizeof(st->ha_host), "%.48s:%d", host, port);
    if (s1e_http_get(host, port, "/api/states", conf.token, &r) != 0)
        return;
    if (r.status != 200 || !r.body || r.len == 0) {
        s1e_http_free(&r);
        return;
    }

    const char *body = (const char *)r.body;

    /* 1. weather.* */
    const char *wblk = find_entity_block(body, "weather", 0);
    if (wblk) {
        slice_entity(wblk, ent_buf, sizeof(ent_buf));
        char raw_st[32] = "";
        if (s1e_json_get_string(ent_buf, "state", raw_st, sizeof(raw_st)) == 0 && raw_st[0]) {
            snprintf(st->weather_state, sizeof(st->weather_state), "%s", raw_st);
            st->has_weather = 1;
        }
        int temp = s1e_json_get_int(ent_buf, "temperature", -999);
        if (temp > -100 && temp < 100) {
            st->weather_temp = temp;
            st->has_weather = 1;
        }
        int hum = s1e_json_get_int(ent_buf, "humidity", -1);
        if (hum >= 0 && hum <= 100)
            st->weather_humidity = hum;
    }

    /* 2. media_player.* */
    const char *mblk = find_entity_block(body, "media_player", 1);
    if (mblk) {
        slice_entity(mblk, ent_buf, sizeof(ent_buf));
        char raw_st[24] = "", raw_t[128] = "", raw_a[128] = "", raw_f[128] = "";
        extract_eid(ent_buf + 11, st->media_entity, sizeof(st->media_entity));
        s1e_json_get_string(ent_buf, "state", raw_st, sizeof(raw_st));
        s1e_json_get_string(ent_buf, "media_title", raw_t, sizeof(raw_t));
        s1e_json_get_string(ent_buf, "media_artist", raw_a, sizeof(raw_a));
        s1e_json_get_string(ent_buf, "friendly_name", raw_f, sizeof(raw_f));
        if (raw_st[0]) {
            st->has_media = 1;
            snprintf(st->media_state, sizeof(st->media_state), "%s", raw_st);
            sanitize_ascii(raw_t, st->media_title, sizeof(st->media_title));
            sanitize_ascii(raw_a, st->media_artist, sizeof(st->media_artist));
            sanitize_ascii(raw_f, st->media_source, sizeof(st->media_source));
            if (!st->media_title[0])
                snprintf(st->media_title, sizeof(st->media_title),
                         strcmp(raw_st, "playing") == 0 ? "NOW PLAYING" : "READY");
            if (!st->media_artist[0])
                snprintf(st->media_artist, sizeof(st->media_artist), "%s",
                         st->media_source[0] ? st->media_source : "MEDIA PLAYER");
        }
    }

    /* 3. light.* 灯控（最多 18 盏） */
    st->light_count = 0;
    st->tile_count = 0;
    {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->light_count < RSD_MAX_LIGHTS) {
            char eid[64], raw_st[24] = "";
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "light.", 6) == 0 &&
                !str_contains_ci(eid, "indicator_light")) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                s1e_json_get_string(ent_buf, "state", raw_st, sizeof(raw_st));
                if (strcmp(raw_st, "on") == 0 || strcmp(raw_st, "off") == 0) {
                    char raw_lbl[64] = "";
                    extract_label(ent_buf, eid + 6, raw_lbl, sizeof(raw_lbl), "灯光");
                    if (strstr(raw_lbl, "指示灯") != NULL || strstr(raw_lbl, "屏幕亮度") != NULL) {
                        p += 11;
                        continue;
                    }
                    rsd_ha_tile *tl = &st->lights[st->light_count++];
                    memset(tl, 0, sizeof(*tl));
                    snprintf(tl->entity_id, sizeof(tl->entity_id), "%s", eid);
                    snprintf(tl->domain, sizeof(tl->domain), "light");
                    smart_light_label(eid, raw_lbl, tl->label, sizeof(tl->label));
                    tl->is_on = (strcmp(raw_st, "on") == 0) ? 1 : 0;
                    if (st->tile_count < RSD_MAX_TILES)
                        st->tiles[st->tile_count++] = *tl;
                }
            }
            p += 11;
        }
    }

    /* 4. climate.* 空调与地暖自动分流（各最多 6 台） */
    st->climate_count = 0;
    st->floor_heat_count = 0;
    st->climate.valid = 0;
    {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL) {
            char eid[64];
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "climate.", 8) == 0) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                char lbl[48] = "";
                extract_label(ent_buf, eid + 8, lbl, sizeof(lbl), "空调");
                int is_fh = str_contains_ci(eid, "floor") || str_contains_ci(eid, "di_nuan") ||
                            str_contains_ci(eid, "underfloor") || str_contains_ci(eid, "nuan") ||
                            strstr(lbl, "地暖") != NULL || strstr(lbl, "采暖") != NULL ||
                            strstr(lbl, "暖气") != NULL;
                rsd_climate *dst = NULL;
                if (is_fh && st->floor_heat_count < RSD_MAX_CLIMATES)
                    dst = &st->floor_heats[st->floor_heat_count++];
                else if (!is_fh && st->climate_count < RSD_MAX_CLIMATES)
                    dst = &st->climates[st->climate_count++];
                if (dst) {
                    snprintf(dst->entity_id, sizeof(dst->entity_id), "%s", eid);
                    snprintf(dst->label, sizeof(dst->label), "%s", lbl);
                    s1e_json_get_string(ent_buf, "state", dst->hvac_mode, sizeof(dst->hvac_mode));
                    int tt = s1e_json_get_int(ent_buf, "temperature", 24);
                    int ct = s1e_json_get_int(ent_buf, "current_temperature", tt);
                    dst->target_temp = (tt >= 10 && tt <= 35) ? tt : 24;
                    dst->current_temp = (ct > -50 && ct < 80) ? ct : dst->target_temp;
                    dst->valid = 1;
                }
            }
            p += 11;
        }
        if (st->climate_idx >= st->climate_count) st->climate_idx = 0;
        if (st->floor_heat_idx >= st->floor_heat_count) st->floor_heat_idx = 0;
        if (st->climate_count > 0) st->climate = st->climates[st->climate_idx];
    }

    /* 5. cover.* 窗帘（最多 6 个） */
    st->cover_count = 0;
    {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->cover_count < RSD_MAX_COVERS) {
            char eid[64];
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "cover.", 6) == 0) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                rsd_cover *cv = &st->covers[st->cover_count++];
                snprintf(cv->entity_id, sizeof(cv->entity_id), "%s", eid);
                extract_label(ent_buf, eid + 6, cv->label, sizeof(cv->label), "窗帘");
                s1e_json_get_string(ent_buf, "state", cv->state, sizeof(cv->state));
                int pos = s1e_json_get_int(ent_buf, "current_position", -1);
                if (pos < 0) pos = (strcmp(cv->state, "open") == 0) ? 100 : 0;
                cv->position = pos;
            }
            p += 11;
        }
        if (st->cover_idx >= st->cover_count) st->cover_idx = 0;
    }

    /* 6. fan.* 净化器 / 新风 / 风扇（优先收录净化/新风，最多 8 个） */
    st->fan_count = 0;
    for (int pass = 0; pass < 2 && st->fan_count < RSD_MAX_FANS; pass++) {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->fan_count < RSD_MAX_FANS) {
            char eid[64], raw_st[24] = "";
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "fan.", 4) == 0) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                char lbl[48] = "";
                extract_label(ent_buf, eid + 4, lbl, sizeof(lbl), "风扇");
                int is_pur = str_contains_ci(eid, "purifier") || str_contains_ci(eid, "air_fresh") ||
                             strstr(lbl, "净化") != NULL || strstr(lbl, "新风") != NULL;
                if ((pass == 0 && !is_pur) || (pass == 1 && is_pur)) { p += 11; continue; }
                rsd_fan *fn = &st->fans[st->fan_count++];
                snprintf(fn->entity_id, sizeof(fn->entity_id), "%s", eid);
                snprintf(fn->label, sizeof(fn->label), "%s", lbl);
                fn->is_purifier = is_pur;
                s1e_json_get_string(ent_buf, "state", raw_st, sizeof(raw_st));
                fn->is_on = (strcmp(raw_st, "on") == 0) ? 1 : 0;
                int pct = s1e_json_get_int(ent_buf, "percentage", fn->is_on ? 50 : 0);
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                fn->percentage = pct;
                fn->oscillating = (strstr(ent_buf, "\"oscillating\":true") ||
                                   strstr(ent_buf, "\"oscillating\": true")) ? 1 : 0;
            }
            p += 11;
        }
        if (st->fan_idx >= st->fan_count) st->fan_idx = 0;
    }

    /* 7. humidifier.* 除湿 / 加湿器（最多 6 台） */
    st->hum_count = 0;
    st->hum.valid = 0;
    {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->hum_count < RSD_MAX_HUMS) {
            char eid[64], raw_st[24] = "", raw_m[32] = "";
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "humidifier.", 11) == 0) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                rsd_humidifier *hm = &st->hums[st->hum_count++];
                snprintf(hm->entity_id, sizeof(hm->entity_id), "%s", eid);
                extract_label(ent_buf, eid + 11, hm->label, sizeof(hm->label), "除湿机");
                s1e_json_get_string(ent_buf, "state", raw_st, sizeof(raw_st));
                hm->is_on = (strcmp(raw_st, "on") == 0) ? 1 : 0;
                int th = s1e_json_get_int(ent_buf, "humidity", 50);
                int ch = s1e_json_get_int(ent_buf, "current_humidity", -1);
                hm->target_hum = (th >= 20 && th <= 90) ? th : 50;
                hm->current_hum = (ch >= 0 && ch <= 100) ? ch : -1;
                if (s1e_json_get_string(ent_buf, "mode", raw_m, sizeof(raw_m)) == 0 && raw_m[0])
                    sanitize_ascii(raw_m, hm->mode, sizeof(hm->mode));
                hm->valid = 1;
            }
            p += 11;
        }
        if (st->hum_idx >= st->hum_count) st->hum_idx = 0;
        if (st->hum_count > 0) st->hum = st->hums[st->hum_idx];
    }

    /* 8. vacuum.* 扫地机器人（最多 4 台） */
    st->vacuum_count = 0;
    {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->vacuum_count < RSD_MAX_VACUUMS) {
            char eid[64];
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "vacuum.", 7) == 0) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                rsd_vacuum *vc = &st->vacuums[st->vacuum_count++];
                snprintf(vc->entity_id, sizeof(vc->entity_id), "%s", eid);
                extract_label(ent_buf, eid + 7, vc->label, sizeof(vc->label), "扫地机");
                s1e_json_get_string(ent_buf, "state", vc->state, sizeof(vc->state));
                int bat = s1e_json_get_int(ent_buf, "battery_level", -1);
                if (bat < 0) bat = s1e_json_get_int(ent_buf, "battery", -1);
                vc->battery = (bat >= 0 && bat <= 100) ? bat : -1;
            }
            p += 11;
        }
        if (st->vacuum_idx >= st->vacuum_count) st->vacuum_idx = 0;
    }

    /* 8.5. camera.* 摄像头（最多 6 路，自动跳过 S1E 自身屏幕流防套娃） */
    st->camera_count = 0;
    {
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->camera_count < RSD_MAX_CAMERAS) {
            char eid[64];
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "camera.", 7) == 0 &&
                !str_contains_ci(eid, "screen_live") &&
                !str_contains_ci(eid, "s1e_")) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                rsd_camera *cm = &st->cameras[st->camera_count++];
                snprintf(cm->entity_id, sizeof(cm->entity_id), "%s", eid);
                extract_label(ent_buf, eid + 7, cm->label, sizeof(cm->label), "摄像头");
                s1e_json_get_string(ent_buf, "state", cm->state, sizeof(cm->state));
            }
            p += 11;
        }
        if (st->camera_idx >= st->camera_count) st->camera_idx = 0;
    }

    /* 8.6. 全屋用电传感器自动发现（优先 Tasmota / 总表，支持 power / voltage / current / today / yesterday / factor） */
    {
        st->energy.valid = 0;
        st->energy.power_w = -1.0f;
        st->energy.voltage_v = -1.0f;
        st->energy.current_a = -1.0f;
        st->energy.today_kwh = -1.0f;
        st->energy.yesterday_kwh = -1.0f;
        st->energy.power_factor = -1.0f;

        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL) {
            char eid[64], sv[32] = "";
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, "sensor.", 7) == 0 &&
                (str_contains_ci(eid, "tasmota_energy_") ||
                 str_contains_ci(eid, "home_energy") ||
                 str_contains_ci(eid, "total_power"))) {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                if (s1e_json_get_string(ent_buf, "state", sv, sizeof(sv)) == 0 &&
                    (isdigit((unsigned char)sv[0]) || sv[0] == '-')) {
                    float val = (float)atof(sv);
                    if (str_contains_ci(eid, "_power") && !str_contains_ci(eid, "apparent") && !str_contains_ci(eid, "reactive")) {
                        st->energy.power_w = val;
                        st->energy.valid = 1;
                    } else if (str_contains_ci(eid, "_voltage")) {
                        st->energy.voltage_v = val;
                        st->energy.valid = 1;
                    } else if (str_contains_ci(eid, "_current")) {
                        st->energy.current_a = val;
                        st->energy.valid = 1;
                    } else if (str_contains_ci(eid, "_today")) {
                        st->energy.today_kwh = val;
                        st->energy.valid = 1;
                    } else if (str_contains_ci(eid, "_yesterday")) {
                        st->energy.yesterday_kwh = val;
                    } else if (str_contains_ci(eid, "_factor")) {
                        st->energy.power_factor = val;
                    }
                }
            }
            p += 11;
        }
    }

    /* 9. scene.* / script.* 场景（最多 12 个） */
    st->scene_count = 0;
    const char *sdoms[2] = { "scene", "script" };
    for (int d = 0; d < 2 && st->scene_count < RSD_MAX_SCENES; d++) {
        size_t dl = strlen(sdoms[d]);
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->scene_count < RSD_MAX_SCENES) {
            char eid[64];
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, sdoms[d], dl) == 0 && eid[dl] == '.') {
                slice_entity(p, ent_buf, sizeof(ent_buf));
                rsd_ha_tile *sc = &st->scenes[st->scene_count++];
                memset(sc, 0, sizeof(*sc));
                snprintf(sc->entity_id, sizeof(sc->entity_id), "%s", eid);
                snprintf(sc->domain, sizeof(sc->domain), "%s", sdoms[d]);
                extract_label(ent_buf, eid + dl + 1, sc->label, sizeof(sc->label), "场景");
                sc->is_on = 0;
            }
            p += 11;
        }
    }

    /* 在自动发现完成后再调用回调，使 rsd_pages.json 的自定义设备列表与改名覆盖生效 */
    if (on_states) on_states(body, ud);

    s1e_http_free(&r);
}

int rsd_ha_call_service_json(const char *domain, const char *service, const char *json_body)
{
    s1e_ha_conf conf;
    char host[128], portbuf[16];
    int port = 8123, fd = -1;
    struct addrinfo hints, *res = NULL, *ai;
    char req[1280];
    int blen, rlen;

    if (!domain || !service || !json_body) return -1;
    if (s1e_conf_load(&conf, NULL) != 0) return -1;
    if (s1e_conf_split_url(conf.url, host, sizeof(host), &port, 8123) != 0) return -1;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portbuf, sizeof(portbuf), "%d", port);
    if (getaddrinfo(host, portbuf, &hints, &res) != 0) return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        struct timeval tv = { 3, 0 };
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;

    blen = (int)strlen(json_body);
    rlen = snprintf(req, sizeof(req),
                    "POST /api/services/%s/%s HTTP/1.1\r\n"
                    "Host: %s:%d\r\n"
                    "Authorization: Bearer %s\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: %d\r\n"
                    "Connection: close\r\n\r\n%s",
                    domain, service, host, port, conf.token, blen, json_body);
    if (rlen <= 0 || rlen >= (int)sizeof(req)) { close(fd); return -1; }

    ssize_t w = write(fd, req, (size_t)rlen);
    char sink[256];
    (void)read(fd, sink, sizeof(sink));
    close(fd);
    return (w == rlen) ? 0 : -1;
}

int rsd_ha_call_service(const char *domain, const char *service, const char *entity_id)
{
    char body[256];
    if (!entity_id || !*entity_id) return -1;
    snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", entity_id);
    return rsd_ha_call_service_json(domain, service, body);
}

/* 复用 rsd_photo.c 中已编译的 stb_image */
extern unsigned char *stbi_load_from_memory(unsigned char const *buffer, int len,
                                            int *x, int *y, int *comp, int req_comp);
extern void stbi_image_free(void *retval_from_stbi_load);

int rsd_fetch_camera_rgb(const char *entity_id, uint8_t *out_rgb, int out_w, int out_h)
{
    s1e_ha_conf conf;
    char host[128], path[128];
    int port = 8123;
    s1e_http_resp r;

    if (!entity_id || !*entity_id || !out_rgb || out_w <= 0 || out_h <= 0) return -1;
    if (s1e_conf_load(&conf, NULL) != 0) return -1;
    if (s1e_conf_split_url(conf.url, host, sizeof(host), &port, 8123) != 0) return -1;

    snprintf(path, sizeof(path), "/api/camera_proxy/%s", entity_id);
    if (s1e_http_get(host, port, path, conf.token, &r) != 0) return -1;
    if (r.status != 200 || !r.body || r.len < 64) {
        int st_code = r.status > 0 ? r.status : -1;
        s1e_http_free(&r);
        return st_code;
    }

    int iw = 0, ih = 0, ch = 0;
    unsigned char *raw = stbi_load_from_memory((const unsigned char *)r.body, (int)r.len,
                                               &iw, &ih, &ch, 3);
    s1e_http_free(&r);
    if (!raw || iw <= 0 || ih <= 0) {
        if (raw) stbi_image_free(raw);
        return -1;
    }

    /* 居中裁剪缩放到 out_w x out_h */
    float dst_ar = (float)out_w / (float)out_h;
    float src_ar = (float)iw / (float)ih;
    int sx0 = 0, sy0 = 0, sw = iw, sh = ih;
    if (src_ar > dst_ar) {
        sw = (int)((float)ih * dst_ar);
        sx0 = (iw - sw) / 2;
    } else {
        sh = (int)((float)iw / dst_ar);
        sy0 = (ih - sh) / 2;
    }
    for (int y = 0; y < out_h; y++) {
        int sy = sy0 + y * sh / out_h;
        if (sy >= ih) sy = ih - 1;
        for (int x = 0; x < out_w; x++) {
            int sx = sx0 + x * sw / out_w;
            if (sx >= iw) sx = iw - 1;
            const unsigned char *sp = raw + ((size_t)sy * (size_t)iw + (size_t)sx) * 3;
            uint8_t *dp = out_rgb + ((size_t)y * (size_t)out_w + (size_t)x) * 3;
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
        }
    }
    stbi_image_free(raw);
    return 0;
}
