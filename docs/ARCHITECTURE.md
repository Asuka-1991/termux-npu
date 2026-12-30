# Termux NPU 架构

> **2026-12-29 修正（当前实现）**
> 项目最初的目标是"Termux:API 式的 App 调系统 NPU，转发给 Termux"。
> 中途因 `sharedUserId="com.termux"` 与设备上 Termux 签名不一致而装不上，
> 临时改为在 Termux 内跑 standalone 服务端调试——那偏离了原设计（服务端
> 不再是 App，也不再用系统 NPU）。现已改回：
> - **App 是服务端**（普通应用，去掉 sharedUserId），前台 Service + JNI
>   原生 socket 服务 + 随 APK 打包的 MNN 3.6.2 与 QAIRT 2.52 QNN HTP；
>   QNN 已支持加载 context binary 并在 HTP 上推理。
> - 跨 uid 的 abstract socket 被 Android 拒绝（实测 `EACCES`），改为
>   **loopback TCP 127.0.0.1:28471 + 随机 token**（token 由 Termux 通过
>   `com.termux.npu.WAKE` 广播下发，App 侧校验发送者 uid / token）。
> - Termux 仍只装 CLI/Python 客户端；`am broadcast` 只在拿 token/冷
>   启动时用，热路径是 TCP。
> 下文第 1、2 条是旧设计，已被本节取代；其余后端规划仍然有效。

## 设计目标

把 Android 设备的 NPU（Hexagon HTP / MTK APU / NNAPI 驱动）通过一个常驻
App 暴露给 Termux 环境，供 shell、Python、C/C++ 程序调用，IPC 时延控制在
亚毫秒级。

## 关键决策与依据

1. **通讯：abstract UDS 长连接，弃用 am broadcast 热路径。**
   Termux:API 演进史（listen socket `com.termux.api://listen` 的引入）证明
   广播路径是时延瓶颈（实测 50ms–4s，含 `am` dex 启动与广播节流）。本项目把
   Termux:API 的"最终形态"作为"唯一形态"：app 常驻前台 Service + native 层
   socket 服务，CLI 直连。广播仅保留作冷启动回退。
2. **App 以 `sharedUserId="com.termux"` 安装**：与 Termux 同 uid，abstract
   socket 与文件 socket、`$PREFIX` 下模型文件互相可达；必须与主 app 同签名。
3. **targetSdk 28**：与 Termux 全系一致（Android 10 W^X 限制），同时允许
   `extractNativeLibs` 解压 QAIRT 用户态库到 nativeLibraryDir。
4. **NPU 后端**：
   - **mnn**（通用引擎，第一个完整实现）：Alibaba MNN（Apache-2.0），
     一份 .mnn 模型跑所有 SoC，内部自动选 hexagon（3.6.1+ 直接编程
     HTP）/QNN/NeuroPilot/HiAI/RKNN 插件，解决 QNN context binary 逐
     SoC 重编译痛点；MNN-LLM 开箱支持主流开源模型 W4 量化端侧推理。
     CMake 传 `-DMNN_DIR=<MNN checkout>` 启用完整 C++ 路径（HAVE_MNN），
     否则自动降级为 dlopen 探测骨架，工程始终可编译。auto 模式下
     mnn → qnn → nnapi 顺序解析。
   - **qnn**（首选）：QAIRT 用户态库打包进 APK jniLibs，经 FASTRPC 访问
     Hexagon；不依赖 dlopen /vendor/lib64（linker namespace 禁止，跨机型不稳定）。
     与 NNAPI 移除无关，Android 16+ 上依然可用。
   - **nnapi**（通用回退，仅 Android ≤15）：NDK `<android/nn_api.h>`。
     **Android 16 (API 36) 已彻底移除 NNAPI**，此后设备上此回退不可用。
   - **litert**（Android 16+ 的通用回退，规划中）：LiteRT Next
     `CompiledModel` API + 厂商编译插件（Qualcomm QNN delegate /
     MediaTek NeuroPilot plugin）。注意已知坑：MTK 插件在部分 Android 16
     设备有 SELinux SIGSEGV bug（LiteRT #7080）；Pixel 的 Google Tensor
     对第三方 App 端上 JIT 编译有 allowlist 限制（LiteRT #11251），需用
     AOT 预编译模型。
   - 模型侧：W4A16 → 按 SoC 代次离线编译为 HTP context binary
     （Qualcomm AI Hub 管线），LLM 走 Genie API。
5. **Android 14+ 进程冻结**：前台 Service + `START_STICKY` + 开机自启，
   避免 termux-api #638 式挂起。
6. **零拷贝数据面**：小张量内联帧；大张量走 memfd + SCM_RIGHTS；模型文件
   因同 uid 共享文件系统，服务端直接 mmap，无需 IPC 拷贝。
7. **系统版本兼容**：
   - targetSdk 28 的安装下限：Android 14 要求 ≥23，15/16 要求 ≥24（见
     [最低 targetSdk 矩阵](https://bayton.org/android/android-minimum-targetsdk-matrix)），
     28 目前仍可侧载，但下限每年 +1，需跟进 Termux 官方的 targetSdk 迁移
     方案（APKLF）。
   - Android 17 起，targetSdk 36+ 的 App 直接访问 NPU 需在 manifest 声明
     `FEATURE_NEURAL_PROCESSING_UNIT`（Android 17 发布博客），升级
     targetSdk 时加入。

## 组件

```
server/   Android App（Kotlin Service + JNI C++ IPC server + 后端层）
termux/   libnpuipc.so + termux-npu CLI + npu_rpc.py（纯 Python 客户端）
shared/   npu_ipc.h 协议定义（两端共用）
docs/     本文档 + PROTOCOL.md
```

## 后续路线

- QAIRT 2.52 QNN HTP 已接入：支持 context binary 首个 graph 的单输入/单输出执行。
- QNN 后端就绪后启用 memfd fd-passing 大张量零拷贝路径。
- 打包为 termux-packages 格式 `termux-npu` 客户端包 + APK 插件包双发布。
