#!/usr/bin/env python3
"""Compile reviewed upstream fixes into the pinned SDK, from ignored project-local copies of its sources."""

from __future__ import annotations

import hashlib
import os
from pathlib import Path
import re
import tempfile
from typing import Callable, NamedTuple


class Sdk(NamedTuple):
    """One of the two parts the pinned SDK is made of."""

    name: str
    version: str
    package: str

    @property
    def folder(self) -> str:
        return f"{self.name.lower()}-{self.version}"


ESP_IDF = Sdk("ESP-IDF", "4.4.7", "framework-espidf")
ARDUINO = Sdk("Arduino", "2.0.17", "framework-arduinoespressif32")


class Backport(NamedTuple):
    """One source file of the pinned SDK and the fix it gets."""

    name: str
    source: Path
    sha256: str
    upstream: str
    apply: Callable[[str], str]
    sdk: Sdk = ESP_IDF

    def patched(self, original: bytes) -> bytes:
        if hashlib.sha256(original).hexdigest() != self.sha256:
            raise RuntimeError(f"{self.sdk.name} {self.source.name} differs from reviewed {self.sdk.version}; "
                               f"review the {self.name} backport before building")
        return self.apply(original.decode("utf-8")).encode("utf-8")


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise RuntimeError(f"Expected one {old.strip().splitlines()[0]!r} in the SDK source, found {text.count(old)}")
    return text.replace(old, new)


# Backport the upstream PAD/END and option bounds checks to ESP-IDF 4.4.7.
# Reject malformed options as an entire packet instead of retaining a message
# type parsed before a malformed option. Pointer subtraction avoids forming an
# out-of-bounds pointer while checking an attacker-controlled length.
OPTIONS_LOOP = """    while (optptr < end) {
        const u8_t option = *optptr;
        if (option == 0) { /* DHCP_OPTION_PAD */
            ++optptr;
            continue;
        }
        if (option == DHCP_OPTION_END) {
            break;
        }
        if (end - optptr < 2) {
            return DHCPS_STATE_IDLE;
        }
        const u8_t opt_len = optptr[1];
        if (opt_len > end - optptr - 2) {
            return DHCPS_STATE_IDLE;
        }
        switch (option) {
            case DHCP_OPTION_MSG_TYPE:
                if (opt_len < 1) {
                    return DHCPS_STATE_IDLE;
                }
                type = optptr[2];
                break;
            case DHCP_OPTION_REQ_IPADDR:
                if (opt_len < 4) {
                    return DHCPS_STATE_IDLE;
                }
                s.state = memcmp(&client.addr, optptr + 2, 4) == 0
                              ? DHCPS_STATE_ACK : DHCPS_STATE_NAK;
                break;
            default:
                break;
        }
        optptr += opt_len + 2;
    }

"""


def check_dhcp_options(text: str) -> str:
    function = text.index("static u8_t parse_options(")
    start = text.index("    while (optptr < end) {", function)
    end = text.index("    switch (type) {", start)
    text = text[:start] + OPTIONS_LOOP + text[end:]
    text = text.replace("    bool is_dhcp_parse_end = false;\n", "", 1)
    text = text.replace("    u8_t *end = optptr + len;", "    if (len < 0) {\n        return DHCPS_STATE_IDLE;\n    }\n    u8_t *end = optptr + len;", 1)
    return text


# A restart switched the flash caches off while the other core was still
# running. A core that needs flash at that moment crashes; its crash handler
# stalls the core that restarts, and the box stands still until a watchdog
# frees it. Stop the other core first, as upstream does.
DISABLE_CACHES = """    // Disable cache
    Cache_Disable_ICache();
    Cache_Disable_DCache();

"""
AFTER_OTHER_CORE = "    // 2nd stage bootloader reconfigures SPI flash signals.\n"


def stop_other_core_before_caches(text: str) -> str:
    text = replace_once(text, DISABLE_CACHES, "")
    return replace_once(text, AFTER_OTHER_CORE, DISABLE_CACHES + AFTER_OTHER_CORE)


# The watchdog behind the crash handler reset the digital part of the chip
# only. The other core stays stalled through such a reset, so a crash handler
# that hung left the box dead until its power was cut. Upstream resets the RTC
# domain too.
CRASH_WATCHDOG = "wdt_hal_config_stage(&rtc_wdt_ctx, WDT_STAGE0, stage_timeout_ticks, WDT_STAGE_ACTION_RESET_SYSTEM);"


def free_hung_crash_handler(text: str) -> str:
    return replace_once(text, CRASH_WATCHDOG, CRASH_WATCHDOG.replace("RESET_SYSTEM", "RESET_RTC"))


# The check of a posted form that the setup page's web server got in
# arduino-esp32 3.3.8: a multipart boundary has 1 to 70 characters (RFC 2046).
# noinline and extern "C" keep the check a section of its own, which
# verify_link_map looks for.
BOUNDARY_CHECK = "webserver_multipart_boundary_valid"
PARSE_REQUEST = "bool WebServer::_parseRequest(WiFiClient& client) {\n"
BOUNDARY_RULE = """// Multipart boundaries must be 1 to 70 characters (RFC 2046).
extern "C" __attribute__((noinline)) bool %s(size_t length)
{
  return length >= 1 && length <= 70;
}

""" % BOUNDARY_CHECK
READ_BOUNDARY = """          boundaryStr.replace("\\"","");
"""
CHECK_BOUNDARY = """          if (!%s(boundaryStr.length())) {
            log_e("Multipart boundary length %%u is outside 1-70", boundaryStr.length());
            return false;
          }
""" % BOUNDARY_CHECK


