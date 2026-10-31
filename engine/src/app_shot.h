#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Posts the frame on screen to the payload as a BMP (in the headset: detail 1
 * = the left eye at half size, else both eyes small). 0 on success. */
int app_shot_post(int detail);

/* The frame on the panel (video and interface) as a BMP file. 0 on success. */
int app_shot_write(const char *path);

#ifdef __cplusplus
}
#endif
