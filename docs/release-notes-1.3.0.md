**Smoother with vsync, and no more crash when you minimize.** This release fixes two problems
players reported on Windows, adds vsync and FPS limit settings so you no longer need your graphics
driver's panel, sorts Options into tabs, and can show what you are playing on Discord.

You need your own copy of Higurashi Daybreak. This download contains none of the game's files.

## Install

1. The game offers this update when it starts: choose **Update**. Or download the file for
   your system below.
2. Extract it into your game folder, the one with `daybreak00.dat`, replacing the previous version.
3. Open `DaybreakRemake.exe` on Windows, or `daybreak` on Linux. If your file manager shows
   `daybreak` as text, open `daybreak-bin`.

Linux needs glibc 2.38 or newer, such as Ubuntu 24.04, and a Vulkan driver. Your original game
is not changed.

## What's new since 1.2.0

### Fixes

- **Minimizing no longer closes the game.** Minimizing the window or pressing Win + D on Windows
  ended the game with `surface texture not acquired (status 4)` (#130). The game now keeps running
  while minimized, including an online match, and draws again when you come back.
- **Movement is even with vsync.** On some systems everything seemed to teleport while the FPS
  counter looked right. If you turned vsync off in the NVIDIA app because of this, you can set it
  back to default.

### Options

- **VSYNC** can be turned off: the game responds faster, but the picture can tear.
- **FPS LIMIT** sets the most frames drawn per second, from 60 to 360 in the menu. If you turn
  vsync off, pick a limit too, or your graphics card will draw thousands of frames for nothing.
  Game speed never changes.
- **Options has tabs:** GRAPHICS, DISPLAY, SOUND and GENERAL. The first row picks the tab.
- Your settings carry over, with vsync on and no FPS limit, as before.

### Discord status

- **Your Discord profile can show the mode and the fighters you are playing.** It is on by default
  and needs the Discord program running on the same computer. It never shows a room code, your
  player name or an address. Turn it off in Options → GENERAL → DISCORD STATUS.

### Under the hood

- The log now ends with the spread of the frame times and the display's refresh rate, which helps
  with reports about smoothness.
- Combat is unchanged: the regression fingerprints are the same ones 1.2.0 shipped.

## What to expect

- **The minimize fix was tested by simulating the failure,** not on a Windows PC of our own. Tell us
  if it still happens.
- **The Discord status was tested against a stand-in,** not the real Discord program.
- **The web build compiles, but was not played.** Treat the browser version as experimental.
- Online is still in testing; the remaining problems are in the repository's open issues.
- Combat is a reconstruction, so some moves or timing may differ from the original.

## Report a problem

[Open a test report](https://github.com/Vmarcelo49/daybreak-remake/issues/new?template=test-report.md) and attach `daybreak.log`, plus `daybreak-previous.log` after a crash:

- Windows: `%APPDATA%\daybreak-decomp\`
- Linux: `~/.config/daybreak-decomp/`

## SHA-256

```
f12ca96b42a3d36ac1248d91abc23e6d4e3329db4d96bc8e65555355baa047d6  daybreak-1.3.0-linux-x86_64.tar.gz
5295f8bb07ccecc5bf419b74fcd83d88a568e1179b3500b0b12bf43e5bc84501  daybreak-1.3.0-193be328-windows-x86_64.zip
```
