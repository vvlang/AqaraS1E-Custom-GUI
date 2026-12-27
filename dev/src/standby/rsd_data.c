#include "rsd_data.h"
#include "s1e_conf.h"
#include "s1e_http.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

void rsd_state_init(rsd_state *st)
{
    memset(st, 0, sizeof(*st));
    st->relays[0] = st->relays[1] = st->relays[2] = -1;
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
    st->relays[0] = 0;
    st->relays[1] = 1;
    st->relays[2] = 1;

    st->has_weather = 1;
    snprintf(st->weather_state, sizeof(st->weather_state), "partlycloudy");
    st->weather_temp = 23;
    st->weather_humidity = 58;

    st->has_media = 1;
    snprintf(st->media_state, sizeof(st->media_state), "playing");
    snprintf(st->media_title, sizeof(st->media_title), "MIDNIGHT CITY");
    snprintf(st->media_artist, sizeof(st->media_artist), "M83");
    snprintf(st->media_source, sizeof(st->media_source), "LIVING ROOM");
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

static int run_ubus_state(char *out, size_t cap)
{
    int pfd[2];
    pid_t pid;
    size_t got = 0;
    int status = 0;

    out[0] = '\0';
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
        execl("/bin/ubus", "ubus", "call", "switch", "state", (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    while (got + 1 < cap) {
        ssize_t n = read(pfd[0], out + got, cap - 1 - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    out[got] = '\0';
    close(pfd[0]);
    if (waitpid(pid, &status, 0) < 0) return -1;
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

void rsd_state_poll_local(rsd_state *st)
{
    char buf[512];

    if (read_first_line("/sys/devices/soc0/soc/soc:hlw8012/power_mw",
                        buf, sizeof(buf)) == 0) {
        long mw = atol(buf);
        st->power_w = (float)mw / 1000.0f;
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

    if (run_ubus_state(buf, sizeof(buf)) == 0) {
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

/* 将字符串中的非 ASCII 字符过滤为可见 ASCII，确保 5x7 字体干净渲染 */
static void sanitize_ascii(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    if (!cap) return;
    for (; *in && o + 1 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c >= 0x20 && c <= 0x7E)
            out[o++] = (char)toupper(c);
        else if (c == '_' || c == '-')
            out[o++] = ' ';
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = '\0';
}

/* 在 /api/states 返回的 JSON 文本里查找第一个指定域的实体片段 */
static const char *find_entity_block(const char *json, const char *domain,
                                     int prefer_playing)
{
    const char *p = json;
    const char *first_hit = NULL;
    char pat[48];
    snprintf(pat, sizeof(pat), "\"entity_id\"");
    size_t dlen = strlen(domain);

    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + strlen(pat);
        while (*q == ' ' || *q == ':' || *q == '\t') q++;
        if (*q == '"') {
            q++;
            if (strncmp(q, domain, dlen) == 0 && q[dlen] == '.') {
                if (!first_hit) first_hit = p;
                if (!prefer_playing) return p;
                char st[24] = "";
                if (s1e_json_get_string(p, "state", st, sizeof(st)) == 0 &&
                    strcmp(st, "playing") == 0)
                    return p;
            }
        }
        p += strlen(pat);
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

    /* 1. 自动发现第一个 weather.* 实体 */
    const char *wblk = find_entity_block(body, "weather", 0);
    if (wblk) {
        char raw_st[32] = "";
        if (s1e_json_get_string(wblk, "state", raw_st, sizeof(raw_st)) == 0 && raw_st[0]) {
            snprintf(st->weather_state, sizeof(st->weather_state), "%s", raw_st);
            st->has_weather = 1;
        }
        /* temperature 可能是浮点，s1e_json_get_int 用 strtol 会取整数部分 */
        int temp = s1e_json_get_int(wblk, "temperature", -999);
        if (temp > -100 && temp < 100) {
            st->weather_temp = temp;
            st->has_weather = 1;
        }
        int hum = s1e_json_get_int(wblk, "humidity", -1);
        if (hum >= 0 && hum <= 100)
            st->weather_humidity = hum;
    }

    /* 2. 自动发现 media_player.*（优先正在播放的） */
    const char *mblk = find_entity_block(body, "media_player", 1);
    if (mblk) {
        char raw_st[24] = "", raw_t[128] = "", raw_a[128] = "", raw_f[128] = "";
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

    s1e_http_free(&r);
}
