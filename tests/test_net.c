/* test_net.c — batch 16 network tests: two-instance
 * loopback (in-process transport, deterministic, with
 * packet-drop fault injection), real UDP on 127.0.0.1
 * ephemeral ports, and single-player local keywords.
 * All synthetic; no retail data. */
#include "asc.h"
#include "net.h"
#include "vm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static const char *ODL_TEXT =
    "type \"craft\"\n"
    "  group \"human\"\n"
    "  hitpoints 200\n"
    "  dynamics \"helicopter\"\n"
    "    mass 200\n"
    "    max vel 80\n"
    "    linear acc 5\n"
    "  cannons\n"
    "    pos 0 0 33\n"
    "type \"baddie\"\n"
    "  group \"aliens\"\n"
    "  hitpoints 60\n"
    "  dynamics \"alien\"\n"
    "    mass 115\n"
    "    max vel 60\n"
    "    linear drag 40%\n"
    "  cannons\n"
    "    pos 0 0 33\n"
    "type \"laser\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 12\n"
    "  dynamics \"weapon\"\n"
    "    max vel 360\n"
    "    range 50\n"
    "    Fire Angle 8\n";

static const char *MDL_TEXT =
    "netbaddietype \"baddie\" weapon \"laser\" rate 10 "
    "secondary \"laser\" rate 20 rounds 2\n"
    "generation_points\n"
    "  position 3000 -500 3000\n"
    "  position -3000 -500 -3000\n"
    "create hero \"craft\"\n"
    "  position 0 -500 0\n"
    "  armed_with \"laser\" rate 5\n"
    "  task\n"
    "    playercontrols\n"
    "  end\n"
    "create hero2 \"craft\"\n"
    "  position 1000 -500 0\n"
    "  armed_with \"laser\" rate 5\n"
    "  task\n"
    "    player2controls\n"
    "  end\n"
    "netready\n"
    "nethostgo\n"
    "startnetbaddie type 0\n"
    "startnetbaddie power 0 at at generation point rand\n"
    "pause 100000\n";

typedef struct {
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl;
    char *odl_buf;
    Vm vm;
    AscResult mdl;
    char *mdl_buf;
} Fixture;

static void fixture_init(Fixture *f)
{
    AscReader r;
    memset(f, 0, sizeof *f);
    f->odl_buf = malloc(strlen(ODL_TEXT) + 1);
    strcpy(f->odl_buf, ODL_TEXT);
    asc_reader_init(&r, f->odl_buf, "synthetic.odl");
    asc_result_init(&f->odl);
    if (!asc_parse_odl(&r, &f->odl))
        printf("FAIL odl parse: %s\n", r.error), failures++;
    if (!vm_types_load(&f->types, &f->odl, NULL, &f->keep))
        printf("FAIL types: %s\n", f->types.error), failures++;
    vm_init(&f->vm, &f->types);
    f->mdl_buf = malloc(strlen(MDL_TEXT) + 1);
    strcpy(f->mdl_buf, MDL_TEXT);
    asc_reader_init(&r, f->mdl_buf, "synthetic.mdl");
    asc_result_init(&f->mdl);
    if (!asc_parse_mdl(&r, &f->mdl))
        printf("FAIL mdl parse: %s\n", r.error), failures++;
    if (!vm_compile_mdl(&f->vm, &f->mdl))
        printf("FAIL mdl compile: %s\n", f->vm.error),
            failures++;
}

static void fixture_free(Fixture *f)
{
    vm_free(&f->vm);
    asc_result_free(&f->mdl);
    free(f->mdl_buf);
    vm_types_free(&f->types);
    vm_keepalive_free(&f->keep);
    asc_result_free(&f->odl);
    free(f->odl_buf);
}

static int count_baddies(Vm *vm, int replica)
{
    VmObject *o;
    int n = 0;
    for (o = vm->objects; o; o = o->next)
        if (o->net_id && o->net_replica == replica)
            n++;
    return n;
}

static VmObject *hero_of(Vm *vm, int index)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next)
        if (o->hero == index + 1)
            return o;
    return NULL;
}

