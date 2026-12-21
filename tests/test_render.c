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
    vm_run(&inst.vm, 600);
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
    printf(failures ? "test_render: %d failures\n"
                    : "test_render: all ok\n", failures);
    return failures ? 1 : 0;
}
