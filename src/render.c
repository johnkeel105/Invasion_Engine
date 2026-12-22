/* render.c — software renderer (batches 8-9, docs/RENDERING.md).
 *
 * Retail rendering is DirectDraw/Direct3D (d3dmain.c); the
 * scene-draw path is now partly evidenced (batch 9: sky load
 * 0x0042ce60, scene draw 0x0040fe40, flat-sky draw 0x0040eef0,
 * sprite draw 0x004170c0, projection 0x00412b00 — Ghidra
 * evidence in docs/ghidra-evidence/, never copied here).
 * This is a clean-room framebuffer renderer driven by
 * evidenced data and constants: focal length 512 px, world
 * far 20500, fog defaults 13000/22000, sun at 19400 along the
 * authored light direction, terrain tile mirror bits, child
 * type hierarchy transforms.  Remaining inferences are named
 * at their use sites.  Module name is ours.
 */
#include "render.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------ */
/* Images / PPM */

int render_image_alloc(RenderImage *img, int w, int h)
{
    img->w = w;
    img->h = h;
    img->mips = NULL;
    img->nmips = 0;
    img->rgb = calloc((size_t)w * (size_t)h * 3, 1);
    return img->rgb != NULL;
}

void render_image_free(RenderImage *img)
{
    int i;
    for (i = 0; i < img->nmips; i++) {
        free(img->mips[i].rgb);
        img->mips[i].rgb = NULL;
    }
    free(img->mips);
    img->mips = NULL;
    img->nmips = 0;
    free(img->rgb);
    img->rgb = NULL;
    img->w = img->h = 0;
}

int render_ppm_load(const char *path, RenderImage *img)
{
    FILE *f = fopen(path, "rb");
    char magic[3] = { 0, 0, 0 };
    int w = 0, h = 0, maxv = 0, c;
    img->rgb = NULL;
    img->w = img->h = 0;
    img->mips = NULL;
    img->nmips = 0;
    if (!f)
        return 0;
    if (fread(magic, 1, 2, f) != 2 || magic[0] != 'P' ||
        magic[1] != '6') {
        fclose(f);
        return 0;
    }
    /* Header tokens with #-comments (Paint Shop Pro writes
     * one); single whitespace byte separates raster. */
    {
        int *fields[3] = { &w, &h, &maxv };
        int fi = 0;
        while (fi < 3 && (c = fgetc(f)) != EOF) {
            if (c == '#') {
                while (c != '\n' && c != EOF)
                    c = fgetc(f);
            } else if (c >= '0' && c <= '9') {
                int v = c - '0';
                while ((c = fgetc(f)) >= '0' && c <= '9')
                    v = v * 10 + (c - '0');
                *fields[fi++] = v;
                if (fi == 3)
                    break; /* c is the raster separator */
            }
        }
    }
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192 || maxv != 255) {
        fclose(f);
        return 0;
    }
    if (!render_image_alloc(img, w, h)) {
        fclose(f);
        return 0;
    }
    if (fread(img->rgb, 1, (size_t)w * (size_t)h * 3, f) !=
        (size_t)w * (size_t)h * 3) {
        render_image_free(img);
        fclose(f);
        return 0;
    }
    fclose(f);
    return 1;
}

int render_ppm_save(const char *path, const RenderImage *img)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    fprintf(f, "P6\n%d %d\n255\n", img->w, img->h);
    fwrite(img->rgb, 1, (size_t)img->w * (size_t)img->h * 3, f);
    fclose(f);
    return 1;
}

int render_image_downsample(const RenderImage *src, int n,
                            RenderImage *dst)
{
    int step, x, y;
    dst->rgb = NULL;
    dst->w = dst->h = 0;
    if (!src->rgb || n < 0)
        return 0;
    step = 1 << n;
    if (!render_image_alloc(dst, src->w >> n, src->h >> n))
        return 0;
    if (dst->w <= 0 || dst->h <= 0) {
        render_image_free(dst);
        return 0;
    }
    for (y = 0; y < dst->h; y++)
        for (x = 0; x < dst->w; x++)
            memcpy(dst->rgb + ((size_t)y * dst->w + x) * 3,
                   src->rgb + ((size_t)(y * step) * src->w +
                               x * step) * 3, 3);
    return 1;
}

int render_image_mip_half(const RenderImage *src,
                          RenderImage *dst)
{
    int x, y, c;
    dst->rgb = NULL;
    dst->w = dst->h = 0;
    if (!src->rgb || src->w < 2 || src->h < 2)
        return 0;
    if (!render_image_alloc(dst, src->w >> 1, src->h >> 1))
        return 0;
    for (y = 0; y < dst->h; y++)
        for (x = 0; x < dst->w; x++) {
            const unsigned char *a =
                src->rgb + ((size_t)(2 * y) * src->w + 2 * x) * 3;
            const unsigned char *b = a + 3;
            const unsigned char *d = a + (size_t)src->w * 3;
            const unsigned char *e = d + 3;
            unsigned char *o =
                dst->rgb + ((size_t)y * dst->w + x) * 3;
            for (c = 0; c < 3; c++)
                o[c] = (unsigned char)
                    ((a[c] + b[c] + d[c] + e[c]) >> 2);
        }
    return 1;
}

/* Mip chain (batch 68): repeated 2x2 box half
 * (retail non-palette path 0x00499190) until a level
 * would drop below 1 texel on either axis. */
int render_image_build_mips(RenderImage *img)
{
    RenderImage *chain = NULL;
    const RenderImage *src;
    int n = 0, cap = 0;
    if (!img || !img->rgb || img->nmips > 0)
        return img ? img->nmips : 0;
    src = img;
    while (src->w >= 2 && src->h >= 2) {
        RenderImage lvl;
        if (!render_image_mip_half(src, &lvl))
            break;
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            chain = realloc(chain,
                            (size_t)cap * sizeof(RenderImage));
            if (!chain)
                break;
        }
        chain[n++] = lvl;
        src = &chain[n - 1];
    }
    img->mips = chain;
    img->nmips = n;
    return n;
}

int render_image_resize(RenderImage *img, int w, int h)
{
    RenderImage out;
    long xstep, ystep, yacc = 0;
    int x, y;
    if (!img->rgb || w <= 0 || h <= 0)
        return 0;
    if (img->w == w && img->h == h)
        return 1;
    if (!render_image_alloc(&out, w, h))
        return 0;
    /* Retail 8.8 fixed point: x += srcW*3*256/dstW (byte
     * offset), y += (srcH<<8)/dstH (row). */
    xstep = (long)img->w * 3 * 256 / w;
    ystep = ((long)img->h << 8) / h;
    for (y = 0; y < h; y++) {
        int sy = (int)(yacc >> 8);
        long xacc = 0;
        if (sy >= img->h)
            sy = img->h - 1;
        for (x = 0; x < w; x++) {
            long sx = xacc >> 8;   /* byte offset in row */
            if (sx > (long)(img->w - 1) * 3)
                sx = (long)(img->w - 1) * 3;
            memcpy(out.rgb + ((size_t)y * w + x) * 3,
                   img->rgb + (size_t)sy * img->w * 3 + sx, 3);
            xacc += xstep;
        }
        yacc += ystep;
    }
    render_image_free(img);
    *img = out;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Environment extraction */

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

static const char *arg_string(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_STRING)
        return cmd->args[i].text;
    return NULL;
}

static double arg_number(const AscCommand *cmd, int i,
                         double fallback)
{
    if (i < cmd->nargs && cmd->args[i].has_num)
        return cmd->args[i].num;
    return fallback;
}

static void env_sky(const AscCommand *cmd, RenderEnv *env)
{
    int j;
    /* Model sky numbers are arguments of the sky command
     * itself ("sky\n 17000 12 12 8 5", moon): retail reads a
     * float then four ints and creates the sky object
     * (0x0042ce60).  Flat skies have no numeric args. */
    if (cmd->nargs >= 5 && cmd->args[0].has_num) {
        int k;
        for (k = 0; k < 5; k++)
            env->sky_model[k] = arg_number(cmd, k, 0);
        env->has_sky_model = 1;
    }
    for (j = 0; j < cmd->nchildren; j++) {
        const AscCommand *sub = cmd->children[j];
        const char *kw = sub->keyword;
        if (strcmp(kw, "texture") == 0) {
            const char *s = arg_string(sub, 0);
            if (s && !env->sky_texture)
                env->sky_texture = xstrdup(s);
        } else if (strcmp(kw, "RGB") == 0 && env->nsky_rgb < 8) {
            int k;
            for (k = 0; k < 3; k++)
                env->sky_rgb[env->nsky_rgb][k] =
                    arg_number(sub, k, 0);
            env->nsky_rgb++;
        } else if (strcmp(kw, "fog") == 0) {
            int k;
            for (k = 0; k < 3; k++)
                env->fog[k] = arg_number(sub, k, 0);
            env->has_fog = 1;
            /* fog R G B bounds NEAR FAR (authored in some
             * levels; Africa omits it). */
            for (k = 3; k + 2 < sub->nargs; k++)
                if (sub->args[k].kind == ASC_ARG_WORD &&
                    sub->args[k].text &&
                    strcmp(sub->args[k].text, "bounds") == 0) {
                    env->fog_near = arg_number(sub, k + 1, 0);
                    env->fog_far = arg_number(sub, k + 2, 0);
                    env->has_fog_bounds = 1;
                }
        } else if (strcmp(kw, "ambiance") == 0) {
            int k;
            for (k = 0; k < 3; k++)
                env->ambiance[k] = arg_number(sub, k, 0);
            env->has_light = 1;
        } else if (strcmp(kw, "direct") == 0) {
            int k;
            for (k = 0; k < 3; k++)
                env->direct[k] = arg_number(sub, k, 0);
            env->has_light = 1;
        } else if (strcmp(kw, "from") == 0) {
            int k, not_unit = 0;
            double len;
            for (k = 0; k < 3; k++)
                env->direct_from[k] = arg_number(sub, k, 0);
            for (k = 3; k < sub->nargs; k++)
                if (sub->args[k].kind == ASC_ARG_WORD &&
                    sub->args[k].text &&
                    strcmp(sub->args[k].text, "not_unit") == 0)
                    not_unit = 1;
            /* Sky load 0x0042ce60 (batch 20): the from
             * vector is normalised unless not_unit, in
             * which case its magnitude scales diffuse. */
            len = sqrt(env->direct_from[0] *
                           env->direct_from[0] +
                       env->direct_from[1] *
                           env->direct_from[1] +
                       env->direct_from[2] *
                           env->direct_from[2]);
            if (!not_unit && len > 0)
                for (k = 0; k < 3; k++)
                    env->direct_from[k] /= len;
        } else if (strcmp(kw, "cloud") == 0) {
            /* cloud level N */
            env->cloud_level = arg_number(sub, 1, 0);
            env->has_cloud_level = 1;
        } else if (strcmp(kw, "flat") == 0) {
            env->sky_flat = 1;
        } else if (strcmp(kw, "sunimage") == 0) {
            const char *s = arg_string(sub, 0);
            if (s && !env->sun_texture) {
                env->sun_texture = xstrdup(s);
                env->has_sun = 1;
            }
        } else if (strcmp(kw, "color") == 0 ||
                   strcmp(kw, "colour") == 0) {
            int k;
            for (k = 0; k < 3; k++)
                env->sun_color[k] = arg_number(sub, k, 128);
        } else if (strcmp(kw, "size") == 0) {
            env->sun_size = arg_number(sub, 0, env->sun_size);
        }
        /* draw_type and other sky children: recorded by the
         * parser, no renderer semantics evidenced yet. */
    }
}

void render_env_from_odl(const AscResult *odl, RenderEnv *env)
{
    int i, j;
    memset(env, 0, sizeof *env);
    /* Retail sun defaults (0x0042ce60): colour 0x808080,
     * size 96, when color/size are not authored. */
    env->sun_color[0] = env->sun_color[1] = env->sun_color[2] = 128;
    env->sun_size = 96;
    env->cloud_grey = 64;    /* steady state (batch 63) */
    env->has_cloud_grey = 1;
    for (i = 0; i < odl->ncommands; i++) {
        const AscCommand *cmd = odl->commands[i];
        if (strcmp(cmd->keyword, "land") == 0) {
            for (j = 0; j < cmd->nchildren; j++) {
                const AscCommand *sub = cmd->children[j];
                const char *s;
                if (strcmp(sub->keyword, "sky") == 0) {
                    /* Africa nests sky under land. */
                    env_sky(sub, env);
                    continue;
                }
                if (strcmp(sub->keyword, "texture") != 0)
                    continue;
                s = arg_string(sub, 0);
                if (s && env->nland_textures < 8)
                    env->land_texture[env->nland_textures++] =
                        xstrdup(s);
            }
        } else if (strcmp(cmd->keyword, "sky") == 0) {
            env_sky(cmd, env);
        } else if (strcmp(cmd->keyword, "water") == 0) {
            /* Top-level "water N" (oceanic/egypt -523);
             * retail handler 0x00405540. */
            env->water_level = arg_number(cmd, 0, 0);
            env->has_water = 1;
        }
    }
}

void render_env_free(RenderEnv *env)
{
    int i;
    for (i = 0; i < 8; i++)
        free(env->land_texture[i]);
    free(env->sky_texture);
    free(env->sun_texture);
    memset(env, 0, sizeof *env);
}

/* ------------------------------------------------------------------ */
/* Texture cache (ppm/ tree, case-insensitive like retail) */

typedef struct {
    char *key;               /* lowercased relative path */
    RenderImage img;
    int missing;
} TexEntry;

typedef struct {
    TexEntry *entries;
    int n, cap;
    char *ppm_root;
    RenderStats *stats;
    int mip;             /* batch 68: build mip chains */
} TexCache;

static void lower_path(char *dst, size_t size, const char *src)
{
    size_t i;
    snprintf(dst, size, "%s", src);
    for (i = 0; dst[i]; i++) {
        if (dst[i] == '\\')
            dst[i] = '/';
        if (dst[i] >= 'A' && dst[i] <= 'Z')
            dst[i] += 'a' - 'A';
    }
}

/* Find a file under dir matching lowercased relative path. */
static int find_case_insensitive(const char *dir, const char *rel,
                                 char *out, size_t out_size)
{
    char first[256], rest[512];
    const char *slash = strchr(rel, '/');
    DIR *d;
    struct dirent *e;
    int found = 0;
    if (slash) {
        size_t n = (size_t)(slash - rel);
        if (n >= sizeof first)
            return 0;
        memcpy(first, rel, n);
        first[n] = '\0';
        snprintf(rest, sizeof rest, "%s", slash + 1);
    } else {
        snprintf(first, sizeof first, "%s", rel);
        rest[0] = '\0';
    }
    d = opendir(dir);
    if (!d)
        return 0;
    while ((e = readdir(d)) != NULL && !found) {
        char lower[256], full[1024];
        struct stat st;
        lower_path(lower, sizeof lower, e->d_name);
        if (strcmp(lower, first) != 0)
            continue;
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        if (stat(full, &st) != 0)
            continue;
        if (rest[0]) {
            if (S_ISDIR(st.st_mode))
                found = find_case_insensitive(full, rest, out,
                                              out_size);
        } else if (!S_ISDIR(st.st_mode)) {
            snprintf(out, out_size, "%s", full);
            found = 1;
        }
    }
    closedir(d);
    return found;
}

static const RenderImage *tex_get(TexCache *cache,
                                  const char *rel_path)
{
    char key[512], full[1024];
    int i;
    TexEntry *e;
    if (!rel_path)
        return NULL;
    lower_path(key, sizeof key, rel_path);
    for (i = 0; i < cache->n; i++)
        if (strcmp(cache->entries[i].key, key) == 0)
            return cache->entries[i].missing
                       ? NULL : &cache->entries[i].img;
    if (cache->n == cache->cap) {
        int cap = cache->cap ? cache->cap * 2 : 64;
        cache->entries = realloc(cache->entries,
                                 (size_t)cap * sizeof(TexEntry));
        cache->cap = cap;
    }
    e = &cache->entries[cache->n++];
    e->key = xstrdup(key);
    e->img.rgb = NULL;
    e->img.w = e->img.h = 0;
    e->missing = 1;
    if (find_case_insensitive(cache->ppm_root, key, full,
                              sizeof full) &&
        render_ppm_load(full, &e->img)) {
        e->missing = 0;
        if (cache->mip)
            render_image_build_mips(&e->img);
        cache->stats->textures_loaded++;
        return &e->img;
    }
    cache->stats->textures_missing++;
    return NULL;
}

static void tex_cache_free(TexCache *cache)
{
    int i;
    for (i = 0; i < cache->n; i++) {
        free(cache->entries[i].key);
        render_image_free(&cache->entries[i].img);
    }
    free(cache->entries);
    free(cache->ppm_root);
}

/* ------------------------------------------------------------------ */
/* Rasteriser */

typedef struct {
    RenderImage *out;
    float *zbuf;             /* view depth, smaller = nearer */
    unsigned char *idbuf;    /* 0 sky 1 terrain 2 object 3 proj */
    double cam[3];           /* render space: x, up, z */
    double right[3], upv[3], fwd[3];
    double focal;            /* pixels (retail 512) */
    double near_plane;
    double draw_distance;    /* retail world far 20500 */
    double fog_near, fog_far;
    double fog_rgb[3];
    int fog_enabled;         /* off for the sky pass (retail
                                render state fog 0 there) */
    double ambiance[3], direct[3], light_dir[3];
    /* Point-light pool (batch 20, 0x00412eb0): positions
     * in render space.  Retail filtered scratch at
     * 0x004d6108 holds ~22 before the source array
     * (inference); cap ours at 22. */
    RenderPointLight plights[22];
    int nplights;
    long frame;              /* vm framecount (earth
                                rotation 0x0040e8b0) */
    double far_plane;        /* per-pass far (retail
                                0x004b1200: 258047 sky,
                                20500 world) */
    RenderStats *stats;
    int blend_mode;          /* 0 opaque, 1 alpha, 2 additive
                                (batch 14 sprite/semi passes) */
    int cull_backface;       /* material bit2 clear (batch 14
                                evidence: bit2 = no cull) */
    double blend_alpha;      /* 0..1 for blend_mode 1/2 */
    int blend_tex_alpha;     /* 1: alpha *= texel luminance
                                (shadow pass 0x0040e0f0);
                                2: alpha *= min(1, |texel|
                                * 0.8/255), retail texture
                                alpha mode 1 (batch 63) */
    int opt_fog, opt_shadows, opt_sky, opt_lensflare,
        opt_detail, opt_lighting;
    int fill_mode, shade_mode;  /* batch 49 debug state */
    int filter_mode, alpha_stipple; /* batch 58 */
    double tri_lod;      /* batch 68 per-triangle mip lod */
    int depth_off;           /* sky backdrop pass: retail
                                states 7/0xe = 0 (batch 62) */
    const VmObject *hud_hero; /* batch 66 split HUD hero */
    int hud_base;             /* batch 66 counter row base */
} Raster;

typedef struct {
    double view[3];          /* x right, y up, z depth */
    double uv[2];
    double light[3];         /* per-vertex light colour 0..255 */
} RVertex;

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void to_view(Raster *r, const double world[3],
                    double view[3])
{
    double d[3];
    int i;
    for (i = 0; i < 3; i++)
        d[i] = world[i] - r->cam[i];
    view[0] = d[0] * r->right[0] + d[1] * r->right[1] +
              d[2] * r->right[2];
    view[1] = d[0] * r->upv[0] + d[1] * r->upv[1] +
              d[2] * r->upv[2];
    view[2] = d[0] * r->fwd[0] + d[1] * r->fwd[1] +
              d[2] * r->fwd[2];
}

/* Vertex lighting (batch 20, retail front-end
 * 0x00412eb0): per channel, ambient (integer bytes) +
 * round(direct * dot(normal, from)) when the dot is
 * positive + per point light
 * round(colour * intensity * (range^2 - d^2) *
 *       dot(normal, unit(light - vert)))
 * gated on range^2 - d^2 > 0 and dot > 0, clamped above
 * at 255 only.  Retail does not renormalise the normal
 * or the from-vector (normalisation, unless not_unit,
 * happens at load); authored normal magnitude therefore
 * scales the terms.  light_dir here is the from-vector
 * in render space (x, -y, z of the authored vector);
 * pos is the vertex in render space. */
static void light_vertex(Raster *r, const double pos[3],
                         const double normal[3],
                         double light[3], int model)
{
    double diff = normal[0] * r->light_dir[0] +
                  normal[1] * r->light_dir[1] +
                  normal[2] * r->light_dir[2];
    int i, li;
    /* Lighting off (batch 60): retail display-object
     * paths 0x00411c30/0x0041ad20 take the unlit
     * authored-colour path when 0x004efaec == 0;
     * terrain does not read the toggle.  Unlit here is
     * fullbright 255 (authored vertex colour is not
     * carried by our meshes — inference). */
    if (model && !r->opt_lighting) {
        light[0] = light[1] = light[2] = 255;
        return;
    }
    for (i = 0; i < 3; i++) {
        light[i] = r->ambiance[i];
        if (diff > 0)
            light[i] += floor(r->direct[i] * diff + 0.5);
    }
    for (li = 0; li < r->nplights; li++) {
        const RenderPointLight *pl = &r->plights[li];
        double d[3], d2, range2, fall, dot, dist;
        for (i = 0; i < 3; i++)
            d[i] = pl->pos[i] - pos[i];
        d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        range2 = pl->range * pl->range;
        fall = range2 - d2;
        if (fall <= 0 || d2 <= 0)
            continue;
        dist = sqrt(d2);
        dot = (normal[0] * d[0] + normal[1] * d[1] +
               normal[2] * d[2]) / dist;
        if (dot <= 0)
            continue;
        for (i = 0; i < 3; i++)
            light[i] += floor(pl->colour[i] * pl->intensity *
                                  fall * dot +
                              0.5);
    }
    for (i = 0; i < 3; i++)
        if (light[i] > 255)
            light[i] = 255;
}

/* Retail clip plane value (batch 54, 0x00412c90 flags +
 * 0x0041de80 fan clip): >= 0 is inside.  Screen planes
 * are linear in view space once near has run (z > 0);
 * clip bounds are the viewport rect (0..w, 0..h —
 * inference, retail bound globals unread). */
static double clip_plane_value(Raster *r, unsigned int plane,
                               const double view[3])
{
    double f = r->focal;
    switch (plane) {
    case 0x10: return view[2] - r->near_plane;
    case 0x20: return r->far_plane - view[2];
    case 0x08: return r->out->h * 0.5 * view[2] + f * view[1];
    case 0x02: return r->out->w * 0.5 * view[2] - f * view[0];
    case 0x04: return r->out->h * 0.5 * view[2] - f * view[1];
    default:   return r->out->w * 0.5 * view[2] + f * view[0];
    }
}

/* Project/clip as retail (batch 56 wiring of batch 54):
 * per-vertex clip flags from render_project_vertices
 * (0x00412c90, focal 512 / near 1; other focal/near
 * settings recompute the same flag rules — ours), the
 * fan-clip decision from render_clip_fan (0x0041de80:
 * all-far reject, polygon outside 3..8 reject), then
 * Sutherland-Hodgman in retail plane order
 * 0x10,0x20,0x08,0x02,0x04,0x01 interpolating view/uv/
 * light.  Previously only the near plane clipped and
 * far/screen relied on raster bounds + z-buffer, so
 * triangles crossing the far plane drew past it.
 * Rasterise with perspective-correct uv/light.  tex may
 * be NULL (flat light colour); key_black skips black
 * texels (transparent textures). */
/* Texture sample (batch 58, mip levels batch 68):
 * filter_mode is the D3D texture-filter value retail
 * writes to render states 0x11/0x12 (init 0x004142e0,
 * toggle 0x00414090): 1 nearest, 2 linear, 4
 * mip-linear, 6 trilinear.  Lod is log2 texels per
 * pixel from the triangle uv footprint (ours; retail
 * hardware derives it per pixel).  Filter 4 samples
 * the nearest mip level bilinearly, 6 blends the two
 * bracketing levels, 2 stays on level 0.  Returns 0
 * when the black key discards the texel (nearest
 * level-0 texel decides, as retail alpha test). */
static void sample_level(const Raster *r,
                         const RenderImage *tex,
                         double u, double v, double rgb[3])
{
    int k;
    if (r->filter_mode == 2 || r->filter_mode == 4 ||
        r->filter_mode == 6) {
        double fx = u * tex->w - 0.5;
        double fy = (1 - v) * tex->h - 0.5;
        int x0 = (int)floor(fx), y0 = (int)floor(fy);
        double ax = fx - x0, ay = fy - y0;
        int i, j;
        for (k = 0; k < 3; k++)
            rgb[k] = 0;
        for (j = 0; j < 2; j++)
            for (i = 0; i < 2; i++) {
                int xx = ((x0 + i) % tex->w + tex->w) %
                         tex->w;
                int yy = ((y0 + j) % tex->h + tex->h) %
                         tex->h;
                double wgt = (i ? ax : 1 - ax) *
                             (j ? ay : 1 - ay);
                const unsigned char *q =
                    tex->rgb +
                    ((size_t)yy * tex->w + xx) * 3;
                for (k = 0; k < 3; k++)
                    rgb[k] += q[k] * wgt;
            }
    } else {
        int tx = (int)(u * tex->w) % tex->w;
        int ty = (int)((1 - v) * tex->h) % tex->h;
        const unsigned char *t;
        if (tx < 0) tx += tex->w;
        if (ty < 0) ty += tex->h;
        t = tex->rgb + ((size_t)ty * tex->w + tx) * 3;
        for (k = 0; k < 3; k++)
            rgb[k] = t[k];
    }
}

static int sample_tex(const Raster *r, const RenderImage *tex,
                      double u, double v, double lod,
                      int key_black, double rgb[3])
{
    int tx = (int)(u * tex->w) % tex->w;
    int ty = (int)((1 - v) * tex->h) % tex->h;
    const unsigned char *t;
    if (tx < 0) tx += tex->w;
    if (ty < 0) ty += tex->h;
    t = tex->rgb + ((size_t)ty * tex->w + tx) * 3;
    if (key_black && t[0] < 8 && t[1] < 8 && t[2] < 8)
        return 0;
    if ((r->filter_mode == 4 || r->filter_mode == 6) &&
        tex->nmips > 0 && lod > 0) {
        double cl = lod > tex->nmips ? tex->nmips : lod;
        int lo = (int)floor(cl);
        const RenderImage *a = lo == 0 ? tex
                                       : &tex->mips[lo - 1];
        if (r->filter_mode == 4 || lo >= tex->nmips) {
            int lvl = (int)(cl + 0.5);
            if (lvl > tex->nmips)
                lvl = tex->nmips;
            sample_level(r, lvl == 0 ? tex
                                     : &tex->mips[lvl - 1],
                         u, v, rgb);
        } else {
            double rgb2[3], f = cl - lo;
            int k;
            sample_level(r, a, u, v, rgb);
            sample_level(r, &tex->mips[lo], u, v, rgb2);
            for (k = 0; k < 3; k++)
                rgb[k] += (rgb2[k] - rgb[k]) * f;
        }
        return 1;
    }
    sample_level(r, tex, u, v, rgb);
    return 1;
}

unsigned int render_stipple_pattern(int state)
{
    if (state < 0x40 || state > 0x5e)
        return 0;
    return (state & 1) ? 0xaaaaaaaau : 0x55555555u;
}

