/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "qemu/osdep.h"
#include <math.h>
#include "hw/xbox/nv2a/nv2a_int.h"
#include "nv2a_vsh_emulator.h"
#include "fog-carry.h"
#include "vsh-state.h"

#define PLACES 6

/* The renderer thread's alone */
static struct {
    bool on;                   /* a draw has needed it */
    float fog[PLACES];         /* oFog.x, NaN where nothing is left yet */
    unsigned next;             /* the place the next vertex takes */

    /* a draw's last vertices, run when a draw asks for their fog */
    unsigned pending, base, start, mask;
    bool fixed; /* by the fixed function, with these */
    unsigned mode, skin;
    float in[PLACES][NV2A_VERTEXSHADER_ATTRIBUTES][4];
    uint32_t consts[NV2A_VERTEXSHADER_CONSTANTS][4];
    uint32_t program[NV2A_MAX_TRANSFORM_PROGRAM_LENGTH][VSH_TOKEN_SIZE];
    PGRAPHVshStateCache steps;
} carry;

void pgraph_fog_carry_reset(PGRAPHState *pg)
{
    int i;

    carry.on = false;
    carry.pending = 0;
    carry.next = 0;
    for (i = 0; i < PLACES; i++) {
        carry.fog[i] = NAN;
    }
    pg->fog_carry_bias = 0.0f;
}

static bool runs_program(PGRAPHState *pg)
{
    return GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CSV0_D),
                    NV_PGRAPH_CSV0_D_MODE) == 2;
}

static unsigned program_start(PGRAPHState *pg)
{
    return GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CSV0_C),
                    NV_PGRAPH_CSV0_C_CHEOPS_PROGRAM_START);
}

/* The components the program's last write of oFog has, 0 without one */
static unsigned fog_mask(PGRAPHState *pg, unsigned start)
{
    unsigned i, mask = 0;

    for (i = start; i < NV2A_MAX_TRANSFORM_PROGRAM_LENGTH; i++) {
        uint32_t out = pg->program_data[i][3];

        if ((out & 0x878) == 0x828 && (out & 0xF000)) { /* output 5 */
            mask = (out >> 12) & 0xF;
        }
        if (out & 1) {
            break;
        }
    }
    return mask;
}

/* The distance the fixed function fogs a vertex by: glsl/vsh-ff.c */
static float fixed_distance(const float in[NV2A_VERTEXSHADER_ATTRIBUTES][4])
{
    /* by NV_PGRAPH_CSV0_D_SKIN, whether the last weight is what the others
     * leave of one */
    static const uint8_t matrices[8] = { 0, 2, 2, 3, 3, 4, 4, 0 };
    static const uint8_t rest[8] = { 0, 1, 0, 1, 0, 1, 0, 0 };
    const float (*consts)[4] = (const float (*)[4])carry.consts;
    const float *position = in[NV2A_VERTEX_ATTR_POSITION];
    const float *plane = consts[NV_IGRAPH_XF_XFCTX_FOG];
    unsigned i, row, n = matrices[carry.skin];
    float eye[3] = { 0.0f, 0.0f, 0.0f }, left = 1.0f, distance;

    if (carry.mode == NV_PGRAPH_CSV0_D_FOGGENMODE_SPEC_ALPHA) {
        distance = in[NV2A_VERTEX_ATTR_SPECULAR][3];
        return MIN(MAX(distance, 0.0f), 1.0f);
    }
    if (carry.mode == NV_PGRAPH_CSV0_D_FOGGENMODE_FOG_X) {
        return in[NV2A_VERTEX_ATTR_FOG][0];
    }
    for (i = 0; i < MAX(n, 1); i++) {
        const float (*m)[4] =
            consts + NV_IGRAPH_XF_XFCTX_MMAT0 +
            i * (NV_IGRAPH_XF_XFCTX_MMAT1 - NV_IGRAPH_XF_XFCTX_MMAT0);
        float weight = 1.0f;

        if (n) {
            weight = rest[carry.skin] && i == n - 1 ?
                         left : in[NV2A_VERTEX_ATTR_WEIGHT][i];
            left -= weight;
        }
        for (row = 0; row < 3; row++) {
            eye[row] += weight *
                        (position[0] * m[row][0] + position[1] * m[row][1] +
                         position[2] * m[row][2] + position[3] * m[row][3]);
        }
    }
    if (carry.mode == NV_PGRAPH_CSV0_D_FOGGENMODE_RADIAL) {
        return sqrtf(eye[0] * eye[0] + eye[1] * eye[1] + eye[2] * eye[2]);
    }
    distance = plane[0] * eye[0] + plane[1] * eye[1] + plane[2] * eye[2] +
               plane[3];
    return carry.mode == NV_PGRAPH_CSV0_D_FOGGENMODE_ABS_PLANAR ?
               fabsf(distance) : distance;
}

