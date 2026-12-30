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
D=~/qnn_test
rm -rf $D && mkdir -p $D/input_data_float
cp $SDK/lib/aarch64-android/libQnnHtp.so $D/
cp $SDK/lib/aarch64-android/libQnnSystem.so $D/
cp $SDK/lib/aarch64-android/libQnnHtpV79Stub.so $D/
cp $SDK/bin/aarch64-android/qnn-net-run $D/
cp $SDK/lib/hexagon-v79/unsigned/libQnnHtpV79Skel.so $D/
cp ~/qnn_samples/context/model_float_sm8750.bin.SM8750.bin $D/model_float.bin
cp $SDK/examples/QNN/converter/models/input_list_float.txt $D/input_list.txt
cp $SDK/examples/QNN/converter/models/input_data_float/*.raw $D/input_data_float/
chmod +x $D/qnn-net-run
ls -lh $D
tar czf ~/qnn_test.tar.gz -C ~ qnn_test
ls -lh ~/qnn_test.tar.gz
