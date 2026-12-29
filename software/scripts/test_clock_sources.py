#!/usr/bin/env python3
"""The Lockbox clock is set only from the dashboard's verified HTTPS time.

Lock deadlines, the emergency lockout, breaks and the age check on signed
commands all run on the box's clock, so nothing but the TLS bootstrap in
src/utils/trustedClock.cpp may set it: no Bluetooth write, no SNTP answer and
no value read back from flash. This scan fails when another place in the
firmware sets the system clock.
"""
import re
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
