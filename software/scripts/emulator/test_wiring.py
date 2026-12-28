"""What the motor does with the firmware's pin levels on every kind of box (no QEMU, no GDB).

Run: python -m unittest discover -s software/scripts/emulator -p 'test_*.py'
"""
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "gdbside"))

import wiring  # noqa: E402


def lock_and_unlock(box, inverted, first_pin):
    return box.drive(True, inverted, first_pin), box.drive(False, inverted, first_pin)


class EveryKindOfBox(unittest.TestCase):
    def test_the_right_settings_close_and_open_every_box(self):
        for board in wiring.BOARDS:
            for motor in wiring.MOTORS:
                box = wiring.Wiring(board, motor)
                self.assertEqual(lock_and_unlock(box, motor == "turned", box.motor_first), (1, -1), (board, motor))

    def test_the_wrong_direction_opens_a_box_at_lock_and_closes_it_at_unlock(self):
        for board in wiring.BOARDS:
            for motor in wiring.MOTORS:
                box = wiring.Wiring(board, motor)
                self.assertEqual(lock_and_unlock(box, motor != "turned", box.motor_first), (-1, 1), (board, motor))

    def test_a_box_whose_firmware_takes_it_for_the_other_board_moves_one_way_only(self):
        box = wiring.Wiring("v1.0")
        self.assertEqual((box.enter, box.motor_first), (46, 12))
        self.assertEqual(lock_and_unlock(box, False, 46), (1, 0))       # it closes and does not open
        self.assertEqual(lock_and_unlock(box, True, 46), (0, 1))
        self.assertEqual(lock_and_unlock(wiring.Wiring("v1.0", "turned"), False, 46), (-1, 0))
        self.assertEqual(lock_and_unlock(wiring.Wiring("v1.1"), False, 12), (1, 0))

    def test_a_board_or_motor_it_does_not_know_is_refused(self):
        with self.assertRaises(KeyError):
            wiring.Wiring("v9")
        with self.assertRaises(ValueError):
            wiring.Wiring(motor="sideways")


if __name__ == "__main__":
    unittest.main()
