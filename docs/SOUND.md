# Sound (batch 11)

Clean-room implementation in `src/sound.c` + `include/sound.h`
(module name ours), SDL audio output in `src/main_sdl.c`,
tests in `tests/test_sound.c`. Ghidra evidence (analysis
only, never copied into `src/`):
`docs/ghidra-evidence/sound.c`, `sound2.c`, plus the
hardcoded sfx table read directly from `.data`.

Audibility cannot be verified on this box (no audio
device): verification is rendered-buffer statistics and
event timing, stated as such.

## Retail model

- **Sfx table**: stride 0x18 at `0x004ceef8`:
  `{name, ?, channels, min, max, loop}`. Seven hardcoded
  entries read from the binary: EXPLODE1–4 (1ch, min 2000,
  max 17000), WARNING1 (400/2000, loop 1), WARNING2
  (400/2000, loop 2), COLLIDE (400/2000). `.odl`
  `sfx "name" [channels N] [min N] [max N] [loop]`
  (handler `0x004076f0`, defaults 1/400/10000) appends,
  deduped on the full tuple; the type stores the table
  index at +0x5e (`GetSfxNum` `0x0046daf0` returns
  index+0x100, the +0x100 marking type-registered sounds
  in the play paths). Cap 80 entries ("Too many sound
  effects").
- **Channels**: init `0x0048b450` → DirectSoundCreate
  `0x0048bba0` (with an A3D/COM path first), then per-entry
  buffer allocation `0x0048b960`; total channels capped at
  80 ("too many channels used", `total_channels %d`).
  Each channel is a DirectSound3D buffer bound to one sfx
  entry, so `channels N` is how many simultaneous instances
  of that sound can play.
- **Play paths**: positional at an object `0x0048c790`
  (position/velocity from the body, min/max into the
  DS3DBUFFER parameter template, loop flag from the
  table); non-positional `0x0048c460`. Both honour the
  sound-mode global `0x004d59bc` (values 0/3 suppress
  type-registered sounds below the +0x100 mark in some
  states — exact mode semantics unknown). Stop paths:
  `0x0048c690` (all channels of an object), `0x0048c6e0`
  (loop channels of an object).
- **Listener**: `0x0048c0a0` copies camera/player position,
  velocity (position delta), front and top into the
  DS3DLISTENER struct and does channel housekeeping: loop
  voices follow their object and stop when it dies, is
  disabled, or leaves max distance (with a grace counter).
  Per-frame entry `0x0048bf90` also has a two-listener
  split-screen variant (distance factor 0.3) — not
  implemented.
- **Speech**: separate buffer, `0x0048b590` loads
  `wavs\stream\<name>.wav` (loader `0x00428400`), volume
  −500 hundredths of a dB, gated by speech option
  `0x004ba7c8` and the sound mode; same-name repeats
  within 40 frames are suppressed. Busy check
  `0x0048b520` backs `play_speech` blocking and the
  `speech_ended` condition. Sfx samples load from
  `wavs\<name>.wav` (`0x00428510`).
- **CD music**: MCI `cdaudio` open `0x00425f30`, play
  track from/to track+1 with notify `0x004260a0`
  (flags 0xd), stop `0x00426180`, pause/resume toggle
  `0x004261c0`, close `0x00426230`. The GOG `win32.dll`
  shim intercepts these MCI calls and plays
  `music/TrackNN.ogg` (track 1 = data; shipped files
  Track02–Track12, 44100 Hz stereo Vorbis).
- **Switches** (dev-switch string): `-nosound`,
  `-no3dsound`, `-nocd`, `-noa3d`.
- **Triggers**: `dosound` (main `0x00488b20`, task
  `0x00496460`) resolves the sound name in the sfx table
  at compile time and plays positionally; weapon fire
  (`0x00446070`/`0x00446410`) plays the weapon type's sfx
  at the shooter; `setsfx "label" on|off` (`0x004835b0`)
  toggles body +0xca bit3 and stops channels on off;
  operate targets `dostaticsfx`/`updatewithsfx` run loop
  sfx for scenery, and the dynamics integration dispatch
  (`0x00435930`) calls positional play for vehicle engine
  loops.

## Shipped audio census

All **168** `.wav` files are PCM **22050 Hz mono 16-bit**:
55 sfx in `wavs/`, 113 speech clips in `wavs/stream/`
(names are the spoken phrases, e.g. `Incoming alien
fighters.wav`; script names are lower-case, matched
case-insensitively). Music: 11 Ogg files
`music/Track02.ogg`–`Track12.ogg`, 44100 Hz stereo.

## Implementation

- `sound_init` registers the 7 hardcoded entries;
  `sound_register_types` adds distinct `.odl` sfx
  definitions from the loaded types (Africa: 41 entries
  total). Type sfx fields are parsed in `src/object.c`.
- Voice pool of 80 with per-entry channel caps (retail
  allocates buffers per entry; the observable behaviour —
  at most `channels` simultaneous instances — is the
  same). Sample cache loads `wavs/<name>.wav` /
  `wavs/stream/<name>.wav` case-insensitively, resampled
  linearly from 22050 Hz in the mixer.
- Positional gain is the DirectSound3D curve
  `min / clamp(dist, min, max)`; pan is equal-power from
  the listener right vector (**inference** — retail pan
  comes from DS3D/HRTF). `-no3dsound` flattens both.
- Speech voice at −5 dB (evidenced), duration from the
  actual sample; the presentation layer's blocking timing
  already matched it (38 frames for "incoming alien
  fighters").
- Music streams through libvorbisfile when available
  (1.3.7 on this box; CMake `HAVE_VORBISFILE`, noted in
  `TOOLS.md`), single track looped (**inference** —
  retail MCI notify handling unknown). Without the
  library, track state works silently.
- Engine loops: objects with a loop sfx whose operate is
  `dostaticsfx`/`updatewithsfx`, or that have dynamics
  (vehicle engines), get a loop voice following the
  object, nearest-first within the entry's channel cap,
  stopped on destroy/setsfx-off. Exact retail start
  condition is **inference**.
- Weapon fire plays the armed weapon type's sfx at the
  shooter via the existing `VmFireFn` hook.
- Presentation events are consumed each frame (speech,
  CD track, dosound, phasestart stop, setsfx stop).
  Master gain 0.5 headroom (**inference**); clipping is
  counted, not hidden.
- App: SDL audio device (44100 Hz float stereo, callback
  pulls `sound_render`), `--nosound/--nocd/--no3dsound`
  gates, `--audio-wav FILE` dumps the mix instead of
  opening a device (headless verification).

## Verification (buffers, not ears)

`tests/test_sound.c` (CTest `sound`):

- Census: 168/168 wavs parse, all 22050 Hz mono.
- Synthetic: attenuation 1.0 inside min, 0.5 at 2×min,
  floored at min/max beyond max; pan ±1 right, centre
  ahead; no3d flat; COLLIDE channel cap 1 (3 dropped);
  speech 38 frames, busy→ended, −5 dB gain.
- Music: Track04 opens (44100 stereo), 1 s decode RMS
  0.0040 (quiet intro), track 1 rejected, `-nocd` gate.
- Africa phase 0, scripted pilot, 3000 frames rendering
  1/30 s blocks: mix RMS **0.155**, frames 1–59 RMS
  0.091 (music track 4 + engine loops from frame 1),
  speech window f103–140 RMS **0.183** (onset at the
  scripted `play_speech`), peak pre-clamp 0.995,
  **0 clipped**, 210 voices started (25 engine loops,
  4 speech), 431 dropped on channel caps (mostly weapon
  fire against 1-channel laser entries — retail buffers
  behave the same), music advanced to track 5 at phase 2
  (f2758), 0 missing samples.
- SDL smoke with dummy drivers: device opens, callback
  renders; `--audio-wav` dump of 300 pilot frames is
  non-silent with the same event timing.

Builds: gcc/clang `-Wall -Wextra` clean, ASan/UBSan
clean, CTest **8/8** in all three.

## Ledger

263 → **279 partial** / 1,735 not implemented / 0 matched
retail. Audio area 1 → **17 of 20 implemented (85.0%)**;
remaining: CD pause toggle `0x004261c0`, shutdown helper
`0x0048bb30`, speaker-config `0x0048be90`. Core logic
unchanged at 44.5%; total real **23.9%** implemented,
0% matched.

## Unknowns

- Sound-mode global `0x004d59bc` value semantics (0/1/3)
  and which play paths each mode suppresses.
- DS3D distance/rolloff/doppler factors set at init
  (constants 2.0 and 0.25 seen; assignment unread) and
  exact HRTF pan.
- Engine-loop start/stop conditions in the dynamics
  update; WARNING loop modes 1 vs 2; explosion/collision
  one-shot triggers on object death/impact.
- Music loop-on-notify, pause, and volume; speech
  repeat-suppression window is implemented in retail
  (40 frames) but not yet in ours.
- Low-health speech (`0x0048b550`) is still counted, not
  played; menu/ui sounds belong to batch 12.

## Batch 12 proposal: menu/ui

38 functions (5.3% implemented), the biggest remaining
presentation chunk: main menu flow, campaign/phase
select, options (including the sound/music/speech gates
this batch exposed), briefings from `scenario_text`,
save/load slots (`save\store.lev` snapshot from
phasestart), and the battlescape map screen. It can now
use the HUD font, presentation state, and sound engine
instead of stubbing them.

## Batch 15 speech (2026-12-21)

40-frame same-name repeat suppression (`0x0048b590`) and
low-health speech lines now played. See `docs/UNKNOWN.md`.

## Batch 44 audio finish (2026-12-21)

Last 9 audio functions behaviour-read (evidence
`docs/ghidra-evidence/batch44-menu-audio.c` +
`batch44-ctx.c`).  3 implemented, 4 credited
equivalents, 2 proven dead — closes the area.

- Music pause toggle 0x004261c0 (caller options
  reset 0x00449800 resumes when paused): MCI pause
  0x809 / play 0x806 with flag DAT_004d6c24, no-op
  with no device.  Ours `sound_music_pause_toggle`
  gates the Ogg render, keeping track/position.
- Shutdown 0x0048bb30 (caller odl init 0x00404380):
  stop channels 0x0048bf20, release three COM
  objects, CoUninitialize, clear init flag.
  `sound_shutdown`, idempotent, called by
  `sound_free`.
- Speaker config 0x0048be90 (caller config load
  0x0046ed10): IDirectSound SetSpeakerConfig
  (vtable +0x24), geometry<<16 | type, gated on
  init.  Stored only; mixer stays stereo (deviation).
- Credited equivalents (COM/DirectSound forms
  unmodelled): buffer create + 3D QueryInterface
  0x004281c0 (IID 279afa86-4981-11ce-a521-0020af0be560
  = IDirectSound3DBuffer) -> sample/voice alloc;
  sample free 0x00428230 -> `sound_sample_free`;
  buffer Lock/copy/Unlock 0x004287e0 -> wav-load
  sample copy; named-wav channel create + registry
  slot 0x0048b7b0 -> sfx registry/voice caps.
- Dead, not credited (no thunk, 0 callsites, 0
  direct E8, 0 aligned pointers): embedded-resource
  WAV probe 0x00428630 and load 0x00428900
  (FindResource/LoadResource/LockResource arms —
  retail loads from wavs\ files instead).

Audibility still not verifiable on this box; buffer/
state checks only (paused music renders 0 frames,
Africa mix unchanged, shots 611).  Ledger: audio
23/32 -> 30/32 (71.9% -> 93.8%), remaining 2 proven
dead — the honest ceiling.