static void draw_triangle(Raster *r, const RVertex in[3],
                          const RenderImage *tex, int key_black,
                          unsigned char id)
{
    static const unsigned int planes[6] = {
        0x10, 0x20, 0x08, 0x02, 0x04, 0x01
    };
    RVertex poly[16], next[16];
    unsigned int flags[3];
    int n = 3, i, j, p;
    if (r->focal == 512 && r->near_plane == 1) {
        /* Identity basis over (x, -y, z): retail camera
         * y is down, ours up.  Fog table NULL: the fog
         * index is recomputed below from view z (same
         * round(z)>>7 rule the helper applies). */
        static const float basis[12] = {
            1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0
        };
        float vin[24], cam[9], vout[24];
        memset(vin, 0, sizeof vin);
        for (i = 0; i < 3; i++) {
            vin[i * 8] = (float)in[i].view[0];
            vin[i * 8 + 1] = (float)-in[i].view[1];
            vin[i * 8 + 2] = (float)in[i].view[2];
            vin[i * 8 + 6] = (float)in[i].uv[0];
            vin[i * 8 + 7] = (float)in[i].uv[1];
        }
        render_project_vertices(basis, vin, cam, vout, 0, 3,
                                r->out->w * 0.5f,
                                r->out->h * 0.5f,
                                0, (float)r->out->w,
                                0, (float)r->out->h,
                                (float)r->far_plane, NULL);
        for (i = 0; i < 3; i++) {
            unsigned int word;
            memcpy(&word, &vout[i * 8 + 5], sizeof word);
            flags[i] = word & 0x3fu;
        }
    } else {
        for (i = 0; i < 3; i++) {
            flags[i] = 0;
            if (in[i].view[2] < r->near_plane)
                flags[i] = 0x10;
            else {
                for (p = 1; p < 6; p++)
                    if (clip_plane_value(r, planes[p],
                                         in[i].view) < 0)
                        flags[i] |= planes[p];
            }
        }
    }
    if (r->far_plane <= 0)
        for (i = 0; i < 3; i++)
            flags[i] &= ~0x20u;
    if ((flags[0] | flags[1] | flags[2]) != 0) {
        int idx[24], created;
        if (!render_clip_fan(flags, 0, 0, idx, &created)) {
            r->stats->triangles_culled++;
            return;
        }
        for (i = 0; i < 3; i++)
            poly[i] = in[i];
        for (p = 0; p < 6; p++) {
            int m = 0;
            if (planes[p] == 0x20 && r->far_plane <= 0)
                continue;
            for (i = 0; i < n; i++) {
                const RVertex *a = &poly[i];
                const RVertex *b = &poly[(i + 1) % n];
                double fa = clip_plane_value(r, planes[p],
                                             a->view);
                double fb = clip_plane_value(r, planes[p],
                                             b->view);
                if (fa >= 0)
                    next[m++] = *a;
                if ((fa >= 0) != (fb >= 0)) {
                    double t = fa / (fa - fb);
                    RVertex *v = &next[m++];
                    int k;
                    for (k = 0; k < 3; k++) {
                        v->view[k] = a->view[k] +
                            (b->view[k] - a->view[k]) * t;
                        v->light[k] = a->light[k] +
                            (b->light[k] - a->light[k]) * t;
                    }
                    for (k = 0; k < 2; k++)
                        v->uv[k] = a->uv[k] +
                                   (b->uv[k] - a->uv[k]) * t;
                }
            }
            n = m;
            if (n == 0)
                break;
            memcpy(poly, next, sizeof(RVertex) * (size_t)n);
        }
        if (n < 3) {
            r->stats->triangles_culled++;
            return;
        }
    } else {
        for (i = 0; i < 3; i++)
            poly[i] = in[i];
    }
    for (i = 1; i + 1 < n; i++) {
        const RVertex *tri[3] = { &poly[0], &poly[i],
                                  &poly[i + 1] };
        double sx[3], sy[3], iz[3], fogv[3];
        double minx, maxx, miny, maxy, area;
        int x0, x1, y0, y1, x, y;
        for (j = 0; j < 3; j++) {
            long fidx;
            iz[j] = 1.0 / tri[j]->view[2];
            sx[j] = r->out->w * 0.5 + tri[j]->view[0] * iz[j] *
                                          r->focal;
            sy[j] = r->out->h * 0.5 - tri[j]->view[1] * iz[j] *
                                          r->focal;
            /* Per-vertex quantised fog (batch 20,
             * 0x00412eb0 + table 0x0040c3a0): index
             * round(z) >> 7, > 255 wraps to no fog. */
            fidx = (long)floor(tri[j]->view[2] + 0.5) >> 7;
            fogv[j] = (!r->fog_enabled || fidx > 255)
                ? 0
                : clampd((fidx * 128.0 - r->fog_near) /
                             (r->fog_far - r->fog_near),
                         0, 1);
        }
        area = (sx[1] - sx[0]) * (sy[2] - sy[0]) -
               (sx[2] - sx[0]) * (sy[1] - sy[0]);
        if (area == 0)
            continue;
        if (r->cull_backface && area > 0) {
            r->stats->triangles_culled++;
            continue;
        }
        if (r->fill_mode == 1 || r->fill_mode == 2) {
            /* Debug fill (retail 0x00414090): point plots
             * the vertices, wire draws the three edges;
             * vertex light colour, z-tested, no texture. */
            int e, steps, s;
            r->stats->triangles_drawn++;
            for (e = 0; e < 3; e++) {
                int a = e, b = (e + 1) % 3;
                double dx = sx[b] - sx[a], dy = sy[b] - sy[a];
                steps = r->fill_mode == 1 ? 0
                    : (int)(fabs(dx) > fabs(dy) ? fabs(dx)
                                                : fabs(dy));
                for (s = 0; s <= steps; s++) {
                    double t = steps ? (double)s / steps : 0;
                    int px = (int)floor(sx[a] + dx * t + 0.5);
                    int py = (int)floor(sy[a] + dy * t + 0.5);
                    double z = 1.0 / (iz[a] +
                                       (iz[b] - iz[a]) * t);
                    int idx, k;
                    if (px < 0 || py < 0 || px >= r->out->w ||
                        py >= r->out->h)
                        continue;
                    idx = py * r->out->w + px;
                    if (!r->depth_off && z >= r->zbuf[idx])
                        continue;
                    for (k = 0; k < 3; k++)
                        r->out->rgb[(size_t)idx * 3 + k] =
                            (unsigned char)clampd(
                                tri[a]->light[k] +
                                    (tri[b]->light[k] -
                                     tri[a]->light[k]) * t,
                                0, 255);
                    if (!r->depth_off)
                        r->zbuf[idx] = (float)z;
                    r->idbuf[idx] = id;
                }
                if (r->fill_mode == 1)
                    break;
            }
            continue;
        }
        minx = sx[0]; maxx = sx[0]; miny = sy[0]; maxy = sy[0];
        for (j = 1; j < 3; j++) {
            if (sx[j] < minx) minx = sx[j];
            if (sx[j] > maxx) maxx = sx[j];
            if (sy[j] < miny) miny = sy[j];
            if (sy[j] > maxy) maxy = sy[j];
        }
        x0 = (int)floor(minx); x1 = (int)ceil(maxx);
        y0 = (int)floor(miny); y1 = (int)ceil(maxy);
        if (x1 < 0 || y1 < 0 || x0 >= r->out->w ||
            y0 >= r->out->h) {
            r->stats->triangles_culled++;
            continue;
        }
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= r->out->w) x1 = r->out->w - 1;
        if (y1 >= r->out->h) y1 = r->out->h - 1;
        r->stats->triangles_drawn++;
        /* Mip lod (batch 68): log2 of the largest uv
         * footprint in texels per pixel, from the
         * screen-space uv gradients of this triangle
         * (per-triangle, ours; retail hardware is
         * per-pixel). */
        {
            double lod = 0;
            if (tex && tex->nmips > 0 &&
                (r->filter_mode == 4 ||
                 r->filter_mode == 6)) {
                double dudx = ((tri[1]->uv[0] -
                                tri[0]->uv[0]) *
                                   (sy[2] - sy[0]) -
                               (tri[2]->uv[0] -
                                tri[0]->uv[0]) *
                                   (sy[1] - sy[0])) / area;
                double dudy = ((tri[2]->uv[0] -
                                tri[0]->uv[0]) *
                                   (sx[1] - sx[0]) -
                               (tri[1]->uv[0] -
                                tri[0]->uv[0]) *
                                   (sx[2] - sx[0])) / area;
                double dvdx = ((tri[1]->uv[1] -
                                tri[0]->uv[1]) *
                                   (sy[2] - sy[0]) -
                               (tri[2]->uv[1] -
                                tri[0]->uv[1]) *
                                   (sy[1] - sy[0])) / area;
                double dvdy = ((tri[2]->uv[1] -
                                tri[0]->uv[1]) *
                                   (sx[1] - sx[0]) -
                               (tri[1]->uv[1] -
                                tri[0]->uv[1]) *
                                   (sx[2] - sx[0])) / area;
                double rho = fabs(dudx) * tex->w;
                if (fabs(dudy) * tex->w > rho)
                    rho = fabs(dudy) * tex->w;
                if (fabs(dvdx) * tex->h > rho)
                    rho = fabs(dvdx) * tex->h;
                if (fabs(dvdy) * tex->h > rho)
                    rho = fabs(dvdy) * tex->h;
                if (rho > 1)
                    lod = log(rho) / log(2.0);
            }
            r->tri_lod = lod;
        }
        for (y = y0; y <= y1; y++) {
            for (x = x0; x <= x1; x++) {
                double px = x + 0.5, py = y + 0.5;
                double w0 = ((sx[1] - px) * (sy[2] - py) -
                             (sx[2] - px) * (sy[1] - py)) / area;
                double w1 = ((sx[2] - px) * (sy[0] - py) -
                             (sx[0] - px) * (sy[2] - py)) / area;
                double w2 = 1 - w0 - w1;
                double z, u, v, light[3], fogf;
                int idx, k;
                unsigned char *pix;
                double src_col[3];
                if (w0 < 0 || w1 < 0 || w2 < 0)
                    continue;
                z = 1.0 / (w0 * iz[0] + w1 * iz[1] + w2 * iz[2]);
                idx = y * r->out->w + x;
                if (!r->depth_off && z >= r->zbuf[idx])
                    continue;
                u = (w0 * tri[0]->uv[0] * iz[0] +
                     w1 * tri[1]->uv[0] * iz[1] +
                     w2 * tri[2]->uv[0] * iz[2]) * z;
                v = (w0 * tri[0]->uv[1] * iz[0] +
                     w1 * tri[1]->uv[1] * iz[1] +
                     w2 * tri[2]->uv[1] * iz[2]) * z;
                for (k = 0; k < 3; k++)
                    light[k] = r->shade_mode == 1
                        ? tri[0]->light[k]
                        : (w0 * tri[0]->light[k] * iz[0] +
                           w1 * tri[1]->light[k] * iz[1] +
                           w2 * tri[2]->light[k] * iz[2]) * z;
                pix = r->out->rgb + (size_t)idx * 3;
                if (tex) {
                    double tcol[3];
                    if (!sample_tex(r, tex, u, v, r->tri_lod,
                                    key_black, tcol))
                        continue;
                    /* Gain of 2 (MODULATE2X-style, inference):
                     * authored ambiance+direct sums below 255
                     * and terrain textures average ~90, so a
                     * plain /255 modulation renders far darker
                     * than the authored values suggest. */
                    for (k = 0; k < 3; k++)
                        src_col[k] = clampd(
                            tcol[k] * light[k] / 128.0, 0, 255);
                } else {
                    for (k = 0; k < 3; k++)
                        src_col[k] = clampd(light[k], 0, 255);
                }
                fogf = (w0 * fogv[0] * iz[0] +
                        w1 * fogv[1] * iz[1] +
                        w2 * fogv[2] * iz[2]) *
                       z;
                if (fogf > 0)
                    for (k = 0; k < 3; k++)
                        src_col[k] = clampd(
                            src_col[k] * (1 - fogf) +
                                r->fog_rgb[k] * fogf,
                            0, 255);
                if (r->blend_mode == 1 && r->alpha_stipple) {
                    /* Alpha stipple (batch 58): retail
                     * checkerboard patterns 0x55555555 /
                     * 0xaaaaaaaa (states 0x40..0x5e) when
                     * the device cannot blend; discard
                     * alternate pixels, opaque write. */
                    if ((x + y) & 1)
                        continue;
                    for (k = 0; k < 3; k++)
                        pix[k] = (unsigned char)src_col[k];
                    if (!r->depth_off)
                        r->zbuf[idx] = (float)z;
                    r->idbuf[idx] = id;
                    continue;
                }
                if (r->blend_mode == 1) {
                    /* Alpha blend; no z write so later
                     * transparent passes layer correctly. */
                    double a = clampd(r->blend_alpha, 0, 1);
                    if (r->blend_tex_alpha && tex) {
                        int tx = (int)(u * tex->w) % tex->w;
                        int ty = (int)((1 - v) * tex->h) %
                                 tex->h;
                        const unsigned char *t;
                        if (tx < 0) tx += tex->w;
                        if (ty < 0) ty += tex->h;
                        t = tex->rgb +
                            ((size_t)ty * tex->w + tx) * 3;
                        if (r->blend_tex_alpha == 2) {
                            /* Retail alpha mode 1
                             * (convert 0x0046f000 arm,
                             * batch 50): alpha =
                             * trunc(|rgb| * 0.8) clamp
                             * 255; black texel -> 0.
                             * RGB brightening in that
                             * arm is device-caps
                             * dependent, not applied. */
                            double len = sqrt(
                                (double)t[0] * t[0] +
                                (double)t[1] * t[1] +
                                (double)t[2] * t[2]);
                            double ta = len * 0.8 / 255.0;
                            a *= ta > 1 ? 1 : ta;
                        } else
                            a *= (t[0] + t[1] + t[2]) /
                                 765.0;
                    }
                    unsigned char *dst = r->out->rgb +
                                         (size_t)idx * 3;
                    for (k = 0; k < 3; k++)
                        dst[k] = (unsigned char)clampd(
                            src_col[k] * a + dst[k] * (1 - a),
                            0, 255);
                    /* Stats only: cloud (id 4) over sky
                     * (id 0) counts as both (id 12). */
                    if (id == 4 && !r->idbuf[idx])
                        r->idbuf[idx] = 12;
                    else if (id)
                        r->idbuf[idx] = id;
                    continue;
                }
                if (r->blend_mode == 2) {
                    double a = clampd(r->blend_alpha, 0, 1);
                    unsigned char *dst = r->out->rgb +
                                         (size_t)idx * 3;
                    for (k = 0; k < 3; k++)
                        dst[k] = (unsigned char)clampd(
                            dst[k] + src_col[k] * a, 0, 255);
                    if (id)
                        r->idbuf[idx] = id;
                    continue;
                }
                for (k = 0; k < 3; k++)
                    pix[k] = (unsigned char)src_col[k];
                if (!r->depth_off)
                    r->zbuf[idx] = (float)z;
                r->idbuf[idx] = id;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Scene */

/* Sky gradient colour at a ray elevation (sin of elevation,
 * -1..1).  The 8 authored stops run zenith to below horizon
 * with the brightest near the middle (Africa stop 4), so the
 * mapping pos = (1 - sin) / 2 * (n-1) puts the horizon at the
 * middle stops.  Retail's flat-sky mesh vertex colours are
 * these stops (0x0042ce60 stores them as float triples); the
 * exact ring elevations are inference. */
static void sky_gradient(const RenderEnv *env, double sin_elev,
                         double rgb[3])
{
    int i;
    rgb[0] = 0; rgb[1] = 20; rgb[2] = 45;
    if (env->nsky_rgb > 0) {
        double pos = (1.0 - clampd(sin_elev, -1, 1)) * 0.5 *
                     (env->nsky_rgb - 1);
        int s = (int)pos;
        double f = pos - s;
        if (s >= env->nsky_rgb - 1) {
            s = env->nsky_rgb - 2;
            f = 1;
        }
        if (s < 0) { s = 0; f = 0; }
        if (env->nsky_rgb == 1) {
            s = 0; f = 0;
        }
        for (i = 0; i < 3; i++) {
            double a = env->sky_rgb[s][i];
            double b = env->nsky_rgb > 1 ? env->sky_rgb[s + 1][i]
                                         : a;
            rgb[i] = a * (1 - f) + b * f;
        }
    }
}

/* Flat-sky backdrop mesh (batch 62): retail builds a
 * 16-vertex / 14-face strip (builder 0x0040ece0, material
 * 7) from a .data table at 0x004b1278 — 8 left/right row
 * pairs (x, authored y, z): x +-140000 (rows 4-5
 * +-200000), y -13000 x4, -6500, 0, 0, +1000, z -10000,
 * 64312, 128624, 192936, 257248, 257248, 80000, 18000.
 * The sky handler (0x0048a430) writes the 8 authored RGB
 * stops into the row vertex colours; draw 0x0040eef0
 * yaw-locks the mesh to the camera heading (basis from
 * the horizontal forward), sets vertex y = table y -
 * camera y, and submits with depth test/write off and
 * fog off in the sky pass (far 258047).  So the gradient
 * is an arc: stop 0 behind/above, brightest stop 4 at
 * ~1.5 degrees elevation, last stop below the horizon.
 * Render-space height offset is -table_y. */
static const double sky_backdrop_rows[8][3] = {
    { 140000, -13000, -10000 }, { 140000, -13000, 64312 },
    { 140000, -13000, 128624 }, { 140000, -13000, 192936 },
    { 200000,  -6500, 257248 }, { 200000,      0, 257248 },
    { 140000,      0,  80000 }, { 140000,   1000,  18000 }
};

static void draw_sky_background(Raster *r, const RenderEnv *env,
                                TexCache *cache)
{
    int x, y, i;
    if (env->sky_flat && env->nsky_rgb > 0) {
        double fl = sqrt(r->fwd[0] * r->fwd[0] +
                         r->fwd[2] * r->fwd[2]);
        double fh[2] = { 0, 1 }, rh[2] = { 1, 0 };
        RVertex v[16];
        int row, side, tri;
        if (fl > 1e-9) {
            fh[0] = r->fwd[0] / fl;
            fh[1] = r->fwd[2] / fl;
            rh[0] = fh[1];
            rh[1] = -fh[0];
        }
        for (row = 0; row < 8; row++) {
            int stop = row < env->nsky_rgb
                ? row : env->nsky_rgb - 1;
            for (side = 0; side < 2; side++) {
                double world[3];
                double sx = side ? sky_backdrop_rows[row][0]
                                 : -sky_backdrop_rows[row][0];
                world[0] = r->cam[0] + rh[0] * sx +
                           fh[0] * sky_backdrop_rows[row][2];
                world[1] = r->cam[1] - sky_backdrop_rows[row][1];
                world[2] = r->cam[2] + rh[1] * sx +
                           fh[1] * sky_backdrop_rows[row][2];
                to_view(r, world, v[row * 2 + side].view);
                v[row * 2 + side].uv[0] = side;
                v[row * 2 + side].uv[1] = row / 7.0;
                for (i = 0; i < 3; i++)
                    v[row * 2 + side].light[i] =
                        env->sky_rgb[stop][i];
            }
        }
        /* Clear black first: the strip does not cover
         * straight up/down.  Retail viewport Clear
         * (0x004233d0) takes no colour and no
         * SetBackground call exists in the binary, so
         * the background material is the default black
         * (batch 63; replaces stop-0 inference). */
        memset(r->out->rgb, 0,
               (size_t)r->out->w * (size_t)r->out->h * 3);
        r->fog_enabled = 0;
        r->far_plane = 258047;
        r->depth_off = 1;
        r->cull_backface = 0;
        for (tri = 0; tri < 7; tri++) {
            RVertex tv[3];
            int a = tri * 2;
            tv[0] = v[a]; tv[1] = v[a + 1]; tv[2] = v[a + 2];
            draw_triangle(r, tv, NULL, 0, 0);
            tv[0] = v[a + 1]; tv[1] = v[a + 3]; tv[2] = v[a + 2];
            draw_triangle(r, tv, NULL, 0, 0);
        }
        r->depth_off = 0;
        r->fog_enabled = r->opt_fog;
        r->far_plane = r->draw_distance;
        return;
    }
    if (env->nsky_rgb == 0 && env->sky_texture) {
        /* Model sky (batch 62): sky load 0x0042ce60 reads
         * "radius wseg hseg u v" (moon 17000 12 12 8 5)
         * and creates a hemisphere object (generator
         * 0x004484f0 via 0x00420e50) textured with the
         * canopy, positioned at the camera each frame
         * (scene draw 0x0040fe40), fog off, depth off.
         * u/v step roles are inference.  Below-horizon
         * pixels keep the black clear (batch 63). */
        const RenderImage *canopy =
            tex_get(cache, env->sky_texture);
        int wseg = env->has_sky_model && env->sky_model[1] > 2
            ? (int)env->sky_model[1] : 12;
        int hseg = env->has_sky_model && env->sky_model[2] > 1
            ? (int)env->sky_model[2] : 12;
        double radius = env->has_sky_model &&
                        env->sky_model[0] > 0
            ? env->sky_model[0] : 17000;
        int vcap = (wseg + 1) * hseg + 2;
        int icap = wseg * hseg * 6 + 6;
        RenderMeshVert *mv = malloc((size_t)vcap * sizeof *mv);
        unsigned short *idx =
            malloc((size_t)icap * sizeof *idx);
        memset(r->out->rgb, 0,
               (size_t)r->out->w * (size_t)r->out->h * 3);
        if (canopy && mv && idx) {
            int nv, ntris = 0, vi, fi;
            RVertex *verts =
                malloc((size_t)vcap * sizeof *verts);
            nv = render_hemisphere(
                wseg, hseg, (float)radius,
                env->has_sky_model ? (float)env->sky_model[3]
                                   : 1.0f,
                env->has_sky_model ? (float)env->sky_model[4]
                                   : 1.0f,
                mv, idx, &ntris);
            if (verts) {
                for (vi = 0; vi < nv; vi++) {
                    double world[3];
                    world[0] = r->cam[0] + mv[vi].pos[0];
                    world[1] = r->cam[1] - mv[vi].pos[1];
                    world[2] = r->cam[2] + mv[vi].pos[2];
                    to_view(r, world, verts[vi].view);
                    verts[vi].uv[0] = mv[vi].uv[0];
                    verts[vi].uv[1] = mv[vi].uv[1];
                    verts[vi].light[0] = verts[vi].light[1] =
                        verts[vi].light[2] = 128;
                }
                r->fog_enabled = 0;
                r->far_plane = 258047;
                r->depth_off = 1;
                r->cull_backface = 0;
                for (fi = 0; fi < ntris; fi++) {
                    RVertex tv[3];
                    tv[0] = verts[idx[fi * 3]];
                    tv[1] = verts[idx[fi * 3 + 1]];
                    tv[2] = verts[idx[fi * 3 + 2]];
                    draw_triangle(r, tv, canopy, 0, 0);
                }
                r->depth_off = 0;
                r->fog_enabled = r->opt_fog;
                r->far_plane = r->draw_distance;
                free(verts);
            }
        }
        free(mv);
        free(idx);
        return;
    }
    for (y = 0; y < r->out->h; y++) {
        double k = (r->out->h * 0.5 - (y + 0.5)) / r->focal;
        double dy = r->fwd[1] + r->upv[1] * k;
        double len = sqrt(1.0 + k * k);
        double rgb[3];
        sky_gradient(env, dy / len, rgb);
        for (x = 0; x < r->out->w; x++) {
            unsigned char *pix =
                r->out->rgb + ((size_t)y * r->out->w + x) * 3;
            for (i = 0; i < 3; i++)
                pix[i] = (unsigned char)clampd(rgb[i], 0, 255);
        }
    }
}

/* Flat-sky cloud layer (batch 62): the sky object is a
 * plane grid (generator 0x00447e30 via 0x00420f10:
 * n=11, step 40000, uv scale 0.5, so uv = pos/80000 and
 * the texture repeats every 80000 units) at the authored
 * cloud level, origin snapped to the 80000 grid
 * (pos - ((pos+80000) mod 80000), scene draw 0x0040fe40),
 * drawn late — after objects/sprites/flare — with alpha
 * blending, depth test on, far 150000.  Vertex colour is
 * grey with alpha 0x40 below the layer (grey transitions
 * 0 -> 64 over a sky change, batch 63) and 0x30 above
 * it; texture alpha mode 1 = |rgb| * 0.8 (batch 63).
 * Blend is SRCALPHA/INVSRCALPHA (states 0x13=5, 0x14=6,
 * 0x1b=1 in the alpha preset 0x00413e40). */
static void draw_cloud_plane(Raster *r, const RenderEnv *env,
                             TexCache *cache)
{
    const RenderImage *tex;
    double height, grey, alpha;
    double origin[2];
    int gx, gz, corner;
    if (!env->sky_flat || !env->sky_texture ||
        !env->has_cloud_level)
        return;
    tex = tex_get(cache, env->sky_texture);
    if (!tex)
        return;
    height = -env->cloud_level;
    if (r->cam[1] < height) {
        grey = env->has_cloud_grey
            ? clampd(env->cloud_grey, 0, 255) : 64;
        alpha = 0x40 / 255.0;
    } else {
        grey = 0x30;
        alpha = 0x30 / 255.0;
    }
    origin[0] = r->cam[0] -
        (double)(((long long)(r->cam[0] + 80000) % 80000 +
                  80000) % 80000);
    origin[1] = r->cam[2] -
        (double)(((long long)(r->cam[2] + 80000) % 80000 +
                  80000) % 80000);
    r->far_plane = 150000;
    r->cull_backface = 0;
    r->blend_mode = 1;
    r->blend_alpha = alpha;
    r->blend_tex_alpha = 2;
    for (gz = 0; gz < 10; gz++)
        for (gx = 0; gx < 10; gx++) {
            RVertex v[4];
            int tri;
            for (corner = 0; corner < 4; corner++) {
                double world[3];
                world[0] = origin[0] +
                    (gx + (corner & 1) - 5) * 40000.0;
                world[1] = height;
                world[2] = origin[1] +
                    (gz + (corner >> 1) - 5) * 40000.0;
                to_view(r, world, v[corner].view);
                v[corner].uv[0] = world[0] / 80000.0;
                v[corner].uv[1] = world[2] / 80000.0;
                v[corner].light[0] = v[corner].light[1] =
                    v[corner].light[2] = grey * 128.0 / 255.0;
            }
            for (tri = 0; tri < 2; tri++) {
                RVertex tv[3];
                tv[0] = v[0];
                tv[1] = v[tri ? 3 : 1];
                tv[2] = v[tri ? 2 : 3];
                draw_triangle(r, tv, tex, 0, 4);
            }
        }
    r->blend_mode = 0;
    r->blend_alpha = 1;
    r->blend_tex_alpha = 0;
    r->far_plane = r->draw_distance;
}

int render_cloud_overlay_value(double cam_x, double cam_z,
                               double dist)
{
    /* x87 fistp rounding (round-to-nearest-even) via
     * nearbyint under the default rounding mode. */
    long t = (long)nearbyint(
        (fabs(cam_x) + fabs(cam_z)) * 0.005) & 0x1f;
    int base;
    if (t > 15)
        t = 32 - t;
    base = (int)((600.0 - dist) * 140.0 * (1.0 / 600.0));
    return base + (int)t;
}

/* Near-cloud white overlay (batch 63, scene draw
 * 0x0040fe40 after the cloud plane): flat sky with a
 * negative cloud level and the camera within 500 units
 * of the layer queues a full-screen quad coloured
 * v|v<<8|v<<16|v<<24 (grey = alpha = v), alpha-blended
 * SRCALPHA/INVSRCALPHA.  Split-screen x-range arm
 * unmodelled (no split-screen renderer). */
static void draw_cloud_overlay(Raster *r, const RenderEnv *env)
{
    double dist, a;
    int v, px;
    if (!env->sky_flat || !env->has_cloud_level ||
        env->cloud_level >= 0)
        return;
    dist = fabs(r->cam[1] + env->cloud_level);
    if (dist >= 500)
        return;
    v = render_cloud_overlay_value(r->cam[0], r->cam[2],
                                   dist);
    a = v / 255.0;
    for (px = 0; px < r->out->w * r->out->h; px++) {
        unsigned char *pix = r->out->rgb + (size_t)px * 3;
        int k;
        for (k = 0; k < 3; k++)
            pix[k] = (unsigned char)clampd(
                v * a + pix[k] * (1 - a), 0, 255);
    }
}

/* Sun/moon image: retail places the sprite centre at
 * camera + normalised(light-from) * 19400 in the sky pass
 * (0x0040fe40, constant 19400 at 0x004ab350) and draws it
 * as a camera-facing quad (sprite draw 0x004170c0), fog
 * off, transparent black key, tinted by the authored
 * color.  Batch 62: sprite half-extent in pixels is
 * size * (512 / view z) — the projection scale from
 * 0x00412b00 — gated on 0 < z < 20000 and half > 2 px;
 * a world half-extent of sun_size at 19400 is the same
 * mapping (Africa size 1800 => ~47 px half-width). */
static void draw_sun(Raster *r, const RenderEnv *env,
                     TexCache *cache)
{
    const RenderImage *tex;
    double llen, centre[3], half;
    int corner, tri, i;
    RVertex v[4];
    if (!env->has_sun || !env->sun_texture)
        return;
    tex = tex_get(cache, env->sun_texture);
    if (!tex)
        return;
    llen = sqrt(r->light_dir[0] * r->light_dir[0] +
                r->light_dir[1] * r->light_dir[1] +
                r->light_dir[2] * r->light_dir[2]);
    if (llen < 1e-9)
        return;
    for (i = 0; i < 3; i++)
        centre[i] = r->cam[i] + r->light_dir[i] / llen * 19400.0;
    {
        double cview[3];
        to_view(r, centre, cview);
        if (!(cview[2] > 0 && cview[2] < 20000))
            return;
        if (env->sun_size * 512.0 / cview[2] <= 2)
            return;
    }
    half = env->sun_size;
    for (corner = 0; corner < 4; corner++) {
        double world[3];
        double sx = (corner & 1) ? half : -half;
        double sy = (corner >> 1) ? half : -half;
        for (i = 0; i < 3; i++)
            world[i] = centre[i] + r->right[i] * sx +
                       r->upv[i] * sy;
        to_view(r, world, v[corner].view);
        v[corner].uv[0] = (corner & 1) ? 1 : 0;
        v[corner].uv[1] = (corner >> 1) ? 1 : 0;
        for (i = 0; i < 3; i++)
            v[corner].light[i] = env->sun_color[i] * 128.0 / 255.0;
    }
    r->fog_enabled = 0;
    r->far_plane = 258047; /* sky pass far (0x0040fe40) */
    for (tri = 0; tri < 2; tri++) {
        RVertex tv[3];
        tv[0] = v[0];
        tv[1] = v[tri ? 3 : 1];
        tv[2] = v[tri ? 2 : 3];
        draw_triangle(r, tv, tex, 1, 5);
    }
    r->fog_enabled = r->opt_fog;
    r->far_plane = r->draw_distance;
}

/* Terrain front-ends (batch 24, retail 0x00411580 low /
 * 0x004118a0 high detail): both submit one 2800-unit land
 * tile through the generic model path with bounding
 * radius 4200.  High detail is a 5x5 vertex grid (every
 * 700-unit height sample, 32 triangles); low detail is
 * the 4 tile corners only (2 triangles).  There is no
 * per-tile distance LOD: detail is one global switch,
 * high unless the video toggle is off AND the
 * cutscene/controls lock is held (caller 0x0040fe40).
 * Triangle diagonal is b-d in both modes.
 * Tile word: bits 0-3 land texture index (builder
 * 0x0042cb10 errors past 8 textures), bits 4-5 / 6-7
 * select half-texture UV windows (quarter offsets,
 * wrapping past 1.0; source table 0x004b8ec0), bits
 * 8-11 orientation (bit8 tu flip, bit9 tv flip, then
 * bits 10-11 quarter-turns), bit 12 skip, bit 13 water
 * (draw_water).  Level index 2 insets every window
 * bound by 1/512 (reason unknown).  Per-tile culling
 * is the submitter's sphere test: far when centre
 * depth - 4200 > 20500, plus projected-centre screen
 * test.  Vertex normals come from the precomputed
 * table built by retail 0x0042de60 (batch 37,
 * src/terrain.c); the y component is negated into our
 * orientation space, matching the old gradient shape.
 * Without a table the normalised gradient is kept. */
static void draw_terrain(Raster *r, Vm *vm, TexCache *cache,
                         const RenderEnv *env)
{
    static const double win_src[8] = {
        1.0 / 512, 0.25, 0.5, 0.75,
        511.0 / 512, 1.25, 1.5, 1.75
    };
    const VmTerrain *t = &vm->terrain;
    int tx, tz, step, n;
    int high = !(r->opt_detail < 0 && vm->controls_locked);
    if (!t->loaded)
        return;
    step = high ? 1 : 4;
    n = 4 / step;               /* cells per tile edge */
    r->stats->terrain_detail_high = high;
    for (tz = 0; tz < 128; tz++) {
        for (tx = 0; tx < 128; tx++) {
            double cxw = tx * 2800.0 - t->offset + 1400;
            double czw = tz * 2800.0 - t->offset + 1400;
            double centre[3], cview[3];
            const RenderImage *tex = NULL;
            unsigned tile = 0, orient = 0;
            double lo_u = 0, hi_u = 0.5, lo_v = 0, hi_v = 0.5;
            RVertex v[25];
            int gx, gz;
            if (t->tiles) {
                tile = t->tiles[tx * 128 + tz];
                if (tile & 0x1000) {
                    r->stats->terrain_cells_skipped++;
                    continue;
                }
                {
                    int wi_u = (tile >> 4) & 3;
                    int wi_v = (tile >> 6) & 3;
                    double inset = env->level_index == 2
                                       ? 1.0 / 512 : 0;
                    lo_u = win_src[wi_u] + inset;
                    hi_u = win_src[wi_u + 2] - inset;
                    lo_v = win_src[wi_v] + inset;
                    hi_v = win_src[wi_v + 2] - inset;
                    if (wi_u || wi_v)
                        r->stats->terrain_flip_cells++;
                }
                orient = (tile >> 8) & 0xf;
                if (env->nland_textures > 0) {
                    int ti = (int)(tile & 0xf);
                    if (ti < env->nland_textures)
                        tex = tex_get(cache,
                                      env->land_texture[ti]);
                }
            }
            /* Sphere cull, radius 4200 at tile centre
             * (submitter 0x00411c30).  Centre height is
             * the tile-centre sample (inference: retail
             * centre-depth field identity unread). */
            centre[0] = cxw;
            centre[1] = -t->heights[(tx * 4 + 2) * 513 +
                                    tz * 4 + 2];
            centre[2] = czw;
            to_view(r, centre, cview);
            if (cview[2] - 4200 > r->draw_distance ||
                (cview[2] < 1 &&
                 cview[0] * cview[0] + cview[1] * cview[1] +
                         cview[2] * cview[2] >
                     4200.0 * 4200.0)) {
                r->stats->triangles_culled += 2 * n * n;
                continue;
            }
            if (cview[2] >= 1) {
                double rad = 4200.0 * r->focal / cview[2];
                double sx = r->out->w * 0.5 +
                            cview[0] / cview[2] * r->focal;
                double sy = r->out->h * 0.5 -
                            cview[1] / cview[2] * r->focal;
                if (sx + rad < 0 || sx - rad > r->out->w ||
                    sy + rad < 0 || sy - rad > r->out->h) {
                    r->stats->triangles_culled += 2 * n * n;
                    continue;
                }
            }
            r->stats->terrain_tiles_drawn++;
            for (gz = 0; gz <= n; gz++) {
                for (gx = 0; gx <= n; gx++) {
                    int cx = tx * 4 + gx * step;
                    int cz = tz * 4 + gz * step;
                    double world[3], normal[3];
                    double hl = t->heights[(cx > 0 ? cx - 1
                                                   : cx) *
                                               513 + cz];
                    double hr = t->heights[(cx < 512 ? cx + 1
                                                     : cx) *
                                               513 + cz];
                    double hd = t->heights[cx * 513 +
                                           (cz > 0 ? cz - 1
                                                   : cz)];
                    double hu = t->heights[cx * 513 +
                                           (cz < 512 ? cz + 1
                                                     : cz)];
                    RVertex *vert = &v[gz * (n + 1) + gx];
                    world[0] = cx * 700.0 - t->offset;
                    world[1] = -t->heights[cx * 513 + cz];
                    world[2] = cz * 700.0 - t->offset;
                    if (t->normals) {
                        const float *tn =
                            &t->normals[(cx * 513 + cz) * 3];
                        normal[0] = tn[0];
                        normal[1] = -tn[1];
                        normal[2] = tn[2];
                    } else {
                        normal[0] = (hl - hr) / 1400.0;
                        normal[1] = 1;
                        normal[2] = (hd - hu) / 1400.0;
                    }
                    {
                        double nl = sqrt(normal[0] * normal[0] +
                                         normal[1] * normal[1] +
                                         normal[2] * normal[2]);
                        if (nl > 0) {
                            normal[0] /= nl;
                            normal[1] /= nl;
                            normal[2] /= nl;
                        }
                    }
                    to_view(r, world, vert->view);
                    vert->uv[0] = lo_u + (hi_u - lo_u) *
                                             gx / n;
                    vert->uv[1] = lo_v + (hi_v - lo_v) *
                                             gz / n;
                    light_vertex(r, world, normal,
                                 vert->light, 0);
                }
            }
            if (orient) {
                /* bit8 tu flip, bit9 tv flip, then
                 * bits 10-11 quarter-turns (builder
                 * 0x0042cb10 order).  Rotation is in
                 * window space about the window centre
                 * (mapping inference). */
                int rot = (orient >> 2) & 3;
                int i;
                for (i = 0; i < (n + 1) * (n + 1); i++) {
                    double u = v[i].uv[0];
                    double w = v[i].uv[1];
                    int k;
                    if (orient & 1)
                        u = lo_u + hi_u - u;
                    if (orient & 2)
                        w = lo_v + hi_v - w;
                    for (k = 0; k < rot; k++) {
                        double du = u - (lo_u + hi_u) / 2;
                        double dw = w - (lo_v + hi_v) / 2;
                        u = (lo_u + hi_u) / 2 + dw;
                        w = (lo_v + hi_v) / 2 - du;
                    }
                    v[i].uv[0] = u;
                    v[i].uv[1] = w;
                }
            }
            for (gz = 0; gz < n; gz++) {
                for (gx = 0; gx < n; gx++) {
                    int a = gz * (n + 1) + gx;
                    int b = a + 1, d = a + n + 1, e = d + 1;
                    RVertex tv[3];
                    /* Diagonal b-d, as retail. */
                    tv[0] = v[a]; tv[1] = v[b]; tv[2] = v[d];
                    draw_triangle(r, tv, tex, 0, 1);
                    tv[0] = v[b]; tv[1] = v[d]; tv[2] = v[e];
                    draw_triangle(r, tv, tex, 0, 1);
                }
            }
        }
    }
}

/* Draw one type's model at a world transform, then its
 * child/sibling types recursively (batch 9).  Child types
 * are authored in the .odl hierarchy with a position offset
 * in parent model space and optional forward/up; retail
 * bounds recursion (0x00446b40) walks the same tree, and
 * the scene draw submits each sub-object's mesh.  Turret
 * aiming of child types (gun hierarchy) is not modelled:
 * children ride the parent transform rigidly, a named
 * deviation (docs/PLAYER.md). */
static void draw_billboard(Raster *r, const RenderImage *tex,
                           const double pos[3], double size,
                           double u0, double v0,
                           double uw, double vh,
                           unsigned colour, int blend,
                           double rot, unsigned char id);

/* Polyline beam quad (batch 69): draw-list class
 * 0xc000 (handler 0x00406580) submits through beam
 * 0x0041a4b0 from scene draw 0x0040fe40.  Retail beam:
 * endpoints pos +- axis * def[3] (axis = object basis
 * row at +0x30, def = type extra record), minimum
 * projected length 0.6 * def[2] * rhw, half-width
 * def[2] * rhw at each end, alpha-blend preset.
 * Record mapping: def[3] is the third authored number;
 * def[2] is a record slot the handler never writes, so
 * the first authored number is taken as width
 * (inference).  Not in shipped data. */
static void draw_polyline(Raster *r, TexCache *cache,
                          const VmType *type,
                          const double pos[3],
                          const double forward[3])
{
    const RenderImage *tex = type->texture
        ? tex_get(cache, type->texture) : NULL;
    double half = type->polyline_point[2];
    double width = type->polyline_point[0];
    double scr[2][3];
    RVertex quad[4];
    int c, k;
    if (half == 0)
        half = 100;
    if (width == 0)
        width = 10;
    for (c = 0; c < 2; c++) {
        double world[3], render[3], view[3];
        double s = c ? half : -half;
        for (k = 0; k < 3; k++)
            world[k] = pos[k] + forward[k] * s;
        render[0] = world[0];
        render[1] = -world[1];
        render[2] = world[2];
        to_view(r, render, view);
        if (view[2] < r->near_plane)
            return; /* retail near clip flag 0x10 arm */
        scr[c][0] = r->out->w * 0.5 +
                    view[0] / view[2] * r->focal;
        scr[c][1] = r->out->h * 0.5 -
                    view[1] / view[2] * r->focal;
        scr[c][2] = view[2];
    }
    {
        float axis[4];
        render_beam_axis((float)scr[0][0], (float)scr[0][1],
                         (float)scr[1][0], (float)scr[1][1],
                         (float)width,
                         (float)(1.0 / scr[0][2]), axis);
        scr[0][0] = axis[0];
        scr[0][1] = axis[1];
        scr[1][0] = axis[2];
        scr[1][1] = axis[3];
    }
    r->blend_mode = 1;
    r->blend_alpha = 0.5;
    for (c = 0; c < 2; c++) {
        int other = c ? 0 : 1;
        float off[2];
        unsigned col = type->polyline_colour[c];
        render_ribbon_offset(
            (float)(scr[other][0] - scr[c][0]),
            (float)(scr[other][1] - scr[c][1]),
            (float)width, (float)(1.0 / scr[c][2]), off);
        for (k = 0; k < 2; k++) {
            RVertex *v = &quad[c * 2 + k];
            double sx = scr[c][0] + (k ? off[0] : -off[0]);
            double sy = scr[c][1] + (k ? off[1] : -off[1]);
            v->view[0] = (sx - r->out->w * 0.5) *
                         scr[c][2] / r->focal;
            v->view[1] = -(sy - r->out->h * 0.5) *
                         scr[c][2] / r->focal;
            v->view[2] = scr[c][2];
            v->uv[0] = c;
            v->uv[1] = k;
            v->light[0] = (col >> 16) & 0xff;
            v->light[1] = (col >> 8) & 0xff;
            v->light[2] = col & 0xff;
        }
    }
    {
        RVertex tv[3];
        tv[0] = quad[0]; tv[1] = quad[1]; tv[2] = quad[3];
        draw_triangle(r, tv, tex, 1, 3);
        tv[0] = quad[0]; tv[1] = quad[3]; tv[2] = quad[2];
        draw_triangle(r, tv, tex, 1, 3);
    }
    r->blend_mode = 0;
    r->blend_alpha = 1;
}

static void draw_type_model(Raster *r, TexCache *cache,
                            Vm *vm, const VmObject *owner,
                            const VmType *type,
                            const double pos[3],
                            const double forward[3],
                            const double up[3], int depth)
{
    const VmType *child;
    VmObject frame;
    int i;
    if (depth > 16)
        return;
    memset(&frame, 0, sizeof frame);
    for (i = 0; i < 3; i++) {
        frame.pos[i] = pos[i];
        frame.forward[i] = forward[i];
        frame.up[i] = up[i];
    }
    if (type->n_anim_models > 0 && owner && vm && vm->types) {
        /* animatemodel (0x00406150): cycle the named model
         * types (tank tracks).  Retail consumer unread;
         * distance-based cycling at 32 units/frame is
         * labelled inference. */
        long idx = (long)(owner->distance_travelled / 32.0);
        const VmType *mt = vm_types_find(
            vm->types,
            type->anim_models[((idx % type->n_anim_models) +
                               type->n_anim_models) %
                              type->n_anim_models]);
        if (mt && mt != type && mt->has_model) {
            draw_type_model(r, cache, vm, NULL, mt, pos,
                            forward, up, depth + 1);
            /* children/sprite of the base type still draw
             * below via the child loop; skip base model */
            goto draw_children;
        }
    }
    if (type->has_model) {
        const IanModel *m = &type->model;
        const RenderImage *tex = NULL;
        RVertex *verts;
        int f;
        if (type->texture)
            tex = tex_get(cache, type->texture);
        verts = malloc((size_t)(m->nverts ? m->nverts : 1) *
                       sizeof(RVertex));
        if (verts) {
            for (i = 0; i < m->nverts; i++) {
                double world[3], render[3], normal[3], nworld[3];
                double zero[3] = { 0, 0, 0 }, origin[3];
                double lpos[3], lnorm[3];
                int axis;
                /* Geometry mirror (retail 0x0041f9f0, batch
                 * 49): flipx/flipy/flipz negate the model
                 * vertex and normal components at load;
                 * applied here per vertex, same result.
                 * Replaces the batch-20 uv-mirror inference. */
                for (axis = 0; axis < 3; axis++) {
                    lpos[axis] = m->verts[i].pos[axis];
                    lnorm[axis] = m->verts[i].normal[axis];
                }
                if (type->draw_flags & VM_DRAW_FLIPX) {
                    lpos[0] = -lpos[0]; lnorm[0] = -lnorm[0];
                }
                if (type->draw_flags & VM_DRAW_FLIPY) {
                    lpos[1] = -lpos[1]; lnorm[1] = -lnorm[1];
                }
                if (type->draw_flags & VM_DRAW_FLIPZ) {
                    lpos[2] = -lpos[2]; lnorm[2] = -lnorm[2];
                }
                vm_object_local_to_world(&frame, lpos, world);
                render[0] = world[0];
                render[1] = -world[1];
                render[2] = world[2];
                to_view(r, render, verts[i].view);
                vm_object_local_to_world(&frame, zero, origin);
                vm_object_local_to_world(&frame, lnorm,
                                         nworld);
                normal[0] = nworld[0] - origin[0];
                normal[1] = -(nworld[1] - origin[1]);
                normal[2] = nworld[2] - origin[2];
                verts[i].uv[0] = m->verts[i].uv[0];
                verts[i].uv[1] = m->verts[i].uv[1];
                light_vertex(r, render, normal,
                             verts[i].light, 1);
                if (type->draw_flags & VM_DRAW_REFLECTIVE) {
                    /* Reflective uv (caller 0x0041ad20
                     * bit2): uv = n_view * 0.5 - (-0.5)
                     * on both axes (constants
                     * 0x004ab738 = 0.5, 0x004ab73c =
                     * -0.5, read batch 58; the batch-20
                     * inference was exact).  Still lit,
                     * as in retail. */
                    double nv[2];
                    nv[0] = normal[0] * r->right[0] +
                            normal[1] * r->right[1] +
                            normal[2] * r->right[2];
                    nv[1] = normal[0] * r->upv[0] +
                            normal[1] * r->upv[1] +
                            normal[2] * r->upv[2];
                    verts[i].uv[0] = 0.5 * nv[0] + 0.5;
                    verts[i].uv[1] = 0.5 * nv[1] + 0.5;
                }
                if (!tex && ((owner && owner->has_colour) ||
                             type->has_colour)) {
                    /* set_color override (body+0xa4) wins
                     * over the type colour. */
                    const double *col =
                        owner && owner->has_colour
                            ? owner->colour
                            : type->colour;
                    int k;
                    for (k = 0; k < 3; k++)
                        verts[i].light[k] =
                            col[k] *
                            (0.35 + 0.65 * verts[i].light[k] /
                                        255.0);
                }
            }
            for (f = 0; f < m->nfaces; f++) {
                RVertex tv[3];
                int k, bad = 0;
                int mat = m->faces[f].material;
                int key_black;
                if (mat >= 0 && mat < 8)
                    r->stats->material_faces[mat]++;
                for (k = 0; k < 3; k++) {
                    int idx = m->faces[f].index[k];
                    if (idx < 0 || idx >= m->nverts)
                        bad = 1;
                    else
                        tv[k] = verts[idx];
                }
                if (bad)
                    continue;
                /* Face materials (batch 14 evidence): only
                 * bit2 is tested in the retail draw path --
                 * set means no backface cull (5/6/7 double-
                 * sided), clear means culled (1/3).  Bits
                 * 0/1 have no draw-path test found; the
                 * census correlations (bit1 smooth normals,
                 * bit2 transparent/foliage) are authoring
                 * conventions.  Black-key comes from the
                 * type texture flags, not the material. */
                if (type->draw_flags &
                    VM_DRAW_SELF_ILLUMINATING)
                    for (k = 0; k < 3; k++)
                        tv[k].light[0] = tv[k].light[1] =
                            tv[k].light[2] = 128;
                key_black = type->texture_transparent ||
                            (type->draw_flags &
                             VM_DRAW_ALPHAINV) != 0;
                r->cull_backface = !(mat & 4) &&
                    !(type->draw_flags & VM_DRAW_DOUBLE_SIDED);
                if (type->draw_flags & VM_DRAW_SEMI_TRANSPARENT) {
                    r->blend_mode = 1;
                    r->blend_alpha = 0.5;
                }
                draw_triangle(r, tv, tex, key_black, 2);
                r->blend_mode = 0;
                r->blend_alpha = 1;
                r->cull_backface = 0;
            }
            free(verts);
        }
    }
    if (type->has_sphere) {
        /* Procedural sphere/hemisphere via the evidenced
         * generators (batch 56 wiring): sphere
         * render_sphere_mesh (0x00447a30: hseg-1 rings,
         * poles, u clamp 0.9999999, v = ring/hseg),
         * hemisphere render_hemisphere (0x0044484f0:
         * pole at -rad, v = (row*repeat+0.4)/hseg),
         * replacing the batch-20 lat/long approximation
         * (which had no pole vertices and linear v).
         * Local verts are model space (y down) through
         * vm_object_local_to_world like .ian verts;
         * normals are the unnormalised position (retail),
         * direction-transformed.  Earth/earthcloud are
         * self-illuminating (unlit constant, value
         * inference as for models); shields
         * semi-transparent.  Repeat scales uv (sphere:
         * after generation; hemisphere: generator steps,
         * inference). */
        const RenderImage *tex = type->texture
            ? tex_get(cache, type->texture)
            : NULL;
        double sphere_rad = type->sphere_rad *
            (owner && owner->type == type &&
                     owner->operate_scale > 0
                 ? owner->operate_scale : 1.0);
        int wseg = type->sphere_w > 2 ? type->sphere_w : 9;
        int hseg = type->sphere_h > 1 ? type->sphere_h : 9;
        int vcap = (wseg + 1) * hseg + 2;
        int icap = wseg * hseg * 6 + 6;
        RVertex *verts = malloc((size_t)vcap * sizeof(RVertex));
        if (verts) {
            int nv = 0, ntris = 0, vi, fi;
            if (type->sphere_hemi) {
                RenderMeshVert *mv =
                    malloc((size_t)vcap * sizeof(RenderMeshVert));
                unsigned short *idx =
                    malloc((size_t)icap * sizeof(unsigned short));
                if (mv && idx) {
                    nv = render_hemisphere(
                        wseg, hseg, (float)sphere_rad,
                        (float)type->sphere_repeat[0],
                        (float)type->sphere_repeat[1],
                        mv, idx, &ntris);
                    for (vi = 0; vi < nv; vi++) {
                        double local[3], world[3], render[3];
                        double zero[3] = { 0, 0, 0 }, origin[3];
                        double nlocal[3], nworld[3], normal[3];
                        int k;
                        for (k = 0; k < 3; k++) {
                            local[k] = mv[vi].pos[k];
                            nlocal[k] = mv[vi].normal[k];
                        }
                        vm_object_local_to_world(&frame, local,
                                                 world);
                        render[0] = world[0];
                        render[1] = -world[1];
                        render[2] = world[2];
                        to_view(r, render, verts[vi].view);
                        vm_object_local_to_world(&frame, zero,
                                                 origin);
                        vm_object_local_to_world(&frame, nlocal,
                                                 nworld);
                        normal[0] = nworld[0] - origin[0];
                        normal[1] = -(nworld[1] - origin[1]);
                        normal[2] = nworld[2] - origin[2];
                        verts[vi].uv[0] = mv[vi].uv[0];
                        verts[vi].uv[1] = mv[vi].uv[1];
                        light_vertex(r, render, normal,
                                     verts[vi].light, 1);
                        if (type->draw_flags &
                            VM_DRAW_SELF_ILLUMINATING)
                            verts[vi].light[0] =
                                verts[vi].light[1] =
                                verts[vi].light[2] = 128;
                    }
                    if (type->draw_flags &
                        VM_DRAW_SEMI_TRANSPARENT) {
                        r->blend_mode = 1;
                        r->blend_alpha = 0.5;
                    }
                    r->cull_backface =
                        !(type->draw_flags &
                          VM_DRAW_DOUBLE_SIDED);
                    for (fi = 0; fi < ntris; fi++) {
                        RVertex tv[3];
                        int k, bad = 0;
                        for (k = 0; k < 3; k++) {
                            if (idx[fi * 3 + k] >= nv)
                                bad = 1;
                            else
                                tv[k] = verts[idx[fi * 3 + k]];
                        }
                        if (!bad)
                            draw_triangle(r, tv, tex,
                                          type->texture_transparent,
                                          2);
                    }
                    r->blend_mode = 0;
                    r->blend_alpha = 1;
                    r->cull_backface = 0;
                }
                free(mv);
                free(idx);
            } else {
                float *mv = malloc((size_t)vcap * 8 * sizeof(float));
                short *idx = malloc((size_t)icap * sizeof(short));
                if (mv && idx) {
                    nv = render_sphere_mesh(
                        wseg, hseg, (float)sphere_rad,
                        mv, vcap, idx, icap, &ntris);
                    for (vi = 0; vi < nv; vi++) {
                        const float *o = mv + vi * 8;
                        double local[3], world[3], render[3];
                        double zero[3] = { 0, 0, 0 }, origin[3];
                        double nlocal[3], nworld[3], normal[3];
                        int k;
                        for (k = 0; k < 3; k++) {
                            local[k] = o[k];
                            nlocal[k] = o[3 + k];
                        }
                        vm_object_local_to_world(&frame, local,
                                                 world);
                        render[0] = world[0];
                        render[1] = -world[1];
                        render[2] = world[2];
                        to_view(r, render, verts[vi].view);
                        vm_object_local_to_world(&frame, zero,
                                                 origin);
                        vm_object_local_to_world(&frame, nlocal,
                                                 nworld);
                        normal[0] = nworld[0] - origin[0];
                        normal[1] = -(nworld[1] - origin[1]);
                        normal[2] = nworld[2] - origin[2];
                        verts[vi].uv[0] =
                            o[6] * type->sphere_repeat[0] +
                            (type->name &&
                                     strcmp(type->name,
                                            "earth") == 0
                                 ? r->frame * 0.0015708 /
                                       6.283185307179586
                                 : 0);
                        verts[vi].uv[1] =
                            o[7] * type->sphere_repeat[1];
                        light_vertex(r, render, normal,
                                     verts[vi].light, 1);
                        if (type->draw_flags &
                            VM_DRAW_SELF_ILLUMINATING)
                            verts[vi].light[0] =
                                verts[vi].light[1] =
                                verts[vi].light[2] = 128;
                    }
                    if (type->draw_flags &
                        VM_DRAW_SEMI_TRANSPARENT) {
                        r->blend_mode = 1;
                        r->blend_alpha = 0.5;
                    }
                    r->cull_backface =
                        !(type->draw_flags &
                          VM_DRAW_DOUBLE_SIDED);
                    for (fi = 0; fi < ntris; fi++) {
                        RVertex tv[3];
                        int k, bad = 0;
                        for (k = 0; k < 3; k++) {
                            if (idx[fi * 3 + k] < 0 ||
                                idx[fi * 3 + k] >= nv)
                                bad = 1;
                            else
                                tv[k] = verts[idx[fi * 3 + k]];
                        }
                        if (!bad)
                            draw_triangle(r, tv, tex,
                                          type->texture_transparent,
                                          2);
                    }
                    r->blend_mode = 0;
                    r->blend_alpha = 1;
                    r->cull_backface = 0;
                }
                free(mv);
                free(idx);
            }
            free(verts);
        }
    }
draw_children:
    if (type->has_polyline)
        draw_polyline(r, cache, type, pos, forward);
    if (type->has_sprite && type->texture) {
        /* Sprite node: billboard at the node transform
         * (nav lights / engine glow, batch 14). */
        const RenderImage *stex = tex_get(cache, type->texture);
        unsigned col = 0xffffffffu;
        if (type->has_sprite_colour)
            col = 0xff000000u |
                  ((unsigned)clampd(type->sprite_colour[0],
                                    0, 255) << 16) |
                  ((unsigned)clampd(type->sprite_colour[1],
                                    0, 255) << 8) |
                  (unsigned)clampd(type->sprite_colour[2],
                                   0, 255);
        draw_billboard(r, stex, pos, type->sprite_size * 2,
                       type->sprite_u, type->sprite_v,
                       type->sprite_w, type->sprite_h,
                       col, 2, 0, 9);
    }
    for (child = type->first_child; child;
         child = child->next_sibling) {
        double offset[3] = { 0, 0, 0 };
        double child_pos[3], child_fwd[3], child_up[3];
        double right[3];
        if (child->has_position &&
            child->position.kind == VEC_ABSOLUTE)
            for (i = 0; i < 3; i++)
                offset[i] = child->position.v[i];
        vm_object_local_to_world(&frame, offset, child_pos);
        if (child->has_forward) {
            /* Rotate the authored child basis by the parent
             * orientation basis (right = up x forward, the
             * same convention as vm_object_local_to_world). */
            right[0] = up[1] * forward[2] - up[2] * forward[1];
            right[1] = up[2] * forward[0] - up[0] * forward[2];
            right[2] = up[0] * forward[1] - up[1] * forward[0];
            for (i = 0; i < 3; i++) {
                child_fwd[i] = right[i] * child->forward[0] +
                               up[i] * child->forward[1] +
                               forward[i] * child->forward[2];
                child_up[i] = right[i] * child->up[0] +
                              up[i] * child->up[1] +
                              forward[i] * child->up[2];
            }
        } else {
            for (i = 0; i < 3; i++) {
                child_fwd[i] = forward[i];
                child_up[i] = up[i];
            }
        }
        if (owner) {
            /* Keyframe-animated part (batch 21): the part
             * matrix (basis rows + translation, parent-local)
             * replaces the authored child placement. */
            const struct VmAnimNode *an =
                vm_anim_node_for(owner, child);
            if (an) {
                double r2[3];
                int k;
                for (k = 0; k < 3; k++)
                    offset[k] = an->matrix[9 + k];
                vm_object_local_to_world(&frame, offset,
                                         child_pos);
                r2[0] = up[1] * forward[2] -
                        up[2] * forward[1];
                r2[1] = up[2] * forward[0] -
                        up[0] * forward[2];
                r2[2] = up[0] * forward[1] -
                        up[1] * forward[0];
                for (k = 0; k < 3; k++) {
                    child_up[k] =
                        r2[k] * an->matrix[3] +
                        up[k] * an->matrix[4] +
                        forward[k] * an->matrix[5];
                    child_fwd[k] =
                        r2[k] * an->matrix[6] +
                        up[k] * an->matrix[7] +
                        forward[k] * an->matrix[8];
                }
            }
        }
        if (owner && owner->target &&
            (child->draw_flags & VM_DRAW_GUN_BASE)) {
            /* Child turret hierarchy aim (batch 14): a
             * gun_base child yaws toward the owner's target;
             * elevation stays with the gun dynamics stops.
             * Retail hierarchy aiming is inferred from the
             * gun_base drawtype + gun stops; exact retail
             * transform chain not read. */
            double dx = owner->target->pos[0] - child_pos[0];
            double dz = owner->target->pos[2] - child_pos[2];
            double len = sqrt(dx * dx + dz * dz);
            if (len > 1) {
                child_fwd[0] = dx / len;
                child_fwd[1] = 0;
                child_fwd[2] = dz / len;
                child_up[0] = 0;
                child_up[1] = 1;
                child_up[2] = 0;
            }
        }
        if (child->has_model)
            r->stats->child_objects_drawn++;
        draw_type_model(r, cache, vm, owner, child, child_pos,
                        child_fwd, child_up, depth + 1);
    }
}


/* Terrain-draped shadow (batch 20, retail 0x0040e0f0):
 * a subdivided textured grid over the type bounds
 * (type+0x7c..0x90), each vertex y set from the ground
 * height function 0x00476f50 at its world x,z, the
 * shadow object offset -15 in negative-up y (15 above
 * the terrain), vertex colour 0x80000000 (black, alpha
 * 128), srcalpha/invsrcalpha blending, depth test off
 * in retail (ours keeps the z test so shadows do not
 * paint over nearer objects — named deviation; retail
 * draws the pass before objects).  Grid defaults to
 * 4x4 vertices and grows with bounds size (retail
 * threshold constant 0x004ab298 unread; ours one extra
 * vertex per 700 world units, capped 16 — inference).
 * Types without a shadow texture index (type+0x5c = -1)
 * are skipped. */
static void draw_shadow(Raster *r, Vm *vm, TexCache *cache,
                        const VmObject *o)
{
    const RenderImage *tex;
    double minx, maxx, minz, maxz, fwd[3], right[3], fl;
    int nx, nz, ix, iz;
    RVertex grid[16][16];
    if (!o->type->shadow || !vm->terrain.loaded)
        return;
    tex = tex_get(cache, o->type->shadow);
    if (!tex)
        return;
    if (o->type->has_bounds) {
        minx = o->type->bounds_min[0];
        maxx = o->type->bounds_max[0];
        minz = o->type->bounds_min[2];
        maxz = o->type->bounds_max[2];
    } else {
        double half = o->type->radius > 10
                          ? o->type->radius
                          : 200;
        minx = minz = -half;
        maxx = maxz = half;
    }
    /* Ground-projected heading: retail transforms the
     * bounds by the object basis; the drape then follows
     * terrain height per vertex. */
    fwd[0] = o->forward[0];
    fwd[1] = 0;
    fwd[2] = o->forward[2];
    fl = sqrt(fwd[0] * fwd[0] + fwd[2] * fwd[2]);
    if (fl < 1e-6) {
        fwd[0] = 0;
        fwd[2] = 1;
        fl = 1;
    }
    fwd[0] /= fl;
    fwd[2] /= fl;
    right[0] = fwd[2];
    right[1] = 0;
    right[2] = -fwd[0];
    nx = 4 + (int)((maxx - minx) / 700.0);
    nz = 4 + (int)((maxz - minz) / 700.0);
    if (nx > 16) nx = 16;
    if (nz > 16) nz = 16;
    for (iz = 0; iz < nz; iz++)
        for (ix = 0; ix < nx; ix++) {
            double lx = minx + (maxx - minx) * ix / (nx - 1);
            double lz = minz + (maxz - minz) * iz / (nz - 1);
            double world[3];
            world[0] = o->pos[0] + right[0] * lx +
                       fwd[0] * lz;
            world[2] = o->pos[2] + right[2] * lx +
                       fwd[2] * lz;
            world[1] = -vm_ground_height(vm, world[0],
                                         world[2]) +
                       15;
            to_view(r, world, grid[iz][ix].view);
            grid[iz][ix].uv[0] = (double)ix / (nx - 1);
            grid[iz][ix].uv[1] = (double)iz / (nz - 1);
            grid[iz][ix].light[0] = grid[iz][ix].light[1] =
                grid[iz][ix].light[2] = 0;
        }
    r->blend_mode = 1;
    r->blend_alpha = 0.5; /* colour alpha 0x80 */
    r->blend_tex_alpha = 1; /* texture alpha (modulate) */
    for (iz = 0; iz + 1 < nz; iz++)
        for (ix = 0; ix + 1 < nx; ix++) {
            RVertex tv[3];
            tv[0] = grid[iz][ix];
            tv[1] = grid[iz][ix + 1];
            tv[2] = grid[iz + 1][ix + 1];
            draw_triangle(r, tv, tex, 1, 11);
            tv[1] = grid[iz + 1][ix + 1];
            tv[2] = grid[iz + 1][ix];
            draw_triangle(r, tv, tex, 1, 11);
        }
    r->blend_mode = 0;
    r->blend_alpha = 1;
    r->blend_tex_alpha = 0;
}

static void draw_objects(Raster *r, Vm *vm, TexCache *cache,
                         const VmObject *hide)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, dist;
        if (o->destroyed || o == hide || !o->type)
            continue;
        dx = o->pos[0] - r->cam[0];
        dy = -o->pos[1] - r->cam[1];
        dz = o->pos[2] - r->cam[2];
        dist = sqrt(dx * dx + dy * dy + dz * dz);
        /* Retail far plane 20500 for the world pass; type
         * radius already unions child bounds. */
        if (dist > r->draw_distance + o->type->radius) {
            r->stats->objects_culled++;
            continue;
        }
        if (!o->type->has_model && !o->type->first_child &&
            !o->type->has_sprite && !o->type->has_sphere)
            continue;
        /* LOD (batch 14 evidence, 0x0041ad20): screen
         * radius = type radius * 512 / depth; culled below
         * 4.5 px, slot 2 default, slot 0 above the type
         * lod1bias, else slot 1 above 50 px.  Slots 1-3
         * are byte-identical copies of slot 0 in 845/846
         * shipped models and the loader overwrites them
         * from slot 0, so selection is geometrically a
         * no-op; counted by the evidenced 50 px switch. */
        if (dist > 0 && o->type->radius * 512.0 / dist <= 50)
            r->stats->lod_reduced++;
        else
            r->stats->lod_full++;
        if (r->opt_shadows)
            draw_shadow(r, vm, cache, o);
        draw_type_model(r, cache, vm, o, o->type, o->pos,
                        o->forward, o->up, 0);
        r->stats->objects_drawn++;
    }
}

/* Fuzzline (batch 56 wiring of 0x00419350): ENERGY
 * weapon projectiles draw as a jittered textured ribbon
 * from the projectile to its target (retail line is
 * object pos -> *(body+0xb4) pos; no target falls back
 * to two frames of travel, inference), segments
 * clamp(dist*0.02,4,32), interior points offset by
 * random-unit x direction * 128, ribbon half-width
 * w*rhw*512 perpendicular in screen space (the
 * 0x00419da0 offset).  Retail jitter is rand() per
 * frame; ours is a deterministic hash of frame/index/
 * segment so rendering never consumes sim RNG (same
 * distribution, named deviation).  Additive, black-
 * keyed laser texture. */
static double fuzz_rand(long frame, int idx, int seg, int axis)
{
    unsigned int h = (unsigned int)frame * 2654435761u ^
                     (unsigned int)(idx * 97 + seg * 13 + axis) *
                         2246822519u;
    h ^= h >> 15;
    h *= 3266489917u;
    h ^= h >> 16;
    return (h & 0xffffu) / 32767.5 - 1.0;
}

static void draw_fuzzline(Raster *r, TexCache *cache,
                          VmProjectile *p, int idx)
{
    const RenderImage *tex = p->weapon->texture
        ? tex_get(cache, p->weapon->texture) : NULL;
    double end[3], dir[3], dist;
    double pts[33][3], scr[33][3];
    int nseg, s, k;
    for (k = 0; k < 3; k++)
        end[k] = p->target ? p->target->pos[k]
                           : p->pos[k] + p->vel[k] * 2;
    dist = 0;
    for (k = 0; k < 3; k++) {
        dir[k] = end[k] - p->pos[k];
        dist += dir[k] * dir[k];
    }
    dist = sqrt(dist);
    if (dist < 1e-9)
        return;
    for (k = 0; k < 3; k++)
        dir[k] /= dist;
    nseg = render_fuzzline_segments((float)dist);
    for (s = 0; s <= nseg; s++) {
        double world[3], render[3];
        for (k = 0; k < 3; k++)
            world[k] = p->pos[k] + dir[k] * dist * s / nseg;
        if (s > 0 && s < nseg) {
            float rnd[3], jit[3], fdir[3];
            for (k = 0; k < 3; k++) {
                rnd[k] = (float)fuzz_rand(r->frame, idx, s, k);
                fdir[k] = (float)dir[k];
            }
            render_fuzzline_jitter(fdir, rnd, jit);
            for (k = 0; k < 3; k++)
                world[k] += jit[k];
        }
        render[0] = world[0];
        render[1] = -world[1];
        render[2] = world[2];
        to_view(r, render, pts[s]);
        if (pts[s][2] < r->near_plane)
            return;
        scr[s][0] = r->out->w * 0.5 +
                    pts[s][0] / pts[s][2] * r->focal;
        scr[s][1] = r->out->h * 0.5 -
                    pts[s][1] / pts[s][2] * r->focal;
        scr[s][2] = pts[s][2];
    }
    r->blend_mode = 2;
    r->blend_alpha = 1;
    for (s = 0; s < nseg; s++) {
        RVertex quad[4];
        int c;
        for (c = 0; c < 2; c++) {
            int pt = s + c;
            int other = c ? s : s + 1;
            float off[2];
            double rhw = 1.0 / scr[pt][2];
            render_ribbon_offset(
                (float)(scr[other][0] - scr[pt][0]),
                (float)(scr[other][1] - scr[pt][1]),
                (float)p->weapon->fuzzline_w, (float)rhw, off);
            for (k = 0; k < 2; k++) {
                RVertex *v = &quad[c * 2 + k];
                double sx = scr[pt][0] + (k ? off[0] : -off[0]);
                double sy = scr[pt][1] + (k ? off[1] : -off[1]);
                v->view[0] = (sx - r->out->w * 0.5) *
                             scr[pt][2] / r->focal;
                v->view[1] = -(sy - r->out->h * 0.5) *
                             scr[pt][2] / r->focal;
                v->view[2] = scr[pt][2];
                v->uv[0] = (double)pt / nseg;
                v->uv[1] = k;
                v->light[0] = v->light[1] = v->light[2] = 128;
            }
        }
        {
            RVertex tv[3];
            tv[0] = quad[0]; tv[1] = quad[1]; tv[2] = quad[3];
            draw_triangle(r, tv, tex, 1, 3);
            tv[0] = quad[0]; tv[1] = quad[3]; tv[2] = quad[2];
            draw_triangle(r, tv, tex, 1, 3);
        }
    }
    r->blend_mode = 0;
    r->blend_alpha = 1;
}

static void draw_projectiles(Raster *r, Vm *vm, TexCache *cache)
{
    int i, s;
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        VmProjectile *p = &vm->projectiles[i];
        double a[3], b[3], va[3], vb[3];
        if (!p->active)
            continue;
        if (p->weapon && p->weapon->has_fuzzline) {
            draw_fuzzline(r, cache, p, i);
            continue;
        }
        a[0] = p->pos[0]; a[1] = -p->pos[1]; a[2] = p->pos[2];
        b[0] = p->pos[0] - p->vel[0] * 2;
        b[1] = -(p->pos[1] - p->vel[1] * 2);
        b[2] = p->pos[2] - p->vel[2] * 2;
        to_view(r, a, va);
        to_view(r, b, vb);
        if (va[2] < r->near_plane && vb[2] < r->near_plane)
            continue;
        for (s = 0; s <= 24; s++) {
            double t = s / 24.0;
            double vx = va[0] + (vb[0] - va[0]) * t;
            double vy = va[1] + (vb[1] - va[1]) * t;
            double vz = va[2] + (vb[2] - va[2]) * t;
            int x, y, idx;
            if (vz < r->near_plane)
                continue;
            x = (int)(r->out->w * 0.5 + vx / vz * r->focal);
            y = (int)(r->out->h * 0.5 - vy / vz * r->focal);
            if (x < 0 || y < 0 || x >= r->out->w ||
                y >= r->out->h)
                continue;
            idx = y * r->out->w + x;
            if (vz < r->zbuf[idx]) {
                unsigned char *pix = r->out->rgb +
                                     (size_t)idx * 3;
                pix[0] = 255; pix[1] = 240; pix[2] = 160;
                r->zbuf[idx] = (float)vz;
                r->idbuf[idx] = 3;
            }
        }
    }
}


