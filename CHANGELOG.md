# Changelog

What changed in the Chastity Lockbox firmware, written for the person using the box. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), newest version first.

- Each entry is a firmware version built from the `main` branch of this repository. The date is the day the version was built.
- Versions are rolled out through the [R+D dashboard](https://dashboard.researchanddesire.com), which offers your Lockbox the newest version available to it, so a version listed here may reach your box some days later, or not at all if a newer one replaces it first.
- Version numbers missing from the list were never built from `main`.
- Changes to the hardware files, assembly guide and build tooling are not listed here; see the [commit history](https://github.com/researchanddesire/lkbx/commits/main).

For help using the Lockbox, see the [user guide](https://docs.researchanddesire.com/lockbox/).

## 2.0.1 - 2026-11-20

### Added

- **Voting link on the box.** The lock menu can show the session's voting link as a QR code.
- **Chaster is asked before the box opens.** On a session that Chaster controls, the Lockbox now checks with Chaster before it opens for a break you pick on the box, and before it unlocks at the end of its timer. If Chaster refuses, the screen shows the reason. If Chaster cannot be reached, including when the box has no Wi-Fi, the box stays locked and says so. Emergency unlock works as before. Local sessions and sessions without Chaster do not ask.

### Changed

- A break started from the dashboard opens the box from any locked page, including Ready to unlock and Add time. On a session that Chaster controls, the break stays open until Chaster, the keyholder or you end it.
- A session that Chaster is holding reads "WAITING for Chaster" with the reason, instead of "FROZEN by Chaster".
- With a hidden timer, nothing on the screen gives away the time left: the screen no longer wakes for the last seconds, and the menu looks the same at any time.
- A new Lockbox receives its device key during first setup instead of on a later restart, and waits an hour rather than a day when the dashboard asks it to slow down.
- The box brings itself back online. If it loses its connection it reconnects Wi-Fi by itself, and if that does not help it restarts once it is at rest. It never restarts during a local session or an emergency lockout.

### Fixed

- A restart could end a local timer early, or lock the box again after an emergency unlock. Local locks and emergency unlocks now stay as they were across restarts.
- The box lost a little memory every time it left a locked page, until it could no longer reach the dashboard. This is fixed.
- On some boxes the Wi-Fi setup page could cut the box off from the dashboard until it was restarted, or show the setup QR code without starting the setup network.
- A local timer could be locked without a saved end time when the timer page failed to load. The box now refuses the lock and says why.
- A command the dashboard sent during a short connection drop is now picked up when the box reconnects.
- An unlock report that could not be sent right away is now kept and retried for up to a minute while the box is connected, instead of being dropped.

### Security

- A locked session can no longer be replaced by a sync meant for another session.
- Firmware updates are downloaded only from the dashboard's own storage.
- The Wi-Fi setup page no longer offers its reset, erase and device-info pages.
- Once a box has held a device key, it keeps requiring signed commands.

## 2.0.0 - 2026-11-04

### Changed

- **New device identity.** Each Lockbox is now known to the dashboard by an ID derived from a unique key stored permanently in its chip, and every command between the dashboard and the box is signed with that key. Signing cannot be switched off once a box has its key. You do not need to do anything: the box moves over by itself after it updates.

## 1.21.73 - 2026-11-04

### Security

- A "clear" from the dashboard unlocks the box only when it names the session the box is holding. A clear for another session is ignored, and a clear that names no session is checked with the dashboard before anything unlocks.

## 1.21.72 - 2026-11-04

### Security

- The Lockbox obtains a one-time device key that is stored permanently in its chip, and uses it to sign in to the dashboard.
- Status reports from the box to the dashboard are encrypted.
- The Wi-Fi setup page is hardened.

### Fixed

- The box now keeps trying to connect for up to 20 seconds at start-up instead of staying offline until the next restart.

## 1.21.71 - 2026-11-03

### Fixed

- Signing in to the dashboard no longer fails on slow connections. The box waits for a slow answer instead of giving up after one second.

### Changed

- Setup errors are clearer: E-LOCK-13 (Too Many Requests) and E-LOCK-14 (Dashboard Sign-In Failed) are shown instead of E-LOCK-11, which now only means the box could not reach the message service.
- A box that has been told to slow down waits 30 seconds before it tries again.

## 1.21.70 - 2026-10-30

### Security

- The Lockbox proves its identity to the dashboard with a secret of its own when it signs in, pairs and reads its state.
- A box that has been given a command key accepts only encrypted, signed commands.
- The older direct lock, unlock and timer commands are removed.

## 1.21.69 - 2026-10-28

### Fixed

- If the box could not check the time when it started, a lock you accepted stayed unreported until the next restart. The box now checks the time again until the lock is reported.

## 1.21.68 - 2026-10-28

- No change to how the box behaves. The source code was reorganized into the `software/` folder.

## 1.21.67 - 2026-10-28

- No change to how the box behaves. Development builds only.

## 1.21.66 - 2026-10-28

### Changed

- The "Lockbox Setup" Wi-Fi network is open again, with no password to type. The setup screen shows its QR code and instructions as before.

## 1.21.65 - 2026-10-28

### Fixed

- Pairing codes on the box refresh before they expire.
- The connection status the box reports during setup follows whether it can really reach the dashboard.
- A break started from the dashboard is reported back to the dashboard reliably.
- The time check the box makes when it starts could fail.

## 1.21.64 - 2026-10-20

### Changed

- Firmware updates are delivered through the dashboard's update service.

### Fixed

- The lock keeps the colour you chose after the locking animation.
- A lock could be shown without an end time when the first report of it was lost. Every report now carries the lock's start and end, and the box repeats a lock report the dashboard never recorded.

## 1.21.62 - 2026-10-20

- The first version in this repository.

## Earlier versions

Earlier versions were released before this repository was published. Notes for some of them are in the [user guide changelog](https://docs.researchanddesire.com/lockbox/changelog).
