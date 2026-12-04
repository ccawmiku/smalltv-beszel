# Bridge Snapshot API

`GET /v1/snapshot` 使用 `schema: 2`，同时保留旧固件依赖的 `ts`、`fresh`、`hosts` 顶层字段。

## 兼容性

- `hosts` 最多 2 台，保持 v0.1.0 固件可读。
- `devices.items` 最多 30 台，包含完整摘要所需的紧凑状态。
- 新增字段不替代旧字段；旧固件忽略 `schema`、`devices` 和 `network` 即可。
- 响应体最多 8192 字节，并带准确的 `Content-Length`。

## 示例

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
      "temp": 44,
      "updated": 1789999990
    }
  ],
  "schema": 2,
  "devices": {
    "total": 3,
    "online": 2,
    "warn": 0,
    "offline": 1,
    "items": [
      {"s": 2, "l": 3, "r": 3, "c": -1, "b": -1},
      {"s": 0, "l": 1, "r": 0, "c": 24, "b": 190000},
      {"s": 0, "l": 0, "r": 0, "c": 12, "b": 0}
    ]
  },
  "network": {
    "icmp": [
      {"loss": 0.4, "latency": 12, "ok": true, "v": 1}
    ],
    "tcp": [
      {"loss": 0, "latency": 1, "ok": true, "v": 0}
    ]
  }
}
```

## devices

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `total` | integer | 系统总数，最多 30。 |
| `online` | integer | `status=up/online` 的设备数。 |
| `warn` | integer | `status=pending/warn/warning/degraded` 的设备数。 |
| `offline` | integer | down、paused 和未知状态的设备数。 |
| `items` | array | 按名称和 ID 排序的紧凑设备方块。 |

| 字段 | 取值 | 说明 |
| --- | --- | --- |
| `s` | `0/1/2/3` | 设备状态为在线 / 等待或警告 / 离线 / 暂停或未知。 |
| `l` | `0/1/2/3` | 负载颜色：绿 / 黄 / 红 / 未知。负载为 CPU、内存、磁盘中的最大值。 |
| `r` | `0/1/2/3` | RAM 颜色：绿 / 黄 / 红 / 未知，使用内存百分比。 |
| `c` | integer | `info.cpu` 取整后的百分比，缺失时为 `-1`。 |
| `b` | integer | Beszel `info.bb`，每秒上传和下载字节数之和，缺失时为 `-1`。 |

LOAD（字段 `l`）：

- `< 80`：绿色 `0`
- `>= 80 && < 90`：黄色 `1`
- `>= 90`：红色 `2`
- 指标缺失：未知 `3`

RAM（字段 `r`）继续使用黄色 65%、红色 90% 的阈值。

## network

网络监控来自：

```text
/api/collections/network_monitors/records?perPage=100&sort=protocol,target,id
```

只输出 `icmp` 和 `tcp`。其他协议目前忽略。

`network.icmp[]` 与 `network.tcp[]` 每项：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `loss` | number | `loss1h` 百分比；字段缺失或非法时为 `-1`。 |
| `latency` | integer | `round(res / 1000)` 毫秒；`res` 缺失或非法时为 `-1`。 |
| `ok` | boolean | `enabled=true` 且至少有一项有效遥测时为正。 |
| `v` | `0/1/2/3` | 延迟和丢包的综合颜色，取较严重的一项。编码与设备灯一致。 |

两项正常时亮绿灯。丢包大于 0% 为黄，大于 20% 为红。ICMP 延迟大于 100/500 ms 为黄/红，TCP 大于 500/2000 ms 为黄/红。停用、所属设备离线或缺少可判定的结果时亮灰灯。

## 缓存与陈旧状态

- Bridge 默认缓存 20 秒。
- systems 或 network monitors 任一上游请求失败时，整份上一快照会保留，包括 hosts、devices 和 network。
- 失败刷新返回 `fresh=false`；`ts` 更新为本次刷新时间，数据本身仍是上一份有效值。
- 首次刷新即失败时返回合法空结构：`hosts=[]`、`devices.items=[]`、`network.icmp=[]`、`network.tcp=[]`。
