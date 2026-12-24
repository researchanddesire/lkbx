#!/usr/bin/env python3
"""Pure backport tests; --regression also checks the installed SDK sources, two of them compiled for the host."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import patch_sdk_security as security


class PatchTests(unittest.TestCase):
    def test_unreviewed_source_is_rejected(self):
        for backport in security.BACKPORTS:
            with self.subTest(backport.name), self.assertRaisesRegex(RuntimeError, "differs from reviewed"):
                backport.patched(b"unreviewed SDK source")

    def test_prepare_source_is_local_and_idempotent(self):
        original_bytes = b"original"
        for reviewed in security.BACKPORTS:
            backport = reviewed._replace(sha256=hashlib.sha256(original_bytes).hexdigest(), apply=lambda text: "patched")
            with self.subTest(backport.name), tempfile.TemporaryDirectory() as temporary:
                root = Path(temporary)
                framework = root / "global-framework"
                source = framework / backport.source
                source.parent.mkdir(parents=True)
                source.write_bytes(original_bytes)
                original, destination = security.prepare_source(backport, root / "project", framework)
                timestamp = destination.stat().st_mtime_ns
                self.assertEqual(source.resolve(), original)
                self.assertEqual(destination.name, source.name)
                self.assertEqual(destination.read_bytes(), b"patched")
                self.assertTrue(destination.is_relative_to((root / "project/.dev").resolve()))
                security.prepare_source(backport, root / "project", framework)
                self.assertEqual(destination.stat().st_mtime_ns, timestamp)
                self.assertEqual(source.read_bytes(), original_bytes)

    def test_copies_do_not_overwrite_each_other(self):
        names = [(backport.sdk.folder, backport.source.name) for backport in security.BACKPORTS]
        self.assertEqual(len(names), len(set(names)))

    def test_a_missing_or_repeated_line_is_refused(self):
        for text in ("", security.CRASH_WATCHDOG * 2):
            with self.subTest(text=text[:20]), self.assertRaisesRegex(RuntimeError, "Expected one"):
                security.free_hung_crash_handler(text)
        with self.assertRaisesRegex(RuntimeError, "Expected one"):
            security.stop_other_core_before_caches(security.DISABLE_CACHES)


# Excerpt of arduino-esp32 2.0.17 libraries/WebServer/src/Parsing.cpp.
PARSER = '''bool WebServer::_parseRequest(WiFiClient& client) {
        } else if (headerValue.startsWith(F("multipart/"))){
          boundaryStr = headerValue.substring(headerValue.indexOf('=') + 1);
          boundaryStr.replace("\\"","");
          isForm = true;
        }
      if (!_parseForm(client, boundaryStr, _clientContentLength)) {
        return false;
      }
}
'''
PARSE_REQUEST = ".text._ZN9WebServer13_parseRequestER10WiFiClient"
CHECK = ".text." + security.BOUNDARY_CHECK


def sections(*names, address="0x42012340"):
    return "".join(f" {name}\n                {address}      0x9b6 libWebServer.a(Parsing.cpp.o)\n" for name in names)


def link_map(kept="", discarded=""):
    return f"Discarded input sections\n\n{discarded}\nLinker script and memory map\n\n{kept}"


class BoundaryTests(unittest.TestCase):
    def test_the_check_stands_before_the_form_is_read(self):
        patched = security.bound_multipart_boundary(PARSER)
        self.assertTrue(patched.startswith(security.BOUNDARY_RULE))
        check = patched.index(f"if (!{security.BOUNDARY_CHECK}(boundaryStr.length())) {{")
        self.assertLess(check, patched.index("isForm = true;"))
        self.assertLess(check, patched.index("_parseForm(client, boundaryStr"))
        self.assertIn("return false;\n          }\n          isForm = true;", patched)

    def test_another_parser_is_refused(self):
        for changed in (PARSER.replace("boundaryStr.replace(", "boundaryStr.remove("),
                        PARSER.replace("WiFiClient& client", "NetworkClient &client"), PARSER + PARSER):
            with self.subTest(changed[:40]), self.assertRaisesRegex(RuntimeError, "Expected one"):
                security.bound_multipart_boundary(changed)

    def test_boundaries_of_1_to_70_characters_pass(self):
        compiler = os.environ.get("CXX") or shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
        self.assertIsNotNone(compiler, "A C++ compiler is required")
        with tempfile.TemporaryDirectory(prefix="lkbx-boundary-") as temporary:
            source, program = Path(temporary) / "rule.cpp", Path(temporary) / "rule"
            source.write_text("#include <cstddef>\n#include <cstdio>\n" + security.BOUNDARY_RULE + f"""
