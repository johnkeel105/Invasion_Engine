/* test_sound.c — sound engine tests (batch 11).
 *
 * Shipped-data checks: every .wav under wavs/ parses and the
 * census is uniform; the Africa sfx registry builds from
 * .odl definitions; CD track 4 decodes Ogg music.  Synthetic
 * checks: positional attenuation/pan, channel caps, speech
 * duration/blocking shape, setsfx stop.  End-to-end: Africa
 * phase 0 with the scripted pilot, rendering one 1/30 s
 * stereo block per game frame, verifying non-silent mix,
 * event-timed onsets (music/engine from frame 1, speech at
 * frame 103) and bounded peak.  Audibility itself cannot be
 * verified on this box — buffers only.
 *
 * Usage: test_sound <app-dir>
 */
#include "level.h"
#include "sound.h"
#include "vm.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static const char *app_dir;

/* ---- wav census ---- */

static int census_dir(const char *dir, int *count,
                      int *uniform)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    if (!d)
        return 0;
    while ((de = readdir(d)) != NULL) {
        char path[1024];
        size_t n = strlen(de->d_name);
        if (de->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        if (n > 4 && strcmp(de->d_name + n - 4, ".wav") == 0) {
            SoundSample s;
            if (!sound_wav_load(path, &s)) {
                printf("FAIL wav load %s\n", path);
                failures++;
                continue;
            }
            if (s.rate != 22050 || s.channels != 1)
                *uniform = 0;
            (*count)++;
            sound_sample_free(&s);
        } else {
            census_dir(path, count, uniform);
        }
    }
    closedir(d);
    return 1;
}

static void test_census(void)
{
    char dir[1024];
    int count = 0, uniform = 1;
    snprintf(dir, sizeof dir, "%s/wavs", app_dir);
    CHECK(census_dir(dir, &count, &uniform), "wavs dir");
    printf("wav census: %d files uniform22050mono=%d\n",
           count, uniform);
    CHECK(count == 168, "168 shipped wavs");
    CHECK(uniform, "all 22050 Hz mono");
}

/* ---- synthetic positional / channels / speech ---- */

static double block_rms(const float *buf, long frames)
{
    double acc = 0;
    long i;
    for (i = 0; i < frames * 2; i++)
        acc += (double)buf[i] * buf[i];
    return sqrt(acc / (frames * 2));
}

