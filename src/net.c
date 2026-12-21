/* net.c — batch 16 clean-room network layer.
 *
 * Behaviour model from retail evidence (docs/NETWORK.md):
 *  - netbaddietype 0x004810c0: compile-time registry, cap
 *    32, entry {type, weapon, rate=10, secondary,
 *    secondary rate=20, rounds=2}.
 *  - netready 0x00489100: compiled only in a net game,
 *    blocks until the peer-ready check 0x00475860 passes.
 *  - nethostgo 0x004891c0: blocks until the host-go flag
 *    (DAT_004d5884) is set; calls 0x004762a0 each frame.
 *  - startnetbaddie 0x0048a0d0: type N / power N, optional
 *    "at at generation point [rand]"; on a guest the
 *    power form is not even compiled — the host side
 *    decides and broadcasts the spawn (message type 6).
 *  - Receive dispatch 0x00471c30 message types: 2 hero
 *    ghost state (pos + quantised orientation + hp
 *    nibble), 4 ghost info/roster, 5 shot, 6 netbaddie,
 *    7 world-state request, 8 died/score, 9 world state
 *    (roster + timer), 11 object destroyed, 14 ping/join,
 *    15 chat.  Shot send 0x00473df0, ghost send
 *    0x004735d0, chat send 0x00474060, world-state send
 *    0x004742d0, died send 0x004751b0, ghost-info send
 *    0x00475570, timer get/set 0x0045dc90/0x0045dd80,
 *    roster clear/append 0x0046bb00/0x0046bb50.
 *
 * Our protocol keeps that shape over UDP (loopback by
 * default, LAN address optional) with explicit
 * little-endian encoding and a small reliable channel
 * for handshake/spawn/chat/damage.  It is not DirectPlay
 * wire-compatible (named deviation).  Authority: each
 * player owns their hero ghost; the host owns netbaddies.
 * Damage to a replica is claimed to its owner, who
 * applies it and broadcasts state.  Module name is ours.
 */
#include "net.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Batch 17: Winsock port.  One socket type + close/error
 * shims; the protocol code below is platform-neutral. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET NetSock;
#define NET_SOCK_INVALID INVALID_SOCKET
#define net_close_sock closesocket
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int NetSock;
#define NET_SOCK_INVALID (-1)
#define net_close_sock close
#endif

static const char *net_sock_error(void)
{
#ifdef _WIN32
    static char buf[64];
    snprintf(buf, sizeof buf, "winsock error %d",
             WSAGetLastError());
    return buf;
#else
    return strerror(errno);
#endif
}

#ifdef _WIN32
static int net_wsa_started;
static int net_wsa_start(void)
{
    WSADATA wsa;
    if (net_wsa_started)
        return 1;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return 0;
    net_wsa_started = 1;
    return 1;
}
#endif

/* ------------------------------------------------------------------ */
/* Packet format: 16-byte header + payload, little-endian.
 * magic "INC1", version, type, flags (bit0 reliable),
 * seq, sender frame. */

#define NET_PROTO_VERSION 1
#define NET_FLAG_RELIABLE 1
#define NET_PACKET_MAX 1024

enum {
    PKT_HELLO = 1, PKT_WELCOME, PKT_READY, PKT_GO,
    PKT_INPUT, PKT_STATE, PKT_SHOT, PKT_SPAWN,
    PKT_BADDIE_STATE, PKT_DAMAGE, PKT_CHAT, PKT_ACK,
    PKT_BYE, PKT_ROSTER,
    /* Batch 47: retail type 14 subtype 4/6 score request
     * + subtype 5 score report, type 11 object
     * destroyed. */
    PKT_SCORE_REQ, PKT_SCORE, PKT_DESTROYED,
    /* Batch 48: retail type 8 died, type 12 bundle,
     * type 14 keepalive; discovery/refresh are ours
     * (EnumSessions/roster equivalents). */
    PKT_DIED, PKT_BUNDLE, PKT_KEEPALIVE,
    PKT_DISCOVER, PKT_SESSION, PKT_ROSTER_REQ
};

typedef struct Pending {
    unsigned seq;
    int len;
    long last_sent_frame;
    unsigned char data[NET_PACKET_MAX];
    struct Pending *next;
} Pending;

typedef struct Inbox {
    int len;
    unsigned char data[NET_PACKET_MAX];
    struct Inbox *next;
} Inbox;

typedef struct {
    NetSock sock;                /* invalid = loopback */
    struct sockaddr_in peer;     /* UDP peer (host learns) */
    int have_peer;
    NetSession *loop_peer;       /* loopback other end */
    Inbox *inbox_head, *inbox_tail;
    int drop_next;
    unsigned next_seq;
    unsigned seen_seq[128];      /* reliable dedupe ring */
    int seen_pos;
    Pending *pending;            /* reliable, unacked */
    const AscCommand *registered[512];
    int nregistered;
    int next_net_id;
    VmFireFn prev_fire;
    void *prev_fire_ctx;
    long frame;                  /* poll counter */
    int hello_sent;
    long last_pump_frame;        /* batch 47 throttled
                                    load pump 0x00471450 */
    /* Batch 48. */
    struct sockaddr_in last_from; /* sender of the packet
                                     being dispatched */
    int have_last_from;
    long bytes_sent;
    long last_keepalive_frame;
    long stat_packets, stat_bytes; /* keepalive sample */
    int last_attacker;           /* roster index or -1 */
    int hero_dead_sent;
    unsigned char bundle[256];   /* retail type-12 bundle
                                    buffer (0x502940, cap
                                    0x100 incl. header) */
    int bundle_len;
} NetImpl;

static NetImpl *impl(NetSession *s)
{
    return (NetImpl *)s->impl;
}

static void send_roster(NetSession *s);

