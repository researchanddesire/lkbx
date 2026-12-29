# Changelog

What changed in the Chastity Lockbox firmware, written for the person using the box. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), newest version first.

- Each entry is a firmware version built from the `main` branch of this repository. The date is the day the version was built.
- **Unreleased** lists what the next version brings.
- Versions are rolled out through the [R+D dashboard](https://dashboard.researchanddesire.com), which offers your Lockbox the newest version available to it, so a version listed here may reach your box some days later, or not at all if a newer one replaces it first.
- Version numbers missing from the list were never built from `main`.
- Changes to the hardware files, assembly guide and build tooling are not listed here; see the [commit history](https://github.com/researchanddesire/lkbx/commits/main).

For help using the Lockbox, see the [user guide](https://docs.researchanddesire.com/lockbox/).

## Unreleased

### Added

- **Build your own firmware.** One command builds the firmware from this repository and puts it on your own Lockbox. The start page then says "Community build", and it stays on the box until you choose Settings > Update Device. See [Build your own firmware](developer-docs/docs/build-your-own.md).
- **An ID for support.** Settings > Pairing shows a short ID when the box already belongs to an account. Support can find the box by it, for example when you bought it used.

### Changed

- The small icons in the menus and the status bar are now the ones the dashboard uses, from the open [Lucide](https://lucide.dev) set. They look much the same as before.
- The dial of the Lock Timer page has new steps, each longer than the one before, up to 1000 years. One step below 1 minute used to be 119 seconds, and 28 and 29 days came before 4 weeks. When you turn back at the shortest or the longest time, the page follows at once.
- The box also knows the newer certificates that its connection to the dashboard will use one day, so it stays online when today's is retired.
- A break that Chaster opened counts from that moment, also when the box woke up later. The time on the box now agrees with Chaster.

### Removed

- Settings > Enrol in Alpha. It never changed which versions a box gets: the dashboard decides that.

### Fixed

- A local timer could end decades too late when the box lost all power while the timer ran. It now keeps its end.
- The box stayed shut when it was unlocked from the dashboard while a break page, Wi-Fi Settings or the result of an update was on the screen. It opened only at its next restart.
- Locking could fail with E-LOCK-1 when you accepted a lock right after the dashboard had offered it.
- The box could open again and stay on the New Lock Session page when you accepted a lock in the moment that page appeared.
- Calibrate on an error page could turn a working box round, if its motor is wired the other way or its board is v1.0. After it, the box could not lock, or its right button did nothing. If yours shows E-LOCK-1 since then, choose Calibrate once more with this version.
- A lock you start on the box follows its own rules only: its time is shown, nobody holds it, and it opens at its own end.
- A break from the dashboard also opens the box from Wi-Fi Settings and from the E-LOCK-2 page. A break ends by itself only when its own time is up.
- A start goes on without an update that could not be installed, and the next start tries again. After every start the box is back in its lock, or on the home page with the paddle open.
- The spinner no longer covers part of the text on the Updating and Calibrating Motor pages.
- The box could restart by itself while it locked or unlocked, most likely with an app connected over Bluetooth.
- After a Bluetooth connection that broke while it was being set up, no app could find the box until it was restarted.
- After you accepted a lock from Chaster, the box could go back to "Frozen by Chaster" and stay there.
- When Chaster ended a break that the dashboard had never heard of, the box did not ask you to come back. It now reports the break again, and you are asked.
- Retry on the E-LOCK-1 page did nothing once the session had ended. Now it leads home, and so does the end of the session itself.
- The Wi-Fi Setup page no longer shows the QR code of a network that has switched itself off. Touching the box keeps the network on, or brings it back.
- When the box can't join a Wi-Fi network, it says why, on its screen and on the phone. The setup network stays on for the next try, and the box keeps the network it had until the new one works.
- In rare cases the box could get stuck while it restarted, or stay dark after a crash until its power was cut. It now comes back by itself.
- The box keeps the right time through every restart.

## 2.0.2 - 2026-12-22

### Added

- **Bluetooth pairing with a code.** A phone or computer pairs by typing the six-digit code the box shows: Settings > Bluetooth Pairing, or the welcome page during first setup. Settings > Forget Bluetooth removes every paired phone and computer.
- **Lock history.** The box keeps a log of when it was locked, unlocked, on a break or opened by emergency unlock. A paired phone or computer can read it over Bluetooth.

### Changed

- **Faster menus and buttons.** The menus follow the dial smoothly, a press is answered at once, and the home menu appears about seven seconds sooner after a start.
- With a hidden timer that the dashboard controls, the box no longer shows when the time is up. The lock menu offers Unlock at any time, and the box opens once the time is up and the dashboard allows it.
- At the end of a dashboard session's timer, the box asks the dashboard before it unlocks. Without an answer it opens at the end time it knows.
- Menus and button hints are easier to read, the Lock Timer page has a title, and long names and texts fit on the screen.
- The hints on the setup error pages say what each button does.
- Take A Break is no longer in the lock menu of a session without breaks.
- When Chaster cannot be reached, the box says so instead of pointing to your Wi-Fi.

### Fixed

- A restart, waking from sleep or a reconnect could open the box while a session was still locked, or open it again for a break you had already taken.
- When the paddle did not open at the end of a session, the box treated the session as finished. The session now stays locked until the box has opened, and Retry on E-LOCK-2 tries again.
- An unlock or a new lock from the dashboard no longer ends the 24-hour lockout after an emergency unlock. The lockout page shows the time that is left.
- On battery, a sleeping box wakes itself before a break ends, so that the break ends on time.
- Emergency Unlock stays in the lock menu of a local lock after you decline a lock from the dashboard.
- Settings > Update Device says when a check has failed, and why, instead of "You're up to date!".
- The box keeps more memory free, so Wi-Fi setup, update checks and the connection to the dashboard start reliably.

### Security

- An update over Wi-Fi is installed only when it is signed by R+D for that box. The box takes no updates over Bluetooth.
- The box takes no lock or unlock commands over Bluetooth, and its Wi-Fi settings cannot be changed over Bluetooth during a session.
- The clock is set only from the dashboard's own time.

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
