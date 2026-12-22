/* object.c — .odl type registry and object instantiation.
 *
 * Retail anchors (docs/VM.md): type records are 0x98 bytes in a
 * fixed array (cap 600, "TOO MANY TYPES"), name at +0x0c, parent
 * type pointer at +0x38, defaults include a float 100.0 at +0x54
 * (hitpoints, inferred) and 9.6 at +0x78.  A duplicate top-level
 * type name is a fatal "Type %s already exists".  child/sibling
 * recurse into the type body; the new record inherits selected
 * fields from the type it was found under.  .wdl create
 * (0x0042e4f0) and .mdl create (0x004813c0) instantiate objects
 * from these records.
 *
 * Here types are heap records carrying the evidenced .odl fields;
 * un-decompiled field semantics stay in the borrowed definition
 * command (VmType.def) for later batches.  Module name is ours.
 */
#include "vm.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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

static double arg_number(const AscCommand *cmd, int i, double fallback)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_NUMBER &&
        cmd->args[i].has_num)
        return cmd->args[i].num;
    return fallback;
}

/* ------------------------------------------------------------------ */
/* Keep-alive storage for included files */

static int keepalive_add(VmKeepAlive *k, char *buffer, AscResult *res)
{
    if (k->n == k->cap) {
        int cap = k->cap ? k->cap * 2 : 8;
        k->results = realloc(k->results, (size_t)cap * sizeof *k->results);
        k->buffers = realloc(k->buffers, (size_t)cap * sizeof *k->buffers);
        if (!k->results || !k->buffers)
            return 0;
        k->cap = cap;
    }
    k->buffers[k->n] = buffer;
    k->results[k->n] = *res;
    k->n++;
    return 1;
}

void vm_keepalive_free(VmKeepAlive *k)
{
    int i;
    for (i = 0; i < k->n; i++) {
        asc_result_free(&k->results[i]);
        free(k->buffers[i]);
    }
    free(k->results);
    free(k->buffers);
    memset(k, 0, sizeof *k);
}

/* ------------------------------------------------------------------ */
/* Type registry */

VmType *vm_types_find(VmTypes *types, const char *name)
{
    int i;
    if (!name)
        return NULL;
    for (i = 0; i < types->ntypes; i++)
        if (strcmp(types->types[i]->name, name) == 0)
            return types->types[i];
    return NULL;
}

static VmType *type_new(VmTypes *types, const char *name,
                        const AscCommand *def, VmType *parent)
{
    VmType *t = calloc(1, sizeof *t);
    if (!t)
        return NULL;
    t->name = xstrdup(name);
    t->def = def;
    t->parent = parent;
    t->hitpoints = 100.0; /* retail type-record default at +0x54 */
    t->sfx_channels = 1;  /* sfx handler 0x004076f0 defaults */
    t->sfx_min = 400;
    t->sfx_max = 10000;
    t->objfile_scale = 1.0;
    t->radius = 200; /* inference, see cannons handling below */
    if (parent) {
        /* Retail inherits selected fields from the enclosing type;
         * group/hitpoints inheritance is the evidenced subset we
         * rely on, the rest stays in def for later batches. */
        if (parent->group)
            t->group = xstrdup(parent->group);
        if (parent->subgroup)
            t->subgroup = xstrdup(parent->subgroup);
        t->next_sibling = parent->first_child;
        parent->first_child = t;
    }
    if (!parent && vm_types_find(types, name))
        types->duplicates++; /* retail: duplicate top-level type */
    if (types->ntypes == types->cap) {
        int cap = types->cap ? types->cap * 2 : 64;
        types->types = realloc(types->types,
                               (size_t)cap * sizeof *types->types);
        types->cap = cap;
    }
    types->types[types->ntypes++] = t;
    return t;
}

/* Dynamics record from a dynamics "..." command and its field
 * children, applying the retail load-time scaling (handler
 * 0x00406a70, defaults 0x004079a0; docs/MOVEMENT.md):
 * drag fields are mass*0.00133333*value, angular accelerations
 * value*0.00277778, up thrust (mass/max_vel)*value except
 * helicopter (raw), bank stability raw for plane/helicopter/
 * vtol else 1-value, gun angles stored as cosines.  Percent
 * values arrive as fractions in retail; ours divide by 100. */
static double dyn_value(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].has_num) {
        double v = cmd->args[i].num;
        if (cmd->args[i].percent)
            v /= 100;
        return v;
    }
    return 0;
}

static int arg_word_is(const AscCommand *cmd, int i,
                       const char *word)
{
    return i < cmd->nargs && cmd->args[i].kind == ASC_ARG_WORD &&
           cmd->args[i].text &&
           strcmp(cmd->args[i].text, word) == 0;
}

