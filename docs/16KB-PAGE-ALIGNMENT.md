# 16 KB page-size 对齐

Android 15+ 引入了 16 KB 内存页设备。安装到这类设备上的 APK，其所有
`arm64-v8a` 原生库都必须满足：

- 每个 `PT_LOAD` 段的 `p_align >= 0x4000`；
- `p_offset % p_align == p_vaddr % p_align`；
- 如果 `android:extractNativeLibs="false"`，还需要 APK 内的未压缩 `.so`
  按 16 KB 做 zip 对齐。

本项目当前状态（2026-12-30）：

- App 使用 `android:extractNativeLibs="true"`，`.so` 会解压到磁盘；
- 所有 `lib/arm64-v8a/*.so` 均已验证为 16 KB ELF 对齐；
- APK 中 `.so` 为压缩存储；`zipalign -c -P 16 -v 4 app-debug.apk`
  验证通过。

## 修复内容

1. **App 自己的 `libnpu_server.so`**
   - 在 `server/app/src/main/cpp/CMakeLists.txt` 添加
     `target_link_options(npu_server PRIVATE "-Wl,-z,max-page-size=16384")`。
   - NDK r26 默认使用 4 KB，必须显式指定。

2. **MNN 预编译库**
   - `libMNN.so`、`libMNN_Express.so`、`libllm.so` 原来由 NDK r26
     默认链接，`PT_LOAD` 仅有 `0x1000` 对齐。
   - 已用相同 MNN 3.6.2 源码和构建选项重新链接，增加
     `-Wl,-z,max-page-size=16384`。
   - 构建脚本：`tools/linux_mnn_build_16k.sh`。

3. **MNN HTP ops 主机插件**
   - `libMNN_htpops.so`（72 KB，Android 侧加载）原来也是 4 KB 对齐。
   - 已在 `MNN-src/source/backend/hexagon/htp-ops-lib` 重新链接，增加
     `-Wl,-z,max-page-size=16384`。

4. **QNN / libc++**
   - QAIRT 2.52 的 `libQnnHtp.so`、`libQnnSystem.so`、
     `libQnnHtpV79Stub.so` 已经是 16 KB 对齐；
   - Termux 的 `libc++_shared.so` 也已经是 16 KB 对齐。
   - 这些库无需重新编译。

5. **Termux CLI**
   - `termux-npu-static` / `termux-npu` 也使用
     `-Wl,-z,max-page-size=16384` 重新链接；`readelf -lW` 显示
     LOAD align = `0x4000`。

`libQnnHtpV79Skel.so` 和 `libMNN_htpops_skel*.so` 是 Hexagon DSP 侧
skeleton，由 DSP 加载，不属于 Android 动态链接器的 `lib/arm64-v8a`
库，不受 Android 内存页对齐约束。

## 验证

```powershell
# 检查 APK 内全部 native 库
python tools\check_16kb_apk.py server\app\build\outputs\apk\debug\app-debug.apk

# 验证 APK zip 对齐（当前 extractNativeLibs=true，.so 为压缩存储）
zipalign -c -P 16 -v 4 server\app\build\outputs\apk\debug\app-debug.apk
```

本次结果：

```text
OK  lib/arm64-v8a/libc++_shared.so
OK  lib/arm64-v8a/libQnnHtp.so
OK  lib/arm64-v8a/libQnnHtpV79Stub.so
OK  lib/arm64-v8a/libQnnSystem.so
OK  lib/arm64-v8a/libMNN.so
OK  lib/arm64-v8a/libMNN_Express.so
OK  lib/arm64-v8a/libMNN_htpops.so
OK  lib/arm64-v8a/libllm.so
OK  lib/arm64-v8a/libnpu_server.so
9 native libraries checked, 0 failed
```

重新构建 APK 时，`server/build_apk.ps1` 会自动执行该检查，未通过则构建失败。

测试过程中还遇到一个系统缓存现象：把 4 KB 库换成 16 KB 库后，如果 APK 的
`versionCode` 没变，系统仍可能继续显示旧的“16 KB 未对齐”兼容性提示。
本次将 `versionCode` 从 1 提升后重新安装，提示消失；因此更新 native 库后
若提示未刷新，请提升 `versionCode` 或卸载重装。当前版本为 `versionCode=4`。

## 当前设备限制

测试机 Redmi K80 Pro 当前内核页大小为 **4096 字节**
（`getconf PAGE_SIZE` = 4096），因此这次只完成了静态 16 KB 对齐校验，
以及 4 KB 页设备上的功能回归；还没有在真正的 16 KB 页设备上做运行时加载测试。