static void copy_name(char *dst, size_t cap, const char *src)
{
    size_t i;
    if (!src)
        src = "";
    for (i = 0; i + 1 < cap && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

/* Payload writer/reader with bounds. */
typedef struct {
    unsigned char buf[NET_PACKET_MAX];
    int len;
    int pos;
    int ok;
} Pkt;

static void pk_init(Pkt *p, int type, int reliable,
                    unsigned seq, long frame)
{
    memset(p, 0, sizeof *p);
    memcpy(p->buf, "INC1", 4);
    p->buf[4] = NET_PROTO_VERSION;
    p->buf[5] = (unsigned char)type;
    p->buf[6] = reliable ? NET_FLAG_RELIABLE : 0;
    p->buf[7] = 0;
    memcpy(p->buf + 8, &seq, 4);
    {
        unsigned f = (unsigned)frame;
        memcpy(p->buf + 12, &f, 4);
    }
    p->len = 16;
    p->pos = 16;
    p->ok = 1;
}

static void pk_bytes(Pkt *p, const void *data, int n)
{
    if (p->len + n > NET_PACKET_MAX) {
        p->ok = 0;
        return;
    }
    memcpy(p->buf + p->len, data, (size_t)n);
    p->len += n;
}

static void pk_u8(Pkt *p, int v)
{
    unsigned char b = (unsigned char)v;
    pk_bytes(p, &b, 1);
}

static void pk_i32(Pkt *p, long v)
{
    int x = (int)v;
    pk_bytes(p, &x, 4);
}

static void pk_f32(Pkt *p, double v)
{
    float f = (float)v;
    pk_bytes(p, &f, 4);
}

static void pk_str(Pkt *p, const char *s)
{
    int n = (int)strlen(s ? s : "");
    if (n > 200)
        n = 200;
    pk_u8(p, n);
    pk_bytes(p, s ? s : "", n);
}

static int rd_bytes(Pkt *p, void *out, int n)
{
    if (p->pos + n > p->len) {
        p->ok = 0;
        memset(out, 0, (size_t)n);
        return 0;
    }
    memcpy(out, p->buf + p->pos, (size_t)n);
    p->pos += n;
    return 1;
}

static int rd_u8(Pkt *p)
{
    unsigned char b = 0;
    rd_bytes(p, &b, 1);
    return b;
}

static long rd_i32(Pkt *p)
{
    int x = 0;
    rd_bytes(p, &x, 4);
    return x;
}

static double rd_f32(Pkt *p)
{
    float f = 0;
    rd_bytes(p, &f, 4);
    return f;
}

static void rd_str(Pkt *p, char *out, size_t cap)
{
    int n = rd_u8(p);
    int i;
    for (i = 0; i < n; i++) {
        int c = rd_u8(p);
        if ((size_t)i + 1 < cap)
            out[i] = (char)c;
    }
    if (cap)
        out[(size_t)n < cap ? (size_t)n : cap - 1] = 0;
}

/* ------------------------------------------------------------------ */
/* Transport */

static void transport_send_to(NetSession *s,
                              const struct sockaddr_in *to,
                              const unsigned char *data,
                              int len)
{
    NetImpl *im = impl(s);
    if (im->drop_next > 0) {
        im->drop_next--;
        s->packets_dropped++;
        return;
    }
    s->packets_sent++;
    im->bytes_sent += len;
    if (im->sock != NET_SOCK_INVALID) {
        const struct sockaddr_in *dst =
            to ? to : (im->have_peer ? &im->peer : NULL);
        if (dst) {
            int sent = sendto(im->sock, (const char *)data,
                              len, 0,
                              (struct sockaddr *)dst,
                              sizeof *dst);
            if (sent < 0)
                snprintf(s->error, sizeof s->error,
                         "sendto: %s", net_sock_error());
        }
    } else if (im->loop_peer) {
        NetImpl *peer = impl(im->loop_peer);
        Inbox *node = malloc(sizeof *node);
        if (!node)
            return;
        node->len = len;
        memcpy(node->data, data, (size_t)len);
        node->next = NULL;
        if (peer->inbox_tail)
            peer->inbox_tail->next = node;
        else
            peer->inbox_head = node;
        peer->inbox_tail = node;
    }
}

static void transport_send(NetSession *s,
                           const unsigned char *data, int len)
{
    transport_send_to(s, NULL, data, len);
}

static void send_packet(NetSession *s, Pkt *p, int reliable)
{
    NetImpl *im = impl(s);
    if (!p->ok)
        return;
    transport_send(s, p->buf, p->len);
    if (reliable) {
        Pending *node = malloc(sizeof *node);
        unsigned seq;
        if (!node)
            return;
        memcpy(&seq, p->buf + 8, 4);
        node->seq = seq;
        node->len = p->len;
        node->last_sent_frame = im->frame;
        memcpy(node->data, p->buf, (size_t)p->len);
        node->next = im->pending;
        im->pending = node;
    }
}

static Pkt new_packet(NetSession *s, int type, int reliable)
{
    Pkt p;
    NetImpl *im = impl(s);
    pk_init(&p, type, reliable,
            reliable ? im->next_seq++ : 0, im->frame);
    return p;
}

static void send_ack(NetSession *s, unsigned seq)
{
    Pkt p = new_packet(s, PKT_ACK, 0);
    unsigned x = seq;
    pk_bytes(&p, &x, 4);
    send_packet(s, &p, 0);
}

static int seen_before(NetSession *s, unsigned seq)
{
    NetImpl *im = impl(s);
    int i;
    for (i = 0; i < 128; i++)
        if (im->seen_seq[i] == seq && seq != 0)
            return 1;
    im->seen_seq[im->seen_pos] = seq;
    im->seen_pos = (im->seen_pos + 1) % 128;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Session lifecycle */

static NetSession *session_new(NetRole role, const char *name,
                               int level_id)
{
    NetSession *s = calloc(1, sizeof *s);
    NetImpl *im = calloc(1, sizeof *im);
    if (!s || !im) {
        free(s);
        free(im);
        return NULL;
    }
    s->impl = im;
    s->role = role;
    copy_name(s->name, sizeof s->name, name);
    s->level_id = level_id;
    s->local_index = role == NET_ROLE_GUEST ? 1 : 0;
    s->joinable = 1;   /* retail host desc: max 8, join
                          flag set (0x00470710/0x004704b0) */
    im->sock = NET_SOCK_INVALID;
    im->next_seq = 1;
    im->next_net_id = 1;
    im->last_attacker = -1;
    s->provider = NET_PROVIDER_TCPIP;
    s->roster[s->local_index].active = 1;
    copy_name(s->roster[s->local_index].name,
              NET_NAME_MAX, s->name);
    return s;
}

static NetSock udp_socket(int port, char *err, size_t errcap)
{
    NetSock sock;
    struct sockaddr_in addr;
#ifdef _WIN32
    u_long nonblock = 1;
    if (!net_wsa_start()) {
        if (err && errcap)
            snprintf(err, errcap, "WSAStartup failed");
        return NET_SOCK_INVALID;
    }
#else
    int flags;
#endif
    sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock == NET_SOCK_INVALID) {
        if (err && errcap)
            snprintf(err, errcap, "socket: %s",
                     net_sock_error());
        return NET_SOCK_INVALID;
    }
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((unsigned short)port);
    if (bind(sock, (struct sockaddr *)&addr,
             sizeof addr) < 0) {
        if (err && errcap)
            snprintf(err, errcap, "bind port %d: %s", port,
                     net_sock_error());
        net_close_sock(sock);
        return NET_SOCK_INVALID;
    }
#ifdef _WIN32
    ioctlsocket(sock, FIONBIO, &nonblock);
#else
    flags = fcntl(sock, F_GETFL, 0);
    fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif
    {
        /* EnumSessions discovery broadcast (batch 48). */
        int on = 1;
        setsockopt(sock, SOL_SOCKET, SO_BROADCAST,
                   (const char *)&on, sizeof on);
    }
    return sock;
}

NetSession *net_host(const char *name, int level_id, int port,
                     char *err, size_t errcap)
{
    NetSession *s = session_new(NET_ROLE_HOST, name, level_id);
    if (!s)
        return NULL;
    impl(s)->sock = udp_socket(port, err, errcap);
    if (impl(s)->sock == NET_SOCK_INVALID) {
        net_free(s);
        return NULL;
    }
    return s;
}

NetSession *net_join(const char *name, int level_id,
                     const char *host_addr, int port,
                     char *err, size_t errcap)
{
    NetSession *s = session_new(NET_ROLE_GUEST, name, level_id);
    NetImpl *im;
    if (!s)
        return NULL;
    im = impl(s);
    im->sock = udp_socket(0, err, errcap);
    if (im->sock == NET_SOCK_INVALID) {
        net_free(s);
        return NULL;
    }
    memset(&im->peer, 0, sizeof im->peer);
    im->peer.sin_family = AF_INET;
    im->peer.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host_addr ? host_addr : "127.0.0.1",
                  &im->peer.sin_addr) != 1) {
        if (err && errcap)
            snprintf(err, errcap, "bad host address %s",
                     host_addr ? host_addr : "");
        net_free(s);
        return NULL;
    }
    im->have_peer = 1;
    return s;
}

int net_loopback_pair(NetSession **host, NetSession **guest,
                      const char *host_name,
                      const char *guest_name, int level_id)
{
    *host = session_new(NET_ROLE_HOST, host_name, level_id);
    *guest = session_new(NET_ROLE_GUEST, guest_name, level_id);
    if (!*host || !*guest)
        return -1;
    impl(*host)->loop_peer = *guest;
    impl(*guest)->loop_peer = *host;
    return 0;
}

void net_loopback_drop_next(NetSession *s, int n)
{
    impl(s)->drop_next += n;
}

int net_local_port(NetSession *s)
{
    NetImpl *im = impl(s);
    struct sockaddr_in addr;
#ifdef _WIN32
    int len = sizeof addr;
#else
    socklen_t len = sizeof addr;
#endif
    if (im->sock != NET_SOCK_INVALID &&
        getsockname(im->sock, (struct sockaddr *)&addr,
                    &len) == 0)
        return ntohs(addr.sin_port);
    return -1;
}

void net_free(NetSession *s)
{
    NetImpl *im;
    if (!s)
        return;
    im = impl(s);
    if (im->loop_peer && impl(im->loop_peer)->loop_peer == s)
        impl(im->loop_peer)->loop_peer = NULL;
    if (s->connected && s->role != NET_ROLE_LOCAL) {
        Pkt p = new_packet(s, PKT_BYE, 0);
        transport_send(s, p.buf, p.len);
    }
    if (im->sock != NET_SOCK_INVALID)
        net_close_sock(im->sock);
    while (im->pending) {
        Pending *next = im->pending->next;
        free(im->pending);
        im->pending = next;
    }
    while (im->inbox_head) {
        Inbox *next = im->inbox_head->next;
        free(im->inbox_head);
        im->inbox_head = next;
    }
    free(im);
    free(s);
}

/* ------------------------------------------------------------------ */
/* Object helpers */

static VmObject *find_hero_index(Vm *vm, int index)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next)
        if (o->hero == index + 1)
            return o;
    return NULL;
}

static VmObject *find_net_id(Vm *vm, int net_id)
{
    VmObject *o;
    if (!net_id)
        return NULL;
    for (o = vm->objects; o; o = o->next)
        if (o->net_id == net_id)
            return o;
    return NULL;
}

static void chat_add(NetSession *s, const char *who,
                     const char *text)
{
    int i;
    if (s->nchat == 8) {
        for (i = 0; i < 7; i++)
            memcpy(s->chat[i], s->chat[i + 1],
                   sizeof s->chat[i]);
        s->nchat = 7;
    }
    snprintf(s->chat[s->nchat], sizeof s->chat[s->nchat],
             "%s: %s", who, text);
    s->nchat++;
}

