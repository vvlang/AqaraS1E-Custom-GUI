# Aqara S1E 刷机镜像（Flash Mirror）

把刷机链路上的**全部脚本 + 脚本内部引用的每一个下载物**完整镜像到本地，
脱离对 GitHub / SourceForge 的运行时依赖。

镜像日期：**2026-10-28**
上游固件来源：<https://github.com/niceboygithub/AqaraSmartSwitchS1E>
GUI 发布包来源：<https://github.com/vvlang/AqaraS1E-Custom-GUI>

---

## 1. 镜像了什么

刷机分两个阶段，下表是每一环用到的脚本和脚本内部会去拉的每一个东西。

| 阶段 | 脚本 | 脚本内部引用的下载物 | 本地路径 |
|---|---|---|---|
| ① 刷基础固件（开 Telnet） | `scripts/s1e_update.sh` | `kernel_2.2.2_0006` | `firmware/original/S1E/2.2.2_0006/` |
| | | `rootfs_2.2.2_0006_modified.sqfs`（含 telnetd + post_init.sh） | `firmware/modified/S1E/2.2.2_0006/` |
| | | `rootfs_2.2.2_0006.sqfs`（官方原版，`FW_TYPE=0` 时用） | `firmware/original/S1E/2.2.2_0006/` |
| | | ARM 静态 `curl`（脚本用它下载上面三个文件） | `binaries/curl` |
| ② 装自研 GUI | `scripts/install.sh` | `s1e_custom_gui_latest.tar.gz` | `gui/` |
| | | `s1e_custom_gui_latest.tar.gz.sha256` | `gui/` |

**关键结论**：`s1e_update.sh` 对 S1E 型号只需要 **kernel + 修改版 rootfs** 两个文件
（`lumi_fw.tar`、`bootloader.gbl`、`full.gbl`、`ControlBridge.bin` 的 md5 在脚本里是空串，
会直接跳过，不下载）。

### 额外镜像的内容

| 目录 | 内容 | 体积 |
|---|---|---|
| `firmware/original/S1E/<版本>/` | 10 个版本的官方 kernel + rootfs | ~164 MB |
| `firmware/modified/S1E/<版本>/` | 10 个版本的开 Telnet 修改版 rootfs | ~142 MB |
| `firmware/stock/` | 7 个官方整包 OTA 固件 `.bin`（2.0.8 ~ 2.2.2_0006） | ~117 MB |
| `upstream/` | 上游仓库其余内容：README、`homeassistant/`（含 `telnet.md`、`s1e2ha.tar.gz`）、`scripts/`、30 个官方主题 zip、UART 接线图 | ~107 MB |
| `binaries/curl` | SourceForge 的 ARM 静态 curl（2,301,292 字节） | 2.2 MB |
| `gui/` | 本仓库 GUI 发布包 + sha256 | ~3 MB |

---

## 2. 目录结构

```
flash/
├── README.md              ← 本文件
├── MANIFEST.sha256        ← 全部 108 个文件的 SHA256 校验清单
├── upstream.filelist      ← 上游仓库 94 个文件的路径清单（供 mirror.sh 重建）
├── .gitignore             ← 固件二进制不入 git
│
├── binaries/
│   └── curl               ← ARM 静态 curl（脚本下载固件用）
│
├── firmware/
│   ├── MD5SUMS.txt        ← 10 个版本 × 3 个文件的 MD5 对照表
│   ├── README.md          ← 上游固件说明
│   ├── original/S1E/<版本>/kernel_<版本>            ← 官方 kernel
│   ├── original/S1E/<版本>/rootfs_<版本>.sqfs       ← 官方 rootfs
│   ├── modified/S1E/<版本>/rootfs_<版本>_modified.sqfs ← 开 Telnet 的修改版 rootfs
│   └── stock/*.bin        ← 官方整包 OTA 固件
│
├── gui/
│   ├── s1e_custom_gui_latest.tar.gz
│   └── s1e_custom_gui_latest.tar.gz.sha256
│
├── upstream/              ← 上游仓库非固件部分
│   ├── homeassistant/     ← telnet.md / s1e2ha.tar.gz / install_s1e2ha.sh
│   ├── scripts/           ← 上游自己的 generate_pswd.sh / pic_resizer.py
│   ├── official/themes/   ← 30 个官方主题 zip
│   ├── images/            ← UART 接线图等
│   └── README.md
│
└── scripts/
    ├── serve.sh           ← 电脑侧：起本地 HTTP 服务 + 打印设备侧命令
    ├── device_flash.sh    ← 设备侧：阶段① 一站式离线刷机
    ├── install_local.sh   ← 设备侧：阶段② 离线装 GUI
    ├── s1e_update.sh      ← 上游原件（逐字节，未改）
    ├── s1e_update_local.sh← 离线版（仅改 FIRMWARE_URL + 版本可覆盖）
    ├── install.sh         ← 本仓库 GUI 安装脚本原件
    ├── mirror.sh          ← 从源头重建整个镜像
    └── upstream/          ← 上游自己的 scripts/（在 flash/upstream/scripts/）
```

