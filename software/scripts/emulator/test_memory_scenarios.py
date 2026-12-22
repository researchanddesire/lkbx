"""Tests of the memory marks of a run and of the scenarios that leave them.

    python3 -m unittest discover -s software/scripts/emulator -p 'test_*.py'
"""
import glob
import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "gdbside"))

import runfile   # noqa: E402
import scenario  # noqa: E402

MARK = runfile.MEMORY_MARK


def packed(ram, marks):
    """A run that reached the home menu, with `ram` samples and a memory mark at each of `marks`."""
    events = [{"t": 1900, "msg": "hello"}, {"t": 9700, "msg": "menu"}] + [{"t": t, "msg": MARK} for t in marks]
    return {"events": events, "ram": ram, "heap": [], "health": [], "psram": [], "tasks": [], "failures": [],
            "end": 200000}


def summary_of(d, expect=None):
    sc = {"id": "lock-cycles", "name": "Lock cycles", "expect": dict(expect or {}, milestones=["hello", "menu"])}
    return runfile.summarize(d, {"tasks_recorded": True, "boots": 1}, {"finished": True}, sc)


def flat(t0, t1, free):
    return [[t, free] for t in range(t0, t1, 250)]


class Marks(unittest.TestCase):
    def test_a_mark_is_the_median_of_the_two_seconds_before_it(self):
        ram = flat(0, 50000, 90000)
        ram[-3][1] = 70000                       # one dip in the window does not move the mark
        marks = runfile.memory_marks(packed(ram, [50000]))
        self.assertEqual(marks, [[50000, 90000]])

    def test_a_run_without_marks_has_no_drift(self):
        s = summary_of(packed(flat(0, 50000, 90000), []))
        self.assertNotIn("ram_free_marks", s)
        self.assertNotIn("ram_free_drift", s)
        self.assertEqual(s["verdict"], "pass")

    def test_one_mark_is_not_a_drift(self):
        s = summary_of(packed(flat(0, 50000, 90000), [40000]))
        self.assertEqual(s["ram_free_marks"], [[40000, 90000]])
        self.assertNotIn("ram_free_drift", s)

    def test_memory_that_comes_back_is_no_drift(self):
        ram = flat(0, 50000, 90000) + flat(50000, 90000, 60000) + flat(90000, 130000, 90000)
        s = summary_of(packed(ram, [48000, 128000]), {"ram_free_drift_at_most": 512})
        self.assertEqual(s["ram_free_drift"], 0)
        self.assertEqual(s["verdict"], "pass")

    def test_a_leak_between_the_marks_fails_the_scenario(self):
        ram = flat(0, 50000, 90000) + flat(50000, 90000, 88080) + flat(90000, 130000, 86160)
        s = summary_of(packed(ram, [48000, 88000, 128000]), {"ram_free_drift_at_most": 512})
        self.assertEqual(s["ram_free_drift"], 3840)          # two 1,920-byte canvases
        self.assertEqual(s["verdict"], "fail")
        self.assertTrue(any("ram_free_drift is 3840" in note for note in s["notes"]))

    def test_memory_gained_is_a_negative_drift(self):
        ram = flat(0, 50000, 90000) + flat(50000, 90000, 91000)
        s = summary_of(packed(ram, [48000, 88000]), {"ram_free_drift_at_most": 512})
        self.assertEqual(s["ram_free_drift"], -1000)
        self.assertEqual(s["verdict"], "pass")

    def test_a_drift_expected_without_marks_is_noted_not_passed_silently(self):
        s = summary_of(packed(flat(0, 50000, 90000), []), {"ram_free_drift_at_most": 512})
        self.assertTrue(any("ram_free_drift was not recorded" in note for note in s["notes"]))

    def test_the_comparison_shows_the_drift(self):
        table = runfile.compare_markdown(
            {"summary": {"ram_free_drift": 3840}, "source": {"sha": "a" * 40}, "scenario": {"name": "Lock cycles"}},
            {"summary": {"ram_free_drift": 0}, "source": {"sha": "b" * 40}, "scenario": {"name": "Lock cycles"}})
        self.assertIn("| Free internal RAM lost between memory marks (B) | 3,840 | 0 | -3,840 |", table)


class Scenarios(unittest.TestCase):
    def scenarios(self):
        files = sorted(glob.glob(os.path.join(HERE, "scenarios", "*.scenario.json")))
        self.assertTrue(files)
        for path in files:
            with open(path, encoding="utf-8") as f:
                yield os.path.basename(path), json.load(f)

    def marks(self, sc):
        return [act for step in sc["steps"] for act in step.get("do", []) if act.get("label") == MARK]

    def test_every_scenario_is_one_the_engine_plays(self):
        for name, sc in self.scenarios():
            with self.subTest(name):
                scenario.validate(sc)
                self.assertEqual(name, sc["id"] + ".scenario.json")

    def test_a_scenario_that_expects_a_drift_leaves_two_marks_at_least(self):
        for name, sc in self.scenarios():
            if "ram_free_drift_at_most" in sc.get("expect", {}):
                with self.subTest(name):
                    self.assertGreaterEqual(len(self.marks(sc)), 2)

    def test_a_mark_is_only_a_label(self):
        """A mark that also pressed or turned something would measure the action, not the page."""
        for name, sc in self.scenarios():
            for act in self.marks(sc):
                with self.subTest(name):
                    self.assertEqual(set(act), {"at", "label"})

    def test_the_memory_scenarios_mark_the_same_page_every_round(self):
        for wanted in ("lock-cycles", "page-visits"):
            sc = next(sc for _, sc in self.scenarios() if sc["id"] == wanted)
            with self.subTest(wanted):
                steps = [step for step in sc["steps"] if any(a.get("label") == MARK for a in step.get("do", []))]
                self.assertGreaterEqual(len(steps), 3)
                self.assertEqual({step["after"] for step in steps}, {"menu"})
                self.assertIn("ram_free_drift_at_most", sc["expect"])


if __name__ == "__main__":
    unittest.main()
