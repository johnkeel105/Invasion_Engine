/* vm.h — execution core for the Incoming reimplementation.
 *
 * Clean-room C99 written from the behaviour of the retail engine and
 * the shipped data (docs/VM.md).  Retail model being mirrored:
 *
 *  - .mdl compiles at level load into a flat instruction array
 *    (stride 0x10, cap 2,000): {state, handler, data size, data}.
 *    State 1 = ready, state 3 = done.  Handlers are dual-mode:
 *    mode 0 compiles, mode 1 executes and either sets state 3 or
 *    leaves state 1 (blocking / looping) and may redirect the
 *    walker's next-instruction index.
 *  - Task blocks compile to linked instruction nodes; each object
 *    carries a current task node and a state byte.
 *  - Conditions compile into a fixed 0x4c-byte block at the head of
 *    an instruction's data (if/do/wait_until) or behind a pointer
 *    in a task node (break_task_if); a separate evaluator walks it.
 *
 * Here the compiled forms are ordinary C structures with the same
 * roles and state transitions; semantics that are not yet
 * decompiled go through named stub callbacks, counted at run time.
 * Module names are ours; only d3dmain.c is evidenced as original.
 */
#ifndef VM_H
#define VM_H

#include "asc.h"
#include "ian.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Vector phrases (position arguments) */

typedef enum {
    VEC_ABSOLUTE,        /* N N N */
    VEC_ON_GROUND,       /* N on ground N (y from terrain) */
    VEC_RANDOM,          /* random */
    VEC_GENERATION_POINT,/* at generation point (authored list) */
    VEC_GENERATION_RAND, /* at generation point RAND (0x0043a0e0 case 11) */
    VEC_CLOSEST,         /* closest "group" to me */
    VEC_RADIAL           /* radial to "group" at N */
} VecKind;

typedef enum {
    VEC_REL_NONE,
    VEC_REL_TO_NAME,     /* relative|local to "name" */
    VEC_REL_TO_ME,       /* relative to me */
    VEC_REL_TO_CLOSEST,  /* relative to closest "group" */
    VEC_REL_TO_POINT,    /* relative to N N N / N on ground N */
    VEC_REL_TO_CAM       /* relative tocam */
} VecRelKind;

typedef struct {
    VecKind kind;
    double v[3];         /* absolute / on-ground x,z / radial radius */
    char *name;          /* closest/radial group (owned) */
    VecRelKind rel;
    char *rel_name;      /* relative target name/group (owned) */
    double rel_point[3];
    int rel_on_ground;
} VecPhrase;

/* Parse a vector phrase from command arguments starting at *index;
 * advances *index past it.  Returns 0 on malformed args. */
int vec_parse_args(const AscArg *args, int nargs, int *index,
                   VecPhrase *out);
void vec_phrase_clear(VecPhrase *v);

/* ------------------------------------------------------------------ */
/* Conditions */

typedef enum { CMP_LT, CMP_LE, CMP_EQ, CMP_GE, CMP_GT, CMP_NE } CondCmp;

typedef enum {
    COND_FLAG,             /* flag N set|clear */
    COND_PROC_TERMINATED,  /* proc "name" terminated */
    COND_DESTROYED,        /* "name" [not] destroyed */
    COND_NO_OPERATE,       /* "name" no operate */
    COND_NUMBER_OF,        /* number_of "group" cmp N */
    COND_NUMBER_OF_KIND,   /* number_of_baddies|attackers|humans|allies */
    COND_FRAMECOUNT,       /* framecount [& mask] cmp N [seconds] */
    COND_RAND,             /* rand & mask cmp N */
    COND_TIMER,            /* timer cmp N */
    COND_VEL,              /* vel cmp N */
    COND_SPEECH_ENDED,     /* speech_ended */
    COND_DISTANCE          /* distance_between A and B cmp N */
} CondKind;

typedef enum {
    SIDE_NAME, SIDE_ME, SIDE_WAYPOINT, SIDE_CLOSEST, SIDE_POINT
} CondSideKind;

typedef struct {
    CondSideKind kind;
    char *name;          /* label/group, or closest group (owned) */
    char *to_name;       /* closest ... to "name" (owned, may be NULL) */
    VecPhrase point;     /* SIDE_POINT */
} CondSide;

typedef struct {
    CondKind kind;
    int negated;         /* "not destroyed"; flag clear uses value */
    long index;          /* flag index */
    int value;           /* flag set=1 clear=0 */
    char *name;          /* proc / destroyed / number_of (owned) */
    int number_kind;     /* COND_NUMBER_OF_KIND: 0 baddies 1 attackers
                            2 humans 3 allies */
    long mask;           /* framecount/rand & mask, -1 = none */
    CondCmp cmp;
    double number;       /* comparison value (seconds already x30) */
    CondSide side[2];    /* COND_DISTANCE */
} CondAtom;

typedef struct {
    CondAtom *atoms;
    int *ops;            /* ops[i] joins atoms[i] and atoms[i+1]:
                            0 = and, 1 = or */
    int natoms, cap;
} CondExpr;

/* Compile a condition list from command arguments (the args of a
 * wait_until / if / do-terminator / break_task_if command, as
 * recorded by the batch-3 parser).  Returns 0 and sets err on
 * malformed input.  Caller frees with cond_expr_free. */
int cond_compile_args(const AscArg *args, int nargs, CondExpr *out,
                      char *err, size_t err_size);
void cond_expr_free(CondExpr *e);
/* Human-readable rendering for diagnostics (malloc'd). */
char *cond_expr_describe(const CondExpr *e);

/* World queries the evaluator needs.  The VM supplies defaults from
 * its own state; tests and future simulation code override them.
 * Any callback may be NULL, in which case a neutral default is used
 * (0 / false / origin) and counted in VmStats.unanswered_queries
 * when evaluated through the VM. */
typedef struct VmWorld {
    void *ctx;
    int (*flag_get)(void *ctx, int index);
    int (*proc_terminated)(void *ctx, const char *name);
    int (*object_destroyed)(void *ctx, const char *name);
    int (*object_no_operate)(void *ctx, const char *name);
    long (*number_of)(void *ctx, const char *group);
    long (*number_of_kind)(void *ctx, int kind);
    long (*framecount)(void *ctx);
    long (*rand_bits)(void *ctx);
    long (*timer)(void *ctx);
    double (*vel)(void *ctx);
    int (*speech_ended)(void *ctx);
    /* Position of a labelled object or first live group member. */
    int (*position_of)(void *ctx, const char *name, double out[3]);
    int (*closest_position)(void *ctx, const char *group,
                            const char *to_name, double out[3]);
    int (*waypoint_position)(void *ctx, double out[3]);
    int (*me_position)(void *ctx, double out[3]);
    double (*ground_height)(void *ctx, double x, double z);
    int (*generation_point)(void *ctx, double out[3]);
    int (*generation_rand)(void *ctx, double out[3]);
    int (*camera_position)(void *ctx, double out[3]);
} VmWorld;

/* Evaluate; me_position/vel are relative to the current object or
 * procedure context supplied through the world callbacks. */
int cond_eval(const CondExpr *e, const VmWorld *world);
/* Resolve a vector phrase to a world position through callbacks. */
int vm_vec_resolve(const VecPhrase *v, const VmWorld *w, double out[3]);

/* ------------------------------------------------------------------ */
/* Object types (.odl) and objects */

typedef struct VmType VmType;
typedef struct VmObject VmObject;
typedef struct VmTaskNode VmTaskNode;
typedef struct Vm Vm;

/* Dynamics kinds, in retail table order (0x004afa38 name table,
 * handler 0x00406a70).  The record is 14 floats at type+0x24 in
 * retail; field indices below mirror it. */
typedef enum {
    DYN_BIGSHIP = 0, DYN_TANK, DYN_HOVERCRAFT, DYN_PLANE,
    DYN_HELICOPTER, DYN_GUN, DYN_ALIEN, DYN_GRAVITY, DYN_VTOL,
    DYN_WEAPON, DYN_COW, DYN_NET, DYN_OTHER, DYN_NONE = -1
} VmDynKind;

typedef struct {
    int kind;              /* VmDynKind */
    double mass;           /* record[1] */
    double max_vel;        /* record[2]; gun: max gun angle (cos) */
    double min_vel;        /* record[3]; gun: min angle (cos),
                              weapon: range */
    double linear_acc;     /* record[4]; weapon: size */
    double angular_drag;   /* record[5], mass-scaled at load */
    double linear_drag;    /* record[6], mass-scaled at load;
                              gun: fire angle (cos) */
    double up_thrust;      /* record[7], scaled at load */
    double bank_stability; /* record[8] */
    double max_altitude;   /* record[9]; gun: max yaw (rad) */
    double min_altitude;   /* record[10]; gun: min yaw (rad) */
    double pitch_acc;      /* record[11], scaled at load */
    double yaw_acc;        /* record[12], scaled at load */
    double roll_acc;       /* record[13], scaled at load */
    /* Gun stops (batch 8, docs/IAN.md): authored max/min ang
     * (elevation degrees, stored by retail as cos(90-ang) in
     * record[2]/[3]) and max/min yaw (radians in record[9]/
     * [10]).  has_gun_stops bits: 1 elev max, 2 elev min,
     * 4 yaw max, 8 yaw min. */
    double gun_elev_max_cos, gun_elev_min_cos;
    double gun_yaw_max, gun_yaw_min;
    int has_gun_stops;
} VmDynamics;

