/*
 * mcp_cgi — Aqara S1E 的 MCP (Model Context Protocol) 服务端
 *
 * 部署路径：/tmp/www/cgi-bin/mcp_cgi（由设备自带的 BusyBox httpd 驱动）
 * 传输协议：MCP Streamable HTTP (JSON-RPC 2.0 over HTTP POST, 2025-03-26)
 * 内存占用：CGI 按请求拉起、处理完立即退出，零常驻内存（适配 S1E 14MB 内存约束）
 *
 * 暴露能力（10 个 Tools）：
 *   物理开关与传感器：
 *     - s1e_get_switches      读取 3 路继电器开关状态
 *     - s1e_set_switch        控制第 1/2/3 路继电器
 *     - s1e_get_sensors       读取功率/电流/CPU温度/背光亮度
 *     - s1e_set_backlight     设置屏幕背光亮度 (0-100)
 *     - s1e_beep              触发蜂鸣器提示音
 *   屏幕与通知：
 *     - s1e_push_notify       向屏幕推送横幅或全屏通知
 *     - s1e_screenshot        截取当前屏幕（支持返回 base64 BMP）
 *     - s1e_get_camera_config 读取摄像头配置与自动推导屏数
 *     - s1e_set_camera_config 保存摄像头配置并可选重启 cam_view
 *   系统状态（只读）：
 *     - s1e_get_system_status 内存、运行时间、磁盘、核心进程、Wi-Fi 状态
 *
 * 客户端配置示例：
 *   URL: http://<S1E_IP>:8080/cgi-bin/mcp_cgi
 */

#include "s1e_conf.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

#define MCP_SERVER_NAME    "aqara-s1e-mcp"
#define MCP_SERVER_VERSION "1.0.0"
#define MCP_PROTOCOL_VER   "2025-03-26"
#define MAX_POST_BODY      (64 * 1024)
#define MAX_CMD_OUT        8192

/* ---------------- 环境与路径辅助（支持本机 Mock 测试） ---------------- */

static const char *env_or(const char *name, const char *dflt)
{
    const char *v = getenv(name);
    return (v && *v) ? v : dflt;
}

static void sys_path(char *out, size_t out_len, const char *mock_name, const char *real_path)
{
    const char *root = getenv("S1E_T_MOCK_ROOT");
    if (root && *root)
        snprintf(out, out_len, "%s/%s", root, mock_name);
    else
        snprintf(out, out_len, "%s", real_path);
}

/* ---------------- HTTP 输出 ---------------- */

static void http_status_hdr(int code, const char *reason, const char *ctype)
{
    printf("Status: %d %s\r\n", code, reason);
    if (ctype)
        printf("Content-Type: %s\r\n", ctype);
    printf("Cache-Control: no-store\r\n");
    printf("\r\n");
}

static void http_json_ok(void)
{
    printf("Content-Type: application/json; charset=utf-8\r\n");
    printf("Cache-Control: no-store\r\n");
    printf("\r\n");
}

/* ---------------- 极简 JSON 解析辅助 ---------------- */

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    return p;
}

/* 跳过一个完整 JSON 值（字符串/对象/数组/数字/布尔/null），返回结束后的指针 */
static const char *skip_json_value(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') {
        p++;
        while (*p) {
            if (*p == '\\' && p[1]) { p += 2; continue; }
            if (*p == '"') return p + 1;
            p++;
        }
        return p;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 0;
        while (*p) {
            if (*p == '"') {
                p = skip_json_value(p);
                continue;
            }
            if (*p == open) depth++;
            else if (*p == close) {
                depth--;
                if (depth == 0) return p + 1;
            }
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        p++;
    return p;
}

/*
 * 在 JSON 对象 obj（指向 '{'）的顶层键中查找 key，
 * 成功返回指向冒号后 value 起始位置的指针，找不到返回 NULL。
 */
static const char *json_obj_find(const char *obj, const char *key)
{
    const char *p = skip_ws(obj);
    size_t klen = strlen(key);

    if (*p != '{')
        return NULL;
    p++;

    for (;;) {
        p = skip_ws(p);
        if (*p == '}' || *p == '\0')
            return NULL;
        if (*p == ',') {
            p++;
            continue;
        }
        if (*p != '"')
            return NULL;

        const char *kstart = p + 1;
        const char *kend = skip_json_value(p);
        if (kend <= kstart)
            return NULL;
        size_t cur_len = (size_t)((kend - 1) - kstart);

        p = skip_ws(kend);
        if (*p != ':')
            return NULL;
        p = skip_ws(p + 1);

        if (cur_len == klen && memcmp(kstart, key, klen) == 0)
            return p;

        p = skip_json_value(p);
    }
}

static int hex4(const char *p, unsigned *out)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)p[i];
        v <<= 4;
        if (c >= '0' && c <= '9')      v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

