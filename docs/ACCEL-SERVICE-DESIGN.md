# Termux NPU/GPU 加速服务设计 v2

状态：设计稿（尚未实现）
日期：2026-12-29

## 0. 摘要

目标不是做一个手机 LLM 服务器，而是给 Termux 提供一个**加速器能力层**：
Termux 里的程序通过 API 提交模型和张量，由 App 进程在 NPU 或 GPU 上执行，
CPU 不进入这个服务的执行目标。

设计原则：

1. **后端插件化**：不把接口绑死在 MNN、llama.cpp 或某一个模型格式上。
2. **NPU 优先，GPU 补位**：NPU 是默认执行目标；GPU 用于 NPU 不支持的
   模型/算子、用户显式选择或需要通用 GPU 计算的场景。两者共用同一套
   会话/张量协议。
3. **模型级优先**：先做“加载模型、提交输入张量、取回输出张量”。
4. **CPU 不对外提供执行后端**：Termux 自己可以跑 CPU；App 内部的控制逻辑、
   tokenizer、采样等不可避免会用 CPU，但不能把 CPU 当作可选加速目标。
5. **不静默回退**：后端对“哪些算子/量化只能 CPU 执行”必须报告；默认严格模式，
   允许客户端显式选择 partial fallback。
6. **沿用已验证的 Android 接入方式**：前景服务、环回 TCP + token、无需 root、
   通过 `libcdsprpc` 的 HAL 回退访问 DSP；这些已经真机验证。

## 1. 范围

### 1.1 本期目标

- Termux 客户端（C / Python / CLI）可以向 App 提交：
  - 模型文件（上传一次，缓存在 App 私有目录）；
  - 任意数量、任意顺序的输入张量；
  - 取回任意数量的输出张量。
- 支持 NPU 和 GPU 执行目标。
- 支持两类执行接口：
  - **通用图会话**：多输入/多输出、静态/动态 shape（按后端能力）；
  - **LLM 会话**：文本或 token 输入，流式 token 输出（作为专用适配器）。
- 后端可声明能力：设备、模型格式、dtype、量化、最大张量、是否支持异步/流式/共享内存。
- 会话可复用；模型加载一次可多次推理；客户端断连后服务端清理会话。
- 安全边界：仅本机、token 认证、App 进程内执行。

### 1.2 非目标

- 不提供 CPU 推理 API。
- 不做训练。
- 不承诺“任意框架代码不改就能用加速器”；现有 Termux 工具需要适配器或
  把运行时放到 App 内。
- 第一版不做通用 OpenCL/Vulkan 内核服务（自定义 kernel 作为后续扩展）。
- 第一版不包含 NNAPI；QNN HTP 已接入并经 SM8750 真机验证。

## 2. 总体架构

```text
Termux 进程
  C 库 libtermux_accel / Python 绑定 / CLI
            │
            │  控制面：环回 TCP + token，JSON/二进制帧
            │  数据面：上传/下载；后续可加 memfd/共享内存
            ▼
com.termux.npu App（前台 Service）
  ├─ Transport / 认证 / 请求路由
  ├─ ModelStore（模型上传、哈希、缓存）
  ├─ SessionManager（会话创建、描述、运行、取消）
  ├─ Scheduler（NPU/GPU 资源配额、队列、内存限制）
  └─ Backends（进程内插件，或受控 worker 进程）
       ├─ npu.mnn     MNN Hexagon
       ├─ gpu.mnn     MNN OpenCL
       ├─ npu.llama   llama.cpp ggml-hexagon
       ├─ gpu.llama   llama.cpp ggml-opencl
       ├─ npu.qnn     QNN（用户提供 SDK，已确认引入）
       └─ gpu.opencl  通用 OpenCL 内核（后续）
            │
            ▼
       vendor 驱动 / DSP skeleton / OpenCL / HTP
```

App 持有 vendor 库与 DSP/GPU 访问权；Termux 只持有客户端库和 token。
CPU 计算仍由 Termux 进程直接完成；服务不注册 CPU 后端。

## 3. 后端设计

### 3.1 第一版后端矩阵

