#!/usr/bin/env python3
"""A page takes an offered lock only while the offer still waits for an answer.

LockOffered can arrive after the wearer has answered. A row that takes it
without looking at the stored session opens a box whose wearer has just
accepted (rad-app#3630).
"""
import re
import unittest
from pathlib import Path

STATE = Path(__file__).resolve().parents[1] / "firmware/src/state"

# The rows without the guard, each with the reason why it needs none.
UNGUARDED = {
    "acceptLock": "the offer page only draws itself again",
    "init.preflight.syncLockState":
        "the boot's state read ends on this event, and no offer page has "
        "been up before it",
}


def offer_rows():
    """(state, guard) of every row of the production table for an offer."""
    header = (STATE / "LKBX.h").read_text()
    table = header[header.index("return make_transition_table("):]
    table = re.sub(r'#include "(\w+\.inc)"',
                   lambda match: (STATE / match[1]).read_text(), table)
    table = re.sub(r"//[^\n]*", "", table)
    return re.findall(
        r'"([\w.]+)"_s\s*\+\s*lockOffered\s*(?:\[([^\]]*)\])?', table)


class OfferRowsTest(unittest.TestCase):
    def test_every_page_looks_at_the_stored_session(self):
        rows = offer_rows()
        self.assertGreater(len(rows), 40)
        self.assertEqual(len(rows), len({state for state, _ in rows}))
        without = {state for state, guard in rows if guard != "isLockOffered"}
        self.assertEqual(
            without, set(UNGUARDED),
            "Give the row [isLockOffered] (LockOfferTransitions.inc), or name "
            "it here with the reason why it needs none.")


if __name__ == "__main__":
    unittest.main()
