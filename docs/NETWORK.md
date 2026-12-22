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

## Batch 47 — network first half (0x470000/0x471000/0x474000 + 0x4750a0)

18 functions behaviour-read (evidence
`docs/ghidra-evidence/batch47-network.c`); 14 credited/
implemented, 2 proven dead, 2 left not implemented.
Ledger: network 18/54 -> 32/54 (59.3%), total real
64.7% -> 65.9%.

- **Session wrappers.** Close `0x004702f0` ->
  `net_close_session` (BYE + handshake clear, socket
  kept). Open host `0x00470710` (session desc, max 8
  players, flags 0x82) and Open join `0x004709f0`
  credited vs `net_host`/`net_join`. Release
  `0x00470af0` credited vs `net_free`. Exists query
  `0x004709d0` -> `net_session_exists`. EnumPlayers
  `0x00470810` -> `net_enum_players` roster callback.
  EnumSessions `0x00470850` left not implemented: no
  LAN session discovery in ours (address entry only).
- **Joinable flag.** SetSessionDesc pair
  `0x004704b0` (join flag 1, callers create pages) /
  `0x004705e0` (flag 0, caller countdown expiry) ->
  `net_set_joinable`; HELLO from a peer not in the
  roster is rejected while clear. Countdown expiry in
  `present.c` now clears it, as retail.
- **Receive pump.** `0x00471590` flushes the type-12
  bundle, then Receives at most 50 messages, system
  to `0x004718d0`, game to `0x00471c30`. Ours stays
  unbundled (deviation) but `receive_all` now keeps
  the 50-message drain cap. Throttled load pump
  `0x00471450` (callers are the file readers) ->
  `net_pump_throttled`: 0.7 s constants at
  `0x004ad0d0`/`0x004ad0d4` read from `.rdata`,
  frame-counted (21 frames). The identical throttle
  check without the pump, `0x004701c0`, is dead
  (no thunk/callers/E8/pointers).
- **System messages** `0x004718d0`: destroy-player
  deactivates the roster entry and clears ghost
  hitpoints; DPSYS_HOST (0x101) promotes the survivor
  to host; session-lost is fatal in retail. Ours:
  PKT_BYE deactivates the peer roster, destroys the
  replica ghost, a guest promotes to host
  (`promoted` flag), session-lost recorded non-fatally
  (named deviation). Host migration was unmodelled
  since batch 16; basic form now works (no new-peer
  acceptance test beyond the joinable gate).
- **Score sync** (was unmodelled): `0x00474590` sends
  byte 0x4e (type 14 subtype 4, caller outcome
  dispatcher `0x00463330`) and `0x00474520` sends
  0x6e (subtype 6, callers countdown expiry and a
  menu page) — bytes recovered by objdump, Ghidra
  dropped them. Receiver replies subtype-5 report
  per local player; subtype 6 also zeroes its
  game-timer start. The standalone report sender
  `0x00474600` is dead/inlined (dispatch case 4/6
  inline the same 15-byte 0x5e packet; no callers).
  Ours: `net_request_scores(s, reset_timer)` +
  PKT_SCORE report (score/deaths; retail field
  mapping +0xc0/+0xc4 inference). Wired at mission
  end (subtype 4) and countdown expiry (subtype 6).
  Score increments themselves are still only roster
  bookkeeping — no kill-score wiring yet.
- **Object destroyed** `0x004750a0` (type 11, caller
  projectile collision `0x0047afa0`, pool-index
  payload): `net_poll` scans for newly destroyed
  locally-owned objects and announces each once
  (PKT_DESTROYED: creation id + net_id + hero;
  receiver prefers net_id, then hero, then id).
- `0x004713d0` (respawn-path roster hitpoint clear,
  caller hero state-8 `0x0042a410`) left not
  implemented: respawn flow itself is unmodelled
  (batch 40), so the clear has no honest equivalent
  yet.

Tests: `test_batch47` in `tests/test_net.c` (joinable
reject/restore, enum/count/exists, score req/report
both subtypes + timer reset, destroyed sync, pump
drain/throttle, countdown-expiry wiring, close,
host migration). Africa pilot exact (gate 477,
shots 611, hits 29, kills 24, hp 150). Real-UDP leg
still skips in this sandbox (sendto EPERM).