static void run_pending(void)
{
    Nv2aVshCPUXVSSExecutionState regs;
    Nv2aVshExecutionState state;
    Nv2aVshProgram program;
    unsigned v, n = carry.pending;

    carry.pending = 0;
    if (carry.fixed) {
        for (v = 0; v < n; v++) {
            carry.fog[(carry.base + v) % PLACES] =
                fixed_distance((const float (*)[4])carry.in[v]);
        }
        return;
    }
    if (!n || pgraph_vsh_state_program(&carry.steps, carry.program,
                                       carry.start, &program) !=
                  NV2AVPR_SUCCESS) {
        return;
    }
    for (v = 0; v < n; v++) {
        const float *fog;
        /* the highest component written goes to them all */
        unsigned from = carry.mask & 8 ? 0 : carry.mask & 4 ? 1 :
                        carry.mask & 2 ? 2 : 3;

        state = nv2a_vsh_emu_initialize_xss_execution_state(
            &regs, (float *)carry.consts);
        memcpy(regs.input_regs, carry.in[v], sizeof(carry.in[v]));
        nv2a_vsh_emu_execute(&state, &program);
        fog = regs.output_regs + 4 * NV2AOR_FOG_COORD;
        carry.fog[(carry.base + v) % PLACES] = fog[from];
    }
}

/* What added to fogParam.x gives a distance of 0 the factor of this one
 * (glsl/vsh.c): the shaders stay as they are. */
static float bias_of(unsigned mode, float distance, float scale)
{
    float bias, power;

    switch (mode & 3) {
    case 0:
        bias = distance * scale;
        break;
    case 1:
        bias = exp2f(distance * scale * 16.0f) - 1.0f;
        break;
    default:
        power = distance * scale;
        bias = exp2f(-power * power * 32.0f) - 1.0f;
        break;
    }
    return isfinite(bias) ? bias : 0.0f;
}

void pgraph_fog_carry_begin(PGRAPHState *pg)
{
    uint32_t control = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3);
    float bias = 0.0f;

    if ((control & NV_PGRAPH_CONTROL_3_FOGENABLE) && runs_program(pg) &&
        !fog_mask(pg, program_start(pg))) {
        float sum = 0.0f;
        unsigned i, n = 0;

        carry.on = true;
        run_pending();
        /* HEURISTIC: one distance for the draw, the mean of the places,
         * where each vertex has its own. They are neighbours on a mesh. */
        for (i = 0; i < PLACES; i++) {
            if (isfinite(carry.fog[i])) {
                sum += carry.fog[i];
                n++;
            }
        }
        if (n) {
            union { uint32_t u; float f; } scale;

            scale.u = pgraph_reg_r(pg, NV_PGRAPH_FOGPARAM1);
            bias = bias_of(GET_MASK(control, NV_PGRAPH_CONTROL_3_FOG_MODE),
                           sum / (float)n, scale.f);
        }
    }
    if (bias != pg->fog_carry_bias) {
        pg->fog_carry_bias = bias;
        pg->fog_params_dirty = true;
    }
}

/* The index of the vertex `back` before the draw's last */
static uint32_t vertex_index(const PGRAPHState *pg, unsigned back)
{
    unsigned i;

    if (pg->inline_elements_length) {
        return pg->inline_elements[pg->inline_elements_length - 1 - back];
    }
    for (i = pg->draw_arrays_length; i-- > 0; ) {
        unsigned count = pg->draw_arrays_count[i];

        if (back < count) {
            return pg->draw_arrays_start[i] + count - 1 - back;
        }
        back -= count;
    }
    return 0;
}

