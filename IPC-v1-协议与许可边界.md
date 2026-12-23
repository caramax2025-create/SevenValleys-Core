# 七谷智能 IPC v1 协议与许可边界说明

- 版本：IPC v1（协议号 `1`）
- 适用产品：V3.57 及之后内核 `SevenValleys-core.exe`
- 状态：首版实现（本机只读 + 启停 + 日志订阅 + 事件订阅）
- 依赖：Qt 6（`QLocalServer` / `QLocalSocket`），无新增第三方依赖

本文档是**闭源客户端 / 控制台 / 云端 Agent 接入开源内核的唯一公开契约**。闭源侧只允许依据本文档实现客户端，不得复制、包含或链接内核的 GPL 源码、头文件与静态库。

---

## 1. 目标与范围

- 让闭源软件通过一个**稳定的本机进程间协议**接入开源内核：读取运行状态、订阅事件与日志、请求内核优雅停止。
- 内核（`SevenValleys-core.exe` 及其链接的 GPL 库、构建脚本、对应源码）保持 GPL-2.0-only 开源；闭源软件独立进程、独立仓库、独立构建。
- 旧版纯文本协议（`deskflow-core` 管道）**原样保留**，继续供现有 GPL 客户端使用；IPC v1 使用独立管道，互不影响。
- 首版**不开配置写操作**，不开远程网络端口，不提供拉起内核的能力（`process.start` 由闭源客户端自行以 `SevenValleys-core.exe <server|client>` 拉起内核完成）。

### 首版不做（明确边界）

- 配置写入（`config.set`）、客户端踢出（`client.kick`）——后续版本单独评估权限模型后再开。
- 远程控制面（HTTPS/WSS）——属于云平台二期，不在本机 IPC 内。
- 多用户隔离的 ACL 管理——见 §4 安全边界与已知限制。

---

## 2. 许可证边界（必须遵守）

| 层 | 代码位置 | 许可 | 是否可闭源 | 与内核的边界 |
|---|---|---|---|---|
| 内核 `SevenValleys-core.exe` 及 `src/lib/deskflow/ipc/**` | 本仓库 | GPL-2.0-only | 否 | 提供 IPC v1 服务端 |
| 现有客户端 GUI（如继续分发） | `src/lib/gui/**` | GPL 衍生 | 否 | 走 legacy 协议 |
| 闭源客户端壳 / 本机控制台 | **独立仓库** | 商业许可 | 是 | 仅通过本协议连接 |
| 云平台（账号、VIP、机群、计费、远程运维） | **独立仓库** | 商业许可 | 是 | HTTPS，不直接接触内核 |

红线：

1. 闭源程序**不得** `#include` 内核仓库头文件、**不得**链接内核静态/动态库、**不得**复制内核源码片段。IPC 消息的序列化/反序列化由闭源侧按本文档独立实现。
2. 闭源程序**不得**读取、依赖内核内部实现细节（如 `CoreIpcServer` 的 legacy 文本命令），只能使用本文档列出的管道名、token 文件、消息格式。
3. 安装包可以“聚合”分发内核二进制与闭源程序，但必须随包提供内核对应源码（含构建脚本）与许可文本，且不得通过 EULA 限制用户替换、再分发内核。
4. 付费限制（账号、机器数上限、VIP 等级、远程功能等）只能放在闭源侧或云端；**不得**在 GPL 内核里加入付费解锁/授权校验逻辑。
5. 内核继续履行 GPL 义务：随分发提供完整对应源码与构建脚本，不限制接收者依 GPL 再分发内核。

---

## 3. 传输层

| 项目 | 值 |
|---|---|
| 管道/本地套接字名 | Windows 命名管道 `\\.\pipe\deskflow-core-ipc-v1`；Unix socket `deskflow-core-ipc-v1`（由 `kCoreIpcV1Name` 生成） |
| 传输 | `QLocalServer` / `QLocalSocket`，本机回环，不监听 TCP 端口 |
| 编码 | UTF-8，**每行一个 JSON 对象**，以 `\n` 结束（容忍 `\r\n`） |
| 最大行长度 | 256 KiB（262144 字节，不含换行符）；超限返回 `message_too_large` 并断开 |
| 分片 | 支持任意分片到达，服务端按连接缓冲；但客户端应以完整行写入 |
| 空行 | 忽略 |
| 并发连接 | 最多 16 个；超限返回 `too_many_connections` 并断开新连接 |
| 未认证超时 | 连接建立后 10 秒内未完成 `hello` 鉴权 → `auth_timeout` 并断开 |
| 已认证空闲 | 不做空闲超时（事件/日志订阅需要长连接） |

