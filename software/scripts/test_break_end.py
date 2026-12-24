#!/usr/bin/env python3
"""A break ends by itself only when its own time is up.

The break task says so with an event of its own, BREAK_OVER. A Done is sent by
many pages and does not say which one it is about: one that was still to come
when a break opened the box ended that break at once and closed the paddle.
The transitions run natively in test_break_wake; the task that sends the event
does not, so what it sends is read from the sources here.
"""
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "firmware/src"


def code(path):
    """The file without its comments, so a rule named in one is not a breach."""
    text = path.read_text(encoding="utf-8")
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


def sources():
    return sorted(path for path in SOURCE.rglob("*")
                  if path.suffix in {".h", ".hpp", ".cpp", ".inc"})


class BreakEnd(unittest.TestCase):
    def test_the_break_task_ends_the_break_when_its_time_is_up(self):
        text = code(SOURCE / "state/LKBX.break.cpp")
        self.assertRegex(
            text,
            r"if \(!breakEnded && expiry\.endBreak\) \{[^}]*?"
            r"breakEnded = plkbx->sm->process_event\(\s*"
            r"Error\{\.error = ErrorT::BREAK_OVER\}\);")

    def test_nothing_else_says_that_a_break_is_over(self):
        # The second one is the Bluetooth command of development builds.
        senders = {
            path.relative_to(SOURCE).as_posix(): count for path in sources()
            if (count := len(re.findall(
                r"process_event\(\s*Error\{\.error = ErrorT::BREAK_OVER\}",
                code(path))))
        }
        self.assertEqual(senders, {"state/LKBX.break.cpp": 1,
                                   "services/rad_ble.cpp": 1})

    def test_the_break_page_takes_no_done(self):
        rows = [row.strip() for path in sources()
                for row in code(path).splitlines()
                if re.match(r'\s*"locked\.break"_s \+ (done|event<Done>)', row)]
        self.assertEqual(rows, [])


if __name__ == "__main__":
    unittest.main()
