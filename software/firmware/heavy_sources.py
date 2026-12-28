"""Keep the build from compiling every memory-hungry source file at once.

A source file that sends an event to the state machine makes the compiler work
through all of its states. That takes up to 1.5 GB of memory with line numbers
only and 5 GB with full debug information, and PlatformIO starts one compiler
per processor thread.
"""

HEAVY_SOURCES = (
    "src/services/board.cpp",
    "src/services/buttons.cpp",
    "src/services/rad_ble.cpp",
    "src/services/wm.cpp",
    "src/state/LKBX.BasicPages.cpp",
    "src/state/LKBX.acceptLock.cpp",
    "src/state/LKBX.break.cpp",
    "src/state/LKBX.chaster.cpp",
    "src/state/LKBX.cpp",
    "src/state/LKBX.wifi.cpp",
)
AT_ONCE = 2


def install(env):
    """SCons never builds two files with the same side effect side by side."""
    for index, source in enumerate(HEAVY_SOURCES):
        env.SideEffect(f"$BUILD_DIR/heavy-source-{index % AT_ONCE}", f"$BUILD_DIR/{source}.o")
