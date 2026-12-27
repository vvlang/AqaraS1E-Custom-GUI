#!/bin/sh
# build_release_bundle.sh — 将自研 StandByRSD + MCP + Camera 整合打包进刷机发布包
#
# 产出：
#   - release/s1e_custom_gui_latest.tar.gz (+ .sha256)
#   - flash/gui/s1e_custom_gui_latest.tar.gz (+ .sha256)
#   - version.json (同步版本号与包体积)

set -eu

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BASE_TAR="$ROOT/release/s1e_custom_gui_latest.tar.gz"
BUILD_DIR="$ROOT/dev/build/dynamic"
STAGE="$(mktemp -d /tmp/s1e_bundle.XXXXXX)"
trap 'rm -rf "$STAGE"' EXIT

echo "[1/5] 校验交叉编译产物..."
for bin in standby_rsd mcp_cgi cam_cgi cam_view safe_png_recv snap_fast http_body_strip; do
    if [ ! -f "$BUILD_DIR/$bin" ]; then
        echo "[-] 缺少 $BUILD_DIR/$bin，请先运行 (cd dev && make)" >&2
        exit 1
    fi
done

echo "[2/5] 解压基础 GUI 包到暂存目录..."
tar -xzf "$BASE_TAR" -C "$STAGE"

echo "[3/5] 注入自研二进制、Web 设置页与启动守护补丁..."
mkdir -p "$STAGE/dev"
cp -f "$BUILD_DIR/standby_rsd"             "$STAGE/dev/standby_rsd"
cp -f "$BUILD_DIR/mcp_cgi"                 "$STAGE/dev/mcp_cgi"
cp -f "$BUILD_DIR/cam_cgi"                 "$STAGE/dev/cam_cgi"
cp -f "$BUILD_DIR/cam_view"                "$STAGE/dev/cam_view"
cp -f "$ROOT/dev/src/standby/standby_settings.html" "$STAGE/dev/standby_settings.html"
cp -f "$ROOT/dev/src/camera/cam_settings.html"      "$STAGE/dev/cam_settings.html"
chmod +x "$STAGE/dev/standby_rsd" "$STAGE/dev/mcp_cgi" "$STAGE/dev/cam_cgi" "$STAGE/dev/cam_view"

# 用本仓库修复后的 safe_png_recv 替换旧版
cp -f "$BUILD_DIR/safe_png_recv" "$STAGE/safe_png_recv"
chmod +x "$STAGE/safe_png_recv"

# 幂等给 post_init.sh 打上 StandByRSD + MCP + Camera 自启动/守护补丁
if ! grep -q "S1E-DEV-EXT BEGIN" "$STAGE/post_init.sh"; then
    python3 "$ROOT/dev/tools/patch_boot_autostart.py" --dir "$STAGE"
else
    echo "[*] post_init.sh 已含自研启动补丁，跳过"
fi

# 幂等给 index.html 注入 StandByRSD 主题样式、内嵌待机 Tab、夜间红切换与旧选项精简
python3 "$ROOT/dev/tools/patch_index_rsd.py" "$STAGE/index.html"

# 更新包内与仓库根的 version.json
VERSION="v3.0.0"
VER_CODE=20261227
REL_DATE="2026-12-27"

python3 - "$ROOT/version.json" "$STAGE/version.json" "$VERSION" "$VER_CODE" "$REL_DATE" <<'PY'
import json, sys
root_v, stage_v, ver, code, rdate = sys.argv[1:6]
d = json.load(open(root_v, "r", encoding="utf-8"))
d["version"] = ver
d["version_code"] = int(code)
d["release_date"] = rdate
d["title"] = f"{ver} StandByRSD 全套固定美学模板页（灯控/窗帘/空调/地暖/除湿/净化/扫地机/场景）整合版"
d["changelog"] = (
    "1. 全套 10 个 StandByRSD 固定美学域模板页：综合首页、灯控（自适应 2/4/6 卡片+分页+全开全关）、窗帘、空调、地暖、除湿加湿、净化新风、扫地机、场景、媒体\n"
    "2. 多设备优雅呈现：单页多台设备自动顶部胶囊栏一键切换，无对应实体时自动隐藏空页面\n"
    "3. 8080 后台全面 StandByRSD 化（支持经典黑/夜间红切换），原自由像素编辑器升级为「模板页面与设备管理器」，支持开关/排序/按页分配实体 1 秒热生效\n"
    "4. 5 套待机画面模板（世界地图/自定义照片/数字时钟/方形表盘/时钟日历）内嵌为原生 Tab\n"
    "5. StandByRSD 原生接管 RESTful 屏幕通知/门铃抓拍弹窗、高温告警与 4 位 PIN 安全密码锁\n"
    "6. 内置零常驻 MCP Streamable HTTP 服务端与摄像头模块"
)
for out in (root_v, stage_v):
    open(out, "w", encoding="utf-8").write(json.dumps(d, ensure_ascii=False, indent=2) + "\n")
PY

echo "[4/5] 重新打包 release/s1e_custom_gui_latest.tar.gz 并生成 SHA256..."
OUT_TAR="$ROOT/release/s1e_custom_gui_latest.tar.gz"
OUT_SHA="$ROOT/release/s1e_custom_gui_latest.tar.gz.sha256"
COPYFILE_DISABLE=1 tar --no-xattrs -czf "$OUT_TAR" -C "$STAGE" . 2>/dev/null || \
    COPYFILE_DISABLE=1 tar -czf "$OUT_TAR" -C "$STAGE" .

SIZE=$(wc -c < "$OUT_TAR" | tr -d ' ')
python3 - "$ROOT/version.json" "$SIZE" <<'PY'
import json, sys
p, sz = sys.argv[1], int(sys.argv[2])
d = json.load(open(p, "r", encoding="utf-8"))
d["tarball_size_bytes"] = sz
open(p, "w", encoding="utf-8").write(json.dumps(d, ensure_ascii=False, indent=2) + "\n")
PY

(cd "$ROOT/release" && shasum -a 256 s1e_custom_gui_latest.tar.gz > s1e_custom_gui_latest.tar.gz.sha256)

echo "[5/5] 同步到离线刷机镜像 flash/gui/..."
mkdir -p "$ROOT/flash/gui"
cp -f "$OUT_TAR" "$ROOT/flash/gui/s1e_custom_gui_latest.tar.gz"
cp -f "$OUT_SHA" "$ROOT/flash/gui/s1e_custom_gui_latest.tar.gz.sha256"

echo "[+] 打包完成: $OUT_TAR ($SIZE bytes)"
cat "$OUT_SHA"
