# 项目入口

本仓库是 `ccawmiku/smalltv-beszel`，只负责 GeekMagic SmallTV-Ultra 的单屏时钟与 Beszel 摘要。

## 必须遵守

1. 正常屏幕只有一个，包含 VT323-86 主时钟、月日、CPU/LOAD/RAM/NET/PING 灯阵和底部状态线。
2. 分钟变化时先清空整个时间矩形，再整行重画。每秒只更新独立的冒号像素区域。
3. 设备灯从左到右，CPU/LOAD/RAM/NET 共用列坐标，最多 10 列。PING 合用一个区域，ICMP 和 TCP 各探测独立成灯。
4. `Screen::tick()` 只刷新发生变化的时间、灯或状态线区域。
5. ESP8266 不保存 Beszel 账号、密码或 Token。只允许访问局域网 Bridge 的精简 JSON。
6. Bridge 使用专用 Beszel `readonly` 用户，只监听局域网，不加入 Cloudflare Tunnel。
7. 配置文件必须保持 `smalltv-beszel/1` schema；导入时拒绝旧 `glimmer` 备份。
8. 不新增轮播、画廊、天气、额度、推送或第二显示页面，除非用户明确要求。
9. 文件系统更新会清除设置。发布包必须保持“先固件、后文件系统”的说明。
10. 不使用 `latest` 镜像标签。公网部署前检查仓库中无凭据。

## 验证

```bash
python firmware/tests/verify_clock.py
cd firmware
python -m platformio run -e nodemcuv2
python -m platformio run -e nodemcuv2 -t buildfs
cd ../bridge
go test ./...
cd ..
python tools/package.py
python tools/verify_package.py
```

没有实机结果时，不得把主机测试、模拟 JSON 或构建成功描述成物理设备验证。
