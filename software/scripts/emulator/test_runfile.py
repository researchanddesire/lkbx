"""Tests of the run file helpers: summary and verdict, log reading, credential scan, index, check.

    python3 -m unittest discover -s software/scripts/emulator -p 'test_*.py'
"""
import json
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import pack     # noqa: E402
import runfile  # noqa: E402

WANTED = ["hello", "wifi setup", "menu"]


def packed(**over):
    """The smallest packed run: started, Enter on the Wi-Fi setup page, on the home menu."""
    d = {
        "motor": {"t": [1200], "x": [0.0], "drive": [0], "ma": [9.0]}, "sensors": [[1200, 0, 0, 0, 1, 1]],
        "inputs": [[9000, "enter", 1], [9150, "enter", 0]], "backlight": [[1800, 255]], "settings": [], "log": [],
        "events": [{"t": 1900, "msg": "hello"}, {"t": 6000, "msg": "wifi setup"}, {"t": 9000, "msg": "enter pressed"},
                   {"t": 9700, "msg": "menu"}],
        "health": [[60000, 70000, 44000, 54000]],
        "enc": [[0, 0]], "button": [[9000, 1], [9150, 0]], "grid": [], "chapters": [["Boot", 0], ["Home", 9700]],
        "tasks": [{"name": "loopTask", "hwm": 2000, "stack": 8192}, {"name": "mqtt_task", "hwm": 7000, "stack": 10240}],
        "heap": [[1000, 81000, 41000], [2000, 76000, 40500]], "heap_total": 300000, "failures": [],
        "ram": [[250, 227000], [2000, 85500], [13000, 69200]], "psram": [[250, 8385000], [13000, 8356000]],
        "start": 0, "end": 85000,
    }
    d.update(over)
    return d


def run_of(d=None, result=None, scenario=None, facts=None):
    d = d or packed()
    scenario = scenario or {"id": "boot-home", "name": "Boot to the home menu", "expect": {"milestones": WANTED}}
    base = {"tasks_recorded": True, "boots": 1, "ram_low": 54000, "psram_low": 8189000}
    base.update(facts or {})
    summary = runfile.summarize(d, base,
                                result if result is not None else {"finished": True, "outcome": "scenario finished"},
                                scenario)
    source = {"repo": "researchanddesire/lkbx", "sha": "7846431a083c" + "0" * 28, "ref": "staging", "dirty": False,
              "env": "staging-r8", "variant": "r8"}
    emulator = {"recorder": ["world", "stacks"], "icount": "shift=3,align=off,sleep=off"}
    return runfile.envelope(d, source, scenario, json.dumps(scenario), emulator, "recorded", summary)