static void test_synthetic(void)
{
    SoundEngine e;
    SoundSfx entry;
    double gain, pan;
    double near_pos[3] = { 0, 0, 100 };
    double mid_pos[3] = { 0, 0, 4000 };
    double far_pos[3] = { 0, 0, 100000 };
    double right_pos[3] = { 4000, 0, 0 };
    float buf[SOUND_RATE / 30 * 2];
    long dur;
    int i, started;

    sound_init(&e, app_dir);
    CHECK(e.nentries == 7, "7 hardcoded sfx");
    CHECK(sound_find_sfx(&e, "EXPLODE1") == 0, "explode idx");
    CHECK(sound_find_sfx(&e, "collide") == 6, "ci find");

    memset(&entry, 0, sizeof entry);
    entry.min_dist = 2000;
    entry.max_dist = 17000;
    e.listener_pos[0] = e.listener_pos[1] =
        e.listener_pos[2] = 0;
    e.listener_fwd[0] = 0; e.listener_fwd[1] = 0;
    e.listener_fwd[2] = 1;
    e.listener_up[0] = 0; e.listener_up[1] = 1;
    e.listener_up[2] = 0;
    sound_positional(&e, &entry, near_pos, &gain, &pan);
    CHECK(fabs(gain - 1.0) < 1e-9, "inside min full gain");
    sound_positional(&e, &entry, mid_pos, &gain, &pan);
    CHECK(fabs(gain - 0.5) < 1e-9, "min/dist at 2x min");
    CHECK(fabs(pan) < 1e-9, "ahead pan centre");
    sound_positional(&e, &entry, far_pos, &gain, &pan);
    CHECK(fabs(gain - 2000.0 / 17000) < 1e-9,
          "gain floored at max");
    sound_positional(&e, &entry, right_pos, &gain, &pan);
    CHECK(pan > 0.99, "right pan");
    e.positional = 0;
    sound_positional(&e, &entry, right_pos, &gain, &pan);
    CHECK(gain == 1.0 && pan == 0.0, "no3d flat");
    e.positional = 1;

    /* Channel cap: COLLIDE has 1 channel. */
    started = 0;
    for (i = 0; i < 4; i++)
        started += sound_play_sfx(&e, "COLLIDE", near_pos, 0);
    CHECK(started == 1, "per-entry channel cap");
    CHECK(e.voices_dropped == 3, "dropped counted");
    sound_render(&e, buf, SOUND_RATE / 30);
    CHECK(block_rms(buf, SOUND_RATE / 30) > 0.001,
          "collide audible in buffer");

    /* Speech: duration from the shipped wav, busy until the
     * sample ends, -5 dB gain. */
    dur = sound_play_speech(&e, "incoming alien fighters");
    printf("speech duration frames=%ld\n", dur);
    CHECK(dur == 38, "speech 38 game frames");
    CHECK(sound_speech_busy(&e), "speech busy");
    CHECK(fabs(e.speech.gain - pow(10.0, -5.0 / 20.0)) < 1e-9,
          "speech -5dB");
    for (i = 0; i < 40; i++)
        sound_render(&e, buf, SOUND_RATE / 30);
    CHECK(!sound_speech_busy(&e), "speech ends");
    CHECK(sound_play_speech(&e, "no such speech") == 0,
          "missing speech");
    /* batch 15 repeat suppression (0x0048b590): same name
     * within 40 game frames dropped (case-insensitive,
     * timestamp not refreshed); different name plays;
     * +40 frames plays again.  Note the missing-speech
     * attempt above stored its name/timestamp. */
    e.frame = 100;
    CHECK(sound_play_speech(&e,
          "incoming alien fighters") > 0, "speech replay");
    e.frame = 139;
    CHECK(sound_play_speech(&e,
          "INCOMING ALIEN FIGHTERS") == 0,
          "speech suppressed +39");
    CHECK(e.speech_suppressed == 1, "suppressed counted");
    e.frame = 140;
    CHECK(sound_play_speech(&e,
          "incoming alien fighters") > 0,
          "speech plays +40");
    sound_free(&e);
}

/* ---- CD / Ogg music ---- */

static void test_music(void)
{
    SoundEngine e;
    float *buf = malloc((size_t)SOUND_RATE * 2 * sizeof(float));
    sound_init(&e, app_dir);
    CHECK(sound_play_cd_track(&e, 4), "track 4 opens");
    CHECK(e.music_track == 4, "track state");
    CHECK(e.music_rate == 44100 && e.music_channels == 2,
          "ogg 44100 stereo");
    sound_render(&e, buf, SOUND_RATE);
    printf("music 1s rms=%.4f frames=%ld\n",
           block_rms(buf, SOUND_RATE), e.music_frames);
    CHECK(block_rms(buf, SOUND_RATE) > 0.001,
          "music non-silent (quiet intro)");
    CHECK(e.music_frames == SOUND_RATE, "music decoded 1s");
    sound_stop_music(&e);
    CHECK(e.music_track == 0, "music stops");
    CHECK(!sound_play_cd_track(&e, 1), "track 1 is data");
    e.music_enabled = 0;
    CHECK(!sound_play_cd_track(&e, 4), "nocd gate");
    free(buf);
    sound_free(&e);
}

/* ---- Africa end-to-end mix ---- */