| backend | 设备 | 模型格式 | 推理引擎 | 状态 |
|---|---|---|---|---|
| `npu.mnn` | NPU / HTP | MNN `.mnn` | MNN Hexagon | 已验证 ESRGAN、Qwen3-0.6B 等 |
| `gpu.mnn` | Adreno GPU | MNN `.mnn` | MNN OpenCL | 需要重新打开 MNN OpenCL 编译 |
| `npu.llama` | NPU / HTP | GGUF | llama.cpp ggml-hexagon | 参考 PocketOrca 方案接入 |
| `gpu.llama` | Adreno GPU | GGUF | llama.cpp ggml-opencl | 与 npu.llama 共用 GGUF 加载 |
| `npu.qnn` | NPU / HTP | QNN context binary | QNN HTP | 已接入 QAIRT 2.52.0.261104；支持 `--perf high/low`；float32 与 8-bit context 均验证，8-bit 约 0.7–1.1ms |
| `gpu.opencl` | Adreno GPU | OpenCL C / SPIR-V | 通用 OpenCL 服务 | 后续 |

### 3.2 每个后端必须提供的接口

```cpp
probe() -> DeviceCaps
load_model(model, options) -> Session
describe(session) -> InputOutputDesc[]
run(session, inputs[], outputs[], options) -> Result
cancel(session)
close(session)
```

LLM 后端额外提供：

```cpp
llm_create(model, options)
llm_generate(session, prompt_or_tokens, sampling_params) -> token stream
llm_cancel(session)
```

后端能力字段至少包括：

- 模型格式与支持的量化类型；
- 支持的数据类型（fp32/fp16/int8/uint8/int32/bfloat16 等）；
- 输入/输出数量限制、动态 shape；
- 支持的 layout（NCHW/NHWC/一维 token 等）；
- 是否支持异步、取消、流式、共享内存；
- KV cache 类型与量化约束（LLM）；
- 是否允许内部 CPU fallback，以及如何报告。

### 3.3 已知约束（必须写进能力表）

- **MNN Hexagon**：
  - 当前已验证 ESRGAN 一类的 CNN 和 Qwen3-0.6B LLM；
  - MNN LLM 的 Hexagon 路径要求对称 4-bit、Transformer C4 等；
  - 某些算子可能内部回退 CPU，必须检测并报告。
- **llama.cpp HTP**：
  - GGUF 直接加载，不需要转 MNN；
  - HTP 量化支持以实际 ggml 版本为准（PocketOrca 当前支持
    Q4_0/Q4_1/Q8_0/IQ4_NL/Q2_K/Q3_K/Q4_K/Q5_K/Q6_K 等，需逐项验证）；
  - KV cache 已知限制：HTP 不支持 Q4_0 KV，安全默认使用 Q8_0；
  - Decode 速度受小模型访存限制，不能保证比 CPU 快。
- **MNN OpenCL**：
  - 需要重新编译 MNN 并打包 OpenCL 产物；
  - OpenCL 驱动/库在 App namespace 的可见性要实测。
- **QNN**：
  - 能覆盖 ONNX / TFLite / PyTorch 导出的 QNN context；
  - 需要 QAIRT、离线转换；许可证与工具链需确认。

### 3.4 模型格式和转换责任

服务只负责**执行**，不负责把任意训练框架模型转换成后端格式：

- MNN 模型由用户在 Termux 用 MNNConvert 等工具转好；
- GGUF 直接由 llama.cpp 读取；
- QNN context binary 由 QAIRT 工具离线生成；
- 服务在 `load_model` 时做格式/量化/算子预检，不支持就报明确错误，
  不偷偷改用 CPU。

```
MNN 模型     → npu.mnn / gpu.mnn
GGUF         → npu.llama / gpu.llama
QNN context  → npu.qnn（已确认引入）
OpenCL 内核  → gpu.opencl（后续）
```

如果用户要跑“任意 ONNX/TFLite/PyTorch 模型”，QNN 或相应的框架运行时
适配器是必要的；MNN 和 llama.cpp 不能替代这个覆盖面。

### 3.5 工作负载覆盖：神经网络、TTS、ASR、扩散模型

通用图执行 API 是底座，但不能把“支持某个模型格式”等同于“支持某个应用
工作负载”。这几类项目的实际情况如下：

