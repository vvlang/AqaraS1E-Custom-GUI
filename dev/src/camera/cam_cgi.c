/*
 * cam_cgi — 摄像头配置的 CGI 接口
 *
 * 装在 /tmp/www/cgi-bin/cam_cgi，由设备自带的 BusyBox httpd 提供服务。
 * 供 cam_settings.html 使用。
 *
 * 动作
 *   ?action=page       输出设置页 HTML，并通过 Set-Cookie 下发访问密钥
 *   ?action=get        读当前配置，返回 JSON
 *   ?action=list       从 HA 拉实体列表，返回摄像头
 *   ?action=snapshot   从 HA 拉一帧 JPEG，直接输出图像
 *   ?action=save       POST JSON 保存配置
 *
 * 安全
 *   设备整机的 Web 层本来就是无鉴权的（作者的 api.cgi 更是有无认证的
 *   exec_cmd），但我们不打算再扩大这个口子：
 *   - 不发送 Access-Control-Allow-Origin。缺了这个头，跨源页面即使
 *     发起请求也读不到响应体，拿不走数据。
 *   - 除 page 外的所有动作都要求访问密钥，密钥由 page 动作通过
 *     HttpOnly Cookie 下发。只有能直接访问这台设备的人能拿到。
 *
 * 为什么需要 snapshot
 *   作者的 push_notify 取图用的是不带认证的 wget，直接喂 HA 的
 *   camera_proxy 必然 403。这个动作从设备侧取图并提供无认证的本地地址，
 *   让作者原生的全屏弹窗也能显示 HA 摄像头画面。
 *   注意该地址同样受此处的密钥保护——若要把它喂给 push_notify，
 *   需要把密钥一并带上，否则等于对外开放你的门口影像。
 *
 * 令牌始终留在设备进程内，不出现在任何响应里。
 */

#include "s1e_conf.h"
#include "s1e_http.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_POST 4096
/* 密钥文件路径同样可被环境变量覆盖，方便测试（见 s1e_conf.c 顶部说明） */
static const char *secret_path(void)
{
    const char *e = getenv("S1E_T_SECRET");
    return (e && *e) ? e : "/data/scripts/dev/cam_secret";
}

static void http_out(const char *ctype)
{
    printf("Content-Type: %s\r\n", ctype);
    printf("Cache-Control: no-store\r\n");
    /* 刻意不发 Access-Control-Allow-Origin：
     * 有了它，任意网页都能跨源读取本接口的响应。
     * 设置页与本接口同源，不需要这个头。 */
    printf("\r\n");
}

/* 带状态码的响应。CGI 下要显式输出 Status 头。 */
static void http_out_status(int code, const char *reason, const char *ctype)
{
    printf("Status: %d %s\r\n", code, reason);
    printf("Content-Type: %s\r\n", ctype);
    printf("Cache-Control: no-store\r\n");
    printf("\r\n");
}

static void json_err(const char *msg)
{
    http_out("application/json; charset=utf-8");
    printf("{\"status\":\"error\",\"message\":\"%s\"}\n", msg);
}

/* 鉴权失败：401。调用方不该把它当成功处理。 */
static void json_unauthorized(void)
{
    http_out_status(401, "Unauthorized",
                    "application/json; charset=utf-8");
    printf("{\"status\":\"error\",\"message\":\"访问密钥缺失或错误，请从设置页进入\"}\n");
}

/* ---------------- 访问密钥 ---------------- */