/* Scripted pilot, same rules as src/main_sdl.c. */
static void pilot_input(Vm *vm)
{
    VmObject *o, *best = NULL, *hero = vm->hero;
    double best_d = 0, delta[3], dir[3], right[3], dist, dot;
    int i;
    vm->input[0].axis_x = 0;
    vm->input[0].axis_y = 0;
    vm->input[0].buttons = 0;
    if (!hero || hero->destroyed)
        return;
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, d;
        if (o->destroyed || !o->type || !o->type->group ||
            strcmp(o->type->group, "aliens") != 0)
            continue;
        dx = o->pos[0] - hero->pos[0];
        dy = o->pos[1] - hero->pos[1];
        dz = o->pos[2] - hero->pos[2];
        d = dx * dx + dy * dy + dz * dz;
        if (!best || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    if (!best)
        return;
    for (i = 0; i < 3; i++)
        delta[i] = best->pos[i] - hero->pos[i];
    delta[1] = -delta[1];
    dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                delta[2] * delta[2]);
    if (dist < 1)
        return;
    for (i = 0; i < 3; i++)
        dir[i] = delta[i] / dist;
    right[0] = hero->forward[1] * hero->up[2] -
               hero->forward[2] * hero->up[1];
    right[1] = hero->forward[2] * hero->up[0] -
               hero->forward[0] * hero->up[2];
    right[2] = hero->forward[0] * hero->up[1] -
               hero->forward[1] * hero->up[0];
    dot = dir[0] * hero->forward[0] + dir[1] * hero->forward[1] +
          dir[2] * hero->forward[2];
    vm->input[0].axis_x =
        (dir[0] * right[0] + dir[1] * right[1] +
         dir[2] * right[2]) * 2;
    vm->input[0].axis_y = (dir[1] - hero->forward[1] * dot) * 2;
    if (vm->input[0].axis_x > 1) vm->input[0].axis_x = 1;
    if (vm->input[0].axis_x < -1) vm->input[0].axis_x = -1;
    if (vm->input[0].axis_y > 1) vm->input[0].axis_y = 1;
    if (vm->input[0].axis_y < -1) vm->input[0].axis_y = -1;
    if (dot > 0.995 && dist < 18000)
        vm->input[0].buttons |= VM_BTN_FIRE;
    if (best_d < 18000.0 * 18000.0)
        vm->input[0].buttons |= VM_BTN_SECONDARY;
}