/* ------------------------------------------------------------------ */
/* Billboard sprites, effects, trails, water (batch 14).
 *
 * Retail sprite draw is 0x004170c0 (camera-facing quad,
 * black-keyed transparent texture, authored size); the
 * hardcoded texture table at 0x004d1b18 loads fireglo1-4,
 * flack1/2, effects\effects.ppm, hudpag2, HUDPAG1, lens02,
 * smoke.ppm and menu\font16.  Sprite type records carry a
 * u/v/w/h rect into one of those sheets (the .odl sprite
 * nodes author exactly that: nav lights u=65 v=191 on
 * smoke.ppm, engine glow u=192/128 v=192).  Effects pool
 * kinds and sprite pool are batch 13 (docs/CORE.md); here
 * they get textured billboards instead of sized points.
 * Cell choices for pool sprites/effects are inference from
 * the sheets' contents; sizes/alphas derive from the
 * authored/spawned size and colour alpha. */

/* Draw a camera-facing textured quad.  pos is world
 * (negative-up); size is world diameter; rect is texel
 * u/v/w/h in tex (w/h <= 0 = whole texture); colour is
 * ARGB tint (alpha 0 = opaque); blend 1 alpha / 2 additive;
 * rot rotates the quad in screen space (startwuf). */
static void draw_billboard(Raster *r, const RenderImage *tex,
                           const double pos[3], double size,
                           double u0, double v0,
                           double uw, double vh,
                           unsigned colour, int blend,
                           double rot, unsigned char id)
{
    double centre[3], half = size * 0.5;
    double cs = cos(rot), sn = sin(rot);
    RVertex v[4];
    int corner, tri, i;
    double alpha = (colour >> 24) & 0xff;
    if (!tex || size <= 0)
        return;
    centre[0] = pos[0];
    centre[1] = -pos[1];
    centre[2] = pos[2];
    if (uw <= 0) { u0 = 0; uw = tex->w; }
    if (vh <= 0) { v0 = 0; vh = tex->h; }
    for (corner = 0; corner < 4; corner++) {
        double sx = (corner & 1) ? half : -half;
        double sy = (corner >> 1) ? half : -half;
        double rx = sx * cs - sy * sn;
        double ry = sx * sn + sy * cs;
        double world[3];
        for (i = 0; i < 3; i++)
            world[i] = centre[i] + r->right[i] * rx +
                       r->upv[i] * ry;
        to_view(r, world, v[corner].view);
        v[corner].uv[0] = (u0 + ((corner & 1) ? uw : 0)) / tex->w;
        /* Sheet v is top-down; draw_triangle flips v. */
        v[corner].uv[1] = 1.0 -
            (v0 + ((corner >> 1) ? 0 : vh)) / tex->h;
        v[corner].light[0] = ((colour >> 16) & 0xff) * 128.0 / 255.0;
        v[corner].light[1] = ((colour >> 8) & 0xff) * 128.0 / 255.0;
        v[corner].light[2] = (colour & 0xff) * 128.0 / 255.0;
    }
    r->blend_mode = blend;
    r->blend_alpha = alpha > 0 ? alpha / 255.0 : 1.0;
    for (tri = 0; tri < 2; tri++) {
        RVertex tv[3];
        tv[0] = v[0];
        tv[1] = v[tri ? 3 : 1];
        tv[2] = v[tri ? 2 : 3];
        draw_triangle(r, tv, tex, 1, id);
    }
    r->blend_mode = 0;
    r->blend_alpha = 1;
}