static void emit_utf8(unsigned cp, char *out, size_t out_len, size_t *o)
{
    if (cp < 0x80) {
        if (*o + 1 < out_len) out[(*o)++] = (char)cp;
    } else if (cp < 0x800) {
        if (*o + 2 < out_len) {
            out[(*o)++] = (char)(0xC0 | (cp >> 6));
            out[(*o)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (cp < 0x10000) {
        if (*o + 3 < out_len) {
            out[(*o)++] = (char)(0xE0 | (cp >> 12));
            out[(*o)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[(*o)++] = (char)(0x80 | (cp & 0x3F));
        }
    } else if (cp <= 0x10FFFF) {
        if (*o + 4 < out_len) {
            out[(*o)++] = (char)(0xF0 | (cp >> 18));
            out[(*o)++] = (char)(0x80 | ((cp >> 12) & 0x3F));
            out[(*o)++] = (char)(0x80 | ((cp >> 6) & 0x3F));
            out[(*o)++] = (char)(0x80 | (cp & 0x3F));
        }
    }
}

/* 从指向 JSON 字符串（以 '"' 开头）的指针解码字符串内容（支持 \uXXXX 与 UTF-16 代理对） */
static int json_decode_str(const char *val, char *out, size_t out_len)
{
    const char *p = skip_ws(val);
    size_t o = 0;

    if (!out || out_len == 0 || *p != '"')
        return -1;
    p++;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            char c = *p;
            if (c == 'u' && p[1] && p[2] && p[3] && p[4]) {
                unsigned cp = 0;
                if (hex4(p + 1, &cp) == 0) {
                    p += 5;
                    if (cp >= 0xD800 && cp <= 0xDBFF &&
                        p[0] == '\\' && p[1] == 'u' &&
                        p[2] && p[3] && p[4] && p[5]) {
                        unsigned lo = 0;
                        if (hex4(p + 2, &lo) == 0 && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            p += 6;
                        }
                    }
                    emit_utf8(cp, out, out_len, &o);
                    continue;
                }
            }
            switch (c) {
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            case '"':  c = '"';  break;
            case '\\': c = '\\'; break;
            case '/':  c = '/';  break;
            default:   break;
            }
            if (o + 1 < out_len) out[o++] = c;
            p++;
        } else {
            if (o + 1 < out_len) out[o++] = *p;
            p++;
        }
    }
    if (*p != '"')
        return -1;
    out[o] = '\0';
    return 0;
}

static int json_get_str(const char *obj, const char *key, char *out, size_t out_len)
{
    const char *v = json_obj_find(obj, key);
    if (!v) return -1;
    return json_decode_str(v, out, out_len);
}

static int json_get_int(const char *obj, const char *key, int *out)
{
    const char *v = json_obj_find(obj, key);
    char *end = NULL;
    long n;
    if (!v) return -1;
    n = strtol(v, &end, 10);
    if (end == v) return -1;
    *out = (int)n;
    return 0;
}

static int json_get_bool(const char *obj, const char *key, int def)
{
    const char *v = json_obj_find(obj, key);
    if (!v) return def;
    if (strncmp(v, "true", 4) == 0)  return 1;
    if (strncmp(v, "false", 5) == 0) return 0;
    return def;
}

/* 提取原始 JSON-RPC id 片段（保留数字/字符串/null 原样） */
static int json_extract_raw_id(const char *obj, char *out, size_t out_len)
{
    const char *v = json_obj_find(obj, "id");
    const char *end;
    size_t n;

    if (!v) return 0;   /* 通知（无 id） */
    end = skip_json_value(v);
    n = (size_t)(end - v);
    if (n == 0 || n >= out_len) return -1;
    memcpy(out, v, n);
    out[n] = '\0';
    return 1;
}

/* ---------------- JSON-RPC 响应构造 ---------------- */

static void rpc_error(const char *raw_id, int code, const char *msg)
{
    char esc[512];
    s1e_json_escape(msg, esc, sizeof(esc));
    http_json_ok();
    printf("{\"jsonrpc\":\"2.0\",\"id\":%s,"
           "\"error\":{\"code\":%d,\"message\":\"%s\"}}\n",
           (raw_id && *raw_id) ? raw_id : "null", code, esc);
}

static void rpc_tool_text(const char *raw_id, const char *text, int is_error)
{
    size_t tlen = strlen(text);
    size_t cap = tlen * 6 + 16;
    char *esc = malloc(cap);

    if (!esc) {
        rpc_error(raw_id, -32603, "out of memory");
        return;
    }
    s1e_json_escape(text, esc, cap);
    http_json_ok();
    printf("{\"jsonrpc\":\"2.0\",\"id\":%s,"
           "\"result\":{\"content\":[{\"type\":\"text\",\"text\":\"%s\"}],"
           "\"isError\":%s}}\n",
           raw_id, esc, is_error ? "true" : "false");
    free(esc);
}

/* ---------------- 设备底层工具辅助 ---------------- */

static int read_file_str(const char *path, char *out, size_t cap)
{
    FILE *f = fopen(path, "r");
    size_t n;
    if (!f || cap == 0) return -1;
    n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' '))
        out[--n] = '\0';
    return 0;
}