/* Kind index from a dynamics "..." name, DYN_NONE if unknown. */
int vm_dynamics_kind(const char *name);
/* Retail per-kind defaults (0x004079a0) into dyn (kind set). */
void vm_dynamics_defaults(int kind, VmDynamics *dyn);

/* Keyframe animation clip (.odl animate, retail handler
 * 0x00409560): ordered entries, each either a wait marker
 * (retail node id -1) or a part keyframe: the named child
 * type (resolved by preorder node search 0x00409940) and a
 * 12-float matrix (basis rows right/up/forward, then
 * translation; built by 0x00409040 from position/forward/up).
 * Stored at retail type+0x34, shared with animatemodel. */
typedef struct {
    char *part;              /* child type name, NULL = wait */
    double matrix[12];
} VmAnimEntry;

struct VmType {
    char *name;              /* type "name" */
    char *display_name;      /* name "..." field */
    char *group;             /* group "..." */
    char *subgroup;
    char *objfile;           /* first objfile path */
    double objfile_scale;    /* objfile ... scale N (default 1) */
    char *schematic;
    char *shadow;
    char *operate;           /* operate "..." [N N N] */
    double operate_vec[3];
    int has_operate_vec;
    char *oncollision;
    double lamp_pos[3];      /* lamplight x y z r g b range
                                (handler 0x00406210, record at
                                retail type+0x44, shared with
                                the cannons list head) */
    double lamp_colour[3];
    double lamp_range;
    int has_lamp;
    char *next_destroy;      /* nextdestroy "type" (handler
                                0x00409130): morph target type
                                name on projectile death */
    char *sfx;               /* sfx "..." name (retail type
                                +0x5e sfx-table index, handler
                                0x004076f0) */
    int sfx_channels;        /* [channels N], default 1 */
    long sfx_min, sfx_max;   /* [min N] 400 / [max N] 10000 */
    int sfx_loop;            /* [loop] */
    char *dynamics;          /* dynamics "..." name */
    VmDynamics dyn;          /* parsed dynamics record */
    int has_dynamics;
    int cannons;             /* cannons pos count (type+0x44) */
    int secondary_cannons;
    double cannon_pos[16][3];       /* authored offsets, model
                                       space (x right, y down,
                                       z forward) */
    double secondary_cannon_pos[16][3];
    char *texture;           /* texture "..." path (ppm/) */
    int texture_transparent;
    unsigned texture_flags;  /* retail type+0x18 word
                                (0x00480520): default 0x20
                                mipmap, 1 alpha, 2 alphabright,
                                4 alphainv, 8 transparent,
                                0x10 agponly; nomipmap clears
                                0x20 (batch 39) */
    int texture_level;       /* retail type+0xc: default 0x80,
                                uncompressable 0, low 0xff,
                                high 2 (batch 39) */
    int has_polyline;        /* polyline (0x00406580, batch
                                39): extra-data record of two
                                colours + a point; not in
                                shipped data */
    double polyline_point[3]; /* authored x y z (retail stores
                                 z,x,y order in the record) */
    unsigned polyline_colour[2]; /* ARGB-ish dwords, default
                                    0x80808080 each */
    int has_fuzzline;        /* fuzzline w=N len=N
                                (0x00406470; ENERGY 1/2 in
                                shipped weapons.odl): jittered
                                ribbon draw 0x00419350 */
    double fuzzline_w, fuzzline_len;
    char *objfile_as;        /* objfile as "type": inherit that
                                type's model (retail +0x38) */
    IanModel model;          /* loaded objfile model (batch 8);
                                valid when has_model */
    int has_model;
    int model_borrowed;      /* model aliased from another type */
    int model_missing;       /* objfile named but not loaded */
    double bounds_min[3], bounds_max[3]; /* model AABB incl.
                                child types (retail type+0x7c..) */
    int has_bounds;
    double radius;           /* collision broad-phase radius;
                                retail type+0x94 = model radius
                                (max |scaled vertex|, 0x0041fb30
                                via 0x00446b40).  Types without a
                                model keep the batch-6 inferred
                                cannon-extent proxy. */
    int death_mode;         /* retail type+0x66 top bits: 0 sink
                               in place, 1 fall with smoke
                               (sinkout1 0x00404e90 = 0x4708),
                               2 fall without smoke (duplicate
                               sinkout1 0x00404eb0 = 0x8708,
                               unreachable by first match) */
    long death_frames;      /* type+0x66 low 14 bits: sink
                               counter (flameout N 0x00404ed0;
                               sinkout1 sets 1800) */
    double hitpoints;        /* default 100 (retail type defaults) */
    double points;
    double colour[3];
    int has_colour;
    /* Sprite node (batch 14): "sprite u= v= w= h= size=
     * colour 1=R G B" + texture + position; 248 in shipped
     * .odl (nav lights, engine glow).  Drawn as a billboard
     * at the node offset. */
    int has_sprite;
    double sprite_u, sprite_v, sprite_w, sprite_h;
    double sprite_size;
    double sprite_colour[3];
    int has_sprite_colour;
    /* drawtype flags (batch 14): reflective / double sided /
     * semi transparent / self illuminating / gun_base /
     * viewh / flipx / flipz / alphainv / semiinv. */
    unsigned draw_flags;
    /* Procedural sphere/hemisphere (batch 20): "sphere
     * rad=N width=W height=H [repeat=U V]" (retail
     * 0x00405130/0x004051d0), earth/earthcloud/shield
     * types.  Mesh generated by the renderer. */
    int has_sphere;
    int sphere_hemi;
    double sphere_rad;
    int sphere_w, sphere_h;
    double sphere_repeat[2];
    VmAnimEntry *anim_entries; /* .odl animate clip */
    int n_anim_entries;
    char **anim_models;      /* .odl animatemodel type names
                                (0x00406150: count + type list
                                at type+0x34; consumer unread) */
    int n_anim_models;
    VecPhrase position;      /* child/sibling placement offset */
    int has_position;
    double forward[3], up[3];
    int has_forward;
    VmType *parent;          /* child/sibling hierarchy */
    VmType *first_child;
    VmType *next_sibling;
    const AscCommand *def;   /* defining command (borrowed) */
    int field_count;         /* field commands consumed */
};

/* VmType draw_flags bits (drawtype field). */
enum {
    VM_DRAW_REFLECTIVE = 1,
    VM_DRAW_DOUBLE_SIDED = 2,
    VM_DRAW_SEMI_TRANSPARENT = 4,
    VM_DRAW_SELF_ILLUMINATING = 8,
    VM_DRAW_GUN_BASE = 16,
    VM_DRAW_VIEWH = 32,
    VM_DRAW_FLIPX = 64,
    VM_DRAW_FLIPZ = 128,
    VM_DRAW_ALPHAINV = 256,
    VM_DRAW_SEMIINV = 512,
    VM_DRAW_FLIPY = 1024   /* retail drawtype flipy (batch 49) */
};

typedef struct {
    VmType **types;
    int ntypes, cap;
    int includes_followed;
    int includes_missing;
    int duplicates;          /* type names already registered */
    int models_loaded;       /* types with a loaded .ian model */
    int models_aliased;      /* objfile as "type" resolved */
    int models_missing;      /* objfile named, file not found */
    char error[256];
} VmTypes;

/* Build the type registry from a parsed .odl result.  include
 * commands are followed by loading the named file relative to
 * app_root (retail inlines them textually); each included file is
 * parsed with asc_parse_odl.  Results are kept alive by the caller
 * in `keep` (grown as needed) because type defs borrow them. */
typedef struct {
    AscResult *results;
    char **buffers;
    int n, cap;
} VmKeepAlive;

void vm_keepalive_free(VmKeepAlive *k);
int vm_types_load(VmTypes *types, const AscResult *odl,
                  const char *app_root, VmKeepAlive *keep);
VmType *vm_types_find(VmTypes *types, const char *name);
void vm_types_free(VmTypes *types);
/* Load every type's objfile model from pcobject/ under app_root
 * (retail model load 0x00408ac0 -> 0x0041ff30) and derive
 * radius/bounds.  Called by vm_types_load when app_root is
 * given; safe to call again (already-loaded types skipped). */
void vm_types_load_models(VmTypes *types, const char *app_root);
/* Transform a model-space offset (x right, y down, z forward)
 * into world position space for an object (retail cannon
 * transform 0x00412860 is the same 3x3 basis multiply). */
void vm_object_local_to_world(const VmObject *obj,
                              const double local[3],
                              double out[3]);

