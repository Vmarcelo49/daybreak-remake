# Developing Higurashi Daybreak — Remake

For players, see [README.md](README.md). This is an open-source remake and reverse-engineering project for
**Higurashi Daybreak**. The product is written in **C++17** with **SDL3 and WebGPU**, and builds for Linux, Windows
and the browser.

## Project status

**Playable locally.** With your own copy of the game, you can play story and versus from the
title to the results.

Combat runs on a reconstructed simulation of the original. How closely it matches the original
at runtime has not been verified.

| Area | State |
|---|---|
| Combat, CPU, match rules | Run on the vendored reference core for all 46 character and weapon combos. |
| Story mode | Implemented: dialogue, ladder, retry, game over, endings and staff roll. |
| Language | Menus and HUD in English or Japanese. Story dialogue is still Japanese. |
| Texture packs | Optional PNG packs are read from beside the executable. No pack is published yet. |
| Linux, Windows | Build and package. Release CI builds both when `VERSION` changes; ordinary changes get a path-filtered native build/test check. |
| Web | Builds, fights and finishes a match; the round's end is part of the match group since #88. A manual, bounded build-only check covers compilation and linking; no push-triggered web job ([`docs/BUILD-web.md`](docs/BUILD-web.md)). |
| Multiplayer | Local, LAN and online for 2 to 4 players, in teams of two or as a duel of one against one, with rollback and Linux and Windows together. In testing: first real-network playtest 2026-11-04. |
| macOS | Not attempted. |

This is not an exhaustive bug list. The current direction is in
[`docs/DIRECTION.md`](docs/DIRECTION.md); open bugs and current work are GitHub issues.
Read [`AGENTS.md`](AGENTS.md) before changing anything: it is the map and enforcement point.
Historical plans and work reports are in `docs/archive/`, not current work orders.

## Repository layout

```
src/            the product (C++17, SDL3 + WebGPU)
  app/          entry points, app state and the per-area blocks main.cpp is split into
  battle/       the simulation wrapper, its interface and the battle-side rules
  battle/core/  the vendored reference simulation, byte-pinned; changes are in PATCHES.md
  hud/          HUD composition, its value bridge and the pause overlay layout
  frontend/     screens, front-end state, launch and the result quote/title
  ui/           sprite batch, bitmap font, CJK text and captions
  camera/       the stateful arena camera and its pure view-projection math
  render/       scene rendering, debug primitives and the effect/shadow tables
  gpu/          webgpu.h only: instance, adapter, device, swapchain, buffers
  platform/     SDL3 only, the one surface seam, and the updater's HTTP client
  update/       the updater's building blocks: version, manifests, archive readers, crypto
  assets/       .X / .cnv / .dat decoding and scene assembly
  audio/ input/ movie/ physics/ settings/ shaders/   as named
tests/          the host test suite (CTest), scripts and fixtures
tools/          harness, launch_original.sh, asset-tools, hook-tracer, audit and release tools
docs/           one documentation tree; closed plans in docs/archive/
research/       the reverse-engineering corpus; research/evidence/ holds the banks
cmake/ scripts/ package/ webdelivery/ assets/
server/         the rendezvous server for online room codes, in Go
CMakeLists.txt  build.sh  VERSION  README.md  DEVELOPMENT.md  AGENTS.md  LICENSE
```

`docs/PATHS.md` maps every path the reorganization moved. Start at
[`docs/overview.md`](docs/overview.md) for the research half and
[`docs/decisions.md`](docs/decisions.md) for the product's binding decisions.

## Build

Prerequisites: `cmake` (3.20+), `ninja`, `curl`, `unzip` and a C++17 compiler. Per target,
additionally: **Linux** — the SDL3 development package and a Vulkan driver; **Windows** —
`x86_64-w64-mingw32-g++` (SDL3 itself is fetched); **web** — the Emscripten SDK. SDL3 is the
only dependency that is not fetched for you, and only on Linux, where the distribution
package is normally the right one.

```bash
./build.sh deps      # once: pinned third-party sources (needs network)
./build.sh linux     # native Linux
./build.sh windows   # Windows x64 via MinGW-w64 (cross-compiled from Linux)
./build.sh web       # Emscripten (needs emsdk; EMSDK=... to override ~/emsdk)
./build.sh all
```

The game data is the user's own copy: the repository never ships the game's files.

