"""The dial's counter, kept the way the rotary encoder library keeps it.

AiEsp32RotaryEncoder counts quarter steps in its pin interrupt and holds the
counter between the ends the page has set, or takes it round. The emulator has
no pins to turn, so it writes the counter itself and has to do the same: a dial
that ran on past its end would need as many steps back before the page moved
again. The library's acceleration is left out.
"""


def _whole(count, steps):
    """Division as in C, towards zero."""
    return count // steps if count >= 0 else -(-count // steps)


def turned(position, counts, steps, low, high, circle):
    """The counter after `counts` more quarter steps (readEncoder_ISR, version 1.7.0).

    `low` and `high` are the library's own limits, in quarter steps.
    """
    for _ in range(abs(counts)):
        position += 1 if counts > 0 else -1
        if _whole(position, steps) > _whole(high, steps):
            position = low - (high + steps - position) if circle else high
        elif _whole(position, steps) < _whole(low, steps):
            position = high + (low + steps + high) if circle else low
    return position