static void draw_effects(Raster *r, Vm *vm, TexCache *cache)
{
    const RenderImage *smoke = tex_get(cache, "smoke.ppm");
    const RenderImage *fx = tex_get(cache, "effects/effects.ppm");
    const RenderImage *flack = tex_get(cache, "flack1.ppm");
    int i;
    for (i = 0; i < VM_EFFECT_POOL; i++) {
        VmEffect *e = &vm->effects[i];
        double size;
        if (!e->active)
            continue;
        /* Kind map (docs/CORE.md): 9 flash, 3 startwave
         * ring, 4/5 wreck, 2 fireball, 0/1/6/8 debris,
         * 7 hit sparks.  Wreck models have no type reference
         * in the pool record, so they draw as smoke. */
        switch (e->kind) {
        case 9: /* flash: additive glow cell */
            draw_billboard(r, fx, e->pos, 900,
                           128, 128, 64, 64, e->colour, 2, 0, 6);
            break;
        case 3: /* ring: flat on the ground plane */
            size = e->scale > 10 ? e->scale : 800;
            draw_billboard(r, fx, e->pos, size * 2,
                           192, 128, 64, 64, e->colour, 1, 0, 6);
            break;
        case 2: /* fireball */
            draw_billboard(r, flack, e->pos,
                           e->scale > 10 ? e->scale * 2 : 500,
                           0, 0, 128, 128, e->colour, 2, 0, 6);
            break;
        case 4: case 5: /* wreck fragments (batch 31) */
            if (e->nfrags > 0 || e->nfrag_faces > 0) {
                int k, a;
                for (k = 0; k < e->nfrags; k++) {
                    RVertex tv[3];
                    for (a = 0; a < 3; a++) {
                        double world[3];
                        int j;
                        for (j = 0; j < 3; j++)
                            world[j] = e->frags[k].pos[j] +
                                       e->frags[k].v[a][j];
                        to_view(r, world, tv[a].view);
                        tv[a].uv[0] = tv[a].uv[1] = 0;
                        tv[a].light[0] = tv[a].light[1] =
                            tv[a].light[2] = 150;
                    }
                    draw_triangle(r, tv, NULL, 0, 6);
                }
                for (k = 0; k < e->nfrag_faces; k++) {
                    RVertex tv[3];
                    int ok = 1;
                    for (a = 0; a < 3; a++) {
                        int idx = e->frag_faces[k][a];
                        double world[3];
                        int j;
                        if (idx < 0 || idx >= e->nfrag_verts) {
                            ok = 0;
                            break;
                        }
                        for (j = 0; j < 3; j++)
                            world[j] = e->pos[j] +
                                e->basis[j] *
                                    e->frag_verts[idx * 3] +
                                e->basis[3 + j] *
                                    e->frag_verts[idx * 3 + 1] +
                                e->basis[6 + j] *
                                    e->frag_verts[idx * 3 + 2];
                        to_view(r, world, tv[a].view);
                        tv[a].uv[0] = tv[a].uv[1] = 0;
                        tv[a].light[0] = tv[a].light[1] =
                            tv[a].light[2] = 150;
                    }
                    if (ok)
                        draw_triangle(r, tv, NULL, 0, 6);
                }
            } else {
                draw_billboard(r, smoke, e->pos, 700,
                               0, 0, 64, 64, 0x80404040u, 1, 0, 6);
            }
            break;
        case 7: /* hit sparks */
            draw_billboard(r, fx, e->pos, 220,
                           0, 64, 64, 64, e->colour, 2, 0, 6);
            break;
        default: /* debris */
            draw_billboard(r, fx, e->pos,
                           e->scale > 10 ? e->scale : 160,
                           64, 192, 64, 64, e->colour, 2, 0, 6);
            break;
        }
    }
    for (i = 0; i < VM_SPRITE_POOL; i++) {
        VmSprite *s = &vm->sprites[i];
        const RenderImage *tex;
        double u0, v0;
        int blend;
        if (!s->active)
            continue;
        if (s->kind == VM_SPRITE_SMOKE) {
            tex = smoke;
            /* Smoke sheet: 4x4 puffs fading across rows;
             * cell by age so puffs dissipate. */
            {
                int age = s->life_init > 0
                    ? (int)(15.0 * (1.0 - (double)s->life /
                                            s->life_init))
                    : 0;
                if (age < 0) age = 0;
                if (age > 11) age = 11;
                u0 = (age % 4) * 64;
                v0 = (age / 4) * 64;
            }
            blend = 1;
        } else if (s->kind == VM_SPRITE_WUF) {
            /* Sprite type table (0x004996f0): +0..29
             * effects.ppm cells, +34..49 flack1, +50..54
             * fireglo, +55..68 lens02 subrects (shipped
             * wuf types 65/68/69 land in/near the lens
             * range).  Cell layout within sheets is
             * inference. */
            if (s->cell >= 55) {
                tex = tex_get(cache, "lens02.ppm");
                u0 = ((s->cell - 55) % 4) * 64;
                v0 = ((s->cell - 55) / 4) * 64;
            } else if (s->cell >= 34 && s->cell < 50) {
                tex = flack;
                u0 = ((s->cell - 34) % 4) * 64;
                v0 = ((s->cell - 34) / 4) * 64;
            } else {
                tex = fx;
                u0 = (s->cell % 4) * 64;
                v0 = (s->cell / 4) * 64;
            }
            blend = 2;
        } else {
            tex = fx;
            u0 = (s->cell % 4) * 64;
            v0 = (s->cell / 4) * 64;
            blend = 2;
        }
        /* Sprite draw gates (batch 24, retail
         * 0x004166f0): pool order, no sorting; draw
         * only when 1 <= camZ < 20000 and screen
         * half-diagonal r = size/2 * 512/camZ > 1.5 px
         * (retail size field is the half-diagonal;
         * ours is the diameter, hence /2).  No size
         * cap.  Blend bit 0x20 selects src-alpha;
         * clear is a driver-default trio whose values
         * are unread -- our kind-based blend (smoke
         * alpha, wuf/generic additive) is inference. */
        {
            double world[3] = { s->pos[0], -s->pos[1],
                                s->pos[2] };
            double view[3];
            to_view(r, world, view);
            if (view[2] < 1.0 || view[2] >= 20000.0 ||
                s->size * 256.0 / view[2] <= 1.5) {
                r->stats->sprites_culled++;
                continue;
            }
        }
        r->stats->sprites_drawn++;
        draw_billboard(r, tex, s->pos, s->size, u0, v0, 64, 64,
                       s->colour, blend, s->rot, 9);
    }
    /* Trail ribbons (settrail, batch 14): fading billboards
     * along each emitter's 20-node history.  Colour/size are
     * engine constants (nothing authored); white vapour,
     * inference. */
    {
        VmObject *o;
        for (o = vm->objects; o; o = o->next) {
            int t, n;
            if (o->destroyed)
                continue;
            for (t = 0; t < o->ntrails && t < 2; t++)
                for (n = 0; n < o->trail_hist_n[t]; n++) {
                    /* Node colour/size from the evidenced
                     * emitters (batch 36); billboard scale
                     * x16 for the size-7 single trail is
                     * inference. */
                    unsigned col = (90u << 24) |
                                   (o->trail_col[t][n] & 0xffffffu);
                    double sz = o->trail_size[t][n] * 16.0;
                    if (sz < 40)
                        sz = 40;
                    if (sz > 600)
                        sz = 600;
                    draw_billboard(r, smoke,
                                   o->trail_hist[t][n], sz,
                                   64, 0, 64, 64, col, 1, 0, 9);
                }
        }
    }
}

/* Water pass (batch 58, evidenced): the "water N"
 * handler 0x00405540 registers water4\water16..1.ppm
 * descending and builds 67 wave models with the
 * 0x00448010 generator (n=4, step 469, amp 75,
 * uv scale 1, phase i * 0.09519978 = i*2pi/66; model
 * radius += 100).  Scene draw 0x0040fe40 picks two
 * models per frame, (frame>>1)%66 and
 * ((frame+66)>>1)%66 (half-cycle apart), sets both
 * texture indices to base + (frame>>3)%16 over the
 * descending registration (so the sequence runs
 * water16 -> water1), and submits four wave models
 * per bit-0x2000 tile at centres 934/2334 in both
 * axes: model A on the near row, model B on the far
 * row.  The water type is semi-transparent double
 * sided, alpha 0x80.  Wave crest sign in render
 * space is inference (crest up). */
static void draw_wave_model(Raster *r, const RenderImage *tex,
                            double cx, double height, double cz,
                            double phase)
{
    RenderMeshVert verts[16];
    unsigned short indices[54];
    int ntris = 0, nv, i, t;
    nv = render_wave_grid(4, 469.0f, 75.0f, (float)phase,
                          1.0f, verts, indices, &ntris);
    if (nv != 16)
        return;
    r->stats->water_quads++;
    for (t = 0; t < ntris; t++) {
        RVertex tv[3];
        for (i = 0; i < 3; i++) {
            const RenderMeshVert *mv =
                &verts[indices[t * 3 + i]];
            double world[3], normal[3];
            world[0] = cx + mv->pos[0];
            world[1] = height + mv->pos[1];
            world[2] = cz + mv->pos[2];
            normal[0] = mv->normal[0];
            normal[1] = mv->normal[1];
            normal[2] = mv->normal[2];
            to_view(r, world, tv[i].view);
            tv[i].uv[0] = mv->uv[0];
            tv[i].uv[1] = mv->uv[1];
            light_vertex(r, world, normal, tv[i].light, 1);
        }
        draw_triangle(r, tv, tex, 0, 8);
    }
}

static void draw_water(Raster *r, Vm *vm, const RenderEnv *env,
                       TexCache *cache)
{
    char name[64];
    const RenderImage *tex;
    double height, extent = 60000;
    double phase_a, phase_b;
    int corner, tri;
    RVertex v[4];
    if (!env->has_water)
        return;
    /* Descending sequence: registration order is
     * water16 first (0x004afe70 table). */
    snprintf(name, sizeof name, "water4/water%ld.ppm",
             16 - (vm->framecount >> 3) % 16);
    tex = tex_get(cache, name);
    if (!tex)
        tex = tex_get(cache, "water16.ppm");
    if (!tex)
        return;
    height = -env->water_level;
    phase_a = ((vm->framecount >> 1) % 66) * 0.09519978;
    phase_b = (((vm->framecount + 66) >> 1) % 66) *
              0.09519978;
    if (vm->terrain.loaded && vm->terrain.tiles) {
        const VmTerrain *t = &vm->terrain;
        int tx, tz, q;
        r->blend_mode = 1;
        r->blend_alpha = 0.5; /* semi transparent 0x80 */
        for (tz = 0; tz < 128; tz++)
            for (tx = 0; tx < 128; tx++) {
                double wx, wz;
                if (!(t->tiles[tx * 128 + tz] & 0x2000))
                    continue;
                wx = tx * 2800.0 - t->offset;
                wz = tz * 2800.0 - t->offset;
                for (q = 0; q < 4; q++) {
                    double cxw = wx + ((q & 1) ? 2334 : 934);
                    double czw = wz + ((q >> 1) ? 2334 : 934);
                    double dx = cxw - r->cam[0];
                    double dz = czw - r->cam[2];
                    if (dx * dx + dz * dz >
                        (r->draw_distance + 1400) *
                            (r->draw_distance + 1400))
                        continue;
                    draw_wave_model(r, tex, cxw, height,
                                    czw,
                                    (q >> 1) ? phase_b
                                             : phase_a);
                }
            }
        r->blend_mode = 0;
        r->blend_alpha = 1;
        return;
    }
    for (corner = 0; corner < 4; corner++) {
        double world[3];
        world[0] = r->cam[0] + ((corner & 1) ? extent : -extent);
        world[1] = height;
        world[2] = r->cam[2] + ((corner >> 1) ? extent : -extent);
        to_view(r, world, v[corner].view);
        v[corner].uv[0] = world[0] / 4000.0;
        v[corner].uv[1] = world[2] / 4000.0;
        v[corner].light[0] = v[corner].light[1] =
            v[corner].light[2] = 110;
    }
    r->blend_mode = 1;
    r->blend_alpha = 0.5;
    for (tri = 0; tri < 2; tri++) {
        RVertex tv[3];
        tv[0] = v[0];
        tv[1] = v[tri ? 3 : 1];
        tv[2] = v[tri ? 2 : 3];
        draw_triangle(r, tv, tex, 0, 8);
    }
    r->blend_mode = 0;
    r->blend_alpha = 1;
}

/* Lens flare (batch 23, retail 0x0041ca30): five
 * textured diamond elements per scene light, centres at
 * 0.6/0.8/1.0/1.2/1.4 of the centre-to-light screen
 * vector (the chain straddles the light, never crosses
 * to the opposite side), half-diagonal sizes
 * 24/30/102/38/20 px (table 0x004b3ee8), lens02.ppm
 * 63x63 cells (origins table 0x004b3f08) and per-element
 * colour factors (table 0x004b3f70).  Diamond rotation
 * a = centre_x * pi/600 (0x004ab7a4).  Intensity
 *   I = (range - sqrt(sx^2+sy^2+depth01^2)) * 1e-5,
 * faded by (dist/120)^2 within 120 px of screen centre
 * (d = 0.2*(S-C), |d|^2 < 576), capped at 0.24; colour
 * per channel trunc(I * factor * lightRGB), alpha 0x80,
 * additive blend, vertex z 0 -- no occlusion test in
 * retail, and none here.  Fixed pixel sizes (no
 * resolution scaling in retail).
 * Light sources: retail iterates the scene light list
 * 0x004d65d8 (same list as the batch-20 point lights;
 * its producer is unread).  Ours feeds the sun/direct
 * light (position along light_dir at the evidenced sun
 * distance 19400, range 100000 so I saturates -- both
 * labelled inference) plus the point-light pool.
 * The function's second half is target-marker
 * diamonds (draw_markers below, batch 24). */
static void flare_diamond(Raster *r, const RenderImage *tex,
                          double cx, double cy, double size,
                          double u0, double v0,
                          const int colour[3])
{
    double a = cx * 3.14159265358979 / 600.0;
    double sa = sin(a) * size, ca = cos(a) * size;
    /* Diamond vertices in retail order; uv corners
     * (u0,v0) (u0+63,v0) (u0+63,v0+63) (u0,v0+63). */
    double vx[4] = { cx + sa, cx - ca, cx - sa, cx + ca };
    double vy[4] = { cy + ca, cy + sa, cy - ca, cy - sa };
    double tu[4] = { u0, u0 + 63, u0 + 63, u0 };
    double tv[4] = { v0, v0, v0 + 63, v0 + 63 };
    static const int tris[2][3] = { { 0, 1, 3 }, { 3, 1, 2 } };
    int t, x, y;
    for (t = 0; t < 2; t++) {
        int i0 = tris[t][0], i1 = tris[t][1], i2 = tris[t][2];
        double den = (vy[i1] - vy[i2]) * (vx[i0] - vx[i2]) +
                     (vx[i2] - vx[i1]) * (vy[i0] - vy[i2]);
        int xlo = (int)floor(cx - size - 1);
        int xhi = (int)ceil(cx + size + 1);
        int ylo = (int)floor(cy - size - 1);
        int yhi = (int)ceil(cy + size + 1);
        if (den == 0)
            continue;
        if (xlo < 0) xlo = 0;
        if (ylo < 0) ylo = 0;
        if (xhi >= r->out->w) xhi = r->out->w - 1;
        if (yhi >= r->out->h) yhi = r->out->h - 1;
        for (y = ylo; y <= yhi; y++)
            for (x = xlo; x <= xhi; x++) {
                double w0 = ((vy[i1] - vy[i2]) * (x - vx[i2]) +
                             (vx[i2] - vx[i1]) *
                                 (y - vy[i2])) / den;
                double w1 = ((vy[i2] - vy[i0]) * (x - vx[i2]) +
                             (vx[i0] - vx[i2]) *
                                 (y - vy[i2])) / den;
                double w2 = 1 - w0 - w1;
                int tx, ty, c;
                const unsigned char *texel;
                unsigned char *pix;
                if (w0 < 0 || w1 < 0 || w2 < 0)
                    continue;
                tx = (int)(w0 * tu[i0] + w1 * tu[i1] +
                           w2 * tu[i2]);
                ty = (int)(w0 * tv[i0] + w1 * tv[i1] +
                           w2 * tv[i2]);
                if (tx < 0) tx = 0;
                if (ty < 0) ty = 0;
                if (tx >= tex->w) tx = tex->w - 1;
                if (ty >= tex->h) ty = tex->h - 1;
                texel = tex->rgb +
                        ((size_t)ty * tex->w + tx) * 3;
                pix = r->out->rgb +
                      ((size_t)y * r->out->w + x) * 3;
                for (c = 0; c < 3; c++) {
                    int v = pix[c] +
                            texel[c] * colour[c] / 255;
                    pix[c] = (unsigned char)(v > 255 ? 255
                                                      : v);
                }
                r->stats->lensflare_pixels++;
            }
    }
    r->stats->flare_elements++;
}

static void flare_one_light(Raster *r, const RenderImage *tex,
                            const double pos[3],
                            const double rgb[3], double range)
{
    static const double frac[5] = { 0.6, 0.8, 1.0, 1.2, 1.4 };
    static const double sizes[5] = { 24, 30, 102, 38, 20 };
    static const double cell[5][2] = {
        { 64.5, 64.5 }, { 64.5, 0.5 }, { 0.5, 64.5 },
        { 128.5, 0.5 }, { 64.5, 0.5 }
    };
    static const double factor[5][3] = {
        { 0.3, 0.3, 0.3 }, { 0.8, 0.8, 0.7 },
        { 0.8, 0.8, 0.8 }, { 0.6, 0.5, 0.6 },
        { 0.2, 0.2, 0.1 }
    };
    double view[3], sx, sy, cx, cy, dx, dy, d2, depth01, inten;
    int k, c;
    to_view(r, pos, view);
    if (view[2] < 1.0)
        return; /* retail clip flag 0x10: skipped */
    cx = r->out->w * 0.5;
    cy = r->out->h * 0.5;
    sx = cx + 512.0 * view[0] / view[2];
    sy = cy - 512.0 * view[1] / view[2];
    depth01 = (1.0 - 512.0 / (view[2] + 512.0)) * 1.001988;
    dx = 0.2 * (sx - cx);
    dy = 0.2 * (sy - cy);
    d2 = dx * dx + dy * dy;
    inten = (range - sqrt(sx * sx + sy * sy +
                          depth01 * depth01)) * 1e-5;
    if (d2 < 576.0)
        inten *= d2 / 576.0;
    if (inten > 0.24)
        inten = 0.24;
    if (!(depth01 > 0 && depth01 < 1.0 && inten > 0))
        return;
    for (k = 0; k < 5; k++) {
        int colour[3];
        for (c = 0; c < 3; c++)
            colour[c] = (int)(inten * factor[k][c] * rgb[c]);
        flare_diamond(r, tex, cx + frac[k] * (sx - cx),
                      cy + frac[k] * (sy - cy), sizes[k],
                      cell[k][0], cell[k][1], colour);
    }
}

static void draw_lensflare(Raster *r, const RenderEnv *env,
                           TexCache *cache)
{
    const RenderImage *tex = tex_get(cache, "lens02.ppm");
    int i;
    if (!tex)
        return;
    if (env->has_sun) {
        double llen = sqrt(r->light_dir[0] * r->light_dir[0] +
                           r->light_dir[1] * r->light_dir[1] +
                           r->light_dir[2] * r->light_dir[2]);
        if (llen > 1e-9) {
            double pos[3];
            for (i = 0; i < 3; i++)
                pos[i] = r->cam[i] +
                         r->light_dir[i] / llen * 19400.0;
            flare_one_light(r, tex, pos, r->direct, 100000.0);
        }
    }
    for (i = 0; i < r->nplights; i++)
        flare_one_light(r, tex, r->plights[i].pos,
                        r->plights[i].colour,
                        r->plights[i].range);
}


/* Target markers (batch 24, second half of retail
 * 0x0041ca30): diamond quads from a marker list in game
 * state (count +0x96c, entries stride 0x1c, capacity
 * ~37 inferred), hudpag2 cells 63/256 at origins
 * (0.3613,0.0020) and (0.6035,0.0020) (table
 * 0x004b4040), z=0 over the 3D scene.  Per-entry gate
 * fraction > 0.92; sizes: distance field 999999
 * (sentinel) -> r=14, colour 0x00116611, spinning
 * 4 deg/frame; distance > 9000 -> r=14; else r=20,
 * spinning when fraction > 0.975; selected entry
 * pulses r = 28 - 10*sin(frame*10deg) (18..38),
 * alternates cell by frame parity, flashes colour
 * 0x80777777 every 4th frame.  Default angle -pi/4;
 * other colours red 0x80660000 / blue 0x80000066
 * (side semantics inference).  The list producer is
 * ours derives entries (inference) from the
 * objective (sentinel), the hero's locked target
 * (selected) and other alive dynamics objects,
 * gated by the 0x0041c310 candidate rule (batch 56),
 * cap 37.  Name labels retail
 * draws inside the loop are not modelled. */
static void marker_diamond(Raster *r, const RenderImage *tex,
                           double cx, double cy, double size,
                           double angle, int cell,
                           unsigned colour)
{
    double sa = sin(angle) * size, ca = cos(angle) * size;
    double u0 = (cell ? 0.603515625 : 0.361328125) * tex->w;
    double v0 = 0.001953125 * tex->h;
    double cell_px = 0.24609375 * tex->w;
    double vx[4] = { cx + sa, cx - ca, cx - sa, cx + ca };
    double vy[4] = { cy + ca, cy + sa, cy - ca, cy - sa };
    double tu[4] = { u0, u0 + cell_px, u0 + cell_px, u0 };
    double tv[4] = { v0, v0, v0 + cell_px, v0 + cell_px };
    static const int tris[2][3] = { { 0, 1, 3 }, { 3, 1, 2 } };
    double alpha = ((colour >> 24) & 0xff) / 255.0;
    int t, x, y;
    if (alpha == 0)
        alpha = 0.5; /* sentinel colour alpha 0; retail
                        alpha state makes it visible
                        (inference) */
    for (t = 0; t < 2; t++) {
        int i0 = tris[t][0], i1 = tris[t][1], i2 = tris[t][2];
        double den = (vy[i1] - vy[i2]) * (vx[i0] - vx[i2]) +
                     (vx[i2] - vx[i1]) * (vy[i0] - vy[i2]);
        int xlo = (int)floor(cx - size - 1);
        int xhi = (int)ceil(cx + size + 1);
        int ylo = (int)floor(cy - size - 1);
        int yhi = (int)ceil(cy + size + 1);
        if (den == 0)
            continue;
        if (xlo < 0) xlo = 0;
        if (ylo < 0) ylo = 0;
        if (xhi >= r->out->w) xhi = r->out->w - 1;
        if (yhi >= r->out->h) yhi = r->out->h - 1;
        for (y = ylo; y <= yhi; y++)
            for (x = xlo; x <= xhi; x++) {
                double w0 = ((vy[i1] - vy[i2]) * (x - vx[i2]) +
                             (vx[i2] - vx[i1]) *
                                 (y - vy[i2])) / den;
                double w1 = ((vy[i2] - vy[i0]) * (x - vx[i2]) +
                             (vx[i0] - vx[i2]) *
                                 (y - vy[i2])) / den;
                double w2 = 1 - w0 - w1;
                int tx, ty, c;
                const unsigned char *texel;
                unsigned char *pix;
                if (w0 < 0 || w1 < 0 || w2 < 0)
                    continue;
                tx = (int)(w0 * tu[i0] + w1 * tu[i1] +
                           w2 * tu[i2]);
                ty = (int)(w0 * tv[i0] + w1 * tv[i1] +
                           w2 * tv[i2]);
                if (tx < 0) tx = 0;
                if (ty < 0) ty = 0;
                if (tx >= tex->w) tx = tex->w - 1;
                if (ty >= tex->h) ty = tex->h - 1;
                texel = tex->rgb +
                        ((size_t)ty * tex->w + tx) * 3;
                if (texel[0] < 8 && texel[1] < 8 &&
                    texel[2] < 8)
                    continue; /* black key (inference) */
                pix = r->out->rgb +
                      ((size_t)y * r->out->w + x) * 3;
                for (c = 0; c < 3; c++) {
                    int cc = (colour >> (16 - 8 * c)) & 0xff;
                    double src = texel[c] * cc / 255.0;
                    pix[c] = (unsigned char)(
                        pix[c] * (1 - alpha) + src * alpha);
                }
            }
    }
    r->stats->markers_drawn++;
}

static void draw_markers(Raster *r, Vm *vm, TexCache *cache)
{
    const RenderImage *tex = tex_get(cache, "hud/hudpag2.ppm");
    VmObject *hero = vm_local_hero(vm);
    VmObject *o;
    int count = 0;
    if (!tex || !vm->present.hud_on)
        return;
    for (o = vm->objects; o && count < 37; o = o->next) {
        double world[3], view[3], sx, sy, dist, size, angle;
        double fraction = 1;
        unsigned colour;
        int selected, sentinel;
        if (o->destroyed || o == hero)
            continue;
        sentinel = (o == vm->present.objective);
        selected = hero && hero->target == o;
        if (!sentinel && !selected &&
            !(o->type && o->type->has_dynamics))
            continue;
        world[0] = o->pos[0];
        world[1] = -o->pos[1];
        world[2] = o->pos[2];
        to_view(r, world, view);
        if (view[2] < 1.0)
            continue;
        /* Candidate gate (batch 56 wiring of 0x0041c310,
         * the marker-list builder): fraction =
         * dot(hero forward, unit(object - hero)) must
         * exceed 0.915 (0.92 hero arm unused here), with
         * z > 0 and rhw < 20000.  Previously every
         * on-screen dynamics object marked at fraction 1. */
        {
            double d[3], len;
            int k;
            if (hero) {
                for (k = 0; k < 3; k++)
                    d[k] = o->pos[k] - hero->pos[k];
                d[1] = -d[1]; /* to orientation space */
                len = sqrt(d[0] * d[0] + d[1] * d[1] +
                           d[2] * d[2]);
                if (len > 1e-9)
                    fraction = (d[0] * hero->forward[0] +
                                d[1] * hero->forward[1] +
                                d[2] * hero->forward[2]) / len;
            }
            if (!render_flare_candidate(
                    (float)view[2], (float)(1.0 / view[2]),
                    (float)fraction, 0))
                continue;
        }
        sx = r->out->w * 0.5 + 512.0 * view[0] / view[2];
        sy = r->out->h * 0.5 - 512.0 * view[1] / view[2];
        if (sx < -40 || sx > r->out->w + 40 ||
            sy < -40 || sy > r->out->h + 40)
            continue;
        dist = sqrt(view[0] * view[0] + view[1] * view[1] +
                    view[2] * view[2]);
        angle = -3.14159265358979 / 4;
        if (sentinel) {
            size = 14;
            colour = 0x00116611u;
            angle = r->frame * 0.06981317;
        } else if (selected) {
            size = 28 - 10 * sin(r->frame * 0.174533);
            colour = (r->frame & 3) == 0 ? 0x80777777u
                : (vm_object_side(o) == 2 ? 0x80660000u
                                          : 0x80000066u);
        } else {
            size = dist > 9000 ? 14 : 20;
            colour = vm_object_side(o) == 2 ? 0x80660000u
                                            : 0x80000066u;
            if (fraction > 0.975)
                angle = r->frame * 0.06981317;
        }
        marker_diamond(r, tex, sx, sy, size, angle,
                       selected ? (int)(r->frame & 1) : 0,
                       colour);
        count++;
    }
}

/* ------------------------------------------------------------------ */
/* HUD and presentation text (batch 10, docs/PRESENTATION.md).
 *
 * Font sheet: ppm/menu/font16.ppm (retail path string
 * "menu\font16.ppm"), 15x4 glyph cells of 17x19 px over the
 * logo art; charset rows below are read from the sheet
 * (digits, A-M, N-Z, punctuation; no lowercase, mapped to
 * uppercase).  Phase-message position y=128 and colour
 * 0xa040ff00 are evidenced (draw 0x00465d10); the remaining
 * layout (hp bar, score, objective line) is labelled
 * inference — the full instrument HUD is the HUDPAG sprite
 * sheets, not yet implemented. */

/* Pitch 17x19; row 3 measured from the sheet (batch 12):
 * ! % ( ) - , ; : ' ? _ / in cells 0..11 (no space cell). */
static const char *const hud_font_rows[4] = {
    "0123456789.*-  ",
    "ABCDEFGHIJKLM. ",
    "NOPQRSTUVWXYZ  ",
    "!%()-,;:'?_/   "
};

static void hud_pixel(Raster *r, int x, int y,
                      int red, int green, int blue)
{
    size_t idx;
    unsigned char *pix;
    if (x < 0 || y < 0 || x >= r->out->w || y >= r->out->h)
        return;
    idx = (size_t)y * (size_t)r->out->w + (size_t)x;
    pix = r->out->rgb + idx * 3;
    pix[0] = (unsigned char)red;
    pix[1] = (unsigned char)green;
    pix[2] = (unsigned char)blue;
    r->idbuf[idx] = 7; /* HUD (batch 14: was conflated
                          with effects id 6) */
    r->stats->hud_pixels++;
}

/* Glyph cell lookup; returns advance width in pixels. */
static int hud_glyph(const RenderImage *font, char c,
                     int *col, int *row, int *x0, int *x1)
{
    int i, j, lo = 17, hi = -1;
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    for (i = 0; i < 4; i++)
        for (j = 0; j < 15; j++)
            if (hud_font_rows[i][j] == c && c != ' ') {
                *row = i;
                *col = j;
                goto found;
            }
    *row = 3;
    *col = 9; /* '?' */
found:
    if (font) {
        int x, y;
        for (y = 0; y < 19; y++)
            for (x = 0; x < 17; x++) {
                int fx = *col * 17 + x, fy = *row * 19 + y;
                const unsigned char *p;
                if (fx >= font->w || fy >= font->h)
                    continue;
                p = font->rgb + ((size_t)fy * font->w + fx) * 3;
                if (p[0] + p[1] + p[2] > 60) {
                    if (x < lo) lo = x;
                    if (x > hi) hi = x;
                }
            }
    }
    if (hi < 0) {
        lo = 0;
        hi = 7;
    }
    *x0 = lo;
    *x1 = hi;
    return hi - lo + 3;
}

static int hud_text_width(const RenderImage *font, const char *s,
                          int n)
{
    int w = 0, i;
    for (i = 0; i < n && s[i]; i++) {
        int col, row, x0, x1;
        if (s[i] == ' ') {
            w += 8;
            continue;
        }
        w += hud_glyph(font, s[i], &col, &row, &x0, &x1);
    }
    return w;
}

static void hud_text(Raster *r, const RenderImage *font,
                     int x, int y, const char *s, int n,
                     int red, int green, int blue)
{
    int i;
    for (i = 0; i < n && s[i]; i++) {
        int col, row, x0, x1, adv, gx, gy;
        if (s[i] == ' ') {
            x += 8;
            continue;
        }
        adv = hud_glyph(font, s[i], &col, &row, &x0, &x1);
        for (gy = 0; gy < 19; gy++)
            for (gx = x0; gx <= x1; gx++) {
                int fx = col * 17 + gx, fy = row * 19 + gy;
                const unsigned char *p;
                int lum;
                if (!font) {
                    hud_pixel(r, x + gx - x0, y + gy,
                              red, green, blue);
                    continue;
                }
                if (fx >= font->w || fy >= font->h)
                    continue;
                p = font->rgb + ((size_t)fy * font->w + fx) * 3;
                lum = p[0] + p[1] + p[2];
                if (lum <= 60)
                    continue; /* black key */
                if (lum > 255)
                    lum = 255;
                hud_pixel(r, x + gx - x0, y + gy,
                          red * lum / 255, green * lum / 255,
                          blue * lum / 255);
            }
        x += adv;
    }
}

/* Bank text (batch 61): counters select bank 0x200
 * (0x0044d670) before each row in retail 0x004179f0,
 * which is why standings step 8 px with 6 px glyphs. */
static void hud_bank_pixel(void *ctx, int x, int y,
                           int red, int green, int blue)
{
    hud_pixel((Raster *)ctx, x, y, red, green, blue);
}

static void hud_text_bank(Raster *r, const RenderImage *atlas,
                          const RenderImage *font,
                          int bank, int x, int y,
                          const char *s, int n,
                          int red, int green, int blue)
{
    if (!atlas) {
        hud_text(r, font, x, y, s, n, red, green, blue);
        return;
    }
    render_font_draw(atlas, bank, x, y, s, n,
                     red, green, blue, hud_bank_pixel, r);
}

static void hud_text_centred(Raster *r, const RenderImage *font,
                             int y, const char *s, int n,
                             int red, int green, int blue)
{
    int w = hud_text_width(font, s, n);
    hud_text(r, font, (r->out->w - w) / 2, y, s, n,
             red, green, blue);
}

static void hud_rect(Raster *r, int x, int y, int w, int h,
                     int red, int green, int blue)
{
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            hud_pixel(r, x + i, y + j, red, green, blue);
}

/* Battlescape unit marker (retail 0x0045d400): a
 * 16 px half-extent quad at the unit's map position —
 * axis-aligned square, or a diamond rotated by the
 * marker angle for selected units (angle steps
 * 0.098 rad/frame, 0x004acb5c) — plus a 4 px health
 * bar at x-22..x-18 whose height is hp% of 32 px
 * clamped 2..32, red-to-green.  Retail submits
 * textured rrects (pool cap 0x60, "too many rrects");
 * ours draws outlines (texture unmodelled). */
static void map_marker(Raster *r, int mx, int my,
                       int selected, double angle,
                       int red, int green, int blue,
                       double hp_frac)
{
    int i, bar;
    if (selected) {
        double ca = cos(angle), sa = sin(angle);
        int vx[4], vy[4], e;
        vx[0] = mx + (int)(sa * 16);
        vy[0] = my + (int)(ca * 16);
        vx[1] = mx - (int)(ca * 16);
        vy[1] = my + (int)(sa * 16);
        vx[2] = mx - (int)(sa * 16);
        vy[2] = my - (int)(ca * 16);
        vx[3] = mx + (int)(ca * 16);
        vy[3] = my - (int)(sa * 16);
        for (e = 0; e < 4; e++) {
            int x0 = vx[e], y0 = vy[e];
            int x1 = vx[(e + 1) & 3], y1 = vy[(e + 1) & 3];
            int steps = abs(x1 - x0) > abs(y1 - y0)
                ? abs(x1 - x0) : abs(y1 - y0);
            for (i = 0; i <= steps; i++)
                hud_pixel(r,
                          steps ? x0 + (x1 - x0) * i / steps
                                : x0,
                          steps ? y0 + (y1 - y0) * i / steps
                                : y0,
                          red, green, blue);
        }
    } else {
        for (i = -16; i <= 16; i++) {
            hud_pixel(r, mx + i, my - 16, red, green, blue);
            hud_pixel(r, mx + i, my + 16, red, green, blue);
            hud_pixel(r, mx - 16, my + i, red, green, blue);
            hud_pixel(r, mx + 16, my + i, red, green, blue);
        }
    }
    bar = (int)(hp_frac * 32.0);
    if (bar < 2) bar = 2;
    if (bar > 32) bar = 32;
    hud_rect(r, mx - 22, my - 16, 4, bar,
             (int)(204 * (1 - hp_frac)),
             (int)(204 * hp_frac), 0);
    r->stats->map_markers++;
}



/* Blit a sheet region black-keyed, optionally flipped
 * (HUDPAG instrument sheets, batch 14). */
