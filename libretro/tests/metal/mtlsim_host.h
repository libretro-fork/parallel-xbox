/* What a host has of the stand-in for Metal (mtlsim.c)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MTLSIM_HOST_H
#define MTLSIM_HOST_H

/* objects; id is what it is in Objective-C */
#include <objc/message.h>

id mtlsim_device(void);
/* The texture's first level, as the bytes it has, behind all that was
 * committed on the queue before the call. 0: it is none a frontend could
 * show. */
int mtlsim_texture_size(id texture, unsigned *w, unsigned *h);
void mtlsim_texture_read(id queue, id texture, unsigned w, unsigned h,
                         unsigned char *out);
/* what was committed on the queue so far, waited for */
void mtlsim_finish(id queue);

typedef struct MtlsimCounts {
    unsigned errors;   /* what Metal would not have taken */
    unsigned alive;    /* objects nobody let go of */
    unsigned waits;    /* for a command buffer that was not through */
    unsigned passes, draws, pipelines;
    unsigned at_draw;  /* pipeline states made by a thread that encodes */
} MtlsimCounts;
void mtlsim_counts(MtlsimCounts *out);

#endif