def bound_multipart_boundary(text: str) -> str:
    text = replace_once(text, PARSE_REQUEST, BOUNDARY_RULE + PARSE_REQUEST)
    return replace_once(text, READ_BOUNDARY, READ_BOUNDARY + CHECK_BOUNDARY)


DHCP_OPTIONS = Backport(
    "DHCP option parser",
    Path("components/lwip/apps/dhcpserver/dhcpserver.c"),
    "a7ff751cf191de080f60bf592de26a3b8768785c774e4ce9bd1b824b4cb7c8c4",
    "https://github.com/espressif/esp-idf/commit/2da2db43fd7e0bcff9e7b95f54f388296bb6f911",
    check_dhcp_options)
RESTART_ORDER = Backport(
    "restart order",
    Path("components/esp_system/port/soc/esp32s3/system_internal.c"),
    "93c2a7ebdb027320528de9c49246f361f367869ec1f0d8ee4430ee60dcf9bc68",
    "https://github.com/espressif/esp-idf/commit/d418cb4",
    stop_other_core_before_caches)
CRASH_HANDLER = Backport(
    "crash handler watchdog",
    Path("components/esp_system/panic.c"),
    "65d58fce51559a6f1ec72b904743420278a96956688948027d4a2a97b9707b7a",
    "https://github.com/espressif/esp-idf/commit/68277df4695f7d4dbce939c5004bb175da180747",
    free_hung_crash_handler)
FORM_BOUNDARY = Backport(
    "multipart boundary",
    Path("libraries/WebServer/src/Parsing.cpp"),
    "122de5397729899ac8600d545f7ed4b8a02298351a4f1b0fa5c7fa73f87a14d0",
    "https://github.com/espressif/arduino-esp32/releases/tag/3.3.8",
    bound_multipart_boundary,
    ARDUINO)
BACKPORTS = (DHCP_OPTIONS, RESTART_ORDER, CRASH_HANDLER, FORM_BOUNDARY)


_SECTION = re.compile(r"^[ \t]+(\.text\.\S+)(.*)$")
_PLACED = re.compile(r"\s*(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+\S.*")


def linked_sections(link_map: str) -> set[str]:
    """Names of the code sections the linker kept, from its map."""
    marker = "Linker script and memory map"
    if link_map.count(marker) != 1:
        raise RuntimeError("The link map has no unique list of kept sections")
    lines = link_map.split(marker, 1)[1].splitlines()
    kept = set()
    for index, line in enumerate(lines):
        section = _SECTION.match(line)
        if section is None:
            continue
        name, entry = section.groups()
        if not entry.strip() and index + 1 < len(lines):
            entry = lines[index + 1]            # a long name stands on a line of its own
        placed = _PLACED.fullmatch(entry)
        if placed and int(placed.group(1), 16) and int(placed.group(2), 16):
            kept.add(name)
    return kept


def verify_link_map(path: Path) -> None:
    """Stop the build when the web server's parser went into the image without the check."""
    kept = linked_sections(path.read_text(encoding="utf-8"))
    if (any(name.startswith(".text._ZN9WebServer13_parseRequest") for name in kept)
            and ".text." + BOUNDARY_CHECK not in kept):
        raise RuntimeError("WebServer is linked without the multipart boundary check")


def prepare_source(backport: Backport, project: Path, framework: Path) -> tuple[Path, Path]:
    original = (framework / backport.source).resolve()
    patched = backport.patched(original.read_bytes())
    destination = project / ".dev/sdk-security" / backport.sdk.folder / backport.source.name
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or destination.read_bytes() != patched:
        descriptor, temporary = tempfile.mkstemp(prefix=f".{backport.source.stem}-", dir=destination.parent)
        try:
            with os.fdopen(descriptor, "wb") as stream:
                stream.write(patched)
            os.replace(temporary, destination)
        finally:
            if os.path.exists(temporary):
                os.unlink(temporary)
    return original, destination.resolve()


def linker_map(env) -> Path:
    # ESP-IDF names the map after its CMake project, in the link flags.
    for flag in map(str, env.Flatten(env.get("LINKFLAGS", []))):
        for prefix in ("-Wl,--Map=", "-Wl,-Map="):
            if flag.startswith(prefix):
                return Path(env.subst(flag[len(prefix):].strip('"')))
    raise RuntimeError("The link writes no map to check the backports in")


def install(env) -> None:
    project = Path(env.subst("$PROJECT_DIR"))
    package = env.PioPlatform().get_package_dir
    replacements = dict(prepare_source(backport, project, Path(package(backport.sdk.package))) for backport in BACKPORTS)
    # ESP-IDF components bypass PlatformIO's AddBuildMiddleware. Its SCons
    # object emitters also cover those components and preserve compile groups.
    # The object keeps its name, which places the restart and crash code in
    # internal RAM (components/esp_system/linker.lf).
    # The web server is compiled twice, as a library and in the Arduino
    # component: both get the checked copy, so it does not matter which is linked.
    builder = env["BUILDERS"]["StaticObject"]

    def compile_copies(previous):
        def replace_sdk_source(target, source, env):
            target, source = previous(target, source, env)
            if len(source) == 1:
                patched = replacements.get(Path(source[0].srcnode().get_abspath()).resolve())
                if patched:
                    source = [env.File(str(patched))]
                    print(f"SDK backport: compiling project-local checked {patched.name}")
            return target, source
        return replace_sdk_source

    for suffix in sorted({backport.source.suffix for backport in BACKPORTS}):
        builder.add_emitter(suffix, compile_copies(builder.emitter[suffix]))
    env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", lambda source, target, env: verify_link_map(linker_map(env)))
