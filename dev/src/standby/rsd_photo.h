/*
 * rsd_photo — 自定义待机照片加载器（支持 JPG / PNG，自动居中裁剪缩放至 480x480）
 *
 * 自动监听以下路径（上传新照片后 1 秒内热更新）：
 *   1. /data/scripts/dev/standby_photo.jpg
 *   2. /data/scripts/dev/standby_photo.png
 *   3. /data/scripts/dev%2Fstandby_photo.jpg（兼容 api.cgi upload_file）
 *   4. /data/scripts/dev%2Fstandby_photo.png
 */

#ifndef RSD_PHOTO_H
#define RSD_PHOTO_H

#include "rsd_data.h"
#include "rsd_gfx.h"
#include <time.h>

/* 检查照片文件是否更新并解码；返回 1 表示有可用照片，0 表示暂无 */
int  rsd_photo_check_reload(void);

/* 渲染「自定义照片」待机模板（无照片时渲染内置极光渐变兜底 + 上传提示） */
void rsd_render_photo_standby(rsd_canvas *cv, const struct tm *t,
                              const rsd_state *st, int is_red_mode,
                              const rsd_palette *p);

#endif /* RSD_PHOTO_H */
