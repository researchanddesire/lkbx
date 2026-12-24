#!/usr/bin/env python3
"""How the box takes up its state at a start, and what it keeps on record.

A start restores the stored lock, or it ends on the home page with the paddle
open. The code that does it needs the whole box, so it is read from the
sources, like the code in test_dashboard_breaks.
"""
import re
import unittest
from pathlib import Path

STATE = Path(__file__).resolve().parents[1] / "firmware/src/state"


def body(path, header):
    """The code of the function that starts with this line, no comments."""
    text = re.sub(r"//[^\n]*", "", (STATE / path).read_text(encoding="utf-8"))
    start = text.index(header)
    indent = re.search(r"[^\n]*\Z", text[:start])[0]
    return text[start:text.index(f"\n{indent}}}", start)]


class SessionState(unittest.TestCase):
    def test_the_home_page_follows_an_open_paddle(self):
        read = body("LKBX.wifi.cpp", "void LKBX::syncLockStateOnBootTask(")
        self.assertRegex(read[read.index("switch (result)"):],
                         r"case SyncResult::UNLOCKED:(?:(?!case|break;)[\s\S])*"
                         r"openWithoutLock\(\);\s*"
                         r"plkbx->sm->process_event\(Done\{\}\);")
        self.assertRegex(read[read.index("switch (result)"):],
                         r"default:(?:(?!case|break;)[\s\S])*"
                         r"openWithoutLock\(\);\s*"
                         r"plkbx->sm->process_event\(Done\{\}\);")
        step = body("LKBX.cpp", "case Step::SESSION_SYNC:")
        self.assertRegex(step, r"openWithoutLock\(\);[^}]*delayTimeout = ")

    def test_a_stored_lock_keeps_the_paddle_closed(self):
        opens = body("LKBX.wifi.cpp", "void LKBX::openWithoutLock(")
        self.assertIn("bool locked = true;", opens)
        self.assertRegex(opens, r"if \(locked \|\| !isPaddleLocked\(\)\) return;"
                                r"[\s\S]*motor\.unlock\(\);")

    def test_the_answer_is_for_the_page_that_asked(self):
        pull = body("LKBX.wifi.cpp", "bool pullSessionAtBoot(")
        asked = pull.index("requestSession(payload)")
        looked = pull.index('is("init.preflight.syncLockState"_s)')
        stored = pull.index("applySessionResponse(")
        self.assertTrue(asked < looked < stored)
        read = body("LKBX.wifi.cpp", "void LKBX::syncLockStateOnBootTask(")
        self.assertNotIn("applySessionResponse", read)
        self.assertRegex(read, r"if \(!pullSessionAtBoot\([^{]*\{"
                               r"[^}]*confirmServerClear\(\);[^}]*return;")

    def test_only_a_dashboard_session_goes_on_record(self):
        unlock = body("LKBX.h", "auto emergencyUnlockAction = ")
        self.assertIn("recordEndedSessionLocked(endedSession);", unlock)
        self.assertNotIn("Keys::Base::emergencySession", unlock)
        self.assertRegex(body("LKBX.wifi.cpp", "void LKBX::recordEndedSessionLocked("),
                         r"if \(sessionId\.isEmpty\(\)\) return;\s*"
                         r"preferences\.putString\(Keys::Base::emergencySession, sessionId\);")


if __name__ == "__main__":
    unittest.main()
