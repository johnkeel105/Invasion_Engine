/* mdl.c — .mdl mission-procedure parser.
 * Retail model (docs/PARSERS.md): 0x00480c00 compiles the whole
 * mission file at level load; 0x00489970 compiles a nested block
 * until a terminator keyword.  Both dispatch table 0x004d01e0.
 * Handlers are dual-mode: mode 0 compiles (reads tokens, emits an
 * instruction), mode 1 executes.  Task blocks dispatch table
 * 0x004d0488 the same way (0x0048cc10 task, 0x0048d5a0 do,
 * 0x00491be0 if).  This batch implements the compile side as a
 * command tree; execution semantics are later batches.
 * Module name is ours; only d3dmain.c is evidenced as original.
 */
#include "asc.h"

#include <stdio.h>
#include <string.h>

static int create_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry);
static int procedure_handler(AscParser *p, AscCommand *cmd,
                             const AscDispatch *entry);
static int task_block_handler(AscParser *p, AscCommand *cmd,
                              const AscDispatch *entry);
static int do_handler(AscParser *p, AscCommand *cmd,
                      const AscDispatch *entry);
static int task_do_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry);
static int if_handler(AscParser *p, AscCommand *cmd,
                      const AscDispatch *entry);
static int task_if_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry);
static int camera_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry);
static int genpoints_handler(AscParser *p, AscCommand *cmd,
                             const AscDispatch *entry);
static int refuel_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry);
static int sky_handler(AscParser *p, AscCommand *cmd,
                       const AscDispatch *entry);
static int set_task_handler(AscParser *p, AscCommand *cmd,
                            const AscDispatch *entry);

#define TOWARDS "(S|at generation point|V)"
#define KILLARG "[(S|group S|allies)]"
#define ARMED   "S [rate N]"
#define ARMED2  "S [rate N] [rounds N]"
#define STARTWAVE "(waypoint N|me N|S N|V N)"

