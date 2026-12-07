# The game server of Commanders Online on Linux, without Wine

The authoritative server (`-authoritativeServer`, see `docs/authoritative-server/DESIGN.md`) runs
the whole engine of Zero Hour headless. Today it is the Windows build under Wine or Proton. This
branch builds it as a Linux program: a server needs no window, no Direct3D, no sound and no input,
so those go, and the game logic stays as it is.

## What the server needs of the engine

- The game logic: `GameLogic`, objects and their modules, AI, pathfinding, scripts, players.
- The data: INI files and the `.big` archives, maps (`WorldHeightMap` reads the height map, which
  sits in the W3D device code today), and of the W3D models what logic asks for, like the bones
  that weapons fire from.
- The client side only where logic reaches into it in headless mode: drawables and their dummy
  subsystems, which `-headless` already provides (`DisplayStringManagerDummy`, `MouseDummy`,
  `GameWindowManagerDummy`, the null audio).
- NetAuthority and the server loop of `AuthoritativeServer.cpp`.

## What goes

Direct3D 8 and the W3D renderer (`DX8Wrapper`, shaders, textures, the display), Miles, Bink,
DirectInput, the window and its messages, the shell, GameSpy, the IME, the crash dialogs, the
tools. In the Linux server target they are not compiled; where logic calls them, a headless
implementation stands in.

## Approach

1. **Target.** An option `RTS_BUILD_LINUX_SERVER` builds one program, `commanders-server`, for
   Linux i686 with Clang: Zero Hour only, no tools. i686 first, since its `int`, `long` and
   pointers have the sizes of Win32 and the old code counts on that; x86_64 later.
2. **Windows of the engine.** `PreRTS.h` includes some 35 Windows headers into every file of the
   engine. On Linux it includes a compatibility header instead, beside `Dependencies/Utility`,
   with the types and the functions that the server code really uses: time, files and their
   search, critical sections and threads, the registry (the install path of Generals comes from the
   config), message boxes into the log.
3. **The device.** The factories of the device (`createGameLogic`, `createGameClient`, the terrain,
   the asset manager) get headless implementations without D3D, which keep the loading of map and
   model data that logic needs.
4. **Files.** The files outside the archives are looked up without regard to case, and with `/`.
5. **Proof.** A game with `deterministic=1` gives the CRC of the world every 300 frames: the Linux
   server and the Windows server under Wine have to give the same CRCs for the same config.
6. **Kit.** The server kit then brings `commanders-server` instead of the exe and needs no Wine.

## Where it is built

On a Linux machine in a distrobox of Debian 13 with `clang`, `lld`, `cmake`, `ninja` and the
32-bit libraries (`g++-multilib`). The tree may be edited on another machine and copied with rsync
before a build.
