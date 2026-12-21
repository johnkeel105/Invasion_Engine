/* render.h — minimal software renderer for the Incoming
 * reimplementation (batch 8, docs/RENDERING.md).  No window
 * system or GPU dependency: renders the VM world (terrain
 * heightfield + tile textures, .ian object meshes, sky/fog
 * from the .odl environment) into an RGB framebuffer that can
 * be written as PPM.  Placement, scale, colours and light are
 * derived from shipped data; FOV and fog distances are not
 * evidenced in script handlers and are named inferences.
 */
#ifndef RENDER_H
#define RENDER_H

#include "vm.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int w, h;
    unsigned char *rgb;      /* w*h*3 */
} RenderImage;

int render_image_alloc(RenderImage *img, int w, int h);
void render_image_free(RenderImage *img);
/* Binary PPM (P6) load/save — the game's texture format. */
int render_ppm_load(const char *path, RenderImage *img);
int render_ppm_save(const char *path, const RenderImage *img);
/* Texture image ops (batch 15, retail cluster
 * 0x00498810-0x004993b0): nearest downsample by 2^n
 * (0x00499080, palette mip path), half-size 2x2 box mip
 * (0x00499190, non-palette path), in-place nearest resize
 * with 8.8 fixed-point steps (0x004993b0, square-only /
 * detail shift).  dst must be uninitialised/empty. */
int render_image_downsample(const RenderImage *src, int n,
                            RenderImage *dst);
int render_image_mip_half(const RenderImage *src,
                          RenderImage *dst);
int render_image_resize(RenderImage *img, int w, int h);

/* Environment from the .odl land/sky blocks.  Retail sky load
 * is 0x0042ce60 (batch 9 evidence, docs/RENDERING.md): either
 * "flat" (cloud texture + 8 RGB gradient stops + cloud level)
 * or a model sky ("N N N N N" + texture, e.g. moon), then fog
 * colour/bounds, ambiance/direct/from, and an optional
 * sunimage with color/size (defaults grey 128, size 96). */
typedef struct {
    char *land_texture[8];   /* land texture "..." low x8 */
    int nland_textures;
    char *sky_texture;       /* flat: cloud texture; model: canopy */
    int sky_flat;            /* authored "flat" */
    double sky_model[5];     /* model sky "17000 12 12 8 5" */
    int has_sky_model;
    double sky_rgb[8][3];    /* sky RGB gradient stops */
    int nsky_rgb;
    double fog[3];
    int has_fog;
    double fog_near, fog_far; /* fog ... bounds N N, when authored */
    int has_fog_bounds;
    double ambiance[3];
    double direct[3];        /* direct light colour */
    double direct_from[3];   /* direct ... from x y z */
    int has_light;
    double cloud_level;      /* cloud level N (negative-up) */
    int has_cloud_level;
    char *sun_texture;       /* sunimage "..." transparent alpha */
    double sun_color[3];     /* color R G B (default 128 grey) */
    double sun_size;         /* size N (default 96, retail) */
    int has_sun;
    double water_level;      /* top-level "water N" (oceanic/
                                egypt -523, negative-up) */
    int has_water;
    int level_index;         /* levels.txt index; retail
                                insets terrain UV windows by
                                1/512 when this is 2
                                (batch 24, 0x0042cb10) */
} RenderEnv;

/* Extract land/sky environment from a parsed .odl. */
void render_env_from_odl(const AscResult *odl, RenderEnv *env);
void render_env_free(RenderEnv *env);

/* Point light (batch 20, retail vertex front-end
 * 0x00412eb0): world position (y negative-up), colour in
 * 0..255 float scale, range, and intensity coefficient.
 * Retail term per vertex, gated on dot(normal,
 * unit(light-vert)) > 0 and range^2 - d^2 > 0:
 *   round(colour * intensity * (range^2 - d^2) * dot)
 * so intensity is authored ~1/range^2.  The retail
 * producer of the light array (0x004d65d8) is not yet
 * read; ours is fed from settings plus explosion effects
 * (labelled inference, docs/RENDERING.md). */
