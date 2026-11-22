# Doom RPG client port (work in progress)

The recovered GPL-3.0 sources are kept in `upstream/`. The engine adapter and compatibility code live directly in `cgame_doomrpg/` and are built as a separate Doom RPG module under `fs_game doomrpg`; they do not replace the OE1/OE2/DS module selection. The native x64 DLL target exists; the QVM target is still pending.

The upstream build expects `DoomRPG.zip`. The client filesystem can search PK3 files, not a ZIP nested inside a game folder, so prepare the user's own archive as a PK3:

```powershell
python tools/package_doomrpg.py C:\path\to\DoomRPG.zip C:\OE_ClientTest\doomrpg
```

This writes `DoomRPG.pk3` containing the same entry names. The port adapter reads those names through the `fs_game doomrpg` asset imports. No game data is included here.

The engine asset imports are read-only and are accepted only while `fs_game` is `doomrpg`; they reject absolute paths, parent traversal, backslashes, and paths with unsupported characters. The engine recognizes `doomrpg` as a separate game folder, expects `DoomRPG.pk3`, and selects `vm/doomgame.qvm` or `doomgamex86_64.dll` without asking for BREW `.bar/.mod` files.

The x64 DLL target is `vs2022/doomgame.vcxproj`; it writes `build/doomrpg/doomgamex86_64.dll`. It uses the engine event loop and offscreen 2D composition instead of creating a second SDL window. When `oe_renderer 1` is active, the 3D map is submitted to `src/renderer`; `doom_useQ3BSP 1` selects the converted IBSP map matching the current Doom RPG level. Save/config files go through the engine's per-game file service. WAV effects use the engine mixer; MIDI playback is currently silent. The client will refuse to start Doom RPG until the user's `DoomRPG.pk3` is installed in the `doomrpg` folder.


Enhanced texture/resource overrides are read from `textures/overrides.txt` in the Doom RPG PK3 files, and are active only when the in-game style is Enhanced. Each non-comment line is `original/path.ext=replacement/path.ext`; paths are relative to the `doomrpg` virtual game directory. For example:

```
wall.bmp=textures/wall_hd.bmp
wtexels.bin=textures/wtexels_enhanced.bin
```

The replacement must retain the source format expected by the game (BMP for image resources; the original indexed binary layout for `wtexels.bin`/`stexels.bin`). This hook replaces complete named assets; it does not yet remap individual indexed wall/sprite IDs to standalone PNGs.
