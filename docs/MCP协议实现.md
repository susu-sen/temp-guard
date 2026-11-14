# MCP 协议实现（ESP32 固件侧）

本文记录的是**实测报文**，不是照 MCP 规范文档抄的。云端实际行为和文档有出入的地方，以这里为准。

## 整体链路

```
ESP32-S3
  └─ FreeRTOS 任务（16KB 栈，core 0）
       └─ WebSocketsClient
            └─ TLS（根证书不校验，走 insecure）
                 └─ wss://api.xiaozhi.me/mcp/?token=...
                      └─ JSON-RPC 2.0
                           ├─ initialize / initialized
                           ├─ tools/list（云端主动要）
                           ├─ ping → {}
                           └─ tools/call → content + structuredContent + isError
```

## 握手时序

### 1. 云端发 initialize

```json
{"id":0,"jsonrpc":"2.0","method":"initialize","params":{
  "protocolVersion":"2024-11-05",
  "capabilities":{"sampling":{},"roots":{"listChanged":false}},
  "clientInfo":{"name":"xz-mcp-broker","version":"0.0.1"}
}}
```

注意 `protocolVersion` 是 **2024-11-05**，不是 2025 系列的版本号。

### 2. 设备回 initialize result

```json
{"jsonrpc":"2.0","id":0,"result":{
  "protocolVersion":"2024-11-05",
  "capabilities":{"experimental":{},"prompts":{"listChanged":false},
                  "resources":{"subscribe":false,"listChanged":false},
                  "tools":{"listChanged":false}},
  "serverInfo":{"name":"temp-guard","version":"1.0.0"}
}}
```

### 3. 云端发 notifications/initialized

```json
{"jsonrpc":"2.0","method":"notifications/initialized"}
```

**没有 `id`，不要回任何东西。** 回了会打乱后续 id 序列。

### 4. 云端主动要 tools/list

```json
{"id":1,"jsonrpc":"2.0","method":"tools/list","params":{}}
```

这一点容易踩空：很多人以为客户端握手完要主动上报工具列表，实际上**云端会自己来要**。设备只需要在收到请求时把 `mcp_tools.h` 里那份 JSON 返回即可。

### 5. ping

```json
{"id":2,"jsonrpc":"2.0","method":"ping","params":{}}
```

必须回：

```json
{"jsonrpc":"2.0","id":2,"result":{}}
```

**不回会被踢下线**，而且踢掉之后不一定立刻重连，表现为"小智说连不上但板子还在线"。

### 6. tools/call

```json
{"id":4,"jsonrpc":"2.0","method":"tools/call","params":{
  "name":"get_status",
  "arguments":{},
  "clientId":null,
  "serialNumber":"",
  "speakerId":null,
  "_meta":{"clientId":null,"serialNumber":"","agentId":<云端下发>,"speakerId":null}
}}
```

工具名和参数在 `params.name` / `params.arguments`，`_meta` 里那一串是云端设备上下文，**原样忽略即可，不需要解析也不需要回填**。

### 7. tools/call 响应（三件套）

```json
{"jsonrpc":"2.0","id":4,"result":{
  "content":[{"type":"text","text":"温度哨兵当前状态：\n温度：27.5℃\n湿度：71.9%\n..."}],
  "structuredContent":{"result":"温度哨兵当前状态：\n温度：27.5℃\n湿度：71.9%\n..."},
  "isError":false
}}
```

- `content` 是给语音合成念的文本
- `structuredContent` 是结构化结果，**缺了有风险**，按实测三件套全给
- `isError` 必须显式 `false`，出错时 `true` 并把原因写进 `content`

## 工具定义从哪来

`src/mcp_tools.h` 里那份 JSON 不是手写的，是从电脑版桥（FastMCP 自动生成的 schema）实测抓出来后原样导出的：

```c
static const char MCP_TOOLS_JSON[] = R"MCPTOOLS([{...},{...}])MCPTOOLS";
```

用原始字符串字面量 `R"MCPTOOLS(...)MCPTOOLS"` 包住，省掉所有引号转义。代价是内容里不能出现 `)MCPTOOLS"` 这个序列——JSON 里不会出现，安全。

**不要手改这份 JSON。** 云端依赖里面的 `description`（决定什么时候调用这个工具）和 `inputSchema` / `outputSchema`。改了之后小智可能不再调用，或者调用后解析失败。