typedef struct {
    double pos[3];
    double colour[3];
    double range;
    double intensity;
} RenderPointLight;

typedef struct {
    long sky_pixels;
    long cloud_pixels;
    long sun_pixels;
    long terrain_pixels;
    long object_pixels;
    long projectile_pixels;
    long effect_pixels;      /* effects/sprites (batch 13) */
    long water_pixels;       /* water pass (batch 14) */
    long sprite_pixels;      /* billboard sprites (batch 14) */
    long lensflare_pixels;   /* lens flare overlay (batch 14) */
    long hud_pixels;
    long triangles_drawn;
    long triangles_culled;
    long objects_drawn;
    long child_objects_drawn;
    long objects_culled;
    long terrain_cells_skipped; /* tile bit 0x1000 (retail skip) */
    long terrain_flip_cells;    /* tile mirror bits 5/7 applied */
    long lod_full;           /* objects drawn at LOD slot 0 */
    long lod_reduced;        /* objects past LOD switch distance
                                (slots 1-3 are copies in shipped
                                data; batch 14) */
    long material_faces[8];  /* .ian faces by material id */
    long textures_loaded;
    long textures_missing;
    long point_lights;      /* point lights in the pool
                                this frame (batch 20) */
    long shadow_pixels;     /* terrain-draped shadow pass
                                pixels (batch 20) */
    long hud_quads;         /* instrument HUD quads drawn
                                (batch 20, 0x00418090) */
    long flare_elements;    /* lens-flare diamond elements
                                drawn (batch 23, 0x0041ca30) */
    long radar_blips;       /* radar unit arrows drawn
                                (batch 23, 0x00414fb0) */
    long radar_projectiles; /* radar projectile triangles
                                drawn (batch 23) */
    long terrain_tiles_drawn; /* land tiles submitted
                                (batch 24, 0x00411580/
                                0x004118a0) */
    long terrain_detail_high; /* 1 = 5x5 grid, 0 = corners
                                (batch 24) */
    long water_quads;       /* water wave quads drawn
                                (batch 24) */
    long sprites_drawn;     /* sprite-pool billboards drawn
                                (batch 24, 0x004166f0) */
    long sprites_culled;    /* sprite-pool entries gated
                                out (batch 24) */
    long markers_drawn;     /* target-marker diamonds
                                (batch 24, 0x0041ca30) */
} RenderStats;

typedef struct {
    double focal_px;         /* projection focal length in pixels;
                                retail constant 512 (0x00412b00,
                                batch 9).  0 = derive from fov_deg. */
    double fov_deg;          /* only used when focal_px == 0 */
    double fog_near;         /* default 13000 (retail level-load
                                default, 0x004401d0) */
    double fog_far;          /* default 22000 (retail default);
                                authored fog bounds override */
    double near_plane;       /* retail depth threshold 1 */
    double draw_distance;    /* retail world far 20500
                                (0x0040fe40); sky pass 258047 */
    /* Batch 18 video page toggles: 0 = default on
     * (zero-initialised settings keep the retail look),
     * -1 = explicitly off, 1 = on. */
    int fog, shadows, sky, lensflare;
    int detail;         /* 0 normal 1 high */
    int gamma_rgb[3];   /* -10..10 percent sliders */
    /* Explicit point lights (batch 20); may be NULL.
     * Explosion effects add their own (inference). */
    const RenderPointLight *point_lights;
    int npoint_lights;
} RenderSettings;

/* Render one frame.  Camera position is world/position space
 * (y negative-up); forward/up are orientation space (y up),
 * exactly as VmCamera carries them.  hide may name an object
 * to skip (the hero in cockpit view).  Textures resolve under
 * app_root/ppm.  Returns 1 on success. */
int render_scene(Vm *vm, const char *app_root,
                 const RenderEnv *env,
                 const double cam_pos[3],
                 const double cam_forward[3],
                 const double cam_up[3],
                 const VmObject *hide,
                 const RenderSettings *settings,
                 RenderImage *out, RenderStats *stats);

#ifdef __cplusplus
}
#endif
#endif /* RENDER_H */