static void hud_blit(Raster *r, const RenderImage *sheet,
                     int sx, int sy, int sw, int sh,
                     int dx, int dy, int dw, int dh,
                     int flip_x, int flip_y)
{
    int x, y;
    if (!sheet)
        return;
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++) {
            int tx = sx + (flip_x ? sw - 1 - x * sw / dw
                                  : x * sw / dw);
            int ty = sy + (flip_y ? sh - 1 - y * sh / dh
                                  : y * sh / dh);
            const unsigned char *t;
            if (tx < 0 || ty < 0 || tx >= sheet->w ||
                ty >= sheet->h)
                continue;
            t = sheet->rgb + ((size_t)ty * sheet->w + tx) * 3;
            if (t[0] < 8 && t[1] < 8 && t[2] < 8)
                continue;
            hud_pixel(r, dx + x, dy + y, t[0], t[1], t[2]);
        }
}

/* Direction arrow at the screen edge toward a world point
 * (retail hudarrow type + "Red arrow locates nearest
 * enemy" / "Follow waypoint via green arrow" phase
 * messages).  Drawn when the point is off-screen or
 * behind; on-screen points get the bracket instead. */
static void hud_arrow(Raster *r, const double pos[3],
                      int red, int green, int blue)
{
    double world[3], view[3], sx, sy, cx, cy, dx, dy, len;
    int i, j;
    world[0] = pos[0];
    world[1] = -pos[1];
    world[2] = pos[2];
    to_view(r, world, view);
    cx = r->out->w * 0.5;
    cy = r->out->h * 0.5;
    if (view[2] > r->near_plane) {
        sx = cx + view[0] / view[2] * r->focal;
        sy = cy - view[1] / view[2] * r->focal;
        if (sx >= 30 && sx < r->out->w - 30 &&
            sy >= 30 && sy < r->out->h - 30)
            return; /* on screen: bracket covers it */
    } else {
        sx = cx - view[0] * 100;
        sy = cy + view[1] * 100;
    }
    dx = sx - cx;
    dy = sy - cy;
    len = sqrt(dx * dx + dy * dy);
    if (len < 1)
        return;
    dx /= len;
    dy /= len;
    sx = cx + dx * (cx - 36);
    sy = cy + dy * (cy - 36);
    if (sx < 24) sx = 24;
    if (sy < 24) sy = 24;
    if (sx > r->out->w - 24) sx = r->out->w - 24;
    if (sy > r->out->h - 24) sy = r->out->h - 24;
    for (i = -10; i <= 10; i++)
        for (j = -10; j <= 10; j++) {
            double along = i * dx + j * dy;
            double side = -i * dy + j * dx;
            if (along > -10 && along < 12 &&
                fabs(side) < (12 - along) * 0.55)
                hud_pixel(r, (int)sx + i, (int)sy + j,
                          red, green, blue);
        }
}

/* Radar (batch 23, retail 0x00414fb0): bottom-centre
 * heading-up plot, centre (viewport centre x,
 * bottom - 65*yscale) = (320,415) at 640x480, scale
 * 60/17000 px per world unit, blips iff XZ distance
 * < 16000, no altitude, no sweep.  Background is the
 * HUDPAG1 top-left cell (texels 0..108 x 0..113) as a
 * 109x114 quad at x 266..375, y 357..471, tint
 * 0x8010a010 (queued by the instrument HUD pass
 * 0x00418090 in retail; drawn here with the blips).
 * Unit blips are heading arrows 4.5 px long, 3.6 wide,
 * colour table 0x004b1530 indexed side_bit +
 * 2*kind_bit (kind bigship/hovercraft/gun); retail
 * source is the 32-entry slot table -- ours plots
 * alive dynamics-bearing objects (hero included, at
 * centre), nearest 32 in range, labelled inference.
 * Projectile blips are 1.5 px triangles, grey
 * 0xa0999999 / yellow-green 0xa0999a09 by side.
 * Retail side 0 = enemy: our vm_object_side 1 (aliens)
 * maps to retail 0, 2 (human) to nonzero.  Player
 * orientation approximated by the camera basis.
 * Not modelled: multiplayer auto-zoom (nearest slot
 * object zooms range out; single-player fixed range
 * in retail), post-respawn blink-in, co-drawn
 * locked-target health bar (no locked-target state). */
static void radar_tri(Raster *r, double x0, double y0,
                      double x1, double y1,
                      double x2, double y2,
                      int red, int green, int blue,
                      double alpha)
{
    double den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    int xlo = (int)floor(x0 < x1 ? (x0 < x2 ? x0 : x2)
                                 : (x1 < x2 ? x1 : x2));
    int xhi = (int)ceil(x0 > x1 ? (x0 > x2 ? x0 : x2)
                                : (x1 > x2 ? x1 : x2));
    int ylo = (int)floor(y0 < y1 ? (y0 < y2 ? y0 : y2)
                                 : (y1 < y2 ? y1 : y2));
    int yhi = (int)ceil(y0 > y1 ? (y0 > y2 ? y0 : y2)
                                : (y1 > y2 ? y1 : y2));
    int x, y;
    if (den == 0)
        return;
    if (xlo < 0) xlo = 0;
    if (ylo < 0) ylo = 0;
    if (xhi >= r->out->w) xhi = r->out->w - 1;
    if (yhi >= r->out->h) yhi = r->out->h - 1;
    for (y = ylo; y <= yhi; y++)
        for (x = xlo; x <= xhi; x++) {
            double w0 = ((y1 - y2) * (x - x2) +
                         (x2 - x1) * (y - y2)) / den;
            double w1 = ((y2 - y0) * (x - x2) +
                         (x0 - x2) * (y - y2)) / den;
            unsigned char *pix;
            int c, col[3];
            if (w0 < 0 || w1 < 0 || w0 + w1 > 1)
                continue;
            pix = r->out->rgb +
                  ((size_t)y * r->out->w + x) * 3;
            col[0] = red; col[1] = green; col[2] = blue;
            for (c = 0; c < 3; c++)
                pix[c] = (unsigned char)(pix[c] +
                         (col[c] - pix[c]) * alpha);
            r->idbuf[(size_t)y * r->out->w + x] = 7;
            r->stats->hud_pixels++;
        }
}

static void draw_radar(Raster *r, Vm *vm, TexCache *tex)
{
    const RenderImage *pag1 =
        tex_get(tex, "hud/HUDPAG1.ppm");
    VmObject *hero = r->hud_hero
        ? (VmObject *)r->hud_hero : vm_local_hero(vm);
    double w = r->out->w, h = r->out->h;
    double xs = w / 640.0, ys = h / 480.0;
    double cx = w * 0.5, cy = h - 65.0 * ys;
    double scale = 60.0 / 17000.0;
    double hx, hz;
    int i, drawn = 0;
    /* Background cell, tint 0x8010a010 alpha-blended. */
    if (pag1) {
        int dx = (int)(266 * xs), dy = (int)(357 * ys);
        int dw = (int)(109 * xs), dh = (int)(114 * ys);
        int x, y;
        for (y = 0; y < dh; y++)
            for (x = 0; x < dw; x++) {
                int tx = x * 108 / (dw > 0 ? dw : 1);
                int ty = y * 113 / (dh > 0 ? dh : 1);
                const unsigned char *t;
                unsigned char *pix;
                int px = dx + x, py = dy + y, c;
                static const int tint[3] = { 16, 160, 16 };
                if (px < 0 || py < 0 || px >= r->out->w ||
                    py >= r->out->h || tx >= pag1->w ||
                    ty >= pag1->h)
                    continue;
                t = pag1->rgb +
                    ((size_t)ty * pag1->w + tx) * 3;
                if (t[0] < 8 && t[1] < 8 && t[2] < 8)
                    continue;
                pix = r->out->rgb +
                      ((size_t)py * r->out->w + px) * 3;
                for (c = 0; c < 3; c++) {
                    int v = t[c] * tint[c] / 255;
                    pix[c] = (unsigned char)(pix[c] +
                             (v - pix[c]) * 0.5);
                }
                r->idbuf[(size_t)py * r->out->w + px] = 7;
                r->stats->hud_pixels++;
            }
        r->stats->hud_quads++;
    }
    if (!hero)
        return;
    hx = hero->pos[0];
    hz = hero->pos[2];
    /* Projectile triangles (retail grid class, cap 700
     * triangles total; pool is 40). */
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        const VmProjectile *p = &vm->projectiles[i];
        double dx, dz, sx, sy;
        if (!p->active)
            continue;
        dx = p->pos[0] - hx;
        dz = p->pos[2] - hz;
        if (dx * dx + dz * dz >= 16000.0 * 16000.0)
            continue;
        sx = cx + (dz * r->right[2] + dx * r->right[0]) *
                      scale * xs;
        sy = cy - (dz * r->fwd[2] + dx * r->fwd[0]) *
                      scale * ys;
        if (p->side == 2)
            radar_tri(r, sx, sy - 0.75, sx + 0.75, sy + 0.75,
                      sx - 0.75, sy + 0.75, 153, 154, 9,
                      160.0 / 255.0);
        else
            radar_tri(r, sx, sy - 0.75, sx + 0.75, sy + 0.75,
                      sx - 0.75, sy + 0.75, 153, 153, 153,
                      160.0 / 255.0);
        r->stats->radar_projectiles++;
    }
    /* Unit heading arrows, nearest 32 in range. */
    {
        VmObject *objs[256];
        double dists[256];
        int n = 0, a, b;
        VmObject *o;
        static const int colours[4][3] = {
            { 34, 34, 204 },   /* 0xc02222cc blue */
            { 204, 34, 34 },   /* 0xc0cc2222 red */
            { 34, 204, 34 },   /* 0xc022cc22 green */
            { 192, 192, 34 }   /* 0xc0c0c022 yellow */
        };
        for (o = vm->objects; o && n < 256; o = o->next) {
            double dx, dz, d2;
            if (o->destroyed || !o->type ||
                !o->type->has_dynamics)
                continue;
            dx = o->pos[0] - hx;
            dz = o->pos[2] - hz;
            d2 = dx * dx + dz * dz;
            if (d2 >= 16000.0 * 16000.0)
                continue;
            objs[n] = o;
            dists[n] = d2;
            n++;
        }
        for (a = 0; a < n; a++)
            for (b = a + 1; b < n; b++)
                if (dists[b] < dists[a]) {
                    double td = dists[a];
                    VmObject *to = objs[a];
                    dists[a] = dists[b]; dists[b] = td;
                    objs[a] = objs[b]; objs[b] = to;
                }
        for (a = 0; a < n && drawn < 32; a++) {
            VmObject *o = objs[a];
            double dx = o->pos[0] - hx;
            double dz = o->pos[2] - hz;
            double sx = cx + (dz * r->right[2] +
                              dx * r->right[0]) * scale * xs;
            double sy = cy - (dz * r->fwd[2] +
                              dx * r->fwd[0]) * scale * ys;
            double dirx = r->right[2] * o->forward[2] +
                          r->right[0] * o->forward[0];
            double diry = -(r->fwd[2] * o->forward[2] +
                            r->fwd[0] * o->forward[0]);
            double len = sqrt(dirx * dirx + diry * diry);
            int side_bit = vm_object_side(o) == 2;
            int kind_bit = o->type->dyn.kind == DYN_BIGSHIP ||
                           o->type->dyn.kind ==
                               DYN_HOVERCRAFT ||
                           o->type->dyn.kind == DYN_GUN;
            const int *col =
                colours[side_bit + 2 * kind_bit];
            if (len < 1e-9) {
                dirx = 0; diry = -1; len = 1;
            }
            dirx /= len;
            diry /= len;
            radar_tri(r, sx + 4.5 * dirx, sy + 4.5 * diry,
                      sx - 1.8 * diry, sy + 1.8 * dirx,
                      sx + 1.8 * diry, sy - 1.8 * dirx,
                      col[0], col[1], col[2], 192.0 / 255.0);
            r->stats->radar_blips++;
            drawn++;
        }
    }
}

static void draw_hud(Raster *r, Vm *vm, TexCache *tex)
{
    VmPresent *pr = &vm->present;
    const RenderImage *font = tex_get(tex, "menu/font16.ppm");
    int w = r->out->w, h = r->out->h;
    char buf[160];

    /* Phase message: typewriter reveal, centred
     * (0x00465d10).  HUD message line draw
     * 0x0046c1e0 (batch 41): y=152, or 310 when the
     * battlescape flag is clear (ours: map_on), with a
     * filled+bordered rect x 30..608, y+4..y+8.
     * Drawn regardless of the hud bit, as in retail. */
    if (pr->message.id != 0 && pr->message.text &&
        pr->message.age <= pr->message.duration + 1 &&
        pr->message.revealed > 0) {
        int y = (pr->map_on ? 152 : 310) * h / 480;
        hud_rect(r, 30 * w / 640, y + 4 * h / 480,
                 578 * w / 640, 4 * h / 480, 0, 64, 0);
        hud_text_centred(r, font, y, pr->message.text,
                         pr->message.revealed, 64, 255, 0);
    }
    if (pr->banner_text && pr->banner_frames > 0)
        hud_text_centred(r, font, 96 * h / 480, pr->banner_text,
                         (int)strlen(pr->banner_text),
                         255, 192, 64);

    /* Debug stats overlay (retail 0x004213a0, batch 39):
     * left-aligned counter lines, debug-flag gated. */
    if (vm->debug_overlay) {
        char stats[512];
        const char *line = stats;
        int y = 8;
        vm_debug_stats(vm, stats, sizeof stats);
        while (*line) {
            const char *eol = strchr(line, '\n');
            int len = eol ? (int)(eol - line)
                          : (int)strlen(line);
            hud_text(r, font, 8, y, line, len, 255, 255, 255);
            y += 18 * h / 480;
            if (!eol)
                break;
            line = eol + 1;
        }
    }

    if (pr->map_on) {
        /* Battlescape map (batch 12): retail init 0x004496e0
         * centres on the objective, locks controls, and the
         * menu.txt battlescape strings (ZOOM/MOVE/ATTACK/
         * DEFEND/OBJECTIVE...) imply a unit-command screen.
         * Ours is a top-down unit plot centred on the
         * objective (or hero), range 60000 units (inference):
         * aliens red, humans green, hero white, objective
         * yellow cross.  Command input not implemented. */
        /* Batch 19: pan/orbit view state (0x0045c3b0 /
         * 0x0045c770); centre starts on the objective. */
        double cx = pr->map_cx, cz = pr->map_cz;
        double range = pr->map_range > 0 ? pr->map_range
                                         : 60000;
        VmObject *o;
        hud_rect(r, 40, 40, w - 80, h - 80, 0, 24, 0);
        hud_rect(r, 40, 40, w - 80, 2, 0, 200, 0);
        hud_rect(r, 40, h - 42, w - 80, 2, 0, 200, 0);
        /* Minimap inset border (0x0045d0b0 calls
         * 0x00453da0 with 16,368,116,464). */
        hud_rect(r, 16, 368, 100, 2, 0, 200, 0);
        hud_rect(r, 16, 462, 100, 2, 0, 200, 0);
        hud_rect(r, 16, 368, 2, 96, 0, 200, 0);
        hud_rect(r, 114, 368, 2, 96, 0, 200, 0);
        for (o = vm->objects; o; o = o->next) {
            int mx, my, red = 0, green = 200;
            if (o->destroyed || !o->type)
                continue;
            mx = w / 2 + (int)((o->pos[0] - cx) *
                               (w - 100) / (2 * range));
            my = h / 2 + (int)((o->pos[2] - cz) *
                               (h - 100) / (2 * range));
            if (mx < 44 || mx > w - 44 || my < 44 ||
                my > h - 44)
                continue;
            if (o->type->group &&
                strcmp(o->type->group, "aliens") == 0) {
                red = 255; green = 0;
            }
            if (o == vm_local_hero(vm)) {
                red = 255; green = 255;
            }
            hud_rect(r, mx - 1, my - 1, 3, 3, red, green,
                     o == vm_local_hero(vm) ? 255 : 0);
            /* Battlescape markers (0x0045d0b0 iterates
             * bodies: alive + (attacking 0x400 |
             * usable 0x200 | selected); selected pulse
             * green (0x20/frame triangle, 0x004ec148),
             * attacking/usable fixed colours; marker +
             * hp bar 0x0045d400; minimap blip
             * 0x0045d9a0 in the 16..116 x 368..464
             * inset, bordered by 0x00453da0). */
            {
                int si, selected = 0;
                double hp_frac = o->type->hitpoints > 0
                    ? o->hitpoints / o->type->hitpoints
                    : 1.0;
                for (si = 0; si < pr->n_map_selection; si++)
                    if (pr->map_selection[si] == o)
                        selected = 1;
                if (selected || o->attacking || o->usable) {
                    int pulse = (r->frame * 32) & 0x1ff;
                    int mr, mg, mb;
                    if (pulse > 255)
                        pulse = 511 - pulse;
                    if (selected) {
                        mr = pulse; mg = 255; mb = 0;
                    } else if (o->attacking) {
                        mr = 254; mg = 255; mb = 0;
                    } else {
                        mr = 0; mg = 0; mb = 255;
                    }
                    map_marker(r, mx, my, selected,
                               r->frame * 0.09817477,
                               mr, mg, mb, hp_frac);
                    /* Minimap blip: world -> inset via
                     * the map range (retail scale
                     * globals unread, inference);
                     * 2x2 px, same colour. */
                    {
                        int ix = 66 + (int)((o->pos[0] - cx)
                                            * 50 / range);
                        int iy = 416 + (int)((o->pos[2] - cz)
                                             * 48 / range);
                        if (ix > 16 && ix < 116 &&
                            iy > 368 && iy < 464) {
                            hud_rect(r, ix - 1, iy - 1, 2, 2,
                                     mr, mg, mb);
                            r->stats->minimap_blips++;
                        }
                    }
                }
            }
        }
        /* Destination marker (batch 22, retail timer
         * 0x004d71cc armed 0x7f by ground move). */
        if (pr->map_marker_frames > 0) {
            int mx = w / 2 + (int)((pr->map_marker_x - cx) *
                                   (w - 100) / (2 * range));
            int my = h / 2 + (int)((pr->map_marker_z - cz) *
                                   (h - 100) / (2 * range));
            hud_rect(r, mx - 5, my, 11, 2, 255, 255, 0);
            hud_rect(r, mx, my - 5, 2, 11, 255, 255, 0);
        }
        /* Hover tooltip (batch 22, retail 0x0045a820
         * middle third): name + health %, status text
         * 0x00458820.  Weapon/ammo line not modelled. */
        {
            VmObject *hov = pr->map_hover ? pr->map_hover
                                          : pr->map_snap;
            if (hov && hov->type) {
                char status[96];
                int hx = w / 2 + (int)((hov->pos[0] - cx) *
                                       (w - 100) /
                                       (2 * range));
                int hy = h / 2 + (int)((hov->pos[2] - cz) *
                                       (h - 100) /
                                       (2 * range));
                int pct = hov->type->hitpoints > 0
                    ? (int)(100 * hov->hitpoints /
                            hov->type->hitpoints) : 100;
                snprintf(buf, sizeof buf, "%s %d%%",
                         hov->type->display_name
                             ? hov->type->display_name
                             : hov->type->name, pct);
                /* Name/health line sits above the command
                 * menu rows when open (retail). */
                hud_text_centred(r, font,
                                 hy - (pr->map_menu_open
                                           ? 14 * 7 : 28),
                                 buf, (int)strlen(buf), 255,
                                 255, 255);
                vm_present_map_status(vm, hov, status,
                                      sizeof status);
                hud_text_centred(r, font,
                                 hy - (pr->map_menu_open
                                           ? 14 * 6 : 14),
                                 status,
                                 (int)strlen(status), 0, 255,
                                 0);
                (void)hx;
            }
        }
        /* Command menu rows (batch 22, table 0x004c46d0):
         * stacked upward from the unit, pitch 14; gun
         * units lose odd rows (retail parity gate, drawn
         * red). */
        if (pr->map_menu_open && pr->map_menu_unit) {
            VmObject *u = pr->map_menu_unit;
            int ux = w / 2 + (int)((u->pos[0] - cx) *
                                   (w - 100) / (2 * range));
            int uy = h / 2 + (int)((u->pos[2] - cz) *
                                   (h - 100) / (2 * range));
            int row;
            for (row = 0; row < 5; row++) {
                int blocked = u->type &&
                    u->type->has_dynamics &&
                    u->type->dyn.kind == DYN_GUN &&
                    (row & 1);
                int y = uy - 14 * (row + 1);
                hud_text_centred(r, font, y,
                                 vm_map_menu_labels[row],
                                 (int)strlen(
                                     vm_map_menu_labels[row]),
                                 blocked ? 255 : 255,
                                 blocked ? 136 : 255,
                                 blocked ? 136 : 255);
            }
            (void)ux;
        }
        hud_rect(r, w / 2 - 6, h / 2, 13, 2, 255, 255, 0);
        hud_rect(r, w / 2, h / 2 - 6, 2, 13, 255, 255, 0);
        snprintf(buf, sizeof buf, "MAP %s SEL %ld",
                 pr->objective_label ? pr->objective_label : "",
                 pr->map_selected);
        hud_text_centred(r, font, 48, buf, (int)strlen(buf),
                         0, 255, 0);
        /* Battlescape page panel (0x0045e600, batch 42):
         * usable/attacking counters (0x00439890/
         * 0x004398d0) and the focus unit name + hp%
         * lines; toolbar icon row along the bottom
         * (ids 0,1,17,12,13,16,7,8,11,9,10,14,15,2 —
         * glyph cells unmodelled, labelled boxes are
         * inference); crosshair brackets at the mouse
         * (0x0044b0a0, 16px base, hover-class colour). */
        {
            long usable, attacking;
            static const int icons[14] = {
                0, 1, 17, 12, 13, 16, 7, 8, 11, 9, 10,
                14, 15, 2
            };
            int ii;
            vm_present_map_counts(vm, &usable, &attacking);
            snprintf(buf, sizeof buf, " %ld  %ld",
                     usable, attacking);
            hud_text(r, font, 48, 64, buf,
                     (int)strlen(buf), 255, 255, 255);
            if (pr->map_focus && pr->map_focus->type) {
                VmObject *f = pr->map_focus;
                int pct = f->type->hitpoints > 0
                    ? (int)(100 * f->hitpoints /
                            f->type->hitpoints) : 100;
                snprintf(buf, sizeof buf, "%s %d%%",
                         f->type->display_name
                             ? f->type->display_name
                             : f->type->name, pct);
                hud_text(r, font, 48, 82, buf,
                         (int)strlen(buf), 255, 255, 0);
            }
            for (ii = 0; ii < 14; ii++) {
                int bx = 48 + ii * 40, by = h - 76;
                int hot = pr->map_toolbar_hover == icons[ii];
                hud_rect(r, bx, by, 36, 2,
                         hot ? 255 : 0, hot ? 255 : 200, 0);
                hud_rect(r, bx, by + 22, 36, 2,
                         hot ? 255 : 0, hot ? 255 : 200, 0);
                snprintf(buf, sizeof buf, "%d", icons[ii]);
                hud_text(r, font, bx + 4, by + 4, buf,
                         (int)strlen(buf), 255, 255, 255);
            }
            if (pr->map_mouse_x > 0) {
                int mx = pr->map_mouse_x, my = pr->map_mouse_y;
                int half = 16;
                hud_rect(r, mx - half, my - half, 8, 2,
                         255, 64, 64);
                hud_rect(r, mx - half, my - half, 2, 8,
                         255, 64, 64);
                hud_rect(r, mx + half - 8, my - half, 8, 2,
                         255, 64, 64);
                hud_rect(r, mx + half - 2, my - half, 2, 8,
                         255, 64, 64);
                hud_rect(r, mx - half, my + half - 2, 8, 2,
                         255, 64, 64);
                hud_rect(r, mx - half, my + half - 8, 2, 8,
                         255, 64, 64);
                hud_rect(r, mx + half - 8, my + half - 2,
                         8, 2, 255, 64, 64);
                hud_rect(r, mx + half - 2, my + half - 8,
                         2, 8, 255, 64, 64);
            }
        }
        /* Drag-select rectangle (0x0045bc90, colour
         * 0xa0444444 in retail). */
        if (pr->map_dragging) {
            int x0 = w / 2 + (int)((pr->map_drag_x0 - cx) *
                                   (w - 100) / (2 * range));
            int x1 = w / 2 + (int)((pr->map_drag_x1 - cx) *
                                   (w - 100) / (2 * range));
            int y0 = h / 2 + (int)((pr->map_drag_z0 - cz) *
                                   (h - 100) / (2 * range));
            int y1 = h / 2 + (int)((pr->map_drag_z1 - cz) *
                                   (h - 100) / (2 * range));
            int rx = x0 < x1 ? x0 : x1, ry = y0 < y1 ? y0 : y1;
            int rw = x0 < x1 ? x1 - x0 : x0 - x1;
            int rh = y0 < y1 ? y1 - y0 : y0 - y1;
            hud_rect(r, rx, ry, rw, 2, 68, 68, 68);
            hud_rect(r, rx, ry + rh, rw, 2, 68, 68, 68);
            hud_rect(r, rx, ry, 2, rh, 68, 68, 68);
            hud_rect(r, rx + rw, ry, 2, rh, 68, 68, 68);
        }
    }

    if (!pr->hud_on)
        return;

    /* Instrument HUD + counters (batch 20): structure
     * from retail 0x00418090 (quad pass: bars, shield
     * arc, altitude bars, attitude diamond, weapon
     * icons/ammo) and 0x004179f0 (counters at x=8,
     * y = 241 - constant per row, formats "%d/10" phase,
     * "%s: %d" standings with leader redrawn in
     * 0x80909090, "x %d" lives at x=500).  Row y
     * constants read batch 58 from 0x004ab5c4..: single
     * player base 0, rows at y = 6 (score string), 14
     * (hero value), 28, 36 ("%d/10" phase), 52 (timer
     * arm), lives y=16, standings from y=86 stepping 8
     * (wrap arm at 150<y<240).  Split-screen base is
     * 241 for the second player (unmodelled). */
    {
        VmObject *hero = r->hud_hero
            ? (VmObject *)r->hud_hero : vm_local_hero(vm);
        double frac = 1;
        int base = r->hud_base;
        int row = base + 6;
        const RenderImage *atlas =
            tex_get(tex, "menu/n_font.ppm");
        const RenderImage *pag2 =
            tex_get(tex, "hud/hudpag2.ppm");
        const RenderImage *pag1 =
            tex_get(tex, "hud/HUDPAG1.ppm");
        int bs = 56 * w / 640;
        if (bs < 24) bs = 24;
        if (hero && hero->type && hero->type->hitpoints > 0)
            frac = hero->hitpoints / hero->type->hitpoints;
        if (frac < 0) frac = 0;
        if (frac > 1) frac = 1;

        /* Counters, left column x=8 (0x004179f0).
         * Batch 67: split halves show their own player
         * score (P1 also carries bonuspoints). */
        snprintf(buf, sizeof buf, "%ld",
                 hero && hero->hero == 2
                     ? pr->player_score[1]
                     : pr->score + pr->player_score[0]);
        hud_text_bank(r, atlas, font, 0x200, 8, row, buf, (int)strlen(buf),
                 16, 192, 16); /* HUD green 0x8010c010 */
        row = base + 14;
        /* Shield percent (0x0045e360): red below 10%. */
        snprintf(buf, sizeof buf, "%d%%", (int)(frac * 100));
        hud_text_bank(r, atlas, font, 0x200, 8, row, buf, (int)strlen(buf),
                 frac < 0.1 ? 255 : 0, frac < 0.1 ? 0 : 255,
                 0);
        row = base + 36; /* phase row; y=28 is a string row
                     whose source is unread */
        if (pr->phase_count > 0) {
            snprintf(buf, sizeof buf, "%ld/10",
                     pr->phase_count);
            hud_text_bank(r, atlas, font, 0x200, 8, row, buf, (int)strlen(buf),
                     0, 255, 0);
            row = base + 52;
        }
        /* Mission timer (0x0043fff0): count/22, red
         * under 220. */
        if (vm->timer_armed) {
            int red = vm->timer < 220;
            snprintf(buf, sizeof buf, "%ld", vm->timer / 22);
            hud_text_bank(r, atlas, font, 0x200, 8, row, buf, (int)strlen(buf),
                     red ? 255 : 0, red ? 0 : 255, 0);
        }
        /* Multiplayer standings "%s: %d", leader in
         * 0x80909090 grey (0x004179f0).  Split-screen
         * (batch 67) synthesises PLAYER 1/2 rows from
         * per-player kill score when no net roster. */
        if (vm->split_screen && pr->nstandings <= 1) {
            int i, leader =
                pr->player_score[1] > pr->player_score[0];
            row = base + 86;
            for (i = 0; i < 2; i++) {
                snprintf(buf, sizeof buf, "PLAYER %d: %ld",
                         i + 1, pr->player_score[i]);
                if (i == leader &&
                    pr->player_score[leader] > 0)
                    hud_text_bank(r, atlas, font, 0x200, 8,
                                  row, buf,
                                  (int)strlen(buf),
                                  144, 144, 144);
                else
                    hud_text_bank(r, atlas, font, 0x200, 8,
                                  row, buf,
                                  (int)strlen(buf), 0, 255, 0);
                row += 8;
            }
        } else if (pr->nstandings > 1) {
            int i, leader = 0;
            row = base + 86; /* standings base (0x004ab5e0) */
            for (i = 1; i < pr->nstandings; i++)
                if (pr->standings_score[i] >
                    pr->standings_score[leader])
                    leader = i;
            for (i = 0; i < pr->nstandings; i++) {
                snprintf(buf, sizeof buf, "%s: %ld",
                         pr->standings_name[i],
                         pr->standings_score[i]);
                if (i == leader)
                    hud_text_bank(r, atlas, font, 0x200, 8, row, buf,
                             (int)strlen(buf), 144, 144,
                             144);
                else
                    hud_text_bank(r, atlas, font, 0x200, 8, row, buf,
                             (int)strlen(buf), 0, 255, 0);
                row += 8; /* standings step 0x004ab5e4 */
            }
        }
        /* Secondary ammo "%d" at x=540 (0x00418090);
         * lives "x %d" at x=500, y=16 (0x004179f0:
         * x constant 0x004ab5d8, y 0x004ab5dc). */
        if (hero && hero->secondary_rounds > 0) {
            snprintf(buf, sizeof buf, "%ld",
                     hero->secondary_rounds);
            hud_text_bank(r, atlas, font, 0x200, 540 * w / 640, h - 46, buf,
                     (int)strlen(buf), 16, 192, 16);
        }
        {
            long lives = hero && hero->hero == 2
                ? vm->lives2 : vm->lives;
            if (lives > 0) {
            snprintf(buf, sizeof buf, "x %ld", lives);
            hud_text_bank(r, atlas, font, 0x200, 500 * w / 640,
                          base + 16, buf,
                     (int)strlen(buf), 16, 192, 16);
            }
        }

        /* Instrument quads (0x00418090).  Corner brackets
         * + centre reticle from hudpag2, gauge sheet
         * HUDPAG1 (hardcoded paths 0x004d1be8/0x004d1bfc);
         * cell choice/positions inference. */
        hud_blit(r, pag2, 64, 0, 64, 64, 4, 4, bs, bs, 0, 0);
        hud_blit(r, pag2, 64, 0, 64, 64, w - bs - 4, 4,
                 bs, bs, 1, 0);
        hud_blit(r, pag2, 64, 0, 64, 64, 4, h - bs - 4,
                 bs, bs, 0, 1);
        hud_blit(r, pag2, 64, 0, 64, 64, w - bs - 4,
                 h - bs - 4, bs, bs, 1, 1);
        hud_blit(r, pag2, 192, 0, 64, 64, w / 2 - 24,
                 h / 2 - 24, 48, 48, 0, 0);
        r->stats->hud_quads += 5;
        /* Shield arc: 6 segments bottom-left (0x00418090), lit count
         * by shield fraction, red under 10%. */
        {
            int seg, lit = (int)(frac * 6 + 0.5);
            int cx = 64, cy = h - 64;
            for (seg = 0; seg < 6; seg++) {
                double a = 3.14159265358979 *
                           (0.75 + 1.5 * seg / 5.0);
                int x = cx + (int)(cos(a) * 44);
                int y = cy + (int)(sin(a) * 44);
                if (seg < lit)
                    /* Grey tint 0x80808080; all-red
                     * 0x80f00000 below threshold. */
                    hud_rect(r, x - 3, y - 3, 7, 7,
                             frac < 1.0 / 6 ? 240 : 128,
                             frac < 1.0 / 6 ? 0 : 128,
                             frac < 1.0 / 6 ? 0 : 128);
                else
                    hud_rect(r, x - 3, y - 3, 7, 7, 40, 40,
                             40);
                r->stats->hud_quads++;
            }
        }
        /* Altitude bars: right side, one bar per 1000
         * units above terrain, capped 10 (retail reads
         * hero y against ground 0x00477170). */
        if (hero && vm->terrain.loaded) {
            double alt = vm_ground_height_objects(
                             vm, hero->pos[0], hero->pos[2]) -
                         hero->pos[1];
            int bars = (int)(alt / 1000.0), i;
            if (bars < 0) bars = 0;
            if (bars > 10) bars = 10;
            for (i = 0; i < 10; i++) {
                hud_rect(r, w - 28, h - 60 - i * 14, 16, 8,
                         i < bars ? 0 : 40,
                         i < bars ? 220 : 40, 0);
                r->stats->hud_quads++;
            }
        }
        /* Attitude diamond: centre diamond offset by
         * hero pitch (forward y) and roll (up x). */
        if (hero) {
            /* Centre (320,240) radius 63 single-screen;
             * vertices offset by velocity direction. */
            double vl = sqrt(hero->vel[0] * hero->vel[0] +
                             hero->vel[1] * hero->vel[1] +
                             hero->vel[2] * hero->vel[2]);
            int cx = w / 2, cy = h / 2, i;
            if (vl > 1) {
                cx += (int)(hero->vel[0] / vl * 20);
                cy += (int)(hero->vel[1] / vl * 20);
            }
            for (i = -63; i <= 63; i += 3) {
                int d = 63 - (i < 0 ? -i : i);
                hud_pixel(r, cx + i, cy - d, 0, 255, 0);
                hud_pixel(r, cx + i, cy + d, 0, 255, 0);
            }
            r->stats->hud_quads++;
        }
        /* Weapon icon (hudpag2 missile row) bottom-right
         * when secondary rounds remain. */
        if (hero && hero->secondary_rounds > 0) {
            hud_blit(r, pag2, 96, 128, 32, 64, w - 48,
                     h - 110 * h / 480, 32, 64, 0, 0);
            r->stats->hud_quads++;
        }
        (void)pag1;
        if (!pr->map_on)
            draw_radar(r, vm, tex);
    }
    if (pr->objective && (r->hud_hero ? (VmObject *)r->hud_hero : vm_local_hero(vm))) {
        double dx = pr->objective->pos[0] -
                    (r->hud_hero ? (VmObject *)r->hud_hero : vm_local_hero(vm))->pos[0];
        double dz = pr->objective->pos[2] -
                    (r->hud_hero ? (VmObject *)r->hud_hero : vm_local_hero(vm))->pos[2];
        double dist = sqrt(dx * dx + dz * dz);
        const char *local = vm_local_name(
            vm, pr->objective->type
                    ? pr->objective->type->name
                    : NULL);
        snprintf(buf, sizeof buf, "%s %d",
                 local ? local
                       : (pr->objective_label
                              ? pr->objective_label
                              : ""),
                 (int)dist);
        hud_text_centred(r, font, h - 64, buf,
                         (int)strlen(buf), 255, 255, 0);
        {
            double world[3], view[3];
            world[0] = pr->objective->pos[0];
            world[1] = -pr->objective->pos[1];
            world[2] = pr->objective->pos[2];
            to_view(r, world, view);
            if (view[2] > r->near_plane) {
                int x = (int)(w * 0.5 +
                              view[0] / view[2] * r->focal);
                int y = (int)(h * 0.5 -
                              view[1] / view[2] * r->focal);
                hud_rect(r, x - 6, y - 6, 13, 2, 255, 255, 0);
                hud_rect(r, x - 6, y + 5, 13, 2, 255, 255, 0);
                hud_rect(r, x - 6, y - 6, 2, 13, 255, 255, 0);
                hud_rect(r, x + 5, y - 6, 2, 13, 255, 255, 0);
            }
        }
    }
    /* HUD arrow object (batch 20, 0x0040dce0): green
     * 0x8000aa00 toward the objective, red 0x80bb0000
     * toward the locked/nearest target, drawn at a fixed
     * camera distance along the target direction. */
    if (pr->objective)
        hud_arrow(r, pr->objective->pos, 0, 170, 0);
    else if ((r->hud_hero ? (VmObject *)r->hud_hero : vm_local_hero(vm))) {
        VmObject *o, *nearest = NULL;
        double best = 1e30;
        for (o = vm->objects; o; o = o->next) {
            double dx, dz, d;
            if (o->destroyed || !o->type || !o->type->group ||
                strcmp(o->type->group, "aliens") != 0)
                continue;
            dx = o->pos[0] - (r->hud_hero ? (VmObject *)r->hud_hero : vm_local_hero(vm))->pos[0];
            dz = o->pos[2] - (r->hud_hero ? (VmObject *)r->hud_hero : vm_local_hero(vm))->pos[2];
            d = dx * dx + dz * dz;
            if (d < best) {
                best = d;
                nearest = o;
            }
        }
        if (nearest)
            hud_arrow(r, nearest->pos, 187, 0, 0);
    }
    if (pr->mission_failed)
        hud_text_centred(r, font, h / 2 - 10,
                         "MISSION FAILED", 14, 255, 64, 64);
}

