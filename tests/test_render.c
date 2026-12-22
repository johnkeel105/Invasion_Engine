/* test_render.c — batch 14 rendering-depth tests:
 * environment keyword semantics (fogging defaults,
 * direct/ambient transitions, sky flat blocking transition
 * + model swap, startwuf/startsmoke spawns, settrail twin
 * emitters + ribbon nodes), water/sprite/lensflare/HUDPAG
 * pixel passes, material face census on a real phase, and
 * the oceanic water level.  Synthetic script + shipped
 * data renders (local only). */
#include "asc.h"
#include "level.h"
#include "render.h"
#include "vm.h"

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

static const char *ODL_TEXT =
    "type \"jet\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  dynamics \"plane\"\n"
    "    mass 200\n"
    "    max vel 80\n"
    "    linear acc 5\n";

static void env_script_test(void)
{
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl, mdl;
    AscReader r;
    Vm vm;
    int i;
    static const char *script =
        "create \"jet\"\n"
        "  label \"hero\"\n"
        "  position 0 -1000 0\n"
        "  settrail at 100 0 -50\n"
        "  settrail at -100 0 -50\n"
        "  task\n"
        "    set_vel 40\n"
        "    pause 100\n"
        "  end\n"
        "fogging 10 20 30\n"
        "ambientlighting 100 100 100 frames 10\n"
        "directlighting 200 100 50 -2 -1 -1 not_unit frames 10\n"
        "sky\n"
        "  flat\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  RGB 100 0 0\n"
        "  frames 10\n"
        "startwuf \"hero\" 65 2000 1.5 2 25 255 255 255\n"
        "startsmoke at generation point 0 100 2 2 200 255 255 255\n"
        "pause 5\n";
    memset(&types, 0, sizeof types);
    memset(&keep, 0, sizeof keep);
    asc_reader_init(&r, ODL_TEXT, "synthetic.odl");
    asc_result_init(&odl);
    CHECK(asc_parse_odl(&r, &odl), "synthetic odl parses");
    vm_types_load(&types, &odl, NULL, &keep);
    vm_init(&vm, &types);
    /* Seed current environment as level load does. */
    vm.env.has_ambient = 1;
    vm.env.has_direct = 1;
    vm.env.has_sky = 1;
    vm.env.sky_flat = 1;
    vm.env.nsky_rgb = 8;
    for (i = 0; i < 8; i++)
        vm.env.sky_rgb[i][0] = vm.env.sky_rgb[i][1] =
            vm.env.sky_rgb[i][2] = 0;
    vm.env.ambiance[0] = vm.env.ambiance[1] =
        vm.env.ambiance[2] = 0;
    vm.env.direct[0] = vm.env.direct[1] = vm.env.direct[2] = 0;
    vm.env.direct_from[0] = vm.env.direct_from[1] =
        vm.env.direct_from[2] = 0;
    asc_reader_init(&r, script, "synthetic.mdl");
    asc_result_init(&mdl);
    if (!asc_parse_mdl(&r, &mdl))
        printf("env script parse error line %d: %s\n",
               r.error_line, r.error);
    CHECK(mdl.ncommands > 0, "env script parses");
    CHECK(vm_compile_mdl(&vm, &mdl), "env script compiles");
    vm_run(&vm, 3);
    /* Fogging immediate, retail default bounds 8000/21000. */
    CHECK(vm.env.has_fog && vm.env.fog[0] == 10 &&
          vm.env.fog_near == 8000 && vm.env.fog_far == 21000,
          "fogging defaults 8000/21000");
    /* Transitions are part-way after 3 frames. */
    CHECK(vm.env.ambiance[0] > 0 && vm.env.ambiance[0] < 100,
          "ambient transition in progress");
    CHECK(vm.env.direct[0] > 0 && vm.env.direct[0] < 200,
          "direct transition in progress");
    CHECK(vm.stats.wuf_spawned == 0,
          "sky flat transition blocks the stream");
    vm_run(&vm, 30);
    CHECK(fabs(vm.env.ambiance[0] - 100) < 1,
          "ambient transition completes");
    CHECK(fabs(vm.env.direct[0] - 200) < 1 &&
          fabs(vm.env.direct_from[0] + 2) < 0.1,
          "direct transition completes");
    CHECK(fabs(vm.env.sky_rgb[0][0] - 100) < 1,
          "sky gradient transition completes");
    CHECK(vm.env.has_cloud_grey &&
          fabs(vm.env.cloud_grey - 64) < 1,
          "cloud grey transitions 0 -> 64 (batch 63)");
    CHECK(vm.stats.wuf_spawned == 1, "startwuf spawned");
    CHECK(vm.stats.smoke_spawned == 1, "startsmoke spawned");
    CHECK(vm.stats.stub_calls == 0, "no env stubs");
    {
        VmObject *hero = vm_find_label(&vm, "hero");
        CHECK(hero && hero->ntrails == 2,
              "settrail keeps two emitters");
        CHECK(vm.stats.trail_nodes > 0,
              "trail ribbon nodes emitted");
    }
    vm_free(&vm);
    asc_result_free(&mdl);
    asc_result_free(&odl);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
}

static void phase_render_test(const char *app, int level,
                              long frames, const char *what)
{
    LevelList levels;
    LevelInstance inst;
    char err[512];
    const LevelEntry *e;
    RenderImage img;
    RenderStats stats;
    double cam[3], fwd[3], up[3];
    memset(&levels, 0, sizeof levels);
    if (!levels_load(app, &levels, err, sizeof err)) {
        printf("FAIL levels_load: %s\n", err);
        failures++;
        return;
    }
    e = levels_find(&levels, level);
    CHECK(e != NULL, "level entry exists");
    if (!e || !level_load(app, e, &inst, err, sizeof err)) {
        printf("FAIL level_load %d: %s\n", level, err);
        failures++;
        levels_free(&levels);
        return;
    }
    vm_run(&inst.vm, frames);
    inst.vm.present.hud_on = 1;
    if (inst.vm.hero) {
        int i;
        for (i = 0; i < 3; i++) {
            cam[i] = inst.vm.hero->pos[i] -
                     inst.vm.hero->forward[i] * 2500;
            fwd[i] = inst.vm.hero->forward[i];
            up[i] = inst.vm.hero->up[i];
        }
        cam[1] -= 1400;
    } else {
        cam[0] = cam[2] = 0; cam[1] = -2000;
        fwd[0] = 0; fwd[1] = 0; fwd[2] = 1;
        up[0] = 0; up[1] = 1; up[2] = 0;
    }
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&inst.vm, app, &inst.env, cam, fwd, up,
                       NULL, NULL, &img, &stats),
          "phase render");
    printf("%s level %d frame %ld: sky %ld cloud %ld sun %ld "
           "terrain %ld object %ld water %ld sprite %ld "
           "effect %ld lens %ld hud %ld; objects %ld child %ld "
           "lod %ld/%ld mat 1:%ld 3:%ld 5:%ld 7:%ld "
           "stubs %ld wuf %ld smoke %ld trail %ld\n",
           what, level, frames, stats.sky_pixels,
           stats.cloud_pixels, stats.sun_pixels,
           stats.terrain_pixels, stats.object_pixels,
           stats.water_pixels, stats.sprite_pixels,
           stats.effect_pixels, stats.lensflare_pixels,
           stats.hud_pixels, stats.objects_drawn,
           stats.child_objects_drawn, stats.lod_full,
           stats.lod_reduced, stats.material_faces[1],
           stats.material_faces[3], stats.material_faces[5],
           stats.material_faces[7], inst.vm.stats.stub_calls,
           inst.vm.stats.wuf_spawned,
           inst.vm.stats.smoke_spawned,
           inst.vm.stats.trail_nodes);
    CHECK(stats.hud_pixels > 500, "HUDPAG hud drawn");
    CHECK(stats.material_faces[3] > 0,
          "material faces counted");
    if (level == 2)
        CHECK(stats.water_pixels > 1000,
              "oceanic water pass visible");
    render_image_free(&img);
    level_free(&inst);
    levels_free(&levels);
}

static void image_ops_test(void)
{
    RenderImage src, dst;
    int i;
    CHECK(render_image_alloc(&src, 4, 4), "alloc src");
    for (i = 0; i < 16; i++) {
        src.rgb[i * 3] = (unsigned char)(i * 10);
        src.rgb[i * 3 + 1] = (unsigned char)(i * 10 + 1);
        src.rgb[i * 3 + 2] = (unsigned char)(i * 10 + 2);
    }
    /* nearest downsample 2^1 (0x00499080): pixels
     * (0,0),(2,0),(0,2),(2,2) = indices 0,2,8,10 */
    CHECK(render_image_downsample(&src, 1, &dst),
          "downsample");
    CHECK(dst.w == 2 && dst.h == 2, "downsample size");
    CHECK(dst.rgb[0] == 0 && dst.rgb[3] == 20 &&
          dst.rgb[6] == 80 && dst.rgb[9] == 100,
          "downsample pixels");
    render_image_free(&dst);
    /* box mip half (0x00499190): (0+10+40+50)/4 = 25 */
    CHECK(render_image_mip_half(&src, &dst), "mip half");
    CHECK(dst.w == 2 && dst.rgb[0] == 25, "mip average");
    render_image_free(&dst);
    /* fixed-point resize (0x004993b0) 4x4 -> 2x2 nearest
     * picks indices 0,2,8,10 like downsample */
    CHECK(render_image_resize(&src, 2, 2), "resize");
    CHECK(src.w == 2 && src.rgb[3] == 20 && src.rgb[9] == 100,
          "resize pixels");
    CHECK(render_image_resize(&src, 2, 2), "resize noop");
    render_image_free(&src);
    /* Mip chain (batch 68): 8x4 -> 4x2, 2x1 (stop
     * before <1 axis); rebuild is a no-op. */
    CHECK(render_image_alloc(&src, 8, 4), "alloc mip src");
    for (i = 0; i < 32; i++)
        src.rgb[i * 3] = 200;
    CHECK(render_image_build_mips(&src) == 2 &&
          src.nmips == 2 && src.mips[0].w == 4 &&
          src.mips[1].w == 2 && src.mips[1].h == 1 &&
          src.mips[1].rgb[0] == 200, "b68 mip chain");
    CHECK(render_image_build_mips(&src) == 2,
          "b68 mip rebuild noop");
    render_image_free(&src);
    CHECK(src.mips == NULL && src.nmips == 0,
          "b68 mip freed");
    printf("batch15 image ops ok\n");
}

