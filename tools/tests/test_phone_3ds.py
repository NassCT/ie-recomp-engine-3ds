"""Opt-in end-to-end phone preparation test, using a synthetic NCCH only.

IE3_PHONE_NDK and IE3_PHONE_HOST_LIB select already built tools. The Linux
shim below calls NDK Clang/LLD (only in this host test). If IE3_PHONE_QEMU and
IE3_PHONE_CC are set, also compile and link the *same* generated sources with
our actual ARM64 in-process LLVM compiler through its existing test CLI.
"""
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import phone_kit  # noqa: E402

SHIM = r'''
#include <spawn.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
extern char **environ;
/* Linux test-only shim. Production resolves the existing compiler library's
   functions, which compile in-process (they do not start a child). */
static int run(const char *tool, const char *const *args, int count, char *message, size_t size) {
    if (!tool || count < 0 || count > 10000) return 1;
    char **argv = calloc((size_t)count + 2, sizeof(char *));
    if (!argv) return 1;
    argv[0] = (char *)tool;
    for (int i = 0; i < count; ++i) argv[i+1] = (char *)args[i];
    pid_t pid;
    int code = posix_spawn(&pid, tool, NULL, NULL, argv, environ);
    free(argv);
    if (code) { snprintf(message,size,"could not start test tool (%d)",code); return 1; }
    int status;
    while (waitpid(pid, &status, 0) < 0) { if (errno != EINTR) return 1; }
    if (!WIFEXITED(status) || WEXITSTATUS(status)) { snprintf(message,size,"test tool failed"); return 1; }
    return 0;
}
int ie_cc_compile(const char *const *a, int n, char *m, size_t s) { return run(getenv("IE3_TEST_CLANG"),a,n,m,s); }
int ie_cc_link(const char *const *a, int n, char *m, size_t s) { return run(getenv("IE3_TEST_LLD"),a,n,m,s); }
'''


def synthetic_cartridge() -> bytes:
    # A single invented ARM function returning to its caller, in a minimal
    # executable NCCH. The accepted title/product are only metadata in this test.
    b = bytearray(0xA00)
    b[0x100:0x104] = b"NCCH"
    struct.pack_into("<Q", b, 0x118, 0x00040000000F7F00)
    b[0x150:0x15A] = b"CTR-P-AXGP"
    struct.pack_into("<I", b, 0x180, 0x400)
    b[0x18F] = 4
    struct.pack_into("<II", b, 0x1A0, 3, 2)
    struct.pack_into("<III", b, 0x210, 0x100000, 1, 4)
    b[0x600:0x605] = b".code"
    struct.pack_into("<I", b, 0x60C, 4)
    struct.pack_into("<I", b, 0x800, 0xE12FFF1E)  # bx lr
    return bytes(b)


PROGRESS = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_int, ctypes.c_int)


class Request(ctypes.Structure):
    _fields_ = [("compiler", ctypes.c_char_p), ("pack", ctypes.c_char_p), ("fd", ctypes.c_int),
                ("work", ctypes.c_char_p), ("kit_sha", ctypes.c_char_p), ("jobs", ctypes.c_int),
                ("progress", PROGRESS), ("user", ctypes.c_void_p)]


def verified_module(path: Path) -> None:
    phone_kit.arm64_elf(path)
    if "clockwork_module" not in phone_kit.elf_symbols(path):
        raise AssertionError("missing game module entry point")


@unittest.skipUnless(sys.platform.startswith("linux") and os.getenv("IE3_PHONE_NDK") and os.getenv("IE3_PHONE_HOST_LIB")
                     and shutil.which("cc"), "opt-in Linux test with an already installed Android NDK and host preparer")
