"""A small physical world around the Lockbox firmware under QEMU, kept in GDB.

Nothing in the firmware image changes. Breakpoints stand in for hardware that
QEMU's ESP32-S3 machine does not model (it has no GPIO inputs, I2C, LEDC or
general-purpose SPI):

- GPIO inputs (`__digitalRead`): Enter and Back buttons, the USB detect pin,
  the two hall sensors that see the backplate and the three TMR sensors that
  see the paddle. Levels come from the model below.
- Motor (`Motor::lock`, `Motor::unlock`, `Motor::clear`, which set the two half-bridge pins): drives a paddle
  that travels between an open and a locked stop. The TMR sensors follow the
  paddle (2 of 3 low is "locked" for the firmware). Which way it goes depends on
  the firmware's settings and on the box: its board and its motor (wiring.py).
- INA219 (I2C): bus voltage and motor current from the model: a quiescent
  level, more while the paddle moves, and stall current while the motor
  pushes the paddle against a stop (the firmware switches the motor off on
  that rise).
- Rotary encoder: its counter (`rotaryEncoder.encoder0Pos`) is written
  directly, and held between the ends of the page as the library holds it
  (dial.py); the pin interrupt never fires.
- Backlight (`ledcWrite`): recorded, nothing else.
- Wi-Fi setup page: no radio, so no phone can load it. `wifi_save` calls what
  the page's save handler calls (`setupJoin::save`), and a router answers each
  login that follows: it lets the station in or refuses the password. The
  setup network's loop, its decisions (WifiJoin.h) and the driver's storage
  run as on the device.
- USB serial (`HWCDC::write`): a staging build sends every log line there once
  its rig observer has started (`radHilStart`), and QEMU has no USB serial/JTAG
  port to show them. What the firmware writes is copied to usb.jsonl, each
  piece with the size serial.log had at that moment, so the two can be put
  back in order. The firmware's own write goes on as on a box with no cable.
- Screen: the ST7789 is on SPI2, which QEMU does not model. The firmware keeps a
  copy of the picture it gave the panel; it is read when `BufferedDisplay::send`
  returns (screen.py).

Everything observed goes to world.jsonl in the output directory, one JSON
object per line with `k` (kind) and `t` (FreeRTOS tick, ms):

  p  paddle        {x: 0..1 (1 is locked), drive: -1 open, 0 off, 1 lock, ma: motor current}
  g  sensors       {tmr: [0|1]*3, hall: [0|1]*2}     1 is "magnet seen" (pin low)
  i  input         {input: "enter"|"back"|"encoder"|"backplate"|"usb"|"wifi_save", v}
  l  backlight     {duty: 0..255}
  f  screen        {b: base64 of a PNG, 320x240}     what the panel shows, when it changed
  r  free RAM      {free, low: internal 8-bit heaps; psram, psram_low}   4 Hz
  n  encoder       {pos: counts turned since the start}
  b  button        {v: 0 or 1}     the Enter button (the viewer's button track)
  e  event         {msg, ...}     milestones, scenario labels, world events
  c  chapter       {name}         a named point for the viewer's chapter bar
  v  speed         {wall: s, speed: firmware ms per wall second}   1 per wall s
"""
import json
import os
import struct
import time

import gdb

import offer
import screen
from stubs import EarlyReturn, SetOnEntry, _func_range, find_returns
import wiring
from dial import turned

# Pins (software/firmware/src/constants/Pins.h). The right button and the
# motor's first pin depend on the board: wiring.py. Unless a scenario says
# otherwise the box has a board from v1.1 on and a motor that turns the usual
# way, which is what first-boot calibration then finds.
PIN_BACK, PIN_POWER_SWITCH, PIN_USB = 0, 8, 4
PIN_HALL = (6, 15)
PIN_TMR = (17, 18, 21)

PADDLE_TRAVEL_MS = 350.0      # stop to stop with the motor on
TMR_THRESHOLDS = (0.80, 0.85, 0.90)    # the paddle position at which each TMR sensor sees the magnet
QUIESCENT_MA = 9.0
MOVING_MA = 32.0              # added while the paddle travels
STALL_MA = 190.0              # added while the motor pushes against a stop (the firmware's limit is 50)
BUS_VOLTS = 4.95              # on USB power
ENCODER_COUNTS_PER_DETENT = 4
USB_WRITE_MAX = 4096          # bytes kept of one write to the USB serial port
WL_CONNECTED = 3              # wl_status_t
NO_HANDSHAKE = 15             # wifi_err_reason_t: how the driver reports a refused password
LOGIN_MS = 2500               # what the router takes for its answer