static void dynamics_apply(VmType *t, const AscCommand *cmd)
{
    const char *name = arg_string(cmd, 0);
    VmDynamics *d = &t->dyn;
    int kind = vm_dynamics_kind(name), i;
    if (kind == DYN_NONE)
        return; /* retail: "Dynamic type %s unknown" fatal */
    vm_dynamics_defaults(kind, d);
    t->has_dynamics = 1;
    for (i = 0; i < cmd->nchildren; i++) {
        const AscCommand *f = cmd->children[i];
        const char *kw = f->keyword;
        double v;
        if (strcmp(kw, "mass") == 0) {
            d->mass = dyn_value(f, 0);
        } else if (strcmp(kw, "max") == 0) {
            v = dyn_value(f, 1);
            if (arg_word_is(f, 0, "vel")) {
                if (kind == DYN_GUN)
                    d->max_vel = cos((90 - v) * 0.017453292);
                else
                    d->max_vel = v;
            } else if (arg_word_is(f, 0, "altitude"))
                d->max_altitude = v;
            else if (arg_word_is(f, 0, "ang") && kind == DYN_GUN) {
                /* Gun elevation stop: retail record[2] holds
                 * cos(90-ang) (docs/MOVEMENT.md); forward.y is
                 * compared against it in the gun step. */
                d->gun_elev_max_cos = cos((90 - v) * 0.017453292);
                d->max_vel = d->gun_elev_max_cos;
                d->has_gun_stops |= 1;
            } else if (arg_word_is(f, 0, "yaw") && kind == DYN_GUN) {
                d->gun_yaw_max = v * 0.017453292;
                d->max_altitude = d->gun_yaw_max;
                d->has_gun_stops |= 4;
            } else if (arg_word_is(f, 0, "ang") ||
                     arg_word_is(f, 0, "yaw"))
                d->max_altitude = v * 0.017453292;
        } else if (strcmp(kw, "min") == 0) {
            v = dyn_value(f, 1);
            if (arg_word_is(f, 0, "vel")) {
                if (kind == DYN_GUN)
                    d->min_vel = cos((90 - v) * 0.017453292);
                else
                    d->min_vel = v;
            } else if (arg_word_is(f, 0, "altitude"))
                d->min_altitude = v;
            else if (arg_word_is(f, 0, "ang") && kind == DYN_GUN) {
                d->gun_elev_min_cos = cos((90 - v) * 0.017453292);
                d->min_vel = d->gun_elev_min_cos;
                d->has_gun_stops |= 2;
            } else if (arg_word_is(f, 0, "yaw") && kind == DYN_GUN) {
                d->gun_yaw_min = v * 0.017453292;
                d->min_altitude = d->gun_yaw_min;
                d->has_gun_stops |= 8;
            } else if (arg_word_is(f, 0, "ang") ||
                     arg_word_is(f, 0, "yaw"))
                d->min_altitude = v * 0.017453292;
        } else if (strcmp(kw, "yaw") == 0) {
            d->yaw_acc = dyn_value(f, 1) * 0.0027777778;
        } else if (strcmp(kw, "pitch") == 0) {
            d->pitch_acc = dyn_value(f, 1) * 0.0027777778;
        } else if (strcmp(kw, "roll") == 0) {
            d->roll_acc = dyn_value(f, 1) * 0.0027777778;
        } else if (strcmp(kw, "linear") == 0) {
            v = dyn_value(f, 1);
            if (arg_word_is(f, 0, "acc"))
                d->linear_acc = v;
            else if (arg_word_is(f, 0, "drag"))
                d->linear_drag = d->mass * 0.0013333333 * v;
        } else if (strcmp(kw, "angular") == 0) {
            v = dyn_value(f, 1);
            if (arg_word_is(f, 0, "drag"))
                d->angular_drag = d->mass * 0.0013333333 * v;
        } else if (strcmp(kw, "bank") == 0) {
            v = dyn_value(f, 1);
            if (kind == DYN_PLANE || kind == DYN_HELICOPTER ||
                kind == DYN_VTOL)
                d->bank_stability = v;
            else
                d->bank_stability = 1 - v;
        } else if (strcmp(kw, "up") == 0) {
            v = dyn_value(f, 1);
            if (kind == DYN_HELICOPTER)
                d->up_thrust = v;
            else if (d->max_vel > 0)
                d->up_thrust = d->mass / d->max_vel * v;
        } else if (strcmp(kw, "range") == 0) {
            d->min_vel = dyn_value(f, 0);
        } else if (strcmp(kw, "size") == 0) {
            d->linear_acc = dyn_value(f, 0);
        } else if (strcmp(kw, "fire") == 0 ||
                   strcmp(kw, "Fire") == 0) {
            /* fire angle N (gun): stored as cosine */
            v = dyn_value(f, 1);
            d->linear_drag = cos(v * 0.017453292);
        }
    }
    /* Alien post-fix (0x00406a70 tail): derive linear acc from
     * drag and max vel when drag was not given. */
    if (kind == DYN_ALIEN) {
        if (d->linear_drag == 0)
            d->linear_drag = d->mass * 0.0006666667;
        /* only when linear acc left at the default-derived
         * value in retail this always runs; shipped alien
         * types that set linear acc explicitly would be
         * overwritten there too — mirror retail. */
        d->linear_acc = (d->linear_drag + 0.01) * d->max_vel;
    }
}

