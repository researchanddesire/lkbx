# State walk

Unfinished. The state walk is to play the Lockbox's real state machine on a
computer, go through every situation it can reach (page, stored settings,
paddle, tasks under way) and check a list of rules in each of them: the paddle
opens and closes only for a reason, no page is a dead end, and the page, the
stored lock and the paddle agree wherever the box rests.

What is here:

- `standins.h`: what the firmware meets on the box, for a computer. It takes
  the place of the outside libraries and of the few project headers that only
  drive a chip, by defining their include guards. Everything else is compiled
  from `software/firmware/src` as it is; nothing is copied or changed.
- `walk.cpp`: the list of firmware sources that are compiled. The stand-in
  functions, the walk and its rules are still to be written.

No test runs these files yet. They are outside the firmware directory, so a
change needs no build and no hardware run.
