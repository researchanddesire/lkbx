# Build your own firmware

From a copy of this repository to your own firmware on a Lockbox. It works on a
Lockbox you bought and on one you built from the
[hardware files](https://github.com/researchanddesire/lkbx/tree/main/hardware).

You do not need this page to put the official firmware on a Lockbox you built.
The [web flasher](https://docs.researchanddesire.com/lockbox/tools/web-flasher)
does that from Chrome or Edge on a computer, without an account.

## What you need

- A computer with Windows, macOS or Linux, 8 GB of memory and 6 GB of free disk
  space.
- [Git](https://git-scm.com/downloads).
- [PlatformIO](https://platformio.org/install): either the extension for Visual
  Studio Code or the command line tool. We build with version 6.2.0.
- A USB-C cable that carries data. Some cables only charge.
- The Lockbox, open and empty. New firmware does not change whether the box is
  locked, and a locked box whose firmware does not start stays locked.

On Windows, put the source in a short folder without spaces, such as `C:\lkbx`.
If your user name has a space in it, also set the environment variable
`PLATFORMIO_CORE_DIR` to a folder such as `C:\pio`: part of the build does not
work in a folder with a space in its path.

## Build it and flash it

1. Get the source:

    ```bash
    git clone https://github.com/researchanddesire/lkbx.git
    cd lkbx/software/firmware
    ```

2. Connect the Lockbox to the computer with the USB cable.

3. Build the firmware and flash it:

    ```bash
    pio run -e community -t upload
    ```

The build finds out by itself which board is connected, R2 or R8. The first
build downloads the compiler and takes ten to fifteen minutes. Later ones take
one to three minutes.

The Lockbox restarts when it is done, and its start page says
**Community build** and the version. Your settings and the link to your account
stay as they were. A Lockbox that never ran firmware before starts with a short
calibration and then takes you through the Wi-Fi setup.

Without a Lockbox connected, name the board to check that your change compiles:
`pio run -e community-r8` or `pio run -e community-r2`. The parts list of the
current board, v1.4, has the R8 module (ESP32-S3-WROOM-1-N16R8).

## How it differs from the official firmware

| | Official firmware | Community build |
| --- | --- | --- |
| New releases | Looks for one at every start and installs it | Stays on the box until you choose **Settings > Update Device** |
| Device key | Is written into the chip once and can never be changed (eFuse) | Is never written. A key that is already there is used |
| Start page | "Version" and the number | "Community build" and the number |

Everything else is the same firmware, with the same dashboard, app and Bluetooth
functions. The differences are in one place,
[`communityBuild.h`](https://github.com/researchanddesire/lkbx/blob/main/software/firmware/src/utils/communityBuild.h),
and the build settings are in the `community` sections of
[`platformio.ini`](https://github.com/researchanddesire/lkbx/blob/main/software/firmware/platformio.ini).

## Go back to the official firmware

- On the Lockbox: choose **Settings > Update Device**. It installs the current
  official release over Wi-Fi.
- With a computer: use the
  [web flasher](https://docs.researchanddesire.com/lockbox/tools/web-flasher) and
  leave the box **Erase device** unticked.

## Do not erase the flash

`pio run -t erase` and **Erase device** in the web flasher also remove what the
Lockbox uses to sign in to your account. If it happened, press **Re-link** next
to the Lockbox under **My Devices** in the
[dashboard](https://dashboard.researchanddesire.com/app/my-devices) and restart
the Lockbox within ten minutes.

## Change something

- [Architecture](architecture.md) explains how the firmware is put together.
- The texts on the screen are in `src/constants/strings.h`, the pages and what
  leads from one to the next in `src/state/`.
- `pio test -e test` runs the unit tests on your computer, without a Lockbox.
- To try changes against a dashboard on your own computer instead of the real
  one, use the `development-r2` and `development-r8` builds and the
  [local services](https://github.com/researchanddesire/lkbx/blob/main/software/dev/README.md).
  They keep full debug information, and ten of the source files then need 5 GB
  of memory each to compile. The build compiles at most two of those at a time.

To share a change, see
[CONTRIBUTING.md](https://github.com/researchanddesire/lkbx/blob/main/CONTRIBUTING.md).

## If it does not work

| What you see | What to do |
| --- | --- |
| `no ESP32-S3 USB serial port (VID:PID 303A:1001) found` | Try another cable and another USB port. If the Lockbox still does not show up, make its chip wait for new firmware: hold the Back button while it restarts. |
| `multiple ESP32-S3 USB serial ports found` | Disconnect the other board, or add `--upload-port` and the port of the Lockbox to the command. |
| `unsupported ESP32-S3 R2/R8 eFuse tuple` | The board has another ESP32-S3 module. The firmware supports the N16R2 and the N16R8. |
| `Permission denied` on Linux | Install PlatformIO's [udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html). |
| The compiler is stopped, or the computer runs out of memory | Close other programs and add `-j 2` to the command. |
| `The firmware's list of root certificates lacks …` | Your build folder is from an older version of the source. Delete `software/firmware/.pio` and build again. |
| The Lockbox does not start any more | Install the official firmware with the web flasher. |