class Summary(unittest.TestCase):
    def test_a_finished_run_without_findings_passes(self):
        run = run_of()
        s = run["summary"]
        self.assertEqual((run["schema"], run["product"], run["variant"]), ("rad-run/1", "lkbx", "r8"))
        self.assertEqual(s["verdict"], "pass")
        self.assertEqual(s["milestones"], WANTED)
        self.assertEqual(s["ram_free_min"], 54000)          # the low-water mark, not the lowest 4 Hz sample
        self.assertEqual(s["ram_largest_min"], 40500)       # from the heap walk
        self.assertEqual(s["ram_min_since_boot"], 54000)    # the firmware's own figure
        self.assertEqual(s["psram_free_min"], 8189000)
        self.assertEqual(s["stack_peaks"]["mqtt_task"], [7000, 10240])
        self.assertEqual((s["failed_allocs"], s["restarts"], s["panics"]), (0, 0, 0))

    def test_an_unfinished_run_is_incomplete_not_failed(self):
        d = packed(events=[{"t": 1900, "msg": "hello"}])
        s = run_of(d, result={"finished": False, "outcome": "firmware time limit", "phase": "boot"})["summary"]
        self.assertEqual(s["verdict"], "incomplete")
        self.assertIn("firmware time limit", s["notes"][0])
        self.assertIn("menu", s["notes"][0])

    def test_a_finished_run_that_missed_a_milestone_fails(self):
        d = packed(events=[{"t": 1900, "msg": "hello"}, {"t": 9700, "msg": "menu"}])
        s = run_of(d)["summary"]
        self.assertEqual(s["verdict"], "fail")
        self.assertIn("milestones not reached: wifi setup", s["notes"])

    def test_a_panic_a_restart_and_a_failed_allocation_fail(self):
        self.assertEqual(run_of(result={"finished": True, "panic": True, "panic_bt": ["abort", "f"]})["summary"]["verdict"], "fail")
        s = run_of(result={"finished": True, "restarts": 1})["summary"]
        self.assertEqual((s["verdict"], s["restarts"]), ("fail", 1))
        self.assertEqual(run_of(facts={"boots": 2})["summary"]["verdict"], "fail")
        internal = {"t": 1, "kind": "alloc", "size": 4096, "caps": 0x804, "site": "x"}
        self.assertEqual(run_of(packed(failures=[internal]))["summary"]["verdict"], "fail")
        task = {"t": 1, "kind": "task", "name": "mqtt_task", "size": 10240, "site": "x"}
        self.assertEqual(run_of(packed(failures=[task]))["summary"]["failed_allocs"], 1)

    def test_a_failed_psram_request_is_not_a_finding(self):
        psram = {"t": 1, "kind": "alloc", "size": 153600, "caps": 0x404, "site": "canvas"}
        s = run_of(packed(failures=[psram]))["summary"]
        self.assertEqual((s["verdict"], s["failed_allocs"]), ("pass", 0))

    def test_the_firmwares_own_failure_count_and_trouble_lines_fail(self):
        s = run_of(facts={"firmware_alloc_failed": 2})["summary"]
        self.assertEqual((s["verdict"], s["failed_allocs"]), ("fail", 2))
        for kind, line in (("panic", "Guru Meditation Error: Core 0 panic'ed"), ("watchdog", "task_wdt: fired"),
                           ("brownout", "Brownout detector was triggered"),
                           ("task not created", "Error create mqtt task")):
            s = run_of(facts={"trouble": [[5000, kind, line]]})["summary"]
            self.assertEqual(s["verdict"], "fail", kind)
        self.assertEqual(run_of(facts={"trouble": [[1, "panic", "abort() was called"]]})["summary"]["panics"], 1)

    def test_an_expected_restart_passes_and_a_missing_one_fails(self):
        sc = {"id": "first-boot", "name": "First boot", "expect": {"restarts": 1}}
        self.assertEqual(run_of(result={"finished": True, "restarts": 1}, scenario=sc)["summary"]["verdict"], "pass")
        self.assertEqual(run_of(scenario=sc)["summary"]["verdict"], "fail")

    def test_a_milestone_the_scenario_must_never_see_fails_the_run(self):
        sc = {"id": "x", "name": "X", "expect": {"never": ["locked"]}}
        self.assertEqual(run_of(scenario=sc)["summary"]["verdict"], "pass")
        sc["expect"] = {"never": ["locked", "menu"]}
        for finished in (True, False):               # also when the scenario did not reach its end
            s = run_of(result={"finished": finished}, scenario=sc)["summary"]
            self.assertEqual(s["verdict"], "fail")
            self.assertTrue(any(n.startswith("menu at ") for n in s["notes"]), s["notes"])

    def test_expectations_are_checked(self):
        sc = {"id": "x", "name": "X", "expect": {"ram_free_min_at_least": 60000}}
        self.assertEqual(run_of(scenario=sc)["summary"]["verdict"], "fail")
        sc["expect"] = {"ram_free_min_at_least": 40000, "stack_peak_pct_at_most": 90}
        self.assertEqual(run_of(scenario=sc)["summary"]["verdict"], "pass")
        sc["expect"] = {"stack_peak_pct_at_most": 50}
        self.assertEqual(run_of(scenario=sc)["summary"]["verdict"], "fail")

    def test_without_the_task_recorder_stacks_are_unknown(self):
        s = run_of(packed(tasks=[], heap=[]), facts={"tasks_recorded": False})["summary"]
        self.assertIsNone(s["stack_peaks"])
        self.assertEqual(s["ram_largest_min"], 44000)       # from the firmware's memory line
        self.assertEqual(s["failed_allocs"], 0)             # the firmware's own count
        s = run_of(packed(tasks=[], heap=[], health=[]), facts={"tasks_recorded": False})["summary"]
        self.assertIsNone(s["failed_allocs"])


