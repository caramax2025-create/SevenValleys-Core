# SevenValleys IPC v1 — 对外契约（唯一权威版本）

> **地位**：本文件是闭源客户端 / 本机控制台 / 云端 Agent 接入开源内核的**唯一公开契约**。
> **权威源**：`docs/IPC-v1-协议与许可边界.md`。本文件是它的「对外引用导出」，**只描述线路协议，不含内核实现源码、头文件、类名与构建细节，不复制任何内核代码**。
> 若有任何字段与权威源不一致，**一律以权威源为准**并以本文件为缺陷登记。
> 导出日期：2026-12-17 ｜ 契约版本：IPC v1（协议号 `1`）

---

## 0. 契约冻结声明（步骤 1 冻结项）

- 协议号恒为 `1`（v1），自 **2026-12-17** 起冻结为唯一对外版本。
- **只有破坏性变更才升 v2**；v2 发布后，v1 服务端继续保留 **≥12 个月**（不早于 2027-12-17 才允许下线）。
- 首版命令白名单固定为 **8 条**；新增命令须走协议版本评审，**不得在 v1 内静默扩展**。
- 闭源侧只依据本文件实现：管道名、token 文件、消息格式、命令、事件、错误码。

## 0.1 作废命名（旧施工方案 v1 的命名，禁止用于客户端实现）

| 作废命名（不得使用） | 正确命名（本契约） |
|---|---|
| `status` | `state.get` |
| `process.stop` | `core.stop` |
| 隐式连接即订阅事件 | 显式 `event.subscribe` / `event.unsubscribe` |
| 无鉴权 | `hello` + token 鉴权 |
| `config.set` / `client.kick` / `screen.list` / `log.tail` | 首版不提供（见 §4 白名单） |
| `stateChanged` / `connected` / `disconnected` 作为契约事件名 | 见 §5 事件表（legacy 字符串名） |
| `deskflow-core-ipc-v1` 以外的自造管道名 | `\\.\pipe\deskflow-core-ipc-v1` |

> 旧版纯文本协议管道 `deskflow-core` 原样保留，供既有 GPL 客户端使用，与 v1 **同时监听、互不影响**；但它不是闭源侧契约。

---

## 1. 传输层

| 项目 | 值 |
|---|---|
| 管道 / 本地套接字名 | Windows 命名管道 `\\.\pipe\deskflow-core-ipc-v1`；Unix socket `deskflow-core-ipc-v1` |
| 传输 | `QLocalServer` / `QLocalSocket`，本机回环，**不监听 TCP 端口** |
| 编码 | UTF-8，**每行一个 JSON 对象**，以 `\n` 结束（容忍 `\r\n`） |
| 最大行长度 | 256 KiB（262144 字节，不含换行符）；超限返回 `message_too_large` 并断开 |
| 分片 | 支持任意分片到达，服务端按连接缓冲；客户端应以完整行写入 |
| 空行 | 忽略 |
| 并发连接 | 最多 **16** 个；超限返回 `too_many_connections` 并断开新连接 |
| 未认证超时 | 连接建立后 **10 秒**内未完成 `hello` 鉴权 → `auth_timeout` 并断开 |
| 已认证空闲 | 不做空闲超时（事件 / 日志订阅需要长连接） |

---

## 2. 鉴权与 token

- 内核每次启动生成**新的随机 token**（32 字节系统随机数 → 64 位小写十六进制字符串），写入 token 文件并覆盖旧值，旧 token 立即失效。
- token 文件路径（按顺序）：
  1. 环境变量 `SEVENVALLEYS_IPC_V1_TOKEN_FILE`（若非空，内核与客户端都读取；用于服务 / 提权场景）；
  2. 否则 `<GenericDataLocation>/SevenValleys/ipc-v1.token`
     - Windows：`%LOCALAPPDATA%\SevenValleys\ipc-v1.token`
     - Linux：`~/.local/share/SevenValleys/ipc-v1.token`
