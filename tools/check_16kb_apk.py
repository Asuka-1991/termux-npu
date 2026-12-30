#!/usr/bin/env python3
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
"""Verify every Android native library in an APK is 16 KB page-size ready.

Android 15+ 16 KB-page devices require every PT_LOAD segment of a native
library to have p_align >= 16 KB (0x4000) and to satisfy the ELF congruence
rule (p_offset % p_align == p_vaddr % p_align).
"""
import struct
import sys
import zipfile

PAGE = 0x4000


def check_elf(data):
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        return False, "not ELF64 little-endian"
    e_phoff = struct.unpack_from("<Q", data, 0x20)[0]
    e_phentsize = struct.unpack_from("<H", data, 0x36)[0]
    e_phnum = struct.unpack_from("<H", data, 0x38)[0]
    if e_phentsize < 56 or e_phnum == 0:
        return False, "no program headers"
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        if off + 56 > len(data):
            return False, "truncated program header"
        p_type = struct.unpack_from("<I", data, off)[0]
        if p_type != 1:  # PT_LOAD
            continue
        p_offset = struct.unpack_from("<Q", data, off + 8)[0]
        p_vaddr = struct.unpack_from("<Q", data, off + 16)[0]
        p_align = struct.unpack_from("<Q", data, off + 48)[0]
        if p_align < PAGE:
            return False, "LOAD p_align=0x%x" % p_align
        if p_offset % p_align != p_vaddr % p_align:
            return False, "LOAD offset/vaddr congruence"
    return True, "ok"


def main(apk):
    failed = 0
    checked = 0
    with zipfile.ZipFile(apk) as z:
        for name in z.namelist():
            if not (name.startswith("lib/") and name.endswith(".so")):
                continue
            checked += 1
            ok, why = check_elf(z.read(name))
            print("%s  %s" % ("OK" if ok else "FAIL", name) + ("" if ok else "  " + why))
            if not ok:
                failed += 1
    print("%d native libraries checked, %d failed" % (checked, failed))
    return 1 if failed or checked == 0 else 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("usage: check_16kb_apk.py <apk>")
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
