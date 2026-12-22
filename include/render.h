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

typedef struct RenderImage {
    int w, h;
    unsigned char *rgb;      /* w*h*3 */
    /* Batch 68 mip chain: owned half-size levels
     * (mips[0] is level 1), built by
     * render_image_build_mips, freed with the image.
     * Only texture-cache images carry a chain; never
     * copy an image that has one. */
    struct RenderImage *mips;
    int nmips;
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
/* Build the mip chain (batch 68) via repeated
 * render_image_mip_half down to 1x1-ish; no-op if
 * already built.  Returns levels built. */
int render_image_build_mips(RenderImage *img);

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
    double cloud_grey;       /* cloud vertex grey below the
                                layer: transitions 0 -> 64
                                over a sky change (batch 63) */
    int has_cloud_grey;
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

/* Near-cloud white overlay value (batch 63, scene draw
 * 0x0040fe40): grey=alpha=v where v = trunc((600-dist) *
 * 140/600) + triangle(round((|cam_x|+|cam_z|)*0.005) & 31),
 * triangle folds >15 to 32-n.  Caller gates dist < 500. */
int render_cloud_overlay_value(double cam_x, double cam_z,
                               double dist);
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
    long map_markers;       /* battlescape unit markers
                               (0x0045d0b0/0x0045d400) */
    long minimap_blips;     /* battlescape minimap blips
                               (0x0045d9a0) */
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
    int gamma_rgb[3];   /* percent -100..100 (batch 60;
                           retail -250..250 step 10 shown
                           as percent) */
    /* Explicit point lights (batch 20); may be NULL.
     * Explosion effects add their own (inference). */
    const RenderPointLight *point_lights;
    int npoint_lights;
    /* Batch 49 debug render state (retail 0x00414090 toggles,
     * defaults from initview 0x0041f5a0): fill 1 point /
     * 2 wire / 3 solid, shade 1 flat / 2 gouraud, filter
     * 1 nearest / 2 bilinear / 4 mip-nearest / 6 trilinear.
     * 0 = retail default (3/2/2).  Filter values are the
     * D3D texture-filter enum retail writes to states
     * 0x11/0x12 (0x004142e0): 1 nearest, 2 linear,
     * 4 mip-linear, 6 trilinear; the software sampler
     * is bilinear within levels, 4 nearest level, 6
     * blends levels (batch 68 mip chain). */
    int fill_mode, shade_mode, filter_mode;
    /* Alpha stipple (batch 58): retail render-state init
     * 0x004142e0 loads stipple states 0x40..0x5e with
     * alternating 0x55555555/0xaaaaaaaa (50% checkerboard)
     * and enables state 0x1a from the alphastipple cap;
     * used when the device cannot blend ("no blend, so
     * stipple").  1 = semi-transparent passes discard
     * alternate pixels instead of alpha-blending. */
    int alpha_stipple;
    /* Lighting toggle (batch 60, video page row 1,
     * global 0x004efaec): 0 = default on, -1 = off,
     * 1 = on.  Retail reads it only in the two
     * display-object paths (0x00411c30 / 0x0041ad20):
     * off (or material bit0) takes the unlit
     * authored-colour path.  Terrain tiles do not read
     * it and stay lit. */
    int lighting;
    /* Split-screen HUD (batch 66): hud_hero overrides the
     * instrument/counter hero (NULL = local hero);
     * hud_base offsets the counter rows (retail base 241
     * full-frame for player 2, 0x004179f0; in a half-height
     * viewport image that is 241 - h/2). */
    const VmObject *hud_hero;
    int hud_base;
} RenderSettings;

/* Stipple pattern word for render state 0x40..0x5e
 * (retail 0x004142e0): even states 0x55555555, odd
 * 0xaaaaaaaa; 0 outside the range. */
unsigned int render_stipple_pattern(int state);

/* Debug toggle cycles (retail 0x00414090): which 0 = fill
 * (3->1->2->3), 1 = shade (2<->1), 2 = filter
 * (1->2->4->6->1).  Zero fields take retail defaults first. */
void render_debug_toggle(RenderSettings *settings, int which);

/* Player flash-colour fade (retail 0x0041e900): two player
 * entries; a nonzero entry has each byte reduced by 0x10,
 * clamped at 0, once per frame. */
void render_flash_fade(unsigned int flash[2]);

