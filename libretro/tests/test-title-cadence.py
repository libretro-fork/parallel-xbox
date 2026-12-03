# SPDX-License-Identifier: GPL-2.0-or-later
"""Production frontend negotiation, frame/vblank clock, audio and state phases."""

from pathlib import Path
import os, re, shlex, subprocess, sys, tempfile

root = Path(sys.argv[1]).resolve()
source = (root / "ui/libretro.c").read_text()


def fn(name):
    m = re.search(
        r"^(?:RETRO_API |static )?(?:unsigned|void|bool|int|int64_t) "
        + name
        + r"\([^;{]*\)\s*\{",
        source,
        re.M,
    )
    assert m, name
    end = source.index("{", m.start()) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[m.start() : end]


a = source.index("/* The option/patch owner supplies")
b = source.index("static const VMStateDescription vmstate_lr_frame_cadence", a)
globals = source[a:b]
functions = "\n".join(
    fn(n)
    for n in (
        "retro_get_system_av_info",
        "lr_update_cadence",
        "libretro_doa3_cancel_checkpoint",
        "lr_doa3_publish_cadence",
        "lr_doa3_choose_guest",
        "lr_doa3_prepare_checkpoint",
        "lr_doa3_consume_checkpoint",
        "lr_run_frame",
        "lr_audio_frames_this_run",
        "lr_advance_service_clock",
    )
)
fixture = (
    Path(__file__)
    .with_suffix(".c")
    .read_text()
    .replace("/* GLOBALS */", globals)
    .replace("/* FUNCTIONS */", functions)
)
cc = shlex.split(sys.argv[2] if len(sys.argv) > 2 else "cc")
runner = shlex.split(os.environ.get("TITLE_CADENCE_RUNNER", ""))
flags = shlex.split(
    os.environ.get(
        "TITLE_CADENCE_CFLAGS",
        "-fsanitize=undefined -fsanitize-undefined-trap-on-error",
    )
)
with tempfile.TemporaryDirectory(prefix="title-cadence-") as tmp:
    tmp = Path(tmp)
    (tmp / "test.c").write_text(fixture)
    exe = tmp / "test.exe"
    compile_command = cc + [
        "-I",
        str(root),
        "-std=gnu11",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-unused-parameter",
        *flags,
        str(tmp / "test.c"),
        "-o",
        str(exe),
    ]
    subprocess.run(compile_command, check=True)
    result = subprocess.run(
        runner + [str(exe)], capture_output=True, timeout=60, cwd=root
    )
    sys.stdout.buffer.write(result.stdout)
    sys.stderr.buffer.write(result.stderr)
    result.check_returncode()
    mutations = {
        "native-frame-budget": (
            "lr_cadence_step_ns(run_fps, &lr_frame_rem)",
            "lr_cadence_step_ns(0, &lr_frame_rem)",
        ),
        "native-audio-budget": (
            "lr_cadence_step_audio(libretro_doa3_accepted_fps(), &lr_audio_rem)",
            "lr_cadence_step_audio(0, &lr_audio_rem)",
        ),
        "native-service-clock": (
            "lr_cadence_step_ns(libretro_doa3_accepted_fps(), &remainder)",
            "lr_cadence_step_ns(0, &remainder)",
        ),
        "refused-guest-speedup": ("requested == accepted ? requested : 0", "requested"),
        "vblank-at-callback-end": (
            "MIN(target, lr_vblank_next_vt) - now",
            "target - now",
        ),
    }
    for name, (old, new) in mutations.items():
        assert fixture.count(old) == 1, (name, old)
        (tmp / "test.c").write_text(fixture.replace(old, new))
        subprocess.run(compile_command, check=True)
        result = subprocess.run(
            runner + [str(exe)], capture_output=True, timeout=60, cwd=root
        )
        assert result.returncode and b"assert" in result.stderr.lower(), (
            name,
            result.stdout,
            result.stderr,
        )
        print("Negative control rejected:", name)