REPLACED = {"__digitalRead", "ledcWrite", "Adafruit_INA219::getCurrent_mA",
            "Adafruit_INA219::getBusVoltage_V", "Adafruit_INA219::getPower_mW"}
MALLOC_CAP_8BIT, MALLOC_CAP_SPIRAM, MALLOC_CAP_INTERNAL = 0x4, 0x400, 0x800
WL_CONNECTED = 3


def addr_of(expr):
    return int(gdb.parse_and_eval(f"(long)&{expr}")) & 0xFFFFFFFF


def entry_of(spec):
    """Start address of a function, also a C++ member or a static one."""
    try:
        return addr_of(spec)
    except gdb.error:
        return _func_range(spec)[0]


def reg(name):
    return int(gdb.parse_and_eval(f"${name}")) & 0xFFFFFFFF


def float_bits(value):
    return struct.unpack("<I", struct.pack("<f", value))[0]


def field_offset(type_name, field, default):
    """Byte offset of a struct member, read from the ELF's debug info."""
    try:
        t = gdb.lookup_type(type_name).strip_typedefs()
        return t[field].bitpos // 8
    except (gdb.error, KeyError):
        return default


HOOKS = []


class Hook(gdb.Breakpoint):
    """Run fn at an address; fn may return an early-return value."""

    def __init__(self, addr, fn, ret_addr=None, name=None):
        self.fn = fn
        self.ret_addr = ret_addr
        self.name = name or getattr(fn, "__name__", "hook")
        self.hits = 0
        HOOKS.append(self)
        super().__init__(f"*{addr:#x}", internal=True)

    def stop(self):
        self.hits += 1
        try:
            result = self.fn()
        except Exception as e:  # keep the target running
            print(f"[world] hook error at {self.location}: {e!r}", flush=True)
            result = None
        if self.ret_addr is not None and result is not None:
            if result is not True:
                gdb.execute(f"set $a2 = {int(result)}")
            gdb.execute(f"set $pc = {self.ret_addr:#x}")
        return W.ended