/* Batch 20: vertex front-end lighting (point light
 * term + clamp), terrain-draped shadows, instrument
 * HUD quads/counters, sphere types (earth), kill-earth
 * sequence + fade overlay. */
static void batch20_test(const char *app)
{
    LevelList levels;
    LevelInstance inst;
    char err[512];
    const LevelEntry *e;
    RenderImage img, img2;
    RenderStats stats, stats2;
    double cam[3], fwd[3], up[3];
    long mean1 = 0, mean2 = 0;
    int i;
    memset(&levels, 0, sizeof levels);
    if (!levels_load(app, &levels, err, sizeof err)) {
        CHECK(0, "batch20 levels_load");
        return;
    }
    e = levels_find(&levels, 0);
    if (!e || !level_load(app, e, &inst, err, sizeof err)) {
        CHECK(0, "batch20 africa load");
        levels_free(&levels);
        return;
    }
    /* 240 frames: by 600 the batch-33 body/terrain
     * collision has moved the in-frame shadow caster
     * (tranheli) out of shot. */
    vm_run(&inst.vm, 240);
    inst.vm.present.hud_on = 1;
    /* Standings rows for the counters pass. */
    strcpy(inst.vm.present.standings_name[0], "ACE");
    inst.vm.present.standings_score[0] = 30;
    strcpy(inst.vm.present.standings_name[1], "BOB");
    inst.vm.present.standings_score[1] = 10;
    inst.vm.present.nstandings = 2;
    if (inst.vm.hero) {
        for (i = 0; i < 3; i++) {
            cam[i] = inst.vm.hero->pos[i] -
                     inst.vm.hero->forward[i] * 2500;
            fwd[i] = inst.vm.hero->forward[i];
            up[i] = inst.vm.hero->up[i];
        }
        cam[1] -= 1400;
    } else {
        cam[0] = cam[2] = 0; cam[1] = -2000;
        fwd[0] = 0; fwd[1] = 0; fwd[2] = 1;
        up[0] = 0; up[1] = 1; up[2] = 0;
    }
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&inst.vm, app, &inst.env, cam, fwd,
                       up, NULL, NULL, &img, &stats),
          "batch20 africa render");
    printf("batch20 africa: hud %ld quads %ld shadow %ld "
           "point %ld sun %ld\n",
           stats.hud_pixels, stats.hud_quads,
           stats.shadow_pixels, stats.point_lights,
           stats.sun_pixels);
    CHECK(stats.hud_quads > 20, "instrument HUD quads");
    CHECK(stats.shadow_pixels > 0, "draped shadows drawn");
    CHECK(stats.hud_pixels > 500, "counters drawn");
    for (i = 0; i < 640 * 480 * 3; i++)
        mean1 += img.rgb[i];
    /* Point light at the hero: evidenced term must
     * brighten the frame. */
    {
        RenderSettings rs;
        RenderPointLight pl;
        memset(&rs, 0, sizeof rs);
        memset(&pl, 0, sizeof pl);
        if (inst.vm.hero)
            for (i = 0; i < 3; i++)
                pl.pos[i] = inst.vm.hero->pos[i];
        pl.colour[0] = pl.colour[1] = pl.colour[2] = 255;
        pl.range = 20000;
        pl.intensity = 1.0 / (20000.0 * 20000.0);
        rs.point_lights = &pl;
        rs.npoint_lights = 1;
        render_image_alloc(&img2, 640, 480);
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &img2,
                           &stats2),
              "batch20 point-light render");
        CHECK(stats2.point_lights >= 1, "point light pool");
        for (i = 0; i < 640 * 480 * 3; i++)
            mean2 += img2.rgb[i];
        printf("batch20 point light mean %ld -> %ld\n",
               mean1, mean2);
        CHECK(mean2 > mean1, "point light brightens");
        render_image_free(&img2);
    }
    /* Kill-earth sequence + fade overlay. */
    inst.vm.present.earth_kill_active = 1;
    inst.vm.present.earth_kill_frames = 0;
    for (i = 0; i < 140; i++)
        vm_present_step(&inst.vm);
    CHECK(inst.vm.present.fade_alpha > 0,
          "kill-earth fade overlay armed");
    CHECK(!inst.vm.present.earth_kill_active,
          "kill-earth sequence completes");
    render_image_free(&img);
    level_free(&inst);
    /* Moon: sphere earth/earthcloud types parse + draw. */
    e = levels_find(&levels, 4);
    if (e && level_load(app, e, &inst, err, sizeof err)) {
        VmType *earth = vm_types_find(inst.vm.types,
                                      "earth");
        printf("batch20 earth type %p sphere %d rad %.0f\n",
               (void *)earth, earth ? earth->has_sphere : -1,
               earth ? earth->sphere_rad : 0);
        CHECK(earth && earth->has_sphere &&
                  earth->sphere_rad == 1100,
              "earth sphere type parsed");
        vm_run(&inst.vm, 60);
        {
            VmObject *eo = vm_create_object(&inst.vm,
                                            "earth",
                                            "P1", 0);
            VmObject *ec = vm_create_object(&inst.vm,
                                            "earthcloud",
                                            "P2", 0);
            CHECK(eo != NULL, "earth object created");
            CHECK(ec != NULL, "earthcloud created");
            if (eo) {
                eo->pos[0] = 39960;
                eo->pos[1] = -9670;
                eo->pos[2] = 5817;
            }
            if (ec) {
                ec->pos[0] = 39960;
                ec->pos[1] = -9670;
                ec->pos[2] = 5817;
            }
        }
        render_image_alloc(&img, 640, 480);
        cam[0] = 39960; cam[1] = -9670; cam[2] = -10000;
        fwd[0] = 0; fwd[1] = 0; fwd[2] = 1;
        up[0] = 0; up[1] = 1; up[2] = 0;
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, NULL, &img,
                           &stats),
              "batch20 moon render");
        printf("batch20 moon object px %ld\n",
               stats.object_pixels);
        CHECK(stats.object_pixels > 100,
              "earth sphere drawn");
        render_image_free(&img);
        level_free(&inst);
    } else {
        CHECK(0, "batch20 moon load");
    }
    levels_free(&levels);
    printf("batch20 render tests ok\n");
}

/* Batch 23: evidenced lens flare (0x0041ca30, five
 * diamond elements per light, centre fade, additive)
 * and radar (0x00414fb0, heading-up blips, range
 * 16000, background cell). */
static void batch23_test(const char *app)
{
    LevelList levels;
    LevelInstance inst;
    char err[512];
    const LevelEntry *e;
    RenderImage img;
    RenderStats stats;
    double cam[3], fwd[3], up[3];
    int i;
    memset(&levels, 0, sizeof levels);
    if (!levels_load(app, &levels, err, sizeof err)) {
        CHECK(0, "batch23 levels_load");
        return;
    }
    e = levels_find(&levels, 0);
    if (!e || !level_load(app, e, &inst, err, sizeof err)) {
        CHECK(0, "batch23 africa load");
        levels_free(&levels);
        return;
    }
    vm_run(&inst.vm, 600);
    inst.vm.present.hud_on = 1;
    if (inst.vm.hero) {
        for (i = 0; i < 3; i++) {
            cam[i] = inst.vm.hero->pos[i] -
                     inst.vm.hero->forward[i] * 2500;
            fwd[i] = inst.vm.hero->forward[i];
            up[i] = inst.vm.hero->up[i];
        }
        cam[1] -= 1400;
    } else {
        cam[0] = cam[2] = 0; cam[1] = -2000;
        fwd[0] = 0; fwd[1] = 0; fwd[2] = 1;
        up[0] = 0; up[1] = 1; up[2] = 0;
    }
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&inst.vm, app, &inst.env, cam, fwd,
                       up, NULL, NULL, &img, &stats),
          "batch23 africa render");
    printf("batch23 africa: flare elements %ld px %ld "
           "radar blips %ld proj %ld\n",
           stats.flare_elements, stats.lensflare_pixels,
           stats.radar_blips, stats.radar_projectiles);
    /* Screenshot for the batch report (local-only,
     * retail textures): chase frame 600, hud on --
     * radar bottom-centre, flare chain on the sun. */
    render_ppm_save("docs/images/africa-flare-radar.ppm",
                    &img);
    CHECK(stats.radar_blips > 0, "radar unit blips drawn");
    CHECK(stats.radar_blips <= 32, "radar blip cap 32");
    /* Sun is in frame in this chase view (batch 20), so
     * the five-element chain draws. */
    CHECK(stats.flare_elements >= 5,
          "lens flare elements drawn");
    CHECK(stats.lensflare_pixels > 1000,
          "lens flare pixels drawn");
    /* Flare off via settings: no elements. */
    {
        RenderSettings rs;
        RenderStats st2;
        memset(&rs, 0, sizeof rs);
        rs.lensflare = -1;
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &img, &st2),
              "batch23 flare-off render");
        CHECK(st2.flare_elements == 0 &&
                  st2.lensflare_pixels == 0,
              "lens flare off switch");
        CHECK(st2.radar_blips == stats.radar_blips,
              "radar unaffected by flare switch");
    }
    /* Looking away from the sun: sun chain behind camera.
     * Batch 26 blamp point lights now feed the flare pool,
     * so lamp chains in that direction legitimately draw
     * (multiples of five elements, no sun chain). */
    {
        double bfwd[3] = { -fwd[0], -fwd[1], -fwd[2] };
        RenderStats st3;
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           bfwd, up, NULL, NULL, &img, &st3),
              "batch23 away render");
        printf("batch23 away: flare elements %ld\n",
               st3.flare_elements);
        CHECK(st3.flare_elements % 5 == 0,
              "away flare is whole lamp chains only");
    }
    render_image_free(&img);
    level_free(&inst);
    levels_free(&levels);
    printf("batch23 render tests ok\n");
}

