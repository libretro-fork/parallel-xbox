#!/usr/bin/env python3
"""The Metal renderer's shaders as this machine's code, for mtlsim (mtlsim.h)
and test-spv-air-gpu.c.

   air_native.py [-s] <out.so> <library> ...

Each library is one the core made (d3d/spv-air.c). It is taken apart as Metal
would (the container, its sizes, the hash of the bitcode in it), llvm-dis
reads the AIR, LLVM's verifier holds it to its rules, and what Metal asks of
it besides is checked: that the metadata says of each argument and result
what it is. Then the AIR, with what it calls of Metal's defined and a way in
for the caller, and a table of what each function takes and gives, from the
AIR's own metadata, are compiled into <out.so>. -s: a library that fails is
said and left out, its place in the table empty, and the exit code is 1.

Anything in the AIR this does not know fails here, so nothing guesses. Needs
clang, opt and llvm-dis of an LLVM that still reads bitcode of LLVM 3.5, as
14 to 18 do. AIR_OPT35 names the opt of LLVM 3.5 itself, where there is one:
each function then goes through that too, which is what systems of Metal
1.1's age read it with.
"""

import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor


def fail(why):
    sys.exit("air_native.py: " + why)


def tool(name):
    """@name, or the newest of its versions there is"""
    if os.environ.get(name.upper().replace("-", "_")):
        return os.environ[name.upper().replace("-", "_")]
    for found in [name] + ["%s-%d" % (name, v) for v in range(20, 13, -1)]:
        if shutil.which(found):
            return found
    fail("there is no " + name)


def tags(data):
    """A run of the container's tags: name, 16-bit length, data"""
    at, out = 0, {}
    while data[at:at + 4] != b"ENDT":
        name = data[at:at + 4]
        size = struct.unpack_from("<H", data, at + 4)[0]
        out[name] = data[at + 6:at + 6 + size]
        at += 6 + size
        if at >= len(data):
            fail("a tag list with no end")
    if at + 4 != len(data):
        fail("a tag list ends before its size does")
    return out


def take_apart(lib, path):
    """(name, stage, bitcode, the vertex attributes) of the one function"""
    if lib[:4] != b"MTLB":
        fail(path + ": not a Metal library")
    size, entries, entries_size, public, public_size, private, private_size, \
        code, code_size = struct.unpack_from("<9Q", lib, 16)
    if size != len(lib) or code + code_size != size or public != entries + 4 + entries_size \
            or private != public + public_size or code != private + private_size:
        fail(path + ": the library's sizes do not add up")
    if struct.unpack_from("<I", lib, entries)[0] != 1:
        fail(path + ": more than one function")
    length = struct.unpack_from("<I", lib, entries + 4)[0]
    if length != entries_size:
        fail(path + ": the entry is of another size than the entries are")
    entry = tags(lib[entries + 8:entries + 4 + length])
    offsets = struct.unpack("<3Q", entry[b"OFFT"])
    length = struct.unpack("<Q", entry[b"MDSZ"])[0]
    if code + offsets[2] + length > size:
        fail(path + ": the bitcode runs past the library")
    bitcode = lib[code + offsets[2]:code + offsets[2] + length]
    if hashlib.sha256(bitcode).digest() != entry[b"HASH"]:
        fail(path + ": the bitcode is not what its hash says")
    info = tags(lib[public + 4:public + 4 + struct.unpack_from("<I", lib, public)[0]])
    attributes = []
    if b"VATT" in info:
        names, kinds = info[b"VATT"], info[b"VATY"]
        count = struct.unpack_from("<H", names)[0]
        at = 2
        for i in range(count):
            end = names.index(b"\0", at)
            where = struct.unpack_from("<H", names, end + 1)[0]
            if not where & 0x8000:
                fail(path + ": an attribute that is not said to be used")
            attributes.append((names[at:end].decode(), where & 0x7fff, kinds[2 + i]))
            at = end + 3
        if at != len(names) or struct.unpack_from("<H", kinds)[0] != count or len(kinds) != 2 + count:
            fail(path + ": the lists of vertex attributes do not add up")
    return entry[b"NAME"].rstrip(b"\0").decode(), entry[b"TYPE"][0], bitcode, attributes


def split_args(text):
    """Top-level commas of an argument or operand list"""
    out, depth, cur = [], 0, ""
    for ch in text:
        if ch in "<({[":
            depth += 1
        elif ch in ">)}]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur.strip())
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def comps(kind):
    m = re.match(r"<(\d) x (float|i32)>", kind)
    return int(m.group(1)) if m else 1


