# Network (batch 16)

Clean-room multiplayer over UDP (loopback by default, LAN
address optional), modelled on the retail DirectPlay
design read from evidence. **Not wire-compatible with
retail** — named deviation; retail used DirectPlay
sessions (`DPlayCreate` cluster `0x00470320`–`0x00476840`,
anchors `0x0049aa20`/`0x0049b100`/`0x0049afc0`).

## Retail model (evidence: `docs/ghidra-evidence/network.c`)

- **Keywords.** `netbaddietype` (`0x004810c0`) is a
  compile-time registry, cap 32, 12-byte entries
  `{type, weapon, rate (default 10), secondary,
  secondary rate (default 20), rounds (default 2)}`.
  `netready` (`0x00489100`) and `nethostgo`
  (`0x004891c0`) are compiled only in a net game
  (`DAT_004d59b4`); `netready` blocks until the peer
  check `0x00475860` passes, `nethostgo` blocks until the
  host-go flag `DAT_004d5884` and calls `0x004762a0`
  each frame. `startnetbaddie` (`0x0048a0d0`) takes
  `type N` or `power N [at at generation point [rand]]`.
  Compile gate: the instruction is emitted only when
  mode bit 1 is clear **or** for the power form — in
  teamplay, type (baddie) spawns are compiled out and
  only power-up spawns remain; defence (bit 0) keeps
  escalating alien waves. Registry indices 0-19 are
  player craft, 20-31 alien baddies (active in defence
  files, commented out in bodycount/teamplay).
- **Receive dispatch** `0x00471c30`, message type =
  low nibble: 0 object state, 2 hero "ghost" state
  (20 B: position, quantised orientation bytes, hp in
  the high nibble, player index; velocity derived from
  position delta), 3 ghost-info request, 4 ghost info /
  roster (13 B), 5 shot (27 B, spawns a local
  projectile), 6 netbaddie spawn, 7 world-state request
  (host answers), 8 died/score, 9 world state (1440 B:
  object alive bitmask + 32 roster entries + timer),
  11 object destroyed, 12 bundle, 13 respawn/reset,
  14 ping/join subtypes (join carries name, craft, build
  version check), 15 chat text.
- **Senders.** Ghost state `0x004735d0`, shot
  `0x00473df0` (origin + direction + packed
  shooter/target/weapon), chat `0x00474060` (cap 34
  chars), world state `0x004742d0`, died `0x004751b0`,
  ghost info `0x00475570`, world-state request
  `0x00474ef0`. Messages bundle into type-12 blocks.
- **Roster** 32 entries × `0x4c` (name, team byte,
  score/deaths, ghost object); clear `0x0046bb00`,
  append `0x0046bb50`. **Game timer** centiseconds,
  get `0x0045dc90` / set `0x0045dd80`, synced in world
  state. **Chat entry** `0x0046bc60` (Tab + text editor
  `0x0046c440`, F1–F10 taunts). Net menu pages:
  host/join name `0x0044f8a0` (idx 31), name/password
  `0x004501e0` (idx 33), modem/serial `0x00452110`
  (idx 28, not modelled).
- **Authority.** Each player owns their hero ghost;
  netbaddies are spawned by one side and announced;
  shots replicate as spawn messages, so damage happens
  in each peer's simulation of the projectile.

## Our protocol (`include/net.h`, `src/net.c`)

Same shape, explicit little-endian packets over UDP:
16-byte header (magic, version, type, flags, seq,
frame) + payload. Types: HELLO/WELCOME (level check,
roster, timer), READY/GO (the `netready`/`nethostgo`
barrier), INPUT (axes + buttons, fire bits stripped —
shots travel as SHOT, as retail), STATE (hero ghost:
pos/forward/up/vel/hp), SHOT (visual replica
projectile), SPAWN + BADDIE_STATE (host-owned
netbaddies), DAMAGE (claim to the owner: host for
netbaddies, peer for their hero), CHAT, ROSTER, ACK,
BYE. Handshake/spawn/chat/damage are reliable
(seq + ack + 0.5 s resend, dedupe ring); input/state/
shot are unreliable latest-wins.

Deviations and inferences, named:

- No DirectPlay, no retail wire compat, no NAT
  traversal; loopback default, LAN by address, manual
  port-forward beyond that.
- Two players (host = hero/player 1, guest =
  hero2/player 2); roster table keeps retail's 32
  entries but only two peers connect.
- Damage is owner-applied via claims instead of
  retail's simulate-everywhere projectiles; replica
  shots are effects-only. This avoids double damage
  with input replication.
- `power N` is a power-up spawn in retail (helper
  `0x00474ba0` unread); ours maps it onto a registry
  entry (index clamped, 99 = last) — inference/deviation.
  Shipped data uses power 8/10/99 and type 23–31. We
  also spawn type-form baddies in teamplay/solo where
  retail compiles them out — deviation so missions run
  with opposition; defence behaviour matches in shape.
- Netbaddie AI is an `attack` task (retail task
  assignment unread); guest replicas have no AI, host
  state drives them.
- Solo (no session): net keywords run locally —
  netbaddies spawn, barriers pass — so team-play and
  arcade missions run single-player. Retail compiled
  the barriers out outside net games; spawning solo is
  our deviation.
- Chat taunts (F1-F10), modem/serial page, split-screen
  second local player, host migration, score messages
  (retail type 0xe sub 5), and mid-game join are not
  modelled. Retail allows 8 players/session, build
  version 11 checked at join, names 8-9 chars.
- UDP transport is POSIX sockets / Winsock (batch 17
  port, compile/link verified under mingw-w64, not run
  on Windows). The in-process loopback transport
  used by tests shares the full packet path.

## Use

```sh
./build/incoming --net-host --net-name Hosty          # teamplay 300
./build/incoming --net-join 127.0.0.1 --net-name Guesty
./build/incoming --net-host --level 100 --net-port 26310
```

Or menu: Team Play row on the main menu → name/host
address (Enter edits, type, Enter commits) → Host/Join.
Team play is also a mode-select row (levels 300–305).
In game, Tab opens chat, Enter sends. Guest camera/HUD
follow hero2 (`vm->local_hero`); scripts still see
`hero` identically on both peers.

## Test

`tests/test_net.c` (CTest `net_loopback`), synthetic,
no retail data:

- In-process loopback pair, deterministic: first two
  guest HELLOs dropped by fault injection, reliable
  resend completes handshake; `netready`/`nethostgo`
  barrier releases both; roster names + timer sync;
  host owns 2 netbaddies, guest holds 2 replicas;
  scripted inputs move the remote hero on both peers;
  shots received both ways; chat both ways; damage
  claim applied by host; object/baddie counts equal
  after 610 frames; net keywords never stub.
- Real UDP on 127.0.0.1 ephemeral ports, bounded poll
  loop. **This sandbox forbids UDP `sendto`
  (EPERM)**, so that leg reports a skip here; the
  socket code path is exercised up to the send. On a
  normal machine it runs the same assertions.
- Solo: netbaddies spawn locally, stub calls 0.
- Shipped teamplay level 300 loads and runs solo
  (headless SDL dummy, 300 pilot frames).

Stub census: net keywords were the last stubbed family
(netbaddietype 470, startnetbaddie 114, netready 12,
nethostgo 12 static occurrences). All four now have
semantics in every mode; remaining stubbed occurrences
are the structural `}` only.
