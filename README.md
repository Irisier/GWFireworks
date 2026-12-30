# GWFireworks

**Play the fireworks effects of Guild Wars 1 at the push of a button, from a native in-game window.**

GWFireworks uses the game's own fireworks engine and effect table. Only you see the effects: no items are consumed and nothing is sent to the server.

## Features

- **Sky fireworks**, the display normally started by a Crate of Fireworks, including the night sky
  - Continuous display or single shots
  - All three shapes the engine has: flash, ring and sphere
  - All twelve original colors (two palettes of six)
  - Shots are aimed at the part of the sky you are looking at
- **18 show rockets**, from bee swarms and butterflies to multi-colored bursts
- **7 party and spark effects**, including Bottle Rocket, Champagne Popper and Sparkler
- **Finale** and **Play all** buttons for a full show
- A real Guild Wars window with the game's own frame and buttons, no overlay

## Requirements

- Windows 10 or 11
- Guild Wars 1 (`Gw.exe`)

## Usage

1. Keep `GWFireworks.exe` and `GWFireworks.dll` together in one folder.
2. Start Guild Wars and log in with a character.
3. Run `GWFireworks.exe`. This is needed once per game start.

| Hotkey | Action |
| --- | --- |
| `Ctrl+Alt+F` | Open or close the window |
| `Ctrl+Alt+G` | Fire one shot into the sky |

### Sky fireworks

| Button | Meaning |
| --- | --- |
| Sky | Off, palette 1 or palette 2 |
| Auto fire | On: the game fires on its own. Off: only your shots |
| Shape | Random, flash, ring or sphere |
| Color | Random or one of the twelve original colors. The flash is always white |
| Fire! | Fires one shot and turns on the night sky if needed. Rings and spheres explode after about a second |

### Rockets and party items

| Button | Meaning |
| --- | --- |
| Place | On your character, or at a random spot nearby |
| Finale | 24 rockets around you plus shots in the sky |
| Play all | Shows every effect once. Click again to cancel |
| Stop | Ends everything, including the night sky |

<details>
<summary>Effect IDs</summary>

The game has no names for the show rockets. The names below describe their particle textures.

| ID | Name | ID | Name |
| --- | --- | --- | --- |
| 1292 | Bee Swarm | 1673 | Green-White |
| 1293 | Blue Wheels | 1674 | Red-Gold |
| 1294 | Golden Drops | 1675 | Orange |
| 1295 | Blue Star Rings | 1677 | Red-Green |
| 1296 | Red Stars | 1679 | Holiday Rocket |
| 1297 | Green Stars | 1680 | Green-Ice Blue |
| 1298 | Butterflies | 1684 | Spark Show (30 s) |
| 1299 | Green Fountain | 1685 | Blue Sparks |
| 1300 | Blue Streamers | 1686 | Orange Sparks |
| 1301 | Purple Streamers | 1687 | Yellow Sparks |
| 1302 | Green Streamers | 1688 | Bottle Rocket |
| 1303 | Magenta Streamers | 1689 | Champagne Popper |
| | | 1690 | Sparkler |

</details>

## Settings

`GWFireworks.ini` is created next to the DLL. Changes take effect at the next game start.

```ini
[UI]
; 1 = shots in view direction, -1 = reversed, 0 = random as in the original
AimDirection=1
```

The window position and the "Place" button are saved there automatically.

## How it works

- `GWFireworks.exe` loads the DLL into the running `Gw.exe`.
- The DLL finds every function it needs by byte pattern. If one does not match exactly once, for example after a game update, it refuses to load and changes nothing.
- The sky display is switched by calling the client's own handler for the fireworks packet. Single shots are objects of the game's own shot classes.
- Rockets and party items are played through the client's own handlers for "effect on agent" and "effect at position".
- Two call sites in memory are redirected while the game runs. No game files are modified.

## Building

You need a 32-bit C++ compiler. With [Zig](https://ziglang.org) from PyPI, run this in `src`:

```sh
pip install ziglang
python -m ziglang cc -target x86-windows-gnu -std=c++17 -Wall -O2 -fno-exceptions -fno-rtti -mstackrealign -shared -s -o GWFireworks.dll dll.cpp
python -m ziglang cc -target x86-windows-gnu -std=c++17 -Wall -O2 -fno-exceptions -fno-rtti -municode -Wl,--subsystem,windows -s -o GWFireworks.exe start.cpp
```

`src/build.sh` contains the equivalent commands for MinGW-w64 on Linux or MSYS2.

## Troubleshooting

| Problem | Solution |
| --- | --- |
| "No access to Guild Wars" | Guild Wars runs as administrator. Run `GWFireworks.exe` as administrator too |
| "The DLL could not be loaded" | Your antivirus blocks it, or a game update changed the client. The log shows `patterns MISSING` in the second case |
| Shots appear behind you | Set `AimDirection=-1` in `GWFireworks.ini` and restart the game |
| Anything else | See `GWFireworks.log` next to the DLL |

Antivirus programs may flag the tool because it loads a DLL into another process.

## Disclaimer

Use at your own risk. ArenaNet does not support tools that modify the running client, and using them may violate the Guild Wars terms of use.

Guild Wars is a trademark of ArenaNet / NCSOFT. This project is not affiliated with or endorsed by them.

## Credits

The list of fireworks effects was cross-checked with the effect filter in [GWToolbox++](https://github.com/gwdevhub/GWToolboxpp).
