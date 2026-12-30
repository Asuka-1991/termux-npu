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
import sys, os
sys.path.insert(0, os.path.dirname(__file__))
from ssh_run import run

cmd = r'''cd ~/npu && clang -std=gnu11 -Ishared -Iframe -Ilib frame/npu_frame.c lib/npu_client.c lib/rpc.c cli/termux-npu.c -o termux-npu-static -lpthread -Wl,-z,max-page-size=16384 2>&1 | head -10 && echo BUILD-OK && ls -la termux-npu-static'''
code, out, err = run(cmd, 90)
print(out); print("[err]", err, file=sys.stderr)