static void type_apply_field(VmType *t, const AscCommand *cmd)
{
    const char *kw = cmd->keyword;
    t->field_count++;
    if (strcmp(kw, "name") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->display_name); t->display_name = xstrdup(s); }
    } else if (strcmp(kw, "group") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->group); t->group = xstrdup(s); }
    } else if (strcmp(kw, "subgroup") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->subgroup); t->subgroup = xstrdup(s); }
    } else if (strcmp(kw, "objfile") == 0) {
        /* (lod N S | as S | S) [scale N]; keep the base model.
         * "as" names another type whose model is inherited
         * (retail objfile handler 0x00404f00 stores the type
         * pointer at +0x38; loader 0x00408ac0 copies its
         * model). */
        int i, as_next = 0;
        for (i = 0; i < cmd->nargs; i++) {
            if (cmd->args[i].kind == ASC_ARG_WORD &&
                cmd->args[i].text &&
                strcmp(cmd->args[i].text, "lod") == 0)
                break; /* LOD variant: not the base model */
            if (cmd->args[i].kind == ASC_ARG_WORD &&
                cmd->args[i].text &&
                strcmp(cmd->args[i].text, "as") == 0)
                as_next = 1;
            else if (cmd->args[i].kind == ASC_ARG_STRING) {
                if (as_next && !t->objfile_as)
                    t->objfile_as = xstrdup(cmd->args[i].text);
                else if (!as_next && !t->objfile)
                    t->objfile = xstrdup(cmd->args[i].text);
                as_next = 0;
            }
            if (cmd->args[i].kind == ASC_ARG_WORD &&
                cmd->args[i].text &&
                strcmp(cmd->args[i].text, "scale") == 0)
                t->objfile_scale = arg_number(cmd, i + 1, 1.0);
        }
    } else if (strcmp(kw, "schematic") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->schematic); t->schematic = xstrdup(s); }
    } else if (strcmp(kw, "shadow") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->shadow); t->shadow = xstrdup(s); }
    } else if (strcmp(kw, "operate") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->operate); t->operate = xstrdup(s); }
        if (cmd->nargs >= 4) {
            t->operate_vec[0] = arg_number(cmd, 1, 0);
            t->operate_vec[1] = arg_number(cmd, 2, 0);
            t->operate_vec[2] = arg_number(cmd, 3, 0);
            t->has_operate_vec = 1;
        }
    } else if (strcmp(kw, "oncollision") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->oncollision); t->oncollision = xstrdup(s); }
    } else if (strcmp(kw, "lamplight") == 0) {
        /* lamplight x y z r g b range (0x00406210): point
         * light record consumed by blamp operate. */
        int i;
        for (i = 0; i < 3; i++) {
            t->lamp_pos[i] = arg_number(cmd, i, 0);
            t->lamp_colour[i] = arg_number(cmd, 3 + i, 0);
        }
        t->lamp_range = arg_number(cmd, 6, 0);
        t->has_lamp = 1;
    } else if (strcmp(kw, "nextdestroy") == 0) {
        /* nextdestroy "type" (0x00409130): morph target. */
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->next_destroy); t->next_destroy = xstrdup(s); }
    } else if (strcmp(kw, "sfx") == 0) {
        /* sfx "name" [channels N] [min N] [max N] [loop]
         * (handler 0x004076f0 registers the definition in the
         * global sfx table and stores its index at type
         * +0x5e; defaults channels 1, min 400, max 10000). */
        const char *s = arg_string(cmd, 0);
        int i;
        if (s) { free(t->sfx); t->sfx = xstrdup(s); }
        t->sfx_channels = 1;
        t->sfx_min = 400;
        t->sfx_max = 10000;
        t->sfx_loop = 0;
        for (i = 1; i < cmd->nargs; i++) {
            if (arg_word_is(cmd, i, "channels"))
                t->sfx_channels =
                    (int)arg_number(cmd, i + 1, 1);
            else if (arg_word_is(cmd, i, "min"))
                t->sfx_min = (long)arg_number(cmd, i + 1, 400);
            else if (arg_word_is(cmd, i, "max"))
                t->sfx_max = (long)arg_number(cmd, i + 1, 10000);
            else if (arg_word_is(cmd, i, "loop"))
                t->sfx_loop = 1;
        }
    } else if (strcmp(kw, "dynamics") == 0) {
        const char *s = arg_string(cmd, 0);
        if (s) { free(t->dynamics); t->dynamics = xstrdup(s); }
        dynamics_apply(t, cmd);
    } else if (strcmp(kw, "cannons") == 0 ||
               strcmp(kw, "secondary_cannons") == 0) {
        /* Cannon positions are model-space offsets (retail
         * type+0x44/+0x4c lists; spawn transforms them through
         * the body basis, 0x00412860).  Their extent remains
         * the radius proxy only for types with no model. */
        int i, secondary = kw[0] != 'c';
        if (secondary)
            t->secondary_cannons = cmd->nchildren;
        else
            t->cannons = cmd->nchildren;
        for (i = 0; i < cmd->nchildren; i++) {
            const AscCommand *pos = cmd->children[i];
            double x = arg_number(pos, 0, 0);
            double y = arg_number(pos, 1, 0);
            double z = arg_number(pos, 2, 0);
            double extent = sqrt(x * x + y * y + z * z) * 1.5;
            if (i < 16) {
                double *dst = secondary
                                  ? t->secondary_cannon_pos[i]
                                  : t->cannon_pos[i];
                dst[0] = x; dst[1] = y; dst[2] = z;
            }
            if (extent > t->radius)
                t->radius = extent;
        }
    } else if (strcmp(kw, "texture") == 0) {
        /* Texture name + flag words (retail 0x00480520,
         * batch 39): defaults flags 0x20 (mipmap) and
         * level 0x80; transparent 8, alphabright clears
         * 5 sets 2, alphainv clears 3 sets 4, alpha
         * clears 6 sets 1, uncompressable level 0, low
         * level 0xff, high level 2, agponly 0x10,
         * mipmap 0x20, nomipmap clears 0x20.  Retail
         * interns the quoted name in a shared string
         * pool; ours copies (named deviation, batch 3). */
        const char *s = arg_string(cmd, 0);
        int i;
        if (s && !t->texture)
            t->texture = xstrdup(s);
        t->texture_flags = 0x20;
        t->texture_level = 0x80;
        for (i = 1; i < cmd->nargs; i++) {
            const char *w = cmd->args[i].kind == ASC_ARG_WORD
                                ? cmd->args[i].text : NULL;
            if (!w)
                continue;
            if (strcmp(w, "transparent") == 0) {
                t->texture_flags |= 8;
                t->texture_transparent = 1;
            } else if (strcmp(w, "alphabright") == 0)
                t->texture_flags = (t->texture_flags & ~5u) | 2;
            else if (strcmp(w, "alphainv") == 0)
                t->texture_flags = (t->texture_flags & ~3u) | 4;
            else if (strcmp(w, "alpha") == 0)
                t->texture_flags = (t->texture_flags & ~6u) | 1;
            else if (strcmp(w, "uncompressable") == 0)
                t->texture_level = 0;
            else if (strcmp(w, "low") == 0)
                t->texture_level = 0xff;
            else if (strcmp(w, "high") == 0)
                t->texture_level = 2;
            else if (strcmp(w, "agponly") == 0)
                t->texture_flags |= 0x10;
            else if (strcmp(w, "mipmap") == 0)
                t->texture_flags |= 0x20;
            else if (strcmp(w, "nomipmap") == 0)
                t->texture_flags &= ~0x20u;
        }
    } else if (strcmp(kw, "polyline") == 0) {
        /* polyline x y z [colour] [colour] (retail
         * 0x00406580, batch 39; not in shipped data):
         * type draw kind 0xc000, flags |= 0x20, and a
         * 6-dword extra-data record {colour, colour,
         * z, x, y} with colours defaulting 0x80808080.
         * Colour arguments arrive as key=value words
         * (get_colour 0x0047f040 form unmodelled; a
         * plain number is taken as the dword). */
        int i, nc = 0;
        t->has_polyline = 1;
        t->polyline_point[0] = arg_number(cmd, 0, 0);
        t->polyline_point[1] = arg_number(cmd, 1, 0);
        t->polyline_point[2] = arg_number(cmd, 2, 0);
        t->polyline_colour[0] = 0x80808080u;
        t->polyline_colour[1] = 0x80808080u;
        for (i = 3; i < cmd->nargs && nc < 2; i++)
            if (cmd->args[i].has_num)
                t->polyline_colour[nc++] =
                    (unsigned)cmd->args[i].num;
    } else if (strcmp(kw, "fuzzline") == 0) {
        /* fuzzline w=N len=N (retail 0x00406470): extra
         * record at type+0x1c {colour, len, w} read by
         * the fuzzline draw 0x00419350 (width is field
         * [2]); ENERGY 1/2 author w=32 len=32. */
        int i;
        t->has_fuzzline = 1;
        for (i = 0; i < cmd->nargs; i++) {
            const char *w = cmd->args[i].text;
            if (!w)
                continue;
            if (strcmp(w, "w") == 0)
                t->fuzzline_w = cmd->args[i].num;
            else if (strcmp(w, "len") == 0)
                t->fuzzline_len = cmd->args[i].num;
        }
    } else if (strcmp(kw, "sphere") == 0 ||
               strcmp(kw, "hemisphere") == 0) {
        /* sphere rad=N width=W height=H [repeat=U V]
         * (batch 20; retail 0x00405130/0x004051d0).
         * Args arrive as key=value words. */
        int i;
        t->has_sphere = 1;
        t->sphere_hemi = strcmp(kw, "hemisphere") == 0;
        t->sphere_rad = 1000;
        t->sphere_w = t->sphere_h = 9;
        t->sphere_repeat[0] = t->sphere_repeat[1] = 1;
        for (i = 0; i < cmd->nargs; i++) {
            /* KEYVAL args: text is the key, num the
             * value (asc_parse 'K'). */
            const char *w = cmd->args[i].text;
            double v = cmd->args[i].num;
            if (!w)
                continue;
            if (strcmp(w, "rad") == 0)
                t->sphere_rad = v;
            else if (strcmp(w, "width") == 0)
                t->sphere_w = (int)v;
            else if (strcmp(w, "height") == 0)
                t->sphere_h = (int)v;
            else if (strcmp(w, "repeat") == 0) {
                t->sphere_repeat[0] = v;
                t->sphere_repeat[1] =
                    arg_number(cmd, i + 1, 1);
            }
        }
        if (t->radius < t->sphere_rad)
            t->radius = t->sphere_rad;
    } else if (strcmp(kw, "flameout") == 0) {
        /* 0x00404ed0: death counter = N (low 14 bits of
         * type+0x66), mode bits preserved. */
        t->death_frames = (long)arg_number(cmd, 0, 0) & 0x3fff;
    } else if (strcmp(kw, "sinkout1") == 0) {
        /* 0x00404e90: type+0x66 = 0x4708 — fall with smoke,
         * counter 1800 (fall install overrides to 420). */
        t->death_mode = 1;
        t->death_frames = 1800;
    } else if (strcmp(kw, "hitpoints") == 0) {
        t->hitpoints = arg_number(cmd, 0, t->hitpoints);
    } else if (strcmp(kw, "points") == 0) {
        t->points = arg_number(cmd, 0, 0);
    } else if (strcmp(kw, "colour") == 0 ||
               strcmp(kw, "setcolor") == 0) {
        t->colour[0] = arg_number(cmd, 0, 0);
        t->colour[1] = arg_number(cmd, 1, 0);
        t->colour[2] = arg_number(cmd, 2, 0);
        t->has_colour = 1;
    } else if (strcmp(kw, "position") == 0) {
        int idx = 0;
        VecPhrase v;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            vec_phrase_clear(&t->position);
            t->position = v;
            t->has_position = 1;
            if (idx < cmd->nargs &&
                cmd->args[idx].kind == ASC_ARG_WORD &&
                cmd->args[idx].text &&
                strcmp(cmd->args[idx].text, "forward") == 0) {
                t->forward[0] = arg_number(cmd, idx + 1, 0);
                t->forward[1] = arg_number(cmd, idx + 2, 0);
                t->forward[2] = arg_number(cmd, idx + 3, 0);
                t->up[0] = 0; t->up[1] = 1; t->up[2] = 0;
                if (idx + 7 < cmd->nargs) {
                    t->up[0] = arg_number(cmd, idx + 5, 0);
                    t->up[1] = arg_number(cmd, idx + 6, 0);
                    t->up[2] = arg_number(cmd, idx + 7, 0);
                }
                t->has_forward = 1;
            }
        }
    }
    else if (strcmp(kw, "sprite") == 0) {
        /* sprite u=N v=N w=N h=N size=N [colour 1=R G B]
         * (248 nodes in shipped .odl: nav lights at
         * u=65 v=191, engine glow u=192/128 v=192 on
         * smoke.ppm / al-metal2.ppm; batch 14 census). */
        int i;
        t->has_sprite = 1;
        t->sprite_w = t->sprite_h = 64;
        t->sprite_size = 64;
        for (i = 0; i < cmd->nargs; i++) {
            const char *w = cmd->args[i].kind == ASC_ARG_WORD
                                ? cmd->args[i].text : NULL;
            const char *eq;
            if (!w)
                continue;
            eq = strchr(w, '=');
            if (!eq)
                continue;
            if (strncmp(w, "u=", 2) == 0)
                t->sprite_u = strtod(eq + 1, NULL);
            else if (strncmp(w, "v=", 2) == 0)
                t->sprite_v = strtod(eq + 1, NULL);
            else if (strncmp(w, "w=", 2) == 0)
                t->sprite_w = strtod(eq + 1, NULL);
            else if (strncmp(w, "h=", 2) == 0)
                t->sprite_h = strtod(eq + 1, NULL);
            else if (strncmp(w, "size=", 5) == 0)
                t->sprite_size = strtod(eq + 1, NULL);
            else if (strncmp(w, "1=", 2) == 0) {
                t->sprite_colour[0] = strtod(eq + 1, NULL);
                t->sprite_colour[1] = arg_number(cmd, i + 1, 0);
                t->sprite_colour[2] = arg_number(cmd, i + 2, 0);
                t->has_sprite_colour = 1;
            }
        }
    } else if (strcmp(kw, "drawtype") == 0) {
        int i;
        for (i = 0; i < cmd->nargs; i++) {
            if (arg_word_is(cmd, i, "reflective"))
                t->draw_flags |= VM_DRAW_REFLECTIVE;
            else if (arg_word_is(cmd, i, "double"))
                t->draw_flags |= VM_DRAW_DOUBLE_SIDED;
            else if (arg_word_is(cmd, i, "semi") &&
                     arg_word_is(cmd, i + 1, "transparent"))
                t->draw_flags |= VM_DRAW_SEMI_TRANSPARENT;
            else if (arg_word_is(cmd, i, "self"))
                t->draw_flags |= VM_DRAW_SELF_ILLUMINATING;
            else if (arg_word_is(cmd, i, "gun_base"))
                t->draw_flags |= VM_DRAW_GUN_BASE;
            else if (arg_word_is(cmd, i, "viewh"))
                t->draw_flags |= VM_DRAW_VIEWH;
            else if (arg_word_is(cmd, i, "flipx"))
                t->draw_flags |= VM_DRAW_FLIPX;
            else if (arg_word_is(cmd, i, "flipz"))
                t->draw_flags |= VM_DRAW_FLIPZ;
            else if (arg_word_is(cmd, i, "flipy"))
                t->draw_flags |= VM_DRAW_FLIPY;
            else if (arg_word_is(cmd, i, "alphainv"))
                t->draw_flags |= VM_DRAW_ALPHAINV;
            else if (arg_word_is(cmd, i, "semiinv"))
                t->draw_flags |= VM_DRAW_SEMIINV;
        }
    }
    else if (strcmp(kw, "animate") == 0 ||
             strcmp(kw, "animatemodel") == 0) {
        /* animate (0x00409560): part/wait entries to a clip at
         * type+0x34.  Each part names a child type and carries
         * position [forward V [up V]]; 0x00409040 builds the
         * 12-float keyframe matrix (basis rows + translation).
         * animatemodel (0x00406150): count + named type list
         * at the same type+0x34 (tank-track model frames);
         * its consumer is unread, the list is stored. */
        int i;
        for (i = 0; i < cmd->nchildren; i++) {
            const AscCommand *part = cmd->children[i];
            if (strcmp(part->keyword, "end") == 0)
                continue;
            if (kw[7] == 'm') { /* animatemodel */
                const char *s = arg_string(part, 0);
                if (!s)
                    continue;
                t->anim_models = realloc(
                    t->anim_models,
                    (size_t)(t->n_anim_models + 1) *
                        sizeof(char *));
                t->anim_models[t->n_anim_models++] = xstrdup(s);
                continue;
            }
            t->anim_entries = realloc(
                t->anim_entries,
                (size_t)(t->n_anim_entries + 1) *
                    sizeof(VmAnimEntry));
            {
                VmAnimEntry *e =
                    &t->anim_entries[t->n_anim_entries++];
                double pos[3] = { 0, 0, 0 };
                double fwd[3] = { 0, 0, 1 };
                double up[3] = { 0, 1, 0 };
                double right[3], len;
                int a, c;
                memset(e, 0, sizeof *e);
                if (strcmp(part->keyword, "wait") == 0)
                    continue; /* part NULL = wait marker */
                {
                    const char *s = arg_string(part, 0);
                    e->part = s ? xstrdup(s) : NULL;
                }
                for (a = 0; a < part->nargs; a++) {
                    double *dst = NULL;
                    if (arg_word_is(part, a, "position"))
                        dst = pos;
                    else if (arg_word_is(part, a, "forward"))
                        dst = fwd;
                    else if (arg_word_is(part, a, "up"))
                        dst = up;
                    if (dst)
                        for (c = 0; c < 3; c++)
                            dst[c] =
                                arg_number(part, a + 1 + c, 0);
                }
                len = sqrt(fwd[0] * fwd[0] + fwd[1] * fwd[1] +
                           fwd[2] * fwd[2]);
                if (len > 0)
                    for (c = 0; c < 3; c++)
                        fwd[c] /= len;
                len = sqrt(up[0] * up[0] + up[1] * up[1] +
                           up[2] * up[2]);
                if (len > 0)
                    for (c = 0; c < 3; c++)
                        up[c] /= len;
                right[0] = up[1] * fwd[2] - up[2] * fwd[1];
                right[1] = up[2] * fwd[0] - up[0] * fwd[2];
                right[2] = up[0] * fwd[1] - up[1] * fwd[0];
                len = sqrt(right[0] * right[0] +
                           right[1] * right[1] +
                           right[2] * right[2]);
                if (len > 0)
                    for (c = 0; c < 3; c++)
                        right[c] /= len;
                /* up = forward x right (orthonormal) */
                up[0] = fwd[1] * right[2] - fwd[2] * right[1];
                up[1] = fwd[2] * right[0] - fwd[0] * right[2];
                up[2] = fwd[0] * right[1] - fwd[1] * right[0];
                for (c = 0; c < 3; c++) {
                    e->matrix[c] = right[c];
                    e->matrix[3 + c] = up[c];
                    e->matrix[6 + c] = fwd[c];
                    e->matrix[9 + c] = pos[c];
                }
            }
        }
    }
    /* All other fields remain available through t->def until
     * their semantics are decompiled. */
}

