#!/bin/sh
# ==============================================================================
# Aqara S1E —— 设备侧离线刷机脚本（第一阶段：刷入支持 Telnet 的修改版基础固件）
#
# 在 S1E 上执行（串口 root shell 或 Telnet 终端）。固件全部从电脑本地镜像拉取，
# 不访问 GitHub / SourceForge。
#
# 用法:
#   sh device_flash.sh http://192.168.1.100:8000
#
# 前置条件:
#   - 电脑端已在 flash/ 目录运行 serve.sh
#   - S1E 与电脑在同一局域网，且 S1E 能访问该地址
#   - 已按 README 第一部分完成 U-Boot 中断、删除 /misc/passwd、reboot
# ==============================================================================

set -e

BASE="${1:-}"
if [ -z "$BASE" ]; then
    echo "用法: sh device_flash.sh http://<电脑IP>:<端口>" >&2
    exit 1
fi
BASE="${BASE%/}"

MODEL="AH_S1E"
VERSION="2.2.2_0006"
WORK="/tmp/s1e_flash"

echo "========================================================"
echo "  Aqara S1E 离线刷机  (固件源: $BASE)"
echo "========================================================"

mkdir -p "$WORK"

# ---------------------------------------------------------------------------
# 1. 取可用的 curl
# ---------------------------------------------------------------------------
CURL=""
if [ -x /tmp/curl ]; then
    CURL="/tmp/curl"
elif [ -x /data/scripts/curl ]; then
    CURL="/data/scripts/curl"
elif command -v curl >/dev/null 2>&1; then
    CURL="curl"
fi

if [ -z "$CURL" ]; then
    echo "[*] 设备上没有 curl，从本地镜像取 ARM 静态版..."
    wget -O /tmp/curl "$BASE/binaries/curl" 2>/dev/null \
        || curl -s -o /tmp/curl "$BASE/binaries/curl" 2>/dev/null \
        || true
    chmod a+x /tmp/curl 2>/dev/null || true
    if [ -x /tmp/curl ]; then
        CURL="/tmp/curl"
    else
        echo "[!] 取 curl 失败。请确认电脑端 HTTP 服务可访问。" >&2
        exit 1
    fi
fi
echo "[+] curl 就绪: $CURL"

# ---------------------------------------------------------------------------
# 2. 取离线版刷机脚本
# ---------------------------------------------------------------------------
echo "[*] 下载 s1e_update_local.sh ..."
$CURL -s -k -L --connect-timeout 10 -m 60 \
    -o "$WORK/s1e_update_local.sh" "$BASE/scripts/s1e_update_local.sh"
if [ ! -s "$WORK/s1e_update_local.sh" ]; then
    echo "[!] 下载 s1e_update_local.sh 失败。" >&2
    exit 1
fi
chmod a+x "$WORK/s1e_update_local.sh"

# ---------------------------------------------------------------------------
# 3. 执行刷机（固件由脚本自身从 $BASE/firmware 拉取并校验 md5）
# ---------------------------------------------------------------------------
echo "[*] 开始刷机（kernel + 修改版 rootfs）..."
echo "[*] 预计耗时 1~3 分钟，中途请勿断电。"
echo

S1E_FIRMWARE_URL="$BASE/firmware" sh "$WORK/s1e_update_local.sh"
RC=$?

echo
if [ "$RC" -eq 0 ]; then
    echo "========================================================"
    echo "  刷机成功。请手动重启设备（reboot）。"
    echo "  重启后 S1E 将常驻开启 Telnet 23 端口。"
    echo "  第二阶段（装自研 GUI）请在 Telnet 中执行:"
    echo "    sh install_local.sh $BASE"
    echo "========================================================"
else
    echo "[!] 刷机返回码 $RC，请检查上方输出。" >&2
fi
exit "$RC"
