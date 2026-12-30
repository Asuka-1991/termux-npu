# jniLibs/arm64-v8a

Place optional native backend libraries here:

- `libMNN.so` — from an MNN Android build
  (`cd alibaba/MNN && mkdir build_android && cd build_android &&
  cmake -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake
  -DANDROID_ABI=arm64-v8a -DMNN_BUILD_SHARED_LIBS=ON .. && make -j`)
  or extracted from the MNN release AAR. Also drop `libMNN_cl.so`
  (OpenCL) and hexagon plugin libs (`libMNN_htpops.so`) for MNN's own
  NPU backends.
- `libQnnHtp.so`, `libQnnHtpVXXSkel.so` — QAIRT SDK libs (enables the
  qnn backend).

Libs here are dlopen-able from our own process at runtime; the mnn
backend probe checks for libMNN.so presence automatically. To compile
the real MNN C++ path, pass `-DMNN_DIR=<dir containing include/ and
libMNN.so>` to CMake (or set MNN_SDK_DIR in build.gradle).
