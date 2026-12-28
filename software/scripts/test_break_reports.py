#!/usr/bin/env python3
"""A break the dashboard has not heard of is reported again, and a break it
dates counts from that date.

The rules are native tests (test_lock_report_reconcile, test_break). The code
that applies them runs only on the box, so where it is applied is read from
the sources here.
"""
import re
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[1] / "firmware" / "src"


def code(name):
    """The file without its comments, so a rule named in one does not count."""
    text = (SRC / name).read_text(encoding="utf-8")
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


def body(text, signature):
    """The function that starts at `signature`, up to its closing brace."""
    start = text.index(signature)
    return text[start:text.index("\n}\n", start)]


class BreakReports(unittest.TestCase):
    def test_every_answer_from_the_dashboard_can_repeat_the_break(self):
        # Wherever the running box takes the dashboard's word: the MQTT sync,
        # the reconcile after a late first connection, the state read.
        wifi = code("state/LKBX.wifi.cpp")
        places = {
            "MQTT sync": code("services/helpers/initMQTT.h"),
            "reconcile": body(wifi, "void LKBX::runMqttConnection"),
            "state read": body(wifi, "void LKBX::serviceStateRead"),
        }
        for place, text in places.items():
            with self.subTest(place):
                self.assertEqual(text.count("repeatUnheardBreak(outcome)"), 1)
                self.assertLess(text.index("SyncOutcome outcome"),
                                text.index("repeatUnheardBreak(outcome)"))

    def test_the_break_is_repeated_only_while_the_box_is_on_it(self):
        repeat = body(code("state/LKBX.break.cpp"),
                      "void LKBX::repeatUnheardBreak")
        guard = repeat.index("if (!outcome.serverMissedBreak || "
                             "!isOnActiveBreak()) return;")
        self.assertLess(guard, repeat.index("sendMessage(Str::Protocol::BREAK)"))

    def test_a_break_that_opens_takes_its_start_from_one_rule(self):
        text = code("state/LKBX.break.cpp")
        self.assertIn("newBreakStartLocked(now)",
                      body(text, "void LKBX::startBreakTimer"))
        self.assertIn("newBreakStartLocked(currentDatetimeMs)",
                      body(text, "static void runBreakTimer"))

    def test_a_sync_never_writes_the_stored_break(self):
        # The start and the flag of the break the box is on belong to the break
        # page. A sync that wrote them would move a running break's deadline.
        text = code("utils/syncState.h")
        self.assertNotRegex(text, r"put\w+\(\s*Keys::Session::breakStart")
        self.assertNotRegex(text, r"put\w+\(\s*Keys::Session::isActiveBreak")


if __name__ == "__main__":
    unittest.main()
