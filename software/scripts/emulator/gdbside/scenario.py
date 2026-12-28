"""Scenario engine: plays an `rad-scenario/1` file against the world, and
applies live input. Pure Python (no gdb import), so it is unit-tested on the
host with a fake world (test_scenario.py).

A scenario is a list of steps played in order. Each step waits for a
milestone (a label the world reports when the firmware reaches a function),
then runs its timed actions. See README.md for the file format.
"""

# Firmware function -> the label reported when it is entered. A function that
# a build does not have is skipped; steps that wait for its label never fire.
DEFAULT_MILESTONES = [
    ("LKBX::drawHello", "hello"),
    ("LKBX::calibrateButton", "calibration"),
    ("Motor::calibrate", "motor calibration"),
    ("LKBX::drawWelcomePage", "welcome"),
    ("requestWifiPortal", "wifi setup"),
    ("LKBX::drawMenu", "menu"),
    ("LKBX::drawTimerConfig", "timer page"),
    ("LKBX::drawLockAnimation", "locking"),
    ("LKBX::startUnlockTimer", "locked"),
    ("LKBX::drawReadyToUnlock", "ready to unlock"),
    ("LKBX::drawEmergencyMenu", "lock menu"),
    ("Motor::lock", "motor lock"),
    ("Motor::unlock", "motor unlock"),
]
# Reported by the world itself, not by a function of the firmware. After a restart there is no
# firmware left: the world has written that event already, and what is due has to run at once.
RESTART = "restart"
WORLD_MILESTONES = (RESTART, "wifi joined", "wifi refused", "own wifi login")

SCHEMA = "rad-scenario/1"
RETRY_MS = 2500
RETRIES = 4
RETRY_HELD_MS = 150
RETRY_LABEL = "button pressed again: the click before was not registered"
PRESS_GAP_MS = 150        # between the presses of a double press
ACTION_KEYS = {"at", "label", "chapter", "encoder", "encoder_ramp", "press", "times", "gap_ms", "button",
               "which", "backplate", "paddle", "usb", "wifi_save", "end", "retry_until", "retry_ms", "retries"}
BUTTONS = ("enter", "back")
STEP_KEYS = {"after", "nth", "once", "label", "chapter", "timeout_ms", "do"}
BOOT_KEYS = {"primed", "after"}
WORLD = {                 # what "world" may say, and the values each takes (world.py, wiring.py, offer.py)
    "paddle": ("open", "locked", "as left"),
    "backplate": (True, False),
    "usb": (True, False),
    "board": ("v1.1", "v1.0"),
    "motor": ("usual", "turned"),
    "update": ("none", "not begun", "fails"),
    "expect_restart": (True, False),
}


class ScenarioError(ValueError):
    pass


