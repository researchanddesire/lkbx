# Lockbox emulator runs in a container: PlatformIO, Espressif QEMU, the Xtensa GDB and the tooling.
#
#   docker build -t lkbx-emulator -f software/scripts/emulator/Dockerfile software/scripts/emulator
#   docker run --rm -v "$PWD:/repo" -v lkbx-emu-home:/home/emu/.cache/lkbx-emulator lkbx-emulator \
#       run --ref staging --scenario timer-lock --out /repo/emulator-runs
#
# The repository is mounted, not copied: the image holds no firmware source, build or credentials.
# The container writes to the mounted checkout (a Git worktree entry per built commit, and --out
# when it points there). It runs as uid 1000; on Linux, when the checkout belongs to another user,
# add `--user "$(id -u):$(id -g)"` (the home folder inside is writable for every user).
# BASE_IMAGE lets a network that needs its own CA certificate build from a base that trusts it.
ARG BASE_IMAGE=python:3.12-slim-bookworm@sha256:44cf1793efa7c7a476bb0f2cff81443f4a072c90c1cb127e2924933daa3e8c64
FROM ${BASE_IMAGE}

RUN apt-get update \
 && apt-get install -y --no-install-recommends ca-certificates curl git xz-utils libslirp0 libsdl2-2.0-0 \
      libglib2.0-0 libpixman-1-0 libgcrypt20 libatomic1 \
 && rm -rf /var/lib/apt/lists/*

COPY requirements.txt setup.sh /opt/lkbx-emulator-setup/
RUN pip install --no-cache-dir -r /opt/lkbx-emulator-setup/requirements.txt \
 && bash /opt/lkbx-emulator-setup/setup.sh /opt/lkbx-emulator-tools

RUN useradd --create-home emu \
 && mkdir -p /home/emu/.cache/lkbx-emulator /home/emu/.platformio \
 && chown -R emu:emu /home/emu \
 && chmod 1777 /home/emu /home/emu/.cache /home/emu/.cache/lkbx-emulator /home/emu/.platformio \
 && git config --system --add safe.directory '*'
USER emu
ENV HOME=/home/emu \
    LKBX_EMU_TOOLS=/opt/lkbx-emulator-tools \
    PYTHONUNBUFFERED=1
WORKDIR /repo
ENTRYPOINT ["python", "/repo/software/scripts/emulator/lkbx_emu.py"]
CMD ["doctor"]
