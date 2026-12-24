#!/usr/bin/env python3
"""Pure backport tests; --regression also checks the installed SDK's sources, the DHCP parser with sanitizers."""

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
        with self.assertRaisesRegex(RuntimeError, "differs from reviewed"):
            security.patch_source(b"unreviewed SDK source")

    def test_prepare_source_is_local_and_idempotent(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            framework = root / "global-framework"
            source = framework / security.SOURCE_RELATIVE
            source.parent.mkdir(parents=True)
            source.write_bytes(b"original")
            with patch.object(security, "patch_source", return_value=b"patched"):
                original, destination = security.prepare_source(root / "project", framework)
                timestamp = destination.stat().st_mtime_ns
                self.assertEqual(source.resolve(), original)
                self.assertEqual(destination.read_bytes(), b"patched")
                self.assertTrue(destination.is_relative_to((root / "project/.dev").resolve()))
                security.prepare_source(root / "project", framework)
                self.assertEqual(destination.stat().st_mtime_ns, timestamp)
            self.assertEqual(source.read_bytes(), b"original")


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

    def test_unreviewed_parser_is_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "differs from reviewed"):
            security.patch_parser(PARSER.encode())
        for changed in (PARSER.replace("boundaryStr.replace(", "boundaryStr.remove("),
                        PARSER.replace("WiFiClient& client", "NetworkClient &client"), PARSER + PARSER):
            with self.assertRaisesRegex(RuntimeError, "differs from reviewed"):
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


class Node:
    def __init__(self, path):
        self.path = str(path)

    def srcnode(self):
        return self

    def get_abspath(self):
        return self.path


class Environment(dict):
    """The few things install() asks SCons and PlatformIO for."""

    def __init__(self, root):
        self.root, self.post_actions = root, []
        self.emitters = {suffix: (lambda target, source, env: (target, source)) for suffix in (".c", ".cpp", ".S")}
        super().__init__(BUILDERS={"StaticObject": self}, LINKFLAGS=["-O2", ["-Wl,--Map=$BUILD_DIR/lkbx.map"]])

    emitter = property(lambda self: self.emitters)

    def add_emitter(self, suffix, emitter):
        self.emitters[suffix] = emitter

    def subst(self, text):
        return text.replace("$PROJECT_DIR", str(self.root / "project")).replace("$BUILD_DIR", str(self.root / "build"))

    def PioPlatform(self):
        return self

    def get_package_dir(self, name):
        return str(self.root / name)

    def File(self, path):
        return Node(path)

    def Flatten(self, values):
        return [item for value in values for item in (value if isinstance(value, list) else [value])]

    def AddPostAction(self, target, action):
        self.post_actions.append((target, action))


class InstallTests(unittest.TestCase):
    def test_every_compile_of_a_patched_source_takes_its_copy(self):
        with tempfile.TemporaryDirectory() as temporary:
            env = Environment(Path(temporary).resolve())
            dhcp = env.root / "framework-espidf" / security.SOURCE_RELATIVE
            parser = env.root / "framework-arduinoespressif32" / security.PARSER_RELATIVE
            for source in (dhcp, parser):
                source.parent.mkdir(parents=True)
                source.write_bytes(b"original")
            with patch.object(security, "patch_source", return_value=b"checked dhcp"), \
                    patch.object(security, "patch_parser", return_value=b"checked parser"), patch("builtins.print"):
                security.install(env)

                def compiled(path):
                    return Path(env.emitters[path.suffix]("object", [Node(path)], env)[1][0].path).read_bytes()

                self.assertEqual(compiled(dhcp), b"checked dhcp")
                self.assertEqual(compiled(parser), b"checked parser")
                other = parser.with_name("WebServer.cpp")
                other.write_bytes(b"as it was")
                self.assertEqual(compiled(other), b"as it was")
            self.assertEqual(security.linker_map(env), env.root / "build/lkbx.map")
            (target, action), = env.post_actions
            self.assertEqual(target, "$BUILD_DIR/${PROGNAME}.elf")
            (env.root / "build").mkdir()
            security.linker_map(env).write_text(link_map(sections(PARSE_REQUEST)))
            with self.assertRaisesRegex(RuntimeError, "without the multipart boundary check"):
                action([], [], env)


HARNESS_PREFIX = r"""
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

HARNESS_SUFFIX = r"""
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


def selected_arduino() -> Path:
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", str(Path.home() / ".platformio")))
    for candidate in sorted((core / "packages").glob("framework-arduinoespressif32*")):
        if (candidate / security.PARSER_RELATIVE).is_file():
            return candidate
    raise RuntimeError("Install the pinned firmware SDK by compiling a firmware profile first")


def selected_framework(explicit: Path | None) -> Path:
    if explicit:
        return explicit
    core = Path(os.environ.get("PLATFORMIO_CORE_DIR", str(Path.home() / ".platformio")))
    for candidate in sorted((core / "packages").glob("framework-espidf*")):
        source = candidate / security.SOURCE_RELATIVE
        if source.is_file() and hashlib.sha256(source.read_bytes()).hexdigest() == security.SOURCE_SHA256:
            return candidate
    raise RuntimeError("Install the pinned firmware SDK by compiling a firmware profile first, or pass --framework-dir")


def regression(framework: Path) -> None:
    source = framework / security.SOURCE_RELATIVE
    original = source.read_bytes()
    before = hashlib.sha256(original).hexdigest()
    transformed = security.patch_source(original).decode()
    start = transformed.index("static u8_t parse_options(")
    end = transformed.index("/******************************************************************************", start)
    parser_source = transformed[start:end]
    compiler = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc")
    if not compiler:
        raise RuntimeError("A C compiler with address/undefined sanitizers is required")
    with tempfile.TemporaryDirectory(prefix="lkbx-dhcp-regression-") as temporary:
        folder = Path(temporary)
        harness = folder / "parser.c"
        harness.write_text(HARNESS_PREFIX + parser_source + HARNESS_SUFFIX)
        executable = folder / "parser-test"
        subprocess.run([compiler, "-std=c11", "-g", "-O1", "-Wall", "-Wextra", "-Werror",
                        "-fsanitize=address,undefined", "-fno-omit-frame-pointer", str(harness), "-o", str(executable)], check=True)
        environment = os.environ.copy()
        environment["ASAN_OPTIONS"] = "halt_on_error=1"
        environment["UBSAN_OPTIONS"] = "halt_on_error=1:print_stacktrace=1"
        subprocess.run([str(executable)], env=environment, check=True, timeout=15)
    if before != security.SOURCE_SHA256 or hashlib.sha256(source.read_bytes()).hexdigest() != before:
        raise RuntimeError("Global SDK source changed during regression verification")
    print("DHCP parser: 20 malformed/valid boundary cases passed under ASan/UBSan; pinned global SDK unchanged")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--regression", action="store_true")
    parser.add_argument("--framework-dir", type=Path)
    args, rest = parser.parse_known_args()
    if args.regression:
        regression(selected_framework(args.framework_dir))
        security.patch_parser((selected_arduino() / security.PARSER_RELATIVE).read_bytes())
        print("WebServer parser: the installed source is the reviewed one and takes the boundary check")
    else:
        unittest.main(argv=[__file__, *rest])
