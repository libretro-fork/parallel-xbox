/*
 * The two signed blend equations of the NV2A
 *
 * Each byte a pixel shader gives is one from -128 to 127, added to the
 * surface's or taken from it, whatever the blend factors. No device blends
 * so: the draw goes out twice, adding what is to add and then subtracting
 * what is to subtract. A channel of a pixel has only one of the two. Depth
 * and stencil are written by the second, so that both are tested against
 * what was there, and the visibility count is of one.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_SIGNED_BLEND_H
#define HW_XBOX_NV2A_PGRAPH_SIGNED_BLEND_H

#define SIGNED_BLEND_REVERSE_SUBTRACT 5
#define SIGNED_BLEND_ADD 6

/* What of the shader's output a pass takes (PGRAPHState.signed_part) */
enum { SIGNED_PART_NONE, SIGNED_PART_POSITIVE, SIGNED_PART_NEGATIVE };

typedef struct PGRAPHSignedBlend {
    unsigned pass; /* 0: the draw has an ordinary equation */
    uint32_t blend, control_0, control_1;
    bool count;
} PGRAPHSignedBlend;

/* Puts back what the draw's passes had in place of the game's state */
static inline void pgraph_signed_blend_end(PGRAPHState *pg,
                                           PGRAPHSignedBlend *s)
{
    if (s->pass) {
        pgraph_reg_w(pg, NV_PGRAPH_BLEND, s->blend);
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_0, s->control_0);
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_1, s->control_1);
        pg->zpass_pixel_count_enable = s->count;
        pg->signed_part = SIGNED_PART_NONE;
        s->pass = 0;
    }
}

static inline void pgraph_signed_blend_pass(PGRAPHState *pg,
                                            PGRAPHSignedBlend *s,
                                            unsigned pass)
{
    bool add = GET_MASK(s->blend, NV_PGRAPH_BLEND_EQN) == SIGNED_BLEND_ADD;
    uint32_t blend = NV_PGRAPH_BLEND_EN;

    s->pass = pass;
    SET_MASK(blend, NV_PGRAPH_BLEND_EQN, pass == 1 ? 2 : 1);
    SET_MASK(blend, NV_PGRAPH_BLEND_SFACTOR, NV_PGRAPH_BLEND_SFACTOR_ONE);
    SET_MASK(blend, NV_PGRAPH_BLEND_DFACTOR, NV_PGRAPH_BLEND_DFACTOR_ONE);
    pgraph_reg_w(pg, NV_PGRAPH_BLEND, blend);
    pg->signed_part = (pass == 1) == add ? SIGNED_PART_POSITIVE :
                                           SIGNED_PART_NEGATIVE;
    if (pass == 1) {
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_0,
                     s->control_0 & ~(NV_PGRAPH_CONTROL_0_ZWRITEENABLE |
                                      NV_PGRAPH_CONTROL_0_STENCIL_WRITE_ENABLE));
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_1,
                     s->control_1 & ~NV_PGRAPH_CONTROL_1_STENCIL_MASK_WRITE);
        pg->zpass_pixel_count_enable = false;
    } else {
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_0, s->control_0);
        pgraph_reg_w(pg, NV_PGRAPH_CONTROL_1, s->control_1);
        pg->zpass_pixel_count_enable = s->count;
    }
}

/* Before a draw's state is taken */
static inline void pgraph_signed_blend_begin(PGRAPHState *pg,
                                             PGRAPHSignedBlend *s)
{
    uint32_t blend = pgraph_reg_r(pg, NV_PGRAPH_BLEND);

    s->pass = 0;
    if (!(blend & NV_PGRAPH_BLEND_EN) ||
        GET_MASK(blend, NV_PGRAPH_BLEND_EQN) < SIGNED_BLEND_REVERSE_SUBTRACT) {
        return;
    }
    s->blend = blend;
    s->control_0 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_0);
    s->control_1 = pgraph_reg_r(pg, NV_PGRAPH_CONTROL_1);
    s->count = pg->zpass_pixel_count_enable;
    pgraph_signed_blend_pass(pg, s, 1);
}

#endif
