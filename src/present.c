/* present.c — presentation keywords and mission-flow state
 * (batch 10, docs/PRESENTATION.md).
 *
 * Clean-room C99 from retail behaviour evidence (Ghidra
 * pseudocode in docs/ghidra-evidence/presentation*.c is
 * analysis only, never copied here).  Audio output is not
 * implemented yet (batch 11): play_speech / playcdtrack /
 * dosound queue named, timed presentation events that the
 * sound batch will consume, while their script-visible
 * semantics (blocking, channel state, track selection)
 * already match the evidenced retail behaviour.
 * Module name is ours; only d3dmain.c is evidenced original.
 */
#include "vm.h"
#include "net.h"   /* batch 47: countdown expiry closes
                      the session to joins + requests
                      scores (0x004705e0/0x00474520) */

#include <ctype.h>
#include <math.h>
#include <dirent.h>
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

static int kw_is(const AscCommand *cmd, const char *kw)
{
    return cmd && cmd->keyword && strcmp(cmd->keyword, kw) == 0;
}

static const char *arg_string(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_STRING)
        return cmd->args[i].text;
    return NULL;
}

static const char *arg_word(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_WORD)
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

/* ------------------------------------------------------------------ */
/* Event queue */

const char *vm_present_kind_name(int kind)
{
    static const char *names[] = {
        "phasestart", "phasemessage", "levelmessage", "message",
        "play_speech", "playcdtrack", "dosound", "startwave",
        "hud", "map", "alliedobjective", "critical_group",
        "mission_fail", "bonuspoints", "goto_level",
        "save_snapshot", "setsfx", "respawn_reload",
        "respawn"
    };
    if (kind < 0 || kind >= (int)(sizeof names / sizeof names[0]))
        return "?";
    return names[kind];
}

void vm_present_event(Vm *vm, int kind, long value, long value2,
                      const char *name, const char *text,
                      const double pos[3])
{
    VmPresent *pr = &vm->present;
    VmPresentEvent *ev;
    if (pr->nevents == pr->events_cap) {
        int cap = pr->events_cap ? pr->events_cap * 2 : 64;
        pr->events = realloc(pr->events,
                             (size_t)cap * sizeof *pr->events);
        pr->events_cap = cap;
    }
    ev = &pr->events[pr->nevents++];
    memset(ev, 0, sizeof *ev);
    ev->frame = vm->framecount;
    ev->kind = kind;
    ev->value = value;
    ev->value2 = value2;
    ev->name = name ? xstrdup(name) : NULL;
    ev->text = text ? xstrdup(text) : NULL;
    if (pos) {
        ev->pos[0] = pos[0];
        ev->pos[1] = pos[1];
        ev->pos[2] = pos[2];
        ev->has_pos = 1;
    }
    vm->stats.present_events++;
}

void vm_present_clear_events(Vm *vm)
{
    int i;
    for (i = 0; i < vm->present.nevents; i++) {
        free(vm->present.events[i].name);
        free(vm->present.events[i].text);
    }
    vm->present.nevents = 0;
}

/* ------------------------------------------------------------------ */
/* Language files: phase.txt message table, langref/langlocal
 * name pairs (retail loaders 0x00465a90 / 0x004092e0). */

static char *read_file(const char *path, long *size_out)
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
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (size > 0 && fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    buf[size] = '\0';
    if (size_out)
        *size_out = size;
    return buf;
}

static void trim_right(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
}

int vm_present_load_language(Vm *vm, const char *app_root)
{
    VmPresent *pr = &vm->present;
    char path[1024];
    char *buf, *line, *save = NULL;
    int loaded = 0, i;

    free(vm->app_root);
    vm->app_root = app_root ? xstrdup(app_root) : NULL;
    if (!app_root)
        return 0;

    /* phase.txt: "#<id> <text>" lines, ids 1..112 (retail
     * table at 0x004d7200, 112 entries; the loader scans for
     * '#' followed by digits). */
    snprintf(path, sizeof path, "%s/asc/language/phase.txt",
             app_root);
    buf = read_file(path, NULL);
    if (buf) {
        for (line = strtok_r(buf, "\n", &save); line;
             line = strtok_r(NULL, "\n", &save)) {
            char *p = line;
            long id;
            if (*p != '#')
                continue;
            id = strtol(p + 1, &p, 10);
            if (id < 1 || id > VM_PHASE_TEXT_MAX)
                continue;
            while (*p == ' ' || *p == '\t')
                p++;
            trim_right(p);
            free(pr->phase_text[id]);
            pr->phase_text[id] = xstrdup(p);
            loaded++;
        }
        free(buf);
    }

    /* langref.txt / langlocal.txt: parallel name lists,
     * retail cap 132 entries, counts must match
     * (0x004092e0 warns when they differ). */
    {
        char **lists[2] = { NULL, NULL };
        int counts[2] = { 0, 0 };
        const char *names[2] = { "langref.txt", "langlocal.txt" };
        for (i = 0; i < 2; i++) {
            int cap = 0;
            snprintf(path, sizeof path, "%s/asc/language/%s",
                     app_root, names[i]);
            buf = read_file(path, NULL);
            if (!buf)
                continue;
            save = NULL;
            for (line = strtok_r(buf, "\n", &save); line;
                 line = strtok_r(NULL, "\n", &save)) {
                trim_right(line);
                if (counts[i] == cap) {
                    cap = cap ? cap * 2 : 64;
                    lists[i] = realloc(lists[i],
                                       (size_t)cap * sizeof(char *));
                }
                lists[i][counts[i]++] = xstrdup(line);
            }
            free(buf);
        }
        for (i = 0; i < pr->nlang; i++) {
            free(pr->lang_ref[i]);
            free(pr->lang_local[i]);
        }
        free(pr->lang_ref);
        free(pr->lang_local);
        pr->nlang = counts[0] < counts[1] ? counts[0] : counts[1];
        if (counts[0] != counts[1])
            pr->warnings++;
        pr->lang_ref = lists[0];
        pr->lang_local = lists[1];
        /* Entries past the paired count are dropped. */
        for (i = pr->nlang; i < counts[0]; i++)
            free(lists[0][i]);
        for (i = pr->nlang; i < counts[1]; i++)
            free(lists[1][i]);
    }
    return loaded > 0;
}

const char *vm_phase_text(Vm *vm, int id)
{
    if (id < 1 || id > VM_PHASE_TEXT_MAX)
        return NULL;
    return vm->present.phase_text[id];
}