> 旧版 `deskflow-core` 管道不受影响，两套服务同时监听。

---

## 4. 鉴权与 token

- 内核每次启动生成**新的随机 token**（32 字节系统随机数 → 64 位小写十六进制字符串），写入 token 文件并覆盖旧值。旧 token 立即失效。
- token 文件路径：
  1. 环境变量 `SEVENVALLEYS_IPC_V1_TOKEN_FILE`（若非空，内核与闭源客户端都读取它；用于服务/提权等特殊场景）；
  2. 否则 `<GenericDataLocation>/SevenValleys/ipc-v1.token`；
     - Windows：`%LOCALAPPDATA%\SevenValleys\ipc-v1.token`
     - Linux：`~/.local/share/SevenValleys/ipc-v1.token`
- 文件内容：64 位十六进制 token（换行结尾），写入为原子替换；Unix 权限 `0600`，Windows 位于当前用户目录。
- 若 token 文件无法写入，**IPC v1 不启动**（仅影响 v1，legacy 仍工作），内核日志记录错误。
- 客户端每次连接前重新读取 token 文件（内核重启后 token 会变）。

连接状态机：

1. 新连接处于 **未认证** 状态，只接受 `hello`。
2. 未认证时发送任何其他命令 → `unauthorized` 语义的 `unauthenticated` 错误并**断开**。
3. `hello` 校验 token 失败 → `unauthorized` 错误并**断开**。
4. `hello` 校验成功 → 进入 **已认证** 状态；之后才可执行其他命令/订阅。
5. 重复 `hello` → `already_authenticated` 错误（连接保留）。
6. token 永不写入日志；失败仅记录警告。

安全边界说明（已知限制）：

- 管道使用 `WorldAccessOption`（兼容内核以服务/提权身份运行、客户端为普通用户的场景），**访问控制依赖 token**：未拿到 token 的其他本机进程无法通过鉴权；token 文件位于用户目录，其他普通用户默认不可读。
- 该模型以“同机同用户/管理员可读 token”为信任边界；如果部署要求防护同机低权限进程读取 token，需要后续版本增加操作系统级 ACL / 管道安全描述符，属于二期安全加固项。
- 无 TLS（本机回环），token 只在本机管道中传输。

---

## 5. 消息格式

### 5.1 请求

```json
{"v":1,"id":"req-1","cmd":"state.get","params":{}}
```

| 字段 | 类型 | 必填 | 说明 |
|---|---|---|---|
| `v` | number | 否 | 协议版本，当前恒为 `1`；服务端忽略 |
| `id` | string \| number \| null | 否 | 请求标识，响应原样回传；建议使用递增字符串 |
| `cmd` | string | 是 | 命令名 |
| `params` | object | 否 | 命令参数，缺省视为 `{}` |

### 5.2 成功响应

```json
{"v":1,"id":"req-1","ok":true,"data":{"pid":1234}}
```

### 5.3 错误响应

```json
{"v":1,"id":"req-1","ok":false,"error":{"code":"unknown_command","message":"unknown command: foo"}}
```

`id` 缺失或无法解析时为 `null`。`code` 为机器可读的稳定标识；`message` 仅用于诊断，客户端不得依赖文案。

### 5.4 事件推送（服务端主动）

```json
{"v":1,"event":"connectionState","data":"Connected"}
```

- 只有在连接上执行 `event.subscribe` 后才会收到 §7 的事件（`bye` 例外，见 `core.stop`）。
- 事件没有 `id`，与命令响应共用同一行流；客户端按是否存在 `event` 字段区分。

---

## 6. 命令

首版命令白名单（`hello` 之外的命令均要求已认证）：

| 命令 | params | 说明 |
|---|---|---|
| `hello` | `{ "token": "<64 hex>", "protocol"?: 1 }` | 鉴权；未认证状态唯一允许的命令 |
| `ping` | 无 | 存活探测 |
| `state.get` | 无 | 读取内核当前状态快照 |
| `event.subscribe` | 无 | 开始接收 §7 事件 |
| `event.unsubscribe` | 无 | 停止接收事件 |
| `log.subscribe` | `{ "level"?: "INFO" }` | 开始接收内核日志；可选最低级别（默认 `INFO`） |
| `log.unsubscribe` | 无 | 停止接收日志 |
| `core.stop` | 无 | 请求内核优雅退出（等价 legacy `stop`） |