const AscDispatch asc_mdl_table[] = {
    { "drag_coeff",       0x00480e20, "N", NULL },
    { "gravity",          0x00480e00, "N", NULL },
    { "create",           0x004813c0, "", create_handler },
    { "attacking",        0x00483130, "", NULL },
    { "pause",            0x00482f00, "I", NULL },
    { "wait_until",       0x004852c0, "L", NULL },
    { "camera",           0x00485390, "", camera_handler },
    { "switch_hero",      0x00482a40, "S", NULL },
    { "message",          0x00485e50, "S [N]", NULL }, /* not in data */
    { "phasemessage",     0x00485f60, "N N", NULL },
    { "procedure",        0x00486040, "S", procedure_handler },
    { "end_procedure",    0x00486390,
      "[(terminate after N loops|S)]", NULL },
    { "do_procedure_until",0x004862c0,
      "[terminate after N loops] L", NULL },
    { "critical_group",   0x00482d40, "S", NULL },
    { "uncritical_group", 0x00482e20, "S", NULL },
    { "position",         0x00484b20, "V", NULL },
    { "towards",          0x00484810, TOWARDS, NULL },
    { "armed_with",       0x004831f0, ARMED, NULL },
    { "secondary_armed_with",0x00483320, ARMED2, NULL },
    { "inert",            0x00484040, "", NULL },
    { "set_inert",        0x004844b0, "S", NULL },
    { "set_volatile",     0x00484660, "S", NULL },
    { "set_operate",      0x004839b0, "S [S]", NULL },
    { "task",             0x0048cc10, "", task_block_handler },
    { "label",            0x00484e30, "S", NULL },
    { "set_task",         0x004865e0, "S", set_task_handler },
    { "mission_critical", 0x00484100, "[S]", NULL },
    { "globalise",   0x00488920, "", NULL },
    { "mission_uncritical",0x00484300, "[S]", NULL },
    { "set_waypoint",     0x00486b60, "(nearest S|S|V)", NULL },
    { "clear_waypoint",   0x00486c40, "", NULL },
    { "set_flag",         0x00486ce0, "N", NULL },
    { "clear_flag",       0x00486e00, "(all|N)", NULL },
    { "kill",             0x00482630, KILLARG, NULL },
    { "alliedobjective",  0x00482480, "S", NULL },
    { "phasestart",       0x00487510, "", NULL },
    { "bonuspoints",      0x00487690, "N", NULL },
    { "playcdtrack",      0x00487040, "N", NULL },
    { "playcdfast",       0x00487120, "", NULL },
    { "playcdslow",       0x00487260, "", NULL },
    { "createstatic",     0x00483c10, "", create_handler },
    { "settimer",         0x00483490, "N", NULL },
    { "nocolide",         0x004837d0, "S", NULL },
    { "setsfx",           0x004835b0, "S (on|off)", NULL },
    { "explode",          0x00481fa0, "[(S|group S)]", NULL },
    { "mission_fail",     0x00482ff0, "[N]", NULL },
    { "camera_task",      0x00485cc0, "", task_block_handler },
    { "collision",        0x00485a50, "S as S", NULL },
    { "reset_hitpoints",  0x00481ca0, "[S]", NULL },
    { "hud",              0x00486f20, "(on|off)", NULL },
    { "auto_aim",         0x004822c0, "S", NULL },
    { "kill_earth",       0x00482200, "", NULL }, /* not in data */
    { "set_color",        0x00480eb0, "[S] N N N", NULL },
    { "startwave",        0x004867a0, STARTWAVE, NULL },
    { "startwuf",         0x004868c0, "(S|V) {N}", NULL },
    { "startsmoke",       0x00486a20,
      "(at generation point|radial to S at) {N}", NULL },
    { "settrail",         0x00488400, "at V", NULL },
    { "dosound",          0x00488b20, "S [S]", NULL },
    { "fixed_to",         0x00488650, "S at V", NULL },
    { "generation_points",0x004889f0, "", genpoints_handler },
    { "animate",          0x00488d50, "[S] (forward|backwards)", NULL },
    { "end_animation",    0x00488f60, "", NULL },
    { "goto_level",       0x00489020, "N", NULL }, /* not in data */
    { "netready",         0x00489100, "", NULL },
    { "nethostgo",        0x004891c0, "", NULL },
    { "if",               0x00489280, "L", if_handler },
    { "do",               0x00489530, "", do_handler },
    { "usable",           0x00489c30, "[S [(false|FALSE)]]", NULL },
    { "on_victory",       0x00489ed0, "[S]", NULL }, /* not in data */
    { "on_failure",       0x00489f00, "[S]", NULL }, /* not in data */
    { "play_speech",      0x00489ad0, "S", NULL },
    { "map_on",           0x00489f30, "", NULL },
    { "map_off",          0x00489ff0, "", NULL },
    { "startnetbaddie",   0x0048a0d0,
      "(type N|power N [at at generation point [(rand|RAND)]])", NULL },
    { "netbaddietype",    0x004810c0,
      "S weapon S rate N [secondary S rate N rounds N]", NULL },
    { "refuel_pads",      0x0048add0, "", refuel_handler },
    { "createsky",        0x0048a3a0, "", NULL }, /* not in data */
    { "sky",              0x0048a430, "", sky_handler },
    { "fogging",          0x0048a7f0, "N N N [bounds N N]", NULL },
    { "directlighting",   0x0048a930,
      "N N N N N N [not_unit] [frames N]", NULL },
    { "ambientlighting",  0x0048ac00, "N N N [frames N]", NULL },
    { "levelmessage",     0x0048b050, "N", NULL },
    { "no_collision",     0x0048b280, "S", NULL },
    { "lockcamera",       0x0048b1b0, "N", NULL },
    { NULL, 0, NULL, NULL }
};

