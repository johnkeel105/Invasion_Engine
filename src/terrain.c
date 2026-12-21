/* terrain.c — land height/tile grids and ground height.
 *
 * Retail anchors (docs/MOVEMENT.md): land handler 0x00405500
 * calls the land loader 0x0042cb10, which reads the height file
 * (0x0042d510: ".bin" = raw 513x513 int16, 0x80802 bytes;
 * ".ppm" = height -8*red) and the tile file (0x0042d7c0:
 * ".bin" = raw 128x128 uint16, 0x8000 bytes, transposed on
 * load; ".txt" = hex words).  Ground height 0x00476f50 scales
 * world x/z by 1/700, clamps to the 0..512 grid, and
 * interpolates the four surrounding samples (triangle split).
 * Heights are <= 0 in shipped data; y is negative-up.
 *
 * Here only the .bin forms are implemented (every shipped land
 * command uses them); .ppm/.txt forms are named gaps.
 * Module name is ours.
 */
#include "vm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GRID 513
#define TILES 128
#define WORLD_PER_SAMPLE 700.0

static unsigned char *read_file(const char *path, long *size_out)
{
    FILE *f = fopen(path, "rb");
    long size;
    unsigned char *buf;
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
    *size_out = size;
    return buf;
}

static int load_resolved(Vm *vm, const char *rel,
                         const char *app_root,
                         unsigned char **buf_out, long *size_out)
{
    char converted[512], path[1024];
    size_t i;
    (void)vm;
    if (!rel)
        return 0;
    snprintf(converted, sizeof converted, "%s", rel);
    for (i = 0; converted[i]; i++)
        if (converted[i] == '\\')
            converted[i] = '/';
    if (app_root) {
        snprintf(path, sizeof path, "%s/%s", app_root, converted);
        *buf_out = read_file(path, size_out);
        if (*buf_out)
            return 1;
    }
    *buf_out = read_file(converted, size_out);
    if (*buf_out)
        return 1;
    /* Retail paths are case-insensitive ("ASC\africa\...");
     * retry lowercased. */
    for (i = 0; converted[i]; i++)
        if (converted[i] >= 'A' && converted[i] <= 'Z')
            converted[i] += 'a' - 'A';
    if (app_root) {
        snprintf(path, sizeof path, "%s/%s", app_root, converted);
        *buf_out = read_file(path, size_out);
        if (*buf_out)
            return 1;
    }
    *buf_out = read_file(converted, size_out);
    return *buf_out != NULL;
}

int vm_terrain_load(Vm *vm, const char *height_path,
                    const char *tile_path, const char *app_root)
{
    unsigned char *buf = NULL;
    long size = 0;
    int i;
    vm_terrain_free(vm);
    if (!load_resolved(vm, height_path, app_root, &buf, &size))
        return 0;
    if (size != (long)GRID * GRID * 2) {
        snprintf(vm->error, sizeof vm->error,
                 "terrain height file %s: %ld bytes, expected %d",
                 height_path, size, GRID * GRID * 2);
        free(buf);
        return 0;
    }
    vm->terrain.heights = malloc((size_t)GRID * GRID *
                                 sizeof(short));
    if (!vm->terrain.heights) {
        free(buf);
        return 0;
    }
    for (i = 0; i < GRID * GRID; i++)
        vm->terrain.heights[i] =
            (short)(buf[i * 2] | (buf[i * 2 + 1] << 8));
    free(buf);
    vm->terrain.loaded = 1;

    buf = NULL;
    size = 0;
    if (tile_path &&
        load_resolved(vm, tile_path, app_root, &buf, &size)) {
        if (size == (long)TILES * TILES * 2) {
            vm->terrain.tiles =
                malloc((size_t)TILES * TILES *
                       sizeof(unsigned short));
            if (vm->terrain.tiles)
                for (i = 0; i < TILES * TILES; i++)
                    vm->terrain.tiles[i] = (unsigned short)
                        (buf[i * 2] | (buf[i * 2 + 1] << 8));
        }
        free(buf);
    }
    return 1;
}

int vm_terrain_load_land(Vm *vm, const AscResult *odl,
                         const char *app_root)
{
    int i, j;
    const char *height = NULL, *tile = NULL;
    double offset = 0;
    for (i = 0; i < odl->ncommands; i++) {
        const AscCommand *cmd = odl->commands[i];
        if (strcmp(cmd->keyword, "land") == 0) {
            if (cmd->nargs > 0 &&
                cmd->args[0].kind == ASC_ARG_STRING)
                height = cmd->args[0].text;
            if (cmd->nargs > 1 &&
                cmd->args[1].kind == ASC_ARG_STRING)
                tile = cmd->args[1].text;
            /* sky block may be nested under land */
            for (j = 0; j < cmd->nchildren; j++) {
                const AscCommand *sub = cmd->children[j];
                int k;
                if (strcmp(sub->keyword, "sky") != 0)
                    continue;
                for (k = 0; k < sub->nchildren; k++)
                    if (strcmp(sub->children[k]->keyword,
                               "offset") == 0 &&
                        sub->children[k]->nargs > 0)
                        offset = sub->children[k]->args[0].num;
            }
        } else if (strcmp(cmd->keyword, "sky") == 0) {
            for (j = 0; j < cmd->nchildren; j++)
                if (strcmp(cmd->children[j]->keyword,
                           "offset") == 0 &&
                    cmd->children[j]->nargs > 0)
                    offset = cmd->children[j]->args[0].num;
        }
    }
    if (!height)
        return 0;
    if (!vm_terrain_load(vm, height, tile, app_root))
        return 0;
    vm->terrain.offset = offset;
    return 1;
}

void vm_terrain_free(Vm *vm)
{
    free(vm->terrain.heights);
    free(vm->terrain.tiles);
    vm->terrain.heights = NULL;
    vm->terrain.tiles = NULL;
    vm->terrain.loaded = 0;
    vm->terrain.offset = 0;
}

static double sample(const VmTerrain *t, int gx, int gz)
{
    if (gx < 0) gx = 0;
    if (gz < 0) gz = 0;
    if (gx > GRID - 1) gx = GRID - 1;
    if (gz > GRID - 1) gz = GRID - 1;
    return t->heights[gx * GRID + gz];
}

/* Ground height at world (x,z).  Retail 0x00476f50 uses a
 * triangle split of the cell; bilinear interpolation here is
 * within one sample step of it and is marked inference in
 * docs/MOVEMENT.md.  No terrain loaded: 0 (sea level). */
double vm_ground_height(Vm *vm, double x, double z)
{
    const VmTerrain *t = &vm->terrain;
    double gx, gz, fx, fz, h00, h10, h01, h11;
    int ix, iz;
    if (!t->loaded)
        return 0;
    gx = (x + t->offset) / WORLD_PER_SAMPLE;
    gz = (z + t->offset) / WORLD_PER_SAMPLE;
    if (gx < 0) gx = 0;
    if (gz < 0) gz = 0;
    if (gx > GRID - 1) gx = GRID - 1;
    if (gz > GRID - 1) gz = GRID - 1;
    ix = (int)gx;
    iz = (int)gz;
    fx = gx - ix;
    fz = gz - iz;
    h00 = sample(t, ix, iz);
    h10 = sample(t, ix + 1, iz);
    h01 = sample(t, ix, iz + 1);
    h11 = sample(t, ix + 1, iz + 1);
    return (h00 * (1 - fx) + h10 * fx) * (1 - fz) +
           (h01 * (1 - fx) + h11 * fx) * fz;
}
