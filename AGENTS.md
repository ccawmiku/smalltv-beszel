# 项目入口

本仓库是 `ccawmiku/smalltv-beszel`，只负责 GeekMagic SmallTV-Ultra 的单屏时钟与 Beszel 摘要。

## 必须遵守

1. 正常屏幕只有一个：顶部日期/链路状态、主时钟、两个 Beszel 主机摘要、底部数据年龄。
2. 时间必须使用 `firmware/src/ui/screen.cpp` 的固定像素槽位渲染。禁止改回依赖 `textWidth("0")` 的多段 `drawString()`。
3. `Screen::tick()` 不允许调用 `Display::clear()` 或 `tft.fillScreen()`。只刷新发生变化的时间槽、日期、数据区或底部年龄。
4. ESP8266 不保存 Beszel 账号、密码或 Token。只允许访问局域网 Bridge 的精简 JSON。
5. Bridge 使用专用 Beszel `readonly` 用户，只监听局域网，不加入 Cloudflare Tunnel。
6. 配置文件必须保持 `smalltv-beszel/1` schema；导入时拒绝旧 `glimmer` 备份。
7. 不新增轮播、画廊、天气、额度、推送或第二显示页面，除非用户明确要求。
8. 文件系统更新会清除设置。发布包必须保持“先固件、后文件系统”的说明。
9. 不使用 `latest` 镜像标签。公网部署前检查仓库中无凭据。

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
```

没有实机结果时，不得把主机测试、模拟 JSON 或构建成功描述成物理设备验证。