/* Device-capability decode (retail 0x0041ed00 + texture-
 * memory gate 0x0041ebc0): raw D3D caps words in, feature
 * flag word out.  disable is the user-disable mask; texture
 * memory below 0x3f0000 forces disable bit 2.  palettize_ok
 * is the 0x00424380 probe result.  *additive_unable (may be
 * NULL) reports the retail "unable to do additive" arm. */
typedef struct {
    unsigned int caps_a;   /* retail DAT_005d5934 */
    unsigned int caps_b;   /* retail DAT_005d593c */
    unsigned int caps_c;   /* retail DAT_005d5920 */
    unsigned int caps_d;   /* retail DAT_005d5938 */
    unsigned int caps_e;   /* retail DAT_005d5924 */
    unsigned int caps_f;   /* retail DAT_005d5928 */
    unsigned int caps_g;   /* retail DAT_005d592c */
    unsigned int disable;  /* retail DAT_005cd91c */
    unsigned int texture_mem;
    int palettize_ok;
} RenderCaps;
unsigned int render_caps_decode(const RenderCaps *caps,
                                unsigned int flags,
                                int *additive_unable);

/* Caps debug dump (retail 0x0041ef30): feature lines with
 * " ok" suffixes plus time-since-switch/game lines, written
 * NUL-terminated into buf.  Returns bytes written. */
int render_caps_dump(unsigned int flags, long switch_secs,
                     long game_secs, int game_centis,
                     char *buf, int cap);

/* Batch 50: D3DApp texture/page machinery (0x0046f000 /
 * 0x00497000 buckets).  Dirty-rect list: full-screen
 * validate (0x0046f950), list copy (0x0046f9f0), and
 * merge (0x0046fa60: invalid rects dropped, overlapping
 * rects unioned, more than 10 survivors collapse to one
 * bounding box).  Rects are {left, top, right, bottom}. */
typedef struct { int l, t, r, b; } RenderRect;
void render_dirty_full(RenderRect rects[3], int w, int h);
int render_dirty_copy(RenderRect *dst, const RenderRect *src,
                      int n);
int render_dirty_merge(RenderRect *out, const RenderRect *a,
                       int na, const RenderRect *b, int nb);

/* Driver/mode selection (0x0046f390/0x0046f480/0x0046f510/
 * 0x0046f600): drivers carry a compatibility mask, a
 * hardware flag and a mode-compat flag; modes carry a
 * mask + w/h/bpp.  Pick returns index or -100 (retail
 * sentinel).  render_choose_driver_mode resolves the
 * retail -24 (window) / -25 (any fullscreen) requests;
 * windowable is the display-depth window flag, rgb_ok the
 * caps 0x400000 arm.  Returns 1 on success. */
typedef struct {
    unsigned int mask;
    int hardware;
    int mode_compat;
} RenderDriver;
typedef struct {
    unsigned int mask;
    int w, h, bpp;
} RenderMode;
int render_pick_driver(const RenderDriver *drivers, int n,
                       unsigned int mask);
int render_pick_mode(const RenderMode *modes, int n,
                     unsigned int mask);
int render_mark_modes(const RenderDriver *driver,
                      const RenderMode *modes, int n,
                      int *compat, int current);
int render_choose_driver_mode(const RenderDriver *drivers,
                              int ndrivers,
                              const RenderMode *modes,
                              int nmodes, int windowable,
                              int rgb_ok, int *driver,
                              int *mode);

/* Scene begin/end gate (0x0046f310/0x0046f350): retail
 * counts nested BeginScene calls through a device
 * function pointer; begin fails (returns 0, retail 1 =
 * error) with no device or zero depth, end raises the
 * depth.  Ours is the same counter over render_scene. */
typedef struct { int device; int depth; } RenderSceneGate;
int render_scene_begin(RenderSceneGate *gate);
int render_scene_end(RenderSceneGate *gate);

/* Texture surface conversion (0x004975a0): RGB24 source
 * into an 8/16/32bpp surface described by channel masks,
 * honouring the type texture_flags alpha mode (bits 0-2:
 * 1 alpha, 2 alphabright, 4 alphainv, and authored
 * combos 3/5/6) and caps flags (0x800 = alpha arms
 * enabled, 0x20000000 = max-channel normalise for modes
 * 2/3).  Black texels convert to 0 in the alpha arm.
 * Returns 1, or 0 for an unknown bit depth (retail
 * fatal "Unknown RGB pixel format"). */
