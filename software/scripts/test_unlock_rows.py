#!/usr/bin/env python3
"""Every page a locked box can rest on takes an unlock from the dashboard.

The stored lock is cleared before the event is sent, so a page without a row
for it leaves the box shut with nothing stored as locked (rad-app#3576).
"""
import re
import unittest
from pathlib import Path

STATE = Path(__file__).resolve().parents[1] / "firmware/src/state"

# The pages without a row, each with the reason why it needs none.
OPEN = "only an open box shows this page"
PASSING = "the entry action sends the next event, so no other event gets in"
UPDATING = "the update is running, or the box is about to restart"
WITHOUT_UNLOCK = {
    "home": PASSING,
    "locking.preflight": PASSING,
    "locked.breakPreflight": PASSING,
    "locked.return": PASSING,
    "home.idle": OPEN,
    "home.sleep": OPEN,
    "timer": OPEN,
    "permalock.confirm": OPEN,
    "enrolInAlpha": OPEN,
    "pairing": OPEN,
    "pairing.wifi": OPEN,
    "blePairing": OPEN,
    "ownerClaim": OPEN,
    "bleForget": OPEN,
    "bleForget.done": OPEN,
    "update.wifi": OPEN,
    "locking.errorLock": "the paddle has just been told to open",
    "locking.errorBackplate": "the paddle has just been told to open",
    "lockMenu.wifi": "no row leads to this page",
    "calibrate": OPEN,
    "calibrate.motor": OPEN,
    "update": UPDATING,
    "update.failed": UPDATING,
}


def rows():
    """(state, event) of every row of the production transition table."""
    header = (STATE / "LKBX.h").read_text()
    table = header[header.index("return make_transition_table("):]
    table = re.sub(r'#include "(\w+\.inc)"',
                   lambda match: (STATE / match[1]).read_text(), table)
    table = re.sub(r"//[^\n]*", "", table)
    return re.findall(r'"([\w.]+)"_s\s*\+\s*(\w+)', table)


class UnlockRowsTest(unittest.TestCase):
    def test_every_page_of_a_locked_box_takes_an_unlock(self):
        events = {}
        for state, event in rows():
            events.setdefault(state, set()).add(event)
        self.assertGreater(len(events), 60)
        without = {state for state, seen in events.items()
                   if "unlock" not in seen
                   and not re.match(r"init(\.|$)", state)}
        self.assertEqual(
            without, set(WITHOUT_UNLOCK),
            "Give a new page a row for unlock (LateUnlockTransitions.inc), or "
            "name it here with the reason why it needs none.")


if __name__ == "__main__":
    unittest.main()
