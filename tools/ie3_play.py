#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Plays a script of inputs in Inazuma Eleven 3 with no window, and checks where the game got to.

    python3 tools/ie3_play.py config/ie3_eur/scripts/name_entry.txt --dump dump/ie3.3ds --out build/play

The script holds YW2_CONTROL commands (see docs/development/DEVELOPMENT.md), one a line:
    wait 60            hold a 30          tap 160 120 2g        shot name
    until bottom 9a8085416cf739cf 3000    mark keyboard         log text
and, read here and not sent to the game:
    expect <mark> <top|bottom> <hash>     the screen's hash at that mark
    type <x0> <y0> <dx> <dy> <letters>    taps keys on the name keyboard (see KEYBOARD)
    tap-until <x> <y> <top|bottom> <hash> <tries>
                                          taps until the screen shows that hash (a tap may come
                                          before the game takes them), each try 2 seconds
Blank lines and lines starting with # are skipped.

It starts the game with a new data folder in <out>/data (never a real save), feeds it the script,
waits for the end, and fails if an "until" timed out or an "expect" does not match. Screenshots
("shot") go to <out>/control. A script holds coordinates and hashes, never pictures of the game.
"""
import argparse
import os
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

# the lowercase name keyboard of Team Ogre Attacks! (English): rows of keys from the top left key
KEYBOARD = ["1234567890-=", "qwertyuiop[]", "asdfghjkl;':", "zxcvbnm,.\\/?"]
TAP_FRAMES = "3g"   # a touch the game reads in two of its frames at least
KEY_GAP = "6g"      # then a lift


def expand(lines):
    """Turns a script into (commands for the game, expectations {mark: [(screen, hash)]})."""
    commands, expect = [], {}
    for n, raw in enumerate(lines, 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        words = line.split()
        if words[0] == "expect":
            if len(words) != 4 or words[2] not in ("top", "bottom"):
                raise ValueError(f"line {n}: expect <mark> <top|bottom> <hash>")
            expect.setdefault(words[1], []).append((words[2], words[3].lower()))
        elif words[0] == "type":
            if len(words) != 6:
                raise ValueError(f"line {n}: type <x0> <y0> <dx> <dy> <letters>")
            x0, y0, dx, dy = (int(w) for w in words[1:5])
            for ch in words[5]:
                row = next((r for r, keys in enumerate(KEYBOARD) if ch in keys), None)
                if row is None:
                    raise ValueError(f"line {n}: no key for {ch!r}")
                col = KEYBOARD[row].index(ch)
                commands += [f"tap {x0 + col * dx} {y0 + row * dy} {TAP_FRAMES}", f"wait {KEY_GAP}"]
        elif words[0] == "tap-until":
            if len(words) != 6 or words[3] not in ("top", "bottom"):
                raise ValueError(f"line {n}: tap-until <x> <y> <top|bottom> <hash> <tries>")
            x, y, screen, h, tries = int(words[1]), int(words[2]), words[3], words[4], int(words[5])
            if tries < 1:
                raise ValueError(f"line {n}: tap-until tries must be >= 1")
            if tries == 1:
                commands += [f"tap {x} {y} {TAP_FRAMES}", f"until {screen} {h} 120"]
            else:
                commands += [f"tap {x} {y} {TAP_FRAMES}", f"until? {screen} {h} 120"]
                commands += [f"? tap {x} {y} {TAP_FRAMES}", f"? until? {screen} {h} 120"] * (tries - 2)
                commands += [f"? tap {x} {y} {TAP_FRAMES}", f"? until {screen} {h} 120"]
        else:
            commands.append(line)
    return commands, expect


def read_marks(path):
    """<name> <frame> <top> <bottom> lines -> {name: {"frame", "top", "bottom"}}"""
    marks = {}
    if path.exists():
        for line in path.read_text().splitlines():
            parts = line.split()
            if len(parts) == 4:
                marks[parts[0]] = {"frame": int(parts[1]), "top": parts[2], "bottom": parts[3]}
    return marks


def check(marks, expect):
    """The problems found: timeouts, missing marks and hashes that differ."""
    problems = [f"{name.split(':', 1)[0]} waiting for {name.split(':', 1)[1]} (frame {m['frame']}, "
                f"top {m['top']}, bottom {m['bottom']})" for name, m in marks.items() if name.startswith("timeout:")]
    for name, wanted in expect.items():
        if name not in marks:
            problems.append(f"no mark {name}")
            continue
        for screen, h in wanted:
            if marks[name][screen] != h:
                problems.append(f"{name}: {screen} is {marks[name][screen]}, expected {h}")
    return problems


def status(ctl):
    try:
        parts = (ctl / "status").read_text().split()
        # done <n> of <total> frame <vblank> game <game frame>
        return int(parts[1]), int(parts[5]), int(parts[7]) if len(parts) > 7 else -1
    except (OSError, ValueError, IndexError):
        return 0, 0, -1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("script", type=Path)
    ap.add_argument("--dump", type=Path, default=Path("dump/ie3.3ds"))
    ap.add_argument("--exe", type=Path, default=Path("build/ie3_eur"))
    ap.add_argument("--out", type=Path, default=Path("build/play"))
    ap.add_argument("--font", type=Path, help="shared_font.bin for the new data folder (default: yours, if any)")
    ap.add_argument("--timeout", type=float, default=900, help="seconds for the whole script")
    ap.add_argument("--keep", action="store_true", help="leave the game running at the end")
    args = ap.parse_args()

    commands, expect = expand(args.script.read_text().splitlines())
    commands.append("log end of script")
    out = args.out.resolve()
    ctl, data = out / "control", out / "data"
    shutil.rmtree(out, ignore_errors=True)
    (data / "yw2-recomp" / "sysdata").mkdir(parents=True)
    ctl.mkdir(parents=True)
    font = args.font
    if font is None:
        home = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share"))
        font = home / "yw2-recomp/sysdata/shared_font.bin"
    if font and font.exists():
        shutil.copy(font, data / "yw2-recomp/sysdata/shared_font.bin")
    (ctl / "cmd").write_text("".join(c + "\n" for c in commands))

    env = dict(os.environ, YW2_HEADLESS="1", YW2_CONTROL=str(ctl), XDG_DATA_HOME=str(data),
               YW2_FRAME_HASHES=str(out / "hashes.txt"))
    log = open(out / "game.log", "wb")
    game = subprocess.Popen([str(args.exe.resolve()), "--play", str(args.dump.resolve())], env=env,
                            stdout=log, stderr=subprocess.STDOUT)
    start, ok, last = time.monotonic(), False, None
    try:
        while time.monotonic() - start < args.timeout:
            if game.poll() is not None:
                print(f"the game stopped (exit {game.returncode}); see {out / 'game.log'}")
                break
            done, frame, game_frame = status(ctl)
            # done == total once the last line has started; "log" takes no time
            if done == len(commands):
                ok = True
                break
            if (done, frame // 600) != last:
                last = (done, frame // 600)
                print(f"  line {done}/{len(commands)}, frame {frame}, game frame {game_frame}", flush=True)
            time.sleep(0.5)
        else:
            print(f"timed out after {args.timeout:.0f} s")
    finally:
        if not args.keep and game.poll() is None:
            game.send_signal(signal.SIGTERM)
            try:
                game.wait(10)
            except subprocess.TimeoutExpired:
                game.kill()
        log.close()

    problems = check(read_marks(ctl / "marks"), expect) if ok else ["the script did not finish"]
    for p in problems:
        print("FAIL:", p)
    if not problems:
        print(f"OK: {len(commands) - 1} commands, {sum(len(v) for v in expect.values())} hashes as expected")
    shutil.rmtree(data, ignore_errors=True)
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main())