| 工作负载 | 需要的运行时 | 可加速的部分 | 现实预期 |
|---|---|---|---|
| 通用神经网络（CNN/检测/分割/Transformer） | MNN `.mnn`，或 ONNX/TFLite 经 QNN | MNN NPU；QNN NPU；GPU 作为备选 | 优先争取完整 NPU 执行；ONNX/TFLite 需要 QNN 或相应框架后端；算子和量化要逐个验证 |
| TTS | 文本前端 + 声学模型 + 声码器（VITS、MeloTTS、sherpa-onnx 等） | 声学模型、声码器、Transformer 部分 | 优先寻找 NPU 可执行的分段/算子（QNN/MNN/专用运行时）；文本前端/G2P 留在 Termux CPU；GPU 作为 NPU 覆盖不足时的备选；Qwen3-TTS 这类带自回归/音频 codec 的模型需要专用运行时，不能只靠 llama.cpp 的 GGUF 支持 |
| ASR | 音频前端 + Encoder/Decoder（Whisper、SenseVoice 等） | Encoder/Decoder、卷积/注意力部分 | 优先走 NPU（MNN/QNN）；音频前端（mel/FFT）在 Termux CPU；动态长度、attention mask、自回归解码需要逐个验证；GPU 作为 NPU 覆盖不足时的备选 |
| 扩散模型 | 文本编码器 + UNet/DiT + VAE + scheduler | UNet/DiT 占大部分计算；VAE/文本编码器也可尝试 | 优先验证 UNet/DiT 的 NPU 执行；GPU 作为无 NPU 算子或阶段的补充；VAE、scheduler 和采样循环可以在 Termux 或适配器里；需要持久 session 反复执行 UNet/DiT |

几个重要边界：

- **GGUF 是容器，不代表 llama.cpp 能跑所有 GGUF 架构**。llama.cpp 支持
  LLM/部分多模态架构；Qwen3-TTS 这类 TTS 模型即使存成 GGUF，也需要
  专门的 TTS 运行时，不能假设走 `npu.llama` 就有 NPU 加速。
- TTS/ASR 的小模型常常 CPU 已经足够快；NPU/GPU 是否划算取决于模型规模、
  动态 shape、算子覆盖和调用次数。
- 扩散模型的多步采样需要反复调用 UNet/DiT；服务要支持持久 session，
  避免每步重新加载模型。当前 session API 已经按这个目标设计。
- 这些工作负载要真正“用上 NPU/GPU”，还需要：
  - **MNN diffusion runtime**（MNN 仓库已有扩散模型支持）作为一个后端/适配器；
  - **ONNX Runtime + QNN EP** 或 TFLite 后端，覆盖 ONNX/TFLite 的 TTS/ASR/其他模型；
  - 各工具的适配器（sherpa-onnx、whisper.cpp、MNN diffusion），把推理调用
    转给本服务；仅提供通用 graph API 不会自动让这些 Termux 工具加速。

因此，对“TTS/ASR/扩散模型能否用 NPU/GPU 加速”的回答应当是：

> 架构上可以承载；NPU 是优先目标，但必须增加对应运行时/适配器并逐模型验证。
> NPU 对 TTS/ASR/扩散通常需要分阶段、分算子验证；GPU 只在 NPU 覆盖不足时补位，
> 不应默认把 GPU 当作主路径。

### 3.6 NPU 优先的执行策略

手机 SoC 上 NPU 在支持良好的模型上通常有明显更高的能效比，因此默认策略是
先尝试 NPU，而不是先选 GPU：

1. 客户端不指定后端时，服务按“NPU 优先级列表”选择：
   `QNN > MNN-HTP > llama-HTP`（按模型格式选择可用的），而不是 GPU。
2. 加载前做算子/量化预检，报告预计的 NPU 覆盖比例；
3. 默认 `strict_npu`：模型必须完整在 NPU 执行，否则报错，由客户端决定
   是否显式允许部分 fallback；
4. 允许客户端显式选择 GPU 作为比较/备选，但必须有 NPU 不可用或覆盖不足的
   原因记录；
5. TTS/ASR/扩散模型的文本/音频前端、scheduler、采样/解码循环留在 Termux
   CPU；只把实际上能驻留 NPU 的神经计算送进 NPU。

