"""The scenario engine against a fake world (no QEMU, no GDB).

Run: python -m unittest discover -s software/scripts/emulator -p 'test_*.py'
"""
import json
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "gdbside"))

import scenario  # noqa: E402


class FakeWorld:
    def __init__(self):
        self.now = 0
        self.buttons = {"enter": 0, "back": 0}
        self.enc = 0
        self.log = []          # (t, kind, what)
        self.ended = False
        self.outcome = None

    def tick(self):
        return self.now

    def event(self, msg, **kw):
        self.log.append((self.now, "e", msg))

    def chapter(self, name):
        self.log.append((self.now, "c", name))

    def end(self, outcome):
        if not self.ended:
            self.ended, self.outcome = True, outcome

    def turn_encoder(self, delta):
        self.enc += delta

    def set_button(self, level, which="enter"):
        self.buttons[which] = level
        self.log.append((self.now, "b", (which, level)))

    def set_backplate(self, on):
        self.log.append((self.now, "backplate", on))

    def set_stuck(self, on):
        self.log.append((self.now, "stuck", on))

    def set_usb(self, on):
        self.log.append((self.now, "usb", on))

    def menu_option(self):
        return 0

    def events(self):
        return [what for _, kind, what in self.log if kind == "e"]


def load(name):
    with open(os.path.join(HERE, "scenarios", f"{name}.scenario.json"), encoding="utf-8") as f:
        return scenario.validate(json.load(f))


def play(sc, milestones, until=400000, step=25):
    """milestones: {time: label} or a function (world, player) -> label or None called every step."""
    w, p = FakeWorld(), scenario.Player(sc)
    while w.now <= until and not w.ended:
        label = milestones(w, p) if callable(milestones) else milestones.get(w.now)
        if label:
            p.milestone(w, label)
        p.step(w, w.now)
        w.now += step
    return w, p


