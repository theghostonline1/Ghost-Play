/* eng_passthrough.h - HDMI bitstream output (passthrough) for Dolby and DTS audio.
 *
 * The compressed track goes to the TV or receiver untouched, packed into IEC 61937 bursts on an
 * HDMI bitstream port. Route (console measurements, firmware 12.70, PS5-Audio-Passthrough-Research):
 * sceAudioOutExOpen(0xFF, mode) then sceAudioOutExConfigureOutput(0, 0, mode, 1, 0) for AC-3,
 * E-AC-3 and DTS; sceAudioOutSysOpen(0xFF, 5) then sceAudioOutSysConfigureOutput(1, 0, 5, 1, 0)
 * for TrueHD as MAT; sceAudioOutExConfigureOutput(0, 0, 0xFF, 0xFF, 0) puts PCM back.
 *
 * Threads: begin/end on the player's open/close, push from the audio decode thread, output from
 * the audio output thread. Every grain written is 256 samples of 48 kHz media time. */
#ifndef ENG_PASSTHROUGH_H
#define ENG_PASSTHROUGH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { ENG_PT_AC3 = 1, ENG_PT_EAC3 = 2, ENG_PT_DTS = 4, ENG_PT_TRUEHD = 8 };

/* The formats the viewer allows (ENG_PT_* bits), read at the next begin. */
void eng_pt_set_allowed(int mask);

/* The allowed formats changed during a title: the next audio switch reopens even the track that
 * is playing (taken once by eng_pt_take_reopen). */
void eng_pt_request_reopen(void);
int  eng_pt_take_reopen(void);

/* The HDMI sink's name and the ENG_PT_* formats it lists, as JSON for the interface:
 * {"name":"...","formats":["AC-3",...],"mask":n}. Queried when called. */
const char *eng_pt_sink_json(void);

/* At audio open: 1 when this codec now goes out as a bitstream, 0 to decode to PCM. */
int  eng_pt_begin(int av_codec_id);
/* At audio close: lead-out, close the port, PCM back on HDMI. */
void eng_pt_end(void);
/* A seek: bursts packed before it are dropped. */
void eng_pt_flush(void);

int  eng_pt_active(void);
/* The format name while active ("Dolby Digital", ...), "" otherwise. */
const char *eng_pt_name(void);

/* One compressed packet from the demuxer. */
void eng_pt_push(const uint8_t *data, int size);
/* Grains packed and waiting. */
int  eng_pt_queued(void);
/* Writes one grain to the port; blocks for its duration. 1 = media, 0 = a null burst (nothing
 * waiting, or `media` 0 while paused), -1 = not active. */
int  eng_pt_output(int media);

#ifdef __cplusplus
}
#endif
#endif
