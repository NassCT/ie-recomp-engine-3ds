#!/usr/bin/env python3
"""Helper to send YW2_CONTROL commands to a running clockwork headless session and wait for completion."""
import os
import shutil
import sys
import time
from pathlib import Path

WORK = Path("/home/antigravity/.cache/ie3-play")
SHOTS_DST = Path("/home/antigravity/.gemini/jetski/brain/v1/default/jetski_remote_agents_3p_devbox/7976940d-06e9-4ee5-b5fb-95f69386b0e5/shots/ie3-story")


def read_status(ctl: Path):
    try:
        parts = (ctl / "status").read_text().split()
        # done <n> of <total> frame <vblank> game <game frame>
        return int(parts[1]), int(parts[3]), int(parts[5]), int(parts[7]) if len(parts) > 7 else -1
    except Exception:
        return -1, -1, -1, -1


def pid_alive(pid_file: Path) -> bool:
    try:
        pid = int(pid_file.read_text().strip())
        os.kill(pid, 0)
        return True
    except Exception:
        return False


def main():
    if len(sys.argv) < 3:
        print("usage: ctl.py <session_dir> <cmd1> [cmd2 ...]  OR  ctl.py <session_dir> --file <script>")
        sys.exit(2)
    sess = Path(sys.argv[1])
    ctl = sess / "ctl"
    cmd_file = ctl / "cmd"
    pid_file = sess / "pid"

    timeout = 180.0
    args = sys.argv[2:]
    cmds = []
    i = 0
    while i < len(args):
        if args[i] == "--timeout":
            timeout = float(args[i + 1])
            i += 2
        elif args[i] == "--file":
            for raw in Path(args[i + 1]).read_text().splitlines():
                s = raw.strip()
                if s and not s.startswith("#"):
                    cmds.append(s)
            i += 2
        else:
            cmds.append(args[i])
            i += 1

    existing_lines = 0
    if cmd_file.exists():
        existing_lines = len(cmd_file.read_text().splitlines())
    target_lines = existing_lines + len(cmds)

    with open(cmd_file, "a", encoding="utf-8") as f:
        for c in cmds:
            f.write(c + "\n")
        f.flush()

    t0 = time.monotonic()
    last_print = 0.0
    start_frame = None
    start_gframe = None
    while True:
        done, total, frame, gframe = read_status(ctl)
        if start_frame is None and frame >= 0:
            start_frame, start_gframe = frame, gframe
        if done >= target_lines and total >= target_lines:
            dt = time.monotonic() - t0
            df = (frame - start_frame) if (start_frame is not None and frame >= 0) else 0
            dg = (gframe - start_gframe) if (start_gframe is not None and gframe >= 0) else 0
            fps_v = df / dt if dt > 0 else 0
            fps_g = dg / dt if dt > 0 else 0
            print(f"DONE {done}/{total} | frame={frame} game={gframe} | +{df}v/+{dg}g in {dt:.1f}s ({fps_v:.1f} vfps / {fps_g:.1f} gfps)", flush=True)
            return
        if not pid_alive(pid_file):
            print(f"GAME EXITED! status=({done}/{total}, frame={frame}, game={gframe})", flush=True)
            log = sess / "game.log"
            if log.exists():
                lines = log.read_text(errors="replace").splitlines()
                print("--- TAIL game.log ---")
                for ln in lines[-40:]:
                    print(ln)
            sys.exit(1)
        now = time.monotonic()
        if now - t0 > timeout:
            print(f"TIMEOUT after {timeout:.0f}s! status=({done}/{total}, target={target_lines}, frame={frame}, game={gframe})", flush=True)
            sys.exit(3)
        if now - last_print >= 5.0:
            print(f"  ... {done}/{target_lines} frame={frame} game={gframe} ({now-t0:.0f}s)", flush=True)
            last_print = now
        time.sleep(0.25)


if __name__ == "__main__":
    main()
