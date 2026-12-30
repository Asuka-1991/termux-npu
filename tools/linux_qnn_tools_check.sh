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
SDK=~/qairt/sdk/qairt/2.52.0.261104
source $SDK/bin/envsetup.sh
echo "=== onnx converter help"
qnn-onnx-converter --help 2>&1 | head -15
echo "=== context generator help"
qnn-context-binary-generator --help 2>&1 | head -15
echo "=== netrun help"
${SDK}/bin/x86_64-linux-clang/qnn-net-run --help 2>&1 | head -10