struct VmObject {
    int id;
    VmType *type;            /* may be NULL (unknown type name) */
    char *type_name;         /* as created (owned) */
    char *label;             /* label "..." (owned, may be NULL) */
    double pos[3];
    double forward[3], up[3];
    int has_forward;
    double hitpoints;
    int destroyed;
    int inert;
    int hero;                /* 0 none, 1 hero, 2 hero2 */
    int body_state;          /* player-body state (batch 37,
                                broadcast 0x0042a030): 1..13,
                                0 = none modelled */
    int body_state_prev;     /* saved state on broadcast */
    double body_spin;        /* broadcast spin rate 0.025
                                (0.02 for state 13) */
    int mission_critical;
    char *operate;           /* current operate target (owned) */
    char *oncollision;       /* current oncollision target (owned,
                                retail body+0xac; batch 25) */
    long operate_counter;    /* retail body+0x9c stage/burn counter */
    long operate_counter2;   /* retail body+0xa4 secondary counter */
    int sink_mode;           /* 0 none, 1 sink1, 2 sink2 (batch 25) */
    int dying;               /* death state (batch 34): 0 alive,
                                1 sinking 0x00491410, 2 falling
                                0x00491510; installed by
                                0x00491850 on hp < 0 when the
                                type has flameout/sinkout1 */
    long dying_counter;      /* body+0x9c frames to cleanup */
    double dying_fall_vel;   /* task+0x3c, init 0.09, +0.025/f
                                capped at 20 (fall only) */
    double dying_spin[2];    /* body+0x8c/+0x88 random spin
                                rates (fall only) */
    int dying_smoke;         /* body+0xa0 == 0: smoke trail */
    double operate_scale;    /* bshield pulse scale (batch 26,
                                0x00440e80); 0 = unset/1 */
    double operate_angle;    /* bshield rotation, radians */
    char *armed_with;        /* weapon type names (owned) */
    double armed_rate;
    char *secondary_armed_with;
    double secondary_rate;
    long secondary_rounds;
    char *attached_to;
    char *die_with;
    VmTaskNode *task;        /* current task node */
    VmTaskNode *task_head;   /* owned list head */
    int task_state;          /* retail object+0x50: 1 running, 3 done */
    long task_counter;       /* do/for counter (object+0x2c low bits) */
    int task_counter_armed;  /* object+0x2c bit 0x1000 */
    VmObject *next;          /* VM object list */
    long created_frame;
    int from_wdl;            /* placement vs mission create */
    /* Motion state (batch 5, docs/MOVEMENT.md).  Retail offsets:
     * velocity +0x5c, control inputs throttle +0x3c and
     * pitch/yaw/roll +0x68/+0x6c/+0x70, angular rates
     * +0x30/+0x34/+0x38, attack target +0x54.  Position and
     * forward/up live in the body record (+0x78, +0x30..) that
     * retail keeps beside this one; here they are pos/forward/up
     * above.  Y is negative-up: ground heights are <= 0 and
     * aircraft fly at negative y. */
    double vel[3];
    double ang_rate[3];      /* pitch, yaw, roll rates */
    double throttle;         /* control input, ~0..1 */
    double pitch_in, yaw_in, roll_in; /* control inputs -1..1 */
    VmObject *target;        /* attack/shoot/defend target;
                                player: locked/closest enemy
                                (retail body +0xb4) */
    VmObject *slave_master;  /* slave_to master, or NULL */
    int slave_fire;          /* body flag +0xca bit1: secondary
                                button with no secondary weapon;
                                slaved racks fire on it */
    int sfx_disabled;        /* body +0xca bit3: setsfx off
                                (handler 0x004835b0) */
    int auto_aim;            /* auto_aim "label" (0x004822c0):
                                enables the player auto-aim
                                gate for this object (batch 13,
                                docs/CORE.md) */
    int in_range;            /* body +0xca bit1 as set by the
                                turret aim 0x00432890 when the
                                target is within 12000 */
    int invulnerable;        /* body flag 0x100: hits register,
                                no damage (0x0047afa0) */
    int reflect;             /* body flag 0x2000: projectile
                                damage redirected to shooter */
    int no_collision;        /* no_collision/nocolide: skipped
                                by projectile collision */
    int is_volatile;         /* set_volatile: explodes on death
                                with splash (batch 13) */
    int usable;              /* usable: player-usable object */
    int attacking;           /* attacking create flag: counts
                                for number_of_attackers */
    char *fixed_to;          /* fixed_to "label" at V: rigid
                                offset from that object */
    double fixed_offset[3];
    struct VmObject *docked_to; /* hero docked on pad/pod
                                (0x00429d50 state 9, batch 28):
                                rigid attach, offset captured
                                at dock; undocks on player
                                axis input (inference) */
    double dock_offset[3];
    int dock_cooldown;       /* frames before re-dock after
                                undock (inference) */
    int anim_dir;            /* animate forward/backwards:
                                +1/-1, 0 stopped (retail root
                                node +0x84 float 1.0/2.0/0) */
    long anim_frame;         /* frames animated (diagnostic) */
    double anim_pos;         /* next clip entry to arm (retail
                                root +0x88 float entry index) */
    /* Per-part animation node state (retail hierarchy nodes:
     * current matrix +0x48, timer +0x84, armed magic 0x29a
     * at +0xa4).  One slot per animated child type. */
    struct VmAnimNode {
        const VmType *part_type;
        double matrix[12];   /* current, parent-local */
        double from[12];
        double target[12];
        double timer;        /* 1 -> 0 at 0.05/frame */
        int armed;
    } *anim_nodes;
    int n_anim_nodes, anim_nodes_cap;
    int morphed_dead;        /* morph wreck: alive bit cleared
                                (0x0047afa0 tail), drawn but not
                                counted/targeted, batch 21 */
    VmTaskNode *saved_task;  /* battlescape order: saved script
                                cursor/head (0x00492640/0x004907a0) */
    VmTaskNode *saved_task_head;
    VmTaskNode *order_head;  /* owned order task list */
    VmTaskNode *retired_order; /* freed on next issue/vm_free */
    int order_mode;          /* -1 none, else 0..8 order mode */
    int globalised;          /* globalise: spatial-grid
                                exemption flag +0xcb bit3
                                (0x00488920), NOT phase carry */
    int side_override;       /* collision "a" as "b" sets
                                a.side = b.side (0x00485a50);
                                -1 = use type group side */
    unsigned team_gate;      /* body flags 0x200 usable/pad,
                                0x400 attacking (batch 21
                                writers: usable 0x00489c30,
                                refuel_pads 0x0048add0,
                                attacking 0x00483130); set on
                                shooter owner + sides match:
                                hit registers, no damage
                                (0x0047afa0) */
    int female;              /* body +0xa8 bit0: f_ speech
                                prefix (0x0048b550) */
    double trail_offset[2][3]; /* settrail at V emitter offsets;
                                retail keeps two trail slots per
                                object (0x00488400: +0x9c/+0xa0,
                                "oh trail2 taken" on a third) */
    int ntrails;             /* 0..2 */
    double trail_hist[2][20][3]; /* ribbon nodes, newest first
                                (retail trail alloc 0x00445830:
                                16 trails x 20 nodes) */
    unsigned trail_col[2][20]; /* node colour, faded 0xdc/256
                                per shift (0x00435440) */
    double trail_size[2][20];  /* node size (head 7 single,
                                ~80 twin 0x004355a0) */
    int trail_hist_n[2];
    double pitch_override;   /* task +0x40: ground avoidance
                                0x004351e0 sets 15; altitude
                                hold decrements, pitch write
                                only at 0 */
    int mirror;              /* body +0xcb bit5: hierarchy
                                damage tail skipped (power_up
                                MIRROR, timer 1350) */
    long invuln_timer;       /* power_up INVUN frames (450) */
    long mirror_timer;
    long anim_counter;       /* frames of animation remaining */
    int player_index;        /* -1 none, 0 player, 1 player 2 */
    int net_id;              /* batch 16: network object id,
                                0 = local only */
    int net_owner;           /* player index owning this
                                object, -1 = none */
    int net_replica;         /* driven by peer state, not
                                local AI/damage */
    int net_destroy_sent;    /* batch 47: object-destroyed
                                message (retail type 11,
                                0x004750a0) already sent */
    double fuel;             /* setfuel 0x0048ec70: object
                                +0x28 fixed-point fuel
                                (0x7000000 full), +0x2c burn
                                rate = fuel / argument */
    double fuel_rate;
    double colour[3];        /* set_color 0x00480eb0 body
                                +0xa4 colour override */
    int has_colour;
    long fire_cooldown;      /* frames until main weapon refires */
    long secondary_cooldown;
    long damage_counter;     /* walker damage tail (0x00490c10) */
    int cannon_index;        /* cycles per shot (retail fire
                                0x00446070) */
    int secondary_cannon_index;
    double gun_home[3];      /* forward when gun stops first
                                engage (child-turret hierarchy
                                not modelled; docs/IAN.md) */
    int has_gun_home;
    double distance_travelled;
};

/* ------------------------------------------------------------------ */
/* Compiled program: flat instructions + task nodes */

typedef enum {
    INS_COMMAND,     /* ordinary handler: implemented or stub */
    INS_IF,          /* cond; jump to target when false */
    INS_JUMP,        /* unconditional jump to target */
    INS_DO_END,      /* loop end: kind/cond/count, jump to body */
    INS_PAUSE,       /* wait N frames */
    INS_WAIT_UNTIL,  /* block until cond */
    INS_PROCEDURE,   /* procedure entry marker (name, body range) */
    INS_END_PROCEDURE,
    INS_TASK,        /* attach task list to current/named object */
    INS_CREATE       /* instantiate object (subfields in cmd) */
} InsKind;

typedef struct {
    InsKind kind;
    int state;               /* retail: 1 ready, 3 done */
    const AscCommand *cmd;   /* borrowed from parsed .mdl */
    CondExpr cond;           /* IF / WAIT_UNTIL / DO_END / do_procedure */
    int has_cond;
    int target;              /* jump target instruction index */
    int loop_kind;           /* DO_END: 0 forever 1 while 2 until 3 for */
    long loop_count;         /* DO_END for: remaining (retail +0x54) */
    long loop_count_init;
    long pause_frames;
    long pause_remaining;
    VmTaskNode *task_head;   /* INS_TASK owned list */
    char *name;              /* procedure name (owned) */
    long terminate_after;    /* end_procedure loops, -1 = forever */
    long cmd_counter;        /* blocking command state
                                (mission_fail countdown) */
    int cmd_armed;
    int line;
} VmInstruction;

