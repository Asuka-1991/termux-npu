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
import struct, os

def load(name):
    p = os.path.expanduser("~/npu/tmp/" + name)
    b = open(p, "rb").read()
    n = len(b) // 4
    return b, struct.unpack("<%df" % n, b[:n * 4])

for name in ("out_hex_termux_verify.f32", "out_hex_termux_verify_warm.f32", "out_cpu_termux_verify.f32"):
    b, _ = load(name)
    print(name, "bytes", len(b))

bh, hexv = load("out_hex_termux_verify.f32")
bc, cpuv = load("out_cpu_termux_verify.f32")
n = min(len(hexv), len(cpuv))
d = [abs(hexv[i] - cpuv[i]) for i in range(n)]
print("max_abs_diff", max(d), "mean_abs_diff", sum(d) / n)
print("hex_sample", hexv[:4])
print("cpu_sample", cpuv[:4])
