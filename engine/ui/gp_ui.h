#pragma once
/*
 * Ghost Play's interface host: the PS5 React runtime (QuickJS and Embedded
 * React) running inside the player, drawn into an overlay canvas that the
 * player puts over the video. Main thread only: the menus' loop and the
 * player's loop both call gp_ui_tick once per frame.
 */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GP_UI_W 1920
#define GP_UI_H 1080

/* Opens the controller, starts the runtime and runs the interface bundle. 0 on success. */
int gp_ui_init(void);

/* One interface frame: controller input, script, layout and raster. 1 when
 * the canvas changed (it then needs compositing again), else 0. */
int gp_ui_tick(void);

/* The canvas (GP_UI_W x GP_UI_H, premultiplied 0xAABBGGRR). */
const uint32_t *gp_ui_canvas(void);

/* The interface asked to close the app (Options, or BackHandler.exitApp). */
int gp_ui_exit_requested(void);

/* A short controller rumble (0..1, seconds). */
void gp_ui_vibrate(float strength, float seconds);

void gp_ui_shutdown(void);

#ifdef __cplusplus
}
#endif
