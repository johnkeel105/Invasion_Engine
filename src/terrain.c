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
#include <math.h>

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


/* Terrain vertex-normal table, retail builder 0x0042de60
 * (batch 37; called from the land loader 0x0042cb10 after
 * the height/tile loads).  Each interior vertex normal is
 * the normalised sum of its adjacent triangle normals:
 * per triangle the unnormalised contribution is
 * (-700*dh_x, -490000, 700*dh_z) in retail height space
 * (y negative-up, 700 = sample spacing, 490000 = 700^2).
 * Retail accumulates the two triangles of each adjacent
 * cell with the b-d diagonal (batch 24); the exact
 * accumulation order is inference, the per-triangle shape
 * and constants are evidenced.  Border vertices (retail
 * loops 1..511) copy the nearest interior normal. */
static void build_normals(Vm *vm)
{
    VmTerrain *t = &vm->terrain;
    int x, z, dx, dz;
    free(t->normals);
    t->normals = calloc((size_t)GRID * GRID * 3, sizeof(float));
    if (!t->normals)
        return;
    for (x = 1; x < GRID - 1; x++) {
        for (z = 1; z < GRID - 1; z++) {
            double n[3] = { 0, 0, 0 }, len;
            /* Four adjacent cells, two triangles each; a
             * triangle contributes when it includes the
             * vertex.  Cell corners a=(cx,cz) b=(cx+1,cz)
             * c=(cx,cz+1) d=(cx+1,cz+1), diagonal b-c in
             * sample space (retail b-d in tile space). */
            for (dx = -1; dx <= 0; dx++) {
                for (dz = -1; dz <= 0; dz++) {
                    int cx = x + dx, cz = z + dz;
                    double ha = t->heights[cx * GRID + cz];
                    double hb = t->heights[(cx + 1) * GRID + cz];
                    double hc = t->heights[cx * GRID + cz + 1];
                    double hd = t->heights[(cx + 1) * GRID +
                                           cz + 1];
                    /* Triangle a-b-c includes vertex when
                     * it is a, b or c; b-d-c when b, d, c. */
                    int in_abc = !(dx == 0 && dz == 0);
                    int in_bdc = !(dx == -1 && dz == -1);
                    if (in_abc) {
                        n[0] += -700.0 * (hb - ha);
                        n[1] += -490000.0;
                        n[2] += 700.0 * (hc - ha);
                    }
                    if (in_bdc) {
                        n[0] += -700.0 * (hd - hc);
                        n[1] += -490000.0;
                        n[2] += 700.0 * (hd - hb);
                    }
                }
            }
            len = sqrt(n[0] * n[0] + n[1] * n[1] +
                       n[2] * n[2]);
            if (len > 0) {
                float *dst = &t->normals[(x * GRID + z) * 3];
                dst[0] = (float)(n[0] / len);
                dst[1] = (float)(n[1] / len);
                dst[2] = (float)(n[2] / len);
            }
        }
    }
    for (x = 0; x < GRID; x++) {
        for (z = 0; z < GRID; z++) {
            int sx = x < 1 ? 1 : x > GRID - 2 ? GRID - 2 : x;
            int sz = z < 1 ? 1 : z > GRID - 2 ? GRID - 2 : z;
            if (sx != x || sz != z)
                memcpy(&t->normals[(x * GRID + z) * 3],
                       &t->normals[(sx * GRID + sz) * 3],
                       3 * sizeof(float));
        }
    }
}

/* cutland 0x00405950 / waterfill 0x00405d10 (batch 37).
 * Args x1 y1 x2 y2 level (five get_float).  Retail sorts
 * x and y, warns outside 0..359100 (warnings unmodelled),
 * then derives a SQUARE tile range from x alone:
 * t = (int)(x / 2800) >> 1 for both axes (the y pair is
 * bounds-checked and otherwise unused — retail quirk,
 * kept).  Each tile in [t0, t1) on both axes tests its
 * 5x5 height samples (sample = tile*4 .. tile*4+4):
 * cutland sets tile bit 0x10 when every sample is
 * >= level, else clears it; waterfill sets bit 0x20
 * when any sample is > level, else clears it.  Tile
 * index mapping follows our tiles[tx*128+tz] layout
 * (inference).  Neither keyword occurs in shipped data. */
