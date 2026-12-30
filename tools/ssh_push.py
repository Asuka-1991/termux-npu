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
"""Push a local file to the Termux device over SSH (base64 chunked)."""
import base64
import sys
import os
sys.path.insert(0, os.path.dirname(__file__))
from ssh_run import run

def push(local, remote):
    data = open(local, "rb").read()
    b64 = base64.b64encode(data).decode()
    code, out, err = run(
        f"echo {b64} | base64 -d > {remote} && wc -c {remote}", timeout=60)
    return code, out, err

if __name__ == "__main__":
    for pair in sys.argv[1:]:
        local, remote = pair.split(">")
        code, out, err = push(local.strip(), remote.strip())
        print(f"{local} -> {remote}: rc={code} {out.strip()} {err.strip()}")
