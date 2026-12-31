**Clean sound, and updates that install themselves.** This release fixes a click that opened every
effect and voice, corrects the colors of the videos, and makes the game update on its own.

You need your own copy of Higurashi Daybreak. This download contains none of the game's files.

**Online: everyone has to update.** 1.5.0 cannot play with 1.4.0 or older.

## Install

1. The game offers this update when it starts: choose **Update**. Or download the file for
   your system below.
2. Extract it into your game folder, the one with `daybreak00.dat`, replacing the previous version.
3. Open `DaybreakRemake.exe` on Windows, or `daybreak` on Linux. If your file manager shows
   `daybreak` as text, open `daybreak-bin`.

Linux needs glibc 2.38 or newer, such as Ubuntu 24.04, and a Vulkan driver. Your original game
is not changed.

## What's new since 1.4.0

### Updates install themselves

- **From 1.5.0 on, the game downloads and installs a new version by itself** from the title screen,
  and restarts. It never interrupts a match, the story or an online room.
- Back or Esc cancels the download. The game tries again the next time you open it.
- To turn updates off, use Options → GENERAL → UPDATES. "Skip this version" is gone.
- Without a connection, or if an update fails, the game still opens and plays.

### Sound

- **Fixed a click at the start of every sound effect and voice.** It was loudest in the menus.
- **Menu sounds no longer cut each other off.**
- Effects and music now play at the original's levels. If you had turned effects down because the
  menus were too loud, try turning them back up.

### Other fixes

- **The videos show the right colors.**
- **Rika's scythe fires its six crystals** at full charge, and they are drawn correctly.
- Some other projectiles are no longer darkened by the stage's light.
- **No more freeze when you confirm the teams** and go to the stage selection. It was worst in English.

## What to expect

- **Installing an update on Windows was not tested from start to finish.** If one fails, download the
  file below by hand and tell us.
- Online is still in testing; the remaining problems are in the repository's open issues.
- **The web build was not played.** Treat the browser version as experimental.
- Combat is a reconstruction, so some moves or timing may differ from the original.

## Report a problem

[Open a test report](https://github.com/Vmarcelo49/daybreak-remake/issues/new?template=test-report.md) and attach `daybreak.log`, plus `daybreak-previous.log` after a crash:

- Windows: `%APPDATA%\daybreak-decomp\`
- Linux: `~/.config/daybreak-decomp/`
