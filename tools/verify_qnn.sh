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
cd ~/npu
MODEL=/data/data/com.termux.npu/files/qnn/model_float.bin
T=~/npu/tmp
OUT=$(./termux-npu-static load "$MODEL" qnn 2>&1)
echo "$OUT" | tail -2
GID=$(printf '%s\n' "$OUT" | grep -o '"graph_id":[0-9]*' | cut -d: -f2 | head -1)
echo "GID=$GID"
./termux-npu-static run "$GID" --shape "[1,299,299,3]" < "$T/qnn_in.raw" > "$T/qnn_out_16k.f32" 2> "$T/qnn_run_16k.log"
echo "run_rc=$? bytes=$(wc -c < "$T/qnn_out_16k.f32")"
tail -2 "$T/qnn_run_16k.log"
sha256sum "$T/qnn_out_16k.f32"
