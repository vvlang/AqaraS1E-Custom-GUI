#!/usr/bin/env python3
"""
mcp_cgi 的本机集成测试。

编成本机可执行版本，通过真实 CGI 环境变量与 stdin/stdout 驱动它，
并用临时目录 mock sysfs/ubus/snap_fast 与本地 HTTP 服务覆盖全部 10 个 MCP Tool。

用法：python3 scripts/test_mcp.py
"""

import base64
import json
import os
import stat
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer

HERE = os.path.dirname(os.path.abspath(__file__))
MCP_DIR = os.path.join(HERE, "..", "src", "mcp")
CAM_DIR = os.path.join(HERE, "..", "src", "camera")
BIN = "/tmp/mcp_cgi_test"
NOTIFY_PORT = 18199

passed = failed = 0
notify_received = []


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print(f"  ✓ {name}")
    else:
        failed += 1
        print(f"  ✗ {name}   {detail}")


class MockNotifyHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n).decode("utf-8", "replace")
        notify_received.append((self.path, json.loads(body)))
        resp = b'{"status":"ok"}'
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(resp)))
        self.end_headers()
        self.wfile.write(resp)


def run_cgi(body=None, method="POST", extra_env=None):
    env = os.environ.copy()
    env["REQUEST_METHOD"] = method
    data = b""
    if body is not None:
        data = body.encode("utf-8") if isinstance(body, str) else json.dumps(body).encode("utf-8")
        env["CONTENT_LENGTH"] = str(len(data))
    else:
        env.pop("CONTENT_LENGTH", None)
    if extra_env:
        env.update(extra_env)

    p = subprocess.run([BIN], input=data, capture_output=True, env=env, timeout=10)
    raw = p.stdout.decode("utf-8", "replace")
    sep = "\r\n\r\n"
    if sep in raw:
        hdr_s, resp_body = raw.split(sep, 1)
    else:
        hdr_s, resp_body = "", raw

    status = 200
    for line in hdr_s.split("\r\n"):
        if line.lower().startswith("status:"):
            status = int(line.split(":", 1)[1].strip().split()[0])
    return status, hdr_s, resp_body


def compile_bin():
    print("══ 编译 mcp_cgi 本机测试版 ══")
    cmd = [
        "cc", "-Wall", "-Wextra", "-Wno-unused-parameter", "-std=c99", "-D_GNU_SOURCE",
        f"-I{CAM_DIR}",
        os.path.join(MCP_DIR, "mcp_cgi.c"),
        os.path.join(CAM_DIR, "s1e_conf.c"),
        "-o", BIN,
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stderr)
        sys.exit(1)
    check("编译通过（0 warning）", r.stderr.strip() == "", r.stderr)


