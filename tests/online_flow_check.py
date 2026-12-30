#!/usr/bin/env python3
"""Online play (docs/ONLINE-PLAN.md, step 6): real games walk lobby, selection, battle, results, lobby.

Headless, over localhost, with scripted buttons. Agreement between peers, not with the original.

Three walks, because the second one is a bug the first one could not see:
  * four players, everyone pressing, walk the whole loop;
  * two players where ONLY THE HOST PRESSES after the round. The result screen's win text ->
    report -> done beats advance on a confirm, so a confirm read from each machine's own pad
    walked each machine's timeline separately: the peer that pressed reached the lobby while the
    other sat on the report for the rest of the run (the owner's two-machine report). Both peers
    must still walk result -> netplaylobby;
  * a duel, in which only the host is told the format, so the joiner has to take it from the room.
"""
import concurrent.futures
import pathlib
import re
import socket
import subprocess
import sys
import tempfile

# Frames are 60 Hz of REAL time here: the port throttles an online capture to the frame rate,
# because peers and their timeouts live in real time (frame_loop.inc). The walk needs the
# lobby, the selection, the versus intro, a 60 s round, the result and the way back, so the
# budget follows the round: ~1000 frames of screens, 3600 of round, and the rest of the
# presentation and the return. It is therefore a labelled slow test (issue #98 test-time
# rework): 8000 frames was 133 s of wall time, and this is ~100 s — the round is the floor
# while the stage page's shortest finite limit is 60 s.
#
# The result screen's beats are shared lockstep frames now, so the walk needs headroom past the
# round (which ends around frame 5450) for the report's own reveal and the lockstep's input delay;
# 5600 left ~140 frames and failed under load.
FRAMES = 6000

WALKED = ["netplaylobby", "select", "vs", "result", "netplaylobby"]


def press(tick, *keys):
    return f"{tick} {' '.join(keys)}\n{tick + 6} -\n"


def select_own_panel(start):
    """On the selection screen: claim a panel, then confirm the fighter, weapon, mode and controller."""
    return [press(start + 16 * i, "JUMP") for i in range(5)]


def host_script(presses_after_round, duel=False):
    # After the panel: to the decide cell, start the stage page, 60 seconds, and start the match.
    lines = ["60 WAIT netplaylobby\n", press(100, "JUMP"), "130 WAIT select\n"]
    lines += select_own_panel(300)
    # A duel's selection has one panel a side, so the decide cell is one row away.
    lines += [press(460, "DOWN")] if duel else [press(460, "DOWN"), press(480, "DOWN")]
    # Pressed again and again, since it waits until the other player has chosen.
    lines += [press(tick, "JUMP") for tick in range(520, 760, 24)]
    # A random stage skips the variation row: one down to the time limit (one step right is
    # the page's shortest finite round, 60 s), and two ups wrap to START.
    lines += [press(800, "DOWN"), press(840, "RIGHT"), press(860, "UP"), press(880, "UP")]
    lines += [press(tick, "JUMP") for tick in range(900, 960, 24)]
    if presses_after_round:
        # The round ends around frame 5400 whatever ticks the script names, so the presses cover
        # the rest of the run instead of landing on a tick guessed from an older budget.
        lines += ["1000 WAIT result\n"]
        lines += [press(tick, "JUMP") for tick in range(1010, FRAMES, 20)]
    return "".join(lines)


def join_script(presses_after_round):
    lines = ["60 WAIT netplaylobby\n", press(100, "JUMP"), "130 WAIT select\n"]
    lines += select_own_panel(300)
    if presses_after_round:
        lines += ["1000 WAIT result\n"]
        lines += [press(tick, "JUMP") for tick in range(1010, FRAMES, 20)]
    return "".join(lines)


def scenes(log):
    return re.findall(r"\[menu\] scene: (\w+)", log)


