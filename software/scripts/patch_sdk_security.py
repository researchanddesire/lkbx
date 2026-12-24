#!/usr/bin/env python3
"""Apply the reviewed security backports to ignored copies of the pinned SDK's sources.

- DHCP server (ESP-IDF 4.4.7): bounds checks for the options of a request.
- Setup page's web server (Arduino core 2.0.17): a bound on the multipart boundary.

ESP-IDF 4.4 and Arduino core 2 get no more fixes, so each one arrives here. A source that
differs from the reviewed one stops the build: a new SDK needs a new look at both.
"""

from __future__ import annotations

import hashlib
import os
from pathlib import Path
import re
import tempfile

SOURCE_RELATIVE = Path("components/lwip/apps/dhcpserver/dhcpserver.c")
SOURCE_SHA256 = "a7ff751cf191de080f60bf592de26a3b8768785c774e4ce9bd1b824b4cb7c8c4"
UPSTREAM_FIX = "https://github.com/espressif/esp-idf/commit/2da2db43fd7e0bcff9e7b95f54f388296bb6f911"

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


def patch_source(original: bytes) -> bytes:
    if hashlib.sha256(original).hexdigest() != SOURCE_SHA256:
        raise RuntimeError("ESP-IDF DHCP source differs from reviewed 4.4.7; review the security backport before building")
    text = original.decode("utf-8")
    function = text.index("static u8_t parse_options(")
    start = text.index("    while (optptr < end) {", function)
    end = text.index("    switch (type) {", start)
    text = text[:start] + OPTIONS_LOOP + text[end:]
    text = text.replace("    bool is_dhcp_parse_end = false;\n", "", 1)
    text = text.replace("    u8_t *end = optptr + len;", "    if (len < 0) {\n        return DHCPS_STATE_IDLE;\n    }\n    u8_t *end = optptr + len;", 1)
    return text.encode("utf-8")


# The check of a posted form that the setup page's web server got in
# arduino-esp32 3.3.8: a multipart boundary has 1 to 70 characters (RFC 2046).
PARSER_RELATIVE = Path("libraries/WebServer/src/Parsing.cpp")
PARSER_SHA256 = "122de5397729899ac8600d545f7ed4b8a02298351a4f1b0fa5c7fa73f87a14d0"
PARSER_UPSTREAM = "https://github.com/espressif/arduino-esp32/releases/tag/3.3.8"

BOUNDARY_CHECK = "webserver_multipart_boundary_valid"
_PARSE_REQUEST = "bool WebServer::_parseRequest(WiFiClient& client) {"
_BOUNDARY = """          boundaryStr.replace("\\"","");
          isForm = true;"""

# noinline and extern "C" keep the check a section of its own, which verify_link_map looks for.
BOUNDARY_RULE = """// Multipart boundaries must be 1 to 70 characters (RFC 2046), the limit that
// arduino-esp32 3.3.8 enforces.
extern "C" __attribute__((noinline)) bool %s(size_t length)
{
  return length >= 1 && length <= 70;
}

""" % BOUNDARY_CHECK

_CHECKED_BOUNDARY = _BOUNDARY.replace("          isForm = true;", """\
          if (!%s(boundaryStr.length())) {
            log_e("Multipart boundary length %%u is outside 1-70", boundaryStr.length());
            return false;
          }
          isForm = true;""" % BOUNDARY_CHECK)


def patch_parser(original: bytes) -> bytes:
    if hashlib.sha256(original).hexdigest() != PARSER_SHA256:
        raise RuntimeError("Arduino WebServer parser differs from reviewed 2.0.17; review the security backport before building")
    return bound_multipart_boundary(original.decode("utf-8")).encode("utf-8")


def bound_multipart_boundary(source: str) -> str:
    for anchor in (_PARSE_REQUEST, _BOUNDARY):
        if source.count(anchor) != 1:
            raise RuntimeError("Arduino WebServer parser differs from reviewed 2.0.17; review the security backport before building")
    return source.replace(_PARSE_REQUEST, BOUNDARY_RULE + _PARSE_REQUEST).replace(_BOUNDARY, _CHECKED_BOUNDARY)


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


def prepare_source(project: Path, framework: Path) -> tuple[Path, Path]:
    original = (framework / SOURCE_RELATIVE).resolve()
    return original, write_copy(project / ".dev/sdk-security/esp-idf-4.4.7/dhcpserver.c",
                                patch_source(original.read_bytes()))


def prepare_parser(project: Path, framework: Path) -> tuple[Path, Path]:
    original = (framework / PARSER_RELATIVE).resolve()
    return original, write_copy(project / ".dev/sdk-security/arduino-2.0.17/WebServer/Parsing.cpp",
                                patch_parser(original.read_bytes()))


def write_copy(destination: Path, patched: bytes) -> Path:
    destination.parent.mkdir(parents=True, exist_ok=True)
    if not destination.exists() or destination.read_bytes() != patched:
        descriptor, temporary = tempfile.mkstemp(prefix=".copy-", dir=destination.parent)
        try:
            with os.fdopen(descriptor, "wb") as stream:
                stream.write(patched)
            os.replace(temporary, destination)
        finally:
            if os.path.exists(temporary):
                os.unlink(temporary)
    return destination.resolve()


def linker_map(env) -> Path:
    # ESP-IDF names the map after its CMake project, in the link flags.
    for flag in map(str, env.Flatten(env.get("LINKFLAGS", []))):
        for prefix in ("-Wl,--Map=", "-Wl,-Map="):
            if flag.startswith(prefix):
                return Path(env.subst(flag[len(prefix):].strip('"')))
    raise RuntimeError("The link writes no map to check the security backports in")


def install(env) -> None:
    project = Path(env.subst("$PROJECT_DIR"))
    package = env.PioPlatform().get_package_dir
    copies = dict([prepare_source(project, Path(package("framework-espidf"))),
                   prepare_parser(project, Path(package("framework-arduinoespressif32")))])
    # ESP-IDF components bypass PlatformIO's AddBuildMiddleware. Its SCons
    # object emitters also cover those components and preserve compile groups.
    # The web server is compiled twice, as a library and in the Arduino
    # component: both get the checked copy, so it does not matter which is linked.
    builder = env["BUILDERS"]["StaticObject"]

    def compile_copies(previous):
        def emitter(target, source, env):
            target, source = previous(target, source, env)
            copy = copies.get(Path(source[0].srcnode().get_abspath()).resolve()) if len(source) == 1 else None
            if copy is not None:
                source = [env.File(str(copy))]
                print(f"Security backport: compiling the checked copy of {copy.name}")
            return target, source
        return emitter

    for suffix in (".c", ".cpp"):
        builder.add_emitter(suffix, compile_copies(builder.emitter[suffix]))
    env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", lambda source, target, env: verify_link_map(linker_map(env)))