这里的“NPU 优先”有一个硬约束：**算子覆盖和量化覆盖**。如果模型使用了
HTP 内核不支持的算子，部分 offload 会让数据在 NPU/CPU 之间来回搬运，
能效可能反而变差。因此需要：

- 以 QNN 覆盖 ONNX/TFLite/PyTorch 转换的通用 NPU 模型；
- MNN 覆盖 MNN 模型，llama.cpp 覆盖 GGUF LLM；
- 对 TTS/ASR/扩散这样模型结构复杂的任务，逐模型检查 NPU 覆盖；
- 用能效而不是单次峰值速度作为最终判据。

## 4. Termux 侧 API

### 4.1 客户端形态

提供三种入口，共用一套协议：

- **C ABI**：`libtermux_accel.so`
- **Python 绑定**：通过 ctypes/扩展模块，使用 numpy buffer
- **CLI**：用于调试、查看设备、上传模型、跑单次图/LLM

建议的最小 C API：

```c
tnpu_caps(devices, backends);

tnpu_model_upload_begin(name, format, size, sha256) -> upload_id;
tnpu_model_upload_chunk(upload_id, data, len);
tnpu_model_commit(upload_id) -> model_id;

tnpu_session_create(backend, model_id, options, &session);
tnpu_session_describe(session, &in_desc, &out_desc);
tnpu_session_run(session, inputs, n_in, outputs, n_out, &result);
tnpu_session_close(session);

tnpu_llm_create(backend, model_id, options, &session);
tnpu_llm_generate(session, prompt, params, callback);
tnpu_llm_cancel(session);
tnpu_buffer_create(size, flags, &buffer);
```

### 4.2 张量描述

每个输入/输出必须显式描述：

```json
{
  "name": "input",
  "dtype": "float32",
  "shape": [1, 3, 224, 224],
  "layout": "NCHW",
  "data": "<inline bytes / buffer handle / shared buffer id>"
}
```

- 支持多输入/多输出，不能假设和当前 ESRGAN 一样只有 1 进 1 出；
- shape 可以是动态维；`describe` 返回 `-1` 表示动态；
- 读写分离：输入由客户端提供，输出由服务端分配或客户端提供缓冲区；
- 对量化模型，客户端通常仍提交 fp32/fp16 激活，量化权重在模型文件中；
- 需要显式说明 NCHW/NHWC、维度顺序和模型要求的 shape。

### 4.3 会话与选项

- 模型加载后，可创建多个 session（是否允许并发由后端决定）；
- session 选项由后端解释，例如：
  - MNN：backend、precision、memory、线程数（仅控制/内部用途）、动态 shape；
  - llama.cpp：context size、n_batch/ubatch、KV cache 类型、flash attention、线程；
  - 不允许 `backend=cpu`，CPU 由 Termux 自己运行。
- `describe` 必须返回准确的输入/输出名、dtype、shape、layout；
- session 的生命周期归属连接；连接断开后可自动关闭，也可显式释放。

### 4.4 LLM 接口

LLM 是专用适配器，不是整个服务的主接口：

- 文本模式：模型 tokenizer 可用时，客户端可传 prompt 文本和采样参数；
- token 模式：客户端可传 input token ids，由 Termux 侧自行做 tokenizer；
- 输出为 streaming token 事件，可取消；
- 采样参数：temperature、top_k、top_p、min_p、repeat penalty、max tokens；
- 流式事件包含 token id、增量文本（可选）、状态、耗时；
- 结束时返回 prefill/decode 时间、token 数、停止原因；
- 模型请求必须具备 MTP 等特性时，由 LLM 后端按模型能力声明处理，
  不是所有 GGUF 都支持 MTP。

## 5. 模型存储与模型上传

### 5.1 为什么上传

Termux 的私有目录 App 无法访问；外部存储权限又受 Android 版本影响。
最稳妥的方式是通过 API 上传：

- `model_upload_begin`：提供名称、格式、总大小、SHA-256；
- 分块上传，服务端写入 App 私有临时文件；
- `model_commit`：校验哈希/大小后原子移动到模型库；
- 模型库按内容哈希去重，启动时扫描；
- 支持 `model_list`、`model_release`、可选 `model_keep`；
- 大模型上传是一次性开销，后续多次 session 复用。

可选支持“服务端可直接读的路径”，但路径必须由 App 进程确实可读；
默认仍推荐上传，避免存储权限和 scoped storage 问题。