int render_scene(Vm *vm, const char *app_root,
                 const RenderEnv *env,
                 const double cam_pos[3],
                 const double cam_forward[3],
                 const double cam_up[3],
                 const VmObject *hide,
                 const RenderSettings *settings,
                 RenderImage *out, RenderStats *stats)
{
    Raster r;
    TexCache cache;
    int i;
    double fl, ul;
    /* Effective environment: level .odl base overridden by
     * mission environment state (fogging/lighting/sky
     * keywords, batch 14 src/env.c).  Shallow copy; string
     * fields are borrowed. */
    RenderEnv eff = *env;
    if (vm->env.has_fog) {
        eff.has_fog = 1;
        eff.has_fog_bounds = 1;
        for (i = 0; i < 3; i++)
            eff.fog[i] = vm->env.fog[i];
        eff.fog_near = vm->env.fog_near;
        eff.fog_far = vm->env.fog_far;
    }
    if (vm->env.has_ambient || vm->env.has_direct) {
        eff.has_light = 1;
        if (vm->env.has_ambient)
            for (i = 0; i < 3; i++)
                eff.ambiance[i] = vm->env.ambiance[i];
        if (vm->env.has_direct)
            for (i = 0; i < 3; i++) {
                eff.direct[i] = vm->env.direct[i];
                eff.direct_from[i] = vm->env.direct_from[i];
            }
    }
    if (vm->env.has_cloud_grey) {
        eff.cloud_grey = vm->env.cloud_grey;
        eff.has_cloud_grey = 1;
    }
    if (vm->env.has_sky) {
        if (vm->env.sky_flat && vm->env.nsky_rgb > 0) {
            int k;
            eff.sky_flat = 1;
            eff.nsky_rgb = vm->env.nsky_rgb;
            for (i = 0; i < vm->env.nsky_rgb && i < 8; i++)
                for (k = 0; k < 3; k++)
                    eff.sky_rgb[i][k] = vm->env.sky_rgb[i][k];
        } else if (!vm->env.sky_flat && vm->env.sky_texture) {
            /* "sky model \"starcover\"" names a type; use
             * its texture as the canopy. */
            VmType *t = vm->types
                ? vm_types_find(vm->types, vm->env.sky_texture)
                : NULL;
            eff.sky_flat = 0;
            eff.nsky_rgb = 0;
            if (t && t->texture)
                eff.sky_texture = t->texture;
            else
                eff.sky_texture = vm->env.sky_texture;
        }
    }
    env = &eff;
    /* Evidenced defaults (batch 9): focal 512 px
     * (0x00412b00), fog 13000..22000 (0x004401d0 level-load
     * defaults; authored bounds override), near depth 1,
     * world far 20500 (0x0040fe40). */
    RenderSettings def = { 512, 0, 13000, 22000, 1, 20500, 0, 0, 0, 0, 0, { 0, 0, 0 }, NULL, 0, 0, 0, 0, 0, 0, NULL, 0 };
    if (!settings)
        settings = &def;
    memset(stats, 0, sizeof *stats);
    memset(&r, 0, sizeof r);
    r.out = out;
    r.stats = stats;
    r.zbuf = malloc((size_t)out->w * (size_t)out->h *
                    sizeof(float));
    r.idbuf = calloc((size_t)out->w * (size_t)out->h, 1);
    if (!r.zbuf || !r.idbuf) {
        free(r.zbuf);
        free(r.idbuf);
        return 0;
    }
    for (i = 0; i < out->w * out->h; i++)
        r.zbuf[i] = 1e30f;
    r.cam[0] = cam_pos[0];
    r.cam[1] = -cam_pos[1];
    r.cam[2] = cam_pos[2];
    fl = sqrt(cam_forward[0] * cam_forward[0] +
              cam_forward[1] * cam_forward[1] +
              cam_forward[2] * cam_forward[2]);
    ul = sqrt(cam_up[0] * cam_up[0] + cam_up[1] * cam_up[1] +
              cam_up[2] * cam_up[2]);
    if (fl < 1e-9 || ul < 1e-9) {
        free(r.zbuf);
        free(r.idbuf);
        return 0;
    }
    for (i = 0; i < 3; i++) {
        r.fwd[i] = cam_forward[i] / fl;
        r.upv[i] = cam_up[i] / ul;
    }
    r.right[0] = r.upv[1] * r.fwd[2] - r.upv[2] * r.fwd[1];
    r.right[1] = r.upv[2] * r.fwd[0] - r.upv[0] * r.fwd[2];
    r.right[2] = r.upv[0] * r.fwd[1] - r.upv[1] * r.fwd[0];
    /* Re-orthogonalise up. */
    r.upv[0] = r.fwd[1] * r.right[2] - r.fwd[2] * r.right[1];
    r.upv[1] = r.fwd[2] * r.right[0] - r.fwd[0] * r.right[2];
    r.upv[2] = r.fwd[0] * r.right[1] - r.fwd[1] * r.right[0];
    if (settings->focal_px > 0)
        r.focal = settings->focal_px;
    else if (settings->fov_deg > 0)
        r.focal = (out->h * 0.5) /
                  tan(settings->fov_deg * 0.5 *
                      3.14159265358979 / 180.0);
    else
        r.focal = 512;
    r.near_plane = settings->near_plane > 0
                       ? settings->near_plane : 1;
    r.draw_distance = settings->draw_distance > 0
                          ? settings->draw_distance : 20500;
    r.opt_fog = settings->fog >= 0;
    r.fog_enabled = r.opt_fog;
    r.opt_shadows = settings->shadows >= 0;
    r.opt_sky = settings->sky >= 0;
    r.opt_lensflare = settings->lensflare >= 0;
    r.opt_detail = settings->detail;
    r.opt_lighting = settings->lighting >= 0;
    r.fill_mode = settings->fill_mode ? settings->fill_mode : 3;
    r.shade_mode = settings->shade_mode ? settings->shade_mode : 2;
    r.filter_mode = settings->filter_mode
                        ? settings->filter_mode : 2;
    r.alpha_stipple = settings->alpha_stipple;
    r.hud_hero = settings->hud_hero; /* batch 66 */
    r.hud_base = settings->hud_base;
    r.fog_near = env->has_fog_bounds ? env->fog_near
                                     : settings->fog_near;
    r.fog_far = env->has_fog_bounds ? env->fog_far
                                    : settings->fog_far;
    for (i = 0; i < 3; i++) {
        r.fog_rgb[i] = env->has_fog ? env->fog[i] : 0;
        r.ambiance[i] = env->has_light ? env->ambiance[i] : 90;
        r.direct[i] = env->has_light ? env->direct[i] : 165;
    }
    {
        double dlen = sqrt(env->direct_from[0] *
                               env->direct_from[0] +
                           env->direct_from[1] *
                               env->direct_from[1] +
                           env->direct_from[2] *
                               env->direct_from[2]);
        if (dlen > 0) {
            /* Batch 20 (0x00412eb0): retail dots the
             * normal with the authored from-vector itself
             * (normalised at load unless not_unit, when
             * its magnitude scales diffuse).  In render
             * space (y up) that is (x, -y, z) of the
             * authored negative-up vector.  The sun
             * sprite sits along the same direction
             * (0x0040fe40), which cross-checks the sign:
             * previously both were horizontally reversed. */
            r.light_dir[0] = env->direct_from[0];
            r.light_dir[1] = -env->direct_from[1];
            r.light_dir[2] = env->direct_from[2];
        } else {
            r.light_dir[0] = 0.4;
            r.light_dir[1] = 0.8;
            r.light_dir[2] = 0.4;
        }
    }

    r.far_plane = r.draw_distance;
    r.frame = vm->framecount;
    /* Point-light pool (batch 20): explicit settings
     * lights plus explosion flash/fireball effects.  The
     * retail producer of 0x004d65d8 is unread, so effect
     * range/colour/intensity are labelled inference:
     * range 6000, intensity 1/range^2 (full colour at the
     * centre), colour from the effect record. */
    r.nplights = 0;
    if (settings->point_lights) {
        int li;
        for (li = 0; li < settings->npoint_lights &&
                     r.nplights < 22;
             li++) {
            RenderPointLight *pl =
                &r.plights[r.nplights++];
            *pl = settings->point_lights[li];
            pl->pos[1] = -pl->pos[1]; /* to render space */
        }
    }
    {
        /* Operate point lights (batch 26: blamp/brocket/
         * bombexplode via retail adder 0x0040d3a0). */
        int li;
        for (li = 0; li < vm->npoint_lights &&
                     r.nplights < 22;
             li++) {
            RenderPointLight *pl =
                &r.plights[r.nplights++];
            const VmPointLight *src = &vm->point_lights[li];
            pl->pos[0] = src->pos[0];
            pl->pos[1] = -src->pos[1];
            pl->pos[2] = src->pos[2];
            pl->colour[0] = src->colour[0];
            pl->colour[1] = src->colour[1];
            pl->colour[2] = src->colour[2];
            pl->range = src->range;
            pl->intensity = src->intensity;
        }
    }
    {
        int ei;
        for (ei = 0; ei < VM_EFFECT_POOL && r.nplights < 22;
             ei++) {
            const VmEffect *e = &vm->effects[ei];
            RenderPointLight *pl;
            if (!e->active || (e->kind != 2 && e->kind != 9))
                continue;
            pl = &r.plights[r.nplights++];
            pl->pos[0] = e->pos[0];
            pl->pos[1] = -e->pos[1];
            pl->pos[2] = e->pos[2];
            pl->colour[0] = (e->colour >> 16) & 0xff;
            pl->colour[1] = (e->colour >> 8) & 0xff;
            pl->colour[2] = e->colour & 0xff;
            if (pl->colour[0] + pl->colour[1] +
                    pl->colour[2] <
                30) {
                pl->colour[0] = 255;
                pl->colour[1] = 160;
                pl->colour[2] = 64;
            }
            pl->range = 6000;
            pl->intensity = 1.0 / (6000.0 * 6000.0);
        }
    }
    stats->point_lights = r.nplights;

    memset(&cache, 0, sizeof cache);
    cache.stats = stats;
    cache.mip = r.filter_mode == 4 || r.filter_mode == 6;
    {
        char root[1024];
        snprintf(root, sizeof root, "%s/ppm", app_root);
        cache.ppm_root = xstrdup(root);
    }
    /* Builtin texture-page registry (0x004996f0, batch
     * 42): retail registers white/font16/smoke/lens02/
     * rage/HUDPAG1/hudpag2/flack2 before any .odl types
     * (register calls 0x00408080 with flag words), then
     * builds sprite quad templates (15+15 cells 64x48,
     * 16 cells 48x64, icon rects) and loads two .ian
     * templates at scale 2.5/25.  Ours preloads the
     * same pages into the cache; quad templates are
     * the billboard rects already used by draw_hud/
     * draw_effects. */
    {
        static const char *const builtin[8] = {
            "white.ppm", "menu/font16.ppm", "smoke.ppm",
            "lens02.ppm", "rage.ppm", "hud/HUDPAG1.ppm",
            "hud/hudpag2.ppm", "flack2.ppm"
        };
        int bi;
        for (bi = 0; bi < 8; bi++)
            tex_get(&cache, builtin[bi]);
    }

    /* Retail order (0x0040fe40): sky pass (flat sky mesh /
     * model sky, sun sprite, fog off), then terrain, then
     * objects, with the world far plane. */
    if (r.opt_sky) {
        draw_sky_background(&r, env, &cache);
        draw_sun(&r, env, &cache);
    } else {
        /* Sky off (video page): plain fog-colour clear. */
        int px;
        for (px = 0; px < out->w * out->h; px++) {
            out->rgb[px * 3] = (unsigned char)r.fog_rgb[0];
            out->rgb[px * 3 + 1] =
                (unsigned char)r.fog_rgb[1];
            out->rgb[px * 3 + 2] =
                (unsigned char)r.fog_rgb[2];
        }
    }
    draw_terrain(&r, vm, &cache, env);
    /* Retail order (0x0040fe40, batch 24): water wave
     * tiles immediately after terrain, then objects,
     * deferred blended stack, effects/sprites, flare. */
    draw_water(&r, vm, env, &cache);
    draw_objects(&r, vm, &cache, hide);
    draw_projectiles(&r, vm, &cache);
    draw_effects(&r, vm, &cache);
    if (r.opt_lensflare)
        draw_lensflare(&r, env, &cache);
    /* Cloud layer late (batch 62, scene draw 0x0040fe40):
     * after objects/sprites/flare, alpha over the world. */
    if (r.opt_sky) {
        draw_cloud_plane(&r, env, &cache);
        draw_cloud_overlay(&r, env);
    }
    draw_markers(&r, vm, &cache);
    draw_hud(&r, vm, &cache);
    if (vm->present.fade_alpha > 0) {
        /* Fullscreen white fade quad (batch 20): retail
         * builds a screen-sized quad mesh in 0x0040ece0
         * (white.ppm) and the kill-earth finale sets the
         * overlay colour 0x80ffffff (0x0040e8b0). */
        int px;
        double a = vm->present.fade_alpha / 255.0;
        if (a > 1)
            a = 1;
        for (px = 0; px < out->w * out->h; px++) {
            int c;
            for (c = 0; c < 3; c++) {
                double v = out->rgb[px * 3 + c] * (1 - a) +
                           255 * a;
                out->rgb[px * 3 + c] =
                    (unsigned char)(v > 255 ? 255 : v);
            }
        }
    }

    if (settings->gamma_rgb[0] || settings->gamma_rgb[1] ||
        settings->gamma_rgb[2]) {
        /* RGB sliders (video page rows 10-12, batch
         * 60): retail -250..250 step 10 shown as
         * percent; stored percent gain per channel.
         * The gain curve itself is inference (retail
         * gamma ramp unread). */
        int px, c;
        for (px = 0; px < out->w * out->h; px++)
            for (c = 0; c < 3; c++) {
                int v = out->rgb[px * 3 + c] *
                        (100 + settings->gamma_rgb[c]) /
                        100;
                out->rgb[px * 3 + c] =
                    (unsigned char)(v > 255 ? 255 : v);
            }
    }
    for (i = 0; i < out->w * out->h; i++) {
        switch (r.idbuf[i]) {
        case 1: stats->terrain_pixels++; break;
        case 2: stats->object_pixels++; break;
        case 3: stats->projectile_pixels++; break;
        case 4: stats->cloud_pixels++; break;
        case 5: stats->sun_pixels++; break;
        case 6: stats->effect_pixels++; break;
        case 7: break; /* HUD counted in hud_pixel */
        case 8: stats->water_pixels++; break;
        case 9: stats->sprite_pixels++; break;
        case 10: stats->lensflare_pixels++; break;
        case 11: stats->shadow_pixels++; break;
        case 12: stats->sky_pixels++;
                 stats->cloud_pixels++; break;
        default: stats->sky_pixels++; break;
        }
    }
    tex_cache_free(&cache);
    free(r.zbuf);
    free(r.idbuf);
    return 1;
}

/* Split-screen frame (batch 66): two half-height
 * viewports, player 1 top / player 2 bottom.  Retail
 * evidence: split toggle DAT_0054bd6c with player count
 * DAT_0054bd68 = 2 and multiplayer DAT_0054bd70 = 1;
 * HUD counters 0x004179f0 base 241 for the second
 * player (full frame), i.e. 241 - h/2 inside the bottom
 * half at 640x480; camera user 0/user 1 cockpit lines
 * in asc/multi mdl files (user 1 commented in shipped
 * data).  Viewport split/divider row are inference. */