class World:
    def __init__(self, out_dir, script, end_tick, wall_s=0, sink=None, options=None):
        options = options or {}
        self.options = options or {}
        self.image_hashes = 0
        self.inf = gdb.selected_inferior()
        self.tick_addr = addr_of("'tasks.c'::xTickCount")
        self.out = open(f"{out_dir}/world.jsonl", "w")
        self.uart_log = f"{out_dir}/serial.log"
        self.usb_out = open(f"{out_dir}/usb.jsonl", "w")
        self.usb_writes = 0
        self.script = script
        self.sink = sink              # live mode: every record also goes here
        self.end_tick = end_tick
        self.wall_start = time.time()
        self.wall_deadline = self.wall_start + wall_s if wall_s else None
        self.ended = False
        self.outcome = None           # why the run ended
        self.last_now = 0
        self.restarts = 0
        self.restart_bt = []
        self.expect_restart = bool(options.get("expect_restart"))
        # paddle and motor
        self.wiring = wiring.Wiring(options.get("board", "v1.1"), options.get("motor", "usual"))
        start = options.get("paddle", "open")          # or its position, 0 to 1, as another run left it
        self.paddle = {"open": 0.0, "locked": 1.0}[start] if isinstance(start, str) else float(start)
        self.stuck = False            # the paddle does not move, whatever the motor does
        self.pins = {}                # output pin -> level, as the firmware last wrote it
        self.drive = 0
        self.paddle_t = 0             # when the paddle was last advanced
        self.stalled = False
        self.last_paddle = None
        self.last_paddle_t = -1e9
        self.last_sensors = None
        self.moves = []               # [t, "lock"|"unlock"|"off"]
        self.backlight = None
        self.update = options.get("update", offer.NONE)
        self.update_at = None         # where the firmware keeps the dashboard's decision
        self.update_task = None       # the code of the start's own check, from and to
        # inputs
        self.button = 0               # Enter
        self.back = 0
        self.backplate = 1 if options.get("backplate", True) else 0
        self.passing = False          # the backplate is off, and its magnets are at the paddle's sensors
        self.usb = 1 if options.get("usb", True) else 0
        self.enc_total = 0
        self.enc_addr = None
        self.enc_ends = None          # where the library keeps its steps, low and high end, going round
        try:
            self.enc_addr = addr_of("rotaryEncoder.encoder0Pos")
            self.enc_ends = [addr_of(f"rotaryEncoder.{name}") for name in
                             ("encoderSteps", "_minEncoderValue", "_maxEncoderValue", "_circleValues")]
        except gdb.error as e:
            print(f"[world] no encoder counter: {e}", flush=True)
        self.rng = 12345
        # the setup page's phone and router
        self.save_pending = None      # the phone has pressed Save; does the router let the box in?
        self.joins = None             # the same while the box tries that network
        self.saved = False            # a network was saved in this run
        self.login_at = None          # when the firmware last asked for a login
        self.save_addr = None         # setupJoin::save, in a build that has it
        # memory
        self.heaps = []
        self.psram_heaps = []
        self.heaps_at = -1e9
        self.last_ram_t = -1e9
        # speed
        self.speed_wall = self.wall_start
        self.speed_tick = 0
        self.screen = None            # screen.Screen, when the firmware keeps the panel's picture
        self.screen_ptr = None        # where it keeps the address of that picture
        self.manage_fns = []          # extra periodic work (the recorders)

    # -- plumbing ---------------------------------------------------------
    def tick(self):
        return struct.unpack("<I", bytes(self.inf.read_memory(self.tick_addr, 4)))[0]

    def rd(self, addr, n):
        return bytes(self.inf.read_memory(addr, n))

    def wr(self, addr, data):
        self.inf.write_memory(addr, data)

    def emit(self, kind, t, **kw):
        kw["k"] = kind
        kw["t"] = t
        self.out.write(json.dumps(kw, separators=(",", ":")) + "\n")
        if self.sink is not None:
            self.sink(kw)

    def event(self, msg, **kw):
        t = self.tick()
        print(f"[world] {t / 1000:8.3f}s {msg}", flush=True)
        self.emit("e", t, msg=msg, **kw)

    def chapter(self, name):
        self.emit("c", self.tick(), name=name)

    def end(self, outcome):
        if not self.ended:
            self.ended = True
            self.outcome = outcome

    def noise(self, span):
        self.rng = (self.rng * 1103515245 + 12345) & 0x7FFFFFFF
        return (self.rng >> 8) % (2 * span + 1) - span

    # -- inputs (a scenario or a live client calls these) --------------------
    def turn_encoder(self, delta):
        if self.enc_ends is None:
            return
        pos, steps, low, high = (struct.unpack("<i", self.rd(addr, 4))[0]
                                 for addr in (self.enc_addr, *self.enc_ends[:3]))
        circle = self.rd(self.enc_ends[3], 1)[0] != 0
        self.wr(self.enc_addr, struct.pack("<i", turned(pos, int(delta), steps, low, high, circle)))
        self.enc_total += int(delta)
        now = self.tick()
        self.emit("n", now, pos=self.enc_total)
        self.emit("i", now, input="encoder", v=int(delta))

    def set_button(self, level, which="enter"):
        level = 1 if level else 0
        now = self.tick()
        if which == "back":
            self.back = level
        else:
            self.button = level
            self.emit("b", now, v=level)
        self.emit("i", now, input=which, v=level)

    def arm_button(self, on):
        """Kept for the scenario engine: the GPIO hook is always armed here,
        because the firmware reads its sensors through it all the time."""

    def set_backplate(self, on, passing=False):
        self.backplate = 1 if on else 0
        self.passing = bool(passing)
        self.emit("i", self.tick(), input="backplate", v=self.backplate)

    def set_stuck(self, on):
        self.advance_paddle(self.tick())
        self.stuck = bool(on)

    def set_usb(self, on):
        self.usb = 1 if on else 0
        self.emit("i", self.tick(), input="usb", v=self.usb)

    def wifi_save(self, joins):
        """A phone saves a network on the setup page. The page's task takes it in its next pass."""
        self.save_pending = bool(joins)
        self.emit("i", self.tick(), input="wifi_save", v=1 if joins else 0)

    def on_setup_pass(self):
        """The first instruction of setupJoin::service(), with the caller's registers still in
        place: call setupJoin::save(name, password) instead. Its `true` returns to that caller
        as Step::CHANGED, which is what the next pass would say."""
        if self.save_pending is None:
            return None
        self.joins, self.save_pending, self.login_at = self.save_pending, None, None
        self.saved = True
        # Nothing but WiFiManager's own save handler uses these two Strings, and the firmware
        # answers in its place. A short text lies in the String itself.
        for register, field, text in (("a10", "_ssid", b"Home"),
                                      ("a11", "_pass", b"right-password" if self.joins else b"wrong-password")):
            address = addr_of(f"wm.{field}")
            self.wr(address, text + b"\0")
            gdb.execute(f"set ${register} = {address:#x}")
        gdb.execute(f"set $pc = {self.save_addr:#x}")
        return None

    def on_wifi_connect(self):
        if self.joins is None:
            if self.saved:            # not the one of every start
                self.script.milestone(self, "own wifi login")
            return None               # the driver refuses it by itself: it was never started
        self.login_at = self.tick()
        return 0

    def on_wifi_disconnect(self):
        if self.joins is None:
            return None
        self.login_at = None
        return 0

    def router(self, now):
        """The answer to a login on the setup page, and what the firmware makes of it."""
        if self.login_at is not None and now - self.login_at >= LOGIN_MS:
            self.login_at = None
            if self.joins:
                # WiFi.status() reads this event group, or the variable before the first event.
                group = struct.unpack("<I", self.rd(addr_of("_sta_status_group"), 4))[0]
                self.wr(group or addr_of("_sta_status"), struct.pack("<I", WL_CONNECTED))
                self.joins = None
                self.script.milestone(self, "wifi joined")
            else:
                self.wr(addr_of("'setupJoin::(anonymous namespace)::lostReason'"), bytes([NO_HANDSHAKE]))
        elif self.joins is False:
            join = "'setupJoin::(anonymous namespace)::join'"
            step, outcome = (self.rd(addr_of(f"{join}.{field}"), 1)[0] for field in ("step_", "outcome_"))
            if step == 0 and outcome != 0:
                self.joins = None
                self.script.milestone(self, "wifi refused")

    def menu_option(self):
        """The encoder's position, which is the selected row on a menu page."""
        if self.enc_addr is None:
            return None
        return struct.unpack("<i", self.rd(self.enc_addr, 4))[0] // ENCODER_COUNTS_PER_DETENT

    # -- paddle and motor ----------------------------------------------------
    def advance_paddle(self, now):
        dt = now - self.paddle_t
        self.paddle_t = now
        if self.drive == 0:
            self.stalled = False
            return
        if dt > 0 and not self.stuck:
            self.paddle = min(max(self.paddle + self.drive * dt / PADDLE_TRAVEL_MS, 0.0), 1.0)
        at_stop = self.paddle >= 1.0 if self.drive > 0 else self.paddle <= 0.0
        if at_stop and not self.stalled:
            self.event("paddle reached its stop", stop="locked" if self.drive > 0 else "open")
        elif self.stuck and not self.stalled:
            self.event("paddle is stuck", paddle=round(self.paddle, 2))
        self.stalled = at_stop or self.stuck

    def tmr(self):
        """What the three sensors at the paddle see: the paddle, or the
        magnets of a backplate that is being pulled off past the first two."""
        return [1 if self.paddle >= th or (self.passing and i < 2) else 0
                for i, th in enumerate(TMR_THRESHOLDS)]

    def current_ma(self, now):
        self.advance_paddle(now)
        ma = QUIESCENT_MA + self.noise(10) / 10.0
        if self.drive:
            ma += STALL_MA if self.stalled else MOVING_MA
        return ma

    def set_drive(self, drive):
        now = self.tick()
        self.advance_paddle(now)
        if drive != self.drive:
            self.drive = drive
            self.stalled = False
            name = {1: "lock", -1: "unlock", 0: "off"}[drive]
            self.moves.append([now, name])
            self.event({1: "motor driven towards locked", -1: "motor driven towards open", 0: "motor off"}[drive],
                       paddle=round(self.paddle, 2))
            self.record_paddle(now, force=True)

    def motor_inverted(self):
        try:
            return bool(gdb.parse_and_eval("((Motor *)$a2)->isInverted"))
        except gdb.error:
            return False

    def firmware_pin(self, name):
        """The pin the firmware has a thing on, e.g. Pins::MOTOR::A, or None when this build does not say.
        The name is quoted, because a stop in __digitalRead is one in a C file: GDB then reads
        expressions as C, where Pins::MOTOR::A is no name."""
        try:
            return int(gdb.parse_and_eval(f"'{name}'"))
        except gdb.error:
            return None

    # Motor::lock, Motor::unlock and Motor::clear are the only places that write the motor pins
    # after boot. They are hooked instead of the pins: QEMU's GPIO does not keep output levels,
    # and a hook on `__digitalWrite` stops tens of thousands of times per page (the display
    # driver toggles its chip select through it). wiring.py says what the levels they set do on
    # this box.
    def move_motor(self, locking):
        first_pin = self.firmware_pin("Pins::MOTOR::A")
        drive = self.wiring.drive(locking, self.motor_inverted(),
                                  self.wiring.motor_first if first_pin is None else first_pin)
        if drive == 0:
            self.event("the motor gets no current: its first pin is not where the firmware has it",
                       asked="lock" if locking else "unlock")
        self.set_drive(drive)

    def on_motor_lock(self):
        self.move_motor(True)

    def on_motor_unlock(self):
        self.move_motor(False)

    def on_motor_clear(self):
        self.set_drive(0)

    def on_ledc_write(self):
        duty = reg("a3")
        if duty != self.backlight:
            self.backlight = duty
            self.emit("l", self.tick(), duty=duty)
        return True

    def on_current(self):
        return float_bits(self.current_ma(self.tick()))

    def on_bus_voltage(self):
        return float_bits(BUS_VOLTS + self.noise(3) / 100.0)

    def on_image_hash(self):
        """bootloader_sha256_flash_contents(offset, len, digest) for the running app image:
        answer with the digest the emulator computed from the same bytes."""
        app = self.options.get("app")
        if not app or reg("a2") != app["offset"] or reg("a3") != app["len"]:
            return None                       # another region: let the firmware hash it
        out = reg("a4")
        gdb.selected_inferior().write_memory(out, bytes.fromhex(app["sha256"]))
        self.image_hashes += 1
        return 0

    def on_wifi_status(self):
        """WiFi.status(): the start looks for a network before it asks for an update."""
        caller = reg("a0") & 0x3FFFFFFF | 0x40000000        # the top bits hold the window increment
        return WL_CONNECTED if self.update_task[0] <= caller < self.update_task[1] else None

    def on_update_check(self):
        """checkDatabaseForUpdate(): the dashboard's answer, a release that is due."""
        offer.make(self.rd, self.wr, *self.update_at)
        self.event("update offered")
        return 1

    def on_update_begin(self):
        """prepareSoftwareUpdate(): the note of the attempt, without which the box installs nothing."""
        return 0 if self.update == offer.NOT_BEGUN else None

    def on_update_install(self):
        """updateSoftware(): the download, after the box has stopped everything else for it."""
        self.event("the download fails")
        return 0

    def panel_picture(self):
        address = struct.unpack("<I", self.rd(self.screen_ptr, 4))[0]
        return self.rd(address, screen.BYTES) if address else None

    def on_send(self):
        self.screen.begin()

    def on_sent(self):
        """The return of BufferedDisplay::send: whether anything reached the panel."""
        self.screen.end(self.tick(), bool(reg("a2") & 0xFF))

    def on_power(self):
        return float_bits(BUS_VOLTS * self.current_ma(self.tick()))

    def on_usb_write(self):
        """HWCDC::write(buffer, size): keep what the firmware sends to its USB serial port."""
        size = min(reg("a4"), USB_WRITE_MAX)
        if not size:
            return None
        data = self.rd(reg("a3"), size)
        try:
            at = os.path.getsize(self.uart_log)
        except OSError:
            at = 0
        self.usb_out.write(json.dumps({"at": at, "d": data.decode("latin-1")}) + "\n")
        self.usb_writes += 1
        if self.usb_writes % 20 == 0:
            self.usb_out.flush()
        return None

    def on_digital_read(self):
        pin = reg("a2") & 0xFF
        now = self.manage()

        if pin == self.wiring.enter:
            return 0 if self.button else 1
        if pin == self.wiring.motor_first and pin == self.firmware_pin("Pins::Buttons::buttonEnter"):
            return 1        # the button is not here: the pin's pull-up reads as one that nobody presses
        if pin == PIN_BACK:
            return 0 if self.back else 1
        if pin in PIN_TMR:
            self.advance_paddle(now)
            return 0 if self.tmr()[PIN_TMR.index(pin)] else 1
        if pin in PIN_HALL:
            return 0 if self.backplate else 1
        if pin == PIN_USB:
            return self.usb
        if pin == PIN_POWER_SWITCH:
            return 1
        return 0

    # -- the periodic work, driven by the firmware's own GPIO reads ----------
    def manage(self):
        now = self.tick()
        if now == self.last_now:
            return now
        if now + 1000 < self.last_now:
            # The tick went back: the firmware restarted without esp_restart (a reset).
            self.note_restart("the tick counter went back")
            return now
        self.last_now = now
        self.advance_paddle(now)
        self.record_paddle(now)
        self.sample(now)
        for fn in self.manage_fns:
            fn(now)
        if self.screen is not None:
            self.screen.flush(now)
        self.router(now)
        self.script.step(self, now)
        if self.end_tick and now >= self.end_tick:
            self.end("firmware time limit")
        wall = time.time()
        if self.wall_deadline and wall > self.wall_deadline:
            self.end("wall time limit")
        if wall - self.speed_wall >= 1.0:
            self.emit("v", now, wall=round(wall - self.wall_start, 1),
                      speed=round((now - self.speed_tick) / (wall - self.speed_wall)))
            self.speed_wall, self.speed_tick = wall, now
        return now

    def note_restart(self, why, bt=None):
        self.restarts += 1
        self.restart_bt = bt or []
        self.emit("e", self.last_now, msg="firmware restarted", why=why, by=(bt or [])[:6])
        print(f"[world] firmware restarted at {self.last_now} ms ({why})", flush=True)
        self.script.milestone(self, "restart")
        self.end("firmware restarted")

    def on_restart(self):
        bt = []
        try:
            f = gdb.newest_frame().older()
            while f is not None and len(bt) < 8:
                bt.append(f.name() or hex(f.pc()))
                f = f.older()
        except gdb.error:
            pass
        try:
            self.last_now = self.tick()
        except gdb.error:
            pass
        self.note_restart("esp_restart", bt)
        return None

    # -- recording -----------------------------------------------------------
    def record_paddle(self, now, force=False):
        moving = self.drive != 0
        state = (round(self.paddle, 3), self.drive, self.stalled)
        due = now - self.last_paddle_t >= (20 if moving else 1000)
        if force or (due and (state != self.last_paddle or now - self.last_paddle_t >= 5000)):
            ma = QUIESCENT_MA + ((STALL_MA if self.stalled else MOVING_MA) if self.drive else 0)
            self.emit("p", now, x=state[0], drive=self.drive, ma=round(ma, 1))
            self.last_paddle, self.last_paddle_t = state, now
        sensors = (tuple(self.tmr()), (self.backplate, self.backplate))
        if sensors != self.last_sensors:
            self.last_sensors = sensors
            self.emit("g", now, tmr=list(sensors[0]), hall=list(sensors[1]))

    def sample(self, now):
        if now - self.last_ram_t >= 250:
            self.last_ram_t = now
            self.sample_ram(now)

    def sample_ram(self, now):
        if now - self.heaps_at > 5000:
            self.heaps_at = now
            heaps, psram = [], []
            node = gdb.parse_and_eval("registered_heaps")["slh_first"]
            while int(node) != 0:
                h = node.dereference()
                caps = [int(h["caps"][i]) for i in range(3)]
                u = caps[0] | caps[1] | caps[2]
                if int(h["heap"]) != 0:
                    if u & MALLOC_CAP_INTERNAL and u & MALLOC_CAP_8BIT:
                        heaps.append(int(h["heap"]))
                    elif u & MALLOC_CAP_SPIRAM:
                        psram.append(int(h["heap"]))
                node = h["next"]["sle_next"]
            self.heaps, self.psram_heaps = heaps, psram
        info_t = gdb.lookup_type("struct multi_heap_info").pointer()

        def total(handles):
            free = low = 0
            for handle in handles:
                # struct multi_heap_info: lock, free_bytes, minimum_free_bytes, ...
                info = gdb.Value(handle).cast(info_t)
                free += int(info["free_bytes"])
                low += int(info["minimum_free_bytes"])
            return free, low

        # `low` is the heaps' own low-water mark (what heap_caps_get_minimum_free_size returns):
        # a dip between two samples is in it, which the 4 Hz `free` values can miss.
        free, low = total(self.heaps)
        rec = {"free": free, "low": low}
        if self.psram_heaps:
            rec["psram"], rec["psram_low"] = total(self.psram_heaps)
        self.emit("r", now, **rec)


