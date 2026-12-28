"""The weekly pin check reads platformio.ini and compares it with upstream."""

import io
import os
import re
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import check_dependency_pins as pins

INI = """
[common]
platform = https://github.com/pioarduino/platform-espressif32/releases/download/55.03.311/platform-espressif32.zip ; pinned
lib_deps =
    ; a comment inside the list
    https://github.com/researchanddesire/rad-ble.git#4f22ae39d2accb961632c364ab384c4f51897f80
    h2zero/NimBLE-Arduino@2.4.0
    bblanchon/ArduinoJson@7.4.3
    adafruit/Adafruit GFX Library@1.12.6
    adafruit/Adafruit seesaw Library@1.7.9
lib_ignore =
    Adafruit seesaw Library
build_flags =
    -D NOT_A_PIN=1

[env:staging]
extends = common
lib_deps = ${common.lib_deps}

[env:test_native]
platform = native@1.2.1
lib_deps =
    bblanchon/ArduinoJson@7.4.3
"""


def advisory(published, name, summary="A flaw", severity="high"):
    return {
        "published_at": f"{published}T10:00:00Z",
        "ghsa_id": name,
        "summary": summary,
        "severity": severity,
        "html_url": f"https://github.com/espressif/esp-idf/security/advisories/{name}",
    }


ADVISORIES = [advisory("2026-11-02", "GHSA-c"), advisory("2026-10-30", "GHSA-b"), advisory("2025-06-24", "GHSA-a")]


class FakeUpstream(pins.Upstream):
    def __init__(self, registry=None, tags=None, contains=None, fail=()):
        self.registry = registry or {}
        self.tags = tags or {}
        self.contains = contains or set()
        self.fail = set(fail)
        super().__init__(self._registry, self._tags, self._contains, self._advisories)

    def _advisories(self):
        if "advisories" in self.fail:
            raise OSError("api unreachable")
        return ADVISORIES

    def _registry(self, pin):
        if pin.name in self.fail:
            raise OSError("registry unreachable")
        return self.registry[pin.name]

    def _tags(self, url):
        if url in self.fail:
            raise RuntimeError("git ls-remote failed")
        return self.tags[url]

    def _contains(self, url, commit, tag):
        return (url, tag) in self.contains


PLATFORM = "https://github.com/pioarduino/platform-espressif32"
RAD_BLE = "https://github.com/researchanddesire/rad-ble"


def upstream(**overrides):
    values = dict(
        registry={
            "h2zero/NimBLE-Arduino": ["2.6.0", "2.5.2", "2.4.0", "2.3.9"],
            "bblanchon/ArduinoJson": ["7.4.3", "7.4.2", "8.0.0-beta.1"],
            "adafruit/Adafruit GFX Library": ["2.0.0", "1.12.6"],
            "platformio/native": ["1.2.1"],
        },
        tags={
            PLATFORM: ["55.03.311", "55.03.312-1", "55.03.312", "55.03.313", "61.04.00-RC1",
                       "61.04.00", "2024.07.00", "stable", "backup_develop_32"],
            RAD_BLE: ["v1.0.0-rc.1", "v1.2.0", "v1.2.1"],
        },
        contains={(RAD_BLE, "v1.2.1")},
    )
    values.update(overrides)
    return FakeUpstream(**values)


def results_by_name(fake):
    ignored = pins.ignored_libraries(INI)
    return {pin.name: pins.check(pin, fake, ignored) for pin in pins.parse_pins(INI)}


