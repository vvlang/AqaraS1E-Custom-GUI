#include "rsd_data.h"
#include "s1e_conf.h"
#include "s1e_http.h"

#include <arpa/inet.h>
#include <ctype.h>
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
    st->weather_temp = 0;
    st->weather_humidity = -1;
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
    snprintf(st->wifi_ssid, sizeof(st->wifi_ssid), "LEDE");
    st->relays[0] = 0;
    st->relays[1] = 1;
    st->relays[2] = 1;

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

    st->tile_count = 4;
    snprintf(st->tiles[0].entity_id, 64, "light.living_room");
    snprintf(st->tiles[0].domain, 16, "light");
    snprintf(st->tiles[0].label, 24, "LIVING LIGHT");
    st->tiles[0].is_on = 1;

    snprintf(st->tiles[1].entity_id, 64, "light.desk_lamp");
    snprintf(st->tiles[1].domain, 16, "light");
    snprintf(st->tiles[1].label, 24, "DESK LAMP");
    st->tiles[1].is_on = 0;

    snprintf(st->tiles[2].entity_id, 64, "switch.air_purifier");
    snprintf(st->tiles[2].domain, 16, "switch");
    snprintf(st->tiles[2].label, 24, "PURIFIER");
    st->tiles[2].is_on = 1;

    snprintf(st->tiles[3].entity_id, 64, "switch.coffee_maker");
    snprintf(st->tiles[3].domain, 16, "switch");
    snprintf(st->tiles[3].label, 24, "COFFEE");
    st->tiles[3].is_on = 0;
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
    if (pct < 5) pct = 5;    /* 保留最低 5% 避免手滑黑屏 */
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

    {
        char *w_argv[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "status", NULL };
        char *w_argv2[] = { "/bin/wpa_cli", "-i", "wlan0", "status", NULL };
        if (run_argv_quiet(w_argv, buf, sizeof(buf)) != 0)
            run_argv_quiet(w_argv2, buf, sizeof(buf));
        if (buf[0]) {
            const char *p = strstr(buf, "ip_address=");
            if (p) {
                p += 11;
                size_t n = strcspn(p, "\r\n");
                if (n >= sizeof(st->ip_addr)) n = sizeof(st->ip_addr) - 1;
                memcpy(st->ip_addr, p, n);
                st->ip_addr[n] = '\0';
            }
            p = strstr(buf, "\nssid=");
            if (p) {
                p += 6;
                size_t n = strcspn(p, "\r\n");
                if (n >= sizeof(st->wifi_ssid)) n = sizeof(st->wifi_ssid) - 1;
                memcpy(st->wifi_ssid, p, n);
                st->wifi_ssid[n] = '\0';
            }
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

/* 提取 entity_id（完整值，如 "light.desk_lamp"） */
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

void rsd_state_poll_ha(rsd_state *st)
{
    s1e_ha_conf conf;
    char host[128];
    int port = 8123;
    s1e_http_resp r;

    if (s1e_conf_load(&conf, NULL) != 0)
        return;
    if (s1e_conf_split_url(conf.url, host, sizeof(host), &port, 8123) != 0)
        return;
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
        char raw_st[32] = "";
        if (s1e_json_get_string(wblk, "state", raw_st, sizeof(raw_st)) == 0 && raw_st[0]) {
            snprintf(st->weather_state, sizeof(st->weather_state), "%s", raw_st);
            st->has_weather = 1;
        }
        int temp = s1e_json_get_int(wblk, "temperature", -999);
        if (temp > -100 && temp < 100) {
            st->weather_temp = temp;
            st->has_weather = 1;
        }
        int hum = s1e_json_get_int(wblk, "humidity", -1);
        if (hum >= 0 && hum <= 100)
            st->weather_humidity = hum;
    }

    /* 2. media_player.* */
    const char *mblk = find_entity_block(body, "media_player", 1);
    if (mblk) {
        char raw_st[24] = "", raw_t[128] = "", raw_a[128] = "", raw_f[128] = "";
        extract_eid(mblk + 11, st->media_entity, sizeof(st->media_entity));
        s1e_json_get_string(mblk, "state", raw_st, sizeof(raw_st));
        s1e_json_get_string(mblk, "media_title", raw_t, sizeof(raw_t));
        s1e_json_get_string(mblk, "media_artist", raw_a, sizeof(raw_a));
        s1e_json_get_string(mblk, "friendly_name", raw_f, sizeof(raw_f));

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

    /* 3. 自动收集最多 4 个可用 light.* / switch.* 快捷磁贴（优先 light） */
    st->tile_count = 0;
    const char *domains[2] = { "light", "switch" };
    for (int d = 0; d < 2 && st->tile_count < RSD_MAX_TILES; d++) {
        size_t dl = strlen(domains[d]);
        const char *p = body;
        while ((p = strstr(p, "\"entity_id\"")) != NULL && st->tile_count < RSD_MAX_TILES) {
            char eid[64], raw_st[24] = "";
            if (extract_eid(p + 11, eid, sizeof(eid)) == 0 &&
                strncmp(eid, domains[d], dl) == 0 && eid[dl] == '.') {
                s1e_json_get_string(p, "state", raw_st, sizeof(raw_st));
                if (strcmp(raw_st, "on") == 0 || strcmp(raw_st, "off") == 0) {
                    rsd_ha_tile *tl = &st->tiles[st->tile_count++];
                    snprintf(tl->entity_id, sizeof(tl->entity_id), "%s", eid);
                    snprintf(tl->domain, sizeof(tl->domain), "%s", domains[d]);
                    sanitize_ascii(eid + dl + 1, tl->label, sizeof(tl->label));
                    if (!tl->label[0])
                        snprintf(tl->label, sizeof(tl->label), "%s %d",
                                 d == 0 ? "LIGHT" : "SWITCH", st->tile_count);
                    tl->is_on = (strcmp(raw_st, "on") == 0) ? 1 : 0;
                }
            }
            p += 11;
        }
    }

    s1e_http_free(&r);
}

int rsd_ha_call_service(const char *domain, const char *service, const char *entity_id)
{
    s1e_ha_conf conf;
    char host[128], portbuf[16];
    int port = 8123, fd = -1;
    struct addrinfo hints, *res = NULL, *ai;
    char body[256], req[1024];
    int blen, rlen;

    if (!domain || !service || !entity_id || !*entity_id) return -1;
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

    blen = snprintf(body, sizeof(body), "{\"entity_id\":\"%s\"}", entity_id);
    rlen = snprintf(req, sizeof(req),
                    "POST /api/services/%s/%s HTTP/1.1\r\n"
                    "Host: %s:%d\r\n"
                    "Authorization: Bearer %s\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: %d\r\n"
                    "Connection: close\r\n\r\n%s",
                    domain, service, host, port, conf.token, blen, body);
    if (rlen <= 0 || rlen >= (int)sizeof(req)) { close(fd); return -1; }

    ssize_t w = write(fd, req, (size_t)rlen);
    char sink[256];
    (void)read(fd, sink, sizeof(sink));
    close(fd);
    return (w == rlen) ? 0 : -1;
}
