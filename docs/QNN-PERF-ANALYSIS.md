# QNN HTP 性能模式与同模型对比分析

测试设备：Redmi K80 Pro / SM8750 / Hexagon V79 / Android 17。

## 1. 已增加的 QNN 电源模式接口

`LOAD_MODEL` 的 JSON 支持可选字段：

```json
{"backend":"qnn","path":"/path/model.bin","perf":"high"}
```

Termux CLI：

```bash
termux-npu load /path/model.bin qnn --perf high
termux-npu load /path/model.bin qnn --perf low
```

- `high` 是默认值。
- `high`：QNN HTP perf infrastructure 的 BURST 风格投票：
  DCVS 关闭、core/bus 最高 corner、sleep 关闭、sleepLatency 40us、
  RPC polling 9999us。
- `low`：POWER_SAVER 风格投票：DCVS 关闭、SVS corner、sleep 允许、
  sleepLatency 1000us、RPC polling 关闭。
- 模式在 context 加载时设置；每个 QNN graph 有独立的 powerConfigId，
  unload 时销毁。
- QAIRT 的 HTP 性能 API 位于 `QnnHtpDevice_PerfInfrastructure_t`，
  通过 `QnnDevice_getInfrastructure()` 获取。

## 2. 测试用的两个 QAIRT 官方单层模型

测试模型都是 QAIRT 自带的 `convReluModel`：

- 输入：`[1,299,299,3]`（NHWC）
- 输出：`[1,149,149,32]`
- 3×3 stride 2 VALID conv + ReLU，float32 点数；输出共 710,432 个元素。

生成的两个 context：

- `model_float_o3.bin`：float32 context（O=3）
- `model_8bit.bin`：8-bit quantized context（O=3）

两个 context 都使用：

```json
{
  "graphs": [
    {"vtcm_mb": 8, "O": 3, "graph_names": ["convReluModel"]}
  ],
  "devices": [
    {"dsp_arch": "v79", "soc_id": 69, "pd_session": "unsigned", "device_id": 0}
  ]
}
```

## 3. 实测结果

均为 App 内 `exec_us`（QnnGraph_execute / MNN forward），非 CLI 整体耗时。

| 路径 | 精度/模式 | exec_us（典型 warm） |
|---|---|---|
| MNN `mnnhex`（同架构 float32 模型，随机输入） | float32 / Hexagon | **0.64–0.76ms** |
| QNN HTP，8-bit context | uint8 / high | **0.72–0.82ms**（首次约 2.0ms） |
| QNN HTP，8-bit context | uint8 / low | **1.5–2.1ms** |
| QNN HTP，float32 context | float32 / high | **89–91ms** |
| QNN HTP，float32 context（加入 high 前） | float32 / 默认 | **151–155ms** |
| QNN HTP，float32 context | float32 / low | 不稳定，约 100–180ms |

对应输出字节数：

- MNN：`[1,32,149,149]`，float32 → 2,841,728 bytes（已修正）
- QNN float32：`[1,149,149,32]`，float32 → 2,841,728 bytes
- QNN 8-bit：`[1,149,149,32]`，uint8 → 710,432 bytes

## 4. 结论

1. **QNN 高性能模式接入成功**：在 8-bit context 上，`high` 相比 `low`
   约 2–3 倍。
2. **但高性能模式不是原报告 50× 差距的主因**：
   同一设备上，8-bit QNN context 的 exec 时间约 **0.7–0.8ms**，已经和
   MNN Hexagon 的 **0.6–0.8ms** 同量级；而同一个 QNN 模型的
   float32 context 仍约 **90ms**。
3. 因而差距主要来自 **context 的数值/执行路径**：
   - QNN float32 context 没有走到 QNN HTP 的快速量化路径；
   - QAIRT 文档说明 HTP 的 float32 需要由 HTP 转成 float16 math 执行，
     且并非所有配置都同样优化；
   - 本设备实测表明，**QNN HTP 的浮动模型路径远慢于 8-bit 量化路径**。
     具体是 FP32 fallback 还是 FP16 模拟，需要进一步用 QNN profiling
     拆分，但量化前后约 100× 的差异已经足够定位。
4. 此外，两侧的 **exec_us 边界不完全一致**：MNN 的 `exec_us` 只包住
   `module->forward()`，后续 `readMap` 拷贝不计入；QNN 的
   `QnnGraph_execute` 包含输出回传/同步。因此做端到端比较时应使用
   `total round-trip` 或统一的计时边界。
5. 原基准中“同模型”实际是**同架构、同形状、同精度输入**，但：
   - MNN 模型使用随机合成权重；
   - QNN 模型使用 QAIRT 的 InceptionV3 权重；
   - MNN 是 float32/NCHW，QNN 是 float32/NHWC；
   - QNN 模型是 float32 context，未量化。
   所以它适合比较“同一层结构的执行开销”，不适合直接宣称
   “QNN HTP 比 MNN HTP 慢 50×”。

## 5. 建议的公平对比方式

- 优先使用 **8-bit 量化 QNN context**；必要时也对 MNN 做相同量化。
- 在同一执行边界上计时（都用 App 的 `exec_us`，或都用端到端往返）。
- 尽量使用相同权重和相同输入数据布局，或者明确标注两者精度/布局不同。
- 若必须保留 float32 精度，则在 SM8750 上建议把 float32 层交给 MNN Hexagon；
  需要 QNN 的优势时使用其量化路径。

## 6. 同时修复的两个 App 问题

- **全局 backend 指针**：改为每个 graph 句柄包装自己的 backend kind，
  MNN 与 QNN graph 可以同时加载、分别执行、分别 unload。
- **MNN 输出字节数**：MNN 的 `Variable::Info::size` 是元素数；
  已改为 `elements * sizeof(float)` 后上报。
  例如 `[1,32,149,149]` 现在是 2,841,728 bytes，而不是 710,432 bytes。