def validate(sc):
    """Raise ScenarioError for a file the engine would not play as written."""
    if not isinstance(sc, dict) or sc.get("schema") != SCHEMA:
        raise ScenarioError(f"schema must be {SCHEMA!r}")
    for key in ("id", "name"):
        if not isinstance(sc.get(key), str) or not sc[key]:
            raise ScenarioError(f"{key!r} must be a non-empty string")
    if not all(c.isalnum() or c in "-_" for c in sc["id"]):
        raise ScenarioError("'id' may hold letters, digits, '-' and '_' only")
    labels = {label for _, label in DEFAULT_MILESTONES} | set(WORLD_MILESTONES)
    for m in sc.get("milestones", []):
        if not isinstance(m, dict) or not isinstance(m.get("symbol"), str) or not isinstance(m.get("label"), str):
            raise ScenarioError("each milestone needs a 'symbol' and a 'label'")
        labels.add(m["label"])
    boot = sc.get("boot", {})
    if not isinstance(boot, dict) or set(boot) - BOOT_KEYS:
        raise ScenarioError(f"'boot' may hold {sorted(BOOT_KEYS)} only")
    if not isinstance(boot.get("primed", True), bool):
        raise ScenarioError("boot.primed is true or false")
    if "after" in boot:
        if not isinstance(boot["after"], str) or not boot["after"] or boot["after"] == sc["id"]:
            raise ScenarioError("boot.after names another scenario")
        if not boot.get("primed", True):
            raise ScenarioError("boot.after starts from the flash another scenario left, not from an unprimed image")
    world = sc.get("world", {})
    if not isinstance(world, dict) or set(world) - set(WORLD):
        raise ScenarioError(f"'world' may hold {sorted(WORLD)} only")
    for key, value in world.items():
        if value not in WORLD[key]:
            raise ScenarioError(f"world.{key} is one of {WORLD[key]}")
    if world.get("paddle") == "as left" and "after" not in boot:
        raise ScenarioError("world.paddle 'as left' goes with boot.after")
    never = sc.get("expect", {}).get("never", [])
    if not isinstance(never, list) or not set(never) <= labels:
        raise ScenarioError(f"expect.never lists milestones: {sorted(labels)}")
    steps = sc.get("steps", [])
    if not isinstance(steps, list):
        raise ScenarioError("'steps' must be a list")
    for i, step in enumerate(steps):
        where = f"steps[{i}]"
        if not isinstance(step, dict) or step.get("after") not in labels:
            raise ScenarioError(f"{where}: 'after' must be one of {sorted(labels)}")
        unknown = set(step) - STEP_KEYS
        if unknown:
            raise ScenarioError(f"{where}: unknown keys {sorted(unknown)}")
        for j, act in enumerate(step.get("do", [])):
            here = f"{where}.do[{j}]"
            if not isinstance(act, dict) or not isinstance(act.get("at"), (int, float)) or act["at"] < 0:
                raise ScenarioError(f"{here}: 'at' (ms after the step began) is required")
            unknown = set(act) - ACTION_KEYS
            if unknown:
                raise ScenarioError(f"{here}: unknown keys {sorted(unknown)}")
            if "encoder_ramp" in act and not {"steps", "each", "every_ms"} <= set(act["encoder_ramp"]):
                raise ScenarioError(f"{here}: encoder_ramp needs steps, each and every_ms")
            if act.get("which", "enter") not in BUTTONS:
                raise ScenarioError(f"{here}: which is 'enter' or 'back'")
            if "which" in act and "press" not in act and "button" not in act:
                raise ScenarioError(f"{here}: which goes with press or button")
            if "usb" in act and not isinstance(act["usb"], bool):
                raise ScenarioError(f"{here}: usb is true or false")
            if "backplate" in act and act["backplate"] not in (True, False, "passing"):
                raise ScenarioError(f"{here}: backplate is true, false or 'passing'")
            if "paddle" in act and act["paddle"] not in ("stuck", "free"):
                raise ScenarioError(f"{here}: paddle is 'stuck' or 'free'")
            if "wifi_save" in act and act["wifi_save"] not in ("joins", "fails"):
                raise ScenarioError(f"{here}: wifi_save is 'joins' or 'fails'")
            if "button" in act and act["button"] not in ("down", "up"):
                raise ScenarioError(f"{here}: button is 'down' or 'up'")
            if "retry_until" in act and ("press" not in act or act["retry_until"] not in labels):
                raise ScenarioError(f"{here}: retry_until goes with press and names a milestone")
            if ("times" in act or "gap_ms" in act) and "press" not in act:
                raise ScenarioError(f"{here}: times and gap_ms go with press")
            if act.get("times", 1) not in (1, 2, 3):
                raise ScenarioError(f"{here}: times is 1, 2 or 3")
    limits = sc.get("limits", {})
    for key in ("firmware_ms", "wall_s"):
        if key in limits and (not isinstance(limits[key], (int, float)) or limits[key] <= 0):
            raise ScenarioError(f"limits.{key} must be a positive number")
    return sc


def ramp(t, t0, t1, v0, v1):
    if t <= t0:
        return v0
    if t >= t1:
        return v1
    return v0 + (v1 - v0) * (t - t0) / (t1 - t0)