int render_convert_rgb(const RenderImage *src, int bpp,
                       unsigned int mask_r,
                       unsigned int mask_g,
                       unsigned int mask_b,
                       unsigned int mask_a,
                       unsigned int texture_flags,
                       unsigned int caps_flags,
                       void *dst, int dst_pitch);

/* Palette build + palettise (0x00497e80/0x00497f60):
 * unique RGB colours in first-seen order up to cap
 * (retail cap global; overflow returns 0 with *count at
 * the cap), then per-texel palette index bytes.
 * palettise returns 0 on a colour missing from the
 * palette (retail fatal) or count over cap. */
int render_palette_build(const RenderImage *src, int cap,
                         unsigned int *palette, int *count);
int render_palettise(const RenderImage *src,
                     const unsigned int *palette, int count,
                     int cap, unsigned char *dst,
                     int dst_pitch);

/* Batch 51: D3D device cluster head (0x00424000 /
 * 0x00427000 buckets).  Display-depth to driver-mask
 * (0x00427af0): 1/2/4/8/16/24/32bpp -> 0x4000..0x100,
 * anything else the -100 sentinel. */
int render_depth_mask(int bpp);

/* Texture-format picks over the enumerated format list
 * (retail stride 0x84; counts are the five channel-bit
 * counts the enum callback appends at +0x6c..+0x7c).
 * Palettised pick 0x00424380 (first field20==1 with flag
 * 0x20, suppressed by the 16bit switch), RGB pick
 * 0x004243d0 (counts 0,5,5,6,0 then 0,5,5,5,0), alpha
 * pick 0x00424470 (counts[1..4] 4,4,4,4 then 5,5,5,1).
 * All return index or -1. */
typedef struct {
    unsigned char flags;   /* entry byte 0 */
    int field20;           /* entry +0x20 */
    int counts[5];         /* entry +0x6c..+0x7c */
} RenderTexFormat;
int render_pick_palettised_format(const RenderTexFormat *fmts,
                                  int n, int force16);
int render_pick_rgb_format(const RenderTexFormat *fmts, int n);
int render_pick_alpha_format(const RenderTexFormat *fmts, int n);

/* Driver enumeration callback record (0x00424160, cap 5):
 * GUID + description (30) + name (50) + hardware flag +
 * 0x33 caps dwords copied from the hardware description
 * when present, else the software one.  Derived flags:
 * caps[33]&1, caps[40]!=0, and depth-mask & caps[39]
 * (zeroed when windowed rendering is unavailable).
 * Returns 1 to continue enumeration, 0 at the cap;
 * a hardware driver is skipped (returns 1, no record)
 * when skip_hardware is set.  Name/description copies
 * are bounded here; retail lstrcpyA is not (deviation). */
typedef struct {
    unsigned int guid[4];
    char description[30];
    char name[50];
    int hardware;
    unsigned int caps[0x33];
    int flag_a, flag_b, flag_c;
} RenderDriverInfo;
int render_driver_enum_add(RenderDriverInfo *drivers, int *count,
                           const unsigned int guid[4],
                           const char *name,
                           const char *description,
                           const unsigned int *hw_caps,
                           const unsigned int *sw_caps,
                           int skip_hardware, int window_ok,
                           int depth_bpp);

/* WM_SIZE resize decision (0x00427260): sizes clamp to
 * at least 50; surfaces recreate only when the new size
 * exceeds the current one or drops below half of it.
 * Minimized (wParam 1) and fullscreen/already-minimized
 * arms only validate + present.  Returns 0 = present
 * only, 1 = recreate surfaces, 2 = minimized. */
int render_resize_action(int minimized, int fullscreen,
                         int w, int h, int cur_w, int cur_h,
                         int *clamped_w, int *clamped_h);

/* Driver/mode selection dialogs (0x00427bb0/0x00427c40):
 * the dialog itself is Win32; the selection state is
 * ours.  preset validates the saved index against the
 * count (fallback when out of range); result returns
 * -25 on cancel, else choice-1 and saves the preset. */
int render_dialog_preset(int saved, int count, int fallback);
int render_dialog_result(int confirmed, int choice,
                         int preset, int *saved);

/* Retail command-line switches (0x00424ff0, tokens split
 * on " -"): feature/disable/misc flag words with the
 * retail defaults transform, texture-memory cap, game
 * flags, auto-blend and CPU-feature gates.  Unknown
 * tokens count into unknown (retail is fatal there;
 * ours reports).  Initial word values are the caller's
 * config state, as in retail. */