static int write_file_str(const char *path, const char *val)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    size_t len = strlen(val);
    ssize_t w = write(fd, val, len);
    close(fd);
    return (w == (ssize_t)len) ? 0 : -1;
}

/* 安全执行固定 argv 子进程并捕获 stdout+stderr（绝不经过 /bin/sh，杜绝命令注入） */
static int run_argv(char *const argv[], char *out, size_t out_cap)
{
    int pfd[2];
    pid_t pid;
    size_t got = 0;
    int status = 0;

    if (out && out_cap > 0) out[0] = '\0';
    if (pipe(pfd) != 0) return -1;

    pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[0]);
        close(pfd[1]);
        execvp(argv[0], argv);
        _exit(127);
    }

    close(pfd[1]);
    while (out && got + 1 < out_cap) {
        ssize_t n = read(pfd[0], out + got, out_cap - 1 - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    if (out && out_cap > 0) out[got] = '\0';
    close(pfd[0]);

    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
}

/* 向本机 httpd POST JSON（供 push_notify 使用） */
static int http_post_json(const char *host, int port, const char *path,
                          const char *json_body, char *resp_out, size_t resp_cap)
{
    struct addrinfo hints, *res = NULL, *ai;
    char portbuf[16];
    int fd = -1;
    size_t blen = strlen(json_body);
    char hdr[512];
    int hlen;

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    snprintf(portbuf, sizeof(portbuf), "%d", port);

    if (getaddrinfo(host, portbuf, &hints, &res) != 0)
        return -1;

    for (ai = res; ai; ai = ai->ai_next) {
        struct timeval tv = { 5, 0 };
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

    hlen = snprintf(hdr, sizeof(hdr),
                    "POST %s HTTP/1.1\r\n"
                    "Host: %s:%d\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: %zu\r\n"
                    "Connection: close\r\n\r\n",
                    path, host, port, blen);
    if (hlen <= 0 || hlen >= (int)sizeof(hdr)) {
        close(fd);
        return -1;
    }

    if (write(fd, hdr, (size_t)hlen) != hlen ||
        write(fd, json_body, blen) != (ssize_t)blen) {
        close(fd);
        return -1;
    }

    if (resp_out && resp_cap > 0) {
        size_t got = 0;
        while (got + 1 < resp_cap) {
            ssize_t n = read(fd, resp_out + got, resp_cap - 1 - got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        resp_out[got] = '\0';
    }
    close(fd);
    return 0;
}

static void base64_encode_stdout(const unsigned char *data, size_t len)
{
    static const char tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t i;
    for (i = 0; i < len; i += 3) {
        unsigned v = ((unsigned)data[i] << 16)
                   | ((i + 1 < len ? (unsigned)data[i + 1] : 0u) << 8)
                   | (i + 2 < len ? (unsigned)data[i + 2] : 0u);
        putchar(tbl[(v >> 18) & 0x3F]);
        putchar(tbl[(v >> 12) & 0x3F]);
        putchar((i + 1 < len) ? tbl[(v >> 6) & 0x3F] : '=');
        putchar((i + 2 < len) ? tbl[v & 0x3F] : '=');
    }
}

/* ---------------- MCP Tool 实现 ---------------- */

static void tool_get_switches(const char *raw_id)
{
    char out[2048];
    const char *ubus = env_or("S1E_T_UBUS_BIN", "/bin/ubus");
    char *argv[] = { (char *)ubus, "call", "switch", "get.state", NULL };
    int rc = run_argv(argv, out, sizeof(out));

    if (rc != 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "读取开关状态失败 (rc=%d): %.180s", rc, out);
        rpc_tool_text(raw_id, msg, 1);
        return;
    }
    rpc_tool_text(raw_id, out[0] ? out : "{}", 0);
}

static void tool_set_switch(const char *raw_id, const char *args)
{
    int id = 0, state = -1;
    char payload[64], out[1024];
    const char *ubus = env_or("S1E_T_UBUS_BIN", "/bin/ubus");

    if (json_get_int(args, "id", &id) != 0 || id < 1 || id > 3) {
        rpc_tool_text(raw_id, "参数错误：id 必须为 1、2 或 3", 1);
        return;
    }
    if (json_get_int(args, "state", &state) != 0 || (state != 0 && state != 1)) {
        rpc_tool_text(raw_id, "参数错误：state 必须为 0（关）或 1（开）", 1);
        return;
    }

    snprintf(payload, sizeof(payload), "{\"id\":%d,\"state\":%d}", id, state);
    char *argv[] = { (char *)ubus, "call", "switch", "set.state", payload, NULL };
    int rc = run_argv(argv, out, sizeof(out));

    if (rc != 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "设置继电器 %d 失败 (rc=%d): %.160s", id, rc, out);
        rpc_tool_text(raw_id, msg, 1);
        return;
    }
    {
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "{\"ok\":true,\"id\":%d,\"state\":%d,\"ubus_output\":\"%.120s\"}",
                 id, state, out);
        rpc_tool_text(raw_id, msg, 0);
    }
}

static void tool_get_sensors(const char *raw_id)
{
    char p_pow[256], p_cur[256], p_tmp[256], p_per[256], p_dut[256], p_en[256];
    char s_pow[64] = "N/A", s_cur[64] = "N/A", s_tmp[64] = "N/A";
    char s_per[64] = "", s_dut[64] = "", s_en[64] = "";
    int brightness = -1;
    char out[512];

    sys_path(p_pow, sizeof(p_pow), "power_mw",   "/sys/devices/soc0/soc/soc:hlw8012/power_mw");
    sys_path(p_cur, sizeof(p_cur), "current_ua", "/sys/devices/soc0/soc/soc:hlw8012/current_ua");
    sys_path(p_tmp, sizeof(p_tmp), "temp_out",   "/sys/devices/system/cpu/cpufreq/temp_out");
    sys_path(p_per, sizeof(p_per), "pwm_period", "/sys/class/pwm/pwmchip0/pwm0/period");
    sys_path(p_dut, sizeof(p_dut), "pwm_duty",   "/sys/class/pwm/pwmchip0/pwm0/duty_cycle");
    sys_path(p_en,  sizeof(p_en),  "pwm_enable", "/sys/class/pwm/pwmchip0/pwm0/enable");

    read_file_str(p_pow, s_pow, sizeof(s_pow));
    read_file_str(p_cur, s_cur, sizeof(s_cur));
    read_file_str(p_tmp, s_tmp, sizeof(s_tmp));
    if (read_file_str(p_per, s_per, sizeof(s_per)) == 0 &&
        read_file_str(p_dut, s_dut, sizeof(s_dut)) == 0) {
        long per = atol(s_per), dut = atol(s_dut);
        read_file_str(p_en, s_en, sizeof(s_en));
        if (s_en[0] == '0') {
            brightness = 0;
        } else if (per > 0) {
            brightness = (int)((dut * 100L + per / 2) / per);
            if (brightness < 0) brightness = 0;
            if (brightness > 100) brightness = 100;
        }
    }

    snprintf(out, sizeof(out),
             "{\"power_mw\":\"%s\",\"current_ua\":\"%s\","
             "\"cpu_temp\":\"%s\",\"backlight_pct\":%d}",
             s_pow, s_cur, s_tmp, brightness);
    rpc_tool_text(raw_id, out, 0);
}

static void tool_set_backlight(const char *raw_id, const char *args)
{
    int pct = -1;
    char p_per[256], p_dut[256], p_en[256];
    char s_per[64], s_val[64];
    long period = 100000;

    if (json_get_int(args, "brightness", &pct) != 0 || pct < 0 || pct > 100) {
        rpc_tool_text(raw_id, "参数错误：brightness 必须为 0..100 的整数", 1);
        return;
    }

    sys_path(p_per, sizeof(p_per), "pwm_period", "/sys/class/pwm/pwmchip0/pwm0/period");
    sys_path(p_dut, sizeof(p_dut), "pwm_duty",   "/sys/class/pwm/pwmchip0/pwm0/duty_cycle");
    sys_path(p_en,  sizeof(p_en),  "pwm_enable", "/sys/class/pwm/pwmchip0/pwm0/enable");

    if (read_file_str(p_per, s_per, sizeof(s_per)) == 0 && atol(s_per) > 0)
        period = atol(s_per);

    long duty = (period * pct) / 100L;
    snprintf(s_val, sizeof(s_val), "%ld", duty);

    if (write_file_str(p_dut, s_val) != 0 ||
        write_file_str(p_en, pct > 0 ? "1" : "0") != 0) {
        rpc_tool_text(raw_id, "写入背光 PWM 失败", 1);
        return;
    }

    {
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "{\"ok\":true,\"brightness\":%d,\"duty_cycle\":%ld,\"period\":%ld}",
                 pct, duty, period);
        rpc_tool_text(raw_id, msg, 0);
    }
}