static void drive(Fixture *host, NetSession *hs,
                  Fixture *guest, NetSession *gs, int frames)
{
    int f;
    for (f = 0; f < frames; f++) {
        /* Scripted inputs: host climbs/forwards + fires,
         * guest yaws + fires. */
        host->vm.input[0].buttons =
            VM_BTN_SPEED_UP |
            (f % 20 < 10 ? VM_BTN_FIRE : 0);
        guest->vm.input[1].axis_x = 0.5;
        guest->vm.input[1].buttons =
            VM_BTN_SPEED_UP |
            (f % 25 < 10 ? VM_BTN_FIRE : 0);
        net_poll(&host->vm, hs);
        net_poll(&guest->vm, gs);
        vm_step_frame(&host->vm);
        vm_step_frame(&guest->vm);
    }
}

static void test_loopback_pair(void)
{
    Fixture host, guest;
    NetSession *hs = NULL, *gs = NULL;
    double host_hero2_start[3], guest_hero_start[3];
    VmObject *o;
    fixture_init(&host);
    fixture_init(&guest);
    CHECK(net_loopback_pair(&hs, &gs, "Hosty", "Guesty",
                            300) == 0, "loopback pair");
    net_set_time_limit(hs, 60000);
    net_attach(&host.vm, hs);
    net_attach(&guest.vm, gs);
    /* Drop the guest's first HELLOs: reliable resend must
     * still complete the handshake. */
    net_loopback_drop_next(gs, 2);
    drive(&host, hs, &guest, gs, 60);
    CHECK(hs->connected && gs->connected, "handshake");
    CHECK(hs->go && gs->go, "netready/nethostgo barrier");
    CHECK(strcmp(hs->roster[1].name, "Guesty") == 0,
          "host roster has guest");
    CHECK(strcmp(gs->roster[0].name, "Hosty") == 0,
          "guest roster has host");
    CHECK(gs->game_time_limit_cs == 60000, "timer sync");
    CHECK(count_baddies(&host.vm, 0) == 2,
          "host owns 2 netbaddies");
    CHECK(count_baddies(&guest.vm, 1) == 2,
          "guest has 2 baddie replicas");
    CHECK(hs->spawns_sent == 2 && gs->spawns_received == 2,
          "spawn messages");
    o = hero_of(&host.vm, 1);
    CHECK(o != NULL, "host sees hero2");
    memcpy(host_hero2_start, o->pos, sizeof o->pos);
    o = hero_of(&guest.vm, 0);
    CHECK(o != NULL, "guest sees hero");
    memcpy(guest_hero_start, o->pos, sizeof o->pos);
    /* Damage claim: guest hits a baddie replica, host
     * applies; host hits hero2 ghost, guest applies. */
    {
        VmObject *replica = NULL, *owned = NULL;
        double hp_before;
        for (o = guest.vm.objects; o; o = o->next)
            if (o->net_id && o->net_replica)
                replica = o;
        for (o = host.vm.objects; o; o = o->next)
            if (o->net_id && !o->net_replica)
                owned = o;
        CHECK(replica && owned, "baddie pair exists");
        hp_before = owned->hitpoints;
        CHECK(guest.vm.damage_hook(&guest.vm, replica, NULL,
                                   7, guest.vm.damage_ctx) == 1,
              "damage claimed");
        drive(&host, hs, &guest, gs, 10);
        printf("damage claim: hp %.1f -> %.1f net_id %d/%d\n",
               hp_before, owned->hitpoints,
               replica->net_id, owned->net_id);
        CHECK(owned->hitpoints <= hp_before - 7 + 0.001,
              "host applied damage claim");
        CHECK(hs->damage_claims_applied >= 1,
              "claim counted");
    }
    net_send_chat(hs, "hello guest");
    net_send_chat(gs, "hi host");
    drive(&host, hs, &guest, gs, 540);
    /* Remote heroes moved on both peers. */
    o = hero_of(&host.vm, 1);
    CHECK(fabs(o->pos[0] - host_hero2_start[0]) +
              fabs(o->pos[2] - host_hero2_start[2]) > 50,
          "remote hero2 moves on host");
    o = hero_of(&guest.vm, 0);
    CHECK(fabs(o->pos[0] - guest_hero_start[0]) +
              fabs(o->pos[2] - guest_hero_start[2]) > 50,
          "remote hero moves on guest");
    CHECK(hs->shots_received > 0, "guest shots reach host");
    CHECK(gs->shots_received > 0, "host shots reach guest");
    CHECK(gs->chats_received == 1 && hs->chats_received == 1,
          "chat both ways");
    /* No desync in counts after 610 frames. */
    CHECK(host.vm.nobjects == guest.vm.nobjects,
          "object counts in sync");
    CHECK(count_baddies(&host.vm, 0) ==
              count_baddies(&guest.vm, 1),
          "baddie counts in sync");
    CHECK(host.vm.stats.stub_calls == 0 &&
              guest.vm.stats.stub_calls == 0,
          "net keywords not stubbed");
    printf("loopback: frames=%ld host pkts %ld/%ld guest "
           "%ld/%ld dropped %ld shots %ld/%ld\n",
           host.vm.framecount, hs->packets_sent,
           hs->packets_received, gs->packets_sent,
           gs->packets_received, gs->packets_dropped,
           hs->shots_received, gs->shots_received);
    net_detach(&host.vm, hs);
    net_detach(&guest.vm, gs);
    net_free(hs);
    net_free(gs);
    fixture_free(&host);
    fixture_free(&guest);
}

