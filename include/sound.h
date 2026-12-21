/* sound.h — clean-C sound engine (batch 11, docs/SOUND.md).
 *
 * Retail model (evidence in docs/ghidra-evidence/sound.c,
 * sound2.c): a hardcoded + .odl-registered sfx table (stride
 * 0x18: name, ?, channels, min, max, loop; handler
 * 0x004076f0, cap 80 entries), one DirectSound3D buffer per
 * channel (init 0x0048b450 -> 0x0048bba0, total channels
 * capped at 80), positional play at an object (0x0048c790),
 * non-positional play (0x0048c460), a separate speech buffer
 * fed from wavs\stream\<name>.wav (0x0048b590, volume
 * -500 hundredths of a dB), and CD music over MCI cdaudio
 * (0x00425f30 open, 0x004260a0 play track, 0x00426180 stop,
 * 0x004261c0 pause/resume, 0x00426230 close) which the GOG
 * win32.dll shim maps to music/TrackNN.ogg.
 *
 * This engine mirrors that shape in portable C: sample cache,
 * sfx registry with per-entry channel caps, an 80-voice pool,
 * positional attenuation/pan, one speech voice, and a streamed
 * Ogg music voice (libvorbisfile when available).  Rendering
 * is a pure pull function so headless tests can verify timing
 * and levels without an audio device; SDL output lives in
 * src/main_sdl.c.  Module name is ours.
 */
#ifndef SOUND_H
#define SOUND_H

#include "vm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SOUND_RATE 44100
#define SOUND_MAX_VOICES 80   /* retail total-channel cap */
#define SOUND_MAX_SFX 80      /* retail sfx-table cap */

typedef struct {
    char *name;               /* owned, as registered */
    float *data;              /* interleaved, native rate */
    long frames;
    int channels;             /* 1 or 2 */
    int rate;
} SoundSample;

typedef struct {
    char *name;               /* owned */
    int channels;             /* retail table +8 */
    long min_dist;            /* retail table +0xc */
    long max_dist;            /* retail table +0x10 */
    int loop;                 /* retail table +0x14 */
    SoundSample *sample;      /* loaded lazily, owned by cache */
    int missing;              /* wav not found / unreadable */
    int hardcoded;            /* one of the 7 retail defaults */
} SoundSfx;

typedef struct {
    int active;
    int entry;                /* sfx registry index, -1 speech */
    SoundSample *sample;
    double pos_frames;        /* playhead in sample frames */
    double pos[3];            /* world position (y negative-up) */
    int has_pos;              /* 0 = non-positional (0x0048c460) */
    int loop;
    int object_id;            /* owning object, 0 = none */
    int engine;               /* operate-driven loop voice */
    double gain;              /* extra gain (speech -5 dB) */
} SoundVoice;

typedef struct SoundEngine {
    char *app_root;           /* owned */
    SoundSfx *entries;
    int nentries, entries_cap;
    SoundSample **cache;      /* owned samples */
    int ncache, cache_cap;
    SoundVoice voices[SOUND_MAX_VOICES];
    SoundVoice speech;        /* separate speech channel */
    /* Music stream (Ogg via libvorbisfile when built in). */
    void *music_file;         /* OggVorbis_File*, opaque here */
    int music_track;          /* CD track playing, 0 = none */
    int music_paused;         /* MCI pause toggle 0x004261c0 */
    unsigned speaker_config;  /* SetSpeakerConfig 0x0048be90:
                                 geometry<<16 | speaker type */
    int music_channels;
    int music_rate;
    long music_frames;        /* decoded music frames rendered */
    int music_loops;          /* times the track wrapped */
    float music_buf[4096 * 2]; /* decoded-but-unrendered */
    long music_buf_frames, music_buf_pos;
    /* Listener (retail 3D listener 0x0048c0a0). */
    double listener_pos[3];
    double listener_fwd[3];
    double listener_up[3];
    /* Config gates: retail -nosound / -nocd / -no3dsound
     * switches and the music/speech option globals
     * (0x004d59bc / 0x004ba7c8). */
    int enabled;              /* master (-nosound clears) */
    int music_enabled;        /* -nocd clears */
    int speech_enabled;
    int positional;           /* -no3dsound clears */
    double master_gain;       /* headroom (inference) */
    /* Stats for tests/reports. */
    long voices_started;
    long voices_dropped;      /* no free channel */
    long voices_stolen;       /* farthest-voice steals
                                 (retail 0x0048c9c0) */
    long missing_samples;
    long speech_started;
    long speech_suppressed;  /* 40-frame repeat suppression
                                (retail 0x0048b590) */
    char last_speech_name[64];
    long last_speech_frame;  /* game frame of last accepted
                                speech; -1000 initially */
    long frame;              /* game frames consumed */
    long engine_started;
    long rendered_frames;
    long clipped_samples;     /* post-master |x| > 1 clamped */
    double peak_pre;          /* peak before clamp */
} SoundEngine;