void net_send_chat(NetSession *s, const char *text)
{
    Pkt p;
    char buf[NET_CHAT_MAX + 1];
    if (!s || !text || !text[0])
        return;
    copy_name(buf, sizeof buf, text);
    chat_add(s, s->name, buf);
    if (s->role == NET_ROLE_LOCAL)
        return;
    p = new_packet(s, PKT_CHAT, 1);
    pk_str(&p, s->name);
    pk_str(&p, buf);
    send_packet(s, &p, 1);
    s->chats_sent++;
}

void net_set_time_limit(NetSession *s, long centiseconds)
{
    s->game_time_limit_cs = centiseconds;
}

long net_time_remaining_cs(NetSession *s)
{
    long left = s->game_time_limit_cs - s->game_elapsed_cs;
    return left > 0 ? left : 0;
}

/* ------------------------------------------------------------------ */
/* Batch 47 session surface.  Retail wrappers over the
 * DirectPlay object (vtable +0x10 Close, +0x30
 * EnumPlayers, +0x60 Open, +0x7c SetSessionDesc);
 * observable behaviour mapped onto the UDP session. */

int net_session_exists(const NetSession *s)
{
    /* 0x004709d0: DirectPlay object non-NULL. */
    return s && s->role != NET_ROLE_LOCAL;
}

void net_close_session(NetSession *s)
{
    /* 0x004702f0: Close the session, keep the object.
     * Ours: BYE to the peer, handshake state cleared;
     * the socket/loopback stays for a later rejoin. */
    if (!net_session_exists(s))
        return;
    if (s->connected) {
        Pkt p = new_packet(s, PKT_BYE, 0);
        transport_send(s, p.buf, p.len);
    }
    s->connected = 0;
    s->peer_ready = 0;
    s->local_ready = 0;
    s->go = 0;
}

void net_set_joinable(NetSession *s, int joinable)
{
    /* 0x004704b0 / 0x004705e0: SetSessionDesc with the
     * join flag 1 / 0, max players 8, mode | count<<8.
     * Retail gates new joins on the flag; ours rejects
     * HELLO from a peer not already in the roster. */
    if (s)
        s->joinable = joinable != 0;
}

int net_player_count(const NetSession *s)
{
    int i, n = 0;
    if (!s)
        return 0;
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (s->roster[i].active)
            n++;
    return n;
}

void net_enum_players(const NetSession *s, NetPlayerFn fn,
                      void *ctx)
{
    /* 0x00470810: EnumPlayers callback walk. */
    int i;
    if (!s || !fn)
        return;
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (s->roster[i].active)
            fn(ctx, i, &s->roster[i]);
}

void net_request_scores(NetSession *s, int reset_timer)
{
    /* 0x00474590 sends byte 0x4e (type 14 subtype 4,
     * mission end); 0x00474520 sends 0x6e (subtype 6,
     * countdown expiry).  The receiver replies with a
     * subtype-5 score report per local player
     * (0x00474600, inlined at the dispatch arms) and,
     * for subtype 6, zeroes its game-timer start. */
    Pkt p;
    if (!net_session_exists(s) || !s->connected)
        return;
    if (reset_timer)
        s->game_elapsed_cs = 0;
    p = new_packet(s, PKT_SCORE_REQ, 1);
    pk_u8(&p, reset_timer ? 6 : 4);
    send_packet(s, &p, 1);
}

static void send_score_report(NetSession *s)
{
    /* Retail report fields: roster index, body +0xc4
     * and +0xc0 shorts, +200 and +0xcc dwords.  Ours
     * carries score/deaths (field mapping inference). */
    Pkt p = new_packet(s, PKT_SCORE, 1);
    pk_i32(&p, s->local_index);
    pk_i32(&p, s->roster[s->local_index].score);
    pk_i32(&p, s->roster[s->local_index].deaths);
    send_packet(s, &p, 1);
    s->scores_sent++;
}

/* ------------------------------------------------------------------ */
/* Batch 48: died / bundle / keepalive / discovery /
 * provider surface. */

static void apply_died(NetSession *s, int victim, int killer)
{
    /* Retail dispatch case 8 (0x00471c30): victim slot
     * byte1 & 0x1f, killer byte2 & 0x1f; killer body
     * +0xc4 (score) increments, team arm +0xc0.  The
     * sender side also increments at the collision
     * (0x0047afa0) before sending, so each peer applies
     * it once to its own roster copy. */
    if (victim < 0 || victim >= NET_MAX_PLAYERS)
        return;
    s->roster[victim].deaths++;
    if (killer >= 0 && killer < NET_MAX_PLAYERS &&
        killer != victim)
        s->roster[killer].score++;
}

int net_respawn_roster_clear(Vm *vm, NetSession *s)
{
    /* 0x004713d0 (batch 55): walks the 32 roster
     * entries (stride 0x4c at 0x00502a70) beside the
     * unit array (stride 0xd4); an entry that is
     * occupied, whose roster flag bit0 is clear, and
     * whose unit reference is empty, points at the
     * respawning body (the fastcall argument, caller
     * 0x0042a410 case 8), or carries the player task
     * table 0x004907a0, has its unit hitpoints
     * (+0xb8) set to -1 when they were above -1.
     * Ours: replica ghosts/netbaddies targeting the
     * respawning local hero, plus the peer ghost,
     * get hp = -1; roster ghost_seen clears.  The
     * exact unit-reference mapping is inference. */
    VmObject *hero = find_hero_index(vm, s->local_index);
    VmObject *o;
    int cleared = 0, i;
    for (o = vm->objects; o; o = o->next) {
        if (!o->net_replica || o->destroyed)
            continue;
        if (o->target != hero && !o->hero)
            continue;
        if (o->hitpoints > -1) {
            o->hitpoints = -1;
            cleared++;
        }
    }
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (s->roster[i].active)
            s->roster[i].ghost_seen = 0;
    return cleared;
}

void net_send_died(NetSession *s, int victim, int killer)
{
    /* 0x004751b0: 3-byte type-8 packet, victim/killer
     * 5-bit fields; killer > 0x20 falls back to the
     * victim (suicide).  Callers: projectile collision
     * 0x0047afa0 and power_up 0x004954b0 (self). */
    Pkt p;
    if (!net_session_exists(s))
        return;
    if (killer > 0x20 || killer < 0)
        killer = victim;
    apply_died(s, victim, killer);
    if (!s->connected)
        return;
    p = new_packet(s, PKT_DIED, 1);
    pk_i32(&p, victim);
    pk_i32(&p, killer);
    send_packet(s, &p, 1);
    s->died_sent++;
}

static void bundle_flush(NetSession *s)
{
    NetImpl *im = impl(s);
    Pkt p;
    if (!im->bundle_len || !s->connected)
        return;
    p = new_packet(s, PKT_BUNDLE, 1);
    pk_bytes(&p, im->bundle, im->bundle_len);
    send_packet(s, &p, 1);
    im->bundle_len = 0;
}

void net_bundle_unit_dead(NetSession *s, int slot)
{
    /* 0x004753e0: append a 2-byte type-0 entry (unit
     * slot in byte1) to the type-12 bundle buffer at
     * 0x502940; when the bundle would reach 0x100
     * bytes it is sent first and the buffer reset
     * (header byte 0xc, sequence byte).  Callers are
     * the hero/unit state 1 -> 2 transitions
     * (0x00443430 / 0x004435c0); the receiver marks
     * the slot state 2.  Ours flushes per poll as
     * well as at the cap. */
    NetImpl *im;
    if (!net_session_exists(s))
        return;
    im = impl(s);
    if (im->bundle_len + 2 >= 0x100)
        bundle_flush(s);
    im->bundle[im->bundle_len++] = 0; /* type 0 */
    im->bundle[im->bundle_len++] =
        (unsigned char)(slot & 0xff);
}

void net_leave_game(NetSession *s)
{
    /* 0x00476da0: roster clear (0x0046bb00), purge
     * byte 0x0d to the session, DestroyPlayer, Close,
     * host-go and net-game flags cleared; the
     * DirectPlay objects are kept (unlike the full
     * teardown 0x00476840).  Callers are the create
     * pages.  Ours: BYE, peer roster cleared, socket
     * kept for a later rejoin. */
    int i;
    if (!net_session_exists(s))
        return;
    if (s->connected) {
        Pkt p = new_packet(s, PKT_BYE, 0);
        transport_send(s, p.buf, p.len);
    }
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (i != s->local_index)
            s->roster[i].active = 0;
    s->connected = 0;
    s->peer_ready = 0;
    s->local_ready = 0;
    s->go = 0;
}