static void tool_beep(const char *raw_id, const char *args)
{
    char pattern[64] = "1";
    char p_beep[256];

    if (args)
        json_get_str(args, "pattern", pattern, sizeof(pattern));

    /* 仅允许安全字符，防止异常控制字写入 sysfs */
    for (size_t i = 0; pattern[i]; i++) {
        unsigned char c = (unsigned char)pattern[i];
        if (!(isalnum(c) || c == ',' || c == ' ' || c == '-' || c == '_')) {
            rpc_tool_text(raw_id, "参数错误：pattern 含非法字符", 1);
            return;
        }
    }

    sys_path(p_beep, sizeof(p_beep), "beeper", "/sys/devices/soc0/soc/soc:beeper/play");
    if (write_file_str(p_beep, pattern) != 0) {
        rpc_tool_text(raw_id, "写入蜂鸣器节点失败", 1);
        return;
    }
    rpc_tool_text(raw_id, "{\"ok\":true,\"beeped\":true}", 0);
}

static void tool_push_notify(const char *raw_id, const char *args)
{
    char title[128] = "", msg[512] = "", icon[32] = "bell", style[32] = "toast";
    char img_url[256] = "";
    char e_title[768], e_msg[3072], e_icon[192], e_style[192], e_img[1536];
    char body[6144], resp[1024];
    const char *host = env_or("S1E_T_NOTIFY_HOST", "127.0.0.1");
    int port = atoi(env_or("S1E_T_NOTIFY_PORT", "8080"));

    if (json_get_str(args, "title", title, sizeof(title)) != 0 || !title[0]) {
        rpc_tool_text(raw_id, "参数错误：缺少 title", 1);
        return;
    }
    json_get_str(args, "msg", msg, sizeof(msg));
    json_get_str(args, "icon", icon, sizeof(icon));
    json_get_str(args, "style", style, sizeof(style));
    json_get_str(args, "image_url", img_url, sizeof(img_url));

    s1e_json_escape(title, e_title, sizeof(e_title));
    s1e_json_escape(msg, e_msg, sizeof(e_msg));
    s1e_json_escape(icon, e_icon, sizeof(e_icon));
    s1e_json_escape(style, e_style, sizeof(e_style));
    s1e_json_escape(img_url, e_img, sizeof(e_img));

    if (img_url[0]) {
        snprintf(body, sizeof(body),
                 "{\"title\":\"%s\",\"msg\":\"%s\",\"icon\":\"%s\","
                 "\"style\":\"%s\",\"image_url\":\"%s\"}",
                 e_title, e_msg, e_icon, e_style, e_img);
    } else {
        snprintf(body, sizeof(body),
                 "{\"title\":\"%s\",\"msg\":\"%s\",\"icon\":\"%s\",\"style\":\"%s\"}",
                 e_title, e_msg, e_icon, e_style);
    }

    if (http_post_json(host, port, "/cgi-bin/api.cgi?action=push_notify",
                       body, resp, sizeof(resp)) != 0) {
        rpc_tool_text(raw_id, "调用本机 push_notify 失败", 1);
        return;
    }

    {
        const char *rb = strstr(resp, "\r\n\r\n");
        const char *summary = rb ? rb + 4 : resp;
        char out[1200];
        snprintf(out, sizeof(out), "{\"ok\":true,\"response\":\"%.400s\"}", summary);
        rpc_tool_text(raw_id, out, 0);
    }
}

