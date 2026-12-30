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
mkdir -p ~/qnn_samples/model_libs
cd ~/qnn_samples
qnn-model-lib-generator \
  -c $SDK/examples/QNN/converter/models/qnn_model_float.cpp \
  -b $SDK/examples/QNN/converter/models/qnn_model_float.bin \
  -o ~/qnn_samples/model_libs \
  -t x86_64-linux-clang 2>&1 | tail -30
echo "rc=${PIPESTATUS[0]}"
find ~/qnn_samples/model_libs -type f -maxdepth 3 -ls
