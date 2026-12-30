# Termux NPU

[![License](https://img.shields.io/badge/license-Apache%202.0-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Android%2014%2B%20%7C%20arm64--v8a-green.svg)]()
[![NPU](https://img.shields.io/badge/NPU-Qualcomm%20Hexagon%20HTP%20%2B%20MNN-orange.svg)]()

**一个普通 Android App 调用手机 NPU（Hexagon HTP），把加速器以 RPC 的形式
转发给 Termux** —— 参考 [Termux:API](https://github.com/termux/termux-api)
的设计：Termux 内的 CLI、Python 或任意程序像调用本地服务一样用 NPU 做推理，
不需要 root，不需要把推理栈装进 Termux。

已在 Redmi K80 Pro（Snapdragon 8 Elite / SM8750 / Hexagon v79 / Android 17，
未 root）上完成端到端验证。

## 架构

```
┌── Termux NPU App（普通应用，无 sharedUserId）────────────┐
│  NpuService（前台 Service）                                │
│    └─ NpuBridge(JNI) → native socket server                │
│         ├─ MNN 3.6.2（CPU / Hexagon；库随 APK 打包）        │
│         ├─ QNN HTP 后端（QAIRT 2.52，context binary）      │
│         └─ NNAPI 探测（Android 17 已弃用，自动跳过）       │
│  监听 127.0.0.1:28471，token 鉴权                          │
└──────────────▲─────────────────────────────────────────────┘
               │ loopback TCP + token
┌──────────────┴──────────────────────────────────────────────┐
│  Termux：termux-npu CLI / libnpuipc.so / npu_rpc.py         │
└─────────────────────────────────────────────────────────────┘
```

### 通信与鉴权

- 跨 uid 的 abstract unix socket 被 Android 拒绝（实测 `EACCES`），因此
  App 形态使用 **loopback TCP 127.0.0.1:28471**。
- 客户端生成 128-bit 随机 token（存于 `~/.termux-npu.token`），首次连接
  时通过定向广播 `com.termux.npu.WAKE` 下发给 App；握手不匹配时客户端
  自动重发 token 并重试。
- 协议细节见 [docs/PROTOCOL.md](docs/PROTOCOL.md)。

## 功能亮点

- **双 NPU 后端，可共存**：MNN（`.mnn` 模型）与 QNN（QAIRT context
  binary）的 graph 可以同时挂载、分别执行；每个 graph 句柄独立分派后端。
- **QNN 高/低功耗模式**：`--perf high`（默认，BURST 风格投票）与
  `--perf low`（POWER_SAVER 风格投票），按 graph 设置，unload 时销毁。
- **无需 root 的 Hexagon 访问**：App 通过 `libcdsprpc` 的
  `IDspService` HAL 回退加载 DSP skeleton，普通应用即可跑 HTP。
- **16 KB page-size 就绪**：APK 内全部 native 库 16 KB ELF 对齐，构建时
  自动检查（`tools/check_16kb_apk.py`），未通过则构建失败。
- **中英双语首页**：运行状态、后端列表、用法示例、电池白名单提醒、
  开源许可说明。

## App 界面

| 图标 | 首页状态 | 电池提醒 | 许可说明 |
|---|---|---|---|
| ![icon](docs/images/app-icon.png) | ![status](docs/images/home-status.png) | ![battery](docs/images/home-battery.png) | ![license](docs/images/home-license.png) |

## 快速开始

### 1. 安装

```bash
# 手机上安装 server/app/build/outputs/apk/debug/app-debug.apk，
# 打开一次 Termux NPU App（启动前台服务），按提示加入电池白名单。
```

### 2. 编译并安装 Termux 客户端

```bash
# 在 Termux 内
pkg install clang cmake git
git clone https://github.com/<you>/termux-npu.git
cd termux-npu/termux
./build.sh        # 安装 $PREFIX/bin/termux-npu 与 libnpuipc
```

### 3. 使用

```bash
termux-npu ping 10          # 验证链路（热跑 30–60µs）
termux-npu devices          # 列出后端

# MNN 推理（.mnn 模型）
termux-npu load /path/model.mnn mnnhex        # Hexagon
termux-npu load /path/model.mnn mnncpu        # CPU 对照
termux-npu run <graph_id> --shape "[1,3,32,32]" < input.f32 > output.f32

# QNN 推理（QAIRT context binary）
termux-npu load /path/model.bin qnn --perf high   # 默认高功耗
termux-npu load /path/model.bin qnn --perf low    # 低功耗
termux-npu run <graph_id> --shape "[1,299,299,3]" < input.f32 > output.f32

# MNN-LLM（GGUF→MNN 包）
termux-npu llmload /path/llm_dir
termux-npu llmrun <llm_id> "你好" 64
```

Python 客户端（无需编译）：

```python
import sys; sys.path.insert(0, "termux/python")
from npu_rpc import NpuClient
c = NpuClient(); c.connect()          # APK 服务端走 TCP，见库内说明
print(c.devices())
```

> 模型文件必须对 App 可读。Android 17 上 scoped storage 仍会拒绝
> `/sdcard` 直读；调试时用 `adb push` + `run-as` 放进 App 私有目录，
> 「模型经 RPC 上传」在 TODO 列表中。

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

关键结论与陷阱（float32 context 慢路径、`exec_us` 边界差异、MNN 输出
字节数修复等）详见 [docs/QNN-PERF-ANALYSIS.md](docs/QNN-PERF-ANALYSIS.md)。

## 从源码构建 APK

需要：Android Studio / JDK 17、NDK r26+、Android SDK 34；MNN/QNN 库与
头文件已随仓库提供（见 NOTICE）。

```powershell
cd server
.\build_apk.ps1          # 构建 + 自动 16KB 对齐检查
.\build_apk.ps1 -Install # 构建并 adb install -r
```

MNN 3.6.2 与 QAIRT 2.52 的自定义构建步骤（16 KB 对齐重链接等）见
`tools/linux_mnn_build_16k.sh`、`tools/linux_htpops_build_16k.sh` 与
[docs/HEXAGON-BUILD.md](docs/HEXAGON-BUILD.md)。

## 仓库结构

```
server/           Android App（Gradle + NDK）
  app/src/main/cpp/        IPC 服务、MNN/QNN 后端、LLM 适配
  app/src/main/jniLibs/    预编译 MNN/QNN 库（16KB 对齐）
termux/           Termux 客户端（CLI / libnpuipc / python）
shared/           C/S 共享的线协议头（npu_ipc.h）
tools/            构建、烧录、基准与验证脚本
docs/             架构、协议、性能分析、构建记录
```

## 文档

- [架构说明](docs/ARCHITECTURE.md)
- [线协议](docs/PROTOCOL.md)
- [QNN 性能分析（含同模型对比）](docs/QNN-PERF-ANALYSIS.md)
- [Hexagon / MNN 构建记录](docs/HEXAGON-BUILD.md)
- [16 KB page-size 对齐](docs/16KB-PAGE-ALIGNMENT.md)
- [加速器服务总体设计](docs/ACCEL-SERVICE-DESIGN.md)
- [QNN/SDXL 可行性调研](docs/QNN-SDXL-FEASIBILITY.md)
- [Android NPU 调研](docs/npu-android-survey.md)
- [PocketOrca 参考笔记](docs/reference-pocketorca.md)

## 开源许可

- 本项目自身代码以 **Apache License 2.0** 发布（[LICENSE](LICENSE)）；
- 内置的第三方组件保留其原始协议，声明见 [NOTICE](NOTICE)：
  - MNN / MNN-LLM：Apache License 2.0（Alibaba MNN Authors）；
  - Qualcomm QAIRT/QNN 运行库：Qualcomm Software Center 下载条款，
    二进制未修改，再分发前请先查阅 Qualcomm 的许可；
  - `libc++_shared.so`：Apache 2.0 / LLVM BSD（来自 Termux）；
- 源文件统一带 Apache-2.0 头（`tools/add_license_headers.py` 可幂等
  补充/校验）。

## Roadmap

- [ ] 模型经 RPC 上传（分块 + SHA256 校验）
- [ ] 多输入/多输出通用 session API
- [ ] memfd / 共享内存零拷贝数据面
- [ ] GPU 后端（MNN OpenCL / llama.cpp OpenCL）
- [ ] 更多 QNN perf profile（balanced / sustained 等）
