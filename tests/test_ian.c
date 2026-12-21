/* test_ian.c — .ian reconciliation, model-bounds gameplay
 * wiring, gun stops, and the first rendered scene (batch 8).
 *
 * Usage: test_ian <app-dir> <image-out-dir>
 */
#include "asc.h"
#include "ian.h"
#include "render.h"
#include "vm.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

/* ------------------------------------------------------------------ */
/* Every shipped .ian reconciles */

static long ian_files, ian_verts, ian_faces, ian_boxes;
static long ian_deaf, ian_dead, ian_plain, ian_none;
static long ian_unaccounted, ian_bad_index, ian_bad_facecount;
static long ian_materials[16];

static void walk_ian(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char path[1024];
        struct stat st;
        size_t len;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            walk_ian(path);
            continue;
        }
        len = strlen(e->d_name);
        if (len < 4 ||
            (strcmp(e->d_name + len - 4, ".ian") != 0 &&
             strcmp(e->d_name + len - 4, ".IAN") != 0))
            continue;
        {
            IanModel m;
            char err[256];
            int i;
            if (!ian_load_file(path, 1.0, &m, err, sizeof err)) {
                printf("FAIL ian %s: %s\n", path, err);
                failures++;
                continue;
            }
            ian_files++;
            ian_verts += m.nverts;
            ian_faces += m.nfaces;
            ian_boxes += m.nboxes;
            ian_bad_index += m.index_bad;
            ian_bad_facecount += m.face_vert_count_bad;
            if (m.accounted_bytes != m.file_size)
                ian_unaccounted++;
            switch (m.collision) {
            case IAN_COLLISION_DEAF: ian_deaf++; break;
            case IAN_COLLISION_DEAD: ian_dead++; break;
            case IAN_COLLISION_PLAIN: ian_plain++; break;
            default: ian_none++; break;
            }
            for (i = 0; i < m.nfaces; i++)
                if (m.faces[i].material >= 0 &&
                    m.faces[i].material < 16)
                    ian_materials[m.faces[i].material]++;
            ian_free(&m);
        }
    }
    closedir(d);
}

/* ------------------------------------------------------------------ */
/* Synthetic wiring: cannon offsets, box collision, gun stops */

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)size + 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    buf[size] = '\0';
    return buf;
}

static int parse_file(const char *path,
                      int (*parse)(AscReader *, AscResult *),
                      AscResult *res, char **buf)
{
    AscReader r;
    *buf = read_file(path);
    if (!*buf) {
        printf("FAIL cannot read %s\n", path);
        failures++;
        return 0;
    }
    asc_reader_init(&r, *buf, path);
    asc_result_init(res);
    if (!parse(&r, res)) {
        printf("FAIL parse %s: %s\n", path, r.error);
        failures++;
        return 0;
    }
    return 1;
}