typedef struct {
    unsigned int features;   /* DAT_005cd914 */
    unsigned int disable;    /* DAT_005cd91c */
    unsigned int misc;       /* DAT_005cd918 */
    unsigned int texture_mem;/* DAT_005cd920 */
    unsigned int game_flags; /* DAT_005cd7a0 */
    int auto_blend;          /* notauto clears */
    int no3dx, notsc;
    int unknown;
} RenderSwitches;
void render_switches_defaults(RenderSwitches *sw);
int render_parse_switch(RenderSwitches *sw, const char *token);
void render_switches_finish(RenderSwitches *sw);

/* Batch 52: device cluster finish (0x00426000 /
 * 0x00422000 / 0x00423000 buckets).  Display-mode pick
 * (0x004265f0): the enumerated list is scanned and the
 * LAST 640x480x16 mode wins; no match keeps index 0.
 * Returns -1 for an empty list (retail copies mode 0). */
int render_pick_display_mode(const RenderMode *modes, int n);

/* Surface description init (0x00426850): 0x6c-byte desc
 * zeroed, dwSize set.  Create-surface caps arm
 * (0x00426810): the system-memory flag ORs 0x800 into
 * the desc caps word. */
void render_surface_desc_init(unsigned int desc[27]);
unsigned int render_create_surface_caps(unsigned int caps,
                                        int system_memory);

/* Front/back surface caps (0x00426880): windowed front
 * 0x200, back 0x2840 (+0x3800 triple-buffered); fullscreen
 * flipping chain 0x2218 (+0x4000 triple); the system-
 * memory flag ORs 0x800 into the back/chain caps.
 * Surface sizes clamp to at least 50. */
void render_surface_caps(int fullscreen, int triple,
                         int system_memory,
                         unsigned int *front_caps,
                         unsigned int *back_caps);
void render_surface_size_clamp(int w, int h, int *out_w,
                               int *out_h);

/* Palette entry flags (0x00426d80): system-palette
 * reserved entries get 0x40, the rest 1 — windowed
 * reserves 10 at each end, fullscreen 1 at each end.
 * Only built when the back buffer is palettised
 * (pixel-format flag bit 5). */
void render_palette_flags(int fullscreen,
                          unsigned char flags[256]);

/* Z-buffer (0x00426fa0): depth from the driver caps mask
 * (0x100 -> 32, 0x200 -> 24, 0x400 -> 16, 0x800 -> 8,
 * else 0 = unsupported); surface caps 0x20800, plus
 * 0x3800 on a hardware driver. */
int render_zbuffer_depth(unsigned int caps_mask);
unsigned int render_zbuffer_caps(int hardware);

/* Texture registry (0x00422e10): name slots of 50 bytes,
 * fatal in retail at count 0x77 ("Can only load 120
 * textures"); ours returns -1 there.  A nonempty name
 * loads immediately when loading is enabled and this
 * slot is next to load (loaded == count): load_ok is
 * the caller's load result, failure clears the name
 * and returns 0 without counting the slot.  An empty
 * name just counts.  Name copies are bounded (retail
 * lstrcpyA is not; deviation).
 * Handle table swap (0x00422f40): clear=0 restores the
 * saved 120 handles, clear=1 zeroes the first count;
 * repeating the current state is a no-op. */
typedef struct {
    char names[120][50];
    unsigned int handles[120];
    unsigned int saved_handles[120];
    int count;
    int loaded;
    int handles_cleared;
} RenderTexRegistry;
int render_texreg_add(RenderTexRegistry *reg, const char *name,
                      int load_enabled, int load_ok);
void render_texreg_set_handles(RenderTexRegistry *reg, int clear);

/* Render-state triple (0x00422fd0 set / 0x00423040 get):
 * three state words; set copies from src (NULL keeps
 * current) and reports through restore_needed whether
 * retail would restore render state (rendering ok). */
void render_state_triple_set(int cur[3], const int *src,
                             int rendering_ok,
                             int *restore_needed);
void render_state_triple_get(const int cur[3], int dst[3]);

/* Back-buffer clear flags (0x004233d0): 2 only when the
 * third state word is 3 and param bit 1 is clear, else 3.
 * Present rects (0x00423070 windowed arm): dirty lists
 * merged (batch 50) then offset by the client origin;
 * the fullscreen flip itself is the SDL present. */
