/*
 * s1e_conf — 读取设备上的 ha_config.json
 *
 * 只做一件事：从作者的配置文件里取出 ha_url 和 ha_token。
 * 刻意不引入 JSON 解析库——这个文件结构固定且极简，
 * 用字符串扫描足够，少一个依赖就少一分在设备上出问题的可能。
 *
 * 安全：令牌只在本进程内存中使用，不写日志、不回显。
 */

#ifndef S1E_CONF_H
#define S1E_CONF_H

#include <stddef.h>

#define S1E_CONF_PATH  "/data/scripts/ha_config.json"
#define S1E_CAMCFG_PATH "/data/scripts/dev/cam_config.json"
#define S1E_HAURL_MAX 128
#define S1E_TOKEN_MAX 256

typedef struct {
    char url[S1E_HAURL_MAX];
    char token[S1E_TOKEN_MAX];
} s1e_ha_conf;

/* cam_view 的运行参数。全部可从 /data/scripts/dev/cam_config.json 读取，
 * 命令行参数可以覆盖其中任意一项。 */
typedef struct {
    char entity[128];      /* 要显示的 HA 摄像头实体 */
    int  fps;              /* 帧率上限 */
    int  width, height;    /* 向摄像头请求的分辨率 */
    int  camera_page;      /* 摄像头所在屏，0 起算 */
    int  total_pages;      /* 总屏数 */
} s1e_cam_cfg;

/*
 * 读取摄像头配置。文件不存在时填入默认值并返回 0（不是错误——
 * 用户可能只想用命令行参数跑）。
 */
int s1e_camcfg_load(s1e_cam_cfg *cfg, const char *path);

/*
 * 从 layout_p0.json 数出屏幕数量。
 * 用 "components": 计数——每块屏恰好有一个该键，比匹配屏 id 稳妥。
 * 找不到文件时返回 -1。
 */
int s1e_count_screens(const char *layout_path);

/*
 * 算出引擎实际的总页数：屏数 + 1。
 *
 * 实测引擎在 3 屏时报告 pages=4，4 屏时可翻到 page 4。
 * 多出来的那一页是最后一屏「自动对接全量 HA 设备库与系统控制」，
 * 不在 layout 的 screens 数组里。
 *
 * 这个换算以前要用户自己填 total_pages，填错就会导致 cam_view
 * 的翻页追踪与引擎错位（一个卡在摄像头页不退出，另一个继续画自己的页，
 * 两个进程抢同一块显存表现为花屏）。所以改为从布局自动推导。
 */
int s1e_engine_pages(const char *layout_path);

/* 校验摄像头实体名是否合法（须为 camera.<[a-zA-Z0-9_]+>，防止路径穿越或头注入） */
int s1e_entity_valid(const char *entity);

/* 把 cfg 里的全部字段写盘。设置页保存走这里。 */
int s1e_camcfg_write(const s1e_cam_cfg *cfg, const char *path);

/*
 * 写入一份默认配置，只指定摄像头实体。
 * 仅供 cam_view --write-config 使用——它只用来「选定摄像头」，
 * 其余字段保持默认值。设置页保存请用 s1e_camcfg_write。
 */
int s1e_camcfg_write_default(const char *path, const char *entity);

/*
 * 极简 JSON 取值。刻意不做完整 JSON 解析——配置文件结构固定且扁平，
 * 字符串扫描足够，少一个依赖就少一分在设备上出问题的可能。
 */
int s1e_json_get_string(const char *json, const char *key,
                        char *out, size_t out_len);
int s1e_json_get_int(const char *json, const char *key, int def);

/* 把字符串转义成合法 JSON 字符串内容（不含外层引号），out 需留足 6 倍空间 */
void s1e_json_escape(const char *in, char *out, size_t out_len);

/*
 * 读取配置。成功返回 0；文件不存在或字段缺失返回 -1。
 * 只在出错时 fprintf 到 stderr，不打印 token 内容。
 */
int s1e_conf_load(s1e_ha_conf *out, const char *path);

/*
 * 从 ha_url 拆出 host 与 port。
 * "http://10.0.0.4:8123" -> ("10.0.0.4", 8123)
 * 无端口时用 default_port。成功返回 0。
 */
int s1e_conf_split_url(const char *url, char *host, int host_len, int *port,
                       int default_port);

#endif /* S1E_CONF_H */