const AscDispatch asc_task_table[] = {
    { "bepod",            0x00491260, "", NULL },
    { "take_to",          0x00491320, "(S|V)", NULL },
    { "goto",             0x0048cfd0, "(S|V)", NULL },
    { "patrol",           0x0048d320, "", NULL },
    { "attack",           0x0048db50, "[(S|group S)]", NULL },
    { "shoot",            0x0048e040,
      "[(S [bomb]|bomb|group S)]", NULL },
    { "playercontrols",   0x004911a0, "", NULL },
    { "player2controls",  0x004910e0, "", NULL },
    { "playercontrolswithrope",0x00490d90, "from S to (S|V)", NULL },
    { "wait_until",       0x0048d4e0, "L", NULL },
    { "do",               0x0048d5a0, "", task_do_handler },
    { "set_flag",         0x0048f0a0, "N", NULL },
    { "clear_flag",       0x0048efd0, "(all|N)", NULL },
    { "slave_to",         0x0048e440, "S", NULL },
    { "position",         0x0048e910, "V", NULL },
    { "kill",             0x0048e800, KILLARG, NULL },
    { "bonuspoints",      0x0048e730, "N", NULL },
    { "secondary_armed_with",0x0048ed80, ARMED2, NULL },
    { "setfuel",          0x0048ec70, "N", NULL }, /* not in data */
    { "pause",            0x0048f170, "I", NULL },
    { "stop",             0x0048d240, "", NULL },
    { "explode",          0x0048f440, "[(S|group S)]", NULL },
    { "set_vel",          0x0048f370, "N", NULL },
    { "mission_fail",     0x0048f250, "[N]", NULL },
    { "cam_focus",        0x0048f6e0, "(S|V)", NULL },
    { "cam_pos",          0x0048fcc0,
      "(waypoint|S|V) [attached_to S]", NULL },
    { "cam_goto",         0x004902b0, "V", NULL },
    { "cam_patrol",       0x004903e0, "V", NULL }, /* not in data */
    { "cam_free",         0x004905a0, "", NULL },
    { "cam_mode",         0x0048f8e0, "(cockpit [of S]|last)", NULL },
    { "hurt",             0x0048f5f0, "S N", NULL },
    { "hud",              0x0048f4e0, "(on|off)", NULL },
    { "armed_with",       0x0048eec0, ARMED, NULL },
    { "land",             0x0048d0e0, "V", NULL },
    { "towards",          0x0048eae0, TOWARDS, NULL },
    { "rotate_gun",       0x0048da70, "towards S", NULL },
    { "phasemessage",     0x004906e0, "N N", NULL },
    { "if",               0x00491be0, "L", task_if_handler },
    { "move_towards",     0x00492520, "(S|V)", NULL },
    { "defend",           0x00492c70, "S", NULL },
    { "wingman",          0x00492e80, "to S at V", NULL },
    { "animate",          0x004934b0, "[S] (forward|backwards)", NULL },
    { "fire_main",        0x00493bb0, "", NULL },
    { "fire_secondary",   0x00493c50, "[at S]", NULL },
    { "roll",             0x00493e10, "[N]", NULL }, /* retail
                                    handler takes no argument
                                    (batch 13); optional here */
    { "yaw",              0x00493eb0, "N", NULL },
    { "move_to",          0x00493630, "V", NULL }, /* not in data */
    { "map_on",           0x00494090, "", NULL },
    { "map_off",          0x00494130, "", NULL },
    { "stationary_attack",0x004941d0, "[S]", NULL }, /* not in data */
    { "patrol_towards",   0x00494700, "", NULL },
    { "pitch",            0x00493f50, "N", NULL },
    { "throttle",         0x00493ff0, "N", NULL },
    { "play_speech",      0x00495060, "S", NULL },
    { "power_up",         0x004954b0, "[('SECONDARY'|'RATE'|x5|'SMART'|'EXTRA')]", NULL },
    { "dock",             0x00495f00,
      "to S at V [forward G] [dollyspeed N]", NULL },
    { "reset_hitpoints",  0x00496240, "[S]", NULL },
    { "set_operate",      0x00496380, "S [S]", NULL },
    { "dosound",          0x00496460, "S [S]", NULL },
    { "startwave",        0x004965a0, STARTWAVE, NULL },
    { NULL, 0, NULL, NULL }
};

