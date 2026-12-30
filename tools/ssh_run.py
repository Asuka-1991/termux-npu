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
"""Run a command over SSH into the Termux device (non-interactive).

Credentials come from environment variables, never hardcoded:

    DSH_TERMUX_HOST  default 127.0.0.1
    DSH_TERMUX_PORT  default 8022
    DSH_TERMUX_USER  default termux
    DSH_TERMUX_PASS  default empty
"""
import os
import sys

import paramiko

try:
    sys.stdout.reconfigure(errors="replace")
    sys.stderr.reconfigure(errors="replace")
except Exception:
    pass

HOST = os.environ.get("DSH_TERMUX_HOST", "127.0.0.1")
PORT = int(os.environ.get("DSH_TERMUX_PORT", "8022"))
USER = os.environ.get("DSH_TERMUX_USER", "termux")
PW = os.environ.get("DSH_TERMUX_PASS", "")

def run(cmd, timeout=120):
    c = paramiko.SSHClient()
    c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    c.connect(HOST, port=PORT, username=USER, password=PW, timeout=15)
    try:
        stdin, stdout, stderr = c.exec_command(cmd, timeout=timeout)
        out = stdout.read().decode(errors="replace")
        err = stderr.read().decode(errors="replace")
        code = stdout.channel.recv_exit_status()
        return code, out, err
    finally:
        c.close()

if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else "echo ok"
    tmo = int(sys.argv[2]) if len(sys.argv) > 2 else 120
    code, out, err = run(cmd, tmo)
    if out:
        print(out, end="")
    if err:
        print("[stderr]", err, end="", file=sys.stderr)
    sys.exit(code)
