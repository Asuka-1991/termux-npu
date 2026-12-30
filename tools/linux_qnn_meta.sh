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
qnn-context-binary-utility \
  --context_binary ~/qnn_samples/context/model_float_sm8750.bin.SM8750.bin \
  --json_file ~/qnn_samples/context/model_float.json 2>&1 | tail -20
echo "rc=$?"
ls -lh ~/qnn_samples/context/model_float.json 2>/dev/null
head -c 1500 ~/qnn_samples/context/model_float.json 2>/dev/null
