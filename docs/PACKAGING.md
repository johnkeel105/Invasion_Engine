# Packaging (batch 17)

Version **0.1.0** (`--version`; CMake project version).
`tools/package.sh` builds three artefacts in `dist/` and
audits every shipped file.  Retail data/assets never enter
a package: no `data/`, no images (screenshots contain
retail textures), no census/evidence exports (retail
strings/pseudocode), no retail binaries.  The audit fails
the script if any appear; the only `.exe` allowed is ours.

| artefact | contents |
|---|---|
| `incoming-decomp-0.1.0-source.tar.gz` | src/include/tests/cmake/ledger, docs/*.md, tools/*.py+*.java+package.sh, README/TOOLS/LICENSE/.gitignore |
| `incoming-decomp-0.1.0-linux-x86_64.tar.gz` | `incoming` binary, README-PLAY, LICENSE (needs system SDL2 + libvorbisfile) |
| `incoming-decomp-0.1.0-windows-x86_64.zip` | `incoming.exe`, `SDL2.dll` + its licence, README-PLAY, LICENSE |

## Game-data detection

The build ships no assets.  A data root contains
`asc/levels.txt` (GOG install root or extracted app tree).
Search order (`src/main_sdl.c: resolve_data_root`):
`--app DIR`, `$INCOMING_DATA`, `$INCOMING_APP` (legacy),
`./app`, `./data/extracted/app`, `./Incoming`, `.`,
executable directory (each also tried with `/app`,
`/extracted/app`, `/data/extracted/app` suffixes), common
GOG paths (`C:/GOG Games/Incoming`, GOG Galaxy paths on
Windows; Wine/Heroic paths on Linux).  Explicit `--app`/
env values that don't validate are a hard error naming
the path; no data anywhere prints instructions and exits 1.

## Windows

mingw-w64 cross-compile (`cmake/mingw-w64.cmake`):
Winsock port of `src/net.c` behind `#ifdef _WIN32`
(WSAStartup, ioctlsocket non-blocking, closesocket,
WSAGetLastError), `ws2_32` linked, `SDL_MAIN_HANDLED` +
`SDL_SetMainReady`.  SDL2 from the official
`SDL2-devel-2.30.9-mingw.tar.gz` (github.com/libsdl-org/SDL,
SHA-256 `b188d165…f75c`).  Durable local copy in
gitignored `.mingw-root/` (tree + tarball, mingw
toolchain extracted under `.mingw-root/usr`);
`tools/package.sh` defaults to it (batch 65), so a
VM restart cannot silently drop the Windows zip.
`SDL2_MINGW` still overrides.  Result imports only
SDL2.dll + system DLLs.  **Not run on Windows** (no Wine
on this box) — compile/link verified only.  No mingw
libvorbisfile available, so Windows CD music is silent
(state machine intact; sfx/speech play) until vendored.

## Licence

`LICENSE` is a placeholder: no licence chosen yet, MIT
proposed for the clean-room source, awaiting the owner's
decision.  SDL2.dll ships under its zlib licence
(`LICENSE-SDL2.txt` in the Windows zip).

## Fresh-tree verification (batch 17)

Source tarball unpacked to /tmp, built with documented
commands only (0 warnings), user data symlinked into
`data/extracted/app`: CTest 13/13, menu→Africa scripted
keys, 600-frame Africa pilot (4 kills), binary package
smoke via `INCOMING_DATA`.  Tests need the user's data at
`data/extracted/app`; `docs/images/` is created by CMake
(gitignored, retail textures).