- 文件内容：64 位十六进制 token（换行结尾），原子替换写入；Unix 权限 `0600`，Windows 位于当前用户目录。
- token 文件无法写入时 **IPC v1 不启动**（legacy 仍工作），内核日志记录错误。
- **客户端每次连接前重新读取 token 文件**（内核重启后 token 会变）。

连接状态机：

1. 新连接处于**未认证**状态，只接受 `hello`。
2. 未认证时发送任何其他命令 → `unauthenticated` 错误并**断开**。
3. `hello` token 校验失败 → `unauthorized` 错误并**断开**。
4. `hello` 校验成功 → 进入**已认证**状态，之后才可执行其他命令 / 订阅。
5. 重复 `hello` → `already_authenticated` 错误（连接保留）。
6. token 永不写入日志，失败仅记录警告。

安全边界（已知限制）：管道使用 `WorldAccessOption`，**访问控制依赖 token**；信任边界为「同机同用户 / 管理员可读 token」。若需防护同机低权限进程读取 token，属于二期 OS 级 ACL 加固。无 TLS（本机回环），token 只在本机管道中传输。

---

## 3. 消息格式

### 3.1 请求

```json
{"v":1,"id":"req-1","cmd":"state.get","params":{}}
```

| 字段 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `v` | number | 否 | 协议版本，当前恒为 `1`；服务端忽略 |
| `id` | string \| number \| null | 否 | 请求标识，响应原样回传；建议递增字符串 |
| `cmd` | string | 是 | 命令名 |
| `params` | object | 否 | 命令参数，缺省视为 `{}` |

### 3.2 成功响应

```json
{"v":1,"id":"req-1","ok":true,"data":{"pid":1234}}
```

### 3.3 错误响应

```json
{"v":1,"id":"req-1","ok":false,"error":{"code":"unknown_command","message":"unknown command: foo"}}
```

`id` 缺失或无法解析时为 `null`。`code` 为机器可读稳定标识；`message` 仅用于诊断，**客户端不得依赖文案**。

### 3.4 事件推送（服务端主动）

```json
{"v":1,"event":"connectionState","data":"Connected"}
```

- 只有在连接上执行 `event.subscribe` 后才收到 §5 事件（`bye` 例外，见 `core.stop`）。
- 事件没有 `id`，与命令响应共用同一行流；客户端按是否存在 `event` 字段区分。

---

## 4. 命令白名单（共 8 条；`hello` 之外均要求已认证）

| 命令 | params | 说明 |
|---|---|---|
| `hello` | `{ "token": "<64 hex>", "protocol"?: 1 }` | 鉴权；未认证状态唯一允许的命令 |
| `ping` | 无 | 存活探测 |
| `state.get` | 无 | 读取内核当前状态快照 |
| `event.subscribe` | 无 | 开始接收 §5 事件 |
| `event.unsubscribe` | 无 | 停止接收事件 |
| `log.subscribe` | `{ "level"?: "INFO" }` | 开始接收内核日志；可选最低级别（默认 `INFO`） |
| `log.unsubscribe` | 无 | 停止接收日志 |
| `core.stop` | 无 | 请求内核优雅退出（等价 legacy `stop`） |

### 4.1 `hello`

请求：`{"v":1,"id":1,"cmd":"hello","params":{"token":"<64 hex>","protocol":1}}`

成功 `data`：

```json
{
  "protocol": 1,
  "pid": 1234,
  "mode": "server",
  "startedAt": "2026-12-16T05:00:00.000Z",
  "uptimeSec": 0,
  "version": { "brand": "V3.57", "version": "1.27.75", "gitSha": "abc1234", "display": "1.27.75" },
  "commands": ["hello","ping","state.get","event.subscribe","event.unsubscribe","log.subscribe","log.unsubscribe","core.stop"]
}
```

