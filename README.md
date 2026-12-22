# Chastity Lockbox

<p align="center">
  <a href="https://www.researchanddesire.com/products/lockbox">
    <img src=".github/readme/chastity-lockbox.jpg" alt="The Chastity Lockbox with its key drawer slid open" width="420">
  </a>
</p>

<p align="center">
  <a href="https://www.researchanddesire.com/products/lockbox"><b>Get the Chastity Lockbox</b></a>
</p>

A small key safe with a motorised latch, a colour screen and a dial, built around an ESP32-S3. This repository has everything it is made of: the firmware (MPL 2.0) and the hardware designs (CERN-OHL-S v2).

| You want to | Go to |
| ----------- | ----- |
| Use your Lockbox | [User guide](https://docs.researchanddesire.com/lockbox/) |
| See what changed in the firmware | [CHANGELOG.md](CHANGELOG.md) |
| Build a Lockbox yourself | [Build your own](#build-your-own) |
| Run your own firmware on the Lockbox you have | [Your own firmware](#your-own-firmware) |
| Find or share a variant or an add-on | [Project hub](https://github.com/researchanddesire/community-mods/tree/main/mods/lockbox) |
| Report a bug or suggest something | [GitHub issues](https://github.com/researchanddesire/lkbx/issues). For help with an order or an account, write to support@researchanddesire.com |
| Report a security problem | [SECURITY.md](SECURITY.md) |
| Understand the firmware | [Developer docs](developer-docs/docs/index.md), and the [reference](https://dev.researchanddesire.com/lkbx) of states, sensors and limits |
| Send a change | [CONTRIBUTING.md](CONTRIBUTING.md) |

## Build your own

1. **Parts.** The [parts list](hardware/bom.csv) names every part, with links to buy most of them.
2. **Print the housing.** The printed parts are STEP files in [`hardware/cad/`](hardware/cad/), with variants such as a housing that holds a phone.
3. **Order the circuit board.** [`hardware/pcb/production/v1.4/`](hardware/pcb/production/v1.4/) has the Gerber files, parts list and part positions for a board maker that also places the parts. The KiCad source is in [`hardware/pcb/`](hardware/pcb/).
4. **Put it together.** Follow the [assembly guide](https://ohai.researchanddesire.com/lockbox).
5. **Flash the firmware.** Connect the Lockbox to a computer by USB and use the [web flasher](https://docs.researchanddesire.com/lockbox/tools/web-flasher) for the official firmware, or build your own.

## Your own firmware

With [Git](https://git-scm.com/downloads) and [PlatformIO](https://platformio.org/install) installed and the Lockbox open, empty and connected by USB:

```bash
git clone https://github.com/researchanddesire/lkbx.git
cd lkbx/software/firmware
pio run -e community -t upload
```

This finds out which board you have, builds the firmware and flashes it. It works with your account and the app like the official firmware does. It stays on the Lockbox until you choose **Settings > Update Device**, which brings back the official release, and it never changes anything on the chip for good. [Build your own firmware](developer-docs/docs/build-your-own.md) has the details and what to do when something does not work.

## What is where

| Folder | Contents |
| ------ | -------- |
| [`software/firmware/`](software/firmware/) | The firmware, a PlatformIO project |
| [`software/dev/`](software/dev/) | A dashboard and a message broker for your own computer, for development builds |
| [`software/scripts/`](software/scripts/) | Tools for building, testing and releasing |
| [`hardware/`](hardware/) | Parts list, printed parts, circuit board and cables |
| [`assembly-docs/`](assembly-docs/) | Source of the assembly guide |
| [`developer-docs/`](developer-docs/) | How the firmware works |

## Branches and releases

`staging` collects finished changes, and `main` is what ships. A firmware change that reaches `main` gets the next version number and is built, signed and tested as a release candidate. After that it is offered to Lockboxes step by step through the [R+D dashboard](https://dashboard.researchanddesire.com).

## License

See [LICENSE](LICENSE).