/* Batch 24: sprite gates (0x004166f0), terrain detail
 * grids + UV windows (0x00411580/0x004118a0), water
 * 2x2 wave quads, target markers (0x0041ca30 half 2). */
static void batch24_test(const char *app)
{
    LevelList levels;
    LevelInstance inst;
    char err[512];
    const LevelEntry *e;
    RenderImage img;
    RenderStats stats;
    double cam[3], fwd[3], up[3];
    int i;
    memset(&levels, 0, sizeof levels);
    if (!levels_load(app, &levels, err, sizeof err)) {
        CHECK(0, "batch24 levels_load");
        return;
    }
    e = levels_find(&levels, 0);
    if (!e || !level_load(app, e, &inst, err, sizeof err)) {
        CHECK(0, "batch24 africa load");
        levels_free(&levels);
        return;
    }
    vm_run(&inst.vm, 600);
    inst.vm.present.hud_on = 1;
    if (inst.vm.hero) {
        for (i = 0; i < 3; i++) {
            cam[i] = inst.vm.hero->pos[i] -
                     inst.vm.hero->forward[i] * 2500;
            fwd[i] = inst.vm.hero->forward[i];
            up[i] = inst.vm.hero->up[i];
        }
        cam[1] -= 1400;
    } else {
        cam[0] = cam[2] = 0; cam[1] = -2000;
        fwd[0] = 0; fwd[1] = 0; fwd[2] = 1;
        up[0] = 0; up[1] = 1; up[2] = 0;
    }
    /* Synthetic sprite pool in front of the camera:
     * one big/near (drawn), one tiny (r <= 1.5 gate),
     * one beyond 20000 (depth gate), one behind. */
    {
        double p[3];
        for (i = 0; i < 3; i++)
            p[i] = cam[i] + fwd[i] * 3000;
        vm_spawn_sprite(&inst.vm, VM_SPRITE_SMOKE, 100, p,
                        900, 0x80ffffffu);
        vm_spawn_sprite(&inst.vm, VM_SPRITE_SMOKE, 100, p,
                        10, 0x80ffffffu);
        for (i = 0; i < 3; i++)
            p[i] = cam[i] + fwd[i] * 25000;
        vm_spawn_sprite(&inst.vm, VM_SPRITE_SMOKE, 100, p,
                        9000, 0x80ffffffu);
        for (i = 0; i < 3; i++)
            p[i] = cam[i] - fwd[i] * 3000;
        vm_spawn_sprite(&inst.vm, VM_SPRITE_SMOKE, 100, p,
                        900, 0x80ffffffu);
        /* Explosion effect for the screenshot. */
        for (i = 0; i < 3; i++)
            p[i] = cam[i] + fwd[i] * 4500;
        p[1] -= 300;
        vm_spawn_effect(&inst.vm, 2, 100, p, NULL, 600,
                        0xc0ff8040u);
    }
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&inst.vm, app, &inst.env, cam, fwd,
                       up, NULL, NULL, &img, &stats),
          "batch24 africa render");
    printf("batch24 africa: terrain tiles %ld detail %ld "
           "sprites %ld culled %ld markers %ld "
           "terrain px %ld sprite px %ld\n",
           stats.terrain_tiles_drawn,
           stats.terrain_detail_high, stats.sprites_drawn,
           stats.sprites_culled, stats.markers_drawn,
           stats.terrain_pixels, stats.sprite_pixels);
    render_ppm_save("docs/images/africa-batch24.ppm", &img);
    CHECK(stats.terrain_detail_high == 1,
          "terrain high detail default");
    CHECK(stats.terrain_tiles_drawn > 20,
          "terrain tiles submitted");
    CHECK(stats.sprites_drawn >= 1,
          "near sprite drawn");
    CHECK(stats.sprites_culled >= 3,
          "tiny/far/behind sprites gated");
    CHECK(stats.markers_drawn > 0, "target markers drawn");
    CHECK(stats.markers_drawn <= 37, "marker cap 37");
    /* Low detail: toggle off + controls lock (retail
     * gate) -> corner grid, fewer terrain triangles. */
    {
        RenderSettings rs;
        RenderStats st2;
        memset(&rs, 0, sizeof rs);
        rs.detail = -1;
        inst.vm.controls_locked = 1;
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &img, &st2),
              "batch24 low-detail render");
        printf("batch24 low: detail %ld tris %ld "
               "(high %ld)\n", st2.terrain_detail_high,
               st2.triangles_drawn, stats.triangles_drawn);
        CHECK(st2.terrain_detail_high == 0,
              "terrain low detail gate");
        CHECK(st2.triangles_drawn < stats.triangles_drawn,
              "low detail fewer triangles");
        inst.vm.controls_locked = 0;
        /* Toggle off without lock stays high (retail). */
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &img, &st2),
              "batch24 toggle-off render");
        CHECK(st2.terrain_detail_high == 1,
              "toggle off alone stays high");
    }
    /* Lighting off (batch 60, video row 1): model
     * paths unlit fullbright, terrain stays lit.
     * Same scene, mean brightness must rise and the
     * frame must differ; object pixel count stable. */
    {
        RenderSettings rs;
        RenderStats stl;
        RenderImage img2;
        long i, diff = 0;
        double mean_on = 0, mean_off = 0;
        memset(&rs, 0, sizeof rs);
        rs.lighting = -1;
        render_image_alloc(&img2, 640, 480);
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, NULL, &img,
                           &stats),
              "batch60 lighting-on render");
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &img2, &stl),
              "batch60 lighting-off render");
        for (i = 0; i < 640L * 480 * 3; i++) {
            mean_on += img.rgb[i];
            mean_off += img2.rgb[i];
            if (img.rgb[i] != img2.rgb[i])
                diff++;
        }
        printf("batch60 lighting: mean %.2f -> %.2f, "
               "diff bytes %ld, object px %ld -> %ld\n",
               mean_on / (640.0 * 480 * 3),
               mean_off / (640.0 * 480 * 3), diff,
               stats.object_pixels, stl.object_pixels);
        CHECK(diff > 100, "lighting off changes frame");
        CHECK(mean_off > mean_on,
              "lighting off is brighter");
        render_image_free(&img2);
    }
    /* Battlescape markers/minimap (batch 43,
     * 0x0045d0b0/0x0045d400/0x0045d9a0): force two
     * units usable/attacking near the hero, select
     * one, render the map. */
    {
        RenderStats st3;
        VmObject *o;
        int forced = 0;
        inst.vm.present.map_on = 1;
        inst.vm.present.hud_on = 1;
        if (inst.vm.hero) {
            inst.vm.present.map_cx = inst.vm.hero->pos[0];
            inst.vm.present.map_cz = inst.vm.hero->pos[2];
        }
        inst.vm.present.map_range = 60000;
        for (o = inst.vm.objects; o && forced < 2;
             o = o->next) {
            if (o->destroyed || !o->type ||
                o == inst.vm.hero)
                continue;
            o->pos[0] = inst.vm.present.map_cx +
                        (forced ? 20000 : -20000);
            o->pos[2] = inst.vm.present.map_cz;
            if (forced)
                o->attacking = 1;
            else {
                o->usable = 1;
                inst.vm.present.map_selection[0] = o;
                inst.vm.present.n_map_selection = 1;
            }
            forced++;
        }
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, NULL, &img, &st3),
              "batch43 battlescape render");
        printf("batch43 battlescape: markers %ld "
               "minimap %ld\n", st3.map_markers,
               st3.minimap_blips);
        CHECK(st3.map_markers >= 2, "map markers drawn");
        CHECK(st3.minimap_blips >= 2, "minimap blips");
        render_ppm_save("docs/images/battlescape-batch43.ppm",
                        &img);
        inst.vm.present.map_on = 0;
    }
    render_image_free(&img);
    level_free(&inst);
    /* Oceanic water: 2x2 wave quads per bit13 tile. */
    e = levels_find(&levels, 2);
    if (e && level_load(app, e, &inst, err, sizeof err)) {
        vm_run(&inst.vm, 600);
        inst.vm.present.hud_on = 1;
        if (inst.vm.hero) {
            for (i = 0; i < 3; i++) {
                cam[i] = inst.vm.hero->pos[i] -
                         inst.vm.hero->forward[i] * 2500;
                fwd[i] = inst.vm.hero->forward[i];
                up[i] = inst.vm.hero->up[i];
            }
            cam[1] -= 1400;
        }
        render_image_alloc(&img, 640, 480);
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, NULL, &img,
                           &stats),
              "batch24 oceanic render");
        printf("batch24 oceanic: water quads %ld px %ld\n",
               stats.water_quads, stats.water_pixels);
        CHECK(stats.water_quads > 0, "water wave quads");
        CHECK(stats.water_quads % 4 == 0,
              "water quads in fours per tile");
        render_image_free(&img);
        level_free(&inst);
    } else {
        CHECK(0, "batch24 oceanic load");
    }
    levels_free(&levels);
    printf("batch24 render tests ok\n");
}


