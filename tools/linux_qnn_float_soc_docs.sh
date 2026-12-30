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
grep -RIn "float32" ~/qairt/sdk/qairt/2.52.0.261104/docs/QAIRT-Docs/QNN/general/htp 2>/dev/null | grep -iE "8750|v79|supported|select" | head -30
grep -RIn "HTP Float" ~/qairt/sdk/qairt/2.52.0.261104/docs/QAIRT-Docs/QNN/general 2>/dev/null | head -20
