"""What a run starts from: the image of a box that has been set up, a new one, or what another
scenario left behind (no QEMU, no GDB).

Run: python -m unittest discover -s software/scripts/emulator -p 'test_*.py'
"""
import json
import os
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "gdbside"))

import build as builder  # noqa: E402


def read(path):
    with open(path) as f:
        return f.read()


class Starts(unittest.TestCase):
    """A session here adds its scenario's id to the image it starts from, so the image tells what was
    played, in which order. The paddle ends at 0.75 wherever it started."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.dir = folder.name
        for name, text in (("flash.bin", "new"), ("flash-primed.bin", "set up")):
            with open(os.path.join(self.dir, name), "w") as f:
                f.write(text)
        self.info = {"dir": self.dir, "flash": os.path.join(self.dir, "flash.bin"), "elf": "x.elf", "env": "staging-r8"}
        self.scenarios = {}
        self.played = []
        self.ends_early = set()
        test = self

        class Session:
            def __init__(self, tools, flash, elf, raw, scenario=None, keep_flash=None, world=None, **rest):
                self.flash, self.scenario, self.keep_flash, self.world = flash, scenario, keep_flash, world

            def start(self):
                return self

            def wait(self):
                name = self.scenario["id"]
                test.played.append((name, self.world))
                with open(self.keep_flash, "w") as f:
                    f.write(f"{read(self.flash)} > {name}")
                return {"finished": name not in test.ends_early, "paddle": 0.75}

        for owner, name, stand_in in (
                (builder.emulator, "Session", Session), (builder.emulator, "find_tools", dict),
                (builder, "prime", lambda path, log=print: os.path.join(path, "flash-primed.bin"))):
            patch = mock.patch.object(owner, name, stand_in)
            patch.start()
            self.addCleanup(patch.stop)

    def add(self, name, **keys):
        self.scenarios[name] = dict(keys, id=name)

    def load(self, name):
        return self.scenarios[name], json.dumps(self.scenarios[name])

    def start(self, name):
        flash, world = builder.start_of(self.info, self.scenarios[name], self.load, log=lambda text: None)
        return read(flash), world

    def test_a_scenario_starts_from_a_box_that_has_been_set_up_or_from_a_new_one(self):
        self.add("home")
        self.add("first", boot={"primed": False}, world={"motor": "turned"})
        self.assertEqual(self.start("home"), ("set up", {}))
        self.assertEqual(self.start("first"), ("new", {"motor": "turned"}))
        self.assertEqual(self.played, [])

    def test_a_start_can_follow_a_whole_row_of_starts_from_a_new_box(self):
        self.add("first", boot={"primed": False}, world={"motor": "turned"})
        self.add("second", boot={"after": "first"}, world={"motor": "turned", "paddle": "as left"})
        self.add("third", boot={"after": "second"}, world={"paddle": "as left", "backplate": False})
        self.assertEqual(self.start("third"), ("new > first > second", {"paddle": 0.75, "backplate": False}))
        self.assertEqual(self.played, [("first", {"motor": "turned"}), ("second", {"motor": "turned", "paddle": 0.75})])

    def test_the_paddle_stands_where_the_scenario_says_unless_it_asks_for_where_it_was(self):
        self.add("first")
        self.add("second", boot={"after": "first"}, world={"paddle": "locked"})
        self.assertEqual(self.start("second"), ("set up > first", {"paddle": "locked"}))

    def test_what_was_played_is_kept_until_one_of_the_scenarios_before_changes(self):
        self.add("first")
        self.add("second", boot={"after": "first"})
        self.add("third", boot={"after": "second"}, world={"paddle": "as left"})
        kept = self.start("third")
        self.played.clear()
        self.assertEqual(self.start("third"), kept)
        self.assertEqual(self.played, [])
        self.add("first", limits={"wall_s": 5})
        self.assertEqual(self.start("third"), kept)
        self.assertEqual([name for name, _ in self.played], ["first", "second"])

    def test_a_row_that_goes_round_in_a_circle_or_ends_early_is_refused(self):
        self.add("a", boot={"after": "b"})
        self.add("b", boot={"after": "a"})
        with self.assertRaisesRegex(builder.BuildError, "circle"):
            self.start("a")
        self.add("first")
        self.add("second", boot={"after": "first"})
        self.ends_early.add("first")
        with self.assertRaisesRegex(builder.BuildError, "first ended early"):
            self.start("second")
        self.assertEqual([f for f in os.listdir(self.dir) if f.startswith("flash-after")], [])


if __name__ == "__main__":
    unittest.main()