W = None


def install(out_dir, script, end_tick, stub_specs, wall_s=0, sink=None, options=None):
    """stub_specs: the plain early-return stubs, [(function, return value or None)].

    Returns the world, the stubs and the milestone labels that could not be
    placed (their function is not in this build).
    """
    global W
    W = World(out_dir, script, end_tick, wall_s, sink, options)
    # Code patches would be cheaper than breakpoints, but QEMU ignores debugger
    # writes to flash-mapped code, so constant stubs stay breakpoints.
    stubs = []
    for spec, value in stub_specs:
        if spec in REPLACED:
            continue
        try:
            stubs.append(SetOnEntry(spec, value["set"]) if isinstance(value, dict)
                         else EarlyReturn(spec, value))
        except gdb.error as e:
            print(f"[world] no stub for {spec}: {e}", flush=True)

    def returning(spec, fn):
        start, rets = find_returns(spec)
        return Hook(start + 3, fn, ret_addr=rets[-1], name=spec)

    returning("__digitalRead", W.on_digital_read)
    for spec, fn in (("Motor::lock", W.on_motor_lock), ("Motor::unlock", W.on_motor_unlock),
                     ("Motor::clear", W.on_motor_clear)):
        Hook(entry_of(spec) + 3, fn, name=spec)
    returning("ledcWrite", W.on_ledc_write)
    try:
        returning("bootloader_sha256_flash_contents", W.on_image_hash)
    except gdb.error as e:
        print(f"[world] no image hash hook: {e}", flush=True)
    returning("Adafruit_INA219::getCurrent_mA", W.on_current)
    returning("Adafruit_INA219::getBusVoltage_V", W.on_bus_voltage)
    returning("Adafruit_INA219::getPower_mW", W.on_power)
    Hook(addr_of("esp_restart") + 3, W.on_restart, name="esp_restart")       # noreturn: it has no retw
    try:
        Hook(entry_of("HWCDC::write(unsigned char const*, unsigned int)") + 3, W.on_usb_write, name="HWCDC::write")
    except (gdb.error, AttributeError) as e:      # a build that logs to the UART only
        print(f"[world] no USB serial hook: {e}", flush=True)
    try:
        W.screen_ptr = addr_of("display.frame_.sent_")
        start, rets = find_returns("BufferedDisplay::send")
        W.screen = screen.Screen(W.panel_picture, lambda t, text: W.emit("f", t, b=text))
        Hook(start + 3, W.on_send, name="BufferedDisplay::send")
        for ret in rets:
            Hook(ret, W.on_sent, name="BufferedDisplay::send returns")
    except (gdb.error, AttributeError) as e:      # a build from before the picture in PSRAM
        W.screen = None
        print(f"[world] no screen: {e}", flush=True)
    if W.update != offer.NONE:
        W.update_at = (addr_of("'(anonymous namespace)::pendingFirmwareDecisionValid'"),
                       addr_of("'(anonymous namespace)::pendingFirmwareDecision'"),
                       {name: gdb.lookup_type("firmware::Decision").strip_typedefs()[name].bitpos // 8
                        for name in offer.FIELDS})
        W.update_task = _func_range("LKBX::checkForUpdatesTask")
        returning("WiFiSTAClass::status", W.on_wifi_status)
        returning("checkDatabaseForUpdate", W.on_update_check)
        returning("prepareSoftwareUpdate", W.on_update_begin)
        returning("updateSoftware", W.on_update_install)
    try:
        W.save_addr = entry_of("setupJoin::save")
        Hook(entry_of("setupJoin::service"), W.on_setup_pass, name="setupJoin::service")
        returning("esp_wifi_connect", W.on_wifi_connect)
        returning("esp_wifi_disconnect", W.on_wifi_disconnect)
    except (gdb.error, AttributeError) as e:      # a build from before setupJoin.cpp
        print(f"[world] no phone at the setup page: {e}", flush=True)
    missing = []
    for spec, label in script.milestones:
        try:
            addr = entry_of(spec)
        except (gdb.error, AttributeError):
            missing.append(label)
            continue
        Hook(addr + 3, (lambda lab: lambda: script.milestone(W, lab))(label), name=f"milestone {label}")
    return W, stubs, missing
