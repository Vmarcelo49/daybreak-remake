#!/usr/bin/env python3
"""The title's update notice, driven with real input, and the screen captures (issue #100).

A menu script presses the same edges the pad and keyboard produce. An available update must
open the update screen with no input; cancelling it returns to a title that does not start it
again and whose menu works. The manual notice takes the input, goes back up to the menu, and
its release page is logged instead of opened (the test build's SDL_OpenURL stub).

Also captures the update screen's four phases and its failure panel, in English and
Japanese, under build/captures/update-*.png.

    update_screens_test.py <daybreak_e2e> <source dir>
"""
import os
import shutil
import subprocess
import sys
import tempfile
import zlib
import struct
from pathlib import Path

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS))
import update_e2e_fixtures as fixtures  # noqa: E402
import update_no_network_test as no_network  # noqa: E402

SKIP = 77
CAPTURES = Path(__file__).resolve().parent.parent / "build" / "captures"
NOTICE_URL = "https://github.com/Vmarcelo49/daybreak-remake/releases"


def ppm_to_png(ppm, png):
    data = Path(ppm).read_bytes()
    parts = data.split(b"\n", 3)
    width, height = map(int, parts[1].split())
    pixels = parts[3]
    raw = b"".join(b"\x00" + pixels[y * width * 3:(y + 1) * width * 3]
                   for y in range(height))

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload +
                struct.pack(">I", zlib.crc32(tag + payload) & 0xffffffff))

    Path(png).write_bytes(b"\x89PNG\r\n\x1a\n" +
                          chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2,
                                                     0, 0, 0)) +
                          chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def run(install, binary, script, out, language=None, result="available", frames=40,
        size="1280x720"):
    script_path = install / "menu.txt"
    script_path.write_text(script)
    args = [str(install / "daybreak-bin"), "--screen=title", "--title-backdrop=off",
            "--no-audio", "--update-result=" + result, "--menu-script=" + str(script_path),
            "--frames=" + str(frames), "--out=" + str(out), "--size=" + size]
    if language:
        args.append("--language=" + language)
    env = dict(os.environ, XDG_CONFIG_HOME=str(install / "config"),
               SDL_AUDIODRIVER="dummy")
    completed = subprocess.run(args, cwd=install, capture_output=True, text=True,
                               env=env, timeout=120)
    log = install / "config" / "daybreak-decomp" / "daybreak.log"
    text = completed.stdout + completed.stderr
    if log.exists():
        text += log.read_text(errors="replace")
    return completed, text


def capture(install, binary, name, script, language=None, result="available", frames=40,
            size="1280x720"):
    out = CAPTURES / (name + ".ppm")
    completed, log = run(install, binary, script, out, language, result, frames, size)
    if not out.is_file():
        print("update_screens_test: %s produced no capture\n%s\n%s"
              % (name, completed.stdout[-1500:], completed.stderr[-1000:]), file=sys.stderr)
        return None, log
    ppm_to_png(out, CAPTURES / (name + ".png"))
    return out, log


