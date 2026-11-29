# SmallTV Beszel 刷写说明

目标设备：GeekMagic SmallTV-Ultra，ESP8266，4 MB 闪存，240×240 ST7789。其他型号不能据此保证兼容。

## 包内文件

| 文件 | 用途 | 地址或上传字段 |
|---|---|---|
| `firmware.bin` | 固件 | 网页字段 `firmware`；串口地址 `0x0` |
| `littlefs.bin` | 字体和中文网页 | 网页字段 `filesystem`；串口地址 `0x300000` |
| `flash-all.bin` | 串口合并镜像 | 仅串口，地址 `0x0`；不要上传网页 |
| `SHA256SUMS` | 文件校验 | 上传前核对 |

文件系统镜像长度应为 `0xFA000` 字节，对应 `0x300000` 到 `0x3FA000`。

## 网页刷写顺序

1. 打开设备当前 IP 的 `/update`。
2. 先上传 `firmware.bin`。
3. 等设备完成重启。本次从旧固件迁移时，旧配置没有新 schema，设备会直接进入 WPA2 配网热点 `smalltv-beszel-XXXX`。
4. 本次从旧固件迁移时，用屏幕显示的密码连接热点，再用 `admin` 和初始密码登录 `http://192.168.4.1/`。升级已配置的 SmallTV Beszel 时，从仍在线的设备地址使用当前管理密码。然后上传 `littlefs.bin`。
5. 文件系统更新会清除配置。设备再次启动同一个 `smalltv-beszel-XXXX` 热点，屏幕显示 WPA2 密码。
6. 用 `admin` 和屏幕显示的初始密码登录配网网页。导入设置备份可恢复 WiFi、Bridge 和原管理密码，也可以重新填写设置并重启。
7. 设备回到家庭网络后，使用设备 IP 或 `http://smalltv-beszel.local/`。

**先固件，后文件系统。** 两个文件必须来自同一次构建。

命令行示例：

```bash
curl --fail -u 'admin:DEVICE_PASSWORD' -F 'firmware=@firmware.bin' http://192.168.1.30/update
# 等待重启
curl --fail -u 'admin:DEVICE_PASSWORD' -F 'filesystem=@littlefs.bin' http://192.168.1.30/update
```

如果设备已进入配网热点，将地址改为 `192.168.4.1`。

GitHub Actions 会在上传产物前检查镜像、SHA-256、串口布局及本说明与构建清单中的网页刷写顺序。

## 备份

旧 `glimmer` 配置和备份不会被新固件读取。首次从旧固件刷入后设备进入 WPA2 配网热点，后续文件系统和设置在热点内完成。新固件只接受 `smalltv-beszel/1` schema。

## 串口恢复

SmallTV-Ultra 自带 USB-C 接口只供电，串口必须通过 UART 接线。使用 3.3 V 电平，TX/RX 交叉，GND 共地，GPIO0 上电接地进入下载模式。

```bash
python -m pip install esptool
python -m esptool --chip esp8266 --port COM5 --baud 460800 \
  write-flash --flash-size 4MB 0x0 flash-all.bin
```

刷写完成后断开 GPIO0 与地，重新上电。

## 失败处理

- 网页更新后无法启动：用串口写 `flash-all.bin`。
- 文件系统缺失或网页无法加载：重新上传 `littlefs.bin`。
- 设备能启动但 Bridge 离线：先检查 WiFi，再检查 `/api/state`，最后检查 Bridge `/healthz`。
- 时间显示 `NTP SYNCING`：检查 Internet/NTP；只要 Bridge 可用，设备也会使用 Bridge 时间兜底。
