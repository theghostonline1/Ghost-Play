#pragma once
/*
 * gp_bridge - Ghost Play's own native module for the interface (globalThis.__ghost):
 * __ghost.call(name, argsJson) returns a JSON string. It queues what the
 * interface asks the player for, hands back the player's state, and lists the
 * console's drives and folders. Everything runs on the main thread: the
 * interface calls in during gp_ui_tick, and the menus' loop and the player's
 * loop read the queue right after.
 */
#ifdef __cplusplus
extern "C" {
#endif

/* What the interface asks the playing title to do (gp_bridge_next_command). */
enum {
    GP_CMD_TOGGLE_PAUSE = 1,
    GP_CMD_SEEK,          /* value = seconds */
    GP_CMD_SEEK_BY,       /* value = seconds, signed */
    GP_CMD_STOP,
    GP_CMD_AUDIO,         /* index = audio track */
    GP_CMD_SUBTITLE,      /* index = subtitle track, -1 off */
    GP_CMD_SUBTITLE_DELAY,/* value = ms */
    GP_CMD_VIEW_MODE,     /* index = 0 fit, 1 fill, 2 stretch */
    GP_CMD_OSD,           /* index = 1 while the controls show (subtitles lift above them) */
    GP_CMD_SUBTITLE_STYLE,/* index = size % << 8 | colour << 4 | edge << 1 | raised (gp_bridge.cpp) */
};

typedef struct gp_cmd {
    int kind;
    int index;
    double value;
} gp_cmd;

/* The play request the interface queued (JSON for app_player_run), or 0. Free it. */
char *gp_bridge_take_open(void);

/* The next queued command: 1 and *out, or 0 when the queue is empty. */
int gp_bridge_next_command(gp_cmd *out);

/* The player's state for player.state (JSON), and whether a title is playing. */
void gp_bridge_set_state(const char *json);
void gp_bridge_set_playing(int playing);

/* Whether the interface wants the controls' room kept clear of subtitles. */
int gp_bridge_osd_visible(void);

#ifdef __cplusplus
}
struct JSContext;
void gp_bridge_install(JSContext *ctx);
#endif
