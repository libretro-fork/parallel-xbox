#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build an emulator-only observation ROM; never flash it on a console."""
import argparse
import csv
import os
import platform
from pathlib import Path
import shutil
import subprocess
import struct
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new or empty scratch directory")
    parser.add_argument("--assembler", default="nasm", help="nasm or yasm")
    parser.add_argument("--cross-prefix", default=os.environ.get("GUEST_CROSS_PREFIX",
                        "x86_64-linux-gnu-" if platform.machine().lower() in ("aarch64", "arm64") else ""),
                        help="x86 guest-ROM compiler/binutils prefix; independent of the host core compiler")
    parser.add_argument("--gather-boundary", choices=("before","after"), help="flat mixed G8B8 coordinates near a texel boundary")
    parser.add_argument("--color", action="store_true", help="test all signed color-channel combinations")
    parser.add_argument("--mixed", action="store_true", help="test mixed filters at varying footprints")
    parser.add_argument("--luminance-profile", choices=("scale_bias", "negative_scale", "overbright"),
                        help="test non-neutral bump luminance with every channel-sign mask")
    parser.add_argument("--mip-filter", type=int, choices=(3, 4, 5, 6),
                        help="test a three-level swizzled G8B8 mip chain")
    parser.add_argument("--mip-mixed", action="store_true",
                        help="use the opposite magnification filter with --mip-filter")
    parser.add_argument("--mip-clamp", action="store_true",
                        help="test clamp-to-edge on both axes with --mip-filter")
    parser.add_argument("--mip-clamp-axis", choices=("u", "v"),
                        help="clamp only this axis and wrap the other with --mip-filter")
    parser.add_argument("--mip-address-u", choices=("wrap", "edge", "mirror", "border"))
    parser.add_argument("--mip-address-v", choices=("wrap", "edge", "mirror", "border"))
    parser.add_argument("--base-only", action="store_true",
                        help="program guest maximum mip zero with --mip-filter")
    parser.add_argument("--single-level", action="store_true",
                        help="declare one swizzled mip while retaining a mip-filter request")
    parser.add_argument("--linear-level", action="store_true",
                        help="use a 4x4 linear G8B8 image with --single-level")
    parser.add_argument("--native-convolution-q", type=float, choices=(0.5,1,2), help="projective Gaussian filter probe with native RGBA8")
    parser.add_argument("--native-color", nargs="?", choices=("rgba8", "rgb565"), const="rgba8",
                        help="RGBA8 native sampler colors with --mixed or --color")
    parser.add_argument("--native-depth-float-grid", action="store_true",
                        help="distinct rows and columns for F16 quad validation")
    parser.add_argument("--native-depth-float-shift", type=int, choices=(-2,0,2), default=0,
                        help="wrap the F16 footprint by a whole 2-texel period")
    parser.add_argument("--native-depth-float", action="store_true")
    parser.add_argument("--native-depth-float-reference", type=float, default=1.0)
    parser.add_argument("--native-depth-float-constant", action="store_true")
    parser.add_argument("--native-depth-float-alias-ramp", action="store_true",
                        help="clear distinct native F16 depth columns")
    parser.add_argument("--native-depth-float-reuse", action="store_true",
                        help="reuse one RAM/depth-surface texture address")
    parser.add_argument("--native-depth-float-alias", action="store_true",
                        help="alternate RAM textures and native F16 GPU clears")
    parser.add_argument("--native-depth", action="store_true",
                        help="probe fixed D16 shadow comparison with native mixed geometry")
    parser.add_argument("--native-depth-reference", type=lambda s: int(s,0), default=0xc000,
                        help="fixed D16 shadow reference, default 0xc000")
    parser.add_argument("--native-volume-slice", type=int, choices=(0,1), default=0,
                        help="select one of the two distinct volume slices")
    parser.add_argument("--native-volume", action="store_true",
                        help="probe RGBA8 volumes: 2x2x2, or 8x8x8 with --native-mip-chain")
    parser.add_argument("--native-cube-face", type=int, choices=range(6),
                        help="probe one swizzled native cube face with controlled derivatives")
    parser.add_argument("--native-matching", action="store_true",
                        help="matching native filters with the mixed-footprint geometry")
    parser.add_argument("--native-mip-filter", type=int, choices=(3,4,5,6),
                        help="use mip filters with the native-color mixed probe")
    parser.add_argument("--native-base-only", action="store_true",
                        help="set guest maximum mip zero for --native-mip-filter")
    parser.add_argument("--native-mip-chain", action="store_true",
                        help="add a contrasting lower mip to native-color probes")
    parser.add_argument("--linear-mip-count", type=int, choices=range(16), default=1,
                        help="raw mip-count field for --linear-level; storage stays one level")
    parser.add_argument("--prime-address", action="store_true",
                        help="prime a one-level mixed shader with legacy clamp before drawing")
    parser.add_argument("--border-color", type=lambda s: int(s, 0), default=0,
                        help="ARGB sampler border with an explicit border address")
    parser.add_argument("--min-lod", type=int, choices=range(7), default=0,
                        help="guest lower mip clamp with --mip-filter")
    parser.add_argument("--mip-base-size", type=int, choices=(4, 16, 32, 64, 128), default=4,
                        help="base size of the complete mip fixture")
    parser.add_argument("--sampler-transition", choices=("lod0-to-mip", "mip-to-lod0"),
                        help="prime the same image with the other filter class before drawing")
    parser.add_argument("--lod-bias", type=float, choices=(-4, 0, 0.25, 1, 1.25, 4), default=0,
                        help="sampler LOD bias for the mixed/mip-filter matrix")
    args = parser.parse_args()
    if args.native_convolution_q is not None and (args.native_color != "rgba8" or not args.mixed or args.native_depth or args.native_volume or args.native_cube_face is not None or args.native_mip_filter):
        parser.error("--native-convolution-q requires --mixed --native-color rgba8 without depth/cube/volume/mip controls")
    if args.gather_boundary and (not args.mixed or args.native_color):
        parser.error("--gather-boundary requires --mixed without native formats")
    if args.luminance_profile and (args.color or args.mixed or args.mip_filter):
        parser.error("--luminance-profile is a separate bump fixture")
    if args.min_lod and not (args.mip_filter or args.native_mip_filter):
        parser.error("--min-lod requires --mip-filter")
    if args.base_only and not args.mip_filter:
        parser.error("--base-only requires --mip-filter")
    if args.single_level and (not args.mip_filter or args.min_lod):
        parser.error("--single-level requires --mip-filter and minimum zero")
    if args.mip_base_size != 4 and not args.mip_filter:
        parser.error("--mip-base-size requires --mip-filter")
    if args.min_lod >= 3 and args.mip_base_size < 1 << (args.min_lod + 1):
        parser.error("the selected lower mip must remain at least 2x2")
    if args.sampler_transition and not args.mip_filter:
        parser.error("--sampler-transition requires --mip-filter")
    if args.mixed and args.mip_filter:
        parser.error("--mixed and --mip-filter are mutually exclusive")
    if args.mip_mixed and not args.mip_filter:
        parser.error("--mip-mixed requires --mip-filter")
    explicit_address = args.mip_address_u is not None or args.mip_address_v is not None
    if args.linear_level and (not args.single_level or args.mip_base_size != 4 or not explicit_address):
        parser.error("--linear-level requires --single-level, 4x4 and explicit addresses")
    if args.native_color and not ((args.mixed or args.color) and not args.mip_filter):
        parser.error("--native-color requires --mixed or --color without mip filters")
    if (args.native_depth_float_constant or args.native_depth_float_alias or args.native_depth_float_reuse or args.native_depth_float_alias_ramp or args.native_depth_float_grid or args.native_depth_float_shift) and not args.native_depth_float:
        parser.error("F16 source controls require --native-depth-float")
    if (args.native_depth_float_reuse or args.native_depth_float_alias_ramp) and not args.native_depth_float_alias:
        parser.error("F16 reuse/ramp requires --native-depth-float-alias")
    f16_constant = args.native_depth_float_constant or (args.native_depth_float_alias and not args.native_depth_float_alias_ramp)
    if args.native_depth_float and not args.native_depth:
        parser.error("--native-depth-float requires --native-depth")
    depth_reference = args.native_depth_float_reference if args.native_depth_float else args.native_depth_reference
    if args.native_depth_float and not 0 <= depth_reference <= 511.9375:
        parser.error("float depth reference outside NV2A F16 range")
    if args.native_depth and (args.native_color != "rgba8" or not args.mixed or args.native_volume or args.native_cube_face is not None):
        parser.error("--native-depth requires --mixed --native-color rgba8 without volume/cube")
    if not 0 <= args.native_depth_reference <= 65535:
        parser.error("--native-depth-reference must fit D16")
    if args.native_volume:
        if (args.native_color != "rgba8" or not args.mixed or args.native_cube_face is not None):
            parser.error("--native-volume requires --mixed --native-color rgba8, without cube")
    if args.native_cube_face is not None and not (args.native_color and args.mixed):
        parser.error("--native-cube-face requires --native-color and --mixed")
    if args.native_matching and not (args.native_color and args.mixed and not args.native_mip_filter):
        parser.error("--native-matching requires native mixed geometry without a mip filter")
    if args.native_mip_filter and not (args.native_color and args.mixed):
        parser.error("--native-mip-filter requires --native-color and --mixed")
    if args.native_base_only and not args.native_mip_filter:
        parser.error("--native-base-only requires --native-mip-filter")
    if args.native_mip_filter and args.min_lod and (args.min_lod != 1 or not args.native_mip_chain or args.native_base_only):
        parser.error("native minimum one requires the intact two-level chain")
    if args.native_mip_chain and not args.native_color:
        parser.error("--native-mip-chain requires --native-color")
    if args.linear_mip_count != 1 and not args.linear_level:
        parser.error("--linear-mip-count requires --linear-level")
    if args.prime_address and not (args.single_level and args.mip_mixed and explicit_address):
        parser.error("--prime-address requires a single-level mixed probe with explicit addresses")
    if explicit_address and (args.mip_clamp or args.mip_clamp_axis):
        parser.error("explicit addresses cannot be combined with mip clamp options")
    if args.mip_base_size >= 16 and not (args.mip_clamp or args.mip_clamp_axis):
        explicit_address = True
    axis_data = args.mip_clamp or args.mip_clamp_axis is not None or explicit_address
    if axis_data and not args.mip_filter:
        parser.error("mip address options require --mip-filter")
    if args.mip_clamp and args.mip_clamp_axis:
        parser.error("choose --mip-clamp or --mip-clamp-axis")
    address_mode = "clamp_edge" if args.mip_clamp else (
        "clamp_" + args.mip_clamp_axis if args.mip_clamp_axis else "wrap")
    address_u, address_v = args.mip_address_u or "wrap", args.mip_address_v or "wrap"
    if not 0 <= args.border_color <= 0xffffffff:
        parser.error("--border-color must be a packed 32-bit ARGB value")
    if args.border_color and "border" not in (address_u, address_v):
        parser.error("--border-color requires an explicit border address")
    if explicit_address:
        address_mode = f"axes_{address_u}_{address_v}"
    output = args.output.resolve()
    if output.exists() and any(output.iterdir()):
        parser.error("output directory must be empty")
    tools = {name: args.cross_prefix + name for name in ("gcc", "ld", "nm", "objcopy")}
    for tool in (*tools.values(), args.assembler):
        if not shutil.which(tool):
            parser.error(f"missing build tool: {tool}")
    rom = Path(__file__).resolve().parent / "rom"
    system = output / "system" / "parallel-xbox"
    system.mkdir(parents=True)
    with tempfile.TemporaryDirectory(prefix="bump-probe-") as folder:
        folder = Path(folder)
        obj, elf, binary = [folder / name for name in ("gpu.o", "gpu.elf", "gpu.bin")]
        defines = ["-DBUMP_FILTER_PROBE"]
        if args.luminance_profile:
            scale, offset = {"scale_bias": (0x3f000000, 0x3e800000),
                             "negative_scale": (0xbf000000, 0x3f400000),
                             "overbright": (0x40400000, 0xbf000000)}[args.luminance_profile]
            defines += ["-DBUMP_FILTER_LUMINANCE_PROBE", f"-DBUMP_LUM_SCALE={scale}",
                        f"-DBUMP_LUM_OFFSET={offset}"]
        if args.color or args.mixed or args.mip_filter:
            defines.append("-DBUMP_FILTER_COLOR_PROBE")
        if args.gather_boundary:
            offset = (-1 if args.gather_boundary == "before" else 1) / 65536
            bits = lambda x: struct.unpack('<I',struct.pack('<f',x))[0]
            defines += [f"-DBUMP_GATHER_BOUNDARY_U={bits(0.25+offset)}",
                        f"-DBUMP_GATHER_BOUNDARY_LINEAR_U={bits(0.5+2*offset)}"]
        if args.native_convolution_q is not None:
            q = args.native_convolution_q
            defines += [f"-DBUMP_NATIVE_CONV_Q_BITS={struct.unpack('<I',struct.pack('<f',q))[0]}",
                        f"-DBUMP_NATIVE_CONV_Q_SHIFT={(-1 if q == 0.5 else 1 if q == 2 else 0) * (1 << 23)}"]
        if args.native_color:
            defines.append("-DBUMP_NATIVE_COLOR")
            if args.native_depth:
                defines += ["-DBUMP_NATIVE_DEPTH", f"-DBUMP_NATIVE_DEPTH_REF_BITS={struct.unpack('<I',struct.pack('<f',depth_reference))[0]}"]
            if args.native_depth_float:
                defines.append("-DBUMP_NATIVE_F16")
                if args.native_depth_float_grid:
                    defines.append("-DBUMP_NATIVE_F16_GRID")
                if args.native_depth_float_shift:
                    defines.append(f"-DBUMP_NATIVE_F16_SHIFT={args.native_depth_float_shift}")
                if f16_constant:
                    defines.append("-DBUMP_NATIVE_F16_CONSTANT")
                if args.native_depth_float_alias:
                    defines.append("-DBUMP_NATIVE_F16_ALIAS")
                if args.native_depth_float_reuse:
                    defines.append("-DBUMP_NATIVE_F16_REUSE")
            if args.native_volume:
                defines += ["-DBUMP_NATIVE_VOLUME", f"-DBUMP_NATIVE_VOLUME_SLICE={args.native_volume_slice}"]
            if args.native_cube_face is not None:
                defines.append(f"-DBUMP_NATIVE_CUBE_FACE={args.native_cube_face}")
            if args.native_matching:
                defines.append("-DBUMP_NATIVE_MATCHING")
            if args.native_mip_chain:
                defines.append("-DBUMP_NATIVE_CHAIN")
            if args.native_mip_filter:
                defines += [f"-DBUMP_NATIVE_MIP_FILTER={args.native_mip_filter}",
                            f"-DBUMP_NATIVE_MIN_LOD={args.min_lod}"]
            if args.native_base_only:
                defines.append("-DBUMP_NATIVE_BASE_ONLY")
            if args.native_color == "rgb565":
                defines.append("-DBUMP_NATIVE_RGB565")
        if args.mixed:
            defines.append("-DBUMP_FILTER_MIXED_PROBE")
            defines.append(f"-DBUMP_MIXED_BIAS={int(args.lod_bias * 256) & 0x1fff}")
        if args.mip_filter:
            if args.linear_level:
                defines += ["-DBUMP_LINEAR_LEVEL", f"-DBUMP_LINEAR_MIP_COUNT={args.linear_mip_count}"]
            if args.single_level:
                defines.append(f"-DBUMP_SINGLE_MIP_LOG={args.mip_base_size.bit_length() - 1}")
            if args.prime_address:
                defines.append("-DBUMP_PRIME_SINGLE_ADDRESS")
            if args.base_only:
                defines.append("-DBUMP_MAX_LOD_ZERO")
            if args.mip_base_size >= 16:
                defines += ["-DBUMP_FILTER_WIDE_MIP_PROBE",
                            f"-DBUMP_MIP_BASE_SIZE={args.mip_base_size}",
                            f"-DBUMP_MIP_LOG_SIZE={args.mip_base_size.bit_length() - 1}"]
            if args.sampler_transition:
                defines.append("-DBUMP_SAMPLER_TRANSITION")
                if args.sampler_transition == "lod0-to-mip":
                    defines.append("-DBUMP_PRIME_LOD0")
            mag = (2 if args.mip_filter % 2 else 1) if args.mip_mixed else (1 if args.mip_filter % 2 else 2)
            defines += ["-DBUMP_FILTER_MIP_PROBE", f"-DBUMP_MIP_FILTER={args.mip_filter}",
                        f"-DBUMP_MIN_LOD={args.min_lod}",
                        f"-DBUMP_MIP_MAG={mag}",
                        f"-DBUMP_MIXED_BIAS={int(args.lod_bias * 256) & 0x1fff}"]
            if axis_data:
                modes = {"wrap": 1, "mirror": 2, "edge": 3, "border": 4}
                if "border" in (address_u, address_v):
                    defines.append(f"-DBUMP_BORDER_COLOR=0x{args.border_color:08x}u")
                address = (0x10000 | modes[address_v] << 8 | modes[address_u]) if explicit_address else {
                    "clamp_edge": 0x30303, "clamp_u": 0x10103, "clamp_v": 0x10301}[address_mode]
                defines += ["-DBUMP_FILTER_CLAMP_PROBE", f"-DBUMP_CLAMP_ADDRESS={address}"]
        subprocess.run([tools["gcc"], "-m32", "-ffreestanding", "-fno-pic", "-fno-pie",
                        "-fno-stack-protector", "-fno-asynchronous-unwind-tables",
                        "-mno-sse", "-mno-mmx", "-O2", "-Wall", "-Wextra", "-Werror",
                        *defines, "-c", str(rom / "gpu.c"),
                        "-o", str(obj)], check=True)
        subprocess.run([tools["ld"], "-m", "elf_i386", "-Ttext=0xFFF10000", "-e", "gpu_main",
                        "-o", str(elf), str(obj)], check=True)
        symbols = subprocess.check_output([tools["nm"], str(elf)], text=True)
        entry = next(line.split()[0] for line in symbols.splitlines()
                     if line.split()[-1] == "gpu_main")
        subprocess.run([tools["objcopy"], "-O", "binary", "-j", ".text", "-j", ".rodata",
                        "-j", ".data", str(elf), str(binary)], check=True)
        data = binary.read_bytes()
        if len(data) >= 0xEFFF0:
            raise RuntimeError("probe exceeds the flash code area")
        include = ["%define GPU_BASE 0xFFF10000", f"%define GPU_ENTRY 0x{entry}",
                   "%macro gpu_bytes 0"]
        for start in range(0, len(data), 16):
            include.append("db " + ", ".join(f"0x{x:02x}" for x in data[start:start + 16]))
        include.append("%endmacro")
        (folder / "gpu.inc").write_text("\n".join(include) + "\n")
        # Some assemblers search the input file's directory before -I paths.
        # Keep flash.asm beside our generated include, not the stock gpu.inc.
        shutil.copyfile(rom / "flash.asm", folder / "flash.asm")
        subprocess.run([args.assembler, "-f", "bin", "-DGPU", "-I", str(folder) + "/",
                        "-I", str(rom) + "/", "-o", str(system / "Complex_4627v1.03.bin"),
                        str(folder / "flash.asm")], check=True, cwd=folder)
        subprocess.run([args.assembler, "-f", "bin", "-o", str(system / "mcpx_1.0.bin"),
                        str(rom / "bootrom.asm")], check=True)
    with (output / "cases.csv").open("w", newline="") as file:
        writer = csv.writer(file)
        columns = ["id", "layout", "mode", "axis", "signed_channels", "filter",
                         "coordinate", "result_address", "lod_bias", "mip_filter",
                         "max_lod", "wrap_period", "mag_filter", "address_mode",
                         "sample_u", "sample_v", "min_lod", "sampler_transition", "base_size", "border_color", "mip_count", "native_palette", "native_format", "native_chain", "native_min_filter", "native_mag_filter", "native_min_lod", "native_base_only", "native_cube_face", "native_cube_variant", "native_cube_lod", "native_volume", "native_volume_slice", "native_depth_reference", "native_depth_float", "native_depth_constant", "native_depth_alias", "native_depth_grid", "gather_boundary", "native_convolution_q"]
        writer.writerow(columns)
        for i in range(192):
            if args.luminance_profile:
                flags = (i // 6) % 16
                channels = "".join(ch for bit, ch in ((1, "B"), (2, "G"), (4, "R"), (8, "A")) if flags & bit) or "none"
                writer.writerow([i, ("linear", "swizzled")[i // 96],
                                 "bump_luminance_" + args.luminance_profile, "B", channels,
                                 ("point", "linear")[(i // 3) % 2],
                                 ("left_center", "midpoint", "right_center")[i % 3],
                                 f"0x{0x300204 + i * 8:08x}", 0])
                continue
            if args.color or args.mixed or args.mip_filter:
                flags = (i // 6) % 16
                if axis_data:
                    flags = (i // 3) % 16
                channels = "".join(ch for bit, ch in ((1, "B"), (2, "G"), (4, "R"), (8, "A")) if flags & bit) or "none"
                if args.mip_filter:
                    if axis_data:
                        u, v = ((1.25, 1.25), (-0.25, -0.25),
                                (4.25, 4.25), (-0.25, 4.25))[i // 48]
                        maximum = 1 if flags & 1 else 2
                        if args.mip_base_size >= 16:
                            maximum = args.mip_base_size.bit_length() - 2 + (not (flags & 1))
                            u += 1 / args.mip_base_size
                            v += 1 / args.mip_base_size
                    else:
                        u, v = 1.25 - 4 * (i // 96), 0
                        maximum = 1 if (i // 3) % 2 else 2
                    if args.base_only or args.single_level:
                        maximum = 0
                    writer.writerow([i, "linear" if args.linear_level else "swizzled", "mixed_mip_color" if args.mip_mixed else "mip_color", "BG", channels,
                                     {3: "point_nearest_mip", 4: "linear_nearest_mip",
                                      5: "point_linear_mip", 6: "linear_linear_mip"}[args.mip_filter],
                                     ("magnified", "near_magnified", "minified")[i % 3],
                                     f"0x{0x300204 + i * 8:08x}", args.lod_bias,
                                     args.mip_filter, maximum, 0 if axis_data else -(i // 96), mag,
                                     address_mode, u, v, args.min_lod, args.sampler_transition or "",
                                     args.mip_base_size, f"0x{args.border_color:08x}",
                                     args.linear_mip_count if args.linear_level else 1 if args.single_level else args.mip_base_size.bit_length()])
                    continue
                row = [i, ("linear", "swizzled")[i // 96],
                                 ("native_mixed" if args.mixed else "native_color") if args.native_color else
                                 "mixed_color" if args.mixed else "color", "BG", "none" if args.native_color else channels,
                                 (("min_point_mag_linear", "min_linear_mag_point") if args.mixed
                                  else ("point", "linear"))[(i // 3) % 2],
                                 (("magnified", "near_magnified", "minified") if args.mixed
                                  else ("left_center", "midpoint", "right_center"))[i % 3],
                                 f"0x{0x300204 + i * 8:08x}", args.lod_bias if args.mixed else 0, 0]
                if args.native_color:
                    row += [""] * 11 + [flags, "d16_fixed" if args.native_depth else args.native_color, int(args.native_mip_chain),
                                         args.native_mip_filter or ((i // 3) % 2 + 1 if args.native_matching else ""),
                                         ((i // 3) % 2) + 1 if args.native_mip_filter or args.native_matching else "",
                                         args.min_lod, int(args.native_base_only),
                                         args.native_cube_face if args.native_cube_face is not None else "",
                                         i // 96 if args.native_cube_face is not None else "",
                                         (-3,-1,-2)[i % 3] if args.native_cube_face is not None else "", int(args.native_volume), args.native_volume_slice if args.native_volume else "", depth_reference if args.native_depth else "", int(args.native_depth_float), int(f16_constant), int(args.native_depth_float_alias and ((i//6)%16)&1), int(args.native_depth_float_grid), args.gather_boundary or "", args.native_convolution_q or ""]
                    if args.native_depth_float:
                        row[1] = "linear"
                        row[22] = "f16_depth"
                    if args.native_volume:
                        row[1] = "volume"
                        row[6] = f"volume_lod_{(-3,-1,-2)[i % 3]}"
                    if args.native_cube_face is not None:
                        row[1] = "cube"
                        row[6] = f"cube_lod_{(-3,-1,-2)[i % 3]}"
                    if args.native_matching:
                        row[5] = f"min_{((i // 3) % 2) + 1}_mag_{((i // 3) % 2) + 1}"
                    if args.native_mip_filter:
                        row[5] = f"min_mip_{args.native_mip_filter}_mag_{((i // 3) % 2) + 1}"
                if args.gather_boundary:
                    row += [""] * (columns.index("gather_boundary") - len(row)) + [args.gather_boundary]
                writer.writerow(row)
                continue
            writer.writerow([i, ("linear", "swizzled")[i // 96],
                             ("bump", "bump_luminance")[(i // 48) % 2],
                             ("B", "G")[(i // 24) % 2],
                             ("none", "B", "G", "BG")[(i // 6) % 4],
                             ("point", "linear")[(i // 3) % 2],
                             ("left_center", "midpoint", "right_center")[i % 3],
                             f"0x{0x300204 + i * 8:08x}", 0])
    (output / "peek-args.txt").write_text("\n".join(
        ["--peek", "0x300100"] +
        [arg for i in range(192) for arg in ("--peek", f"0x{0x300204 + i * 8:x}")]) + "\n")
    print(f"Built {len(data)} bytes of probe code; 192 cases in {output}")


if __name__ == "__main__":
    main()
