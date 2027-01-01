#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The shader state found by the words it is made from is the one the
production setters make, and what a renderer keeps for it is what its cache
would have given.
Usage: test-shader-words.py CHECKOUT [CC] [--faults]"""
from pathlib import Path
import re, subprocess, sys, tempfile

faults = '--faults' in sys.argv
args = [a for a in sys.argv[1:] if a != '--faults']
root = Path(args[0]).resolve()
cc = args[1] if len(args) > 1 else 'cc'
here = Path(__file__).resolve().parent
pgraph = root/'hw/xbox/nv2a/pgraph'
source = (pgraph/'glsl/shaders.c').read_text()
if 'pgraph_glsl_shader_words' not in source:
    sys.exit('FAIL: a draw with other shaders makes and hashes their whole state')

# the flags test-uniform-inputs.py builds the same files with
text = (here/'test-uniform-inputs.py').read_text()
space = {'root': root}
exec(text[text.index('flags = ['):text.index('source = ')], space)
flags = space['flags']

# --- the binding a renderer keeps with it -----------------------------------
vk = (pgraph/'vk/shaders.c').read_text()
m = re.search(r'^static ShaderBinding \*get_shader_binding_found\(.*?^\}\n', vk, re.M | re.S)
owner = r'''
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#include "qemu/lru.h"
typedef struct { int v; } ShaderState;
typedef struct { ShaderState state; uint64_t hash; void *owner; } ShaderFound;
typedef struct { LruNode node; ShaderState state;
    bool shader_object_route, ready_fragment_route, ready_vertex_route;
} ShaderBinding;
typedef struct {
    Lru shader_cache;
    struct { bool enabled, ordinary_lookup; } shader_objects;
    struct { bool route; } ready_fragment, ready_vertex;
} PGRAPHVkState;
static unsigned lookups;
static bool other_route(PGRAPHVkState *r, ShaderBinding *b)
{
    return b->shader_object_route != (r->shader_objects.enabled &&
                                      !r->shader_objects.ordinary_lookup) ||
           b->ready_fragment_route != r->ready_fragment.route ||
           b->ready_vertex_route != r->ready_vertex.route;
}
static void init(Lru *l, LruNode *n, const void *key)
{
    PGRAPHVkState *r = container_of(l, PGRAPHVkState, shader_cache);
    ShaderBinding *b = container_of(n, ShaderBinding, node);

    b->state = *(const ShaderState *)key;
    b->shader_object_route = r->shader_objects.enabled &&
                             !r->shader_objects.ordinary_lookup;
    b->ready_fragment_route = r->ready_fragment.route;
    b->ready_vertex_route = r->ready_vertex.route;
}
static bool compare(Lru *l, LruNode *n, const void *key)
{
    ShaderBinding *b = container_of(n, ShaderBinding, node);

    return b->state.v != ((const ShaderState *)key)->v ||
           other_route(container_of(l, PGRAPHVkState, shader_cache), b);
}
static ShaderBinding *get_shader_binding_for_state(PGRAPHVkState *r,
                                                   const ShaderState *s,
                                                   uint64_t hash)
{
    lookups++;
    return container_of(lru_lookup(&r->shader_cache, hash, s), ShaderBinding,
                        node);
}
/* PRODUCTION */
int main(void)
{
    static PGRAPHVkState r;
    static ShaderBinding pool[40];
    static ShaderFound found[30];
    unsigned i, k, draws = 400000;

    lru_init(&r.shader_cache);
    r.shader_cache.init_node = init;
    r.shader_cache.compare_nodes = compare;
    for (i = 0; i < 40; i++) {
        lru_add_free(&r.shader_cache, &pool[i].node);
    }
    srand(3);
    for (i = 0; i < draws; i++) {
        unsigned which = rand() % 30;
        ShaderBinding *b;

        if (rand() % 200 == 0) {
            r.shader_objects.enabled = rand() % 2;
            r.shader_objects.ordinary_lookup = rand() % 2;
            r.ready_fragment.route = rand() % 2;
            r.ready_vertex.route = rand() % 2;
        }
        if (rand() % 100 == 0) {
            lru_evict_node(&r.shader_cache, &pool[rand() % 40].node);
        }
        found[which].state.v = (int)which;
        found[which].hash = which * 3 + 1;
        b = get_shader_binding_found(&r, &found[which]);
        if (b->state.v != (int)which || other_route(&r, b) ||
            !lru_is_node_in_use(&r.shader_cache, &b->node) ||
            QTAILQ_FIRST(&r.shader_cache.global) != &b->node) {
            printf("FAIL: draw %u has another's shaders\n", i);
            return 1;
        }
        for (k = 0; k < 40 && i % 1000 == 0; k++) {
            if (&pool[k] != b && lru_is_node_in_use(&r.shader_cache, &pool[k].node) &&
                pool[k].state.v == b->state.v && !other_route(&r, &pool[k])) {
                printf("FAIL: draw %u: its shaders are there twice\n", i);
                return 1;
            }
        }
    }
    if (lookups > draws / 5) {
        printf("FAIL: %u of %u draws searched\n", lookups, draws);
        return 1;
    }
    printf("PASS: %u draws, %u searches\n", draws, lookups);
    return 0;
}
'''


def run_owner(body):
    with tempfile.TemporaryDirectory(prefix='shader-owner-') as tmp:
        c = Path(tmp)/'t.c'
        c.write_text(owner.replace('/* PRODUCTION */', body))
        subprocess.run([cc, '-std=gnu11', '-O2', '-Wall', '-Werror', '-Wno-unused-function',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(root/'include'), '-I'+str(root/'libretro-common/include'), str(c), '-o', str(Path(tmp)/'t')], check=True)
        return subprocess.run([str(Path(tmp)/'t')], capture_output=True, text=True, timeout=120)


done = run_owner(m.group())
print(done.stdout+done.stderr, end='')
if done.returncode:
    sys.exit(1)

with tempfile.TemporaryDirectory(prefix='shader-words-') as tmp:
    tmp = Path(tmp)
    objects = []
    # (the test first: what it has of its own is what counts)
    for f in (here/'test-shader-words.c', pgraph/'glsl/psh.c', pgraph/'glsl/vsh.c', pgraph/'glsl/geom.c', pgraph/'glsl/common.c',
              pgraph/'texture.c', pgraph/'glsl/vsh-prog.c', root/'libretro-common/encodings/encoding_xxh3.c',
              root/'libretro-common/features/features_cpu.c', root/'libretro-common/compat/compat_strl.c'):
        objects.append(str(tmp/(f.stem+'.o')))
        subprocess.run([cc, *flags, '-c', str(f), '-o', objects[-1]], check=True)

    def run(source):
        (tmp/'shaders.c').write_text(source.replace('#include "shaders.h"',
                                                    '#include "hw/xbox/nv2a/pgraph/glsl/shaders.h"'))
        subprocess.run([cc, *flags, '-c', str(tmp/'shaders.c'), '-o', str(tmp/'shaders.o')], check=True)
        subprocess.run([cc, *objects, str(tmp/'shaders.o'), '-Wl,--gc-sections', '-Wl,--unresolved-symbols=ignore-all',
                        '-Wl,-z,muldefs', '-no-pie', '-lm', '-o', str(tmp/'test')], check=True, stderr=subprocess.DEVNULL)
        # (what the setters do not know, they say)
        return subprocess.run([str(tmp/'test')], capture_output=True, text=True, timeout=600)

    done = run(source)
    print(done.stdout, end='')
    if done.returncode:
        sys.exit(done.stderr[-2000:] or f'exit {done.returncode}')
    if not faults:
        sys.exit(0)
    begin = source.index('unsigned pgraph_glsl_shader_words(')
    end = source.index('#define SHADERS_FOUND')
    body = source[begin:end]
    # each word, and each part of the word of flags, left out in turn
    words = re.findall(r'^    w\[n\+\+\] = .*?;', body, re.M | re.S)
    words = [w for w in words if w != '    w[n++] = more;']
    words += re.findall(r'^        w\[n\+\+\] = .*?;', body, re.M | re.S)
    words += re.findall(r'^ +more \|= .*?;', body, re.M | re.S)
    assert len(words) >= 31, len(words)
    for word in words:
        assert body.count(word) == 1, word
        zero = word.split('=', 1)[0].rstrip('| ') + (' |= 0;' if 'more' in word else ' = 0;')
        if 'surface_scale_factor' in word:
            continue    # (the textures' words are others above scale 1 too)
        done = run(source[:begin]+body.replace(word, zero)+source[end:])
        name = ' '.join(word.split())[:70]
        if 'pgraph_gpu_boost_gl' in word:
            continue    # it does not change as a renderer runs
        assert done.returncode == 1 and 'FAIL' in done.stderr, (name, done.returncode, done.stdout, done.stderr[-300:])
        print('fault noticed: without', name)
    for name, old, new in (
            ('a G8B8 texture told by its words', '            return 0;\n', '            break;\n'),
            ('another program', '    return vsh->is_fixed_function ||', '    return true || vsh->is_fixed_function ||'),
            ('families as they were', 'f->gen == pgraph_glsl_dynamic_gen &&', ''),
            ('the place alone', '            !memcmp(f->words, words, n * 4) &&\n', ''),
            ('never kept', 'f->n == n &&', 'false && f->n == n &&')):
        assert source.count(old) == 1, (name, source.count(old))
        done = run(source.replace(old, new))
        assert done.returncode == 1 and 'FAIL' in done.stderr, (name, done.returncode, done.stdout, done.stderr[-300:])
        print('fault noticed:', name)
for name, old, new in (
        ('a binding that was let go', 'lru_is_node_in_use(&r->shader_cache, node) &&', ''),
        ('one of another state since', 'node->hash == found->hash &&', ''),
        ('one of the other fragment route', 'binding->ready_fragment_route == r->ready_fragment.route &&', ''),
        ('not the last one used', 'lru_use_node(&r->shader_cache, node);', ''),
        ('never kept', 'found->owner = &binding->node;', '')):
    assert m.group().count(old) == 1, (name, m.group().count(old))
    done = run_owner(m.group().replace(old, new))
    assert done.returncode, (name, done.stdout)
    print('fault noticed:', name)