- `mode`：`server` 或 `client`（内核启动模式）。
- `params.protocol` 若为非 `1` → `unsupported_protocol` 并断开。
- 缺少 `token` 或不是字符串 → `invalid_params` 并断开。
- `hello` 成功**不自动订阅事件**，需再发 `event.subscribe`。

### 4.2 `ping`

成功 `data`：`{"pong": true, "time": "2026-12-16T05:00:01.000Z"}`

### 4.3 `state.get`

成功 `data`：

```json
{
  "pid": 1234,
  "mode": "server",
  "protocol": 1,
  "startedAt": "2026-12-16T05:00:00.000Z",
  "uptimeSec": 42,
  "connectionState": "Connected",
  "connectedClients": ["Office-PC"],
  "securityLevel": "",
  "version": { "brand": "V3.57", "version": "1.27.75", "gitSha": "abc1234", "display": "1.27.75" }
}
```

| 字段 | 说明 |
|---|---|
| `connectionState` | `Disconnected` / `Connecting` / `Connected` / `Listening`；尚未收到广播时为 `null` |
| `connectedClients` | 客户端名数组（空为 `[]`） |
| `securityLevel` | 加密状态字符串；未知为 `""` |
| `startedAt` / `uptimeSec` | 内核启动时间（UTC ISO8601）与运行秒数 |

> 状态值为内核既有广播缓存，首次广播到达前为初始值；客户端**不得自行猜测 / 维护状态**。

### 4.4 `event.subscribe` / `event.unsubscribe`

成功 `data`：`{"subscribed": true}` / `{"subscribed": false}`。订阅按连接生效，可重复调用。

### 4.5 `log.subscribe` / `log.unsubscribe`

- `level` 可选、大小写不敏感：`FATAL` / `ERROR` / `WARNING` / `INFO` / `DEBUG` / `VERBOSE`，默认 `INFO`；非法值 → `invalid_params`。
- 语义：只推送优先级**不高于**订阅级别的日志（订阅 `INFO` 则 `DEBUG` / `VERBOSE` 不推送）。
- 成功 `data`：`{"subscribed": true, "level": "INFO"}`；退订：`{"subscribed": false}`。
- 每条日志以事件推送：`{"v":1,"event":"log","data":{"level":"INFO","message":"[2026-12-16T05:00:02.123Z] INFO: ..."}}`
- `message` 为内核日志格式化整行文本，单条最长 8192 字符（超出截断）；顺序按投递顺序。
- 日志订阅与事件订阅**互相独立**；日志只在有订阅者时转发。

### 4.6 `core.stop`

- 成功响应：`{"v":1,"id":...,"ok":true,"data":{"stopping":true}}`
- 随后向**所有已认证连接**推送终止事件 `{"v":1,"event":"bye","data":""}`（不要求先 `event.subscribe`），刷新后内核优雅退出，连接最终关闭。
- 停止期间收到任何命令（`hello` 除外）→ `shutting_down` 错误。

---

## 5. 事件列表（`event.subscribe` 后推送，共 10 项）

事件名沿用内核 legacy 广播名，`data` 为字符串（`log` 除外）；客户端应容忍未知事件名。

| event | data 示例 | 说明 |
|---|---|---|
| `connectionState` | `"Connecting"` / `"Connected"` / `"Listening"` / `"Disconnected"` | 内核连接状态变化 |
| `connectedClients` | `"PC-A,PC-B"` | 已连接客户端列表（逗号分隔，可为空串） |
| `secureSocket` | `"1.2"` 等 | TLS / 加密状态变化 |
| `connectionRefused` | `"IncompatibleVersion"` / `"ClientVersionTooOld"` 等 | 客户端被拒绝 |
| `retryIn` | `"5"` | 客户端重连倒计时秒数 |
| `peerFingerprint` | 指纹字符串 | 对端证书指纹 |
| `missingKeyboardLayouts` | 布局列表 | 客户端缺少的键盘布局 |
| `unrecognisedClient` | 客户端名 | 服务端遇到未识别客户端 |
| `bye` | `""` | 内核即将退出（`core.stop` 时发给所有已认证连接） |
| `log` | 对象（见 §4.5） | 仅日志订阅连接收到 |

