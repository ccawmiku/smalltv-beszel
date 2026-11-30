# SmallTV Beszel v0.3

GeekMagic SmallTV-Ultra 的单屏时钟与 Beszel 多设备摘要固件。主屏使用 VT323-86 时间、上下排布的月日和交换机风格灯阵。

```text
    20:48            11
                     29
┌──────────────────────┐
│ CPU    ■ ■ ■ ■ ■ ■   │
│ LOAD   ■ ■ ■ ■ ■ ■   │
│ RAM    ■ ■ ■ ■ ■ ■   │
│ NET    ■ ■ ■ ■ ■ ■   │
├──────────────────────┤
│ PING   ■ ■ ■ ■ ■ ■   │
└──────────────────────┘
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

- CPU、LOAD、RAM 和 NET 按设备名称从左到右固定对齐，最多显示 10 台。待连接黄、离线红、暂停或未知灰。
- 在线 CPU 灯在 0–15% 常绿，16–40% 慢速绿闪，41–75% 绿闪，76–90% 黄闪，91–100% 红闪。所有闪灯共用 500 毫秒的节拍。慢闪每两拍亮灭交替，其他档每拍交替。
- LOAD 取 CPU、内存和磁盘占用率中的最大值，RAM 使用内存占用率；65% 开始黄灯，90% 开始红灯。
- NET 使用上传和下载的合计速率。有流量时常绿，超过 500 kB/s 后按公共节拍绿闪，零流量熄暗，数据缺失时灰显。
- PING 的 ICMP 和 TCP 探测各用一盏实心方灯，颜色取延迟和丢包中较严重的一项。

设备网页与 OTA 使用 `admin` 登录，可在设备设置里修改管理密码。新装设备使用配网屏幕显示的初始密码。WPA2 配网热点始终使用初始密码。设置备份可能包含 WiFi 和管理密码，请按私密文件保管。

## 时间渲染

时间默认使用 UTC+8（+480 分钟）。红色冒号每秒交替亮灭，右侧上月下日。可在设备管理页设置常规亮度、夜间开始与结束时间、夜间亮度。时段按设备时区计算，支持跨午夜，夜间模式默认关闭。

## 构建

```bash
python -m pip install platformio
cd firmware
python -m platformio run -e nodemcuv2
python -m platformio run -e nodemcuv2 -t buildfs
cd ..
python tools/package.py
python tools/verify_package.py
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

Bridge 限于局域网。`/v1/snapshot` schema 2 同时返回设备摘要、ICMP/TCP 监控以及前两台 legacy hosts。更新 Bridge 后，新版灯阵可读取每台设备的 CPU 和流量。连接旧版 schema 2 Bridge 时，缺少的 CPU 和 NET 指标显示灰灯。

## 许可与来源

项目采用 MIT 许可。SmallTV 的硬件适配、启动页、OTA 和基础显示经验来自 [Avinava/glimmer](https://github.com/Avinava/glimmer) 与 `ccawmiku/glimmer` 的历史版本；授权与来源见 [NOTICE.md](NOTICE.md)。
