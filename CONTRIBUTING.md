# Contributing to the Lockbox

Bug reports, ideas and changes are welcome, for the firmware, the hardware and the documentation.

- **Something is wrong, or you have an idea:** open an [issue](https://github.com/researchanddesire/lkbx/issues). Leave out Wi-Fi passwords, device identifiers and pairing codes.
- **A security problem:** follow [SECURITY.md](SECURITY.md) instead of opening an issue.
- **A bigger change:** open an issue first, so nobody works on it twice.

## Send a change

1. Fork the repository and create a branch from **`staging`**.
2. Make the change and test it. [Build your own firmware](developer-docs/docs/build-your-own.md) explains how to try it on your Lockbox.
3. Open a pull request into **`staging`**. Say what changes for the person using the Lockbox, and what you tested it on.

What happens then:

- Automatic checks build the firmware and run the tests.
- Firmware also has to pass on real Lockboxes on our test bench. A pull request from a fork cannot start that by itself, so its **Hardware validation** check stays red. After reviewing the change, a maintainer copies your branch into this repository, with your commits, and the test runs there.
- `staging` goes to `main` as a whole when a release is due. The firmware gets its version number then, so leave `Version.h` and `version.json` alone.

### Which branch

| Change | Pull request into |
| ------ | ----------------- |
| Features, improvements, repairs, tooling | `staging` |
| Something unfinished that you want to show | `staging`, as a draft |
| An urgent repair of what is already on people's Lockboxes | `main`, from a branch named `fix/<issue>` in this repository |
| Corrections to the documentation, parts lists or hardware files of the current Lockbox | `main` |

## Before you open it

- Firmware: `pio test -e test` from `software/firmware/`, and a build of the board you have. New behavior needs a test.
- Code style: `software/.clang-format`.
- Tools and workflows: `python -m unittest discover -s software/scripts -p 'test_*.py'`.
- If the firmware behaves differently, update [`developer-docs/`](developer-docs/) in the same pull request.
- If people will notice the change on the Lockbox, add a line under **Unreleased** in [`CHANGELOG.md`](CHANGELOG.md).
- SDK settings: edit `software/firmware/sdkconfig.defaults`. The `sdkconfig.<profile>` files are written by each build and are not tracked.
- Never commit passwords, keys or certificates.

## Hardware

- `hardware/bom.csv` follows the [BOM standard](https://dev.researchanddesire.com/meta/bom-standard/): fixed columns, a fixed list of category codes, `–` in empty cells. The `bom-lint` check tells you what to correct. The schema in `.github/workflows/scripts/` is a copy; do not edit it here.
- Store every file as a plain Git file, not with Git LFS: a ZIP download from GitHub has only a pointer in place of an LFS file. A check looks for them.
- Add the source of a design next to its export: a STEP or STL file alone cannot be changed.

## Documentation

- Assembly guide: [`assembly-docs/`](assembly-docs/), published at [ohai.researchanddesire.com/lockbox](https://ohai.researchanddesire.com/lockbox).
- How the firmware works: [`developer-docs/`](developer-docs/).
- User guide: [`simple-docs`](https://github.com/researchanddesire/simple-docs).

## Licenses

By sending a change you agree that it is published under the license of the part it belongs to: **MPL 2.0** for firmware and software, **CERN-OHL-S v2** for hardware. See [LICENSE](LICENSE).