static void synthetic_tests(const char *app)
{
    /* Cannon spawn offsets cycle and transform. */
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl;
    char *odl_buf = NULL;
    Vm vm;
    VmObject *shooter, *victim;
    const char *odl_text =
        "type \"shooter\"\n"
        "  group \"human\"\n"
        "  dynamics \"gun\"\n"
        "    mass 100\n"
        "    pitch acc 5\n"
        "    yaw acc 5\n"
        "    max ang 50\n"
        "    min ang 5\n"
        "  cannons\n"
        "    pos -100 0 50\n"
        "    pos 100 0 50\n"
        "type \"victim\"\n"
        "  group \"aliens\"\n"
        "  hitpoints 30\n"
        "  objfile \"arrow.ian\"\n"
        "type \"PURPLE LASER\"\n"
        "  group \"weapon\"\n"
        "  hitpoints 12\n"
        "  dynamics \"weapon\"\n"
        "    max vel 360\n"
        "    range 50\n";
    AscReader r;
    int i;

    memset(&types, 0, sizeof types);
    memset(&keep, 0, sizeof keep);
    asc_reader_init(&r, odl_text, "synthetic");
    asc_result_init(&odl);
    if (!asc_parse_odl(&r, &odl)) {
        printf("FAIL synthetic odl: %s\n", r.error);
        failures++;
        return;
    }
    /* app_root loads the victim's arrow.ian model (bounds
     * 200 x 30 x 200 at scale 1). */
    vm_types_load(&types, &odl, app, &keep);
    {
        VmType *vt = vm_types_find(&types, "victim");
        printf("victim model: loaded %d radius %.1f bounds "
               "%.0f..%.0f %.0f..%.0f %.0f..%.0f boxes %d\n",
               vt ? vt->has_model : 0, vt ? vt->radius : 0,
               vt ? vt->bounds_min[0] : 0,
               vt ? vt->bounds_max[0] : 0,
               vt ? vt->bounds_min[1] : 0,
               vt ? vt->bounds_max[1] : 0,
               vt ? vt->bounds_min[2] : 0,
               vt ? vt->bounds_max[2] : 0,
               vt && vt->has_model ? vt->model.nboxes : 0);
        CHECK(vt && vt->has_model, "victim model loaded");
        CHECK(vt && vt->radius > 140 && vt->radius < 150,
              "model radius from verts");
    }

    vm_init(&vm, &types);
    shooter = vm_create_object(&vm, "shooter", "shooter", 0);
    shooter->pos[0] = 50000;
    shooter->pos[1] = 0;
    shooter->pos[2] = 50000;
    shooter->forward[0] = 0; shooter->forward[1] = 0;
    shooter->forward[2] = 1;
    shooter->up[0] = 0; shooter->up[1] = 1; shooter->up[2] = 0;
    shooter->armed_with = NULL;
    {
        /* armed_with is owned; set via strdup equivalent */
        const char *w = "PURPLE LASER";
        shooter->armed_with = malloc(strlen(w) + 1);
        strcpy(shooter->armed_with, w);
    }
    victim = vm_create_object(&vm, "victim", "victim", 0);
    victim->pos[0] = 50000;
    victim->pos[1] = 0;
    victim->pos[2] = 54000;
    victim->forward[2] = 1;
    victim->up[1] = 1;

    /* Two shots: spawn x alternates -100/+100 around shooter. */
    {
        double dir[3] = { 0, 0, 1 };
        double xs[2];
        for (i = 0; i < 2; i++) {
            int slot;
            CHECK(vm_spawn_projectile_dir(&vm, shooter, dir,
                                          victim, 0),
                  "spawn with cannon offset");
            slot = (vm.projectile_next + VM_PROJECTILE_POOL - 1) %
                   VM_PROJECTILE_POOL;
            xs[i] = vm.projectiles[slot].pos[0];
            vm.projectiles[slot].active = 0;
        }
        printf("cannon spawns x: %.0f %.0f (shooter 50000)\n",
               xs[0], xs[1]);
        CHECK(xs[0] == 49900 && xs[1] == 50100,
              "cannon offsets cycle -100/+100");
    }

    /* Box collision: shot through the model box hits; shot
     * 500 to the side (inside old sphere radius+8? no: radius
     * 141, so use the box extent) misses.  Victim box x
     * 49900..50100, z 53900..54100 approx. */
    {
        double dir[3] = { 0, 0, 1 };
        long frames = 0;
        shooter->pos[0] = 50000;
        shooter->cannon_index = 0;
        /* Aim from centre: temporarily remove cannons by
         * pointing the shot from x=50000 via offset -100+100
         * average is not centre; instead move shooter so the
         * -100 cannon lines up with victim centre. */
        shooter->pos[0] = 50100;
        vm_spawn_projectile_dir(&vm, shooter, dir, victim, 0);
        while (frames < 60 && vm.stats.projectiles_hit == 0) {
            vm_update_projectiles(&vm);
            frames++;
        }
        printf("box hit: frames %ld victim hp %.0f\n", frames,
               victim->hitpoints);
        CHECK(vm.stats.projectiles_hit == 1, "box collision hit");
        CHECK(victim->hitpoints == 18, "box hit damage 12");
        /* Sidestep: cannon line 600 right of centre misses. */
        shooter->pos[0] = 50700;
        shooter->cannon_index = 0;
        vm_spawn_projectile_dir(&vm, shooter, dir, victim, 0);
        for (frames = 0; frames < 60; frames++)
            vm_update_projectiles(&vm);
        CHECK(vm.stats.projectiles_hit == 1,
              "sidestepped shot missed box");
    }

    /* Gun elevation stops: max ang 50, min ang 5.  Drive pitch
     * input hard both ways; forward.y must stay inside
     * [sin5, sin50]. */
    {
        double max_fy = -1, min_fy = 1;
        shooter->forward[0] = 0; shooter->forward[1] = 0;
        shooter->forward[2] = 1;
        shooter->up[0] = 0; shooter->up[1] = 1;
        shooter->up[2] = 0;
        shooter->has_gun_home = 0;
        for (i = 0; i < 600; i++) {
            shooter->pitch_in = 1;
            vm_integrate_object(&vm, shooter);
            if (shooter->forward[1] > max_fy)
                max_fy = shooter->forward[1];
        }
        for (i = 0; i < 1200; i++) {
            shooter->pitch_in = -1;
            vm_integrate_object(&vm, shooter);
            if (shooter->forward[1] < min_fy)
                min_fy = shooter->forward[1];
        }
        printf("gun stops: forward.y range %.3f..%.3f "
               "(sin5=%.3f sin50=%.3f)\n",
               min_fy, max_fy, sin(5 * 3.14159265 / 180),
               sin(50 * 3.14159265 / 180));
        CHECK(max_fy <= sin(50 * 3.14159265 / 180) + 0.02,
              "gun max elevation stop");
        CHECK(max_fy > 0.6, "gun reached near max elevation");
        CHECK(min_fy >= sin(5 * 3.14159265 / 180) - 0.02,
              "gun min elevation stop");
    }

    vm_free(&vm);
    asc_result_free(&odl);
    free(odl_buf);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
}