/* Build one type (and its child/sibling subtree) from a type,
 * child or sibling command.  The command's children are fields in
 * source order; child/sibling/<< steer the current-type stack the
 * way the retail recursion does. */
static void type_build(VmTypes *types, const AscCommand *cmd,
                       VmType *parent)
{
    const char *name = arg_string(cmd, 0);
    VmType *stack[32];
    int sp = 0, i;
    if (!name)
        return;
    stack[sp++] = type_new(types, name, cmd, parent);
    /* Type-line scale (batch 69): `type "rage0" scale .5`
     * in roy.odl — retail scale handler 0x004067d0 value
     * feeds the model load scale like objfile scale. */
    for (i = 1; i + 1 < cmd->nargs; i++)
        if (cmd->args[i].text &&
            strcmp(cmd->args[i].text, "scale") == 0)
            stack[0]->objfile_scale =
                arg_number(cmd, i + 1, 1.0);
    for (i = 0; i < cmd->nchildren; i++) {
        const AscCommand *child = cmd->children[i];
        if (strcmp(child->keyword, "child") == 0) {
            const char *cn = arg_string(child, 0);
            if (cn && sp < 32) {
                VmType *parent = stack[sp - 1];
                stack[sp++] = type_new(types, cn, child, parent);
            }
            /* the child's own field children follow in this list
             * only when nested by the parser; see below */
            {
                int j;
                for (j = 0; j < child->nchildren; j++)
                    type_apply_field(stack[sp - 1],
                                     child->children[j]);
            }
        } else if (strcmp(child->keyword, "sibling") == 0) {
            const char *cn = arg_string(child, 0);
            VmType *par = sp >= 2 ? stack[sp - 2]
                                  : stack[sp - 1]->parent;
            int j;
            if (cn)
                stack[sp - 1] = type_new(types, cn, child, par);
            for (j = 0; j < child->nchildren; j++)
                type_apply_field(stack[sp - 1], child->children[j]);
        } else if (strcmp(child->keyword, "<<") == 0) {
            if (sp > 1)
                sp--;
        } else if (strcmp(child->keyword, "parent") == 0) {
            /* parent: following fields (animate, cannons,
             * sfx, ...) belong to the root type again. */
            sp = 1;
        } else {
            type_apply_field(stack[sp - 1], child);
        }
    }
}