class Serial(unittest.TestCase):
    def read(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "serial.log")
            with open(path, "w") as f:
                f.write(text)
            return pack.parse_serial(path)

    def test_memory_line_health_lines_and_log_rows(self):
        out = self.read(
            "ESP-ROM:esp32s3-20210327\nrst:0x1 (POWERON),boot:0x8 (SPI_FAST_FLASH_BOOT)\n"
            "\x1b[0;32mI (659) cpu_start: Starting scheduler on APP CPU.\x1b[0m\n"
            "[  2018][I][esp32-hal-psram.c:96] psramInit(): PSRAM enabled\n"
            'LKBX_HEALTH {"event":"boot","uptime_ms":2018,"device_id":"AABBCCDDEEFF","track":"staging","variant":"r8","reset_reason":1}\n'
            "\x1b[0;32mI (60500) MemoryDiagnostics: Internal RAM: largest free block 44000 bytes, 70000 bytes free, "
            "lowest ever 54000 bytes, 0 allocations failed since boot\x1b[0m\n")
        self.assertEqual(out["boots"], 1)
        self.assertEqual(out["health"], [[60500, 70000, 44000, 54000]])
        self.assertEqual(out["alloc_failed"], 0)
        self.assertEqual(out["log"][0][1:3], ["I", "esp32-hal-psram.c"])
        self.assertEqual(out["lkbx_health"][0]["event"], "boot")
        self.assertNotIn("device_id", out["lkbx_health"][0])      # state only, never an identity
        self.assertEqual(out["trouble"], [])

    def test_a_second_start_and_trouble_are_seen(self):
        out = self.read("rst:0x1 (POWERON)\nI (0) cpu_start: Starting scheduler on APP CPU.\n"
                        "I (900) x: up\nGuru Meditation Error: Core  1 panic'ed (LoadProhibited)\n"
                        "rst:0xc (RTC_SW_CPU_RST)\nI (0) cpu_start: Starting scheduler on APP CPU.\nI (100) x: again\n"
                        "E (200) MQTT_CLIENT: Error create mqtt task\n")
        self.assertEqual(out["boots"], 2)
        self.assertEqual([k for _, k, _ in out["trouble"]], ["panic", "task not created"])
        self.assertEqual(out["log"][-2][0], 1000)                 # the second start carries on from the first


class UsbSerial(unittest.TestCase):
    """A staging build logs to its USB serial port once the rig observer has started."""

    UART = ("rst:0x1 (POWERON)\nI (659) cpu_start: Starting scheduler on APP CPU.\n"
            "[  2018][I][esp32-hal-psram.c:96] psramInit(): PSRAM enabled\n")
    MEMORY = ("\x1b[0;32mI (2950) MemoryDiagnostics: Internal RAM: largest free block 41872 bytes, 72676 bytes free, "
              "lowest ever 49787 bytes, 0 allocations failed since boot\x1b[0m\n")

    def read(self, uart, pieces):
        with tempfile.TemporaryDirectory() as tmp:
            path, usb = os.path.join(tmp, "serial.log"), os.path.join(tmp, "usb.jsonl")
            with open(path, "w") as f:
                f.write(uart)
            with open(usb, "w") as f:
                for at, data in pieces:
                    f.write(json.dumps({"at": at, "d": data}) + "\n")
            return pack.console_lines(path, usb), pack.parse_serial(path, usb)

    def test_the_memory_line_on_usb_fills_health(self):
        lines, out = self.read(self.UART, [(len(self.UART), self.MEMORY),
                                           (len(self.UART), "I (3100) WifiSetup: Wi-Fi setup opening\n")])
        self.assertEqual(out["health"], [[2950, 72676, 41872, 49787]])
        self.assertEqual([row[2] for row in out["log"]], ["esp32-hal-psram.c", "MemoryDiagnostics", "WifiSetup"])
        self.assertEqual(len(lines), 5)

    def test_usb_lines_go_where_they_were_written(self):
        second = "rst:0xc (RTC_SW_CPU_RST)\nI (0) cpu_start: Starting scheduler on APP CPU.\nI (100) x: again\n"
        lines, out = self.read(self.UART + second, [(len(self.UART), "I (5000) x: before the restart\n"),
                                                    (len(self.UART + second), "I (900) x: after it\n")])
        self.assertEqual([row[3] for row in out["log"]],
                         ["PSRAM enabled", "before the restart", "again", "after it"])
        self.assertEqual(out["boots"], 2)
        self.assertEqual(out["log"][-1][0], 5900)                 # the second start carries on from the first

    def test_a_piece_written_inside_a_uart_line_waits_for_its_end(self):
        lines, _ = self.read("I (1) a: one\nI (2) a: two\n", [(15, "I (3) b: usb\n")])
        self.assertEqual(lines, ["I (1) a: one", "I (2) a: two", "I (3) b: usb"])

    def test_a_health_record_starts_on_its_own_line(self):
        lines, out = self.read("I (0) cpu_start: Starting scheduler on APP CPU.\nhalf a line", [
            (99, '\nRAD_HEALTH {"event":"heartbeat","uptime_ms":7000,"ready":true}\n')])
        self.assertEqual(out["lkbx_health"][0]["event"], "heartbeat")
        self.assertIn("half a line", lines)

    def test_no_usb_file_reads_as_before(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "serial.log")
            with open(path, "w") as f:
                f.write(self.UART)
            self.assertEqual(len(pack.parse_serial(path)["log"]), 1)
            self.assertEqual(len(pack.parse_serial(path, os.path.join(tmp, "usb.jsonl"))["log"]), 1)