int render_scene_split(Vm *vm, const char *app_root,
                       const RenderEnv *env,
                       const double cam1_pos[3],
                       const double cam1_forward[3],
                       const double cam1_up[3],
                       const VmObject *hide1,
                       const double cam2_pos[3],
                       const double cam2_forward[3],
                       const double cam2_up[3],
                       const VmObject *hide2,
                       const RenderSettings *settings,
                       RenderImage *out, RenderStats *stats)
{
    RenderImage half;
    RenderSettings s1, s2;
    RenderStats st;
    int hh = out->h / 2, ok;
    long *acc = (long *)stats;
    long *add = (long *)&st;
    size_t k, nfields = sizeof(RenderStats) / sizeof(long);
    if (hh < 8 || out->w < 8)
        return 0;
    memset(stats, 0, sizeof *stats);
    if (settings) {
        s1 = *settings;
        s2 = *settings;
    } else {
        memset(&s1, 0, sizeof s1);
        memset(&s2, 0, sizeof s2);
    }
    s1.hud_hero = vm->hero;
    s1.hud_base = 0;
    s2.hud_hero = vm->hero2;
    s2.hud_base = 241 - hh; /* retail base 241 full-frame */
    if (s2.hud_base < 0)
        s2.hud_base = 0;
    memset(&half, 0, sizeof half);
    if (!render_image_alloc(&half, out->w, hh))
        return 0;
    ok = render_scene(vm, app_root, env, cam1_pos,
                      cam1_forward, cam1_up, hide1, &s1,
                      &half, &st);
    if (ok) {
        memcpy(out->rgb, half.rgb,
               (size_t)out->w * (size_t)hh * 3);
        for (k = 0; k < nfields; k++)
            acc[k] += add[k];
        ok = render_scene(vm, app_root, env, cam2_pos,
                          cam2_forward, cam2_up, hide2,
                          &s2, &half, &st);
    }
    if (ok) {
        memcpy(out->rgb + (size_t)out->w * (size_t)hh * 3,
               half.rgb, (size_t)out->w * (size_t)hh * 3);
        for (k = 0; k < nfields; k++)
            acc[k] += add[k];
        /* Divider row between the halves (inference). */
        memset(out->rgb + (size_t)out->w * (size_t)hh * 3,
               0, (size_t)out->w * 3);
    }
    render_image_free(&half);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Batch 49: debug toggles, flash fade, caps decode/dump.
 * Retail: 0x00414090 (debug-key render toggles, gated by a
 * debug flag in the frame function), 0x0041e900 (player
 * flash fade), 0x0041ed00 + 0x0041ebc0 (capability decode),
 * 0x0041ef30 (caps dump).  Clean-room from behaviour. */

void render_debug_toggle(RenderSettings *settings, int which)
{
    if (!settings->fill_mode)
        settings->fill_mode = 3;
    if (!settings->shade_mode)
        settings->shade_mode = 2;
    if (!settings->filter_mode)
        settings->filter_mode = 2;
    switch (which) {
    case 0: /* fill: 3 -> 1 -> 2 -> 3 (retail wraps at 3) */
        settings->fill_mode = settings->fill_mode >= 3
            ? 1 : settings->fill_mode + 1;
        break;
    case 1: /* shade: flat 1 <-> gouraud 2 */
        settings->shade_mode = settings->shade_mode == 1 ? 2 : 1;
        break;
    case 2: /* filter: 1 -> 2 -> 4 -> 6 -> 1 */
        settings->filter_mode = settings->filter_mode == 1 ? 2
            : settings->filter_mode == 2 ? 4
            : settings->filter_mode == 4 ? 6 : 1;
        break;
    }
}

void render_flash_fade(unsigned int flash[2])
{
    int i, k;
    for (i = 0; i < 2; i++) {
        unsigned int v = flash[i], out = 0;
        if (!v)
            continue;
        for (k = 0; k < 4; k++) {
            int byte = (int)((v >> (k * 8)) & 0xff) - 0x10;
            if (byte < 0)
                byte = 0;
            out |= (unsigned int)byte << (k * 8);
        }
        flash[i] = out;
    }
}

unsigned int render_caps_decode(const RenderCaps *caps,
                                unsigned int flags,
                                int *additive_unable)
{
    unsigned int disable = caps->disable;
    /* Texture-memory gate (0x0041ebc0 tail): below the
     * threshold the low-memory disable bit is forced. */
    if (caps->texture_mem < 0x3f0000)
        disable |= 4;
    flags = (caps->caps_a >> 1 & 0x2000) |
            (caps->caps_a & 0x1000) | (flags & 0xffffcfff);
    if ((caps->caps_a & 0x2000) && !(disable & 8))
        flags |= 0x800;             /* alphastipple */
    if ((caps->caps_b & 2) && !(disable & 2))
        flags |= 0x10000;           /* bilinear */
    if ((caps->caps_b & 8) && !(disable & 4))
        flags |= 0x40000;           /* mipmap */
    if ((caps->caps_b & 0x20) && !(disable & 0x100) &&
        !(disable & 4))
        flags |= 0x20000;           /* trilinear */
    if ((caps->caps_c & 0x80) && !(disable & 1))
        flags |= 1;                 /* fog */
    if (caps->caps_d & 0x20)
        flags |= 0x100;
    if (caps->caps_e & 0x80)
        flags |= 0x80000;           /* zalways */
    if (caps->caps_e & 8)
        flags |= 0x100000;          /* zlessequal */
    if (caps->caps_d & 1)
        flags |= 0x80;              /* perspective correction */
    if (additive_unable)
        *additive_unable = 0;
    if (!(caps->caps_f & 2) || !(caps->caps_g & 2)) {
        if (additive_unable)
            *additive_unable = 1;
    } else {
        flags |= 0x200;             /* additive blend */
    }
    if (!(caps->caps_f & 0x10) || !(caps->caps_g & 0x20))
        flags &= ~0x400u;           /* inverse blend */
    else
        flags |= 0x400;
    if (!caps->palettize_ok)
        flags &= ~0x40u;            /* palettization */
    else
        flags |= 0x40;
    return flags;
}

int render_caps_dump(unsigned int flags, long switch_secs,
                     long game_secs, int game_centis,
                     char *buf, int cap)
{
    static const struct { const char *label; unsigned int bit; }
    lines[] = {
        { "\npalettization", 0x40 },
        { "\nperspective correction", 0x80 },
        { "\nadditive blend", 0x200 },
        { "\ninverse blend", 0x400 },
        { "\nfog", 1 },
        { "\nmipmap", 0x40000 },
        { "\nbilinear", 0x10000 },
        { "\ntrilinear", 0x20000 },
    };
    int n = 0, i;
    if (cap <= 0)
        return 0;
    buf[0] = '\0';
    n += snprintf(buf + n, (size_t)(cap - n), "\ncaps\n\n");
    for (i = 0; i < 8; i++) {
        n += snprintf(buf + n, (size_t)(cap - n), "%s%s",
                      lines[i].label,
                      flags & lines[i].bit ? " ok" : "");
        if (n >= cap)
            return cap - 1;
    }
    n += snprintf(buf + n, (size_t)(cap - n), "\nsound %s%s%s",
                  flags & 8 ? " on" : "",
                  flags & 0x10 ? " 3d" : "",
                  flags & 0x20 ? " A3d" : "");
    n += snprintf(buf + n, (size_t)(cap - n),
                  "\nlens flare%s\nsky%s\nzalways%s\n"
                  "zlessequal%s\nalphastipple%s",
                  flags & 2 ? " ok" : "", flags & 4 ? " ok" : "",
                  flags & 0x80000 ? " ok" : "",
                  flags & 0x100000 ? " ok" : "",
                  flags & 0x800 ? " ok" : "");
    n += snprintf(buf + n, (size_t)(cap - n),
                  "time since switch on %ld : %ld : %ld\n",
                  switch_secs / 3600, switch_secs / 60 % 60,
                  switch_secs % 60);
    n += snprintf(buf + n, (size_t)(cap - n),
                  "time since game on %ld : %ld : %ld:%d\n",
                  game_secs / 3600, game_secs / 60 % 60,
                  game_secs % 60, game_centis % 100);
    return n < cap ? n : cap - 1;
}

/* ------------------------------------------------------------------ */
/* Batch 50: D3DApp texture/page machinery. */

void render_dirty_full(RenderRect rects[3], int w, int h)
{
    int i;
    for (i = 0; i < 3; i++) {
        rects[i].l = 0;
        rects[i].t = 0;
        rects[i].r = w;
        rects[i].b = h;
    }
}

int render_dirty_copy(RenderRect *dst, const RenderRect *src,
                      int n)
{
    int i;
    for (i = 0; i < n; i++)
        dst[i] = src[i];
    return n;
}

int render_dirty_merge(RenderRect *out, const RenderRect *a,
                       int na, const RenderRect *b, int nb)
{
    /* Retail caps its scratch at 20 rects (0x140 bytes). */
    RenderRect rects[20];
    int valid[20];
    int n = na + nb, i, j, count = 0;
    if (n > 20)
        n = 20;
    for (i = 0; i < n; i++) {
        rects[i] = i < na ? a[i] : b[i - na];
        if (i < na)
            valid[i] = !((rects[i].l == 0 && rects[i].r == 0) ||
                         (rects[i].t == 0 && rects[i].b == 0) ||
                         rects[i].r < rects[i].l ||
                         rects[i].b < rects[i].t);
        else
            valid[i] = rects[i].r >= rects[i].l &&
                       rects[i].b >= rects[i].t;
    }
    for (i = 0; i + 1 < n; i++) {
        int merged;
        if (!valid[i])
            continue;
        do {
            merged = 0;
            for (j = i + 1; j < n; j++) {
                RenderRect *x = &rects[i], *y = &rects[j];
                int xover = x->l < y->l ? y->l <= x->r
                                         : x->l <= y->r;
                int yover = x->t < y->t ? y->t <= x->b
                                         : x->t <= y->b;
                if (!valid[j] || !xover || !yover)
                    continue;
                if (y->l < x->l) x->l = y->l;
                if (y->t < x->t) x->t = y->t;
                if (y->r > x->r) x->r = y->r;
                if (y->b > x->b) x->b = y->b;
                valid[j] = 0;
                merged = 1;
                break;
            }
        } while (merged);
    }
    for (i = 0; i < n; i++)
        if (valid[i])
            count++;
    if (count < 11) {
        int k = 0;
        for (i = 0; i < n; i++)
            if (valid[i])
                out[k++] = rects[i];
        return k;
    }
    for (i = 0; i < n; i++)
        if (valid[i])
            break;
    out[0] = rects[i];
    for (i++; i < n; i++) {
        if (!valid[i])
            continue;
        if (rects[i].l < out[0].l) out[0].l = rects[i].l;
        if (rects[i].t < out[0].t) out[0].t = rects[i].t;
        if (rects[i].r > out[0].r) out[0].r = rects[i].r;
        if (rects[i].b > out[0].b) out[0].b = rects[i].b;
    }
    return 1;
}

int render_pick_driver(const RenderDriver *drivers, int n,
                       unsigned int mask)
{
    int i, best = -1;
    for (i = 0; i < n; i++)
        if (drivers[i].mask & mask) {
            best = i;
            break;
        }
    if (best < 0)
        return -100;
    for (i = 0; i < n; i++) {
        if (!(drivers[i].mask & mask))
            continue;
        if ((drivers[i].hardware && !drivers[best].hardware) ||
            (drivers[i].hardware == drivers[best].hardware &&
             drivers[i].mode_compat &&
             !drivers[best].mode_compat))
            best = i;
    }
    return best;
}

int render_pick_mode(const RenderMode *modes, int n,
                     unsigned int mask)
{
    int i, first = -1;
    for (i = 0; i < n; i++)
        if (modes[i].mask & mask) {
            first = i;
            break;
        }
    if (first < 0)
        return -100;
    for (i = first; i < n; i++)
        if ((modes[i].mask & mask) && modes[i].w == 640 &&
            modes[i].h == 480 && modes[i].bpp == 16)
            return i;
    return first;
}

int render_mark_modes(const RenderDriver *driver,
                      const RenderMode *modes, int n,
                      int *compat, int current)
{
    int i;
    for (i = 0; i < n; i++)
        compat[i] = (driver->mask & modes[i].mask) != 0;
    return current >= 0 && current < n ? compat[current] : 0;
}

int render_choose_driver_mode(const RenderDriver *drivers,
                              int ndrivers,
                              const RenderMode *modes,
                              int nmodes, int windowable,
                              int rgb_ok, int *driver,
                              int *mode)
{
    /* Retail requests: mode -24 = window, -25 = any;
     * driver -25 = any.  The compatibility masks retail
     * passes are register-dropped in evidence, so any-
     * driver/any-mode use an all-bits mask (inference);
     * the windowable and rgb arms are evidenced. */
    if (*mode == -24 && !windowable)
        return 0;
    if (*driver == -25) {
        *driver = render_pick_driver(drivers, ndrivers, ~0u);
        if (*driver == -100)
            return 0;
    }
    if (*driver < 0 || *driver >= ndrivers)
        return 0;
    if (*mode == -25) {
        if (windowable && rgb_ok && drivers[*driver].mask)
            *mode = -24;
        else {
            *mode = render_pick_mode(modes, nmodes,
                                     drivers[*driver].mask);
            if (*mode == -100)
                return 0;
        }
    } else if (*mode != -24) {
        if (*mode < 0 || *mode >= nmodes ||
            !(drivers[*driver].mask & modes[*mode].mask))
            return 0;
    }
    return 1;
}

int render_scene_begin(RenderSceneGate *gate)
{
    if (!gate->device || gate->depth == 0)
        return 0;
    gate->depth--;
    return 1;
}

int render_scene_end(RenderSceneGate *gate)
{
    if (!gate->device)
        return 0;
    gate->depth++;
    return 1;
}

static int mask_shift(unsigned int mask)
{
    int s = 0;
    while (mask && !(mask & 1)) {
        mask >>= 1;
        s++;
    }
    return s;
}

int render_convert_rgb(const RenderImage *src, int bpp,
                       unsigned int mask_r,
                       unsigned int mask_g,
                       unsigned int mask_b,
                       unsigned int mask_a,
                       unsigned int texture_flags,
                       unsigned int caps_flags,
                       void *dst, int dst_pitch)
{
    int sr, sg, sb, sa = 0, x, y;
    unsigned int dr, dg, db, da = 0;
    int mode = (int)(texture_flags & 7);
    if (!mask_r || !mask_g || !mask_b)
        return 0;
    if (bpp != 8 && bpp != 16 && bpp != 32)
        return 0;
    sr = mask_shift(mask_r);
    sg = mask_shift(mask_g);
    sb = mask_shift(mask_b);
    dr = 255 / (mask_r >> sr);
    dg = 255 / (mask_g >> sg);
    db = 255 / (mask_b >> sb);
    if (mask_a) {
        sa = mask_shift(mask_a);
        da = 255 / (mask_a >> sa);
    }
    for (y = 0; y < src->h; y++) {
        const unsigned char *row = src->rgb + (size_t)y * src->w * 3;
        unsigned char *drow = (unsigned char *)dst +
                              (size_t)y * dst_pitch;
        for (x = 0; x < src->w; x++) {
            int r = row[x * 3], g = row[x * 3 + 1],
                b = row[x * 3 + 2];
            unsigned int v;
            if (bpp == 16 && mask_a) {
                int alpha;
                if (r + g + b == 0) {
                    ((unsigned short *)drow)[x] = 0;
                    continue;
                }
                if (mode == 5) {
                    alpha = (int)(sqrt((double)(r * r + g * g +
                                                b * b)) * 0.3);
                    r = g = b = 0;
                } else if (mode == 3)
                    alpha = (int)(sqrt((double)(r * r + g * g +
                                                b * b)) * 0.3);
                else
                    alpha = (int)(sqrt((double)(r * r + g * g +
                                                b * b)) * 0.8);
                if (alpha > 255)
                    alpha = 255;
                if (caps_flags & 0x20000000u) {
                    if (mode == 2 || mode == 3) {
                        int m = r > g ? r : g;
                        if (b > m)
                            m = b;
                        r = (int)(r * (255.0 / m));
                        g = (int)(g * (255.0 / m));
                        b = (int)(b * (255.0 / m));
                    }
                } else {
                    r = (int)(42.5 - (int)(r * -0.8333333));
                    g = (int)(42.5 - (int)(g * -0.8333333));
                    b = (int)(42.5 - (int)(b * -0.8333333));
                }
                v = ((unsigned)(r / (int)dr) << sr) |
                    ((unsigned)(g / (int)dg) << sg) |
                    ((unsigned)(b / (int)db) << sb) |
                    ((unsigned)(alpha / (int)da) << sa);
                ((unsigned short *)drow)[x] = (unsigned short)v;
                continue;
            }
            if (bpp == 16 && mode != 0 &&
                (caps_flags & 0x800u)) {
                if (mode == 6) {
                    if (r + g + b != 0) {
                        r = r / 2 + 128;
                        g = g / 2 + 128;
                        b = b / 2 + 128;
                    }
                } else {
                    double len = sqrt((double)(r * r + g * g +
                                                b * b));
                    if (len != 0 && len < 80) {
                        r = (int)(r * (80.0 / len));
                        g = (int)(g * (80.0 / len));
                        b = (int)(b * (80.0 / len));
                    }
                }
            }
            v = ((unsigned)(r / (int)dr) << sr) |
                ((unsigned)(g / (int)dg) << sg) |
                ((unsigned)(b / (int)db) << sb);
            if (bpp == 8)
                drow[x] = (unsigned char)v;
            else if (bpp == 16)
                ((unsigned short *)drow)[x] = (unsigned short)v;
            else
                ((unsigned int *)drow)[x] = v;
        }
    }
    return 1;
}

int render_palette_build(const RenderImage *src, int cap,
                         unsigned int *palette, int *count)
{
    int i, n = 0;
    *count = 0;
    for (i = 0; i < src->w * src->h; i++) {
        unsigned int c = ((unsigned)src->rgb[i * 3] << 16) |
                         ((unsigned)src->rgb[i * 3 + 1] << 8) |
                         src->rgb[i * 3 + 2];
        int j;
        for (j = 0; j < n; j++)
            if (palette[j] == c)
                break;
        if (j == n) {
            n++;
            if (cap < n) {
                *count = n - 1;
                return 0;
            }
            palette[j] = c;
            *count = n;
        }
    }
    return n;
}

int render_palettise(const RenderImage *src,
                     const unsigned int *palette, int count,
                     int cap, unsigned char *dst,
                     int dst_pitch)
{
    int x, y;
    for (y = 0; y < src->h; y++)
        for (x = 0; x < src->w; x++) {
            const unsigned char *p =
                src->rgb + ((size_t)y * src->w + x) * 3;
            unsigned int c = ((unsigned)p[0] << 16) |
                             ((unsigned)p[1] << 8) | p[2];
            int j;
            for (j = 0; j < count; j++)
                if (palette[j] == c)
                    break;
            if (j == count)
                return 0;
            dst[(size_t)y * dst_pitch + x] =
                (unsigned char)j;
        }
    return cap >= count;
}

/* ------------------------------------------------------------------ */
/* Batch 51: D3D device cluster head (0x424000/0x427000) */

int render_depth_mask(int bpp)
{
    switch (bpp) {
    case 1: return 0x4000;
    case 2: return 0x2000;
    case 4: return 0x1000;
    case 8: return 0x800;
    case 16: return 0x400;
    case 24: return 0x200;
    case 32: return 0x100;
    default: return -100;
    }
}

int render_pick_palettised_format(const RenderTexFormat *fmts,
                                  int n, int force16)
{
    int i;
    if (force16)
        return -1;
    for (i = 0; i < n; i++)
        if (fmts[i].field20 == 1 && (fmts[i].flags & 0x20))
            return i;
    return -1;
}

static int tex_counts_match(const RenderTexFormat *f,
                            const int want[5], int first)
{
    int i;
    for (i = first; i < 5; i++)
        if (f->counts[i] != want[i])
            return 0;
    return 1;
}

int render_pick_rgb_format(const RenderTexFormat *fmts, int n)
{
    static const int want565[5] = { 0, 5, 5, 6, 0 };
    static const int want555[5] = { 0, 5, 5, 5, 0 };
    int i;
    for (i = 0; i < n; i++)
        if (tex_counts_match(&fmts[i], want565, 0))
            return i;
    for (i = 0; i < n; i++)
        if (tex_counts_match(&fmts[i], want555, 0))
            return i;
    return -1;
}

int render_pick_alpha_format(const RenderTexFormat *fmts, int n)
{
    static const int want4444[5] = { 0, 4, 4, 4, 4 };
    static const int want1555[5] = { 0, 5, 5, 5, 1 };
    int i;
    for (i = 0; i < n; i++)
        if (tex_counts_match(&fmts[i], want4444, 1))
            return i;
    for (i = 0; i < n; i++)
        if (tex_counts_match(&fmts[i], want1555, 1))
            return i;
    return -1;
}

int render_driver_enum_add(RenderDriverInfo *drivers, int *count,
                           const unsigned int guid[4],
                           const char *name,
                           const char *description,
                           const unsigned int *hw_caps,
                           const unsigned int *sw_caps,
                           int skip_hardware, int window_ok,
                           int depth_bpp)
{
    RenderDriverInfo *d;
    const unsigned int *caps;
    if (hw_caps && skip_hardware)
        return 1;
    if (*count >= 5)
        return 0;
    d = &drivers[*count];
    memset(d, 0, sizeof *d);
    memcpy(d->guid, guid, sizeof d->guid);
    snprintf(d->description, sizeof d->description, "%s",
             description ? description : "");
    snprintf(d->name, sizeof d->name, "%s", name ? name : "");
    d->hardware = hw_caps != NULL;
    caps = hw_caps ? hw_caps : sw_caps;
    if (caps)
        memcpy(d->caps, caps, sizeof d->caps);
    d->flag_a = (int)(d->caps[33] & 1u);
    d->flag_b = d->caps[40] != 0;
    d->flag_c = (render_depth_mask(depth_bpp) &
                 (int)d->caps[39]) != 0;
    if (!window_ok)
        d->flag_c = 0;
    (*count)++;
    return *count != 5;
}

int render_resize_action(int minimized, int fullscreen,
                         int w, int h, int cur_w, int cur_h,
                         int *clamped_w, int *clamped_h)
{
    if (minimized)
        return 2;
    if (fullscreen)
        return 0;
    if (w < 50)
        w = 50;
    if (h < 50)
        h = 50;
    if (clamped_w)
        *clamped_w = w;
    if (clamped_h)
        *clamped_h = h;
    if (cur_w < w || cur_h < h ||
        w < cur_w / 2 || h < cur_h / 2)
        return 1;
    return 0;
}

int render_dialog_preset(int saved, int count, int fallback)
{
    if (saved < 0 || count <= saved)
        return fallback;
    return saved;
}

int render_dialog_result(int confirmed, int choice,
                         int preset, int *saved)
{
    if (!confirmed)
        return -25;
    if (saved)
        *saved = preset;
    return choice - 1;
}

void render_switches_defaults(RenderSwitches *sw)
{
    unsigned int f = sw->features;
    unsigned int u = (f & 0x705fffffu) | 0x40003eu;
    sw->misc &= ~6u;
    sw->features = (u & 0xffff00ffu) | (f & 0xff00u) |
                   0x20008000u;
    sw->auto_blend = 1;
    sw->no3dx = 1;
    sw->notsc = 1;
    sw->unknown = 0;
}

int render_parse_switch(RenderSwitches *sw, const char *token)
{
    unsigned int *feat = &sw->features;
    unsigned int *dis = &sw->disable;
    unsigned int *misc = &sw->misc;
    if (!strcmp(token, "notfullscreen"))
        *feat &= ~0x400000u;
    else if (!strcmp(token, "emulation"))
        ; /* retail: recognised, no state change */
    else if (!strcmp(token, "screenmode"))
        *feat |= 0x800000u;
    else if (!strcmp(token, "quickbreak"))
        *feat |= 0x1000000u;
    else if (!strcmp(token, "debug"))
        *feat |= 0x4000000u;
    else if (!strcmp(token, "alpha"))
        *feat |= 0x8000000u;
    else if (!strcmp(token, "invalpha"))
        *feat |= 0x10000000u;
    else if (!strcmp(token, "8mb"))
        sw->texture_mem = 0x800000u;
    else if (!strcmp(token, "4mb"))
        sw->texture_mem = 0x400000u;
    else if (!strcmp(token, "3mb"))
        sw->texture_mem = 0x300000u;
    else if (!strcmp(token, "2mb"))
        sw->texture_mem = 0x200000u;
    else if (!strcmp(token, "1.5mb"))
        sw->texture_mem = 0x180000u;
    else if (!strcmp(token, "1mb"))
        sw->texture_mem = 0x100000u;
    else if (!strcmp(token, "1b"))
        sw->texture_mem = 1;
    else if (!strcmp(token, "reducedtexture"))
        *feat |= 0x80000000u;
    else if (!strcmp(token, "nolensflare"))
        *feat &= ~2u;
    else if (!strcmp(token, "nosky"))
        *feat &= ~4u;
    else if (!strcmp(token, "framerate"))
        *feat |= 0x200000u;
    else if (!strcmp(token, "fileout"))
        *feat |= 0x2000000u;
    else if (!strcmp(token, "mouse"))
        *misc |= 2u;
    else if (!strcmp(token, "resetoptions"))
        *misc |= 4u;
    else if (!strcmp(token, "no3dsound"))
        *feat &= ~0x10u;
    else if (!strcmp(token, "noa3d"))
        *feat &= ~0x20u;
    else if (!strcmp(token, "nosound"))
        *feat &= ~8u;
    else if (!strcmp(token, "alias"))
        *feat |= 0x4000u;
    else if (!strcmp(token, "nodither"))
        *feat &= ~0x8000u;
    else if (!strcmp(token, "noalphastipple"))
        *dis |= 8u;
    else if (!strcmp(token, "nomipmap"))
        *dis |= 4u;
    else if (!strcmp(token, "nobilinear"))
        *dis |= 0x102u;
    else if (!strcmp(token, "notrilinear"))
        *dis |= 0x100u;
    else if (!strcmp(token, "nofog"))
        *dis |= 1u;
    else if (!strcmp(token, "nolighting"))
        *dis |= 0x10u;
    else if (!strcmp(token, "lowdef"))
        *dis |= 0x200u;
    else if (!strcmp(token, "noshadows"))
        *dis |= 0x20u;
    else if (!strcmp(token, "nocd"))
        *dis |= 0x40u;
    else if (!strcmp(token, "nonetwork"))
        *dis |= 0x80u;
    else if (!strcmp(token, "gameindex"))
        sw->game_flags |= 0x200u;
    else if (!strcmp(token, "renewfile"))
        sw->game_flags |= 0x80u;
    else if (!strcmp(token, "notauto"))
        sw->auto_blend = 0;
    else if (!strcmp(token, "no3dx"))
        sw->no3dx = 0;
    else if (!strcmp(token, "notsc"))
        sw->notsc = 0;
    else if (!strcmp(token, "16bit"))
        *misc |= 8u;
    else if (!strcmp(token, "primary"))
        *dis = (*dis & ~0x800u) | 0x400u;
    else if (!strcmp(token, "secondary"))
        *dis = (*dis & ~0x400u) | 0x800u;
    else if (!strcmp(token, "nonbright"))
        *feat &= ~0x20000000u;
    else {
        sw->unknown++;
        return 0;
    }
    return 1;
}

void render_switches_finish(RenderSwitches *sw)
{
    /* Retail tail after the token loop: fullscreen
     * clears the mouse bit. */
    if (sw->features & 0x400000u)
        sw->misc &= ~2u;
}

/* ------------------------------------------------------------------ */
/* Batch 52: device cluster finish (0x426000/0x422000/0x423000) */

int render_pick_display_mode(const RenderMode *modes, int n)
{
    int i, pick = 0;
    if (n <= 0)
        return -1;
    for (i = 0; i < n; i++)
        if (modes[i].w == 640 && modes[i].h == 480 &&
            modes[i].bpp == 16)
            pick = i;
    return pick;
}

void render_surface_desc_init(unsigned int desc[27])
{
    memset(desc, 0, 27 * sizeof desc[0]);
    desc[0] = 0x6c;
}

unsigned int render_create_surface_caps(unsigned int caps,
                                        int system_memory)
{
    if (system_memory)
        caps |= 0x800u;
    return caps;
}

void render_surface_caps(int fullscreen, int triple,
                         int system_memory,
                         unsigned int *front_caps,
                         unsigned int *back_caps)
{
    if (fullscreen) {
        *front_caps = 0x2218u | (triple ? 0x4000u : 0u);
        *back_caps = *front_caps;
    } else {
        *front_caps = 0x200u;
        *back_caps = 0x2840u | (triple ? 0x3800u : 0u);
    }
    if (system_memory)
        *back_caps |= 0x800u;
}

void render_surface_size_clamp(int w, int h, int *out_w,
                               int *out_h)
{
    *out_w = w < 50 ? 50 : w;
    *out_h = h < 50 ? 50 : h;
}

void render_palette_flags(int fullscreen,
                          unsigned char flags[256])
{
    int i, reserved = fullscreen ? 1 : 10;
    for (i = 0; i < 256; i++)
        flags[i] = (i < reserved || i >= 256 - reserved)
            ? 0x40 : 1;
}

int render_zbuffer_depth(unsigned int caps_mask)
{
    if (caps_mask & 0x100u)
        return 32;
    if (caps_mask & 0x200u)
        return 24;
    if (caps_mask & 0x400u)
        return 16;
    if (caps_mask & 0x800u)
        return 8;
    return 0;
}

unsigned int render_zbuffer_caps(int hardware)
{
    return 0x20800u | (hardware ? 0x3800u : 0u);
}

int render_texreg_add(RenderTexRegistry *reg, const char *name,
                      int load_enabled, int load_ok)
{
    if (reg->count >= 0x77)
        return -1;
    if (name && name[0]) {
        snprintf(reg->names[reg->count],
                 sizeof reg->names[0], "%s", name);
        if (load_enabled && reg->loaded == reg->count) {
            if (!load_ok) {
                reg->names[reg->count][0] = '\0';
                return 0;
            }
            reg->loaded++;
        }
    }
    reg->count++;
    return 1;
}

void render_texreg_set_handles(RenderTexRegistry *reg, int clear)
{
    int i;
    clear = clear != 0;
    if (clear == reg->handles_cleared)
        return;
    reg->handles_cleared = clear;
    if (!clear)
        memcpy(reg->handles, reg->saved_handles,
               sizeof reg->handles);
    else
        for (i = 0; i < reg->count && i < 120; i++)
            reg->handles[i] = 0;
}

void render_state_triple_set(int cur[3], const int *src,
                             int rendering_ok,
                             int *restore_needed)
{
    if (src && src != cur) {
        cur[0] = src[0];
        cur[1] = src[1];
        cur[2] = src[2];
    }
    if (restore_needed)
        *restore_needed = rendering_ok != 0;
}

void render_state_triple_get(const int cur[3], int dst[3])
{
    dst[0] = cur[0];
    dst[1] = cur[1];
    dst[2] = cur[2];
}

int render_clear_flags(int third, unsigned int param)
{
    return (third == 3 && !(param & 2u)) ? 2 : 3;
}

int render_present_rects(RenderRect *out, const RenderRect *a,
                         int na, const RenderRect *b, int nb,
                         int origin_x, int origin_y)
{
    int i, n = render_dirty_merge(out, a, na, b, nb);
    for (i = 0; i < n; i++) {
        out[i].l += origin_x;
        out[i].r += origin_x;
        out[i].t += origin_y;
        out[i].b += origin_y;
    }
    return n;
}

int render_wndproc_action(unsigned int msg, int active,
                          int fullscreen, int rendering_ok,
                          int palette_ok, int win_w, int win_h,
                          int mode_w, int mode_h,
                          int *handled, int minmax[4])
{
    (void)rendering_ok; /* paint presents only when ok;
                           the caller gates on it */
    *handled = 0;
    if (minmax)
        minmax[0] = minmax[1] = minmax[2] = minmax[3] = -1;
    if (!active)
        return 0;
    switch (msg) {
    case 0x0f: /* WM_PAINT */
        *handled = 1;
        return 1;
    case 3: /* WM_MOVE */
        return 2;
    case 5: /* WM_SIZE */
        return 3;
    case 6: /* WM_ACTIVATE: restore palette */
        return palette_ok ? 4 : 0;
    case 0x20: /* WM_SETCURSOR */
        if (!fullscreen)
            return 0;
        *handled = 1;
        return 5;
    case 0x1c: /* WM_ACTIVATEAPP */
        return 6;
    case 0x24: /* WM_GETMINMAXINFO */
        if (minmax) {
            if (fullscreen) {
                minmax[0] = mode_w;
                minmax[1] = mode_h;
                minmax[2] = mode_w;
                minmax[3] = mode_h;
            } else {
                minmax[0] = win_w;
                minmax[1] = win_h;
            }
        }
        return 7;
    case 0x85: /* WM_NCPAINT */
        return fullscreen ? 9 : 0;
    case 0x216: /* WM_MOVING */
        if (!fullscreen)
            return 0;
        *handled = 1;
        return 8;
    default:
        return 0;
    }
}

const char *render_error_string(unsigned int hr)
{
    static const struct {
        unsigned int code;
        const char *text;
    } table[] = {
    { 0x00000000u, "No error." },
    { 0x80004001u, "Action not supported." },
    { 0x80004005u, "Generic failure." },
    { 0x8007000eu, "DirectDraw does not have enough memory to perform the operation." },
    { 0x80070057u, "One or more of the parameters passed to the function are incorrect." },
    { 0x88760005u, "This object is already initialized." },
    { 0x8876000au, "This surface can not be attached to the requested surface." },
    { 0x88760014u, "This surface can not be detached from the requested surface." },
    { 0x88760028u, "Support is currently not available." },
    { 0x88760037u, "An exception was encountered while performing the requested operation." },
    { 0x8876005au, "Height of rectangle provided is not a multiple of reqd alignment." },
    { 0x8876005fu, "Unable to match primary surface creation request with existing primary surface." },
    { 0x88760064u, "One or more of the caps bits passed to the callback are incorrect." },
    { 0x8876006eu, "DirectDraw does not support the provided cliplist." },
    { 0x88760078u, "DirectDraw does not support the requested mode." },
    { 0x88760082u, "DirectDraw received a pointer that was an invalid DIRECTDRAW object." },
    { 0x88760091u, "The pixel format was invalid as specified." },
    { 0x88760096u, "Rectangle provided was invalid." },
    { 0x887600a0u, "Operation could not be carried out because one or more surfaces are locked." },
    { 0x887600aau, "There is no 3D present." },
    { 0x887600b4u, "Operation could not be carried out because there is no alpha accleration hardware present or available." },
    { 0x887600cdu, "No cliplist available." },
    { 0x887600d2u, "Operation could not be carried out because there is no color conversion hardware present or available." },
    { 0x887600d4u, "Create function called without DirectDraw object method SetCooperativeLevel being called." },
    { 0x887600d7u, "Surface doesn't currently have a color key" },
    { 0x887600dcu, "Operation could not be carried out because there is no hardware support of the destination color key." },
    { 0x887600e1u, "Operation requires the application to have exclusive mode but the application does not have exclusive mode." },
    { 0x887600e6u, "Flipping visible surfaces is not supported." },
    { 0x887600f0u, "There is no GDI present." },
    { 0x887600fau, "Operation could not be carried out because there is no hardware present or available." },
    { 0x887600ffu, "Requested item was not found." },
    { 0x88760104u, "Operation could not be carried out because there is no overlay hardware present or available." },
    { 0x88760118u, "Operation could not be carried out because there is no appropriate raster op hardware present or available." },
    { 0x88760122u, "Operation could not be carried out because there is no rotation hardware present or available." },
    { 0x88760136u, "Operation could not be carried out because there is no hardware support for stretching." },
    { 0x8876013cu, "DirectDrawSurface is not in 4 bit color palette and the requested operation requires 4 bit color palette." },
    { 0x8876013du, "DirectDrawSurface is not in 4 bit color index palette and the requested operation requires 4 bit color index palette." },
    { 0x88760140u, "DirectDrawSurface is not in 8 bit color mode and the requested operation requires 8 bit color." },
    { 0x8876014au, "Operation could not be carried out because there is no texture mapping hardware present or available." },
    { 0x8876014fu, "Operation could not be carried out because there is no hardware support for vertical blank synchronized operations." },
    { 0x88760154u, "Operation could not be carried out because there is no hardware support for zbuffer blitting." },
    { 0x8876015eu, "Overlay surfaces could not be z layered based on their BltOrder because the hardware does not support z layering of overlays." },
    { 0x88760168u, "The hardware needed for the requested operation has already been allocated." },
    { 0x8876017cu, "DirectDraw does not have enough memory to perform the operation." },
    { 0x8876017eu, "The hardware does not support clipped overlays." },
    { 0x88760180u, "Can only have ony color key active at one time for overlays." },
    { 0x88760183u, "Access to this palette is being refused because the palette is already locked by another thread." },
    { 0x88760190u, "No src color key specified for this operation." },
    { 0x8876019au, "This surface is already attached to the surface it is being attached to." },
    { 0x887601a4u, "This surface is already a dependency of the surface it is being made a dependency of." },
    { 0x887601aeu, "Access to this surface is being refused because the surface is already locked by another thread." },
    { 0x887601b8u, "Access to surface refused because the surface is obscured." },
    { 0x887601c2u, "Access to this surface is being refused because the surface memory is gone. The DirectDrawSurface object representing this surface should have Restore called on it." },
    { 0x887601ccu, "The requested surface is not attached." },
    { 0x887601d6u, "Height requested by DirectDraw is too large." },
    { 0x887601e0u, "Size requested by DirectDraw is too large, but the individual height and width are OK." },
    { 0x887601eau, "Width requested by DirectDraw is too large." },
    { 0x887601feu, "FOURCC format requested is unsupported by DirectDraw." },
    { 0x88760208u, "Bitmask in the pixel format requested is unsupported by DirectDraw." },
    { 0x88760219u, "Vertical blank is in progress." },
    { 0x8876021cu, "Informs DirectDraw that the previous Blt which is transfering information to or from this Surface is incomplete." },
    { 0x88760230u, "Rectangle provided was not horizontally aligned on required boundary." },
    { 0x88760231u, "The GUID passed to DirectDrawCreate is not a valid DirectDraw driver identifier." },
    { 0x88760232u, "A DirectDraw object representing this driver has already been created for this process." },
    { 0x88760233u, "A hardware-only DirectDraw object creation was attempted but the driver did not support any hardware." },
    { 0x88760234u, "This process already has created a primary surface." },
    { 0x88760235u, "Software emulation not available." },
    { 0x88760236u, "Region passed to Clipper::GetClipList is too small." },
    { 0x88760237u, "An attempt was made to set a cliplist for a clipper object that is already monitoring an hwnd." },
    { 0x88760238u, "No clipper object attached to surface object." },
    { 0x88760239u, "Clipper notification requires an HWND or no HWND has previously been set as the CooperativeLevel HWND." },
    { 0x8876023au, "HWND used by DirectDraw CooperativeLevel has been subclassed, this prevents DirectDraw from restoring state." },
    { 0x8876023bu, "The CooperativeLevel HWND has already been set. It can not be reset while the process has surfaces or palettes created." },
    { 0x8876023cu, "No palette object attached to this surface." },
    { 0x8876023du, "No hardware support for 16 or 256 color palettes." },
    { 0x8876023eu, "Return if a clipper object is attached to the source surface passed into a BltFast call." },
    { 0x8876023fu, "No blitter hardware present." },
    { 0x88760240u, "No DirectDraw ROP hardware." },
    { 0x88760241u, "Returned when GetOverlayPosition is called on a hidden overlay." },
    { 0x88760242u, "Returned when GetOverlayPosition is called on an overlay that UpdateOverlay has never been called on to establish a destination." },
    { 0x88760243u, "Returned when the position of the overlay on the destination is no longer legal for that destination." },
    { 0x88760244u, "Returned when an overlay member is called for a non-overlay surface." },
    { 0x88760245u, "An attempt was made to set the cooperative level when it was already set to exclusive." },
    { 0x88760246u, "An attempt has been made to flip a surface that is not flippable." },
    { 0x88760247u, "Can't duplicate primary & 3D surfaces, or surfaces that are implicitly created." },
    { 0x88760248u, "Surface was not locked.  An attempt to unlock a surface that was not locked at all, or by this process, has been attempted." },
    { 0x88760249u, "Windows can not create any more DCs." },
    { 0x8876024au, "No DC was ever created for this surface." },
    { 0x8876024bu, "This surface can not be restored because it was created in a different mode." },
    { 0x8876024cu, "This surface can not be restored because it is an implicitly created surface." },
    { 0x8876024du, "The surface being used is not a palette-based surface." },
    { 0x887602bcu, "D3DERR_BADMAJORVERSION" },
    { 0x887602bdu, "D3DERR_BADMINORVERSION" },
    { 0x887602c6u, "D3DERR_EXECUTE_CREATE_FAILED" },
    { 0x887602c7u, "D3DERR_EXECUTE_DESTROY_FAILED" },
    { 0x887602c8u, "D3DERR_EXECUTE_LOCK_FAILED" },
    { 0x887602c9u, "D3DERR_EXECUTE_UNLOCK_FAILED" },
    { 0x887602cau, "D3DERR_EXECUTE_LOCKED" },
    { 0x887602cbu, "D3DERR_EXECUTE_NOT_LOCKED" },
    { 0x887602ccu, "D3DERR_EXECUTE_FAILED" },
    { 0x887602cdu, "D3DERR_EXECUTE_CLIPPED_FAILED" },
    { 0x887602d0u, "D3DERR_TEXTURE_NO_SUPPORT" },
    { 0x887602d1u, "D3DERR_TEXTURE_CREATE_FAILED" },
    { 0x887602d2u, "D3DERR_TEXTURE_DESTROY_FAILED" },
    { 0x887602d3u, "D3DERR_TEXTURE_LOCK_FAILED" },
    { 0x887602d4u, "D3DERR_TEXTURE_UNLOCK_FAILED" },
    { 0x887602d5u, "D3DERR_TEXTURE_LOAD_FAILED" },
    { 0x887602d7u, "D3DERR_TEXTURELOCKED" },
    { 0x887602d8u, "D3DERR_TEXTURE_NOT_LOCKED" },
    { 0x887602dau, "D3DERR_MATRIX_CREATE_FAILED" },
    { 0x887602dbu, "D3DERR_MATRIX_DESTROY_FAILED" },
    { 0x887602dcu, "D3DERR_MATRIX_SETDATA_FAILED" },
    { 0x887602deu, "D3DERR_SETVIEWPORTDATA_FAILED" },
    { 0x887602e4u, "D3DERR_MATERIAL_CREATE_FAILED" },
    { 0x887602e5u, "D3DERR_MATERIAL_DESTROY_FAILED" },
    { 0x887602e6u, "D3DERR_MATERIAL_SETDATA_FAILED" },
    { 0x887602eeu, "D3DERR_LIGHT_SET_FAILED" },
    };
    unsigned int i;
    for (i = 0; i < sizeof table / sizeof table[0]; i++)
        if (table[i].code == hr)
            return table[i].text;
    return "Unrecognized error value.";
}

/* ------------------------------------------------------------------ */
/* Batch 53 helpers (see include/render.h).  Values derived
 * from Ghidra evidence + objdump/.rdata reads; inference
 * labelled in the header. */

int render_tex_register(RenderTexTable *tab, const char *name,
                        int flag_a, int alpha_mode, int level,
                        int flag_b, unsigned int caps)
{
    int i;
    RenderTexEntry *e;
    unsigned int flags;
    for (i = 0; i < tab->count; i++)
        if (!strcmp(tab->entries[i].name, name))
            return i;
    if (tab->count >= 120)
        return -1;
    e = &tab->entries[tab->count];
    snprintf(e->name, sizeof e->name, "%s", name);
    if (alpha_mode == 1 && !(caps & 0x200u))
        alpha_mode = 2;
    e->level = (short)level;
    flags = (e->flags & 0xfed7u & ~7u) |
            (unsigned int)(alpha_mode & 7) |
            (unsigned int)(flag_a & 1) << 3 |
            (unsigned int)(flag_b & 1) << 5;
    e->flags = (unsigned short)flags;
    return tab->count++;
}

int render_tex_estimate(const RenderTexEntry *e,
                        unsigned int caps,
                        int compressed_global)
{
    int base, factor, add, mode = e->flags & 7;
    if (e->level == 0x81)
        base = 0x400;
    else if (e->level == 0x82 || e->level == 1)
        base = 0x1000;
    else
        base = 0x10000;
    if (compressed_global && (e->flags & 0x20))
        base = base * 0x86 / 100;
    factor = 1;
    add = 0;
    if (caps & 0x40u)
        add = 0x200;
    else
        factor = 2;
    if (mode && (mode != 1 || (caps & 0x200u)))
        factor = 2;
    return base * factor + add;
}

int render_tex_trim_count(const RenderTexTable *tab,
                          int free_mem, int need)
{
    int i = tab->count;
    while (free_mem < need) {
        i--;
        if (i < 0)
            return -1;
        free_mem += tab->entries[i].est;
    }
    return i;
}

int render_tex_rescue(RenderTexTable *tab, int first, int need,
                      unsigned int caps, int compressed_global)
{
    static const short thresholds[3] = { 255, 128, 2 };
    int rescued = 0, t, i;
    for (t = 0; t < 3 && rescued <= need; t++) {
        for (i = tab->count - 1; i >= first; i--) {
            RenderTexEntry *e = &tab->entries[i];
            if (e->level < thresholds[t] || rescued > need) {
                e->flags &= (unsigned short)~0xc0u;
                e->est = render_tex_estimate(e, caps,
                                             compressed_global);
            } else {
                e->est >>= 2;
                e->flags |= 0x40;
                rescued += e->est;
            }
        }
    }
    if (rescued > need)
        return rescued;
    for (i = first; i < tab->count; i++) {
        RenderTexEntry *e = &tab->entries[i];
        if (e->level == 0xff && (e->flags & 0xc0)) {
            e->est >>= 2;
            rescued += e->est * 3;
            e->flags = (unsigned short)((e->flags & ~0x40u) |
                                        0x80u);
        }
    }
    return rescued;
}

int render_tex_prefix_match(const char (*prev)[48], int prev_count,
                            const char *const *names, int n)
{
    int i = 0;
    while (i < n && i < prev_count && !strcmp(prev[i], names[i]))
        i++;
    return i;
}

void render_tex_flag_counts(const RenderTexTable *tab,
                            int *compressed, int *in_memory)
{
    int i, c = 0, m = 0;
    for (i = 0; i < tab->count; i++) {
        if (tab->entries[i].flags & 0xc0)
            c++;
        if (tab->entries[i].flags & 0x200)
            m++;
    }
    *compressed = c;
    *in_memory = m;
}

void render_texreg_release_from(RenderTexRegistry *reg, int from)
{
    int i;
    if (from < 0)
        from = 0;
    for (i = from; i < reg->count && i < 120; i++)
        reg->handles[i] = 0;
    reg->count = from;
    reg->loaded = from;
}

void render_texreg_release_all(RenderTexRegistry *reg)
{
    render_texreg_release_from(reg, 0);
}

void render_obj_walk(RenderObjNode *node)
{
    while (node) {
        if (node->cb)
            node->cb(node->data);
        if (node->children)
            render_obj_walk(node->children);
        node = node->next;
    }
}

int render_drawlist_classify(unsigned int type_flags)
{
    if (!(type_flags & 0xfff8u))
        return 0;
    return type_flags == 0xf000u ? 2 : 1;
}

int render_object_far_culled(float view_z, float radius,
                             unsigned int clip_flags,
                             float far_plane)
{
    return (clip_flags & 0x20u) && view_z - radius > far_plane;
}

int render_object_screen_culled(float sx, float sy, float extent,
                                float width, float height)
{
    return sx + extent < 0 || sx - extent > width ||
           sy + extent < 0 || sy - extent > height;
}

void render_cross3(const float a[3], const float b[3],
                   const float c[3], float out[3])
{
    float u[3] = { c[0] - b[0], c[1] - b[1], c[2] - b[2] };
    float v[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
    out[0] = u[1] * v[2] - u[2] * v[1];
    out[1] = u[2] * v[0] - u[0] * v[2];
    out[2] = u[0] * v[1] - u[1] * v[0];
}

int render_rs_z(RenderStatePair *out, int on)
{
    out[0].state = 7;  out[0].value = on ? 1 : 0;
    out[1].state = 14; out[1].value = on ? 1 : 0;
    return 2;
}

int render_rs_alpha_set(RenderStatePair *out, unsigned int caps,
                        int always_full)
{
    int n = 0;
    if (always_full || !(caps & 0x200u)) {
        out[n++] = (RenderStatePair){ 0x13, 5 };
        out[n++] = (RenderStatePair){ 0x14, 6 };
        out[n++] = (RenderStatePair){ 0x15, 4 };
        out[n++] = (RenderStatePair){ 0x1b, 1 };
        out[n++] = (RenderStatePair){ 0x0e, 0 };
    } else {
        out[n++] = (RenderStatePair){ 0x1b, 1 };
        out[n++] = (RenderStatePair){ 0x0e, 0 };
    }
    if (caps & 0x800u)
        out[n++] = (RenderStatePair){ 0x21, 1 };
    return n;
}

int render_rs_alpha_restore(RenderStatePair *out,
                            unsigned int caps,
                            int saved_src, int saved_dest)
{
    int n = 0;
    if (!(caps & 0x200u)) {
        out[n++] = (RenderStatePair){ 0x15, 2 };
        out[n++] = (RenderStatePair){ 0x1b, 0 };
        out[n++] = (RenderStatePair){ 0x13, saved_src };
        out[n++] = (RenderStatePair){ 0x14, saved_dest };
        out[n++] = (RenderStatePair){ 0x0e, 1 };
    } else {
        out[n++] = (RenderStatePair){ 0x1b, 0 };
        out[n++] = (RenderStatePair){ 0x0e, 1 };
    }
    if (caps & 0x800u)
        out[n++] = (RenderStatePair){ 0x21, 0 };
    return n;
}

int render_create_plan(unsigned int flags, int n_drivers,
                       unsigned int disable, unsigned int caps)
{
    int plan = 16 | 32 | 64;    /* palette, zbuffer, viewport */
    if ((flags & 2u) && n_drivers > 1 && !(disable & 0x400u))
        plan |= 1;
    if (flags & 1u)
        plan |= 4 | 2;          /* fullscreen + mode dialog */
    else
        plan |= 8;              /* windowed */
    if (caps & 0x200u)
        plan &= ~32;            /* software: no zbuffer */
    return plan;
}

void render_viewport_rect(int width, int height, float out[8])
{
    out[0] = 0;
    out[1] = 0;
    out[2] = (float)width;
    out[3] = (float)height;
    out[4] = 2.0f;
    out[5] = 1.0f;
    out[6] = -1.0f;
    out[7] = (float)height * 0.5f;
}

static void mesh_normalise(float v[3])
{
    double len = sqrt((double)v[0] * v[0] +
                      (double)v[1] * v[1] +
                      (double)v[2] * v[2]);
    if (len > 0) {
        v[0] = (float)(v[0] / len);
        v[1] = (float)(v[1] / len);
        v[2] = (float)(v[2] / len);
    }
}

int render_wave_grid(int n, float step, float amp, float phase,
                     float uv_scale, RenderMeshVert *verts,
                     unsigned short *indices, int *ntris)
{
    /* Neighbour offsets (0x004ba4f8): cross arms
     * (-1,0),(0,-1),(1,0),(0,1),(-1,0) in (col,row). */
    static const int off[5][2] = {
        { -1, 0 }, { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 }
    };
    int r, c, i, t = 0;
    if (n < 2)
        return 0;
    for (r = 0; r < n; r++)
        for (c = 0; c < n; c++) {
            RenderMeshVert *v = &verts[r * n + c];
            float x = (c - n / 2) * step;
            float z = (r - n / 2) * step;
            v->pos[0] = x;
            v->pos[1] = (float)(sin(c * 6.283185307179586 /
                                    (n - 1) + phase +
                                    r * 3.141592653589793 /
                                    (n - 1)) * amp);
            v->pos[2] = z;
            v->normal[0] = v->normal[1] = v->normal[2] = 0;
            v->uv[0] = x * uv_scale / step;
            v->uv[1] = z * uv_scale / step;
        }
    for (r = 0; r < n; r++)
        for (c = 0; c < n; c++) {
            RenderMeshVert *v = &verts[r * n + c];
            for (i = 0; i < 4; i++) {
                float pa[3], pb[3], cr[3];
                int ca = c + off[i][0], ra = r + off[i][1];
                int cb = c + off[i + 1][0],
                    rb = r + off[i + 1][1];
                /* Neighbour heights use the same sine
                 * even outside the grid (retail). */
                pa[0] = (ca - n / 2) * step;
                pa[2] = (ra - n / 2) * step;
                pa[1] = (float)(sin(ca * 6.283185307179586 /
                                    (n - 1) + phase +
                                    ra * 3.141592653589793 /
                                    (n - 1)) * amp);
                pb[0] = (cb - n / 2) * step;
                pb[2] = (rb - n / 2) * step;
                pb[1] = (float)(sin(cb * 6.283185307179586 /
                                    (n - 1) + phase +
                                    rb * 3.141592653589793 /
                                    (n - 1)) * amp);
                render_cross3(pa, v->pos, pb, cr);
                v->normal[0] += cr[0];
                v->normal[1] += cr[1];
                v->normal[2] += cr[2];
            }
            mesh_normalise(v->normal);
        }
    for (r = 0; r + 1 < n; r++)
        for (c = 0; c + 1 < n; c++) {
            unsigned short a = (unsigned short)(r * n + c);
            unsigned short b = (unsigned short)(a + 1);
            unsigned short d = (unsigned short)(a + n);
            unsigned short e = (unsigned short)(d + 1);
            indices[t++] = e; indices[t++] = b;
            indices[t++] = a;
            indices[t++] = a; indices[t++] = d;
            indices[t++] = e;
        }
    *ntris = t / 3;
    return n * n;
}

int render_hemisphere(int wseg, int hseg, float radius,
                      float u_step, float v_step,
                      RenderMeshVert *verts,
                      unsigned short *indices, int *ntris)
{
    int r, c, t = 0, nv = 0;
    float ucount = 0, vcount = 0;
    if (wseg < 1 || hseg < 2)
        return 0;
    for (r = 0; r < hseg - 1; r++) {
        double lat = 1.5707963267948966 * (r + 1) / (hseg - 1);
        double ring = sin(lat) * radius;
        ucount = 0;
        for (c = 0; c <= wseg; c++) {
            RenderMeshVert *v = &verts[nv++];
            double lon = 6.283185307179586 * c / wseg;
            v->pos[0] = (float)(cos(lon) * ring);
            v->pos[1] = (float)(-cos(lat) * radius);
            v->pos[2] = (float)(sin(lon) * ring);
            v->normal[0] = v->pos[0];
            v->normal[1] = v->pos[1];
            v->normal[2] = v->pos[2];
            v->uv[0] = ucount / wseg;
            v->uv[1] = (vcount + 0.4f) / hseg;
            ucount += u_step;
        }
        vcount += v_step;
    }
    verts[nv].pos[0] = 0;
    verts[nv].pos[1] = -radius;
    verts[nv].pos[2] = 0;
    verts[nv].normal[0] = 0;
    verts[nv].normal[1] = -radius;
    verts[nv].normal[2] = 0;
    verts[nv].uv[0] = 0.5f;
    verts[nv].uv[1] = 0;
    nv++;
    for (r = 0; r + 1 < hseg - 1; r++)
        for (c = 0; c < wseg; c++) {
            unsigned short a =
                (unsigned short)(r * (wseg + 1) + c);
            unsigned short b = (unsigned short)(a + 1);
            unsigned short d = (unsigned short)(a + wseg + 1);
            unsigned short e = (unsigned short)(d + 1);
            indices[t++] = a; indices[t++] = b;
            indices[t++] = d;
            indices[t++] = b; indices[t++] = e;
            indices[t++] = d;
        }
    for (c = 0; c < wseg; c++) {
        indices[t++] = (unsigned short)(nv - 1);
        indices[t++] = (unsigned short)(c + 1);
        indices[t++] = (unsigned short)c;
    }
    *ntris = t / 3;
    return nv;
}

int render_smooth_normals(RenderMeshVert *verts, int nverts,
                          const unsigned short *faces, int nfaces)
{
    int i, j, f;
    if (nverts > 0x400)
        return 0;
    for (i = 0; i < nverts; i++)
        verts[i].normal[0] = verts[i].normal[1] =
            verts[i].normal[2] = 0;
    for (f = 0; f < nfaces; f++) {
        const unsigned short *tri = faces + f * 3;
        float cr[3];
        render_cross3(verts[tri[0]].pos, verts[tri[1]].pos,
                      verts[tri[2]].pos, cr);
        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++)
                verts[tri[i]].normal[j] += cr[j];
    }
    for (i = 0; i < nverts; i++)
        for (j = i + 1; j < nverts; j++) {
            float dot;
            if (verts[i].pos[0] != verts[j].pos[0] ||
                verts[i].pos[1] != verts[j].pos[1] ||
                verts[i].pos[2] != verts[j].pos[2])
                continue;
            dot = verts[i].normal[0] * verts[j].normal[0] +
                  verts[i].normal[1] * verts[j].normal[1] +
                  verts[i].normal[2] * verts[j].normal[2];
            if (dot > 0.18f) {
                float sum[3];
                int k;
                for (k = 0; k < 3; k++)
                    sum[k] = verts[i].normal[k] +
                             verts[j].normal[k];
                for (k = 0; k < 3; k++)
                    verts[i].normal[k] = verts[j].normal[k] =
                        sum[k];
            }
        }
    for (i = 0; i < nverts; i++)
        mesh_normalise(verts[i].normal);
    return 1;
}

static void quad_fill(RenderQuadVert quad[4], unsigned int word,
                      int set_word, float x1, float y1,
                      float x2, float y2)
{
    static const float us[4] = { 0.0625f, 0.08f, 0.08f, 0.0625f };
    static const float vs[4] = { 0.8125f, 0.8125f, 0.85f, 0.85f };
    float xs[4] = { x1, x2, x2, x1 };
    float ys[4] = { y1, y1, y2, y2 };
    int i;
    for (i = 0; i < 4; i++) {
        quad[i].x = xs[i];
        quad[i].y = ys[i];
        quad[i].z = 0;
        quad[i].rhw = 1.0f;
        if (set_word)
            quad[i].word = word;
        quad[i].colour = 0xff000000u;
        quad[i].u = us[i];
        quad[i].v = vs[i];
    }
}

int render_quad_template_set(RenderQuadVert quad[4],
                             unsigned int word,
                             float x1, float y1,
                             float x2, float y2,
                             unsigned int caps)
{
    quad_fill(quad, word, 1, x1, y1, x2, y2);
    return (caps & 0x200u) != 0;
}

int render_quad_template_set_border(RenderQuadVert quad[4],
                                    unsigned int word,
                                    float x1, float y1,
                                    float x2, float y2,
                                    unsigned int caps,
                                    int *border_flag,
                                    int saved_index,
                                    int *flush)
{
    int action = 0;
    quad_fill(quad, word, word != 0, x1, y1, x2, y2);
    if (border_flag && !*border_flag) {
        *border_flag = 1;
        action = 1;
    } else if (saved_index >= 0) {
        action = 2;
    }
    if (flush)
        *flush = (caps & 0x200u) != 0;
    return action;
}

/* ---- Batch 54: final rendering sweep ---- */
int render_project_vertices(const float basis[12], const float *in,
                            float *cam, float *out, unsigned int colour,
                            int count, float cx, float cy,
                            float clip_l, float clip_r,
                            float clip_t, float clip_b, float far_z,
                            const unsigned int *fog_table)
{
    float prev_scale = 0.0f;
    int i;
    if (!basis || !in || !cam || !out || count <= 0)
        return 0;
    for (i = 0; i < count; i++) {
        const float *v = in + i * 8;
        float *c = cam + i * 3;
        float *o = out + i * 8;
        unsigned int clip = 0, fog;
        c[0] = v[0] * basis[0] + v[2] * basis[6] + v[1] * basis[3] +
               basis[9];
        c[1] = v[2] * basis[7] + v[1] * basis[4] + v[0] * basis[1] +
               basis[10];
        c[2] = v[1] * basis[5] + v[2] * basis[8] + v[0] * basis[2] +
               basis[11];
        if (c[2] >= 1.0f) {
            float scale = 512.0f / c[2];
            prev_scale = scale;
            o[0] = scale * c[0] + cx;
            o[1] = scale * c[1] + cy;
            o[2] = (1.0f - 512.0f / (c[2] + 512.0f)) * 1.001988f;
            if (o[0] < clip_l)
                clip = 1;
            else if (o[0] > clip_r)
                clip = 2;
            if (o[1] < clip_t)
                clip |= 4;
            else if (o[1] > clip_b)
                clip |= 8;
            if (c[2] > far_z)
                clip |= 0x20;
        } else {
            clip = 0x10;
        }
        o[3] = prev_scale * (1.0f / 512.0f);
        memcpy(&o[4], &colour, sizeof colour);
        o[6] = v[6];
        o[7] = v[7];
        fog = (unsigned int)((int)lroundf(c[2]) >> 7);
        if (fog > 0xffu)
            fog = 0;
        {
            unsigned int word = (fog_table ? fog_table[fog] : 0) | clip;
            memcpy(&o[5], &word, sizeof word);
        }
    }
    return count;
}

void render_text_cursor_reset(RenderTextCursor *c)
{
    if (!c)
        return;
    c->x = 8.0f;
    c->y = 24.0f;
    c->colour = 0x80af4fafu;
    c->bank = 0;
}

int render_glyph_emit(RenderTextCursor *c, const RenderGlyphCell *cells,
                      const char *text, int kern_variant,
                      RenderGlyphRec *out, int cap)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)text;
    if (!c || !cells || !text || !out || cap <= 0)
        return 0;
    if (c->y > 456.0f || c->y < 1.0f)
        return 0;
    for (; *p; p++) {
        int code = *p;
        const RenderGlyphCell *cell;
        if (!kern_variant && code < 0x20) {
            c->y -= 14.0f;
            c->x = 8.0f;
            if (c->y > 468.0f)
                break;
            continue;
        }
        if (kern_variant && code <= 0x1f)
            continue;
        code += c->bank;
        cell = &cells[code];
        if (cell->w == 0.0f)
            continue;
        if (n >= cap)
            break;
        out[n].code = code;
        out[n].x = c->x;
        out[n].y = c->y;
        out[n].w = cell->w;
        out[n].h = cell->h;
        out[n].colour = c->colour;
        n++;
        if (kern_variant && cell->kern_page != 0 && n < cap) {
            const RenderGlyphCell *partner = &cells[cell->kern_page];
            out[n].code = cell->kern_page;
            out[n].x = c->x - (partner->w - cells[cell->page].w) *
                                  -0.5f;
            out[n].y = c->y - partner->h;
            out[n].w = partner->w;
            out[n].h = partner->h;
            out[n].colour = c->colour;
            n++;
        }
        c->x = cell->w + c->x + 1.0f;
    }
    return n;
}


