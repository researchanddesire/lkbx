"""What the box's panel shows, as pictures for the run file. No gdb import: test_screen.py tests it
on the host.

Every page draws in a picture in PSRAM, and `BufferedDisplay::send` gives the panel what changed
(software/firmware/src/services/bufferedDisplay.h). The firmware keeps a copy of what the panel then
shows, `FrameBuffer::sentPicture`. The world reads that copy each time `send` returns, so the
firmware stays as it is and QEMU needs no model of the panel.
"""
import base64
import struct
import zlib

WIDTH, HEIGHT = 320, 240
BYTES = WIDTH * HEIGHT * 2        # RGB565, low byte first
FRAME_MIN_MS = 100                # at most one kept picture per 100 ms


def png(pixels, w=WIDTH, h=HEIGHT):
    """A PNG of `w` x `h` RGB565 pixels: with a palette when there are at most 256 colours (a page
    has a few dozen), else 8 bit RGB."""
    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    def rgb(c):
        r, g, b = c >> 11, (c >> 5) & 0x3F, c & 0x1F
        return bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    values = struct.unpack(f"<{w * h}H", pixels)
    colours = sorted(set(values))
    if len(colours) <= 256:
        cell = {c: bytes((i,)) for i, c in enumerate(colours)}
        kind, palette = 3, chunk(b"PLTE", b"".join(rgb(c) for c in colours))
    else:
        cell = {c: rgb(c) for c in colours}
        kind, palette = 2, b""
    rows = b"".join(b"\0" + b"".join(cell[c] for c in values[y * w:(y + 1) * w]) for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, kind, 0, 0, 0)) + palette
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


class Screen:
    """Which pictures are kept: whole ones only, at most one per FRAME_MIN_MS, and the newest one
    of a quick series as soon as its time has come.

    read() returns the panel's picture as bytes, or None while the firmware has none.
    emit(t, text) records one, as base64 text.
    """

    def __init__(self, read, emit):
        self.read = read
        self.emit = emit
        self.sending = False      # between the start and the end of BufferedDisplay::send
        self.due = False          # the panel shows something that was not read yet
        self.last = None
        self.last_t = -FRAME_MIN_MS

    def begin(self):
        self.sending = True

    def end(self, now, changed):
        self.sending = False
        self.due = self.due or changed
        self.flush(now)

    def flush(self, now, last=False):
        """Keep the picture that is due. `last`: the run ends, so its time does not matter."""
        if not self.due or self.sending or (now - self.last_t < FRAME_MIN_MS and not last):
            return
        self.due = False
        picture = self.read()
        if picture is None or picture == self.last:
            return
        self.last, self.last_t = picture, now
        self.emit(now, base64.b64encode(png(picture)).decode())
