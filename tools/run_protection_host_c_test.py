#!/usr/bin/env python3
"""Compile the shared protection qualification core on a host compiler."""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
src = root / "103 + 309" / "Project" / "Source"
cc = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")
if not cc:
    raise SystemExit("Install GCC or Clang, or set CC.")
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / ("protection_test.exe" if os.name == "nt" else "protection_test")
    subprocess.run([cc, "-std=c99", "-Wall", "-Wextra", "-Werror", "-I", str(src),
                    str(root / "tools" / "protection_host_c_test.c"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
