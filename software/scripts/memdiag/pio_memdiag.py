"""PlatformIO pre-script for a memory-diagnostics bench build (README.md).

    PLATFORMIO_EXTRA_SCRIPTS="pre:../scripts/memdiag/pio_memdiag.py" \
        pio run -e staging-r8 -j 2

Adds -D LKBX_MEM_DIAG and the SDK settings in sdkconfig.memdiag.defaults to
the profile being built, with an sdkconfig of its own so the profile's
ordinary one is left alone. Nothing in the repository runs this: a release
build never has it.
"""

Import("env")

import os
import re
from pathlib import Path

profile = env.subst("$PIOENV")
if not profile.startswith(("staging-", "development-")):
    raise RuntimeError("Memory diagnostics are for staging and development profiles only")
if os.environ.get("CI"):
    raise RuntimeError("Memory diagnostics are a bench build; CI never builds them")

overlay = Path(env.subst("$PROJECT_DIR")).parent / "scripts/memdiag/sdkconfig.memdiag.defaults"
board = env.BoardConfig()
arguments = board.get("build.cmake_extra_args", "")
match = re.search(r'-DSDKCONFIG_DEFAULTS="?([^"\s]*)"?', arguments)
defaults = match.group(1) if match else "sdkconfig.defaults"
merged = f'-DSDKCONFIG_DEFAULTS="{defaults};{overlay.as_posix()}"'
arguments = arguments.replace(match.group(0), merged) if match else f"{arguments} {merged}".strip()
board.update("build.cmake_extra_args", arguments)
board.update("build.esp-idf.sdkconfig_path", f".pio/sdkconfig.{profile}-memdiag")
env.Append(CPPDEFINES=["LKBX_MEM_DIAG"])
print(f"Memory diagnostics build: {profile} with {overlay.name}")
