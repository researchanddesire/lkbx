"""An update offered to the emulated box: python -m unittest test_offer"""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "gdbside"))
import offer      # noqa: E402
import scenario   # noqa: E402

BASE = 0x3FCA8000
OFFSETS = {"shouldUpdate": 4, "updateAvailable": 5, "assignedTrack": 56,
           "targetVersion": 108, "nextHopVersion": 132, "releaseId": 156}
VALID, DECISION = BASE, BASE + 4


class Memory:
    """The box's RAM around the decision, with empty strings in it."""

    def __init__(self):
        self.data = bytearray(256)
        for name in offer.TEXTS:
            at = DECISION + OFFSETS[name]
            self.write(at, struct.pack("<II", at + offer.TEXT, 0))

    def read(self, address, size):
        return bytes(self.data[address - BASE:address - BASE + size])

    def write(self, address, data):
        self.data[address - BASE:address - BASE + len(data)] = data

    def text(self, address):
        start, size = struct.unpack("<II", self.read(address, 8))
        return self.read(start, size + 1)


class OfferTest(unittest.TestCase):
    def setUp(self):
        self.memory = Memory()

    def make(self):
        offer.make(self.memory.read, self.memory.write, VALID, DECISION, OFFSETS)

    def test_the_box_finds_a_checked_offer_that_is_due(self):
        self.make()
        self.assertEqual(self.memory.read(VALID, 1), b"\1")
        for name in offer.FLAGS:
            self.assertEqual(self.memory.read(DECISION + OFFSETS[name], 1), b"\1", name)
        for name, text in offer.TEXTS.items():
            self.assertEqual(self.memory.text(DECISION + OFFSETS[name]), text.encode() + b"\0", name)

    def test_the_same_release_is_offered_again_at_the_next_start(self):
        self.make()
        before = bytes(self.memory.data)
        self.make()
        self.assertEqual(bytes(self.memory.data), before)

    def test_every_text_fits_into_the_string_itself(self):
        for text in offer.TEXTS.values():
            self.assertLessEqual(len(text), offer.SHORT)
        at = DECISION + OFFSETS["releaseId"]
        with self.assertRaises(ValueError):
            offer.set_text(self.memory.read, self.memory.write, at, "x" * (offer.SHORT + 1))

    def test_a_string_on_the_heap_is_left_alone(self):
        at = DECISION + OFFSETS["releaseId"]
        self.memory.write(at, struct.pack("<II", BASE + 0x1000, 20))
        before = bytes(self.memory.data)
        with self.assertRaises(ValueError):
            offer.set_text(self.memory.read, self.memory.write, at, "short")
        self.assertEqual(bytes(self.memory.data), before)

    def test_a_scenario_can_ask_for_each_kind(self):
        self.assertEqual(scenario.WORLD["update"], offer.KINDS)


if __name__ == "__main__":
    unittest.main()
