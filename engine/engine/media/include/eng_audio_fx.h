/*
 * eng_audio_fx — what Ghost Play does to the sound between the decoders and the audio port:
 * speed (0.25x-4x, pitch kept, WSOLA), a 10-band equaliser, night mode (a compressor), boost up
 * to 200 % with a soft limiter, and the audio delay the picture is synced against.
 *
 * Interleaved float PCM at 48 kHz, up to ENG_AUDIO_MAX_CH channels. The setters run on any thread;
 * push/pull/process only on the audio output thread. At the defaults everything is bypassed.
 */
#ifndef ENG_AUDIO_FX_H
#define ENG_AUDIO_FX_H

#ifdef __cplusplus
extern "C" {
#endif

#define ENG_EQ_BANDS 10

void   eng_audio_fx_set_speed(double speed);          /* 0.25 .. 4.0 */
/* Settings > Audio > Output > Stereo: the next audio open takes a stereo port (the resampler downmixes). */
extern volatile int eng_audio_force_stereo;
double eng_audio_fx_speed(void);
void   eng_audio_fx_set_boost(int percent);           /* 100 .. 200 */
void   eng_audio_fx_set_night(int level);             /* 0 off, 1 low, 2 high */
void   eng_audio_fx_set_eq(const float *gains_db);    /* ENG_EQ_BANDS gains, -12 .. +12 dB; NULL = flat */
void   eng_audio_fx_set_delay_ms(int ms);             /* > 0: sound later than the picture */
double eng_audio_fx_delay_s(void);

/* Anything to do besides passing blocks through. */
int  eng_audio_fx_active(void);
/* After a seek or an open: drops buffered audio and filter state. */
void eng_audio_fx_reset(void);

/* The time-stretcher. Push decoded frames; pull returns the frames written (0 until enough input).
 * pull_ready says how many frames could be pulled now. */
void eng_audio_stretch_push(const float *in, int frames, int channels);
int  eng_audio_stretch_ready(void);
int  eng_audio_stretch_pull(float *out, int frames, int channels);

/* Equaliser, night mode, boost and limiter, in place. */
void eng_audio_fx_process(float *buf, int frames, int channels);

#ifdef __cplusplus
}
#endif
#endif
