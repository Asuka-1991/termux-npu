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
echo "=== apt"
for p in python3-numpy python3-onnx python3-onnxruntime python3-protobuf python3-pip; do echo "--- $p"; apt-cache policy $p 2>/dev/null | head -5; done
echo "=== network"
curl -sI --max-time 15 https://pypi.org/simple/numpy/ | head -3
echo "=== pip config"
python3 -m pip config list 2>/dev/null
cat /etc/pip.conf 2>/dev/null
