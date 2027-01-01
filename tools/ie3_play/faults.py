#!/usr/bin/env python3
"""What can go wrong around IE3 while it runs. Linux, in an X11 window (Xvfb will do), with the SDL3 headers.

usage: faults.py <ie3_eur> <game.3ds> <ina3O_save.dat> [case ...]      (a save on the field; CFLAGS: where SDL3 is)

  pad       the gamepad in use is unplugged: the menu opens and says it; one that only lies there changes nothing;
  display   the window goes to a 144 Hz display, then to a 30 Hz one: the game goes on;
  sleep     the computer sleeps for 12 s: said in the log, and not taken for a stuck game;
  settings  the settings file is full of zeros: the last good copy, then, when that one is too, the defaults;
  full      the disk is full when the game saves: said, and written by itself once there is room;
  locked    nothing may be written from the start: the game runs, and says that it cannot save;
  cut       the card is lost at the moment the game writes its save: that save is whole, and the game goes on;
  sound     the sound's device is unplugged, or there is none at the start (only with a PulseAudio server to play with:
            PULSE=1, and an SDL built with it).
With KEEP=<folder>, pictures of the window go there. faults.c does all this to the game.
"""
import os
import re
import signal
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from card_loss import HERE, press_escape, until

CASES = ("pad", "display", "sleep", "settings", "full", "locked", "cut", "sound")
CHILD = "import ie3lib as m; m.send({!r})"
SAVE = ["hold x 2g", "wait 25g", "hold up 2g", "wait 6g", "hold a 2g", "wait 35g", "hold a 2g", "wait 25g", "hold left 2g",
        "wait 6g", "hold a 2g", "wait 90g", "hold a 2g", "wait 12g", "hold b 2g", "wait 12g", "hold b 2g", "wait 12g"]


class Game:
    def __init__(self, engine, cartridge, save, shims, **env):
        self.folder = tempfile.TemporaryDirectory()
        self.at = Path(self.folder.name)
        self.faults, self.ini, self.log = self.at / "faults", self.at / "data/ie3ogre.ini", self.at / "log"
        self.save = self.at / "data/saves/ie3ogre/save/ina3O_save.dat"
        for folder in (self.faults, self.at / "ctl", self.save.parent):
            folder.mkdir(parents=True)
        self.save.write_bytes(Path(save).read_bytes())
        self.lose = self.at / "lose"
        self.env = dict(os.environ, LD_PRELOAD=f"{shims}/faults.so", IE_FAULTS=str(self.faults), IE_FAULTS_ONLY=str(self.at / "data"),
                        SDL_AUDIO_DRIVER="dummy", YW2_CONTROL=str(self.at / "ctl"), SDL_VULKAN_LIBRARY=f"{shims}/lost_card.so",
                        IE3_LOSE_CARD=str(self.lose), YW2_SCALE="1") | env
        self.command = [engine, "--play", "--data-dir", str(self.at / "data"), "--config", str(self.ini), cartridge]
        self.run = None

    def start(self):
        with open(self.log, "a") as out:
            self.run = subprocess.Popen(self.command, env=self.env, stdout=out, stderr=out)
        (self.at / "pid").write_text(str(self.run.pid))

    def stop(self):
        self.run.terminate()
        self.run.wait()

    def text(self):
        return self.log.read_text(errors="replace")

    def says(self, line, times=1, seconds=90):
        until(lambda: self.text().count(line) >= times or self.run.poll() is not None, seconds)
        assert self.run.poll() is None, "it stopped"

    def put(self, name, text=""):
        fresh = self.faults / (name + ".new")
        fresh.write_text(text)
        fresh.rename(self.faults / name)
        time.sleep(0.5)

    def child(self, *command):
        env = dict(os.environ, IE3_PLAY_SESSION=str(self.at))
        return subprocess.Popen([sys.executable, *command], cwd=HERE, env=env, stdout=subprocess.DEVNULL)

    def field(self):
        self.says("screen: Title screen")
        time.sleep(3)
        assert self.child("boot.py").wait(240) == 0
        self.says("taken from the .dat", 1, 5)

    def written(self):
        return struct.unpack_from("<I", self.save.read_bytes(), 0x14)[0]

    def goes_on(self):
        """Pictures still come."""
        status = self.at / "ctl/status"
        was = status.read_text()
        until(lambda: status.read_text() not in ("", was), 10)
        assert self.run.poll() is None and "fatal:" not in self.text(), "it stopped"

    def picture(self, name):
        if keep := os.environ.get("KEEP"):
            time.sleep(1)
            subprocess.run(["import", "-window", "root", str(Path(keep) / f"{name}.png")], check=False)


def pad(g):
    g.start()
    g.says("screen: Title screen")
    g.put("pad")
    g.says("gamepad: Test gamepad")
    (g.faults / "pad").unlink()
    g.says("gamepad: unplugged")
    time.sleep(1)
    assert "pause menu opened" not in g.text(), "nobody was playing with it"
    for held in ("", "12", ""):
        g.put("pad", held)
    (g.faults / "pad").unlink()
    g.says("unplugged, the one in use")
    g.says("pause menu opened")
    g.picture("pad")
    press_escape()
    g.says("game resumed")