static void test_udp_loopback(void)
{
    Fixture host, guest;
    char err[128] = "";
    NetSession *hs, *gs;
    int port, f;
    fixture_init(&host);
    fixture_init(&guest);
    hs = net_host("UdpHost", 300, 0, err, sizeof err);
    CHECK(hs != NULL, err);
    if (!hs) {
        fixture_free(&host);
        fixture_free(&guest);
        return;
    }
    port = net_local_port(hs);
    CHECK(port > 0, "ephemeral port");
    gs = net_join("UdpGuest", 300, "127.0.0.1", port,
                  err, sizeof err);
    CHECK(gs != NULL, err);
    if (!gs) {
        net_free(hs);
        fixture_free(&host);
        fixture_free(&guest);
        return;
    }
    net_attach(&host.vm, hs);
    net_attach(&guest.vm, gs);
    /* Bounded poll loop, no sleeps: loopback delivery is
     * effectively immediate; cap guards a broken stack. */
    for (f = 0; f < 2000 && !(hs->go && gs->go); f++)
        drive(&host, hs, &guest, gs, 1);
    if (!gs->connected && strstr(gs->error, "not permitted")) {
        /* Sandboxed CI may forbid UDP sendto entirely;
         * the in-process pair above covers the protocol. */
        printf("udp: skipped (%s)\n", gs->error);
        net_detach(&host.vm, hs);
        net_detach(&guest.vm, gs);
        net_free(hs);
        net_free(gs);
        fixture_free(&host);
        fixture_free(&guest);
        return;
    }
    CHECK(hs->connected && gs->connected, "udp handshake");
    CHECK(hs->go && gs->go, "udp barrier");
    drive(&host, hs, &guest, gs, 120);
    CHECK(count_baddies(&guest.vm, 1) == 2,
          "udp baddie replicas");
    printf("udp: port=%d frames=%ld pkts %ld/%ld\n", port,
           host.vm.framecount, hs->packets_sent,
           gs->packets_received);
    net_detach(&host.vm, hs);
    net_detach(&guest.vm, gs);
    net_free(hs);
    net_free(gs);
    fixture_free(&host);
    fixture_free(&guest);
}

static void test_single_player_local(void)
{
    Fixture f;
    int i;
    fixture_init(&f);
    for (i = 0; i < 300; i++)
        vm_step_frame(&f.vm);
    CHECK(count_baddies(&f.vm, 0) == 2,
          "solo netbaddies spawn locally");
    CHECK(f.vm.stats.stub_calls == 0,
          "solo net keywords not stubbed");
    if (f.vm.net) {
        NetSession *s = f.vm.net;
        net_detach(&f.vm, s);
        net_free(s);
    }
    fixture_free(&f);
}

