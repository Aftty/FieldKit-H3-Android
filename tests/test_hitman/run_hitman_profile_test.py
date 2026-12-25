#!/usr/bin/env python3
"""Test of HITMAN's profile (runtime/profiles/hitman) and the startup trace on this PC, without the game or a phone.

    python3 tests/test_hitman/run_hitman_profile_test.py

Uses $CXX, zig c++, clang++ or g++. Also checks the app's source list, the texts other tools look for and that no line
of the trace can be longer than its reader takes.
"""

from __future__ import annotations

import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORK = ROOT / "work" / "hitman_profile_test"


def compiler() -> list[str]:
    if os.environ.get("CXX"):
        return shlex.split(os.environ["CXX"])
    for name, args in (("zig", ["c++"]), ("clang++", []), ("g++", [])):
        if found := shutil.which(name):
            return [found, *args]
    raise SystemExit("no C++ compiler found (CXX, zig, clang++, g++)")


# The texts a reader looks for (tools and launcher of the app's side): they stay as they are.
LITERALS = ("dk.ioi.ios.hitman", "FKH3 stage=profile status=ok id=hitman", "FKH3 stage=image status=mapped",
            "FKH3 stage=metadata status=ok")
# What one value of a line takes at most, for the length check: MiB and counts of a long run, short words.
WIDTHS = {"%llu": 8, "%zu": 8, "%u": 8, "%d": 6, "%x": 8, "%lld": 8, "%.0f": 6, "%.1f": 6}
# The words of one line whose lengths are known, instead of 24 for each %s.
WORDS = {"check=shader_fallback ": {"kind": 5, "hash": 12, "used": 7, "source": 11, "class": 24, "what": 48}}
MAX_TEXT = 256  # startup_trace.hpp, kMaxText


def format_strings(text: str) -> list[str]:
    """The format strings of all trace::line calls and of the texts made for trace::periodic, adjacent literals joined."""
    out = []
    for m in re.finditer(r'trace::line\(|snprintf\(text, sizeof\(text\), (?="stage=)', text):
        lit = re.search(r'((?:"(?:[^"\\]|\\.)*"\s*)+)', text[m.end():])
        if lit:
            out.append("".join(re.findall(r'"((?:[^"\\]|\\.)*)"', lit.group(1))))
    return out


def check_lines() -> None:
    """No line may be cut, its last fields would be lost without a word; and none may name a field twice, the launcher's
    reader drops such a line."""
    seen = 0
    runtime = ROOT / "runtime"
    for source in sorted(p for p in runtime.rglob("*") if p.suffix in (".cpp", ".inl", ".hpp")):
        text = source.read_text(encoding="utf-8")
        if "trace::line(" not in text:
            continue
        name = source.relative_to(runtime).as_posix()
        for fmt in format_strings(text):
            seen += 1
            if not fmt.startswith("stage="):
                raise SystemExit(f"{name}: a line must start with stage=: {fmt}")
            fields = [part.partition("=")[0] for part in fmt.split(" ")]
            if len(set(fields)) != len(fields) or any("=" not in part for part in fmt.split(" ")):
                raise SystemExit(f"{name}: every part of a line is one key=value, each key once: {fmt}")
            if re.search(r"\b(reason|driver|at|text)=%s", fmt):  # a text of its own, cut by token()
                continue
            known = next((w for part, w in WORDS.items() if part in fmt), {})
            fmt = re.sub(r"(\w+)=%s", lambda m: f"{m[1]}={'x' * known[m[1]]}" if m[1] in known else m[0], fmt)
            length = len(re.sub(r"%(?:\.\d)?[a-z]+", lambda m: "x" * WIDTHS.get(m.group(0), 24), fmt))
            if length > MAX_TEXT:
                raise SystemExit(f"{name}: up to {length} characters, {MAX_TEXT} fit: {fmt}")
    if seen < 50:
        raise SystemExit(f"only {seen} lines found: the check does not read the sources any more")


def build_and_run(name: str, sources: list[Path]) -> int:
    exe = WORK / (name + (".exe" if sys.platform == "win32" else ""))
    subprocess.run([*compiler(), "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Wno-missing-field-initializers",
                    *shlex.split(os.environ.get("CXXFLAGS", "")), "-I", str(ROOT / "runtime"), *map(str, sources),
                    "-pthread", "-o", str(exe)], check=True)
    return subprocess.run([str(exe)]).returncode


def main() -> int:
    cmake = (ROOT / "android-app" / "CMakeLists.txt").read_text(encoding="utf-8")
    for source in ("profiles/hitman/hitman_profile.cpp", "core/startup_trace.cpp", "game/startup_watch.cpp",
                   "graphics/vulkan/device_report.cpp"):
        if cmake.count('"${RUNTIME_DIR}/' + source + '"') != 1:
            raise SystemExit(f"android-app/CMakeLists.txt must list {source} exactly once")
    runtime, here = ROOT / "runtime", Path(__file__).resolve().parent
    profile = (runtime / "profiles" / "hitman" / "hitman_profile.cpp").read_text(encoding="utf-8")
    for text in LITERALS:
        if f'"{text}' not in profile:
            raise SystemExit(f"hitman_profile.cpp must keep the text {text!r}")
    check_lines()
    WORK.mkdir(parents=True, exist_ok=True)
    trace = runtime / "core" / "startup_trace.cpp"
    failed = build_and_run("trace", [here / "startup_trace_test.cpp", trace])
    failed |= build_and_run("native_logic", [here / "native_logic_test.cpp", trace])
    failed |= build_and_run("perf", [here / "perf_test.cpp", trace])
    failed |= build_and_run("profile", [here / "hitman_profile_test.cpp", trace, runtime / "game" / "game_profile.cpp",
                                        runtime / "profiles" / "hitman" / "hitman_profile.cpp"])
    return failed


if __name__ == "__main__":
    raise SystemExit(main())
