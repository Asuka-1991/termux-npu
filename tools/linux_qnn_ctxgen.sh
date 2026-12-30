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
mkdir -p ~/qnn_samples/context
cd ~/qnn_samples
echo "=== x86 htp libs"
ls $SDK/lib/x86_64-linux-clang | grep -i htp | head -30
qnn-context-binary-generator \
  --model model_libs/x86_64-linux-clang/libqnn_model_float.so \
  --backend $SDK/lib/x86_64-linux-clang/libQnnHtp.so \
  --binary_file model_float_sm8750.bin \
  --output_dir ~/qnn_samples/context \
  --htp_socs sm8750 \
  --log_level info 2>&1 | tail -80
echo "rc=${PIPESTATUS[0]}"
ls -lh ~/qnn_samples/context
