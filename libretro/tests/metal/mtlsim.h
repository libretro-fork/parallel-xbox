#ifndef MTLSIM_H
#define MTLSIM_H

/* What air_native.py makes of the Metal renderer's shaders, the AIR itself
 * as this machine's code, and what that asks of whoever runs it
 * (../test-spv-air-gpu.c). */

#include <stddef.h>
#include <stdint.h>

/* --- what air_native.py makes of the shaders ----------------------------- */
enum
{
   MTLSIM_VERTEX_ID = 1,
   MTLSIM_VARYING,           /* index: 0 with the perspective, 1 flat, 2 on the screen; comps; name */
   MTLSIM_POSITION,
   MTLSIM_FACE,              /* whether it is the front that is seen */
   MTLSIM_BUFFER,            /* index; comps: 16 constant rows, 4 words */
   MTLSIM_TEXTURE,           /* index; comps: 0 2D, 1 3D, 2 a cube; uint */
   MTLSIM_SAMPLER,           /* index */
   MTLSIM_SIZE,              /* a point's */
   MTLSIM_TARGET,            /* index; comps; uint */
   MTLSIM_DEPTH
};

typedef struct mtlsim_arg
{
   int kind, index, comps, uint;
   const char *name;
} mtlsim_arg_t;

typedef struct mtlsim_function
{
   const char *file, *name;
   int stage;                       /* 0 vertex, 1 fragment */
   /* the library it is in, as the core made it: its size, its FNV-1a */
   unsigned lib_size;
   uint64_t lib_hash;
   /* values 16 bytes apart, the resources' pointers, the results 16
    * bytes apart */
   void (*run)(const float *in, void *const *res, float *out);
   const mtlsim_arg_t *args, *outs;
   unsigned num_args, num_outs;
} mtlsim_function_t;

/* each library air_native.py builds has these two:
 *   const mtlsim_function_t mtlsim_functions[];
 *   const unsigned mtlsim_num_functions; */

/* called by the shaders */
void mtlsim_sample(const void *texture, const void *sampler, int shape, float u, float v, float w,
      int has_level, float level, void *out);
void mtlsim_read(const void *texture, int x, int y, int level, int uint, void *out);
int mtlsim_size(const void *texture, int side, int level);
float mtlsim_derivative(int down, float x);
float mtlsim_exp2(float x);
float mtlsim_log2(float x);
void mtlsim_discard(void);
void mtlsim_expect(_Bool is);

#endif
