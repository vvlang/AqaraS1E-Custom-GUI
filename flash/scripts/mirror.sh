#!/bin/sh
# ==============================================================================
# Aqara S1E —— 刷机镜像重建脚本
#
# 固件二进制不入 git（体积 ~570MB）。用本脚本从源头重新拉取并校验。
#
# 用法:
#   ./mirror.sh            # 拉取缺失的文件（已存在的跳过）
#   ./mirror.sh --verify   # 拉取后按 MANIFEST.sha256 逐文件校验
#
# 数据源:
#   - 固件 / 脚本 : https://github.com/niceboygithub/AqaraSmartSwitchS1E
#   - 静态 curl   : http://master.dl.sourceforge.net/project/aqarahub/binutils/curl?viasf=1
#   - GUI 发布包  : https://github.com/vvlang/AqaraS1E-Custom-GUI
# ==============================================================================

set -e

FLASH_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "$FLASH_DIR"

UPSTREAM_BASE="https://raw.githubusercontent.com/niceboygithub/AqaraSmartSwitchS1E/master"
SF_CURL_URL="http://master.dl.sourceforge.net/project/aqarahub/binutils/curl?viasf=1"
GUI_BASE="https://raw.githubusercontent.com/vvlang/AqaraS1E-Custom-GUI/main/release"

VERIFY=0
[ "$1" = "--verify" ] && VERIFY=1

fetch() {
    # fetch <url> <dest>
    URL="$1"
    DEST="$2"
    [ -s "$DEST" ] && return 0
    mkdir -p "$(dirname "$DEST")"
    echo "  ↓ $DEST"
    if ! curl -sfL --retry 4 --retry-delay 2 --connect-timeout 15 -o "$DEST.part" "$URL"; then
        rm -f "$DEST.part"
        echo "  ! 失败: $URL" >&2
        return 1
    fi
    mv "$DEST.part" "$DEST"
}

echo "==> 1/4 上游仓库（niceboygithub/AqaraSmartSwitchS1E）"
if [ -f upstream.filelist ]; then
    while IFS= read -r P; do
        [ -z "$P" ] && continue
        fetch "$UPSTREAM_BASE/$P" "upstream/$P" || echo "  ! 跳过 $P"
    done < upstream.filelist
else
    echo "  ! 缺少 upstream.filelist，请先执行:"
    echo "    curl -sfL 'https://api.github.com/repos/niceboygithub/AqaraSmartSwitchS1E/git/trees/master?recursive=1' \\"
    echo "      | python3 -c \"import json,sys;d=json.load(sys.stdin);print('\\n'.join(e['path'] for e in d['tree'] if e['type']=='blob'))\" > upstream.filelist"
fi

echo "==> 2/4 固件整理到 firmware/"
if [ -d upstream/firmwares ]; then
    rsync -a upstream/firmwares/ firmware/
    rm -rf upstream/firmwares
fi

echo "==> 3/4 静态 curl 与 GUI 发布包"
fetch "$SF_CURL_URL" "binaries/curl"
chmod +x binaries/curl 2>/dev/null || true
fetch "$GUI_BASE/s1e_custom_gui_latest.tar.gz" "gui/s1e_custom_gui_latest.tar.gz"
fetch "$GUI_BASE/s1e_custom_gui_latest.tar.gz.sha256" "gui/s1e_custom_gui_latest.tar.gz.sha256"

echo "==> 4/4 本仓库脚本同步"
cp -f ../install.sh scripts/install.sh
cp -f ../release/s1e_custom_gui_latest.tar.gz gui/ 2>/dev/null || true
cp -f ../release/s1e_custom_gui_latest.tar.gz.sha256 gui/ 2>/dev/null || true

if [ "$VERIFY" -eq 1 ]; then
    echo
    echo "==> 校验 MANIFEST.sha256"
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum -c MANIFEST.sha256
    else
        shasum -a 256 -c MANIFEST.sha256
    fi
fi

echo
echo "==> 完成。镜像目录: $FLASH_DIR"
du -sh "$FLASH_DIR" 2>/dev/null || true
