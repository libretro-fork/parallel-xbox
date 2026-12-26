/*
 * Geforce NV2A PGRAPH Metal renderer: the device under the front
 *
 * The Metal renderer is the front the Direct3D renderers share (../d3d11),
 * compiled over a back that carries its device calls out on Metal. What the
 * front asks of a back that keeps its draws until their pipeline states are
 * there is the Direct3D 12 back's interface (../d3d12/back.h), under other
 * names (names.h).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef PGRAPH_METAL_BACK_H
#define PGRAPH_METAL_BACK_H

#include "names.h"
#include "d3d.h"
#include "../d3d12/back.h"

#endif
