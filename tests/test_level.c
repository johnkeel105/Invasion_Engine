/* test_level.c — levels.txt catalogue, phase loading via
 * src/level.c, and sky/cloud/sun renderer checks (batch 9).
 *
 * Usage: test_level <app-dir>
 */
#include "level.h"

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

/* Load a phase, step it, render a chase view, report stats. */
static void phase_check(const char *app, const LevelList *levels,
                        int level_id, long frames)
{
    const LevelEntry *entry = levels_find(levels, level_id);
    LevelInstance inst;
    char err[512];
    long frame;
    RenderImage img;
    RenderStats stats;
    double cam[3], fwd[3], up[3] = { 0, 1, 0 }, d[3], len;
    int i;
    CHECK(entry != NULL, "level entry found");
    if (!entry)
        return;
    if (!level_load(app, entry, &inst, err, sizeof err)) {
        printf("FAIL level %d load: %s\n", level_id, err);
        failures++;
        level_free(&inst);
        return;
    }
    printf("level %d: types %d models %d aliased %d missing %d "
           "terrain %d sky stops %d flat %d model-sky %d sun %d "
           "fog bounds %d",
           level_id, inst.types.ntypes, inst.types.models_loaded,
           inst.types.models_aliased, inst.types.models_missing,
           inst.vm.terrain.loaded, inst.env.nsky_rgb,
           inst.env.sky_flat, inst.env.has_sky_model,
           inst.env.has_sun, inst.env.has_fog_bounds);
    if (inst.env.has_fog_bounds)
        printf(" %.0f..%.0f", inst.env.fog_near, inst.env.fog_far);
    printf("\n");
    CHECK(inst.types.ntypes > 100, "types loaded");
    CHECK(inst.vm.terrain.loaded, "terrain loaded");
    for (frame = 0; frame < frames; frame++)
        vm_step_frame(&inst.vm);
    printf("  after %ld frames: hero %s hp %.0f objects %d "
           "camera mode %d\n",
           frames,
           inst.vm.hero && !inst.vm.hero->destroyed ? "alive"
                                                    : "dead/absent",
           inst.vm.hero ? inst.vm.hero->hitpoints : 0,
           inst.vm.nobjects, inst.vm.camera.mode);
    CHECK(inst.vm.nobjects > 0, "objects created");
    if (inst.vm.hero) {
        cam[0] = inst.vm.hero->pos[0] -
                 inst.vm.hero->forward[0] * 2500;
        cam[1] = inst.vm.hero->pos[1] +
                 inst.vm.hero->forward[1] * 2500 - 1400;
        cam[2] = inst.vm.hero->pos[2] -
                 inst.vm.hero->forward[2] * 2500;
        for (i = 0; i < 3; i++)
            d[i] = inst.vm.hero->pos[i] - cam[i];
        d[1] = -d[1];
        len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (i = 0; i < 3; i++)
            fwd[i] = len > 0 ? d[i] / len : 0;
    } else {
        cam[0] = cam[2] = 0;
        cam[1] = -5000;
        fwd[0] = 0; fwd[1] = -0.3; fwd[2] = 1;
    }
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&inst.vm, app, &inst.env, cam, fwd, up,
                       NULL, NULL, &img, &stats),
          "phase render");
    printf("  chase pixels: sky %ld cloud %ld sun %ld terrain "
           "%ld object %ld; objects %ld child %ld flip cells "
           "%ld skipped cells %ld textures %ld missing %ld\n",
           stats.sky_pixels, stats.cloud_pixels, stats.sun_pixels,
           stats.terrain_pixels, stats.object_pixels,
           stats.objects_drawn, stats.child_objects_drawn,
           stats.terrain_flip_cells, stats.terrain_cells_skipped,
           stats.textures_loaded, stats.textures_missing);
    CHECK(stats.terrain_pixels > 1000, "terrain visible");
    CHECK(stats.textures_missing == 0, "no missing textures");
    render_image_free(&img);
    level_free(&inst);
}

