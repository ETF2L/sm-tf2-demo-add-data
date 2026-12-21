# Contributing

This page is for people who work on the extension itself: how the code is organized, how to build it, how to test it
and how to release it. To use the extension in a plugin, see the [README](README.md).

## Repository layout

| Path                                                   | Contents                                                                                                                                                               |
|--------------------------------------------------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `extension/src/core/`                                  | Everything the extension does, without SourceMod or the engine: names, tables, the recorder, the demo format, the rewrite of stopped demos. Covered by the unit tests. |
| `extension/src/sm/`                                    | The SourceMod layer: natives, forwards, handle types, and the detours that connect the recorder to the engine's demo recording.                                        |
| `extension/tests/`                                     | The unit tests of `core/`, one program per architecture.                                                                                                               |
| `extension/AMBuildScript`, `AMBuilder`, `configure.py` | The AMBuild build.                                                                                                                                                     |
| `gamedata/demo-add-data.games.txt`                     | The engine functions the extension detours or calls: symbol names of `engine_srv.so` for Linux, byte signatures of `engine.dll` for Windows.                           |
| `gamedata/demo-add-data.games.recipes.toml`            | The recipes from which [mm-gamedata-recipes](https://github.com/etf2l/mm-gamedata-recipes) computes the Windows signatures.                                            |
| `scripting/include/`                                   | The SourcePawn API (`demo-add-data.inc`) and the shared helpers (`demo-add-stocks.inc`).                                                                               |
| `tests/demo-add-data-test/`                            | A test plugin with server commands that drive every native. The end-to-end test uses it.                                                                               |
| `t/`                                                   | The end-to-end test, in Perl, and its helper modules.                                                                                                                  |
| `docs/`                                                | The user documentation.                                                                                                                                                |

## How it works

The extension hooks two engine functions of SourceTV's demo recorder: `CHLTVDemoRecorder::StartRecording`, to learn
that a recording starts and into which file, and `CDemoFile::WriteCmdHeader`, to learn when the engine writes a frame.

- **Tables** are created in a signon frame of the extension's own, written right after the engine's first signon frame.
- **Records** collect between the engine's frames and go into a packet frame of their own, with
  `svc_UpdateStringTable` messages, right before the engine's next frame. The extension writes these frames with the
  engine's own `CDemoFile` functions.
- **Events and poses** are kept in memory until the recording stops. Then a worker thread reads the demo, lets
  libtfdemo's entity pose splice write the poses into the engine's entity messages, inserts a packet frame with
  `svc_GameEvent` messages after the engine's frames of each event's tick, and replaces the demo through a temp file.

`core/` knows nothing of SourceMod: the engine is behind the `DemoEngine` interface and files are behind `DemoFiles`,
so the unit tests drive the recorder and the rewriter with fakes. The header comments of `core/recorder.h`,
`core/rewrite.h` and `core/rewriter.h` describe the details.

The result enums of `core/recorder.h` have the same numbers as the enums of `demo-add-data.inc`, so the natives return
them unchanged. Change both together.

## Building

The extension builds with AMBuild for x86 and x86_64: on Linux with clang, on Windows with MSVC. One build is for one
system.

### Dependencies

- On Linux: clang, and `gcc-multilib` and `g++-multilib` for the 32-bit build
- On Windows: Visual Studio 2022 with the C++ workload (MSVC); AMBuild finds it by itself
- Python 3 with [AMBuild](https://github.com/alliedmodders/ambuild) 2.2 or later
- [SourceMod](https://github.com/alliedmodders/sourcemod) on the `1.12-dev` branch, with its submodules
- [Metamod:Source](https://github.com/alliedmodders/metamod-source) on the `1.12-dev` branch
- [hl2sdk](https://github.com/alliedmodders/hl2sdk) on the `tf2` branch, in a folder named `hl2sdk-tf2`
- the source tarball of [tf-demo-parser-cpp](https://github.com/davenonymous/tf-demo-parser-cpp) 1.3.0 (libtfdemo),
  unpacked into a folder named `tfdemo`

The CI workflow `.github/workflows/ci.yml` pins the exact commits it builds against. Use the same ones to reproduce a
release build.

### Configure and build

From the directory that holds the checkouts side by side (`sourcemod/`, `metamod/`, `hl2sdk-tf2/`, `tfdemo/` and
`tf2-demo-add-data/`), on Linux:

```sh
export CC=clang CXX=clang++
mkdir build && cd build
python ../tf2-demo-add-data/extension/configure.py --enable-optimize --targets=x86,x86_64 \
  --hl2sdk-root=.. --sm-path=../sourcemod --mms-path=../metamod --tfdemo-path=../tfdemo
ambuild
```

| Option              | Meaning                                                   |
|---------------------|-----------------------------------------------------------|
| `--hl2sdk-root`     | The folder that holds `hl2sdk-tf2`.                       |
| `--sm-path`         | The SourceMod checkout.                                   |
| `--mms-path`        | The Metamod:Source checkout.                              |
| `--tfdemo-path`     | The unpacked tf-demo-parser-cpp source tarball.           |
| `--targets`         | Architectures, separated by commas. Default `x86,x86_64`. |
| `--enable-optimize` | Optimized build.                                          |
| `--enable-debug`    | Debug symbols.                                            |

On Windows, run the same `configure.py` and `ambuild` without setting `CC` and `CXX`, in any shell; Git Bash takes the
commands as they are.

The build writes `demoadddata.ext.2.tf2/<system>-<arch>/demoadddata.ext.2.tf2.so` (`.dll` on Windows) and the unit
tests `tests/demoadddata-tests-<arch>/<system>-<arch>/demoadddata-tests-<arch>` (`.exe` on Windows), where `<system>`
is `linux` or `windows`.

The binary exports only `GetSMExtAPI` and `CreateInterface_MMS` (on Linux by `extension/exports.map`, on Windows by
SourceMod's `smsdk_ext.cpp`) and links the C++ runtime statically. CI checks the exports, that the Linux binary needs at
most glibc 2.35, and that the Windows binary loads no DLL but `KERNEL32.dll`.

### Installing a build

Copy the 32-bit binary to `addons/sourcemod/extensions/`, the 64-bit one to `addons/sourcemod/extensions/x64/`, and
`gamedata/demo-add-data.games.txt` to `addons/sourcemod/gamedata/`.

### Gamedata

The Linux entries of `gamedata/demo-add-data.games.txt` are symbol names, which SourceMod looks up itself. The Windows
signatures are computed by `gamedata-check` of [mm-gamedata-recipes](https://github.com/etf2l/mm-gamedata-recipes) from
the recipes in `gamedata/demo-add-data.games.recipes.toml`, with the Linux binaries of the same TF2 build as the guide.
Do not edit them by hand. To compute them anew, with the server binaries of a TF2 build in `<server-dir>` (its
`scripts/fetch-binaries.sh` downloads them):

```sh
gamedata-check --write <server-dir> gamedata/demo-add-data.games.txt
```

After a TF2 update, the workflow `.github/workflows/tf2-update.yml`, started by the TF2 Update Trigger app, opens a pull
request with the new values. Its recipes, and how to write one, are explained in mm-gamedata-recipes' documentation.

## Testing

### Unit tests

Run the test program of each architecture after building:

```sh
tests/demoadddata-tests-x86/linux-x86/demoadddata-tests-x86
tests/demoadddata-tests-x86_64/linux-x86_64/demoadddata-tests-x86_64
```

On Windows, the programs are `tests/demoadddata-tests-<arch>/windows-<arch>/demoadddata-tests-<arch>.exe`.

It prints the number of checks and failures and exits non-zero when a check fails. The tests cover `core/`: names,
tables, the encoding of records bit by bit as the game client reads it, the recorder through a real recording's frame
sequence, the rewrite, and the rewriter's threading and file handling.

### End-to-end test

`t/e2e.t` runs against a live TF2 server. It drives the server over RCON while SourceTV records, then reads the demos
back and checks every feature: records, client records, stateful tables, late loads, too many tables, map changes,
events, failed and dropped rewrites, unloads, poses and the shared helpers. A run takes about two minutes.

The server needs:

- SourceTV enabled, with its bot connected, and allowed to record;
- the extension with its gamedata, and the test plugin `tests/demo-add-data-test/` compiled with `scripting/include/`;
- the maps `cp_badlands`, which it runs, and `cp_sunshine`;
- no players and no bots, and RCON on its game port.

The test needs Perl 5.36 and the modules `Games::TF2::Demo`, `Object::Pad`, `Test2::V0`, `Capture::Tiny`,
`Syntax::Keyword::Defer` and `Readonly`. Point it at the server with environment variables:

| Variable                      | Meaning                                                                        | Default                           |
|-------------------------------|--------------------------------------------------------------------------------|-----------------------------------|
| `DEMO_ADD_DATA_E2E_HOST`      | RCON host                                                                      | `127.0.0.1`                       |
| `DEMO_ADD_DATA_E2E_PORT`      | RCON port                                                                      | `27915`                           |
| `DEMO_ADD_DATA_E2E_PASSWORD`  | RCON password                                                                  | `tf2dev`                          |
| `DEMO_ADD_DATA_E2E_CONTAINER` | The server's Docker container; demos are copied out with `docker cp`           | unset                             |
| `DEMO_ADD_DATA_E2E_DEMOS`     | The host directory that is the server's `tf/demos`, when there is no container | `server/demos/` in the repository |

```sh
DEMO_ADD_DATA_E2E_PORT=27015 DEMO_ADD_DATA_E2E_PASSWORD=secret \
DEMO_ADD_DATA_E2E_CONTAINER=tf2 prove -v t/e2e.t
```

The POD at the end of `t/e2e.t` lists every check.

The test runs against Windows servers as well: start the server with `+tv_enable 1` and point
`DEMO_ADD_DATA_E2E_DEMOS` at a path from which the test machine reads the server's `tf/demos`. CI runs it on Linux only.

### SourcePawn lint

The include files and the test plugin are checked with `pawncritic` and formatted with `pawntidy` from
[sourcepawn-tools](https://github.com/davenonymous/sourcepawn-tools):

```sh
pawncritic scripting tests
pawntidy --check scripting tests
```

## Continuous integration

`.github/workflows/ci.yml` runs on every push, pull request and manual start:

| Job             | What it does                                                                                                                                                    |
|-----------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------|
| Lint            | `pawncritic` and `pawntidy --check` on `scripting/` and `tests/`.                                                                                               |
| Gamedata        | Checks `gamedata/demo-add-data.games.txt` against the current TF2 build with mm-gamedata-recipes' action: fails when a Windows signature no longer matches.     |
| Build (linux)   | Builds both architectures with clang against pinned commits, checks exports and the glibc version, runs the unit tests and packs the Linux archive.             |
| Build (windows) | Builds both architectures with MSVC against the same commits, checks exports and the DLLs the binaries load, runs the unit tests and packs the Windows archive. |
| End-to-end test | Starts a 32-bit Linux TF2 server with the packed extension and the test plugin, and runs `t/e2e.t`.                                                             |
| Release         | Only for pushed `v*` tags, after the other jobs passed: publishes both archives as a GitHub release.                                                            |

`.github/workflows/tf2-update.yml` runs when the TF2 Update Trigger app starts it after a TF2 update, or by hand: it
computes the gamedata of the new build and opens one pull request with the values that changed. CI does not run on
that pull request (it is opened with the workflow's own token); it runs on the branch after the merge. The repository
needs the setting "Allow GitHub Actions to create and approve pull requests".

## Making a release

1. Set the new version in `SMEXT_CONF_VERSION` in `extension/src/smsdk_config.h`.
2. Commit, then tag the commit `v<version>`, for example `v1.1.0`, and push the tag.
3. CI builds, tests and publishes `tf2-demo-add-data-v<version>-linux.tar.gz` and
   `tf2-demo-add-data-v<version>-windows.zip`. The release job fails if the tag does not match `SMEXT_CONF_VERSION`.

## Changing the API

- Keep `scripting/include/demo-add-data.inc`, its `MarkNativeAsOptional` list and the native table in
  `extension/src/sm/natives.cpp` in sync.
- Keep the result enums of the include and of `core/recorder.h` numbered alike.
- Add a command for the new feature to the test plugin and a check to `t/e2e.t`.
- Update the user documentation in `docs/` and, where it changes what the extension can do, the `README.md`.