struct VmTaskNode {
    const AscCommand *cmd;   /* borrowed (or owned_cmd) */
    AscCommand *owned_cmd;   /* synthetic order command */
    VmTaskNode *next;
    CondExpr break_cond;     /* break_task_if, evaluated each step */
    int has_break_cond;
    /* do/if structure, mirroring retail node fields */
    VmTaskNode *body;        /* do/if body list head (owned) */
    VmTaskNode *else_body;
    int loop_kind;           /* do: 0 forever 1 while 2 until 3 for */
    long loop_count_init;
    CondExpr cond;           /* do while/until, if, wait_until */
    int has_cond;
    long pause_frames;
    int line;
    /* run-time state (retail packs the loop counter into the
     * owning object at +0x2c; node-local here) */
    VmTaskNode *body_cursor;
    long state_counter;
    int state_armed;
    /* Movement/combat node state (batch 5): retail object
     * +0x50 state (1 acquire / 2 engaged), +0x51 substate
     * (patrol point index, attack retry counter). */
    VecPhrase *points;       /* patrol/patrol_towards points */
    int npoints, points_cap;
    int point_index;
    int move_state;          /* 0 fresh, 1 acquiring, 2 engaged */
    int powerup_kind;        /* power_up resolved kind 0..9/99,
                                -1 unresolved (batch 39) */
    int retry;               /* attack target-acquire retries */
    VmObject *node_target;   /* defend: defended object */
    double home[3];          /* defend: home position */
    int has_home;
    /* Attack steering state (batch 13): retail task +0x51
     * substate (0 engage, 1 break-off to stored point,
     * 2 ground-avoidance detour), +0x52 fire counter,
     * +0x80/84/88 stored point. */
    int steer_substate;
    int steer_counter;
    double stored[3];
    int has_stored;
    double settle_vel;       /* vertical settle state
                                (retail task +0x60, batch 35) */
};

typedef struct {
    char *name;
    int start;               /* first body instruction index */
    int end;                 /* end_procedure instruction index */
    int pc;
    int active;
    int spawned;
    int terminated;
    long loops_done;
    long terminate_after;    /* -1 = loop forever (retail default) */
    CondExpr until_cond;     /* do_procedure_until condition */
    int has_until;
} VmProcedure;

typedef struct {
    long instructions_executed;
    long stub_calls;
    long tasks_spawned;
    long task_nodes_executed;
    long objects_created;
    long objects_destroyed;
    long frames_run;
    long unanswered_queries;
    long budget_overruns;
    long proc_slot_overflows; /* spawns beyond 5 retail slots */
    long shots_fired;        /* main-weapon fire events */
    long secondary_shots;
    long damage_events;      /* vm_damage_object calls that bit */
    long objects_moved;      /* objects integrated with motion */
    long projectiles_spawned;
    long projectiles_hit;    /* object collisions */
    long projectiles_expired;/* lifetime ran out */
    long projectiles_terrain;/* behaviour-fn terrain hits */
    long projectile_kills;
    long hero_deaths;        /* batch 63: respawn entries */
    long hero2_deaths;       /* batch 66: P2 respawn entries */
    long low_health_speech;  /* task-walker damage tail events */
    long morphs;             /* nextdestroy stage morphs */
    long player_frames;      /* playercontrols updates run */
    long slave_shots;        /* slave_to rack shots fired */
    long camera_updates;     /* camera state updates run */
    long present_events;     /* presentation events queued */
    long speech_started;     /* play_speech starts */
    long messages_shown;     /* phasemessage/levelmessage sets */
    long effects_spawned;    /* 48-slot effects pool spawns */
    long sprites_spawned;    /* 200-slot sprite pool spawns */
    long wuf_spawned;        /* startwuf sprite spawns */
    long smoke_spawned;      /* startsmoke sprite spawns */
    long trail_nodes;        /* trail ribbon nodes emitted */
    long explosions;         /* death explosions 0x0047c780 */
    long powerups_collected;
    long operate_calls;      /* dispatched operate callbacks */
    long oncollision_calls;  /* dispatched oncollision deaths */
    long point_lights;       /* blamp/brocket/bomb lights added */
    long body_collisions;    /* body-body push-outs 0x0047a210 */
} VmStats;

/* Player input abstraction (batch 7, docs/PLAYER.md).  Retail
 * keeps this in the player/camera struct at 0x0054d884:
 * buttons bitmask +0x8d8, axis_x +0x8dc (yaw), axis_y +0x8e0
 * (pitch, or throttle on ground kinds).  Axes are -1..1.
 * Button bits are the retail ones read in 0x0042baa0. */
#define VM_BTN_ROLL_POS   0x02
#define VM_BTN_ROLL_NEG   0x04
#define VM_BTN_SPEED_DOWN 0x10
#define VM_BTN_FIRE       0x20
#define VM_BTN_SPEED_UP   0x40
#define VM_BTN_SECONDARY  0x80
typedef struct {
    double axis_x;           /* yaw input, -1..1 */
    double axis_y;           /* pitch / throttle input, -1..1 */
    unsigned buttons;        /* VM_BTN_* bits */
} VmInput;

/* Camera state (batch 7, docs/PLAYER.md).  Retail mode numbers
 * are kept where evidenced (struct +0xc): 1 cockpit (gun hero),
 * 3 attached/focus script camera, 6 chase (non-gun hero,
 * 0x00429e60), 14 cockpit of a named object; 0 here = free.
 * Position is world/position space (y negative-up); forward/up
 * are orientation space (y up), as for objects.  No FOV is
 * evidenced in the script camera handlers. */
typedef struct {
    int mode;
    int saved_mode;          /* cam_mode last restores this */
    double pos[3];
    double forward[3], up[3];
    double offset[3];        /* cam_pos offset from attached */
    int has_offset;
    VmObject *attached;      /* cam_pos attached_to object */
    VmObject *focus;         /* cam_focus object */
    double focus_point[3];
    int has_focus_point;
    double dolly;            /* struct +0x80 */
    double dolly_speed;      /* struct +0x2c8, default 0.025 */
    long locked;             /* lockcamera value (0x005cce88) */
} VmCamera;

/* Presentation / mission-flow state (batch 10,
 * docs/PRESENTATION.md).  Retail anchors: phasestart
 * 0x00487510, phasemessage 0x00485f60 -> 0x00465c50 (id
 * 1..112, text from asc/language/phase.txt loaded by
 * 0x00465a90, typewriter reveal in draw 0x00465d10),
 * levelmessage 0x0048b050, alliedobjective 0x00482480,
 * critical_group 0x00482d40, hud 0x00486f20 (player struct
 * +0xd80 bit1), map_on/off 0x00489f30/0x00489ff0,
 * play_speech 0x00489ad0 (blocks until the speech channel
 * is free, wavs\stream\<name>.wav), playcdtrack 0x00487040
 * / playcdfast/slow 0x00487120, dosound 0x00488b20,
 * startwave 0x004867a0, mission_fail 0x00482ff0.
 * Audio output itself is batch 11: speech/cd/dosound are
 * queued presentation events with names and timing. */
typedef enum {
    PRES_PHASESTART, PRES_PHASEMESSAGE, PRES_LEVELMESSAGE,
    PRES_MESSAGE, PRES_SPEECH, PRES_CDTRACK, PRES_DOSOUND,
    PRES_STARTWAVE, PRES_HUD, PRES_MAP, PRES_OBJECTIVE,
    PRES_CRITICAL, PRES_MISSION_FAIL, PRES_BONUS,
    PRES_GOTO_LEVEL, PRES_SAVE_SNAPSHOT, PRES_SETSFX,
    PRES_RESPAWN_RELOAD, PRES_RESPAWN
} VmPresentKind;

typedef struct {
    long frame;
    int kind;                /* VmPresentKind */
    long value;              /* id / track / on-off / count */
    long value2;             /* duration / type / score delta */
    char *name;              /* speech/sound/label/group (owned) */
    char *text;              /* resolved message text (owned) */
    double pos[3];           /* dosound/startwave/objective */
    int has_pos;
} VmPresentEvent;

/* Phase-message slot (retail 0x004d73e8 stride 0x10:
 * age, duration, id, revealed).  Reveal is one character
 * per frame; age then counts to duration (0x00465d10). */
typedef struct {
    int id;
    long duration;
    long age;
    int revealed;
    char *text;              /* full resolved text (owned) */
} VmMessageSlot;

/* startwave ring (retail pool 48, lifetime 28 frames,
 * 0x0047c330). */
typedef struct {
    double pos[3];
    int type;                /* wavetype 0..3 */
    long age;
    int active;
} VmWave;

#define VM_PRESENT_WAVES 48
#define VM_PHASE_TEXT_MAX 112

