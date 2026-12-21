/* net.h — batch 16 network model (docs/NETWORK.md).
 *
 * Retail used DirectPlay with owner-authoritative hero
 * "ghost" state, shot messages, netbaddie spawn messages,
 * a 32-entry roster, chat, and a game timer (receive
 * dispatch 0x00471c30).  This is a clean-room protocol
 * over UDP loopback/LAN with the same shape; it is NOT
 * wire-compatible with retail DirectPlay (named
 * deviation).  Single-player paths are untouched when no
 * session is attached: the four net keywords then run
 * locally (netbaddies spawn solo) instead of stubbing. */
#ifndef INCOMING_NET_H
#define INCOMING_NET_H

#include "vm.h"

#define NET_MAX_PLAYERS 32   /* retail roster stride 0x4c */
#define NET_MAX_BADDIE_TYPES 32 /* retail cap, 0x004810c0 */
#define NET_NAME_MAX 16
#define NET_CHAT_MAX 34      /* retail sendtext cap */
#define NET_DEFAULT_PORT 26310

typedef enum {
    NET_ROLE_LOCAL = 0,  /* no peer: keywords run solo */
    NET_ROLE_HOST,
    NET_ROLE_GUEST
} NetRole;

typedef struct {
    int active;
    char name[NET_NAME_MAX];
    int team;            /* roster team byte (retail +0xd0) */
    int score;
    int deaths;
} NetRosterEntry;

typedef struct {
    char type_name[48];
    char weapon[48];
    int rate;
    char secondary[48];
    int secondary_rate;
    int secondary_rounds;
} NetBaddieType;

typedef struct NetSession NetSession;

struct NetSession {
    NetRole role;
    char name[NET_NAME_MAX];
    int level_id;
    int local_index;     /* 0 host/hero, 1 guest/hero2 */
    int connected;       /* peer handshake complete */
    int peer_ready;      /* peer passed netready */
    int local_ready;
    int go;              /* nethostgo released */
    NetRosterEntry roster[NET_MAX_PLAYERS];
    NetBaddieType baddie_types[NET_MAX_BADDIE_TYPES];
    int nbaddie_types;
    long game_time_limit_cs; /* centiseconds, host set */
    long game_elapsed_cs;
    /* chat log, oldest first */
    char chat[8][NET_NAME_MAX + NET_CHAT_MAX + 4];
    int nchat;
    /* stats for tests/report */
    long packets_sent, packets_received, packets_dropped;
    long spawns_sent, spawns_received, shots_sent,
        shots_received, damage_claims_sent,
        damage_claims_applied, chats_sent, chats_received;
    char error[160];
    void *impl;          /* transport + reliability state */
};

/* Create a UDP session.  Host binds port (0 = ephemeral,
 * read back with net_local_port).  Guest targets
 * host_addr ("127.0.0.1" default loopback, or a LAN
 * address) : port.  Returns NULL on error (see err). */
NetSession *net_host(const char *name, int level_id, int port,
                     char *err, size_t errcap);
NetSession *net_join(const char *name, int level_id,
                     const char *host_addr, int port,
                     char *err, size_t errcap);
/* In-process loopback pair for deterministic tests: the
 * same packet encode/decode/reliability path, no sockets.
 * drop_next makes the next N sends vanish (either side)
 * to exercise reliable resend. */
int net_loopback_pair(NetSession **host, NetSession **guest,
                      const char *host_name,
                      const char *guest_name, int level_id);
void net_loopback_drop_next(NetSession *s, int n);
int net_local_port(NetSession *s);
void net_free(NetSession *s);

/* Attach to a VM: installs fire/damage hooks (chaining
 * any existing fire hook, e.g. sound) and sets
 * vm->local_hero for presentation.  Detach restores. */
void net_attach(Vm *vm, NetSession *s);
void net_detach(Vm *vm, NetSession *s);

/* Per-frame: receive + dispatch, resend reliable packets,
 * send local input + hero ghost state, host baddie state.
 * Call immediately before vm_step_frame. */
void net_poll(Vm *vm, NetSession *s);
void net_send_chat(NetSession *s, const char *text);
void net_set_time_limit(NetSession *s, long centiseconds);
long net_time_remaining_cs(NetSession *s);

/* Keyword dispatch from mdl_vm execute_command tail:
 * returns -1 not a net keyword, 0 blocking, 1 done. */
int vm_net_command(Vm *vm, const AscCommand *cmd,
                   VmObject *object);

#endif
