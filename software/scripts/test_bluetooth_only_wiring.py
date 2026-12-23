#!/usr/bin/env python3
"""Check what a box that is switched to Bluetooth only relies on (rad-app#2992).

When it dozes and how its tasks wait is unit-tested in test/test_doze_policy,
its rows and menus in test/test_bluetooth_only. The rest needs the device
toolchain, so these checks read the source: no ordinary build may have the
mode, Wi-Fi has to stay off, one loop with a delay of its own would keep the
chip awake, and one pin that is not in the list floats while it sleeps.
"""
import configparser
import re
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
SOURCE = FIRMWARE / "src"
PROFILE = "env:development-r8-bluetooth-only"
SWITCH = "LKBX_BLUETOOTH_ONLY_MODE"
OVERLAY = "sdkconfig.bluetooth-only.defaults"


def read(name):
    return (SOURCE / name).read_text(encoding="utf-8")


def without_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def block(text, signature, start=0):
    """The braces that follow `signature`."""
    opening = text.index("{", text.index(signature, start))
    depth = 0
    for index in range(opening, len(text)):
        depth += {"{": 1, "}": -1}.get(text[index], 0)
        if depth == 0:
            return text[opening:index + 1]
    raise AssertionError(f"unterminated body for {signature}")


class NoOtherBuildHasIt(unittest.TestCase):
    def setUp(self):
        self.profiles = configparser.ConfigParser(interpolation=None)
        self.profiles.read(FIRMWARE / "platformio.ini", encoding="utf-8")

    def test_one_profile_has_the_switch_and_its_sdk_settings(self):
        for section in self.profiles.sections():
            settings = "\n".join(self.profiles[section].values())
            for needed in (SWITCH, OVERLAY):
                with self.subTest(section=section, needed=needed):
                    self.assertEqual(section == PROFILE, needed in settings)
            self.assertNotEqual(self.profiles[section].get("extends"), PROFILE)

    def test_nothing_in_the_source_turns_it_on(self):
        for path in [*SOURCE.rglob("*"), *(FIRMWARE / "lib").rglob("*"),
                     *(FIRMWARE / "include").glob("*.h")]:
            if path.suffix not in {".h", ".hpp", ".cpp", ".c", ".inc"}:
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            with self.subTest(path=path.name):
                self.assertNotRegex(text, rf"#\s*define\s+{SWITCH}\b")

    def test_the_sdk_settings_of_other_builds_stay_as_they_were(self):
        """Power management in a build changes how every task is scheduled."""
        settings = re.findall(r"^(CONFIG_\w+)=",
                              (FIRMWARE / OVERLAY).read_text(), flags=re.M)
        self.assertIn("CONFIG_PM_ENABLE", settings)
        self.assertIn("CONFIG_FREERTOS_USE_TICKLESS_IDLE", settings)
        for path in FIRMWARE.glob("sdkconfig*.defaults"):
            if path.name == OVERLAY:
                continue
            text = path.read_text()
            for name in settings:
                with self.subTest(path=path.name, setting=name):
                    self.assertNotRegex(text, rf"(?m)^{name}=")


class WifiStaysOff(unittest.TestCase):
    def test_the_choice_is_known_before_anything_starts_wifi(self):
        body = block(read("services/board.cpp"), "void initServices()")
        chosen = body.index("bluetoothOnly::load();")
        self.assertLess(body.index("boxOwner::load();"), chosen)
        self.assertLess(chosen, body.index("initHttpWorker();"))
        self.assertRegex(body,
                         r"if \(!bluetoothOnly::on\(\)\) initHttpWorker\(\);")

    def test_the_start_of_wifi_is_left_out(self):
        body = without_comments(block(read("services/wm.cpp"), "void initWM()"))
        leaves = body.index("if (bluetoothOnly::on()) return;")
        first = re.search(r"\b(WiFi|wm)\s*\.", body)
        self.assertIsNotNone(first)
        self.assertLess(leaves, first.start())

    def test_nothing_opens_it_again(self):
        """The setup portal, the MQTT client, the station keeper and the
        network recovery all run from one place."""
        text = without_comments(read("services/activityLog.cpp"))
        services = ("serviceWifiPortal()", "serviceMqttPause()",
                    "serviceWifiStation()", "serviceNetworkRecovery()")
        network = block(text, "void serviceNetwork()")
        for service in services:
            self.assertIn(service, network)
            self.assertEqual(text.count(service), 1, service)
        self.assertIn("if (!bluetoothOnly::on()) serviceNetwork();", text)

    def test_the_times_that_only_its_clock_ends_are_written_down(self):
        text = without_comments(read("services/activityLog.cpp"))
        loop = block(text, "void initActivityLogTask()")
        self.assertIn("bluetoothOnly::serviceTimes();", loop)

    def test_no_bluetooth_client_turns_it_on(self):
        body = block(read("services/rad_ble.cpp"),
                     "radble::Result authorizeRequest(")
        self.assertRegex(
            body, r"if \(bluetoothOnly::on\(\) && "
                  r"bleSession::needsWifi\(request\.operation\)\)")


