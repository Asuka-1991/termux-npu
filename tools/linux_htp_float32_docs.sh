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
python3 - <<'PY'
import re, html
from pathlib import Path
p=Path('~/qairt/sdk/qairt/2.52.0.261104/docs/QAIRT-Docs/QNN/general/htp/htp_backend.html')
s=p.read_text(encoding='utf-8', errors='replace')
s=re.sub(r'<(script|style)[^>]*>.*?</\1>', ' ', s, flags=re.S|re.I)
text=html.unescape(re.sub(r'<[^>]+>', ' ', s))
text=re.sub(r'\s+', ' ', text)
for term in ['float32 networks using float16 math', 'float16 math', 'relaxed_precision', 'float32 graphs']:
    print('===== ', term)
    for m in list(re.finditer(re.escape(term), text))[:4]:
        st=max(0,m.start()-1200); en=min(len(text),m.end()+2000)
        print(text[st:en]); print('---')
PY