int main() {{
  const size_t lengths[] = {{0, 1, 38, 70, 71, 1000}};
  for (size_t length : lengths)
    if ({security.BOUNDARY_CHECK}(length)) std::printf("%zu ", length);
}}
""")
            subprocess.run([compiler, "-std=c++17", str(source), "-o", str(program)], check=True)
            passed = subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout
        self.assertEqual(passed.split(), ["1", "38", "70"])

    def verify(self, text):
        with tempfile.TemporaryDirectory(prefix="lkbx-map-") as temporary:
            path = Path(temporary) / "firmware.map"
            path.write_text(text)
            security.verify_link_map(path)

    def test_an_image_with_the_check_is_accepted(self):
        self.verify(link_map(sections(PARSE_REQUEST, CHECK)))
        self.verify(link_map(sections(PARSE_REQUEST) + f" {CHECK} 0x42012340 0x10 libWebServer.a(Parsing.cpp.o)\n"))
        self.verify(link_map(sections(".text.setup")))                       # no web server in the image

    def test_an_image_without_the_check_is_refused(self):
        for text in (link_map(sections(PARSE_REQUEST)),
                     link_map(sections(PARSE_REQUEST), discarded=sections(CHECK, address="0x0")),
                     link_map(sections(PARSE_REQUEST) + sections(CHECK, address="0x0"))):
            with self.assertRaisesRegex(RuntimeError, "without the multipart boundary check"):
                self.verify(text)
        with self.assertRaisesRegex(RuntimeError, "no unique list"):
            self.verify("")


class BuildTests(unittest.TestCase):
    """The build compiles the copies in place of the SDK's files and keeps every object's name."""

    def test_only_the_reviewed_files_are_replaced(self):
        original_bytes = b"original"
        backports = tuple(
            backport._replace(sha256=hashlib.sha256(original_bytes).hexdigest(), apply=lambda text: "patched")
            for backport in security.BACKPORTS)
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary).resolve()
            for backport in backports:
                (root / backport.sdk.package / backport.source).parent.mkdir(parents=True, exist_ok=True)
                (root / backport.sdk.package / backport.source).write_bytes(original_bytes)
            env = FakeEnvironment(root)
            with patch.object(security, "BACKPORTS", backports), patch("builtins.print"):
                security.install(env)
                for backport in backports:
                    target, source = env.emit("object.o", root / backport.sdk.package / backport.source)
                    self.assertEqual(target, ["object.o"])
                    self.assertEqual(source, [str(root / "project/.dev/sdk-security" / backport.sdk.folder / backport.source.name)])
                for other in (root / "framework-espidf/components/esp_system/other.c",
                              root / "framework-arduinoespressif32/libraries/WebServer/src/WebServer.cpp"):
                    target, source = env.emit("other.o", other)
                    self.assertEqual((target, [node.path for node in source]), (["other.o"], [other]))

    def test_the_image_is_checked_after_every_link(self):
        with tempfile.TemporaryDirectory() as temporary:
            env = FakeEnvironment(Path(temporary).resolve())
            with patch.object(security, "BACKPORTS", ()):
                security.install(env)
            (target, action), = env.post_actions
            self.assertEqual(target, "$BUILD_DIR/${PROGNAME}.elf")
            self.assertEqual(security.linker_map(env), env.root / "build/lkbx.map")
            security.linker_map(env).parent.mkdir()
            security.linker_map(env).write_text(link_map(sections(PARSE_REQUEST)))
            with self.assertRaisesRegex(RuntimeError, "without the multipart boundary check"):
                action([], [], env)


class FakeNode:
    def __init__(self, path: Path):
        self.path = path

    def srcnode(self):
        return self

    def get_abspath(self) -> str:
        return str(self.path)


class FakeEnvironment:
    """As much of the PlatformIO build environment as install() uses."""

    def __init__(self, root: Path):
        self.root, self.post_actions = root, []
        self.emitter = {suffix: lambda target, source, env: (target, source) for suffix in (".c", ".cpp")}
        self.values = {"BUILDERS": {"StaticObject": self}, "LINKFLAGS": ["-O2", ["-Wl,--Map=$BUILD_DIR/lkbx.map"]]}

    def __getitem__(self, key):
        return self.values[key]

    def get(self, key, default):
        return self.values.get(key, default)

    def subst(self, text: str) -> str:
        return text.replace("$PROJECT_DIR", str(self.root / "project")).replace("$BUILD_DIR", str(self.root / "build"))

    def PioPlatform(self):
        return self

    def get_package_dir(self, name: str) -> str:
        return str(self.root / name)

    def File(self, path: str) -> str:
        return path

    def Flatten(self, values):
        return [item for value in values for item in (value if isinstance(value, list) else [value])]

    def AddPostAction(self, target: str, action) -> None:
        self.post_actions.append((target, action))

    def add_emitter(self, suffix: str, emitter) -> None:
        self.emitter[suffix] = emitter

    def emit(self, target: str, source: Path):
        return self.emitter[source.suffix]([target], [FakeNode(source)], self)


DHCP_PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8_t;
typedef uint16_t u16_t;
typedef int16_t s16_t;
typedef struct { uint32_t addr; } ip4_addr_t;
struct dhcps_state { u8_t state; };
static ip4_addr_t client_address;
static bool renew = false;
#define DHCPS_DEBUG 0
#define DHCP_OPTION_MSG_TYPE 53
#define DHCP_OPTION_REQ_IPADDR 50
#define DHCP_OPTION_END 255
#define DHCPDISCOVER 1
#define DHCPREQUEST 3
#define DHCPDECLINE 4
#define DHCPRELEASE 7
#define DHCPS_STATE_OFFER 1
#define DHCPS_STATE_ACK 3
#define DHCPS_STATE_NAK 4
#define DHCPS_STATE_IDLE 5
#define DHCPS_STATE_RELEASE 6
"""

