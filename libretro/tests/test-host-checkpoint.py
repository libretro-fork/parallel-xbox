#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise production host checkpoints, debugger coexistence and node lifetime."""
from pathlib import Path
import os, shlex, subprocess, tempfile
r = Path(__file__).resolve().parents[2]
def fn(file, signature):
    s = (r / file).read_text(encoding="utf8")
    a = s.index(signature); end = s.index("{", a) + 1; depth = 1
    while depth:
        depth += (s[end] == "{") - (s[end] == "}"); end += 1
    return s[a:end]
parts = [fn("cpu-common.c", signature) for signature in (
    "static void breakpoint_inserted(void)",
    "int cpu_breakpoint_insert(", "void cpu_breakpoint_insert_host(",
    "void cpu_breakpoint_remove_by_ref(", "void cpu_breakpoint_remove_all(")]
parts.append(fn("accel/tcg/cpu-exec.c", "static bool check_for_breakpoints_slow("))
header = (r / "include/hw/core/cpu.h").read_text(encoding="utf8")
flags = "\n".join(line for line in header.splitlines() if line.startswith("#define BP_"))
node = (r / "include/exec/breakpoint.h").read_text(encoding="utf8")
node = node[node.index("typedef struct CPUBreakpoint {"):node.index("} CPUBreakpoint;") + len("} CPUBreakpoint;")]
code = Path(__file__).with_suffix(".c").read_text().replace("/* FLAGS */", flags).replace("/* NODE */", node).replace("/* PRODUCTION */", "\n".join(parts))
with tempfile.TemporaryDirectory(prefix="host-checkpoint-") as temporary:
    p = Path(temporary); exe = p / ("test.exe" if os.name == "nt" else "test")
    command = shlex.split(os.environ.get("CC", "cc")) + ["-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-I" + str(r / "include"), "-I" + str(r / "libretro-common/include")]
    command += shlex.split(os.environ.get("CFLAGS", ""))
    for name, body in [("positive", code), ("debug-injected", code.replace("cpu->exception_index = EXCP_INTERRUPT;", "cpu->exception_index = EXCP_DEBUG;", 1)), ("static-freed", code.replace("bp->flags = 0;", "g_free(bp);", 1)), ("jumps-kept", code.replace("        xd_ret_cache_purge();", "", 1))]:
        source = p / (name + ".c"); source.write_text(body)
        subprocess.run(command + [str(source), "-o", str(exe)], check=True)
        result = subprocess.run(shlex.split(os.environ.get("CHECKPOINT_RUNNER", "")) + [str(exe)], capture_output=True, text=True)
        if name == "positive":
            assert result.returncode == 0, result.stderr
            print(result.stdout.strip())
        else:
            assert result.returncode != 0, name + " was not rejected"
            print("Rejected negative control:", name)