void vm_terrain_mark_tiles(Vm *vm, int water, double x1,
                           double y1, double x2, double y2,
                           double level)
{
    VmTerrain *t = &vm->terrain;
    double lo = x1 < x2 ? x1 : x2;
    double hi = x1 < x2 ? x2 : x1;
    int t0, t1, tx, tz, sx, sz;
    (void)y1;
    (void)y2;
    if (!t->loaded || !t->tiles || !t->heights)
        return;
    t0 = (int)(lo / 2800.0) >> 1;
    t1 = (int)(hi / 2800.0) >> 1;
    for (tz = t0; tz < t1; tz++) {
        for (tx = t0; tx < t1; tx++) {
            int all_above = 1, any_above = 0;
            if (tx < 0 || tx >= TILES || tz < 0 || tz >= TILES)
                continue;
            for (sz = 0; sz < 5; sz++) {
                for (sx = 0; sx < 5; sx++) {
                    int gx = tx * 4 + sx, gz = tz * 4 + sz;
                    double h;
                    if (gx > GRID - 1) gx = GRID - 1;
                    if (gz > GRID - 1) gz = GRID - 1;
                    h = t->heights[gx * GRID + gz];
                    if (h < level)
                        all_above = 0;
                    if (h > level)
                        any_above = 1;
                }
            }
            if (water) {
                if (any_above)
                    t->tiles[tx * TILES + tz] |= 0x20;
                else
                    t->tiles[tx * TILES + tz] &=
                        (unsigned short)~0x20;
            } else {
                if (all_above)
                    t->tiles[tx * TILES + tz] |= 0x10;
                else
                    t->tiles[tx * TILES + tz] &=
                        (unsigned short)~0x10;
            }
        }
    }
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
    build_normals(vm);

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
    /* cutland/waterfill tile marking (batch 37): retail
     * handlers run during .odl load against the already
     * loaded grids; ours applies them after the land load
     * in command order. */
    for (i = 0; i < odl->ncommands; i++) {
        const AscCommand *cmd = odl->commands[i];
        int water;
        if (strcmp(cmd->keyword, "cutland") == 0)
            water = 0;
        else if (strcmp(cmd->keyword, "waterfill") == 0)
            water = 1;
        else
            continue;
        if (cmd->nargs >= 5)
            vm_terrain_mark_tiles(
                vm, water, cmd->args[0].num, cmd->args[1].num,
                cmd->args[2].num, cmd->args[3].num,
                cmd->args[4].num);
    }
    return 1;
}

void vm_terrain_free(Vm *vm)
{
    free(vm->terrain.heights);
    free(vm->terrain.tiles);
    free(vm->terrain.normals);
    vm->terrain.heights = NULL;
    vm->terrain.tiles = NULL;
    vm->terrain.normals = NULL;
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

/* Ground height including object tops, retail 0x00477170:
 * bilinear terrain height, then grid-cell bodies whose type
 * flags have no bits in 0xffc0 and whose alive bit is set;
 * when height-100 < body y, the surface becomes
 * body y - type radius - 300 (y negative-up, so a roof
 * raises the surface).  Ours scans the flat object list
 * within type radius in XZ instead of one grid cell
 * (inference); hero excluded.  Used by the HUD altitude
 * bars (caller 0x00418090) and movement kinds. */
double vm_ground_height_objects(Vm *vm, double x, double z)
{
    double height = vm_ground_height(vm, x, z);
    VmObject *o;
    for (o = vm->objects; o; o = o->next) {
        double dx, dz, r;
        if (o->destroyed || o == vm->hero || !o->type)
            continue;
        r = o->type->radius;
        if (r <= 0)
            continue;
        dx = o->pos[0] - x;
        dz = o->pos[2] - z;
        if (dx * dx + dz * dz > r * r)
            continue;
        if (height - 100.0 < o->pos[1])
            height = o->pos[1] - r - 300.0;
    }
    return height;
}

/* Wide variant, retail 0x004773e0: object tops sampled at
 * the four (±1400, ±1400) corners (collision-box corners in
 * retail; type radius here), then if a water tile (bit
 * 0x2000 in our tile words; retail tests the transposed
 * tile byte bit 0x20) is under the point and the surface
 * is below the water level, returns water level - 100.
 * Water level is 0 in our terrain (inference).  Callers:
 * .mdl position handler 0x00484b20 and two task helpers. */
double vm_ground_height_wide(Vm *vm, double x, double z)
{
    static const double off[4][2] = {
        { -1400, -1400 }, { 1400, -1400 },
        { -1400, 1400 }, { 1400, 1400 }
    };
    double height = vm_ground_height(vm, x, z);
    int i;
    for (i = 0; i < 4; i++) {
        double h = vm_ground_height_objects(vm, x + off[i][0],
                                            z + off[i][1]);
        if (h < height)
            height = h;
    }
    if (vm->terrain.loaded && vm->terrain.tiles &&
        height > 0) {
        int tx = (int)((x + vm->terrain.offset) / 2800.0);
        int tz = (int)((z + vm->terrain.offset) / 2800.0);
        if (tx >= 0 && tx < TILES && tz >= 0 && tz < TILES &&
            (vm->terrain.tiles[tx * TILES + tz] & 0x2000))
            return -100.0;
    }
    return height;
}