typedef struct {
    int hud_on;              /* player +0xd80 bit1 */
    int map_on;              /* battlescape map (0x004496e0) */
    /* Battlescape view (batch 19: pan 0x0045c3b0 clamp
     * 15000..343400, orbit 0x0045c770 pitch 0.0245..1.178,
     * drag-select 0x0045bc90).  Centre/range drive the
     * top-down plot; yaw/pitch/dist are the orbit state
     * (retail eye = focus + dist*sin/cos; our plot stays
     * top-down — named deviation). */
    double map_cx, map_cz;   /* view centre, world units */
    double map_range;        /* half-width shown, world units */
    double map_yaw, map_pitch, map_dist;
    int map_dragging;        /* drag-select in progress */
    double map_drag_x0, map_drag_z0, map_drag_x1, map_drag_z1;
    long map_selected;       /* usable units in last rect */
    VmObject *map_selection[32]; /* 0x005ccdec, cap 32 */
    int n_map_selection;
    int map_kamikaze;        /* 0x005ccde8 bit5 toggle */
    /* Battlescape command state (batch 22).  Retail:
     * primary 0x005cce70, attacker focus 0x005cce74, focus
     * unit 0x005cce7c, hover friendly 0x005cce6c / snap
     * target 0x005cce78, hover class 0x005ccde0, command
     * menu open 0x004ec138 + hovered row 0x004d73e0,
     * move marker timer 0x004d71cc + pos 0x004dfd98/9c,
     * ack last index 0x004ec134. */
    VmObject *map_primary;
    VmObject *map_attacker;
    VmObject *map_focus;
    VmObject *map_hover;     /* player-side hover target */
    VmObject *map_snap;      /* enemy/usable snap target */
    int map_hover_class;     /* 0 ground, 1/3/7 friendly,
                                2/4/8 enemy, -1 UI */
    double map_cursor_x, map_cursor_z; /* world cursor */
    int map_menu_open;       /* right-button command menu */
    VmObject *map_menu_unit;
    int map_menu_row;        /* hovered row, -1 none */
    long map_marker_frames;  /* destination marker timer */
    double map_marker_x, map_marker_z;
    int map_ack_last;        /* last ack index, -1 none */
    unsigned map_rng;        /* ack random state (ours) */
    /* Battlescape page 0x0045e600 (batch 42): toolbar
     * icon actions, zoom percent 0..200 (DAT_005ccde4,
     * default 100), toggle bits (DAT_005ccde8 bits
     * 2/4/8), mouse pixel pos for the crosshair
     * (0x0044b0a0). */
    int map_zoom_pct;
    unsigned map_toggles;
    int map_mouse_x, map_mouse_y;
    int map_toolbar_hover;   /* icon id, -1 none */
    long phase_count;        /* 0x0054da78, phasestart ++ */
    long score;              /* bonuspoints accumulator */
    long player_score[2];    /* batch 67: per-player kill
                                score (retail hero body
                                +0xc4, counters 0x004179f0;
                                kill score++ as net roster) */
    VmObject *objective;     /* alliedobjective target */
    char *objective_label;   /* owned */
    char **critical_groups;  /* critical_group names (owned) */
    int ncritical, critical_cap;
    VmMessageSlot message;
    VmMessageSlot message2;  /* second slot 0x004d73f8:
                                other player's message
                                (0x00465bb0), stored+aged,
                                not rendered locally */
    char *banner_text;       /* message keyword text (owned) */
    long banner_frames;      /* frames remaining */
    char *speech_name;       /* current speech (owned) */
    long speech_until;       /* framecount when channel frees */
    int speech_active;
    int cd_track;            /* current CD track, 0 = none */
    int music_enabled;       /* retail gate 0x004d59bc == 1 */
    int cd_cycle;            /* playcdfast/slow cycle state */
    unsigned cd_mask;
    int mission_failed;
    int fail_complete;
    int fail_death;          /* fail from hero/critical death
                                (state-8 sequence, batch 55) */
    long next_level;         /* goto_level, -1 = none */
    /* Kill-earth sequence (batch 20, retail draw
     * 0x0040e8b0 + handler 0x00482200): counter frames
     * since kill_earth; colour bytes fade -3/frame to
     * 0x20, alpha +2/frame to 0xc0, at >80 frames rings/
     * debris/flash spawn and the white overlay
     * 0x80ffffff is set.  fade_alpha drives the
     * fullscreen fade quad (mesh builder 0x0040ece0). */
    int earth_kill_active;
    long earth_kill_frames;
    long fade_alpha;         /* 0..255 white overlay */
    /* Multiplayer standings for the HUD counters
     * (0x004179f0 "%s: %d", leader highlighted);
     * filled by net_poll (batch 20). */
    char standings_name[32][16];
    long standings_score[32];
    int nstandings;
    long on_victory, on_failure;
    VmWave waves[VM_PRESENT_WAVES];
    int wave_next;
    VmPresentEvent *events;  /* queued events, in order */
    int nevents, events_cap;
    char *phase_text[VM_PHASE_TEXT_MAX + 1]; /* by id, owned */
    char **lang_ref;         /* langref.txt entries (owned) */
    char **lang_local;       /* langlocal.txt entries (owned) */
    int nlang;
    char *scenario_text;     /* levels.txt scenario_text (owned) */
    long warnings;           /* out-of-range ids, missing wavs */
} VmPresent;

/* Stub dispatch: called for every command whose semantics are not
 * yet decompiled.  Return 1 = done this frame, 0 = still blocking
 * (called again next frame).  Default stub completes immediately
 * and is counted by keyword. */
typedef int (*VmStubFn)(Vm *vm, const AscCommand *cmd,
                        VmObject *object, void *ctx);

/* Terrain (batch 5): height grid 513x513 int16 (tland*.bin,
 * 526,338 bytes) and tile grid 128x128 uint16 (city2tc.bin,
 * 32,768 bytes).  World scale 700 units per height sample
 * (0x00476f50 multiplies by 1/700, clamps to 0..512).  Heights
 * are <= 0; y is negative-up. */
typedef struct {
    short *heights;          /* 513*513, index x*513+z */
    unsigned short *tiles;   /* 128*128, may be NULL */
    float *normals;          /* 513*513*3 vertex normals
                                (builder 0x0042de60, batch 37),
                                index (x*513+z)*3; y is
                                negative-up like positions */
    int loaded;
    double offset;           /* world shift from .odl sky offset
                                (145600 in africa/arctic/...;
                                levels with all-positive
                                coordinates have none) */
} VmTerrain;

/* Fire event: attack/shoot/defend reached a firing solution.
 * A real projectile is spawned (retail fire 0x00446070 ->
 * spawn 0x0047bda0, docs/PROJECTILES.md); this callback is the
 * presentation hook (muzzle flash/sound in retail) and may be
 * NULL.  It must not apply damage: flight/collision does. */
typedef void (*VmFireFn)(Vm *vm, VmObject *shooter,
                         VmObject *target, int secondary,
                         void *ctx);

/* Batch 16 network damage seam: called by projectile
 * collision before local damage.  Return 1 when the hit
 * was claimed by the network layer (owner/host applies
 * it), 0 to apply locally as usual. */
typedef int (*VmDamageFn)(Vm *vm, VmObject *victim,
                          VmObject *shooter, double damage,
                          void *ctx);

/* Projectile pool: retail carves 40 body records (stride 0xcc)
 * out of the body array (pool init 0x00477880, update
 * 0x00479380).  Lifetime is the weapon dynamics range field in
 * frames; damage is the weapon type hitpoints; velocity is
 * direction * dynamics max vel, integrated once per frame. */
#define VM_PROJECTILE_POOL 40
typedef struct {
    int active;
    double pos[3];
    double vel[3];
    long lifetime;           /* frames remaining (body +0xbc) */
    long age;
    double damage;           /* weapon hitpoints (body +0xb8) */
    VmType *weapon;          /* weapon type, may be NULL */
    VmObject *shooter;
    VmObject *target;        /* guided-missile target (+0xb4) */
    int side;                /* shooter side (body +200) */
    int secondary;
    double spin;             /* body +0x84 rotation, plasma
                                behaviours 0x00478050/0x00478400 */
    int net_visual;          /* batch 16: peer shot replica,
                                collides for effects only */
} VmProjectile;

/* Effects pool (batch 13, docs/CORE.md): retail 48 body
 * records (0x0047c040) with kind +0xc0 and lifetime +0xbc,
 * updated by 0x0047ce30.  Kinds: 0/1 debris (1 = smoke
 * trail), 2 fireball, 3 startwave ring, 4/5 wreck model,
 * 6 debris, 7 hit sparks, 8 explosion debris, 9 flash.
 * Purely visual: no damage radius.  The sprite pool is a
 * separate 200 records (0x00477880 first loop) for
 * billboard sprites 0x0047d730/0x0047d890. */
#define VM_EFFECT_POOL 48
/* Batch 31 wreck fragments.  Kind 4 (retail shatter
 * 0x0040cd30 + triangle subdivision 0x0040c720): the model
 * faces become triangle debris records (retail sprite-pool
 * records) with centroid position, outward velocity and
 * local verts scaled 1.3 about the centroid; updated by
 * 0x0040cee0.  Kind 5 (retail 0x0040c470): whole-model copy
 * whose verts fly apart with per-vertex random velocities;
 * updated by 0x0040c680. */
typedef struct {
    double pos[3];           /* world centroid */
    double vel[3];
    double v[3][3];          /* local verts rel. centroid */
} VmFragment;
typedef struct {
    int active;
    int kind;
    long life;
    double pos[3];
    double vel[3];
    double scale;
    unsigned colour;
    double basis[9];         /* wreck orientation rows:
                                right, down, forward (pos space) */
    VmFragment *frags;       /* kind 4, owned */
    int nfrags;
    double *frag_verts;      /* kind 5, owned: nfrag_verts*3 */
    double *frag_vels;       /* kind 5, owned */
    int nfrag_verts;
    int (*frag_faces)[3];    /* kind 5, owned */
    int nfrag_faces;
} VmEffect;
void vm_effect_free_fragments(VmEffect *e);