void net_clear_sessions(NetSession *s)
{
    /* 0x0049b250: free the enumerated provider/session
     * and player-name GlobalAlloc lists, counts zeroed.
     * Ours: drop the discovery results. */
    if (s)
        s->nsessions = 0;
}

void net_enum_sessions(NetSession *s)
{
    /* EnumSessions 0x00470850 (timeout 0x90) started
     * by 0x0049a850 (result count zeroed first).
     * Retail enumerates DirectPlay sessions on the
     * selected provider; ours broadcasts a discovery
     * query on the game port (plus the known peer
     * address) and hosts answer with PKT_SESSION.
     * Results collect asynchronously in s->sessions
     * as polls/receives run. */
    Pkt p;
    NetImpl *im;
    if (!s)
        return;
    net_clear_sessions(s);
    if (s->role == NET_ROLE_LOCAL)
        return;
    im = impl(s);
    p = new_packet(s, PKT_DISCOVER, 0);
    pk_i32(&p, s->level_id);
    pk_str(&p, s->name);
    if (im->sock != NET_SOCK_INVALID) {
        struct sockaddr_in bc;
        memset(&bc, 0, sizeof bc);
        bc.sin_family = AF_INET;
        bc.sin_port = htons(NET_DEFAULT_PORT);
        bc.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        transport_send_to(s, &bc, p.buf, p.len);
        if (im->have_peer)
            transport_send_to(s, &im->peer, p.buf, p.len);
    } else {
        transport_send(s, p.buf, p.len);
    }
}

void net_refresh_players(NetSession *s)
{
    /* 0x0049a6b0: free the cached player-name list,
     * then EnumPlayers again ("enum players failed"
     * on error).  Ours: the host re-sends the roster,
     * a guest asks for it. */
    Pkt p;
    if (!net_session_exists(s) || !s->connected)
        return;
    if (s->role == NET_ROLE_HOST) {
        send_roster(s);
        return;
    }
    p = new_packet(s, PKT_ROSTER_REQ, 1);
    send_packet(s, &p, 1);
}

NetProvider net_provider_from_name(const char *name)
{
    /* 0x0049a890 classifies the enumerated connection
     * providers by GUID, returning 1..4 (two arms also
     * fetch the player address via 0x0049afc0).
     * Ours classifies by provider name; the GUID-to-
     * kind mapping is inference. */
    if (!name)
        return NET_PROVIDER_NONE;
    if (strstr(name, "TCP") || strstr(name, "tcp"))
        return NET_PROVIDER_TCPIP;
    if (strstr(name, "IPX") || strstr(name, "ipx"))
        return NET_PROVIDER_IPX;
    if (strstr(name, "Modem") || strstr(name, "modem"))
        return NET_PROVIDER_MODEM;
    if (strstr(name, "Serial") || strstr(name, "serial"))
        return NET_PROVIDER_SERIAL;
    return NET_PROVIDER_NONE;
}

int net_switch_provider(NetSession *s, NetProvider kind)
{
    /* 0x0049b210: release the DirectPlay objects and
     * re-create on the selected provider if it has an
     * address.  Ours: close the session, store the
     * selection, drop stale discovery results.  Only
     * TCP/IP actually transports (named deviation). */
    if (!s || kind == NET_PROVIDER_NONE)
        return 0;
    net_close_session(s);
    s->provider = kind;
    net_clear_sessions(s);
    return 1;
}

void net_reset_enumeration(NetSession *s)
{
    /* 0x0049b3c0: full leave (0x00476840), free the
     * enumeration lists (0x0049b250) and player names,
     * CoInitialize, re-create DirectPlay, enumerate
     * connections.  Ours: leave, clear results,
     * provider back to TCP/IP.  The dead subset
     * without re-initialisation is 0x0049b490. */
    if (!s)
        return;
    net_leave_game(s);
    net_clear_sessions(s);
    s->provider = NET_PROVIDER_TCPIP;
}

int net_peer_address(NetSession *s, char *buf, size_t cap)
{
    /* 0x0049afc0: GetPlayerAddress blob for the local
     * player, fed back into EnumPlayers.  Ours: the
     * peer's ip:port, or "loopback" in-process. */
    NetImpl *im;
    if (!s || !buf || !cap)
        return 0;
    im = impl(s);
    if (im->sock == NET_SOCK_INVALID) {
        snprintf(buf, cap, "loopback");
        return im->loop_peer != NULL;
    }
    if (!im->have_peer) {
        buf[0] = 0;
        return 0;
    }
    {
        char ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &im->peer.sin_addr, ip,
                  sizeof ip);
        snprintf(buf, cap, "%s:%d", ip,
                 ntohs(im->peer.sin_port));
    }
    return 1;
}

int net_modem_address(const int settings[5], char *buf,
                      size_t cap)
{
    /* 0x0049aaf0 builds the DirectPlay compound
     * address from the modem page settings (comport,
     * baud, stop, parity, flow; phone-number and
     * serial-struct elements) and initialises the
     * connection.  No serial/modem device here
     * (batch 43 deviation): the address is formatted
     * and the launch recorded by the menu only. */
    if (!settings || !buf || !cap)
        return 0;
    snprintf(buf, cap,
             "COM%d baud-idx %d stop %d parity %d flow %d",
             settings[0] + 1, settings[1], settings[2],
             settings[3], settings[4]);
    return 1;
}

/* Spawn a netbaddie from a registry entry.  Host/local:
 * full AI (attack task).  Guest replica: no task, state
 * arrives from the host. */
static VmObject *spawn_baddie(Vm *vm, NetSession *s,
                              const NetBaddieType *bt,
                              const double pos[3], int net_id,
                              int replica)
{
    VmObject *o = vm_create_object(vm, bt->type_name, NULL, 0);
    int i;
    if (!o)
        return NULL;
    for (i = 0; i < 3; i++)
        o->pos[i] = pos[i];
    if (bt->weapon[0]) {
        o->armed_with = malloc(strlen(bt->weapon) + 1);
        if (o->armed_with)
            strcpy(o->armed_with, bt->weapon);
        o->armed_rate = bt->rate;
    }
    if (bt->secondary[0]) {
        o->secondary_armed_with =
            malloc(strlen(bt->secondary) + 1);
        if (o->secondary_armed_with)
            strcpy(o->secondary_armed_with, bt->secondary);
        o->secondary_rate = bt->secondary_rate;
        o->secondary_rounds = bt->secondary_rounds;
    }
    o->net_id = net_id;
    o->net_owner = 0;
    o->net_replica = replica;
    if (!replica) {
        /* Retail netbaddies hunt the players; attack with
         * no argument acquires the closest enemy. */
        vm_attach_task_text(vm, o, "attack end");
    }
    (void)s;
    return o;
}

static void send_spawn(NetSession *s, VmObject *o,
                       const NetBaddieType *bt)
{
    Pkt p = new_packet(s, PKT_SPAWN, 1);
    int i;
    pk_i32(&p, o->net_id);
    pk_str(&p, bt->type_name);
    pk_str(&p, bt->weapon);
    pk_i32(&p, bt->rate);
    pk_str(&p, bt->secondary);
    pk_i32(&p, bt->secondary_rate);
    pk_i32(&p, bt->secondary_rounds);
    for (i = 0; i < 3; i++)
        pk_f32(&p, o->pos[i]);
    send_packet(s, &p, 1);
    s->spawns_sent++;
}

static void send_roster(NetSession *s)
{
    Pkt p = new_packet(s, PKT_ROSTER, 1);
    int i;
    for (i = 0; i < NET_MAX_PLAYERS; i++) {
        pk_u8(&p, s->roster[i].active);
        if (s->roster[i].active) {
            pk_str(&p, s->roster[i].name);
            pk_i32(&p, s->roster[i].team);
            pk_i32(&p, s->roster[i].score);
            pk_i32(&p, s->roster[i].deaths);
        }
    }
    pk_i32(&p, s->game_time_limit_cs);
    send_packet(s, &p, 1);
}

/* ------------------------------------------------------------------ */
/* Fire / damage hooks (chained over sound presentation) */

