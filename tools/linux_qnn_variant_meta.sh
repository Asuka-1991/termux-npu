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
for f in model_float_o3 model_8bit; do
  echo "=== $f meta"
  qnn-context-binary-utility --context_binary ~/qnn_samples/context2/$f.bin.bin \
    --json_file ~/qnn_samples/context2/$f.json > /tmp/$f.meta.log 2>&1 || true
  tail -3 /tmp/$f.meta.log
  python3 - <<PY
import json
p='~/qnn_samples/context2/$f.json'
try:
 d=json.load(open(p))
except Exception as e:
 print('no json',e); raise SystemExit
i=d.get('info',{})
print('socVersion',i.get('socVersion'),'buildId',i.get('buildId'),'numGraphs',i.get('numGraphs'))
for g in i.get('graphs',[]):
 x=g['info']; print('graph',x['graphName'])
 for k in ['graphInputs','graphOutputs']:
  for t in x[k]:
   y=t['info']; print(k,y['name'],y['dataType'],y.get('dimensions'))
PY
done