/* Batch 49: debug toggles (0x00414090), flash fade
 * (0x0041e900), caps decode/dump (0x0041ed00/0x0041ef30),
 * geometry mirror types present + wire/flat renders. */
static void batch49_test(const char *app)
{
    RenderSettings rs;
    unsigned int flash[2] = { 0x80ffffffu, 0u };
    RenderCaps caps;
    unsigned int flags;
    int unable = -1;
    char buf[1024];
    memset(&rs, 0, sizeof rs);
    render_debug_toggle(&rs, 0);
    CHECK(rs.fill_mode == 1 && rs.shade_mode == 2 &&
          rs.filter_mode == 2, "batch49 fill cycle to point");
    render_debug_toggle(&rs, 0);
    CHECK(rs.fill_mode == 2, "batch49 fill wire");
    render_debug_toggle(&rs, 0);
    CHECK(rs.fill_mode == 3, "batch49 fill solid");
    render_debug_toggle(&rs, 1);
    CHECK(rs.shade_mode == 1, "batch49 shade flat");
    render_debug_toggle(&rs, 1);
    CHECK(rs.shade_mode == 2, "batch49 shade gouraud");
    render_debug_toggle(&rs, 2);
    CHECK(rs.filter_mode == 4, "batch49 filter 2->4");
    render_debug_toggle(&rs, 2);
    CHECK(rs.filter_mode == 6, "batch49 filter 4->6");
    render_debug_toggle(&rs, 2);
    CHECK(rs.filter_mode == 1, "batch49 filter 6->1");
    render_flash_fade(flash);
    CHECK(flash[0] == 0x70efefefu && flash[1] == 0,
          "batch49 flash fade -0x10 per byte");
    flash[0] = 0x000f0f0fu;
    render_flash_fade(flash);
    CHECK(flash[0] == 0, "batch49 flash fade clamps at 0");
    memset(&caps, 0, sizeof caps);
    caps.caps_a = 0x3000;      /* stipple + fog-table bits */
    caps.caps_b = 0x2a;        /* bilinear|mipmap|trilinear */
    caps.caps_c = 0x80;        /* fog */
    caps.caps_d = 0x21;
    caps.caps_e = 0x88;
    caps.caps_f = 0x12;
    caps.caps_g = 0x22;
    caps.texture_mem = 0x800000;
    caps.palettize_ok = 1;
    flags = render_caps_decode(&caps, 0x400, &unable);
    CHECK(!unable, "batch49 caps additive able");
    CHECK((flags & 0x800) && (flags & 0x10000) &&
          (flags & 0x40000) && (flags & 0x20000) &&
          (flags & 1) && (flags & 0x80) && (flags & 0x200) &&
          (flags & 0x400) && (flags & 0x40) &&
          (flags & 0x80000) && (flags & 0x100000),
          "batch49 caps decode all features");
    caps.texture_mem = 0x1000; /* low memory forces disable 4 */
    flags = render_caps_decode(&caps, 0, &unable);
    CHECK(!(flags & 0x40000) && !(flags & 0x20000) &&
          (flags & 0x10000),
          "batch49 caps low-vmem kills mip/trilinear");
    caps.caps_f = 0;
    flags = render_caps_decode(&caps, 0x400, &unable);
    CHECK(unable && !(flags & 0x200) && !(flags & 0x400),
          "batch49 caps additive/inverse unable arms");
    render_caps_dump(0x40 | 1 | 8 | 0x10, 3661, 125, 7,
                     buf, sizeof buf);
    CHECK(strstr(buf, "\npalettization ok") &&
          strstr(buf, "\nfog ok") &&
          strstr(buf, "\nsound  on 3d") &&
          strstr(buf, "time since switch on 1 : 1 : 1") &&
          strstr(buf, "time since game on 0 : 2 : 5:7"),
          "batch49 caps dump lines");
    /* Wire/flat renders + mirror types on a real phase. */
    {
        LevelList levels;
        const LevelEntry *e;
        LevelInstance inst;
        char err[256];
        RenderImage img, wire;
        RenderStats st, stw;
        double cam[3], fwd[3], up[3];
        int i, flips = 0, diff = 0;
        if (!levels_load(app, &levels, err, sizeof err) ||
            !(e = levels_find(&levels, 0)) ||
            !level_load(app, e, &inst, err, sizeof err)) {
            CHECK(0, "batch49 africa load");
            return;
        }
        if (inst.vm.types)
            for (i = 0; i < inst.vm.types->ntypes; i++) {
                VmType *t = inst.vm.types->types[i];
                if (t->draw_flags & (VM_DRAW_FLIPX |
                                     VM_DRAW_FLIPZ))
                    flips++;
            }
        printf("batch49 africa flip types %d\n", flips);
        CHECK(flips > 0, "batch49 mirror types present");
        vm_run(&inst.vm, 600);
        for (i = 0; i < 3; i++) {
            cam[i] = inst.vm.hero->pos[i] -
                     inst.vm.hero->forward[i] * 2500;
            fwd[i] = inst.vm.hero->forward[i];
            up[i] = inst.vm.hero->up[i];
        }
        cam[1] -= 1400;
        render_image_alloc(&img, 640, 480);
        render_image_alloc(&wire, 640, 480);
        memset(&rs, 0, sizeof rs);
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &img, &st),
              "batch49 solid render");
        rs.fill_mode = 2;
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &wire, &stw),
              "batch49 wire render");
        for (i = 0; i < 640 * 480 * 3; i++)
            if (img.rgb[i] != wire.rgb[i])
                diff++;
        printf("batch49 wire diff bytes %d tris %ld/%ld\n",
               diff, stw.triangles_drawn, st.triangles_drawn);
        CHECK(diff > 1000 && stw.triangles_drawn > 0,
              "batch49 wireframe differs from solid");
        render_ppm_save("docs/images/africa-wire-batch49.ppm",
                        &wire);
        rs.fill_mode = 3;
        rs.shade_mode = 1;
        CHECK(render_scene(&inst.vm, app, &inst.env, cam,
                           fwd, up, NULL, &rs, &wire, &stw),
              "batch49 flat render");
        diff = 0;
        for (i = 0; i < 640 * 480 * 3; i++)
            if (img.rgb[i] != wire.rgb[i])
                diff++;
        printf("batch49 flat diff bytes %d\n", diff);
        CHECK(diff > 100, "batch49 flat shade differs");
        render_image_free(&img);
        render_image_free(&wire);
        level_free(&inst);
        levels_free(&levels);
    }
    printf("batch49 render tests ok\n");
}


/* Batch 50: dirty rects (0x0046f950/0x0046f9f0/0x0046fa60),
 * driver/mode picks (0x0046f390/0x0046f480/0x0046f510/
 * 0x0046f600), scene gate (0x0046f310/0x0046f350), texture
 * convert (0x004975a0), palette (0x00497e80/0x00497f60). */
static void batch50_test(void)
{
    RenderRect full[3], out[20];
    RenderRect a[3] = { {0,0,10,10}, {5,5,20,20}, {100,100,110,110} };
    RenderRect b[2] = { {0,0,0,5}, {50,50,40,60} };
    RenderDriver drivers[3] = { {1,0,0}, {3,0,1}, {2,1,0} };
    RenderMode modes[3] = { {1,320,240,16}, {2,640,480,16},
                            {3,640,480,16} };
    int compat[3], driver, mode, n, count;
    RenderSceneGate gate = { 1, 1 };
    RenderImage img;
    unsigned short px16[4];
    unsigned int px32[4], palette[8];
    unsigned char idx[4];
    unsigned char rgb[12] = { 255,0,0, 0,255,0, 0,0,0, 255,0,0 };
    render_dirty_full(full, 640, 480);
    CHECK(full[0].r == 640 && full[2].b == 480,
          "batch50 dirty full");
    n = render_dirty_merge(out, a, 3, b, 2);
    CHECK(n == 2 && out[0].l == 0 && out[0].r == 20 &&
          out[1].l == 100, "batch50 dirty merge overlap+invalid");
    CHECK(render_dirty_copy(out, a, 3) == 3 && out[2].l == 100,
          "batch50 dirty copy");
    {
        RenderRect many[12];
        int i;
        for (i = 0; i < 12; i++) {
            many[i].l = i * 100; many[i].t = 0;
            many[i].r = i * 100 + 10; many[i].b = 10;
        }
        n = render_dirty_merge(out, many, 12, NULL, 0);
        CHECK(n == 1 && out[0].l == 0 && out[0].r == 1110,
              "batch50 dirty >10 collapses to bounding box");
    }
    CHECK(render_pick_driver(drivers, 3, 1) == 1,
          "batch50 pick driver mode-compat preference");
    CHECK(render_pick_driver(drivers, 3, 2) == 2,
          "batch50 pick driver hardware preference");
    CHECK(render_pick_driver(drivers, 3, 4) == -100,
          "batch50 pick driver none");
    CHECK(render_pick_mode(modes, 3, 1) == 2,
          "batch50 pick mode prefers 640x480x16");
    CHECK(render_pick_mode(modes, 3, 4) == -100,
          "batch50 pick mode none");
    CHECK(render_mark_modes(&drivers[1], modes, 3, compat, 0) &&
          compat[0] && compat[1] && compat[2],
          "batch50 mark modes");
    driver = -25; mode = -24;
    CHECK(!render_choose_driver_mode(drivers, 3, modes, 3, 0, 1,
                                     &driver, &mode),
          "batch50 choose window not windowable fails");
    driver = -25; mode = -25;
    CHECK(render_choose_driver_mode(drivers, 3, modes, 3, 1, 1,
                                    &driver, &mode) &&
          driver == 2 && mode == -24,
          "batch50 choose any+window arm");
    driver = 0; mode = 1;
    CHECK(!render_choose_driver_mode(drivers, 3, modes, 3, 1, 0,
                                     &driver, &mode),
          "batch50 choose incompatible pair fails");
    CHECK(render_scene_begin(&gate) && gate.depth == 0 &&
          !render_scene_begin(&gate) &&
          render_scene_end(&gate) && gate.depth == 1,
          "batch50 scene gate counter");
    gate.device = 0;
    CHECK(!render_scene_end(&gate), "batch50 scene gate no device");
    img.w = 2; img.h = 2; img.rgb = rgb;
    /* 565 plain: red -> 0xf800, green -> 0x07e0, black 0. */
    CHECK(render_convert_rgb(&img, 16, 0xf800, 0x07e0, 0x001f, 0,
                             0, 0, px16, 4) &&
          px16[0] == 0xf800 && px16[1] == 0x07e0 && px16[2] == 0,
          "batch50 convert 565");
    /* 1555 alpha mode 1: alpha=trunc(255*0.8)=204, /255=0
     * after divisor; brighten arm r=trunc(42.5+212.5)=255. */
    CHECK(render_convert_rgb(&img, 16, 0x7c00, 0x03e0, 0x001f,
                             0x8000, 1, 0, px16, 4) &&
          px16[2] == 0 && (px16[0] & 0x7c00) == 0x7c00,
          "batch50 convert alpha black+brighten");
    /* mode 5: rgb zeroed, alpha from length. */
    CHECK(render_convert_rgb(&img, 16, 0x7c00, 0x03e0, 0x001f,
                             0x8000, 5, 0x20000000u, px16, 4) &&
          (px16[0] & 0x7fff) == 0,
          "batch50 convert mode5 zeroes rgb");
    CHECK(render_convert_rgb(&img, 32, 0xff0000, 0xff00, 0xff, 0,
                             0, 0, px32, 8) &&
          px32[0] == 0xff0000 && px32[1] == 0xff00,
          "batch50 convert 32bpp");
    CHECK(!render_convert_rgb(&img, 24, 0xff0000, 0xff00, 0xff, 0,
                              0, 0, px32, 8),
          "batch50 convert unknown depth");
    n = render_palette_build(&img, 8, palette, &count);
    CHECK(n == 3 && count == 3 && palette[0] == 0xff0000 &&
          palette[2] == 0, "batch50 palette build");
    CHECK(render_palettise(&img, palette, count, 8, idx, 2) &&
          idx[0] == 0 && idx[1] == 1 && idx[3] == 0,
          "batch50 palettise");
    CHECK(!render_palette_build(&img, 2, palette, &count) &&
          count == 2, "batch50 palette overflow");
    printf("batch50 render tests ok\n");
}


