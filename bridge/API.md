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
      {"s": 2, "l": 3, "r": 3},
      {"s": 0, "l": 1, "r": 0},
      {"s": 0, "l": 0, "r": 0}
    ]
  },
  "network": {
    "icmp": [
      {"loss": 0.4, "latency": 12, "ok": true}
    ],
    "tcp": [
      {"loss": 0, "latency": 1, "ok": true}
    ]
  }
}
```

## devices

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `total` | integer | 系统总数，最多 30。 |
| `online` | integer | `status=up/online` 的设备数。 |
| `warn` | integer | `status=warn/warning/degraded` 的设备数。 |
| `offline` | integer | 其余设备数，包括 down、paused、pending 和未知状态。 |
| `items` | array | 按异常优先、再按名称排序的紧凑设备方块。 |

`items[]` 只包含三个整数：

| 字段 | 取值 | 说明 |
| --- | --- | --- |
| `s` | `0/1/2/3` | 设备状态：up / warn / down / paused 或未知。 |
| `l` | `0/1/2/3` | 负载颜色：绿 / 黄 / 红 / 未知。负载为 CPU、内存、磁盘中的最大值。 |
| `r` | `0/1/2/3` | RAM 颜色：绿 / 黄 / 红 / 未知，使用内存百分比。 |

颜色阈值：

- `< 60`：绿色 `0`
- `>= 60 && < 80`：黄色 `1`
- `>= 80`：红色 `2`
- 指标缺失：未知 `3`

设备排序先按异常状态（down、未知、warn、up），同组内按负载和 RAM 严重度降序，最后按名称稳定排序。

## network

网络监控来自：

```text
/api/collections/network_monitors/records?perPage=100&sort=protocol,target
```

只输出 `icmp` 和 `tcp`。其他协议目前忽略。

`network.icmp[]` 与 `network.tcp[]` 每项：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `loss` | number | `loss1h` 百分比；字段缺失或非法时为 `-1`。 |
| `latency` | integer | `round(res / 1000)` 毫秒；`res` 缺失或非法时为 `-1`。 |
| `ok` | boolean | `enabled=true` 且至少有一项有效遥测时为正。 |

可用性判断与 Beszel 界面一致：`res > 0` 或 `loss1h > 0` 表示已有探测结果；两者都为零或缺失视为尚无结果。

## 缓存与陈旧状态

- Bridge 默认缓存 20 秒。
- systems 或 network monitors 任一上游请求失败时，整份上一快照会保留，包括 hosts、devices 和 network。
- 失败刷新返回 `fresh=false`；`ts` 更新为本次刷新时间，数据本身仍是上一份有效值。
- 首次刷新即失败时返回合法空结构：`hosts=[]`、`devices.items=[]`、`network.icmp=[]`、`network.tcp=[]`。