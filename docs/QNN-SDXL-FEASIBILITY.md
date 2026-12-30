# QNN 下载与 SDXL/Hexagon 可行性记录

日期：2026-12-29

## 1. 已下载

- 官方页面：
  <https://www.qualcomm.com/developer/software/qualcomm-ai-engine-direct-sdk>
- 实际下载：
  `https://softwarecenter.qualcomm.com/api/download/software/sdks/Qualcomm_AI_Runtime_Community/All/2.52.0.261104/v2.52.0.261104.zip`
- 原始包：`3,036,597,557` 字节（约 3.0 GB）；已解压到 Linux 构建服务器：
  `~/qairt/sdk/qairt/2.52.0.261104`
- SDK：QAIRT 2.52.0（build `261104115025`）；`sdk.yaml` 标记 `sdk_flavor: [premium]`。
- 本机目标：SM8750，HTP V79。

已确认存在的关键文件（路径相对 SDK 根）：

```text
lib/aarch64-android/libQnnHtp.so
lib/aarch64-android/libQnnHtpV79Stub.so
lib/aarch64-android/libQnnSystem.so
lib/hexagon-v79/unsigned/libQnnHtpV79Skel.so
lib/aarch64-android/libQairtHtp.so
lib/aarch64-android/libQairtHtpV79Stub.so
lib/hexagon-v79/unsigned/libQairtHtpV79Skel.so
bin/x86_64-linux-clang/qnn-onnx-converter
bin/x86_64-linux-clang/qnn-context-binary-generator
bin/aarch64-android/qnn-net-run
```

主机工具需要先 `source bin/envsetup.sh`，并补齐 Python/`libc++` 运行时依赖。
已安装 clang/libc++；`qnn-model-lib-generator` 与
`qnn-context-binary-generator` 可正常生成 HTP context。`qnn-onnx-converter`
当前受限于 QAIRT 2.52 的 qti 扩展：只提供 Python 3.12 的
`libPyIrGraph312`，而服务器是 Python 3.11，因此 ONNX→QNN 这一步尚未跑通；
本次 HTP 验证使用 QAIRT 自带的 `qnn_model_float` 示例模型。

已通过 App 在 SM8750 / HTP v79 上完成 QNN HTP 探测：从 Termux 加载
QAIRT 生成的 `convReluModel` context binary，执行成功；
`qnn-net-run` 与 App 路径对同一输入产生相同 SHA256。

## 2. QAIRT 2.52 对 SDXL 的支持情况

SDK 自带的是：

- Genie/Qualla 的扩散调度、UNet pipeline；
- `examples/Genie/odl/sd-1.5`（Stable Diffusion 1.5）示例；
- 文档中没有 SDXL 示例。

因此 QAIRT 本身提供的是底层 QNN 运行时和 SD1.5 参考路径，**不是开箱即用的 SDXL 框架**。
SDXL 需要 CLIP-L、CLIP-G、UNet、VAE 的 quantization/context 生成，以及调度器、
prompt 编码、CFG、VAE 解码等 pipeline 集成。

## 3. 已有人在 SM8750 上通过 QNN/HTP 跑通 SDXL

### 3.1 Model-To-NPU

<https://github.com/VitalikDen0/Model-To-NPU>

- 目标：Snapdragon 8 Elite / SM8750 / Hexagon V79；
- 使用 QAIRT（要求 2.31+）；
- 单块 W8A16 UNet context（约 2.44 GiB）；
- CLIP-L、CLIP-G、VAE decoder 独立 context；
- 8-step SDXL-Lightning；1024x1024；
- 公开数据：UNet 单次约 880 ms，8 步约 11.59 s，总冷启动约 20.4 s；
- 无需 root、无需 Termux 即可运行独立 APK；
- 许可证：**PolyForm Noncommercial 1.0.0**；
- 仓库没有随附 SDXL 模型二进制，需要用户用 SDXL checkpoint 运行其转换/量化脚本，
  或使用其他已生成的模型包。

### 3.2 Rin-NPU-Agent

<https://github.com/reimurin/Rin-NPU-Agent>

- Android ARM64，目标 SM8750；
- 使用 WAI Illustrious SDXL + SDXL-Lightning 8-step；
- 通过 QNN/HTP 生成图片，1024x1024 / 832x1216 / 1216x832；
- 模型包约 5.89 GB，目标 QAIRT build `2.48.0.260626120635`，
  `qnn_soc_id=69`，`dsp_arch=79`；
- 作者在荣耀 Magic 7 Pro（SM8750）上做了真机验收；
- runtime 部分来自 Model-To-NPU，许可证同样限制为非商业用途；
- 模型包通过 GitHub Releases / ModelScope 分发。

这两个项目证明：**SM8750 的 Hexagon V79 上是可以在约 14–21 秒内完成
8 步 SDXL 1024x1024 生成的**，不是理论上的不可能。

## 4. 我们当前的约束

- Linux 构建服务器只有约 5 GB 内存和约 12 GB 空闲磁盘（已解压 QAIRT）；
  完整 SDXL 转换（PyTorch/ONNX/QNN context）大概率不够。
- 本地 Windows 机器有约 32 GB 内存和 RTX 3060 Laptop GPU（4 GB 显存）、
  大容量磁盘；更适合做 SDXL 导出一类的重任务，但需要使用 QAIRT Windows 工具或
  WSL/Linux 环境。
- 手机当前没有连接 ADB，Termux 也不可达，暂时无法做 HTP 实测或安装测试包。
- 预编译 SDXL 包（Rin 的 5.89 GB）基于 QAIRT 2.48；我们下载的是 2.52。
  QNN context 是否能跨版本加载需要验证；否则需要 2.48 或重新生成模型。
- 许可证：SDXL 的可用 runtime/模型包涉及 PolyForm Noncommercial，
  仅适合个人/研究用途；若要分发或商用，需要单独处理许可证。

## 5. 可行路线

### 路线 A：用现有 SM8750 预编译 SDXL 包做首次真机验证

- 使用 Rin 的 WAI Illustrious SDXL + Lightning 模型包和 runtime/APK；
- 优点：最快看到真实 NPU 生成结果；
- 缺点：这是第三方 runtime，不是我们的 Termux 接口；许可证为非商业；
  QAIRT 2.48 vs 2.52 兼容性需要验证。

### 路线 B：把它接入我们的 Termux 加速服务

1. 先完成 `npu.qnn` 通用后端：用 QAIRT 2.52 做一个小模型 HTP 探测；
2. 再把 SDXL 的 CLIP/UNet/VAE context 作为持久化模型会话；
3. 提供 diffusion pipeline/会话 API（prompt、step 回调、图像输出）；
4. 复用 Model-To-NPU 的 runtime 思路或实现我们自己的 pipeline；
5. 需要解决模型文件生成、QAIRT 版本、内存和许可证问题。

### 路线 C：自己从 SDXL checkpoint 生成 QNN context

- 需要 SDXL checkpoint、ONT/ONNX 导出、QNN 量化/context 生成；
- 建议在内存 >=32GB 的机器上做，不能在当前 5GB 服务器上完成；
- 最高控制力和可维护性，但工作量最大。

## 6. 下一步需要确认

1. 是否接受使用 **PolyForm Noncommercial** 的现有 SDXL runtime/模型包做验证；
2. 是否允许下载约 5.9 GB 的预编译 SM8750 SDXL 模型包；
3. 手机能否重新连接 ADB 并启动 Termux SSH；
4. 如果走自研转换，是否可提供内存 >=32GB 的构建机器或允许使用本机 GPU/内存。