/* 读密钥；不存在则生成一个 */
static const char *get_secret(void)
{
    static char sec[40];
    FILE *f;
    int fd;
    size_t n;
    unsigned seed;

    f = fopen(secret_path(), "r");
    if (f) {
        n = fread(sec, 1, sizeof(sec) - 1, f);
        fclose(f);
        sec[n] = '\0';
        if (n >= 8) return sec;
    }

    /* 首次运行：从 /dev/urandom 读 16 字节（128 bit 熵）生成 32 位十六进制密钥 */
    {
        unsigned char rnd[16];
        int got_rnd = 0;
        f = fopen("/dev/urandom", "rb");
        if (f) {
            if (fread(rnd, 1, sizeof(rnd), f) == sizeof(rnd))
                got_rnd = 1;
            fclose(f);
        }
        if (got_rnd) {
            for (size_t i = 0; i < sizeof(rnd); i++)
                snprintf(sec + i * 2, 3, "%02x", rnd[i]);
        } else {
            seed = (unsigned)time(NULL) ^ ((unsigned)getpid() << 16)
                 ^ (unsigned)(size_t)&sec;
            snprintf(sec, sizeof(sec), "%08x%08x",
                     seed, (unsigned)getpid() * 2654435761u);
        }
    }

    fd = open(secret_path(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) {
        ssize_t w = write(fd, sec, strlen(sec));
        (void)w;
        close(fd);
    }
    return sec;
}

/* 从 HTTP_COOKIE 里按 ; 分隔精确取出 cams=<secret> 并比对 */
static int check_secret(void)
{
    const char *ck = getenv("HTTP_COOKIE");
    const char *p;
    const char *expect;

    if (!ck) return -1;
    expect = get_secret();

    p = ck;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ';') p++;
        if (strncmp(p, "cams=", 5) == 0) {
            const char *val = p + 5;
            size_t n = strcspn(val, "; \t\r\n");
            if (n > 0 && n < 40) {
                char got[40];
                memcpy(got, val, n);
                got[n] = '\0';
                if (strcmp(got, expect) == 0)
                    return 0;
            }
        }
        while (*p && *p != ';') p++;
    }
    return -1;
}

/* ---------------- 通用辅助 ---------------- */

