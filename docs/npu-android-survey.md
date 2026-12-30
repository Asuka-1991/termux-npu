# 普通 Android App 调用手机 NPU 的可行方式调研报告

> 调研时间：2026-12-29；面向普通（非系统、非 root）Android 应用场景。

## 1. 结论摘要

| 厂商/方案 | 普通 App 可达性 | 接入方式 | 备注 |
|---|---|---|---|
| 高通 QNN / QAIRT（原 QNN SDK） | ★★★（最成熟） | 官方 SDK AAR/SO 随 APK 分发，也可探测加载 vendor 库 | HTP backend 支持大模型（Genie / W4A16） |
| 高通 SNPE | ★★★ | 官方 Java API `com.qualcomm.qti.snpe`，AAR 打包 | 主推迁移到 QNN/QAIRT |
| 联发科 NeuroPilot | ★★ | NNAPI driver（随系统）+ NeuroPilot SDK（需向 MTK 申请） | NNAPI 弃用后依赖厂商路线收缩 |
| 华为 HiAI Foundation | ★★（HarmonyOS）/★（安卓） | `hiai` AAR / 开源 HiAI Foundation（Apache-2.0 demo） | 安卓侧仅部分麒麟机型可用 |
| 三星 ONE (enn) | ★ | 无面向第三方的公开 NPU SDK；经 NNAPI/未来 LiteRT 通路 | 第三方基本不可直达 |
| Google NNAPI | ✘ | Android 15 已弃用，官方建议迁移 | 见第 4 节 |
| TFLite / LiteRT | ★★★ | in-app runtime + GPU/Hexagon/QNN delegate | 跨厂商首选 |

## 2. 各厂商 SDK 及可达性

### 2.1 高通：QNN（AI Engine Direct）/ SNPE / QAIRT

