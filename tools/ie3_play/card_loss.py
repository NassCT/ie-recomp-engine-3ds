#!/usr/bin/env python3
"""The graphics card stops answering while IE3 runs (runtime/src/video/gpu/card_loss.h). Linux, in an X11 window, with any
Vulkan driver, a software one too (VK_ICD_FILENAMES).

usage: card_loss.py <ie3_eur> <game.3ds> [case ...]

lost_card.c stands between SDL and Vulkan and answers VK_ERROR_DEVICE_LOST from a given moment on. Five games:
  once    lost in the game: the program starts again and goes on from the same moment, with the card;
  menu    lost while the pause menu is open: the same, and the menu is open again;
  launcher  the same when the launcher starts the game again (NTR_RESTART_EXIT_CODE);
  empty   no error, but nothing is drawn any more from the start: the program starts again and draws on the CPU, and so
          does the start after that;
  always  lost after each start: the second time, the game goes on drawn on the CPU.
"""
import ctypes
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent


def until(what, seconds=90):
    end = time.time() + seconds
    while time.time() < end:
        if what():
            return
        time.sleep(0.2)
    raise AssertionError("nothing came")


def press_escape():
    """The window has the focus: no command of the control folder leaves the pause menu open."""
    x11, xtst = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6")
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    display = ctypes.c_void_p(x11.XOpenDisplay(None))
    for down in (1, 0):
        xtst.XTestFakeKeyEvent(display, x11.XKeysymToKeycode(display, 0xFF1B), down, 0)
        x11.XFlush(display)
        time.sleep(0.1)
    x11.XCloseDisplay(display)


def game(how, engine, cartridge, shim):
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        lose, empty = folder / "lose", folder / "empty"
        env = dict(os.environ, SDL_VULKAN_LIBRARY=str(shim), YW2_SCALE="1",
                   SDL_AUDIO_DRIVER="dummy", IE3_LOSE_CARD=str(lose), IE3_EMPTY_CARD=str(empty))
        if how == "always":
            env["IE3_LOSE_CARD_ALWAYS"] = "1"
        log = folder / "log"
        if how == "launcher":
            env["NTR_RESTART_EXIT_CODE"] = "75"

        def start():
            with open(log, "a") as out:
                return subprocess.Popen([engine, "--play", "--data-dir", str(folder / "data"), cartridge], env=env,
                                        stdout=out, stderr=out)

        run = start()
        text = lambda: log.read_text(errors="replace")
        try:
            if how == "empty":
                until(lambda: "gpu: drawing test: good" in text())
                empty.touch()
                until(lambda: "the game goes on where it was" in text())
                time.sleep(3)
                assert run.poll() is None and "fatal:" not in text(), "it stopped"
                assert text().count("no picture came with this card and driver; drawing on the CPU") == 1, "the card is left alone"
                run.terminate()
                run.wait()
                run = start()
                until(lambda: text().count("[session] screen: Title screen") > 2)
                assert text().count("no picture came with this card and driver; drawing on the CPU") == 2, "and the time after"
                print(how, "ok")
                return
            until(lambda: "renderer active" in text() and "screen: Title screen" in text())
            if how == "menu":
                press_escape()
                until(lambda: "pause menu opened" in text())
                time.sleep(3)  # its preview of the game is there
            if how != "always":
                lose.touch()
            if how == "launcher":
                assert run.wait(30) == 75, "the launcher is not asked"
                run = start()
            until(lambda: text().count("the game goes on where it was") == (2 if how == "always" else 1))
            time.sleep(3)
            assert run.poll() is None, "it stopped"
            assert "fatal:" not in text(), "it stopped"
            assert text().count("renderer active") == 2, "the card is tried again once"
            assert ("drawing on the CPU this time" in text()) == (how == "always")
            assert text().count("pause menu opened") == (2 if how == "menu" else 0), "the menu"
            print(how, "ok")
        except AssertionError:
            print("\n".join(line for line in text().splitlines() if "ERROR: Failed" not in line)[-4000:])
            raise
        finally:
            run.terminate()
            run.wait()


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as folder:
        shim = Path(folder) / "lost_card.so"
        subprocess.run([os.environ.get("CC", "cc"), "-Wall", "-shared", "-fPIC", "-o", shim, HERE / "lost_card.c", "-ldl"], check=True)
        for how in sys.argv[3:] or ("once", "menu", "launcher", "empty", "always"):
            game(how, sys.argv[1], sys.argv[2], shim)


if __name__ == "__main__":
    main()