def display(g):
    g.start()
    g.says("screen: Title screen")
    for hz in ("144 moved", "30", "60"):
        g.put("hz", hz)
        g.says(f"window: {hz.split()[0]} Hz display")
        g.goes_on()


def sleep(g):
    g.start()
    g.says("screen: Title screen")
    g.run.send_signal(signal.SIGSTOP)
    time.sleep(12)
    g.run.send_signal(signal.SIGCONT)
    g.says("the computer slept")
    time.sleep(3)
    g.goes_on()
    assert "may be stuck" not in g.text(), "taken for a stuck game"


def settings(g):
    g.start()
    g.says("screen: Title screen")
    g.stop()
    text = re.sub(r"(?m)^language = .*", "language = it", g.ini.read_text())
    g.ini.write_text(text)
    for start, damaged in enumerate(((), (g.ini,), (g.ini, Path(f"{g.ini}.bak")))):
        for file in damaged:
            file.write_bytes(bytes(len(text)))
        g.start()
        g.says("screen: Title screen", start + 2)
        g.picture(f"settings-{start}")
        g.stop()
        assert ("language = it" in g.ini.read_text()) == (start < 2), "the player's choices"
    assert g.text().count(".bak: the file was damaged") == 1 and g.text().count("has no good copy") == 1


def full(g):
    g.start()
    g.field()
    was, whole = g.written(), g.save.read_bytes()
    g.put("disk", "full")
    saving = g.child("-c", CHILD.format(SAVE))
    g.says("could not write")
    saving.wait()
    time.sleep(6)
    g.picture("full")
    assert g.save.read_bytes() == whole, "the old save"
    (g.faults / "disk").unlink()
    until(lambda: g.written() == was + 1, 15)
    g.picture("full-written")
    g.goes_on()


def locked(g):
    g.put("disk", "locked")
    g.start()
    g.says("nothing can be written in the game's folder")
    g.picture("locked-start")
    g.field()
    whole = g.save.read_bytes()
    g.child("-c", CHILD.format(SAVE)).wait()
    g.says("could not write")
    g.picture("locked")
    assert g.save.read_bytes() == whole, "the old save"
    g.goes_on()


def cut(g):
    g.start()
    g.field()
    was, part = g.written(), g.save.with_suffix(".iesave.part")
    saving = g.child("-c", CHILD.format(SAVE))
    until(lambda: part.exists() or g.written() != was, 60)
    g.lose.touch()
    saving.wait()
    until(lambda: "the game goes on where it was" in g.text())
    time.sleep(3)
    # (the command file is read again by the new start, which may save a second time)
    assert g.written() > was and not part.exists(), f"the save: {was}, {g.written()}"
    assert g.run.poll() is None and "fatal:" not in g.text(), "it stopped"
    assert subprocess.run([g.command[0], "--check-save", str(g.save)], capture_output=True).returncode == 0, "the save is whole"
    g.picture("cut")


def sinks(name=None, there=True):
    if there:
        return subprocess.run(["pactl", "load-module", "module-null-sink", f"sink_name={name}"], check=True, capture_output=True)
    for line in subprocess.run(["pactl", "list", "short", "modules"], capture_output=True, text=True).stdout.splitlines():
        if f"sink_name={name}" in line:
            subprocess.run(["pactl", "unload-module", line.split()[0]], check=True)


def sound(g):
    if not os.environ.get("PULSE"):
        return "left out"
    g.env["SDL_AUDIO_DRIVER"] = "nothing_like_it"
    g.start()
    g.says("audio: no sound on this computer")
    g.says("screen: Title screen")
    g.goes_on()
    g.stop()
    g.env["SDL_AUDIO_DRIVER"] = "pulseaudio"
    playing = lambda: subprocess.run(["pactl", "list", "short", "sink-inputs"], capture_output=True, text=True).stdout.split()
    on = lambda name: playing() and f"{playing()[1]}\t{name}\t" in subprocess.run(
        ["pactl", "list", "short", "sinks"], capture_output=True, text=True).stdout
    sinks("speakers"), sinks("headset")
    try:
        subprocess.run(["pactl", "set-default-sink", "headset"], check=True)
        g.start()
        until(lambda: on("headset"))
        sinks("headset", False)
        until(lambda: on("speakers"), 10)
        g.goes_on()
    finally:
        sinks("headset", False), sinks("speakers", False)


def main():
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    with tempfile.TemporaryDirectory() as shims:
        for name in ("faults", "lost_card"):
            subprocess.run([os.environ.get("CC", "cc"), "-Wall", "-shared", "-fPIC", *os.environ.get("CFLAGS", "").split(),
                            "-o", f"{shims}/{name}.so", HERE / f"{name}.c", "-ldl"], check=True)
        for case in sys.argv[4:] or CASES:
            game = Game(*sys.argv[1:4], shims)
            try:
                print(case, globals()[case](game) or "ok", flush=True)
            except AssertionError:
                print(game.text()[-4000:])
                raise
            finally:
                for pid in subprocess.run(["pgrep", "-f", re.escape(str(game.at / "data"))], capture_output=True, text=True).stdout.split():
                    os.kill(int(pid), signal.SIGKILL)  # the one that started itself again too


if __name__ == "__main__":
    main()
