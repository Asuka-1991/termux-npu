#!/data/data/com.termux/files/usr/bin/bash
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
## termux-npu client package build script (termux-packages style).
## Produces $PREFIX/bin/termux-npu, $PREFIX/lib/libnpuipc.so and headers.
set -e
TERMUX_PREFIX=${TERMUX_PREFIX:-/data/data/com.termux/files/usr}
cd "$(dirname "$0")"
mkdir -p build && cd build
cmake -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX="$TERMUX_PREFIX" ..
make -j"$(nproc)"
make install
