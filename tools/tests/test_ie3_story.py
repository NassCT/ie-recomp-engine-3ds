"""The story route read from a chapter's master script (tools/ie3_play/story.py), on a script made up here."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "ie3_play"))
import story  # noqa: E402


def script():
    nodes, code, text = [], b"", b""

    def node(op, *args):
        nodes.append(op)
        return struct.pack(f"<HHI{len(args)}i", len(nodes), 8 + 4 * len(args), 0x1000000 | op, *args)

    def when(kind, person=None):
        nonlocal text
        out = node(story.TRIGGER, 17, 1, kind) + node(story.MAP, 52, 0, 0)
        name = b"mr22b02\0"
        text += struct.pack("<HBB", len(nodes), 2, 4 + len(name)) + name
        out += node(story.EQUAL, 81, 51500, story.STEP)
        return out + (node(story.EQUAL, story.TALKED, 0, person) if person else b"")

    code += when(4119) + node(story.BEGIN, 17, 0, 0) + node(story.PLACE, 1, 3170, 1, 96256, 983, -28672)
    code += node(story.END, 17, 0, 0)
    code += when(4116, 3170) + node(story.BEGIN, 17, 0, 0) + node(0x12018, 1, 32051500) + node(story.END, 17, 0, 0)
    head = struct.pack("<4s4xIHHII", b"SSD\0", 32 + len(code) + len(text), len(nodes), 0, len(code), len(text))
    return head.ljust(32, b"\0") + code + text


class Story(unittest.TestCase):
    def test_a_person_moves_the_story_on(self):
        found = story.route(script(), {32051500: b"\0\0ACiao, friend.\0"})
        self.assertEqual(len(found), 1)
        step, where, at, event, words = found[0]
        self.assertEqual((step, where, at, event), (51500, "mr22b02", [(23.5, -7.0)], 32051500))
        self.assertIn("Ciao, friend.", words)

    def test_people_who_only_chat_are_left_out(self):
        raw = script().replace(struct.pack("<i", 32051500), struct.pack("<i", 32058010))
        self.assertEqual(story.route(raw, {}), [])
        self.assertEqual(len(story.route(raw, {}, every=True)), 1)

    def test_lz10(self):
        self.assertEqual(story.lz10(b"\x10\x09\x00\x00\x10abc\x30\x02"), b"abcabcabc")

    def test_lz10_leaves_the_rest_alone(self):
        self.assertEqual(story.lz10(b"SSD\0"), b"SSD\0")


if __name__ == "__main__":
    unittest.main()