int render_clear_flags(int third, unsigned int param);
int render_present_rects(RenderRect *out, const RenderRect *a,
                         int na, const RenderRect *b, int nb,
                         int origin_x, int origin_y);

/* Window-procedure decision (0x00422b10): returns an
 * action code and sets *handled (retail's result-set
 * flag).  Actions: 0 default, 1 paint (present when
 * windowed + rendering ok, else validate only),
 * 2 move (record client origin), 3 size (resize),
 * 4 activate (restore palette), 5 setcursor (hide in
 * fullscreen), 6 activateapp, 7 getminmaxinfo (minmax
 * receives min_w/min_h/max_w/max_h; -1 = untouched),
 * 8 moving, 9 ncpaint.  Inactive (retail DAT_005d449c
 * clear) handles nothing. */
int render_wndproc_action(unsigned int msg, int active,
                          int fullscreen, int rendering_ok,
                          int palette_ok, int win_w, int win_h,
                          int mode_w, int mode_h,
                          int *handled, int minmax[4]);

/* DirectDraw/D3D error string (0x004237f0): 117-entry
 * HRESULT table extracted from the binary; unknown
 * codes give the retail default string. */
const char *render_error_string(unsigned int hr);

/* ---- Batch 53: texture table, object walk, render-state
 * presets, mesh generators, quad templates ---- */

/* Texture table entry (retail stride 0x20 at 0x00f3d420):
 * name, memory estimate (+4), size/priority code (+0xc,
 * short), flag word (+0x18: bits0-2 alpha mode, bit3 and
 * bit5 caller flags, bit6/7 rescue compression, bit9
 * in-memory).  Cap 120 entries (register fatals at 120). */
typedef struct {
    char name[48];
    int est;
    short level;
    unsigned short flags;
} RenderTexEntry;
typedef struct {
    RenderTexEntry entries[120];
    int count;
} RenderTexTable;

/* Register/intern a texture name (0x00408080): dedupe by
 * name returns the existing index untouched; new entries
 * store level, alpha mode (mode 1 promoted to 2 when caps
 * bit 0x200 clear), flag bits 3/5 from flag_a/flag_b,
 * other flag bits preserved, bit8 cleared.  Returns -1
 * at the 120 cap (retail fatal "TOO MANY TEXTURES"). */
int render_tex_register(RenderTexTable *tab, const char *name,
                        int flag_a, int alpha_mode, int level,
                        int flag_b, unsigned int caps);
/* Memory estimate (0x00408200): base by level (0x81 ->
 * 0x400, 0x82/1 -> 0x1000, else 0x10000); x0x86/100 when
 * compressed_global and flag 0x20; factor 2 when caps
 * 0x40 clear or alpha mode active (nonzero, not mode 1
 * with caps 0x200), else 1; +0x200 when caps 0x40 set. */
int render_tex_estimate(const RenderTexEntry *e,
                        unsigned int caps,
                        int compressed_global);
/* Trim count to fit a memory budget (0x004082d0): walk
 * from the tail summing estimates until free+sum covers
 * need; returns the new count, or -1 if even freeing all
 * is not enough (retail fatal). */
int render_tex_trim_count(const RenderTexTable *tab,
                          int free_mem, int need);
/* Rescue texture memory (0x00408400): thresholds
 * {255,128,2} over entries [first,count) from the tail;
 * entries below threshold (or once need is met) restore
 * full estimate and clear compression bits 0xc0, others
 * quarter their estimate, set bit6, and add the quarter
 * to the rescued total.  A final pass quarters level
 * 0xff compressed entries again (bit7, rescued += 3x the
 * new estimate).  Returns total rescued. */
int render_tex_rescue(RenderTexTable *tab, int first, int need,
                      unsigned int caps, int compressed_global);
/* Load-all prefix reuse (0x00408570): count of leading
 * names identical to the previous load's name table
 * (retail stride 0x30); those textures stay loaded. */
int render_tex_prefix_match(const char (*prev)[48], int prev_count,
                            const char *const *names, int n);
/* Compressed (bits 0xc0) and in-memory (bit 0x200) counts
 * over the table (0x00408570 tail). */
void render_tex_flag_counts(const RenderTexTable *tab,
                            int *compressed, int *in_memory);
/* Release all textures (0x00421cd0) / from an index
 * (0x00421d00): handles cleared, count=loaded=index
 * (0 for all).  Names stay, as in retail. */
