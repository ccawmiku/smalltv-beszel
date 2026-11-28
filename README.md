# SmallTV Beszel v0.2

GeekMagic SmallTV-Ultra 的单屏时钟与 Beszel 多设备摘要固件。主屏使用 VT323-86 时间、统一尺寸的五组像素方块和网络监控状态，不包含画廊、额度、天气、轮播或多页面。

```text
             20:48
────────────────────────────────────
DEV   ■ ■ ■ ■ ■ ■
LOAD  ■ ■ ■ ■ ■ ■
RAM   ■ ■ ■ ■ ■ ■
────────────────────────────────────
ICMP  ▣ ▣ ▣ ▣
TCP   ▣ ▣ ▣ ▣
────────────────────────────────────
```

## 组成

- `firmware/`：ESP8266 固件、中文设置网页、像素时钟和数据区。
- `bridge/`：部署在路由器的局域网只读 Beszel Bridge。
- `tools/package.py`：生成 OTA、LittleFS、串口合并镜像与校验包。
- `docs/`：架构、API 契约和运维说明。

数据路径：

```text
SmallTV ESP8266 --HTTP LAN--> Beszel Bridge:8092 --PocketBase auth--> Beszel Hub:8090
```

电视只保存 Bridge URL，不保存 Beszel 账号或 Token。Bridge 使用专用 `readonly` 用户、读取全部设备与 ICMP/TCP 网络监控，并且只监听局域网。

方块语义：

- DEV：绿色在线、黄色警告、灰色离线。
- LOAD：设备 CPU/内存/磁盘中的最高资源压力，绿/黄/红分级。
- RAM：内存占用，绿/黄/红分级。
- ICMP/TCP：每个方块上半为丢包、下半为延迟。

设备网页、OTA 和配网热点都启用认证：用户名固定为 `admin`，密码由设备工厂 MAC 生成并显示在配网屏幕。不要把该密码或设置备份提交到仓库。

## 时间渲染

时间使用上游 glimmer 的 `VT323-86` VLW 字体。字体版本缺失时保留内置像素数字作为迁移兜底；正式文件系统更新后使用 VT323。分钟变化时清空整个时间矩形并重画，避免分段槽位产生叠层。

## 构建

```bash
python -m pip install platformio
cd firmware
python -m platformio run -e nodemcuv2
python -m platformio run -e nodemcuv2 -t buildfs
cd ..
python tools/package.py
```

产物在 `dist/`。

## 验证

```bash
python firmware/tests/verify_clock.py
cd bridge
go test ./...
```

固件构建成功不代表已经在实机验证。刷写和网络行为必须单独测试。

## 刷写

阅读 [FLASHING.md](FLASHING.md)。必须按顺序：

1. `firmware.bin`
2. 等设备重启
3. `littlefs.bin`

文件系统更新会清除设置。不要上传 `flash-all.bin` 到网页，它只用于串口。

## Beszel Bridge

见 [bridge/README.md](bridge/README.md)。默认地址：

```text
http://192.168.1.1:8092/v1/snapshot
```

Bridge 不加入 Cloudflare Tunnel，不暴露到公网。`/v1/snapshot` schema 2 同时返回完整设备摘要、ICMP/TCP 监控以及前两台 legacy hosts。

## 许可与来源

项目采用 MIT 许可。SmallTV 的硬件适配、启动页、OTA 和基础显示经验来自 [Avinava/glimmer](https://github.com/Avinava/glimmer) 与 `ccawmiku/glimmer` 的历史版本；授权与来源见 [NOTICE.md](NOTICE.md)。