void pgraph_fog_carry_end(NV2AState *d)
{
    PGRAPHState *pg = &d->pgraph;
    const uint8_t *packed = NULL;
    bool fixed = !runs_program(pg);
    unsigned i, v, n = 0, kept, start, mask, packed_size = 0, packed_at = 0;

    if (!carry.on) {
        return;
    }
    if (pg->draw_arrays_length) {
        for (i = 0; i < pg->draw_arrays_length; i++) {
            n += pg->draw_arrays_count[i];
        }
    } else if (pg->inline_elements_length) {
        n = pg->inline_elements_length;
    } else if (pg->inline_buffer_length) {
        n = pg->inline_buffer_length;
    } else if (pg->inline_array_length) {
        packed = (const uint8_t *)pgraph_inline_array_data(pg);
        for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
            if (pg->vertex_attributes[i].count) {
                packed_size +=
                    pgraph_inline_attr_size(&pg->vertex_attributes[i]);
            }
        }
        n = packed_size ? pg->inline_array_length * 4 / packed_size : 0;
    }
    if (!n) {
        return;
    }
    start = program_start(pg);
    /* the fixed function goes through the same six places; what it leaves
     * with fog off is not known: what was there stays */
    mask = !fixed ? fog_mask(pg, start) :
           pgraph_reg_r(pg, NV_PGRAPH_CONTROL_3) &
                   NV_PGRAPH_CONTROL_3_FOGENABLE ? 0xF : 0;
    kept = MIN(n, PLACES);
    carry.next = (carry.next + n) % PLACES;
    if (!mask) {
        return; /* its vertices leave the fog they found */
    }
    if (kept < PLACES) {
        run_pending(); /* not every place is a new one */
    }
    carry.pending = kept;
    carry.base = (carry.next + PLACES - kept) % PLACES;
    carry.start = start;
    carry.mask = mask;
    carry.fixed = fixed;
    carry.mode = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CSV0_D),
                          NV_PGRAPH_CSV0_D_FOGGENMODE);
    carry.skin = GET_MASK(pgraph_reg_r(pg, NV_PGRAPH_CSV0_D),
                          NV_PGRAPH_CSV0_D_SKIN);
    memcpy(carry.consts, pg->vsh_constants, sizeof(carry.consts));
    for (i = start; !fixed && i < NV2A_MAX_TRANSFORM_PROGRAM_LENGTH; i++) {
        memcpy(carry.program[i], pg->program_data[i],
               sizeof(carry.program[i]));
        if (carry.program[i][3] & 1) {
            break;
        }
    }
    for (i = 0; i < NV2A_VERTEXSHADER_ATTRIBUTES; i++) {
        VertexAttribute attr = pg->vertex_attributes[i];
        unsigned bytes = attr.count * attr.size;
        const uint8_t *data = NULL;
        hwaddr length = 0;
        size_t stride = attr.stride;

        if (packed) {
            data = packed + packed_at;
            packed_at += attr.count ? pgraph_inline_attr_size(&attr) : 0;
        } else if (attr.count && !pg->inline_buffer_length) {
            data = nv_dma_map(d, attr.dma_select ? pg->dma_vertex_b :
                                                   pg->dma_vertex_a, &length);
        }
        for (v = 0; v < kept; v++) {
            unsigned back = kept - 1 - v;

            if (pg->inline_buffer_length) {
                if (attr.inline_buffer_populated) {
                    memcpy(attr.inline_value,
                           attr.inline_buffer +
                               4 * (pg->inline_buffer_length - 1 - back),
                           sizeof(attr.inline_value));
                }
            } else if (packed) {
                if (bytes) {
                    pgraph_update_inline_value(
                        &attr, data + (size_t)(n - 1 - back) * packed_size);
                }
            } else if (data) {
                uint64_t at = attr.offset +
                              (uint64_t)vertex_index(pg, back) * stride;

                if (at + bytes <= length) {
                    pgraph_update_inline_value(&attr, data + at);
                }
            }
            memcpy(carry.in[v][i], attr.inline_value,
                   sizeof(carry.in[v][i]));
        }
    }
}