def main():
    if len(sys.argv) != 3:
        print("usage: update_screens_test.py <daybreak_e2e> <source dir>", file=sys.stderr)
        return 2
    binary = Path(sys.argv[1]).resolve()
    source = Path(sys.argv[2]).resolve()
    game_dir = source / "Higurashi-Daybreak"
    if not fixtures.title_available(game_dir):
        print("update_screens_test: SKIP: no title art", file=sys.stderr)
        return SKIP
    if not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        print("update_screens_test: SKIP: the captures need a display", file=sys.stderr)
        return SKIP
    CAPTURES.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="update-screens-") as temporary:
        root = Path(temporary)
        stage = root / "stage"
        stage.mkdir()
        shutil.copy2(binary, stage / "daybreak-bin")
        shutil.copytree(Path(binary).parent / "assets" / "fonts", stage / "assets" / "fonts")
        shutil.copytree(source / "assets" / "locale", stage / "assets" / "locale")
        subprocess.run([sys.executable, "-I", str(fixtures.TOOLS / "package_manifest.py"),
                        "write", str(stage), "--version=0.2.1", "--target=linux-x86_64",
                        "--launch=daybreak-bin"], check=True, stdout=subprocess.DEVNULL)
        install = fixtures.make_install(stage, root / "install", game_dir)

        def expect(log, needle, what):
            if needle in log:
                return True
            print("update_screens_test: %s:\n%s" % (what, log[-2000:]), file=sys.stderr)
            return False

        for suffix, language in (("en", "en"), ("ja", None)):
            for kind in ("manual", "unavailable", "updated"):
                capture(install, binary, "update-notice-%s-%s" % (kind, suffix), "", language,
                        result=kind, frames=45)
        capture(install, binary, "update-notice-manual-4x3-en", "", "en", result="manual",
                frames=45, size="1024x768")

        # An available update starts with no input at all.
        _, log = capture(install, binary, "update-auto-start-en", "", "en", frames=90)
        if not expect(log, "scene: update", "the title did not start the update"):
            return 1
        # Cancelled: back on the title, which stays there and whose menu answers. Story opens
        # with the prologue movie, whose scene logs as "opening".
        cancelled = "WAIT 80\nCANCEL\nWAIT 60\n"
        _, log = capture(install, binary, "update-auto-cancelled-en", cancelled, "en", frames=240)
        if log.count("scene: update") != 1 or log.count("scene: title") != 2:
            print("update_screens_test: a cancelled update started again or did not return:\n"
                  + log[-2000:], file=sys.stderr)
            return 1
        _, log = capture(install, binary, "update-auto-menu-en", cancelled + "CONFIRM\n", "en",
                         frames=180)
        if not expect(log, "scene: opening", "the menu did not respond after a cancelled update"):
            return 1

        # The manual notice: its page is logged, never opened, and UP gives the menu back.
        _, log = capture(install, binary, "update-notice-page-en", "WAIT 25\nCONFIRM\nWAIT 3\n",
                         "en", result="manual", frames=48)
        if not expect(log, "[update] open " + NOTICE_URL, "the release page was not logged"):
            return 1
        _, log = capture(install, binary, "update-notice-menu-confirm-en",
                         "WAIT 25\nUP\nWAIT 3\nCONFIRM\nWAIT 3\n", "en", result="manual",
                         frames=120)
        if not expect(log, "scene: opening", "the menu did not respond after the notice"):
            return 1
        print("update_screens_test: an update starts by itself once, cancel gives the menu back, "
              "and the manual notice links its page")

        # The update screen: every phase and one failure, in both languages.
        phases = [("progress", "update-progress-downloading"),
                  ("verifying", "update-progress-verifying"),
                  ("installing", "update-progress-installing"),
                  ("restarting", "update-progress-restarting"),
                  ("failed", "update-failed-damaged")]
        for phase, name in phases:
            for suffix, language in (("en", "en"), ("ja", None)):
                script = install / "empty.txt"
                script.write_text("")
                args = [str(install / "daybreak-bin"), "--screen=update",
                        "--update-result=" + phase, "--size=1280x720", "--frames=2",
                        "--out=" + str(CAPTURES / ("%s-%s.ppm" % (name, suffix)))]
                if language:
                    args.append("--language=" + language)
                env = dict(os.environ, XDG_CONFIG_HOME=str(install / "config"),
                           SDL_AUDIODRIVER="dummy")
                completed = subprocess.run(args, cwd=install, capture_output=True,
                                           text=True, env=env, timeout=120)
                ppm = CAPTURES / ("%s-%s.ppm" % (name, suffix))
                if not ppm.is_file():
                    print("update_screens_test: %s-%s produced no capture\n%s"
                          % (name, suffix, completed.stderr[-1000:]), file=sys.stderr)
                    return 1
                ppm_to_png(ppm, CAPTURES / ("%s-%s.png" % (name, suffix)))
        print("update_screens_test: captures written under build/captures/update-*")
    return 0


if __name__ == "__main__":
    sys.exit(main())