## Batch 48 — network finish (0x475000/0x476000/0x49a000/0x49b000)

18 functions behaviour-read (evidence
`docs/ghidra-evidence/batch48-network.c` +
`batch48-ctx.c`); 13 implemented/credited, 4 proven
dead, plus batch-47 leftover EnumSessions implemented.
Ledger: network 32/54 -> 47/54 (87.0%), total real
65.9% -> 67.2%. Remaining network 7: 6 proven dead
(0x004701c0, 0x00474600, quantise pair
0x00475d70/0x00475e80, 0x0049aa20, 0x0049b490) and
the respawn roster clear 0x004713d0, left because
the respawn flow itself is unmodelled (batch 40).
Network is closed at its honest ceiling.

- **Died** `0x004751b0`: 3-byte type-8 packet,
  victim/killer 5-bit fields, killer > 0x20 falls
  back to the victim. Callers projectile collision
  `0x0047afa0` (killer body +0xc8) and power_up
  `0x004954b0` (self). Receiver (dispatch case 8)
  increments killer score and sets victim ghost
  hp -1. Ours: `net_send_died` + PKT_DIED, local
  hero death wired in `net_poll`, killer tracked in
  the damage hook. Score increments now have their
  kill wiring (batch-47 gap closed).
- **Bundle unit-dead** `0x004753e0`: 2-byte type-0
  entry (unit slot byte1) appended to the type-12
  bundle buffer `0x502940`, flushed at 0x100 bytes;
  callers are the unit state 1 -> 2 transitions
  `0x00443430`/`0x004435c0`. Ours:
  `net_bundle_unit_dead` + PKT_BUNDLE, flushed at
  the cap and per poll; receiver destroys the
  replica ghost. Other bundle sub-types stay
  unbundled (named deviation, batch 47).
- **Keepalive/stats** `0x00476360`: type-14 packet
  about once a second (rdtsc gate, calibration
  `0x0040b520`), packets/bytes-per-second counters
  sampled, roster +0x2c stale field cleared. Its
  only retail call site is the net-debug overlay
  arm of `0x004213a0`; ours runs it whenever
  connected (named deviation), frame-counted at
  30 frames, `ghost_seen` is the stale field.
- **Leave/purge** `0x00476da0`: roster clear, purge
  byte 0x0d, DestroyPlayer, Close, host-go/net-game
  flags cleared, DirectPlay objects kept (create-
  page callers). Ours: `net_leave_game`.
- **Discovery**: EnumSessions `0x00470850` +
  start `0x0049a850` (count zeroed, timeout 0x90)
  implemented as `net_enum_sessions`: UDP broadcast
  query on the game port, hosts answer PKT_SESSION
  (name/level/players/joinable/port), results in
  `s->sessions`. The host now learns its peer from
  HELLO only, so discovery cannot hijack it. Menu
  join-by-address is unchanged; the discovery list
  is API/test surface for now.
- **Player refresh** `0x0049a6b0` (free name list +
  EnumPlayers) -> `net_refresh_players`: host
  re-sends the roster, guest requests it.
- **Provider machinery**: classify `0x0049a890`
  (GUID compare, returns 1..4) ->
  `net_provider_from_name` (GUID mapping inference);
  switch `0x0049b210` -> `net_switch_provider`
  (close + store selection; only TCP/IP transports);
  reset enumeration `0x0049b3c0` ->
  `net_reset_enumeration`; free lists `0x0049b250`
  -> `net_clear_sessions`; player address
  `0x0049afc0` -> `net_peer_address`; modem compound
  address `0x0049aaf0` -> `net_modem_address`
  (format only, dial unmodelled). Create+classify
  `0x0049b100` and join wrapper `0x0049b1e0`
  credited vs `net_host`/`net_join` — the latter
  is reachable from net-menu gap code, correcting
  the batch-19 dead verdict.