static void net_fire_hook(Vm *vm, VmObject *shooter,
                          VmObject *target, int secondary,
                          void *ctx)
{
    NetSession *s = ctx;
    NetImpl *im = impl(s);
    if (im->prev_fire)
        im->prev_fire(vm, shooter, target, secondary,
                      im->prev_fire_ctx);
    if (s->role == NET_ROLE_LOCAL || !s->connected)
        return;
    /* Only locally-owned shooters broadcast: the local
     * hero and host-owned netbaddies.  Replica fire is
     * already the echo of a peer shot. */
    if (shooter->net_replica)
        return;
    if (shooter != find_hero_index(vm, s->local_index) &&
        !(s->role == NET_ROLE_HOST && shooter->net_id))
        return;
    {
        Pkt p = new_packet(s, PKT_SHOT, 0);
        const char *weapon = secondary
            ? shooter->secondary_armed_with
            : shooter->armed_with;
        int i;
        pk_i32(&p, shooter->net_id);
        pk_i32(&p, s->local_index);
        pk_str(&p, weapon ? weapon : "");
        pk_u8(&p, secondary);
        for (i = 0; i < 3; i++)
            pk_f32(&p, shooter->pos[i]);
        for (i = 0; i < 3; i++)
            pk_f32(&p, shooter->forward[i]);
        send_packet(s, &p, 0);
        s->shots_sent++;
    }
}

static int net_damage_hook(Vm *vm, VmObject *victim,
                           VmObject *shooter, double damage,
                           void *ctx)
{
    NetSession *s = ctx;
    Pkt p;
    (void)vm;
    if (s->role == NET_ROLE_LOCAL || !s->connected)
        return 0;
    /* Remember who last hurt the local hero for the
     * died packet's killer field (0x004751b0). */
    if (victim->hero == s->local_index + 1 && shooter &&
        shooter->hero)
        impl(s)->last_attacker = shooter->hero - 1;
    if (!victim->net_replica)
        return 0;
    /* Claim to the owner: host for netbaddies, the peer
     * for their hero ghost. */
    p = new_packet(s, PKT_DAMAGE, 1);
    pk_i32(&p, victim->net_id);
    pk_i32(&p, victim->hero ? victim->hero - 1 : -1);
    pk_f32(&p, damage);
    send_packet(s, &p, 1);
    s->damage_claims_sent++;
    return 1;
}

void net_attach(Vm *vm, NetSession *s)
{
    NetImpl *im = impl(s);
    vm->net = s;
    im->prev_fire = vm->fire;
    im->prev_fire_ctx = vm->fire_ctx;
    vm->fire = net_fire_hook;
    vm->fire_ctx = s;
    vm->damage_hook = net_damage_hook;
    vm->damage_ctx = s;
    vm->local_hero = find_hero_index(vm, s->local_index);
    if (s->role != NET_ROLE_LOCAL)
        vm->multiplayer = 1; /* retail DAT_0054bd70 */
}

void net_detach(Vm *vm, NetSession *s)
{
    NetImpl *im = impl(s);
    if (vm->net == s)
        vm->net = NULL;
    if (vm->fire == net_fire_hook) {
        vm->fire = im->prev_fire;
        vm->fire_ctx = im->prev_fire_ctx;
    }
    if (vm->damage_hook == net_damage_hook) {
        vm->damage_hook = NULL;
        vm->damage_ctx = NULL;
    }
    vm->local_hero = NULL;
}

/* ------------------------------------------------------------------ */
/* Receive dispatch (retail shape: 0x00471c30) */

static void apply_ghost_state(Vm *vm, NetSession *s, Pkt *p)
{
    int index = rd_i32(p);
    char type_name[48];
    double pos[3], forward[3], up[3], vel[3], hp;
    VmObject *o;
    int i;
    rd_str(p, type_name, sizeof type_name);
    for (i = 0; i < 3; i++) pos[i] = rd_f32(p);
    for (i = 0; i < 3; i++) forward[i] = rd_f32(p);
    for (i = 0; i < 3; i++) up[i] = rd_f32(p);
    for (i = 0; i < 3; i++) vel[i] = rd_f32(p);
    hp = rd_f32(p);
    if (!p->ok || index == s->local_index)
        return;
    o = find_hero_index(vm, index);
    if (!o && type_name[0]) {
        o = vm_create_object(vm, type_name, NULL, 0);
        if (o) {
            o->hero = index + 1;
            if (index == 0 && !vm->hero)
                vm->hero = o;
        }
    }
    if (!o)
        return;
    o->net_owner = index;
    o->net_replica = 1;
    if (index >= 0 && index < NET_MAX_PLAYERS)
        s->roster[index].ghost_seen = 1;
    for (i = 0; i < 3; i++) {
        o->pos[i] = pos[i];
        o->forward[i] = forward[i];
        o->up[i] = up[i];
        o->vel[i] = vel[i];
    }
    o->has_forward = 1;
    if (hp < o->hitpoints || !o->destroyed)
        o->hitpoints = hp;
    if (hp < 0 && !o->destroyed)
        vm_destroy_object(vm, o);
}

