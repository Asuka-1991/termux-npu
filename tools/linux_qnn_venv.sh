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
cd ~/qairt
if [ ! -d venv ]; then python3 -m venv venv; fi
source venv/bin/activate
pip install --upgrade pip > /dev/null 2>&1
pip install 'numpy<2' onnx onnxruntime > ~/qairt/pip_venv.log 2>&1
echo "pip_rc=$?"
tail -5 ~/qairt/pip_venv.log
python3 -c 'import numpy, onnx, onnxruntime; print(numpy.__version__, onnx.__version__, onnxruntime.__version__)'
