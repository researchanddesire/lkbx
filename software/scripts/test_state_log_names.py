#!/usr/bin/env python3
"""The state machine's log takes the names of its types from flash.

Boost.SML's get_type_name copies each name into internal RAM and keeps it
there, in every build and at every log level. src/utils/typeName.h reads the
same names where the compiler has put them.
"""
import re
import unittest
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parents[1] / "firmware"


def copied_names(sources):
    return [name for name, text in sources
            if re.search(r"\bget_type_name\s*<", re.sub(r"//[^\n]*", "", text))]


class StateLogNameTests(unittest.TestCase):
    def test_no_source_copies_a_name_into_ram(self):
        sources = [(path.relative_to(FIRMWARE).as_posix(), path.read_text(encoding="utf-8"))
                   for root in ("src", "lib") for path in sorted((FIRMWARE / root).rglob("*"))
                   if path.suffix in {".h", ".hpp", ".cpp", ".inc"} and path.is_file()]
        self.assertGreater(len(sources), 100)
        self.assertEqual([], copied_names(sources))

    def test_a_copy_is_found(self):
        self.assertEqual(["a.h"], copied_names([
            ("a.h", "log(sml::aux::get_type_name<T>());"),
            ("b.h", "// get_type_name<T>() copies\nlog(typeName<T>());")]))


if __name__ == "__main__":
    unittest.main()
