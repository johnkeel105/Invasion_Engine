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

int main(void)
{
    test_loopback_pair();
    test_udp_loopback();
    test_single_player_local();
    if (failures) {
        printf("test_net: %d failures\n", failures);
        return 1;
    }
    printf("test_net: ok\n");
    return 0;
}
