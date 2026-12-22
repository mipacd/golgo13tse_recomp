#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Pinned KOS adapter. Complete every surface before starting another scene.
   Rows/columns are bounded by the initialized 640x480 TA; no software drawing. */
int golgo_pvr_begin_linear_surface(uint32_t address, unsigned width, unsigned height);
int golgo_pvr_finish_linear_surface(void);
unsigned golgo_pvr_linear_surfaces(void);
#ifdef __cplusplus
}
#endif