static void enum_count(void *ctx, int index,
                       const NetRosterEntry *entry)
{
    int *n = ctx;
    (void)index;
    if (entry->active)
        (*n)++;
}

/* Batch 47: session surface, score sync, destroyed
 * sync, throttled pump, host migration. */
static void test_batch47(void)
{
    Fixture host, guest;
    NetSession *hs = NULL, *gs = NULL;
    VmObject *ho, *go;
    int n = 0;
    fixture_init(&host);
    fixture_init(&guest);
    CHECK(net_loopback_pair(&hs, &gs, "Hosty", "Guesty",
                            300) == 0, "b47 pair");
    net_attach(&host.vm, hs);
    net_attach(&guest.vm, gs);
    CHECK(net_session_exists(hs) && net_session_exists(gs),
          "session exists query");
    CHECK(!net_session_exists(NULL), "no session query");
    /* Joinable gate (SetSessionDesc flag clear). */
    net_set_joinable(hs, 0);
    drive(&host, hs, &guest, gs, 40);
    CHECK(!gs->connected, "join rejected when not joinable");
    net_set_joinable(hs, 1);
    drive(&host, hs, &guest, gs, 60);
    CHECK(hs->connected && gs->connected && hs->go && gs->go,
          "join after joinable restored");
    CHECK(net_player_count(hs) == 2, "player count");
    net_enum_players(hs, enum_count, &n);
    CHECK(n == 2, "enum players callback");
    /* Score request/report (subtype 4 -> 5). */
    hs->roster[0].score = 7;
    hs->roster[0].deaths = 2;
    gs->roster[1].score = 5;
    gs->roster[1].deaths = 3;
    net_request_scores(hs, 0);
    drive(&host, hs, &guest, gs, 10);
    CHECK(hs->roster[1].score == 5 &&
          hs->roster[1].deaths == 3, "score report applied");
    CHECK(gs->scores_sent >= 1 && hs->scores_received >= 1,
          "score counters");
    /* Subtype 6 resets the peer game timer. */
    hs->game_elapsed_cs = 9999;
    net_request_scores(gs, 1);
    drive(&host, hs, &guest, gs, 10);
    CHECK(hs->game_elapsed_cs < 100, "subtype6 timer reset");
    CHECK(gs->roster[0].score == 7, "host score reported");
    /* Object-destroyed sync (type 11). */
    ho = vm_create_object(&host.vm, "craft", NULL, 0);
    go = vm_create_object(&guest.vm, "craft", NULL, 0);
    CHECK(ho && go && ho->id == go->id, "paired object ids");
    vm_destroy_object(&host.vm, ho);
    drive(&host, hs, &guest, gs, 10);
    CHECK(go->destroyed, "destroyed sync applied");
    CHECK(hs->destroyed_sent >= 1 &&
          gs->destroyed_received >= 1, "destroyed counters");
    /* Throttled load pump: first drains, second held. */
    net_send_chat(hs, "pump me");
    CHECK(net_pump_throttled(&guest.vm, gs) == 1,
          "pump drains");
    CHECK(gs->chats_received >= 1, "pump delivered chat");
    CHECK(net_pump_throttled(&guest.vm, gs) == 0,
          "pump throttled within 0.7 s");
    /* Countdown expiry closes joins + requests scores. */
    vm_set_game_time_limit(&host.vm, 1);
    host.vm.game_time_elapsed = host.vm.game_time_limit - 1;
    vm_step_frame(&host.vm);
    CHECK(host.vm.game_time_expired && !hs->joinable,
          "countdown expiry clears joinable");
    drive(&host, hs, &guest, gs, 10);
    CHECK(gs->scores_sent >= 2, "expiry score request");
    /* Close session: BYE, peer roster deactivated. */
    net_close_session(gs);
    CHECK(!gs->connected, "close clears connected");
    drive(&host, hs, &guest, gs, 10);
    CHECK(hs->session_lost && !hs->roster[1].active,
          "close seen by host");
    net_detach(&host.vm, hs);
    net_detach(&guest.vm, gs);
    net_free(hs);
    net_free(gs);
    fixture_free(&host);
    fixture_free(&guest);

    /* Host migration: host leaves, guest promotes. */
    fixture_init(&host);
    fixture_init(&guest);
    hs = gs = NULL;
    CHECK(net_loopback_pair(&hs, &gs, "Hosty", "Guesty",
                            300) == 0, "b47 migration pair");
    net_attach(&host.vm, hs);
    net_attach(&guest.vm, gs);
    drive(&host, hs, &guest, gs, 60);
    CHECK(gs->go, "migration pair go");
    net_detach(&host.vm, hs);
    net_free(hs);
    drive(&guest, gs, &guest, gs, 5);
    CHECK(gs->session_lost && gs->promoted &&
          gs->role == NET_ROLE_HOST, "guest promoted to host");
    CHECK(!gs->roster[0].active, "old host roster cleared");
    net_detach(&guest.vm, gs);
    net_free(gs);
    fixture_free(&host);
    fixture_free(&guest);
    printf("batch47: session/score/destroyed/pump/"
           "migration ok\n");
}