描述里那句「返回的是哨兵实测值，禁止凭记忆编」不是装饰——不加这句，模型有时候会顺着上下文编一个温度出来。

## 固件侧代码结构

```c
#define MCP_ENABLE 1

#if MCP_ENABLE
  #include <WebSocketsClient.h>
  #if __has_include("mcp_secret.h")
    #include "mcp_secret.h"
  #endif
  #include "mcp_tools.h"
  #ifndef MCP_ENDPOINT
    #define MCP_ENDPOINT ""     // 没有 secret 文件 = 不启用
  #endif
#endif
```

`__has_include` + `#ifndef` 两层兜底，保证**删掉 token 文件后仍然能编译**，只是不连 MCP。

### 任务启动

在 `loop()` 里挂一行 `mcpTick();`，它负责「WiFi 通了才起任务，且只起一次」：

```c
if (mcpTaskStarted || !wifiOk) return;
xTaskCreatePinnedToCore(mcpTask, "mcp", 16 * 1024, NULL, 1, NULL, 0);
mcpTaskStarted = true;
```

16KB 栈是必须的——TLS 握手 + JSON 解析在 8KB 栈下会栈溢出，表现为随机重启。

### 工具回调

```c
static void toolForceOn() {
  portENTER_CRITICAL(&mcpMux);
  mode = MODE_FORCE_ON;
  portEXIT_CRITICAL(&mcpMux);
  setFan(true);        // 直接调内部函数
  saveMode();          // 写 NVS，放在临界区外面
}
```

`portENTER_CRITICAL` 只包「改 mode」这一行，**不要把 `saveMode()` 也包进去**——它要写 Flash，几十毫秒，临界区里干这个会拖慢甚至触发看门狗。

## 三条硬约束（都是踩出来的）

### ① 工具回调绝不走 HTTP 回环

最直觉的写法是让 MCP 任务 `GET http://127.0.0.1/fan/on`，复用现成的 HTTP 路由。**这条路会死锁。**

原因：`WebServer` 是单线程的，`server.handleClient()` 在主 `loop()` 里被调用。MCP 任务发请求后等响应，而能响应它的 `handleClient()` 正卡在 `loop()` 里等 MCP 任务让出 CPU——两边互等。

正确做法是直接调用内部函数 `setFan()` / `saveMode()`，直接读 `tempFiltered` / `mode` 这些变量。

### ② TLS 握手必须放独立任务

`beginSSL()` 会阻塞 2~5 秒。放在 `loop()` 里，这 2~5 秒内温度采样、按键扫描、屏幕刷新全部停摆，屏幕会明显卡一下。

### ③ 同一个 token 只能有一个客户端

云端按 token 识别设备，第二个客户端连上会把第一个踢掉。所以从「电脑桥」切到「固件内置」时，**必须先关电脑桥**；回退时顺序反过来——先停固件侧 MCP，再启电脑桥。顺序反了就是两边互相踢，看起来像"怎么都连不上"。

## 重连策略

| 层 | 机制 |
|---|---|
| WebSocket 断线 | 库内置，`setReconnectInterval(5000)` |
| 假死（socket 在但没数据） | `enableHeartbeat(15000, 3000, 2)`：15 秒发一次 ping，3 秒超时，连续 2 次判死重连 |
| WiFi 掉线 | 30 秒非阻塞重试，恢复后自动继续 |
| 断电重启 | 上电重新走完整流程 |

`/api/mcp` 返回的 `up_s` 是「本次连接已持续多少秒」。判断有没有偷偷重连过，**看 `up_s` 会不会归零，不要看 `up` 布尔值**——重连成功后 `up` 一直是 `true`，看不出中间断过。

## 实测稳定性

| 项目 | 结果 |
|---|---|
| 连续在线 | 2.41 小时（`up_s` 517→8662，单调无归零） |
| 重连次数 | 0 |
| heap 波动 | 202,380~202,640（幅度 260 字节） |
| heap 趋势 | +0.08 B/分钟（4 小时累计 +19 B，无泄漏） |
| TLS 常驻 | ≈46KB（连上即固定，不随时间增长） |

## 已知待改进

- **token 硬编码在头文件里**。换 token 要重新编译烧录，且第二年到期时容易忘。后续应该做成「网页粘贴 + 存 NVS」。
- **没有断网重连的长期实测**。代码层有 30 秒重试逻辑，但没真的拔过路由器验证。
- **单个 token 单连接**。多设备要么各自申请接入点，要么中间加一层网关。
