#!/usr/bin/env python3
"""Build the ARM64 FieldKit runtime, Vulkan hook and Steam host from source."""
from __future__ import annotations

import argparse
import concurrent.futures
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_load  # noqa: E402
import toolchain  # noqa: E402
ROOT = Path(__file__).resolve().parents[1]
APP_DIR = ROOT / "android-app"
WORK = ROOT / "work" / "apk_build"
# source, headers or flags changed are compiled again.
OBJ_CACHE = ROOT / "work" / "obj_cache"
# Unstripped libraries of every build, for turning crash-log addresses into file:line:
#   llvm-addr2line -Cfie work/symbols/<version>/libmachlator.so 0x<offset from "libmachlator.so+0x...">
SYMBOLS_DIR = ROOT / "work" / "symbols"

TARGET = "--target=aarch64-linux-android34"
# CPU baseline of every native library (docs/runtime-audit.md, 3.8; android-app/CMakeLists.txt has the same flag). The
# NDK default is plain ARMv8.0, where each std::atomic read-modify-write / compare-exchange is a call into an outline
# helper (__aarch64_ldadd8_acq_rel, __aarch64_cas8_acq ...) that checks for LSE at run time. The game binary itself needs
# ARMv8.5, so every phone that can run it has LSE (v8.1) and RCpc (LDAPR): with them the compiler puts ldadd / cas /
# swp / ldapr inline. Covers C, C++ and the inline / top-level asm (same integrated assembler; it only accepts more).
ARCH_FLAGS = ["-march=armv8.2-a+lse+rcpc"]
CMAKE_LISTS = APP_DIR / "CMakeLists.txt"
RES_DIR = APP_DIR / "src" / "main" / "res"
# The calls of libmachlator.so that pass the heap check first (runtime/core/heap_guard.cpp, off unless the launcher's
# switch MACHLATOR_HEAP_GUARD=1 turns it on); the same list as in android-app/CMakeLists.txt.
HEAP_GUARD_WRAP = ("malloc", "calloc", "realloc", "free", "posix_memalign", "malloc_usable_size", "getline")

# Set by configure_toolchain() from tools/toolchain.py (found on this machine or downloaded into .deps/).
TC: toolchain.Toolchain
CLANGXX = LLVM_STRIP = KOTLINC = KOTLIN_STDLIB = AAPT2 = D8 = ZIPALIGN = APKSIGNER = ADB = KEYTOOL = PLATFORM_JAR = \
    Path()


def configure_toolchain(tc: toolchain.Toolchain) -> None:
    global TC, CLANGXX, LLVM_STRIP, KOTLINC, KOTLIN_STDLIB, AAPT2, D8, ZIPALIGN, APKSIGNER, ADB, KEYTOOL, PLATFORM_JAR
    TC = tc
    # The compiler binary itself with --target (not the aarch64-...-clang++.cmd wrapper): arguments reach it unchanged.
    CLANGXX = tc.ndk_tool("clang++")
    LLVM_STRIP = tc.ndk_tool("llvm-strip")
    KOTLINC = tc.kotlinc
    KOTLIN_STDLIB = tc.kotlin_stdlib
    AAPT2 = tc.aapt2
    D8 = tc.d8
    ZIPALIGN = tc.zipalign
    APKSIGNER = tc.apksigner
    ADB = tc.adb
    KEYTOOL = tc.keytool
    PLATFORM_JAR = tc.platform_jar


MANIFEST = APP_DIR / "src" / "main" / "AndroidManifest.xml"
def run(cmd: list[str | Path], env: dict[str, str] | None = None) -> subprocess.CompletedProcess:
    if env is None and globals().get("TC") is not None:
        env = TC.env()  # JAVA_HOME for the .bat / shell wrappers of d8, apksigner and kotlinc
    if env is not None:
        env = dict(env)
        env.setdefault("JAVA_OPTS", host_load.JAVA_OPTS)  # kotlinc / d8 / apksigner: capped heap (host_load)
    str_cmd = [str(c) for c in cmd]
    host_load.wait_for_ram(Path(str_cmd[0]).name)
    print(">>", " ".join(str_cmd))
    return subprocess.run(str_cmd, check=True, env=env)


def translator_id() -> str:
    """16 hex digits: SHA-256 of the AIR -> SPIR-V translator sources (runtime/graphics/metal, everything but the
    metal_runtime* files), line endings normalised. The shader cache keeps it and empties itself when it changes."""
    import hashlib
    h = hashlib.sha256()
    metal = ROOT / "runtime" / "graphics" / "metal"
    for p in sorted(metal.iterdir()):
        if p.is_file() and p.suffix in (".cpp", ".hpp", ".inl", ".h") and not p.name.startswith("metal_runtime"):
            h.update(p.name.encode())
            h.update(p.read_bytes().replace(b"\r\n", b"\n"))
    return h.hexdigest()[:16]