---

## 3. 怎么用

### 3.0 先做硬件准备

刷机要拆机接串口，**动手前先读完仓库根目录 README.md 的「第一部分」**：

1. 拆壳，USB-TTL 按 `GND↔GND / TX↔RX / RX↔TX` 接线，波特率 **115200**
2. 上电瞬间连打回车中断 U-Boot，进入 `SigmaStar #`
3. `setenv bootargs ... init=/bin/sh ...` → `run bootcmd` 进入单用户只读 Shell
4. `/bin/fwfs ... /dev/mtd10 /misc` 后 `rm /misc/passwd`，再 `reboot -f`
5. 正常启动后 `passwd -d root`

> ⚠️ 2023 年 7 月后批次可能无法用回车中断 U-Boot，需短接 CLK(6)/GND 或 CS(1)/Vcc。**此操作有变砖风险。**

### 3.1 电脑侧：起本地镜像服务

```bash
cd flash
./scripts/serve.sh          # 默认 8000 端口
```

它会打印本机局域网 IP 和设备侧要执行的命令。
保持这个终端开着。

### 3.2 设备侧：阶段① 刷开 Telnet 的基础固件

在 S1E 的串口 root shell 里执行（`<电脑IP>` 换成 serve.sh 打印的那个）：

```bash
sh device_flash.sh http://192.168.1.100:8000
```

这条命令会依次：

1. 从你的电脑取 ARM 静态 `curl` 到 `/tmp/curl`
2. 取 `s1e_update_local.sh` 到 `/tmp/s1e_flash/`
3. 跑刷机脚本，它自己从 `http://<电脑IP>:8000/firmware/...` 拉 kernel 和修改版 rootfs，
   **校验 md5 通过后**才写 NAND（`nandwrite` 到 `/dev/mtd5|mtd6` 和 `/dev/mtd7|mtd8`）
4. 每写完一个分区，用 `nanddump` 回读头部 2KB 与原文件 `diff` 比对，不一致就重试，最多 4 次

刷完**手动重启**（脚本不自动 reboot）。

> ⚠️ 刷机有变砖风险，务必确认接的是 `Magic-Switch-S1E-E420` 且型号识别为 `AH_S1E`。

### 3.3 设备侧：阶段② 装自研 GUI

重启后 S1E 常驻开启 Telnet 23 端口（root / 空密码）。电脑上：

```bash
telnet <S1E_IP>
```

登录后在设备上执行：

```bash
sh install_local.sh http://192.168.1.100:8000
```

装完无需重启，屏幕立即切换到自研 60FPS 界面，Web 控制台在 `http://<S1E_IP>:8080/`。

---

## 4. 刷历史固件版本

`s1e_update_local.sh` 支持用环境变量覆盖版本号和校验值，
md5 值查 `firmware/MD5SUMS.txt`：

```bash
S1E_VERSION=2.0.9_0002 \
S1E_KERNEL_MD5SUM=6f39832c0cdf00acc08ff31093e8939e \
S1E_ROOTFS_MD5SUM=cf8c2e7c233c6600751bca65668256c1 \
S1E_MODIFIED_ROOTFS_MD5SUM=389dbcac370a4ad704a6431f5ed2cea6 \
S1E_FIRMWARE_URL=http://192.168.1.100:8000/firmware \
sh s1e_update_local.sh
```

各版本 MD5：

