#!/bin/bash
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
cd ~
echo "=== apt candidates"
apt-cache policy libc++1 2>/dev/null | head -8
apt-cache policy libc++abi1 2>/dev/null | head -8
echo "=== pip"
python3 -m pip --version | head -2
ls ~/.local/lib/python3.11/site-packages 2>/dev/null | head