```bash
./build/linux/daybreak --install=/path/to/Higurashi-Daybreak --screen=title
python3 -m http.server 8177 -d build/web     # then open http://127.0.0.1:8177/daybreak.html
```

With no asset argument the demo draws a spinning triangle. With one it loads the game's real
assets, and `--out` renders offscreen and writes a PPM, which is how it is verified without a
display:

```bash
./build/linux/daybreak --stage=<data/stageNN> --camera=player --out=stage.ppm --size=400
./build/linux/daybreak --character=<data/akane:0> --anim=2 --frames=30 --out=char.ppm
./build/linux/daybreak --weapon=<data/item/05.X> --out=weapon.ppm
./build/linux/daybreak --effect=<data/effect/01.X> --out=effect.ppm
./build/linux/daybreak --stage=<data/stage21> --camera=arena --out=arena.ppm
./build/linux/daybreak --character=<data/akane:0> --hud-test --out=hud.ppm
./build/linux/daybreak --audio-test
./build/linux/daybreak --input-test
./build/linux/daybreak --install=<game-dir> --screen=title --out=title.ppm --frames=30
./build/linux/daybreak --list                    # what a spec loads, then exit
```

Platform guides: [`docs/BUILD-linux.md`](docs/BUILD-linux.md),
[`docs/BUILD-windows.md`](docs/BUILD-windows.md), [`docs/BUILD-web.md`](docs/BUILD-web.md).

### Tests and verification

```bash
ctest --test-dir build/linux --output-on-failure              # the default tier
ctest --test-dir build/linux -L slow --output-on-failure      # before a release
```

