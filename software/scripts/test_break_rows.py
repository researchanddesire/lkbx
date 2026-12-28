#!/usr/bin/env python3
"""Every page of a locked box takes a break from the dashboard.

The box acts on a break when it hears of it, so whichever page is up then has
to take it.
"""
import re
import unittest

from test_unlock_rows import WITHOUT_UNLOCK, rows

OPEN = "only an open box shows this page"
TOLD_TO_OPEN = "the paddle has just been told to open"
RELEASED = "the emergency unlock has opened the box"
# A page that needs no row for an unlock needs none for a break either, except
# this one, which waits for the wearer's own break.
WITH_A_BREAK = {"locked.breakPreflight"}
WITHOUT_BREAK = {
    "locked.break": "the box is on a break",
    "acceptLock": "the wearer has not accepted the lock yet",
    "emergency.blocked": RELEASED,
    "emergency.wifi": RELEASED,
    "locking.errorLock": TOLD_TO_OPEN,
    "locking.errorBackplate": TOLD_TO_OPEN,
    "home.settings": OPEN,
    "wmConfig.error": OPEN,
    "update.none": OPEN,
    "update.checkFailed": OPEN,
}


class BreakRowsTest(unittest.TestCase):
    def test_every_page_of_a_locked_box_takes_a_break(self):
        events = {}
        for state, event in rows():
            events.setdefault(state, set()).add(event)
        self.assertGreater(len(events), 60)
        without = {state for state, seen in events.items()
                   if "breakE" not in seen
                   and not re.match(r"init(\.|$)", state)}
        self.assertEqual(
            without,
            (set(WITHOUT_UNLOCK) - WITH_A_BREAK) | set(WITHOUT_BREAK),
            "Give a new page a row for a break (BreakEntryTransitions.inc), "
            "or name it here with the reason why it needs none.")


if __name__ == "__main__":
    unittest.main()