static char *read_whole_file(const char *path)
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

static int types_load_result(VmTypes *types, const AscResult *odl,
                             const char *app_root, VmKeepAlive *keep,
                             int depth);

static int types_follow_include(VmTypes *types, const char *include,
                                const char *app_root,
                                VmKeepAlive *keep, int depth)
{
    char path[1024], converted[512];
    size_t i;
    char *buf;
    AscReader r;
    AscResult res;
    int ok;
    if (depth > 16) {
        types->includes_missing++;
        return 0;
    }
    snprintf(converted, sizeof converted, "%s", include);
    for (i = 0; converted[i]; i++)
        if (converted[i] == '\\')
            converted[i] = '/';
    snprintf(path, sizeof path, "%s/%s", app_root, converted);
    buf = read_whole_file(path);
    if (!buf) {
        snprintf(path, sizeof path, "%s/asc/%s", app_root, converted);
        buf = read_whole_file(path);
    }
    if (!buf) {
        types->includes_missing++;
        snprintf(types->error, sizeof types->error,
                 "include not found: %s", include);
        return 0;
    }
    asc_reader_init(&r, buf, path);
    asc_result_init(&res);
    ok = asc_parse_odl(&r, &res);
    if (!keepalive_add(keep, buf, &res)) {
        asc_result_free(&res);
        free(buf);
        return 0;
    }
    types->includes_followed++;
    if (!ok)
        return 0;
    return types_load_result(types, &keep->results[keep->n - 1],
                             app_root, keep, depth + 1);
}