class Player:
    """Drives the world: scenario steps, their timed actions and live input.

    The world calls milestone() when the firmware reaches a milestone function
    and step() whenever the firmware reads a GPIO pin (the button task does every 25 ms).
    """

    def __init__(self, scenario=None, live=None):
        self.sc = scenario or {"steps": []}
        self.live = live                      # object with poll(player, world, now), or None
        self.milestones = list(DEFAULT_MILESTONES)
        for m in self.sc.get("milestones", []):
            self.milestones.append((m["symbol"], m["label"]))
        self.steps = self.sc.get("steps", [])
        self.cursor = 0                       # the step being waited for
        self.seen = 0                         # times its milestone came up since it was armed
        self.fired_at = None                  # when the last step fired
        self.timeout_ms = None                # of the last step fired
        self.actions = []                     # [due_ms, fn, label, chapter, keep]
        self.retry = None                     # {"until", "at", "left", "ms"}
        self.finished = False                 # the scenario reached an "end" action

    # -- helpers ---------------------------------------------------------------
    def phase(self):
        if self.cursor == 0:
            return "boot"
        return f"step {self.cursor}/{len(self.steps)} ({self.steps[self.cursor - 1]['after']})"

    def _add(self, due, fn, label=None, chapter=None, keep=False):
        self.actions.append([due, fn, label, chapter, keep])

    def press(self, w, at, held_ms, label=None, chapter=None, times=1, gap_ms=PRESS_GAP_MS, which="enter"):
        """Button (Enter or Back) down at `at` for held_ms, `times` in a row."""
        for i in range(times):
            down = at + i * (held_ms + gap_ms)
            self._add(down, lambda: w.set_button(1, which), label if i == 0 else None, chapter if i == 0 else None)
            self._add(down + held_ms, lambda: w.set_button(0, which), "button released", keep=True)

    def _schedule(self, w, now, act):
        at = now + act["at"]
        label, chapter = act.get("label"), act.get("chapter")
        if "press" in act:
            times, gap = int(act.get("times", 1)), act.get("gap_ms", PRESS_GAP_MS)
            which = act.get("which", "enter")
            self.press(w, at, act["press"], label, chapter, times, gap, which)
            if "retry_until" in act:
                ms = act.get("retry_ms", RETRY_MS)
                # A single click is repeated a little longer; a double press as it was written.
                self.retry = {"until": act["retry_until"], "at": at + ms, "ms": ms,
                              "left": act.get("retries", RETRIES), "times": times, "gap": gap,
                              "which": which,
                              "held": RETRY_HELD_MS if times == 1 else act["press"]}
            return
        if "encoder_ramp" in act:
            r = act["encoder_ramp"]
            self._add(at, lambda: None, label, chapter)
            for i in range(int(r["steps"])):
                self._add(at + r["every_ms"] * i, (lambda d: lambda: w.turn_encoder(d))(r["each"]))
            return
        if "encoder" in act:
            fn = (lambda d: lambda: w.turn_encoder(d))(act["encoder"])
        elif "button" in act:
            fn = (lambda v, b: lambda: w.set_button(v, b))(1 if act["button"] == "down" else 0,
                                                           act.get("which", "enter"))
        elif "backplate" in act:
            passing = act["backplate"] == "passing"
            fn = (lambda on, at_paddle: lambda: w.set_backplate(on, at_paddle))(act["backplate"] is True, passing)
        elif "paddle" in act:
            fn = (lambda v: lambda: w.set_stuck(v))(act["paddle"] == "stuck")
        elif "usb" in act:
            fn = (lambda v: lambda: w.set_usb(v))(act["usb"])
        elif "wifi_save" in act:
            fn = (lambda v: lambda: w.wifi_save(v))(act["wifi_save"] == "joins")
        elif act.get("end"):
            fn = lambda: self._finish(w)
        else:
            fn = lambda: None
        self._add(at, fn, label, chapter)

    def _finish(self, w):
        self.finished = True
        w.end("scenario finished")

    def _fire(self, w, now, step):
        """The awaited milestone arrived: start the step's actions. Releases
        and re-arming left over from the step before still happen."""
        self.actions = [a for a in self.actions if a[4]]
        self.retry = None
        self.fired_at = now
        self.timeout_ms = step.get("timeout_ms")
        self.cursor += 1
        self.seen = 0
        if step.get("label"):
            w.event(step["label"])
        if step.get("chapter"):
            w.chapter(step["chapter"])
        for act in step.get("do", []):
            self._schedule(w, now, act)
        self.actions.sort(key=lambda a: a[0])

    # -- called by the world ---------------------------------------------------
    def milestone(self, w, label):
        now = w.tick()
        if label != RESTART:
            w.event(label)
        if self.retry and label == self.retry["until"]:
            self.retry = None
        if self.cursor < len(self.steps) and self.steps[self.cursor]["after"] == label:
            self.seen += 1
            if self.seen >= self.steps[self.cursor].get("nth", 1):
                self._fire(w, now, self.steps[self.cursor])
                if label == RESTART:
                    self.step(w, now)         # what is due now is all that can run

    def step(self, w, now):
        if self.live is not None:
            self.live.poll(self, w, now)
        due = [a for a in self.actions if a[0] <= now]
        if due:
            self.actions = [a for a in self.actions if a[0] > now]
            for _, fn, label, chapter, _ in due:
                fn()
                if label:
                    w.event(label, option=w.menu_option())
                if chapter:
                    w.chapter(chapter)
        if self.retry and now >= self.retry["at"]:
            if self.retry["left"] <= 0:
                w.event(f"gave up: the click was not registered ({self.retry['until']} did not start)")
                w.end("gave up")
            else:
                self.retry["left"] -= 1
                self.retry["at"] = now + self.retry["ms"]
                self.press(w, now + 200, self.retry["held"], RETRY_LABEL, times=self.retry["times"],
                           gap_ms=self.retry["gap"], which=self.retry.get("which", "enter"))
                self.actions.sort(key=lambda a: a[0])
        if (self.timeout_ms and self.fired_at is not None and self.cursor < len(self.steps)
                and now - self.fired_at > self.timeout_ms):
            w.event(f"gave up waiting for {self.steps[self.cursor]['after']}")
            w.end("gave up")