static void batch51_test(void)
{
    RenderTexFormat fmts[4];
    RenderDriverInfo drivers[5];
    unsigned int guid[4] = { 1, 2, 3, 4 };
    unsigned int caps[0x33];
    int count = 0, w, h, saved;
    RenderSwitches sw;
    CHECK(render_depth_mask(16) == 0x400 &&
          render_depth_mask(32) == 0x100 &&
          render_depth_mask(7) == -100,
          "batch51 depth mask");
    memset(fmts, 0, sizeof fmts);
    fmts[0].flags = 0x20; fmts[0].field20 = 2;
    fmts[1].flags = 0x20; fmts[1].field20 = 1;
    CHECK(render_pick_palettised_format(fmts, 4, 0) == 1 &&
          render_pick_palettised_format(fmts, 4, 1) == -1,
          "batch51 palettised pick + 16bit gate");
    fmts[2].counts[1] = 5; fmts[2].counts[2] = 5;
    fmts[2].counts[3] = 5;
    fmts[3].counts[1] = 5; fmts[3].counts[2] = 5;
    fmts[3].counts[3] = 6;
    CHECK(render_pick_rgb_format(fmts, 4) == 3,
          "batch51 rgb pick prefers 565");
    fmts[0].counts[1] = 5; fmts[0].counts[2] = 5;
    fmts[0].counts[3] = 5; fmts[0].counts[4] = 1;
    fmts[1].counts[1] = 4; fmts[1].counts[2] = 4;
    fmts[1].counts[3] = 4; fmts[1].counts[4] = 4;
    CHECK(render_pick_alpha_format(fmts, 4) == 1,
          "batch51 alpha pick prefers 4444");
    memset(caps, 0, sizeof caps);
    caps[33] = 1; caps[39] = 0x400; caps[40] = 7;
    CHECK(render_driver_enum_add(drivers, &count, guid,
                                 "name", "desc", caps, NULL,
                                 1, 1, 16) && count == 0,
          "batch51 enum skips hardware");
    CHECK(render_driver_enum_add(drivers, &count, guid,
                                 "name", "desc", caps, NULL,
                                 0, 1, 16) && count == 1 &&
          drivers[0].hardware && drivers[0].flag_a &&
          drivers[0].flag_b && drivers[0].flag_c &&
          !strcmp(drivers[0].name, "name"),
          "batch51 enum record + derived flags");
    CHECK(render_resize_action(1, 0, 640, 480, 640, 480,
                               &w, &h) == 2 &&
          render_resize_action(0, 1, 10, 10, 640, 480,
                               &w, &h) == 0 &&
          render_resize_action(0, 0, 10, 900, 640, 480,
                               &w, &h) == 1 && w == 50 &&
          render_resize_action(0, 0, 500, 400, 640, 480,
                               &w, &h) == 0 &&
          render_resize_action(0, 0, 300, 480, 640, 480,
                               &w, &h) == 1,
          "batch51 resize decision");
    CHECK(render_dialog_preset(9, 3, 1) == 1 &&
          render_dialog_preset(2, 3, 1) == 2 &&
          render_dialog_result(0, 3, 2, &saved) == -25 &&
          render_dialog_result(1, 3, 2, &saved) == 2 &&
          saved == 2,
          "batch51 dialog preset/result");
    memset(&sw, 0, sizeof sw);
    render_switches_defaults(&sw);
    CHECK((sw.features & 0x3eu) == 0x3eu && sw.auto_blend,
          "batch51 switch defaults");
    CHECK(render_parse_switch(&sw, "nosound") &&
          !(sw.features & 8u) &&
          render_parse_switch(&sw, "nolensflare") &&
          !(sw.features & 2u) &&
          render_parse_switch(&sw, "nofog") &&
          (sw.disable & 1u) &&
          render_parse_switch(&sw, "2mb") &&
          sw.texture_mem == 0x200000u &&
          render_parse_switch(&sw, "16bit") &&
          (sw.misc & 8u) &&
          render_parse_switch(&sw, "primary") &&
          (sw.disable & 0xc00u) == 0x400u &&
          render_parse_switch(&sw, "secondary") &&
          (sw.disable & 0xc00u) == 0x800u &&
          !render_parse_switch(&sw, "bogus") &&
          sw.unknown == 1,
          "batch51 switch table");
    printf("batch51 render tests ok\n");
}