### 5.2 模型缓存与内存

- 模型文件常驻磁盘，不常驻内存；
- session 加载时才将所需权重/图加载到内存；
- 内存压力时先释放无活动 session 的模型缓存；
- 至少一个低内存/大模型保护策略，超过预算直接报错而不是被系统 OOM kill。

## 6. 数据面与性能

控制面继续沿用当前环回 TCP + token 的基本模型，但数据面要分阶段升级：

### 6.1 第一阶段：二进制帧 + 大块传输

- 不使用 JSON 传张量；
- 输入/输出使用二进制帧/分块；
- 张量缓冲区可复用，避免每次都分配；
- 支持异步任务和轮询/回调。

对中小张量、LLM token 流通常足够；对大图像/大模型激活仍有拷贝成本。

### 6.2 第二阶段：共享内存候选

需要做可行性验证：

- `memfd_create`/ashmem 是否能通过 Unix socket 的 `SCM_RIGHTS` 在 Termux UID
  与 App UID 之间传递；
- SELinux 是否允许；
- 如果可行，提供 `shared_buffer` 功能：客户端映射、服务端映射、零拷贝；
- 如果不可行，保留二进制帧作为可靠回退；
- API 不应依赖具体机制，使用 `buffer_id` 抽象，客户端库负责最优路径。

共享内存能力必须在 capabilities 里声明，客户端自动降级。

### 6.3 性能目标

- 模型只上传一次；
- 通用图执行不按输入张量重复加载模型；
- LLM token 流走低延迟控制帧，不打包 JSON 大对象；
- 每个 session 输出后端、耗时、是否为 accelerator 执行、内部 fallback 标记。

## 7. 调度、并发和生命周期

### 7.1 服务生命周期

- App 使用前台 Service；保留已有通知和保活机制；
- 修复过的 FGS 超时问题必须保留：每次 `startForegroundService` 后
  在 `onStartCommand` 再次调用 `startForeground`；
- 服务启动时设置 `ADSP_LIBRARY_PATH`，拷贝 HTP skels 到可访问目录（如需要）；
- 客户端通过 token 唤醒服务（WAKE 广播）；token 不进日志；
- App 被系统杀死后 session 全部失效，客户端需要能重建；
- App 前台/省电白名单仍建议；MIUI 后台冻结问题需要在 UI 中说明。

### 7.2 调度

- 每个 backend 声明并发能力；NPU 的 HTP 会话可能必须串行；
- 使用后端级/设备级队列，避免多个 session 抢占导致崩溃；
- 每个 session 有内存和超时预算；
- 支持取消：请求取消后停止下一次 run，LLM 停止采样；
- 客户端断开时回收其 session/未提交模型；
- 多客户端连接按连接隔离；session id 不跨连接猜测。
- HTP 资源需要后端级仲裁：MNN Hexagon 与 llama.cpp HTP 使用各自的 HTP
  host/skel 库，能否同时加载和并发执行必须实测；若存在会话/寄存器冲突，
  采用单一 HTP worker 或串行队列。

### 7.3 错误模型

必须区分：

- 请求错误（JSON/张量 shape/dtype 不匹配）；
- 不支持的 backend/format/quant/op；
- 模型过大/内存不足；
- 总线忙/排队超时；
- 执行崩溃或 DSP 会话失效；
- 用户取消；
- 内部 CPU fallback（不作为普通错误，但显式返回）。

错误中应包含 backend、阶段、错误码和建议（例如“此模型需要对称 4-bit
才能使用 Hexagon”）。

## 8. 安全与 Android 约束

- **不 root**：App 通过 vendor 提供的库和 HAL 访问硬件；
  `libcdsprpc.so` 通过 HAL fallback 打开 DSP，App 不直接 open
  `/dev/fastrpc-cdsp`；
- Manifest 中保留 `<uses-native-library android:name="libcdsprpc.so" ...>`；
- HTP skeleton 按架构分目录/文件，运行时设置 `ADSP_LIBRARY_PATH`；
- GPU 所需的 OpenCL 库以及 vendor 闭包要在 App 可加载范围内，必要时
  参考 PocketOrca 的 vendor/system 库分层方案；系统 ABI 库优先用系统版本；
