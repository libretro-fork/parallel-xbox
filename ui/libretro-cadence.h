/* Exact frontend and guest-vblank cadence; no host-clock pacing. */
#ifndef LIBRETRO_CADENCE_H
#define LIBRETRO_CADENCE_H
#include <stdint.h>
#include <stdbool.h>
typedef struct LRFrameCadence {
    unsigned fps;
    int64_t ns9;
    int32_t samples15;
} LRFrameCadence;
static inline bool lr_cadence_valid(unsigned fps)
{
    return !fps || fps == 60 || fps == 90 || fps == 120;
}
static inline LRFrameCadence lr_cadence(unsigned fps)
{
    switch (fps) {
    case 60:
        return (LRFrameCadence){60, 150000000, 12000};
    case 90:
        return (LRFrameCadence){90, 100000000, 8000};
    case 120:
        return (LRFrameCadence){120, 75000000, 6000};
    default:
        return (LRFrameCadence){0, 150150000, 12012};
    }
}
static inline int64_t lr_cadence_step_ns(unsigned fps, int32_t *rem)
{
    int64_t n = lr_cadence(fps).ns9 + *rem;
    *rem = n % 9;
    return n / 9;
}
static inline int lr_cadence_step_audio(unsigned fps, int32_t *rem)
{
    int32_t n = lr_cadence(fps).samples15 + *rem;
    *rem = n % 15;
    return n / 15;
}
static inline double lr_cadence_fps(unsigned fps)
{
    return fps ? (double)fps : 60000.0 / 1001.0;
}
unsigned libretro_doa3_accepted_fps(void);
unsigned libretro_doa3_effective_fps(void);
void libretro_doa3_invalidate_cadence(void);
int64_t libretro_guest_vblank_interval_ns(void);
#endif
