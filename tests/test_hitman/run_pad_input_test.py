#!/usr/bin/env python3
"""Pad, keys and mouse buttons through the runtime's own GameController and AppKit code, on this PC.

    python3 tests/test_hitman/run_pad_input_test.py

Needs the Android SDK and NDK (tools/toolchain.py) and qemu-aarch64 (Ubuntu: qemu-user), since the runtime is arm64 only;
no phone and no game. Without qemu it is built and not run, and the exit code is 3.
"""

from __future__ import annotations

import os
import platform
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TEST_DIR = Path(__file__).resolve().parent
WORK = ROOT / "work" / "pad_input_test"
sys.path.insert(0, str(ROOT / "tools"))
import toolchain  # noqa: E402

SOURCES = """core/logger core/startup_trace core/device_info loader/macho_parser loader/symbol_resolver loader/tls_manager
loader/macho_mapper loader/macho_unwind loader/dyld_compat darwin/darwin_errno_fs darwin/darwin_memory
darwin/darwin_threads darwin/thread_placement darwin/darwin_dispatch darwin/darwin_sysctl_env darwin/darwin_crt
darwin/darwin_tsd darwin/freed_memory darwin/darwin_signals darwin/darwin_sync darwin/libcxx_bridge darwin/libcxx_wide
objc/objc_runtime frameworks/frameworks_core frameworks/iokit_hid vfs/net_crypto vfs/net_client vfs/net_cache
vfs/net_vfs""".split()


def main() -> int:
    tc = toolchain.find()
    WORK.mkdir(parents=True, exist_ok=True)
    flags = [str(tc.ndk_tool("clang++")), "--target=aarch64-linux-android34", "-std=c++20", "-O1", "-g", "-w", "-I",
             str(ROOT / "runtime")]

    def compile_one(source: Path) -> Path:
        obj = WORK / (source.stem + ".o")
        subprocess.run([*flags, "-c", str(source), "-o", str(obj)], check=True)
        return obj

    files = [TEST_DIR / "pad_input_test.cpp", TEST_DIR / "report_fault_stub.cpp",
             *(ROOT / "runtime" / f"{s}.cpp" for s in SOURCES)]
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        objects = list(pool.map(compile_one, files))
    exe = WORK / "pad_input_test"
    # Static, so that it needs no Android files; what the test never reaches (sound, the renderer) is left out.
    subprocess.run([*flags, "-static", "-Wl,--unresolved-symbols=ignore-all", *map(str, objects), "-o", str(exe)], check=True)
    qemu = [] if platform.machine() in ("aarch64", "arm64") else [shutil.which("qemu-aarch64")]
    if qemu == [None]:
        print("pad input: built, NOT RUN (no qemu-aarch64 here)")
        return 3
    return subprocess.run([*qemu, str(exe)], timeout=120).returncode


if __name__ == "__main__":
    raise SystemExit(main())