class BuiltInScenarios(unittest.TestCase):
    def test_every_scenario_file_is_valid_and_names_known_milestones(self):
        names = sorted(f for f in os.listdir(os.path.join(HERE, "scenarios")) if f.endswith(".scenario.json"))
        self.assertGreaterEqual(set(names), {"first-boot.scenario.json", "onboarding.scenario.json",
                                             "boot-home.scenario.json", "timer-lock.scenario.json"})
        known = {label for _, label in scenario.DEFAULT_MILESTONES} | set(scenario.WORLD_MILESTONES)
        for name in names:
            sc = load(name[:-len(".scenario.json")])
            self.assertEqual(sc["id"] + ".scenario.json", name)
            own = {m["label"] for m in sc.get("milestones", [])}       # milestones the scenario adds itself
            self.assertLessEqual(set(sc.get("expect", {}).get("milestones", [])), known | own, name)

    def test_a_scenario_that_starts_after_another_names_one_that_starts_from_the_primed_image(self):
        chained = 0
        for name in sorted(os.listdir(os.path.join(HERE, "scenarios"))):
            sc = load(name[:-len(".scenario.json")])
            if "after" in sc.get("boot", {}):
                chained += 1
                self.assertEqual(load(sc["boot"]["after"]).get("boot", {}), {}, name)
        self.assertGreaterEqual(chained, 1)

    def test_held_lock_restart_ends_locked_and_never_asks_for_an_open_paddle(self):
        sc = load("held-lock-restart")
        self.assertEqual(sc["world"], {"paddle": "locked", "backplate": False})
        self.assertIn("motor unlock", sc["expect"]["never"])
        w, p = play(sc, {2000: "hello", 6000: "wifi setup", 14000: "locking", 14100: "motor lock", 18000: "locked"})
        self.assertTrue(p.finished)
        self.assertEqual(w.now - 25, 18000 + 20000)
        self.assertIn((23000, "backplate", True), w.log)

    def test_failed_unlock_sticks_the_paddle_before_the_deadline_and_ends_on_the_error_page(self):
        w, p = play(load("failed-unlock"), {
            2000: "hello", 5150: "message page", 5250: "wifi setup", 9000: "menu", 12000: "timer page",
            18000: "motor lock", 18300: "locking", 20300: "locked", 48000: "motor unlock", 50100: "locking",
            52100: "motor lock", 52150: "message page"})
        self.assertTrue(p.finished)
        self.assertIn((25300, "stuck", True), w.log)
        self.assertEqual(w.now - 25, 52150 + 5000)

    def test_a_box_that_goes_home_after_a_failed_unlock_never_finishes_the_restart_scenario(self):
        _, p = play(load("failed-unlock-restart"), {2000: "hello", 5250: "wifi setup", 9000: "menu"}, until=60000)
        self.assertFalse(p.finished)
        # What such a box does with the repeated Enter: it opens the timer page and could lock anew.
        self.assertIn("timer page", load("failed-unlock-restart")["expect"]["never"])
        _, p = play(load("failed-unlock-restart"), {2000: "hello", 5250: "wifi setup", 9000: "motor lock",
                                                    9050: "locking", 11000: "locked", 48000: "motor unlock",
                                                    50500: "menu"})
        self.assertTrue(p.finished)

    def test_first_boot_presses_enter_and_ends_at_the_restart(self):
        w, p = play(load("first-boot"), {2000: "hello", 4700: "calibration", 6500: "motor calibration",
                                         13000: "restart"})
        self.assertTrue(p.finished)
        self.assertEqual(w.outcome, "scenario finished")
        self.assertIn((6200, "b", ("enter", 1)), w.log)
        self.assertIn((6900, "b", ("enter", 0)), w.log)
        self.assertNotIn("restart", w.events())             # the world reports the restart itself

    def test_boot_home_presses_enter_on_the_wifi_page_and_waits(self):
        w, p = play(load("boot-home"), {2000: "hello", 6000: "wifi setup", 9600: "menu"})
        self.assertTrue(p.finished)
        self.assertEqual(w.now - 25, 9600 + 75000)
        self.assertEqual([b for _, kind, b in w.log if kind == "b"], [("enter", 1), ("enter", 0)])

    def test_timer_lock_turns_the_dial_and_ends_after_the_unlock(self):
        w, p = play(load("timer-lock"), {2000: "hello", 6000: "wifi setup", 9600: "menu", 13200: "timer page",
                                         19000: "locking", 19100: "motor lock", 21000: "locked",
                                         51000: "ready to unlock", 51100: "motor unlock", 54000: "menu"})
        self.assertTrue(p.finished)
        self.assertEqual(w.enc, 48 * 12)
        self.assertEqual(w.now - 25, 51100 + 8000)
        self.assertEqual(w.events().count("enter pressed: lock"), 1)

    def test_a_press_that_is_not_taken_is_repeated_then_given_up(self):
        w, p = play(load("boot-home"), {2000: "hello", 6000: "wifi setup"})
        self.assertFalse(p.finished)
        self.assertEqual(w.outcome, "gave up")
        self.assertGreater(w.events().count(scenario.RETRY_LABEL), 1)

    def test_a_retried_press_that_works_carries_on(self):
        def milestones(w, p):
            if w.now in (2000, 6000):
                return {2000: "hello", 6000: "wifi setup"}[w.now]
            if scenario.RETRY_LABEL in w.events() and "menu" not in w.events():
                return "menu"
        w, p = play(load("boot-home"), milestones)
        self.assertTrue(p.finished)

    def test_onboarding_presses_back_then_enter(self):
        w, p = play(load("onboarding"), {2000: "hello", 5000: "welcome", 7900: "wifi setup", 11700: "menu"})
        self.assertTrue(p.finished)
        self.assertEqual([b for _, kind, b in w.log if kind == "b"],
                         [("back", 1), ("back", 0), ("enter", 1), ("enter", 0)])


class Validation(unittest.TestCase):
    def base(self, **over):
        sc = {"schema": "rad-scenario/1", "id": "x", "name": "X", "steps": []}
        sc.update(over)
        return sc

    def test_rejects_what_the_engine_would_not_play(self):
        bad = [
            {"schema": "rad-scenario/0", "id": "x", "name": "X"},
            self.base(id="has space"),
            self.base(steps=[{"after": "no such milestone"}]),
            self.base(steps=[{"after": "menu", "surprise": 1}]),
            self.base(steps=[{"after": "menu", "do": [{"at": 0, "knob": 50}]}]),
            self.base(steps=[{"after": "menu", "do": [{"at": 0, "encoder_ramp": {"steps": 3}}]}]),
            self.base(steps=[{"after": "menu", "do": [{"at": 0, "paddle": "open"}]}]),
            self.base(boot={"flash": "mine.bin"}),
            self.base(boot={"primed": 0}),
            self.base(boot={"after": "x"}),                        # itself
            self.base(boot={"after": "locked-box", "primed": False}),
            self.base(expect={"never": ["no such milestone"]}),
            self.base(expect={"never": "menu"}),
        ]
        for sc in bad:
            with self.assertRaises(scenario.ScenarioError, msg=json.dumps(sc)):
                scenario.validate(sc)

    def test_a_scenario_may_add_its_own_milestone(self):
        sc = self.base(milestones=[{"symbol": "LKBX::drawSettings", "label": "settings"}],
                       steps=[{"after": "settings", "do": [{"at": 0, "end": True}]}])
        scenario.validate(sc)
        w, p = play(sc, {100: "settings"})
        self.assertTrue(p.finished)


if __name__ == "__main__":
    unittest.main()