class EveryLoopWaitsWithTheOthers(unittest.TestCase):
    # The tasks that run for as long as the box does, and the pages a box can
    # rest on. A page with a loop of its own belongs here.
    LOOPS = {
        "services/activityLog.cpp": "void initActivityLogTask()",
        "services/buttons.cpp": "void initButtons()",
        "services/serialIdentity.cpp": "void console(",
        "state/LKBX.cpp": "void LKBX::delayTask(",
        "state/LKBX.break.cpp": "void runBreakTimer(",
        "state/LKBX.menu.cpp": "void LKBX::runMenu(",
        "state/LKBX.timer.cpp": "void runTimerConfig(",
    }

    def test_they_pause_through_doze(self):
        for name, loop in self.LOOPS.items():
            with self.subTest(loop=name):
                self.assertIn("doze::pause(", block(read(name), loop))

    def test_the_countdown_does_too(self):
        body = block(read("state/LKBX.cpp"), "void LKBX::runUnlockTimer(")
        self.assertNotIn("vTaskDelay(", without_comments(body))
        self.assertGreaterEqual(body.count("doze::pause("), 3)

    def test_no_other_file_has_a_loop_without_an_end(self):
        """A new one goes into LOOPS and waits with doze::pause, or says here
        why it never runs on a box that dozes."""
        endless = re.compile(r"while \((true|1)\)|for \(;;\)")
        known = set(self.LOOPS) | {
            # These work with the network.
            "services/http_worker.cpp", "services/mqtt.cpp",
            "utils/trustedClock.cpp",
            # The rig's observer on staging builds: a look every five seconds.
            "services/radHil.cpp",
        }
        found = {
            path.relative_to(SOURCE).as_posix()
            for path in SOURCE.rglob("*.cpp")
            if endless.search(without_comments(path.read_text(encoding="utf-8")))
        }
        self.assertLessEqual(found, known)


