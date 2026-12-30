# MNN Hexagon 后端构建与真机验证

目标：在无需 root 的普通 App 内，通过 MNN 的 `MNN_HEXAGON` 后端（直接编程
Hexagon cDSP）跑通一个真实 NPU 推理。

## 关键前提修正

App 不需要直接打开 `/dev/fastrpc-cdsp`（SELinux 只给 appdomain
`ioctl/read`，没有 `open`）。`libcdsprpc.so` 会走 HAL 回退：

```
App → libcdsprpc.so → vendor.qti.hardware.dsp.IDspService/default
       → 服务打开 /dev/fastrpc-cdsp 并把 fd 通过 binder 传回 App
```

需要三件事（均已在真机确认）：
- manifest 声明 `<uses-native-library android:name="libcdsprpc.so" android:required="false"/>`；
- 设备有 `IDspService`，且 `vendor_hal_dspmanager_client` 包含 `untrusted_app_27`
  （本机 `/system_ext/etc/selinux/system_ext_sepolicy.cil` 可见）；
- `libcdsprpc.so` 在 `/vendor/etc/public.libraries.txt` 中。

App 内探针（`NpuBridge.probeDsp()`）返回
`remote_session_control(UNSIGNED_MODULE, cdsp) = 0x0`，证明 unsigned PD 可用。

## 构建环境

- Linux x86_64（本次使用 Debian 12，4 核 / 5GB / 31GB 空闲磁盘）
- Hexagon SDK 6.4.0.2 Linux（3.09GB）：
  `https://softwarecenter.qualcomm.com/api/download/software/sdks/Hexagon_SDK/Linux/Debian/6.4.0.2/Hexagon_SDK_lnx.zip`
- Android NDK r26b（SDK 自带的 cmake/NDK 被精简，需符号链接；见下）
- MNN commit `2343666eb449f851be5a3adac5d32b0dd00498ac`（源码）

## 步骤

### 1. 准备 SDK

解压后根目录：`.../Hexagon_SDK/6.4.0.2`，其中 `setup_sdk_env.source` 会：
- 设置 `HEXAGON_SDK_ROOT`、`DEFAULT_HEXAGON_TOOLS_ROOT`（19.0.04）；
- 编译 QAIC（IDL 编译器）；
- 检查 NDK r25c 和 SDK 自带 cmake。

本次缺少 SDK 自带的 NDK / cmake / ninja，做了软链：

```bash
ln -s $HOME/ndk_extract/android-ndk-r26b $SDK/tools/android-ndk-r25c
mkdir -p $SDK/tools/cmake-3.28.3-linux-x86_64/bin
ln -s /usr/bin/cmake   $SDK/tools/cmake-3.28.3-linux-x86_64/bin/cmake
ln -s /usr/bin/ninja   $SDK/tools/cmake-3.28.3-linux-x86_64/bin/ninja
```

### 2. 编译 DSP 算子库（htp-ops-lib）

```bash
export ANDROID_ROOT_DIR=$HOME/ndk_extract/android-ndk-r26b
export HTP_OPS_SDK_ENV=$SDK/setup_sdk_env.source
cd MNN-src/source/backend/hexagon/htp-ops-lib
unset HEXAGON_SDK_ROOT   # 让 setup_sdk_env.source 真正执行
bash build.sh v79
```

产物 `outputs/`：
- `libMNN_htpops.so`（AArch64 FastRPC stub，NEEDED: libcdsprpc.so）
- `libMNN_htpops_skelV79.so`（Hexagon DSP skeleton，v79）
- `libMNN_htpops_skel.so`（同名备份）

### 3. 编译 MNN（Android arm64，启用 Hexagon）

```bash
cmake -S MNN-src -B build_android_hex \
  -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS="-march=armv8-a+crypto" \
  -DCMAKE_CXX_FLAGS="-march=armv8-a+crypto" \
  -DMNN_BUILD_SHARED_LIBS=ON -DMNN_SEP_BUILD=ON -DMNN_HEXAGON=ON \
  -DMNN_OPENCL=OFF -DMNN_VULKAN=OFF -DMNN_OPENGL=OFF -DMNN_NNAPI=OFF \
  -DMNN_QNN=OFF -DMNN_RKNN=OFF -DMNN_CANN=OFF -DMNN_NEUROPILOT=OFF \
  -DMNN_COREML=OFF -DMNN_BUILD_TOOLS=OFF -DMNN_BUILD_DEMO=OFF \
  -DMNN_BUILD_CONVERTER=OFF -DMNN_BUILD_QUANTOOLS=OFF
cmake --build build_android_hex -j4
```

注意：
- `-march=armv8-a+crypto` 是必需的，否则 `CommonOptFunctionNeon.cpp` 的
  `vaeseq_u8/vaesmcq_u8` 会报“requires target feature 'aes'”；
- 产物：`build_android_hex/OFF/arm64-v8a/libMNN.so` 与
  `build_android_hex/express/OFF/arm64-v8a/libMNN_Express.so`。

### 4. App 集成