DHCP_SUFFIX = r"""
static void check(const u8_t *bytes, size_t size, u8_t expected) {
    u8_t *allocation = malloc(size ? size : 1);
    assert(allocation != NULL);
    if (size) memcpy(allocation, bytes, size);
    assert(parse_options(allocation, (s16_t)size) == expected);
    free(allocation);
}
#define CHECK(expected, ...) do { \
    const u8_t bytes[] = {__VA_ARGS__}; \
    check(bytes, sizeof(bytes), expected); \
} while (0)
int main(void) {
    const u8_t address[] = {1, 2, 3, 4};
    memcpy(&client_address.addr, address, 4);
    check(NULL, 0, DHCPS_STATE_IDLE);
    u8_t unused = 0;
    assert(parse_options(&unused, -1) == DHCPS_STATE_IDLE);
    CHECK(DHCPS_STATE_IDLE, 53);                 /* missing length */
    CHECK(DHCPS_STATE_IDLE, 53, 1);              /* missing type */
    CHECK(DHCPS_STATE_IDLE, 53, 0);              /* zero-sized type */
    CHECK(DHCPS_STATE_IDLE, 50, 4, 1, 2, 3);    /* truncated address */
    CHECK(DHCPS_STATE_IDLE, 50, 3, 1, 2, 3);    /* undersized address */
    CHECK(DHCPS_STATE_IDLE, 1, 255);             /* excessive length */
    CHECK(DHCPS_STATE_IDLE, 53, 1, 1, 50);      /* no partial acceptance */
    CHECK(DHCPS_STATE_IDLE, 0);                 /* single PAD */
    CHECK(DHCPS_STATE_IDLE, 255);               /* single END */
    CHECK(DHCPS_STATE_OFFER, 53, 1, 1, 255);
    CHECK(DHCPS_STATE_OFFER, 0, 0, 53, 1, 1, 0, 255);
    CHECK(DHCPS_STATE_OFFER, 200, 0, 201, 2, 1, 2, 53, 1, 1, 255);
    CHECK(DHCPS_STATE_OFFER, 53, 1, 1, 255, 53); /* bytes after END ignored */
    CHECK(DHCPS_STATE_ACK, 53, 1, 3, 50, 4, 1, 2, 3, 4, 255);
    CHECK(DHCPS_STATE_NAK, 53, 1, 3, 50, 4, 4, 3, 2, 1, 255);
    CHECK(DHCPS_STATE_RELEASE, 53, 1, 7, 255);
    CHECK(DHCPS_STATE_IDLE, 53, 1, 4, 255);
    renew = true;
    CHECK(DHCPS_STATE_ACK, 53, 1, 3, 255);
    return 0;
}
"""