void render_texreg_release_all(RenderTexRegistry *reg);
void render_texreg_release_from(RenderTexRegistry *reg, int from);

/* Object-tree walk (0x004114a0): callback, then children,
 * then next sibling, recursively. */
typedef struct RenderObjNode {
    struct RenderObjNode *next, *children;
    void (*cb)(void *data);
    void *data;
} RenderObjNode;
void render_obj_walk(RenderObjNode *node);
/* Draw-list classify (0x004114e0): type flags &0xfff8==0
 * draws immediately (0), other types queue (1) except
 * 0xf000 which is skipped (2). */
int render_drawlist_classify(unsigned int type_flags);
/* Object cull decisions (0x00411c30): far cull when clip
 * flag 0x20 set and view_z-radius beyond far plane;
 * screen cull when the projected extent misses the
 * viewport rectangle. */
int render_object_far_culled(float view_z, float radius,
                             unsigned int clip_flags,
                             float far_plane);
int render_object_screen_culled(float sx, float sy, float extent,
                                float width, float height);
/* Cross product (c-b)x(a-b) (0x00413a30). */
void render_cross3(const float a[3], const float b[3],
                   const float c[3], float out[3]);

/* Render-state presets as (state,value) pair lists.
 * z on/off (0x00413de0 dead / 0x00413e10): states 7,14.
 * Alpha set (0x00413e40, caps-aware; 0x00413fa0 always
 * full) and restore (0x00413ee0, saved src/dest blend).
 * Caps bit 0x200 selects the reduced arm, bit 0x800 adds
 * state 0x21.  Returns pair count (out holds >=6). */
typedef struct { int state, value; } RenderStatePair;
int render_rs_z(RenderStatePair *out, int on);
int render_rs_alpha_set(RenderStatePair *out, unsigned int caps,
                        int always_full);
int render_rs_alpha_restore(RenderStatePair *out,
                            unsigned int caps,
                            int saved_src, int saved_dest);

/* Create-device plan (0x00421d60): decision bits for the
 * live surface path.  flags bit0 = fullscreen request,
 * bit1 = driver-dialog allowed (inference from caller
 * 0x00425617); returns bitmask: 1 show driver dialog,
 * 2 show mode dialog, 4 fullscreen surfaces, 8 windowed
 * surfaces, 16 palette, 32 z-buffer, 64 viewport callback
 * after device create. */
int render_create_plan(unsigned int flags, int n_drivers,
                       unsigned int disable, unsigned int caps);
/* Viewport rectangle (0x00425940): x/y zero, w/h as given,
 * scale fields 2.0/1.0/-1.0 and aspect term h*0.5
 * (constant 0x004ab918; field roles inference). */
void render_viewport_rect(int width, int height, float out[8]);

/* Procedural mesh vertex: position, normal, uv. */
typedef struct {
    float pos[3], normal[3], uv[2];
} RenderMeshVert;
/* Sine wave-grid mesh (0x00448010): n x n verts centred
 * on origin, spacing step, height
 * sin(col*2pi/(n-1) + phase + row*pi/(n-1))*amp,
 * uv = pos*uv_scale/step, normals accumulated from the
 * four neighbour cross products (offset table
 * 0x004ba4f8) then normalised; two triangles per cell.
 * Returns vertex count (n*n), triangle count via ntris;
 * indices are 3 per triangle.  Buffers must hold n*n
 * verts and 6*(n-1)*(n-1) indices. */
int render_wave_grid(int n, float step, float amp, float phase,
                     float uv_scale, RenderMeshVert *verts,
                     unsigned short *indices, int *ntris);
/* Hemisphere mesh (0x004484f0): (hseg-1) rings of
 * wseg+1 verts plus a pole vertex at (0,-radius,0);
 * ring lat from pi/2 step (pi/2)/(hseg-1), y=-cos(lat)*r
 * (negative-up), normal = position, u=col*u_step/wseg,
 * v=(row+0.4)/hseg (constant -0.4 at 0x004ac440);
 * pole uv (0.5,0).  Returns vertex count. */
int render_hemisphere(int wseg, int hseg, float radius,
                      float u_step, float v_step,
                      RenderMeshVert *verts,
                      unsigned short *indices, int *ntris);