- `jniLibs/arm64-v8a/`：新 `libMNN.so`、`libMNN_Express.so`、`libMNN_htpops.so`；
- `assets/`：`libMNN_htpops_skelV79.so`（及 `libMNN_htpops_skel.so` 备份）；
- `AndroidManifest.xml`：`<uses-native-library android:name="libcdsprpc.so" android:required="false"/>`；
- `NpuService.onCreate`：把 skel 从 assets 复制到 `filesDir`，并调用
  `NpuBridge.setAdspPath(filesDir)`（设置 `ADSP_LIBRARY_PATH` / `DSP_LIBRARY_PATH`）；
- `npu_backend_mnn.cpp`：`mnnhex` 子类型映射到 `MNN_FORWARD_HEXAGON`。

## 真机结果（Redmi K80 Pro / SM8750 / Android 17，未 root）

- `termux-npu devices` 可见 mnn；`load <model> mnnhex` 成功，日志：
  `mnn module loaded: ... (fwd=10 ...)`（10 = `MNN_FORWARD_HEXAGON`）；
- 模型：ESRGAN-x4，输入 `[1,3,32,32]` → 输出 `[1,3,128,128]`（196608 字节）；
- 与同一 MNN 构建的 CPU 结果对比：`max_abs_diff=0.00285`、
  `mean_abs_diff=0.000268`（FP16/量化舍入量级），数值正确；
- 耗时（server 侧）：
  - Hexagon 首次 forward：65ms；第二次 warm：**3.8ms**；
  - 同一构建 CPU forward：691ms；
  - 注意 `exec_us` 只包住 `module->forward()`，Hexagon 是异步的：
    之后的 `readMap` 同步/拷贝还要约 35ms（日志时间戳从 pre-forward 到
    exec ok 约 39ms）；客户端整次 `run` 往返（含 49KB 输出回传）约 118ms。
- 需保持 App 前台：MIUI 后台冻结时 App 的推理会挂起（实测）。

## MNN-LLM / Qwen3-0.6B（Hexagon）实测

### 构建

在同一个 MNN 构建里增加：

```bash
-DMNN_BUILD_LLM=ON -DMNN_LLM_BUILD_DEMO=OFF -DLLM_SUPPORT_HTTP_RESOURCE=OFF
```

产物 `build_android_hex/OFF/arm64-v8a/libllm.so`（依赖 libMNN.so、
libMNN_Express.so），已加入 `jniLibs/arm64-v8a/`，App 通过
`NPU_MSG_LLM_LOAD` / `NPU_MSG_LLM_RUN` 暴露给 Termux。

### 模型限制

MNN 文档要求 LLM 的 Hexagon 路径：

- 4-bit 权重 + **对称量化**（导出 `--quant_bit 4 --sym`）；
- Transformer C4 导出（`output_c4` 不能是 False）。

设备上原有的 Sana 自带 Qwen3-0.6B 是 `sym=false`（见 `export_args.json`），
在 Hexagon 上 prefill 直接失败：`onForward returned no outputs`。
因此用了一个对称 4-bit 的 Hexagon 专用包：
<https://huggingface.co/pisces312-hf/qwen3-0.6b-mnn-hexagon-4bit>
（`llm.mnn.weight` 317 MB，`tokenizer.mtok`，config 中
`"backend_type": "hexagon"`）。

模型目录放在 `/data/data/com.termux.npu/files/llm`。`llmload` 加载后返回
`llm_id`，`llmrun <llm_id> "<prompt>" <max_tokens>` 返回文本、
`prefill_us`、`decode_us`、`prompt_tokens`、`gen_tokens`。

### 实测（SM8750 / Android 17，通过 App 内的 MNN-LLM RPC）

| 测试 | Hexagon | CPU 后端 |
|---|---|---|
| 609-token prompt prefill | **215.4 ms（2827 tok/s）** | 1658.8 ms（367 tok/s） |
| 9-token prompt prefill（含固定开销） | ~56 ms | ~32 ms |
| decode 128 tokens（9-token prompt） | 2.40 s（**~53 tok/s**） | 1.07 s（**~120 tok/s**） |
| decode 256 tokens（9-token prompt） | 4.93 s（~52 tok/s） | — |

结论：

- Hexagon 确实在算（加载日志 `hvxArch=79`，256-token 生成期间 App 进程
  CPU 时间仅约 0.35 s / 4.93 s wall，DSP 承担了主要计算）；
- **长 prompt prefill 上 Hexagon 明显更快（约 7.7×）**；
- 对 0.6B 这种小模型，单 token decode 在 Hexagon 上反而比 CPU 慢
  （受权重访存/同步开销限制）；如果主要目标是长文本生成，当前 0.6B 模型
  用 CPU decode 更快，后续可换 1.7B/4B 的对称 4-bit 模型或调优 DSP 内核。

### Service 生命周期修复

Termux 客户端在握手失败时会发送 `com.termux.npu.WAKE` 广播，
`BootReceiver` 用 `startForegroundService()` 拉起已存在的 Service。
Android 要求这次新的 start 请求也必须调用 `Service.startForeground()`，
否则约数十秒后会抛
`ForegroundServiceDidNotStartInTimeException` 并 SIGKILL 整个进程，
导致已加载的 LLM 会话全部丢失。已在 `NpuService.onStartCommand()` 顶部
再次调用 `startForeground()` 修复。

## 产物

- stub：`libMNN_htpops.so`
- skel：`libMNN_htpops_skelV79.so`
- MNN：`libMNN.so` + `libMNN_Express.so`（含 Hexagon 后端）

构建脚本见 `tools/linux_*.sh`。
