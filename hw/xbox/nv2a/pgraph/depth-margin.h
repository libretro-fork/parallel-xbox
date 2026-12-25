/*
 * The rasterizer's depth, kept in front of the shaders'
 *
 * The pixel shaders work out the console's exact depth themselves. A GPU
 * told only that shades every hidden pixel before it can tell that it is
 * hidden: told that the depth is never in front of the rasterizer's
 * (pgraph_psh_depth_behind), it leaves it out by that one. The device's
 * depth bias makes it true: by the rounding of the console's depth and of
 * the device's plane, by what a pixel off adds on a slope, and by the
 * game's own offset where that is to the front.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_XBOX_NV2A_PGRAPH_DEPTH_MARGIN_H
#define HW_XBOX_NV2A_PGRAPH_DEPTH_MARGIN_H

#include <math.h>

/* In the units of a device's bias: constant in steps of the depth format,
 * slope in host pixels. float_depth is of a 32 bit float buffer, whose step
 * goes by the depth. */
static inline void pgraph_depth_margin(PGRAPHState *pg, bool float_depth,
                                       float *constant, float *slope)
{
    uint32_t raster = pgraph_reg_r(pg, NV_PGRAPH_SETUPRASTER);
    bool z16 =
        pg->surface_shape.zeta_format == NV097_SET_SURFACE_FORMAT_ZETA_Z16;

    *constant = float_depth ? -4096.0f : z16 ? -4.0f : -64.0f;
    *slope = -1.0f;
    if (raster & NV_PGRAPH_SETUPRASTER_POFFSETFILLENABLE) {
        uint32_t b = pgraph_reg_r(pg, NV_PGRAPH_ZOFFSETBIAS);
        uint32_t f = pgraph_reg_r(pg, NV_PGRAPH_ZOFFSETFACTOR);
        float bias, factor;

        memcpy(&bias, &b, 4);
        memcpy(&factor, &f, 4);
        if (bias < 0.0f) {
            /* no step to count in: all the way to the front */
            *constant = float_depth || bias < -16777216.0f ?
                            -1073741824.0f :
                            *constant + floorf(bias);
        }
        if (factor < 0.0f) {
            /* of a guest pixel, and no internal resolution has more than
             * 32 host pixels in one: the same at each */
            *slope += 32.0f * MAX(factor, -1048576.0f);
        }
    }
}

#endif
