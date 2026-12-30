#!/data/data/com.termux/files/usr/bin/bash
cd ~/npu
./termux-npu-static devices 2>&1 | tail -1
python3 - <<'PY'
import sys
sys.path.insert(0, "python")
import npu_rpc
c = npu_rpc.NpuClient()
print("py-connect:", c.connect())
print("py-devices:", str(c.devices())[:120])
c.close()
PY