static void dispatch(Vm *vm, NetSession *s, Pkt *p)
{
    int type = p->buf[5];
    int reliable = p->buf[6] & NET_FLAG_RELIABLE;
    unsigned seq;
    memcpy(&seq, p->buf + 8, 4);
    if (reliable) {
        send_ack(s, seq);
        if (seen_before(s, seq))
            return;
    }
    switch (type) {
    case PKT_HELLO: {
        char name[NET_NAME_MAX];
        long level = rd_i32(p);
        rd_str(p, name, sizeof name);
        if (s->role != NET_ROLE_HOST)
            break;
        if (level != s->level_id) {
            snprintf(s->error, sizeof s->error,
                     "peer level %ld != host level %d",
                     level, s->level_id);
            break;
        }
        if (!s->joinable && !s->roster[1].active) {
            /* SetSessionDesc join flag clear
             * (0x004705e0, e.g. countdown expiry). */
            snprintf(s->error, sizeof s->error,
                     "session not joinable");
            break;
        }
        s->roster[1].active = 1;
        copy_name(s->roster[1].name, NET_NAME_MAX, name);
        s->connected = 1;
        {
            Pkt w = new_packet(s, PKT_WELCOME, 1);
            pk_i32(&w, s->level_id);
            pk_str(&w, s->name);
            pk_i32(&w, s->game_time_limit_cs);
            send_packet(s, &w, 1);
        }
        send_roster(s);
        break;
    }
    case PKT_WELCOME: {
        char name[NET_NAME_MAX];
        (void)rd_i32(p);
        rd_str(p, name, sizeof name);
        s->game_time_limit_cs = rd_i32(p);
        s->roster[0].active = 1;
        copy_name(s->roster[0].name, NET_NAME_MAX, name);
        s->connected = 1;
        break;
    }
    case PKT_READY:
        s->peer_ready = 1;
        break;
    case PKT_GO:
        s->go = 1;
        s->game_time_limit_cs = rd_i32(p);
        break;
    case PKT_INPUT: {
        int index = rd_i32(p);
        double ax = rd_f32(p), ay = rd_f32(p);
        long buttons = rd_i32(p);
        if (index >= 0 && index < 2 &&
            index != s->local_index) {
            vm->input[index].axis_x = ax;
            vm->input[index].axis_y = ay;
            /* Fire buttons stripped: shots arrive as
             * PKT_SHOT, as in retail (type 5). */
            vm->input[index].buttons = (unsigned)buttons &
                ~(VM_BTN_FIRE | VM_BTN_SECONDARY);
        }
        break;
    }
    case PKT_STATE:
        apply_ghost_state(vm, s, p);
        break;
    case PKT_SHOT: {
        long net_id = rd_i32(p);
        long index = rd_i32(p);
        char weapon[48];
        int secondary, i;
        double pos[3], dir[3];
        VmObject *shooter;
        rd_str(p, weapon, sizeof weapon);
        secondary = rd_u8(p);
        for (i = 0; i < 3; i++) pos[i] = rd_f32(p);
        for (i = 0; i < 3; i++) dir[i] = rd_f32(p);
        if (!p->ok)
            break;
        shooter = net_id ? find_net_id(vm, (int)net_id)
                         : find_hero_index(vm, (int)index);
        if (shooter && weapon[0]) {
            VmProjectile *pr;
            vm_spawn_projectile_weapon(vm, shooter, weapon,
                                       pos, dir, NULL);
            /* Replica shot: effects only, damage is
             * claimed by the shooter's simulation. */
            for (pr = vm->projectiles;
                 pr < vm->projectiles + VM_PROJECTILE_POOL;
                 pr++)
                if (pr->active && pr->shooter == shooter &&
                    !pr->net_visual) {
                    pr->net_visual = 1;
                    pr->secondary = secondary;
                    break;
                }
            s->shots_received++;
        }
        break;
    }
    case PKT_SPAWN: {
        NetBaddieType bt;
        double pos[3];
        int i;
        long net_id = rd_i32(p);
        memset(&bt, 0, sizeof bt);
        rd_str(p, bt.type_name, sizeof bt.type_name);
        rd_str(p, bt.weapon, sizeof bt.weapon);
        bt.rate = (int)rd_i32(p);
        rd_str(p, bt.secondary, sizeof bt.secondary);
        bt.secondary_rate = (int)rd_i32(p);
        bt.secondary_rounds = (int)rd_i32(p);
        for (i = 0; i < 3; i++) pos[i] = rd_f32(p);
        if (p->ok) {
            /* Retail dostartnetbaddie 0x00474ba0 /
             * newbaddie 0x00475b60 (batch 40): spawning
             * into an occupied slot deletes the existing
             * body first (0x004829f0). */
            VmObject *old = find_net_id(vm, (int)net_id);
            if (old && !old->destroyed)
                vm_destroy_object(vm, old);
            spawn_baddie(vm, s, &bt, pos, (int)net_id, 1);
            s->spawns_received++;
        }
        break;
    }
    case PKT_BADDIE_STATE: {
        long net_id = rd_i32(p);
        double pos[3], forward[3], hp;
        int destroyed, i;
        VmObject *o;
        for (i = 0; i < 3; i++) pos[i] = rd_f32(p);
        for (i = 0; i < 3; i++) forward[i] = rd_f32(p);
        hp = rd_f32(p);
        destroyed = rd_u8(p);
        o = find_net_id(vm, (int)net_id);
        if (o && p->ok) {
            for (i = 0; i < 3; i++) {
                o->pos[i] = pos[i];
                o->forward[i] = forward[i];
            }
            o->has_forward = 1;
            o->hitpoints = hp;
            if (destroyed && !o->destroyed)
                vm_destroy_object(vm, o);
        }
        break;
    }
    case PKT_DAMAGE: {
        long net_id = rd_i32(p);
        long hero_index = rd_i32(p);
        double damage = rd_f32(p);
        VmObject *o = net_id ? find_net_id(vm, (int)net_id)
            : find_hero_index(vm, (int)hero_index);
        if (o && !o->destroyed && p->ok) {
            vm_damage_object(vm, o, damage);
            s->damage_claims_applied++;
            /* Deaths/score count via the died packet
             * (0x004751b0), sent by the victim's owner
             * from net_poll. */
        }
        break;
    }
    case PKT_CHAT: {
        char who[NET_NAME_MAX], text[NET_CHAT_MAX + 1];
        rd_str(p, who, sizeof who);
        rd_str(p, text, sizeof text);
        if (p->ok) {
            chat_add(s, who, text);
            s->chats_received++;
        }
        break;
    }
    case PKT_ACK: {
        unsigned ack;
        Pending **link = &impl(s)->pending;
        rd_bytes(p, &ack, 4);
        while (*link) {
            if ((*link)->seq == ack) {
                Pending *dead = *link;
                *link = dead->next;
                free(dead);
                break;
            }
            link = &(*link)->next;
        }
        break;
    }
    case PKT_ROSTER: {
        int i;
        for (i = 0; i < NET_MAX_PLAYERS; i++) {
            int active = rd_u8(p);
            s->roster[i].active = active;
            if (active) {
                rd_str(p, s->roster[i].name, NET_NAME_MAX);
                s->roster[i].team = (int)rd_i32(p);
                s->roster[i].score = (int)rd_i32(p);
                s->roster[i].deaths = (int)rd_i32(p);
            }
        }
        s->game_time_limit_cs = rd_i32(p);
        break;
    }
    case PKT_SCORE_REQ: {
        int subtype = rd_u8(p);
        if (!p->ok)
            break;
        if (subtype == 6)
            s->game_elapsed_cs = 0;
        send_score_report(s);
        break;
    }
    case PKT_SCORE: {
        long index = rd_i32(p);
        long score = rd_i32(p);
        long deaths = rd_i32(p);
        if (p->ok && index >= 0 && index < NET_MAX_PLAYERS) {
            s->roster[index].active = 1;
            s->roster[index].score = (int)score;
            s->roster[index].deaths = (int)deaths;
            s->scores_received++;
        }
        break;
    }
    case PKT_DESTROYED: {
        /* Retail type 11 (0x004750a0 send, dispatch
         * case 0xb): object index in the pool array.
         * Ours: creation id + net_id + hero fallback. */
        long obj_id = rd_i32(p);
        long net_id = rd_i32(p);
        long hero = rd_i32(p);
        VmObject *o = NULL, *it;
        if (!p->ok)
            break;
        if (net_id)
            o = find_net_id(vm, (int)net_id);
        if (!o && hero)
            o = find_hero_index(vm, (int)hero - 1);
        if (!o)
            for (it = vm->objects; it; it = it->next)
                if (it->id == obj_id) {
                    o = it;
                    break;
                }
        if (o && !o->destroyed) {
            o->net_destroy_sent = 1;
            vm_destroy_object(vm, o);
            s->destroyed_received++;
        }
        break;
    }
    case PKT_BYE: {
        /* Retail system dispatch 0x004718d0: destroy-
         * player deactivates the roster entry and
         * clears the ghost hitpoints; the DPSYS_HOST
         * (0x101) arm promotes the survivor to host.
         * Session-lost is fatal in retail; ours records
         * it and keeps running (named deviation). */
        int peer = 1 - s->local_index;
        VmObject *ghost = find_hero_index(vm, peer);
        s->connected = 0;
        s->peer_ready = 0;
        s->session_lost = 1;
        if (peer >= 0 && peer < NET_MAX_PLAYERS)
            s->roster[peer].active = 0;
        if (ghost && ghost->net_replica &&
            !ghost->destroyed) {
            ghost->hitpoints = -1;
            ghost->net_destroy_sent = 1;
            vm_destroy_object(vm, ghost);
        }
        if (s->role == NET_ROLE_GUEST) {
            s->role = NET_ROLE_HOST;
            s->promoted = 1;
            s->go = 1;
            snprintf(s->error, sizeof s->error,
                     "host left; promoted to host");
        } else {
            snprintf(s->error, sizeof s->error,
                     "peer left");
        }
        break;
    }
    case PKT_DIED: {
        /* Retail type 8: victim/killer 5-bit fields;
         * killer score++, victim ghost hp = -1. */
        long victim = rd_i32(p);
        long killer = rd_i32(p);
        VmObject *ghost;
        if (!p->ok)
            break;
        apply_died(s, (int)victim, (int)killer);
        s->died_received++;
        ghost = find_hero_index(vm, (int)victim);
        if (ghost && ghost->net_replica &&
            !ghost->destroyed) {
            ghost->hitpoints = -1;
            ghost->net_destroy_sent = 1;
            vm_destroy_object(vm, ghost);
        }
        break;
    }
    case PKT_BUNDLE: {
        /* Retail type 12 bundle: sub-entries by low
         * nibble; type 0 is the 2-byte unit-dead entry
         * (0x004753e0), slot state 1 -> 2. */
        while (p->pos + 2 <= p->len) {
            int kind = rd_u8(p);
            int slot = rd_u8(p);
            VmObject *o;
            if (kind != 0)
                break;
            o = find_hero_index(vm, slot);
            if (o && o->net_replica && !o->destroyed) {
                o->net_destroy_sent = 1;
                vm_destroy_object(vm, o);
            }
        }
        break;
    }
    case PKT_KEEPALIVE:
        s->keepalives_received++;
        break;
    case PKT_DISCOVER: {
        /* EnumSessions query: only a host answers. */
        Pkt r;
        (void)rd_i32(p);
        if (s->role != NET_ROLE_HOST)
            break;
        r = new_packet(s, PKT_SESSION, 0);
        pk_str(&r, s->name);
        pk_i32(&r, s->level_id);
        pk_i32(&r, net_player_count(s));
        pk_u8(&r, s->joinable);
        pk_i32(&r, net_local_port(s));
        if (impl(s)->sock != NET_SOCK_INVALID &&
            impl(s)->have_last_from)
            transport_send_to(s, &impl(s)->last_from,
                              r.buf, r.len);
        else
            transport_send(s, r.buf, r.len);
        break;
    }
    case PKT_SESSION: {
        char name[NET_NAME_MAX], addr[48];
        long level, players, port;
        int joinable, i;
        rd_str(p, name, sizeof name);
        level = rd_i32(p);
        players = rd_i32(p);
        joinable = rd_u8(p);
        port = rd_i32(p);
        if (!p->ok)
            break;
        if (impl(s)->sock != NET_SOCK_INVALID &&
            impl(s)->have_last_from) {
            char ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET,
                      &impl(s)->last_from.sin_addr, ip,
                      sizeof ip);
            snprintf(addr, sizeof addr, "%s:%ld", ip,
                     port > 0 ? port
                              : ntohs(impl(s)->last_from
                                          .sin_port));
        } else {
            snprintf(addr, sizeof addr, "loopback");
        }
        for (i = 0; i < s->nsessions; i++)
            if (strcmp(s->sessions[i].name, name) == 0 &&
                strcmp(s->sessions[i].address, addr) == 0)
                break;
        if (i == s->nsessions &&
            s->nsessions < NET_MAX_SESSIONS)
            s->nsessions++;
        if (i < NET_MAX_SESSIONS) {
            copy_name(s->sessions[i].name, NET_NAME_MAX,
                      name);
            copy_name(s->sessions[i].address,
                      sizeof s->sessions[i].address, addr);
            s->sessions[i].level_id = (int)level;
            s->sessions[i].players = (int)players;
            s->sessions[i].joinable = joinable;
        }
        break;
    }
    case PKT_ROSTER_REQ:
        if (s->role == NET_ROLE_HOST)
            send_roster(s);
        break;
    default:
        break;
    }
}