#define VM_SPRITE_POOL 200
/* Sprite kinds (ours; retail sprite records carry a type
 * index into the hardcoded texture table at 0x004d1b18:
 * fireglo/flack/effects/hudpag/lens/smoke/font). */
enum {
    VM_SPRITE_GENERIC = 0,   /* expire/hit glow */
    VM_SPRITE_SMOKE = 1,     /* smoke.ppm atlas */
    VM_SPRITE_WUF = 2,       /* startwuf: rotating sprite */
    VM_SPRITE_TRAIL = 3      /* settrail ribbon node sprite */
};
typedef struct {
    int active;
    int kind;                /* VM_SPRITE_* */
    long life;
    long life_init;
    double pos[3];
    double vel[3];
    double size;             /* world diameter */
    double growth;           /* size multiplier per frame */
    double rot;              /* billboard rotation, radians */
    double rot_rate;         /* radians per frame */
    int cell;                /* atlas cell index (4x4 sheets) */
    long frame_period;       /* batch 30: sprite tick 0x0047daa0
                                frame-advance period (retail
                                +0xc4); 0 = no advance (retail
                                stage field +0x9c == 14) */
    long frame_timer;        /* frames to next cell advance
                                (retail +0xc6) */
    unsigned colour;         /* ARGB; alpha 0 = opaque */
} VmSprite;

/* Mission environment state (batch 14, docs/RENDERING.md).
 * Retail keeps these in globals the sky load (0x0042ce60)
 * seeds from the .odl and the mission keywords rewrite:
 * fogging 0x0048a7f0 (immediate; fog table 0x0040c3a0),
 * directlighting 0x0048a930 / ambientlighting 0x0048ac00
 * (per-frame deltas over `frames`, non-blocking), sky
 * 0x0048a430 (flat: 8 RGB stops transitioned over `frames`
 * and the instruction blocks until done; model: texture
 * swap, immediate).  Current values here override the
 * level's RenderEnv in the renderer. */
typedef struct {
    int has_fog;
    double fog[3];
    double fog_near, fog_far;
    int has_ambient;
    double ambiance[3];
    double amb_delta[3];
    long amb_frames;         /* transition frames remaining */
    int has_direct;
    double direct[3];        /* direct light colour */
    double direct_from[3];   /* authored direction vector */
    double dir_delta[6];     /* colour xyz, direction xyz */
    long dir_frames;
    int has_sky;
    int sky_flat;
    char *sky_texture;       /* model sky texture (owned) */
    double sky_rgb[8][3];
    int nsky_rgb;
    double sky_delta[8][3];
    long sky_frames;
    double cloud_grey;       /* batch 63: 0 at sky-change
                                start, steps to 64 over
                                sky_frames (retail
                                DAT_0054d978 / delta
                                DAT_0054d9e4) */
    double cloud_grey_delta;
    int has_cloud_grey;
} VmEnv;

/* Point light added by operate callbacks (blamp 0x00445020,
 * brocket 0x00444ce0, bombexplode 0x00477b70 via the retail
 * adder 0x0040d3a0: 8-entry ring in the player struct).
 * Rebuilt every frame by vm_operate_step; consumed by the
 * renderer.  Pos is world space (y negative-up); colour is
 * the authored 0..255+ scale; intensity ~1/range^2
 * (inference, as batch 20). */
typedef struct {
    double pos[3];
    double colour[3];
    double range;
    double intensity;
} VmPointLight;

struct Vm {
    VmTypes *types;
    VmInstruction *ins;
    int nins, ins_cap;
    VmProcedure *procs;
    int nprocs, procs_cap;
    int main_pc;
    int main_done;
    VmObject *objects;
    int nobjects;
    int next_object_id;
    VmObject *hero;
    VmObject *hero2;         /* batch 66: create hero2 object
                                (split-screen player 2; also
                                the net guest craft) */
    int pending_player_state; /* batch 37: pending body
                                state for broadcast
                                0x0042a030, 0 = none */
    VmObject *local_hero;    /* batch 16: presentation hero
                                (camera/HUD); NULL = hero.
                                Sim scripts always see hero */
    VmObject *current;       /* object the running instruction acts on */
    unsigned flags;          /* 32 mission flags (indices 0..31 seen) */
    long framecount;
    int debug_overlay;       /* debug stats overlay
                                0x004213a0 gate (batch 39;
                                retail debug-flag bytes) */
    long timer;              /* settimer countdown (0x0043ffc0) */
    int timer_armed;         /* settimer N>0 arms, N<1 clears;
                                expiry fails mission (0x0043fff0,
                                message 98) */
    long game_time_limit;    /* timed-mode limit in frames,
                                0 = off (retail minutes
                                DAT_004d6990, countdown
                                0x0045de90, batch 40) */
    long game_time_elapsed;  /* frames since the limit armed */
    int game_time_expired;   /* countdown reached zero */
    long rand_state;         /* deterministic LCG for rand conditions */
    double waypoint[3];
    int has_waypoint;
    double (*gen_points)[3]; /* generation_points positions */
    int ngen_points, gen_points_cap;
    int gen_point_next;
    int human_slot_next;     /* 0x00471210 round-robin cursor */
    char **refuel_pads;
    int nrefuel_pads, refuel_pads_cap;
    VmWorld world;           /* overrides; ctx defaults to vm */
    VmStubFn stub;
    void *stub_ctx;
    VmTerrain terrain;
    double gravity;          /* mission gravity (default 2.2) */
    double drag_coeff;       /* mission drag_coeff (default 0) */
    VmFireFn fire;
    void *fire_ctx;
    VmDamageFn damage_hook;
    void *damage_ctx;
    struct NetSession *net;  /* batch 16, NULL = single
                                player (include/net.h) */
    VmProjectile projectiles[VM_PROJECTILE_POOL];
    int projectile_next;     /* round-robin slot search */
    VmEffect effects[VM_EFFECT_POOL];
    int effect_next;
    VmSprite sprites[VM_SPRITE_POOL];
    int sprite_next;
    VmPointLight point_lights[8]; /* retail 8-entry ring */
    int npoint_lights;
    int point_light_next;
    int rope_state;          /* DAT_0054da48: 0 idle, 1 active,
                                2 pod-ready, 3 release */
    double rope_pos[14][3];  /* rope verlet nodes 0x00443ec0 */
    double rope_vel[14][3];
    long lives;              /* player +0x4 short: power_up
                                EXTRA increments, death
                                decrements (batch 55) */
    int multiplayer;         /* retail DAT_0054bd70: >1 player
                                or net game (batch 55) */
    int split_screen;        /* batch 66: local two-player
                                (retail toggle DAT_0054bd6c,
                                player count DAT_0054bd68=2);
                                implies multiplayer respawn */
    long lives2;             /* P2 lives gate (batch 66;
                                multiplayer arms do not
                                decrement, batch 55) */
    int respawn2_active;     /* P2 state-8 countdown */
    long respawn2_timer;
    double death2_pos[3];
    int respawn_active;      /* player state 8 death sequence
                                (0x0042a410 case 8, batch 55) */
    long respawn_timer;      /* state-8 countdown, retail
                                0x96 = 150 frames */
    double death_pos[3];     /* state-8 camera centre */
    int game_over;           /* lives exhausted, single player
                                (retail DAT_004d59bc = 0) */
    int reload_pending;      /* snapshot reload requested
                                (retail 0x00487770) */
    int difficulty;          /* effective index 0..2
                                (DAT_004d69ac, select
                                0x004493e0); factor table
                                0x004b8e60 {1.35,1.1,1.0} */
    unsigned cheats;         /* retail flags 0x005cd7a0, batch 27
                                F-key toggles 0x0043fd90 */
    VmInput input[2];        /* player 1 / player 2 input */
    int controls_locked;     /* retail gate 0x005ccde8 bit0:
                                inputs zeroed, no fire */
    VmCamera camera;
    VmPresent present;       /* presentation/mission-flow state */
    VmEnv env;               /* mission environment overrides */
    char *app_root;          /* extracted game tree (owned,
                                may be NULL); speech wav timing
                                and language files resolve here */
    VmTaskNode *camera_task; /* camera_task list (owned) */
    VmTaskNode *camera_task_head;
    VmStats stats;
    /* per-keyword stub counts for the report */
    char **stub_names;
    long *stub_counts;
    int nstub_names, stub_names_cap;
    char error[256];
};

/* Compile a parsed .mdl into instructions/procedures/task nodes.
 * The AscResult must outlive the VM (commands are borrowed). */
int vm_compile_mdl(Vm *vm, const AscResult *mdl);
/* Instantiate .wdl placements (create/label/operate/inert/setcolor). */
int vm_load_wdl(Vm *vm, const AscResult *wdl);
void vm_init(Vm *vm, VmTypes *types);
void vm_free(Vm *vm);

/* Advance one frame (1/30 s): main stream, procedures, object tasks. */
void vm_step_frame(Vm *vm);
/* Run up to max_frames; returns frames actually run. */
long vm_run(Vm *vm, long max_frames);

/* Object helpers */
VmObject *vm_create_object(Vm *vm, const char *type_name,
                           const char *label, int from_wdl);
VmObject *vm_find_label(Vm *vm, const char *label);
long vm_count_group(Vm *vm, const char *group);
void vm_destroy_object(Vm *vm, VmObject *obj);
/* Damage (retail 0x0047ba30): hitpoints -= amount; destroyed
 * when the result goes below 0.  Returns 1 if the object died. */