| 版本 | kernel | rootfs（原版） | rootfs（修改版） |
|---|---|---|---|
| 2.0.6_0000 | `de202a2bfa1ecaaf05dc397d688bdfdd` | `285a4feadac93357ac843e4f0489cb4f` | `fd99afe4d2dc70bef356975a27432958` |
| 2.0.7_0008 | `18ff05bb61a796f10b6a31b2922a0c27` | `a182fd754efaa56fd92bfa02ba9eabbf` | `07f87aeec09ca4012fa67b066b79d58f` |
| 2.0.7_0010 | `4978ec516b716b50d3cdce2b204f16e1` | `806cbd95b22738d1e02d224df29eb11c` | `46e2adc9902c6972a021cf234c06c4ce` |
| 2.0.8_0002 | `3158b8c44d03a991552806fb694ea43d` | `8acfd55b72c8297a33e71a5bc322e388` | `04616ea0909077651e85c0772e817e25` |
| 2.0.9_0002 | `6f39832c0cdf00acc08ff31093e8939e` | `cf8c2e7c233c6600751bca65668256c1` | `389dbcac370a4ad704a6431f5ed2cea6` |
| 2.0.9_0006 | `fbee425202047eea19414051ec9a07a2` | `12b237a0a301e46cf08c1e821732b789` | `36a2f7efff3872f75f988c080f70cb39` |
| 2.2.0_0000 | `81f359df9acfd4adcff9f62ab7056e22` | `fffc2458db657fb8f743671bcb23387e` | `a6437c35e771bed9b71d987f8e276b26` |
| 2.2.1_0000 | `56586901ad7d78bc1a1b03116f6b5e53` | `df58d9ece9a45c4b127d174ccaa093eb` | `71f66e9fbbb4d9895f535b7cb00ff35c` |
| 2.2.2_0003 | `2e1e3614b7c95d9c0b2fa4cef2c414b0` | `82a7b204eb5e976b702c176833c5f806` | `7a1c9afaef685c02760d36b7e9acc8c7` |
| **2.2.2_0006**（默认） | `78fee1342495b44bdf6dc0cd28e6207e` | `f56cbf9954fd3f4ebfae0e829737a4c8` | `20e6d27dea05a2c382e0276456771ff6` |

> `FW_TYPE=0` 时用官方原版 rootfs，`FW_TYPE=1`（默认）用开 Telnet 的修改版。
> 改 `FW_TYPE` 在 `s1e_update_local.sh` 里。

---

## 5. 校验镜像完整性

```bash
cd flash
shasum -a 256 -c MANIFEST.sha256       # macOS
sha256sum -c MANIFEST.sha256           # Linux
```

固件侧另有一份 MD5 表（`firmware/MD5SUMS.txt`），
其中 2.2.2_0006 的三个值与 `s1e_update.sh` 内置值**逐字一致**（已核对）。

---

## 6. 重建镜像

固件二进制不入 git，需要时从源头重新拉：

```bash
cd flash
./scripts/mirror.sh --verify
```

---

## 7. 已知的坑

1. **SourceForge `master.dl.sourceforge.net` 会 302 跳随机镜像**，偶发失败，重试即可（文件没挂）。
   本镜像已把 `curl` 存到 `binaries/curl`，不再依赖它。
2. **2023 年 7 月后批次无法用回车中断 U-Boot**，需短接 CLK(6)/GND 或 CS(1)/Vcc。
3. **`s1e_update.sh` 里所有 curl 调用都带 `-k`**（跳过 TLS 校验）——
   设备端的老 TLS 栈需要，本地镜像用 `file://` 或 `http://` 不受影响。
4. **脚本刷完不自动 reboot**，需要手动 `reboot`，否则 rootfs 改动不生效。
5. **刷机前确认 `/data` 有 ≥17MB 空闲**（脚本 `dfusize=17039` KB 硬检查，不够会直接退出）。
6. **固件与设备型号必须对应**。脚本 `initial()` 里写死 `model="AH_S1E"`，
   刷之前用 `cat /data/utils/fw_manager.model` 确认。

---

## 8. 与上游脚本的差异

| 文件 | 差异 |
|---|---|
| `scripts/s1e_update.sh` | **无差异**，上游原件逐字节镜像 |
| `scripts/s1e_update_local.sh` | 仅 2 处：`FIRMWARE_URL` 可用 `S1E_FIRMWARE_URL` 覆盖；`VERSION` 与三个 `*_MD5SUM` 可用环境变量覆盖。其余逻辑逐字节一致 |
| `scripts/install.sh` | **无差异**，本仓库原件逐字节镜像 |
| `scripts/install_local.sh` | 镜像列表换成本地地址；curl 兜底先试本地再试 SourceForge；其余一致 |

改动均已用 Python 做过逐字节比对确认。
