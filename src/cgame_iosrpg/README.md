# Doom II RPG and Wolfenstein RPG native modules

With Visual Studio 2022 and CMake, build the two DLLs from the repository root:

```powershell
cmake -S src/cgame_iosrpg -B build/iosrpg -G "Visual Studio 17 2022" -A x64
cmake --build build/iosrpg --config Release --parallel
```

The build uses pinned revisions of the two GPL-3.0 upstream ports and links OpenAL Soft statically. CMake copies the upstream files into the build tree before applying the platform changes. Existing checkouts can be supplied as `FETCHCONTENT_SOURCE_DIR_D2_SOURCE`, `FETCHCONTENT_SOURCE_DIR_WOLF_SOURCE` and `FETCHCONTENT_SOURCE_DIR_OPENAL_SOURCE`.

The DLLs go to `build/d2rpg/d2gamex86_64.dll` and `build/wolf/wolfgamex86_64.dll`. Put your own IPA in the matching game folder. Run the client with `+set fs_game d2rpg +set vm_oegame 0` or `+set fs_game wolf +set vm_oegame 0`. The client reads the archive directly and stores saves under `fs_homepath/<game>/saves`.

The native modules currently render through the upstream OpenGL compatibility code on a hidden surface. The client displays the resulting frame. The hardware scene API in `src/renderer` and both native modules use the same version 3 polygon header definitions. The native draw calls and materials still need to move to that API.

`rpg_save.c` uses the game VM's file traps, and gameplay clocks come from the engine timer. This keeps those services usable from native modules and QVM code. The build produces native DLLs only. The upstream C++ gameplay and SDL/OpenAL/OpenGL dependencies still need a QVM-compatible implementation.