void sound_init(SoundEngine *e, const char *app_root);
void sound_free(SoundEngine *e);

/* Register the 7 hardcoded retail sfx entries plus every
 * distinct .odl sfx definition in types (retail dedups on
 * name+channels+min+max+loop, 0x004076f0).  Returns entries. */
int sound_register_types(SoundEngine *e, const VmTypes *types);
int sound_find_sfx(SoundEngine *e, const char *name);

/* Load a PCM wav (8/16-bit, mono/stereo) into a sample.
 * Returns 1 on success.  Used by the cache and the census
 * test; caller frees with sound_sample_free. */
int sound_wav_load(const char *path, SoundSample *out);
void sound_sample_free(SoundSample *s);
/* Duration in 30 fps game frames, ceil(seconds * 30). */
long sound_sample_game_frames(const SoundSample *s);

/* Positional play (retail 0x0048c790): pos may be NULL for
 * non-positional (0x0048c460).  object_id ties the voice to
 * an object for stop-on-destroy/setsfx.  Returns 1 started. */
int sound_play_sfx(SoundEngine *e, const char *name,
                   const double pos[3], int object_id);
/* Speech channel (retail 0x0048b590): wavs/stream/<name>.wav,
 * replaces any current speech.  Returns duration in game
 * frames, or 0 when missing/disabled. */
long sound_play_speech(SoundEngine *e, const char *name);
void sound_stop_speech(SoundEngine *e);
int sound_speech_busy(SoundEngine *e);
/* CD track (retail 0x004260a0 via MCI cdaudio; GOG shim maps
 * to music/TrackNN.ogg).  Track 1 is the data track. */
int sound_play_cd_track(SoundEngine *e, int track);
void sound_stop_music(SoundEngine *e);
/* Music pause/resume toggle (retail 0x004261c0: MCI
 * pause 0x809 / play 0x806 on the open device, flag
 * DAT_004d6c24; no-op with no device/track).  Returns
 * the new paused state.  Options reset (0x00449800)
 * resumes when paused. */
int sound_music_pause_toggle(SoundEngine *e);
/* Sfx volume gain (batch 60): retail audio page volume
 * 0..100 indexes the DirectSound attenuation table at
 * 0x004c6338 (hundredths of a dB, -10000..0) passed to
 * the primary buffer SetVolume.  Returns the linear
 * amplitude 10^(dB/20); callers apply their own
 * headroom. */
double sound_sfx_volume_gain(int volume);
/* Speaker config (retail 0x0048be90: IDirectSound
 * SetSpeakerConfig, geometry<<16 | type; applied from
 * config load 0x0046ed10).  Stored only — our mixer is
 * stereo (named deviation).  Returns packed value. */
unsigned sound_set_speaker_config(SoundEngine *e, int type,
                                  int geometry);
/* Sound shutdown (retail 0x0048bb30: stop channels
 * 0x0048bf20, release the three COM objects,
 * CoUninitialize, clear the init flag).  Idempotent;
 * sound_free calls it. */
void sound_shutdown(SoundEngine *e);
/* Stop every voice owned by an object (retail 0x0048c690 /
 * 0x0048c6e0 channel stops). */
void sound_stop_object(SoundEngine *e, int object_id);
/* Stop all sfx channels + speech (retail 0x0048cba0). */
void sound_stop_all(SoundEngine *e);

/* Attenuation/pan for a world position: DirectSound3D-style
 * gain = min_dist / clamp(dist, min_dist, max_dist) with
 * equal-power pan from the listener right vector (formula
 * labelled inference in docs/SOUND.md). */
void sound_positional(SoundEngine *e, const SoundSfx *entry,
                      const double pos[3], double *gain,
                      double *pan);

/* Per-frame glue: consume presentation events (speech, CD
 * track, dosound, phasestart, setsfx), sync operate-driven
 * engine loops and the listener from the VM.  Caller clears
 * the present event queue afterwards. */
void sound_consume_events(SoundEngine *e, Vm *vm);
void sound_sync(SoundEngine *e, Vm *vm);
/* VmFireFn hook: weapon-type sfx at the shooter (retail fire
 * 0x00446070 -> positional play 0x0048c790). */
void sound_fire_hook(Vm *vm, VmObject *shooter,
                     VmObject *target, int secondary, void *ctx);

/* Render interleaved stereo float at SOUND_RATE.  Pure pull:
 * no device access, safe for headless tests. */
void sound_render(SoundEngine *e, float *out, long frames);
/* Write interleaved stereo float as 16-bit PCM wav. */
int sound_wav_write(const char *path, const float *data,
                    long frames);

#ifdef __cplusplus
}
#endif
#endif /* SOUND_H */