static void receive_all(Vm *vm, NetSession *s)
{
    /* Retail receive pump 0x00471590: flush the bundle,
     * then Receive at most 0x32 (50) messages, system
     * messages to 0x004718d0, game messages to the
     * 0x00471c30 dispatch.  Ours is unbundled (named
     * deviation) but keeps the 50-message drain cap. */
    NetImpl *im = impl(s);
    int drained = 0;
    if (im->sock != NET_SOCK_INVALID) {
        for (; drained < 50; drained++) {
            Pkt p;
            struct sockaddr_in from;
#ifdef _WIN32
            int flen = sizeof from;
#else
            socklen_t flen = sizeof from;
#endif
            int n = recvfrom(im->sock, (char *)p.buf,
                             sizeof p.buf, 0,
                             (struct sockaddr *)&from,
                             &flen);
            if (n < 16)
                break;
            im->last_from = from;
            im->have_last_from = 1;
            /* The host learns its peer from HELLO only,
             * so discovery queries cannot hijack it. */
            if (p.buf[5] == PKT_HELLO &&
                s->role == NET_ROLE_HOST) {
                im->peer = from;
                im->have_peer = 1;
            }
            p.len = (int)n;
            p.pos = 16;
            p.ok = memcmp(p.buf, "INC1", 4) == 0 &&
                   p.buf[4] == NET_PROTO_VERSION;
            if (p.ok) {
                s->packets_received++;
                dispatch(vm, s, &p);
            }
        }
    } else {
        while (im->inbox_head && drained < 50) {
            drained++;
            Inbox *node = im->inbox_head;
            Pkt p;
            im->inbox_head = node->next;
            if (!im->inbox_head)
                im->inbox_tail = NULL;
            memset(&p, 0, sizeof p);
            memcpy(p.buf, node->data, (size_t)node->len);
            p.len = node->len;
            p.pos = 16;
            p.ok = memcmp(p.buf, "INC1", 4) == 0 &&
                   p.buf[4] == NET_PROTO_VERSION;
            free(node);
            if (p.ok) {
                s->packets_received++;
                dispatch(vm, s, &p);
            }
        }
    }
}

int net_pump_throttled(Vm *vm, NetSession *s)
{
    /* 0x00471450: during loads, pump receive at most
     * once per 0.7 s (float constants 0.7 / 0.0 at
     * 0x004ad0d0/0x004ad0d4, rdtsc-calibrated in
     * retail; frame-counted here, 21 frames at 30 fps).
     * The identical check without the pump,
     * 0x004701c0, is dead (no callers). */
    NetImpl *im;
    if (!net_session_exists(s))
        return 0;
    im = impl(s);
    if (im->frame - im->last_pump_frame < 21 &&
        im->last_pump_frame != 0)
        return 0;
    im->last_pump_frame = im->frame ? im->frame : 1;
    receive_all(vm, s);
    return 1;
}

void net_poll(Vm *vm, NetSession *s)
{
    NetImpl *im;
    VmObject *hero;
    if (!s || s->role == NET_ROLE_LOCAL)
        return;
    im = impl(s);
    im->frame++;
    /* HUD standings (batch 20, counters 0x004179f0):
     * mirror the roster into presentation state. */
    {
        int i, n = 0;
        for (i = 0; i < NET_MAX_PLAYERS && n < 32; i++) {
            if (!s->roster[i].active)
                continue;
            snprintf(vm->present.standings_name[n],
                     sizeof vm->present.standings_name[n],
                     "%s", s->roster[i].name);
            vm->present.standings_score[n] =
                s->roster[i].score;
            n++;
        }
        vm->present.nstandings = n;
    }
    if (s->go)
        s->game_elapsed_cs += 100 / 30;
    receive_all(vm, s);
    /* Guest handshake: HELLO until WELCOME. */
    if (s->role == NET_ROLE_GUEST && !s->connected &&
        (im->frame % 15 == 1 || !im->hello_sent)) {
        Pkt p = new_packet(s, PKT_HELLO, 1);
        pk_i32(&p, s->level_id);
        pk_str(&p, s->name);
        send_packet(s, &p, 1);
        im->hello_sent = 1;
    }
    /* Reliable resend every 15 frames (0.5 s). */
    {
        Pending *node;
        for (node = im->pending; node; node = node->next)
            if (im->frame - node->last_sent_frame >= 15) {
                transport_send(s, node->data, node->len);
                node->last_sent_frame = im->frame;
            }
    }
    if (!s->connected)
        return;
    /* Local input + hero ghost state, every frame. */
    {
        Pkt p = new_packet(s, PKT_INPUT, 0);
        pk_i32(&p, s->local_index);
        pk_f32(&p, vm->input[s->local_index].axis_x);
        pk_f32(&p, vm->input[s->local_index].axis_y);
        pk_i32(&p, (long)vm->input[s->local_index].buttons);
        send_packet(s, &p, 0);
    }
    hero = find_hero_index(vm, s->local_index);
    if (hero) {
        Pkt p = new_packet(s, PKT_STATE, 0);
        int i;
        pk_i32(&p, s->local_index);
        pk_str(&p, hero->type_name ? hero->type_name : "");
        for (i = 0; i < 3; i++) pk_f32(&p, hero->pos[i]);
        for (i = 0; i < 3; i++) pk_f32(&p, hero->forward[i]);
        for (i = 0; i < 3; i++) pk_f32(&p, hero->up[i]);
        for (i = 0; i < 3; i++) pk_f32(&p, hero->vel[i]);
        pk_f32(&p, hero->hitpoints);
        send_packet(s, &p, 0);
        hero->net_owner = s->local_index;
        hero->net_replica = 0;
    }
    /* Host: authoritative netbaddie state every 3 frames. */
    if (s->role == NET_ROLE_HOST && im->frame % 3 == 0) {
        VmObject *o;
        for (o = vm->objects; o; o = o->next) {
            Pkt p;
            int i;
            if (!o->net_id || o->net_replica)
                continue;
            p = new_packet(s, PKT_BADDIE_STATE, 0);
            pk_i32(&p, o->net_id);
            for (i = 0; i < 3; i++) pk_f32(&p, o->pos[i]);
            for (i = 0; i < 3; i++)
                pk_f32(&p, o->forward[i]);
            pk_f32(&p, o->hitpoints);
            pk_u8(&p, o->destroyed);
            send_packet(s, &p, 0);
        }
    }
    /* Object-destroyed sync (retail type 11, send
     * 0x004750a0 from projectile collision): any
     * locally-owned object destroyed since the last
     * poll is announced once.  Replicas are skipped —
     * their owner announces. */
    {
        VmObject *o;
        for (o = vm->objects; o; o = o->next) {
            Pkt p;
            if (!o->destroyed || o->net_replica ||
                o->net_destroy_sent)
                continue;
            o->net_destroy_sent = 1;
            p = new_packet(s, PKT_DESTROYED, 1);
            pk_i32(&p, o->id);
            pk_i32(&p, o->net_id);
            pk_i32(&p, o->hero);
            send_packet(s, &p, 1);
            s->destroyed_sent++;
        }
    }
    /* Hero death: died packet (0x004751b0, killer from
     * the damage hook) + bundle unit-dead entry
     * (0x004753e0, state 1 -> 2). */
    hero = find_hero_index(vm, s->local_index);
    /* Respawn expiry this frame (timer decrements in
     * vm_step_frame after poll): roster clear
     * 0x004713d0 runs before the hero re-init. */
    if (vm->multiplayer && vm->respawn_active &&
        vm->respawn_timer <= 1 && vm->lives != 0)
        net_respawn_roster_clear(vm, s);
    if (hero && hero->destroyed && !im->hero_dead_sent) {
        im->hero_dead_sent = 1;
        net_send_died(s, s->local_index, im->last_attacker);
        net_bundle_unit_dead(s, s->local_index);
    } else if (hero && !hero->destroyed) {
        im->hero_dead_sent = 0;
    }
    bundle_flush(s);
    /* Keepalive + stats (0x00476360): retail sends a
     * type-14 packet about once a second (rdtsc gate),
     * samples packets/bytes-per-second counters, and
     * clears the roster stale field.  Its only retail
     * call site is the net-debug overlay arm of
     * 0x004213a0; ours runs it whenever connected
     * (named deviation).  Frame-counted: 30 frames. */
    if (im->frame - im->last_keepalive_frame >= 30) {
        Pkt p = new_packet(s, PKT_KEEPALIVE, 0);
        int i;
        long frames = im->frame - im->last_keepalive_frame;
        pk_i32(&p, (long)im->frame);
        send_packet(s, &p, 0);
        s->keepalives_sent++;
        if (frames > 0) {
            s->packets_per_sec =
                (s->packets_sent - im->stat_packets) *
                30 / frames;
            s->bytes_per_sec =
                (im->bytes_sent - im->stat_bytes) *
                30 / frames;
        }
        im->stat_packets = s->packets_sent;
        im->stat_bytes = im->bytes_sent;
        im->last_keepalive_frame = im->frame;
        for (i = 0; i < NET_MAX_PLAYERS; i++)
            s->roster[i].ghost_seen = 0;
    }
    if (!vm->local_hero)
        vm->local_hero = find_hero_index(vm, s->local_index);
}