/* Auxiliary sub-keywords consumed inside handlers. */
static const AscDispatch create_sub_table[] = {
    { "label",       0x00484e30, "S", NULL },
    { "position",    0x00484b20, "V", NULL },
    { "forward",     0, "G", NULL },
    { "armed_with",  0x004831f0, ARMED, NULL },
    { "secondary_armed_with", 0x00483320, ARMED2, NULL },
    { "task",        0x0048cc10, "", task_block_handler },
    { "inert",       0x00484040, "", NULL },
    { "pointing_at", 0, "(S|V)", NULL },
    { "die_with",    0, "S", NULL },
    { "no_colide",   0, "S", NULL },
    { "attached_to", 0, "S", NULL },
    { "usable",      0x00489c30, "[S [false]]", NULL },
    { "mission_critical", 0x00484100, "[S]", NULL },
    { "globalise",   0x00488920, "", NULL },
    { NULL, 0, NULL, NULL }
};

static const AscDispatch camera_sub_table[] = {
    { "attached_to", 0, "S", NULL },
    { "position",    0x00484b20, "V", NULL },
    { "pointing_at", 0, "(S|V)", NULL },
    { "dolly",       0, "N", NULL },
    { "dollyspeed",  0, "N", NULL },
    { "frames",      0, "N", NULL },
    { NULL, 0, NULL, NULL }
};

static const AscDispatch task_aux_table[] = {
    { "break_task_if", 0, "L", NULL },
    { "point",         0, "V", NULL },
    { "dolly",         0, "N", NULL },
    { "dollyspeed",    0, "N", NULL },
    { "attached_to",   0, "S", NULL },
    { "forward",       0, "G", NULL },
    { NULL, 0, NULL, NULL }
};

static const AscDispatch sky_table[] = {
    { "flat", 0, "", NULL },
    { "RGB",  0, "N N N", NULL },
    { "fog",  0, "N N N [bounds N N]", NULL },
    { "model",0, "S", NULL },
    { "frames",0, "N", NULL },
    { "texture",0, "S {(transparent|alphainv|alpha|low)}", NULL },
    { "draw_type",0, "self illuminating", NULL },
    { NULL, 0, NULL, NULL }
};

static int parse_subfields(AscParser *p, AscCommand *cmd,
                           const AscDispatch *table)
{
    int rc;
    while ((rc = asc_parse_one(p, table, cmd)) > 0)
        ;
    return rc == 0;
}

static int create_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry)
{
    (void)entry;
    if (!asc_consume_spec(p, cmd, "[(hero2|hero)] (S|selected)"))
        return 0;
    return parse_subfields(p, cmd, create_sub_table);
}

static int camera_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry)
{
    (void)entry;
    if (!asc_consume_spec(p, cmd, "[(cockpit|user N cockpit|last cockpit)]"))
        return 0;
    return parse_subfields(p, cmd, camera_sub_table);
}

static const char *const end_term[] = { "end", NULL };
static const char *const end_procedure_term[] = {
    "end_procedure", "do_procedure_until", NULL
};
static const char *const do_terms[] = {
    "while", "until", "forever", "for", NULL
};

/* Task-table list with aux keywords, until terminator/EOF. */
static int parse_task_list(AscParser *p, AscCommand *parent,
                           const char *const *terminators,
                           char *term_out, size_t term_size)
{
    char tok[128];
    int i, rc;
    if (term_out && term_size)
        term_out[0] = '\0';
    for (;;) {
        if (!asc_peek_token(p->r, tok, sizeof tok))
            return 1;
        for (i = 0; terminators && terminators[i]; i++)
            if (strcmp(tok, terminators[i]) == 0) {
                if (term_out)
                    snprintf(term_out, term_size, "%s", tok);
                return 1;
            }
        rc = asc_parse_one(p, asc_task_table, parent);
        if (rc < 0)
            return 0;
        if (rc == 0) {
            rc = asc_parse_one(p, task_aux_table, parent);
            if (rc <= 0) {
                if (rc == 0) {
                    p->res->unknown_keywords++;
                    asc_error(p->r, "unknown task keyword '%s'", tok);
                }
                return 0;
            }
        }
    }
}

