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
"""Upload a local script to the Linux build server and run it via bash.

Credentials come from environment variables (or ~/.dsh_server.json),
never hardcoded.  See tools/linux_run.py for the variable names.
"""
import os
import sys
from pathlib import Path

import paramiko

try:
    sys.stdout.reconfigure(errors="replace")
    sys.stderr.reconfigure(errors="replace")
except Exception:
    pass

from linux_run import HOST, PORT, USER, PW  # env-based credentials

local = sys.argv[1]
timeout = int(sys.argv[2]) if len(sys.argv) > 2 else 600
remote = "/tmp/.npu_script_%d.sh" % (id(local) & 0xffff)

c = paramiko.SSHClient()
c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
c.connect(HOST, port=PORT, username=USER, password=PW, timeout=20)
try:
    sftp = c.open_sftp()
    sftp.put(local, remote)
    sftp.chmod(remote, 0o755)
    sftp.close()
    stdin, stdout, stderr = c.exec_command("bash " + remote, timeout=timeout)
    out = stdout.read().decode(errors="replace")
    err = stderr.read().decode(errors="replace")
    code = stdout.channel.recv_exit_status()
    if out:
        print(out, end="")
    if err:
        print("[stderr]", err, end="", file=sys.stderr)
    sys.exit(code)
finally:
    c.close()