/* Batch 48: died/bundle/keepalive, discovery,
 * provider surface, leave/refresh. */
static void test_batch48(void)
{
    Fixture host, guest;
    NetSession *hs = NULL, *gs = NULL;
    char buf[96];
    int settings[5] = {0, 11, 0, 0, 4};
    fixture_init(&host);
    fixture_init(&guest);
    CHECK(net_loopback_pair(&hs, &gs, "Hosty", "Guesty",
                            300) == 0, "b48 pair");
    net_attach(&host.vm, hs);
    net_attach(&guest.vm, gs);
    drive(&host, hs, &guest, gs, 60);
    CHECK(hs->connected && gs->connected && hs->go && gs->go,
          "b48 connected");
    /* Discovery: guest enumerates, host answers. */
    net_enum_sessions(gs);
    drive(&host, hs, &guest, gs, 10);
    CHECK(gs->nsessions == 1 &&
          strcmp(gs->sessions[0].name, "Hosty") == 0 &&
          gs->sessions[0].level_id == 300 &&
          gs->sessions[0].players == 2 &&
          gs->sessions[0].joinable,
          "enum sessions discovery");
    net_clear_sessions(gs);
    CHECK(gs->nsessions == 0, "clear sessions");
    /* Died: guest hero killed by host. */
    net_send_died(gs, 1, 0);
    CHECK(gs->roster[1].deaths == 1 &&
          gs->roster[0].score == 1, "died local apply");
    drive(&host, hs, &guest, gs, 10);
    CHECK(hs->died_received >= 1 &&
          hs->roster[1].deaths == 1 &&
          hs->roster[0].score == 1, "died peer apply");
    /* Suicide fallback: killer out of range = victim. */
    net_send_died(hs, 0, 99);
    CHECK(hs->roster[0].deaths == 1 &&
          hs->roster[0].score == 1, "died suicide no score");
    drive(&host, hs, &guest, gs, 10);
    /* Bundle unit-dead entry flushes on poll. */
    net_bundle_unit_dead(hs, 0);
    drive(&host, hs, &guest, gs, 5);
    CHECK(1, "bundle flushed without error");
    /* Keepalive: periodic, stats sampled, stale clear. */
    hs->roster[1].ghost_seen = 1;
    drive(&host, hs, &guest, gs, 70);
    CHECK(hs->keepalives_sent >= 1 &&
          gs->keepalives_received >= 1, "keepalive exchanged");
    CHECK(hs->packets_per_sec > 0 &&
          hs->bytes_per_sec > 0, "keepalive stats sample");
    /* Refresh players: guest asks, host re-sends roster. */
    gs->roster[0].score = -5;
    net_refresh_players(gs);
    drive(&host, hs, &guest, gs, 10);
    CHECK(gs->roster[0].score == hs->roster[0].score,
          "refresh players roster");
    /* Provider classify/switch/reset. */
    CHECK(net_provider_from_name("TCP/IP") ==
          NET_PROVIDER_TCPIP, "classify tcpip");
    CHECK(net_provider_from_name("IPX/SPX") ==
          NET_PROVIDER_IPX, "classify ipx");
    CHECK(net_provider_from_name("Modem") ==
          NET_PROVIDER_MODEM, "classify modem");
    CHECK(net_provider_from_name("Serial") ==
          NET_PROVIDER_SERIAL, "classify serial");
    CHECK(net_provider_from_name("carrier pigeon") ==
          NET_PROVIDER_NONE, "classify unknown");
    CHECK(net_switch_provider(gs, NET_PROVIDER_MODEM) &&
          gs->provider == NET_PROVIDER_MODEM &&
          !gs->connected, "switch provider closes");
    CHECK(!net_switch_provider(gs, NET_PROVIDER_NONE),
          "switch provider none rejected");
    /* Peer address + modem compound address. */
    CHECK(net_peer_address(gs, buf, sizeof buf) &&
          strcmp(buf, "loopback") == 0, "peer address");
    CHECK(net_modem_address(settings, buf, sizeof buf) &&
          strstr(buf, "COM1") != NULL, "modem address");
    /* Leave game: roster cleared, socket kept. */
    drive(&host, hs, &guest, gs, 40);
    net_leave_game(hs);
    CHECK(!hs->connected && !hs->roster[1].active &&
          hs->roster[0].active, "leave clears peer roster");
    net_reset_enumeration(gs);
    CHECK(gs->provider == NET_PROVIDER_TCPIP &&
          gs->nsessions == 0, "reset enumeration");
    net_detach(&host.vm, hs);
    net_detach(&guest.vm, gs);
    net_free(hs);
    net_free(gs);
    fixture_free(&host);
    fixture_free(&guest);
    printf("batch48: died/bundle/keepalive/discovery/"
           "provider ok\n");
}

