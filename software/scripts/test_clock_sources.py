#!/usr/bin/env python3
"""The Lockbox clock is set only from the dashboard's verified HTTPS time.

Lock deadlines, the emergency lockout, breaks and the age check on signed
commands all run on the box's clock, so nothing but the TLS bootstrap in
src/utils/trustedClock.cpp may set it: no Bluetooth write, no SNTP answer and
no value read back from flash. This scan fails when another place in the
firmware sets the system clock.
"""
import contextlib
import io
import re
import tempfile
import types
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
SOURCE_ROOTS = ("src", "include", "lib")
SUFFIXES = {".c", ".cc", ".cpp", ".h", ".hpp", ".inc", ".ipp"}
TRUSTED_CLOCK = "src/utils/trustedClock.cpp"

# Calls that set the system clock. settimeofday is allowed in the trusted
# clock only; the others are allowed nowhere.
SETTERS = {
    "settimeofday": {TRUSTED_CLOCK},
    "lockboxSetTimeOfDay": set(),
    "sntp_set_system_time": set(),
    "clock_settime": set(),
    "adjtime": set(),
    "stime": set(),
}
CALL = re.compile(r"(?<![\w.>:])(" + "|".join(SETTERS) + r")\s*\(")
# Strings and comments in one pass, so a "//" inside a string is not taken
# for a comment and a quote inside a comment is not taken for a string.
TOKENS = re.compile(r'"(?:\\.|[^"\\\n])*"|//[^\n]*|/\*.*?\*/', re.S)


def firmware_sources():
    for root in SOURCE_ROOTS:
        for path in sorted((FIRMWARE / root).rglob("*")):
            if path.suffix not in SUFFIXES or not path.is_file():
                continue
            relative = path.relative_to(FIRMWARE).as_posix()
            if "/test/" in f"/{relative}" or "/examples/" in f"/{relative}":
                continue
            yield relative, path.read_text(encoding="utf-8", errors="replace")


def code_only(text, keep_strings=False):
    def blank(match):
        token = match.group(0)
        if token.startswith('"'):
            return token if keep_strings else '""'
        return " "
    return TOKENS.sub(blank, text)


def clock_setters(sources):
    found = []
    for relative, text in sources:
        for match in CALL.finditer(code_only(text)):
            name = match.group(1)
            if relative not in SETTERS[name]:
                found.append(f"{relative}: {name}")
    return found


def first_call_of_setup(text):
    match = re.search(r"\bvoid\s+setup\s*\(\s*\)\s*\{\s*([^;]*);", code_only(text))
    return match and match.group(1).strip()


class ClockMemoryTests(unittest.TestCase):
    """clock_memory_check.py: an update must find the clock where it was."""

    IN_PLACE = ("50000010 A _rtc_noinit_end\n50000000 A _rtc_noinit_start\n"
                "         U memcpy\n50000008 b s_esp_rtc_time_us\n"
                "50000000 b s_rtc_last_ticks\n")

    def setUp(self):
        self.actions = []
        self.script = {
            "Import": lambda name: None,
            "env": types.SimpleNamespace(
                AddPostAction=lambda target, action: self.actions.append(target)),
        }
        path = FIRMWARE / "clock_memory_check.py"
        exec(compile(path.read_text(encoding="utf-8"), str(path), "exec"), self.script)

    def test_the_clock_in_its_place_passes(self):
        self.assertEqual([], self.script["moved"](self.IN_PLACE))

    def test_a_clock_behind_something_else_is_found(self):
        # The image of 2.0.9: 24 bytes of its own stand in front.
        behind = self.IN_PLACE.replace("50000008 b", "50000020 b").replace(
            "50000000 b", "50000018 b")
        both = ["s_rtc_last_ticks", "s_esp_rtc_time_us"]
        self.assertEqual(both, self.script["moved"](behind))
        self.assertEqual(both, self.script["moved"](""))

    def test_a_refused_image_does_not_stay(self):
        # The next build would take it for the image of the source put right.
        env = type("Env", (dict,), {"subst": lambda self, text: "xtensa-gcc"})(ENV={})
        for symbols, result in ((self.IN_PLACE, 0), ("", 1)):
            self.script["subprocess"] = types.SimpleNamespace(
                run=lambda *_, **__: types.SimpleNamespace(stdout=symbols))
            with tempfile.TemporaryDirectory() as folder, \
                    contextlib.redirect_stdout(io.StringIO()), \
                    contextlib.redirect_stderr(io.StringIO()):
                image = Path(folder, "firmware.elf")
                image.write_bytes(b"")
                self.assertEqual(result, self.script["check"]([image], [], env))
                self.assertEqual(result == 0, image.exists())

    def test_it_looks_at_every_image(self):
        self.assertEqual(["$BUILD_DIR/${PROGNAME}.elf"], self.actions)
        settings = (FIRMWARE / "platformio.ini").read_text(encoding="utf-8")
        common = re.search(r"^\[common\]\n((?:(?!\[).*\n?)*)", settings, re.M).group(1)
        self.assertIn("post:clock_memory_check.py", common)

    def test_nothing_of_ours_asks_for_room_in_front_of_the_clock(self):
        # The linker puts what RTC_SLOW_ATTR marks behind the clock.
        room = re.compile(r"\bRTC_(?:NOINIT|DATA|RODATA)_ATTR\b")
        self.assertEqual([], [relative for relative, text in firmware_sources()
                              if room.search(code_only(text))])


class ClockSourceTests(unittest.TestCase):
    def test_only_the_tls_bootstrap_sets_the_clock(self):
        self.assertEqual([], clock_setters(firmware_sources()))

    def test_sntp_cannot_set_the_clock(self):
        # ESP-IDF's weak sntp_sync_time sets the clock from any SNTP answer;
        # the trusted clock replaces it with one that only stores a hint.
        text = code_only((FIRMWARE / TRUSTED_CLOCK).read_text(encoding="utf-8"),
                         keep_strings=True)
        self.assertRegex(text, r'extern\s+"C"\s+void\s+sntp_sync_time\s*\(')

    def test_every_start_settles_the_clock_before_anything_reads_it(self):
        # A restart leaves the date of an unfinished time check on the system
        # clock (test/test_trusted_clock).
        text = (FIRMWARE / "src/main.cpp").read_text(encoding="utf-8")
        self.assertEqual("settleClockAfterRestart()", first_call_of_setup(text))
        self.assertEqual("initBoard()", first_call_of_setup(
            "void setup() {\n    // settleClockAfterRestart();\n    initBoard();\n"
            "    settleClockAfterRestart();\n}"))

    def test_scan_finds_a_clock_setter_outside_the_trusted_clock(self):
        sources = [
            ("src/services/nimble.h", "void f() { lockboxSetTimeOfDay(&tv, nullptr); }"),
            ("src/services/ntp.h", "void g() { settimeofday(&tv, nullptr); }"),
            ("src/utils/other.cpp", "// settimeofday(&tv, nullptr);\nconst char* s = \"stime(\";"),
            (TRUSTED_CLOCK, "int h() { return settimeofday(&tv, nullptr); }"),
        ]
        self.assertEqual(
            ["src/services/nimble.h: lockboxSetTimeOfDay", "src/services/ntp.h: settimeofday"],
            clock_setters(sources),
        )


if __name__ == "__main__":
    unittest.main()