static void test_africa(void)
{
    LevelList levels;
    const LevelEntry *entry;
    LevelInstance inst;
    SoundEngine e;
    char err[512];
    float buf[SOUND_RATE / 30 * 2];
    double rms_early = 0, rms_speech = 0, rms_all = 0;
    long frame;
    const long frames = 3000;

    CHECK(levels_load(app_dir, &levels, err, sizeof err),
          "levels load");
    entry = levels_find(&levels, 0);
    CHECK(entry != NULL, "africa entry");
    if (!entry) {
        levels_free(&levels);
        return;
    }
    CHECK(level_load(app_dir, entry, &inst, err, sizeof err),
          "africa load");
    sound_init(&e, app_dir);
    sound_register_types(&e, &inst.types);
    printf("africa sfx registry: %d entries\n", e.nentries);
    CHECK(e.nentries > 7, "odl sfx registered");
    CHECK(e.nentries <= SOUND_MAX_SFX, "registry cap");
    inst.vm.fire = sound_fire_hook;
    inst.vm.fire_ctx = &e;

    for (frame = 0; frame < frames; frame++) {
        double rms;
        pilot_input(&inst.vm);
        vm_step_frame(&inst.vm);
        sound_consume_events(&e, &inst.vm);
        vm_present_clear_events(&inst.vm);
        sound_sync(&e, &inst.vm);
        sound_render(&e, buf, SOUND_RATE / 30);
        rms = block_rms(buf, SOUND_RATE / 30);
        rms_all += rms * rms;
        if (frame >= 1 && frame < 60)
            rms_early += rms * rms;
        if (frame >= 103 && frame < 141)
            rms_speech += rms * rms;
    }
    rms_early = sqrt(rms_early / 59);
    rms_speech = sqrt(rms_speech / 38);
    rms_all = sqrt(rms_all / frames);
    printf("africa mix: rms all=%.4f early=%.4f speech=%.4f "
           "peak_pre=%.3f clipped=%ld voices=%ld dropped=%ld "
           "engine=%ld speech=%ld music_track=%d "
           "music_frames=%ld missing=%ld shots=%ld\n",
           rms_all, rms_early, rms_speech, e.peak_pre,
           e.clipped_samples, e.voices_started,
           e.voices_dropped, e.engine_started,
           e.speech_started, e.music_track, e.music_frames,
           e.missing_samples, inst.vm.stats.shots_fired);
    CHECK(rms_all > 0.01, "africa mix non-silent");
    CHECK(rms_early > 0.001, "music/engine from frame 1");
    CHECK(rms_speech > rms_early, "speech onset at f103");
    CHECK(e.speech_started >= 1, "speech started");
    CHECK(e.music_track == 5,
          "cd track 5 after phase 2 (f2758)");
    CHECK(e.engine_started > 0, "engine loops started");
    CHECK(e.voices_started > e.engine_started,
          "weapon/one-shot voices started");
    CHECK(e.peak_pre <= 2.0, "peak bounded");
    sound_free(&e);
    level_free(&inst);
    levels_free(&levels);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_sound <app-dir>\n");
        return 2;
    }
    app_dir = argv[1];
    /* Batch 19 voice stealing (0x0048c9c0) + stop-all
     * (0x0048cba0): COLLIDE has 1 channel; a nearer sound
     * steals the far voice, a farther one is dropped. */
    {
        SoundEngine e2;
        double far_p[3] = { 0, 0, 9000 };
        double near_p[3] = { 0, 0, 100 };
        double farther_p[3] = { 0, 0, 20000 };
        int i, active = 0;
        sound_init(&e2, app_dir);
        CHECK(sound_play_sfx(&e2, "COLLIDE", far_p, 0),
              "far collide starts");
        CHECK(sound_play_sfx(&e2, "COLLIDE", near_p, 0),
              "near collide steals");
        CHECK(e2.voices_stolen == 1, "steal counted");
        CHECK(!sound_play_sfx(&e2, "COLLIDE", farther_p, 0),
              "farther collide dropped");
        sound_stop_all(&e2);
        for (i = 0; i < SOUND_MAX_VOICES; i++)
            active += e2.voices[i].active;
        CHECK(active == 0 && !e2.speech.active,
              "stop-all silences");
        sound_free(&e2);
        printf("batch19 sound tests ok\n");
    }
    /* Batch 44 audio finish: music pause toggle
     * 0x004261c0, speaker config 0x0048be90, shutdown
     * 0x0048bb30.  Buffer/state checks only. */
    {
        SoundEngine e3;
        float buf[64];
        long frames_before;
        sound_init(&e3, app_dir);
        CHECK(sound_music_pause_toggle(&e3) == 0,
              "pause toggle no track no-op");
        CHECK(sound_set_speaker_config(&e3, 4, 30) ==
              ((30u << 16) | 4u), "speaker config packed");
        if (sound_play_cd_track(&e3, 4)) {
            memset(buf, 0, sizeof buf);
            sound_render(&e3, buf, 32);
            frames_before = e3.music_frames;
            CHECK(sound_music_pause_toggle(&e3) == 1,
                  "music paused");
            sound_render(&e3, buf, 32);
            CHECK(e3.music_frames == frames_before,
                  "paused music renders nothing");
            CHECK(sound_music_pause_toggle(&e3) == 0,
                  "music resumed");
        }
        sound_shutdown(&e3);
        CHECK(!e3.enabled && e3.music_track == 0,
              "shutdown clears");
        sound_shutdown(&e3);   /* idempotent */
        CHECK(sound_set_speaker_config(&e3, 1, 1) ==
              ((30u << 16) | 4u),
              "speaker config gated when shut down");
        sound_free(&e3);
        /* Batch 60 volume table 0x004c6338: 100 = 0 dB,
         * 20 = -8 dB (retail jump), 0 = -100 dB. */
        CHECK(sound_sfx_volume_gain(100) == 1.0,
              "volume 100 unity");
        CHECK(sound_sfx_volume_gain(20) > 0.39 &&
              sound_sfx_volume_gain(20) < 0.41,
              "volume 20 -8dB");
        CHECK(sound_sfx_volume_gain(0) < 0.001,
              "volume 0 silent");
        CHECK(sound_sfx_volume_gain(50) <
              sound_sfx_volume_gain(51),
              "volume monotonic at 50");
        printf("batch44 sound tests ok\n");
    }
    test_census();
    test_synthetic();
    test_music();
    test_africa();
    if (failures) {
        printf("test_sound: %d failures\n", failures);
        return 1;
    }
    printf("test_sound: all ok\n");
    return 0;
}