static int types_load_result(VmTypes *types, const AscResult *odl,
                             const char *app_root, VmKeepAlive *keep,
                             int depth)
{
    int i, ok = 1;
    for (i = 0; i < odl->ncommands; i++) {
        const AscCommand *cmd = odl->commands[i];
        if (strcmp(cmd->keyword, "include") == 0) {
            const char *inc = arg_string(cmd, 0);
            /* Batch 59: already spliced textually by
             * asc_parse_odl_with_includes; the included
             * types follow in this same command list. */
            if (cmd->nargs > 1 && cmd->args[1].text &&
                strcmp(cmd->args[1].text, "inlined") == 0) {
                types->includes_followed++;
                continue;
            }
            if (inc && app_root && keep) {
                if (!types_follow_include(types, inc, app_root,
                                          keep, depth))
                    ok = 0;
            } else {
                types->includes_missing++;
            }
        } else if (strcmp(cmd->keyword, "type") == 0) {
            type_build(types, cmd, NULL);
        }
        /* land/sky/water at top level: environment, not types */
    }
    return ok;
}

/* ------------------------------------------------------------------ */
/* Model loading (batch 8): retail 0x00408ac0 resolves each
 * type's objfile under pcobject\ and loads it (0x0041ff30),
 * then 0x00446b40 derives type bounds (+0x7c..) and radius
 * (+0x94 = model radius) recursing into child/sibling types.
 * Paths in data are case-insensitive; the index below maps
 * lowercased relative paths to the files on disk. */

