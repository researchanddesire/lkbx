"""The emulated dial stops and goes round where the firmware's encoder library does.

    python3 -m unittest test_dial.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "gdbside"))

from dial import turned  # noqa: E402

STEPS = 4


def shown(position, low, high):
    """What readEncoder answers: whole steps, held between the ends."""
    whole = int(position / STEPS)
    return max(low, min(high, whole))


class Dial(unittest.TestCase):
    def turn(self, position, counts, low, high, circle=False):
        return turned(position, counts, STEPS, low * STEPS, high * STEPS, circle)

    def test_between_the_ends_every_count_counts(self):
        self.assertEqual(self.turn(40, 4, 0, 100), 44)
        self.assertEqual(self.turn(40, -8, 0, 100), 32)
        self.assertEqual(self.turn(40, 0, 0, 100), 40)

    def test_it_stops_at_both_ends_and_the_first_step_back_moves(self):
        top = self.turn(390, 500, 0, 100)
        self.assertEqual(shown(top, 0, 100), 100)
        self.assertEqual(shown(self.turn(top, -4, 0, 100), 0, 100), 99)
        bottom = self.turn(130, -500, 30, 100)
        self.assertEqual(shown(bottom, 30, 100), 30)
        self.assertEqual(shown(self.turn(bottom, 4, 30, 100), 30, 100), 31)

    def test_a_menu_goes_round(self):
        rows = [0]
        position = 0
        for _ in range(9):
            position = self.turn(position, 4, 0, 7, circle=True)
            rows.append(shown(position, 0, 7))
        self.assertEqual(rows, [0, 1, 2, 3, 4, 5, 6, 7, 0, 1])
        self.assertEqual(shown(self.turn(0, -4, 0, 7, circle=True), 0, 7), 7)


if __name__ == "__main__":
    unittest.main()