- 服务只监听环回地址，token 认证，不做公网暴露；
- Termux 端 token 文件权限限制到用户私有；
- 模型视为不可信输入：限制大小，校验格式，把解析错误转为错误码而不是崩溃；
- 所有新 native 库使用 16KB page alignment（Android 15+ 要求），
  构建使用 NDK r27+（llama.cpp 方案参考 NDK r30）。

CPU 仍用于服务内部的文件解析、tokenizer、采样、控制逻辑；这只是实现细节，
不构成对 Termux 暴露的 CPU 加速服务。

## 9. 可观测性与调试

- 每个 run 返回：backend、session id、输入/输出字节数、耗时；
- LLM 返回 prefill_us、decode_us、prompt/gen token 数、停止原因；
- 每次测试记录 NPU/GPU/CPU 各阶段占比、实际执行后端和量化类型；
- 能效对比：同样的输入/模型分别跑 NPU 和 GPU，记录时间、单次推理能量
  或每 token 能量；可用设备端电量/功耗统计或外部功率计，必须做持续负载
  和温控后的复测，不能只比首轮峰值速度；
- 记录是否内部 fallback 到 CPU（能统计多少算多少，不能保证后端全都可显示）；
- 可选 profiler 开关，记录算子/阶段耗时；
- 客户端 CLI 可以：
  - 列出设备/后端；
  - 上传模型；
  - 描述 session；
  - 跑一次图；
  - 跑 LLM 并打印 token；
  - 查看服务端最近错误日志。

## 10. 现有代码复用与改造

### 10.1 保留

- `com.termux.npu` App、前台 Service、token 认证、环回 TCP；
- 当前 HTP 探测与免 root 接入经验；
- MNN Hexagon 构建、HTP ops/skel 打包、`ADSP_LIBRARY_PATH` 设置；
- 现有 ESRGAN 推理验证、LLM 性能测量方法；
- FGS 超时修复；
- 当前 C 客户端 / 命令行基础。

### 10.2 改造

- 把当前 `load/run` 扩展为多输入/多输出、dtype/shape 可变的 session API；
- MNN 后端改用适合通用图的 Interpreter/Module 接口，支持多 I/O；
- 增加 `gpu.mnn`：重新构建 MNN OpenCL；
- 增加 `llama.cpp` 后端：
  - GGUF 直接加载；
  - NPU 走 `ggml-hexagon` + HTP skels；
  - GPU 走 `ggml-opencl`；
  - 构建并打包对应 host/skel 库；
  - 采用与 PocketOrca 类似的 HTP 库/ vendor 库 staging，但作为我们自己的后端；
- LLM 接口从 MNN-LLM 专用扩展为多个 LLM 引擎：
  - MNN-LLM（现有）；
  - llama.cpp（GGUF）；
  - 客户端可按模型格式选择。
- 协议升级为 v2，保留旧命令一段时间作为兼容别名；
- 增加模型上传、模型库、共享内存、异步任务；
- 客户端库从单一 C 可执行程序发展为共享库 + Python 绑定。

### 10.3 不做的

- 不实现 CPU 后端；
- QNN 后端已确认引入，SDK 由用户提供；SDK 到位前不进入可用后端列表；
- 不做通用 OpenCL 内核 API（第一版）；
- 不把模型转换工具塞进 App（转换仍在 Termux/桌面完成）。

## 11. 里程碑建议

### M0：协议与 MNN（NPU + GPU）

- v2 通用 session API、多 I/O、dtype、shape 描述；
- 模型上传/哈希/缓存；
- `npu.mnn`（Hexagon）接入通用多 I/O；
- `gpu.mnn`（MNN OpenCL）构建并接入（作为 NPU 的对照/补位，不作为默认目标）；
- 严格模式/fallback 报告；
- C 客户端和简单 CLI；
- 测试：MNN ESRGAN NPU、同一模型 GPU、CPU 基线在 Termux 中运行，
  记录 NPU/GPU 的耗时与能效。

### M1：llama.cpp 后端（GGUF）

- `npu.llama` + HTP skels；
- `gpu.llama` + OpenCL；
- GGUF 模型上传与加载；
- LLM streaming API；
- 测试 Qwen3-0.6B / PocketOrca 支持的 GGUF 量化类型；
- 记录 prefill/decode、HTP 使用情况。

