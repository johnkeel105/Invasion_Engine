/* level.c — levels.txt catalogue + phase loader (batch 9).
 * See include/level.h.  Clean-room C; the load order mirrors
 * the evidenced retail sequence (types/environment, terrain,
 * placements, mission compile) as exercised by the tests.
 */
#define _POSIX_C_SOURCE 200809L
#include "level.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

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

/* Join app_root + a levels.txt path (backslashes converted).
 * The catalogue paths already start with asc\, so they resolve
 * directly under the app root; a lowercased retry covers the
 * case-insensitive retail filesystem on case-sensitive hosts. */
static char *read_app_file(const char *app_root, const char *rel,
                           char *path_out, size_t path_size)
{
    char converted[512];
    size_t i;
    char *buf;
    snprintf(converted, sizeof converted, "%s", rel);
    for (i = 0; converted[i]; i++)
        if (converted[i] == '\\')
            converted[i] = '/';
    snprintf(path_out, path_size, "%s/%s", app_root, converted);
    buf = read_file(path_out);
    if (buf)
        return buf;
    for (i = 0; converted[i]; i++)
        if (converted[i] >= 'A' && converted[i] <= 'Z')
            converted[i] += 'a' - 'A';
    snprintf(path_out, path_size, "%s/%s", app_root, converted);
    return read_file(path_out);
}

/* ------------------------------------------------------------------ */
/* levels.txt */

int levels_load(const char *app_root, LevelList *list,
                char *err, size_t err_size)
{
    char path[1024];
    char *buf, *line, *save = NULL;
    LevelEntry *cur = NULL;
    memset(list, 0, sizeof *list);
    buf = read_app_file(app_root, "asc\\levels.txt", path,
                        sizeof path);
    if (!buf) {
        snprintf(err, err_size, "cannot read %s", path);
        return 0;
    }
    for (line = strtok_r(buf, "\r\n", &save); line;
         line = strtok_r(NULL, "\r\n", &save)) {
        char key[64], val[512];
        int n = 0;
        while (*line && isspace((unsigned char)*line))
            line++;
        if (!*line || *line == ';' || *line == '#')
            continue;
        if (sscanf(line, "%63s %511[^\r\n]%n", key, val, &n) < 1)
            continue;
        /* Trim trailing space/comment from the value. */
        {
            size_t len = strlen(val);
            char *semi = strchr(val, ';');
            if (semi)
                *semi = '\0', len = strlen(val);
            while (len && isspace((unsigned char)val[len - 1]))
                val[--len] = '\0';
        }
        if (strcmp(key, "level") == 0) {
            if (list->nentries == list->cap) {
                int cap = list->cap ? list->cap * 2 : 16;
                list->entries = realloc(
                    list->entries,
                    (size_t)cap * sizeof(LevelEntry));
                list->cap = cap;
            }
            cur = &list->entries[list->nentries++];
            memset(cur, 0, sizeof *cur);
            cur->level = atoi(val);
        } else if (!cur) {
            continue;        /* num_of_levels etc. */
        } else if (strcmp(key, "barlen") == 0) {
            cur->barlen = strtod(val, NULL);
        } else if (strcmp(key, "ODL") == 0) {
            free(cur->odl);
            cur->odl = xstrdup(val);
        } else if (strcmp(key, "WDL") == 0) {
            free(cur->wdl);
            cur->wdl = xstrdup(val);
        } else if (strcmp(key, "MDL") == 0) {
            free(cur->mdl);
            cur->mdl = xstrdup(val);
        } else if (strcmp(key, "load_pic") == 0) {
            free(cur->load_pic);
            cur->load_pic = xstrdup(val);
        } else if (strcmp(key, "scenario_text") == 0) {
            free(cur->scenario_text);
            cur->scenario_text = xstrdup(val);
        }
        /* Unknown keys are ignored, as retail's reader only
         * consumes the fields it knows. */
    }
    free(buf);
    if (list->nentries == 0) {
        snprintf(err, err_size, "no level entries in %s", path);
        return 0;
    }
    return 1;
}