/* ------------------------------------------------------------------ */
/* Net keywords (dispatch tail in mdl_vm.c) */

static NetSession *ensure_local_session(Vm *vm)
{
    if (!vm->net) {
        NetSession *s = session_new(NET_ROLE_LOCAL, "solo", 0);
        if (s)
            net_attach(vm, s);
    }
    return vm->net;
}

static const char *cmd_arg_text(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].text)
        return cmd->args[i].text;
    return NULL;
}

static int register_baddie_type(Vm *vm, NetSession *s,
                                const AscCommand *cmd)
{
    NetImpl *im = impl(s);
    NetBaddieType *bt;
    int i, ai = 0;
    for (i = 0; i < im->nregistered; i++)
        if (im->registered[i] == cmd)
            return 1; /* retail registers at compile once */
    if (im->nregistered < 512)
        im->registered[im->nregistered++] = cmd;
    if (s->nbaddie_types >= NET_MAX_BADDIE_TYPES)
        return 1; /* retail warns "no many net baddie types" */
    bt = &s->baddie_types[s->nbaddie_types];
    memset(bt, 0, sizeof *bt);
    bt->rate = 10;            /* retail defaults */
    bt->secondary_rate = 20;
    bt->secondary_rounds = 2;
    if (cmd_arg_text(cmd, ai))
        copy_name(bt->type_name, sizeof bt->type_name,
                  cmd_arg_text(cmd, ai));
    ai++;
    /* [weapon S [rate N]] [secondary S [rate N [rounds N]]] */
    while (ai < cmd->nargs) {
        const char *word = cmd_arg_text(cmd, ai);
        if (word && strcmp(word, "weapon") == 0) {
            ai++;
            if (cmd_arg_text(cmd, ai))
                copy_name(bt->weapon, sizeof bt->weapon,
                          cmd_arg_text(cmd, ai));
            ai++;
        } else if (word && strcmp(word, "secondary") == 0) {
            ai++;
            if (cmd_arg_text(cmd, ai))
                copy_name(bt->secondary,
                          sizeof bt->secondary,
                          cmd_arg_text(cmd, ai));
            ai++;
            /* following rate/rounds belong to secondary */
            while (ai < cmd->nargs) {
                const char *w2 = cmd_arg_text(cmd, ai);
                if (w2 && strcmp(w2, "rate") == 0 &&
                    ai + 1 < cmd->nargs) {
                    bt->secondary_rate =
                        (int)cmd->args[ai + 1].num;
                    ai += 2;
                } else if (w2 && strcmp(w2, "rounds") == 0 &&
                           ai + 1 < cmd->nargs) {
                    bt->secondary_rounds =
                        (int)cmd->args[ai + 1].num;
                    ai += 2;
                } else
                    break;
            }
        } else if (word && strcmp(word, "rate") == 0 &&
                   ai + 1 < cmd->nargs) {
            bt->rate = (int)cmd->args[ai + 1].num;
            ai += 2;
        } else if (word && strcmp(word, "rounds") == 0 &&
                   ai + 1 < cmd->nargs) {
            bt->secondary_rounds = (int)cmd->args[ai + 1].num;
            ai += 2;
        } else {
            ai++;
        }
    }
    s->nbaddie_types++;
    (void)vm;
    return 1;
}

static int start_net_baddie(Vm *vm, NetSession *s,
                            const AscCommand *cmd)
{
    int type_index = -1;
    int power = -1;
    int at_gen = 0, at_rand = 0;
    int i;
    double pos[3] = {0, 0, 0};
    const NetBaddieType *bt;
    VmObject *o;
    for (i = 0; i < cmd->nargs; i++) {
        const char *word = cmd_arg_text(cmd, i);
        if (!word)
            continue;
        if (strcmp(word, "type") == 0 && i + 1 < cmd->nargs)
            type_index = (int)cmd->args[i + 1].num;
        else if (strcmp(word, "power") == 0 &&
                 i + 1 < cmd->nargs)
            power = (int)cmd->args[i + 1].num;
        else if (strcmp(word, "generation") == 0)
            at_gen = 1;
        else if (strcmp(word, "rand") == 0 ||
                 strcmp(word, "RAND") == 0)
            at_rand = 1;
    }
    if (s->role == NET_ROLE_GUEST)
        return 1; /* host spawns + broadcasts (retail:
                     guest power form not compiled) */
    if (type_index < 0) {
        /* Power form: retail picks by power budget on the
         * owning side; the exact table walk is unread.
         * Inference: index = power clamped into the
         * registry, 99 = strongest (last) entry. */
        if (s->nbaddie_types == 0)
            return 1;
        type_index = power >= 99 ? s->nbaddie_types - 1
                                 : power;
        if (type_index < 0)
            type_index = 0;
        if (type_index >= s->nbaddie_types)
            type_index = s->nbaddie_types - 1;
    }
    if (type_index >= s->nbaddie_types)
        return 1;
    bt = &s->baddie_types[type_index];
    if (at_gen && vm->ngen_points > 0) {
        int idx;
        if (at_rand) {
            vm->rand_state =
                (long)((unsigned)vm->rand_state * 1103515245u +
                           12345u);
            idx = (int)((vm->rand_state >> 16) %
                        vm->ngen_points);
            if (idx < 0)
                idx = -idx;
        } else {
            idx = vm->gen_point_next;
            vm->gen_point_next =
                (vm->gen_point_next + 1) % vm->ngen_points;
        }
        pos[0] = vm->gen_points[idx][0];
        pos[1] = vm->gen_points[idx][1];
        pos[2] = vm->gen_points[idx][2];
    } else if (vm->hero) {
        pos[0] = vm->hero->pos[0] + 8000;
        pos[1] = vm->hero->pos[1];
        pos[2] = vm->hero->pos[2];
    }
    o = spawn_baddie(vm, s, bt, pos,
                     impl(s)->next_net_id++, 0);
    if (o && s->role == NET_ROLE_HOST && s->connected)
        send_spawn(s, o, bt);
    return 1;
}

int vm_net_command(Vm *vm, const AscCommand *cmd,
                   VmObject *object)
{
    NetSession *s;
    (void)object;
    if (strcmp(cmd->keyword, "netbaddietype") == 0) {
        s = ensure_local_session(vm);
        return s ? register_baddie_type(vm, s, cmd) : 1;
    }
    if (strcmp(cmd->keyword, "startnetbaddie") == 0) {
        s = ensure_local_session(vm);
        return s ? start_net_baddie(vm, s, cmd) : 1;
    }
    if (strcmp(cmd->keyword, "netready") == 0) {
        s = vm->net;
        if (!s || s->role == NET_ROLE_LOCAL)
            return 1; /* retail: not compiled outside net */
        if (!s->local_ready) {
            Pkt p = new_packet(s, PKT_READY, 1);
            s->local_ready = 1;
            send_packet(s, &p, 1);
        }
        return (s->connected && s->peer_ready) ? 1 : 0;
    }
    if (strcmp(cmd->keyword, "nethostgo") == 0) {
        s = vm->net;
        if (!s || s->role == NET_ROLE_LOCAL)
            return 1;
        if (s->role == NET_ROLE_HOST) {
            if (!s->go && s->connected && s->peer_ready) {
                Pkt p = new_packet(s, PKT_GO, 1);
                pk_i32(&p, s->game_time_limit_cs);
                send_packet(s, &p, 1);
                s->go = 1;
            }
            return s->go ? 1 : 0;
        }
        return s->go ? 1 : 0;
    }
    return -1;
}
