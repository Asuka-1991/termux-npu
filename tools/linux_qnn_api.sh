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
cd $SDK
echo "=== examples/QNN dirs"
find examples/QNN -maxdepth 3 -type d | head -50
echo "=== createFromBinary refs"
grep -RIn 'QnnContext_createFromBinary\|QnnSystemContext_createFromBinary\|QnnInterface_getProviders' examples/QNN --include='*.cpp' --include='*.hpp' 2>/dev/null | head -30
echo "=== lib symbols"
nm -D lib/aarch64-android/libQnnHtp.so 2>/dev/null | grep -E 'QnnBackend_create|QnnInterface_getProviders|QnnContext_create|QnnGraph_execute|QnnDevice_create' | head -20
echo "=== headers"
ls include/QNN | head -50
