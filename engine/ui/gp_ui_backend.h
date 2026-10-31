#pragma once
/* The interface's pixels for the player's overlay layer (gp_ui_backend.c). */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Registers the backend with Embedded React; the canvas is width x height. */
int gp_ui_backend_init(int width, int height);

/* Premultiplied 0xAABBGGRR, the overlay layer's format; zero where the video shows. */
const uint32_t *gp_ui_backend_canvas(void);

/* The rows redrawn since the last call: 1 and [y0, y1), or 0 when none were. */
int gp_ui_backend_take_dirty(int *y0, int *y1);

void gp_ui_backend_destroy(void);

#ifdef __cplusplus
}
#endif
