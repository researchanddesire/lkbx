"""An update at the start of the box: the dashboard's answer, for a box that
has no network here. Pure Python (no gdb import), so it is unit-tested on the
host with a fake memory (test_offer.py).

The world answers `checkDatabaseForUpdate` in the firmware's place: it writes
the decision that a verified offer leaves behind and reports that an update is
due. What follows is the firmware's own: the Updating page, the hand-over to
the install task, the note of the attempt, what the box stops for an install,
and the guard that keeps a release that failed from being tried at every start.
The download is not played: there is nothing to download from.
"""
import struct

NONE = "none"                 # no update is due
NOT_BEGUN = "not begun"       # one is due, and the box cannot begin it
FAILS = "fails"               # one is due and begins, and its download fails
KINDS = (NONE, NOT_BEGUN, FAILS)

# firmware::Decision, as far as the box reads it before a download.
TEXTS = {"releaseId": "emulated-1", "assignedTrack": "staging",
         "targetVersion": "999.0.0", "nextHopVersion": "999.0.0"}
FLAGS = ("shouldUpdate", "updateAvailable")
FIELDS = (*FLAGS, *TEXTS)

# A std::string of the toolchain: where its text is, how long it is, and room
# for a text this short in the string itself.
LENGTH, TEXT, SHORT = 4, 8, 15


def set_text(read, write, address, text):
    """Put a short text into a std::string that has not taken heap memory."""
    data = text.encode("ascii")
    if len(data) > SHORT:
        raise ValueError(f"{text!r} is longer than a std::string holds in itself")
    if struct.unpack("<I", read(address, 4))[0] != address + TEXT:
        raise ValueError("the std::string has its text on the heap")
    write(address + TEXT, data + b"\0")
    write(address + LENGTH, struct.pack("<I", len(data)))


def make(read, write, valid, decision, offsets):
    """The decision at `decision` (`offsets`: field -> byte offset) becomes an
    offer that is due, and `valid` says that it has been checked."""
    for name, text in TEXTS.items():
        set_text(read, write, decision + offsets[name], text)
    for name in FLAGS:
        write(decision + offsets[name], b"\1")
    write(valid, b"\1")
