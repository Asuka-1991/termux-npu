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
GID="$1"
N="${2:-5}"
for i in $(seq 1 "$N"); do
  ./termux-npu-static run "$GID" --shape "[1,299,299,3]" --dtype uint8 < tmp/qnn8_in.raw > /dev/null 2> tmp/qnn8_perf_$i.log
  echo "run$i: $(grep -a 'exec_us' tmp/qnn8_perf_$i.log | tail -1)"
  grep -a 'total round-trip' tmp/qnn8_perf_$i.log | tail -1
done