static void tool_screenshot(const char *raw_id, const char *args)
{
    const char *snap_bin = getenv("S1E_T_SNAP_BIN");
    const char *snap_path = "/tmp/mcp_snap.bmp";
    int include_b64 = json_get_bool(args, "include_base64", 0);
    char out[512];
    struct stat st;

    if (!snap_bin || !*snap_bin) {
        if (access("/data/scripts/dev/snap_fast", X_OK) == 0)
            snap_bin = "/data/scripts/dev/snap_fast";
        else
            snap_bin = "/data/scripts/snap_fast";
    }

    char *argv[] = { (char *)snap_bin, (char *)snap_path, NULL };
    int rc = run_argv(argv, out, sizeof(out));
    if (rc != 0 || stat(snap_path, &st) != 0 || st.st_size <= 0) {
        char msg[256];
        snprintf(msg, sizeof(msg), "截屏失败 (rc=%d): %.160s", rc, out);
        rpc_tool_text(raw_id, msg, 1);
        return;
    }

    if (!include_b64) {
        char msg[256];
        snprintf(msg, sizeof(msg),
                 "{\"ok\":true,\"path\":\"%s\",\"bytes\":%ld}",
                 snap_path, (long)st.st_size);
        rpc_tool_text(raw_id, msg, 0);
        return;
    }

    /* 限制单次返回图像体积 <= 1MB，保护 14MB 内存红线 */
    if (st.st_size > 1024 * 1024) {
        rpc_tool_text(raw_id, "截图文件超过 1MB，请使用 include_base64=false", 1);
        return;
    }

    FILE *f = fopen(snap_path, "rb");
    if (!f) {
        rpc_tool_text(raw_id, "无法读取截图文件", 1);
        return;
    }
    unsigned char *buf = malloc((size_t)st.st_size);
    if (!buf) {
        fclose(f);
        rpc_tool_text(raw_id, "内存不足，无法编码截图", 1);
        return;
    }
    size_t n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);

    http_json_ok();
    printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"content\":["
           "{\"type\":\"image\",\"mimeType\":\"image/bmp\",\"data\":\"",
           raw_id);
    base64_encode_stdout(buf, n);
    printf("\"}],\"isError\":false}}\n");
    free(buf);
}

