#!/usr/bin/env python3
"""A break the dashboard dates counts from that date.

The rule is a native test (test_break). The code that applies it runs only on
the box, so where it is applied is read from the sources here.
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
