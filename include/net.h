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
    int ghost_seen;      /* set by ghost state, cleared by
                            the keepalive pass (retail
                            roster +0x2c, 0x00476360) */
} NetRosterEntry;

/* Connection providers (retail EnumConnections GUID
 * classification 0x0049a890 returns 1..4; which GUID is
 * which provider is inference).  Ours is UDP only; the
 * kind is a stored selection, modem/serial dialling is
 * not modelled (batch 43 modem page). */
typedef enum {
    NET_PROVIDER_NONE = 0,
    NET_PROVIDER_TCPIP,
    NET_PROVIDER_IPX,
    NET_PROVIDER_MODEM,
    NET_PROVIDER_SERIAL
} NetProvider;

/* One discovered session (retail EnumSessions
 * 0x00470850 / 0x0049a850 list). */
#define NET_MAX_SESSIONS 8
typedef struct {
    char name[NET_NAME_MAX];
    char address[48];    /* "ip:port" or "loopback" */
    int level_id;
    int players;
    int joinable;
} NetSessionInfo;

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
    int joinable;        /* session desc join flag (retail
                            SetSessionDesc 0x004704b0 = 1 /
                            0x004705e0 = 0, batch 47) */
    int session_lost;    /* peer left / session lost
                            (retail system msg 0x004718d0;
                            non-fatal here, named
                            deviation) */
    int promoted;        /* guest promoted to host on
                            host departure (retail
                            DPSYS_HOST 0x101 arm) */
    NetProvider provider; /* selected connection provider
                             (0x0049b210 switch) */
    NetSessionInfo sessions[NET_MAX_SESSIONS];
    int nsessions;       /* EnumSessions results */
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
        damage_claims_applied, chats_sent, chats_received,
        scores_sent, scores_received,
        destroyed_sent, destroyed_received,
        died_sent, died_received,
        keepalives_sent, keepalives_received;
    long packets_per_sec, bytes_per_sec; /* keepalive
                            stats sample (retail
                            0x00476360 counters) */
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

/* Batch 47 session/score surface (retail addresses in
 * docs/NETWORK.md): existence query 0x004709d0, Close
 * 0x004702f0, SetSessionDesc joinable 0x004704b0 /
 * 0x004705e0, EnumPlayers 0x00470810, throttled load
 * pump 0x00471450, score request 0x00474590 (subtype 4)
 * / 0x00474520 (subtype 6, also resets the game timer). */
int net_session_exists(const NetSession *s);
void net_close_session(NetSession *s);
void net_set_joinable(NetSession *s, int joinable);
int net_player_count(const NetSession *s);
typedef void (*NetPlayerFn)(void *ctx, int index,
                            const NetRosterEntry *entry);
void net_enum_players(const NetSession *s, NetPlayerFn fn,
                      void *ctx);
/* Receive-only pump for load paths, throttled to one
 * drain per 21 frames (retail 0.7 s at 30 fps,
 * constants at 0x004ad0d0/0x004ad0d4).  Returns 1 when
 * it pumped, 0 when throttled / no session. */
int net_pump_throttled(Vm *vm, NetSession *s);
void net_request_scores(NetSession *s, int reset_timer);

/* Batch 48 surface (retail addresses in
 * docs/NETWORK.md): died send 0x004751b0 (type 8),
 * bundle unit-dead entry 0x004753e0 (type 12 bundle,
 * type 0 entry), keepalive/stats 0x00476360 (type 14),
 * leave/purge 0x00476da0, EnumSessions 0x00470850 +
 * 0x0049a850, player-list refresh 0x0049a6b0, provider
 * classify 0x0049a890 / switch 0x0049b210 / reset
 * enumeration 0x0049b3c0, free enumeration lists
 * 0x0049b250, peer address 0x0049afc0, modem compound
 * address 0x0049aaf0. */
void net_send_died(NetSession *s, int victim, int killer);
/* Respawn roster hitpoint clear 0x004713d0 (batch 55):
 * on multiplayer respawn, matching roster/unit entries
 * have their ghost hitpoints set to -1.  Returns the
 * number cleared. */
int net_respawn_roster_clear(Vm *vm, NetSession *s);
void net_bundle_unit_dead(NetSession *s, int slot);
void net_leave_game(NetSession *s);
void net_enum_sessions(NetSession *s);
void net_clear_sessions(NetSession *s);
void net_refresh_players(NetSession *s);
NetProvider net_provider_from_name(const char *name);
int net_switch_provider(NetSession *s, NetProvider kind);
void net_reset_enumeration(NetSession *s);
int net_peer_address(NetSession *s, char *buf, size_t cap);
int net_modem_address(const int settings[5], char *buf,
                      size_t cap);
void net_set_time_limit(NetSession *s, long centiseconds);
long net_time_remaining_cs(NetSession *s);

/* Keyword dispatch from mdl_vm execute_command tail:
 * returns -1 not a net keyword, 0 blocking, 1 done. */
int vm_net_command(Vm *vm, const AscCommand *cmd,
                   VmObject *object);

#endif
