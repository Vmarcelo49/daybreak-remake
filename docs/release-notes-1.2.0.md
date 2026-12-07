**A new visual option: a screen filter for the battle.** The 3D frame can now be softened,
outlined and graded in one post-processing pass — background blur behind the farthest fighter,
aerial haze, an anti-aliased depth outline, glow, a colour grade and a vignette. It is off by
default, and with it off the game renders exactly as it did in 1.1.0. Menus and HUD are never
filtered.

You need your own copy of Higurashi Daybreak. This download contains none of the game's files.

## Install

1. The game offers this update when it starts: choose **Update**. Or download the file for
   your system below.
2. Extract it into your game folder, the one with `daybreak00.dat`, replacing the previous version.
3. Open `DaybreakRemake.exe` on Windows, or `daybreak` on Linux. If your file manager shows
   `daybreak` as text, open `daybreak-bin`.

Linux needs glibc 2.38 or newer, such as Ubuntu 24.04, and a Vulkan driver. Your original game
is not changed.

## What's new since 1.1.0

### Screen filter

- **Options gains a SCREEN FILTER row: off, anime, soft or crisp.** It applies live, like the
  toon-rendering and shadow rows, and is stored in your settings (your file migrates from version
  9 to 10 with the filter off). Off is the default and renders straight as before.
- **The filter is a port addition, not the original's look.** The original has no counterpart to
  it; the presets (background softening, haze, depth outline, glow, colour grade, vignette) are
  this port's own rule. The measured cost on the owner's GPU is about 0.09 ms per frame at 720p,
  0.13 ms at 1080p and 0.46 ms at 4K.
- **A `--post=<spec>` command-line flag** picks a preset or tunes single fields for one run.

### Under the hood

- The capture harness can compose one character on a stage's first spawn (`--stage` plus
  `--character`) and frame it from the front (`--camera=charfront`), which is how the filter's
  captures were made.
- With the filter off — the default — the regression fingerprints are unchanged from 2026-11-04:
  the simulation hashes and the title/selection/battle pixel hashes are the same ones 1.1.0 shipped.

## What to expect

- **The filter row has not been exercised in a played window.** The captures verify the rendered
  result, but switching the row mid-match in an interactive session was not verified.
- **The web build was not tested with this change.** Treat the browser version as experimental.
- Online is still in testing, as in 1.1.0: it has been played between two real PCs, but the
  remaining problems are tracked in the repository's open issues.
- Combat is a reconstruction, so some moves or timing may differ from the original.

## Report a problem

[Open a test report](https://github.com/Vmarcelo49/daybreak-remake/issues/new?template=test-report.md) and attach `daybreak.log`, plus `daybreak-previous.log` after a crash:

- Windows: `%APPDATA%\daybreak-decomp\`
- Linux: `~/.config/daybreak-decomp/`

## SHA-256

```
9089478211df46460bca452b835e5fe742e63e2bbb299f33bd967fcbfd3d6217  daybreak-1.2.0-linux-x86_64.tar.gz
5e49af44992efa8ef72abe705b2e9d3fc908e77e065bd289d622ba29e2ebd329  daybreak-1.2.0-b709ad1-windows-x86_64.zip
```