LLVM_HAS = ("floor", "ceil", "trunc", "rint", "pow", "sqrt", "cos", "sin", "fma")
LIBM_HAS = ("tan", "asin", "acos", "atan")


def define_air(name, result, args):
    """What a function of Metal's does, for the ones the shaders call"""
    names = ["%%a%d" % i for i in range(len(args))]
    given = ", ".join("%s %s" % a for a in zip(args, names))
    head = "define internal %s @%s(%s) {\n" % (result, name, given)
    m = re.match(r"air\.(\w+)\.f32$", name)
    if m and m.group(1) in LLVM_HAS:
        llvm = "llvm.%s.f32" % m.group(1)
        return (head + "  %%r = call float @%s(%s)\n  ret float %%r\n}\n" % (llvm, given)
                + "declare float @%s(%s)\n" % (llvm, ", ".join(args)))
    if m and m.group(1) in ("exp2", "log2"):
        return head + "  %%r = call float @mtlsim_%s(float %%a0)\n  ret float %%r\n}\n" % m.group(1)
    if m and m.group(1) in LIBM_HAS:
        return (head + "  %%r = call float @%sf(%s)\n  ret float %%r\n}\n" % (m.group(1), given)
                + "declare float @%sf(float)\n" % m.group(1))
    if name == "air.popcount.i32":
        return (head + "  %r = call i32 @llvm.ctpop.i32(i32 %a0)\n  ret i32 %r\n}\n"
                "declare i32 @llvm.ctpop.i32(i32)\n")
    convert = {"air.convert.f.f32.u.i32": "uitofp", "air.convert.f.f32.s.i32": "sitofp"}
    if name in convert:
        return head + "  %%r = %s i32 %%a0 to float\n  ret float %%r\n}\n" % convert[name]
    convert = {"air.convert.u.i32.f.f32": "fptoui", "air.convert.s.i32.f.f32": "fptosi"}
    if name in convert:
        # (one that has no such whole number: the nearest, as Metal's GPUs)
        llvm = "llvm.%s.sat.i32.f32" % convert[name]
        return (head + "  %%r = call i32 @%s(float %%a0)\n  ret i32 %%r\n}\n" % llvm
                + "declare i32 @%s(float)\n" % llvm)
    if m and m.group(1) in ("fmin", "fmax"):
        # (with one of them no number, the other)
        return head + (
            "  %%c = fcmp %s float %%a0, %%a1\n  %%n = fcmp uno float %%a1, %%a1\n"
            "  %%o = or i1 %%c, %%n\n  %%r = select i1 %%o, float %%a0, float %%a1\n"
            "  ret float %%r\n}\n" % ("olt" if m.group(1) == "fmin" else "ogt"))
    m = re.match(r"air\.dfd([xy])\.f32$", name)
    if m:
        return head + ("  %%r = call float @mtlsim_derivative(i32 %d, float %%a0)\n"
                       "  ret float %%r\n}\n" % (m.group(1) == "y"))
    def parts(kind, value, n):
        return "".join("  %%%s = extractelement <%d x %s> %s, i32 %d\n" % ("xyz"[i], n, kind, value, i)
                       for i in range(n)) + ("  %z = fadd float 0.0, 0.0\n" if n == 2 else "")
    m = re.match(r"air\.sample_texture_(2d|3d|cube)\.v4f32$", name)
    if m:
        # texture, sampler, where, (an offset?, the offset,) whether the last
        # is a level, the level or what is added to the derivatives' own
        cube = m.group(1) == "cube"
        n = 2 if m.group(1) == "2d" else 3
        return head + "  %o = alloca [4 x float], align 16\n" + parts("float", "%a2", n) + (
            "" if cube else "  %no = icmp eq i1 %a3, false\n  call void @mtlsim_expect(i1 %no)\n") + (
            "  %%has = zext i1 %%a%d to i32\n"
            "  call void @mtlsim_sample(ptr %%a0, ptr %%a1, i32 %d, float %%x, float %%y, float %%z, "
            "i32 %%has, float %%a%d, ptr %%o)\n"
            "  %%r = load <4 x float>, ptr %%o, align 4\n  ret <4 x float> %%r\n}\n"
            % (3 if cube else 5, ("2d", "3d", "cube").index(m.group(1)), 4 if cube else 6))
    m = re.match(r"air\.read_texture_2d\.(v4f32|u\.v4i32)$", name)
    if m:
        kind = "float" if m.group(1) == "v4f32" else "i32"
        return head + "  %o = alloca [4 x float], align 16\n" + (
            "  %x = extractelement <2 x i32> %a1, i32 0\n  %y = extractelement <2 x i32> %a1, i32 1\n") + (
            "  call void @mtlsim_read(ptr %%a0, i32 %%x, i32 %%y, i32 %%a2, i32 %d, ptr %%o)\n"
            "  %%r = load <4 x %s>, ptr %%o, align 4\n  ret <4 x %s> %%r\n}\n" % (kind == "i32", kind, kind))
    m = re.match(r"air\.get_(width|height|depth)_texture_(2d|3d|cube)$", name)
    if m:
        return head + ("  %%r = call i32 @mtlsim_size(ptr %%a0, i32 %d, i32 %%a1)\n  ret i32 %%r\n}\n"
                       % ("width", "height", "depth").index(m.group(1)))
    if name == "air.discard_fragment":
        return head + "  call void @mtlsim_discard()\n  ret void\n}\n"
    fail("the shaders call %s, which this does not have" % name)


