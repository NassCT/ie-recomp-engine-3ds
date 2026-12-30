#!/usr/bin/env python3
"""Compare IE3's hidden daylight/fog trial with real project test fixtures.

Linux only (reads the memory of its own child process). Use a disposable AXGP
chapter-1 Mark's Street save and your own cartridge. Output must be a NEW folder
outside the repository. No writes to the original save/cart/engine.

Prepare with the actual trial binary; quick-states are only valid for that exact
build. Then run one variant at a time (or compare all CPU variants).
"""
import argparse
import hashlib
import importlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import threading
import time

REPO = Path(__file__).resolve().parents[2]
OUTDOOR = "mr02b05_mn"
INDOOR = "mr02i12_mn"
SLOTS = {OUTDOOR: 6, INDOOR: 5}
VARIANTS = {"default": ("default", "default"), "sunset": ("sunset", "default"), "fog": ("default", "fog")}
# Verified with the real project street save, after loading the initial free-field state.
BOOT = ["wait 240g", "hold a 4g", "wait 40g", "hold a 4g", "wait 55g", "hold a 4g",
        "wait 85g", "hold a 4g", "wait 45g", "hold a 4g", "wait 45g", "hold a 4g", "wait 90g"]
HOUSE = ["hold up 18g", "wait 5g", "hold right 30g", "wait 5g",
         "hold up 12g", "wait 5g", "hold right 40g", "wait 5g",
         "hold down 18g", "wait 5g", "hold right 35g", "wait 5g",
         "hold right 5g", "wait 3g", "hold up 25g", "wait 5g", "hold a 4g", "wait 45g"]