/* Smooth vertex normals (0x004489b0): zero normals,
 * accumulate face cross products, merge normals of
 * coincident vertices whose dot exceeds 0.18 (double
 * constant 0x004ac450), normalise.  Faces are index
 * triples.  Retail fatals above 0x400 verts; returns 0
 * then, else 1. */
int render_smooth_normals(RenderMeshVert *verts, int nverts,
                          const unsigned short *faces, int nfaces);

/* Quad template (0x0045cc30 / 0x0045cd40 / 0x0045ce50):
 * four verts, x/y corners (x1,y1),(x2,y1),(x2,y2),
 * (x1,y2), shared colour/texture word, atlas-cell UVs
 * u {0.0625,0.08,0.08,0.0625}, v {0.8125,0.8125,0.85,
 * 0.85}.  Retail flushes the quad list when caps bit
 * 0x200 set; the setter returns that flush decision.
 * The 0x0045ce50 variant keeps the old word when tex is
 * zero and reports border actions: 1 = first-use border
 * draw, 2 = border redraw (saved index >= 0). */
typedef struct {
    float x, y, z, rhw;
    unsigned int word, colour;
    float u, v;
} RenderQuadVert;
int render_quad_template_set(RenderQuadVert quad[4],
                             unsigned int word,
                             float x1, float y1,
                             float x2, float y2,
                             unsigned int caps);
int render_quad_template_set_border(RenderQuadVert quad[4],
                                    unsigned int word,
                                    float x1, float y1,
                                    float x2, float y2,
                                    unsigned int caps,
                                    int *border_flag,
                                    int saved_index,
                                    int *flush);


/* ---- Batch 54: final rendering sweep ---- */
/* Vertex transform/project (0x00412c90): basis is 3x3 + translation
 * (12 floats), input stride 8 (pos + uv at 6,7), camera out stride
 * 3, screen out stride 8 (x, y, depth, rhw, colour, fog|clip, u, v).
 * Focal 512, near z >= 1, depth = (1 - 512/(z+512)) * 1.001988,
 * rhw = (512/z)/512; a near vertex reuses the previous rhw value
 * (retail stale-register behaviour, replicated).  Clip bits:
 * 1 left, 2 right, 4 top, 8 bottom, 0x10 near, 0x20 far.
 * Fog index round(z)>>7, >255 wraps to 0. */
int render_project_vertices(const float basis[12], const float *in,
                            float *cam, float *out, unsigned int colour,
                            int count, float cx, float cy,
                            float clip_l, float clip_r,
                            float clip_t, float clip_b, float far_z,
                            const unsigned int *fog_table);

/* Text cursor (0x00415d00 reset; 0x00415dc0/0x00416030 glyph emit).
 * Reset: x=8, y=24, colour 0x80af4faf, bank offset 0.  Emit gates on
 * y in [1,456]; advance = width + 1; a kerning partner emits a
 * second record centred on the width difference; control chars
 * (plain variant) drop y by 14 and reset x=8, stopping past 468. */
typedef struct {
    float x, y;
    unsigned int colour;
    int bank;
} RenderTextCursor;
typedef struct {
    float w, h;
    short page, kern_page;
} RenderGlyphCell;
typedef struct {
    int code;
    float x, y, w, h;
    unsigned int colour;
} RenderGlyphRec;
void render_text_cursor_reset(RenderTextCursor *c);
int render_glyph_emit(RenderTextCursor *c, const RenderGlyphCell *cells,
                      const char *text, int kern_variant,
                      RenderGlyphRec *out, int cap);

/* Font atlas glyphs (batch 61): the retail glyph table at
 * 0x004ba818 (stride 0x20: u0,v0,u1,v1,w,h,base,kern,page)
 * over ppm/menu/n_font.ppm (256x256, cells ~30x23 px).
 * Banks 0 / 0x100 / 0x200 share UVs; quad sizes are
 * 31x24 / 15x12 / 7x6 for full-width glyphs, narrower for
 * punctuation/space/I/1.  Advance is w + 1 (emit
 * 0x00415dc0, constant -1 at 0x004ab538).  Characters with
 * a zero table entry (" # & * < > [ ] ^ ` { | } ~, and $
 * outside bank 0) return 0 and draw nothing. */
typedef struct {
    int w, h;       /* quad size, px */
    int u, v, uw, vh; /* atlas rect, px in the 256 sheet */
} RenderFontGlyph;
int render_font_glyph(int bank, int ch, RenderFontGlyph *out);
int render_font_text_width(int bank, const char *s, int n);
typedef void (*RenderPixelFn)(void *ctx, int x, int y,
                              int r, int g, int b);
