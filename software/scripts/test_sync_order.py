#!/usr/bin/env python3
"""A sync that a newer one has overtaken changes nothing on the box.

The rule is a native test (test_sync_order). The message handler that applies
it runs only on the box, so where it is applied is read from the source here.
"""
import re
import unittest
from pathlib import Path

SRC = Path(__file__).resolve().parents[1] / "firmware" / "src"


def code(name):
    """The file without its comments, so a rule named in one does not count."""
    text = (SRC / name).read_text(encoding="utf-8")
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


class SyncOrder(unittest.TestCase):
    def setUp(self):
        text = code("services/helpers/initMQTT.h")
        self.handler = text[text.index("case MQTT_EVENT_DATA:"):]

    def test_the_order_is_checked_before_a_sync_does_anything(self):
        order = self.handler.index("syncOrder::tracker.take(")
        for later in ("setNotIdle(", "savedSessionId =", "clearState()",
                      "saveState(session", "process_event("):
            with self.subTest(later):
                self.assertLess(order, self.handler.index(later))

    def test_only_a_sync_is_held_to_the_order(self):
        # A reboot names no state that a newer message could replace.
        order = self.handler.index("syncOrder::tracker.take(")
        before = self.handler[:order]
        self.assertGreater(before.rindex("message.type == MessageType::SYNC"),
                           before.rindex("Invalid JSON message"))

    def test_the_time_is_the_signed_one(self):
        # The box's clock, or the time of arrival, would say nothing about
        # which message the dashboard made first.
        opened = self.handler.index("openCloudCommand(")
        call = self.handler[opened:self.handler.index(";", opened)]
        self.assertIn("signedAtMs", call)
        self.assertRegex(self.handler,
                         r"tracker\.take\(\s*signedAtMs, doc\[Str::Json::SESSION_ID\]")

    def test_an_older_sync_for_another_session_asks_the_dashboard(self):
        confirm = self.handler.index("syncOrder::Verdict::CONFIRM")
        block = self.handler[confirm:self.handler.index("break;", confirm)]
        self.assertIn("confirmServerClear()", block)


if __name__ == "__main__":
    unittest.main()
