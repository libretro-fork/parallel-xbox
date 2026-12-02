# SPDX-License-Identifier: GPL-2.0-or-later
"""Actual QEMUFile/VMState cadence streams and legacy reader compatibility."""

from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
cc = shlex.split(sys.argv[2] if len(sys.argv) > 2 else "cc")
runner = shlex.split(os.environ.get("TITLE_CADENCE_RUNNER", ""))
s = (root / "ui/libretro.c").read_text()
a = s.index("typedef struct LRFrameState")
b = s.index("static void lr_frame_timer_cb", a)
schema = s[a:b]
common = shlex.split(
    os.environ.get(
        "TITLE_CADENCE_CFLAGS",
        "-fsanitize=undefined -fsanitize-undefined-trap-on-error",
    )
)
dry = subprocess.check_output(
    [
        "make",
        "-Bn",
        "CC=" + " ".join(cc),
        *(["ARCH=aarch64"] if "aarch64" in " ".join(cc) else []),
        "dspdmaspans",
    ],
    cwd=root,
    text=True,
)
command = next(
    (
        shlex.split(line)
        for line in dry.splitlines()
        if "test-dsp-dma-spans.c" in line and " -o " in line
    )
)
out = command.index("-o")
flags = [
    p
    for n, p in enumerate(command[len(cc) :], len(cc))
    if p != "-o" and n != out + 1 and (not p.endswith(".c"))
]
flags += [
    "-ffunction-sections",
    "-fdata-sections",
    *common,
    *(["-flto"] if os.name == "nt" else []),
]
old = (root / "libretro/tests/test-dsp-execution-migration.c").read_text()
a = old.index("void json_writer_start_object")
b = old.index("#define CHECK", a)
stubs = old[a:b]
fixture = (
    Path(__file__)
    .with_suffix(".c")
    .read_text()
    .replace("/* SCHEMA */", schema)
    .replace("/* DIAGNOSTICS */", stubs)
)
with tempfile.TemporaryDirectory(prefix="title-cadence-state-") as tmp:
    tmp = Path(tmp)
    test = tmp / "test.c"
    test.write_text(fixture)
    exe = tmp / "test.exe"
    objects = []
    for n, source in enumerate(
        [
            "migration/vmstate.c",
            "migration/vmstate-types.c",
            "migration/qemu-file.c",
            "util/error.c",
            "libretro/glib/gcore.c",
            str(test),
        ]
    ):
        obj = tmp / (str(n) + ".o")
        subprocess.run(
            cc + flags + ["-c", source, "-o", str(obj)],
            cwd=root,
            check=True,
            stdout=subprocess.DEVNULL,
        )
        objects.append(str(obj))
    subprocess.run(
        cc
        + objects
        + [
            "-Wl,--gc-sections",
            *common,
            *(["-flto"] if os.name == "nt" else []),
            "-pthread",
            "-o",
            str(exe),
        ],
        cwd=root,
        check=True,
    )
    subprocess.run(runner + [str(exe)], check=True, cwd=root, timeout=60)
    mutations = {
        "lost-optional-audio-phase": ("VMSTATE_INT32(audio_rem15, LRFrameState),", ""),
        "lost-guest-grid-identity": ("VMSTATE_UINT32(guest_fps, LRFrameState),", ""),
        "stale-optional-presence": (".pre_load = lr_frame_pre_load,", ""),
    }
    for name, (old, new) in mutations.items():
        assert fixture.count(old) == 1, (name, old)
        test.write_text(fixture.replace(old, new))
        obj = tmp / "mutant.o"
        subprocess.run(
            cc + flags + ["-c", str(test), "-o", str(obj)],
            cwd=root,
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        subprocess.run(
            cc
            + objects[:-1]
            + [
                str(obj),
                "-Wl,--gc-sections",
                *common,
                *(["-flto"] if os.name == "nt" else []),
                "-pthread",
                "-o",
                str(exe),
            ],
            cwd=root,
            check=True,
        )
        result = subprocess.run(
            runner + [str(exe)], capture_output=True, cwd=root, timeout=60
        )
        assert result.returncode and b"assert" in result.stderr.lower(), (
            name,
            result.stdout,
            result.stderr,
        )
        print("Negative stream control rejected:", name)