static void tool_get_camera_config(const char *raw_id)
{
    s1e_cam_cfg cfg;
    char esc[768], out[1024];
    int pages = s1e_engine_pages(NULL);

    s1e_camcfg_load(&cfg, NULL);
    if (pages > 0)
        cfg.total_pages = pages;
    if (cfg.camera_page > cfg.total_pages - 1)
        cfg.camera_page = cfg.total_pages - 1;

    s1e_json_escape(cfg.entity, esc, sizeof(esc));
    snprintf(out, sizeof(out),
             "{\"entity\":\"%s\",\"width\":%d,\"height\":%d,\"fps\":%d,"
             "\"camera_page\":%d,\"total_pages\":%d,\"screens\":%d}",
             esc, cfg.width, cfg.height, cfg.fps,
             cfg.camera_page, cfg.total_pages, s1e_count_screens(NULL));
    rpc_tool_text(raw_id, out, 0);
}

static void restart_cam_view_bg(void)
{
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        if (fork() > 0) _exit(0);
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) close(devnull);
        }
        execl("/bin/sh", "sh", "-c",
              "killall cam_view 2>/dev/null; sleep 1; "
              "nohup /data/scripts/dev/cam_view >/tmp/cam_view.log 2>&1 &",
              (char *)NULL);
        _exit(1);
    }
    if (pid > 0)
        waitpid(pid, NULL, 0);
}

static void tool_set_camera_config(const char *raw_id, const char *args)
{
    s1e_cam_cfg cfg;
    char ent[sizeof(cfg.entity)];
    int v, pages;
    int do_restart = json_get_bool(args, "restart", 0);

    s1e_camcfg_load(&cfg, NULL);

    if (json_get_str(args, "entity", ent, sizeof(ent)) == 0 && ent[0]) {
        if (!s1e_entity_valid(ent)) {
            rpc_tool_text(raw_id, "参数错误：entity 须为 camera.xxx 格式", 1);
            return;
        }
        snprintf(cfg.entity, sizeof(cfg.entity), "%s", ent);
    }
    if (json_get_int(args, "width", &v) == 0 && v >= 160 && v <= 1920)
        cfg.width = v;
    if (json_get_int(args, "height", &v) == 0 && v >= 120 && v <= 1080)
        cfg.height = v;
    if (json_get_int(args, "fps", &v) == 0 && v >= 1 && v <= 15)
        cfg.fps = v;
    if (json_get_int(args, "camera_page", &v) == 0 && v >= 0)
        cfg.camera_page = v;

    pages = s1e_engine_pages(NULL);
    if (pages > 0) cfg.total_pages = pages;
    if (cfg.total_pages < 1) cfg.total_pages = 1;
    if (cfg.camera_page > cfg.total_pages - 1)
        cfg.camera_page = cfg.total_pages - 1;

    if (s1e_camcfg_write(&cfg, NULL) != 0) {
        rpc_tool_text(raw_id, "写入 cam_config.json 失败", 1);
        return;
    }
    if (do_restart && !getenv("S1E_T_MOCK_ROOT"))
        restart_cam_view_bg();

    {
        char esc[768], out[1024];
        s1e_json_escape(cfg.entity, esc, sizeof(esc));
        snprintf(out, sizeof(out),
                 "{\"ok\":true,\"restarted\":%s,\"entity\":\"%s\","
                 "\"width\":%d,\"height\":%d,\"fps\":%d,"
                 "\"camera_page\":%d,\"total_pages\":%d}",
                 do_restart ? "true" : "false", esc,
                 cfg.width, cfg.height, cfg.fps,
                 cfg.camera_page, cfg.total_pages);
        rpc_tool_text(raw_id, out, 0);
    }
}