typedef struct {
    char **rel;              /* lowercased, / separators */
    char **full;
    int n, cap;
} PathIndex;

static void path_index_add(PathIndex *ix, const char *rel,
                           const char *full)
{
    if (ix->n == ix->cap) {
        int cap = ix->cap ? ix->cap * 2 : 256;
        ix->rel = realloc(ix->rel, (size_t)cap * sizeof(char *));
        ix->full = realloc(ix->full, (size_t)cap * sizeof(char *));
        ix->cap = cap;
    }
    ix->rel[ix->n] = xstrdup(rel);
    ix->full[ix->n] = xstrdup(full);
    ix->n++;
}

static void path_index_walk(PathIndex *ix, const char *dir,
                            const char *rel_prefix)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char full[1024], rel[1024];
        struct stat st;
        size_t i;
        if (e->d_name[0] == '.')
            continue;
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        snprintf(rel, sizeof rel, "%s%s", rel_prefix, e->d_name);
        for (i = 0; rel[i]; i++)
            if (rel[i] >= 'A' && rel[i] <= 'Z')
                rel[i] += 'a' - 'A';
        if (stat(full, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            char sub[1024];
            snprintf(sub, sizeof sub, "%.1000s/", rel);
            path_index_walk(ix, full, sub);
        } else {
            path_index_add(ix, rel, full);
        }
    }
    closedir(d);
}

static const char *path_index_find(PathIndex *ix, const char *rel)
{
    char lower[512];
    size_t i;
    int j;
    snprintf(lower, sizeof lower, "%s", rel);
    for (i = 0; lower[i]; i++) {
        if (lower[i] == '\\')
            lower[i] = '/';
        if (lower[i] >= 'A' && lower[i] <= 'Z')
            lower[i] += 'a' - 'A';
    }
    for (j = 0; j < ix->n; j++)
        if (strcmp(ix->rel[j], lower) == 0)
            return ix->full[j];
    return NULL;
}

static void type_bounds_union(VmType *t, int depth)
{
    VmType *child;
    int i;
    if (depth > 16 || t->has_bounds)
        return;
    t->has_bounds = 1;
    if (t->has_model) {
        for (i = 0; i < 3; i++) {
            t->bounds_min[i] = t->model.bounds_min[i];
            t->bounds_max[i] = t->model.bounds_max[i];
        }
        t->radius = t->model.radius;
    } else {
        for (i = 0; i < 3; i++) {
            t->bounds_min[i] = -t->radius;
            t->bounds_max[i] = t->radius;
        }
    }
    /* Retail bounds recursion walks child and sibling types
     * (0x00446b40 tail); child placement offsets shift the
     * child box.  Sibling union happens through the parent. */
    for (child = t->first_child; child; child = child->next_sibling) {
        double off[3] = { 0, 0, 0 };
        type_bounds_union(child, depth + 1);
        if (child->has_position &&
            child->position.kind == VEC_ABSOLUTE)
            for (i = 0; i < 3; i++)
                off[i] = child->position.v[i];
        for (i = 0; i < 3; i++) {
            if (child->bounds_min[i] + off[i] < t->bounds_min[i])
                t->bounds_min[i] = child->bounds_min[i] + off[i];
            if (child->bounds_max[i] + off[i] > t->bounds_max[i])
                t->bounds_max[i] = child->bounds_max[i] + off[i];
        }
    }
}

void vm_types_load_models(VmTypes *types, const char *app_root)
{
    PathIndex ix;
    char dir[1024];
    int i;
    if (!app_root)
        return;
    memset(&ix, 0, sizeof ix);
    snprintf(dir, sizeof dir, "%s/pcobject", app_root);
    path_index_walk(&ix, dir, "");
    for (i = 0; i < types->ntypes; i++) {
        VmType *t = types->types[i];
        const char *full;
        char err[256];
        if (!t->objfile || t->has_model || t->model_missing)
            continue;
        full = path_index_find(&ix, t->objfile);
        if (!full) {
            t->model_missing = 1;
            types->models_missing++;
            continue;
        }
        if (ian_load_file(full, t->objfile_scale, &t->model,
                          err, sizeof err)) {
            t->has_model = 1;
            types->models_loaded++;
        } else {
            t->model_missing = 1;
            types->models_missing++;
            snprintf(types->error, sizeof types->error,
                     "model %.100s: %.100s", t->objfile, err);
        }
    }
    /* Resolve objfile as "type" aliases (may chain). */
    {
        int pass, progress = 1;
        for (pass = 0; pass < 8 && progress; pass++) {
            progress = 0;
            for (i = 0; i < types->ntypes; i++) {
                VmType *t = types->types[i];
                VmType *src;
                if (!t->objfile_as || t->has_model ||
                    t->model_missing)
                    continue;
                src = vm_types_find(types, t->objfile_as);
                if (src && src->has_model) {
                    t->model = src->model;
                    t->has_model = 1;
                    t->model_borrowed = 1;
                    types->models_aliased++;
                    progress = 1;
                } else if (!src || src->model_missing) {
                    t->model_missing = 1;
                    types->models_missing++;
                }
            }
        }
        for (i = 0; i < types->ntypes; i++) {
            VmType *t = types->types[i];
            if (t->objfile_as && !t->has_model &&
                !t->model_missing) {
                t->model_missing = 1;
                types->models_missing++;
            }
        }
    }
    for (i = 0; i < types->ntypes; i++)
        type_bounds_union(types->types[i], 0);
    for (i = 0; i < ix.n; i++) {
        free(ix.rel[i]);
        free(ix.full[i]);
    }
    free(ix.rel);
    free(ix.full);
}

