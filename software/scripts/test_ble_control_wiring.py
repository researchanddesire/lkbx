#!/usr/bin/env python3
"""Check that the Bluetooth handlers go through the control policy.

The policy itself (lib/LockboxSecurity/src/BleControlPolicy.h) is unit-tested in
test/test_ble_control. The handlers that apply it need the device toolchain, so
these checks read their source: the RAD BLE command handler asks the policy
before it looks at any operation, every target and event resource is listed
only where the build takes control, and the legacy characteristic hands the
state machine nothing but Wi-Fi setup.
"""
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "firmware" / "src" / "services"


def function_body(text, signature):
    start = text.index(signature)
    opening = text.index("{", start)
    depth = 0
    for index in range(opening, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return text[opening:index + 1]
    raise AssertionError(f"unterminated body for {signature}")


class RadBleHandler(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = (SOURCE / "rad_ble.cpp").read_text(encoding="utf-8")
        cls.handler = function_body(cls.text, "radble::Result handleCommand(")

    def test_policy_is_asked_before_any_operation(self):
        gate = self.handler.index("lockbox::security::bleOperationAllowed(")
        refusal = self.handler.index('"unsupported"', gate)
        for pattern in (r'operation\s*==', r'process_event', r'path\s*==',
                        r'storedValue\(', r'xTaskCreate', r'preferences\.'):
            first = re.search(pattern, self.handler)
            self.assertIsNotNone(first, pattern)
            self.assertGreater(first.start(), refusal, pattern)

    def test_targets_and_events_are_offered_only_with_control(self):
        table = self.text[self.text.index("const radble::Resource RESOURCES[]"):]
        table = table[:table.index("};")]
        entries = re.findall(r'\{"[^"]+",\s*"((?:target|event)\.[^"]+)"[^{}]*?,\s*(\w+),\s*\n?\s*"', table)
        listed = re.findall(r'"(?:target|event)\.\w+"', table)
        self.assertGreaterEqual(len(entries), 20)
        self.assertEqual(len(entries), len(listed))
        for path, flags in entries:
            self.assertIn(flags, ("ACT", "ACTS"), path)
        for name in ("ACT", "ACTS"):
            self.assertRegex(self.text, rf"constexpr uint16_t {name} = action\(")
        for name in ("RW", "RWT", "RWP"):
            self.assertRegex(self.text, rf"constexpr uint16_t {name} = writable\(")


class LegacyCharacteristic(unittest.TestCase):
    def test_task_hands_over_only_wifi_setup(self):
        text = (SOURCE / "nimble.h").read_text(encoding="utf-8")
        task = function_body(text, "void nimbleTask(")
        self.assertEqual(re.findall(r"process_event\((\w+)", task), ["wifiCredentials"])
        for retired in ("Unlock{", "Lock{", "LockTimer{", "SetTimeOfDay", "lockEnd",
                        "lastUpdated", "preferences"):
            self.assertNotIn(retired, task)


if __name__ == "__main__":
    unittest.main()
