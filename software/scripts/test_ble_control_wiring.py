#!/usr/bin/env python3
"""Check that the Bluetooth handlers go through the control policy.

The policy itself (lib/LockboxSecurity/src/BleControlPolicy.h) is unit-tested in
test/test_ble_control. The handlers that apply it need the device toolchain, so
these checks read their source: the RAD BLE command handler asks the policy
before it looks at any operation, every target and event resource is listed
only where the build takes control, and the legacy characteristic hands the
state machine nothing but Wi-Fi setup. On a build with owner control every
request but a read is checked for the owner's signature first, and only a press
on the box gives it an owner.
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


class OwnerControl(unittest.TestCase):
    """services/owner.h: an app that controls the box with signed requests. The
    rules are unit-tested in test/test_owner_key and test/test_owner_claim."""

    @classmethod
    def setUpClass(cls):
        cls.source = {
            path.relative_to(SOURCE.parent).as_posix(): path.read_text(encoding="utf-8")
            for path in SOURCE.parent.rglob("*")
            if path.suffix in (".cpp", ".h", ".inc")
        }
        cls.rad_ble = cls.source["services/rad_ble.cpp"]
        cls.nimble = cls.source["services/nimble.h"]
        cls.pages = cls.source["state/LKBX.BasicPages.cpp"]

    def callers(self, call):
        return sorted(name for name, text in self.source.items() if call in text)

    def test_no_profile_turns_it_on(self):
        """AJ turns it on once the whole feature is proven; development builds
        have it (BleControlPolicy.h)."""
        profiles = (SOURCE.parents[1] / "platformio.ini").read_text(encoding="utf-8")
        self.assertNotIn("LKBX_OWNER_CONTROL", profiles)

    def test_every_request_but_a_read_is_checked_first(self):
        body = function_body(self.rad_ble, "bool initRadBle(")
        self.assertRegex(
            body,
            r"\.requestVerifyHandler\s*=\s*lockbox::security::kOwnerControlEnabled"
            r"\s*\?\s*boxOwner::verifyRequest\s*:\s*nullptr")

    def test_the_owner_is_known_before_bluetooth_starts(self):
        body = function_body(self.source["services/board.cpp"], "void initServices(")
        self.assertLess(body.index("boxOwner::load()"), body.index("initNimble("))

    def test_the_command_handler_only_hands_owner_paths_over(self):
        handler = function_body(self.rad_ble, "radble::Result handleCommand(")
        before = handler[:handler.index("lockbox::security::bleOperationAllowed(")]
        self.assertEqual(before.count("return"), 1)
        self.assertRegex(
            before,
            r"if \(lockbox::security::kOwnerControlEnabled &&\s*"
            r"path\.startsWith\(\"owner\.\"\)\)\s*"
            r"return handleOwnerCommand\(operation, path, args\);")

    def test_an_owner_request_cannot_reach_around_its_rules(self):
        body = function_body(self.rad_ble, "radble::Result handleOwnerCommand(")
        for forbidden in ("process_event", "xTaskCreate", "preferences.", "Motor",
                          "saveState", "boxOwner::allow", "boxOwner::remove"):
            self.assertNotIn(forbidden, body)
        read = body.index("readStoredLock(box)")
        for change in ("ask", "confirm", "release"):
            self.assertLess(read, body.index(f"boxOwner::{change}(args, box)"), change)

    def test_a_command_is_stored_before_the_box_acts_on_it(self):
        body = function_body(self.rad_ble, "radble::Result applyOwnerCommand(")
        parsed = body.index("ownerSession::parse(args, request)")
        stored = body.index("ownerSession::apply(request")
        self.assertLess(parsed, stored)
        self.assertLess(stored, body.index("process_event("))
        self.assertLess(stored, body.index("carryOutOwnerCommand("))
        # A withdrawn offer never opens the box: the wearer can have started a
        # lock of their own beside it.
        self.assertEqual(re.findall(r"process_event\((\w+)", body), ["Decline"])
        carried_out = function_body(self.rad_ble, "bool carryOutOwnerCommand(")
        self.assertEqual(re.findall(r"process_event\((\w+)", carried_out),
                         ["LockOffered", "FreezeChange", "Break", "Unlock"])
        self.assertEqual(self.callers("ownerSession::apply("),
                         ["services/rad_ble.cpp"])

    def test_a_new_time_does_not_light_the_screen(self):
        """The session can hide its timer: a change must not tell that its end
        is near."""
        body = function_body(self.rad_ble, "radble::Result applyOwnerCommand(")
        self.assertRegex(
            body,
            r"if \(ownerSession::changes\(verdict\) &&\s*"
            r"request\.action != Action::SET_TIME\)\s*setNotIdle\(")
        self.assertEqual(body.count("setNotIdle("), 1)
        self.assertNotIn(
            "setNotIdle(", function_body(self.rad_ble, "bool carryOutOwnerCommand("))

    def test_a_signed_status_fits_a_message_on_every_page(self):
        """rad-ble puts the name of the page around the answer, twice."""
        names = set()
        for name, text in self.source.items():
            if name.startswith("state/"):
                names.update(re.findall(r'"([\w.]+)"_s', text))
        self.assertGreater(len(names), 60)
        body = function_body(self.rad_ble, "radble::Result readOwnerStatus(")
        allowed = int(re.search(r"kPageNameChars = (\d+);", body).group(1))
        self.assertLessEqual(max(map(len, names)), allowed)

    def test_the_owner_paths_are_listed_only_with_owner_control(self):
        table = self.rad_ble[self.rad_ble.index("const radble::Resource RESOURCES[]"):]
        table = table[:table.index("};")]
        start, end = table.index("#if LKBX_OWNER"), table.index("#endif")
        self.assertEqual(table.count("lockbox::owner::k"), 6)
        self.assertEqual(table.count("lockbox::owner::k"),
                         table[start:end].count("lockbox::owner::k"))

    def test_only_a_press_on_the_box_says_yes(self):
        self.assertEqual(self.callers("boxOwner::allow("), ["state/LKBX.BasicPages.cpp"])
        self.assertEqual(self.pages.count("boxOwner::allow("), 1)
        body = function_body(self.pages, "void LKBX::allowOwner(")
        self.assertIn("if (pressedOnTheBox() && boxOwner::allow())", body)

    def test_the_legacy_characteristic_is_closed_on_an_owned_box(self):
        body = function_body(self.nimble, "void onWrite(")
        refusal = body.index("if (boxOwner::exists())")
        self.assertLess(refusal, body.index("return;"))
        self.assertLess(body.index("return;"), body.index("getValue()"))

    def test_nothing_outlives_its_connection(self):
        for event in ("onConnect", "onDisconnect"):
            body = function_body(self.nimble, f"void {event}(")
            self.assertIn("forgetOwnerRequests(connInfo);", body, event)

    def test_the_owner_lock_is_never_held_over_flash(self):
        """The NimBLE host task and the pages take it too (services/owner.cpp).
        Flash is touched only in functions that never take it, or that have
        given it back."""
        text = self.source["services/owner.cpp"]
        for name in ("bool store(", "bool erase(", "String storedName("):
            self.assertNotIn("ownerMutex", function_body(text, name), name)
        load = function_body(text, "void load(")
        self.assertLess(load.index("xSemaphoreGive(preferencesMutex)"),
                        load.index("lock(ownerMutex)"))
        remove = function_body(text, "bool remove(")
        self.assertLess(remove.index("erase()"), remove.index("lock(ownerMutex)"))
        confirm = function_body(text, "Result confirm(")
        held = function_body(confirm[1:], "    {")
        self.assertIn("lock(ownerMutex)", held)
        self.assertNotIn("store(", held)
        stored = confirm.index("store(key, app)")
        self.assertLess(stored, confirm.rindex("lock(ownerMutex)"))


if __name__ == "__main__":
    unittest.main()