class Phone3dsTest(unittest.TestCase):
    def test_synthetic_cartridge_to_real_arm64_library(self):
        ndk = Path(os.environ["IE3_PHONE_NDK"])
        toolchain = phone_kit.find_toolchain(ndk)
        library = ctypes.CDLL(os.environ["IE3_PHONE_HOST_LIB"])
        library.ie3_prepare_local.argtypes = [ctypes.POINTER(Request), ctypes.c_void_p, ctypes.c_size_t]
        library.ie3_prepare_local.restype = ctypes.c_int
        with tempfile.TemporaryDirectory(prefix="ie3-phone-test-") as tmp:
            root = Path(tmp)
            pack = root / "pack"
            phone_kit.pack(ndk, pack, "3.4.18")
            c = root / "shim.c"
            c.write_text(SHIM, encoding="utf-8")
            shim = root / "shim.so"
            subprocess.run(["cc", "-std=c11", "-shared", "-fPIC", "-Wall", "-Werror", str(c), "-o", str(shim)], check=True)
            old = {key: os.environ.get(key) for key in ("IE3_TEST_CLANG", "IE3_TEST_LLD")}
            os.environ["IE3_TEST_CLANG"] = str(toolchain / "bin/clang")
            os.environ["IE3_TEST_LLD"] = str(toolchain / "bin/ld.lld")
            try:
                cart = root / "synthetic.cxi"
                cart.write_bytes(synthetic_cartridge())
                work = root / "work"
                phases = set()
                with cart.open("rb") as f:
                    def run(stop_at=None):
                        def progress(_, phase, done):
                            phases.add(phase)
                            return int(phase == stop_at)
                        cb = PROGRESS(progress)
                        what = Request(os.fsencode(shim), os.fsencode(pack), f.fileno(), os.fsencode(work), b"a" * 64, 1, cb, None)
                        message = ctypes.create_string_buffer(4096)
                        code = library.ie3_prepare_local(ctypes.byref(what), message, len(message))
                        return code, message.value.decode(errors="replace")
                    # Stop after compiling; the next call should resume the real
                    # ARM64 objects instead of translating the cartridge again.
                    result = run(stop_at=3)
                    self.assertEqual(result[0], 2, result)
                    self.assertTrue((work / "translation.done").is_file())
                    objects = {p.name: p.stat().st_mtime_ns for p in (work / "obj").glob("*.o")}
                    self.assertTrue(objects)
                    # Optional actual phone compiler under AArch64 QEMU.
                    qemu, phone_cc = os.getenv("IE3_PHONE_QEMU"), os.getenv("IE3_PHONE_CC")
                    if qemu and phone_cc:
                        self.actual_phone_compiler(qemu, phone_cc, root, pack, work)
                    result = run()
                    self.assertEqual(result[0], 0, result)
                self.assertEqual(phases, set(range(5)))
                module = work / "module-ie3ogre"
                self.assertEqual({p.name for p in module.iterdir()}, {"module.json", "libie3_eur.so", "achievements"})
                verified_module(module / "libie3_eur.so")
                about = json.loads((module / "module.json").read_text())
                self.assertEqual(about["cartridge_sha256"], hashlib.sha256(cart.read_bytes()).hexdigest())
                self.assertEqual(about["library_sha256"], phone_kit.digest(module / "libie3_eur.so"))
                self.assertFalse((work / "gen").exists())
                self.assertEqual(cart.read_bytes(), synthetic_cartridge())
            finally:
                for key, value in old.items():
                    if value is None:
                        os.environ.pop(key, None)
                    else:
                        os.environ[key] = value

    def actual_phone_compiler(self, qemu, phone_cc, root, pack, work):
        sources, objects = root / "arm64-input", root / "arm64-objects"
        sources.mkdir()
        objects.mkdir()
        for p in (work / "gen").iterdir():
            shutil.copy2(p, sources)
        for name in ("module.c", "arm_ops.c"):
            shutil.copy2(pack / name, sources)
        flags = [x.replace("{pack}", str(pack)).replace("{gen}", str(sources)) for x in phone_kit.C_FLAGS]
        subprocess.run([qemu, phone_cc, "compile", str(sources), str(objects), *flags], check=True, timeout=180)
        response = root / "arm64-objects.rsp"
        response.write_text("\n".join(f'"{p}"' for p in sorted(objects.glob("*.o"))) + "\n")
        out = root / "libie3-actual-phone-compiler.so"
        flags = [x.replace("{pack}", str(pack)).replace("{out}", str(out)).replace("{objects}", str(response)) for x in phone_kit.LINK_FLAGS]
        subprocess.run([qemu, phone_cc, "link", *flags], check=True, timeout=180)
        verified_module(out)
        print("Actual ARM64 phone LLVM compiler: synthetic 3DS module linked, 16 KiB, clockwork_module exported")


if __name__ == "__main__":
    unittest.main()
