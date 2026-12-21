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
#include <string.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------ */
/* Images / PPM */

int render_image_alloc(RenderImage *img, int w, int h)
{
    img->w = w;
    img->h = h;
    img->rgb = calloc((size_t)w * (size_t)h * 3, 1);
    return img->rgb != NULL;
}

void render_image_free(RenderImage *img)
{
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
    int blend_tex_alpha;     /* alpha *= texel luminance
                                (shadow pass 0x0040e0f0) */
    int opt_fog, opt_shadows, opt_sky, opt_lensflare,
        opt_detail;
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
                         double light[3])
{
    double diff = normal[0] * r->light_dir[0] +
                  normal[1] * r->light_dir[1] +
                  normal[2] * r->light_dir[2];
    int i, li;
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

/* Clip against near plane, then rasterise with perspective-
 * correct uv/light interpolation.  tex may be NULL (flat
 * light colour); key_black skips black texels (transparent
 * textures). */
static void draw_triangle(Raster *r, const RVertex in[3],
                          const RenderImage *tex, int key_black,
                          unsigned char id)
{
    RVertex poly[4];
    int n = 0, i, j;
    for (i = 0; i < 3; i++) {
        const RVertex *a = &in[i];
        const RVertex *b = &in[(i + 1) % 3];
        int ain = a->view[2] >= r->near_plane;
        int bin = b->view[2] >= r->near_plane;
        if (ain)
            poly[n++] = *a;
        if (ain != bin) {
            double t = (r->near_plane - a->view[2]) /
                       (b->view[2] - a->view[2]);
            RVertex *v = &poly[n++];
            int k;
            for (k = 0; k < 3; k++) {
                v->view[k] = a->view[k] +
                             (b->view[k] - a->view[k]) * t;
                v->light[k] = a->light[k] +
                              (b->light[k] - a->light[k]) * t;
            }
            for (k = 0; k < 2; k++)
                v->uv[k] = a->uv[k] + (b->uv[k] - a->uv[k]) * t;
        }
    }
    if (n < 3) {
        r->stats->triangles_culled++;
        return;
    }
    /* Clip flag 0x20 (batch 20, 0x00412eb0): a triangle
     * with every vertex beyond the per-pass far plane is
     * rejected whole; partial triangles are clipped by
     * the rasteriser bounds/z-buffer here (retail clips
     * in 0x0041de80 — same visible result). */
    if (r->far_plane > 0) {
        int all_far = 1;
        for (i = 0; i < 3; i++)
            if (in[i].view[2] <= r->far_plane)
                all_far = 0;
        if (all_far) {
            r->stats->triangles_culled++;
            return;
        }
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
                if (z >= r->zbuf[idx])
                    continue;
                u = (w0 * tri[0]->uv[0] * iz[0] +
                     w1 * tri[1]->uv[0] * iz[1] +
                     w2 * tri[2]->uv[0] * iz[2]) * z;
                v = (w0 * tri[0]->uv[1] * iz[0] +
                     w1 * tri[1]->uv[1] * iz[1] +
                     w2 * tri[2]->uv[1] * iz[2]) * z;
                for (k = 0; k < 3; k++)
                    light[k] = (w0 * tri[0]->light[k] * iz[0] +
                                w1 * tri[1]->light[k] * iz[1] +
                                w2 * tri[2]->light[k] * iz[2]) * z;
                pix = r->out->rgb + (size_t)idx * 3;
                if (tex) {
                    int tx = (int)(u * tex->w) % tex->w;
                    int ty = (int)((1 - v) * tex->h) % tex->h;
                    const unsigned char *t;
                    if (tx < 0) tx += tex->w;
                    if (ty < 0) ty += tex->h;
                    t = tex->rgb + ((size_t)ty * tex->w + tx) * 3;
                    if (key_black && t[0] < 8 && t[1] < 8 &&
                        t[2] < 8)
                        continue;
                    /* Gain of 2 (MODULATE2X-style, inference):
                     * authored ambiance+direct sums below 255
                     * and terrain textures average ~90, so a
                     * plain /255 modulation renders far darker
                     * than the authored values suggest. */
                    for (k = 0; k < 3; k++)
                        src_col[k] = clampd(
                            t[k] * light[k] / 128.0, 0, 255);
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
                        a *= (t[0] + t[1] + t[2]) / 765.0;
                    }
                    unsigned char *dst = r->out->rgb +
                                         (size_t)idx * 3;
                    for (k = 0; k < 3; k++)
                        dst[k] = (unsigned char)clampd(
                            src_col[k] * a + dst[k] * (1 - a),
                            0, 255);
                    if (id)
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

static void draw_sky_background(Raster *r, const RenderEnv *env,
                                TexCache *cache)
{
    int x, y, i;
    const RenderImage *canopy = NULL;
    /* Model sky (moon): no RGB stops, a canopy texture
     * (starcanopy) on the sky object.  Drawn as the
     * background; the retail sky object also carries earth/
     * earthcloud/starcover objects created by the level
     * loader, which are not modelled yet. */
    if (env->nsky_rgb == 0 && env->sky_texture)
        canopy = tex_get(cache, env->sky_texture);
    for (y = 0; y < r->out->h; y++) {
        /* Ray direction for this row (centre column):
         * forward + up * ((h/2 - y) / focal), normalised for
         * the elevation sine. */
        double k = (r->out->h * 0.5 - (y + 0.5)) / r->focal;
        double dy = r->fwd[1] + r->upv[1] * k;
        double len = sqrt(1.0 + k * k);
        double rgb[3];
        sky_gradient(env, dy / len, rgb);
        for (x = 0; x < r->out->w; x++) {
            unsigned char *pix =
                r->out->rgb + ((size_t)y * r->out->w + x) * 3;
            if (canopy) {
                int tx = x * canopy->w / r->out->w;
                int ty = y * canopy->h / r->out->h;
                const unsigned char *t = canopy->rgb +
                    ((size_t)ty * canopy->w + tx) * 3;
                for (i = 0; i < 3; i++)
                    pix[i] = t[i];
            } else {
                for (i = 0; i < 3; i++)
                    pix[i] = (unsigned char)clampd(rgb[i], 0, 255);
            }
        }
    }
}

/* Flat-sky cloud layer: a textured plane at the authored
 * cloud level (negative-up, so render height is its
 * negation), centred on the camera.  Retail builds a flat
 * sky mesh (0x00420f10, 11 segments) textured with the cloud
 * PPM and gradient vertex colours, drawn in the sky pass
 * with fog off (0x0040fe40 / 0x0040eef0).  Texture repeat
 * scale and tint are inference: repeat every 20000 world
 * units, tinted by the horizon gradient stop, black-keyed
 * like the other transparent textures. */
static void draw_cloud_plane(Raster *r, const RenderEnv *env,
                             TexCache *cache)
{
    const RenderImage *tex;
    double height, extent = 60000, tint[3];
    int corner, tri;
    RVertex v[4];
    if (!env->sky_flat || !env->sky_texture ||
        !env->has_cloud_level)
        return;
    tex = tex_get(cache, env->sky_texture);
    if (!tex)
        return;
    height = -env->cloud_level;
    sky_gradient(env, 0.15, tint);
    for (corner = 0; corner < 4; corner++) {
        double world[3];
        world[0] = r->cam[0] + ((corner & 1) ? extent : -extent);
        world[1] = height;
        world[2] = r->cam[2] + ((corner >> 1) ? extent : -extent);
        to_view(r, world, v[corner].view);
        v[corner].uv[0] = world[0] / 20000.0;
        v[corner].uv[1] = world[2] / 20000.0;
        /* draw_triangle modulates texel * light / 128; the
         * sky pass is a plain D3D modulate (texel * vertex
         * colour / 255), so light = tint * 128 / 255. */
        v[corner].light[0] = tint[0] * 128.0 / 255.0;
        v[corner].light[1] = tint[1] * 128.0 / 255.0;
        v[corner].light[2] = tint[2] * 128.0 / 255.0;
    }
    r->fog_enabled = 0;
    r->far_plane = 258047; /* sky pass far (0x0040fe40) */
    for (tri = 0; tri < 2; tri++) {
        RVertex tv[3];
        tv[0] = v[0];
        tv[1] = v[tri ? 3 : 1];
        tv[2] = v[tri ? 2 : 3];
        draw_triangle(r, tv, tex, 1, 4);
    }
    r->fog_enabled = r->opt_fog;
    r->far_plane = r->draw_distance;
}

/* Sun/moon image: retail places the sprite centre at
 * camera + normalised(light-from) * 19400 in the sky pass
 * (0x0040fe40, constant 19400) and draws it as a camera-
 * facing quad of authored size (sprite draw 0x004170c0),
 * fog off, transparent black key, tinted by the authored
 * color.  Half-extent here is sun_size world units at that
 * distance (Africa size 1800 => ~47 px half-width at focal
 * 512); the exact retail size mapping is inference. */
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
 * test.  Vertex normals come from a precomputed table
 * whose builder is unread; ours keeps the normalised
 * gradient (inference). */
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
                    normal[0] = (hl - hr) / 1400.0;
                    normal[1] = 1;
                    normal[2] = (hd - hu) / 1400.0;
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
                                 vert->light);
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
                vm_object_local_to_world(&frame, m->verts[i].pos,
                                         world);
                render[0] = world[0];
                render[1] = -world[1];
                render[2] = world[2];
                to_view(r, render, verts[i].view);
                vm_object_local_to_world(&frame, zero, origin);
                vm_object_local_to_world(&frame,
                                         m->verts[i].normal,
                                         nworld);
                normal[0] = nworld[0] - origin[0];
                normal[1] = -(nworld[1] - origin[1]);
                normal[2] = nworld[2] - origin[2];
                verts[i].uv[0] = m->verts[i].uv[0];
                verts[i].uv[1] = m->verts[i].uv[1];
                /* Geometry mirror drawtypes (batch 20):
                 * flipx/flipz mirror the uv axes (retail
                 * mirror helper unread; uv mirror is the
                 * labelled inference). */
                if (type->draw_flags & VM_DRAW_FLIPX)
                    verts[i].uv[0] = 1.0 - verts[i].uv[0];
                if (type->draw_flags & VM_DRAW_FLIPZ)
                    verts[i].uv[1] = 1.0 - verts[i].uv[1];
                light_vertex(r, render, normal,
                             verts[i].light);
                if (type->draw_flags & VM_DRAW_REFLECTIVE) {
                    /* Reflective uv (batch 20, caller
                     * 0x0041ad20 bit2): uv from the
                     * view-space normal, constants
                     * 0x004ab738/73c unread; 0.5n + 0.5
                     * is the labelled inference.  Still
                     * lit, as in retail. */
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
        /* Procedural sphere/hemisphere (batch 20):
         * lat/long mesh, width x height segments,
         * poles along object up, uv repeat authored.
         * Earth/earthcloud are self-illuminating (unlit
         * constant, value inference as for models);
         * shields semi-transparent.  Retail mesh
         * generation 0x00405130/0x004051d0 unread in
         * detail; segment counts/rad/repeat authored. */
        const RenderImage *tex = type->texture
            ? tex_get(cache, type->texture)
            : NULL;
        double sphere_rad = type->sphere_rad *
            (owner && owner->type == type &&
                     owner->operate_scale > 0
                 ? owner->operate_scale : 1.0);
        int wseg = type->sphere_w > 2 ? type->sphere_w : 9;
        int hseg = type->sphere_h > 1 ? type->sphere_h : 9;
        double right[3];
        int iy, ix;
        right[0] = up[1] * forward[2] - up[2] * forward[1];
        right[1] = up[2] * forward[0] - up[0] * forward[2];
        right[2] = up[0] * forward[1] - up[1] * forward[0];
        for (iy = 0; iy < hseg; iy++)
            for (ix = 0; ix < wseg; ix++) {
                RVertex tv[3];
                int corner;
                for (corner = 0; corner < 3; corner++) {
                    int gx = ix + (corner == 1);
                    int gy = iy + (corner == 2);
                    double lat = (type->sphere_hemi
                                      ? 0.5
                                      : 1.0) *
                                     3.14159265358979 *
                                     gy / hseg -
                                 (type->sphere_hemi
                                      ? 0
                                      : 1.5707963267949);
                    double lon = 2 * 3.14159265358979 * gx /
                                 wseg;
                    double dir[3], world[3], render[3];
                    int k;
                    for (k = 0; k < 3; k++)
                        dir[k] =
                            right[k] * cos(lat) * sin(lon) +
                            up[k] * sin(lat) +
                            forward[k] * cos(lat) * cos(lon);
                    for (k = 0; k < 3; k++)
                        world[k] = pos[k] +
                                   dir[k] * sphere_rad;
                    render[0] = world[0];
                    render[1] = -world[1];
                    render[2] = world[2];
                    to_view(r, render, tv[corner].view);
                    tv[corner].uv[0] =
                        (double)gx / wseg *
                            type->sphere_repeat[0] +
                        (type->name &&
                                 strcmp(type->name,
                                        "earth") == 0
                             ? r->frame * 0.0015708 /
                                   6.283185307179586
                             : 0);
                    tv[corner].uv[1] =
                        (double)gy / hseg *
                        type->sphere_repeat[1];
                    {
                        double nrm[3] = { dir[0], -dir[1],
                                          dir[2] };
                        light_vertex(r, render, nrm,
                                     tv[corner].light);
                    }
                    if (type->draw_flags &
                        VM_DRAW_SELF_ILLUMINATING)
                        tv[corner].light[0] =
                            tv[corner].light[1] =
                                tv[corner].light[2] = 128;
                }
                if (type->draw_flags &
                    VM_DRAW_SEMI_TRANSPARENT) {
                    r->blend_mode = 1;
                    r->blend_alpha = 0.5;
                }
                r->cull_backface =
                    !(type->draw_flags &
                      VM_DRAW_DOUBLE_SIDED);
                draw_triangle(r, tv, tex,
                              type->texture_transparent, 2);
                /* Second triangle of the quad. */
                {
                    RVertex tv2[3];
                    int gx = ix + 1, gy = iy + 1;
                    double lat = (type->sphere_hemi
                                      ? 0.5
                                      : 1.0) *
                                     3.14159265358979 *
                                     gy / hseg -
                                 (type->sphere_hemi
                                      ? 0
                                      : 1.5707963267949);
                    double lon = 2 * 3.14159265358979 * gx /
                                 wseg;
                    double dir[3], world[3], render[3];
                    int k;
                    tv2[0] = tv[1];
                    tv2[1] = tv[2];
                    for (k = 0; k < 3; k++)
                        dir[k] =
                            right[k] * cos(lat) * sin(lon) +
                            up[k] * sin(lat) +
                            forward[k] * cos(lat) * cos(lon);
                    for (k = 0; k < 3; k++)
                        world[k] = pos[k] +
                                   dir[k] * sphere_rad;
                    render[0] = world[0];
                    render[1] = -world[1];
                    render[2] = world[2];
                    to_view(r, render, tv2[2].view);
                    tv2[2].uv[0] = (double)gx / wseg *
                                   type->sphere_repeat[0];
                    tv2[2].uv[1] = (double)gy / hseg *
                                   type->sphere_repeat[1];
                    {
                        double nrm[3] = { dir[0], -dir[1],
                                          dir[2] };
                        light_vertex(r, render, nrm,
                                     tv2[2].light);
                    }
                    if (type->draw_flags &
                        VM_DRAW_SELF_ILLUMINATING)
                        tv2[2].light[0] = tv2[2].light[1] =
                            tv2[2].light[2] = 128;
                    draw_triangle(r, tv2, tex,
                                  type->texture_transparent,
                                  2);
                }
                r->blend_mode = 0;
                r->blend_alpha = 1;
                r->cull_backface = 0;
            }
    }
draw_children:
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

static void draw_projectiles(Raster *r, Vm *vm)
{
    int i, s;
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        VmProjectile *p = &vm->projectiles[i];
        double a[3], b[3], va[3], vb[3];
        if (!p->active)
            continue;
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
        case 4: case 5: /* wreck: smoke column */
            draw_billboard(r, smoke, e->pos, 700,
                           0, 0, 64, 64, 0x80404040u, 1, 0, 6);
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
                    double frac = 1.0 - n / 20.0;
                    unsigned col = ((unsigned)(90 * frac) << 24) |
                                   0xf0f0f0u;
                    draw_billboard(r, smoke,
                                   o->trail_hist[t][n],
                                   120 + 260 * (1 - frac),
                                   64, 0, 64, 64, col, 1, 0, 9);
                }
        }
    }
}

