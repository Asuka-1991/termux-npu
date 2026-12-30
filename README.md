# Termux NPU

[![License](https://img.shields.io/badge/license-Apache%202.0-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Android%2014%2B%20%7C%20arm64--v8a-green.svg)]()
[![NPU](https://img.shields.io/badge/NPU-Qualcomm%20Hexagon%20HTP-orange.svg)]()

[English](README.en.md) | 简体中文

**Termux NPU 是一个独立的 Android App，为 Termux 提供手机 NPU（Hexagon HTP）的
调用能力。** 受 [Termux:API](https://github.com/termux/termux-api) 启发：Termux:API
把摄像头、传感器、TTS 等硬件能力以命令行的形式暴露给 Termux，Termux NPU 则把
AI 加速器暴露给 Termux——在 Termux 里输入一条命令，模型就跑在手机的 NPU 上。

已在 Redmi K80 Pro（Snapdragon 8 Elite / SM8750 / Hexagon v79 / Android 17，
未 root）上完成端到端验证。

## 为什么需要这个 App

Termux 自身**无法直接访问 NPU**，原因有三层：

1. **权限**：NPU 的用户态入口 `libcdsprpc.so` / FastRPC 要求进程持有厂商签名的
   DSP 访问权限，Termux 的普通应用沙箱拿不到；直连 `/dev/fastrpc-cdsp` 更是被
   SELinux 策略完全禁止。
2. **链接环境**：HTP 的 DSP skeleton（如 `libQnnHtpV79Skel.so`）需要通过
   `ADSP_LIBRARY_PATH` 从应用私有目录加载，Termux 作为 app_process 进程没有
   可靠的途径设置和保活这套 DSP 会话。
3. **生命周期**：NPU 会话必须活在一个前台服务里，否则 MIUI 等厂商系统会在
   几秒内冻结进程、杀掉 DSP 会话。Termux 的后台进程不具备这个保活条件。

**Termux NPU App 解决了以上全部**：它是一个普通（非 root）Android 应用，
在前台服务里持有 NPU 会话、设置 DSP 库路径、向厂商 HAL 申请 DSP 访问，
然后把推理能力以带 token 鉴权的本地 RPC 服务暴露出来。

## 工作原理

```
┌── Termux NPU App（普通应用，无 sharedUserId）────────────┐
│  NpuService（前台 Service，保活 NPU 会话）                 │
│    └─ NpuBridge(JNI) → native socket server                │
│         ├─ MNN 3.6.2 后端（CPU / Hexagon，库随 APK 打包）   │
│         ├─ QNN HTP 后端（QAIRT 2.52，context binary）      │
│         └─ NNAPI 探测（Android 17 已弃用，自动跳过）       │
│  监听 127.0.0.1:28471，128-bit token 鉴权                  │
└──────────────▲─────────────────────────────────────────────┘
               │ loopback TCP（跨 uid 只能走 TCP，见下）
┌──────────────┴──────────────────────────────────────────────┐
│  Termux：termux-npu CLI / libnpuipc / npu_rpc.py            │
│  只负责提交模型路径、输入张量、取回输出                       │
└─────────────────────────────────────────────────────────────┘
```

实现思路：

1. **App 做服务端，Termux 做客户端**。所有模型加载、NPU 会话、DSP 生命周期
   都在 App 进程内完成；Termux 侧只有轻量的 IPC 客户端，不装任何推理框架。
2. **数据面走原始字节**。`RUN` 请求 = [JSON 元数据帧 + INLINE_BLOB 原始张量帧]，
   回程是流式原始字节块，热点路径上张量不经过任何文本编解码
   （协议见 [docs/PROTOCOL.md](docs/PROTOCOL.md)）。
3. **loopback TCP 而非 unix socket**。实测跨 uid 的 abstract unix socket 被
   Android 拒绝（`EACCES`），因此使用 `127.0.0.1:28471`，配合 128-bit 随机
   token（Termux 生成、经定向广播下发、App 校验）保证只有本机 Termux 能调用。
4. **双后端可共存**。MNN（`.mnn` 模型）与 QNN（QAIRT context binary）的
   graph 按句柄独立分派，可以同时挂载、交替执行。
5. **功耗模式可控**。QNN 后端支持 `--perf high`（默认，BURST 风格投票：
   最高电压 corner、关 DCVS、禁 sleep、RPC polling）与 `--perf low`
   （POWER_SAVER 风格投票），按 graph 设置，卸载时销毁。

## App 界面

| 图标 | 首页状态 | 电池提醒 | 许可说明 |
|---|---|---|---|
| ![icon](docs/images/app-icon.png) | ![status](docs/images/home-status.png) | ![battery](docs/images/home-battery.png) | ![license](docs/images/home-license.png) |

## 快速开始

### 1. 安装 App

到 [Releases](../../releases) 页面下载最新的 `app-debug.apk`（或 release 构建），
安装并**打开一次** Termux NPU App：

- App 会启动前台服务并在首页显示运行状态；
- 按首页提醒把 App 加入**电池白名单**（MIUI：设置 → 应用 → Termux NPU →
  电池 → 无限制，并在最近任务中锁定），否则后台推理会被冻结；
- 不需要 root，不需要 sharedUserId，不需要 Magisk 模块。

### 2. 安装 Termux 客户端

Termux 侧只需要客户端工具（几 KB，无推理框架）。用 **稀疏克隆** 只拉取
`termux/` 和共享协议头 `shared/`，不会下载 Android 服务端（`server/`）和
其它开发文件：

```bash
pkg install git clang cmake
git clone --depth 1 --filter=blob:none --sparse \
  https://github.com/Asuka-1991/termux-npu.git
cd termux-npu
git sparse-checkout set termux shared
cd termux
./build.sh          # 编译并安装 termux-npu CLI 到 $PREFIX/bin
```

客户端在设备上本地编译，几秒钟即可完成；不依赖任何第三方库。

> 也可以只用 Python 客户端（`termux/python/npu_rpc.py`），无需编译——见下文。

### 3. 调用

```bash
termux-npu ping 10          # 验证链路（热跑 30–60µs）
termux-npu devices          # 列出后端

# ── MNN 推理（.mnn 模型）──────────────────────────
termux-npu load /path/model.mnn mnnhex        # Hexagon NPU
termux-npu load /path/model.mnn mnncpu        # CPU 对照
termux-npu run <graph_id> --shape "[1,3,32,32]" < input.f32 > output.f32

# ── QNN 推理（QAIRT context binary）───────────────
termux-npu load /path/model.bin qnn --perf high   # 默认高功耗
termux-npu load /path/model.bin qnn --perf low    # 低功耗
termux-npu run <graph_id> --shape "[1,299,299,3]" < input.f32 > output.f32

# ── MNN-LLM（大语言模型）──────────────────────────
termux-npu llmload /path/llm_dir              # 含 llm.mnn 的目录
termux-npu llmrun <llm_id> "你好" 64
```

Python（无需编译，直接用）：

```python
import sys; sys.path.insert(0, "termux/python")
from npu_rpc import NpuClient
c = NpuClient(); print(c.devices())
```

> **模型放哪？** App 只能读自己私有目录里的模型。调试时把模型推进去：
> ```bash
> adb push model.mnn /data/local/tmp/
> adb shell "run-as com.termux.npu sh -c 'cp /data/local/tmp/model.mnn files/'"
> ```
> 「模型经 RPC 上传」在 Roadmap 中。

## 真机实测（SM8750 / Hexagon v79）

| 项目 | 结果 |
|---|---|
| IPC ping | 30–60µs |
| MNN Hexagon ESRGAN-x4 forward | 3.8ms（CPU 同构建 691ms） |
| MNN Hexagon 单层 conv `[1,3,299,299]→[1,32,149,149]` | 0.64–0.76ms |
| QNN HTP 8-bit context 同层 conv（`--perf high`） | 0.72–0.82ms |
| QNN HTP 8-bit context 同层 conv（`--perf low`） | 1.5–2.1ms |
| QNN HTP float32 context 同层 conv | 89–100ms（量化才是快路径） |
| MNN-LLM Qwen3-0.6B prefill（609 tok） | Hexagon 2827 tok/s（CPU 367） |

关键结论与陷阱（float32 context 慢路径、`exec_us` 边界差异、MNN 输出字节数
修复等）详见 [docs/QNN-PERF-ANALYSIS.md](docs/QNN-PERF-ANALYSIS.md)。

## 面向开发者

### 从源码构建 APK

需要 JDK 17、Android SDK 34、NDK r26+；MNN/QNN 库与头文件已随仓库提供
（许可见 [NOTICE](NOTICE)）。

```powershell
cd server
.\build_apk.ps1          # 构建 + 自动 16KB 对齐检查
.\build_apk.ps1 -Install # 构建并 adb install -r
```

MNN 3.6.2 / QAIRT 2.52 的自定义构建（16 KB 对齐重链接、HTP ops 等）见
`tools/linux_mnn_build_16k.sh`、`tools/linux_htpops_build_16k.sh` 与
[docs/HEXAGON-BUILD.md](docs/HEXAGON-BUILD.md)。

### 仓库结构

```
server/           Android App（Gradle + NDK）
  app/src/main/cpp/        IPC 服务、MNN/QNN 后端、LLM 适配
  app/src/main/jniLibs/    预编译 MNN/QNN 库（16KB 对齐）
termux/           Termux 客户端（CLI / libnpuipc / python）
shared/           C/S 共享的线协议头（npu_ipc.h）
tools/            构建、烧录、基准与验证脚本
docs/             架构、协议、性能分析、构建记录
```

### 客户端从源码编译（可选）

```bash
cd termux-npu/termux    # 完整仓库或上面的稀疏克隆均可
cmake -B build . && cmake --build build && cmake --install build
```

### 深入文档

- [架构说明](docs/ARCHITECTURE.md)
- [线协议](docs/PROTOCOL.md)
- [QNN 性能分析（含同模型对比）](docs/QNN-PERF-ANALYSIS.md)
- [Hexagon / MNN 构建记录](docs/HEXAGON-BUILD.md)
- [16 KB page-size 对齐](docs/16KB-PAGE-ALIGNMENT.md)
- [加速器服务总体设计](docs/ACCEL-SERVICE-DESIGN.md)
- [QNN/SDXL 可行性调研](docs/QNN-SDXL-FEASIBILITY.md)
- [Android NPU 调研](docs/npu-android-survey.md)

## 开源许可

- 本项目自身代码以 **Apache License 2.0** 发布（[LICENSE](LICENSE)）；
- 内置的第三方组件保留其原始协议，声明见 [NOTICE](NOTICE)：
  - MNN / MNN-LLM：Apache License 2.0（Alibaba MNN Authors）；
  - Qualcomm QAIRT/QNN 运行库：Qualcomm Software Center 下载条款，
    二进制未修改，再分发前请先查阅 Qualcomm 的许可；
  - `libc++_shared.so`：Apache 2.0 / LLVM BSD（来自 Termux）；
- 源文件统一带 Apache-2.0 头（`tools/add_license_headers.py` 可幂等补充/校验）。

## Roadmap

- [ ] 模型经 RPC 上传（分块 + SHA256 校验）
- [ ] 多输入/多输出通用 session API
- [ ] memfd / 共享内存零拷贝数据面
- [ ] GPU 后端（MNN OpenCL / llama.cpp OpenCL）
- [ ] 更多 QNN perf profile（balanced / sustained 等）