HELPERS = """declare void @mtlsim_sample(ptr, ptr, i32, float, float, float, i32, float, ptr)
declare void @mtlsim_read(ptr, i32, i32, i32, i32, ptr)
declare i32 @mtlsim_size(ptr, i32, i32)
declare float @mtlsim_derivative(i32, float)
declare float @mtlsim_exp2(float)
declare float @mtlsim_log2(float)
declare void @mtlsim_discard()
declare void @mtlsim_expect(i1)
"""

ENTRY = ("!air.vertex", "!air.fragment")
SYSTEMS = ("air64-apple-macosx10.11.0", "air64-apple-ios9.0.0")


def native(number, name, stage, bitcode, path):
    """The function's LLVM IR for this machine, and its arguments and results"""
    text = subprocess.run([tool("llvm-dis"), "-o", "-"], input=bitcode,
                          stdout=subprocess.PIPE, check=True).stdout.decode()
    # (LLVM itself knows no such machine as the triple names)
    checked = subprocess.run([tool("opt"), "-passes=verify", "-S", "-o", os.devnull],
                             input=re.sub(r"^target .*$", "", text, flags=re.M).encode())
    if checked.returncode:
        fail(path + ": LLVM's verifier refuses it")
    if os.environ.get("AIR_OPT35"):
        if subprocess.run([os.environ["AIR_OPT35"], "-verify", "-o", os.devnull], input=bitcode).returncode:
            fail(path + ": LLVM 3.5 refuses it")
    if not any('"%s"' % s in text for s in SYSTEMS):
        fail(path + ": AIR for another system")
    # Apple's compiler has air.convert.* for these
    left = re.search(r"\b(sitofp|uitofp|fptosi|fptoui)\b", text)
    if left:
        fail("%s: LLVM's own %s" % (path, left.group(1)))
    nodes = dict(re.findall(r"^(!\d+) = !\{(.*)\}$", text, re.M))
    named = dict(re.findall(r"^(![\w.]+) = !\{(.*)\}$", text, re.M))
    for needed in ("!llvm.module.flags", "!air.version", "!air.language_version", "!air.compile_options"):
        if needed not in named:
            fail(path + ": no " + needed)
    root = named.get(ENTRY[stage])
    if not root:
        fail(path + ": no entry point of its stage")
    fn, outs, ins = split_args(nodes[root])
    if not fn.endswith("@" + name):
        fail(path + ": the entry point is not the function the library names")
    define = re.search(r"^define (.*) @%s\((.*)\) (#\d+ )?\{$" % re.escape(name), text, re.M)
    result = define.group(1)
    declared = split_args(define.group(2))
    kinds = [re.match(r"(<\d x \w+>|float|i32|i1|ptr)", a).group(1) for a in declared]

    def strings(node):
        return re.findall(r'!"([^"]*)"', node)

    def ints(node):
        return [int(i) for i in re.findall(r"i32 (-?\d+)", node)]

    args, load, call = [], [], []
    nin = nptr = 0
    refs = split_args(nodes[ins])
    if len(kinds) != len(refs):
        fail(path + ": the metadata has another number of arguments")
    for i, ref in enumerate(refs):
        node, kind, words = nodes[ref], kinds[i], strings(nodes[ref])
        if ints(node)[0] != i:
            fail("%s: argument %d is said to be %d" % (path, i, ints(node)[0]))
        what = words[0]
        # what the value is said to be has to be what it is
        said = words[words.index("air.arg_type_name") + 1]
        called = words[words.index("air.arg_name") + 1]
        if kind != "ptr":
            n, scalar = comps(kind), "float" if "float" in kind else "bool" if kind == "i1" else "uint?|int"
            if not re.match("(%s)%s$" % (scalar, n if n > 1 else ""), said):
                fail("%s: a %s said to be a %s" % (path, kind, said))
            load.append("  %%p%d = getelementptr [4 x float], ptr %%in, i32 %d\n"
                        "  %%%s%d = load %s, ptr %%p%d, align 4\n" % (
                            i, nin, "w" if kind == "i1" else "a", i, "i32" if kind == "i1" else kind, i))
            if kind == "i1":
                load.append("  %%a%d = icmp ne i32 %%w%d, 0\n" % (i, i))
            nin += 1
        else:
            load.append("  %%p%d = getelementptr ptr, ptr %%res, i32 %d\n"
                        "  %%a%d = load ptr, ptr %%p%d\n" % (i, nptr, i, i))
            nptr += 1
        call.append("%s %%a%d" % (kind, i))
        uint = 0 if "float" in kind else 1
        space = re.search(r"addrspace\((\d)\)", declared[i])
        if what == "air.vertex_id":
            args.append(("MTLSIM_VERTEX_ID", 0, 1, 1, ""))
        elif what == "air.front_facing":
            args.append(("MTLSIM_FACE", 0, 1, 1, ""))
        elif what == "air.fragment_input":
            how = words[2:words.index("air.arg_type_name")]
            if how not in (["air.flat"], ["air.center", "air.perspective"], ["air.center", "air.no_perspective"]):
                fail("%s: an input that is %s" % (path, how))
            if uint and how != ["air.flat"]:
                fail("%s: an integer interpolated" % path)
            args.append(("MTLSIM_VARYING", {"air.flat": 1, "air.perspective": 0, "air.no_perspective": 2}[how[-1]],
                         comps(kind), uint, words[1]))
        elif what == "air.position":
            args.append(("MTLSIM_POSITION", 0, comps(kind), uint, ""))
        elif what == "air.buffer":
            size = 16 if said == "float4" else 4
            if (space.group(1), said) not in (("2", "float4"), ("1", "uint")) or "air.read" not in words \
                    or ints(node)[2:] != [1, size, size]:
                fail("%s: a buffer that is neither constant rows nor words" % path)
            args.append(("MTLSIM_BUFFER", ints(node)[1], size, 0, ""))
        elif what == "air.texture":
            m = re.match(r"texture(2d|3d|cube)<(float|uint), sample>$", said)
            if not m or "air.sample" not in words or space.group(1) != "1":
                fail("%s: a %s texture" % (path, said))
            args.append(("MTLSIM_TEXTURE", ints(node)[1], ("2d", "3d", "cube").index(m.group(1)),
                         m.group(2) == "uint", ""))
        elif what == "air.sampler":
            args.append(("MTLSIM_SAMPLER", ints(node)[1], 0, 0, ""))
        else:
            fail("%s: an argument that is %s" % (path, what))
    table, store = [], []
    refs = split_args(nodes[outs])
    plain = not result.startswith("<{")
    out_kinds = [] if result == "void" else [result] if plain else split_args(result[2:-2].strip())
    if len(refs) != len(out_kinds):
        fail("%s: the metadata has another number of results" % path)
    for i, ref in enumerate(refs):
        words, kind = strings(nodes[ref]), out_kinds[i]
        uint = 0 if "float" in kind else 1
        said = words[words.index("air.arg_type_name") + 1]
        wanted = "float%s" % (comps(kind) if comps(kind) > 1 else "")
        if said != wanted:
            fail("%s: a result that is %s said to be %s" % (path, kind, said))
        if words[0] == "air.position":
            table.append(("MTLSIM_POSITION", 0, 4, 0, ""))
        elif words[0] == "air.vertex_output":
            table.append(("MTLSIM_VARYING", 0, comps(kind), uint, words[1]))
        elif words[0] == "air.point_size":
            table.append(("MTLSIM_SIZE", 0, 1, 0, ""))
        elif words[0] == "air.render_target":
            table.append(("MTLSIM_TARGET", ints(nodes[ref])[0], comps(kind), uint, ""))
        elif words[0] == "air.depth":
            if words[1:3] != ["air.depth_qualifier", "air.any"]:
                fail("%s: a depth that is %s" % (path, words[1:3]))
            table.append(("MTLSIM_DEPTH", 0, 1, 0, ""))
        else:
            fail("%s: a result that is %s" % (path, words[0]))
        value = "%r"
        if not plain:
            store.append("  %%r%d = extractvalue %s %%r, %d\n" % (i, result, i))
            value = "%%r%d" % i
        store.append("  %%o%d = getelementptr [4 x float], ptr %%out, i32 %d\n"
                     "  store %s %s, ptr %%o%d, align 4\n" % (i, i, kind, value, i))

    # the AIR, for this machine: no triple, no address spaces, and what it
    # declares of Metal's defined
    body = []
    for line in text.split("\n"):
        if line.startswith(("target ", "attributes ", "source_filename", "!", "; ")):
            continue
        m = re.match(r"declare (.*) @(air\.[\w.]+)\((.*)\)", line)
        if m:
            types = [re.sub(r" (nocapture|readonly)", "", a)
                     for a in split_args(re.sub(r" addrspace\(\d\)", "", m.group(3)))]
            body.append(define_air(m.group(2), m.group(1), types))
            continue
        line = re.sub(r" addrspace\(\d\)", "", line)
        line = re.sub(r"\) #\d+( \{)?$", lambda g: ")" + (g.group(1) or ""), line)
        if line.startswith("define "):
            line = "define internal " + line[7:]
        body.append(line)
    body.append(HELPERS)
    body.append("define void @sim_%d(ptr %%in, ptr %%res, ptr %%out) {\n%s"
                "  %scall %s @%s(%s)\n%s  ret void\n}\n"
                % (number, "".join(load), "" if result == "void" else "%r = ", result, name,
                   ", ".join(call), "".join(store)))
    return "\n".join(body), args, table