The suite is split by the wall time a test structurally needs. The default tier is the
per-change set and takes a few minutes; the `slow` label marks the tests whose cost is
their subject — the three online tests (an online capture is throttled to the frame rate, so
the flow's own duration is the wall time), the full rollback pixel matrix, and the
whole-roster/all-models audits. Every test also has a hard timeout, so a hang fails the run
instead of holding it. The label list lives in `CMakeLists.txt` beside the tests.

Read CTest's own summary rather than a count in a document. Tests that need the game install
skip themselves (exit 77) on a checkout without one; the release checklist is
[`docs/RELEASE-CHECKLIST.md`](docs/RELEASE-CHECKLIST.md), which also documents the full
command set and the current status.

#### Run what you touched

Every test also carries the **area** its subject lives in, so a menu change runs the menu
tests and not the rollback and renderer sweeps:

```bash
ctest --test-dir build/linux -L frontend -LE slow    # a menu change
```

| Area | Protects |
|---|---|
| `frontend` | `src/frontend`: title, selection, stage page, options, story screens, result, the online menus |
| `hud` | `src/hud`, and the caption/text drawing beside it |
| `battle` | `src/battle`, `src/battle/core`, the fight's camera and physics |
| `net` | `src/net`, `server/`, lobby, room codes, online play |
| `render` | `src/render` and the captures that pin each technique |
| `data` | `src/assets`, delivery, paths, texture packs |
| `settings` | `src/settings` and the Options persistence seam |
| `platform` | input, audio, the launcher, tooling |

A test may carry more than one area — rollback work is `battle` and `net`, and the online
walk drives the netplay menu — and `slow` is orthogonal to all of them. `-L` takes a regular
expression, so a change that spans areas runs them together (`-L "frontend|hud"`: 29 tests),
and `CMakeLists.txt` warns at configure time when a test carries no area at all, so a new
test cannot quietly fall outside every selection.

All scripted, headless, capture and bounded `--frames` runs are silent by default. CTest also
forces SDL's dummy audio driver for its tests and their child processes. Use `--no-audio` on
any launch that should not make sound; `--with-audio` is only for an intentional listening
test, and neither flag changes saved volumes.

`tools/fingerprints.sh` prints the simulation and capture hashes to compare across a refactor.

### Continuous integration

Changing `VERSION` on `main` runs [`.github/workflows/build.yml`](.github/workflows/build.yml):
it builds Linux and Windows, runs Linux tests without game data, and keeps the packages as
workflow artifacts. Web is not built there. A separate **manual** workflow,
[`.github/workflows/web-build-check.yml`](.github/workflows/web-build-check.yml), does a
bounded build-only Debug compile and link of a fresh tree with verbose logs and a hard
timeout; it uploads no artifact and proves no browser behaviour. Run the release build
by hand with `gh workflow run build.yml`, or the web check with
`gh workflow run web-build-check.yml` (both also work locally; see
[`docs/BUILD-web.md`](docs/BUILD-web.md)).
These version-triggered jobs are build, package and data-free-test checks; they are
**not** the playable authority. That authority is the install-backed local checklist
([`docs/RELEASE-CHECKLIST.md`](docs/RELEASE-CHECKLIST.md), §2b and §3), which a runner
without game data cannot perform.

A third workflow covers **ordinary changes**:
[`.github/workflows/native-check.yml`](.github/workflows/native-check.yml) runs on a
`pull_request` targeting `main` (plus a manual trigger), path-filtered to build/test
inputs: `src/**`, `tests/**`, `cmake/**`, `CMakeLists.txt`, `build.sh`,
`scripts/fetch_deps.sh`, `scripts/native_check.py`, `assets/**`, `tools/**`,
`webdelivery/**`, `package/**` and the workflow itself. The four non-src patterns
are real inputs: CMake's caption-font and install rules read `assets/**` and `package/**`,
`tools/` has a built target, and `web_delivery_test` imports `webdelivery/**`.
`VERSION` is a deliberate exclusion — a bump already triggers both release
workflows. Direct pushes to `main` are also deliberately not auto-triggered: that
would duplicate the PR run on every merge; use the manual trigger when needed.
It builds Linux once with no release flags, then runs an explicit set of data-free
tests through [`scripts/native_check.py`](scripts/native_check.py). The wrapper
refuses a filter that matches zero tests, a missing/renamed test, any skip (exit 77)
and any failure: CTest alone prints "No tests were found!!!" for an empty filter and
"100% tests passed" for a skipped suite. It packages nothing, uploads nothing,
reads no game data and makes no install-backed or gameplay claim — green means only
that the native tree compiled and the selected data-free tests executed and passed.

Cost and limits: on this machine, from a tracked-only data-free tree with a warm
third-party cache and system SDL3, configure+build took **79 s** and the 13-test
guard **4 s** (CTest's own total: 4.21 s) — about **83 s of local build+test time**.
That is not the hosted job time: a hosted run also checks out, installs apt packages,
restores caches and may build the pinned SDL3, and no run was dispatched, so the
hosted duration is unmeasured. A cold cache adds that SDL3 source build (same step
and cache key as `build.yml`). One ubuntu-24.04 runner per run, with a hard
25-minute job cap, and concurrency cancels superseded runs on the same ref. Runner
availability is a prerequisite, not a given: the release jobs in issue #127 did not
start because of the account's GitHub billing lock, and this check needs the same
access. No workflow was dispatched and no repository setting was changed to add it.

### The Linux release package

A user does not build anything: `scripts/package_linux.sh` stages and archives
`build/package/daybreak-<version>-linux-x86_64.tar.gz` through the install rules in
`CMakeLists.txt` — the executable, the two libraries it needs (wgpu-native, SDL3), the caption
fonts, the third-party notices, the `daybreak` launcher and
[`package/README-LINUX.md`](package/README-LINUX.md). The launcher finds the player's own game
folder (`--install=`, `$DAYBREAK_INSTALL`, the folder the binary remembered in its settings
file, then conventional locations) and boots the title screen; the binary remembers the folder
a run opens, so a direct run starts from the same place (issue #36,
[`docs/USER-SETTINGS.md`](docs/USER-SETTINGS.md)). The script also proves the two release
claims: nothing under a game-data path is in the artifact, and `ldd` resolves every library
inside the package or from the base system — never `third_party/` or the build tree.
`tests/launcher_test.sh` covers the launcher's search order, the choice it reads out of the
settings file, its one-time migration of a retired `install.conf` and its failure messages
without a device. The packaged binary is named `daybreak-bin` because the launcher owns the
name `daybreak`.

### The update manifest and release signing

A release that ships the updater also carries the files it checks against
([`docs/AUTO-UPDATE.md`](docs/AUTO-UPDATE.md)):

* `tools/package_manifest.py` writes and checks `package-manifest.txt`, the list of files a
  package owns, which both packaging scripts call.
* `tools/make_update_manifest.py` turns the two release archives into `update-manifest.txt`,
  after proving each archive against the manifest inside it.
* `tools/release_sign/` is the offline Ed25519 signing tool, built as
  `build/linux/release_sign`; the owner runs it locally, and the private key never reaches
  the repository or CI.

## Implementation notes

Two rules keep the graphics backend swappable, and they are the whole point of the split:

1. **`gpu/` includes nothing but `webgpu.h`.** No Dawn or wgpu-native header appears outside
   the build system, so choosing an implementation stays a build decision.
2. **`platform/` knows nothing about WebGPU**, except `src/platform/surface.{h,cpp}`, which exists
   to be the one place they meet.

`render/` is a deliberate third exception: building render pipelines is not something `gpu/`
wraps, so it includes `webgpu.h` and consumes the asset layer's `xm::DrawUniform` /
`xm::wgpuVertexLayout()` contract.

| Target | Implementation | Chosen by |
|---|---|---|
| Linux, Windows | wgpu-native (prebuilt) | `third_party/webgpu` |
| Web | emdawnwebgpu (official Dawn port) | switched automatically by `emcmake` |

Both are the same C API. The real differences live in `src/gpu/gpu.cpp` (wgpu-native returns a
present status, Dawn returns `void`) and in surface creation; the web has no present call at
all, because the browser composites the canvas on the next animation frame, which is exactly
when SDL3's iterate callback runs.

Live gameplay and the front end use **60 Hz** simulation ticks independent of render
frequency. The host samples devices once per render, queues input transitions (including taps
completed between polls) and consumes each edge once on a tick; catch-up is capped at eight
ticks per render. Deterministic `--out` captures deliberately keep one update per capture frame
and an explicit `--dt`, with interpolation disabled, so historical recipes stay byte-identical.
FIFO present pacing is selected whenever the platform offers it.

`.X`, `.cnv` and `.dat` are read through one seam (`src/assets/asset_source.*`): **the
install's `daybreakXX.dat` bundles first, the filesystem second**. An install is found from
whichever asset path the command line already carries, or named with `--install=<dir>`. The
original files are read as shipped; there is no asset conversion pipeline.

WGSL is embedded in the binary (`src/shaders/*_wgsl.h`) rather than loaded from a file, so
every target uses the same shader source.

## Playing a match

`--match` runs the real game on the vendored core: combat, the CPU, the match rules, the HUD
values and the camera all come from `src/battle/core/`.

```bash
./build/linux/daybreak --headless --match --install=<game-dir> \
  --stage=<game-dir>/data/stage21 \
  --sim-roster=<game-dir>/data/rika@0,<game-dir>/data/takano@0,<game-dir>/data/rena@0,<game-dir>/data/mion@0 \
  --script=research/evidence/parity-baseline/scripts/melee.txt --frames=150 --out=match.ppm --size=400
```

- `--script=<file>` drives P1 with the DX9 visual-suite format; without it P1 is live device
  input. `--script2=<file>` drives P2; without it P2 takes no input, which is what the DX9
  scene passes. The banked scripts are under `research/evidence/parity-baseline/scripts/`.
- Spawns come from the stage's `env.dat`. The old `--spawn` / `--spawn2` overrides were removed
  with the hand-written combat path and are no longer accepted by the binary.
- `DAYBREAK_CAMINFO=1` prints the trace the banked DX9 logs hold, field for field, so
  `tests/compare_match_traces.py` can diff a run against
  `research/evidence/parity-baseline/logs/`.
- `DAYBREAK_INPUT_TRACE=1` logs every gamepad button event with the player it reached. Pad
  connections, the player each pad became and refused opens are always logged, in
  `daybreak.log` when there is no console (issue #102).
- `--headless` needs no display and still renders on the real GPU.
- `--plan=<file>`, `--debug-keys=`, `--special-mode=`, `--view-fighter=` and `--hash-log=` run what
  `simctl` ran and show it from any fighter. F1 to F8 are live in a battle: see `docs/DEBUG-KEYS.md`,
  and the `combo-test` skill for testing a combo.

## The research half

The repository also holds the reverse-engineering corpus under `research/`: decompiled
functions, symbols, extraction phases and the evidence banks. Nothing there runs the game.
Start at [`docs/overview.md`](docs/overview.md) and [`docs/pipeline.md`](docs/pipeline.md);
`python3 research/tools/coverage_report.py` reports coverage, and `research/recomp/` is
generated output that is never hand-edited.

## License

See [`LICENSE`](LICENSE). The original game's engine, art, audio and story are the property of
Twilight Frontier and 07th Expansion; this project ships none of them.
