# Lockbox event log

The box keeps its own record of when it locked, opened, took a break and was
opened with the emergency unlock. A Bluetooth client that was out of range (or
a keyholding app working without Wi-Fi) reads it to catch up on what happened
while it was away.

- `src/LockboxEventLog.h` is pure C++ (no Arduino, no NVS): the event encoding,
  the ring, the rule for what counts as an event and the JSON page. It runs on
  the host in `test/test_event_log`.
- `src/services/eventLog.cpp` binds it to the firmware: NVS namespace `events`
  through the shared preferences (under `preferencesMutex`), the clock, and the
  source of each event.
- `src/services/rad_ble.cpp` serves it as the read-only rad-ble resource
  `lockbox.events`.

## Events

| `type`        | When                                                                 |
|---------------|----------------------------------------------------------------------|
| `lock`        | The check after a movement confirmed the box closed, for a session without an end |
| `timer_lock`  | The same, for a session with an end                                  |
| `unlock`      | The box is open again and the session is over: the check after an unlock saw the paddle open, or the box reached its unlocked home page or a new offer's page with the paddle reading open |
| `emergency`   | The wearer used the emergency unlock (the 24-hour lockout starts). Written at the action, not at a check |
| `break_start` | The box opened for a break; the session goes on. Written at the break's entry, as the dashboard's `break` report is |
| `break_end`   | The check confirmed the box closed again after a break               |

Events are written at the state machine's transitions that settle the box, not
when a command arrives: `LKBX::startPreflight` (the check that follows every
motor movement), the entry of `home.idle` and `acceptLock`, the common
`locked.break` entry (`state/BreakEntryTransitions.inc`) and the emergency
unlock action. A command that is refused, a lock that never passes its check,
or a home or offer page whose paddle still reads closed, writes nothing.

An event is written only when the box moves from one phase (locked, open, on a
break) to another. The checks that repeat a state (every restart and wake of a
locked box, the dashboard's answer sending it through its locking pages again,
each return to the home page) write nothing to flash; once the log is loaded
after a boot they do not even open its namespace. The emergency unlock is
always an event. A new log (a box updated to this firmware, or an erased NVS)
takes the first phase it sees without writing an event: it does not know what
came before.

| `source`  | Who asked                                                            |
|-----------|----------------------------------------------------------------------|
| `button`  | The box's own buttons                                                |
| `ble`     | A request over the RAD BLE service                                   |
| `cloud`   | The dashboard: an MQTT sync, the HTTPS state, or its answer to the box's question |
| `timer`   | The box's own countdown or break timer                               |
| `unknown` | Nothing that asked for it was seen, for example a box that comes up open after a restart in the middle of an unlock |

The check that confirms a lock runs on the delay task seconds after the
request, so the source is noted when the box enters its locking pages and the
check takes it (`PendingSource`, 60 seconds at most).

`time` is UTC in seconds since 1970, from the box's clock when the event was
written; 0 when the clock had never been set. `clockSynced` is true when the
box trusted its clock (`isTimeSynced`). Events written before the clock was
verified keep their time as it was; order them by `seq`, not by `time`.

## Bluetooth: `lockbox.events`

Read it with `sensor.read` (or `setting.read`); like every read it needs no
control lease and changes nothing:

```json
{"v":1,"id":7,"op":"sensor.read","path":"lockbox.events","args":{"after":12,"limit":8}}
```

| Argument | Default | Meaning                                              |
|----------|---------|------------------------------------------------------|
| `after`  | 0       | Return events with a sequence number above this one  |
| `limit`  | 8       | The most events to return, 1 to 8                    |

The `result` of the response:

```json
{"log":4660,"oldest":10,"newest":41,
 "events":[[13,1764950400,"timer_lock","ble",true],[14,1764950460,"unlock","timer",true]],
 "more":true}
```

| Field    | Meaning |
|----------|---------|
| `log`    | The log's id, random when the log was made. A different id means the log started again (an NVS erase): read it from `after: 0`. |
| `oldest` | The oldest sequence number still kept (0 while the log is empty) |
| `newest` | The newest sequence number (0 while the log is empty) |
| `events` | Oldest first, each `[seq, time, type, source, clockSynced]` (also listed in the catalog entry's `row`) |
| `more`   | Newer events are left: read again with `after` set to the last `seq` returned |

A page holds at most 8 events and at most 300 bytes of JSON, so that the whole
response stays inside rad-ble's 509-byte message with the longest state names;
with the largest possible values that is four events. To catch up, a client
keeps the `log` id and the last `seq` it has, reads with `after` set to that
`seq`, and repeats while `more` is true. If `oldest` is above `after + 1`, the
events in between were overwritten while the client was away. Sequence numbers
are never reused within one log. A slot that cannot be read is left out of the
page. Errors: `invalid_value` for a malformed `after` or `limit`, `busy` when
the preferences stay busy for 250 ms. Read `lockbox.events` on its own, not
through `sensor.readMany`: two results together can pass the 509 bytes.

## Storage

NVS namespace `events`, all values u64:

- `head`: format version (1), the phase, the log id and the newest sequence
  number.
- `e00` to `e31`: event `seq` lives in slot `seq % 32`, with its time, type,
  source, the clock flag and the low 24 bits of `seq`, which tell it from the
  event the slot held a lap earlier.

32 events are kept; a new one replaces the oldest. Each event costs two NVS
entries (its slot, then the head), so flash wear is bounded by the number of
real lock, unlock, break and emergency events; nothing is written for a phase
the log already holds. A restart between the two writes loses nothing: loading
takes back a slot whose head was never written. A slot that cannot be written
leaves the log unchanged, and the next observation of the same phase records it
then. An emergency that could not be stored (the preferences busy for a second,
a failed write) is kept in RAM and written, with its own time and source,
before anything else the next time the box settles. After a restart the
firmware reads the log only when it first needs it; a Bluetooth read opens the
namespace read-only once it is loaded. A log that cannot be read is not tried
again for a minute. A new log clears any slot an older log left behind, so its
events can never appear in the new one.