class ABoxThatHangsRestarts(unittest.TestCase):
    """The SDK stops its own watchdogs while the chip sleeps, and leaves out
    the one for the way out of sleep when this one runs."""

    def setUp(self):
        self.text = without_comments(read("services/doze.cpp"))

    def test_the_watchdog_counts_while_the_chip_sleeps(self):
        body = block(self.text, "void startWatchdog(uint32_t firstMs)")
        self.assertIn("wdt_hal_init(&watchdog, WDT_RWDT,", body)
        self.assertIn("rwdt_ll_set_pause_in_sleep_en(watchdog.rwdt_dev, false)", body)
        # The first try keeps the clock that the lock goes by, but does not
        # reach a chip that is asleep.
        stages = re.findall(
            r"WDT_STAGE(\d),\s*watchdogTicks\((?:dozePolicy::)?(\w+)\),\s*"
            r"(WDT_STAGE_ACTION_\w+)", body)
        self.assertEqual(stages, [
            ("0", "firstMs", "WDT_STAGE_ACTION_RESET_SYSTEM"),
            ("1", "kWatchdogAgainAfterMs", "WDT_STAGE_ACTION_RESET_RTC")])

    def test_it_runs_for_as_long_as_the_chip_may_sleep(self):
        enter = block(self.text, "bool enter()")
        self.assertLess(
            enter.index("startWatchdog(dozePolicy::kWatchdogAfterMs);"),
            enter.index("esp_pm_lock_release(awakeLock);"))
        end = block(self.text, "void end()")
        self.assertLess(end.index("esp_pm_lock_acquire(awakeLock);"),
                        end.index("stopWatchdog();"))

    def test_every_look_around_feeds_it(self):
        rest = block(self.text, "void rest(")
        self.assertLess(rest.index("feedWatchdog();"),
                        rest.index("ulTaskNotifyTake("))
        self.assertEqual(self.text.count("feedWatchdog();"), 1)

    def test_the_other_tasks_watch_the_idle_task(self):
        """Their restart comes first, and it keeps the clock."""
        rest = block(self.text, "void rest(")
        self.assertLess(rest.index("lookedAtMs = millis();"),
                        rest.index("enter()"))
        pause = block(self.text, "void pause(")
        self.assertLess(pause.index("if (!isDozing)"),
                        pause.index("restartIfItHangs();"))
        self.assertLess(pause.index("restartIfItHangs();"),
                        pause.index("xEventGroupWaitBits("))
        # A look between the two readings would seem to lie ahead.
        check = block(self.text, "void restartIfItHangs()")
        self.assertLess(check.index("= lookedAtMs;"), check.index("millis()"))
        self.assertIn("esp_restart();", check)

    def test_every_restart_resets_the_whole_chip(self):
        """Asked for by an app, by the wearer or by a task that found the idle
        task hanging: esp_restart() runs this first, and it does not return."""
        prepare = block(self.text, "bool prepare()")
        registered = prepare.index(
            "if (esp_register_shutdown_handler(resetChip) != ESP_OK) "
            "return false;")
        self.assertLess(registered, prepare.index("awake = xEventGroupCreate();"))
        reset = block(self.text, "void IRAM_ATTR resetChip()")
        # The clock that the lock goes by is stored for the next start first.
        steps = ["esp_sync_counters_rtc_and_frc();",
                 "startWatchdog(dozePolicy::kRestartsWithinMs);",
                 "esp_restart_noos_dig();"]
        self.assertEqual([line.strip() for line in reset.splitlines()
                          if line.strip().endswith(";")], steps)

    def test_a_start_forgets_that_the_buttons_interrupt(self):
        """A crash resets the cores only. A held button would then interrupt
        without end before its handler is there."""
        forget = block(self.text, "void forgetPress(int pin)")
        for call in ("gpio_intr_disable(gpio);", "gpio_wakeup_disable(gpio);",
                     "gpio_set_intr_type(gpio, GPIO_INTR_DISABLE);"):
            self.assertIn(call, forget)
        both = block(self.text, "void forgetPresses()")
        self.assertIn("forgetPress(Pins::Buttons::buttonEnter);", both)
        self.assertIn("forgetPress(Pins::Buttons::buttonBack);", both)
        board = block(without_comments(read("services/board.cpp")),
                      "void initBoard()")
        # The pins of a box whose button was found on another one are known
        # from here on.
        self.assertLess(board.index("initPinConfig();"),
                        board.index("doze::forgetPresses();"))
        self.assertLess(board.index("doze::forgetPresses();"),
                        board.index("initDisplay();"))


class AConnectedAppCallsLessOften(unittest.TestCase):
    def test_only_for_as_long_as_the_box_dozes(self):
        text = without_comments(read("services/doze.cpp"))
        enter = block(text, "bool enter()")
        self.assertIn("callsAreRare = askApps(dozePolicy::kDozingConnection);",
                      enter)
        end = block(text, "void end()")
        self.assertIn("if (callsAreRare) askApps(dozePolicy::kAwakeConnection);",
                      end)
        self.assertLess(end.index("askApps("), end.index("callsAreRare = false;"))
        self.assertEqual(text.count("askApps("), 3)


class NoPinFloats(unittest.TestCase):
    def pins_that_stay(self):
        text = read("services/doze.cpp")
        body = block(text, "bool prepare()")
        listed = block(body, "for (const int pin :")
        return {name.strip() for name in without_comments(listed)[1:-1].split(",")}

    def test_every_pin_of_the_box_is_in_the_list(self):
        stays = self.pins_that_stay()
        header = without_comments(read("constants/Pins.h"))
        spaces = re.findall(r"namespace (\w+) \{([^{}]*)\}", header)
        self.assertGreaterEqual(len(spaces), 7)
        for space, body in spaces:
            for name in re.findall(r"int (\w+)\s*[=;]", body):
                with self.subTest(pin=f"{space}::{name}"):
                    self.assertIn(f"Pins::{space}::{name}", stays)

    def test_and_every_one_without_a_name(self):
        stays = self.pins_that_stay()
        for path in SOURCE.rglob("*.cpp"):
            text = without_comments(path.read_text(encoding="utf-8"))
            bare = re.findall(r"pinMode\((\d+)", text)
            for group in re.findall(r"Pins\[\] = \{([^}]*)\}", text):
                bare += re.findall(r"(?<![\w:])(\d+)(?![\w:])", group)
            for pin in bare:
                with self.subTest(path=path.name, pin=pin):
                    self.assertIn(pin, stays)


if __name__ == "__main__":
    unittest.main()