static void batch52_test(void)
{
    RenderMode modes[4] = { {0,640,480,16}, {0,800,600,16},
                            {0,640,480,16}, {0,640,480,32} };
    unsigned int desc[27], front, back;
    unsigned char flags[256];
    RenderTexRegistry *reg = calloc(1, sizeof *reg);
    int triple[3] = { 3, 2, 2 }, src[3] = { 1, 1, 3 }, dst[3];
    int restore, handled, minmax[4], w, h, i;
    RenderRect a[2] = { {0,0,10,10}, {100,100,110,110} };
    RenderRect out[4];
    CHECK(reg != NULL, "batch52 registry alloc");
    CHECK(render_pick_display_mode(modes, 4) == 2 &&
          render_pick_display_mode(modes + 1, 1) == 0 &&
          render_pick_display_mode(modes, 0) == -1,
          "batch52 display mode last 640x480x16 wins");
    memset(desc, 0xff, sizeof desc);
    render_surface_desc_init(desc);
    CHECK(desc[0] == 0x6c && desc[1] == 0 && desc[26] == 0,
          "batch52 surface desc init");
    CHECK(render_create_surface_caps(0x200, 1) == 0xa00 &&
          render_create_surface_caps(0x200, 0) == 0x200,
          "batch52 create surface system-memory cap");
    render_surface_caps(0, 0, 0, &front, &back);
    CHECK(front == 0x200 && back == 0x2840,
          "batch52 windowed surface caps");
    render_surface_caps(0, 1, 1, &front, &back);
    CHECK(back == (0x2840 | 0x3800 | 0x800),
          "batch52 windowed triple+sysmem caps");
    render_surface_caps(1, 1, 0, &front, &back);
    CHECK(front == 0x6218 && back == 0x6218,
          "batch52 fullscreen flipping caps");
    render_surface_size_clamp(10, 900, &w, &h);
    CHECK(w == 50 && h == 900, "batch52 surface size clamp");
    render_palette_flags(0, flags);
    CHECK(flags[0] == 0x40 && flags[9] == 0x40 &&
          flags[10] == 1 && flags[245] == 1 &&
          flags[246] == 0x40 && flags[255] == 0x40,
          "batch52 palette flags windowed reserves 10+10");
    render_palette_flags(1, flags);
    CHECK(flags[0] == 0x40 && flags[1] == 1 &&
          flags[254] == 1 && flags[255] == 0x40,
          "batch52 palette flags fullscreen reserves 1+1");
    CHECK(render_zbuffer_depth(0x100) == 32 &&
          render_zbuffer_depth(0x200) == 24 &&
          render_zbuffer_depth(0x400) == 16 &&
          render_zbuffer_depth(0x800) == 8 &&
          render_zbuffer_depth(0x1000) == 0 &&
          render_zbuffer_caps(1) == (0x20800 | 0x3800) &&
          render_zbuffer_caps(0) == 0x20800,
          "batch52 zbuffer depth/caps");
    CHECK(render_texreg_add(reg, "a.ppm", 1, 1) == 1 &&
          reg->count == 1 && reg->loaded == 1 &&
          !strcmp(reg->names[0], "a.ppm"),
          "batch52 texreg add+load");
    CHECK(render_texreg_add(reg, "b.ppm", 1, 0) == 0 &&
          reg->count == 1 && reg->names[1][0] == '\0',
          "batch52 texreg load failure clears slot");
    CHECK(render_texreg_add(reg, "", 1, 0) == 1 &&
          reg->count == 2 && reg->loaded == 1,
          "batch52 texreg empty name counts");
    CHECK(render_texreg_add(reg, "c.ppm", 0, 0) == 1 &&
          reg->count == 3 && reg->loaded == 1,
          "batch52 texreg deferred load");
    for (i = 0; i < 120; i++) {
        reg->handles[i] = (unsigned int)(i + 1);
        reg->saved_handles[i] = (unsigned int)(1000 + i);
    }
    render_texreg_set_handles(reg, 1);
    CHECK(reg->handles[0] == 0 && reg->handles[2] == 0 &&
          reg->handles[3] == 4,
          "batch52 texreg clear first count handles");
    render_texreg_set_handles(reg, 1);
    render_texreg_set_handles(reg, 0);
    CHECK(reg->handles[0] == 1000 && reg->handles[119] == 1119,
          "batch52 texreg restore saved handles");
    reg->count = 0x77;
    CHECK(render_texreg_add(reg, "x.ppm", 0, 0) == -1,
          "batch52 texreg cap");
    free(reg);
    render_state_triple_set(triple, src, 1, &restore);
    render_state_triple_get(triple, dst);
    CHECK(dst[0] == 1 && dst[1] == 1 && dst[2] == 3 && restore,
          "batch52 state triple set/get");
    render_state_triple_set(triple, NULL, 0, &restore);
    CHECK(triple[0] == 1 && !restore,
          "batch52 state triple null keeps");
    CHECK(render_clear_flags(3, 0) == 2 &&
          render_clear_flags(3, 2) == 3 &&
          render_clear_flags(2, 0) == 3,
          "batch52 clear flags");
    CHECK(render_present_rects(out, a, 2, NULL, 0, 5, 7) == 2 &&
          out[0].l == 5 && out[0].t == 7 &&
          out[1].r == 115 && out[1].b == 117,
          "batch52 present rects merge+offset");
    CHECK(render_wndproc_action(0x0f, 1, 0, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 1 &&
          handled, "batch52 wndproc paint");
    CHECK(render_wndproc_action(3, 1, 0, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 2 &&
          render_wndproc_action(5, 1, 0, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 3 &&
          render_wndproc_action(6, 1, 0, 1, 1, 640, 480,
                                640, 480, &handled, minmax) == 4 &&
          render_wndproc_action(6, 1, 0, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 0,
          "batch52 wndproc move/size/activate");
    CHECK(render_wndproc_action(0x20, 1, 1, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 5 &&
          handled &&
          render_wndproc_action(0x20, 1, 0, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 0,
          "batch52 wndproc setcursor fullscreen only");
    CHECK(render_wndproc_action(0x24, 1, 1, 1, 0, 320, 240,
                                640, 480, &handled, minmax) == 7 &&
          minmax[0] == 640 && minmax[3] == 480 &&
          render_wndproc_action(0x24, 1, 0, 1, 0, 320, 240,
                                640, 480, &handled, minmax) == 7 &&
          minmax[0] == 320 && minmax[2] == -1,
          "batch52 wndproc minmax");
    CHECK(render_wndproc_action(0x216, 1, 1, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 8 &&
          handled &&
          render_wndproc_action(0x85, 1, 1, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 9 &&
          render_wndproc_action(0x0f, 0, 0, 1, 0, 640, 480,
                                640, 480, &handled, minmax) == 0 &&
          !handled,
          "batch52 wndproc moving/ncpaint/inactive");
    CHECK(!strcmp(render_error_string(0), "No error.") &&
          !strcmp(render_error_string(0x887601c2u),
                  "Access to this surface is being refused "
                  "because the surface memory is gone. The "
                  "DirectDrawSurface object representing this "
                  "surface should have Restore called on it.") &&
          !strcmp(render_error_string(0x887602d5u),
                  "D3DERR_TEXTURE_LOAD_FAILED") &&
          !strcmp(render_error_string(0x12345678u),
                  "Unrecognized error value."),
          "batch52 error string table");
    printf("batch52 render tests ok\n");
}

static int walk_order[8], walk_n;
static void walk_cb(void *data)
{
    walk_order[walk_n++] = *(int *)data;
}

static void batch53_test(void)
{
    RenderTexTable *tab = calloc(1, sizeof *tab);
    RenderTexRegistry *reg = calloc(1, sizeof *reg);
    RenderStatePair pairs[6];
    RenderQuadVert quad[4];
    RenderMeshVert verts[256];
    unsigned short idx[1024];
    int ntris, i, comp, inmem, border, flush;
    float cr[3], vp[8];
    const float a[3] = { 1, 0, 0 }, b[3] = { 0, 0, 0 },
                c[3] = { 0, 1, 0 };
    const char prev[3][48] = { "a.ppm", "b.ppm", "c.ppm" };
    const char *names[3] = { "a.ppm", "b.ppm", "x.ppm" };
    int d0 = 0, d1 = 1, d2 = 2, d3 = 3;
    RenderObjNode child = { NULL, NULL, walk_cb, &d2 };
    RenderObjNode n1 = { NULL, &child, walk_cb, &d1 };
    RenderObjNode n0 = { &n1, NULL, walk_cb, &d0 };
    RenderObjNode n3 = { NULL, NULL, walk_cb, &d3 };
    CHECK(tab && reg, "batch53 alloc");
    CHECK(render_tex_register(tab, "a.ppm", 1, 1, 0x81, 0,
                              0) == 0 &&
          tab->entries[0].level == 0x81 &&
          (tab->entries[0].flags & 7) == 2 &&
          (tab->entries[0].flags & 8) != 0,
          "batch53 tex register mode1 promoted, flag bit3");
    CHECK(render_tex_register(tab, "a.ppm", 0, 3, 2, 1,
                              0x200) == 0 && tab->count == 1 &&
          tab->entries[0].level == 0x81,
          "batch53 tex register dedupe untouched");
    CHECK(render_tex_register(tab, "b.ppm", 0, 1, 2, 1,
                              0x200) == 1 &&
          (tab->entries[1].flags & 7) == 1 &&
          (tab->entries[1].flags & 0x20) != 0,
          "batch53 tex register mode1 kept with caps200");
    tab->count = 120;
    CHECK(render_tex_register(tab, "z.ppm", 0, 0, 0, 0,
                              0) == -1,
          "batch53 tex register cap 120");
    tab->count = 2;
    CHECK(render_tex_estimate(&tab->entries[0], 0, 0) ==
          0x400 * 2 &&
          render_tex_estimate(&tab->entries[0], 0x40, 0) ==
          0x400 * 2 + 0x200 &&
          render_tex_estimate(&tab->entries[1], 0x240, 1) ==
          (0x10000 * 0x86 / 100) * 2 + 0x200,
          "batch53 tex estimate arms");
    tab->entries[0].est = 100;
    tab->entries[1].est = 300;
    CHECK(render_tex_trim_count(tab, 0, 250) == 1 &&
          render_tex_trim_count(tab, 500, 250) == 2 &&
          render_tex_trim_count(tab, 0, 9999) == -1,
          "batch53 tex trim count");
    /* Rescue: level 255 entry downgraded at threshold
     * 255, level 1 restored. */
    tab->entries[0].level = 1;
    tab->entries[1].level = 255;
    tab->entries[1].flags = 0;
    i = render_tex_rescue(tab, 0, 50, 0, 0);
    CHECK(i == 75 && tab->entries[1].est == 75 &&
          (tab->entries[1].flags & 0x40) != 0 &&
          tab->entries[0].est == 0x1000 * 2,
          "batch53 tex rescue threshold pass");
    CHECK(render_tex_prefix_match(prev, 3, names, 3) == 2,
          "batch53 tex prefix match");
    tab->entries[0].flags |= 0x200;
    render_tex_flag_counts(tab, &comp, &inmem);
    CHECK(comp == 1 && inmem == 1, "batch53 tex flag counts");
    reg->count = 3; reg->loaded = 3;
    reg->handles[0] = reg->handles[1] = reg->handles[2] = 9;
    render_texreg_release_from(reg, 1);
    CHECK(reg->count == 1 && reg->loaded == 1 &&
          reg->handles[0] == 9 && reg->handles[1] == 0,
          "batch53 texreg release from");
    render_texreg_release_all(reg);
    CHECK(reg->count == 0 && reg->loaded == 0 &&
          reg->handles[0] == 0, "batch53 texreg release all");
    walk_n = 0;
    n1.next = &n3;
    render_obj_walk(&n0);
    CHECK(walk_n == 4 && walk_order[0] == 0 &&
          walk_order[1] == 1 && walk_order[2] == 2 &&
          walk_order[3] == 3,
          "batch53 obj walk cb/children/sibling order");
    CHECK(render_drawlist_classify(0) == 0 &&
          render_drawlist_classify(7) == 0 &&
          render_drawlist_classify(8) == 1 &&
          render_drawlist_classify(0xf000) == 2,
          "batch53 drawlist classify");
    CHECK(render_object_far_culled(1000, 10, 0x20, 900) &&
          !render_object_far_culled(1000, 10, 0, 900) &&
          render_object_screen_culled(-50, 100, 40, 640, 480) &&
          !render_object_screen_culled(100, 100, 40, 640, 480),
          "batch53 object cull decisions");
    render_cross3(a, b, c, cr);
    CHECK(cr[0] == 0 && cr[1] == 0 && cr[2] == -1,
          "batch53 cross (c-b)x(a-b)");
    CHECK(render_rs_z(pairs, 0) == 2 && pairs[0].state == 7 &&
          pairs[0].value == 0 && pairs[1].state == 14,
          "batch53 rs z off");
    CHECK(render_rs_alpha_set(pairs, 0, 0) == 5 &&
          pairs[0].state == 0x13 && pairs[0].value == 5 &&
          pairs[4].state == 0x0e && pairs[4].value == 0 &&
          render_rs_alpha_set(pairs, 0x200, 0) == 2 &&
          render_rs_alpha_set(pairs, 0xa00, 1) == 6 &&
          pairs[5].state == 0x21,
          "batch53 rs alpha set arms");
    CHECK(render_rs_alpha_restore(pairs, 0, 3, 4) == 5 &&
          pairs[2].value == 3 && pairs[3].value == 4 &&
          render_rs_alpha_restore(pairs, 0x200, 3, 4) == 2,
          "batch53 rs alpha restore arms");
    CHECK(render_create_plan(3, 2, 0, 0) == (1|2|4|16|32|64) &&
          render_create_plan(0, 1, 0, 0x200) == (8|16|64),
          "batch53 create plan");
    render_viewport_rect(640, 480, vp);
    CHECK(vp[2] == 640 && vp[3] == 480 && vp[4] == 2 &&
          vp[7] == 240, "batch53 viewport rect");
    CHECK(render_wave_grid(5, 100, 10, 0, 1, verts, idx,
                           &ntris) == 25 && ntris == 32 &&
          verts[0].pos[0] == -200 && verts[0].pos[2] == -200 &&
          fabs(verts[12].pos[1] -
               sin(2 * 6.283185307179586 / 4 +
                    2 * 3.141592653589793 / 4) * 10) < 0.01,
          "batch53 wave grid verts/tris");
    CHECK(render_hemisphere(8, 5, 100, 1, 1, verts, idx,
                            &ntris) == 37 && ntris == 56 &&
          verts[36].pos[1] == -100 && verts[36].uv[0] == 0.5f &&
          fabs(verts[0].uv[1] - 0.4 / 5) < 0.001,
          "batch53 hemisphere verts/pole/uv");
    /* Two coincident verts merge normals when dot > 0.18. */
    memset(verts, 0, sizeof verts);
    verts[0].pos[0] = 0; verts[1].pos[0] = 1;
    verts[2].pos[1] = 1; verts[3].pos[0] = 0;
    verts[4].pos[0] = 2; verts[5].pos[1] = 2;
    {
        unsigned short faces[6] = { 0, 1, 2, 3, 4, 5 };
        CHECK(render_smooth_normals(verts, 6, faces, 2) &&
              verts[0].normal[2] == verts[3].normal[2] &&
              fabs(verts[0].normal[2]) > 0.9 &&
              !render_smooth_normals(verts, 0x401, faces, 2),
              "batch53 smooth normals merge + cap");
    }
    CHECK(render_quad_template_set(quad, 7, 10, 20, 110, 70,
                                   0x200) == 1 &&
          quad[0].x == 10 && quad[2].x == 110 &&
          quad[2].y == 70 && quad[0].word == 7 &&
          quad[0].u == 0.0625f && quad[3].v == 0.85f &&
          render_quad_template_set(quad, 7, 0, 0, 1, 1, 0) == 0,
          "batch53 quad template + flush decision");
    border = 0;
    CHECK(render_quad_template_set_border(quad, 0, 0, 0, 5, 5,
                                          0, &border, -1,
                                          &flush) == 1 &&
          border == 1 && quad[0].word == 7 && !flush &&
          render_quad_template_set_border(quad, 9, 0, 0, 5, 5,
                                          0x200, &border, 3,
                                          &flush) == 2 && flush,
          "batch53 quad border variant");
    free(tab);
    free(reg);
    printf("batch53 render tests ok\n");
}

static void batch54_test(void)
{
    /* Projection (0x412c90). */
    {
        float basis[12] = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
        float in[16] = {0,0,512, 0,0,0, 0.25f,0.75f,
                        0,0,0.5f, 0,0,0, 0,0};
        float cam[6], out[16];
        unsigned int fog[256] = {0};
        fog[4] = 0xff000000u;
        CHECK(render_project_vertices(basis, in, cam, out,
               0x11223344u, 2, 320, 240, 0, 640, 0, 480, 20500,
               fog) == 2, "batch54 project");
        CHECK(cam[2] == 512.0f && out[0] == 320.0f && out[1] == 240.0f, "batch54");
        CHECK(out[3] > 0.0019f && out[3] < 0.0020f, "batch54");
        {
            unsigned int w;
            memcpy(&w, &out[5], 4);
            CHECK(w == 0xff000000u, "batch54");
            memcpy(&w, &out[13], 4);
            CHECK((w & 0x10u) != 0, "batch54");
        }
        CHECK(out[6] == 0.25f && out[7] == 0.75f, "batch54");
        /* Near vertex reuses previous rhw. */
        CHECK(out[11] == out[3], "batch54");
    }
    /* Text cursor + glyph emit. */
    {
        RenderTextCursor c;
        RenderGlyphCell cells[128];
        RenderGlyphRec recs[8];
        int i, n;
        memset(cells, 0, sizeof cells);
        for (i = 32; i < 128; i++) {
            cells[i].w = 10.0f;
            cells[i].h = 12.0f;
            cells[i].page = (short)i;
        }
        render_text_cursor_reset(&c);
        CHECK(c.x == 8.0f && c.y == 24.0f && c.colour == 0x80af4fafu, "batch54");
        n = render_glyph_emit(&c, cells, "AB", 0, recs, 8);
        CHECK(n == 2 && recs[0].x == 8.0f && recs[1].x == 19.0f, "batch54");
        n = render_glyph_emit(&c, cells, "\nC", 0, recs, 8);
        CHECK(n == 1 && c.y == 10.0f && recs[0].x == 8.0f, "batch54");
        cells['A'].kern_page = 'B';
        render_text_cursor_reset(&c);
        n = render_glyph_emit(&c, cells, "A", 1, recs, 8);
        CHECK(n == 2 && recs[1].code == 'B', "batch54");
    }
    /* Font atlas banks (batch 61): table 0x004ba818. */
    {
        RenderFontGlyph g;
        CHECK(render_font_glyph(0, 'A', &g) &&
              g.w == 31 && g.h == 24 && g.u == 0 && g.v == 0,
              "batch61 A bank0");
        CHECK(render_font_glyph(0x100, 'A', &g) &&
              g.w == 15 && g.h == 12, "batch61 A dense");
        CHECK(render_font_glyph(0x200, 'A', &g) &&
              g.w == 7 && g.h == 6, "batch61 A tiny");
        CHECK(render_font_glyph(0x100, 'i', &g) &&
              g.w == 2 && g.u == 0 && g.v == 26,
              "batch61 i dense");
        CHECK(render_font_glyph(0, ' ', &g) && g.w == 16,
              "batch61 space");
        CHECK(!render_font_glyph(0, '<', &g),
              "batch61 < missing");
        CHECK(render_font_glyph(0, '$', &g) &&
              !render_font_glyph(0x100, '$', &g),
              "batch61 $ bank0 only");
        /* Width sums w + 1 per character. */
        CHECK(render_font_text_width(0x100, "AB", -1) == 32,
              "batch61 width");
        CHECK(render_font_text_width(0x200, "SCORE 100",
                                     -1) ==
              5 * 8 + 5 + 5 + 2 * 8, "batch61 width2");
        /* Accented chars (batch 69): base metrics, width
         * is base w + 1, accent drawn above. */
        CHECK(render_font_glyph(0, 201, &g) &&
              g.w == 31 && g.u == 128 && g.v == 0,
              "batch69 E-acute base E");
        CHECK(render_font_glyph(0x100, 241, &g) &&
              g.w == 15, "batch69 n-tilde dense");
        CHECK(render_font_text_width(0, "\311\311", -1) ==
              64, "batch69 accent width");
        CHECK(!render_font_glyph(0, 128, &g),
              "batch69 128 missing");
    }
    /* Fuzzline / ribbon / beam. */
    {
        float dir[3] = {0, 0, 1}, rnd[3] = {1, 0, 0}, j[3], o[2], b[4];
        CHECK(render_fuzzline_segments(10.0f) == 4, "batch54");
        CHECK(render_fuzzline_segments(2000.0f) == 32, "batch54");
        CHECK(render_fuzzline_segments(500.0f) == 10, "batch54");
        render_fuzzline_jitter(dir, rnd, j);
        CHECK(j[0] == 0.0f && j[1] == -128.0f && j[2] == 0.0f, "batch54");
        render_ribbon_offset(10.0f, 0.0f, 2.0f, 0.01f, o);
        CHECK(o[0] == 0.0f && o[1] < -10.0f && o[1] > -10.5f, "batch54");
        render_beam_axis(0, 0, 1, 0, 100.0f, 0.1f, b);
        CHECK(b[2] - b[0] > 11.9f && b[2] - b[0] < 12.1f, "batch54");
    }
    /* Flare candidates + clip fan. */
    {
        unsigned int flags[3] = {0, 0, 0};
        unsigned int near_flags[3] = {0x10, 0, 0};
        unsigned int far_flags[3] = {0x20, 0x20, 0x20};
        int idx[24], created = -1;
        CHECK(render_flare_candidate(100, 0.01f, 0.92f, 0), "batch54");
        CHECK(!render_flare_candidate(100, 0.01f, 0.92f, 1), "batch54");
        CHECK(!render_flare_candidate(-1, 0.01f, 0.99f, 0), "batch54");
        CHECK(render_flare_colour(0) == 0x800000ccu, "batch54");
        CHECK(render_flare_colour(5) == 0x80cc0000u, "batch54");
        CHECK(render_clip_fan(flags, 0, 10, idx, &created) == 1, "batch54");
        CHECK(created == 0 && idx[0] == 2 && idx[2] == 0, "batch54");
        CHECK(render_clip_fan(near_flags, 0, 10, idx, &created) == 2, "batch54");
        CHECK(created == 2, "batch54");
        CHECK(render_clip_fan(far_flags, 0, 10, idx, &created) == 0, "batch54");
        CHECK(render_clip_fan(flags, 0, 2000, idx, &created) == 0, "batch54");
    }
    /* Mesh generators. */
    {
        float verts[8 * 64];
        short idx[3 * 128];
        int tris = 0, v;
        float mn[3] = {0, 0, 0}, mx[3] = {0, 10, 10};
        render_bbox_mesh(mn, mx, verts);
        CHECK(verts[0] == -48.0f && verts[8] == 48.0f, "batch54");
        v = render_sphere_mesh(8, 5, 100.0f, verts, 64, idx, 384,
                               &tris);
        CHECK(v == 4 * 9 + 2 && tris == 3 * 16 + 16, "batch54");
        CHECK(verts[(v - 2) * 8 + 1] == -100.0f, "batch54");
        v = render_plane_grid(4, 10.0f, 1.0f, verts, 64, idx, 384,
                              &tris);
        CHECK(v == 16 && tris == 18 && verts[0] == -20.0f, "batch54");
    }
    /* Misc surface helpers. */
    {
        char buf[64];
        float basis[12], pos[3];
        int w, h, state;
        CHECK(render_texture_page(1, 0x123) == 0x23, "batch54");
        CHECK(render_texture_page(0, 3) == -1, "batch54");
        render_error_format(buf, sizeof buf, "bad %d", 7);
        CHECK(strcmp(buf, "bad 7\r\n") == 0, "batch54");
        render_client_rect(0, 800, 600, 1024, 768, &w, &h);
        CHECK(w == 800 && h == 600, "batch54");
        render_client_rect(1, 800, 600, 1024, 768, &w, &h);
        CHECK(w == 1024 && h == 768, "batch54");
        render_menu_camera_reset(basis, pos, &state);
        CHECK(pos[0] == 179200.0f && state == 3 && basis[2] == 1.0f, "batch54");
        CHECK(render_pacing_calibrate(3000, 50) == 60000000u, "batch54");
        CHECK(render_pacing_budget(0, 0) == 33u, "batch54");
    }
    printf("batch54 ok\n");
}

static void batch56_test(const char *app)
{
    /* Draw-path wiring: fuzzline parse + ribbon draw,
     * sphere/hemisphere generators in the scene, far
     * partial clip. */
    static const char *odl_text =
        "type \"ball\"\n"
        "  sphere rad=1000 width=12 height=12\n"
        "  texture \"laser1.ppm\"\n"
        "  hitpoints 100\n"
        "type \"dome\"\n"
        "  hemisphere rad=1500 width=9 height=9 repeat=5 5\n"
        "  texture \"laser5.ppm\"\n"
        "  hitpoints 100\n"
        "type \"zap\"\n"
        "  fuzzline w=32 len=32\n"
        "  texture \"laser1.ppm\" transparent alpha\n"
        "  hitpoints 150\n";
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl;
    AscReader r;
    Vm vm;
    VmObject *ball, *dome;
    VmType *zap;
    RenderEnv env;
    RenderImage img;
    RenderStats stats;
    double cam[3] = {0, -1000, 0};
    double fwd[3] = {0, 0, 1}, up[3] = {0, 1, 0};
    memset(&types, 0, sizeof types);
    memset(&keep, 0, sizeof keep);
    memset(&env, 0, sizeof env);
    asc_reader_init(&r, odl_text, "batch56.odl");
    asc_result_init(&odl);
    CHECK(asc_parse_odl(&r, &odl), "batch56 odl parses");
    vm_types_load(&types, &odl, NULL, &keep);
    zap = vm_types_find(&types, "zap");
    CHECK(zap && zap->has_fuzzline && zap->fuzzline_w == 32 &&
          zap->fuzzline_len == 32, "batch56 fuzzline parsed");
    vm_init(&vm, &types);
    ball = vm_create_object(&vm, "ball", "ball", 0);
    dome = vm_create_object(&vm, "dome", "dome", 0);
    CHECK(ball && dome, "batch56 objects");
    if (ball) {
        ball->pos[0] = -1500; ball->pos[1] = -1000;
        ball->pos[2] = 4000;
    }
    if (dome) {
        dome->pos[0] = 1800; dome->pos[1] = -1000;
        dome->pos[2] = 5000;
    }
    vm.projectiles[0].active = 1;
    vm.projectiles[0].pos[0] = 0;
    vm.projectiles[0].pos[1] = -1000;
    vm.projectiles[0].pos[2] = 1000;
    vm.projectiles[0].vel[2] = 135;
    vm.projectiles[0].weapon = zap;
    vm.projectiles[0].target = ball;
    render_image_alloc(&img, 640, 480);
    CHECK(render_scene(&vm, app, &env, cam, fwd, up,
                       NULL, NULL, &img, &stats),
          "batch56 scene renders");
    printf("batch56: object %ld projectile %ld tris %ld\n",
           stats.object_pixels, stats.projectile_pixels,
           stats.triangles_drawn);
    CHECK(stats.object_pixels > 1000,
          "batch56 sphere/hemi drawn");
    CHECK(stats.projectile_pixels > 50,
          "batch56 fuzzline ribbon drawn");
    /* Far partial clip: ball centre beyond far plane,
     * front cap inside; still drawn, no crash. */
    if (ball)
        ball->pos[2] = 21000;
    if (dome)
        dome->pos[2] = 60000;
    vm.projectiles[0].active = 0;
    CHECK(render_scene(&vm, app, &env, cam, fwd, up,
                       NULL, NULL, &img, &stats),
          "batch56 far scene renders");
    printf("batch56 far: object %ld tris culled %ld\n",
           stats.object_pixels, stats.triangles_culled);
    CHECK(stats.object_pixels > 0,
          "batch56 far-crossing sphere cap drawn");
    render_image_free(&img);
    vm_free(&vm);
    asc_result_free(&odl);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
    printf("batch56 ok\n");
}

static void batch58_test(const char *app)
{
    /* Visual parity constants: stipple patterns,
     * wave-grid water parameters, bilinear filter. */
    RenderMeshVert verts[16];
    unsigned short indices[54];
    int ntris = 0, nv, i;
    double ymin = 1e9, ymax = -1e9;
    CHECK(render_stipple_pattern(0x40) == 0x55555555u,
          "batch58 stipple even");
    CHECK(render_stipple_pattern(0x41) == 0xaaaaaaaau,
          "batch58 stipple odd");
    CHECK(render_stipple_pattern(0x5e) == 0x55555555u,
          "batch58 stipple last");
    CHECK(render_stipple_pattern(0x3f) == 0 &&
          render_stipple_pattern(0x5f) == 0,
          "batch58 stipple range");
    /* Retail wave model: n=4 step 469 amp 75 uv 1. */
    nv = render_wave_grid(4, 469.0f, 75.0f, 0.0f, 1.0f,
                          verts, indices, &ntris);
    CHECK(nv == 16 && ntris == 18, "batch58 wave grid shape");
    for (i = 0; i < nv; i++) {
        if (verts[i].pos[1] < ymin) ymin = verts[i].pos[1];
        if (verts[i].pos[1] > ymax) ymax = verts[i].pos[1];
    }
    CHECK(verts[0].pos[0] == -938.0f &&
          verts[15].pos[0] == 469.0f,
          "batch58 wave extent -938..469");
    CHECK(ymax <= 75.0 && ymin >= -75.0 && ymax > 50.0,
          "batch58 wave amplitude 75");
    CHECK(verts[0].uv[0] == -2.0f && verts[15].uv[0] == 1.0f,
          "batch58 wave uv -2..1");
    (void)app;
    printf("batch58 ok\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: test_render <app-dir>\n");
        return 2;
    }
    image_ops_test();
    env_script_test();
    phase_render_test(argv[1], 0, 600, "africa");
    phase_render_test(argv[1], 2, 600, "oceanic");
    batch20_test(argv[1]);
    batch23_test(argv[1]);
    batch24_test(argv[1]);
    batch49_test(argv[1]);
    batch50_test();
    batch51_test();
    batch52_test();
    batch53_test();
    batch54_test();
    batch56_test(argv[1]);
    batch58_test(argv[1]);
    /* Batch 63 near-cloud overlay value: base
     * trunc((600-dist)*140/600) + folded triangle. */
    CHECK(render_cloud_overlay_value(0, 0, 0) == 140,
          "overlay at layer centre");
    CHECK(render_cloud_overlay_value(0, 0, 500) == 23,
          "overlay at gate edge");
    CHECK(render_cloud_overlay_value(3200, 0, 0) == 156,
          "overlay triangle peak 16");
    CHECK(render_cloud_overlay_value(6400, 0, 0) == 140,
          "overlay triangle folds to 0");
    CHECK(render_cloud_overlay_value(-1600, 1600, 300) ==
          70 + 16, "overlay abs sum + base");
    printf("batch63 overlay ok\n");
    printf(failures ? "test_render: %d failures\n"
                    : "test_render: all ok\n", failures);
    return failures ? 1 : 0;
}