### M2：数据面与工具链

- 共享内存/零拷贝可行性测试；
- Python 绑定、CLI 完善；
- 大模型上传与内存压力测试；
- profiling、指标、长时间稳定性；
- 对目标 Termux 工具做适配示例。
- 选取 1–2 个 TTS/ASR/扩散模型做适配验证（例如已有的
  SANA/SD MNN、Qwen3-TTS、Whisper/SenseVoice），明确哪些阶段实际跑在
  NPU/GPU、哪些仍由 CPU 执行。
- 为上述模型做 NPU 覆盖优先的试验：能完整驻留 NPU 的尽量用 NPU，
  不支持的算子/阶段显式报告，不默认切 GPU。

### M3：扩展能力（按需）

- QNN 后端（用户提供 QAIRT SDK，已确认方向）；
- 通用 OpenCL 内核 API；
- 其他框架适配器（ONNX Runtime、TFLite、MNN diffusion；
  TTS/ASR 可结合 QNN EP 或 GPU delegate）；
- 更细粒度的算子/张量 API。

## 12. 验收与测试

### 12.1 功能验收

- Termux C/Python 程序：
  - 上传模型；
  - 列出/创建/描述/运行/关闭 session；
  - 多输入多输出；
  - 输入 fp32，输出正确；
  - 客户端断开后服务端资源释放。
- NPU：
  - MNN ESRGAN/其他 CNN 走 npu.mnn；
  - llama.cpp GGUF 走 npu.llama；
  - 错误量化/模型给出明确拒绝，不静默 CPU。
- GPU：
  - MNN 模型走 gpu.mnn；
  - GGUF 走 gpu.llama；
  - 结果与 Termux CPU 版本在容差内一致。
- 安全：
  - 无 token 拒绝；
  - 非 Termux UID 拒绝（可行时）；
  - 大模型/畸形模型不会让服务崩溃；
  - token 日志脱敏。
- 稳定性：
  - 多次 session 创建/释放；
  - 服务重启/客户端重连；
  - 长时间 LLM 生成；
  - 与 Termux 其他工具并行运行。

### 12.2 性能验收

- 记录每个后端模型的：
  - 加载时间；
  - 单次 run 耗时；
  - LLM prefill/decode 速度；
  - 内部 CPU fallback 情况；
  - 数据上传/下载带宽。
- 不承诺具体数字，但必须能对比 Termux 原生 CPU 基线。

## 13. 需要确认的决策

1. **QNN 已接入并通过 HTP 验证**：
   - QAIRT 2.52.0.261104 已解压到构建服务器，包含 aarch64-android、
     HTP v79 及 x86_64 主机工具；
   - `npu.qnn` 已接入 APK：从 QNN context binary 解析首个 graph/输入输出，
     经 Termux→App 在 SM8750 HTP 上完成加载与推理；QAIRT 生成的示例 context
     hash 与 `qnn-net-run` 一致；
   - 支持 `--perf high`（默认，BURST 风格）与 `--perf low`；实测 8-bit
     context 在 high 下约 0.7–1.1ms，float32 context 约 90ms，QNN HTP 性能
     主要取决于量化上下文格式；
   - 每个 graph 独立保存 backend 类型，MNN 与 QNN 可同时挂载和执行；
   - SDXL 可行性见 [QNN-SDXL-FEASIBILITY.md](<QNN-SDXL-FEASIBILITY.md>)。
2. **第一优先级的具体工具/框架是什么？**
   - MNN/ESRGAN、llama.cpp/GGUF、ONNX Runtime、TFLite、whisper、SD、
     自定义 OpenCL kernel 等，会影响 M0/M1 顺序。
3. **GPU 目标是仅模型推理，还是也要通用 OpenCL 自定义内核？**
   - 仅模型推理：先做 gpu.mnn / gpu.llama；
   - 自定义内核：需要额外设计 OpenCL 服务/客户端代理。
4. **是否需要 Termux 现有工具“无修改”使用加速器？**
   - 若需要，必须为每个框架提供适配/插件，不能只靠一个通用 API。
5. **共享内存跨 UID 传递是否值得优先投入？**
   - 若需要低延迟/大张量，建议在 M2 前先做小规模可行性验证。
