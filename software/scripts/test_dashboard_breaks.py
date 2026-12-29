#!/usr/bin/env python3
"""A break the dashboard reports opens the box only when it is a new one.

The dashboard shows a finished break for as long as the box's report that it
is locked again has not reached it. Every place that acts on the dashboard's
word asks serverBreakIsStale first. The rule itself is tested natively in
test_break; the tasks that ask it are not, so they are read from the sources.
"""
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "firmware/src"

# Who opens the box for a break, and why without asking.
NOT_THE_DASHBOARDS = {
    "LKBX::startBreakPreflight": "the wearer's own break",
    "LKBX::answerChasterAsk": "the answer to the box's own question",
    "handleCommand": "Bluetooth, development builds only",
    "carryOutOwnerCommand": "a signed request of the app that owns the box",
}
ASKS_FIRST = {"LKBX::syncLockStateOnBootTask"}
# Applies what a read or a message found: applyReconciledOutcome asks for the
# read, and the message handler before it hands the step over.
THROUGH_THE_OUTCOME = "applyReconciledEffect"

FUNCTION = re.compile(
    r"^(?: {4})?(?:static |inline )*[\w:&*<>]+ [&*]?([\w:]+)\([^;{}]*\)"
    r"(?: const)? \{$", re.M)


def code(path):
    """The file without its comments, so a rule named in one does not count."""
    text = path.read_text(encoding="utf-8")
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


def calls(pattern):
    """(function, its code up to the call) for every call in the firmware."""
    found = []
    for path in sorted(SOURCE.rglob("*")):
        if path.suffix not in {".h", ".hpp", ".cpp", ".inc"}:
            continue
        text = code(path)
        for call in re.finditer(pattern, text):
            header = list(FUNCTION.finditer(text, 0, call.start()))[-1]
            found.append((header[1], text[header.end():call.start()]))
    return found


class DashboardBreaks(unittest.TestCase):
    def test_every_break_of_the_dashboards_is_checked(self):
        senders = calls(r"process_event\(Break\{\}\)")
        self.assertEqual({name for name, _ in senders},
                         {*NOT_THE_DASHBOARDS, *ASKS_FIRST,
                          THROUGH_THE_OUTCOME})
        for name, before in senders:
            if name in ASKS_FIRST:
                self.assertIn("serverBreakIsStale(outcome)", before, name)

    def test_what_a_read_found_goes_through_the_check(self):
        applied = dict(calls(r"(?<!void )applyReconciledEffect\("))
        self.assertEqual(set(applied), {"applyReconciledOutcome",
                                        "LKBX::serviceSyncHandover"})
        self.assertRegex(
            applied["applyReconciledOutcome"],
            r"if \(outcome\.effect != SyncEffect::BREAK \|\|\s*"
            r"!serverBreakIsStale\(outcome\)\) \{\s*$")
        self.assertEqual(
            {name for name, _ in calls(r"(?<!void )applyReconciledOutcome\(")},
            {"LKBX::runMqttConnection", "LKBX::serviceStateRead"})

    def test_a_message_is_checked_before_its_step_is_handed_over(self):
        handed = calls(r"(?<!void LKBX::)(?<!void )handOver\((?!SyncEffect::)")
        self.assertEqual([name for name, _ in handed], ["mqtt_event_handler"])
        self.assertRegex(
            handed[0][1],
            r"if \(outcome\.effect == SyncEffect::BREAK &&\s*"
            r"serverBreakIsStale\(outcome\)\) \{[^{}]*\} else \{\s*lkbx->$")
        # A step that is named there and then is never a break.
        named = calls(r"handOver\(SyncEffect::BREAK")
        self.assertEqual(named, [])

    def test_a_break_that_came_too_early_is_looked_at_again(self):
        # Noted where every one of those places asks, so none can forget it.
        text = code(SOURCE / "utils/syncState.h")
        rule = text[text.index("static bool serverBreakIsStale("):]
        rule = rule[:rule.index("\n}")]
        self.assertRegex(
            rule,
            r"if \(outcome\.breakAlreadyTaken\) return true;\s*"
            r"const uint64_t left = serverBreakCooldownLeft\(\);\s*"
            r"if \(left == 0\) return false;\s*"
            r"if \(outcome\.breakMayBeNew\) "
            r"breakSecondLook\.want\(millis\(\), left\);\s*"
            r"return true;$")
        self.assertEqual(
            [name for name, _ in calls(r"breakSecondLook\.want\(")],
            ["serverBreakIsStale"])
        # Never for a box that is on a break, nor for one that is to end.
        may_be_new = re.search(r"outcome->breakMayBeNew =([^;]*);", text)[1]
        for condition in ("sameSession", "!onBreak",
                          "lockSession.lockState == Str::Protocol::BREAK &&",
                          "mayBeANewBreak(lockSession.breakStart,"):
            self.assertIn(condition, may_be_new)
        # The delay task asks for the read, before it looks for one to start.
        looks = calls(r"breakSecondLook\.due\(")
        self.assertEqual([name for name, _ in looks],
                         ["LKBX::serviceStateRead"])
        read = code(SOURCE / "state/LKBX.wifi.cpp")
        self.assertRegex(
            read,
            r"breakSecondLook\.due\(now, lockedReport::tracker\.isPending\(\)\)"
            r"\) \{[^{}]*stateReadPlan\.want\(\);\s*\}\s*"
            r"if \(!stateReadPlan\.due\(now\)\) return;")


if __name__ == "__main__":
    unittest.main()