/* ------------------------------------------------------------------ */
/* Africa phase 0 rendered scene */

static void pilot_aim(Vm *vm, VmObject *hero, VmObject *target)
{
    double delta[3], dir[3], right[3], dist, dot;
    int i;
    vm->input[0].axis_x = 0;
    vm->input[0].axis_y = 0;
    vm->input[0].buttons = 0;
    if (!hero || !target || target->destroyed)
        return;
    for (i = 0; i < 3; i++)
        delta[i] = target->pos[i] - hero->pos[i];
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
    if (vm->input[0].axis_x > 1) vm->input[0].axis_x = 1;
    if (vm->input[0].axis_x < -1) vm->input[0].axis_x = -1;
    vm->input[0].axis_y = (dir[1] - hero->forward[1] * dot) * 2;
    if (vm->input[0].axis_y > 1) vm->input[0].axis_y = 1;
    if (vm->input[0].axis_y < -1) vm->input[0].axis_y = -1;
    if (dot > 0.995 && dist < 18000)
        vm->input[0].buttons |= VM_BTN_FIRE;
}

static void africa_scene(const char *app, const char *image_dir)
{
    char path[1024];
    AscResult odl, wdl, mdl;
    char *odl_buf = NULL, *wdl_buf = NULL, *mdl_buf = NULL;
    VmTypes types;
    VmKeepAlive keep;
    Vm vm;
    RenderEnv env;
    long frame;
    const long render_frame = 600;

    memset(&types, 0, sizeof types);
    memset(&keep, 0, sizeof keep);
    snprintf(path, sizeof path, "%s/asc/africa/africa.odl", app);
    if (!parse_file(path, asc_parse_odl, &odl, &odl_buf))
        return;
    vm_types_load(&types, &odl, app, &keep);
    printf("africa types %d, models loaded %d aliased %d "
           "missing %d\n",
           types.ntypes, types.models_loaded,
           types.models_aliased, types.models_missing);
    CHECK(types.models_loaded > 100, "africa models loaded");
    {
        VmType *lf = vm_types_find(&types, "lfighter");
        VmType *heli = vm_types_find(&types, "helicopter");
        if (lf)
            printf("  lfighter radius %.0f bounds %.0f..%.0f "
                   "%.0f..%.0f %.0f..%.0f\n", lf->radius,
                   lf->bounds_min[0], lf->bounds_max[0],
                   lf->bounds_min[1], lf->bounds_max[1],
                   lf->bounds_min[2], lf->bounds_max[2]);
        if (heli)
            printf("  helicopter radius %.0f cannons %d "
                   "secondary %d\n", heli->radius,
                   heli->cannons, heli->secondary_cannons);
        CHECK(lf && lf->has_model && lf->radius > 100,
              "lfighter real radius");
    }
    render_env_from_odl(&odl, &env);
    printf("env: land textures %d sky stops %d fog %d "
           "light %d cloud %.0f\n",
           env.nland_textures, env.nsky_rgb, env.has_fog,
           env.has_light, env.cloud_level);
    CHECK(env.nland_textures == 8, "8 land textures");
    CHECK(env.nsky_rgb == 8, "8 sky stops");
    CHECK(env.has_fog && env.has_light, "fog and light");

    vm_init(&vm, &types);
    CHECK(vm_terrain_load_land(&vm, &odl, app), "terrain");
    snprintf(path, sizeof path, "%s/asc/africa/africa.wdl", app);
    if (!parse_file(path, asc_parse_wdl, &wdl, &wdl_buf))
        return;
    vm_load_wdl(&vm, &wdl);
    snprintf(path, sizeof path, "%s/asc/africa/africa_action.mdl",
             app);
    if (!parse_file(path, asc_parse_mdl, &mdl, &mdl_buf))
        return;
    if (!vm_compile_mdl(&vm, &mdl)) {
        printf("FAIL africa compile: %s\n", vm.error);
        failures++;
        return;
    }

    for (frame = 0; frame < render_frame; frame++) {
        VmObject *o, *best = NULL;
        double best_d = 0;
        for (o = vm.objects; o; o = o->next) {
            double dx, dy, dz, d;
            if (o->destroyed || !o->type || !o->type->group ||
                strcmp(o->type->group, "aliens") != 0 || !vm.hero)
                continue;
            dx = o->pos[0] - vm.hero->pos[0];
            dy = o->pos[1] - vm.hero->pos[1];
            dz = o->pos[2] - vm.hero->pos[2];
            d = dx * dx + dy * dy + dz * dz;
            if (!best || d < best_d) {
                best = o;
                best_d = d;
            }
        }
        pilot_aim(&vm, vm.hero, best);
        if (best && best_d < 18000.0 * 18000.0)
            vm.input[0].buttons |= VM_BTN_SECONDARY;
        vm_step_frame(&vm);
    }
    printf("scene at frame %ld: hero %s hp %.0f camera mode %d "
           "pos %.0f %.0f %.0f shots %ld kills %ld\n",
           render_frame,
           vm.hero && !vm.hero->destroyed ? "alive" : "dead",
           vm.hero ? vm.hero->hitpoints : 0, vm.camera.mode,
           vm.camera.pos[0], vm.camera.pos[1], vm.camera.pos[2],
           vm.stats.shots_fired, vm.stats.projectile_kills);
    CHECK(vm.hero && !vm.hero->destroyed, "hero alive at render");

    /* Cockpit view through the script camera state. */
    {
        RenderImage img;
        RenderStats stats;
        char out[1024];
        render_image_alloc(&img, 640, 480);
        CHECK(render_scene(&vm, app, &env, vm.camera.pos,
                           vm.camera.forward, vm.camera.up,
                           vm.hero, NULL, &img, &stats),
              "cockpit render");
        printf("cockpit 640x480: sky %ld cloud %ld sun %ld "
               "terrain %ld object %ld projectile %ld tris %ld "
               "culled %ld objects %ld child %ld flip %ld "
               "textures %ld missing %ld\n",
               stats.sky_pixels, stats.cloud_pixels,
               stats.sun_pixels, stats.terrain_pixels,
               stats.object_pixels, stats.projectile_pixels,
               stats.triangles_drawn, stats.triangles_culled,
               stats.objects_drawn, stats.child_objects_drawn,
               stats.terrain_flip_cells, stats.textures_loaded,
               stats.textures_missing);
        CHECK(stats.sky_pixels > 1000, "cockpit sky visible");
        CHECK(stats.terrain_pixels > 1000,
              "cockpit terrain visible");
        snprintf(out, sizeof out, "%s/africa-cockpit.ppm",
                 image_dir);
        CHECK(render_ppm_save(out, &img), "cockpit ppm saved");
        printf("wrote %s\n", out);
        render_image_free(&img);
    }

    /* Chase view: retail chase constants 2500 behind, 1400
     * above (batch 7), looking at the hero. */
    {
        RenderImage img;
        RenderStats stats;
        char out[1024];
        double cam[3], fwd[3], up[3] = { 0, 1, 0 };
        double d[3], len;
        int i;
        cam[0] = vm.hero->pos[0] - vm.hero->forward[0] * 2500;
        cam[1] = vm.hero->pos[1] + vm.hero->forward[1] * 2500 -
                 1400;
        cam[2] = vm.hero->pos[2] - vm.hero->forward[2] * 2500;
        for (i = 0; i < 3; i++)
            d[i] = vm.hero->pos[i] - cam[i];
        d[1] = -d[1];
        len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (i = 0; i < 3; i++)
            fwd[i] = d[i] / len;
        render_image_alloc(&img, 640, 480);
        CHECK(render_scene(&vm, app, &env, cam, fwd, up, NULL,
                           NULL, &img, &stats),
              "chase render");
        printf("chase 640x480: sky %ld cloud %ld sun %ld "
               "terrain %ld object %ld projectile %ld tris %ld "
               "objects %ld child %ld flip %ld\n",
               stats.sky_pixels, stats.cloud_pixels,
               stats.sun_pixels, stats.terrain_pixels,
               stats.object_pixels, stats.projectile_pixels,
               stats.triangles_drawn, stats.objects_drawn,
               stats.child_objects_drawn,
               stats.terrain_flip_cells);
        CHECK(stats.sky_pixels > 1000, "chase sky visible");
        CHECK(stats.terrain_pixels > 1000, "chase terrain");
        CHECK(stats.object_pixels > 100, "chase objects");
        snprintf(out, sizeof out, "%s/africa-chase.ppm",
                 image_dir);
        CHECK(render_ppm_save(out, &img), "chase ppm saved");
        printf("wrote %s\n", out);
        render_image_free(&img);
    }

    render_env_free(&env);
    vm_free(&vm);
    asc_result_free(&mdl);
    asc_result_free(&wdl);
    asc_result_free(&odl);
    free(mdl_buf);
    free(wdl_buf);
    free(odl_buf);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
}

