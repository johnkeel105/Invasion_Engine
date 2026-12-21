/* level.h — levels.txt catalogue and one loaded phase
 * (batch 9).  Retail keeps the phase list in asc/levels.txt
 * (58 entries: level id, barlen, ODL/WDL/MDL paths, load_pic,
 * scenario_text) and loads a phase as .odl types + terrain +
 * .wdl placements + compiled .mdl mission (level loader
 * 0x004401d0, docs/RENDERING.md).  This module is the shared
 * loader used by the SDL presentation and the tests; paths in
 * levels.txt are relative to the app root with backslashes.
 * Module name is ours.
 */
#ifndef LEVEL_H
#define LEVEL_H

#include "asc.h"
#include "render.h"
#include "vm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int level;               /* level N id (0..9, 100.., 200..) */
    double barlen;           /* authored progress-bar length */
    char *odl;               /* paths as written, \-separated */
    char *wdl;
    char *mdl;
    char *load_pic;
    char *scenario_text;
} LevelEntry;

typedef struct {
    LevelEntry *entries;
    int nentries, cap;
} LevelList;

/* Parse <app_root>/asc/levels.txt.  Returns 1 on success. */
int levels_load(const char *app_root, LevelList *list,
                char *err, size_t err_size);
void levels_free(LevelList *list);
const LevelEntry *levels_find(const LevelList *list, int level);

/* One loaded phase: types, terrain, placements, mission VM and
 * render environment, all owned.  The AscResults and their
 * buffers are kept alive because type defs and compiled
 * instructions borrow them. */
typedef struct {
    LevelEntry entry;        /* copied strings (owned) */
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl, wdl, mdl;
    char *odl_buf, *wdl_buf, *mdl_buf;
    int has_odl, has_wdl, has_mdl;
    Vm vm;
    int has_vm;
    RenderEnv env;
} LevelInstance;

/* Load a phase from the catalogue entry.  app_root is the
 * extracted game tree (contains asc/, pcobject/, ppm/, ...).
 * Returns 1 on success; on failure err describes the step and
 * the instance is safe to level_free. */
int level_load(const char *app_root, const LevelEntry *entry,
               LevelInstance *inst, char *err, size_t err_size);
void level_free(LevelInstance *inst);

#ifdef __cplusplus
}
#endif
#endif /* LEVEL_H */