class Files(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.platformio = os.path.join(self.dir.name, "platformio.ini")
        with open(self.platformio, "w") as f:
            f.write("[env]\nbuild_flags =\n    -D MQTT_USERNAME=\\\"bench-user\\\"\n    -D MQTT_PASSWORD=\\\"benchbench\\\"\n")
        self.needles = runfile.secret_needles(self.dir.name)

    def write(self, run, name="boot-home.radrun.json"):
        path = os.path.join(self.dir.name, name)
        runfile.write_run(run, path)
        return path

    def test_a_good_run_file_checks_clean_plain_and_gzipped(self):
        for name in ("a.radrun.json", "a.radrun.json.gz"):
            problems, _, facts = runfile.check_file(self.write(run_of(), name), self.needles)
            self.assertEqual(problems, [])
            self.assertEqual(facts["secrets"], {"MQTT_USERNAME": 0, "MQTT_PASSWORD": 0})
        self.assertEqual(runfile.read_run(os.path.join(self.dir.name, "a.radrun.json.gz"))["schema"], "rad-run/1")

    def test_a_platformio_without_credentials_is_still_a_scan(self):
        problems, warnings, _ = runfile.check_file(self.write(run_of()), {})
        self.assertEqual((problems, warnings), ([], []))
        self.assertTrue(runfile.check_file(self.write(run_of()), None)[1])

    def test_credentials_are_found_and_scrubbed(self):
        self.assertEqual(self.needles, {"MQTT_USERNAME": {"bench-user"}, "MQTT_PASSWORD": {"benchbench"}})
        run = run_of(packed(log=[[900, "I", "mqtt", "login bench-user / benchbench"]]))
        problems, _, _ = runfile.check_file(self.write(run), self.needles)
        self.assertEqual(len(problems), 2)
        self.assertFalse(any("bench-" in p for p in problems))          # counted, never shown
        clean, replaced = runfile.scrub(run, self.needles)
        self.assertEqual(replaced, 2)
        self.assertEqual(runfile.check_file(self.write(clean), self.needles)[0], [])

    def test_keys_another_product_and_bad_screens_are_refused(self):
        key = "-----BEGIN " + "PRIVATE KEY-----"
        self.assertTrue(runfile.check_file(self.write(run_of(packed(log=[[1, "I", "x", key]]))), self.needles)[0])
        run = run_of()
        run["screen"] = {"w": 320, "h": 240, "format": "png", "uniq": ["iVBORw0KGgo="], "frames": [[0, 1]]}
        self.assertTrue(runfile.check_file(self.write(run), self.needles)[0])
        run["screen"]["frames"] = [[0, 0]]
        self.assertEqual(runfile.check_file(self.write(run), self.needles)[0], [])
        run = run_of()
        run["product"] = "ossm"
        self.assertTrue(runfile.check_file(self.write(run), self.needles)[0])
        run = run_of()
        del run["summary"]["verdict"]
        self.assertTrue(runfile.check_file(self.write(run), self.needles)[0])

    def test_the_index_names_each_run_once(self):
        self.write(run_of(), "boot-home.radrun.json")
        self.write(run_of(), "boot-home.radrun.json.gz")
        other = run_of(scenario={"id": "timer-lock", "name": "Local timer"})
        self.write(other, "timer-lock.radrun.json.gz")
        index = runfile.write_index(self.dir.name)
        self.assertEqual(index["schema"], "rad-run-index/1")
        self.assertEqual([r["id"] for r in index["runs"]], ["7846431-boot-home", "7846431-timer-lock"])
        self.assertEqual(index["runs"][0]["summary"]["verdict"], "pass")

    def test_compare_and_summary_show_the_difference(self):
        a, b = run_of(), run_of(facts={"ram_low": 53100})
        text = runfile.compare_markdown(a, b, "staging", "branch").replace(",", "")
        self.assertIn("| Free internal RAM lowest (B) | 54000 | 53100 | -900 |", text)
        self.write(b, "boot-home.radrun.json")
        table = runfile.summary_markdown(runfile.write_index(self.dir.name)["runs"])
        self.assertIn("| Boot to the home menu | pass |", table)


if __name__ == "__main__":
    unittest.main()