/* 读 POST 体 */
static int read_post(char *buf, size_t cap)
{
    const char *clen = getenv("CONTENT_LENGTH");
    char *end = NULL;
    long v;
    size_t want, got = 0;

    if (!clen || !*clen) return -1;
    v = strtol(clen, &end, 10);
    if (end == clen || v <= 0 || (size_t)v >= cap) return -1;
    want = (size_t)v;

    while (got < want) {
        ssize_t n = read(STDIN_FILENO, buf + got, want - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    buf[got] = '\0';
    return (got > 0) ? 0 : -1;
}

/* 跳过 JSON 里的空白字符 */
static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    return p;
}

/*
 * 从 p 开始找形如 "key" : "value" 的字段，把 value 取出来。
 * 对键值之间的空白不敏感——不同 JSON 序列化库的冒号后空格不一样，
 * 按固定字面量匹配会在 HA 换库后静默失配。
 * 成功返回 1，失败返回 0。
 */
static int find_str_field(const char *p, const char *key,
                          char *out, size_t out_len)
{
    char pat[64];
    const char *q, *v;

    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(p, pat);
    if (!p) return 0;

    p = skip_ws(p + strlen(pat));
    if (*p != ':') return 0;
    p = skip_ws(p + 1);
    if (*p != '"') return 0;
    p++;

    /*
     * 找结尾的引号，但要跳过转义序列 \"。友好名是用户可改的，
     * 含引号是合法的（JSON 里写作 \"）。
     */
    v = p;
    for (q = p; *q; q++) {
        if (*q == '\\' && q[1]) { q++; continue; }   /* 跳过被转义的字符 */
        if (*q == '"') break;
    }
    if (*q != '"') return 0;

    /* 就地反转义：\" -> " 、\\ -> \ ，其余原样（UTF-8 多字节不动） */
    {
        const char *r = v;
        size_t o = 0;
        while (r < q && o + 1 < out_len) {
            if (*r == '\\' && r + 1 < q) {
                out[o++] = r[1];
                r += 2;
            } else {
                out[o++] = *r++;
            }
        }
        out[o] = '\0';
    }
    return 1;
}

static void emit_entities(const char *states, const char *domain)
{
    const char *p = states;
    int first = 1;
    int found = 0;
    size_t dl = strlen(domain);
    char key[32];

    http_out("application/json; charset=utf-8");
    printf("[");

    snprintf(key, sizeof(key), "\"entity_id\"");

    while ((p = strstr(p, key)) != NULL) {
        char id[160], name[160];
        const char *q;
        size_t n;

        p += strlen(key);
        p = skip_ws(p);
        if (*p != ':') continue;
        p = skip_ws(p + 1);
        if (*p != '"') continue;
        p++;

        /* 先看值是不是目标域的，不是就跳过（不动 p，交给 strstr 继续找） */
        if (strncmp(p, domain, dl) != 0 || p[dl] != '.')
            continue;

        q = strchr(p + dl + 1, '"');
        if (!q) break;

        n = (size_t)(q - p);
        if (n >= sizeof(id)) n = sizeof(id) - 1;
        memcpy(id, p, n);
        id[n] = '\0';

        p = q + 1;    /* 越过这个实体的 id，继续扫后面的键 */

        /*
         * 找 friendly_name，限制在本实体附近（1KB 内），避免串到下一个实体。
         * 找不到就用 id 兜底——界面上一律有可读的名字。
         */
        {
            const char *probe = strstr(p, "\"friendly_name\"");
            if (probe && probe - p < 1024 &&
                find_str_field(p, "friendly_name", name, sizeof(name)))
                ;                       /* 取到了就用它 */
            else
                snprintf(name, sizeof(name), "%s", id);
        }

        {
            char esc_id[960], esc_name[960];
            s1e_json_escape(id, esc_id, sizeof(esc_id));
            s1e_json_escape(name, esc_name, sizeof(esc_name));
            printf("%s\n  {\"entity_id\":\"%s\",\"name\":\"%s\"}",
                   first ? "" : ",", esc_id, esc_name);
            first = 0;
            found++;
        }
    }

    printf("\n]\n");
    fprintf(stderr, "[cgi] %s 域共 %d 个实体\n", domain, found);
}

static int do_list(void)
{
    s1e_ha_conf conf;
    char host[128];
    int port = 8123;
    s1e_http_resp r;

    if (s1e_conf_load(&conf, NULL) != 0) {
        json_err("未配置 Home Assistant");
        return 1;
    }
    s1e_conf_split_url(conf.url, host, sizeof(host), &port, 8123);

    if (s1e_http_get(host, port, "/api/states", conf.token, &r) != 0) {
        json_err("无法连接 Home Assistant");
        return 1;
    }
    if (r.status != 200) {
        s1e_http_free(&r);
        json_err("Home Assistant 返回错误");
        return 1;
    }

    if (!r.body || r.len == 0) {
        http_out("application/json; charset=utf-8");
        printf("[]\n");
        s1e_http_free(&r);
        return 0;
    }

    emit_entities((const char *)r.body, "camera");
    s1e_http_free(&r);
    return 0;
}

static int do_get(void)
{
    s1e_cam_cfg cfg;
    char esc[960];
    int pages = s1e_engine_pages(NULL);

    s1e_camcfg_load(&cfg, NULL);
    /* 页数由布局推导，不让用户填——填错会导致翻页追踪错位并花屏 */
    if (pages > 0)
        cfg.total_pages = pages;
    if (cfg.camera_page > cfg.total_pages - 1)
        cfg.camera_page = cfg.total_pages - 1;

    s1e_json_escape(cfg.entity, esc, sizeof(esc));

    http_out("application/json; charset=utf-8");
    printf("{\"entity\":\"%s\",\"width\":%d,\"height\":%d,\"fps\":%d,"
           "\"camera_page\":%d,\"total_pages\":%d,"
           "\"screens\":%d,\"auto_pages\":%s}\n",
           esc, cfg.width, cfg.height, cfg.fps,
           cfg.camera_page, cfg.total_pages,
           s1e_count_screens(NULL), pages > 0 ? "true" : "false");
    return 0;
}

static int do_save(void)
{
    static char body[MAX_POST];
    s1e_cam_cfg cfg;
    char esc[960];

    if (read_post(body, sizeof(body)) != 0) {
        json_err("未收到配置内容");
        return 1;
    }

    /* 先加载现有/默认配置，确保布局不可读时所有字段都有合法初值 */
    s1e_camcfg_load(&cfg, NULL);

    if (s1e_json_get_string(body, "entity", cfg.entity, sizeof(cfg.entity)) != 0 ||
        cfg.entity[0] == '\0') {
        json_err("缺少 entity 字段");
        return 1;
    }
    if (!s1e_entity_valid(cfg.entity)) {
        json_err("entity 格式非法，须为 camera.xxx");
        return 1;
    }

    cfg.width       = s1e_json_get_int(body, "width", 640);
    cfg.height      = s1e_json_get_int(body, "height", 480);
    cfg.fps         = s1e_json_get_int(body, "fps", 3);
    cfg.camera_page = s1e_json_get_int(body, "camera_page", 2);

    /* 范围钳位，避免手滑填出荒谬值 */
    if (cfg.width  < 160 || cfg.width  > 1920) cfg.width = 640;
    if (cfg.height < 120 || cfg.height > 1080) cfg.height = 480;
    if (cfg.fps < 1 || cfg.fps > 15)           cfg.fps = 3;

    /*
     * 总页数一律按布局推导，忽略提交上来的值。
     * 引擎页数 = 屏数 + 1（多出的是最后一屏全量设备库）。
     * 让用户手填曾经导致本程序页码被钳位住不退出、而引擎继续翻页，
     * 两个进程抢同一块显存表现为花屏。
     */
    {
        int pages = s1e_engine_pages(NULL);
        if (pages > 0)
            cfg.total_pages = pages;
    }
    if (cfg.total_pages < 1) cfg.total_pages = 1;
    if (cfg.camera_page < 0) cfg.camera_page = 0;
    if (cfg.camera_page > cfg.total_pages - 1) cfg.camera_page = cfg.total_pages - 1;

    /*
     * 必须按结构体整体写入。之前误用了 s1e_camcfg_write_default——
     * 它只写 entity，其余字段全是硬编码，导致用户设置的屏号/分辨率
     * 保存后被丢弃，刷新又变回默认值。
     */
    if (s1e_camcfg_write(&cfg, NULL) != 0) {
        json_err("写入配置文件失败");
        return 1;
    }

    s1e_json_escape(cfg.entity, esc, sizeof(esc));
    http_out("application/json; charset=utf-8");
    printf("{\"status\":\"ok\",\"entity\":\"%s\",\"width\":%d,\"height\":%d,"
           "\"fps\":%d,\"camera_page\":%d,\"total_pages\":%d}\n",
           esc, cfg.width, cfg.height, cfg.fps,
           cfg.camera_page, cfg.total_pages);
    return 0;
}

/*
 * 从 HA 取一帧 JPEG 直接输出。
 * 输出的地址是无认证可访问的，因此可以喂给作者 push_notify 的 image_url，
 * 让它原生的全屏弹窗显示 HA 摄像头画面。
 */
static int do_snapshot(void)
{
    s1e_ha_conf conf;
    s1e_cam_cfg cfg;
    char host[128], path[320];
    int port = 8123;
    s1e_http_resp r;

    if (s1e_conf_load(&conf, NULL) != 0) {
        json_err("未配置 Home Assistant");
        return 1;
    }
    s1e_conf_split_url(conf.url, host, sizeof(host), &port, 8123);
    s1e_camcfg_load(&cfg, NULL);

    snprintf(path, sizeof(path), "/api/camera_proxy/%s?width=%d&height=%d",
             cfg.entity, cfg.width, cfg.height);

    if (s1e_http_get(host, port, path, conf.token, &r) != 0) {
        json_err("无法连接 Home Assistant");
        return 1;
    }
    if (r.status != 200 || r.len < 4 ||
        r.body[0] != 0xFF || r.body[1] != 0xD8) {
        s1e_http_free(&r);
        json_err("未取到 JPEG");
        return 1;
    }

    http_out("image/jpeg");
    fwrite(r.body, 1, r.len, stdout);
    fflush(stdout);

    fprintf(stderr, "[cgi] 输出快照 %zu 字节 (%s)\n", r.len, cfg.entity);
    s1e_http_free(&r);
    return 0;
}

/*
 * 重启 cam_view，让刚保存的配置生效。
 *
 * cam_view 启动时读一次配置就再也不读了，所以保存配置后必须重启它。
 * 这里只操作我们自己的进程，不碰作者的任何一个守护进程。
 *
 * 实现要点：CGI 是被 httpd 以子进程方式调用的，直接在 CGI 里
 * killall+拉起会让 httpd 一直等待这个进程结束。所以双 fork 脱离，
 * 让真正的重启在后台独立进行。
 */
static int do_restart(void)
{
    pid_t pid = fork();

    if (pid < 0) {
        json_err("无法创建进程");
        return 1;
    }

    if (pid == 0) {
        /* 第一次 fork 的子进程：再 fork 一次就退出，
         * 让孙进程彻底脱离 httpd 的进程组。 */
        setsid();
        if (fork() > 0)
            _exit(0);

        /* 孙进程：切断与 CGI 的标准流关联，否则 httpd 会一直等 */
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO)
                close(devnull);
        }

        execl("/bin/sh", "sh", "-c",
              "killall cam_view 2>/dev/null; sleep 1; "
              "nohup /data/scripts/dev/cam_view >/tmp/cam_view.log 2>&1 &",
              (char *)NULL);
        _exit(1);
    }

    /* 父进程：只等第一个子进程 fork 完就返回，不等真正的重启 */
    waitpid(pid, NULL, 0);
    sleep(2);          /* POSIX 要求 usleep 参数 < 1000000，拆分等待给 cam_view 启动时间 */
    usleep(500000);

    char esc[960];
    s1e_cam_cfg cfg;
    s1e_camcfg_load(&cfg, NULL);
    s1e_json_escape(cfg.entity, esc, sizeof(esc));

    http_out("application/json; charset=utf-8");
    printf("{\"status\":\"ok\",\"restarted\":true,\"entity\":\"%s\","
           "\"width\":%d,\"height\":%d,\"fps\":%d,"
           "\"camera_page\":%d,\"total_pages\":%d}\n",
           esc, cfg.width, cfg.height, cfg.fps,
           cfg.camera_page, cfg.total_pages);
    return 0;
}