int vm_damage_object(Vm *vm, VmObject *obj, double amount);
double vm_object_speed(const VmObject *obj);
/* Side for friendly-fire/targeting: 1 aliens, 2 human/allies,
 * 0 unknown (inference from group vocabulary; retail compares
 * the side short at body+200 / faction type+0x60). */
int vm_object_side(const VmObject *obj);
/* Spawn a projectile from shooter toward target (retail
 * 0x0047bda0).  Returns 1 when a pool slot was available. */
int vm_spawn_projectile(Vm *vm, VmObject *shooter,
                        VmObject *target, int secondary);
/* Per-frame projectile update (retail 0x00479380): behaviour,
 * lifetime, integrate, collide. */
void vm_update_projectiles(Vm *vm);
/* Spawn along an explicit direction (position space), the
 * retail body-forward fire path; target may be NULL or the
 * locked object for guided weapons. */
int vm_spawn_projectile_dir(Vm *vm, VmObject *shooter,
                            const double dir[3],
                            VmObject *target, int secondary);
/* Spawn with an explicit weapon type name (bomb/shell spark
 * and satellite splash spawners, batch 13). */
int vm_spawn_projectile_weapon(Vm *vm, VmObject *shooter,
                               const char *weapon_name,
                               const double pos[3],
                               const double dir[3],
                               VmObject *target);
/* Effects/sprites (batch 13): spawn into the 48/200 pools,
 * per-frame update, death explosion 0x0047c780 at an
 * object's position (flash, wreck, debris, ring, EXPLODE
 * sfx event), and the startwave ring 0x0047c330. */
int vm_spawn_effect(Vm *vm, int kind, long life,
                    const double pos[3], const double vel[3],
                    double scale, unsigned colour);
/* Point-light adder 0x0040d3a0: 8-entry ring, cap 8. */
void vm_add_point_light(Vm *vm, const double pos[3],
                        double r, double g, double b,
                        double range);

/* Cheat/debug flag bits (retail 0x005cd7a0). */
enum {
    VM_CHEAT_EASY_SHOOT = 0x001, /* F2 */
    VM_CHEAT_INVUN      = 0x002, /* F3 */
    VM_CHEAT_INF_LIVES  = 0x004, /* F4 */
    VM_CHEAT_INF_WEPS   = 0x008, /* F5 */
    VM_CHEAT_SMART      = 0x010, /* F6 */
    VM_CHEAT_FRAME_WAIT = 0x100  /* F10: frame wait off */
};
/* Toggle a cheat bit (0x0043fd90); banner text 30 frames,
 * name when turning on, "OFF" when turning off. */
const char *vm_cheat_toggle(Vm *vm, unsigned bit);

int vm_spawn_sprite(Vm *vm, int kind, long life,
                    const double pos[3], double size,
                    unsigned colour);
void vm_update_effects(Vm *vm);
void vm_explode_object(Vm *vm, VmObject *obj);
/* Operate/oncollision dispatch (batch 25, src/operate.c).
 * vm_oncollision_death runs the object's oncollision
 * callback on death (hp < 0); returns 1 when handled (the
 * caller must not generically destroy), 0 when there is no
 * implemented callback.  vm_operate_step runs per-frame
 * operate callbacks for the implemented set. */
int vm_oncollision_death(Vm *vm, VmObject *obj);
void vm_operate_step(Vm *vm);
/* Death state step (batch 34): sink 0x00491410 / fall
 * 0x00491510 handlers installed by 0x00491850; expiry or
 * ground contact explodes + destroys (retail hp = -999999
 * cleanup in unit update 0x004435c0). */
void vm_dying_step(Vm *vm);
void vm_startwave_ring(Vm *vm, const double pos[3]);
/* Player controls (retail 0x0042baa0, handlers 0x004911a0 /
 * 0x004910e0 / 0x00490d90, slave_to 0x0048e440): map
 * vm->input[player_index] onto the object's control inputs by
 * dynamics kind, fire on buttons, refresh the locked target.
 * Task handler returns -1 not handled, 0 blocking, 1 done. */
void vm_player_controls(Vm *vm, VmObject *obj, int player_index);
/* Presentation hero: local_hero when set, else hero. */
VmObject *vm_local_hero(Vm *vm);
/* Attach a task written as .mdl task text (batch 16
 * netbaddie AI); returns 0 on success. */
int vm_attach_task_text(Vm *vm, VmObject *obj, const char *text);
int vm_player_task_handler(Vm *vm, VmObject *obj,
                           VmTaskNode *node);
/* Camera commands (camera 0x00485390, cam_focus 0x0048f6e0,
 * cam_mode 0x0048f8e0, cam_pos 0x0048fcc0, cam_goto
 * 0x004902b0, cam_free 0x004905a0, lockcamera 0x0048b1b0).
 * Returns -1 not handled, 0 blocking (cam_goto), 1 done. */
int vm_camera_command(Vm *vm, const AscCommand *cmd,
                      VmObject *object);
/* Per-frame camera state update from mode/attached/focus. */
void vm_camera_update(Vm *vm);
/* Presentation (src/present.c, docs/PRESENTATION.md).
 * Load asc/language/phase.txt + langref/langlocal from the
 * app root; also records vm->app_root.  Returns 1 when the
 * phase table loaded. */
int vm_present_load_language(Vm *vm, const char *app_root);
const char *vm_phase_text(Vm *vm, int id);
/* Localised display name for a langref entry, or NULL. */
const char *vm_local_name(Vm *vm, const char *ref);
/* Show a phase message (retail 0x00465c50): id 1..112,
 * duration in frames after the typewriter reveal. */
void vm_present_phasemessage(Vm *vm, long id, long duration);
/* Per-player phase message (retail 0x00465bb0): slot 0 for
 * the local player, slot 1 for the other; id 1..0x70. */
void vm_present_phasemessage_player(Vm *vm, long id,
                                    long duration,
                                    int other_player);
/* Effective difficulty select (retail 0x004493e0):
 * non-campaign mode -> 1; campaign + hard flag -> 2;
 * campaign + menu difficulty honoured unless the
 * force-hard config bit is set (-> 2). */
int vm_select_difficulty(int mode, int menu_difficulty,
                         int hard_flag, int force_hard);
double vm_difficulty_factor(const Vm *vm);
/* Queue a presentation event (copies name/text). */
void vm_present_event(Vm *vm, int kind, long value, long value2,
                      const char *name, const char *text,
                      const double pos[3]);
const char *vm_present_kind_name(int kind);
void vm_present_clear_events(Vm *vm);
int vm_group_critical(Vm *vm, const char *group);
/* Environment keywords (src/env.c, batch 14): fogging,
 * directlighting, ambientlighting, sky/createsky,
 * startwuf, startsmoke.  -1 not handled, 0 blocking
 * (sky flat transition), 1 done. */
int vm_env_command(Vm *vm, const AscCommand *cmd,
                   VmObject *object, long *counter, int *armed);
/* Per-frame environment transition step + trail emission. */
/* Keyframe animation (batch 21): controller 0x0043c2a0 arms
 * one clip entry per frame (wait entries block until the
 * armed part finishes), steppers 0x0043c030/0x0043c160
 * advance part timers 0.05/frame interpolating matrices
 * (0x0042b8f0).  end_animation snaps to final keyframes
 * (0x0043c5a0).  Node lookup by name mirrors the preorder
 * search 0x00409940/0x0043c6c0. */
void vm_anim_step(VmObject *obj);
void vm_anim_end(VmObject *obj);
const struct VmAnimNode *vm_anim_node_for(const VmObject *obj,
                                          const VmType *part);
void vm_env_step(Vm *vm);
void vm_env_free(Vm *vm);
/* Presentation command dispatch: -1 not handled, 0 blocking,
 * 1 done.  counter/armed carry blocking state (mission_fail). */
int vm_present_command(Vm *vm, const AscCommand *cmd,
                       VmObject *object, long *counter,
                       int *armed);
/* Per-frame presentation update: message reveal/age, banner
 * and speech expiry, wave ageing. */
void vm_present_step(Vm *vm);
/* Battlescape view control (batch 19, see VmPresent). */
void vm_present_map_pan(Vm *vm, double dx, double dz);
void vm_present_map_orbit(Vm *vm, double dyaw, double dpitch,
                          double ddist);
void vm_present_map_drag_begin(Vm *vm, double x, double z);
void vm_present_map_drag_update(Vm *vm, double x, double z);
long vm_present_map_drag_end(Vm *vm); /* returns selected */
/* Modifier variant (batch 22): additive != 0 keeps the
 * existing selection and toggles each body in the rect
 * (retail 0x004595b0 with modifier held, 0x0045a820). */
long vm_present_map_drag_end_mod(Vm *vm, int additive);
/* Battlescape command path (batch 22, docs/CORE.md):
 * hover classification 0x00459e30, click dispatch
 * 0x0045a820, ack speech 0x00459820, ground move
 * 0x00459940, per-slot order helpers 0x00458fa0 /
 * 0x00459060, selection prune 0x004591b0, prev/next
 * usable 0x00458ca0 / 0x00458bb0, next/prev attacker
 * 0x00458a80 (+ inlined prev), status text 0x00458820,
 * command-menu callbacks 0x00458640 / 0x00458670 /
 * 0x004586a0 / 0x004587d0 / 0x00458800 (table
 * 0x004c46d0: REFUEL/STOP/LAND/SELFDESTRUCT/KAMIKAZE). */
