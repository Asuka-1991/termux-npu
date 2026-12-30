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
D=~/MNN-src/source/backend/hexagon/htp-ops-lib
cd $D
cp -f android_ReleaseG_aarch64/libMNN_htpops.so ~/mnn_backup_4k/libMNN_htpops.so
cmake -S . -B android_ReleaseG_aarch64 \
  -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-z,max-page-size=16384" \
  > ~/htpops_cmake_16k.log 2>&1
cmake --build android_ReleaseG_aarch64 -j2 > ~/htpops_build_16k.log 2>&1
echo "rc=$?"
tail -10 ~/htpops_build_16k.log
readelf -lW android_ReleaseG_aarch64/libMNN_htpops.so 2>/dev/null | awk '/LOAD/ {print $1, $2, $3, $NF}'
