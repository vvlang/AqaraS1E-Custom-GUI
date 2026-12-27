#!/bin/sh
# ==============================================================================
# Aqara S1E —— 电脑侧本地镜像服务器
#
# 在 flash/ 目录上开一个静态 HTTP 服务，供 S1E 通过局域网拉取刷机固件，
# 彻底摆脱对 GitHub / SourceForge 的依赖。
#
# 用法:
#   ./serve.sh              # 默认 8000 端口
#   ./serve.sh 9000         # 指定端口
#
# 启动后把打印出来的「设备侧命令」粘贴到 S1E 串口 / Telnet 终端即可。
# ==============================================================================

set -e

PORT="${1:-8000}"
FLASH_DIR="$(cd "$(dirname "$0")/.." && pwd)"

cd "$FLASH_DIR"

# 探测本机在局域网中的 IP（优先 en0，其次其它常见网卡）。
LAN_IP=""
for IF in en0 en1 eth0; do
    CAND=$(ipconfig getifaddr "$IF" 2>/dev/null || true)
    if [ -n "$CAND" ]; then
        LAN_IP="$CAND"
        break
    fi
done
if [ -z "$LAN_IP" ]; then
    LAN_IP=$(hostname -I 2>/dev/null | awk '{print $1}')
fi
[ -z "$LAN_IP" ] && LAN_IP="<本机局域网IP>"

echo "========================================================"
echo "  Aqara S1E 本地刷机镜像服务"
echo "========================================================"
echo "  根目录 : $FLASH_DIR"
echo "  地址   : http://$LAN_IP:$PORT/"
echo
echo "  设备侧（在 S1E 串口 root shell 或 Telnet 中执行）:"
echo "  ------------------------------------------------"
echo "  wget -O /tmp/device_flash.sh http://$LAN_IP:$PORT/scripts/device_flash.sh && sh /tmp/device_flash.sh http://$LAN_IP:$PORT"
echo "  ------------------------------------------------"
echo
echo "  第二阶段（装自研 GUI）:"
echo "  ------------------------------------------------"
echo "  wget -O /tmp/install_local.sh http://$LAN_IP:$PORT/scripts/install_local.sh && sh /tmp/install_local.sh http://$LAN_IP:$PORT"
echo "  ------------------------------------------------"
echo
echo "  Ctrl+C 停止服务。"
echo "========================================================"

# python3 存在则用它，否则退回 python。
PY=""
command -v python3 >/dev/null 2>&1 && PY="python3"
[ -z "$PY" ] && command -v python >/dev/null 2>&1 && PY="python"
if [ -z "$PY" ]; then
    echo "[!] 未找到 python，无法启动本地 HTTP 服务。" >&2
    echo "    可改用: cd $FLASH_DIR && npx --yes http-server -p $PORT" >&2
    exit 1
fi

exec "$PY" -m http.server "$PORT" --bind 0.0.0.0