def cmake_sources(target: str, command: str = "add_library", keyword: str = "SHARED") -> list[Path]:
    """Sources of add_library(<target> SHARED ...) in android-app/CMakeLists.txt: the one list of what is built.

    With command="target_sources", keyword="PRIVATE": the sources target_sources(<target> PRIVATE ...) adds (the game
    profiles of the machlator library).
    """
    text = CMAKE_LISTS.read_text(encoding="utf-8")
    m = re.search(re.escape(command) + r"\(\s*" + re.escape(target) + r"\s+" + keyword + r"\b(.*?)\)", text, re.S)
    if not m:
        raise SystemExit(f"{command}({target} {keyword} ...) not found in {CMAKE_LISTS}")
    out: list[Path] = []
    for tok in re.findall(r'"([^"]+)"|(\S+)', m.group(1)):
        entry = tok[0] or tok[1]
        if entry.startswith("#"):
            continue
        if entry.startswith("${RUNTIME_DIR}/"):
            path = ROOT / "runtime" / entry[len("${RUNTIME_DIR}/"):]
        else:
            path = APP_DIR / entry
        if not path.is_file():
            raise SystemExit(f"{CMAKE_LISTS}: source of {target} not found: {path}")
        out.append(path)
    if not out:
        raise SystemExit(f"{CMAKE_LISTS}: {command}({target}) lists no sources")
    return out


def dep_files(dep_path: Path) -> list[Path] | None:
    """Prerequisites from a compiler -MMD file (None when it cannot be read: the unit is then rebuilt)."""
    try:
        text = dep_path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None
    text = text.replace("\\\r\n", " ").replace("\\\n", " ")
    sep = text.find(": ")
    if sep < 0:
        return None
    deps = [d.replace("\\ ", " ") for d in re.split(r"(?<!\\)\s+", text[sep + 2:].strip()) if d]
    return [Path(d) for d in deps]


def compile_units(sources: list[Path], flags: list[str], per_file: dict[str, list[str]], tag: str) -> list[Path]:
    """Compiles what changed (source, any header it includes, or its command line), in parallel. Returns the objects."""
    obj_dir = OBJ_CACHE / tag
    obj_dir.mkdir(parents=True, exist_ok=True)
    jobs = []
    objs: list[Path] = []
    for src in sources:
        stem = f"{src.stem}_{hashlib.sha1(str(src).encode()).hexdigest()[:8]}"
        obj, dep, cmd_file = obj_dir / f"{stem}.o", obj_dir / f"{stem}.d", obj_dir / f"{stem}.cmd"
        cmd = [str(CLANGXX), TARGET, *flags, *per_file.get(src.name, []), "-c", str(src), "-o", str(obj),
               "-MMD", "-MF", str(dep)]
        objs.append(obj)
        fresh = obj.is_file() and cmd_file.is_file() and cmd_file.read_text(encoding="utf-8") == "\n".join(cmd)
        if fresh:
            deps = dep_files(dep)
            obj_time = obj.stat().st_mtime
            fresh = deps is not None and all(d.is_file() and d.stat().st_mtime <= obj_time for d in deps)
        if not fresh:
            jobs.append((src, cmd, cmd_file, obj))
    print(f">> {tag}: {len(sources) - len(jobs)} of {len(sources)} objects up to date, compiling {len(jobs)}")

    def compile_one(job):
        src, cmd, cmd_file, obj = job
        t0 = time.monotonic()
        if obj.exists():
            obj.unlink()
        host_load.wait_for_ram(f"compiling {src.name}", 1536)
        res = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if res.returncode == 0:
            cmd_file.write_text("\n".join(cmd), encoding="utf-8")
        return src, res, time.monotonic() - t0

    failed = False
    with concurrent.futures.ThreadPoolExecutor(max_workers=host_load.worker_count()) as pool:
        for src, res, secs in pool.map(compile_one, jobs):
            print(f">> compiled {src.relative_to(ROOT)} ({secs:.0f} s)")
            output = (res.stdout + res.stderr).strip()
            if output:
                print(output)
            failed = failed or res.returncode != 0
    if failed:
        raise SystemExit("compilation failed")
    return objs


def link_and_strip(objs: list[Path], link_flags: list[str], name: str, version_name: str, out: Path) -> None:
    """Links work/symbols/<version>/<name> (with debug line tables) and writes the stripped copy to `out`."""
    sym_dir = SYMBOLS_DIR / version_name
    sym_dir.mkdir(parents=True, exist_ok=True)
    unstripped = sym_dir / name
    # NDK r26 defaults to 4 KiB PT_LOAD alignment. ZIP alignment alone cannot change it.
    run([CLANGXX, TARGET, "-shared", "-Wl,-z,max-page-size=16384,-z,common-page-size=16384",
         *[str(o) for o in objs], *link_flags, "-o", unstripped])
    run([LLVM_STRIP, "--strip-unneeded", "-o", out, unstripped])
    print(f">> {name}: {out.stat().st_size} bytes in the APK, symbols in {unstripped}")