int vm_present_map_hover(Vm *vm, double x, double z);
int vm_present_map_click(Vm *vm, double x, double z,
                         int modifier);
void vm_present_map_ack(Vm *vm, VmObject *speaker);
void vm_present_map_prune(Vm *vm);
VmObject *vm_present_map_cycle_unit(Vm *vm, int dir);
VmObject *vm_present_map_cycle_attacker(Vm *vm, int dir);
/* Battlescape page 0x0045e600 (batch 42): toolbar icon
 * action (held = mouse held arm: zoom icons step,
 * click arm jumps), usable/attacking counts
 * (0x00439890 / 0x004398d0). */
int vm_present_map_toolbar(Vm *vm, int icon, int held);
void vm_present_map_counts(Vm *vm, long *usable,
                           long *attacking);
void vm_present_map_status(Vm *vm, VmObject *obj,
                           char *buf, size_t buf_size);
int vm_present_map_menu_open(Vm *vm, double x, double z);
int vm_present_map_menu_fire(Vm *vm, int row);
extern const int vm_map_menu_modes[5]; /* order modes */
extern const char *const vm_map_menu_labels[5];
/* Battlescape order dispatch 0x00492640 (batch 21): modes
 * 0 move_to, 1 attack, 2 defend/refuel-pad, 3 stationary,
 * 4 refuel, 5 stop, 6 land, 7 kamikaze, 8 self-destruct.
 * Replaces the unit task, saving the script task for the
 * 0x004907a0 terminator to restore. */
void vm_issue_order(Vm *vm, VmObject *obj, int mode,
                    VmObject *target, double x, double z);
void vm_present_map_order(Vm *vm, int mode, VmObject *target,
                          double x, double z);
int vm_steer_to(Vm *vm, VmObject *obj, const double target[3]);
/* Batch 35 steering helpers.  Horizontal steer 0x0042ff60
 * (land/refuel): writes throttle/pitch/yaw inputs toward a
 * point in the XZ plane, returns horizontal distance or 0
 * on arrival (50, helicopter/vtol 100).  Break-off steer
 * 0x0042fd30 (attack/defend substate 1): same shape,
 * arrival under 1000.  Vertical settle 0x0042fba0: drives
 * body y toward target_y (helicopter via throttle, other
 * kinds via a damped velocity state), returns 1 settled.
 * Altitude hold 0x00430790: pitch/throttle toward a height
 * above the lookahead ground, ceiling = dynamics
 * record[9]. */
double vm_steer_horizontal(VmObject *obj,
                           const double target[3]);
double vm_steer_breakoff(VmObject *obj,
                         const double target[3]);
int vm_vertical_settle(VmObject *obj, double target_y,
                       double *state);
void vm_altitude_hold(Vm *vm, VmObject *obj, double height,
                      double ceiling);
/* World AABB of an object's type bounds (retail 0x00430a80:
 * basis-transform both bound corners, component min/max). */
void vm_object_world_aabb(const VmObject *obj, double mn[3],
                          double mx[3]);
/* Player-slot index of an object, -1 when outside the
 * first 31 slots (retail 0x00430be0 body -> slot header;
 * ours is creation order). */
int vm_object_slot_index(Vm *vm, const VmObject *obj);
/* Nearest live projectile to a point (retail 0x004792c0:
 * 40-record pool scan, lifetime nonzero), NULL when none. */
VmProjectile *vm_nearest_projectile(Vm *vm,
                                    const double pos[3]);
/* SMART multi-fire (retail 0x00479690): a SATLASER2 spawn
 * 500 above every enemy body, direction down. */
void vm_smart_fire(Vm *vm, VmObject *shooter);
void vm_present_map_screen_to_world(Vm *vm, int sx, int sy,
                                    int w, int h,
                                    double *x, double *z);
/* Critical-group / mission-critical destruction check
 * (retail object destroy 0x0042ecc0). */
void vm_present_object_destroyed(Vm *vm, VmObject *obj);
void vm_present_free(Vm *vm);
void vm_integrate_object(Vm *vm, VmObject *obj);
void vm_integrate_all(Vm *vm);
/* Task movement/combat handler (src/move.c): -1 not handled,
 * 0 blocking, 1 done. */
int vm_task_move_handler(Vm *vm, VmObject *obj, VmTaskNode *node);
VmWorld vm_default_world(Vm *vm);
/* Terrain loading: paths as written in the .odl land command,
 * resolved against app_root (backslashes converted).  Either
 * path may be NULL.  Returns 1 when the height grid loaded. */
int vm_terrain_load(Vm *vm, const char *height_path,
                    const char *tile_path, const char *app_root);
/* Find the land command in a parsed .odl and load its grids. */
int vm_terrain_load_land(Vm *vm, const AscResult *odl,
                         const char *app_root);
double vm_ground_height(Vm *vm, double x, double z);
/* Closest attacking (team_gate 0x400) other-side body within
 * range of obj (retail 0x00494490, batch 39); NULL if none. */
VmObject *vm_closest_attacker(Vm *vm, VmObject *obj, double range);
/* Closest usable/refuel (team_gate 0x200) body to a point
 * (retail 0x00494610, batch 39); NULL if none. */
VmObject *vm_closest_usable(Vm *vm, const double pos[3]);
/* Waypoint retarget (retail 0x00495da0, batch 39): nearest
 * body with hp > 1 in exclude's subgroup becomes the
 * waypoint; clears the waypoint when none. */
void vm_waypoint_retarget(Vm *vm, VmObject *exclude);
/* Debug stats overlay text (retail 0x004213a0, batch 39):
 * writes NUL-terminated lines into buf, returns length.
 * Side hitpoint totals are retail 0x0047a150 (batch 40). */
int vm_debug_stats(Vm *vm, char *buf, unsigned long size);
/* Timed-mode countdown (retail 0x0045de90, batch 40):
 * arm with a limit in minutes (create-page table
 * 0x004c2ec8), 0 disarms.  Warnings speak "time low"
 * crossing below 60/30/10/5 s, expiry speaks "time out"
 * and sets game_time_expired.  Retail measures rdtsc
 * wall time; ours counts 30 fps frames (deviation). */
void vm_set_game_time_limit(Vm *vm, long minutes);
long vm_game_time_remaining_sec(const Vm *vm);
/* Remaining time as retail formats it: "h:mm:ss" with
 * the hour/minutes fields dropped when zero. */
void vm_format_game_time(const Vm *vm, char *buf,
                         unsigned long size);
/* Hero respawn point (retail 0x004849d0, batch 40):
 * radius 7000 in a random XZ direction from another
 * human player, y = wide ground height - 1100.
 * Returns 0 when no other human exists. */
int vm_respawn_point(Vm *vm, double out[3]);
/* Respawn/death flow (batch 55): hero or critical-group
 * death (destroy cleanup 0x0042ecc0) enters player state
 * 8 for 150 frames; expiry reloads the phasestart
 * snapshot in single player while lives remain, ends
 * the game when they do not, and respawns the hero in
 * place in multiplayer while lives remain.  Begin is
 * idempotent while active; step runs per frame from
 * vm_step_frame and also detects hero death. */
void vm_respawn_begin(Vm *vm, const double at[3]);
void vm_respawn_step(Vm *vm);
/* Split-screen local player 2 (batch 66): enable/disable.
 * Enabling sets multiplayer (retail DAT_0054bd70=1 beside
 * the split toggle) so both heroes respawn in place;
 * hero2 itself is spawned by the mission script
 * (create hero2 + player2controls in asc/multi mdl files). */
void vm_set_split_screen(Vm *vm, int on);
/* Batch 29: ground height including object tops
 * (0x00477170) and the wide corner-sampling variant with
 * water surface (0x004773e0). */
double vm_ground_height_objects(Vm *vm, double x, double z);
double vm_ground_height_wide(Vm *vm, double x, double z);
void vm_terrain_free(Vm *vm);
/* cutland 0x00405950 / waterfill 0x00405d10 (batch 37):
 * mark tile bit 0x10 / 0x20 over the square tile range
 * derived from x1..x2 (y args bounds-checked only in
 * retail) by the 5x5 height samples under each tile
 * against level.  water=0 cutland, 1 waterfill. */
void vm_terrain_mark_tiles(Vm *vm, int water, double x1,
                           double y1, double x2, double y2,
                           double level);
/* Player-body state broadcast 0x0042a030 (batch 37):
 * pending 2..11 maps to a body state applied to every
 * player body not in state 14/3/8; 98 = cockpit camera,
 * 99 = state 13.  Returns the mapped state or -1. */
int vm_player_state_broadcast(Vm *vm, int pending);
/* Side propagation 0x00488600 (batch 37): copy the
 * master's side short (body+200) onto obj and its
 * fixed_to subtree.  Called by fixed_to/dock. */
void vm_propagate_side(Vm *vm, VmObject *obj, int side);
/* Ground obstacle-detour steer 0x004343e0 + grid walk
 * 0x004340a0 (batch 37): 17x17 obstacle-height grid
 * around obj, ray march toward target, detour waypoint
 * in node->stored when blocked; writes throttle/yaw/roll
 * inputs, returns horizontal distance to target (0 when
 * arrived/blocked-clear as retail). */
double vm_ground_detour_steer(Vm *vm, VmObject *obj,
                              VmTaskNode *node,
                              const double target[3]);
/* Default world adapter backed by VM state. */
VmWorld vm_default_world(Vm *vm);

#ifdef __cplusplus
}
#endif
#endif /* VM_H */
