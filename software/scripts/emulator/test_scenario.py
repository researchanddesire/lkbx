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

    def set_backplate(self, on, passing=False):
        self.log.append((self.now, "backplate", "passing" if passing else on))

    def set_stuck(self, on):
        self.log.append((self.now, "stuck", on))

    def set_usb(self, on):
        self.log.append((self.now, "usb", on))

    def wifi_save(self, joins):
        self.log.append((self.now, "wifi_save", joins))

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

    def test_a_scenario_that_starts_after_another_plays_the_same_box(self):
        def box(sc):
            return {key: value for key, value in sc.get("world", {}).items() if key in ("board", "motor")}

        chained = 0
        for name in sorted(os.listdir(os.path.join(HERE, "scenarios"))):
            sc = load(name[:-len(".scenario.json")])
            if "after" in sc.get("boot", {}):
                chained += 1
                self.assertEqual(box(load(sc["boot"]["after"])), box(sc), name)
        self.assertGreaterEqual(chained, 6)

    def test_a_box_that_was_calibrated_again_has_to_lock_and_open(self):
        for box, world in (("turned-motor", {"motor": "turned"}), ("old-board", {"board": "v1.0"})):
            w, p = play(load(f"{box}-first-boot"), {
                2000: "hello", 4700: "calibration", 6500: "motor calibration", 6600: "motor lock",
                9900: "motor unlock", 13000: "restart"})
            self.assertTrue(p.finished, box)

            again = load(f"{box}-calibrate")
            self.assertEqual(again["world"], dict(world, paddle="as left", expect_restart=True))
            w, p = play(again, {
                2000: "hello", 5150: "message page", 5250: "welcome", 7600: "message page", 7700: "wifi setup",
                11000: "menu", 14500: "timer page", 20300: "motor lock", 20600: "locking", 22600: "motor unlock",
                22700: "message page", 28000: "calibration", 30500: "motor calibration", 30600: "motor lock",
                33900: "motor unlock", 38000: "restart"})
            self.assertTrue(p.finished, box)
            self.assertEqual([what for _, kind, what in w.log if kind == "backplate"], [False, True])

            lock = load(f"{box}-lock")
            self.assertEqual(lock["world"], dict(world, paddle="as left"))
            w, p = play(lock, {2000: "hello", 9000: "motor lock", 9300: "locking", 11500: "locked",
                               49000: "motor unlock", 51000: "menu", 54200: "timer page"})
            self.assertTrue(p.finished, box)

        # The two boxes that lost their settings: one drives its paddle open at "lock" and shows its
        # error page, the other does not see its right button. Neither run comes to its end.
        _, p = play(load("turned-motor-lock"), {2000: "hello", 9000: "motor lock", 9300: "locking",
                                                11400: "motor unlock", 11500: "message page"})
        self.assertFalse(p.finished)
        _, p = play(load("old-board-lock"), {2000: "hello", 9000: "motor lock", 9300: "locking", 11500: "locked",
                                             49000: "motor unlock", 51000: "menu"})
        self.assertFalse(p.finished)

    def test_held_lock_restart_ends_locked_and_never_asks_for_an_open_paddle(self):
        sc = load("held-lock-restart")
        self.assertEqual(sc["world"], {"paddle": "locked", "backplate": False})
        self.assertIn("motor unlock", sc["expect"]["never"])
        w, p = play(sc, {2000: "hello", 14000: "locking", 14100: "motor lock", 18000: "locked"})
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
        _, p = play(load("failed-unlock-restart"), {2000: "hello", 9000: "menu"}, until=60000)
        self.assertFalse(p.finished)
        _, p = play(load("failed-unlock-restart"), {2000: "hello", 9000: "motor lock",
                                                    9050: "locking", 11000: "locked", 48000: "motor unlock",
                                                    50500: "menu"})
        self.assertTrue(p.finished)

    def test_a_locked_box_gets_back_to_its_lock_without_a_press(self):
        locked = {2000: "hello", 9000: "locking", 9100: "motor lock", 11000: "locked", 48000: "motor unlock",
                  50500: "menu", 53700: "timer page"}
        for name in ("held-lock-restart", "failed-unlock-restart", "next-locked-restart", "turned-motor-lock",
                     "old-board-lock"):
            sc = load(name)
            self.assertIn("wifi setup", sc["expect"]["never"], name)
            w, p = play(sc, locked)
            self.assertTrue(p.finished, name)
            self.assertEqual([t for t, kind, _ in w.log if kind == "b" and t < 48000], [], name)
        self.assertIn("welcome", load("next-locked-restart")["expect"]["never"])
        # The box before it was set up with the right button, which leaves its first setup open.
        w, p = play(load("next-locked-box"), {2000: "hello", 5000: "welcome", 7900: "wifi setup", 11700: "menu",
                                              15000: "timer page", 18300: "locking", 18400: "motor lock",
                                              20000: "locked"})
        self.assertTrue(p.finished)
        self.assertEqual({what[0] for _, kind, what in w.log if kind == "b"}, {"enter"})

    def test_opened_at_once_pulls_the_backplate_off_during_the_unlock_and_ends_at_home(self):
        w, p = play(load("opened-at-once"), {
            2000: "hello", 5250: "wifi setup", 9000: "menu", 12500: "timer page", 18200: "locking", 18250: "motor lock",
            20000: "locked", 50000: "motor unlock", 52500: "menu"})
        self.assertTrue(p.finished)
        plates = [(t, what) for t, kind, what in w.log if kind == "backplate"]
        self.assertEqual(plates, [(50700, "passing"), (54000, False)])

    def test_opened_at_once_gives_up_on_a_box_that_presses_its_paddle_closed_again(self):
        w, p = play(load("opened-at-once"), {
            2000: "hello", 5250: "wifi setup", 9000: "menu", 12500: "timer page", 18200: "locking", 18250: "motor lock",
            20000: "locked", 50000: "motor unlock", 52100: "motor lock"})
        self.assertFalse(p.finished)
        self.assertEqual(w.outcome, "gave up")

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

    def test_wifi_setup_saves_a_wrong_password_then_the_right_one(self):
        w, p = play(load("wifi-setup"), {1000: "hello", 20000: "wifi setup", 36000: "wifi refused",
                                         50000: "wifi joined"})
        self.assertEqual([(t, what) for t, kind, what in w.log if kind == "wifi_save"],
                         [(26000, False), (44000, True)])
        self.assertTrue(p.finished)

    def test_wifi_wrong_password_leaves_the_page_and_waits_for_the_boxs_own_network(self):
        page = {1000: "hello", 20000: "menu", 24500: "menu", 28500: "wifi setup", 44000: "wifi refused"}
        w, p = play(load("wifi-wrong-password"), {**page, 50500: "own wifi login"})
        self.assertEqual([(t, what) for t, kind, what in w.log if kind == "wifi_save"], [(34500, False)])
        self.assertTrue(p.finished)
        w, p = play(load("wifi-wrong-password"), page, 90000)
        self.assertFalse(p.finished)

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
            self.base(world={"motor": "sideways"}),
            self.base(world={"board": "v2"}),
            self.base(world={"padle": "locked"}),
            self.base(world={"paddle": "as left"}),                # by which run?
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