void levels_free(LevelList *list)
{
    int i;
    for (i = 0; i < list->nentries; i++) {
        free(list->entries[i].odl);
        free(list->entries[i].wdl);
        free(list->entries[i].mdl);
        free(list->entries[i].load_pic);
        free(list->entries[i].scenario_text);
    }
    free(list->entries);
    memset(list, 0, sizeof *list);
}

const LevelEntry *levels_find(const LevelList *list, int level)
{
    int i;
    for (i = 0; i < list->nentries; i++)
        if (list->entries[i].level == level)
            return &list->entries[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Phase load */

static int parse_app_file(const char *app_root, const char *rel,
                          int (*parse)(AscReader *, AscResult *),
                          AscResult *res, char **buf_out,
                          char *err, size_t err_size)
{
    char path[1024];
    AscReader r;
    *buf_out = read_app_file(app_root, rel, path, sizeof path);
    if (!*buf_out) {
        snprintf(err, err_size, "cannot read %s (%s)", rel, path);
        return 0;
    }
    asc_reader_init(&r, *buf_out, path);
    asc_result_init(res);
    if (!parse(&r, res)) {
        snprintf(err, err_size, "parse %s: %s", rel, r.error);
        return 0;
    }
    return 1;
}

/* .odl include resolver (batch 59): retail paths are
 * app-relative with backslashes ("asc\\misc\\x.odl");
 * try app_root/<inc> then app_root/asc/<inc>, matching
 * the old types_follow_include search order. */
static int odl_include_resolve(void *ctx, const char *include,
                               char *path, size_t path_size)
{
    const char *app_root = ctx;
    char converted[512];
    size_t i;
    FILE *f;
    snprintf(converted, sizeof converted, "%s", include);
    for (i = 0; converted[i]; i++)
        if (converted[i] == '\\')
            converted[i] = '/';
    snprintf(path, path_size, "%s/%s", app_root, converted);
    f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    snprintf(path, path_size, "%s/asc/%s", app_root, converted);
    f = fopen(path, "rb");
    if (f) {
        fclose(f);
        return 1;
    }
    return 0;
}

static int parse_odl_app_file(const char *app_root,
                              const char *rel, AscResult *res,
                              char **buf_out, char *err,
                              size_t err_size)
{
    char path[1024];
    AscReader r;
    *buf_out = read_app_file(app_root, rel, path, sizeof path);
    if (!*buf_out) {
        snprintf(err, err_size, "cannot read %s (%s)", rel, path);
        return 0;
    }
    asc_reader_init(&r, *buf_out, path);
    asc_result_init(res);
    if (!asc_parse_odl_with_includes(&r, res,
                                     odl_include_resolve,
                                     (void *)app_root, NULL)) {
        snprintf(err, err_size, "parse %s: %s", rel, r.error);
        return 0;
    }
    return 1;
}

int level_load(const char *app_root, const LevelEntry *entry,
               LevelInstance *inst, char *err, size_t err_size)
{
    memset(inst, 0, sizeof *inst);
    inst->entry.level = entry->level;
    inst->entry.barlen = entry->barlen;
    inst->entry.odl = entry->odl ? xstrdup(entry->odl) : NULL;
    inst->entry.wdl = entry->wdl ? xstrdup(entry->wdl) : NULL;
    inst->entry.mdl = entry->mdl ? xstrdup(entry->mdl) : NULL;
    inst->entry.load_pic =
        entry->load_pic ? xstrdup(entry->load_pic) : NULL;
    inst->entry.scenario_text = entry->scenario_text
        ? xstrdup(entry->scenario_text) : NULL;

    if (!entry->odl || !entry->mdl) {
        snprintf(err, err_size,
                 "level %d has no ODL/MDL in levels.txt",
                 entry->level);
        return 0;
    }
    if (!parse_odl_app_file(app_root, entry->odl,
                            &inst->odl, &inst->odl_buf,
                            err, err_size))
        return 0;
    inst->has_odl = 1;
    vm_types_load(&inst->types, &inst->odl, app_root, &inst->keep);
    render_env_from_odl(&inst->odl, &inst->env);
    inst->env.level_index = entry->level;

    vm_init(&inst->vm, &inst->types);
    inst->has_vm = 1;
    /* Seed mission environment globals from the .odl sky
     * block, as retail sky load 0x0042ce60 does; mission
     * fogging/lighting/sky keywords then transition from
     * these values (batch 14, src/env.c). */
    {
        VmEnv *e = &inst->vm.env;
        int i, k;
        if (inst->env.has_fog) {
            e->has_fog = 1;
            for (k = 0; k < 3; k++)
                e->fog[k] = inst->env.fog[k];
            e->fog_near = inst->env.has_fog_bounds
                              ? inst->env.fog_near : 13000;
            e->fog_far = inst->env.has_fog_bounds
                             ? inst->env.fog_far : 22000;
        }
        if (inst->env.has_light) {
            e->has_ambient = 1;
            e->has_direct = 1;
            for (k = 0; k < 3; k++) {
                e->ambiance[k] = inst->env.ambiance[k];
                e->direct[k] = inst->env.direct[k];
                e->direct_from[k] = inst->env.direct_from[k];
            }
        }
        if (inst->env.nsky_rgb > 0 || inst->env.sky_texture) {
            e->has_sky = 1;
            e->sky_flat = inst->env.sky_flat;
            e->nsky_rgb = inst->env.nsky_rgb;
            for (i = 0; i < inst->env.nsky_rgb && i < 8; i++)
                for (k = 0; k < 3; k++)
                    e->sky_rgb[i][k] = inst->env.sky_rgb[i][k];
            if (!inst->env.sky_flat && inst->env.sky_texture)
                e->sky_texture = xstrdup(inst->env.sky_texture);
        }
    }
    /* Presentation: phase message table + name lists, and the
     * catalogue scenario_text file (asc/language/<name>). */
    vm_present_load_language(&inst->vm, app_root);
    if (entry->scenario_text) {
        char rel[512], path[1024];
        snprintf(rel, sizeof rel, "asc\\language\\%s",
                 entry->scenario_text);
        inst->vm.present.scenario_text =
            read_app_file(app_root, rel, path, sizeof path);
    }
    /* Terrain is optional in the catalogue shape (some phases
     * reuse another phase's land); a missing height grid is
     * reported by the caller via vm.terrain.loaded, not fatal
     * here, matching the test harness behaviour. */
    vm_terrain_load_land(&inst->vm, &inst->odl, app_root);

    if (entry->wdl) {
        if (!parse_app_file(app_root, entry->wdl, asc_parse_wdl,
                            &inst->wdl, &inst->wdl_buf, err,
                            err_size))
            return 0;
        inst->has_wdl = 1;
        vm_load_wdl(&inst->vm, &inst->wdl);
    }
    if (!parse_app_file(app_root, entry->mdl, asc_parse_mdl,
                        &inst->mdl, &inst->mdl_buf, err, err_size))
        return 0;
    inst->has_mdl = 1;
    if (!vm_compile_mdl(&inst->vm, &inst->mdl)) {
        snprintf(err, err_size, "compile %s: %s", entry->mdl,
                 inst->vm.error);
        return 0;
    }
    return 1;
}

void level_free(LevelInstance *inst)
{
    if (inst->has_vm)
        vm_free(&inst->vm);
    render_env_free(&inst->env);
    if (inst->has_mdl)
        asc_result_free(&inst->mdl);
    if (inst->has_wdl)
        asc_result_free(&inst->wdl);
    if (inst->has_odl)
        asc_result_free(&inst->odl);
    free(inst->mdl_buf);
    free(inst->wdl_buf);
    free(inst->odl_buf);
    vm_keepalive_free(&inst->keep);
    vm_types_free(&inst->types);
    free(inst->entry.odl);
    free(inst->entry.wdl);
    free(inst->entry.mdl);
    free(inst->entry.load_pic);
    free(inst->entry.scenario_text);
    memset(inst, 0, sizeof *inst);
}
