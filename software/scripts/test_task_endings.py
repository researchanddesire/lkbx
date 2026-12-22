#!/usr/bin/env python3
"""Tasks end themselves, and draw only with the display held.

A task that is deleted from outside keeps what it held. The menu task was
deleted by the next menu while it was drawing: the display lock was gone for
good, no page was drawn any more and the box restarted by itself
(rad-app#3519). So these rules are read from the sources.
"""
import re
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
SOURCES = sorted(
    path for folder in ("src", "lib") for path in (FIRMWARE / folder).rglob("*")
    if path.suffix in {".h", ".hpp", ".cpp", ".inc"}
)


def code(path):
    """The file without its comments, so a rule named in one is not a breach."""
    text = path.read_text(encoding="utf-8")
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


class TaskEndings(unittest.TestCase):
    def test_only_the_update_ends_another_task(self):
        # The install task ends the sign-in task before it takes the network
        # down, while it holds the settings and the display itself.
        found = {}
        for path in SOURCES:
            targets = re.findall(r"\bvTaskDelete\s*\(\s*([^)]*?)\s*\)", code(path))
            others = [name for name in targets if name not in {"nullptr", "NULL"}]
            if others:
                found[path.relative_to(FIRMWARE).as_posix()] = others
        self.assertEqual(
            found, {"src/state/LKBX.wifi.cpp": ["TaskHandles::mqttConnect"]})

    def test_the_sign_in_task_is_ended_with_both_locks_held(self):
        text = code(FIRMWARE / "src/state/LKBX.wifi.cpp")
        ending = text.index("vTaskDelete(TaskHandles::mqttConnect)")
        before = text[text.rindex("Pre-OTA cleanup", 0, ending):ending]
        self.assertIn("xSemaphoreTake(preferencesMutex", before)
        self.assertIn("DisplayFrame", before)
        self.assertNotIn("xSemaphoreGive", before)

    def test_no_task_is_suspended(self):
        for path in SOURCES:
            self.assertNotRegex(code(path), r"\bvTaskSuspend\s*\(", path.name)

    def test_the_display_lock_is_taken_by_a_frame_only(self):
        # DisplayFrame gives the lock back however the drawing ends, and sends
        # the picture. The screen capture of development builds reads it.
        allowed = {"src/services/display.cpp", "src/services/display.h",
                   "src/services/displayCapture.cpp"}
        users = {path.relative_to(FIRMWARE).as_posix() for path in SOURCES
                 if re.search(r"\bdisplayMutex\b", code(path))}
        self.assertLessEqual(users, allowed)


if __name__ == "__main__":
    unittest.main()