- **Dead, re-proved** (calls.tsv + both ILT thunk
  blocks + E8 + aligned-pointer scan): quantise
  pack/unpack `0x00475d70`/`0x00475e80`, enumeration
  cleanup subset `0x0049b490`, and DirectPlay-create
  variant `0x0049aa20` (thunk exists, zero callers).

Tests: `test_batch48` in `tests/test_net.c`
(discovery, died local/peer/suicide, bundle flush,
keepalive exchange + stats, refresh roster,
provider classify/switch/reset, peer/modem address,
leave). Africa pilot exact (gate 477, shots 611,
hits 29, kills 24, hp 150). Real-UDP leg still
skips in this sandbox (sendto EPERM), so broadcast
discovery is exercised over the in-process
transport only.

## Batch 55 — respawn flow (depth)

The last genuinely live unimplemented function,
respawn roster clear `0x004713d0`, is implemented in
context.  Evidence: destroy cleanup `0x0042ecc0`
(batch-15 depth export) and per-player update
`0x0042a410` case 8 (batch-37/40 ctx exports),
objdump-verified for the lives/multiplayer arms
Ghidra rendered ambiguously.

Retail model:

- Death entry: hero body destroyed, or a critical
  group/subgroup wiped, enters player state 8 with
  countdown `0x96` = 150 frames, death position
  stored, camera orbit radius 600 (`0x44160000`).
  Single player decrements lives (player +0x4)
  unless the INF LIVES cheat bit (`0x005cd7a0`
  bit2) is set, and clears the invulnerability
  timer (+0x6).  The multiplayer hero arms touch
  neither lives nor the timer; the critical-wipe
  arms decrement then zero lives in multiplayer.
- Expiry, single player, lives != 0: snapshot
  reload `0x00487770` — score/lives preserved
  across it, hero hp restored to type max; the
  phase restarts from phasestart.  Ours emits
  `PRES_RESPAWN_RELOAD`; the app restarts the level
  preserving score/lives (own-format snapshot,
  named deviation).
- Expiry, single player, lives == 0:
  `DAT_004d59bc = 0`, game over.  Ours sets
  `game_over` and completes the fail flow.
- Expiry, multiplayer, lives == 0: game-timer
  globals `0x004d6b28`/`0x004d6b2c` cleared, no
  respawn.
- Expiry, multiplayer, lives != 0: respawn in
  place — roster hitpoint clear `0x004713d0`
  (32 roster entries beside the unit array;
  matching entries get unit hp +0xb8 = -1), grid
  remove `0x00442e10`, body re-init `0x0042e840`
  with position preserved, alive = 1, state = 2,
  spin 0.025, operate counter = 0, weapon restored
  from type, position from the respawn point
  `0x004849d0` when >= 2 humans else vector
  resolve `0x0043a0e0` (generation point here,
  inference), basis reset to .data constants
  up (0,1,0) / forward (0,0,1), registry apply
  `0x004812f0`, player task table, death count
  incremented.

Ours: `vm_respawn_begin`/`vm_respawn_step` in
`src/mdl_vm.c` (stepped from `vm_step_frame`, hero
death and critical-fail detected there),
`net_respawn_roster_clear` in `src/net.c` (replica
ghosts/netbaddies targeting the respawning hero
plus the peer ghost get hp = -1; exact
unit-reference mapping is inference), wired in
`net_poll` on the expiry frame.  `vm->multiplayer`
mirrors retail `DAT_0054bd70`, set on net attach.
Initial lives = 3 is inference (the retail write
was not located; EXTRA power-ups add more).

Ledger: 912 -> 913 partial, network 47/54 ->
48/54 (88.9%), total real 78.2% -> 78.3%.  No
genuinely live unimplemented function remains:
the rest is library/CRT (198, never ported),
proven dead/editor remainders, and structural
thunks.  Matched retail still 0 everywhere.

## Batch 69: modem surface verdict

`0x0049aaf0` is generic DirectPlay compound-address
construction (EnumAddress + CreateCompoundAddress;
phone, INet, and ComPort address chunks), not a
dialler.  No comm/TAPI/RAS imports or dial strings
exist in the game; modem/serial I/O was inside
DirectPlay's service providers.  Provider-surface
modelling is the faithful ceiling.
