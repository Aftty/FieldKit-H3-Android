#!/usr/bin/env python3
"""Builds the Metal layer's device-free logic tests and runs them on this PC, on Linux: no phone, GPU or game.
With names: only those tests."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path
import argparse
import os

ROOT = Path(__file__).resolve().parents[2]
TESTS = {
    "compile_governor": ["tests/test_metal_logic/compile_governor_test.cpp",
                         "runtime/graphics/metal/compile_governor.cpp"],
    "bake_skip": ["tests/test_metal_logic/bake_skip_test.cpp"],
    "copy_wait": ["tests/test_metal_logic/copy_wait_test.cpp"],
    "seq_wait": ["tests/test_metal_logic/seq_wait_test.cpp"],
    "draw_trail": ["tests/test_metal_logic/draw_trail_test.cpp"],
    "lost_pipelines": ["tests/test_metal_logic/lost_pipelines_test.cpp"],
    "driver_heap": ["tests/test_metal_logic/driver_heap_test.cpp"],
    "group_rules": ["tests/test_metal_logic/group_rules_test.cpp"],
    "group_size": ["tests/test_metal_logic/group_size_test.cpp"],
    "scene_detail": ["tests/test_metal_logic/scene_detail_test.cpp"],
    "function_index": ["tests/test_metal_logic/function_index_test.cpp"],
    "gpu_addresses": ["tests/test_metal_logic/gpu_addresses_test.cpp"],
    "metal4_tables": ["tests/test_metal_logic/metal4_tables_test.cpp"],
    "open_cmdbufs": ["tests/test_metal_logic/open_cmdbufs_test.cpp"],
    "particles": ["tests/test_metal_logic/particles_test.cpp"],
    "present_fit": ["tests/test_metal_logic/present_fit_test.cpp"],
    "present_pacing": ["tests/test_metal_logic/present_pacing_test.cpp"],
    "pso_wait": ["tests/test_metal_logic/pso_wait_test.cpp"],
    "readback_run": ["tests/test_metal_logic/readback_run_test.cpp"],
    "shader_access": ["tests/test_metal_logic/shader_access_test.cpp"],
    "kernel_images": ["tests/test_metal_logic/kernel_images_test.cpp"],
    "kernel_paths": ["tests/test_metal_logic/kernel_paths_test.cpp", "runtime/graphics/metal/air_layout.cpp"],
    "lanes": ["tests/test_metal_logic/lanes_test.cpp"],
    "compute_run": ["tests/test_metal_logic/compute_run_test.cpp"],
    "event_order": ["tests/test_metal_logic/event_order_test.cpp"],
    "history_check": ["tests/test_metal_logic/history_check_test.cpp"],
    "empty_fragment": ["tests/test_metal_logic/empty_fragment_test.cpp"],
    "pass_facts": ["tests/test_metal_logic/pass_facts_test.cpp"],
    "xfer_ranges": ["tests/test_metal_logic/xfer_ranges_test.cpp"],
    "light_check": ["tests/test_metal_logic/light_check_test.cpp"],
    "output_encoding": ["tests/test_metal_logic/output_encoding_test.cpp"],
    "upload_pitch": ["tests/test_metal_logic/upload_pitch_test.cpp"],
    "scene_rule": ["tests/test_metal_logic/scene_rule_test.cpp"],
    "shared_memory_regions": ["tests/test_metal_logic/shared_memory_regions_test.cpp"],
    "span_index": ["tests/test_metal_logic/span_index_test.cpp"],
    "spirv_undef": ["tests/test_metal_logic/spirv_undef_test.cpp"],
    "split_pass": ["tests/test_metal_logic/split_pass_test.cpp"],
    "varying_link": ["tests/test_metal_logic/varying_link_test.cpp"],
    "turnip_patch": ["tests/test_metal_logic/turnip_patch_test.cpp"],
}
OUT = ROOT / "work" / "metal_logic"

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitize", choices=["address,undefined", "thread"])
    parser.add_argument("names", nargs="*")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    flags = ["-O1", "-fsanitize="+args.sanitize] if args.sanitize else ["-O2"]
    for name in args.names or TESTS:
        if name not in TESTS:
            parser.error("Unknown test "+name)
        print(name, flush=True)
        subprocess.run([os.getenv("CXX", "g++"), "-std=c++20", *flags, "-Wall", "-Wextra", "-g", "-pthread",
                        "-Iruntime", *TESTS[name], "-o", OUT/name], check=True, cwd=ROOT)
        subprocess.run([OUT/name], check=True, cwd=ROOT)

if __name__ == "__main__":
    main()
