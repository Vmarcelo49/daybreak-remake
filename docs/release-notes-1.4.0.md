**1 VS 1 duels, and online matches that no longer fall apart.** This release adds duels, locally and
online, and fixes several problems that closed rooms, voided matches or froze the screen.

You need your own copy of Higurashi Daybreak. This download contains none of the game's files.

**Online: everyone has to update.** 1.4.0 cannot play with 1.3.0 or older.

## Install

1. The game offers this update when it starts: choose **Update**. Or download the file for
   your system below.
2. Extract it into your game folder, the one with `daybreak00.dat`, replacing the previous version.
3. Open `DaybreakRemake.exe` on Windows, or `daybreak` on Linux. If your file manager shows
   `daybreak` as text, open `daybreak-bin`.

Linux needs glibc 2.38 or newer, such as Ubuntu 24.04, and a Vulkan driver. Your original game
is not changed.

## What's new since 1.3.0

### 1 VS 1 duels

- **One fighter a side.** Press left or right on the title's VERSUS row, or on HOST A ROOM in the
  online menu, to switch between 2 VS 2 and 1 VS 1. A duel room holds two players.
- Duels are an addition of this remake: the original game always fields four fighters.

### Online

- **The room no longer closes by itself with "Too many tries".** This happened to hosts with vsync
  off or a frame rate above about 180.
- **A player who leaves no longer voids the match.** A computer player takes their fighter, and the
  others now get the result.
- **Fixed a guest getting stuck before the next match** when the host was back in the room first.
- **The selection and result screens no longer stay frozen** when a player cannot be reached. After
  15 seconds the game moves on.
- **Leaving as a match starts no longer leaves the room stuck.**
- Leaving or closing the game tells the others at once, so the match does not freeze for about five
  seconds.
- "Could not reach every player" now returns to the room instead of closing it.
- A versus match on one machine no longer behaves as an online one after you leave an online match.

### Other fixes

- The hypermode aura now shows on all four fighters, not only the blue team.
- The result screen plays the losing music to whoever lost, on any panel.
- The camera follows your own fighter in a new match, even if you ended the last one knocked out.
- The fighters keep moving behind the result screen.
- On character selection, a controller keeps its first PLAYER panel.
- Rika and Rena say the right line when picked with their third weapon.
- In story mode, "Return to selection" goes back to the team choice.

## What to expect

- **The online fixes were tested on one computer,** with simulated delay and packet loss, not between
  real networks. Tell us what still goes wrong.
- **Duels were not tested with physical controllers,** and the online ones only on one computer.
- **The web build compiles, but was not played.** Treat the browser version as experimental.
- Online is still in testing; the remaining problems are in the repository's open issues.
- Combat is a reconstruction, so some moves or timing may differ from the original.

## Report a problem

[Open a test report](https://github.com/Vmarcelo49/daybreak-remake/issues/new?template=test-report.md) and attach `daybreak.log`, plus `daybreak-previous.log` after a crash:

- Windows: `%APPDATA%\daybreak-decomp\`
- Linux: `~/.config/daybreak-decomp/`