static void tool_get_system_status(const char *raw_id)
{
    char p_mem[256], p_up[256];
    char mem[512] = "", up[128] = "", df_out[1024] = "", wifi[512] = "";
    char procs[256] = "";
    char summary[3072];

    sys_path(p_mem, sizeof(p_mem), "meminfo", "/proc/meminfo");
    sys_path(p_up,  sizeof(p_up),  "uptime",  "/proc/uptime");

    /* 读取内存关键行 */
    {
        FILE *f = fopen(p_mem, "r");
        if (f) {
            char line[128];
            size_t pos = 0;
            while (fgets(line, sizeof(line), f)) {
                if (strncmp(line, "MemTotal:", 9) == 0 ||
                    strncmp(line, "MemFree:", 8) == 0 ||
                    strncmp(line, "MemAvailable:", 13) == 0) {
                    pos += (size_t)snprintf(mem + pos, sizeof(mem) - pos, "%s", line);
                    if (pos + 1 >= sizeof(mem)) break;
                }
            }
            fclose(f);
        }
    }
    read_file_str(p_up, up, sizeof(up));

    if (!getenv("S1E_T_MOCK_ROOT")) {
        char *df_argv[] = { "df", "-h", "/data", "/tmp", NULL };
        run_argv(df_argv, df_out, sizeof(df_out));

        char *wpa_argv[] = { "wpa_cli", "-i", "wlan0", "status", NULL };
        if (run_argv(wpa_argv, wifi, sizeof(wifi)) != 0)
            snprintf(wifi, sizeof(wifi), "unavailable");

        const char *names[] = {
            "s1e_standalone_app", "ha_daemon", "cam_view", "httpd", "ubusd"
        };
        size_t pos = 0;
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
            char pid_out[64];
            char *p_argv[] = { "pidof", (char *)names[i], NULL };
            int alive = (run_argv(p_argv, pid_out, sizeof(pid_out)) == 0 && pid_out[0]);
            pos += (size_t)snprintf(procs + pos, sizeof(procs) - pos, "%s%s=%s",
                                    i ? ", " : "", names[i], alive ? "up" : "down");
        }
    } else {
        snprintf(df_out, sizeof(df_out), "mock");
        snprintf(wifi, sizeof(wifi), "mock");
        snprintf(procs, sizeof(procs), "mock");
    }

    snprintf(summary, sizeof(summary),
             "uptime: %s\n"
             "memory:\n%s"
             "processes: %s\n"
             "disk:\n%s\n"
             "wifi:\n%s",
             up[0] ? up : "N/A",
             mem[0] ? mem : "N/A\n",
             procs,
             df_out,
             wifi);
    rpc_tool_text(raw_id, summary, 0);
}

/* ---------------- MCP 协议路由 ---------------- */

static void handle_initialize(const char *raw_id)
{
    http_json_ok();
    printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{"
           "\"protocolVersion\":\"" MCP_PROTOCOL_VER "\","
           "\"capabilities\":{\"tools\":{}},"
           "\"serverInfo\":{\"name\":\"" MCP_SERVER_NAME "\","
           "\"version\":\"" MCP_SERVER_VERSION "\"}}}\n",
           raw_id);
}

static void handle_tools_list(const char *raw_id)
{
    http_json_ok();
    printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"tools\":["
           "{\"name\":\"s1e_get_switches\","
           "\"description\":\"读取 Aqara S1E 3 路物理继电器开关的当前状态\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"

           "{\"name\":\"s1e_set_switch\","
           "\"description\":\"控制 Aqara S1E 指定通道的物理继电器开关\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
           "\"id\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":3,\"description\":\"开关通道 (1-3)\"},"
           "\"state\":{\"type\":\"integer\",\"enum\":[0,1],\"description\":\"0=关, 1=开\"}"
           "},\"required\":[\"id\",\"state\"]}},"

           "{\"name\":\"s1e_get_sensors\","
           "\"description\":\"读取实时功率(mW)、电流(uA)、CPU温度和背光亮度百分比\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"

           "{\"name\":\"s1e_set_backlight\","
           "\"description\":\"设置 S1E 屏幕背光亮度 (0-100)\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
           "\"brightness\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100}"
           "},\"required\":[\"brightness\"]}},"

           "{\"name\":\"s1e_beep\","
           "\"description\":\"触发 S1E 内置蜂鸣器提示音\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
           "\"pattern\":{\"type\":\"string\",\"description\":\"蜂鸣模式，默认 1\"}"
           "}}},"

           "{\"name\":\"s1e_push_notify\","
           "\"description\":\"向 S1E 屏幕推送横幅(toast)或全屏(fullscreen)通知弹窗\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
           "\"title\":{\"type\":\"string\",\"description\":\"通知标题\"},"
           "\"msg\":{\"type\":\"string\",\"description\":\"通知正文\"},"
           "\"icon\":{\"type\":\"string\",\"description\":\"图标名，如 bell/door\"},"
           "\"style\":{\"type\":\"string\",\"enum\":[\"toast\",\"fullscreen\"]},"
           "\"image_url\":{\"type\":\"string\",\"description\":\"可选配图 URL\"}"
           "},\"required\":[\"title\"]}},"

           "{\"name\":\"s1e_screenshot\","
           "\"description\":\"截取 S1E 当前屏幕画面，默认返回文件路径，设 include_base64=true 返回 BMP 图像\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
           "\"include_base64\":{\"type\":\"boolean\",\"default\":false}"
           "}}},"

           "{\"name\":\"s1e_get_camera_config\","
           "\"description\":\"读取当前 HA 摄像头配置及自动推导的屏幕总页数\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}},"

           "{\"name\":\"s1e_set_camera_config\","
           "\"description\":\"更新 HA 摄像头显示配置并可选重启 cam_view\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{"
           "\"entity\":{\"type\":\"string\",\"description\":\"HA 摄像头实体 ID (camera.xxx)\"},"
           "\"width\":{\"type\":\"integer\",\"minimum\":160,\"maximum\":1920},"
           "\"height\":{\"type\":\"integer\",\"minimum\":120,\"maximum\":1080},"
           "\"fps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":15},"
           "\"camera_page\":{\"type\":\"integer\",\"minimum\":0},"
           "\"restart\":{\"type\":\"boolean\",\"default\":false}"
           "}}},"

           "{\"name\":\"s1e_get_system_status\","
           "\"description\":\"只读查询 S1E 内存、运行时间、磁盘、核心进程和 Wi-Fi 状态\","
           "\"inputSchema\":{\"type\":\"object\",\"properties\":{}}}"
           "]}}\n", raw_id);
}