# A model of the chip around esp_restart_noos(): the other core runs code from
# flash until it is reset and stalled, so it must stand still before the caches
# go off. The restart ends with the reset of the core that asked for it.
RESTART_PREFIX = r"""
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define IRAM_ATTR
#define CONFIG_FREERTOS_UNICORE 0
#define CONFIG_IDF_ENV_FPGA 0
enum { WDT_RWDT, WDT_MWDT0, WDT_MWDT1 };
enum { WDT_STAGE0, WDT_STAGE1 };
enum { WDT_STAGE_ACTION_RESET_SYSTEM = 3, WDT_STAGE_ACTION_RESET_RTC = 4 };
typedef struct { int inst; void *mwdt_dev; } wdt_hal_context_t;
static int TIMERG0, TIMERG1;
static int this_core;
static bool stalled[2], reset[2], caches_on, guarded, order_broken;
static jmp_buf restarted;
#define other_core (1 - this_core)
#define xt_ints_off(mask) ((void)(mask))
#define wdt_hal_init(context, instance, prescaler, interrupt) ((context)->inst = (instance))
#define wdt_hal_write_protect_disable(context) ((void)(context))
#define wdt_hal_write_protect_enable(context) ((void)(context))
#define wdt_hal_disable(context) ((void)(context))
#define wdt_hal_config_stage(context, stage, ticks, action) ((void)(ticks))
#define wdt_hal_set_flashboot_en(context, on) (guarded = (on))
#define rtc_clk_slow_freq_get_hz() 136000
#define esp_rom_uart_tx_wait_idle(uart) ((void)(uart))
#define cpu_hal_get_core_id() ((uint32_t)this_core)
#define WRITE_PERI_REG(...) ((void)0)
#define SET_PERI_REG_MASK(...) ((void)0)
#define CLEAR_PERI_REG_MASK(...) ((void)0)
#define REG_WRITE(...) ((void)0)
#define rtc_clk_cpu_freq_set_xtal() ((void)0)
static void cache_off(void) {
    if (!(reset[other_core] && stalled[other_core])) order_broken = true;
    caches_on = false;
}
#define Cache_Disable_ICache() cache_off()
#define Cache_Disable_DCache() cache_off()
static void esp_cpu_stall(int core) { stalled[core] = true; }
static void esp_cpu_unstall(int core) { stalled[core] = false; }
static void esp_cpu_reset(int core) {
    reset[core] = true;
    if (core == this_core) longjmp(restarted, 1);
}
"""

RESTART_SUFFIX = r"""
int main(void) {
    for (this_core = 0; this_core < 2; ++this_core) {
        memset(stalled, 0, sizeof(stalled));
        memset(reset, 0, sizeof(reset));
        caches_on = true;
        guarded = order_broken = false;
        if (setjmp(restarted) == 0) esp_restart_noos();
        if (caches_on || !guarded || !reset[0] || !reset[1]) return 2;
        if (order_broken) {
            printf("core %d switched the flash caches off while core %d was running\n", this_core, other_core);
            return 1;
        }
    }
    return 0;
}
"""


def selected_framework(sdk: security.Sdk, explicit: Path | None) -> Path:
    if explicit:
        return explicit
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", str(Path.home() / ".platformio")))
    for candidate in sorted((core / "packages").glob(f"{sdk.package}*")):
        if all((candidate / backport.source).is_file()
               and hashlib.sha256((candidate / backport.source).read_bytes()).hexdigest() == backport.sha256
               for backport in security.BACKPORTS if backport.sdk == sdk):
            return candidate
    raise RuntimeError(f"Install the pinned {sdk.name} by compiling a firmware profile first, or pass its folder")