- **SNPE**：面向 Java 层提供 `com.qualcomm.qti.snpe` 的公开 Java API（SNPE神经网络处理引擎），官方文档给出 `packagingOptions { pickFirst 'libSNPE.so' ... libSnpeHtpV73Skel.so ... }` 的 Android 集成示例，说明 SDK 以 AAR/so 形式随 APK 分发：[Qualcomm AI Runtime SDK Android Tutorial](https://docs.qualcomm.com/nav/home/android_tutorial.html?product=924033590759186372)。
- **QNN / QAIRT（Qualcomm AI Runtime）**：C API（`QnnDevice_getInfrastructure`、`QnnContext_createFromBinary`、`QnnGraph_execute` 等），后端库 `libQnnHtp.so` + 芯片代次 skeleton（`libQnnHtpV69/V73/V75...Skel.so`）。
- **可达性**：推荐做法是把 QAIRT 用户态库打进 APK（通过 Maven/AAR 或手动打包 so），而不是 dlopen vendor 库。vendor 分区确有 `vendor/lib64/libSNPE.so`（可从各机型 device tree 看到，如 [xiaomi miatoll vendor](https://git.hlcyn.org/halcyonlv/vendor_xiaomi_miuicamera-surya/commit/1b81048a21edfc08b4bad3f8d6f2237009be8e63)、[marble blob_fixup](https://github.com/Evolution-X-Devices/device_xiaomi_marble/commit/9ae0e84dc87e509b012cda32bd30a4ca155ba06b)），但普通 App 直接连 vendor 侧 QNN/SNPE 的私有符号与 DSP RPC 依赖较多，兼容性差。

### 2.2 联发科 NeuroPilot / APU

- NeuroPilot 提供 Android 开发工作流，且其 NNAPI driver 内置于系统，使 TFLite/NNAPI 能落到 APU：[NeuroPilot 介绍](https://developer.mediatek.com/ai/6423c8b6c612745b3a4baa2c.html)、[开发指南](https://developer.mediatek.com/ai/6423c916c612745b3a4baa2d.html)、[NeuroPilot Ecosystem](https://neuropilot.mediatek.com/)。
- **可达性**：日常 App 通过 NNAPI（现已弃用）或 MTK 官方 NeuroPilot SDK（需申请授权）可达 APU；NNAPI 弃用后普通 App 直达 APU 的公开通路正在收缩。MNN 有 NeuroPilot 插件（`MNNNeuroPilotBackend.h` 等）：[MNN NPU 后端说明](https://mnn-docs.readthedocs.io/en/latest/inference/npu.html)。

### 2.3 华为 HiAI Foundation / CANN-lite

- 华为提供 HiAI Foundation API 的 Codelab 与开源示例仓库（Apache-2.0）：[HiAI Foundation Integration Guide](https://developer.huawei.com/consumer/en/codelab/HiAIFoundation)、[huaweicodelabs/HiAI-Foundation](https://github.com/huaweicodelabs/HiAI-Foundation)；接口形态为加载 om 模型 → 推理（含 JNI/CloudService::Enable 等能力增强接口：[NPU 算子库动态升级集成](https://developer.huawei.com/consumer/cn/doc/hiai-Guides/integration-0000001105764366)）。
- **可达性**：安卓侧依赖机型与华为账号/SDK 审批，覆盖有限；HarmonyOS NEXT 上通过 HiAI Foundation NPU operators 已实测能在麒麟 9010 上跑真实 Qwen 权重（含大量算子写法调优，例如 MatMul 549ms → 等价 1×1 Conv 1ms）：[harmonyos-npu-9010](https://github.com/Chenyueqiao1029/harmonyos-npu-9010)。

### 2.4 三星 ONE (enn)

- 三星 Exynos NPU 的 `enn` 运行时主要服务系统/厂商进程，**没有**面向普通第三方 App 的公开 NPU SDK。第三方 App 目前主要靠 NNAPI（弃用中）或三星生态内 API，官方公开渠道未见 EnnKit 下载入口；实际可达性最低。

### 2.5 NNAPI 现状与迁移方向

- NNAPI 自 Android 8.1 引入，**Android 15 已正式弃用**，官方迁移指南给出建议：迁移到 LiteRT（原 TFLite）、LiteRT Next 的 CompiledModel API、或厂商专有 runtime：[NNAPI Migration Guide](https://developer.android.com/ndk/guides/neuralnetworks/migration-guide)。
- LiteRT 已成为 Google 官方 on-device AI runtime，CompiledModel API 提供 NPU 加速支持（Google Tensor、Qualcomm 等）：[Migrate to LiteRT from TensorFlow Lite](https://developers.google.com/edge/litert/migration)；Google Play services 也以 `play-services-litert` 替代 `play-services-tflite-java/gpu`：[Release Notes](https://developers.google.com/android/guides/releases)。
- TFLite 的 NNAPI Delegate 被明确列入弃用清单，需要替换：[litert-compiled-model-migration skill](https://github.com/google-ai-edge/litert-samples/blob/main/skills/litert-compiled-model-migration/SKILL.md)；ONNX Runtime 的 NNAPI EP 同样受影响：[ONNX Runtime NNAPI EP](https://onnxruntime.ai/docs/execution-providers/NNAPI-ExecutionProvider.html)。

## 3. dlopen vendor NPU 库的可行性（linker namespace）

- Android 动态链接器按"调用者所在 linker namespace"决定可加载的 so 范围，普通 App namespace 不能直接 dlopen `/vendor/lib64/*.so` 中的任意库：[链接器命名空间](https://source.android.com/docs/core/architecture/vndk/linker-namespace)、[Android linker changes for NDK developers](https://android.googlesource.com/platform/bionic/+/master/android-changes-for-ndk-developers.md)。
- `targetSdk 31+` 起限制 `nativeLibraryDir`，且 App 期望只用 `applicationInfo.nativeLibraryDir` 中的库；直接 `System.load("/vendor/lib64/libQnnHtp.so")` 在多数新系统上会失败（`library not found` / namespace 隔离）。`extractNativeLibs` 只控制 APK 内自带 so 是否解压到 nativeLibraryDir，**不能**绕开 vendor namespace。
- 实践上可行的三条路：
  1. **公开 SDK AAR 随 APK 自带** vendor SDK 的"用户态"部分（QNN CPU/HTP 前端、SNPE Java API），由其通过厂商留有的机制（CDSP RPC、FASTRPC）与 DSP 通信 —— 这是普通 App 访问 HTP/NPU 的**唯一稳定路径**；
  2. dlopen vendor 库仅在部分老系统/部分库（如 `libOpenVX`、NNAPI driver）上偶然可行，属于灰色地带，跨机型/升级不稳定；
  3. root/系统权限（如 Termux 在 root 下）则不受 namespace 限制，但不属于普通 App 场景。

## 4. JNI 接口形态与开源参考

- **QNN（C API，JNI 自封装）**：`QnnDevice_getInfrastructure()` → `QnnBackend_create()` → `QnnDevice_create()` → `QnnContext_createFromBinary()`（离线编译产物）→ `QnnGraph_execute()`。
- **SNPE（Java API）**：`com.qualcomm.qti.snpe`（`NeuralNetwork`、`SNPE.NeuralNetworkBuilder`），官方 Android 教程给了 Gradle 集成：[AI Runtime SDK Android Tutorial](https://docs.qualcomm.com/nav/home/android_tutorial.html?product=924033590759186372)。
- **Genie（LLM 专用）**：`GenieDialog` C++ API，Qualcomm 官方有 Android 示例 App（GenieChat / chatapp_android）：[qualcomm/ai-hub-apps](https://github.com/qualcomm/ai-hub-apps/tree/main/apps/chatapp_android)、[qai-appbuilder Android samples](https://github.com/qualcomm/qai-appbuilder/blob/main/samples/apps/android)、[qidk AI-Assistant](https://github.com/qualcomm/qidk/blob/master/GenAI-Solutions/AI-Assistant/README.md)。
- **MNN**：通过插件方式接入 QNN/NeuroPilot/HiAI 等多后端，LLM 侧支持 QNN 在线/离线编译模式：[MNN LLM 文档](https://github.com/alibaba/MNN/blob/master/docs/transformers/llm.md)、[MNN NPU 后端说明](https://mnn-docs.readthedocs.io/en/latest/inference/npu.html)。
- **ailia LLM**：将 llama.cpp 的 GGUF 在 PC 上转成 SoC 专属 QNN Model（`.qnn`），设备侧只需 QNN Model，不需要 GGUF：[ailia LLM NPU (QNN) Guide](https://docs.ailia.ai/en/llm/qnn.html)。
- ONNX Runtime 也提供 QNN Execution Provider，明确列出 `libQnnHtp.so` 作为 HTP backend：[onnxruntime-qnn QNN EP 文档](https://github.com/onnxruntime/onnxruntime-qnn/blob/main/docs/execution_providers/QNN-ExecutionProvider.md)。

## 5. 大模型在 NPU 上推理的现状

- **高通路线最成熟**：模型在 PC/AI Hub 上做 W4A16（或 W4A8）量化，编译为按 SoC 代次（8 Gen 3 → HTP v75 等）生成的 **HTP context binary 分片**（`*.bin` 分 shard）+ `genie_config.json` + `htp_backend_ext_config.json` + tokenizer，用 Genie runtime 在手机端跑，例：[Qwen3-4B QNN-Genie (w4a16)](https://huggingface.co/pisces312-hf/Qwen3-4B-Instruct-2507-QNN-Genie)、[Llama-3.2-1B genie w4a16 (8 Gen 3)](https://huggingface.co/Opt-AI/llama_v3_2_1b_instruct-genie-w4a16-qualcomm_snapdragon_8gen3-optai)。
- Qualcomm AI Hub / Workbench 是主流产出管线（含 Nemotron Nano 等 BF16 → W4A16 流程）：[Deploy NVIDIA Nemotron Nano on IQ-9075](https://dragonwingdocs.qualcomm.com/tutorials/deploy-nemotron-nano-on-dragonwing-iq9075)。
- **注意**：context binary 与 SoC 代次强绑定，跨机型需逐 SoC 重新编译；权重不可直接用 GGUF 在端上转。
- **其他路线**：联发科 APU / 华为 HiAI 上跑 LLM 目前多为厂商内部或专用 SDK 通路，公开通用方案少；HarmonyOS 上 HiAI Foundation 已被验证可承载部分真实 LLM 权重（见上文 repo）。

## 6. 总结建议

1. 追求跨厂商、通用：用 **LiteRT (TFLite) + GPU/Hexagon/QNN delegate** 或 ONNX Runtime QNN EP。
2. 追求高通端极致性能（尤其 LLM）：随 APK 打包 **QAIRT/QNN SDK** 的用户态库，模型用 W4A16 → HTP context binary，走 Genie API；不要指望 dlopen `/vendor/lib64` 的私有库。
3. 联发科机型：优先走系统自带 NNAPI driver 的历史方案已在收缩，新项目走 MTK 官方 NeuroPilot SDK 或直接 CPU/GPU。
4. 华为：安卓侧仅部分机型可用 HiAI Foundation；HarmonyOS NEXT 上的 HiAI Foundation operators 是当前可跑通真模型的通路。
5. 三星：普通 App 目前没有公开直达 enn 的方式，只能走 NNAPI→LiteRT 路线或等待官方开放。
