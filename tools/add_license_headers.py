#!/usr/bin/env python3
"""Add the Apache-2.0 license header to project-owned source files.

Skips files that already contain the license marker, and skips
third-party dirs (qnn_ref, qnn_test, mnn_pack, hexmodel_dl, llm_model,
pocketorca_files, server/app/src/main/cpp/mnn, cpp/qnn, jniLibs, assets).
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

HEADER_C = """/*
 * Copyright 2026 Termux NPU contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
"""

HEADER_HASH = "\n".join(
    "# " + line.strip("/*").strip("*/").strip(" *")
    for line in HEADER_C.strip().splitlines()
) + "\n"

SKIP_DIRS = {
    "qnn_ref", "qnn_test", "mnn_pack", "hexmodel_dl", "llm_model",
    "pocketorca_files", "build", ".cxx", "build_app",
}
SKIP_SUBSTR = (
    "server/app/src/main/cpp/mnn/",
    "server/app/src/main/cpp/qnn/",
    "server/app/src/main/jniLibs/",
    "server/app/src/main/assets/",
    "docs/images/",
)
MARKER = "Licensed under the Apache License"


def lang_header(path: Path) -> str:
    if path.suffix in {".c", ".cc", ".cpp", ".h", ".hpp", ".java"}:
        return HEADER_C
    if path.suffix in {".sh", ".py"} or path.name in {"build.sh"}:
        return HEADER_HASH
    return ""


def iter_sources():
    for sub in ("server/app/src/main/cpp", "server/app/src/main/java",
                "termux", "tools", "shared"):
        base = ROOT / sub
        if not base.exists():
            continue
        for p in base.rglob("*"):
            if not p.is_file():
                continue
            rel = p.relative_to(ROOT).as_posix()
            if any(s in rel for s in SKIP_SUBSTR):
                continue
            if any(part in SKIP_DIRS for part in p.parts):
                continue
            if p.suffix in {".c", ".cc", ".cpp", ".h", ".hpp", ".java",
                            ".sh", ".py"}:
                yield p


def main(dry_run: bool):
    changed = skipped = 0
    for p in iter_sources():
        text = p.read_text(encoding="utf-8", errors="replace")
        if MARKER in text:
            skipped += 1
            continue
        header = lang_header(p)
        if not header:
            continue
        if not dry_run:
            # Keep shebangs first: insert the header after a '#!' line.
            lines = text.splitlines(keepends=True)
            if lines and lines[0].startswith("#!"):
                p.write_text(lines[0] + header + "".join(lines[1:]),
                             encoding="utf-8")
            else:
                p.write_text(header + text, encoding="utf-8")
        changed += 1
        print("headered:", p.relative_to(ROOT).as_posix())
    print(f"{changed} files headered, {skipped} already licensed"
          + (" (dry run)" if dry_run else ""))


if __name__ == "__main__":
    main("--dry-run" in sys.argv)
