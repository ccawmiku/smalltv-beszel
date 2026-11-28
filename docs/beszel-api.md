# Bridge API contract

## `GET /healthz`

```json
{"status":"ok"}
```

Health means the HTTP process is alive. A failed upstream refresh is reported by `fresh=false` on the snapshot endpoint.

## `GET /v1/snapshot`

```json
{
  "ts": 1790000000,
  "fresh": true,
  "hosts": [
    {
      "id": "router",
      "name": "iStoreOS",
      "status": "up",
      "cpu": 12,
      "mem": 38,
      "disk": 44,
      "temp": 54,
      "updated": 1789999990
    }
  ]
}
```

Fields:

| Field | Type | Meaning |
|---|---|---|
| `ts` | integer | Bridge snapshot time, Unix seconds |
| `fresh` | boolean | Current upstream refresh succeeded |
| `hosts` | array | Systems shared with the readonly user |
| `hosts[].id` | string | Beszel system ID |
| `hosts[].name` | string | Beszel system name |
| `hosts[].status` | string | Beszel status such as `up` |
| `hosts[].cpu` | integer | CPU percentage, rounded; `-1` if unavailable |
| `hosts[].mem` | integer | Memory percentage, rounded; `-1` if unavailable |
| `hosts[].disk` | integer | Disk percentage, rounded; `-1` if unavailable |
| `hosts[].temp` | integer | Dashboard temperature C, rounded; `-1` if unavailable |
| `hosts[].updated` | integer | Beszel record update time, Unix seconds; `0` if unavailable |

## Compatibility rules

- Additive fields are allowed.
- Existing field names and types must not change within firmware `v0.1.x`.
- The Bridge returns at most the first two hosts, sorted by name, and caps ID/name/status lengths so the snapshot stays below 2048 bytes.
- The firmware also reads at most the first two hosts.
- The Bridge requests Beszel systems sorted by name; share exactly the two systems that should appear.
- On upstream failure, the Bridge keeps the last host array and sets `fresh=false`.
- Credentials and Bearer tokens must never appear in responses or logs.
