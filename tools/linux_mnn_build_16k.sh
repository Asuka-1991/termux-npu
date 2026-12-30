#!/bin/bash
# 
# Copyright 2026 Termux NPU contributors
# 
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
# 
# http://www.apache.org/licenses/LICENSE-2.0
# 
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
# 
set -e
NDK=$HOME/ndk_extract/android-ndk-r26b
cd ~/MNN-src
mkdir -p ~/mnn_backup_4k
cp -f build_android_hex/OFF/arm64-v8a/libMNN.so ~/mnn_backup_4k/libMNN.so
cp -f build_android_hex/OFF/arm64-v8a/libllm.so ~/mnn_backup_4k/libllm.so
cp -f build_android_hex/express/OFF/arm64-v8a/libMNN_Express.so ~/mnn_backup_4k/libMNN_Express.so
cmake -S . -B build_android_hex \
  -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS="-march=armv8-a+crypto" \
  -DCMAKE_CXX_FLAGS="-march=armv8-a+crypto" \
  -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-z,max-page-size=16384" \
  -DCMAKE_MODULE_LINKER_FLAGS="-Wl,-z,max-page-size=16384" \
  -DMNN_BUILD_SHARED_LIBS=ON -DMNN_SEP_BUILD=ON -DMNN_HEXAGON=ON \
  -DMNN_BUILD_LLM=ON -DMNN_LLM_BUILD_DEMO=OFF -DLLM_SUPPORT_HTTP_RESOURCE=OFF \
  -DMNN_OPENCL=OFF -DMNN_VULKAN=OFF -DMNN_OPENGL=OFF -DMNN_NNAPI=OFF \
  -DMNN_QNN=OFF -DMNN_RKNN=OFF -DMNN_CANN=OFF -DMNN_NEUROPILOT=OFF -DMNN_COREML=OFF \
  -DMNN_BUILD_TOOLS=OFF -DMNN_BUILD_DEMO=OFF -DMNN_BUILD_CONVERTER=OFF -DMNN_BUILD_QUANTOOLS=OFF \
  > ~/mnn_cmake_16k.log 2>&1
echo "cmake_rc=$?"
cmake --build build_android_hex -j2 > ~/mnn_build_16k.log 2>&1
echo "build_rc=$?"
tail -20 ~/mnn_build_16k.log