/*
 * 输出设置页 HTML，并通过 Set-Cookie 把访问密钥交给浏览器。
 * 页面与本接口同源，浏览器会自动带上这个 Cookie；
 * 跨源站点既拿不到 Cookie，也读不到响应（无 CORS 头）。
 */
static const char *path_or_env_page(void)
{
    const char *e = getenv("S1E_T_PAGE");
    return (e && *e) ? e : "/tmp/www/cam_settings.html";
}

static int do_page(void)
{
    static char html[64 * 1024];
    FILE *f;
    size_t n;

    f = fopen(path_or_env_page(), "r");
    if (!f) {
        json_err("设置页文件不存在：/tmp/www/cam_settings.html");
        return 1;
    }
    n = fread(html, 1, sizeof(html) - 1, f);
    fclose(f);
    html[n] = '\0';

    printf("Content-Type: text/html; charset=utf-8\r\n");
    printf("Cache-Control: no-store\r\n");
    printf("Set-Cookie: cams=%s; HttpOnly; Path=/; SameSite=Strict\r\n",
           get_secret());
    printf("\r\n");
    fwrite(html, 1, n, stdout);
    fflush(stdout);
    return 0;
}

int main(void)
{
    const char *qs = getenv("QUERY_STRING");
    char action[32] = "";

    if (qs) {
        const char *a = strstr(qs, "action=");
        if (a) {
            a += strlen("action=");
            size_t i = 0;
            while (*a && *a != '&' && i < sizeof(action) - 1)
                action[i++] = *a++;
            action[i] = '\0';
        }
    }

    /* 设置页本身不需要密钥——它是拿到密钥的入口 */
    if (!strcmp(action, "page"))
        return do_page();

    /* 其余动作一律要求密钥 */
    if (check_secret() != 0) {
        json_unauthorized();
        return 1;
    }

    if (!strcmp(action, "list"))     return do_list();
    if (!strcmp(action, "get"))      return do_get();
    if (!strcmp(action, "save"))     return do_save();
    if (!strcmp(action, "restart"))  return do_restart();
    if (!strcmp(action, "snapshot")) return do_snapshot();

    json_err("未知动作");
    return 1;
}