const char *vm_local_name(Vm *vm, const char *ref)
{
    int i;
    if (!ref)
        return NULL;
    for (i = 0; i < vm->present.nlang; i++)
        if (strcmp(vm->present.lang_ref[i], ref) == 0)
            return vm->present.lang_local[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Phase message slot */

void vm_present_phasemessage(Vm *vm, long id, long duration)
{
    VmPresent *pr = &vm->present;
    const char *text;
    /* Retail 0x00465c50 warns "phasemessage out of range"
     * outside 1..112 and still writes the slot (reading the
     * table out of bounds); we warn and drop instead. */
    if (id < 1 || id > VM_PHASE_TEXT_MAX) {
        pr->warnings++;
        return;
    }
    text = vm_phase_text(vm, (int)id);
    pr->message.id = (int)id;
    pr->message.duration = duration;
    pr->message.age = 0;
    pr->message.revealed = 0;
    free(pr->message.text);
    pr->message.text = xstrdup(text ? text : "");
    vm->stats.messages_shown++;
}

void vm_present_phasemessage_player(Vm *vm, long id,
                                    long duration,
                                    int other_player)
{
    VmPresent *pr = &vm->present;
    VmMessageSlot *slot = other_player ? &pr->message2
                                       : &pr->message;
    const char *text;
    /* Retail 0x00465bb0 gates on two presentation flags
     * (unmodelled) and warns outside id 1..0x70, still
     * writing the slot; we warn and drop, as 0x00465c50. */
    if (id < 1 || id > 0x70) {
        pr->warnings++;
        return;
    }
    text = vm_phase_text(vm, (int)id);
    slot->id = (int)id;
    slot->duration = duration;
    slot->age = 0;
    slot->revealed = 0;
    free(slot->text);
    slot->text = xstrdup(text ? text : "");
    vm->stats.messages_shown++;
}

/* ------------------------------------------------------------------ */
/* Speech timing: retail streams wavs\stream\<name>.wav and
 * play_speech blocks while the channel is busy
 * (0x00489ad0 / 0x0048b520).  Duration comes from the wav
 * header of the user's own data; no audio is played yet. */

static int ci_equal(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) !=
            tolower((unsigned char)*b))
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static long speech_duration_frames(Vm *vm, const char *name)
{
    char dir[1024], want[512], path[1536];
    DIR *d;
    struct dirent *e;
    FILE *f = NULL;
    unsigned char hdr[12];
    long frames = 60; /* inference fallback when no wav found */

    if (!vm->app_root || !name)
        return frames;
    snprintf(dir, sizeof dir, "%s/wavs/stream", vm->app_root);
    snprintf(want, sizeof want, "%s.wav", name);
    d = opendir(dir);
    if (!d)
        return frames;
    while ((e = readdir(d)) != NULL) {
        if (ci_equal(e->d_name, want)) {
            snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            f = fopen(path, "rb");
            break;
        }
    }
    closedir(d);
    if (!f) {
        vm->present.warnings++; /* retail: cannot find wav */
        return frames;
    }
    if (fread(hdr, 1, 12, f) == 12 &&
        memcmp(hdr, "RIFF", 4) == 0 &&
        memcmp(hdr + 8, "WAVE", 4) == 0) {
        long byte_rate = 0, data_bytes = 0;
        for (;;) {
            unsigned char ch[8];
            long chunk;
            if (fread(ch, 1, 8, f) != 8)
                break;
            chunk = (long)ch[4] | ((long)ch[5] << 8) |
                    ((long)ch[6] << 16) | ((long)ch[7] << 24);
            if (memcmp(ch, "fmt ", 4) == 0 && chunk >= 12) {
                unsigned char fmt[12];
                if (fread(fmt, 1, 12, f) != 12)
                    break;
                byte_rate = (long)fmt[8] | ((long)fmt[9] << 8) |
                            ((long)fmt[10] << 16) |
                            ((long)fmt[11] << 24);
                if (chunk > 12)
                    fseek(f, chunk - 12 + (chunk & 1), SEEK_CUR);
            } else if (memcmp(ch, "data", 4) == 0) {
                data_bytes = chunk;
                break;
            } else {
                fseek(f, chunk + (chunk & 1), SEEK_CUR);
            }
        }
        if (byte_rate > 0 && data_bytes > 0)
            frames = (long)((double)data_bytes / byte_rate * 30.0
                            + 0.999);
    }
    fclose(f);
    return frames > 0 ? frames : 1;
}

/* ------------------------------------------------------------------ */
/* Critical groups */

int vm_group_critical(Vm *vm, const char *group)
{
    int i;
    if (!group)
        return 0;
    for (i = 0; i < vm->present.ncritical; i++)
        if (strcmp(vm->present.critical_groups[i], group) == 0)
            return 1;
    return 0;
}

static void critical_set(Vm *vm, const char *group, int on)
{
    VmPresent *pr = &vm->present;
    int i;
    if (!group)
        return;
    for (i = 0; i < pr->ncritical; i++) {
        if (strcmp(pr->critical_groups[i], group) == 0) {
            if (!on) {
                free(pr->critical_groups[i]);
                pr->critical_groups[i] =
                    pr->critical_groups[--pr->ncritical];
            }
            return;
        }
    }
    if (!on)
        return;
    if (pr->ncritical == pr->critical_cap) {
        int cap = pr->critical_cap ? pr->critical_cap * 2 : 16;
        pr->critical_groups = realloc(
            pr->critical_groups, (size_t)cap * sizeof(char *));
        pr->critical_cap = cap;
    }
    pr->critical_groups[pr->ncritical++] = xstrdup(group);
}

static void mission_fail_now(Vm *vm, long message_id,
                             const VmObject *at)
{
    VmPresent *pr = &vm->present;
    if (pr->mission_failed)
        return;
    pr->mission_failed = 1;
    pr->fail_complete = 0;
    vm->controls_locked = 0; /* retail clears the map gate bit */
    if (message_id > 0)
        vm_present_phasemessage(vm, message_id, 200);
    vm->camera.mode = 8; /* retail fail camera mode */
    if (at) {
        vm->camera.focus = (VmObject *)at;
        vm->camera.has_focus_point = 0;
    }
    vm_present_event(vm, PRES_MISSION_FAIL, message_id, 0,
                     at && at->label ? at->label : NULL,
                     message_id > 0
                         ? vm_phase_text(vm, (int)message_id)
                         : NULL,
                     at ? at->pos : NULL);
}

void vm_present_object_destroyed(Vm *vm, VmObject *obj)
{
    /* Retail object destroy 0x0042ecc0: group and subgroup
     * live counts decrement; a critical group reaching zero
     * (phasemessage 96) or a mission-critical object dying
     * (97), duration 200, starts the fail sequence once. */
    const char *names[2];
    int i;
    if (!obj || vm->present.mission_failed)
        return;
    names[0] = obj->type ? obj->type->group : NULL;
    names[1] = obj->type ? obj->type->subgroup : NULL;
    for (i = 0; i < 2; i++) {
        VmObject *o;
        int live = 0;
        if (!names[i] || !vm_group_critical(vm, names[i]))
            continue;
        for (o = vm->objects; o; o = o->next) {
            const char *g = o->type
                ? (i == 0 ? o->type->group : o->type->subgroup)
                : NULL;
            if (!o->destroyed && g &&
                strcmp(g, names[i]) == 0)
                live++;
        }
        if (live == 0) {
            vm->present.fail_death = 1;
            mission_fail_now(vm, 96, obj);
            return;
        }
    }
    if (obj->mission_critical) {
        vm->present.fail_death = 1;
        mission_fail_now(vm, 97, obj);
    }
}

/* ------------------------------------------------------------------ */
/* Command dispatch */

int vm_present_command(Vm *vm, const AscCommand *cmd,
                       VmObject *object, long *counter,
                       int *armed)
{
    VmPresent *pr = &vm->present;

    if (kw_is(cmd, "phasestart")) {
        /* 0x00487510: phase count++, lockcamera 99, stop
         * phase sounds (speech channel cleared here —
         * inference), snapshot state to save\store.lev
         * (event only; we do not write retail saves). */
        pr->phase_count++;
        vm->camera.locked = 99;
        pr->speech_active = 0;
        vm_present_event(vm, PRES_PHASESTART, pr->phase_count,
                         pr->cd_track, NULL, NULL, NULL);
        vm_present_event(vm, PRES_SAVE_SNAPSHOT, pr->phase_count,
                         0, "save\\store.lev", NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "phasemessage")) {
        long id = (long)arg_number(cmd, 0, 0);
        long dur = (long)arg_number(cmd, 1, 0);
        vm_present_phasemessage(vm, id, dur);
        vm_present_event(vm, PRES_PHASEMESSAGE, id, dur, NULL,
                         vm_phase_text(vm, (int)id), NULL);
        return 1;
    }
    if (kw_is(cmd, "levelmessage")) {
        /* 0x0048b050: phasemessage(100, N), then append
         * " <phase> " to the message text. */
        long dur = (long)arg_number(cmd, 0, 0);
        char suffix[32];
        size_t need;
        vm_present_phasemessage(vm, 100, dur);
        snprintf(suffix, sizeof suffix, " %ld ",
                 pr->phase_count);
        need = strlen(pr->message.text) + strlen(suffix) + 1;
        pr->message.text = realloc(pr->message.text, need);
        strcat(pr->message.text, suffix);
        vm_present_event(vm, PRES_LEVELMESSAGE, pr->phase_count,
                         dur, NULL, pr->message.text, NULL);
        return 1;
    }
    if (kw_is(cmd, "message")) {
        /* 0x00485e50 -> 0x00415ca0: banner text + frames
         * (compile default 60).  Not used in shipped data. */
        long dur = (long)arg_number(cmd, 1, 60);
        free(pr->banner_text);
        pr->banner_text = xstrdup(arg_string(cmd, 0)
                                      ? arg_string(cmd, 0) : "");
        pr->banner_frames = dur;
        vm_present_event(vm, PRES_MESSAGE, dur, 0, NULL,
                         pr->banner_text, NULL);
        return 1;
    }
    if (kw_is(cmd, "alliedobjective")) {
        /* 0x00482480: objective pointer = labelled object
         * (waypoint arrow / map centre target).  Retail
         * resolves the label at compile time and fatals on
         * unknown labels; we resolve at execute time. */
        const char *label = arg_string(cmd, 0);
        VmObject *o = vm_find_label(vm, label);
        free(pr->objective_label);
        pr->objective_label = xstrdup(label ? label : "");
        pr->objective = o;
        if (!o)
            pr->warnings++;
        vm_present_event(vm, PRES_OBJECTIVE, o ? o->id : 0, 0,
                         label, NULL, o ? o->pos : NULL);
        return 1;
    }
    if (kw_is(cmd, "critical_group") ||
        kw_is(cmd, "uncritical_group")) {
        int on = kw_is(cmd, "critical_group");
        critical_set(vm, arg_string(cmd, 0), on);
        vm_present_event(vm, PRES_CRITICAL, on, 0,
                         arg_string(cmd, 0), NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "hud")) {
        pr->hud_on = arg_word(cmd, 0) &&
                     strcmp(arg_word(cmd, 0), "on") == 0;
        vm_present_event(vm, PRES_HUD, pr->hud_on, 0, NULL,
                         NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "map_on") || kw_is(cmd, "map_off")) {
        int on = kw_is(cmd, "map_on");
        pr->map_on = on;
        if (on && pr->objective) {
            pr->map_cx = pr->objective->pos[0];
            pr->map_cz = pr->objective->pos[2];
        } else if (on && vm_local_hero(vm)) {
            pr->map_cx = vm_local_hero(vm)->pos[0];
            pr->map_cz = vm_local_hero(vm)->pos[2];
        }
        pr->map_dragging = 0;
        if (on && pr->map_zoom_pct == 0)
            pr->map_zoom_pct = 100; /* DAT_005ccde4 */
        /* Retail gate 0x005ccde8 bit0: controls locked while
         * the battlescape map is up (0x004496e0 sets it,
         * map_off clears it). */
        vm->controls_locked = on;
        vm_present_event(vm, PRES_MAP, on, 0,
                         pr->objective_label, NULL,
                         pr->objective ? pr->objective->pos
                                       : NULL);
        return 1;
    }
    if (kw_is(cmd, "play_speech")) {
        const char *name = arg_string(cmd, 0);
        long dur;
        if (pr->speech_active)
            return 0; /* retail blocks until channel free */
        dur = speech_duration_frames(vm, name);
        free(pr->speech_name);
        pr->speech_name = xstrdup(name ? name : "");
        pr->speech_active = 1;
        pr->speech_until = vm->framecount + dur;
        vm->stats.speech_started++;
        vm_present_event(vm, PRES_SPEECH, dur, 0, name, NULL,
                         NULL);
        return 1;
    }
    if (kw_is(cmd, "playcdtrack")) {
        long track = (long)arg_number(cmd, 0, 0);
        int played = pr->music_enabled;
        if (played)
            pr->cd_track = (int)track;
        vm_present_event(vm, PRES_CDTRACK, track, played, NULL,
                         NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "playcdfast") || kw_is(cmd, "playcdslow")) {
        /* Shared handler 0x00487120, data 1 fast / 0 slow:
         * tracks cycle base+3, +5, +7 across calls. */
        int base = kw_is(cmd, "playcdfast") ? 1 : 0;
        if (pr->music_enabled) {
            int track;
            if ((pr->cd_mask & 3) == 3) {
                pr->cd_mask = 0;
                pr->cd_cycle++;
            }
            track = base + 3 + (pr->cd_cycle % 3) * 2;
            if (pr->cd_track != track) {
                pr->cd_track = track;
                pr->cd_mask |= 1u << base;
                vm_present_event(vm, PRES_CDTRACK, track, 1,
                                 base ? "fast" : "slow", NULL,
                                 NULL);
            }
        }
        return 1;
    }
    if (kw_is(cmd, "dosound")) {
        /* Main form: dosound "label" "sound" (0x00488b20);
         * task form: dosound "sound" at the task object
         * (0x00496460).  Positional DirectSound in retail
         * (0x0048c790); queued event here. */
        const char *label = NULL, *sound = NULL;
        VmObject *at = object;
        if (arg_string(cmd, 0) && arg_string(cmd, 1)) {
            label = arg_string(cmd, 0);
            sound = arg_string(cmd, 1);
            at = vm_find_label(vm, label);
            if (!at)
                pr->warnings++;
        } else {
            sound = arg_string(cmd, 0);
            label = at && at->label ? at->label : NULL;
        }
        vm_present_event(vm, PRES_DOSOUND, 0, 0, sound, label,
                         at ? at->pos : NULL);
        return 1;
    }
    if (kw_is(cmd, "setsfx")) {
        /* setsfx "label" on|off (handler 0x004835b0): on
         * clears body +0xca bit3, off sets it and stops the
         * object's sound channels (0x0048c690). */
        const char *label = arg_string(cmd, 0);
        int on = arg_word(cmd, 1) &&
                 strcmp(arg_word(cmd, 1), "on") == 0;
        VmObject *o = vm_find_label(vm, label);
        if (o)
            o->sfx_disabled = !on;
        else
            pr->warnings++;
        vm_present_event(vm, PRES_SETSFX, on, o ? o->id : 0,
                         label, NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "startwave")) {
        /* 0x004867a0: position phrase + wavetype 0..3;
         * ring effect kind 3, lifetime 28 (0x0047c330).
         * Batch 13: wavetype is never read at execute in
         * retail — types 0..3 are identical. */
        int idx = 0;
        VecPhrase v;
        double pos[3] = { 0, 0, 0 };
        long type = 0;
        VmWave *wave;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            VmWorld world = vm_default_world(vm);
            vm->current = object;
            vm_vec_resolve(&v, &world, pos);
            vec_phrase_clear(&v);
        }
        if (idx < cmd->nargs)
            type = (long)arg_number(cmd, idx, 0);
        else if (cmd->nargs > 0)
            type = (long)arg_number(cmd, cmd->nargs - 1, 0);
        if (type < 0 || type > 3)
            pr->warnings++; /* retail: wavetype 0-2 only */
        wave = &pr->waves[pr->wave_next];
        pr->wave_next = (pr->wave_next + 1) % VM_PRESENT_WAVES;
        wave->pos[0] = pos[0];
        wave->pos[1] = pos[1];
        wave->pos[2] = pos[2];
        wave->type = (int)type;
        wave->age = 0;
        wave->active = 1;
        vm_startwave_ring(vm, pos);
        vm_present_event(vm, PRES_STARTWAVE, type, 28, NULL,
                         NULL, pos);
        return 1;
    }
    if (kw_is(cmd, "mission_fail")) {
        /* 0x00482ff0: start fail sequence, block for N
         * frames, then fail camera mode 8 and complete. */
        if (!*armed) {
            *armed = 1;
            *counter = (long)arg_number(cmd, 0, 0);
            mission_fail_now(vm, 0, object);
            return 0;
        }
        if (*counter == 0) {
            *armed = 0;
            pr->fail_complete = 1;
            vm->camera.mode = 8;
            vm_present_event(vm, PRES_MISSION_FAIL, 0, 1, NULL,
                             NULL, NULL);
            return 1;
        }
        (*counter)--;
        return 0;
    }
    if (kw_is(cmd, "bonuspoints")) {
        long n = (long)arg_number(cmd, 0, 0);
        pr->score += n;
        vm_present_event(vm, PRES_BONUS, pr->score, n, NULL,
                         NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "kill_earth")) {
        /* Handler 0x00482200 (batch 20): arms the earth
         * kill counter read by the earth draw
         * 0x0040e8b0.  Not in shipped data. */
        pr->earth_kill_active = 1;
        pr->earth_kill_frames = 0;
        return 1;
    }
    if (kw_is(cmd, "goto_level")) {
        pr->next_level = (long)arg_number(cmd, 0, 0);
        vm_present_event(vm, PRES_GOTO_LEVEL, pr->next_level, 0,
                         NULL, NULL, NULL);
        return 1;
    }
    if (kw_is(cmd, "on_victory") || kw_is(cmd, "on_failure")) {
        /* Compile-time globals in retail (0x00489ed0 /
         * 0x00489f00), no instruction emitted; recorded. */
        long n = (long)arg_number(cmd, 0, 0);
        if (kw_is(cmd, "on_victory"))
            pr->on_victory = n;
        else
            pr->on_failure = n;
        return 1;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Timed-mode countdown (retail 0x0045de90, batch 40).
 * Retail: limit minutes DAT_004d6990 gated on the timed
 * mode flags (DAT_004d6994 bit0x40 / DAT_004d699c bit0),
 * elapsed from rdtsc against the calibrated frequency,
 * remaining formatted h:mm:ss (fields dropped when zero)
 * into the HUD text items, "time low" speech crossing
 * below 60/30/10/5 s, "time out" + text fade
 * (DAT_004d74bc = 0x20) and game end at zero.  Ours
 * counts 30 fps frames instead of wall time (named
 * deviation); arming is explicit, not flag-gated. */

void vm_set_game_time_limit(Vm *vm, long minutes)
{
    vm->game_time_limit = minutes > 0 ? minutes * 60 * 30 : 0;
    vm->game_time_elapsed = 0;
    vm->game_time_expired = 0;
}

long vm_game_time_remaining_sec(const Vm *vm)
{
    long left;
    if (vm->game_time_limit <= 0)
        return 0;
    left = vm->game_time_limit - vm->game_time_elapsed;
    if (left < 0)
        left = 0;
    return (left + 29) / 30;
}

void vm_format_game_time(const Vm *vm, char *buf,
                         unsigned long size)
{
    long sec = vm_game_time_remaining_sec(vm);
    long h = sec / 3600, m = (sec / 60) % 60, s = sec % 60;
    if (h > 0)
        snprintf(buf, size, "%ld:%.2ld:%.2ld", h, m, s);
    else if (m > 0)
        snprintf(buf, size, "%ld:%.2ld", m, s);
    else
        snprintf(buf, size, "%ld", s);
}

static void game_time_speech(Vm *vm, const char *name)
{
    VmPresent *pr = &vm->present;
    long dur = speech_duration_frames(vm, name);
    free(pr->speech_name);
    pr->speech_name = xstrdup(name);
    pr->speech_active = 1;
    pr->speech_until = vm->framecount + dur;
    vm->stats.speech_started++;
    vm_present_event(vm, PRES_SPEECH, dur, 0, name, NULL,
                     NULL);
}

static void game_time_step(Vm *vm)
{
    static const long marks[4] = { 60, 30, 10, 5 };
    long prev, now;
    int i;
    if (vm->game_time_limit <= 0 || vm->game_time_expired)
        return;
    prev = vm_game_time_remaining_sec(vm);
    vm->game_time_elapsed++;
    now = vm_game_time_remaining_sec(vm);
    if (vm->game_time_elapsed >= vm->game_time_limit) {
        vm->game_time_expired = 1;
        game_time_speech(vm, "time out");
        /* Retail expiry (0x0045de90 tail): clear the
         * session join flag (0x004705e0) and send the
         * subtype-6 score request (0x00474520), which
         * also resets peers' game timers. */
        if (vm->net) {
            net_set_joinable(vm->net, 0);
            net_request_scores(vm->net, 1);
        }
        return;
    }
    for (i = 0; i < 4; i++)
        if (prev >= marks[i] && now < marks[i])
            game_time_speech(vm, "time low");
}

void vm_present_step(Vm *vm)
{
    VmPresent *pr = &vm->present;
    int i;
    /* Phase message reveal/age (draw 0x00465d10): one more
     * character per frame until fully revealed, then age
     * counts up to duration and stops at duration+1. */
    if (pr->message.id != 0 && pr->message.text &&
        pr->message.age <= pr->message.duration + 1) {
        long len = (long)strlen(pr->message.text);
        if (pr->message.revealed < len) {
            pr->message.revealed++;
        } else if (pr->message.age <= pr->message.duration) {
            pr->message.age++;
            if (pr->message.age == pr->message.duration)
                pr->message.age = pr->message.duration + 1;
        }
    }
    if (pr->message2.id != 0 && pr->message2.text &&
        pr->message2.age <= pr->message2.duration + 1) {
        long len = (long)strlen(pr->message2.text);
        if (pr->message2.revealed < len) {
            pr->message2.revealed++;
        } else if (pr->message2.age <= pr->message2.duration) {
            pr->message2.age++;
            if (pr->message2.age == pr->message2.duration)
                pr->message2.age = pr->message2.duration + 1;
        }
    }
    if (pr->banner_frames > 0) {
        pr->banner_frames--;
        if (pr->banner_frames == 0) {
            free(pr->banner_text);
            pr->banner_text = NULL;
        }
    }
    if (pr->speech_active && vm->framecount >= pr->speech_until)
        pr->speech_active = 0;
    /* Battlescape per-frame maintenance (batch 22):
     * selection prune 0x004591b0 and destination-marker
     * countdown (timer 0x004d71cc armed to 0x7f). */
    if (pr->map_on)
        vm_present_map_prune(vm);
    if (pr->map_marker_frames > 0)
        pr->map_marker_frames--;
    /* Mission timer expiry (0x0043fff0): armed countdown
     * reaching zero fails the mission, message 98.  Retail
     * decrements in the HUD draw and gates on a second flag;
     * ours decrements in vm_step_frame (named deviation,
     * same observable timing at 30 fps). */
    if (vm->timer_armed && vm->timer <= 0) {
        vm->timer_armed = 0;
        mission_fail_now(vm, 98, vm_local_hero(vm));
    }
    game_time_step(vm); /* timed-mode countdown 0x0045de90 */
    for (i = 0; i < VM_PRESENT_WAVES; i++) {
        if (!pr->waves[i].active)
            continue;
        pr->waves[i].age++;
        if (pr->waves[i].age >= 28)
            pr->waves[i].active = 0;
    }
    /* Kill-earth sequence (batch 20, 0x0040e8b0; retail
     * runs it in the earth draw, ours in the present
     * step — same frame timing, named deviation):
     * debris puffs on odd frames after 80... in retail
     * the >0x50 gate spawns a scaled body each odd
     * frame and the finale at >0x80 spawns two rings
     * (scale 1.1 life 0x32, scale 1.05 life 0x4d), 20
     * debris (scale 1024, life 0x10e), a flash (scale
     * 300, life 0x54), sets the white overlay
     * 0x80ffffff and clears the earth object. */
    if (pr->earth_kill_active) {
        VmObject *earth = NULL, *o;
        double pos[3];
        pr->earth_kill_frames++;
        if (pr->fade_alpha < 0xc0)
            pr->fade_alpha += 2;
        for (o = vm->objects; o; o = o->next)
            if (!o->destroyed && o->type && o->type->name &&
                strcmp(o->type->name, "earth") == 0)
                earth = o;
        if (earth) {
            pos[0] = earth->pos[0];
            pos[1] = earth->pos[1];
            pos[2] = earth->pos[2];
        } else {
            pos[0] = vm->camera.pos[0];
            pos[1] = -1680; /* retail earth y 0xc4d20000 */
            pos[2] = vm->camera.pos[2];
        }
        if (pr->earth_kill_frames > 0x50 &&
            (pr->earth_kill_frames & 1))
            vm_spawn_effect(vm, 2, 300, pos, NULL, 512,
                            0xffff8040u);
        if (pr->earth_kill_frames > 0x80) {
            int d;
            vm_spawn_effect(vm, 3, 0x32, pos, NULL, 1.1,
                            0xffffffffu);
            vm_spawn_effect(vm, 3, 0x4d, pos, NULL, 1.05,
                            0xffffffffu);
            for (d = 0; d < 20; d++)
                vm_spawn_effect(vm, 8, 0x10e, pos, NULL,
                                1024, 0xffffa040u);
            vm_spawn_effect(vm, 9, 0x54, pos, NULL, 300,
                            0xffffffffu);
            pr->fade_alpha = 0x80;
            pr->earth_kill_active = 0;
            if (earth)
                earth->destroyed = 1;
        }
    } else if (pr->fade_alpha > 0) {
        /* Fade overlay decays after the sequence
         * (inference; retail overlay writer unread). */
        pr->fade_alpha -= 2;
        if (pr->fade_alpha < 0)
            pr->fade_alpha = 0;
    }
}


/* ------------------------------------------------------------------ */
/* Battlescape view control (batch 19).  Retail: pan
 * 0x0045c3b0 (mouse-edge/keys along heading, clamp
 * 15000..343400, snap to flagged object — snap not
 * modelled), orbit 0x0045c770 (yaw/pitch keys, pitch clamp
 * 0.0245..1.178, eye = focus + dist*sin/cos), drag-select
 * 0x0045bc90 (rectangle draw + selection execute; retail
 * command dispatch after selection unread — ours counts
 * friendly objects in the rect). */

static double clamp_map(double v)
{
    if (v < 15000) return 15000;
    if (v > 343400) return 343400;
    return v;
}

void vm_present_map_pan(Vm *vm, double dx, double dz)
{
    VmPresent *pr = &vm->present;
    /* Pan along view heading (yaw), as retail. */
    double c = cos(pr->map_yaw), s = sin(pr->map_yaw);
    pr->map_cx = clamp_map(pr->map_cx + dx * c - dz * s);
    pr->map_cz = clamp_map(pr->map_cz + dx * s + dz * c);
}

void vm_present_map_orbit(Vm *vm, double dyaw, double dpitch,
                          double ddist)
{
    VmPresent *pr = &vm->present;
    pr->map_yaw += dyaw;
    pr->map_pitch += dpitch;
    if (pr->map_pitch < 0.0245) pr->map_pitch = 0.0245;
    if (pr->map_pitch > 1.178) pr->map_pitch = 1.178;
    pr->map_dist += ddist;
    if (pr->map_dist < 5000) pr->map_dist = 5000;
    if (pr->map_dist > 200000) pr->map_dist = 200000;
    pr->map_range = pr->map_dist;
}

void vm_present_map_drag_begin(Vm *vm, double x, double z)
{
    VmPresent *pr = &vm->present;
    pr->map_dragging = 1;
    pr->map_drag_x0 = pr->map_drag_x1 = x;
    pr->map_drag_z0 = pr->map_drag_z1 = z;
}

void vm_present_map_drag_update(Vm *vm, double x, double z)
{
    vm->present.map_drag_x1 = x;
    vm->present.map_drag_z1 = z;
}

static int map_selectable(const VmObject *o)
{
    /* Retail selection 0x004595b0: alive, usable (flag
     * 0x200), dynamics-bearing bodies. */
    return o && !o->destroyed && !o->morphed_dead &&
           o->usable && o->type && o->type->has_dynamics;
}

static int map_in_selection(Vm *vm, const VmObject *o)
{
    int i;
    for (i = 0; i < vm->present.n_map_selection; i++)
        if (vm->present.map_selection[i] == o)
            return i;
    return -1;
}

long vm_present_map_drag_end_mod(Vm *vm, int additive)
{
    VmPresent *pr = &vm->present;
    double x0 = pr->map_drag_x0 < pr->map_drag_x1
                    ? pr->map_drag_x0 : pr->map_drag_x1;
    double x1 = pr->map_drag_x0 < pr->map_drag_x1
                    ? pr->map_drag_x1 : pr->map_drag_x0;
    double z0 = pr->map_drag_z0 < pr->map_drag_z1
                    ? pr->map_drag_z0 : pr->map_drag_z1;
    double z1 = pr->map_drag_z0 < pr->map_drag_z1
                    ? pr->map_drag_z1 : pr->map_drag_z0;
    VmObject *o;
    pr->map_dragging = 0;
    /* Retail drag-select 0x0045bc90 + execute 0x004595b0
     * (batch 22): without the modifier the selection is
     * cleared first; with it, each body in the rectangle
     * toggles — already-selected units are removed (array
     * shifted down), new ones appended (cap 32), and each
     * addition becomes primary + focus. */
    if (!additive) {
        pr->n_map_selection = 0;
        pr->map_primary = NULL;
    }
    for (o = vm->objects; o; o = o->next) {
        int at;
        if (!map_selectable(o))
            continue;
        if (o->pos[0] < x0 || o->pos[0] > x1 ||
            o->pos[2] < z0 || o->pos[2] > z1)
            continue;
        at = map_in_selection(vm, o);
        if (at >= 0 && additive) {
            int i;
            for (i = at; i + 1 < pr->n_map_selection; i++)
                pr->map_selection[i] =
                    pr->map_selection[i + 1];
            pr->n_map_selection--;
            if (pr->map_primary == o)
                pr->map_primary =
                    pr->n_map_selection
                        ? pr->map_selection[0] : NULL;
        } else if (at < 0 && pr->n_map_selection < 32) {
            pr->map_selection[pr->n_map_selection++] = o;
            pr->map_primary = o;
            pr->map_focus = o;
        }
    }
    pr->map_selected = pr->n_map_selection;
    return pr->n_map_selection;
}

long vm_present_map_drag_end(Vm *vm)
{
    return vm_present_map_drag_end_mod(vm, 0);
}

void vm_present_map_order(Vm *vm, int mode, VmObject *target,
                          double x, double z)
{
    /* Fan-out to every selected unit through the order
     * issuer 0x00492640 (batch 21).  Click classification
     * and ack speech are the batch-22 path below. */
    VmPresent *pr = &vm->present;
    int i;
    for (i = 0; i < pr->n_map_selection; i++)
        vm_issue_order(vm, pr->map_selection[i], mode, target,
                       x, z);
}

void vm_present_map_screen_to_world(Vm *vm, int sx, int sy,
                                    int w, int h,
                                    double *x, double *z)
{
    VmPresent *pr = &vm->present;
    double range = pr->map_range > 0 ? pr->map_range : 60000;
    *x = pr->map_cx + (sx - w / 2.0) * (2 * range) /
                           (w - 100 > 0 ? w - 100 : w);
    *z = pr->map_cz + (sy - h / 2.0) * (2 * range) /
                           (h - 100 > 0 ? h - 100 : h);
}

/* ------------------------------------------------------------------ */
/* Battlescape command path (batch 22).  Retail per-frame
 * function 0x0045a820 (called from battlescape page
 * 0x0045e600) classifies the hover (0x00459e30), then on
 * left-release dispatches orders; modifier held or empty
 * selection goes to drag-select instead.  Right button
 * opens the command menu (table 0x004c46d0).  Our plot is
 * top-down, so picking is nearest body within a world
 * radius derived from the view range (inference; retail
 * tests the projected extents box). */

const int vm_map_menu_modes[5] = { 4, 5, 6, 8, 7 };
const char *const vm_map_menu_labels[5] = {
    "REFUEL", "STOP", "LAND", "SELFDESTRUCT", "KAMIKAZE"
};

static void map_speech(Vm *vm, VmObject *speaker,
                       const char *name)
{
    /* Retail speech formatter 0x0048b550 prefixes m_/f_
     * by body +0xa8 bit0; play 0x0048b590 suppresses
     * same-name repeats for 40 frames (batch 15). */
    char full[128];
    long dur;
    snprintf(full, sizeof full, "%c_%s",
             speaker && speaker->female ? 'f' : 'm', name);
    dur = speech_duration_frames(vm, full);
    vm_present_event(vm, PRES_SPEECH, dur, 0, full, NULL,
                     NULL);
    vm->stats.speech_started++;
}

void vm_present_map_ack(Vm *vm, VmObject *speaker)
{
    /* Retail 0x00459820: random index 0..5, rerolled
     * while equal to the previous (no immediate repeat).
     * Indices 0..3 are gender-prefixed names; 4..5 are
     * literal gendered names.  Exact index-to-string
     * assignment within each group is not recoverable
     * from the pseudocode (jump table unread) — order
     * below follows string address order, labelled
     * inference.  RNG is ours (retail 0x0043f4a0). */
    static const char *const lines[4] = {
        "copy that", "by your command", "let's do it!",
        "that's a roger"
    };
    VmPresent *pr = &vm->present;
    int idx;
    if (!pr->map_rng)
        pr->map_rng = 0x2545f491u ^
                      (unsigned)vm->framecount;
    do {
        pr->map_rng = pr->map_rng * 1664525u + 1013904223u;
        idx = (int)((pr->map_rng >> 16) & 7u);
    } while (idx > 5 || idx == pr->map_ack_last);
    pr->map_ack_last = idx;
    if (idx < 4) {
        map_speech(vm, speaker, lines[idx]);
    } else {
        const char *name =
            speaker && speaker->female
                ? (idx == 4 ? "ok" : "will do")
                : (idx == 4 ? "lets jam!" : "yes sir!");
        map_speech(vm, speaker, name);
    }
}

static int map_class_of(const VmObject *o, int enemy)
{
    /* Retail class code 0x00459e30: 1 + side + behaviour
     * bonus (+2 with a dynamics record, +6 when its kind
     * is 2 hovercraft or 5 gun).  Named-table types
     * (0x004c4700: "shuttle") and empty ground are 0. */
    int bonus = 0;
    if (!o || !o->type)
        return 0;
    if (o->type->name &&
        strcmp(o->type->name, "shuttle") == 0)
        return 0;
    if (o->type->has_dynamics) {
        int kind = o->type->dyn.kind;
        bonus = (kind == DYN_HOVERCRAFT ||
                 kind == DYN_GUN) ? 6 : 2;
    }
    return 1 + (enemy ? 1 : 0) + bonus;
}

int vm_present_map_hover(Vm *vm, double x, double z)
{
    /* Retail 0x00459e30 (batch 22): hover friendly =
     * player-side body under the cursor (tie-break lowest
     * height); snap target = attacking (0x400) body, or
     * usable (0x200) when no drag/button, near the
     * cursor.  Class comes from the snap target when it
     * is enemy-side, else the friendly hover.  Cursor
     * magnetism (retail rewrites mouse coords) is not
     * modelled — named deviation. */
    VmPresent *pr = &vm->present;
    double range = pr->map_range > 0 ? pr->map_range : 60000;
    double pick = range / 12.0;
    VmObject *o, *friendly = NULL, *snap = NULL;
    double best_f = 1e30, best_s = 1e30;
    pr->map_cursor_x = x;
    pr->map_cursor_z = z;
    for (o = vm->objects; o; o = o->next) {
        double dx, dz, d;
        int side;
        if (o->destroyed || o->morphed_dead || !o->type)
            continue;
        dx = o->pos[0] - x;
        dz = o->pos[2] - z;
        d = dx * dx + dz * dz;
        if (d > pick * pick)
            continue;
        side = vm_object_side(o);
        if (side == 2 && d < best_f) {
            /* lowest height wins ties (retail +0x7c) */
            if (!friendly || d < best_f * 0.999 ||
                o->pos[1] > friendly->pos[1]) {
                friendly = o;
                best_f = d;
            }
        }
        if ((o->attacking || o->usable) && d < best_s) {
            snap = o;
            best_s = d;
        }
    }
    pr->map_hover = friendly;
    pr->map_snap = snap;
    if (snap && vm_object_side(snap) == 1)
        pr->map_hover_class = map_class_of(snap, 1);
    else if (friendly)
        pr->map_hover_class = map_class_of(friendly, 0);
    else if (snap)
        pr->map_hover_class = map_class_of(snap, 0);
    else
        pr->map_hover_class = 0;
    return pr->map_hover_class;
}

/* Per-slot order helpers.  Retail 0x00458fa0 (friendly
 * target, same side required) and 0x00459060 (enemy
 * target, different side; kamikaze-armed bit 0x20 turns
 * the issue into mode 7 + "banzai", with a refusal case
 * for kind <= 2 units against kind-6 targets).  Return
 * the unit when ack-eligible, else NULL. */
static VmObject *map_order_slot(Vm *vm, VmObject *unit,
                                VmObject *target, int mode)
{
    if (!unit || unit->destroyed || !target)
        return NULL;
    vm_issue_order(vm, unit, mode, target,
                   target->pos[0], target->pos[2]);
    return unit;
}

static VmObject *map_attack_slot(Vm *vm, VmObject *unit,
                                 VmObject *target)
{
    VmPresent *pr = &vm->present;
    if (!unit || unit->destroyed || !target ||
        vm_object_side(unit) == vm_object_side(target))
        return NULL;
    if (pr->map_kamikaze) {
        int uk = unit->type && unit->type->has_dynamics
                     ? unit->type->dyn.kind : -1;
        int tk = target->type && target->type->has_dynamics
                     ? target->type->dyn.kind : -1;
        if (uk <= 2 && tk == DYN_ALIEN)
            return NULL; /* refusal: bit stays set */
        map_speech(vm, unit, "banzai");
        vm_issue_order(vm, unit, 7, target,
                       target->pos[0], target->pos[2]);
        pr->map_kamikaze = 0;
        return NULL; /* no ack on top of banzai */
    }
    return map_order_slot(vm, unit, target, 1);
}

int vm_present_map_click(Vm *vm, double x, double z,
                         int modifier)
{
    /* Retail dispatch 0x0045a820 on left-release.
     * Returns 1 when an order was issued, 0 when the
     * click belongs to drag-select (empty selection or
     * modifier held). */
    VmPresent *pr = &vm->present;
    VmObject *last = NULL;
    int i, cls;
    if (pr->n_map_selection == 0 || modifier)
        return 0;
    cls = vm_present_map_hover(vm, x, z);
    switch (cls) {
    case 0: {
        /* Ground move 0x00459940: mode 0 to the clicked
         * point for every selected alive unit; destination
         * marker + "on my way" speech, unless the last
         * unit is a gun (kind 5), which acks only. */
        for (i = 0; i < pr->n_map_selection; i++) {
            VmObject *u = pr->map_selection[i];
            if (u->destroyed)
                continue;
            vm_issue_order(vm, u, 0, NULL, x, z);
            last = u;
        }
        if (last) {
            int kind = last->type &&
                       last->type->has_dynamics
                           ? last->type->dyn.kind : -1;
            if (kind == DYN_GUN) {
                vm_present_map_ack(vm, last);
            } else {
                pr->map_marker_frames = 0x7f;
                pr->map_marker_x = x;
                pr->map_marker_z = z;
                map_speech(vm, last,
                           last->female ? "on my way"
                                        : "course set on my way");
            }
        }
        break;
    }
    case 2: case 4: case 8:
        for (i = 0; i < pr->n_map_selection; i++) {
            VmObject *r = map_attack_slot(
                vm, pr->map_selection[i], pr->map_snap);
            if (r)
                last = r;
        }
        if (last)
            vm_present_map_ack(vm, last);
        break;
    case 1: case 3: case 7:
        /* Friendly target: defend (mode 2) per slot via
         * 0x00458fa0.  Retail classes 3/7 then fall
         * through and issue a second order per unit (an
         * inline copy of 0x00459b80); the second mode is
         * a hidden argument, unread — we issue defend
         * once, named deviation. */
        for (i = 0; i < pr->n_map_selection; i++) {
            VmObject *u = pr->map_selection[i];
            if (u->destroyed || !pr->map_hover ||
                vm_object_side(u) !=
                    vm_object_side(pr->map_hover))
                continue;
            if (map_order_slot(vm, u, pr->map_hover, 2))
                last = u;
        }
        if (last)
            vm_present_map_ack(vm, last);
        break;
    default:
        return 0;
    }
    pr->map_dragging = 0;
    return last != NULL;
}

void vm_present_map_prune(Vm *vm)
{
    /* Retail 0x004591b0, per frame: clear dead focus /
     * primary, compact the selection removing dead
     * entries; any removal clears focus. */
    VmPresent *pr = &vm->present;
    int i, w = 0, removed = 0;
    if (pr->map_focus && pr->map_focus->destroyed)
        pr->map_focus = NULL;
    if (pr->map_primary && pr->map_primary->destroyed)
        pr->map_primary = NULL;
    for (i = 0; i < pr->n_map_selection; i++) {
        VmObject *o = pr->map_selection[i];
        if (o->destroyed) {
            removed = 1;
            continue;
        }
        pr->map_selection[w++] = o;
    }
    if (removed) {
        pr->n_map_selection = w;
        pr->map_selected = w;
        pr->map_focus = NULL;
        if (!pr->map_primary && w > 0)
            pr->map_primary = pr->map_selection[0];
    }
}

VmObject *vm_present_map_cycle_unit(Vm *vm, int dir)
{
    /* Retail next/prev usable unit 0x00458bb0 /
     * 0x00458ca0 (buttons 10/9 + keys in 0x0045e600):
     * selection is wiped and replaced with the single
     * unit, map recentres on it.  Not additive. */
    VmPresent *pr = &vm->present;
    VmObject *o, *cur = pr->map_primary, *pick = NULL;
    VmObject *first = NULL, *last = NULL;
    int seen_cur = cur == NULL;
    for (o = vm->objects; o; o = o->next) {
        if (!map_selectable(o))
            continue;
        if (!first)
            first = o;
        last = o;
        if (dir > 0) {
            if (seen_cur && o != cur && !pick)
                pick = o;
            if (o == cur)
                seen_cur = 1;
        } else {
            if (o == cur)
                break;
            pick = o;
        }
    }
    if (!pick)
        pick = dir > 0 ? first : last;
    pr->n_map_selection = 0;
    pr->map_primary = pick;
    pr->map_focus = pick;
    if (pick) {
        pr->map_selection[0] = pick;
        pr->n_map_selection = 1;
        pr->map_cx = clamp_map(pick->pos[0]);
        pr->map_cz = clamp_map(pick->pos[2]);
    }
    pr->map_selected = pr->n_map_selection;
    return pick;
}

VmObject *vm_present_map_cycle_attacker(Vm *vm, int dir)
{
    /* Retail next attacker/objective 0x00458a80 (button
     * 15; prev inlined in 0x0045e600 case 14): cycles
     * attacking-flagged bodies, recentres only — no
     * alive check, selection untouched. */
    VmPresent *pr = &vm->present;
    VmObject *o, *cur = pr->map_attacker, *pick = NULL;
    VmObject *first = NULL, *last = NULL;
    int seen_cur = cur == NULL;
    for (o = vm->objects; o; o = o->next) {
        if (!o->attacking || !o->type)
            continue;
        if (!first)
            first = o;
        last = o;
        if (dir > 0) {
            if (seen_cur && o != cur && !pick)
                pick = o;
            if (o == cur)
                seen_cur = 1;
        } else {
            if (o == cur)
                break;
            pick = o;
        }
    }
    if (!pick)
        pick = dir > 0 ? first : last;
    pr->map_attacker = pick;
    if (pick) {
        pr->map_focus = pick;
        pr->map_cx = clamp_map(pick->pos[0]);
        pr->map_cz = clamp_map(pick->pos[2]);
    }
    return pick;
}

void vm_present_map_status(Vm *vm, VmObject *obj,
                           char *buf, size_t buf_size)
{
    /* Retail status text 0x00458820: menu.txt status
     * strings 156..165 by current task handler.  Our
     * order_mode / task keyword stands in for the
     * handler pointer. */
    const char *kw = NULL;
    (void)vm;
    if (buf_size)
        buf[0] = '\0';
    if (!obj)
        return;
    if (obj->task && obj->task->cmd)
        kw = obj->task->cmd->keyword;
    if (!kw) {
        snprintf(buf, buf_size, "AWAITING ORDERS");
        return;
    }
    if (strcmp(kw, "stationary_attack") == 0)
        snprintf(buf, buf_size, "AWAITING ORDERS");
    else if (strcmp(kw, "attack") == 0 ||
             strcmp(kw, "move_to") == 0)
        snprintf(buf, buf_size, "ATTACKING %s",
                 obj->target && obj->target->type &&
                         obj->target->type->name
                     ? obj->target->type->name : "");
    else if (strcmp(kw, "defend") == 0)
        snprintf(buf, buf_size, "DEFENDING");
    else if (strcmp(kw, "goto") == 0)
        snprintf(buf, buf_size, "MOBILE");
    else if (strcmp(kw, "refuel_order") == 0)
        snprintf(buf, buf_size, "REFUELLING");
    else if (strcmp(kw, "kamikaze_order") == 0)
        snprintf(buf, buf_size, "KAMIKAZEING");
    else if (strcmp(kw, "selfdestruct_order") == 0)
        snprintf(buf, buf_size, "SELF-DESTRUCTING");
    else if (strcmp(kw, "stop") == 0)
        snprintf(buf, buf_size, "STOPPING");
    else if (strcmp(kw, "land") == 0)
        snprintf(buf, buf_size, "LANDING");
    else if (strcmp(kw, "patrol") == 0)
        snprintf(buf, buf_size, "PATROLLING");
    else
        snprintf(buf, buf_size, "AWAITING ORDERS");
}

int vm_present_map_menu_open(Vm *vm, double x, double z)
{
    /* Retail command menu (0x0045a820 last third): right
     * button held over a classifiable usable unit opens
     * the row list anchored at the unit; hover/class
     * freeze while open. */
    VmPresent *pr = &vm->present;
    vm_present_map_hover(vm, x, z);
    if (!pr->map_hover || !map_selectable(pr->map_hover))
        return 0;
    pr->map_menu_open = 1;
    pr->map_menu_unit = pr->map_hover;
    pr->map_menu_row = -1;
    return 1;
}

int vm_present_map_menu_fire(Vm *vm, int row)
{
    /* Row callbacks from table 0x004c46d0 (extracted
     * .data, batch 22): REFUEL 0x00458640 (mode 4 +
     * "refuelling"), STOP 0x004587d0 (mode 5 + ack),
     * LAND 0x00458800 (mode 6), SELFDESTRUCT 0x00458670
     * (mode 8 + "banzai"), KAMIKAZE 0x004586a0 (selection
     * becomes the unit, kamikaze bit armed for the next
     * enemy click).  Gun units (kind 5) cannot pick
     * odd rows (retail parity gate). */
    VmPresent *pr = &vm->present;
    VmObject *unit = pr->map_menu_unit;
    int mode;
    pr->map_menu_open = 0;
    pr->map_menu_row = -1;
    if (!unit || unit->destroyed || row < 0 || row > 4)
        return 0;
    if (unit->type && unit->type->has_dynamics &&
        unit->type->dyn.kind == DYN_GUN && (row & 1))
        return 0;
    mode = vm_map_menu_modes[row];
    if (mode == 7) {
        pr->n_map_selection = 1;
        pr->map_selection[0] = unit;
        pr->map_primary = unit;
        pr->map_focus = unit;
        pr->map_selected = 1;
        pr->map_kamikaze = 1;
        return 1;
    }
    vm_issue_order(vm, unit, mode, NULL,
                   unit->pos[0], unit->pos[2]);
    if (mode == 4)
        map_speech(vm, unit, "refuelling");
    else if (mode == 8)
        map_speech(vm, unit, "banzai");
    else if (mode == 5)
        vm_present_map_ack(vm, unit);
    return 1;
}

void vm_present_free(Vm *vm)
{
    VmPresent *pr = &vm->present;
    int i;
    free(pr->objective_label);
    for (i = 0; i < pr->ncritical; i++)
        free(pr->critical_groups[i]);
    free(pr->critical_groups);
    free(pr->message.text);
    free(pr->message2.text);
    free(pr->banner_text);
    free(pr->speech_name);
    vm_present_clear_events(vm);
    free(pr->events);
    for (i = 0; i <= VM_PHASE_TEXT_MAX; i++)
        free(pr->phase_text[i]);
    for (i = 0; i < pr->nlang; i++) {
        free(pr->lang_ref[i]);
        free(pr->lang_local[i]);
    }
    free(pr->lang_ref);
    free(pr->lang_local);
    free(pr->scenario_text);
    memset(pr, 0, sizeof *pr);
}

/* Battlescape page counts (0x00439890 usable-flagged
 * bodies, 0x004398d0 attacking+alive bodies; drawn as
 * the two counter text items at the top of
 * 0x0045e600).  Our usable/attacking fields stand in
 * for the type flag bits 0x200/0x400. */
void vm_present_map_counts(Vm *vm, long *usable,
                           long *attacking)
{
    VmObject *o;
    long u = 0, a = 0;
    for (o = vm->objects; o; o = o->next) {
        if (o->destroyed || !o->type)
            continue;
        if (o->usable)
            u++;
        if (o->attacking)
            a++;
    }
    if (usable)
        *usable = u;
    if (attacking)
        *attacking = a;
}

/* Battlescape toolbar icons (0x0045e600 icon list
 * 0x004c5be8, ids in the hover/click switches):
 * 0/1 camera height -6000/-16000, 17 -11000 (held arm
 * steps +-500 with clamp), 12/13 zoom percent
 * +2/-2 clamp 0..200 (click arm jumps 200/0),
 * 16 zoom reset 100, 7/8/11 toggle bits 8/2/4,
 * 9/10 prev/next usable, 14 prev attacker,
 * 15 next attacker, 2 launch (close map, retail
 * page 14 + font census — census is batch 41).
 * Zoom percent scales map_range from the orbit dist
 * (inference: retail DAT_005ccde4 feeds the camera
 * height, our plot is top-down).  Returns 1 when the
 * icon acted. */
int vm_present_map_toolbar(Vm *vm, int icon, int held)
{
    VmPresent *pr = &vm->present;
    if (!pr->map_on)
        return 0;
    if (pr->map_zoom_pct == 0 && pr->map_toolbar_hover == 0 &&
        icon == 12)
        pr->map_zoom_pct = 100;
    switch (icon) {
    case 0:
        pr->map_dist = held ? pr->map_dist - 500 : 6000;
        break;
    case 1:
        pr->map_dist = held ? pr->map_dist + 500 : 16000;
        break;
    case 17:
        pr->map_dist = held ? pr->map_dist - 500 : 11000;
        break;
    case 12:
        pr->map_zoom_pct = held ? pr->map_zoom_pct + 2 : 200;
        break;
    case 13:
        pr->map_zoom_pct = held ? pr->map_zoom_pct - 2 : 0;
        break;
    case 16:
        pr->map_zoom_pct = 100;
        break;
    case 7:  pr->map_toggles ^= 8; break;
    case 8:  pr->map_toggles ^= 2; break;
    case 11: pr->map_toggles ^= 4; break;
    case 9:  vm_present_map_cycle_unit(vm, -1); break;
    case 10: vm_present_map_cycle_unit(vm, 1); break;
    case 14: vm_present_map_cycle_attacker(vm, -1); break;
    case 15: vm_present_map_cycle_attacker(vm, 1); break;
    case 2:
        pr->map_on = 0;
        vm->controls_locked = 0;
        break;
    default:
        return 0;
    }
    if (pr->map_zoom_pct < 0)
        pr->map_zoom_pct = 0;
    if (pr->map_zoom_pct > 200)
        pr->map_zoom_pct = 200;
    if (pr->map_dist < 5000)
        pr->map_dist = 5000;
    if (pr->map_dist > 200000)
        pr->map_dist = 200000;
    pr->map_range = pr->map_dist *
                    (pr->map_zoom_pct > 0
                         ? 100.0 / pr->map_zoom_pct : 2.0);
    pr->map_toolbar_hover = icon;
    return 1;
}