static void handle_tools_call(const char *raw_id, const char *params)
{
    char name[64] = "";
    const char *args;

    if (!params || json_get_str(params, "name", name, sizeof(name)) != 0 || !name[0]) {
        rpc_error(raw_id, -32602, "missing params.name");
        return;
    }

    args = json_obj_find(params, "arguments");
    if (!args || *skip_ws(args) != '{')
        args = "{}";

    if (strcmp(name, "s1e_get_switches") == 0)      { tool_get_switches(raw_id); return; }
    if (strcmp(name, "s1e_set_switch") == 0)        { tool_set_switch(raw_id, args); return; }
    if (strcmp(name, "s1e_get_sensors") == 0)       { tool_get_sensors(raw_id); return; }
    if (strcmp(name, "s1e_set_backlight") == 0)     { tool_set_backlight(raw_id, args); return; }
    if (strcmp(name, "s1e_beep") == 0)              { tool_beep(raw_id, args); return; }
    if (strcmp(name, "s1e_push_notify") == 0)       { tool_push_notify(raw_id, args); return; }
    if (strcmp(name, "s1e_screenshot") == 0)        { tool_screenshot(raw_id, args); return; }
    if (strcmp(name, "s1e_get_camera_config") == 0) { tool_get_camera_config(raw_id); return; }
    if (strcmp(name, "s1e_set_camera_config") == 0) { tool_set_camera_config(raw_id, args); return; }
    if (strcmp(name, "s1e_get_system_status") == 0) { tool_get_system_status(raw_id); return; }

    rpc_error(raw_id, -32602, "unknown tool");
}

/* ---------------- POST 读取与主入口 ---------------- */

static int read_post_body(char *buf, size_t cap)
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

int main(void)
{
    const char *method_http = env_or("REQUEST_METHOD", "POST");
    static char body[MAX_POST_BODY];
    char raw_id[128] = "";
    char rpc_method[64] = "";
    int has_id;

    if (strcmp(method_http, "OPTIONS") == 0) {
        printf("Status: 204 No Content\r\n");
        printf("Allow: GET, POST, OPTIONS\r\n");
        printf("\r\n");
        return 0;
    }

    if (strcmp(method_http, "GET") == 0) {
        http_json_ok();
        printf("{\"name\":\"" MCP_SERVER_NAME "\","
               "\"version\":\"" MCP_SERVER_VERSION "\","
               "\"protocolVersion\":\"" MCP_PROTOCOL_VER "\","
               "\"transport\":\"streamable-http\","
               "\"endpoint\":\"/cgi-bin/mcp_cgi\"}\n");
        return 0;
    }

    if (strcmp(method_http, "POST") != 0) {
        http_status_hdr(405, "Method Not Allowed", "application/json; charset=utf-8");
        printf("{\"error\":\"method not allowed\"}\n");
        return 0;
    }

    if (read_post_body(body, sizeof(body)) != 0 || *skip_ws(body) != '{') {
        rpc_error(NULL, -32700, "parse error");
        return 0;
    }

    has_id = json_extract_raw_id(body, raw_id, sizeof(raw_id));
    if (has_id < 0) {
        rpc_error(NULL, -32600, "invalid id");
        return 0;
    }

    if (json_get_str(body, "method", rpc_method, sizeof(rpc_method)) != 0 || !rpc_method[0]) {
        rpc_error(has_id ? raw_id : NULL, -32600, "missing method");
        return 0;
    }

    /* JSON-RPC Notification（无 id）：按 MCP Streamable HTTP 规范返回 202 Accepted */
    if (has_id == 0) {
        http_status_hdr(202, "Accepted", NULL);
        return 0;
    }

    if (strcmp(rpc_method, "initialize") == 0) {
        handle_initialize(raw_id);
        return 0;
    }
    if (strcmp(rpc_method, "ping") == 0) {
        http_json_ok();
        printf("{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{}}\n", raw_id);
        return 0;
    }
    if (strcmp(rpc_method, "tools/list") == 0) {
        handle_tools_list(raw_id);
        return 0;
    }
    if (strcmp(rpc_method, "tools/call") == 0) {
        handle_tools_call(raw_id, json_obj_find(body, "params"));
        return 0;
    }

    rpc_error(raw_id, -32601, "method not found");
    return 0;
}
