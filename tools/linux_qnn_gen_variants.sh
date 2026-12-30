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
set -e
SDK=~/qairt/sdk/qairt/2.52.0.261104
source $SDK/bin/envsetup.sh
mkdir -p ~/qnn_samples/context2 ~/qnn_samples/model_libs_8bit
cat > ~/qnn_samples/htp_context.json <<'EOF'
{
  "graphs": [
    {"vtcm_mb": 8, "O": 1, "graph_names": ["convReluModel"]}
  ],
  "devices": [
    {"dsp_arch": "v79", "soc_id": 69, "pd_session": "unsigned", "device_id": 0}
  ]
}
EOF
cat > ~/qnn_samples/htp_context_o3.json <<'EOF'
{
  "graphs": [
    {"vtcm_mb": 8, "O": 3, "graph_names": ["convReluModel"]}
  ],
  "devices": [
    {"dsp_arch": "v79", "soc_id": 69, "pd_session": "unsigned", "device_id": 0}
  ]
}
EOF
qnn-model-lib-generator \
  -c $SDK/examples/QNN/converter/models/qnn_model_8bit_quantized.cpp \
  -b $SDK/examples/QNN/converter/models/qnn_model_8bit_quantized.bin \
  -o ~/qnn_samples/model_libs_8bit \
  -t x86_64-linux-clang > ~/qnn_samples/build8bit.log 2>&1
echo "build8bit_rc=$?"
qnn-context-binary-generator \
  --backend $SDK/lib/x86_64-linux-clang/libQnnHtp.so \
  --model ~/qnn_samples/model_libs/x86_64-linux-clang/libqnn_model_float.so \
  --binary_file model_float_o3.bin --output_dir ~/qnn_samples/context2 \
  --config_file ~/qnn_samples/htp_context_o3.json \
  --backend_extensions_lib_path $SDK/lib/x86_64-linux-clang/libQnnHtpNetRunExtensions.so \
  > ~/qnn_samples/ctx_float_o3.log 2>&1
echo "float_o3_rc=$?"
qnn-context-binary-generator \
  --backend $SDK/lib/x86_64-linux-clang/libQnnHtp.so \
  --model ~/qnn_samples/model_libs_8bit/x86_64-linux-clang/libqnn_model_8bit_quantized.so \
  --binary_file model_8bit.bin --output_dir ~/qnn_samples/context2 \
  --config_file ~/qnn_samples/htp_context_o3.json \
  --backend_extensions_lib_path $SDK/lib/x86_64-linux-clang/libQnnHtpNetRunExtensions.so \
  > ~/qnn_samples/ctx_8bit.log 2>&1
echo "8bit_rc=$?"
ls -lh ~/qnn_samples/context2
for f in model_float_o3.bin model_8bit.bin; do
  echo "=== $f"
  tail -5 ~/qnn_samples/ctx_${f%.bin}.log 2>/dev/null || true
done