def main():
    skip = sys.argv[1:2] == ["-s"]
    if skip:
        del sys.argv[1]
    if len(sys.argv) < 3:
        fail("usage: air_native.py [-s] <out.so> <library> ...")
    here = os.path.dirname(os.path.abspath(__file__))
    clang = tool("clang")
    left_out = 0

    def rows_of(items):
        return ",\n".join('   { %s, %d, %d, %d, "%s" }' % i for i in items) or "   { 0, 0, 0, 0, 0 }"

    def one(tmp, number, path):
        """(its rows of the table's source, its row, its object) or why not"""
        with open(path, "rb") as f:
            lib = f.read()
        name, stage, bitcode, attributes = take_apart(lib, path)
        if attributes:
            fail(path + ": vertex attributes, which the renderer reads itself")
        text, args, outs = native(number, name, stage, bitcode, path)
        source, made = (os.path.join(tmp, "f%d.%s" % (number, e)) for e in ("ll", "o"))
        with open(source, "w") as f:
            f.write(text)
        if subprocess.run([clang, "-O1", "-w", "-fPIC", "-ffp-contract=off", "-c", source, "-o", made]).returncode:
            fail(path + ": clang does not take the AIR")
        fnv = 14695981039346656037
        for b in lib:
            fnv = ((fnv ^ b) * 1099511628211) & 0xffffffffffffffff
        return (["void sim_%d(const float *in, void *const *res, float *out);" % number,
                 "static const mtlsim_arg_t f%d_args[] = {\n%s\n};" % (number, rows_of(args)),
                 "static const mtlsim_arg_t f%d_outs[] = {\n%s\n};" % (number, rows_of(outs)), ""],
                '   { "%s", "%s", %d, %du, %dull, sim_%d, f%d_args, f%d_outs, %d, %d }' % (
                    os.path.basename(path), name, stage, len(lib), fnv, number, number, number, len(args),
                    len(outs)), made)

    with tempfile.TemporaryDirectory() as tmp:
        table, rows, objects = ['#include "mtlsim.h"', ""], [], []
        with ThreadPoolExecutor(os.cpu_count() or 1) as pool:
            work = [pool.submit(one, tmp, n, p) for n, p in enumerate(sys.argv[2:])]
            for i in work:
                try:
                    lines, row, made = i.result()
                except SystemExit as why:
                    if not skip:
                        pool.shutdown(cancel_futures=True)
                        raise
                    print(why)
                    left_out += 1
                    rows.append("   { 0 }")
                    continue
                table += lines
                rows.append(row)
                objects.append(made)
        table += ["__attribute__((visibility(\"default\"))) const mtlsim_function_t mtlsim_functions[] = {",
                  ",\n".join(rows), "};",
                  "__attribute__((visibility(\"default\"))) const unsigned mtlsim_num_functions = %d;" % len(rows), ""]
        source = os.path.join(tmp, "table.c")
        with open(source, "w") as f:
            f.write("\n".join(table))
        listed = os.path.join(tmp, "objects")
        with open(listed, "w") as f:
            f.write("\n".join(objects))
        made = sys.argv[1] + ".%d" % os.getpid()
        subprocess.run([clang, "-O1", "-w", "-fPIC", "-shared", "-I", here, source, "@" + listed, "-o", made, "-lm"],
                       check=True)
        os.replace(made, sys.argv[1])
    sys.exit(left_out != 0)


main()
