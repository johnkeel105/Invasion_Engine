# Incoming — clean-room reimplementation 0.1.0

A from-scratch reimplementation of *Incoming* (Rage
Software, 1998): core logic, mission interpreter, software
renderer, sound, menus, and UDP multiplayer.  It ships
**no game assets** — you need your own copy of the game
(the GOG release works).

## Point it at your game data

Any of these (first match wins):

```sh
incoming --app "C:/GOG Games/Incoming"     # Windows
./incoming --app ~/Games/Incoming         # Linux
INCOMING_DATA=/path/to/Incoming ./incoming
```

Or put/symlink the game files in an `app/` folder beside
the executable, or drop the executable into your GOG
install folder.  A valid data folder contains
`asc/levels.txt`.  With no data found, the game prints
where it looked and exits.

## Play

Menu: arrows/WASD + Enter, mouse click, Esc back.
In game: arrows/WASD or mouse aim, left mouse/Space fire,
right mouse/Ctrl secondary, Q/E roll, PageUp/PageDown
speed, Esc pause.  `--level N` skips the menu
(0 = Africa, 4 = Moon, `--list-levels` for all 58).
Sound switches: `--nosound`, `--nocd`, `--no3dsound`.

## Multiplayer (host/join)

```sh
incoming --net-host --net-name Hosty
incoming --net-join 192.168.1.20 --net-name Guesty
```

Or Team Play on the main menu.  Default port 26310
(`--net-port N`); forward it for internet play.  Tab opens
chat.  Two players; host owns the alien baddies.  This is
a clean-room UDP protocol — it does **not** talk to the
retail DirectPlay game.

## Known deviations (summary)

- Not matched-retail proven: behaviour is evidenced and
  tested against shipped data, not diffed against the
  running original (ledger in the source package).
- Software renderer at 640×480 default (`--width/--height`);
  some layout (HUD/menu) is inference.
- Windows build: CD music silent (no libvorbisfile yet);
  sfx/speech play.  Linux needs system SDL2 + libvorbisfile.
- Saves/config are our own format (retail files are raw
  memory dumps with pointers).
- Multiplayer: 2 players, no NAT traversal, no retail
  wire compatibility.

## Licence

See LICENSE — clean-room source, licence choice pending
(MIT proposed).  Game assets are yours; none are included.