def walk(daybreak, install, players, host_presses, join_presses, folder, tag, duel=False):
    """Runs one room: the host plus `players - 1` joiners. True when every peer walked the loop."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    (folder / "host.txt").write_text(host_script(host_presses, duel))
    (folder / "join.txt").write_text(join_script(join_presses))
    common = ["--headless", "--no-audio", f"--install={install}", f"--frames={FRAMES}", "--size=320x180"]
    games = [("host", subprocess.Popen([daybreak, *common, f"--net-host={port}", *(["--duel"] if duel else []), f"--script={folder}/host.txt", f"--out={folder}/{tag}-host.ppm"],
                                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace"))]
    for peer in range(1, players):
        games.append((f"join {peer}", subprocess.Popen([daybreak, *common, f"--net-join=127.0.0.1:{port}", f"--script={folder}/join.txt", f"--out={folder}/{tag}-join{peer}.ppm"],
                                                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")))
    passed = True
    for role, process in games:
        out, _ = process.communicate(timeout=400)
        seen = scenes(out)
        net = re.findall(r"\[net\][^\n]*", out)
        print(f"{tag} {role}: {' '.join(seen)}")
        print(f"{tag} {role}: {net}, exit {process.returncode}")
        first = seen.index("netplaylobby") if "netplaylobby" in seen else -1
        if seen[first:first + len(WALKED)] != WALKED:
            print(f"FAIL: {tag} {role} did not walk {WALKED}")
            passed = False
        if not any(" 0 desyncs" in line for line in net):
            print(f"FAIL: {tag} {role} has no clean match report")
            passed = False
        # The room fills panels in peer order and leaves the rest to the CPU, so the core must play
        # exactly the peers' seats as players. A match built before the VS hand-off reads no seats
        # and plays all four as COMs, which is trivially in sync and so passes every check above.
        # In a duel the second player is the red side, and nobody sits beside either of them.
        wanted_seats = "H-H-" if duel else "H" * players + "C" * (4 - players)
        seats = re.findall(r"\[menu\] battle seats: (\S+)", out)
        if not seats or seats[0] != wanted_seats:
            print(f"FAIL: {tag} {role} played seats {seats[:1]}, wanted {wanted_seats}")
            passed = False
    return passed


def result_race(daybreak, install, folder):
    def free_port():
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.bind(("127.0.0.1", 0))
            return probe.getsockname()[1]

    proxy_port, host_port = free_port(), free_port()
    import multiprocessing
    from online_result_race import relay_packets
    (folder / "host.txt").write_text(host_script(False))
    (folder / "join.txt").write_text(join_script(False))
    relay = multiprocessing.Process(target=relay_packets, args=(proxy_port,))
    relay.start()
    common = ["--headless", "--no-audio", "--language=en", f"--install={install}", "--frames=6400", "--size=320x180",
              f"--test-net-proxy=127.0.0.1:{proxy_port}"]
    games = []
    try:
        for role, connection in [("host", f"--net-host={host_port}"), ("join", f"--net-join=127.0.0.1:{host_port}")]:
            games.append((role, subprocess.Popen([daybreak, *common, connection, f"--script={folder}/{role}.txt",
                                                  f"--out={folder}/race-{role}.ppm"],
                                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")))
        passed = True
        for role, process in games:
            out, _ = process.communicate(timeout=180)
            seen = scenes(out)
            print(f"result race {role}: {' '.join(seen)}")
            print("\n".join(line for line in out.splitlines() if "[net]" in line or "[online]" in line))
            if process.returncode != 0 or seen.count("netplaylobby") < 2:
                print(f"FAIL: {role} did not return to the lobby")
                passed = False
            if role == "host" and ("result" not in seen or seen.index("result") > len(seen) - 2 or
                                   "late abort while displaying result" not in out or
                                   "Match invalid: players could not confirm the result." not in out):
                print("FAIL: host never displayed and then left the result screen")
                passed = False
            if role == "join" and ("result" in seen or
                                   "Match invalid: could not confirm the result." not in out):
                print("FAIL: joiner did not fail closed after the lost seals")
                passed = False
        return passed
    finally:
        for _, process in games:
            if process.poll() is None:
                process.kill()
                process.wait()
        relay.terminate()
        relay.join()


def desync_walk(daybreak, install, folder):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    (folder / "host.txt").write_text(host_script(False))
    (folder / "join.txt").write_text(join_script(False))
    common = ["--headless", "--no-audio", "--language=en", f"--install={install}", "--frames=2200", "--size=320x180"]
    games = []
    passed = True
    try:
        for role, args in [("host", [f"--net-host={port}", "--test-net-corrupt-hash-frame=120"]),
                           ("join", [f"--net-join=127.0.0.1:{port}"])]:
            games.append((role, subprocess.Popen([daybreak, *common, *args, f"--script={folder}/{role}.txt",
                                                   f"--out={folder}/desync-{role}.ppm"],
                                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")))
        for role, process in games:
            out, _ = process.communicate(timeout=120)
            seen = scenes(out)
            print(f"desync {role}: {' '.join(seen)}")
            print("\n".join(line for line in out.splitlines() if "[net]" in line or "[online]" in line))
            if (process.returncode != 0 or "Match invalid:" not in out or
                "Match invalid: players' battle states differed." not in out or
                "result" in seen or seen.count("netplaylobby") < 2):
                print(f"FAIL: {role} did not reject the divergent battle and return to the lobby")
                passed = False
        return passed
    finally:
        for _, process in games:
            if process.poll() is None:
                process.kill()
                process.wait()


def main():
    daybreak, install = sys.argv[1], sys.argv[2]
    if not (pathlib.Path(install) / "daybreak00.dat").exists():
        print("SKIP: no install")
        return 77
    failed = False
    with tempfile.TemporaryDirectory() as name:
        print("--- checksum mismatch, one peer detects first")
        if not desync_walk(daybreak, install, pathlib.Path(name)):
            failed = True
        # Everyone pressing: four players walk the loop.
        print("--- four players, every one pressing")
        if not walk(daybreak, install, 4, True, True, pathlib.Path(name), "all-press"):
            failed = True
        # Only the host pressing: the joiner's result screen must follow it back to the room. A
        # second room plays a duel at the same time, and only its host is told so: the joiner has to
        # learn it from the room. Together they are the four games of the walk above.
        print("--- two rooms of two, a team match and a duel: only the host presses after the round")
        rooms = []
        for tag in ("one-press", "duel"):
            folder = pathlib.Path(name) / tag
            folder.mkdir()
            rooms.append((folder, tag))
        with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
            if not all(list(pool.map(lambda room: walk(daybreak, install, 2, True, False, *room, duel=room[1] == "duel"), rooms))):
                failed = True
    print("online_flow_check: failed" if failed else "online_flow_check: ok")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
