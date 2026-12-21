/* sound.c — clean-C sound engine (batch 11, docs/SOUND.md).
 *
 * Written from retail behaviour evidence (Ghidra pseudocode
 * in docs/ghidra-evidence/sound.c / sound2.c is analysis
 * only, never copied here): sfx table + registration
 * 0x004076f0, channel allocation 0x0048b450/0x0048b960,
 * DirectSound init 0x0048bba0, 3D listener update
 * 0x0048c0a0, positional play 0x0048c790, non-positional
 * play 0x0048c460, speech 0x0048b590/0x0048b520, sample
 * loaders 0x00428510 (wavs\<name>.wav) and 0x00428400
 * (wavs\stream\<name>.wav), CD/MCI 0x00425f30..0x00426230.
 * Module name is ours; only d3dmain.c is evidenced original.
 */
#include "sound.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef HAVE_VORBISFILE
#include <vorbis/vorbisfile.h>
#endif

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) !=
            tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* ------------------------------------------------------------------ */
/* Wav loading.  Shipped census: all 168 files are PCM
 * 22050 Hz mono 16-bit (55 in wavs/, 113 speech in
 * wavs/stream/); the loader also accepts 8-bit and stereo
 * so user data does not have to match the census. */

static unsigned rd16(const unsigned char *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static unsigned long rd32(const unsigned char *p)
{
    return p[0] | ((unsigned long)p[1] << 8) |
           ((unsigned long)p[2] << 16) |
           ((unsigned long)p[3] << 24);
}

int sound_wav_load(const char *path, SoundSample *out)
{
    FILE *f;
    long size, i;
    unsigned char *buf;
    int format = 0, channels = 0, rate = 0, bits = 0;
    const unsigned char *data = NULL;
    long data_bytes = 0;

    memset(out, 0, sizeof *out);
    f = fopen(path, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)size + 1);
    if (!buf || size < 44 ||
        fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    if (memcmp(buf, "RIFF", 4) != 0 ||
        memcmp(buf + 8, "WAVE", 4) != 0) {
        free(buf);
        return 0;
    }
    for (i = 12; i + 8 <= size;) {
        unsigned long chunk = rd32(buf + i + 4);
        if (memcmp(buf + i, "fmt ", 4) == 0 && chunk >= 16 &&
            i + 8 + 16 <= size) {
            format = (int)rd16(buf + i + 8);
            channels = (int)rd16(buf + i + 10);
            rate = (int)rd32(buf + i + 12);
            bits = (int)rd16(buf + i + 22);
        } else if (memcmp(buf + i, "data", 4) == 0) {
            data = buf + i + 8;
            data_bytes = (long)chunk;
            if (i + 8 + data_bytes > size)
                data_bytes = size - (i + 8);
        }
        i += 8 + (long)chunk + (long)(chunk & 1);
    }
    if (format != 1 || channels < 1 || channels > 2 ||
        rate <= 0 || (bits != 8 && bits != 16) || !data) {
        free(buf);
        return 0;
    }
    out->channels = channels;
    out->rate = rate;
    out->frames = data_bytes / (channels * (bits / 8));
    out->data = malloc((size_t)out->frames * channels *
                       sizeof(float));
    if (!out->data) {
        free(buf);
        return 0;
    }
    for (i = 0; i < out->frames * channels; i++) {
        if (bits == 16) {
            int v = (int)rd16(data + i * 2);
            if (v >= 32768)
                v -= 65536;
            out->data[i] = v / 32768.0f;
        } else {
            out->data[i] = (data[i] - 128) / 128.0f;
        }
    }
    out->name = xstrdup(path);
    free(buf);
    return 1;
}

void sound_sample_free(SoundSample *s)
{
    if (!s)
        return;
    free(s->name);
    free(s->data);
    memset(s, 0, sizeof *s);
}

long sound_sample_game_frames(const SoundSample *s)
{
    if (!s || s->rate <= 0)
        return 0;
    return (long)ceil((double)s->frames * 30.0 / s->rate);
}

int sound_wav_write(const char *path, const float *data,
                    long frames)
{
    FILE *f = fopen(path, "wb");
    unsigned char hdr[44];
    long i, bytes = frames * 4;
    if (!f)
        return 0;
    memset(hdr, 0, sizeof hdr);
    memcpy(hdr, "RIFF", 4);
    hdr[4] = (unsigned char)(36 + bytes);
    hdr[5] = (unsigned char)((36 + bytes) >> 8);
    hdr[6] = (unsigned char)((36 + bytes) >> 16);
    hdr[7] = (unsigned char)((36 + bytes) >> 24);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    hdr[16] = 16;
    hdr[20] = 1;                    /* PCM */
    hdr[22] = 2;                    /* stereo */
    hdr[24] = (unsigned char)SOUND_RATE;
    hdr[25] = (unsigned char)(SOUND_RATE >> 8);
    hdr[26] = (unsigned char)(SOUND_RATE >> 16);
    hdr[28] = (unsigned char)(SOUND_RATE * 4);
    hdr[29] = (unsigned char)((SOUND_RATE * 4) >> 8);
    hdr[30] = (unsigned char)((SOUND_RATE * 4) >> 16);
    hdr[32] = 4;
    hdr[34] = 16;
    memcpy(hdr + 36, "data", 4);
    hdr[40] = (unsigned char)bytes;
    hdr[41] = (unsigned char)(bytes >> 8);
    hdr[42] = (unsigned char)(bytes >> 16);
    hdr[43] = (unsigned char)(bytes >> 24);
    fwrite(hdr, 1, 44, f);
    for (i = 0; i < frames * 2; i++) {
        double v = data[i];
        short s;
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        s = (short)(v * 32767);
        fputc(s & 0xff, f);
        fputc((s >> 8) & 0xff, f);
    }
    fclose(f);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Sample cache: wavs/<name>.wav and wavs/stream/<name>.wav,
 * case-insensitive file match like the Windows filesystem
 * retail ran on (speech names in data are lower-case, files
 * are capitalised). */

static SoundSample *cache_load(SoundEngine *e, const char *dir,
                               const char *name)
{
    char path[1024], want[512];
    DIR *d;
    struct dirent *de;
    SoundSample *s;
    int i;

    snprintf(want, sizeof want, "%s.wav", name);
    for (i = 0; i < e->ncache; i++)
        if (ci_equal(e->cache[i]->name, want) &&
            strstr(e->cache[i]->name, dir))
            return e->cache[i];
    snprintf(path, sizeof path, "%s/%s/%s", e->app_root, dir,
             want);
    s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    if (!sound_wav_load(path, s)) {
        /* Case-insensitive directory scan. */
        char dirpath[1024];
        int found = 0;
        snprintf(dirpath, sizeof dirpath, "%s/%s", e->app_root,
                 dir);
        d = opendir(dirpath);
        if (d) {
            while ((de = readdir(d)) != NULL) {
                if (ci_equal(de->d_name, want)) {
                    snprintf(path, sizeof path, "%s/%s/%s",
                             e->app_root, dir, de->d_name);
                    found = sound_wav_load(path, s);
                    break;
                }
            }
            closedir(d);
        }
        if (!found) {
            free(s);
            e->missing_samples++;
            return NULL;
        }
    }
    free(s->name);
    {
        char key[1024];
        snprintf(key, sizeof key, "%s/%s", dir, want);
        s->name = xstrdup(key);
    }
    if (e->ncache == e->cache_cap) {
        int cap = e->cache_cap ? e->cache_cap * 2 : 32;
        e->cache = realloc(e->cache,
                           (size_t)cap * sizeof *e->cache);
        e->cache_cap = cap;
    }
    e->cache[e->ncache++] = s;
    return s;
}

/* ------------------------------------------------------------------ */
/* Sfx registry.  Retail table starts with 7 hardcoded
 * entries (read from .data at 0x004ceef8, stride 0x18);
 * .odl sfx definitions append, deduped on the full tuple
 * (0x004076f0); >80 entries is fatal in retail ("Too many
 * sound effects"), total channels >80 likewise
 * (0x0048b450 "too many channels used").  We warn-count
 * instead of dying. */

static const struct {
    const char *name;
    int channels;
    long min_dist, max_dist;
    int loop;
} hardcoded_sfx[] = {
    { "EXPLODE1", 1, 2000, 17000, 0 },
    { "EXPLODE2", 1, 2000, 17000, 0 },
    { "EXPLODE3", 1, 2000, 17000, 0 },
    { "EXPLODE4", 1, 2000, 17000, 0 },
    { "WARNING1", 1, 400, 2000, 1 },
    { "WARNING2", 1, 400, 2000, 2 },
    { "COLLIDE", 1, 400, 2000, 0 },
};

static int register_sfx(SoundEngine *e, const char *name,
                        int channels, long min_dist,
                        long max_dist, int loop, int hardcoded)
{
    int i;
    SoundSfx *en;
    for (i = 0; i < e->nentries; i++) {
        en = &e->entries[i];
        if (strcmp(en->name, name) == 0 &&
            en->channels == channels &&
            en->min_dist == min_dist &&
            en->max_dist == max_dist && en->loop == loop)
            return i;
    }
    if (e->nentries >= SOUND_MAX_SFX)
        return -1;
    if (e->nentries == e->entries_cap) {
        int cap = e->entries_cap ? e->entries_cap * 2 : 32;
        e->entries = realloc(e->entries,
                             (size_t)cap * sizeof *e->entries);
        e->entries_cap = cap;
    }
    en = &e->entries[e->nentries];
    memset(en, 0, sizeof *en);
    en->name = xstrdup(name);
    en->channels = channels < 1 ? 1 : channels;
    en->min_dist = min_dist;
    en->max_dist = max_dist;
    en->loop = loop;
    en->hardcoded = hardcoded;
    return e->nentries++;
}

void sound_init(SoundEngine *e, const char *app_root)
{
    size_t i;
    memset(e, 0, sizeof *e);
    e->app_root = xstrdup(app_root ? app_root : ".");
    e->enabled = 1;
    e->music_enabled = 1;
    e->speech_enabled = 1;
    e->positional = 1;
    e->master_gain = 0.5;   /* headroom, inference */
    e->last_speech_frame = -1000;
    e->listener_fwd[2] = 1;
    e->listener_up[1] = 1;
    for (i = 0; i < sizeof hardcoded_sfx /
                        sizeof hardcoded_sfx[0]; i++)
        register_sfx(e, hardcoded_sfx[i].name,
                     hardcoded_sfx[i].channels,
                     hardcoded_sfx[i].min_dist,
                     hardcoded_sfx[i].max_dist,
                     hardcoded_sfx[i].loop, 1);
}

int sound_register_types(SoundEngine *e, const VmTypes *types)
{
    int i;
    if (!types)
        return e->nentries;
    for (i = 0; i < types->ntypes; i++) {
        VmType *t = types->types[i];
        if (t->sfx)
            register_sfx(e, t->sfx, t->sfx_channels,
                         t->sfx_min, t->sfx_max, t->sfx_loop,
                         0);
    }
    return e->nentries;
}

int sound_find_sfx(SoundEngine *e, const char *name)
{
    int i, fallback = -1;
    if (!name)
        return -1;
    for (i = 0; i < e->nentries; i++) {
        if (strcmp(e->entries[i].name, name) == 0)
            return i;
        if (fallback < 0 && ci_equal(e->entries[i].name, name))
            fallback = i;
    }
    return fallback;
}

static SoundSample *entry_sample(SoundEngine *e, SoundSfx *en)
{
    if (!en->sample && !en->missing) {
        en->sample = cache_load(e, "wavs", en->name);
        if (!en->sample)
            en->missing = 1;
    }
    return en->sample;
}

/* ------------------------------------------------------------------ */
/* Voices. */

static int active_for_entry(SoundEngine *e, int entry)
{
    int i, n = 0;
    for (i = 0; i < SOUND_MAX_VOICES; i++)
        if (e->voices[i].active && e->voices[i].entry == entry)
            n++;
    return n;
}

static double voice_dist2(SoundEngine *e, const double pos[3])
{
    double dx = pos[0] - e->listener_pos[0];
    double dy = pos[1] - e->listener_pos[1];
    double dz = pos[2] - e->listener_pos[2];
    return dx * dx + dy * dy + dz * dz;
}

/* Voice allocation (retail 0x0048c9c0, batch 19): per-entry
 * channel cap; when the cap is full and the new sound is
 * positional and closer than the farthest active voice of
 * the entry, steal that voice.  Retail also dedupes the
 * same object and range-checks against max_dist before
 * allocating; range check here drops positional sounds
 * beyond max_dist only when stealing would be needed
 * (nearer behaviour unchanged from batch 11). */
static SoundVoice *alloc_voice(SoundEngine *e, int entry,
                               const double pos[3])
{
    int i;
    if (active_for_entry(e, entry) >=
        e->entries[entry].channels) {
        SoundVoice *far = NULL;
        double far_d2 = -1, new_d2;
        if (!pos)
            return NULL;
        new_d2 = voice_dist2(e, pos);
        for (i = 0; i < SOUND_MAX_VOICES; i++) {
            double d2;
            if (!e->voices[i].active ||
                e->voices[i].entry != entry ||
                !e->voices[i].has_pos || e->voices[i].engine)
                continue;
            d2 = voice_dist2(e, e->voices[i].pos);
            if (d2 > far_d2) {
                far_d2 = d2;
                far = &e->voices[i];
            }
        }
        if (far && new_d2 < far_d2) {
            e->voices_stolen++;
            return far;
        }
        return NULL;
    }
    for (i = 0; i < SOUND_MAX_VOICES; i++)
        if (!e->voices[i].active)
            return &e->voices[i];
    return NULL;
}

static int play_entry(SoundEngine *e, int idx,
                      const double pos[3], int object_id,
                      int engine)
{
    SoundSfx *en;
    SoundSample *s;
    SoundVoice *v;
    if (!e->enabled || idx < 0)
        return 0;
    en = &e->entries[idx];
    s = entry_sample(e, en);
    if (!s)
        return 0;
    v = alloc_voice(e, idx, pos);
    if (!v) {
        e->voices_dropped++;
        return 0;
    }
    memset(v, 0, sizeof *v);
    v->active = 1;
    v->entry = idx;
    v->sample = s;
    v->loop = en->loop != 0;
    v->object_id = object_id;
    v->engine = engine;
    v->gain = 1.0;
    if (pos) {
        v->has_pos = 1;
        v->pos[0] = pos[0];
        v->pos[1] = pos[1];
        v->pos[2] = pos[2];
    }
    e->voices_started++;
    if (engine)
        e->engine_started++;
    return 1;
}

int sound_play_sfx(SoundEngine *e, const char *name,
                   const double pos[3], int object_id)
{
    return play_entry(e, sound_find_sfx(e, name), pos,
                      object_id, 0);
}

long sound_play_speech(SoundEngine *e, const char *name)
{
    SoundSample *s;
    if (!e->enabled || !e->speech_enabled || !name)
        return 0;
    /* Repeat suppression (retail 0x0048b590, batch 15):
     * same name (case-insensitive) within 40 game frames
     * of the last accepted speech is dropped and does not
     * update the timestamp; the timestamp/name are stored
     * before playback is attempted, so a missing file
     * still suppresses repeats.  A different name
     * interrupts immediately. */
    if (e->frame - e->last_speech_frame < 40 &&
        strcasecmp(e->last_speech_name, name) == 0) {
        e->speech_suppressed++;
        return 0;
    }
    snprintf(e->last_speech_name, sizeof e->last_speech_name,
             "%s", name);
    e->last_speech_frame = e->frame;
    s = cache_load(e, "wavs/stream", name);
    if (!s)
        return 0;
    memset(&e->speech, 0, sizeof e->speech);
    e->speech.active = 1;
    e->speech.entry = -1;
    e->speech.sample = s;
    /* Retail SetVolume(-500) hundredths of a dB (0x0048b590)
     * = -5 dB. */
    e->speech.gain = pow(10.0, -5.0 / 20.0);
    e->speech_started++;
    return sound_sample_game_frames(s);
}

void sound_stop_speech(SoundEngine *e)
{
    e->speech.active = 0;
}

int sound_speech_busy(SoundEngine *e)
{
    return e->speech.active;
}

void sound_stop_object(SoundEngine *e, int object_id)
{
    int i;
    if (!object_id)
        return;
    for (i = 0; i < SOUND_MAX_VOICES; i++)
        if (e->voices[i].active &&
            e->voices[i].object_id == object_id)
            e->voices[i].active = 0;
}

/* Stop all channels (retail 0x0048cba0): every sfx voice
 * stops and playing flags clear; speech channel too. */
void sound_stop_all(SoundEngine *e)
{
    int i;
    for (i = 0; i < SOUND_MAX_VOICES; i++)
        e->voices[i].active = 0;
    e->speech.active = 0;
}

/* ------------------------------------------------------------------ */
/* Positional gain/pan.  Retail hands min/max to
 * DirectSound3D (DS3DBUFFER flMinDistance/flMaxDistance in
 * the parameter templates at 0x004cf930/0x004cf970, mode
 * from the loop/3D flags); the exact DS3D curve is
 * gain = min/dist between min and max, flat inside min,
 * floored at min/max beyond max.  Pan is ours (equal
 * power from the listener right vector) — inference. */

void sound_positional(SoundEngine *e, const SoundSfx *entry,
                      const double pos[3], double *gain,
                      double *pan)
{
    double d[3], dist, right[3], rl;
    int i;
    *gain = 1.0;
    *pan = 0.0;
    if (!e->positional || !pos)
        return;
    for (i = 0; i < 3; i++)
        d[i] = pos[i] - e->listener_pos[i];
    d[1] = -d[1];   /* world y is negative-up */
    dist = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (entry) {
        double mn = entry->min_dist > 0 ? entry->min_dist : 1;
        double mx = entry->max_dist > mn ? entry->max_dist : mn;
        double clamped = dist < mn ? mn
                         : dist > mx ? mx : dist;
        *gain = mn / clamped;
    }
    /* right = up x forward (x right, y up, z forward). */
    right[0] = e->listener_up[1] * e->listener_fwd[2] -
               e->listener_up[2] * e->listener_fwd[1];
    right[1] = e->listener_up[2] * e->listener_fwd[0] -
               e->listener_up[0] * e->listener_fwd[2];
    right[2] = e->listener_up[0] * e->listener_fwd[1] -
               e->listener_up[1] * e->listener_fwd[0];
    rl = sqrt(right[0] * right[0] + right[1] * right[1] +
              right[2] * right[2]);
    if (rl > 0 && dist > 0)
        *pan = (d[0] * right[0] + d[1] * right[1] +
                d[2] * right[2]) / (rl * dist);
    if (*pan > 1) *pan = 1;
    if (*pan < -1) *pan = -1;
}

/* ------------------------------------------------------------------ */
/* CD music.  Retail opens MCI "cdaudio" (0x00425f30), plays
 * one track from/to track+1 with notify (0x004260a0 flags
 * 0xd), pause/resume toggle 0x004261c0, stop 0x00426180,
 * close 0x00426230.  The GOG win32.dll shim intercepts the
 * MCI calls and plays music/TrackNN.ogg instead (track 1 is
 * the data track; shipped files are Track02..Track12).
 * We decode the Ogg directly and loop the single track;
 * retail loop-on-notify handling is unknown, so looping is
 * labelled inference. */

void sound_stop_music(SoundEngine *e)
{
#ifdef HAVE_VORBISFILE
    if (e->music_file) {
        ov_clear((OggVorbis_File *)e->music_file);
        free(e->music_file);
        e->music_file = NULL;
    }
#endif
    e->music_track = 0;
    e->music_paused = 0;
    e->music_buf_frames = 0;
    e->music_buf_pos = 0;
}

/* Music pause/resume toggle (retail 0x004261c0): with
 * the MCI device open, paused -> play (0x806) and clear
 * the flag, playing -> pause (0x809) and set it.  Ours
 * gates the Ogg render; track/position are kept. */
int sound_music_pause_toggle(SoundEngine *e)
{
    if (!e || !e->music_track)
        return e ? e->music_paused : 0;
    e->music_paused = !e->music_paused;
    return e->music_paused;
}

/* Sfx volume attenuation table (retail .data
 * 0x004c6338, 101 entries, hundredths of a dB): the
 * audio page (0x00460e50) and options init
 * (0x00449800) pass table[volume] to the primary
 * buffer SetVolume (vtable +0x3c).  Note the jump at
 * volume 20 (-2200 -> -800) is retail's own. */
double sound_sfx_volume_gain(int volume)
{
    static const short atten[101] = {
        -10000, -10000, -9500, -9000, -8500, -8000,
        -7500, -7000, -6500, -6000, -5500, -5000,
        -4500, -4000, -3500, -3000, -2800, -2600,
        -2400, -2200, -800, -790, -780, -770, -760,
        -750, -740, -730, -720, -710, -700, -690,
        -680, -670, -660, -650, -640, -630, -620,
        -610, -600, -590, -580, -570, -560, -550,
        -540, -530, -520, -510, -500, -490, -480,
        -470, -460, -450, -440, -430, -420, -410,
        -400, -390, -380, -370, -360, -350, -340,
        -330, -320, -310, -300, -290, -280, -270,
        -260, -250, -240, -230, -220, -210, -200,
        -190, -180, -170, -160, -150, -140, -130,
        -120, -110, -100, -90, -80, -70, -60, -50,
        -40, -30, -20, -10, 0
    };
    if (volume < 0)
        volume = 0;
    if (volume > 100)
        volume = 100;
    return pow(10.0, atten[volume] / 2000.0);
}

/* Speaker config (retail 0x0048be90): packed
 * geometry<<16 | type to IDirectSound SetSpeakerConfig
 * (vtable +0x24), only when sound is initialised.
 * Stored; our mixer stays stereo (deviation). */
unsigned sound_set_speaker_config(SoundEngine *e, int type,
                                  int geometry)
{
    if (!e || !e->enabled)
        return e ? e->speaker_config : 0;
    e->speaker_config =
        ((unsigned)geometry << 16) | (unsigned)type;
    return e->speaker_config;
}

/* Sound shutdown (retail 0x0048bb30): stop channels,
 * release listener/primary/DirectSound objects,
 * CoUninitialize, clear the init flag (DAT_004f083c).
 * Ours: stop all + music, clear enabled.  Idempotent. */
void sound_shutdown(SoundEngine *e)
{
    if (!e || !e->enabled)
        return;
    sound_stop_all(e);
    sound_stop_music(e);
    e->enabled = 0;
}

int sound_play_cd_track(SoundEngine *e, int track)
{
#ifdef HAVE_VORBISFILE
    char path[1024];
    OggVorbis_File *vf;
    vorbis_info *info;
    if (!e->enabled || !e->music_enabled)
        return 0;
    if (track == e->music_track && e->music_file)
        return 1;
    sound_stop_music(e);
    snprintf(path, sizeof path, "%s/music/Track%02d.ogg",
             e->app_root, track);
    vf = malloc(sizeof *vf);
    if (!vf)
        return 0;
    if (ov_fopen(path, vf) != 0) {
        free(vf);
        e->missing_samples++;
        return 0;
    }
    info = ov_info(vf, -1);
    e->music_file = vf;
    e->music_track = track;
    e->music_channels = info ? info->channels : 2;
    e->music_rate = info ? (int)info->rate : SOUND_RATE;
    return 1;
#else
    (void)e;
    (void)track;
    return 0;   /* no Ogg decoder in this build */
#endif
}

/* Decode music into the engine buffer and add `want`
 * stereo frames to out (scaled).  Returns frames added. */
static long render_music(SoundEngine *e, float *out, long want)
{
#ifdef HAVE_VORBISFILE
    OggVorbis_File *vf = (OggVorbis_File *)e->music_file;
    long done = 0;
    if (!vf || e->music_paused)
        return 0;
    while (done < want) {
        long avail, take, i;
        if (e->music_buf_pos >= e->music_buf_frames) {
            char buf[8192];
            int section = 0;
            long got = ov_read(vf, buf, sizeof buf, 0, 2, 1,
                               &section);
            long frames;
            if (got == 0) {
                /* End of track: wrap (inference). */
                if (ov_pcm_seek(vf, 0) != 0)
                    break;
                e->music_loops++;
                continue;
            }
            if (got < 0)
                break;      /* hole in stream: skip */
            frames = got / (2 * e->music_channels);
            if (frames > 4096)
                frames = 4096;
            for (i = 0; i < frames; i++) {
                const unsigned char *p =
                    (const unsigned char *)buf +
                    i * 2 * e->music_channels;
                int l = p[0] | (p[1] << 8);
                int r = e->music_channels > 1
                    ? p[2] | (p[3] << 8) : l;
                if (l >= 32768) l -= 65536;
                if (r >= 32768) r -= 65536;
                e->music_buf[i * 2] =
                    (float)(l / 32768.0 * 0.5);
                e->music_buf[i * 2 + 1] =
                    (float)(r / 32768.0 * 0.5);
            }
            e->music_buf_frames = frames;
            e->music_buf_pos = 0;
        }
        avail = e->music_buf_frames - e->music_buf_pos;
        take = avail < want - done ? avail : want - done;
        for (i = 0; i < take; i++) {
            out[(done + i) * 2] +=
                e->music_buf[(e->music_buf_pos + i) * 2];
            out[(done + i) * 2 + 1] +=
                e->music_buf[(e->music_buf_pos + i) * 2 + 1];
        }
        e->music_buf_pos += take;
        done += take;
    }
    e->music_frames += done;
    return done;
#else
    (void)e;
    (void)out;
    (void)want;
    return 0;
#endif
}

/* ------------------------------------------------------------------ */
/* Rendering: pull-based stereo mix. */

static void render_voice(SoundEngine *e, SoundVoice *v,
                         float *out, long frames)
{
    SoundSample *s = v->sample;
    double gain = 1.0, pan = 0, gl, gr, step;
    long i;
    if (!v->active || !s || s->frames == 0)
        return;
    if (v->has_pos && v->entry >= 0)
        sound_positional(e, &e->entries[v->entry], v->pos,
                         &gain, &pan);
    gain *= v->gain;
    /* Equal-power pan. */
    gl = gain * sqrt(0.5 * (1.0 - pan));
    gr = gain * sqrt(0.5 * (1.0 + pan));
    if (!v->has_pos) {
        gl = gain;
        gr = gain;
    }
    step = (double)s->rate / SOUND_RATE;
    for (i = 0; i < frames; i++) {
        long idx = (long)v->pos_frames;
        double frac = v->pos_frames - idx;
        float l, r;
        if (idx >= s->frames) {
            if (v->loop && s->frames > 0) {
                v->pos_frames -= s->frames;
                idx = (long)v->pos_frames;
                frac = v->pos_frames - idx;
            } else {
                v->active = 0;
                return;
            }
        }
        l = s->data[idx * s->channels];
        r = s->channels > 1 ? s->data[idx * s->channels + 1]
                            : l;
        if (frac > 0 && idx + 1 < s->frames) {
            float l2 = s->data[(idx + 1) * s->channels];
            float r2 = s->channels > 1
                ? s->data[(idx + 1) * s->channels + 1] : l2;
            l = (float)(l + (l2 - l) * frac);
            r = (float)(r + (r2 - r) * frac);
        }
        out[i * 2] += (float)(l * gl);
        out[i * 2 + 1] += (float)(r * gr);
        v->pos_frames += step;
    }
}

void sound_render(SoundEngine *e, float *out, long frames)
{
    int i;
    long j;
    memset(out, 0, (size_t)frames * 2 * sizeof(float));
    if (!e->enabled)
        return;
    render_music(e, out, frames);
    for (i = 0; i < SOUND_MAX_VOICES; i++)
        render_voice(e, &e->voices[i], out, frames);
    render_voice(e, &e->speech, out, frames);
    for (j = 0; j < frames * 2; j++) {
        double v = out[j] * e->master_gain;
        if (fabs(v) > e->peak_pre)
            e->peak_pre = fabs(v);
        if (v > 1.0) {
            v = 1.0;
            e->clipped_samples++;
        } else if (v < -1.0) {
            v = -1.0;
            e->clipped_samples++;
        }
        out[j] = (float)v;
    }
    e->rendered_frames += frames;
}

/* ------------------------------------------------------------------ */
/* VM glue. */

void sound_consume_events(SoundEngine *e, Vm *vm)
{
    int i;
    e->frame = vm->framecount;
    for (i = 0; i < vm->present.nevents; i++) {
        VmPresentEvent *ev = &vm->present.events[i];
        switch (ev->kind) {
        case PRES_SPEECH:
            sound_play_speech(e, ev->name);
            break;
        case PRES_CDTRACK:
            if (ev->value2)
                sound_play_cd_track(e, (int)ev->value);
            break;
        case PRES_DOSOUND: {
            VmObject *o = ev->text
                ? vm_find_label(vm, ev->text) : NULL;
            sound_play_sfx(e, ev->name,
                           ev->has_pos ? ev->pos : NULL,
                           o ? o->id : 0);
            break;
        }
        case PRES_PHASESTART:
            /* Retail stops phase sounds at phasestart
             * (0x00487510); we stop speech + one-shots and
             * keep engine loops (inference). */
            sound_stop_speech(e);
            {
                int j;
                for (j = 0; j < SOUND_MAX_VOICES; j++)
                    if (e->voices[j].active &&
                        !e->voices[j].engine)
                        e->voices[j].active = 0;
            }
            break;
        case PRES_SETSFX:
            if (!ev->value && ev->value2)
                sound_stop_object(e, (int)ev->value2);
            break;
        default:
            break;
        }
    }
}

/* Operate-driven engine loops: types whose operate target is
 * dostaticsfx / updatewithsfx run their sfx loop while the
 * object lives (retail operate dispatch; exact per-frame
 * semantics inferred — the loop voice follows the object
 * and stops on destroy/setsfx-off/beyond max distance,
 * mirroring the channel housekeeping in 0x0048c0a0).
 * Per-entry channel caps mean only the nearest objects of a
 * type are audible, as with retail's buffer count. */
static int wants_engine(const VmObject *o)
{
    if (!o || o->destroyed || o->sfx_disabled || !o->type ||
        !o->type->sfx || !o->type->sfx_loop)
        return 0;
    if (o->operate &&
        (strcmp(o->operate, "dostaticsfx") == 0 ||
         strcmp(o->operate, "updatewithsfx") == 0 ||
         /* bshield/bradar play their sfx every 4th frame
          * from the operate callback (batch 26). */
         strcmp(o->operate, "bshield") == 0 ||
         strcmp(o->operate, "bradar") == 0))
        return 1;
    /* Vehicle engine loops: the dynamics integration
     * dispatch (0x00435930) calls positional play
     * 0x0048c790, so dynamics types with a loop sfx run it
     * while alive (exact start condition inference). */
    return o->type->has_dynamics;
}

void sound_sync(SoundEngine *e, Vm *vm)
{
    VmObject *o;
    int i;
    /* Listener follows the script camera (retail listener
     * struct is the camera/player body, 0x0048c0a0). */
    for (i = 0; i < 3; i++) {
        e->listener_pos[i] = vm->camera.pos[i];
        e->listener_fwd[i] = vm->camera.forward[i];
        e->listener_up[i] = vm->camera.up[i];
    }
    /* Refresh / retire engine voices. */
    for (i = 0; i < SOUND_MAX_VOICES; i++) {
        SoundVoice *v = &e->voices[i];
        VmObject *owner = NULL;
        if (!v->active || !v->engine)
            continue;
        for (o = vm->objects; o; o = o->next)
            if (o->id == v->object_id) {
                owner = o;
                break;
            }
        if (!wants_engine(owner)) {
            v->active = 0;
            continue;
        }
        v->pos[0] = owner->pos[0];
        v->pos[1] = owner->pos[1];
        v->pos[2] = owner->pos[2];
    }
    /* Start loops for the nearest eligible objects whose
     * entry still has a free channel. */
    for (;;) {
        VmObject *best = NULL;
        double best_d = 0;
        int best_entry = -1;
        for (o = vm->objects; o; o = o->next) {
            int idx, j, have = 0;
            double dx, dy, dz, d;
            if (!wants_engine(o))
                continue;
            idx = sound_find_sfx(e, o->type->sfx);
            if (idx < 0)
                continue;
            if (active_for_entry(e, idx) >=
                e->entries[idx].channels)
                continue;
            for (j = 0; j < SOUND_MAX_VOICES; j++)
                if (e->voices[j].active && e->voices[j].engine &&
                    e->voices[j].object_id == o->id)
                    have = 1;
            if (have)
                continue;
            dx = o->pos[0] - e->listener_pos[0];
            dy = o->pos[1] - e->listener_pos[1];
            dz = o->pos[2] - e->listener_pos[2];
            d = dx * dx + dy * dy + dz * dz;
            if (d > (double)e->entries[idx].max_dist *
                        e->entries[idx].max_dist)
                continue;
            if (!best || d < best_d) {
                best = o;
                best_d = d;
                best_entry = idx;
            }
        }
        if (!best)
            break;
        if (!play_entry(e, best_entry, best->pos, best->id, 1))
            break;
    }
}

void sound_fire_hook(Vm *vm, VmObject *shooter,
                     VmObject *target, int secondary,
                     void *ctx)
{
    SoundEngine *e = ctx;
    const char *weapon_name;
    VmType *weapon;
    (void)target;
    if (!e || !shooter)
        return;
    weapon_name = secondary ? shooter->secondary_armed_with
                            : shooter->armed_with;
    if (!weapon_name || !vm->types)
        return;
    weapon = vm_types_find(vm->types, weapon_name);
    if (weapon && weapon->sfx)
        sound_play_sfx(e, weapon->sfx, shooter->pos,
                       shooter->id);
}

void sound_free(SoundEngine *e)
{
    int i;
    sound_shutdown(e);
    sound_stop_music(e);
    for (i = 0; i < e->nentries; i++)
        free(e->entries[i].name);
    free(e->entries);
    for (i = 0; i < e->ncache; i++) {
        sound_sample_free(e->cache[i]);
        free(e->cache[i]);
    }
    free(e->cache);
    free(e->app_root);
    memset(e, 0, sizeof *e);
}
