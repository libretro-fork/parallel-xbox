/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef HW_XBOX_NV2A_PGRAPH_FOG_CARRY_H
#define HW_XBOX_NV2A_PGRAPH_FOG_CARRY_H

#include "hw/xbox/nv2a/nv2a_int.h"

/* The fog of a vertex program that writes none.
 *
 * The NV2A keeps the outputs of its last six vertices, and a vertex whose
 * program leaves oFog alone finds the one six before it. Blade II draws its
 * characters' shadows so, with fog on: they take the fog the characters'
 * own vertices left. The fixed function's vertices leave theirs too: V-Rally
 * 3 draws its cars' shadow mask with such a program right after them.
 *
 * begin, before a draw, sets PGRAPHState.fog_carry_bias; end, while its
 * vertices are still there, keeps what a later one may need. Nothing is
 * kept before a draw has needed it, and no vertex is run but for one that
 * does. */
void pgraph_fog_carry_reset(PGRAPHState *pg);
void pgraph_fog_carry_begin(PGRAPHState *pg);
void pgraph_fog_carry_end(NV2AState *d);

#endif