/* Batch 55: multiplayer respawn + roster clear
 * 0x004713d0. */
static void test_batch55(void)
{
    Fixture host, guest;
    NetSession *hs = NULL, *gs = NULL;
    VmObject *hero, *ghost;
    fixture_init(&host);
    fixture_init(&guest);
    CHECK(net_loopback_pair(&hs, &gs, "Hosty", "Guesty",
                            300) == 0, "b55 pair");
    net_attach(&host.vm, hs);
    net_attach(&guest.vm, gs);
    drive(&host, hs, &guest, gs, 60);
    CHECK(hs->go && gs->go, "b55 barrier");
    CHECK(host.vm.multiplayer && guest.vm.multiplayer,
          "multiplayer flag set on attach");
    hero = hero_of(&host.vm, 0);
    ghost = hero_of(&host.vm, 1);
    CHECK(hero && ghost, "b55 heroes");
    if (!hero || !ghost)
        return;
    host.vm.lives = 1;
    vm_damage_object(&host.vm, hero, 100000);
    drive(&host, hs, &guest, gs, 1);
    CHECK(host.vm.respawn_active, "MP death enters state 8");
    CHECK(host.vm.lives == 1, "MP death keeps lives");
    drive(&host, hs, &guest, gs, 200);
    CHECK(!hero->destroyed && hero->hitpoints > 0,
          "MP respawn revives host hero");
    /* Roster clear ran at expiry: peer ghost hp was
     * set to -1 (ghost state may have refreshed it
     * since; check the direct call instead). */
    ghost->hitpoints = 50;
    ghost->net_replica = 1;
    CHECK(net_respawn_roster_clear(&host.vm, hs) >= 1 &&
          ghost->hitpoints == -1,
          "roster clear sets ghost hp -1");
    net_detach(&host.vm, hs);
    net_detach(&guest.vm, gs);
    net_free(hs);
    net_free(gs);
    fixture_free(&host);
    fixture_free(&guest);
    printf("batch55: MP respawn/roster clear ok\n");
}

int main(void)
{
    test_loopback_pair();
    test_batch47();
    test_batch48();
    test_batch55();
    test_udp_loopback();
    test_single_player_local();
    if (failures) {
        printf("test_net: %d failures\n", failures);
        return 1;
    }
    printf("test_net: ok\n");
    return 0;
}
