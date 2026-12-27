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

# 幂等给 index.html 注入 StandByRSD 主题样式、夜间红切换按钮与「待机画面设置」入口
python3 - "$STAGE/index.html" "$ROOT/dev/src/standby/rsd_web_theme.css" <<'PY'
import re, sys
p, css_path = sys.argv[1], sys.argv[2]
html = open(p, "r", encoding="utf-8").read()
css = open(css_path, "r", encoding="utf-8").read()

# 1. 幂等注入 StandByRSD CSS 主题（放在 </style> 之前）
css_block = f"/* RSD-WEB-THEME-BEGIN */\n{css}\n/* RSD-WEB-THEME-END */\n"
if "/* RSD-WEB-THEME-BEGIN */" in html:
    html = re.sub(r"/\* RSD-WEB-THEME-BEGIN \*/[\s\S]*?/\* RSD-WEB-THEME-END \*/\n?", css_block, html, count=1)
else:
    html = html.replace("</style>", css_block + "  </style>", 1)

# 2. 幂等注入「待机画面设置」与「夜间红/经典黑」切换按钮
marker = "首页可视化排版编辑器</button>"
btn = '\n      <a class="tab-btn" style="text-decoration:none;background:rgba(255,159,10,0.14);color:#ff9f0a;border-color:rgba(255,159,10,0.35);" href="/standby_settings.html">🖼️ 待机画面设置</a>'
if "standby_settings.html" not in html and marker in html:
    html = html.replace(marker, marker + btn, 1)

toggle_marker = '在线运行中</span>'
toggle_btn = '\n      <button class="rsd-theme-toggle" id="rsdThemeToggle" type="button" onclick="window.__toggleRsdTheme()">🌙 夜间红</button>'
if 'id="rsdThemeToggle"' not in html and toggle_marker in html:
    html = html.replace(toggle_marker, toggle_marker + toggle_btn, 1)

# 3. 幂等注入主题持久化脚本
js_block = """<!-- RSD-THEME-JS-BEGIN -->
<script>
(function(){
  function apply(m){
    if(m==='red') document.documentElement.setAttribute('data-rsd-theme','red');
    else document.documentElement.removeAttribute('data-rsd-theme');
    var b=document.getElementById('rsdThemeToggle');
    if(b) b.textContent=(m==='red')?'☀️ 经典黑':'🌙 夜间红';
  }
  window.__toggleRsdTheme=function(){
    var next=(localStorage.getItem('rsd_web_theme')==='red')?'classic':'red';
    localStorage.setItem('rsd_web_theme',next);
    apply(next);
  };
  apply(localStorage.getItem('rsd_web_theme')||'classic');
})();
</script>
<!-- RSD-THEME-JS-END -->
"""
if "<!-- RSD-THEME-JS-BEGIN -->" in html:
    html = re.sub(r"<!-- RSD-THEME-JS-BEGIN -->[\s\S]*?<!-- RSD-THEME-JS-END -->\n?", js_block, html, count=1)
else:
    html = html.replace("</body>", js_block + "</body>", 1)

open(p, "w", encoding="utf-8").write(html)
print("[+] 已向 index.html 注入 StandByRSD 风格主题与夜间红切换")
PY

# 更新包内与仓库根的 version.json
VERSION="v2.8.1"
VER_CODE=20261227
REL_DATE="2026-12-27"

python3 - "$ROOT/version.json" "$STAGE/version.json" "$VERSION" "$VER_CODE" "$REL_DATE" <<'PY'
import json, sys
root_v, stage_v, ver, code, rdate = sys.argv[1:6]
d = json.load(open(root_v, "r", encoding="utf-8"))
d["version"] = ver
d["version_code"] = int(code)
d["release_date"] = rdate
d["title"] = f"{ver} StandByRSD 全中文 30FPS 界面 + 5 套待机模板 + layout_p0 热重载 + MCP 服务端整合版"
d["changelog"] = (
    "1. StandByRSD 全中文 30FPS 原生替换引擎：抗锯齿中文矢量点阵字库、经典黑/夜间红双主题与 30FPS 顺滑翻页动画\n"
    "2. 5 套可切换待机画面模板：世界地图（含实时晨昏线）、自定义照片（支持 8080 网页 480x480 裁剪上传）、数字时钟、方形表盘、时钟日历\n"
    "3. 打通可视化排版编辑器（layout_p0.json 热重载）：保存后 1 秒内自动生效，并保留经典四宫格综合卡片页与 HA 空调/窗帘/风扇/除湿/场景/媒体专精页\n"
    "4. 新增 8080 网页待机设置页（/standby_settings.html）与配置热重载，支持随时更换模板、城市、护眼模式与自定义照片\n"
    "5. 内置零常驻 MCP Streamable HTTP 服务端（/cgi-bin/mcp_cgi）与摄像头查看/设置模块（cam_view + cam_cgi）\n"
    "6. 修复 safe_png_recv 分包边界、cam_cgi 安全加固与 post_init.sh SIGSTOP 冻结防抢屏看门狗"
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