static int consume_terminator(AscParser *p, AscCommand *cmd,
                              const char *term)
{
    char tok[128];
    AscCommand *t;
    if (!asc_peek_token(p->r, tok, sizeof tok) ||
        strcmp(tok, term) != 0) {
        asc_error(p->r, "%s: expected %s", cmd->keyword, term);
        return 0;
    }
    asc_get_token(p->r, tok, sizeof tok);
    t = asc_command_new(tok, 0, p->r->line);
    asc_command_add_child(cmd, t);
    return 1;
}

static int task_block_handler(AscParser *p, AscCommand *cmd,
                              const AscDispatch *entry)
{
    (void)entry;
    if (!parse_task_list(p, cmd, end_term, NULL, 0))
        return 0;
    return consume_terminator(p, cmd, "end");
}

static int set_task_handler(AscParser *p, AscCommand *cmd,
                            const AscDispatch *entry)
{
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    if (!parse_task_list(p, cmd, end_term, NULL, 0))
        return 0;
    return consume_terminator(p, cmd, "end");
}

static int procedure_handler(AscParser *p, AscCommand *cmd,
                             const AscDispatch *entry)
{
    char tok[128];
    AscCommand *end;
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    if (!asc_parse_list(p, asc_mdl_table, end_procedure_term, cmd,
                        NULL, 0))
        return 0;
    if (!asc_peek_token(p->r, tok, sizeof tok))
        return 1; /* retail compile-to-EOF: unterminated procedure */
    if (strcmp(tok, "end_procedure") != 0 &&
        strcmp(tok, "do_procedure_until") != 0) {
        asc_error(p->r, "procedure: expected end_procedure");
        return 0;
    }
    /* Retail: do_procedure_until 0x004862c0 is a definition
     * close like end_procedure, with an optional
     * "terminate after N loops" before the condition.  It is
     * compile-only; it never executes as a body command. */
    asc_get_token(p->r, tok, sizeof tok);
    end = asc_command_new(tok,
                          strcmp(tok, "end_procedure") == 0
                              ? 0x00486390 : 0x004862c0,
                          p->r->line);
    asc_command_add_child(cmd, end);
    if (strcmp(tok, "do_procedure_until") == 0)
        return asc_consume_spec(
            p, end, "[terminate after N loops] L");
    return asc_consume_spec(p, end, "[(terminate after N loops|S)]");
}

static int finish_do(AscParser *p, AscCommand *cmd, const char *term)
{
    AscCommand *t;
    char tok[128];
    if (!term[0]) {
        asc_error(p->r, "do: no terminator (while/until/forever/for)");
        return 0;
    }
    asc_get_token(p->r, tok, sizeof tok);
    t = asc_command_new(tok, 0, p->r->line);
    asc_command_add_child(cmd, t);
    cmd->terminator = NULL;
    if (strcmp(term, "while") == 0 || strcmp(term, "until") == 0)
        return asc_consume_spec(p, t, "L");
    if (strcmp(term, "for") == 0)
        return asc_consume_spec(p, t, "N frames");
    return 1; /* forever */
}

static int do_handler(AscParser *p, AscCommand *cmd,
                      const AscDispatch *entry)
{
    char term[128];
    (void)entry;
    if (!asc_parse_list(p, asc_mdl_table, do_terms, cmd,
                        term, sizeof term))
        return 0;
    return finish_do(p, cmd, term);
}