class ParseTests(unittest.TestCase):
    def test_reads_every_platform_and_library_pin_once(self):
        found = pins.parse_pins(INI)
        self.assertEqual(
            [(pin.kind, pin.name, pin.pinned) for pin in found],
            [
                ("release-zip", "pioarduino/platform-espressif32", "55.03.311"),
                ("git-commit", "researchanddesire/rad-ble", "4f22ae39d2accb961632c364ab384c4f51897f80"),
                ("registry", "h2zero/NimBLE-Arduino", "2.4.0"),
                ("registry", "bblanchon/ArduinoJson", "7.4.3"),
                ("registry", "adafruit/Adafruit GFX Library", "1.12.6"),
                ("registry", "adafruit/Adafruit seesaw Library", "1.7.9"),
                ("registry", "platformio/native", "1.2.1"),
            ],
        )
        self.assertEqual(found[-1].source, "platform")
        self.assertEqual(found[2].source, "library")
        self.assertEqual(pins.ignored_libraries(INI), {"Adafruit seesaw Library"})

    def test_ranges_branches_and_bare_names_are_not_exact_pins(self):
        for value in ("h2zero/NimBLE-Arduino@^2.4.0", "h2zero/NimBLE-Arduino@~2.4.0",
                      "h2zero/NimBLE-Arduino", "https://github.com/tzapu/WiFiManager.git",
                      "https://github.com/tzapu/WiFiManager.git#master",
                      "https://github.com/tzapu/WiFiManager.git#4131fe6"):
            with self.subTest(value=value):
                self.assertEqual(pins.classify("lib_deps", value).kind, "unpinned")

    def test_a_pin_kept_in_an_option_of_its_own_is_read(self):
        text = (
            "[common]\n"
            "radble = https://github.com/researchanddesire/rad-ble.git#"
            "4f22ae39d2accb961632c364ab384c4f51897f80\n"
            "lib_deps =\n    bblanchon/ArduinoJson@7.4.3\n"
            "[env:bluetooth]\n"
            "lib_deps =\n    ${common.lib_deps}\n    ${common.radble}\n"
        )
        self.assertEqual([(pin.kind, pin.name) for pin in pins.parse_pins(text)],
                         [("registry", "bblanchon/ArduinoJson"),
                          ("git-commit", "researchanddesire/rad-ble")])

    def test_a_library_one_build_ignores_is_still_checked(self):
        text = (
            "[common]\nlib_deps =\n    h2zero/NimBLE-Arduino@2.4.0\n    fastled/FastLED@3.10.3\n"
            "[env:test]\nlib_ignore = NimBLE-Arduino, FastLED\n"
        )
        self.assertEqual(pins.ignored_libraries(text), set())

    def test_the_repositorys_own_libraries_are_no_pins(self):
        text = "[common]\nlib_deps =\n    OwnTypes\n    fastled/FastLED@3.10.3\n"
        with tempfile.TemporaryDirectory() as directory:
            ini = Path(directory) / "platformio.ini"
            self.assertEqual(pins.own_libraries(ini), frozenset())
            (Path(directory) / "lib" / "OwnTypes").mkdir(parents=True)
            own = pins.own_libraries(ini)
        self.assertEqual([pin.name for pin in pins.parse_pins(text, own)], ["fastled/FastLED"])
        self.assertEqual(pins.parse_pins(text)[0].kind, "unpinned")

    def test_the_repository_pins_are_all_exact(self):
        text = pins.PLATFORMIO_INI.read_text(encoding="utf-8")
        found = pins.parse_pins(text, pins.own_libraries(pins.PLATFORMIO_INI))
        names = [pin.name for pin in found]
        for name in ("platformio/espressif32", "h2zero/NimBLE-Arduino", "researchanddesire/rad-ble"):
            self.assertIn(name, names)
        self.assertEqual([pin.name for pin in found if pin.kind == "unpinned"], [])
        self.assertEqual(pins.ignored_libraries(text), set())


class VersionTests(unittest.TestCase):
    def test_release_versions_order_numerically_with_rebuilds(self):
        self.assertLess(pins.release_key("55.03.39"), pins.release_key("55.03.311"))
        self.assertLess(pins.release_key("55.03.312"), pins.release_key("55.03.312-1"))
        self.assertEqual(pins.release_key("1.7"), pins.release_key("1.7.0"))
        self.assertEqual(pins.release_key("v1.2.1"), pins.release_key("1.2.1"))
        for name in ("1.0.0-rc.1", "8.0.0-beta.1", "61.04.00-RC1", "stable", "v2.0.15-rc.1", ""):
            with self.subTest(name=name):
                self.assertIsNone(pins.release_key(name))


class CheckTests(unittest.TestCase):
    def test_a_newer_release_in_the_same_line_is_behind(self):
        results = results_by_name(upstream())
        nimble = results["h2zero/NimBLE-Arduino"]
        self.assertEqual((nimble.status, nimble.latest_in_line), ("behind", "2.6.0"))
        platform = results["pioarduino/platform-espressif32"]
        self.assertEqual((platform.status, platform.latest_in_line, platform.newest),
                         ("behind", "55.03.313", "61.04.00"))

    def test_a_newer_line_alone_is_reported_but_does_not_fail(self):
        results = results_by_name(upstream())
        gfx = results["adafruit/Adafruit GFX Library"]
        self.assertEqual((gfx.status, gfx.newest), ("newer-line", "2.0.0"))
        self.assertEqual(results["bblanchon/ArduinoJson"].status, "current")
        self.assertEqual(results["platformio/native"].status, "current")

    def test_the_platform_line_is_its_first_two_numbers(self):
        fake = upstream(tags={PLATFORM: ["55.03.311", "61.04.00", "2024.07.00"], RAD_BLE: ["v1.2.1"]})
        platform = results_by_name(fake)["pioarduino/platform-espressif32"]
        self.assertEqual((platform.status, platform.newest), ("newer-line", "61.04.00"))

    def test_a_commit_pin_must_include_the_newest_release(self):
        self.assertEqual(results_by_name(upstream())["researchanddesire/rad-ble"].status, "current")
        behind = results_by_name(upstream(contains=set()))["researchanddesire/rad-ble"]
        self.assertEqual((behind.status, behind.latest_in_line), ("behind", "v1.2.1"))

    def test_ignored_libraries_are_listed_but_not_checked(self):
        self.assertEqual(results_by_name(upstream())["adafruit/Adafruit seesaw Library"].status, "ignored")

    def test_lookup_failures_are_reported_not_passed(self):
        fake = upstream(fail={"h2zero/NimBLE-Arduino", RAD_BLE})
        results = results_by_name(fake)
        self.assertEqual(results["h2zero/NimBLE-Arduino"].status, "lookup-failed")
        self.assertEqual(results["researchanddesire/rad-ble"].status, "lookup-failed")

    def test_no_upstream_release_is_not_a_failure(self):
        fake = upstream(tags={PLATFORM: ["55.03.311"], RAD_BLE: ["v1.0.0-rc.1", "main"]})
        self.assertEqual(results_by_name(fake)["researchanddesire/rad-ble"].status, "no-release")