/* Synthetic sky: flat cloud plane + sun billboard in view. */
static void sky_check(const char *app)
{
    VmTypes types;
    Vm vm;
    RenderEnv env;
    RenderImage img;
    RenderStats stats;
    double cam[3] = { 0, -100, 0 };
    /* Look along the authored light direction (from
     * -2 -0.7 -1.7; batch 20 sign fix: the sun sits
     * toward -x, up, -z in render space, matching the
     * 0x00412eb0 dot with the from-vector). */
    double fwd[3] = { -0.74, 0.26, -0.63 };
    double up[3] = { 0, 1, 0 };
    int i;
    memset(&types, 0, sizeof types);
    vm_init(&vm, &types);
    memset(&env, 0, sizeof env);
    env.sky_flat = 1;
    env.sky_texture = malloc(32);
    strcpy(env.sky_texture, "clouds\\flatcld52.ppm");
    env.cloud_level = -6226;
    env.has_cloud_level = 1;
    env.nsky_rgb = 8;
    for (i = 0; i < 8; i++) {
        env.sky_rgb[i][0] = 10 + i * 10;
        env.sky_rgb[i][1] = 40 + i * 10;
        env.sky_rgb[i][2] = 120;
    }
    env.has_fog = 1;
    env.fog[0] = 0; env.fog[1] = 20; env.fog[2] = 45;
    env.has_light = 1;
    env.ambiance[0] = env.ambiance[1] = env.ambiance[2] = 40;
    env.direct[0] = 200; env.direct[1] = 128; env.direct[2] = 110;
    env.direct_from[0] = -2;
    env.direct_from[1] = -0.7;
    env.direct_from[2] = -1.7;
    env.sun_texture = malloc(32);
    strcpy(env.sun_texture, "sun\\sun.ppm");
    env.has_sun = 1;
    env.sun_color[0] = 168;
    env.sun_color[1] = 128;
    env.sun_color[2] = 58;
    env.sun_size = 1800;
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&vm, app, &env, cam, fwd, up, NULL, NULL,
                       &img, &stats),
          "synthetic sky render");
    printf("synthetic sky: sky %ld cloud %ld sun %ld pixels\n",
           stats.sky_pixels, stats.cloud_pixels, stats.sun_pixels);
    CHECK(stats.cloud_pixels > 1000, "cloud plane visible");
    CHECK(stats.sun_pixels > 100, "sun billboard visible");
    render_image_free(&img);
    render_env_free(&env);
    vm_free(&vm);
}

int main(int argc, char **argv)
{
    LevelList levels;
    char err[512];
    const LevelEntry *e0, *e4, *e100;
    if (argc < 2) {
        printf("usage: test_level <app-dir>\n");
        return 2;
    }
    if (!levels_load(argv[1], &levels, err, sizeof err)) {
        printf("FAIL levels_load: %s\n", err);
        return 1;
    }
    printf("levels.txt: %d entries\n", levels.nentries);
    CHECK(levels.nentries == 58, "58 catalogue entries");
    e0 = levels_find(&levels, 0);
    e4 = levels_find(&levels, 4);
    e100 = levels_find(&levels, 100);
    CHECK(e0 && e0->odl && strstr(e0->odl, "africa") != NULL,
          "level 0 is africa");
    CHECK(e4 && e4->mdl && strstr(e4->mdl, "moon") != NULL,
          "level 4 is moon");
    CHECK(e100 != NULL, "level 100 (multi) present");
    CHECK(levels_find(&levels, 9999) == NULL, "unknown level");

    /* Arctic: flat sky + sun; Moon: model sky + fog bounds. */
    phase_check(argv[1], &levels, 1, 60);
    phase_check(argv[1], &levels, 4, 60);
    sky_check(argv[1]);
    levels_free(&levels);
    printf(failures ? "test_level: %d failures\n"
                    : "test_level: all ok\n", failures);
    return failures ? 1 : 0;
}
