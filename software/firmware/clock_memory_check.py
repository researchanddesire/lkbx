Import("env")

# The box's clock runs on through a restart because ESP-IDF 4.4 keeps it in two
# variables in RTC memory that nothing initialises. The linker decides where
# they stand, and the first start after an update reads them from where the new
# version has them. So they have to stand where every version for customers has
# had them so far: anywhere else, that start runs on a random date, and a timer
# of the box can open early or stay closed (rad-app#4211).
import shutil
import subprocess
import sys
from pathlib import Path

CLOCK = {"s_rtc_last_ticks": 0x50000000, "s_esp_rtc_time_us": 0x50000008}


def moved(symbols):
    """The clock's variables that are not in their place, by the output of nm."""
    found = {}
    for line in symbols.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[2] in CLOCK:
            found[fields[2]] = int(fields[0], 16)
    return [name for name, address in CLOCK.items() if found.get(name) != address]


def check(target, source, env):
    path = env["ENV"].get("PATH")
    nm = env.subst("$CC").replace("-gcc", "-nm")
    symbols = subprocess.run([shutil.which(nm, path=path) or nm, str(target[0])],
                             check=True, capture_output=True, text=True).stdout
    names = moved(symbols)
    if names:
        # Or the next build takes it for the image of the source put right.
        Path(str(target[0])).unlink()
        sys.stderr.write(
            "The clock would be lost in an update: %s moved in RTC memory. "
            "Something else asks for room in front of it (RTC_NOINIT_ATTR, "
            "RTC_DATA_ATTR). Give it a place at the end of that memory, as "
            "src/utils/trustedClock.cpp does, or RTC_SLOW_ATTR.\n"
            % " and ".join(names)
        )
        return 1
    print("The clock stands in RTC memory where every version keeps it")
    return 0


env.AddPostAction("$BUILD_DIR/${PROGNAME}.elf", check)
