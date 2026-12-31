# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Validates all the embedded Metal Shading Language (MSL 2.3) PICA200 shaders in
runtime/src/video/gpu/shaders.inc against SDL3 GPU Metal resource-binding conventions
and checks that SPIR-V and MSL shaders stay synchronized with GLSL sources."""
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GPU_DIR = ROOT / "runtime" / "src" / "video" / "gpu"
SHADERS_DIR = GPU_DIR / "shaders"
SHADERS_INC = GPU_DIR / "shaders.inc"
GPU_CPP = GPU_DIR / "gpu.cpp"
SDL_CPP = ROOT / "runtime" / "src" / "frontend" / "sdl.cpp"

SHADER_NAMES = (
    "pica_vert",
    "pica_frag",
    "pica_opaque_frag",
    "fullscreen_vert",
    "blit_lcd_frag",
    "pica_wdepth_frag",
    "soft_shadows_frag",
    "soft_shadows_soften_frag",
)


def extract_c_array(text: str, symbol: str) -> bytes:
    m = re.search(rf"static const unsigned char {re.escape(symbol)}\[\]\s*=\s*\{{([^}}]+)\}};", text)
    if not m:
        raise AssertionError(f"Array {symbol} not found in {SHADERS_INC}")
    return bytes(int(h, 16) for h in re.findall(r"0x[0-9a-fA-F]+", m.group(1)))


def extract_struct_body(source: str, struct_name: str) -> str:
    m = re.search(rf"struct\s+{re.escape(struct_name)}\s*\{{([^}}]+)\}};", source, re.S)
    if not m:
        raise AssertionError(f"struct {struct_name} not found in MSL source")
    return m.group(1)


def extract_user_varyings(struct_body: str) -> dict[int, str]:
    out: dict[int, str] = {}
    for m in re.finditer(r"\b(float[234]?|int[234]?|uint[234]?)\s+\w+\s+\[\[user\(locn(\d+)\)\]\];", struct_body):
        out[int(m.group(2))] = m.group(1)
    return out


class MetalMslShadersTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.inc_text = SHADERS_INC.read_text(encoding="utf-8")
        cls.spirv = {name: extract_c_array(cls.inc_text, f"SPIRV_{name}") for name in SHADER_NAMES}
        cls.msl_bytes = {name: extract_c_array(cls.inc_text, f"MSL_{name}") for name in SHADER_NAMES}
        cls.msl = {}
        for name, raw in cls.msl_bytes.items():
            # SDL_gpu_metal.m passes code_size to NSString initWithBytes:length:encoding:NSUTF8StringEncoding.
            if b"\x00" in raw:
                raise AssertionError(f"MSL_{name} contains embedded/trailing NUL byte")
            cls.msl[name] = raw.decode("utf-8")

    def test_all_spirv_headers_valid(self):
        for name, raw in self.spirv.items():
            self.assertGreaterEqual(len(raw), 20, f"SPIRV_{name} too short")
            self.assertEqual(len(raw) % 4, 0, f"SPIRV_{name} not 4-byte aligned")
            magic = struct.unpack("<I", raw[:4])[0]
            self.assertEqual(magic, 0x07230203, f"SPIRV_{name} invalid SPIR-V magic")

    def test_all_msl_common_structure_and_no_glsl_leaks(self):
        glsl_leaks = (
            "#version",
            "layout(",
            "gl_VertexID",
            "sampler2D",
            "texelFetch",
            "textureLod(",
            "discard;",
            r"\bivec[234]\b",
            r"\bvec[234]\b",
        )
        for name, src in self.msl.items():
            self.assertIn("#include <metal_stdlib>", src, f"MSL_{name} missing metal_stdlib")
            self.assertIn("using namespace metal;", src, f"MSL_{name} missing metal namespace")
            self.assertIn("main0(", src, f"MSL_{name} missing main0 entrypoint")
            for leak in glsl_leaks:
                if leak.startswith(r"\b"):
                    self.assertNotRegex(src, leak, f"GLSL syntax leak {leak!r} in MSL_{name}")
                else:
                    self.assertNotIn(leak, src, f"GLSL syntax leak {leak!r} in MSL_{name}")

    def test_pica_vert_bindings_and_clip_distance(self):
        src = self.msl["pica_vert"]
        self.assertIn("vertex main0_out main0(", src)
        self.assertIn("main0_in in [[stage_in]]", src)
        self.assertIn("[[buffer(0)]]", src)
        self.assertNotIn("[[buffer(1)]]", src)
        self.assertNotIn("[[texture(", src)
        self.assertNotIn("[[sampler(", src)

        # Vertex input attributes 0..5 match GpuVertex (6x FLOAT4 in gpu.cpp).
        in_body = extract_struct_body(src, "main0_in")
        for idx in range(6):
            self.assertRegex(
                in_body,
                rf"float4\s+\w+\s+\[\[attribute\({idx}\)\]\];",
                f"pica_vert missing float4 [[attribute({idx})]]",
            )

        # Vertex outputs: locn0..5, [[position]], and 2-element [[clip_distance]] without unused clip user varyings.
        out_body = extract_struct_body(src, "main0_out")
        self.assertIn("[[position]]", out_body)
        self.assertRegex(out_body, r"float\s+gl_ClipDistance\s+\[\[clip_distance\]\]\s*\[2\];")
        self.assertNotIn("[[user(clip0)]]", out_body)
        self.assertNotIn("[[user(clip1)]]", out_body)

        vert_out = extract_user_varyings(out_body)
        self.assertEqual(
            vert_out,
            {0: "float4", 1: "float4", 2: "float4", 3: "float4", 4: "float4", 5: "float"},
        )

    def test_pica_frag_and_wdepth_bindings_and_stage_interface_parity(self):
        vert_out = extract_user_varyings(extract_struct_body(self.msl["pica_vert"], "main0_out"))

        for name, expect_wdepth, expect_early_z in (
            ("pica_frag", False, False),
            ("pica_opaque_frag", False, True),
            ("pica_wdepth_frag", True, False),
        ):
            src = self.msl[name]
            self.assertIn("fragment main0_out main0(", src)
            self.assertIn("main0_in in [[stage_in]]", src)
            self.assertIn("[[buffer(0)]]", src)
            self.assertNotIn("[[buffer(1)]]", src)
            self.assertIn("[[position]]", src)
            if expect_early_z:
                self.assertRegex(src, r"\[\[\s*early_fragment_tests\s*\]\]")
                self.assertNotIn("discard_fragment();", src)
            else:
                self.assertIn("discard_fragment();", src)
                self.assertNotRegex(src, r"\[\[\s*early_fragment_tests\s*\]\]")

            # Exact 1:1 stage interface match with pica_vert.
            frag_in = extract_user_varyings(extract_struct_body(src, "main0_in"))
            self.assertEqual(frag_in, vert_out, f"Vertex->fragment varying mismatch in {name}")

            # Exact SDL3 Metal texture/sampler argument table order: tex0=0, tex1=1, tex2=2, luts=3.
            sig_m = re.search(r"fragment main0_out main0\(([^\n]+)\)", src)
            self.assertIsNotNone(sig_m, f"Fragment signature not found in {name}")
            sig = sig_m.group(1)
            for idx, tex_name in ((0, "tex0"), (1, "tex1"), (2, "tex2"), (3, "luts")):
                self.assertIn(f"texture2d<float> {tex_name} [[texture({idx})]]", sig)
                self.assertIn(f"sampler {tex_name}Smplr [[sampler({idx})]]", sig)
            self.assertNotIn("[[texture(4)]]", sig)
            self.assertNotIn("[[sampler(4)]]", sig)

            # LUTs must be fetched via luts.read(...) (texture(3)), never mixed up with tex0..tex2.
            self.assertIn("luts.read(uint2(", src)
            self.assertIn(".sample(", src)

            out_body = extract_struct_body(src, "main0_out")
            self.assertIn("[[color(0)]]", out_body)
            if expect_wdepth:
                self.assertIn("[[depth(any)]]", out_body)
                self.assertIn("out.gl_FragDepth =", src)
            else:
                self.assertNotIn("[[depth(any)]]", out_body)
                self.assertNotIn("gl_FragDepth", src)

    def test_fullscreen_vert_and_blit_lcd_frag_bindings(self):
        vs = self.msl["fullscreen_vert"]
        self.assertIn("vertex main0_out main0(uint gl_VertexIndex [[vertex_id]])", vs)
        self.assertIn("[[position]]", vs)
        self.assertNotIn("[[stage_in]]", vs)
        self.assertNotIn("[[attribute(", vs)
        self.assertNotIn("[[buffer(", vs)
        self.assertNotIn("[[texture(", vs)
        self.assertNotIn("[[sampler(", vs)

        fs = self.msl["blit_lcd_frag"]
        self.assertIn("fragment main0_out main0(", fs)
        self.assertIn("[[buffer(0)]]", fs)
        self.assertIn("texture2d<float> src [[texture(0)]]", fs)
        self.assertIn("sampler srcSmplr [[sampler(0)]]", fs)
        self.assertIn("[[color(0)]]", fs)
        self.assertIn("[[position]]", fs)
        self.assertIn("src.sample(srcSmplr,", fs)
        self.assertNotIn("[[buffer(1)]]", fs)
        self.assertNotIn("[[texture(1)]]", fs)

    def test_gpu_and_sdl_wire_msl_backend(self):
        gpu_src = GPU_CPP.read_text(encoding="utf-8")
        sdl_src = SDL_CPP.read_text(encoding="utf-8")
        self.assertIn("SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN", sdl_src)
        self.assertIn("select_shader_backend(", gpu_src)
        for name in SHADER_NAMES:
            self.assertIn(f"MSL_{name}", gpu_src)

    def test_glsl_recompiles_to_matching_msl_interface_when_tools_installed(self):
        if not (shutil.which("glslangValidator") and shutil.which("spirv-cross")):
            self.skipTest("glslangValidator and spirv-cross required for live regeneration check")
        specs = (
            ("pica.vert", "pica_vert", []),
            ("pica.frag", "pica_frag", []),
            ("pica.frag", "pica_opaque_frag", ["-DNO_ALPHA_TEST"]),
            ("fullscreen.vert", "fullscreen_vert", []),
            ("blit_lcd.frag", "blit_lcd_frag", []),
            ("pica.frag", "pica_wdepth_frag", ["-DWDEPTH"]),
            ("soft_shadows.frag", "soft_shadows_frag", []),
            ("soft_shadows.frag", "soft_shadows_soften_frag", ["-DSOFTEN"]),
        )
        attr_re = re.compile(r"\[\[\s*(?:buffer|texture|sampler|attribute|color|depth|user|clip_distance|vertex_id|position|stage_in|early_fragment_tests)[^\]]*\]\]")
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            for src_file, name, defs in specs:
                spv = tmp / f"{name}.spv"
                subprocess.run(
                    ["glslangValidator", "-V", "--target-env", "vulkan1.0", *defs, str(SHADERS_DIR / src_file), "-o", str(spv)],
                    check=True,
                    capture_output=True,
                )
                regenerated = subprocess.run(
                    [
                        "spirv-cross",
                        "--msl",
                        "--msl-version",
                        "20300",
                        "--msl-decoration-binding",
                        "--msl-no-clip-distance-user-varying",
                        str(spv),
                    ],
                    check=True,
                    capture_output=True,
                ).stdout.decode("utf-8")
                self.assertEqual(
                    attr_re.findall(self.msl[name]),
                    attr_re.findall(regenerated),
                    f"MSL_{name} Metal resource/interface attributes drifted from {src_file}",
                )


if __name__ == "__main__":
    unittest.main()
