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
STATE = SOURCE.parent / "state"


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
        task = function_body(text, "static void serviceLegacyBleQueue(")
        self.assertEqual(re.findall(r"process_event\((\w+)", task), ["wifiCredentials"])
        for retired in ("Unlock{", "Lock{", "LockTimer{", "SetTimeOfDay", "lockEnd",
                        "lastUpdated", "preferences"):
            self.assertNotIn(retired, task)


class Pairing(unittest.TestCase):
    """Passkey pairing (staging and production): the legacy characteristic is
    protected like rad-ble's own, the window opens only from the pairing pages,
    and rad-ble's callbacks only record what those pages draw."""

    @classmethod
    def setUpClass(cls):
        cls.rad_ble = (SOURCE / "rad_ble.cpp").read_text(encoding="utf-8")
        cls.header = (SOURCE / "rad_ble.h").read_text(encoding="utf-8")
        cls.nimble = (SOURCE / "nimble.h").read_text(encoding="utf-8")
        cls.pages = (STATE / "LKBX.BasicPages.cpp").read_text(encoding="utf-8")

    def test_release_builds_require_pairing(self):
        self.assertRegex(self.header, r"kBleSecurity\s*=\s*lockbox::security::kBlePairingRequired")
        body = function_body(self.rad_ble, "bool initRadBle(")
        self.assertIn("config.security = kBleSecurity;", body)
        self.assertRegex(body, r"\.showPasskey\s*=\s*showPairingCode")

    def test_legacy_characteristic_is_protected(self):
        body = function_body(self.nimble, "static void initNimble(")
        create = body[body.index("createCharacteristic("):]
        create = create[:create.index(";")]
        self.assertIn("radble::protectedProperties(", create)
        self.assertIn("kBleSecurity", create)
        self.assertLess(body.index("createCharacteristic("), body.index("initRadBle("))
        for forwarded in ("onPassKeyDisplay", "onConfirmPassKey", "onAuthenticationComplete"):
            self.assertIn(f"radBleServer.{forwarded}(", self.nimble)

    def test_window_opens_only_from_the_pairing_pages(self):
        firmware = SOURCE.parents[1]
        callers = sorted(
            str(path.relative_to(firmware))
            for path in (firmware / "src").rglob("*")
            if path.suffix in (".cpp", ".h", ".inc")
            and "openPairingWindow(" in path.read_text(encoding="utf-8"))
        self.assertEqual(callers, ["src/state/LKBX.BasicPages.cpp"])
        page = function_body(self.pages, "void LKBX::openBlePairingPage(")
        self.assertLess(page.index("pressedOnTheBox()"), page.index("openPairingWindow("))
        self.assertNotIn("openPairingWindow", function_body(self.rad_ble, "radble::Result handleCommand("))

    def test_callbacks_only_record(self):
        for name in ("void showPairingCode(", "void pairingFinished(",
                     "void pairingWindowChanged("):
            body = function_body(self.rad_ble, name)
            self.assertIn("blePairingUi.", body, name)
            for forbidden in ("process_event", "display", "draw", "xTaskCreate",
                              "preferences"):
                self.assertNotIn(forbidden, body, name)


class SessionRules(unittest.TestCase):
    """utils/bleSessionPolicy.h (unit-tested in test/test_ble_session_policy):
    no Bluetooth read reports the end of a hidden timer, and rad-ble asks
    before it changes the Wi-Fi network."""

    @classmethod
    def setUpClass(cls):
        cls.text = (SOURCE / "rad_ble.cpp").read_text(encoding="utf-8")

    def test_every_lock_end_read_hides_a_hidden_timer(self):
        reads = re.findall(r"Keys::Session::lockEnd|timing\.lockEnd", self.text)
        self.assertGreaterEqual(len(reads), 4)
        for match in re.finditer(r"Keys::Session::lockEnd|timing\.lockEnd", self.text):
            before = self.text[max(0, match.start() - 160):match.start()]
            self.assertIn("bleSession::visibleLockEnd(", before, self.text[match.start() - 160:match.end()])

    def test_remaining_time_comes_from_the_visible_end(self):
        essential = self.text[self.text.index("case radble::Surface::Essential"):]
        essential = essential[:essential.index("break;\n        }")]
        self.assertIn("bleSession::visibleLockEnd(timing.lockEnd, timing.timeDisplayed)", essential)
        self.assertNotIn("timing.lockEnd;", essential)

    def test_wifi_changes_are_authorized(self):
        body = function_body(self.text, "bool initRadBle(")
        self.assertRegex(body, r"\.authorizeHandler\s*=\s*authorizeRequest")
        handler = function_body(self.text, "radble::Result authorizeRequest(")
        self.assertIn("bleSession::changesWifiNetwork(request.operation)", handler)
        self.assertIn("readStoredLock(box)", handler)
        self.assertIn("bleSession::wifiChangeVerdict(", handler)


if __name__ == "__main__":
    unittest.main()
