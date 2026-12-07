# Commanders Online: the engine

The engine of [Commanders Online](https://play.commanders-online.net), online *Command & Conquer: Generals Zero Hour*
where the server runs the match. Clients do not simulate the game: they send their commands to the server and get back
only what their own units see. A map hack shows nothing, and the server drops commands that a fair client could not send.

One branch, `commanders/main`, builds every target:

| Target | What it is | Where in the tree |
|---|---|---|
| Game server | `commanders-server` for Linux: runs the matches, and hosts the game servers of a node | `linux-server/`, `Core/Libraries/Source/NetAuthority/` |
| Browser client | the engine in WebAssembly (Emscripten), with its page on WebGL2 and WebGPU | `web/` |
| Native client | the `CommandersOnline` shell (Windows x64, and Linux on WebKitGTK) with the lobby site and a local engine, `CommandersEngine.exe` | `native/` |
| Windows client | `generalszh.exe` (llvm-mingw, i686) | `GeneralsMD/`, `Core/` |

The lobby, the site and the node service live in the `commanders-lobby` repository; kits, test stands and tests in
`commanders-tools`.

## Documentation

- [docs/authoritative-server/DESIGN.md](docs/authoritative-server/DESIGN.md): the authoritative server, its architecture,
  fog of war, snapshots and the validation of commands.
- [docs/linux-server/PLAN.md](docs/linux-server/PLAN.md): the server on Linux.
- [docs/web-port/PLAN.md](docs/web-port/PLAN.md): the browser port; [docs/web-port/MATCHES.md](docs/web-port/MATCHES.md):
  matches in the browser.
- [docs/native-client/DESIGN.md](docs/native-client/DESIGN.md): the native client, its shell, engine and updates.
- `docs/authoritative-server/server.example.cfg`, `client.example.cfg`: example settings of the server and the client.

## Building

The builds run on a Linux x64 build machine with distrobox and Docker or Podman; another machine may only edit and run
git, and reach the build machine over SSH.

- Every target from one commit: `tools/build-all/build-all.sh [commit] [targets]`, with the targets `server`, `web`,
  `windows`, `shell` and `shell-linux`, all of them by default. The head of the script lists what each one produces.
- The game server alone: `linux-server/sync-and-build.sh [ninja target]`.
- The browser port: `web/build.sh`; the page with the engine is then `build/web/page`, which `web/serve.py` serves.
- The native shell and engine: the scripts in `native/kit/` and `native/buildhost/`.

The scripts that reach the build machine over SSH take its `user@address` from `BUILDHOST_HOST`, which is best set in
`~/.config/commanders/local.env`, outside the repository:

```sh
BUILDHOST_HOST=user@host
```

The scripts that need the Zero Hour folder on the test machine find it through a `zh` link in the test machine's work
folder (`~/commanders-host/zh` by default), a link to the game's folder in the Steam library, made once on that
machine. The browser tests also take another folder from a
variable (`GAME_DIR`, see the script).

## Tests

The unit tests on Google Test are in `Tests/Google`; the CMake option `RTS_BUILD_OPTION_TESTS=ON` builds them as
`z_googletest` and `g_googletest`. The tests of the server's network code are in
`Tests/Google/Core/Libraries/NetAuthority`. The whole suite of the project (unit tests, server determinism, matches in
the browser) runs from `commanders-tools`: `test/suite.sh`, described in its `test/README.md`.

## Origin and license

Electronic Arts released the source code of *Command & Conquer Generals* and *Zero Hour* under the GNU GPL v3 with
additional terms: see [LICENSE.md](LICENSE.md). This engine is a fork of
[TheSuperHackers/GeneralsGameCode](https://github.com/TheSuperHackers/GeneralsGameCode), under the same license. The
copyright and license headers of EA and TheSuperHackers in the sources stay as they are. The changes of this fork are
distributed under the GPL v3 as well.

EA has not endorsed and does not support this product. All trademarks are the property of their respective owners.
