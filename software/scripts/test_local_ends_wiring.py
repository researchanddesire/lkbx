#!/usr/bin/env python3
"""Check that the box keeps the two ends that nobody else knows.

The end of a timer the wearer started and the end of the day after an emergency
unlock are kept by services/localEnds.cpp. The rules are unit-tested in
test/test_lost_clock, the storage in test_local_ends_store.py and the sleep in
test/test_idle. The places that have to go through them need the device
toolchain, so these checks read their source.
"""
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "firmware" / "src"
KEEPER = SOURCE / "services" / "localEnds.cpp"


def read(name):
    return (SOURCE / name).read_text(encoding="utf-8")


def block(text, signature):
    """The braces that follow `signature`."""
    opening = text.index("{", text.index(signature))
    depth = 0
    for index in range(opening, len(text)):
        depth += {"{": 1, "}": -1}.get(text[index], 0)
        if depth == 0:
            return text[opening:index + 1]
    raise AssertionError(f"unterminated body for {signature}")


def writers(pattern):
    """The source files with a match for `pattern`, without the keeper."""
    return sorted(
        str(path.relative_to(SOURCE))
        for path in SOURCE.rglob("*")
        if path.suffix in (".cpp", ".h", ".hpp", ".inc") and path != KEEPER
        and re.search(pattern, path.read_text(encoding="utf-8")))


class LocalEnds(unittest.TestCase):
    def test_a_start_puts_them_in_order_before_the_clock_can_be_set(self):
        body = block(read("services/board.cpp"), "void initServices()")
        checked = body.index("localEnds::checkAtStart()")
        for later in ("initNimble(", "initWM("):
            self.assertLess(checked, body.index(later), later)

    def test_an_emergency_unlock_starts_its_day_through_them(self):
        action = block(read("state/LKBX.h"), "auto emergencyUnlockAction")
        self.assertIn("localEnds::startLockoutLocked(kLockoutMs);", action)
        # A lockout that starts anywhere else would have no note to go on with.
        self.assertEqual(
            writers(r"putBool\(\s*(Keys::Base::)?isEBlocked,\s*true"), [])
        self.assertEqual(
            writers(r"put\w+\(\s*(Keys::Base::)?emergency(End|Left|Kept)\b"),
            [])

    def test_a_timer_of_the_wearer_is_stored_through_them(self):
        body = block(read("utils/clockCorrection.cpp"),
                     "bool saveLocalLockTimerDuration(")
        self.assertIn("localEnds::storeTimerLocked(", body)

    def test_the_note_is_kept_up_to_date_while_the_box_is_awake(self):
        self.assertIn("localEnds::serviceTime();",
                      block(read("services/activityLog.cpp"),
                            "void initActivityLogTask()"))

    def test_an_end_is_compared_with_the_clock_it_was_made_on(self):
        # A box without the time has a clock that started in 1970. Compared
        # with that, an end from before never comes, and the other way round
        # every end is over.
        for name, rule in (
                ("state/Guard.h", "lostClock::timeIsUp("),
                ("state/Actions.h", "lostClock::timeIsUp("),
                ("state/LKBX.cpp", "lostClock::countedDown("),
                ("utils/countdownWatch.h", "lostClock::countedDown("),
                ("utils/emergencyLockout.h", "lostClock::timeIsUp(")):
            with self.subTest(name):
                self.assertIn(rule, read(name))
        # How much is left may be asked directly, whether it is over may not.
        # isLockWindowOver (utils/breakTiming.h) is only asked by a box that
        # has the dashboard's time, about a session of the dashboard.
        end = r"\b(\w+\.)?(end|endMs|lockEnd|lockEndDatetimeMs|emergencyEnd)\b"
        now = r"\b(\w+\.)?(now|nowMs|currentDatetimeMs)\b"
        self.assertEqual(
            writers(rf"{end}\s*<=?\s*{now}|{now}\s*>=?\s*{end}"),
            ["utils/breakTiming.h", "utils/lostClock.h"])


if __name__ == "__main__":
    unittest.main()