int main(int argc, char **argv)
{
    char dir[1024];
    if (argc < 3) {
        printf("usage: test_ian <app-dir> <image-out-dir>\n");
        return 2;
    }
    snprintf(dir, sizeof dir, "%s/pcobject", argv[1]);
    walk_ian(dir);
    printf("ian: %ld files %ld verts %ld faces %ld authored "
           "boxes; deaf %ld dead %ld plain %ld none %ld; "
           "unaccounted-size files %ld bad index %ld bad "
           "facecount %ld\n",
           ian_files, ian_verts, ian_faces, ian_boxes, ian_deaf,
           ian_dead, ian_plain, ian_none, ian_unaccounted,
           ian_bad_index, ian_bad_facecount);
    printf("ian materials:");
    {
        int i;
        for (i = 0; i < 16; i++)
            if (ian_materials[i])
                printf(" %d=%ld", i, ian_materials[i]);
        printf("\n");
    }
    CHECK(ian_files == 846, "all shipped ian parsed");
    CHECK(ian_bad_index == 0, "all face indices in range");
    CHECK(ian_bad_facecount == 0, "all faces triangles");
    synthetic_tests(argv[1]);
    africa_scene(argv[1], argv[2]);
    printf(failures ? "test_ian: %d failures\n"
                    : "test_ian: all ok\n", failures);
    return failures ? 1 : 0;
}
