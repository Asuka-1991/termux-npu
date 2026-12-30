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
"""Download a file from the Linux build server via SFTP."""
import sys

import paramiko

from linux_run import HOST, PORT, USER, PW  # env-based credentials

remote, local = sys.argv[1], sys.argv[2]

c = paramiko.SSHClient()
c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
c.connect(HOST, port=PORT, username=USER, password=PW, timeout=20)
try:
    sftp = c.open_sftp()
    sftp.get(remote, local)
    sftp.close()
    print("got", remote, "->", local)
finally:
    c.close()
