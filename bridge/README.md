# SmallTV Beszel Bridge

面向 SmallTV 的局域网只读 Beszel 桥。Go 服务登录 Beszel/PocketBase，读取系统与网络监控数据，整理成适合单屏显示的稳定 JSON，并只在内存中缓存。

## 特性

- Go 1.23，标准库实现，无第三方依赖。
- 启动时登录 Beszel；只有 `/healthz` 和 `/v1/snapshot` 两个路由。
- 快照使用 `schema: 2`；保留旧固件所需的 `ts`、`fresh`、`hosts` 字段。
- `hosts` 最多 2 台以兼容当前 v0.1.0 固件；`devices.items` 最多 30 台供新版摘要界面使用。
- `devices` 提供设备状态、CPU、流量和资源颜色，并按名称固定列顺序。
- `network` 提供 ICMP/TCP 网络监控的丢包率、延迟和综合颜色。
- 内存缓存默认 20 秒；systems 或 network monitors 任一上游失败时保留整份上一快照并返回 `fresh=false`。
- 响应体硬上限 8192 字节，并明确设置 `Content-Length`。
- systems 或 network monitors 返回 401 时，各自最多重新登录一次并重试一次。
- 凭据只用于上游登录和内存中的 Bearer token，不写入日志或响应。
- Docker 运行时非 root、只读根文件系统、无额外 capabilities。

## 接口

详细字段与兼容约定见 [API.md](API.md)。

### GET /healthz

```json
{"status":"ok"}
```

### GET /v1/snapshot

```json
{
  "ts": 1790000000,
  "fresh": true,
  "hosts": [
    {
      "id": "router",
      "name": "Router",
      "status": "up",
      "cpu": 12,
      "mem": 34,
      "disk": 51,
      "temp": -1,
      "updated": 1789999990
    }
  ],
  "schema": 2,
  "devices": {
    "total": 1,
    "online": 1,
    "warn": 0,
    "offline": 0,
    "items": [
      {"s": 0, "l": 0, "r": 0, "c": 12, "b": 150000}
    ]
  },
  "network": {
    "icmp": [
      {"loss": 0, "latency": 12, "ok": true, "v": 0}
    ],
    "tcp": []
  }
}
```

核心字段：

- `ts`：Bridge 生成快照时的秒级 Unix 时间。
- `fresh=false`：本次刷新失败，hosts/devices/network 可能仍是上一份有效数据。
- `hosts[].cpu`、`mem`、`disk`、`temp`：分别来自 `info.cpu`、`info.mp`、`info.dp`、`info.dt`，四舍五入取整；缺失为 `-1`。
- `devices.items[].s`：`0=up`、`1=pending/warn`、`2=down`、`3=paused/unknown`。
- `devices.items[].l`：CPU、内存、磁盘最大值对应的颜色；`0=green`、`1=yellow`、`2=red`、`3=unknown`。
- `devices.items[].r`：内存百分比对应的颜色，编码同 `l`。
- `devices.items[].c` 和 `b` 分别是 CPU 使用率和收发总速率（B/s）。
- `network.*[].loss`：Beszel `loss1h`；缺失为 `-1`。
- `network.*[].latency`：`round(res / 1000)` 毫秒；缺失为 `-1`。
- `network.*[].ok`：监控启用且已有有效遥测。
- `network.*[].v`：延迟和丢包的综合颜色。

## 环境变量

| 变量 | 默认值 | 说明 |
| --- | --- | --- |
| `BESZEL_URL` | 无 | Beszel 根地址，例如 `http://192.168.1.1:8090`，不能带账号密码。 |
| `BESZEL_IDENTITY` | 无 | Beszel 登录邮箱/身份。 |
| `BESZEL_PASSWORD` | 无 | Beszel 只读用户的密码。 |
| `LISTEN_ADDR` | `:8092` | Bridge 监听地址。容器内默认监听所有网卡，宿主机只发布到 LAN IP。 |
| `CACHE_TTL` | `20s` | 快照缓存时间，必须是正的 Go duration 字符串。 |

## 在 Beszel 中创建只读用户并共享系统

建议使用最小权限，不要把管理员账号交给 Bridge。

1. 在 Beszel 管理界面打开用户管理，新建一个用户，角色选择 `readonly`。
2. 为这个只读用户设置独立密码，并保存到 Bridge 的 `.env` 中，不要提交到 Git。
3. 在 Beszel 中编辑需要显示的每个系统，把该只读用户加入系统的共享用户列表。只共享当前屏幕需要的系统。
4. 网络监控同样需要该只读用户具备可见权限。
5. 如果明确需要让所有登录用户读取全部系统，可在 Beszel hub 设置 `SHARE_ALL_SYSTEMS=true` 并重启 hub。该设置会扩大所有已登录用户的读取范围，优先使用逐系统共享。
6. 用只读用户登录 Beszel 后确认系统与网络监控列表可见；不可见时，Bridge 的上游请求也会返回空列表或权限错误。

## 部署到 iStoreOS 路由器

假设当前目录已经复制到路由器，例如 `/opt/smalltv-beszel/bridge`：

1. 从示例文件创建本地私密配置：

       cp .env.example .env
       chmod 600 .env

2. 编辑 `.env`，至少填写 `BESZEL_URL`、`BESZEL_IDENTITY`、`BESZEL_PASSWORD`。不要把 `.env` 提交到仓库。
3. 构建并启动：

       docker compose up -d --build

   compose 会把监听端口固定绑定到 `192.168.1.1:8092`，不会绑定到 `0.0.0.0`。`restart: unless-stopped`、只读根文件系统和容器健康检查已配置。
4. 查看状态：

       docker compose ps
       docker compose logs --tail=50

5. 如修改代码或配置，重新构建：

       docker compose up -d --build

## 验证

在路由器或同一局域网内的机器上执行：

    curl -fsS http://192.168.1.1:8092/healthz
    curl -fsS http://192.168.1.1:8092/v1/snapshot

检查：

- `/healthz` 返回 200 和 `{"status":"ok"}`。
- `/v1/snapshot` 的 `schema` 为 `2`，`hosts` 不超过 2 项，`devices.items` 不超过 30 项。
- `network.icmp` 与 `network.tcp` 为数组；没有数据时也必须是空数组而不是 `null`。
- 首次请求后 20 秒内重复请求应命中缓存；按默认 TTL，不应每次都访问 Beszel。
- 停止 Beszel 至少 20 秒后再请求，应看到 `fresh=false`，但上一份 hosts、devices 和 network 数据仍在。
- 响应中不应出现 Beszel 密码或 token。

## 局域网安全边界

Bridge 本身不做用户认证，因此只能用于可信局域网：

- compose 只把端口发布到 `192.168.1.1`，不要改成 `0.0.0.0` 或直接接入公网 Tunnel。
- 如路由器有多个 LAN 接口，继续在防火墙层限制到 `8092` 的来源地址。
- 不要把 Bridge 的临时 token、Beszel 密码、`.env` 内容写入日志、工单或仓库。

## 构建验证

在 Go 1.23 环境执行：

    gofmt -w *.go
    go test ./...
    go test -race -count=1 ./...
    go vet ./...

Docker 镜像标签为 `smalltv-beszel-bridge:v1.2.0`，构建阶段使用 `golang:1.23.4-alpine3.20`。