### 6.1 `hello`

请求：

```json
{"v":1,"id":1,"cmd":"hello","params":{"token":"<64 hex>","protocol":1}}
```

成功 `data`：

```json
{
  "protocol": 1,
  "pid": 1234,
  "mode": "server",
  "startedAt": "2026-12-16T05:00:00.000Z",
  "uptimeSec": 0,
  "version": {
    "brand": "V3.57",
    "version": "1.27.75",
    "gitSha": "abc1234",
    "display": "1.27.75"
  },
  "commands": [
    "hello","ping","state.get",
    "event.subscribe","event.unsubscribe",
    "log.subscribe","log.unsubscribe","core.stop"
  ]
}
```

- `mode`：`server` 或 `client`（内核启动模式）。
- `params.protocol` 若出现且不等于 `1` → `unsupported_protocol` 并断开。
- 缺少 `token` 或不是字符串 → `invalid_params` 并断开。
- 注意：`hello` 成功本身不自动订阅事件，需要再发 `event.subscribe`。

### 6.2 `ping`

成功 `data`：`{"pong": true, "time": "2026-12-16T05:00:01.000Z"}`

### 6.3 `state.get`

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
  "version": {
    "brand": "V3.57",
    "version": "1.27.75",
    "gitSha": "abc1234",
    "display": "1.27.75"
  }
}
```

| 字段 | 说明 |
|---|---|
| `connectionState` | 最近一次内核广播的状态：`Disconnected` / `Connecting` / `Connected` / `Listening`；尚未收到广播时为 `null` |
| `connectedClients` | 最近一次 `connectedClients` 广播解析出的客户端名数组（空为 `[]`） |
| `securityLevel` | 最近一次 `secureSocket` 广播携带的字符串；未知为 `""` |
| `startedAt` / `uptimeSec` | 内核启动时间（UTC ISO8601）与运行秒数 |

缓存值来自内核既有状态广播（与 legacy 通道同源），首次广播到达前为初始值。

### 6.4 `event.subscribe` / `event.unsubscribe`

成功 `data`：`{"subscribed": true}` / `{"subscribed": false}`。订阅按连接生效，可重复调用。

### 6.5 `log.subscribe` / `log.unsubscribe`

- `level` 可选，取值不区分大小写：`FATAL`、`ERROR`、`WARNING`、`INFO`、`DEBUG`、`VERBOSE`，默认 `INFO`。非法值 → `invalid_params`。
- 语义：只推送优先级**不高于**订阅级别的日志（如订阅 `INFO`，则 `DEBUG`/`VERBOSE` 不推送）。
- 成功 `data`：`{"subscribed": true, "level": "INFO"}`；退订返回 `{"subscribed": false}`。
- 每条日志以事件形式推送：

```json
{"v":1,"event":"log","data":{"level":"INFO","message":"[2026-12-16T05:00:02.123Z] INFO: ..."}}
```

- `message` 为内核日志格式化后的整行文本，单条最长 8192 字符（超出截断）。日志由内核日志输出器转发，可能来自任意线程，顺序按投递顺序。
- 日志订阅与事件订阅互相独立；日志只在有订阅者时转发，不落盘额外副本。

### 6.6 `core.stop`

- 成功响应：`{"v":1,"id":...,"ok":true,"data":{"stopping":true}}`
- 随后服务端向所有已认证连接推送终止事件 `{"v":1,"event":"bye","data":""}`（不要求先 `event.subscribe`），刷新后请求内核优雅退出；连接最终被关闭。
- 正在停止期间收到任何命令（`hello` 除外）→ `shutting_down` 错误。
- 等价于 legacy 协议的 `stop`；内核退出由主程序走既有清理路径。

---

## 7. 事件列表（`event.subscribe` 后推送）

事件名与内核 legacy 广播名保持一致，`data` 为字符串（与 legacy 参数完全一致，便于对照）；`log` 事件除外（见 §6.5）。

| event | data 示例 | 说明 |
|---|---|---|
| `connectionState` | `"Connecting"` / `"Connected"` / `"Listening"` / `"Disconnected"` | 内核连接状态变化 |
| `connectedClients` | `"PC-A,PC-B"` | 服务端已连接客户端列表（逗号分隔，可能为空串） |
| `secureSocket` | `"1.2"` 等 | TLS/加密状态变化 |
| `connectionRefused` | `"IncompatibleVersion"` / `"ClientVersionTooOld"` 等 | 客户端被拒绝 |
| `retryIn` | `"5"` | 客户端重连倒计时秒数 |
| `peerFingerprint` | 指纹字符串 | 对端证书指纹 |
| `missingKeyboardLayouts` | 布局列表 | 客户端缺少的键盘布局 |
| `unrecognisedClient` | 客户端名 | 服务端遇到未识别客户端 |
| `bye` | `""` | 内核即将退出（`core.stop` 时发给所有已认证连接） |
| `log` | 对象（见 §6.5） | 仅日志订阅连接收到 |

> 事件 `data` 目前为 legacy 字符串，属于 v1 兼容策略；后续协议版本可对结构化字段提供对象形式。客户端应按字符串处理并容忍未知事件名。

---

## 8. 错误码

| code | 含义 | 是否断开连接 |
|---|---|---|
| `bad_request` | 非法 JSON、非对象、缺 `cmd` 或字段类型错误 | 否（保持连接） |
| `message_too_large` | 单行超过 256 KiB | 是 |
| `too_many_connections` | 并发连接超过 16 | 是（新连接） |
| `auth_timeout` | 10 秒内未完成认证 | 是 |
| `unauthenticated` | 未认证时发送了 `hello` 以外的命令 | 是 |
| `unauthorized` | `hello` token 不正确 | 是 |
| `unsupported_protocol` | `hello` 指定了不支持的协议号 | 是 |
| `invalid_params` | 参数缺失/类型/取值非法（如 `log.subscribe` 的 `level`） | 视场景（`hello` 断开，其余保留） |
| `already_authenticated` | 已认证后再次 `hello` | 否 |
| `unknown_command` | 未知命令名 | 否 |
| `shutting_down` | 内核正在停止 | 否 |
| `internal_error` | 服务端内部错误 | 否 |

---

## 9. 交互示例

### 9.1 连接、鉴权、订阅、读状态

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

### 9.2 优雅停止

```
C -> {"v":1,"id":"9","cmd":"core.stop"}
S -> {"v":1,"id":"9","ok":true,"data":{"stopping":true}}
S -> {"v":1,"event":"bye","data":""}
(内核退出，管道关闭)
```

---

## 10. 验收与已知限制

### 10.1 自动化验收（`IpcV1Tests`）

| 用例 | 覆盖点 |
|---|---|
| token 生成与文件 | 64 位 hex、文件存在、启动轮换（按内核重启逻辑） |
| 未认证访问 | 非 `hello` → `unauthenticated` + 断开 |
| 错误 token | `unauthorized` + 断开 |
| 正常鉴权 | `hello` 返回协议号/版本/命令表；`ping`；未知命令 |
| 状态与事件 | `state.get` 初始值、`event.subscribe` 后事件推送与缓存更新、`event.unsubscribe` |
| 分片与坏包 | 无换行的分片拼接；非法 JSON → `bad_request` 后连接仍可用 |
| 日志订阅 | `log.subscribe` 过滤级别、`log` 事件、`unsubscribe` 后不再推送 |
| 超长行 | >256 KiB → `message_too_large` + 断开 |
| 并发上限 | 第 17 个连接 → `too_many_connections` |
| 停止 | `core.stop` 返回 `stopping`、推送 `bye`、触发 `stopProcessRequested` |

### 10.2 已知限制（后续版本处理）

1. 客户端连接数上限 16 / 未认证超时 10 秒为硬编码，后续可做配置。
2. 无配置写、无 `client.kick`、无远程控制面；无启动内核能力。
3. token 文件权限依赖用户目录默认 ACL；同机低权限进程的场景需要 OS 级 ACL 加固（二期）。
4. legacy 协议缓冲区对半包处理较弱（历史实现），v1 已单独实现正确分片缓冲，两者互不影响。
5. `state.get` 的连接状态来自既有广播缓存，内核刚启动且尚未广播时字段为 `null`。