/* Water pass (batch 14): authored "water N" level
 * (oceanic/egypt -523); retail animates the water4\water
 * 1..16 sequence (hardcoded string table, descending) and
 * skips terrain cells flagged 0x1000 under it.  Ours is a
 * camera-centred plane at the authored level, frame from
 * the VM framecount, alpha-blended, fogged.  Repeat scale
 * and alpha are inference. */
static void draw_water(Raster *r, Vm *vm, const RenderEnv *env,
                       TexCache *cache)
{
    char name[64];
    const RenderImage *tex;
    double height, extent = 60000;
    int corner, tri;
    RVertex v[4];
    if (!env->has_water)
        return;
    snprintf(name, sizeof name, "water4/water%ld.ppm",
             1 + (vm->framecount >> 3) % 16);
    tex = tex_get(cache, name);
    if (!tex)
        tex = tex_get(cache, "water16.ppm");
    if (!tex)
        return;
    height = -env->water_level;
    if (vm->terrain.loaded && vm->terrain.tiles) {
        /* Retail (caller 0x0040fe40, batch 24): water
         * pass immediately after terrain, before objects;
         * each bit-0x2000 tile gets four wave-model
         * submissions at centres (934,934), (2334,934),
         * (934,2334), (2334,2334) relative to the tile
         * origin, texture frame (frame>>3)%16.  Wave
         * model size/alpha are unread; ours draws
         * 1400-unit quads at those centres (inference),
         * alpha 0.78 (inference). */
        const VmTerrain *t = &vm->terrain;
        int tx, tz, q;
        r->blend_mode = 1;
        r->blend_alpha = 0.78;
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
                    RVertex qv[4];
                    if (dx * dx + dz * dz >
                        (r->draw_distance + 1400) *
                            (r->draw_distance + 1400))
                        continue;
                    r->stats->water_quads++;
                    for (corner = 0; corner < 4; corner++) {
                        double world[3];
                        world[0] = cxw +
                                   ((corner & 1) ? 700 : -700);
                        world[1] = height;
                        world[2] = czw +
                                   ((corner >> 1) ? 700 : -700);
                        to_view(r, world, qv[corner].view);
                        qv[corner].uv[0] = (corner & 1);
                        qv[corner].uv[1] = (corner >> 1);
                        qv[corner].light[0] =
                            qv[corner].light[1] =
                                qv[corner].light[2] = 110;
                    }
                    for (tri = 0; tri < 2; tri++) {
                        RVertex tv[3];
                        tv[0] = qv[0];
                        tv[1] = qv[tri ? 3 : 1];
                        tv[2] = qv[tri ? 2 : 3];
                        draw_triangle(r, tv, tex, 0, 8);
                    }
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
    r->blend_alpha = 0.78;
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
 * unread: ours derives entries (inference) from the
 * objective (sentinel), the hero's locked target
 * (selected) and other alive dynamics objects on
 * screen, fraction 1, cap 37.  Name labels retail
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
            if (dist <= 9000)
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
    VmObject *hero = vm_local_hero(vm);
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

    /* Phase message: typewriter reveal, centred at y=128
     * (player 0), colour 0xa040ff00 (0x00465d10).  Drawn
     * regardless of the hud bit, as in retail. */
    if (pr->message.id != 0 && pr->message.text &&
        pr->message.age <= pr->message.duration + 1 &&
        pr->message.revealed > 0) {
        int y = 128 * h / 480;
        hud_text_centred(r, font, y, pr->message.text,
                         pr->message.revealed, 64, 255, 0);
    }
    if (pr->banner_text && pr->banner_frames > 0)
        hud_text_centred(r, font, 96 * h / 480, pr->banner_text,
                         (int)strlen(pr->banner_text),
                         255, 192, 64);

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
            /* Selected units get a white frame (batch 22;
             * retail selection draw not read). */
            {
                int si;
                for (si = 0; si < pr->n_map_selection; si++)
                    if (pr->map_selection[si] == o) {
                        hud_rect(r, mx - 4, my - 4, 9, 1,
                                 255, 255, 255);
                        hud_rect(r, mx - 4, my + 4, 9, 1,
                                 255, 255, 255);
                        hud_rect(r, mx - 4, my - 4, 1, 9,
                                 255, 255, 255);
                        hud_rect(r, mx + 4, my - 4, 1, 9,
                                 255, 255, 255);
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
     * 0x80909090, "x %d" secondary at x=500).  The row
     * constants (0x004ab5b8..) are address-only in the
     * evidence, so exact row y positions remain labelled
     * inference; x=8 / x=500 / formats / colours are
     * evidenced. */
    {
        VmObject *hero = vm_local_hero(vm);
        double frac = 1;
        int row = 8;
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

        /* Counters, left column x=8 (0x004179f0). */
        snprintf(buf, sizeof buf, "%ld", pr->score);
        hud_text(r, font, 8, row, buf, (int)strlen(buf),
                 16, 192, 16); /* HUD green 0x8010c010 */
        row += 22;
        /* Shield percent (0x0045e360): red below 10%. */
        snprintf(buf, sizeof buf, "%d%%", (int)(frac * 100));
        hud_text(r, font, 8, row, buf, (int)strlen(buf),
                 frac < 0.1 ? 255 : 0, frac < 0.1 ? 0 : 255,
                 0);
        row += 22;
        if (pr->phase_count > 0) {
            snprintf(buf, sizeof buf, "%ld/10",
                     pr->phase_count);
            hud_text(r, font, 8, row, buf, (int)strlen(buf),
                     0, 255, 0);
            row += 22;
        }
        /* Mission timer (0x0043fff0): count/22, red
         * under 220. */
        if (vm->timer_armed) {
            int red = vm->timer < 220;
            snprintf(buf, sizeof buf, "%ld", vm->timer / 22);
            hud_text(r, font, 8, row, buf, (int)strlen(buf),
                     red ? 255 : 0, red ? 0 : 255, 0);
            row += 22;
        }
        /* Multiplayer standings "%s: %d", leader in
         * 0x80909090 grey (0x004179f0). */
        if (pr->nstandings > 1) {
            int i, leader = 0;
            for (i = 1; i < pr->nstandings; i++)
                if (pr->standings_score[i] >
                    pr->standings_score[leader])
                    leader = i;
            for (i = 0; i < pr->nstandings; i++) {
                snprintf(buf, sizeof buf, "%s: %ld",
                         pr->standings_name[i],
                         pr->standings_score[i]);
                if (i == leader)
                    hud_text(r, font, 8, row, buf,
                             (int)strlen(buf), 144, 144,
                             144);
                else
                    hud_text(r, font, 8, row, buf,
                             (int)strlen(buf), 0, 255, 0);
                row += 22;
            }
        }
        /* Secondary ammo "%d" at x=540; lives "x %d"
         * at x=500 (0x00418090/0x004179f0). */
        if (hero && hero->secondary_rounds > 0) {
            snprintf(buf, sizeof buf, "%ld",
                     hero->secondary_rounds);
            hud_text(r, font, 540 * w / 640, h - 46, buf,
                     (int)strlen(buf), 16, 192, 16);
        }
        if (vm->lives > 0) {
            snprintf(buf, sizeof buf, "x %ld", vm->lives);
            hud_text(r, font, 500 * w / 640, h - 46, buf,
                     (int)strlen(buf), 16, 192, 16);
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
            double alt = vm_ground_height(vm, hero->pos[0],
                                          hero->pos[2]) -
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
    if (pr->objective && vm_local_hero(vm)) {
        double dx = pr->objective->pos[0] -
                    vm_local_hero(vm)->pos[0];
        double dz = pr->objective->pos[2] -
                    vm_local_hero(vm)->pos[2];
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
    else if (vm_local_hero(vm)) {
        VmObject *o, *nearest = NULL;
        double best = 1e30;
        for (o = vm->objects; o; o = o->next) {
            double dx, dz, d;
            if (o->destroyed || !o->type || !o->type->group ||
                strcmp(o->type->group, "aliens") != 0)
                continue;
            dx = o->pos[0] - vm_local_hero(vm)->pos[0];
            dz = o->pos[2] - vm_local_hero(vm)->pos[2];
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
    RenderSettings def = { 512, 0, 13000, 22000, 1, 20500, 0, 0, 0, 0, 0, { 0, 0, 0 }, NULL, 0 };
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
    {
        char root[1024];
        snprintf(root, sizeof root, "%s/ppm", app_root);
        cache.ppm_root = xstrdup(root);
    }

    /* Retail order (0x0040fe40): sky pass (flat sky mesh /
     * model sky, sun sprite, fog off), then terrain, then
     * objects, with the world far plane. */
    if (r.opt_sky) {
        draw_sky_background(&r, env, &cache);
        draw_cloud_plane(&r, env, &cache);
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
    draw_projectiles(&r, vm);
    draw_effects(&r, vm, &cache);
    if (r.opt_lensflare)
        draw_lensflare(&r, env, &cache);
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
        /* RGB sliders (video page rows 10-12): percent
         * gain per channel, inference. */
        int px, c;
        for (px = 0; px < out->w * out->h; px++)
            for (c = 0; c < 3; c++) {
                int v = out->rgb[px * 3 + c] *
                        (100 + settings->gamma_rgb[c] * 10) /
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
        default: stats->sky_pixels++; break;
        }
    }
    tex_cache_free(&cache);
    free(r.zbuf);
    free(r.idbuf);
    return 1;
}