/* Accented characters (batch 69): glyph-table entries
 * >= 129 carry page = base letter and kern = accent id
 * 1..7 (table +0x18/+0x1a); emit 0x00415dc0 draws the
 * base glyph plus the accent glyph centred above it
 * (y - accent height).  Accent cells are table entries
 * 1..7 in each bank.  Returns accent id or 0. */
static int font_accent(int ch, int *base)
{
    static const struct { unsigned char ch, base, acc; }
    map[] = {
        {129,'U',1},{130,'E',3},{131,'A',2},{132,'A',1},
        {133,'A',4},{134,'A',6},{136,'E',2},{137,'E',1},
        {138,'E',4},{139,'I',7},{140,'I',2},{141,'I',4},
        {142,'A',1},{143,'A',6},{144,'E',3},{147,'O',2},
        {148,'O',1},{149,'O',4},{150,'U',2},{151,'U',4},
        {152,'Y',1},{153,'O',1},{154,'U',1},{160,'A',3},
        {162,'O',3},{163,'U',3},{164,'N',5},{165,'N',5},
        {192,'A',4},{193,'A',3},{194,'A',2},{195,'A',5},
        {196,'A',1},{197,'A',6},{200,'E',4},{201,'E',3},
        {202,'E',2},{203,'E',1},{204,'I',4},{205,'I',3},
        {206,'I',2},{207,'I',1},{209,'N',5},{210,'O',4},
        {211,'O',3},{212,'O',2},{213,'O',5},{214,'O',1},
        {217,'U',4},{218,'U',3},{219,'U',2},{220,'U',1},
        {221,'Y',3},{222,'I',4},{224,'A',4},{225,'A',3},
        {226,'A',2},{227,'A',5},{228,'A',1},{229,'A',6},
        {232,'E',4},{233,'E',3},{234,'E',2},{235,'E',1},
        {236,'I',4},{237,'I',3},{238,'I',2},{239,'I',1},
        {241,'N',5},{242,'O',4},{243,'O',3},{244,'O',2},
        {245,'O',5},{246,'O',1},{249,'U',4},{250,'U',3},
        {251,'U',2},{252,'U',1},{253,'Y',3},{254,'I',4},
        {255,'Y',1}
    };
    size_t i;
    for (i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i].ch == ch) {
            *base = map[i].base;
            return map[i].acc;
        }
    return 0;
}

static int font_accent_glyph(int bank, int acc,
                             RenderFontGlyph *out)
{
    /* u, v, uw, vh shared across banks; w/h per bank. */
    static const short uv[7][4] = {
        {34,160,30,8},{66,160,30,12},{100,160,30,10},
        {132,160,30,10},{166,160,30,10},{196,160,30,14},
        {232,160,18,8}
    };
    static const unsigned char wh[3][7][2] = {
        {{31,9},{31,13},{31,11},{31,11},{31,10},{31,16},
         {19,9}},
        {{15,4},{15,6},{15,5},{15,5},{15,5},{15,8},{9,4}},
        {{7,2},{7,3},{7,2},{7,2},{7,2},{7,4},{4,2}}
    };
    int bi = bank == 0x100 ? 1 : bank == 0x200 ? 2 : 0;
    if (acc < 1 || acc > 7 || !out)
        return 0;
    memset(out, 0, sizeof *out);
    out->u = uv[acc - 1][0];
    out->v = uv[acc - 1][1];
    out->uw = uv[acc - 1][2];
    out->vh = uv[acc - 1][3];
    out->w = wh[bi][acc - 1][0];
    out->h = wh[bi][acc - 1][1];
    return 1;
}

/* Font atlas metrics (batch 61): glyph table 0x004ba818
 * read from the retail .data (never executed); UV rects
 * below are the table's u0/v0/u1/v1 in 256-sheet pixels
 * (the .5 texel offsets dropped), widths/heights are the
 * per-bank quad sizes.  Letters/digits follow the atlas
 * grid; punctuation is tabled explicitly. */
int render_font_glyph(int bank, int ch, RenderFontGlyph *out)
{
    static const int full_w[3] = {31, 15, 7};
    static const int full_h[3] = {24, 12, 6};
    /* char, w[3], h[3] (0 = full height), u, v, uw, vh.
     * The one per-bank uv anomaly ('-') is handled below. */
    static const struct {
        char ch;
        unsigned char w[3], h[3];
        short u, v, uw, vh;
    } punct[] = {
        {' ', {16, 8, 4}, {0, 0, 0}, 230, 26, 15, 22},
        {'!', {6, 3, 1}, {0, 0, 0}, 96, 100, 6, 23},
        {'$', {31, 0, 0}, {0, 0, 0}, 122, 176, 30, 22},
        {'%', {25, 12, 6}, {0, 0, 0}, 104, 100, 24, 23},
        {'\'', {9, 4, 2}, {0, 0, 0}, 210, 100, 8, 23},
        {'(', {13, 6, 3}, {0, 0, 0}, 130, 100, 12, 23},
        {')', {12, 6, 3}, {0, 0, 0}, 144, 100, 10, 23},
        {'+', {21, 10, 5}, {0, 0, 0}, 12, 176, 20, 22},
        {',', {9, 4, 2}, {27, 13, 6}, 0, 176, 8, 26},
        {'-', {14, 12, 6}, {0, 0, 0}, 156, 100, 13, 23},
        {'.', {6, 3, 1}, {0, 0, 0}, 196, 126, 6, 22},
        {'/', {25, 12, 6}, {0, 0, 0}, 204, 126, 24, 22},
        {':', {7, 3, 1}, {0, 0, 0}, 202, 100, 6, 23},
        {';', {8, 4, 2}, {0, 0, 0}, 192, 100, 8, 23},
        {'=', {27, 13, 6}, {0, 0, 0}, 36, 176, 26, 22},
        {'?', {31, 15, 7}, {0, 0, 0}, 220, 100, 30, 23},
        {'@', {31, 15, 7}, {0, 0, 0}, 88, 176, 30, 22},
        {'\\', {25, 12, 6}, {0, 0, 0}, 228, 126, 24, 22},
        {'_', {24, 12, 6}, {30, 15, 7}, 64, 176, 22, 28},
    };
    int bi = bank == 0x100 ? 1 : bank == 0x200 ? 2 : 0;
    int i;
    if (!out)
        return 0;
    memset(out, 0, sizeof *out);
    if (ch >= 129) { /* accented: base letter metrics;
                      * accent drawn by render_font_draw */
        int base;
        if (font_accent(ch, &base))
            ch = base;
    }
    if (ch >= 'a' && ch <= 'z')
        ch = ch - 'a' + 'A'; /* table duplicates uppercase */
    out->w = full_w[bi];
    out->h = full_h[bi];
    out->uw = 30;
    out->vh = 23;
    if (ch >= 'A' && ch <= 'H') {
        out->u = (ch - 'A') * 32;
        out->v = 0;
    } else if (ch == 'I') {
        static const unsigned char iw[3] = {5, 2, 1};
        out->w = iw[bi];
        out->u = 0; out->v = 26; out->uw = 4; out->vh = 22;
    } else if (ch == 'J') {
        out->u = bi == 0 ? 8 : 6;
        out->v = 26; out->vh = 22;
    } else if (ch == 'K') {
        out->u = 0; out->v = 126; out->vh = 22;
    } else if (ch >= 'L' && ch <= 'Q') {
        out->u = 38 + (ch - 'L') * 32;
        out->v = 26; out->vh = 22;
    } else if (ch >= 'R' && ch <= 'Y') {
        out->u = (ch - 'R') * 32;
        out->v = 50;
    } else if (ch == 'Z') {
        out->u = 0; out->v = 76; out->vh = 22;
    } else if (ch == '0') {
        out->u = 32; out->v = 76; out->vh = 22;
    } else if (ch == '1') {
        static const unsigned char ow[3] = {16, 8, 4};
        out->w = ow[bi];
        out->u = 64; out->v = 76; out->uw = 16; out->vh = 22;
    } else if (ch >= '2' && ch <= '6') {
        out->u = 82 + (ch - '2') * 32;
        out->v = 76; out->vh = 22;
    } else if (ch >= '7' && ch <= '9') {
        out->u = (ch - '7') * 32;
        out->v = 100;
    } else {
        for (i = 0; i < (int)(sizeof punct / sizeof punct[0]);
             i++) {
            if (punct[i].ch != ch)
                continue;
            if (punct[i].w[bi] == 0)
                return 0; /* $ outside bank 0 */
            out->w = punct[i].w[bi];
            if (punct[i].h[bi])
                out->h = punct[i].h[bi];
            out->u = punct[i].u;
            out->v = punct[i].v;
            out->uw = punct[i].uw;
            out->vh = punct[i].vh;
            if (ch == '-' && bi > 0)
                out->uw = 23; /* table anomaly: dense/tiny
                               * '-' uv is wider */
            return 1;
        }
        return 0; /* zero table entry: no glyph */
    }
    return 1;
}

int render_font_text_width(int bank, const char *s, int n)
{
    int w = 0, i;
    if (!s)
        return 0;
    for (i = 0; s[i] && (n < 0 || i < n); i++) {
        RenderFontGlyph g;
        /* Retail text width (0x0044d6a0) sums w + 1 for
         * every character, zero-entry ones included. */
        w += render_font_glyph(bank, (unsigned char)s[i],
                               &g) ? g.w + 1 : 1;
    }
    return w;
}

static void font_draw_glyph(const RenderImage *atlas,
                            const RenderFontGlyph *gl,
                            int x, int y, int r, int g, int b,
                            RenderPixelFn pixel, void *ctx)
{
    int dx, dy;
    for (dy = 0; dy < gl->h; dy++)
        for (dx = 0; dx < gl->w; dx++) {
            int lum = 255;
            if (atlas && atlas->rgb) {
                int fx = (gl->u + dx * gl->uw / gl->w) *
                         atlas->w / 256;
                int fy = (gl->v + dy * gl->vh / gl->h) *
                         atlas->h / 256;
                const unsigned char *p;
                if (fx < 0 || fy < 0 ||
                    fx >= atlas->w || fy >= atlas->h)
                    continue;
                p = atlas->rgb +
                    ((size_t)fy * atlas->w + fx) * 3;
                lum = p[0] + p[1] + p[2];
                if (lum <= 60)
                    continue; /* black key */
                if (lum > 255)
                    lum = 255;
            }
            pixel(ctx, x + dx, y + dy,
                  r * lum / 255, g * lum / 255,
                  b * lum / 255);
        }
}

void render_font_draw(const RenderImage *atlas, int bank,
                      int x, int y, const char *s, int n,
                      int r, int g, int b,
                      RenderPixelFn pixel, void *ctx)
{
    int i;
    if (!s || !pixel)
        return;
    for (i = 0; s[i] && (n < 0 || i < n); i++) {
        RenderFontGlyph gl;
        int ch = (unsigned char)s[i], base, acc;
        if (!render_font_glyph(bank, ch, &gl))
            continue; /* emit skips zero-width glyphs,
                       * no advance (0x00415dc0) */
        font_draw_glyph(atlas, &gl, x, y, r, g, b,
                        pixel, ctx);
        /* Kerning partner: accent centred above the
         * base glyph (emit 0x00415dc0, batch 69). */
        acc = ch >= 129 ? font_accent(ch, &base) : 0;
        if (acc) {
            RenderFontGlyph ag;
            if (font_accent_glyph(bank, acc, &ag))
                font_draw_glyph(atlas, &ag,
                                x - (ag.w - gl.w) / 2,
                                y - ag.h, r, g, b,
                                pixel, ctx);
        }
        x += gl.w + 1;
    }
}

int render_fuzzline_segments(float dist)
{
    float n = dist * 0.02f;
    if (n < 4.0f)
        n = 4.0f;
    if (n > 32.0f)
        n = 32.0f;
    return (int)n;
}

void render_fuzzline_jitter(const float dir[3], const float rnd[3],
                            float out[3])
{
    float len = sqrtf(rnd[0] * rnd[0] + rnd[1] * rnd[1] +
                      rnd[2] * rnd[2]);
    float r[3];
    if (len == 0.0f)
        len = 1e-5f;
    r[0] = rnd[0] / len;
    r[1] = rnd[1] / len;
    r[2] = rnd[2] / len;
    out[0] = (r[1] * dir[2] - r[2] * dir[1]) * 128.0f;
    out[1] = (r[2] * dir[0] - r[0] * dir[2]) * 128.0f;
    out[2] = (r[0] * dir[1] - r[1] * dir[0]) * 128.0f;
}

void render_ribbon_offset(float dx, float dy, float width, float rhw,
                          float out[2])
{
    float len = sqrtf(dx * dx + dy * dy);
    float scale;
    if (len == 0.0f)
        len = 1e-5f;
    scale = (1.0f / len) * (rhw * 512.0f * width);
    out[0] = dy * scale;
    out[1] = -(dx * scale);
}

void render_beam_axis(float ax, float ay, float bx, float by,
                      float width, float rhw, float out[4])
{
    float dx = ax - bx, dy = ay - by;
    float len = sqrtf(dx * dx + dy * dy);
    float min_len = rhw * width * 0.6f;
    if (len < min_len) {
        float mx = (bx + ax) * 0.5f, my = (by + ay) * 0.5f;
        if (len == 0.0f)
            len = 1e-5f;
        dx = dx * (1.0f / len) * min_len;
        dy = dy * (1.0f / len) * min_len;
        ax = mx + dx;
        bx = mx - dx;
        ay = my + dy;
        by = my - dy;
    }
    out[0] = ax;
    out[1] = ay;
    out[2] = bx;
    out[3] = by;
}

int render_flare_candidate(float z, float rhw, float dot, int hero_arm)
{
    if (z <= 0.0f || rhw >= 20000.0f)
        return 0;
    return dot > (hero_arm ? 0.92f : 0.915f);
}

unsigned int render_flare_colour(int best_type)
{
    return best_type == 0 ? 0x800000ccu : 0x80cc0000u;
}

int render_clip_fan(const unsigned int flags[3], int start_plane,
                    int pool_count, int *out_idx, int *new_count)
{
    static const unsigned int planes[6] = {0x10, 0x20, 0x08,
                                           0x02, 0x04, 0x01};
    unsigned int cur_flags[16];
    int cur[16], nxt[16];
    unsigned int nxt_flags[16];
    int n = 3, next_id = pool_count, created = 0, p, i;
    if (!flags || !out_idx)
        return 0;
    if ((flags[0] & flags[1] & flags[2] & 0x20u) != 0)
        return 0;
    for (i = 0; i < 3; i++) {
        cur[i] = i;
        cur_flags[i] = flags[i];
    }
    for (p = start_plane ? 1 : 0; p < 6; p++) {
        int m = 0;
        if (p == 0 && ((flags[0] | flags[1] | flags[2]) & 0x10u) == 0)
            continue;
        for (i = 0; i < n; i++) {
            int prev = (i + n - 1) % n;
            int cur_in = (cur_flags[i] & planes[p]) == 0;
            int prev_in = (cur_flags[prev] & planes[p]) == 0;
            if (cur_in && prev_in) {
                nxt[m] = cur[i];
                nxt_flags[m++] = cur_flags[i];
            } else if (cur_in && !prev_in) {
                nxt[m] = next_id++;
                nxt_flags[m++] = cur_flags[prev] & cur_flags[i];
                created++;
                nxt[m] = cur[i];
                nxt_flags[m++] = cur_flags[i];
            } else if (!cur_in && prev_in) {
                nxt[m] = next_id++;
                nxt_flags[m++] = cur_flags[prev] & cur_flags[i];
                created++;
            }
            if (m > 14)
                break;
        }
        n = m;
        memcpy(cur, nxt, sizeof(int) * (size_t)n);
        memcpy(cur_flags, nxt_flags, sizeof(unsigned int) * (size_t)n);
        if (n == 0)
            break;
    }
    if (new_count)
        *new_count = created;
    if (next_id > 1014 || n < 3 || n > 8)
        return 0;
    /* Fan emitted reversed around cur[0]. */
    {
        int tris = 0;
        for (i = n - 2; i >= 1; i--) {
            out_idx[tris * 3] = cur[i + 1];
            out_idx[tris * 3 + 1] = cur[i];
            out_idx[tris * 3 + 2] = cur[0];
            tris++;
        }
        return tris;
    }
}

void render_bbox_mesh(const float mn[3], const float mx[3], float *out)
{
    float lo[3], hi[3];
    int i, v;
    if (!mn || !mx || !out)
        return;
    for (i = 0; i < 3; i++) {
        lo[i] = mn[i];
        hi[i] = mx[i];
        if (fabsf(lo[i] - hi[i]) < 1.0f) {
            lo[i] -= 48.0f;
            hi[i] += 48.0f;
        }
    }
    for (v = 0; v < 8; v++) {
        float *o = out + v * 8;
        float len;
        o[0] = (v & 1) ? hi[0] : lo[0];
        o[1] = (v & 2) ? hi[1] : lo[1];
        o[2] = (v & 4) ? hi[2] : lo[2];
        len = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        if (len == 0.0f)
            len = 1e-5f;
        o[3] = o[0] / len;
        o[4] = o[1] / len;
        o[5] = o[2] / len;
        o[6] = 0.0f;
        o[7] = 0.0f;
    }
}

int render_sphere_mesh(int wseg, int hseg, float radius,
                       float *verts, int vcap,
                       short *indices, int icap, int *tris)
{
    int ring, seg, v = 0, t = 0;
    if (!verts || !indices || wseg <= 0 || hseg <= 1)
        return 0;
    for (ring = 0; ring < hseg - 1; ring++) {
        float phi = 3.1415927f / (float)hseg * (float)(ring + 1);
        for (seg = 0; seg <= wseg; seg++) {
            float theta = 6.2831855f / (float)wseg * (float)seg;
            float *o;
            if (v >= vcap)
                return 0;
            o = verts + v * 8;
            o[0] = cosf(theta) * (sinf(phi) * radius);
            o[1] = -(cosf(phi) * radius);
            o[2] = sinf(theta) * (sinf(phi) * radius);
            o[3] = o[0];
            o[4] = o[1];
            o[5] = o[2];
            o[6] = (float)seg / (float)wseg;
            if (o[6] > 0.9999999f)
                o[6] = 1.0f;
            o[7] = (float)ring / (float)hseg;
            v++;
        }
    }
    if (v + 2 > vcap)
        return 0;
    {
        float *top = verts + v * 8, *bot = verts + (v + 1) * 8;
        memset(top, 0, sizeof(float) * 8);
        memset(bot, 0, sizeof(float) * 8);
        top[1] = top[4] = -radius;
        top[6] = 0.5f;
        bot[1] = bot[4] = radius;
        bot[6] = 0.5f;
        bot[7] = 1.0f;
        v += 2;
    }
    for (ring = 0; ring < hseg - 2; ring++) {
        for (seg = 0; seg < wseg; seg++) {
            int base = ring * (wseg + 1) + seg;
            if ((t + 2) * 3 > icap)
                return 0;
            indices[t * 3] = (short)(base + 1);
            indices[t * 3 + 1] = (short)(base + wseg + 1);
            indices[t * 3 + 2] = (short)base;
            t++;
            indices[t * 3] = (short)(base + wseg + 2);
            indices[t * 3 + 1] = (short)(base + 1);
            indices[t * 3 + 2] = (short)(base + wseg + 1);
            t++;
        }
    }
    for (seg = 0; seg < wseg; seg++) {
        if ((t + 2) * 3 > icap)
            return 0;
        indices[t * 3] = (short)(v - 2);
        indices[t * 3 + 1] = (short)seg;
        indices[t * 3 + 2] = (short)(seg + 1);
        t++;
        indices[t * 3] = (short)(v - 1);
        indices[t * 3 + 1] = (short)(seg + 1 + (hseg - 2) * (wseg + 1));
        indices[t * 3 + 2] = (short)(seg + (hseg - 2) * (wseg + 1));
        t++;
    }
    if (tris)
        *tris = t;
    return v;
}

int render_plane_grid(int n, float step, float uv_scale,
                      float *verts, int vcap,
                      short *indices, int icap, int *tris)
{
    float start;
    int x, y, v = 0, t = 0;
    if (!verts || !indices || n <= 0)
        return 0;
    start = -((float)n * 0.5f * step);
    for (y = 0; y < n; y++) {
        for (x = 0; x < n; x++) {
            float *o;
            if (v >= vcap)
                return 0;
            o = verts + v * 8;
            o[0] = start + (float)x * step;
            o[1] = 0.0f;
            o[2] = start + (float)y * step;
            o[3] = 0.0f;
            o[4] = 1.0f;
            o[5] = 0.0f;
            o[6] = (o[0] * uv_scale) / step;
            o[7] = (o[2] * uv_scale) / step;
            v++;
        }
    }
    for (y = 0; y < n - 1; y++) {
        for (x = 0; x < n - 1; x++) {
            int base = y * n + x;
            if ((t + 2) * 3 > icap)
                return 0;
            indices[t * 3] = (short)base;
            indices[t * 3 + 1] = (short)(base + 1);
            indices[t * 3 + 2] = (short)(base + n + 1);
            t++;
            indices[t * 3] = (short)base;
            indices[t * 3 + 1] = (short)(base + n);
            indices[t * 3 + 2] = (short)(base + n + 1);
            t++;
        }
    }
    if (tris)
        *tris = t;
    return v;
}

int render_texture_page(int found, int page)
{
    return found ? (page & 0xff) : -1;
}

int render_error_format(char *out, int cap, const char *fmt, ...)
{
    va_list ap;
    int n;
    if (!out || cap <= 0 || !fmt)
        return 0;
    va_start(ap, fmt);
    n = vsnprintf(out, (size_t)cap, fmt, ap);
    va_end(ap);
    if (n < 0)
        n = 0;
    if (n > cap - 1)
        n = cap - 1;
    if (n + 2 < cap) {
        out[n++] = '\r';
        out[n++] = '\n';
        out[n] = '\0';
    }
    return n;
}

void render_client_rect(int fullscreen, int client_w, int client_h,
                        int mode_w, int mode_h, int *w, int *h)
{
    if (w)
        *w = fullscreen ? mode_w : client_w;
    if (h)
        *h = fullscreen ? mode_h : client_h;
}

void render_menu_camera_reset(float basis[12], float pos[3], int *state)
{
    static const float ident[9] = {0, 0, 1, 1, 0, 0, 0, 1, 0};
    int i;
    if (basis) {
        for (i = 0; i < 9; i++)
            basis[i] = ident[i];
        basis[9] = basis[10] = basis[11] = 0.0f;
    }
    if (pos)
        pos[0] = pos[1] = pos[2] = 179200.0f;
    if (state)
        *state = 3;
}

unsigned int render_pacing_calibrate(unsigned int freq, unsigned int ftol)
{
    if (ftol == 0)
        return 0;
    return (unsigned int)((unsigned long long)freq * 1000000u / ftol);
}

unsigned int render_pacing_budget(unsigned int freq, int measured)
{
    if (!measured)
        return 1000u / 30u;
    return (unsigned int)((unsigned long long)freq * 1000000u / 30u);
}