static int task_do_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry)
{
    char term[128];
    (void)entry;
    if (!parse_task_list(p, cmd, do_terms, term, sizeof term))
        return 0;
    return finish_do(p, cmd, term);
}

/* if: condition already consumed via spec; then either a { block }
 * with optional else { block }, or (task context) one command. */
static int if_body(AscParser *p, AscCommand *cmd, int task_context)
{
    char tok[128];
    if (asc_peek_token(p->r, tok, sizeof tok) && strcmp(tok, "{") == 0) {
        static const char *const brace_term[] = { "}", NULL };
        asc_get_token(p->r, tok, sizeof tok);
        if (task_context) {
            if (!parse_task_list(p, cmd, brace_term, NULL, 0))
                return 0;
        } else if (!asc_parse_list(p, asc_mdl_table, brace_term, cmd,
                                   NULL, 0)) {
            return 0;
        }
        if (!consume_terminator(p, cmd, "}"))
            return 0;
    } else if (task_context) {
        int rc = asc_parse_one(p, asc_task_table, cmd);
        if (rc == 0)
            rc = asc_parse_one(p, task_aux_table, cmd);
        if (rc <= 0) {
            asc_error(p->r, "if: expected { or task command");
            return 0;
        }
    } else {
        if (asc_parse_one(p, asc_mdl_table, cmd) <= 0) {
            asc_error(p->r, "if: expected { or command");
            return 0;
        }
    }
    if (asc_peek_token(p->r, tok, sizeof tok) &&
        strcmp(tok, "else") == 0) {
        AscCommand *holder;
        asc_get_token(p->r, tok, sizeof tok);
        holder = asc_command_new("else", 0, p->r->line);
        asc_command_add_else(cmd, holder);
        if (asc_peek_token(p->r, tok, sizeof tok) &&
            strcmp(tok, "{") == 0) {
            static const char *const brace_term[] = { "}", NULL };
            asc_get_token(p->r, tok, sizeof tok);
            if (task_context) {
                if (!parse_task_list(p, holder, brace_term, NULL, 0))
                    return 0;
            } else if (!asc_parse_list(p, asc_mdl_table, brace_term,
                                       holder, NULL, 0)) {
                return 0;
            }
            return consume_terminator(p, holder, "}");
        }
        /* else with a single command */
        if (task_context) {
            int rc = asc_parse_one(p, asc_task_table, holder);
            if (rc == 0)
                rc = asc_parse_one(p, task_aux_table, holder);
            return rc > 0;
        }
        return asc_parse_one(p, asc_mdl_table, holder) > 0;
    }
    return 1;
}

static int if_handler(AscParser *p, AscCommand *cmd,
                      const AscDispatch *entry)
{
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    return if_body(p, cmd, 0);
}

static int task_if_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry)
{
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    return if_body(p, cmd, 1);
}

static int genpoints_handler(AscParser *p, AscCommand *cmd,
                             const AscDispatch *entry)
{
    static const AscDispatch pos_table[] = {
        { "position", 0x00484b20, "V", NULL },
        { NULL, 0, NULL, NULL }
    };
    int rc;
    (void)entry;
    while ((rc = asc_parse_one(p, pos_table, cmd)) > 0)
        ;
    return rc == 0;
}

static int refuel_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry)
{
    char tok[512];
    (void)entry;
    for (;;) {
        asc_skip_space(p->r);
        if (*p->r->pos != '"')
            return 1;
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
    }
}

static int sky_handler(AscParser *p, AscCommand *cmd,
                       const AscDispatch *entry)
{
    (void)entry;
    if (!asc_consume_spec(p, cmd, "[model S] {N}"))
        return 0;
    return parse_subfields(p, cmd, sky_table);
}

int asc_parse_mdl(AscReader *r, AscResult *res)
{
    AscParser p;
    memset(&p, 0, sizeof p);
    p.r = r;
    p.res = res;
    p.depth = 0;
    return asc_parse_list(&p, asc_mdl_table, NULL, NULL, NULL, 0);
}
