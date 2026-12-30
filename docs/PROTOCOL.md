# Termux NPU Wire Protocol v1

## 传输层

- 主通道：abstract unix socket `@termux.npu`（SOCK_STREAM）
- 回退：filesystem socket `$PREFIX/var/run/npu.sock`
- 冷启动：`am broadcast`（仅连接失败时，对齐 termux-api 行为）
- 安全：`SO_PEERCRED` 校验 uid == app uid（sharedUserId="com.termux"）
- 帧上限：payload ≤ 512 MiB；大张量分块（256 KiB/帧）流式回传
- 零拷贝：`NPU_FLAG_HAS_FD` + SCM_RIGHTS 传 memfd（大模型 I/O 时启用）

## 帧格式（24 字节小端头）

```
0   magic       u32 = 0x4E505553 ("NPUS")
4   version     u16 = 1
6   type        u16
8   flags       u32  bit0 JSON, bit1 HAS_FD, bit2 LAST, bit3 INLINE_BLOB
12  stream_id   u32（请求/响应配对，多路复用）
16  payload_len u32
20  reserved    u32
```

## 消息类型

控制面（JSON payload）：HANDSHAKE(1)/ACK(2)、LIST_DEVICES(3)/DEVICE_INFO(4)、
LOAD_MODEL(10)/OK(11)、UNLOAD_MODEL(12)/OK(13)。

数据面（无 JSON 序列化的张量路径）：
`RUN(20)` = [JSON meta 帧 + INLINE_BLOB 原始张量帧]，随后
`RUN_EVENT(21)` 流式回传（首帧 JSON 摘要，后续为原始字节块，最后一帧置 LAST），
最后 `RUN_DONE(22)`。热点路径上张量字节不经过任何文本编解码。

错误(100)：`{"code":N,"error":"..."}`，code 见 `shared/npu_ipc.h`。

## LOAD_MODEL 选项

`LOAD_MODEL` 的 JSON 至少包含 `path`，可选 `backend`；QNN 还支持可选
`perf`：

```json
{"backend":"qnn","path":"/path/model.bin","perf":"high"}
```

- `perf` 可取 `high`（默认）或 `low`，只对 `qnn` 后端生效；
- `high` 为 BURST 风格投票，`low` 为 POWER_SAVER 风格投票；
- 一个进程可同时挂载多个 backend graph（例如 MNN 和 QNN）。

## 时延预算（典型）

- PING RTT（长连接 abstract socket）：~100–300 µs
- 小模型单次推理往返：IPC 开销 < 0.5 ms，其余为 NPU 执行时间
- 冷启动（广播路径，仅首次）：50 ms–数秒（termux-api 已知问题，仅作回退）

对照：Termux:API 的 broadcast 方式每次调用 50–800 ms（见调研报告）。