def build_fsr4lite(out: Path, version_name: str) -> None:
    """Compiles and links libmlr_fsr4lite.so from the add_library(mlr_fsr4lite ...) list of android-app/CMakeLists.txt."""
    folder = ROOT / "runtime" / "third_party" / "fsr4lite"
    # The data files are in the objects through .incbin, which the compiler's dependency list does not name: their hash
    # in the command line does.
    data = hashlib.sha256(b"".join(p.read_bytes() for p in sorted((folder / "data").iterdir()))).hexdigest()[:16]
    objs = compile_units(cmake_sources("mlr_fsr4lite"), [
        "-x", "c", "-std=gnu11", "-O2", *ARCH_FLAGS, "-fPIC", "-fvisibility=hidden", "-w", "-DNDEBUG",
        "-gline-tables-only", "-fno-omit-frame-pointer", f"-DMLR_FSR4LITE_DATA=0x{data}ULL", f"-I{folder}",
    ], {}, "mlr_fsr4lite")
    link_and_strip(objs, ["-nostdlib++", "-landroid", "-ldl", "-llog", "-lm", "-Wl,--no-undefined"], "libmlr_fsr4lite.so",
                   version_name, out)


def build_sqlite(out: Path, version_name: str) -> None:
    """Compiles and links libmlr_sqlite3.so from the add_library(mlr_sqlite3 ...) list of android-app/CMakeLists.txt."""
    folder = ROOT / "runtime" / "third_party" / "sqlite3"
    # Default visibility: the runtime finds the sqlite3_* functions with dlsym.
    objs = compile_units(cmake_sources("mlr_sqlite3"), [
        "-x", "c", "-std=gnu11", "-O2", *ARCH_FLAGS, "-fPIC", "-w", "-DNDEBUG", "-gline-tables-only",
        "-include", str(folder / "mlr_sqlite_config.h"),
    ], {}, "mlr_sqlite3")
    link_and_strip(objs, ["-nostdlib++", "-ldl", "-llog", "-lm", "-Wl,--no-undefined"], "libmlr_sqlite3.so", version_name,
                   out)



