"""The build knows every source file that needs a lot of compiler memory."""
import importlib.util
from pathlib import Path
import re
import unittest


FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"
spec = importlib.util.spec_from_file_location("heavy_sources", FIRMWARE / "heavy_sources.py")
heavy_sources = importlib.util.module_from_spec(spec)
spec.loader.exec_module(heavy_sources)
SOURCES = FIRMWARE / "src"
STATE_MACHINE = SOURCES / "state/LKBX.h"
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.DOTALL)
SENDS_AN_EVENT = re.compile(r"(?:->|\.)\s*process_event\s*\(")
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.MULTILINE)


def code(path):
    return COMMENT.sub("", path.read_text(encoding="utf-8"))


def with_headers(path, known):
    """The file and every header of this project it includes, directly or not.

    LKBX.h is left out: it defines the state machine and sends nothing.
    """
    known.add(path)
    for name in INCLUDE.findall(code(path)):
        for candidate in (path.parent / name, SOURCES / name):
            candidate = candidate.resolve()
            if candidate.is_file() and candidate != STATE_MACHINE and candidate not in known:
                with_headers(candidate, known)
    return known


class HeavySourceTests(unittest.TestCase):
    def test_every_file_that_sends_an_event_is_listed(self):
        sending = set()
        for source in SOURCES.rglob("*.cpp"):
            if any(SENDS_AN_EVENT.search(code(path)) for path in with_headers(source.resolve(), set())):
                sending.add(source.relative_to(FIRMWARE).as_posix())
        self.assertEqual(sending, set(heavy_sources.HEAVY_SOURCES))

    def test_only_a_few_compile_side_by_side(self):
        groups = {}

        class Environment:
            def SideEffect(self, marker, target):
                groups.setdefault(marker, []).append(target)

        heavy_sources.install(Environment())
        self.assertEqual(len(groups), heavy_sources.AT_ONCE)
        objects = [target for targets in groups.values() for target in targets]
        self.assertEqual(sorted(objects), sorted(f"$BUILD_DIR/{source}.o" for source in heavy_sources.HEAVY_SOURCES))


if __name__ == "__main__":
    unittest.main()