def main():
    compile_bin()

    srv = HTTPServer(("127.0.0.1", NOTIFY_PORT), MockNotifyHandler)
    t = threading.Thread(target=srv.serve_forever, daemon=True)
    t.start()

    with tempfile.TemporaryDirectory() as tmp:
        # 准备 mock sysfs 文件
        with open(os.path.join(tmp, "power_mw"), "w") as f: f.write("12500\n")
        with open(os.path.join(tmp, "current_ua"), "w") as f: f.write("56000\n")
        with open(os.path.join(tmp, "temp_out"), "w") as f: f.write("43500\n")
        with open(os.path.join(tmp, "pwm_period"), "w") as f: f.write("100000\n")
        with open(os.path.join(tmp, "pwm_duty"), "w") as f: f.write("80000\n")
        with open(os.path.join(tmp, "pwm_enable"), "w") as f: f.write("1\n")
        with open(os.path.join(tmp, "beeper"), "w") as f: f.write("")
        with open(os.path.join(tmp, "meminfo"), "w") as f:
            f.write("MemTotal:          65536 kB\nMemFree:           15000 kB\nMemAvailable:      18000 kB\n")
        with open(os.path.join(tmp, "uptime"), "w") as f: f.write("1234.56 2345.67\n")

        # 准备 mock ubus 与 mock snap_fast
        mock_ubus = os.path.join(tmp, "mock_ubus.sh")
        with open(mock_ubus, "w") as f:
            f.write('#!/bin/sh\necho "{\\"cmd\\":\\"$*\\"}"\n')
        os.chmod(mock_ubus, 0o755)

        mock_snap = os.path.join(tmp, "mock_snap.sh")
        with open(mock_snap, "w") as f:
            f.write('#!/bin/sh\nprintf "BM_FAKE_BMP_DATA" > "$1"\n')
        os.chmod(mock_snap, 0o755)

        cam_cfg = os.path.join(tmp, "cam_config.json")
        layout = os.path.join(tmp, "layout_p0.json")
        with open(layout, "w") as f:
            f.write('{"screens":[{"components":[]},{"components":[]},{"components":[]}]}')

        env = {
            "S1E_T_MOCK_ROOT": tmp,
            "S1E_T_UBUS_BIN": mock_ubus,
            "S1E_T_SNAP_BIN": mock_snap,
            "S1E_T_NOTIFY_HOST": "127.0.0.1",
            "S1E_T_NOTIFY_PORT": str(NOTIFY_PORT),
            "S1E_T_CAMCFG": cam_cfg,
            "S1E_T_LAYOUT": layout,
        }

        print("\n══ HTTP 与 MCP 协议握手 ══")
        st, _, b = run_cgi(method="GET", extra_env=env)
        j = json.loads(b)
        check("GET 返回 200 健康信息", st == 200 and j["name"] == "aqara-s1e-mcp")

        st, _, _ = run_cgi(method="OPTIONS", extra_env=env)
        check("OPTIONS 返回 204", st == 204)

        st, _, b = run_cgi({"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}}, extra_env=env)
        j = json.loads(b)
        check("initialize 返回 protocolVersion", j["id"] == 1 and j["result"]["protocolVersion"] == "2025-03-26")
        check("initialize 声明 tools 能力", "tools" in j["result"]["capabilities"])

        st, _, b = run_cgi({"jsonrpc": "2.0", "method": "notifications/initialized"}, extra_env=env)
        check("notification 无 id 返回 202", st == 202 and b.strip() == "")

        st, _, b = run_cgi({"jsonrpc": "2.0", "id": "req-ping", "method": "ping"}, extra_env=env)
        j = json.loads(b)
        check("ping 保留字符串 id", j["id"] == "req-ping" and j["result"] == {})

        st, _, b = run_cgi({"jsonrpc": "2.0", "id": 2, "method": "tools/list"}, extra_env=env)
        j = json.loads(b)
        tools = j["result"]["tools"]
        check("tools/list 返回 10 个工具", len(tools) == 10, f"got {len(tools)}")

        print("\n══ 物理开关与传感器 Tools ══")
        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 3, "method": "tools/call",
                           "params": {"name": "s1e_get_switches", "arguments": {}}}, extra_env=env)
        j = json.loads(b)
        check("s1e_get_switches 成功", not j["result"]["isError"] and "call switch state" in j["result"]["content"][0]["text"])

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 4, "method": "tools/call",
                           "params": {"name": "s1e_set_switch", "arguments": {"id": 2, "state": 1}}}, extra_env=env)
        j = json.loads(b)
        check("s1e_set_switch 合法参数成功", not j["result"]["isError"] and '"id":2' in j["result"]["content"][0]["text"])

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 5, "method": "tools/call",
                           "params": {"name": "s1e_set_switch", "arguments": {"id": 9, "state": 1}}}, extra_env=env)
        j = json.loads(b)
        check("s1e_set_switch 非法通道拒绝", j["result"]["isError"] is True)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 6, "method": "tools/call",
                           "params": {"name": "s1e_get_sensors", "arguments": {}}}, extra_env=env)
        j = json.loads(b)
        s = json.loads(j["result"]["content"][0]["text"])
        check("s1e_get_sensors 读取功率与背光", s["power_mw"] == "12500" and s["backlight_pct"] == 80)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 7, "method": "tools/call",
                           "params": {"name": "s1e_set_backlight", "arguments": {"brightness": 50}}}, extra_env=env)
        j = json.loads(b)
        check("s1e_set_backlight 写入 50%", not j["result"]["isError"] and open(os.path.join(tmp, "pwm_duty")).read().strip() == "50000")

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 8, "method": "tools/call",
                           "params": {"name": "s1e_set_backlight", "arguments": {"brightness": 150}}}, extra_env=env)
        check("s1e_set_backlight 越界拒绝", json.loads(b)["result"]["isError"] is True)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 9, "method": "tools/call",
                           "params": {"name": "s1e_beep", "arguments": {"pattern": "2"}}}, extra_env=env)
        check("s1e_beep 写入节点", not json.loads(b)["result"]["isError"] and open(os.path.join(tmp, "beeper")).read() == "2")

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 10, "method": "tools/call",
                           "params": {"name": "s1e_beep", "arguments": {"pattern": "1;rm"}}}, extra_env=env)
        check("s1e_beep 非法字符拒绝", json.loads(b)["result"]["isError"] is True)

        print("\n══ 屏幕、通知与摄像头 Tools ══")
        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 11, "method": "tools/call",
                           "params": {"name": "s1e_push_notify",
                                      "arguments": {"title": "测试标题", "msg": "门铃响了", "style": "fullscreen"}}}, extra_env=env)
        j = json.loads(b)
        check("s1e_push_notify 推送成功", not j["result"]["isError"] and len(notify_received) == 1)
        check("s1e_push_notify 内容正确", notify_received[0][1]["title"] == "测试标题" and notify_received[0][1]["style"] == "fullscreen")

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 12, "method": "tools/call",
                           "params": {"name": "s1e_screenshot", "arguments": {"include_base64": False}}}, extra_env=env)
        j = json.loads(b)
        check("s1e_screenshot 路径模式", not j["result"]["isError"] and "/tmp/mcp_snap.bmp" in j["result"]["content"][0]["text"])

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 13, "method": "tools/call",
                           "params": {"name": "s1e_screenshot", "arguments": {"include_base64": True}}}, extra_env=env)
        j = json.loads(b)
        img = j["result"]["content"][0]
        check("s1e_screenshot base64 解码一致", img["type"] == "image" and base64.b64decode(img["data"]) == b"BM_FAKE_BMP_DATA")

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 14, "method": "tools/call",
                           "params": {"name": "s1e_set_camera_config",
                                      "arguments": {"entity": "camera.front_door", "fps": 5, "camera_page": 2}}}, extra_env=env)
        j = json.loads(b)
        c = json.loads(j["result"]["content"][0]["text"])
        check("s1e_set_camera_config 保存并推导 4 页", not j["result"]["isError"] and c["entity"] == "camera.front_door" and c["total_pages"] == 4)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 15, "method": "tools/call",
                           "params": {"name": "s1e_set_camera_config",
                                      "arguments": {"entity": "../states"}}}, extra_env=env)
        check("s1e_set_camera_config 拦截非法 entity", json.loads(b)["result"]["isError"] is True)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 16, "method": "tools/call",
                           "params": {"name": "s1e_get_camera_config", "arguments": {}}}, extra_env=env)
        c = json.loads(json.loads(b)["result"]["content"][0]["text"])
        check("s1e_get_camera_config 读回一致", c["entity"] == "camera.front_door" and c["fps"] == 5)

        print("\n══ 系统状态与错误处理 ══")
        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 17, "method": "tools/call",
                           "params": {"name": "s1e_get_system_status", "arguments": {}}}, extra_env=env)
        txt = json.loads(b)["result"]["content"][0]["text"]
        check("s1e_get_system_status 含内存与 uptime", "MemAvailable:" in txt and "1234.56" in txt)

        _, _, b = run_cgi("not json", extra_env=env)
        check("非法 JSON 返回 -32700", json.loads(b)["error"]["code"] == -32700)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 18, "method": "no/such"}, extra_env=env)
        check("未知方法返回 -32601", json.loads(b)["error"]["code"] == -32601)

        _, _, b = run_cgi({"jsonrpc": "2.0", "id": 19, "method": "tools/call",
                           "params": {"name": "no_such_tool"}}, extra_env=env)
        check("未知工具返回 -32602", json.loads(b)["error"]["code"] == -32602)

    srv.shutdown()
    try:
        os.unlink("/tmp/mcp_snap.bmp")
    except FileNotFoundError:
        pass

    print(f"\n══ 结果 ══\n  通过 {passed} / 失败 {failed}")
    sys.exit(0 if failed == 0 else 1)


if __name__ == "__main__":
    main()