/* Draw text from the n_font atlas (black-keyed, colour
 * modulated by glyph luminance); atlas NULL draws solid
 * glyph boxes.  n < 0 draws the whole string. */
void render_font_draw(const RenderImage *atlas, int bank,
                      int x, int y, const char *s, int n,
                      int r, int g, int b,
                      RenderPixelFn pixel, void *ctx);

/* Fuzzline (0x00419da0 is the ribbon; 0x00419350 fuzzline):
 * segments = clamp(dist * 0.02, 4, 32) truncated; interior points
 * jittered by a random unit vector crossed with the line direction
 * scaled 128. */
int render_fuzzline_segments(float dist);
void render_fuzzline_jitter(const float dir[3], const float rnd[3],
                            float out[3]);
/* Ribbon half-width offset (0x00419da0): perpendicular in screen
 * space, width * rhw * 512, alternating v handled by caller. */
void render_ribbon_offset(float dx, float dy, float width, float rhw,
                          float out[2]);
/* Beam quad (0x0041a4b0): axis scaled by width, minimum projected
 * length 0.6 * width * rhw enforced by recentring. */
void render_beam_axis(float ax, float ay, float bx, float by,
                      float width, float rhw, float out[4]);

/* Flare candidate list (0x0041c310): accept when 0 < z and
 * rhw < 20000 and dot > 0.915 (best) / 0.92 (hero arm); colour
 * 0x80cc0000, or 0x800000cc when the best is type 0. */
int render_flare_candidate(float z, float rhw, float dot, int hero_arm);
unsigned int render_flare_colour(int best_type);

/* Sutherland-Hodgman fan clip (0x0041de80): plane order
 * 0x10,0x20,0x08,0x02,0x04,0x01 (near first only when start_plane
 * is 0); all-far rejects; fan emitted reversed; reject when the
 * vertex pool exceeds 1014 or the polygon leaves 3..8.  New-vertex
 * flags are the AND of the edge (interpolation in retail also
 * lerps attributes; flags here are the observable decision). */
int render_clip_fan(const unsigned int flags[3], int start_plane,
                    int pool_count, int *out_idx, int *new_count);

/* Bounding-box mesh (0x00420230): 8 verts stride 8, degenerate
 * axes expanded by 48 each side, normal = normalised position. */
void render_bbox_mesh(const float mn[3], const float mx[3], float *out);
/* Sphere mesh (0x00447a30) and plane grid (0x00447e30) into the
 * shared procedural buffers; return vertex count, set tri count. */
int render_sphere_mesh(int wseg, int hseg, float radius,
                       float *verts, int vcap,
                       short *indices, int icap, int *tris);
int render_plane_grid(int n, float step, float uv_scale,
                      float *verts, int vcap,
                      short *indices, int icap, int *tris);

/* GetTexturePage (0x0046dab0): page byte of the found texture, or
 * -1 (retail fatals "<create> GetTexturePage %s Not Found"). */
int render_texture_page(int found, int page);
/* Error formatter (0x004700d0): vsprintf + "\r\n" into the global. */
int render_error_format(char *out, int cap, const char *fmt, ...);
/* Client rect (0x00470040): windowed uses the client size,
 * fullscreen the mode size. */
void render_client_rect(int fullscreen, int client_w, int client_h,
                        int mode_w, int mode_h, int *w, int *h);
/* Menu camera reset (0x0046e900): identity-ish basis with 0.99
 * diagonal terms, position 179200 each axis, state 3. */
void render_menu_camera_reset(float basis[12], float pos[3], int *state);
/* rdtsc pacing (0x0041e9a0 calibrate, 0x0041f3c0 init): cycles per
 * microsecond from the measured frequency; frame budget /30,
 * fallback 1000 when unmeasured. */
unsigned int render_pacing_calibrate(unsigned int freq, unsigned int ftol);
unsigned int render_pacing_budget(unsigned int freq, int measured);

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

/* Split-screen frame (batch 66): player 1 top half,
 * player 2 bottom half, each a half-height render_scene
 * with its own camera/hide/HUD hero; player-2 counters at
 * retail full-frame base 241 (divider row h/2 black,
 * inference).  Stats accumulate both halves. */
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
                       RenderImage *out, RenderStats *stats);

#ifdef __cplusplus
}
#endif
#endif /* RENDER_H */
