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
echo "$DSH_SERVER_PASS" | sudo -S apt-get install -y python3-numpy python3-onnx python3-protobuf > ~/apt_qnn_py.log 2>&1
echo "rc=$?"
tail -8 ~/apt_qnn_py.log
python3 -c 'import numpy,onnx; print(numpy.__version__, onnx.__version__)'