void vm_object_local_to_world(const VmObject *obj,
                              const double local[3],
                              double out[3])
{
    /* Basis in position space (y negative-up): right =
     * up x forward (orientation space, left-handed z-forward),
     * local y is down so it subtracts the up axis, local z is
     * forward. */
    double right[3], fwd[3], up[3];
    int i;
    right[0] = obj->up[1] * obj->forward[2] -
               obj->up[2] * obj->forward[1];
    right[1] = obj->up[2] * obj->forward[0] -
               obj->up[0] * obj->forward[2];
    right[2] = obj->up[0] * obj->forward[1] -
               obj->up[1] * obj->forward[0];
    for (i = 0; i < 3; i++) {
        fwd[i] = obj->forward[i];
        up[i] = obj->up[i];
    }
    fwd[1] = -fwd[1];
    up[1] = -up[1];
    right[1] = -right[1];
    for (i = 0; i < 3; i++)
        out[i] = obj->pos[i] + right[i] * local[0] -
                 up[i] * local[1] + fwd[i] * local[2];
}

int vm_types_load(VmTypes *types, const AscResult *odl,
                  const char *app_root, VmKeepAlive *keep)
{
    int ok = types_load_result(types, odl, app_root, keep, 0);
    if (app_root)
        vm_types_load_models(types, app_root);
    return ok;
}

void vm_types_free(VmTypes *types)
{
    int i;
    for (i = 0; i < types->ntypes; i++) {
        VmType *t = types->types[i];
        free(t->name);
        free(t->display_name);
        free(t->group);
        free(t->subgroup);
        free(t->objfile);
        free(t->schematic);
        free(t->shadow);
        free(t->operate);
        free(t->oncollision);
        free(t->next_destroy);
        free(t->sfx);
        free(t->dynamics);
        free(t->texture);
        free(t->objfile_as);
        if (t->has_model && !t->model_borrowed)
            ian_free(&t->model);
        vec_phrase_clear(&t->position);
        {
            int j;
            for (j = 0; j < t->n_anim_entries; j++)
                free(t->anim_entries[j].part);
            free(t->anim_entries);
            for (j = 0; j < t->n_anim_models; j++)
                free(t->anim_models[j]);
            free(t->anim_models);
        }
        free(t);
    }
    free(types->types);
    memset(types, 0, sizeof *types);
}

/* ------------------------------------------------------------------ */
/* Objects */

VmObject *vm_create_object(Vm *vm, const char *type_name,
                           const char *label, int from_wdl)
{
    VmObject *obj = calloc(1, sizeof *obj);
    VmObject **tail;
    if (!obj)
        return NULL;
    obj->id = vm->next_object_id++;
    obj->type_name = xstrdup(type_name ? type_name : "");
    obj->type = vm->types ? vm_types_find(vm->types, type_name) : NULL;
    if (label)
        obj->label = xstrdup(label);
    obj->hitpoints = obj->type ? obj->type->hitpoints : 100.0;
    if (obj->type && obj->type->operate)
        obj->operate = xstrdup(obj->type->operate);
    if (obj->type && obj->type->oncollision)
        obj->oncollision = xstrdup(obj->type->oncollision);
    obj->forward[2] = 1.0;
    obj->up[1] = 1.0;
    obj->player_index = -1;
    obj->net_owner = -1;
    obj->side_override = -1;
    obj->created_frame = vm->framecount;
    obj->from_wdl = from_wdl;
    obj->task_state = 3;
    obj->order_mode = -1;
    for (tail = &vm->objects; *tail; tail = &(*tail)->next)
        ;
    *tail = obj;
    vm->nobjects++;
    vm->stats.objects_created++;
    return obj;
}

VmObject *vm_find_label(Vm *vm, const char *label)
{
    VmObject *o;
    if (!label)
        return NULL;
    /* Retail vector resolve (0x0043a0e0 case 7) treats "hero"
     * as a special target: the current hero object. */
    if (strcmp(label, "hero") == 0 && vm->hero &&
        !vm->hero->destroyed)
        return vm->hero;
    for (o = vm->objects; o; o = o->next)
        if (!o->destroyed && o->label &&
            strcmp(o->label, label) == 0)
            return o;
    return NULL;
}

/* number_of "group": live objects whose type group or subgroup
 * matches, or whose label matches (data uses group names like
 * "aliens"/"aair" and labels interchangeably; inference). */
long vm_count_group(Vm *vm, const char *group)
{
    VmObject *o;
    long n = 0;
    if (!group)
        return 0;
    for (o = vm->objects; o; o = o->next) {
        if (o->destroyed || o->morphed_dead)
            continue;
        if ((o->label && strcmp(o->label, group) == 0) ||
            (o->type && o->type->group &&
             strcmp(o->type->group, group) == 0) ||
            (o->type && o->type->subgroup &&
             strcmp(o->type->subgroup, group) == 0))
            n++;
    }
    return n;
}

void vm_destroy_object(Vm *vm, VmObject *obj)
{
    if (!obj || obj->destroyed)
        return;
    obj->destroyed = 1;
    obj->hitpoints = 0;
    obj->task = NULL;
    obj->task_state = 3;
    obj->order_mode = -1;
    vm->stats.objects_destroyed++;
    vm_present_object_destroyed(vm, obj);
}
