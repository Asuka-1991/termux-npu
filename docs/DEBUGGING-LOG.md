# 真机调试记录（Redmi K80 Pro / SM8750 / Android 17，2026-12-29）

## 已验证通过

- abstract socket `@termux.npu` 全链路：C/Python 双客户端 connect+handshake ✅
- PING RTT：平均 21.8–26.2 µs（比设计目标低一个数量级，比 Termux:API broadcast 快约 2 万倍）✅
- devices 后端探测：mnn/qnn/nnapi 三后端 JSON 正常返回 ✅
- MNN 模型加载：MobileNetV2_224.mnn load 成功，IO 元数据正确（[1,3,224,224]→[1,1001]）✅
- Termux 客户端安装：`$PREFIX/bin/termux-npu`、`$PREFIX/lib/libnpuipc.so`、头文件 ✅
- Python 客户端：npu_rpc.py 端到端 devices 查询 0.27ms ✅
- nnapi 运行时检测：Android 17 上正确识别 stub 并返回 NO_BACKEND + 诊断 ✅
- APK 构建：Gradle+NDK 构建通过（0.5MB），因签名不同未部署（见下）✅

## 真机发现并修复的 bug（均已同步回源码）

1. **abstract 地址长度错误**（npu_frame.c）：`npu_connect` 把 `@` 哨兵一起计入
   名字长度（11 vs 10 字节），导致 C 客户端 connect 与服务器 bind 的名字
   不匹配。修复：`nlen = alen - 1`。
2. **JNI 构造崩溃**（npu_ipc_server.cpp）：standalone 模式 `g_vm==nullptr`
   时 `JniEnv` 构造解引用空 JVM → conn 线程 SIGSEGV。修复：构造函数判空跳过。
3. **graph_id 指针截断不可逆**（npu_ipc_server.cpp）：64 位堆指针截断成
   32 位 int 后符号扩展回 64 位得到非法地址（fault addr 0xffffffffeaaa3918）
   → SIGSEGV。修复：**graph registry**——服务器维护 id→handle 映射表，
   wire 上只传小整数 id。
4. **nnapi operand 类型错误**（npu_backend_nnapi.cpp）：scalar `FLOAT32`
   不能带维度，须用 `TENSOR_FLOAT32`（NDK 26 中值 = 3）。
5. **Android 17 NNAPI 是功能空壳**：`libneuralnetworks.so`（4.4MB，APEX 内）
   仍在但所有 Model_addOperand 为 no-op 返回 0、建模全部 BAD_STATE。
   修复：运行时探测（两次 addOperand 返回相同 index 即 stub）→ 干净返回
   NO_BACKEND，auto 解析落到 mnn/qnn。
6. **MNN API 差异**（npu_backend_mnn.cpp）：新版 MNN Session 不透明，须用
   `net->getSessionInput(session, nullptr)`；host tensor 构造
   `new Tensor(sessionTensor, dimType)`。

## 未决问题

- ~~MNN 推理~~ **已解决（2026-12-29 晚）**。三层真相：
  1. MNN 仓库 `benchmark/models/*.mnn` 是**权重剥离的占位模型**（15KB，
     MNN 自己报 "has no weight or bias... benchmark model"）——之前所有
     "推理崩溃"都在测空模型，与构建无关；
  2. **Session (V2) API 在 Termux 上确实不可用**（两份构建 + 官方
     mobilenetTest.out 全部 session tensor host()=NULL），而
     **Module/Express API 完全正常**（跨线程、Config 均验证通过）——
     后端已重写为 Module API；
  3. 协议层需要"服务器端输出 scratch buffer"：客户端缓冲大小不在
     wire 上，动态 shape 模型的输出尺寸只有首跑后才知道。
- 可用构建：`.webui/aidraw/lib/libMNN.so`（MNN 3.6.2，53MB 完整版）——
  **已在用的推理后端**，无需重建 MNN。
- **APK 签名**：设备 Termux 签名（SHA-256 b6da0148…）与 debug 密钥不匹配，
  sharedUserId 安装被拒。故采用方案 B（Termux 内跑 standalone native 服务
  端）完成验证；发布时用与主 app 相同密钥签名即可恢复 App 形态。

## 部署方式（当前验证环境）

```bash
# Termux 内
~/npu/npu-server-mnn2 &               # MNN 3.6.2 (aidraw) 后端
termux-npu ping 10                    # ~20-47 µs
termux-npu devices
termux-npu load <model.mnn> mnncpu    # mnncpu / mnncl（OpenCL）
termux-npu run 1 --shape [1,3,32,32] < in.f32 > out.f32
```

## 端到端性能实测（ESRGAN x4 超分, 32x32 输入, CPU 后端）

| 阶段 | 耗时 |
|---|---|
| 首跑（含 runtime 初始化 + 权重 rearrange） | ~695 ms |
| **热跑全链路往返**（IPC + 推理 + 49KB 结果流回） | **280–306 µs** |
| 其中 IPC PING RTT | ~20–47 µs |

## 2026-12-29 晚：拉回 App 形态（恢复原设计）

- 去掉 sharedUserId，APK 作为普通应用安装成功；Termux 客户端通过 loopback TCP
  127.0.0.1:28471 连接 App，token 由 `am broadcast com.termux.npu.WAKE` 下发。
- 实测：跨 uid abstract unix socket connect = EACCES（被 Android 拒绝），
  因此必须走 TCP；TCP 的 SO_PEERCRED 在该内核返回 uid=-1，改为 token 鉴权。
- App 打包 MNN 3.6.2（libMNN.so / libMNN_Express.so），但 libMNN 需要 Termux
  新版 libc++ 的 std::__ndk1::__hash_memory 符号，NDK r26 的 libc++ 没有，
  故 jniLibs 用 Termux 的 libc++_shared.so 覆盖 NDK 版本（packaging pickFirst）。
- 实测 App 路径：ping 30–60µs；经 App 加载/运行 ESRGAN x4（32×32→128×128）
  成功，输出与独立验证一致，热跑 ~160–175ms。
- 注意：MIUI 后台冻结会让 App 的推理挂起（前台运行正常）；模型需 App 可读，
  Android 17 上 /sdcard 受 scoped storage 限制，当前放在 App 私有目录。
