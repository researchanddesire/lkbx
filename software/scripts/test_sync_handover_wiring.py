#!/usr/bin/env python3
"""The MQTT task never waits for the state machine.

The client holds a lock of its own while it hands a message over, and a report
that a step of the state machine sends waits for that lock. A handler that
sent its event to the state machine itself froze boxes for good that had just
opened for a break on a Chaster session (rad-app#4124). The hand-over is a
native test (test_sync_handover); that everything goes through it is read from
the sources here.
"""
import re
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
SRC = FIRMWARE / "src"


def code(name):
    """The file without its comments, so a rule named in one is not a breach."""
    text = (SRC / name).read_text(encoding="utf-8")
    return re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)


def body(text, signature):
    """The function that starts at `signature`, up to its closing brace."""
    start = text.index(signature)
    return text[start:text.index("\n}\n", start)]


class SyncHandoverWiring(unittest.TestCase):
    def setUp(self):
        self.handler = body(code("services/helpers/initMQTT.h"),
                            "void mqtt_event_handler(")
        self.wifi = code("state/LKBX.wifi.cpp")
        self.delay = body(code("state/LKBX.cpp"), "void LKBX::delayTask(")

    def test_the_handler_sends_no_event_itself(self):
        self.assertNotIn("process_event", self.handler)
        # `is` takes no lock, but nothing here needs the machine at all.
        self.assertNotRegex(self.handler, r"->\s*sm\b")

    def test_nothing_else_runs_on_the_mqtt_task(self):
        # One handler for every event of the client, and no other file adds one.
        registered = []
        for path in sorted(SRC.rglob("*")):
            if path.suffix not in {".h", ".hpp", ".cpp", ".inc"}:
                continue
            text = re.sub(r"//[^\n]*|/\*.*?\*/", "",
                          path.read_text(encoding="utf-8"), flags=re.S)
            registered += re.findall(
                r"esp_mqtt_client_register_event\(\s*mqttClient,\s*"
                r"MQTT_EVENT_ANY,\s*(\w+)", text)
            self.assertNotRegex(text, r"\.event_handle\s*=", path.name)
        self.assertEqual(registered, ["mqtt_event_handler"])

    def test_what_a_message_does_is_stored_before_it_is_handed_over(self):
        steps = [call.start() for call in
                 re.finditer(r"handOver\(", self.handler)]
        self.assertEqual(len(steps), 2)
        self.assertLess(self.handler.index("clearState()"), steps[0])
        self.assertLess(self.handler.index("saveState(session"), steps[1])

    def test_the_restart_waits_for_the_messages_before_it(self):
        self.assertNotIn("esp_restart", self.handler)
        self.assertIn("lkbx->restartSoon()", self.handler)
        service = body(self.wifi, "void LKBX::serviceSyncHandover()")
        self.assertRegex(service,
                         r"syncHandover\.restartDue\(\)\) \{\s*esp_restart\(\);")

    def test_the_hand_over_itself_never_waits(self):
        put = body(self.wifi, "void LKBX::handOver(")
        for waits in ("process_event", "xSemaphoreTake", "vTaskDelay",
                      "std::mutex", "lock_guard"):
            with self.subTest(waits):
                self.assertNotIn(waits, put)
                self.assertNotIn(waits, code("utils/syncHandover.h"))

    def test_the_delay_task_carries_the_steps_out(self):
        self.assertIn("plkbx->serviceSyncHandover();", self.delay)
        service = body(self.wifi, "void LKBX::serviceSyncHandover()")
        self.assertIn("applyReconciledEffect(this, step)", service)
        # As the dashboard's doing, for the box's own record of events.
        apply = self.wifi[self.wifi.index("void applyReconciledEffect("):]
        self.assertIn("SourceScope cloudSource(eventLog::EventSource::cloud)",
                      apply[:apply.index("switch (effect)")])

    def test_a_break_is_looked_at_again_when_its_turn_comes(self):
        # The wearer can have closed the box while the step waited.
        service = body(self.wifi, "void LKBX::serviceSyncHandover()")
        self.assertRegex(
            service, r"if \(step == SyncEffect::BREAK && !storedBreakStands\(\)\) "
                     r"\{[^{}]*\} else if \(step != SyncEffect::NONE\) \{\s*"
                     r"applyReconciledEffect\(")

    def test_the_time_a_step_takes_does_not_count_for_the_next_timed_one(self):
        # The look at the paddle comes two seconds after the paddle has moved.
        # Counted from before the movement, it came as the motor stopped.
        self.assertRegex(self.delay,
                         r"waitingSince = millis\(\);\s*doze::pause\(100\)")
        self.assertEqual(self.delay.count("doze::pause"), 1)
        self.assertNotIn("vTaskDelay", self.delay)
        self.assertIn("elapsed = millis() - waitingSince;", self.delay)


if __name__ == "__main__":
    unittest.main()