def build_korean_converter(offline: bool) -> None:
    """Build the offline converter as an executable PIE extracted by Android's package manager."""
    target = "aarch64-linux-android"
    folder = WORK / "converter"
    linker = Path(CLANGXX).with_name("aarch64-linux-android31-clang")
    env = TC.env()
    env.update(CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER=str(linker),
               CC_aarch64_linux_android=str(linker),
               AR_aarch64_linux_android=str(Path(CLANGXX).with_name("llvm-ar")),
               CARGO_TARGET_AARCH64_LINUX_ANDROID_RUSTFLAGS="-C link-arg=-Wl,-z,max-page-size=16384,-z,common-page-size=16384")
    run(["cargo", "build", "--locked", "--release", "--target", target, "--target-dir", folder,
         "--manifest-path", ROOT / "pc/korean/Cargo.toml", *(["--offline"] if offline else [])], env=env)
    run([LLVM_STRIP, "--strip-unneeded", "-o", WORK / "lib/arm64-v8a/libfieldkitko.so",
         folder / target / "release/fieldkit-ko"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-download", action="store_true")
    parser.add_argument("--accept-licenses", action="store_true")
    parser.add_argument("--clean", action="store_true")
    args = parser.parse_args()
    version_name = re.search(r'android:versionName="([^"]+)"', MANIFEST.read_text()).group(1)
    configure_toolchain(toolchain.ensure(download_missing=not args.no_download, accept_licenses=args.accept_licenses))

    if WORK.exists():
        shutil.rmtree(WORK)
    if args.clean and OBJ_CACHE.exists():
        shutil.rmtree(OBJ_CACHE)
    (WORK / "dex").mkdir(parents=True)
    (WORK / "lib" / "arm64-v8a").mkdir(parents=True)
    (WORK / "assets" / "licenses").mkdir(parents=True)

    build_korean_converter(args.no_download)
    # 1. Build libmachlator.so (arm64-v8a). The source list is android-app/CMakeLists.txt (add_library(machlator ...)):
    # a file added there is built here too, so the two build descriptions cannot drift apart.
    common_flags = [
        "-std=c++20",
        "-O2",
        *ARCH_FLAGS,  # LSE atomics inline (see ARCH_FLAGS); libmlr_vkhook.so shares these flags
        "-Wall",
        "-Wextra",
        # Vulkan structures are written the usual way, VkFoo x{VK_STRUCTURE_TYPE_FOO}: the type first, every other
        # field zero. -Wextra reports each one (about 380), which buried the warnings worth reading.
        "-Wno-missing-field-initializers",
        "-fPIC",
        # Line tables only: enough for llvm-addr2line on a crash address, cheap to produce, stripped from the APK.
        "-gline-tables-only",
        # The crash handler and the frame-stall sampler walk frame-pointer chains.
        "-fno-omit-frame-pointer",
        # Lock discipline checked at build time (runtime/core/thread_annotations.hpp): accesses to variables marked
        # MLR_GUARDED_BY without their mutex are warnings. The define teaches the analysis libc++'s mutex types.
        "-Wthread-safety",
        "-D_LIBCPP_ENABLE_THREAD_SAFETY_ANNOTATIONS",
        # Release build, like CMake's Release type. The runtime itself has no assert(); this covers
        # headers that use one (checked 2026-11-28, docs/optimization-audit-7.md, 4.2).
        "-DNDEBUG",
        f"-I{ROOT / 'runtime'}",
    ]
    so_out = WORK / "lib" / "arm64-v8a" / "libmachlator.so"
    core_sources = cmake_sources("machlator")
    profile_sources = cmake_sources("machlator", "target_sources", "PRIVATE")
    objs = compile_units(
        core_sources + profile_sources,
        common_flags + [
            # Nothing interposes the runtime's exported symbols (the guest binds through SymbolResolver), so calls
            # between them may be direct and inlined. No (Thin)LTO: the objc_msgSend asm references symbols by name.
            "-fno-semantic-interposition",
        ],
        # The version string changes with every build: only the file that prints it sees it, the rest stays cached.
        # The translator id (hash of the AIR -> SPIR-V sources) goes to metal_shaders.cpp only: a changed translator
        # empties the shader / pipeline cache by itself (0.1.78), no kShaderCacheVersion bump or "clear cache" needed.
        {"game_runner.cpp": [f"-DMLR_BUILD_VERSION_RAW={version_name}"],
         "metal_shaders.cpp": [f"-DMLR_TRANSLATOR_ID=0x{translator_id()}ULL"]},
        "machlator",
    )
    link_and_strip(
        objs,
        [
            "-static-libstdc++",
            "-landroid",
            # No -lvulkan: Vulkan entry points come from a run-time chosen loader (vk_dispatch.hpp).
            "-ldl",
            "-laaudio",
            "-lmediandk",
            "-llog",
            # A source missing from the list must fail the link, not dlopen on the phone (0.1.26).
            "-Wl,--no-undefined",
            *[f"-Wl,--wrap={f}" for f in HEAP_GUARD_WRAP],
        ],
        "libmachlator.so",
        version_name,
        so_out,
    )
    build_fsr4lite(WORK / "lib" / "arm64-v8a" / "libmlr_fsr4lite.so", version_name)
    build_sqlite(WORK / "lib" / "arm64-v8a" / "libmlr_sqlite3.so", version_name)
    # (libmlr_fsr4lite.so, FSR 4 Lite, was built above: like 1c a library of its own, opened when the player chose it.)
    # 1b. libmlr_vkhook.so: custom Vulkan driver hook (vk_driver_hook.cpp). Linked -z global so that
    # the private libvulkan copy binds android_load_sphal_library / android_dlopen_ext to it; no libc++.
    hook_out = WORK / "lib" / "arm64-v8a" / "libmlr_vkhook.so"
    hook_objs = compile_units(
        cmake_sources("mlr_vkhook"),
        common_flags + [
            "-fno-exceptions",
            "-fno-rtti",
            # Only the explicitly visibility("default") hooks are exported into the -z global scope.
            "-fvisibility=hidden",
            "-fvisibility-inlines-hidden",
        ],
        {},
        "mlr_vkhook",
    )
    link_and_strip(
        hook_objs,
        ["-nostdlib++", "-ldl", "-llog", "-Wl,-z,global", "-Wl,--no-undefined"],
        "libmlr_vkhook.so",
        version_name,
        hook_out,
    )

    # 1d. libmlr_steamhost.so: the Steam host of the ":steam" process (android-app/src/main/cpp/steam_host/). It loads
    # Valve's libsteamclient.so, which the player downloads in the launcher; nothing of Valve's is in the APK.
    steam_objs = compile_units(cmake_sources("mlr_steamhost"), common_flags + ["-fvisibility=hidden"], {}, "mlr_steamhost")
    link_and_strip(steam_objs, ["-static-libstdc++", "-ldl", "-llog", "-Wl,--no-undefined"], "libmlr_steamhost.so",
                   version_name, WORK / "lib" / "arm64-v8a" / "libmlr_steamhost.so")


    print(f"Built FieldKit H3 {version_name} with {len(profile_sources)} profile source.")

if __name__ == "__main__":
    main()
