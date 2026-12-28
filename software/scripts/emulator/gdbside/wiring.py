"""How a box is wired, and what its motor does with the levels the firmware gives its pins. No gdb
import: test_wiring.py tests it on the host.

Boxes differ in two ways, and calibration finds out which one the firmware runs on:

- the board: up to v1.0 the right button is on GPIO46 and the motor's first pin on GPIO12, from v1.1
  on the other way round (hardware/pcb/README.md, constants/Pins.h);
- the motor: in some boxes it turns the other way round.
"""

BOARDS = {"v1.1": (12, 46), "v1.0": (46, 12)}      # the right button's pin, the motor's first pin
MOTORS = ("usual", "turned")


class Wiring:
    def __init__(self, board="v1.1", motor="usual"):
        if motor not in MOTORS:
            raise ValueError(f"motor is one of {MOTORS}")
        self.enter, self.motor_first = BOARDS[board]
        self.turned = motor == "turned"

    def drive(self, locking, inverted, first_pin):
        """Which way Motor::lock (`locking`) or Motor::unlock drives the paddle: 1 towards locked,
        -1 towards open, 0 not at all.

        The firmware gives its two motor pins opposite levels, and `inverted` (Motor::isInverted)
        changes them over. The second pin is the motor's on every board. The first one (`first_pin`,
        Pins::MOTOR::A) is only on the board the firmware takes this one for. On the other board
        that level goes to the button, the motor driver's own resistor holds its input low, and the
        motor moves only when the second pin is the high one.
        """
        first = bool(locking) == bool(inverted)
        second = not first
        if first_pin != self.motor_first:
            first = False
        drive = int(second) - int(first)
        return -drive if self.turned else drive