> 事件 `data` 目前为 legacy 字符串，属 v1 兼容策略；后续协议版本可对结构化字段提供对象形式。

---

## 6. 错误码（共 12 项）

| code | 含义 | 是否断开连接 |
|---|---|---|
| `bad_request` | 非法 JSON、非对象、缺 `cmd` 或字段类型错误 | 否（保持连接） |
| `message_too_large` | 单行超过 256 KiB | 是 |
| `too_many_connections` | 并发连接超过 16 | 是（新连接） |
| `auth_timeout` | 10 秒内未完成认证 | 是 |
| `unauthenticated` | 未认证时发送了 `hello` 以外的命令 | 是 |
| `unauthorized` | `hello` token 不正确 | 是 |
| `unsupported_protocol` | `hello` 指定了不支持的协议号 | 是 |
| `invalid_params` | 参数缺失 / 类型 / 取值非法（如 `log.subscribe.level`） | 视场景（`hello` 断开，其余保留） |
| `already_authenticated` | 已认证后再次 `hello` | 否 |
| `unknown_command` | 未知命令名 | 否 |
| `shutting_down` | 内核正在停止 | 否 |
| `internal_error` | 服务端内部错误（**预留码**：v1 首版无内部异常回传路径，不产生此码；客户端须能解析但不应期待收到） | 否 |

---

## 7. 交互示例

连接、鉴权、订阅、读状态：

```
C -> {"v":1,"id":"1","cmd":"hello","params":{"token":"<64 hex>","protocol":1}}
S -> {"v":1,"id":"1","ok":true,"data":{"protocol":1,"pid":4321,"mode":"server",...}}
C -> {"v":1,"id":"2","cmd":"event.subscribe"}
S -> {"v":1,"id":"2","ok":true,"data":{"subscribed":true}}
C -> {"v":1,"id":"3","cmd":"log.subscribe","params":{"level":"INFO"}}
S -> {"v":1,"id":"3","ok":true,"data":{"subscribed":true,"level":"INFO"}}
C -> {"v":1,"id":"4","cmd":"state.get"}
S -> {"v":1,"id":"4","ok":true,"data":{"pid":4321,"mode":"server","connectionState":"Listening",...}}
S -> {"v":1,"event":"log","data":{"level":"INFO","message":"..."}}
```

优雅停止：

```
C -> {"v":1,"id":"9","cmd":"core.stop"}
S -> {"v":1,"id":"9","ok":true,"data":{"stopping":true}}
S -> {"v":1,"event":"bye","data":""}
(内核退出，管道关闭)
```

---

## 8. 实现方红线（闭源侧必须遵守）

1. **不得** `#include` 内核仓库头文件、**不得**链接内核静态 / 动态库、**不得**复制内核源码片段；序列化 / 反序列化按本文件独立实现。（R1：内核源码版权头保留；闭源侧不复制）
2. **不得**读取 / 依赖内核内部实现细节（如 `CoreIpcServer` 的 legacy 文本命令），只用本文件列出的管道名、token 文件、消息格式。
3. 安装包可「聚合」分发内核二进制与闭源程序，但必须随包提供内核对应源码（含构建脚本）与许可文本，且**不得**通过 EULA 限制用户替换 / 再分发内核。
4. 付费限制（账号 / 机器数 / VIP / 远程）只能在闭源侧或云端；**不得**在 GPL 内核加付费解锁 / 授权校验。
5. 内核继续履行 GPL 义务：随分发提供完整对应源码与构建脚本，不限制接收者依 GPL 再分发内核。

> 首版明确不做：`config.set`、`client.kick`、远程控制面（HTTPS/WSS）、多用户 ACL、`process.start`（内核由闭源壳自行以 `SevenValleys-core.exe <server|client>` 拉起）。
