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
"""Pure-python client for the Termux NPU IPC server (no compilation needed).

Uses the same wire protocol as libnpuipc; connects to the abstract
namespace socket @termux.npu via the socket module's AF_UNIX support
(works because the Termux app and this process share the same uid).
"""
from __future__ import annotations
import json
import os
import socket
import struct

MAGIC = 0x4E505553
VERSION = 1

# message types (keep in sync with shared/npu_ipc.h)
HANDSHAKE, HANDSHAKE_ACK = 1, 2
LIST_DEVICES, DEVICE_INFO = 3, 4
LOAD_MODEL, LOAD_MODEL_OK, UNLOAD_MODEL, OK = 10, 11, 12, 13
RUN, RUN_EVENT, RUN_DONE = 20, 21, 22
ERROR, PING, PONG, SHUTDOWN = 100, 101, 102, 103

FLAG_JSON, FLAG_HAS_FD, FLAG_LAST, FLAG_INLINE_BLOB = 1, 2, 4, 8

HDR = struct.Struct("<IHHIIII")


class NpuClient:
    def __init__(self, addr: str = "@termux.npu"):
        self.addr = addr
        self.sock = None
        self._stream = 0

    def connect(self):
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        if self.addr.startswith("@"):
            # abstract namespace: b"\0" + name
            s.connect(b"\0" + self.addr[1:].encode())
        else:
            s.connect(self.addr)
        self.sock = s
        ack = self.rpc(HANDSHAKE, {"client": "npu_rpc.py", "protocol": VERSION})
        return ack

    def close(self):
        if self.sock:
            self.sock.close()
            self.sock = None

    def _send(self, mtype: int, flags: int, payload: bytes):
        self._stream += 1
        hdr = HDR.pack(MAGIC, VERSION, mtype, flags, self._stream, len(payload), 0)
        self.sock.sendall(hdr + payload)

    def _recv(self):
        hdr = self._recv_exact(HDR.size)
        magic, ver, mtype, flags, stream, plen, _r = HDR.unpack(hdr)
        if magic != MAGIC:
            raise IOError("bad magic")
        payload = self._recv_exact(plen) if plen else b""
        return mtype, flags, stream, payload

    def _recv_exact(self, n: int) -> bytes:
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise IOError("connection closed")
            buf += chunk
        return buf

    def rpc(self, mtype: int, obj=None) -> dict:
        payload = json.dumps(obj or {}).encode()
        self._send(mtype, FLAG_JSON, payload)
        while True:
            t, flags, _stream, pl = self._recv()
            if t in (DEVICE_INFO, HANDSHAKE_ACK, OK, LOAD_MODEL_OK):
                return json.loads(pl)
            if t == ERROR:
                raise RuntimeError(json.loads(pl))

    def devices(self):
        return self.rpc(LIST_DEVICES)

    def load(self, path: str, backend: str = "auto", perf: str | None = None):
        req = {"backend": backend, "path": path}
        if perf:
            req["perf"] = perf
        return self.rpc(LOAD_MODEL, req)

    def unload(self, graph_id: int):
        return self.rpc(UNLOAD_MODEL, {"graph_id": graph_id})


if __name__ == "__main__":
    import sys
    c = NpuClient()
    print(c.connect())
    print(json.dumps(c.devices(), indent=2))
    c.close()
