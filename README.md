# SmallTV Beszel

面向 GeekMagic SmallTV-Ultra 的单屏时钟与 Beszel 监控摘要。固件运行在具有 4 MB 闪存和 240×240 ST7789 屏幕的 ESP8266 上。屏幕显示时间、日期、状态行和 CPU、LOAD、RAM、NET、PING 灯阵。

## 安装与配置

1. 从 Actions 下载 `smalltv-beszel` 构建产物，或按下方命令自行构建。先刷写 `firmware.bin`，等待重启，再刷写同一次构建的 `littlefs.bin`。`flash-all.bin` 用于串口恢复。 [刷写与恢复](FLASHING.md)
2. 首次启动时连接屏幕显示的 WPA2 热点，用 `admin` 和初始密码登录 `http://192.168.4.1/`，填写 Wi-Fi 和 Bridge 地址。
3. 重启后通过设备 IP 或 `http://smalltv-beszel.local/` 打开管理页，设置时区、亮度、夜间时段和管理密码。默认时区为 UTC+8，夜间模式默认关闭。

设置会同时备份到 ESP8266 EEPROM；使用支持配置保留的新固件完成一次启动后，更新 LittleFS 会自动恢复 Wi-Fi、Bridge、设备排序和管理设置。首次升级时必须先刷固件、等设备重启完成，再刷同一次构建的 LittleFS。旧 glimmer 备份仍需手动重新配置。导出备份包含 Wi-Fi 和管理密码，请按私密文件保管。

## 离线自动唤醒与复位诊断

管理页的自动唤醒默认关闭。开启后，小电视每约 5 秒测试目标 IPv4 地址的 80/22 端口。持续不通 30 秒后，屏幕右下角显示 30 秒倒计时；归零时再确认一次，仍不通就通过 UDP 9 向受限广播和本机子网广播发送魔术包。等待期间每 15 秒重发，两轮各 5 分钟后停止发送。任一探测端口恢复连通时会取消提示并重新待命。

路由器断电时，小电视仍需连着可用的 Wi-Fi，广播域也必须允许魔术包到达目标网卡。需要在目标硬件上开启 WoL。目标使用改写的 MAC 时，可以把当前与硬件永久 MAC 同时填写。

| 管理 API `/api/settings` | 备份与本地配置 | 默认值 |
| --- | --- | --- |
| `wolEnabled` | `wol_enabled` | `false` |
| `pingHost` | `ping_host` | `192.168.1.1` |
| `wolMacs` | `wol_macs` | `50:D2:F5:AA:BB:C0, 4C:36:4E:45:F8:17` |

配置 schema 仍为 `smalltv-beszel/1`。旧备份缺少这些字段时使用默认值。`/api/state` 的 `wol_state`、`wol_sent` 和 `wol_label` 分别给出当前阶段、开机后成功提交给 UDP 栈的广播数和屏幕提示。

复位诊断通过同一接口提供 `reset_reason`、`reset_info`、`exception_cause`、`exception_epc`、`last_reset_stage` 和 `last_reset_stage_ms`。RTC 审计提供 `boot_count`、`last_uptime_s`、`min_uptime_s` 和 `restart_log_ok`，定时检查点只写 RTC 用户内存。突然复位时记录的是最后一个检查点，完全断电后历史可能清零。

升级前导出设置并保存上一版镜像。刷写时先上传固件，确认设备重新联网，再上传对应 LittleFS。若新版异常，先回刷上一版固件。已更换网页资源时，在固件恢复联网后再回刷配套 LittleFS；需要时用备份恢复设置。

## Beszel Bridge

Go Bridge 通过 Beszel/PocketBase 登录并在内存中缓存快照。设备只保存 Bridge 地址。使用专用 Beszel `readonly` 账号，并向它共享需要显示的设备和网络监控。保持 Bridge 仅供可信局域网访问。

从仓库根目录部署 Compose：

```sh
cd bridge
cp .env.example .env
chmod 600 .env
# 填写 BESZEL_URL、BESZEL_IDENTITY 和 BESZEL_PASSWORD 后启动
docker compose up -d --build
curl -fsS http://192.168.1.1:8092/healthz
```

Compose 默认在宿主机的 `192.168.1.1:8092` 发布端口。设备默认每 30 秒读取 `http://192.168.1.1:8092/v1/snapshot`，Bridge 默认缓存 20 秒。快照 schema 2 保留旧固件所需的 `hosts` 字段。新版固件最多显示 10 台设备，旧 Bridge 缺失 CPU 或流量时相应灯显示灰色。 [部署及变量](bridge/README.md) · [快照契约](bridge/API.md) · [架构与显示逻辑](docs/architecture.md)

## 读取灯阵

- CPU、LOAD、RAM 和 NET 每列对应同一台设备，按设备名称排列。CPU 常绿表示用量不超过 15%，用量升高时依次慢闪、绿闪、黄闪和红闪。
- LOAD 使用 CPU、内存和磁盘占用率中的最大值，80% 起变黄、90% 起变红；RAM 使用内存占用率，65% 起变黄、90% 起变红。
- NET 显示收发总速率，有流量时常绿，超过 500 kB/s 闪烁，零流量暗显。PING 为每项 ICMP 或 TCP 探测提供一盏灯，颜色综合延迟和丢包。
- 白框按从左到右、从上到下轮换，左下角显示选中格的读数。管理页可选 1、3、5 或 10 秒，默认 5 秒。
- 管理页提供 10 种预置颜色，可分别替换正常、警告、故障、未知和暗灯的颜色，同类灯一起变化，不影响阈值和闪烁节奏。

## 构建与测试

```sh
python -m pip install platformio==6.2.0
(cd firmware && python -m platformio run -e nodemcuv2)
(cd firmware && python -m platformio run -e nodemcuv2 -t buildfs)
python tools/package.py
python tools/verify_package.py
```

`dist/` 包含固件、LittleFS、串口镜像与 SHA-256 校验。固件的主机测试包括时钟、局部重绘、灯阵和管理页预览，依赖 Python、C++17 编译器及 Node.js。Bridge 使用 Go 1.23，可在 `bridge/` 运行 `go test -race -count=1 ./...` 和 `go vet ./...`。刷写和联网需要在实机上单独验证。 [完整 CI 命令](.github/workflows/build.yml)

## 许可与来源

项目采用 MIT。硬件适配、OTA 和早期显示实现参考 glimmer，来源和字体见第三方说明。 [MIT 许可](LICENSE) · [来源声明](NOTICE.md)