class AdvisoryTests(unittest.TestCase):
    def test_only_those_after_the_day_are_new(self):
        def names(read):
            return [item["ghsa_id"] for item in pins.new_advisories(ADVISORIES, read)]

        self.assertEqual(names("2026-11-02"), [])
        self.assertEqual(names("2026-10-29"), ["GHSA-b", "GHSA-c"])

    def test_an_empty_answer_is_an_error_not_good_news(self):
        with self.assertRaises(RuntimeError):
            pins.new_advisories([], "2026-11-02")

    def test_the_summary_links_each_and_keeps_its_table(self):
        text = pins.advisory_summary([advisory("2026-11-02", "GHSA-c", "Read | write\nout of bounds")], "2026-11-01")
        self.assertIn("| 2026-11-02 | [GHSA-c](https://github.com/espressif/esp-idf/security/advisories/GHSA-c) "
                      "| high | Read \\| write out of bounds |", text)
        self.assertIn("newer than 2026-11-02", pins.advisory_summary([], "2026-11-02"))

    def test_the_workflow_names_the_day_it_was_read(self):
        workflow = (pins.ROOT / ".github" / "workflows" / "dependency-pins.yml").read_text(encoding="utf-8")
        day = re.search(r"--advisories-read (\S+)", workflow).group(1)
        self.assertEqual(pins.day(day), day)


CURRENT = dict(
    registry={
        "h2zero/NimBLE-Arduino": ["2.4.0"],
        "bblanchon/ArduinoJson": ["7.4.3"],
        "adafruit/Adafruit GFX Library": ["1.12.6", "2.0.0"],
        "platformio/native": ["1.2.1"],
    },
    tags={PLATFORM: ["55.03.311", "61.04.00"], RAD_BLE: ["v1.2.1"]},
)


class MainTests(unittest.TestCase):
    def run_main(self, fake, *options):
        with tempfile.TemporaryDirectory() as directory:
            ini = Path(directory) / "platformio.ini"
            ini.write_text(INI, encoding="utf-8")
            summary = Path(directory) / "summary.md"
            output = io.StringIO()
            with patch.dict(os.environ, {"GITHUB_STEP_SUMMARY": str(summary)}), redirect_stdout(output):
                status = pins.main(["--platformio", str(ini), *options], fake)
            return status, summary.read_text(encoding="utf-8"), output.getvalue()

    def test_behind_pins_fail_and_are_summarised(self):
        status, summary, output = self.run_main(upstream())
        self.assertEqual(status, 1)
        self.assertIn("| `h2zero/NimBLE-Arduino` | `2.4.0` | 2.6.0 | 2.6.0 | **behind** |", summary)
        self.assertIn("`4f22ae39d2ac`", summary)
        self.assertIn(pins.ESP_IDF_ADVISORIES, summary)
        self.assertIn("::error title=Dependency behind::h2zero/NimBLE-Arduino 2.4.0 -> 2.6.0", output)

    def test_current_pins_pass(self):
        self.assertEqual(self.run_main(upstream(**CURRENT))[0], 0)

    def test_an_unreadable_upstream_fails_the_run(self):
        status, summary, output = self.run_main(upstream(**CURRENT, fail={RAD_BLE}))
        self.assertEqual(status, 2)
        self.assertIn("**could not check**", summary)
        self.assertIn("::warning title=Dependency not checked::researchanddesire/rad-ble", output)

    def test_a_new_advisory_fails_the_run_and_is_named(self):
        self.assertEqual(self.run_main(upstream(**CURRENT), "--advisories-read", "2026-11-02")[0], 0)
        status, summary, output = self.run_main(upstream(**CURRENT), "--advisories-read", "2026-11-01")
        self.assertEqual(status, 1)
        self.assertIn("[GHSA-c]", summary)
        self.assertNotIn("[GHSA-b]", summary)
        self.assertIn("::error title=New ESP-IDF advisory::GHSA-c", output)

    def test_advisories_that_cannot_be_read_do_not_pass(self):
        status, summary, output = self.run_main(
            upstream(**CURRENT, fail={"advisories"}), "--advisories-read", "2026-11-02")
        self.assertEqual(status, 2)
        self.assertIn("could not be read", summary)
        self.assertIn("::warning title=Advisories not checked::espressif/esp-idf", output)


if __name__ == "__main__":
    unittest.main()
