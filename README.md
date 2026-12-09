# CameraViewCycle

Adds GTA V-style single-key camera view cycling to **GTA VI (Xbox Series build `1.0.2.1`)** both on foot and in vehicles.

## Controls

| Key | Action |
| :--- | :--- |
| **`V`** | Cycles camera distance: **Close -> Medium -> Far -> First Person -> Close** |

- Respects `is_dist_allowed` per context so unsupported distances are automatically skipped.
- Persists third-person distance via the game's context mode handler while restoring cleanly out of first person.
- Always active (no separate ON/OFF hotkey).

## Requirements

- **Game:** GTA VI Xbox Series build `1.0.2.1` (`TimeDateStamp = 0x6AF783D4`, `SizeOfImage = 0x0B06D000`)
- **Loader:** [`larpcity/larp`](https://github.com/larpcity/larp) with `ViceHook.dll`
- **OS:** Windows 10 / 11 (x64)

## Installation

1. Download `CameraViewCycle.asi` from Releases or build it from source.
2. Copy `CameraViewCycle.asi` into `<GTA6_Launcher>\mods\`.
3. In `<GTA6_Launcher>\bindings.ini`, remove `V` from the `View` binding (for example `View = V, M` -> `View = M`) so `V` does not trigger both actions at once.
4. Launch the game through the launcher.

### Uninstall

Delete `CameraViewCycle.asi` (and optionally `CameraViewCycle.log`) from `<GTA6_Launcher>\mods\`.

## Building from Source

Requires LLVM/Clang for Windows x64 (for example MSYS2 UCRT64 `mingw-w64-ucrt-x86_64-clang`):

```powershell
# PowerShell build script (outputs dist\CameraViewCycle.asi)
./build.ps1
```

Or with `make` / `clang` directly:

```bash
make
# or:
clang -shared -O2 -Wall -Wextra -Werror -o dist/CameraViewCycle.asi src/CameraViewCycle.c -lpsapi -luser32
```

## Troubleshooting

- Check `<GTA6_Launcher>\mods\CameraViewCycle.log` after launching the game.
- Expected log entries:
  - `hook installed: press V to cycle Close -> Medium -> Far -> First Person`
  - `first camera frame seen: mode=..., dist=..., allow=(...)`
- If `V` triggers another action simultaneously, double-check `<GTA6_Launcher>\bindings.ini` so `V` is not assigned to `View`.

## Compatibility

- **Multiplayer:** Singleplayer / offline only.
- **Conflicts:** Hooks `RVA 0x042242BA` (`0x020B9640`). Compatible with `NoVehicleAutoCenter`, `CarControls`, `FlightControls`, and `NoVignette`.

## Credits & AI Disclosure

- **Credits:** Uses the build `1.0.2.1` ASI loader (`ViceHook.dll`) and camera/UI state patterns from [`Darner / larpcity/larp`](https://github.com/larpcity/larp) (`GPL-3.0`).
- **AI Disclosure:** Developed with the assistance of Google Antigravity (AI coding assistant).

## License

Licensed under the [GNU General Public License v3.0](./LICENSE).
