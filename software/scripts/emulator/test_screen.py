"""Tests of the screen recorder: the pictures it writes, and which ones it keeps.

    python3 -m unittest discover -s software/scripts/emulator -p 'test_*.py'
"""
import base64
import json
import os
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "gdbside")]

import pack     # noqa: E402
import screen   # noqa: E402

RED, GREEN, BLUE, WHITE = 0xF800, 0x07E0, 0x001F, 0xFFFF


def rgb565(values):
    return struct.pack(f"<{len(values)}H", *values)


def decode(data):
    """-> (width, height, rows of (r, g, b)) of the PNGs this module writes: 8 bit, filter 0."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at, parts = 8, {}
    while at < len(data):
        size, tag = struct.unpack(">I4s", data[at:at + 8])
        body = data[at + 8:at + 8 + size]
        assert zlib.crc32(tag + body) == struct.unpack(">I", data[at + 8 + size:at + 12 + size])[0]
        parts[tag] = parts.get(tag, b"") + body
        at += 12 + size
    w, h, depth, kind = struct.unpack(">IIBB", parts[b"IHDR"][:10])
    assert depth == 8 and b"IEND" in parts
    pixel = 1 if kind == 3 else 3
    raw, rows = zlib.decompress(parts[b"IDAT"]), []
    assert len(raw) == h * (1 + w * pixel)
    for y in range(h):
        line = raw[y * (1 + w * pixel):(y + 1) * (1 + w * pixel)]
        assert line[0] == 0
        cells = [line[1 + x * pixel:1 + (x + 1) * pixel] for x in range(w)]
        if kind == 3:
            cells = [parts[b"PLTE"][3 * c[0]:3 * c[0] + 3] for c in cells]
        rows.append([tuple(c) for c in cells])
    return w, h, rows


class Png(unittest.TestCase):
    def test_a_page_keeps_its_colours_and_its_places(self):
        w, h, rows = decode(screen.png(rgb565([RED, GREEN, BLUE, WHITE, 0, RED]), 3, 2))
        self.assertEqual((w, h), (3, 2))
        self.assertEqual(rows, [[(255, 0, 0), (0, 255, 0), (0, 0, 255)], [(255, 255, 255), (0, 0, 0), (255, 0, 0)]])

    def test_a_picture_of_many_colours_is_kept_too(self):
        values = list(range(0, 65536, 109))[:600]
        _, _, rows = decode(screen.png(rgb565(values), 30, 20))
        c = values[45]
        self.assertEqual(rows[1][15], ((c >> 11) << 3 | c >> 13, (c >> 5 & 63) << 2 | (c >> 5 & 63) >> 4,
                                       (c & 31) << 3 | (c & 31) >> 2))


class Kept(unittest.TestCase):
    def setUp(self):
        self.panel = None
        self.kept = []
        self.screen = screen.Screen(lambda: self.panel, lambda t, text: self.kept.append((t, text)))

    def page(self, colour):
        self.panel = rgb565([colour] * (screen.WIDTH * screen.HEIGHT))

    def send(self, now, colour=None, changed=True):
        self.screen.begin()
        if colour is not None:
            self.page(colour)
        self.screen.end(now, changed)

    def times(self):
        return [t for t, _ in self.kept]

    def test_a_new_page_is_kept_when_the_panel_has_all_of_it(self):
        self.screen.begin()
        self.page(RED)
        self.screen.flush(1000)
        self.assertEqual(self.kept, [])
        self.screen.end(1010, True)
        self.assertEqual(self.times(), [1010])
        w, h, rows = decode(base64.b64decode(self.kept[0][1]))
        self.assertEqual((w, h, rows[239][319]), (320, 240, (255, 0, 0)))

    def test_of_a_quick_series_the_newest_picture_is_kept(self):
        self.send(1000, RED)
        self.send(1030, GREEN)
        self.send(1060, BLUE)
        self.assertEqual(self.times(), [1000])
        self.screen.flush(1099)
        self.assertEqual(self.times(), [1000])
        self.screen.flush(1100)
        self.assertEqual(self.times(), [1000, 1100])
        self.assertEqual(decode(base64.b64decode(self.kept[1][1]))[2][0][0], (0, 0, 255))

    def test_the_same_picture_is_kept_once(self):
        self.send(1000, RED)
        self.send(2000, RED)
        self.send(3000, changed=False)
        self.screen.flush(4000)
        self.assertEqual(self.times(), [1000])

    def test_the_last_picture_of_a_run_is_kept_whatever_its_time(self):
        self.send(1000, RED)
        self.send(1020, GREEN)
        self.screen.flush(1025, last=True)
        self.assertEqual(self.times(), [1000, 1025])

    def test_a_box_without_a_picture_in_psram_leaves_none(self):
        self.send(1000)
        self.assertEqual(self.kept, [])


class RunFile(unittest.TestCase):
    def pack(self, records):
        with tempfile.TemporaryDirectory() as folder:
            with open(os.path.join(folder, "world.jsonl"), "w") as f:
                for rec in records:
                    f.write(json.dumps(rec) + "\n")
            return pack.pack_run(folder)

    def test_the_pictures_are_in_the_run_file_each_once(self):
        d, facts = self.pack([{"k": "f", "t": 1000, "b": "one"}, {"k": "f", "t": 1200, "b": "two"},
                              {"k": "f", "t": 1400, "b": "one"}])
        self.assertEqual(d["screen"], {"w": 320, "h": 240, "format": "png", "uniq": ["one", "two"],
                                       "frames": [[1000, 0], [1200, 1], [1400, 0]]})
        self.assertEqual(facts["pictures_recorded"], 3)

    def test_a_run_without_pictures_has_no_screen(self):
        d, facts = self.pack([{"k": "l", "t": 1000, "duty": 255}])
        self.assertNotIn("screen", d)
        self.assertEqual(facts["pictures_recorded"], 0)

    def test_a_long_run_keeps_its_first_and_last_picture_within_the_budget(self):
        uniq = [str(i) * 100 for i in range(10, 90)]
        frames = [[100 * i, i] for i in range(80)]
        kept, times = pack.thin_frames(uniq, frames, budget=2000)
        self.assertLessEqual(sum(len(u) for u in kept), 2000)
        self.assertEqual((times[0], times[-1][0]), ([0, 0], 7900))
        self.assertEqual((kept[times[0][1]], kept[times[-1][1]]), (uniq[0], uniq[-1]))
        self.assertEqual(sorted(i for _, i in times), list(range(len(kept))))


if __name__ == "__main__":
    unittest.main()