def run_harness(name: str, source: str) -> subprocess.CompletedProcess:
    compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc")
    if not compiler:
        raise RuntimeError("A C compiler with address/undefined sanitizers is required")
    with tempfile.TemporaryDirectory(prefix=f"lkbx-{name}-regression-") as temporary:
        folder = Path(temporary)
        harness = folder / f"{name}.c"
        harness.write_text(source)
        executable = folder / f"{name}-test"
        subprocess.run([compiler, "-std=c11", "-g", "-O1", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(harness), "-o", str(executable)], check=True)
        environment = os.environ.copy()
        environment["ASAN_OPTIONS"] = "halt_on_error=1"
        environment["UBSAN_OPTIONS"] = "halt_on_error=1:print_stacktrace=1"
        return subprocess.run([str(executable)], env=environment, timeout=15, capture_output=True, text=True)


def check_dhcp_parser(original: str, patched: str) -> None:
    start = patched.index("static u8_t parse_options(")
    end = patched.index("/******************************************************************************", start)
    result = run_harness("dhcp", DHCP_PREFIX + patched[start:end] + DHCP_SUFFIX)
    if result.returncode != 0:
        raise RuntimeError(f"The patched DHCP parser failed its boundary cases:\n{result.stderr}")
    print("DHCP parser: 20 malformed/valid boundary cases passed under ASan/UBSan")


def check_restart_order(original: str, patched: str) -> None:
    def restart(text: str) -> subprocess.CompletedProcess:
        return run_harness("restart", RESTART_PREFIX + text[text.index("void IRAM_ATTR esp_restart_noos(void)"):] + RESTART_SUFFIX)

    before, after = restart(original), restart(patched)
    if before.returncode != 1:
        raise RuntimeError(f"The restart harness no longer sees the fault in the original source:\n{before.stdout}{before.stderr}")
    if after.returncode != 0:
        raise RuntimeError(f"The patched restart is still out of order:\n{after.stdout}{after.stderr}")
    print("Restart: from either core, the other core stands still before the flash caches go off")


def check_crash_watchdog(original: str, patched: str) -> None:
    pairs = zip(original.splitlines(), patched.splitlines(), strict=True)
    changed = [(old.strip(), new.strip()) for old, new in pairs if old != new]
    expected = [(security.CRASH_WATCHDOG, security.CRASH_WATCHDOG.replace("RESET_SYSTEM", "RESET_RTC"))]
    if changed != expected:
        raise RuntimeError(f"The crash handler changed in other places than its watchdog: {changed}")
    print("Crash handler: only the action of its watchdog changed")


def check_form_boundary(original: str, patched: str) -> None:
    if patched.replace(security.BOUNDARY_RULE, "").replace(security.CHECK_BOUNDARY, "") != original:
        raise RuntimeError("The web server's parser changed in other places than its boundary check")
    request = patched.index(security.PARSE_REQUEST)
    if not request < patched.index(security.CHECK_BOUNDARY) < patched.index("if (!_parseForm(client, boundaryStr,"):
        raise RuntimeError("The boundary is not checked before the form is read")
    print("Web server: only the boundary check was added, in front of the reading of the form")


CHECKS = {
    security.DHCP_OPTIONS: check_dhcp_parser,
    security.RESTART_ORDER: check_restart_order,
    security.CRASH_HANDLER: check_crash_watchdog,
    security.FORM_BOUNDARY: check_form_boundary,
}


def regression(frameworks: dict[security.Sdk, Path]) -> None:
    if set(CHECKS) != set(security.BACKPORTS):
        raise RuntimeError("Every backport needs a regression check")
    for backport, check in CHECKS.items():
        source = frameworks[backport.sdk] / backport.source
        original = source.read_bytes()
        check(original.decode(), backport.patched(original).decode())
        if source.read_bytes() != original:
            raise RuntimeError(f"Global SDK source {backport.source} changed during regression verification")
    print("Pinned global SDK unchanged")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--regression", action="store_true")
    parser.add_argument("--framework-dir", type=Path, help="ESP-IDF")
    parser.add_argument("--arduino-dir", type=Path, help="Arduino core")
    args, rest = parser.parse_known_args()
    if args.regression:
        regression({security.ESP_IDF: selected_framework(security.ESP_IDF, args.framework_dir),
                    security.ARDUINO: selected_framework(security.ARDUINO, args.arduino_dir)})
    else:
        unittest.main(argv=[__file__, *rest])
