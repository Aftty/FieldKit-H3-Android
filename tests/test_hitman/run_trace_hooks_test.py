#!/usr/bin/env python3
"""The runtime's own loader, dlopen / dlsym and version check with the startup trace on, on this PC.

    python3 tests/test_hitman/run_trace_hooks_test.py

Makes two small Mach-O programs (macOS and Mac Catalyst) with the NDK's clang and lld, and loads them without
running them. Needs the Android SDK and NDK (tools/toolchain.py) and qemu-aarch64 (Ubuntu: qemu-user), since the
runtime is arm64 only; no phone and no game. The test is a static program, so it needs no Android files. Without qemu it
is built and not run, and the exit code is 3.
"""

from __future__ import annotations

import platform
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TEST_DIR = Path(__file__).resolve().parent
WORK = ROOT / "work" / "trace_hooks_test"
sys.path.insert(0, str(ROOT / "tools"))
import toolchain  # noqa: E402

GUEST = """extern int gone(void);
__attribute__((visibility("default"))) int here(void) { return 7; }
int main(void) { return GONE; }
"""
# Only names: nothing is ever taken from it.
UIKIT = """--- !tapi-tbd
tbd-version: 4
targets: [ arm64-maccatalyst ]
install-name: '/System/iOSSupport/System/Library/Frameworks/UIKit.framework/Versions/A/UIKit'
exports:
  - targets: [ arm64-maccatalyst ]
    symbols: [ _UIApplicationMain ]
...
"""


def run(*cmd: object) -> None:
    subprocess.run([str(c) for c in cmd], check=True)


def main() -> int:
    tc = toolchain.find()
    WORK.mkdir(parents=True, exist_ok=True)
    clang = [tc.ndk_tool("clang"), "-O1", "-nostdlibinc", "-c"]
    src, uikit = WORK / "guest.c", WORK / "UIKit.tbd"
    src.write_text(GUEST, encoding="utf-8")
    uikit.write_text(UIKIT, encoding="utf-8")
    link = [tc.ndk_tool("lld"), "-flavor", "darwin", "-arch", "arm64", "-undefined", "dynamic_lookup"]
    mac = [*link, "-platform_version", "macos", "14.0", "15.0"]
    cat = [*link, "-platform_version", "mac-catalyst", "17.0", "18.0"]
    run(*clang, "--target=arm64-apple-macos14", "-DGONE=0", src, "-o", WORK / "mac.o")
    run(*mac, "-e", "_main", "-o", WORK / "guest_mac", WORK / "mac.o")
    run(*clang, "--target=arm64-apple-ios17.0-macabi", "-DGONE=gone()", src, "-o", WORK / "cat.o")
    run(*clang, "--target=arm64-apple-ios17.0-macabi", "-Dhere=gone", "-Dmain=other", "-DGONE=0", src, "-o", WORK / "gone.o")
    gone = WORK / "libgone.dylib"
    run(*cat, "-dylib", "-install_name", "@rpath/libgone.dylib", "-o", gone, WORK / "gone.o")
    run(*cat, "-e", "_main", "-o", WORK / "guest_catalyst", WORK / "cat.o", gone, "-needed_library", uikit)
    gone.unlink()

    rt, exe = ROOT / "runtime", WORK / "trace_hooks_test"
    run(tc.ndk_tool("clang++"), "--target=aarch64-linux-android34", "-std=c++20", "-O1", "-g", "-w", "-static",
        "-Wl,--unresolved-symbols=ignore-all", "-I", rt, TEST_DIR / "trace_hooks_test.cpp",
        rt / "core" / "startup_trace.cpp", rt / "core" / "trampoline_pool.cpp",
        rt / "core" / "device_info.cpp", rt / "darwin" / "darwin_sysctl_env.cpp",
        *(rt / "loader" / f"{n}.cpp" for n in ("macho_parser", "symbol_resolver", "tls_manager", "macho_mapper",
                                               "macho_unwind", "dyld_compat")),
        rt / "game" / "game_profile.cpp", rt / "profiles" / "hitman" / "hitman_profile.cpp", "-o", exe)
    qemu = [] if platform.machine() in ("aarch64", "arm64") else [shutil.which("qemu-aarch64")]
    if qemu == [None]:
        print("trace hooks: built, NOT RUN (no qemu-aarch64 here)")
        return 3
    return subprocess.run([str(c) for c in (*qemu, exe, WORK / "guest_catalyst", WORK / "guest_mac")]).returncode


if __name__ == "__main__":
    raise SystemExit(main())