def sha(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def safe_copy(src, dst):
    if not src.is_file() or src.is_symlink() or dst.exists():
        raise ValueError(f"Expected a local test fixture and a new destination: {src.name}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)


def config(path, variant, renderer, scale):
    day, fog = VARIANTS[variant]
    path.write_text(f"""[video]
defaults_from = 2
widescreen = off
layout = stacked
fullscreen = false
resolution_3d = {scale}
interpolate_3d = false
smooth_textures = false
hd_textures = false
text_font = ds
show_fps = false
api = {'auto' if renderer == 'gpu' else 'opengl'}
camera_zoom = 100
sky_time = {day}
sky_weather = {fog}
[game]
language = en
[ui]
language = en
""")


def guard(m):
    # The same positive field/map/bag facts as video/daylight.h, using the
    # actual child's guest memory (never a guessed location name or save label).
    rd = m.read_bytes
    u8 = lambda a: rd(a, 1)[0]
    u16 = lambda a: struct.unpack("<H", rd(a, 2))[0]
    field = m.read_u32(0x08B1E4CC)
    view = m.read_u32(0x08B1E100)
    if not (0x08000000 <= field < 0x20000000 and 0x08000000 <= view < 0x20000000):
        raise RuntimeError("Not a loaded Adventure field")
    return dict(map=m.get_state()["map"], scene=u8(0x08B1E465), pending=u8(0x08B1E466),
                menu=m.read_u32(0x08B5C42C), fade=[u8(0x08B48920), u8(0x08B48928)],
                dirty=u8(0x08B37EC4), field_class=m.read_u32(field), field_state=u8(field + 12),
                bag_button=u16(field + 0x1AA + 2), bag_sprite=u16(field + 0x1AA + 6),
                bag_visible=u8(field + 0x1AA + 8),
                minimap_view=list(struct.unpack("<2i", rd(m.VA_VIEW, 8))),
                camera=list(struct.unpack("<6i", rd(view + 0x40, 24))))


def confirm_field(state, expected):
    if not (state["map"] == expected and state["scene"] == 3 and not state["pending"]
            and not state["menu"] and not any(state["fade"]) and not state["dirty"]
            and state["field_class"] == 0x00F3E8A8 and state["field_state"] == 0
            and state["bag_button"] == 0x400 and state["bag_sprite"] and state["bag_visible"]):
        raise RuntimeError(f"Expected settled free field {expected}; actual: {state}")


class Session:
    def __init__(self, args, folder, variant="default", renderer="cpu", scale=2, seed=None, prepared=None, slot=None, trace=None):
        self.args = args
        self.folder = folder
        self.data = folder / "data"
        self.ctl = folder / "ctl"
        for path in (self.data, self.ctl, folder / "shots"):
            path.mkdir(parents=True, exist_ok=False)
        save_rel = Path("saves/ie3ogre/save/ina3O_save.dat")
        safe_copy(seed if seed else prepared / save_rel, self.data / save_rel)
        if prepared:
            # One run uses one scene. Copy its actual quick-state, not the
            # second scene's equally large file. No hard links back to a test
            # fixture that the engine could ever overwrite.
            if slot not in SLOTS.values():
                raise ValueError("A prepared run needs its exact scene slot")
            rel = Path(f"savestates/ie3ogre-slot{slot}.state")
            safe_copy(prepared / rel, self.data / rel)
            for rel in (Path("console_id"), Path("saves/ie3ogre/save/ina3O_save.iesave")):
                if (prepared / rel).exists():
                    safe_copy(prepared / rel, self.data / rel)
        ini = self.data / "ie3ogre.ini"
        config(ini, variant, renderer, scale)
        env = dict(os.environ, NTR_TRIALS="1", YW2_FIXED_CLOCK="1", YW2_CONTROL=str(self.ctl),
                   YW2_SCALE=str(scale), SDL_AUDIODRIVER="dummy", IE3_PLAY_SESSION=str(folder))
        for key in ("YW2_STATE_DIR", "YW2_WIDESCREEN", "YW2_CAPTURE_TITLE", "YW2_AUDIO_DUMP", "YW2_TRACE_FROM"):
            env.pop(key, None)
        if trace is not None:
            env["YW2_TRACE_FROM"] = str(trace)
        if renderer == "cpu":
            env.update(YW2_HEADLESS="1", SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software")
        else:
            env.pop("YW2_HEADLESS", None)
            if env.get("SDL_RENDER_DRIVER") == "software":
                env.pop("SDL_RENDER_DRIVER")
        if args.sdl_lib:
            env["LD_LIBRARY_PATH"] = str(args.sdl_lib)
        self.log = (folder / "game.log")
        self.output = open(self.log, "wb")
        self.proc = subprocess.Popen(["nice", "-n", "10", str(args.engine), "--play",
                                     "--data-dir", str(self.data), "--shots-dir", str(folder / "shots"),
                                     "--config", str(ini), "--module-dir", str(args.module_dir), str(args.cart)],
                                     env=env, stdout=self.output, stderr=subprocess.STDOUT)
        (folder / "pid").write_text(str(self.proc.pid))
        self.stop_monitor = threading.Event()
        self.resource_limit = False
        def monitor():
            while not self.stop_monitor.wait(2):
                try:
                    self.resource_check()
                except RuntimeError:
                    self.resource_limit = True
                    if self.proc.poll() is None:
                        self.proc.terminate()  # only this disposable test child
                    return
        threading.Thread(target=monitor, daemon=True).start()
        os.environ["IE3_PLAY_SESSION"] = str(folder)
        import ie3lib
        self.m = importlib.reload(ie3lib)
        try:
            self.m.proc()
        except BaseException:
            self.close()
            raise

    def send(self, commands):
        self.resource_check()
        # Control status advances once the last line STARTS, so a sequence
        # ending in wait would otherwise return before its frames elapsed.
        # An instantaneous marker after the commands is the completion fence.
        result = self.m.send([*commands, "log atmosphere commands complete"], timeout=self.args.timeout)
        self.resource_check()
        return result

    def resource_check(self):
        # Don't compete with preparation builds or fill the working disk.
        available = int(next(line.split()[1] for line in open("/proc/meminfo") if line.startswith("MemAvailable:")))
        if self.resource_limit or available < self.args.min_ram_mib * 1024 or shutil.disk_usage(self.folder).free < self.args.min_disk_mib * 1024**2:
            raise RuntimeError("Resource floor reached: stopping this test run")

    def settle(self, expected):
        # The house can already have its correct map/camera while the native
        # bag is still hidden for a few frames after the transition. Wait
        # without sending movement or clicks until free play is really back.
        last = None
        for _ in range(16):
            try:
                last = guard(self.m)
                confirm_field(last, expected)
                return
            except RuntimeError:
                self.send(["wait 15g"])
        raise RuntimeError(f"Field did not settle on {expected}: {last}")

    def snapshot(self, expected, name):
        self.send(["mark " + name, "shot " + name])
        actual = guard(self.m)
        confirm_field(actual, expected)
        self.send(["wait 5g"])
        if guard(self.m) != actual:
            raise RuntimeError("The camera or field changed after capture")
        image = self.ctl / (name + ".png")
        if not image.is_file():
            raise RuntimeError("No actual capture")
        mark = next(line.split() for line in (self.ctl / "marks").read_text().splitlines() if line.startswith(name + " "))
        return dict(state=actual, mark=mark[1:], image=str(image))

    def saved(self, map_label):
        slot = SLOTS[map_label]
        file = self.data / "savestates" / f"ie3ogre-slot{slot}.state"
        self.send([f"state save {slot}", "wait 15g"])
        deadline = time.monotonic() + 60
        while not file.is_file():
            self.resource_check()
            if time.monotonic() >= deadline or self.proc.poll() is not None:
                raise RuntimeError(f"Slot {slot} was not written")
            time.sleep(.1)
        if f"state: slot {slot} saved" not in self.log.read_text(errors="replace"):
            # The rename can come just before the log line.
            time.sleep(.5)
        if f"state: slot {slot} saved" not in self.log.read_text(errors="replace"):
            raise RuntimeError(f"Slot {slot} write not confirmed")
        return file

    def close(self):
        self.stop_monitor.set()
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(15)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.output.close()


def prepare(args, root):
    # A previous interrupted preparation may already have the exact outdoor
    # state on this binary. Copy only that slot, confirm the native load, and
    # resume the actual door route; never redo or alter the original fixture.
    if args.resume_outdoor:
        session = Session(args, root / "prepare", prepared=args.resume_outdoor, slot=SLOTS[OUTDOOR], scale=2)
    else:
        session = Session(args, root / "prepare", seed=args.seed_save, scale=1)
    try:
        if args.resume_outdoor:
            slot = SLOTS[OUTDOOR]
            session.send(["wait 240g", f"state load {slot}", "wait 120g"])
            if f"state: slot {slot} loaded" not in session.log.read_text(errors="replace"):
                raise RuntimeError("Cannot resume the outdoor state on this binary")
            a = session.data / "savestates" / f"ie3ogre-slot{slot}.state"
        else:
            session.send(BOOT)
            # Exact title input from the baseline; if the host is slower, use the
            # real field state as the stop condition (no blind input after it).
            for _ in range(25):
                st = session.m.get_state()
                if st["mgr"] == "Adventure":
                    break
                session.send(["hold a 3g", "wait 20g"])
            session.send(["scale 2", "wait 30g"])
        session.settle(OUTDOOR)
        outdoor = session.snapshot(OUTDOOR, "outdoor_seed")
        if not args.resume_outdoor:
            a = session.saved(OUTDOOR)
        session.send(HOUSE)
        session.settle(INDOOR)
        indoor = session.snapshot(INDOOR, "indoor_seed")
        b = session.saved(INDOOR)
        manifest = {"engine_sha256": sha(args.engine), "module_sha256": sha(args.module_dir / "ie3_eur.so"),
                    "seed_sha256": sha(args.seed_save), "slots": {OUTDOOR: sha(a), INDOOR: sha(b)},
                    "outdoor": outdoor, "indoor": indoor}
        (root / "prepared.json").write_text(json.dumps(manifest, indent=2))
    finally:
        session.close()
    return root


def capture(args, root, prepared, map_label, variant, trace=None):
    name = f"{'outdoor' if map_label == OUTDOOR else 'indoor'}-{variant}"
    slot = SLOTS[map_label]
    session = Session(args, root / name, variant, args.renderer, prepared=prepared / "prepare/data", slot=slot, trace=trace)
    try:
        # The same saved frame, scale and input-free warm-up for each variant.
        session.send(["wait 240g", f"state load {slot}", "wait 120g"])
        if f"state: slot {slot} loaded" not in session.log.read_text(errors="replace"):
            raise RuntimeError("Quick-state load not confirmed (build mismatch?)")
        result = session.snapshot(map_label, "sample")
        log = session.log.read_text(errors="replace")
        result["gpu_active"] = "gpu: renderer active (" in log
        result["gpu_log"] = [line for line in log.splitlines() if "gpu: " in line and "[gpu]" not in line][:12]
        result["software_gpu_device"] = any(name in " ".join(result["gpu_log"]).lower()
                                            for name in ("llvmpipe", "lavapipe", "swiftshader", "software device"))
        if args.renderer == "gpu" and not result["gpu_active"]:
            raise RuntimeError("No actual GPU renderer; not a GPU comparison")
        result["daylight_traces"] = log.count("host daylight rgb=")
        result["fog_traces"] = log.count("host fog level=")
        return result
    finally:
        session.close()


def reference_capture(root, stamp, label):
    """Reuse only an actual default capture of this exact prepared slot.
    This saves two additional state copies/runs when trying another effect."""
    scene = "outdoor" if label == OUTDOOR else "indoor"
    folder = root / (scene + "-default")
    slot = SLOTS[label]
    state_copy = folder / "data/savestates" / f"ie3ogre-slot{slot}.state"
    if sha(state_copy) != stamp["slots"][label]:
        raise RuntimeError("Reference did not load the same checkpoint")
    log = (folder / "game.log").read_text(errors="replace")
    if f"state: slot {slot} loaded" not in log:
        raise RuntimeError("Reference did not confirm the real quick-state load")
    ini = (folder / "data/ie3ogre.ini").read_text()
    if "sky_time = default" not in ini or "sky_weather = default" not in ini:
        raise RuntimeError("Reference is not the default atmosphere")
    value = json.loads((root / "comparison.json").read_text())[label]["default"]
    image = folder / "ctl/sample.png"
    if Path(value["image"]).resolve() != image.resolve() or not image.is_file() or value["gpu_active"]:
        raise RuntimeError("Reference is not the raw CPU capture")
    confirm_field(value["state"], label)
    return value


def compare_cpu(before, after):
    from PIL import Image, ImageChops
    with Image.open(before) as a, Image.open(after) as b:
        if a.size != b.size or a.size != (800, 960):
            raise RuntimeError(f"Expected actual 2x stacked raw LCDs, got {a.size} and {b.size}")
        a, b = a.convert("RGB"), b.convert("RGB")
        dif = ImageChops.difference(a, b)
        # The upper LCD (minimap) is 800x480; lower world is 640x480,
        # centred with black edges. Report exact RGB pixel differences.
        def count(region):
            cropped = dif.crop(region)
            pixels = cropped.get_flattened_data() if hasattr(cropped, "get_flattened_data") else cropped.getdata()
            return sum(1 for r, g, b in pixels if r or g or b)
        return {"upper_changed_pixels": count((0, 0, 800, 480)), "lower_changed_pixels": count((80, 480, 720, 960))}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("engine", "module-dir", "cart", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--seed-save", type=Path, help="disposable project ch1_marks_street.dat")
    parser.add_argument("--prepared", type=Path, help="prior output from --prepare-only, on this exact binary")
    parser.add_argument("--resume-outdoor", type=Path, help="private prepare/data directory with an already created slot 6; same binary only")
    parser.add_argument("--prepare-only", action="store_true")
    parser.add_argument("--renderer", choices=("cpu", "gpu"), default="cpu")
    parser.add_argument("--variant", choices=("sunset", "fog", "both"), default="both")
    parser.add_argument("--reference", type=Path, help="reuse a verified default CPU comparison on the same prepared slots")
    parser.add_argument("--sdl-lib", type=Path)
    parser.add_argument("--timeout", type=int, default=300)
    parser.add_argument("--min-ram-mib", type=int, default=1741)
    parser.add_argument("--min-disk-mib", type=int, default=3584)
    args = parser.parse_args()
    for name in ("engine", "module_dir", "cart", "out", "seed_save", "prepared", "resume_outdoor", "reference", "sdl_lib"):
        val = getattr(args, name)
        if val is not None:
            setattr(args, name, val.resolve())
    if not args.seed_save and not args.prepared:
        parser.error("Provide a project test save or a prepared directory")
    if args.reference and (not args.prepared or args.renderer != "cpu" or args.prepare_only):
        parser.error("Reference reuse requires the exact prepared directory and a CPU comparison")
    if args.resume_outdoor and (not args.seed_save or args.prepared):
        parser.error("Resume requires the project test seed and a partial preparation, not a finished prepared directory")
    if args.out.is_relative_to(REPO) or args.out.exists():
        parser.error("Output must be new and outside the repo")
    binary = args.engine.read_bytes()
    if (b"host daylight rgb=%.2f/%.2f/%.2f screen=bottom" not in binary
            or b"host fog level=%d flip=%d renderer=%s screen=bottom" not in binary):
        parser.error("This engine does not contain the corrected atmosphere trial")
    del binary
    if args.seed_save:
        sys.path.insert(0, str(REPO / "tools"))
        import ie3_save
        seed = args.seed_save.read_bytes()
        ie3_save.verify(seed)
        if ie3_save.decode_text(seed[ie3_save.B_MAP_LABEL:ie3_save.B_MAP_LABEL + ie3_save.B_MAP_LABEL_LEN]) != OUTDOOR:
            parser.error("The disposable save must be the Mark's Street project fixture")
    args.out.mkdir(mode=0o700)
    if args.prepared:
        prepared = args.prepared
    else:
        prepared = prepare(args, args.out)
    stamp = json.loads((prepared / "prepared.json").read_text())
    if stamp["engine_sha256"] != sha(args.engine) or stamp["module_sha256"] != sha(args.module_dir / "ie3_eur.so"):
        raise RuntimeError("Prepare again on the exact trial engine/module")
    for label, slot in SLOTS.items():
        if sha(prepared / "prepare/data/savestates" / f"ie3ogre-slot{slot}.state") != stamp["slots"][label]:
            raise RuntimeError("Prepared checkpoint changed")
    if args.prepare_only:
        print("Prepared two real verified free-field checkpoints; no atmosphere comparison yet.")
        return
    results = {}
    for label in SLOTS:
        before = reference_capture(args.reference, stamp, label) if args.reference else capture(args, args.out, prepared, label, "default")
        results[label] = {"default": before}
        for variant in (("sunset", "fog") if args.variant == "both" else (args.variant,)):
            after = capture(args, args.out, prepared, label, variant, trace=max(1, int(before["mark"][0]) - 5))
            after["same_field_camera"] = before["state"] == after["state"]
            if args.renderer == "cpu":
                after.update(compare_cpu(before["image"], after["image"]))
            results[label][variant] = after
            (args.out / "comparison.json").write_text(json.dumps(results, indent=2))
    print("Capture evidence recorded; inspect the actual images and trace before declaring the trial validated.")


if __name__ == "__main__":
    main()
