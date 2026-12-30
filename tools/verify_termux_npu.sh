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
set -u
MODEL=/data/data/com.termux.npu/files/esrgan.mnn
T=~/npu/tmp
mkdir -p "$T"

echo "=== environment"
uname -a
pwd
echo "=== devices (from Termux, against App)"
./termux-npu-static devices 2>&1 | tail -2

echo "=== load mnnhex"
OUT=$(./termux-npu-static load "$MODEL" mnnhex 2>&1)
echo "$OUT"
GID=$(printf '%s\n' "$OUT" | grep -o '"graph_id":[0-9]*' | cut -d: -f2 | head -1)
echo "GID=$GID"
if [ -z "${GID:-}" ]; then echo "load failed"; exit 1; fi

echo "=== run mnnhex"
./termux-npu-static run "$GID" --shape "[1,3,32,32]" < "$T/in32.f32" > "$T/out_hex_termux_verify.f32" 2> "$T/e_hex_termux_verify.log"
echo "hex_rc=$? bytes=$(wc -c < "$T/out_hex_termux_verify.f32")"
grep -a '"exec_us"' "$T/e_hex_termux_verify.log" | tail -1
grep -a 'total round-trip' "$T/e_hex_termux_verify.log" | tail -1

echo "=== run mnnhex warm"
./termux-npu-static run "$GID" --shape "[1,3,32,32]" < "$T/in32.f32" > "$T/out_hex_termux_verify_warm.f32" 2> "$T/e_hex_termux_verify_warm.log"
echo "hex_warm_rc=$? bytes=$(wc -c < "$T/out_hex_termux_verify_warm.f32")"
grep -a '"exec_us"' "$T/e_hex_termux_verify_warm.log" | tail -1

echo "=== load mnncpu"
OUT2=$(./termux-npu-static load "$MODEL" mnncpu 2>&1)
echo "$OUT2"
GID2=$(printf '%s\n' "$OUT2" | grep -o '"graph_id":[0-9]*' | cut -d: -f2 | head -1)
echo "GID2=$GID2"
if [ -z "${GID2:-}" ]; then echo "cpu load failed"; exit 1; fi

echo "=== run mnncpu"
./termux-npu-static run "$GID2" --shape "[1,3,32,32]" < "$T/in32.f32" > "$T/out_cpu_termux_verify.f32" 2> "$T/e_cpu_termux_verify.log"
echo "cpu_rc=$? bytes=$(wc -c < "$T/out_cpu_termux_verify.f32")"
grep -a '"exec_us"' "$T/e_cpu_termux_verify.log" | tail -1
grep -a 'total round-trip' "$T/e_cpu_termux_verify.log" | tail -1
