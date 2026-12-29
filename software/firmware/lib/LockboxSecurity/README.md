# Device Identity and Commands

How a Lockbox proves it is the enrolled device, and how it verifies commands sent to it over MQTT. The server decides when each rule is enforced, so firmware without these features keeps working until an operator retires it.

## Device secret

Each device holds a 32-byte secret, sent as unpadded base64url (43 characters).

| Source | When | Survives an NVS erase |
|--------|------|-----------------------|
| HMAC-SHA256 of `lkbx-device-secret-v1:<MAC>` with an eFuse key of purpose `HMAC_UP` | The unit was provisioned with an identity key | Yes |
| Random bytes stored in NVS (`identity/secret`) | Every other unit | No |

Firmware 2.x burns one key itself through the v2 exchange below. `software/scripts/provision_device_identity.py` remains a manual factory step, which refuses to run without an explicit permanent-action flag; a unit it provisioned holds a key the dashboard does not know and signs in with v1 only.

The secret is withheld while the running OTA image is still pending verification, so an image that could yet roll back never enrols the device.

| Request | How the secret is sent |
|---------|------------------------|
| `POST /api/lockbox/auth` | `deviceSecret` in the JSON body |
| `POST /api/lockbox/is-paired` | `deviceSecret` in the JSON body |
| `GET /api/lockbox/state/<mac>` | `x-lkbx-device-secret` header |

The secret goes only to the configured RAD server over verified TLS, and is never logged.

## v2 device key (firmware 2.x)

A one-time exchange replaces the MAC as the device's identity. The dashboard
generates a random 256-bit key that has nothing to do with the MAC, sends it
exactly once, and keeps it only as AES-256 ciphertext. The device burns it into
the highest free eFuse key block with purpose `HMAC_UP`, which also sets read
and write protection. Firmware never reads the key back: every value it sends
is an HMAC that the chip computes internally.

| Step | Request | Outcome |
|------|---------|---------|
| Pre-auth, only while no key is burned | `POST /api/lockbox/v2/provision` with `mac`, `chip`, `md5`, `device`, `version`, the v1 `deviceSecret` and any previous `failureCode` | 201 `{deviceKey}`: burn now. 409 or 403: never ask again (stored in `identity/v2Refused`). 429: wait an hour, the dashboard's window (`identity/v2RetryAt`). 428 (a new box, not enrolled yet): sign in with v1, which enrolls it, then ask once more in the same boot and, once the key is burned, sign in again with v2 before connecting. Anything else: try on a later boot. The request has 20 s, sign-in 15 s |
| Sign-in | `POST /api/lockbox/v2/auth` with `deviceToken` = base64url HMAC-SHA256 of `lkbx-device-token-v2` | The v1 response shape plus `deviceId`, which must be this chip's, and a required `commandKey`. Only a 404 or a 401 `unknown_device` falls back to `/api/lockbox/auth` for that boot; an outage, a rate limit or any other refusal is retried on v2 |
| Pairing status | `POST /api/lockbox/v2/is-paired` with `deviceToken` | 200 paired (it must name this chip's `deviceId`, or its MAC when the dashboard sends no `deviceId`), 418 not paired |
| State | `GET /api/lockbox/v2/state` with header `x-lkbx-device-token` | The v1 state payload |

Every check that could refuse a burn runs before the key is requested: the
running image is confirmed, no key is burned, a key block is free, and the board
is on USB power or its battery reads at least 3.5 V. After the burn, the
firmware compares an HMAC of `lkbx-device-key-check-v2` from the peripheral with
one computed from the key still in RAM, then wipes the key.

A failure to store a received key is E-LOCK-999. During first setup it shows a
page that continues to the v1 sign-in; an onboarded device just signs in with
v1. Its code (993 invalid key, 994 no free block, 995 write failed, 996 verify
failed, 997 burn refused in a development build) goes to the dashboard with
the next key request, which may then replace an unconfirmed key for the same v1
secret, up to three times.

The burned key also changes the v1 secret, which derives from the same eFuse
key. The dashboard re-enrolls the device to that secret at its first v2 sign-in
and marks it hardware-bound, so an older image on the same chip keeps its
identity and no v1 request can ever replace it.

After a v2 sign-in the box is named by its device id, never its MAC: the
lowercase hex of the first 16 bytes of HMAC-SHA256 of `lkbx-device-id-v2`,
computed by the peripheral. It subscribes to `v2/<deviceId>`, reports on
`v2/<deviceId>` and `v2/<deviceId>/log`, publishes provenance on
`v2/<deviceId>/firmware`, and speaks the v3 command envelope and sealed report.
The id is an address, not proof. A v1 sign-in keeps the MAC topics and v2
formats.

`development-r8-virtual-efuse` runs the whole exchange against simulated eFuses
kept in the `efuse_em` flash partition; erase that partition to start over.
`test/test_device_key` holds the vectors shared with the dashboard (token, v1
secret, device id).

## Sealed reports

A device holding a command key seals its state reports and activity logs with
keys derived from the command key by the labels `lkbx-rpt-mac-v2` and
`lkbx-rpt-enc-v2`. Other broker clients can neither read nor forge them, and a
captured report never opens as a command (its signature fails).

| Sign-in | Report | Signed text |
|---------|--------|-------------|
| v1 | `{"v":2,"ts","iv","ct","sig"}` | `r2.{ts}.{MAC}.{iv}.{ct}` |
| v2 | `{"v":3,"ts","k","n","iv","ct","sig"}` | `r3.{ts}.{deviceId}.{k}.{n}.{iv}.{ct}` |

In v3, `k` is `state` on the base topic and `log` on `/log`, and `n` is 16
fresh random bytes (base64url), so the dashboard can refuse a report on the
wrong route or one it has already seen. Each LOCKED retry is sealed afresh
from the stored plain report, with a new nonce; the report's own `id` dedupes
it. The dashboard opens them in Postgres, accepts plain reports from firmware
without a key, and refuses plain reports for a hardware-bound device. A box
that has ever held a command key, or has a burned key, never reports in plain
JSON: a report it cannot seal is dropped, and so is any report sent before the
stored key has loaded, and a LOCKED report stays pending until it can be sealed. The
retained `/firmware` provenance stays plain; it carries no session data.

### Last will

The broker publishes a client's last will on its client id when the connection
drops. The box builds a new one before every connection attempt, including the
MQTT client's own reconnects, so each disconnect is recorded once.

| Box | Will | Signed text |
|-----|------|-------------|
| Holds a command key (keyed v1, v2) | `{"v":4,"k":"will","ts","n","iv","ct","sig"}` | `r4.{ts}.{clientId}.will.{n}.{iv}.{ct}` |
| Never signed | `{"id","state":"disconnected","createdAt":0,"firmwareProvenanceId"}` | none |

It is the v3 report seal with a third binding: the MQTT client id, exactly as
sent to the broker, instead of the device id, with prefix `r4.`, version 4 and
kind `will`. The keys are the two report keys. `ct` is AES-256-CBC with PKCS#7
over `{"id":"{n}","state":"disconnected","createdAt":0,"firmwareProvenanceId"}`;
`n` and `iv` are 16 fresh random bytes each and `ts` is the time the will is
built. The dashboard does not compare `ts` with the time of arrival, which can
be days later, but refuses one before 2024. A box that signs never registers a
plain will: when it holds no key yet, or its clock was never set, it connects
without one. `CommandGate::sealLastWill` builds the seal, and `buildLastWill`
in `src/utils/lastWill.h` is the one place that chooses the will.
`test/test_command_envelope` holds the vector shared with the dashboard.

## Physical access

These measures protect the cloud channel, not a box in someone's hands. The
chip ships without secure boot, flash encryption or a restricted download mode,
so anyone with a USB-C cable can read the NVS (Wi-Fi password, session, and the
command key) and flash other firmware; the v2 key itself stays unreadable
because its block is read-protected, but other firmware on that unit can still
use it through the HMAC peripheral. Every key is per device, so this exposes
only the box in hand.

Closing it is a factory change, not a firmware one, because every step is a
permanent eFuse burn that also changes how technicians flash units:

1. Secure Boot v2 (signed bootloader and app; the RSA key digest goes in a free
   key block, which the v2 device key, in the highest block, leaves free).
2. Flash encryption in release mode, with NVS encryption keyed by the HMAC
   peripheral, so the command key and Wi-Fi password are no longer readable.
3. `ENABLE_SECURITY_DOWNLOAD` (no flash reads over USB), and `DIS_USB_JTAG`
   plus `DIS_PAD_JTAG`.

Prove the sequence on a sacrificial unit, move the Build PC to signed images,
and only then burn production units. Never run it on a bench unit someone still
needs to reflash freely.

## Authentication responses

`POST /api/lockbox/auth` may return `commandKey`, 32 bytes as 43-character base64url.

| Response | Device behaviour |
|----------|------------------|
| 200 with `commandKey` | Stores the key in NVS (`identity/cmdKey`), records that the box signs (`identity/cmdSigned`) and requires signed commands from then on |
| 200 without `commandKey` | Changes nothing. A box that has ever held a key, or has a burned one, keeps its stored key and never accepts plain commands again (`SigningPolicy.h`); only erasing NVS resets this. A box that never held one keeps accepting plain JSON |
| 401 | Keeps its state and retries every 60 seconds |
| Any other failure | Keeps its state and retries as before |

A failed authentication only means the device stays off the broker. It never locks, unlocks or discards a session; timers and local controls keep working offline.

## Command envelope

A device holding a key accepts only this envelope on its command topic:

```json
{"v":2,"ts":1788800000000,"iv":"<base64url>","ct":"<base64url>","sig":"<base64url>"}
```

- `macKey` is HMAC-SHA256 of `lkbx-cmd-mac-v2` with the command key; `encKey` is HMAC-SHA256 of `lkbx-cmd-enc-v2` with the command key.
- `ct` is AES-256-CBC with PKCS#7 padding under `encKey`, using the 16-byte `iv`. Its plaintext is the same JSON command a device without a key receives.
- `sig` is HMAC-SHA256 under `macKey` of the text `v2.{ts}.{MAC}.{iv}.{ct}`, where `MAC` is uppercase colon-separated and `iv` and `ct` are their base64url text.

After a v2 sign-in the box takes only `"v":3`, signed over `v3.{ts}.{deviceId}.{iv}.{ct}` with the device id verbatim (lowercase, never case-folded); the keys and cipher are the same.

The signature is verified in constant time before anything is decrypted. A command is then accepted only if `ts + 30000` is at least the highest timestamp seen, its signature is not among the last 8 accepted, and, once the clock is server-verified, `ts` is no more than 10 minutes old. The window allows for messages delivered out of order; the gate says when each opened command was signed, and the box takes no `sync` that is older than the newest one it has taken (`src/utils/syncOrder.h`). The timestamp and the ring of 8 persist in NVS (`identity/cmdReplay`, and `identity/cmdLastTs` for older images) after every accepted command, and a sign-in does not empty them, so a reboot never makes a recorded command acceptable again.

A device that has never held a key, and has no burned one, processes plain JSON unchanged. Until the stored key and replay ring have loaded from NVS, no command is accepted at all.

Devices drop retained messages on the command topic in both modes. The only commands are `sync` and `reboot`.

## Owner

An app can become the owner of a Lockbox and control it over Bluetooth, with no dashboard and no Wi-Fi. A box has one owner at most. The wire contract, with test vectors, is `protocol/lkbx-owner-v1.json` in [RadBLE](https://github.com/researchanddesire/rad-ble); this library holds its rules, `src/services/owner.cpp` the key.

Only a build with owner control has any of this (`kOwnerControlEnabled` in `BleControlPolicy.h`): development builds, and a bench build made with `-D LKBX_OWNER_CONTROL`. No profile in `platformio.ini` sets it. Every other build answers `unknown_path` on the owner paths.

| Step | Who | What happens |
|------|-----|--------------|
| `owner.claim` | The app, on a paired link | The box asks on its screen whether that app may control it. Only on an unlocked box with no session and no owner, and not within a minute after somebody said No |
| Allow | Someone at the box, with its button | The box makes 32 random bytes and hands them to the connection that asked, once |
| `owner.confirm` | The app, signed with the new key | Only now is the key stored (NVS `owner/key`). A lost answer, another phone or two minutes without it leaves the box without an owner |
| `owner.release`, or Settings > Remove Owner | The owner, or someone at the box | The key is erased. Only on an unlocked box with no session |

The key never leaves the box again and is never logged. Forget Bluetooth, a restart and an update keep it; erasing NVS removes it.

An owned box takes only signed requests for everything that is not a read (`OwnerCommands.h`):

- The signature is HMAC-SHA256 over the bytes the box received, under a key derived from the owner key. The box checks it before anything looks at the request, and never rewrites the JSON first.
- It covers a challenge the box made for this connection. The challenge ends after two minutes, with the next one, or with the connection, so a recorded request is worth nothing later.
- Under one challenge every request needs a higher `id` than the last one accepted.
- The box signs the answer to `owner.status` with a second derived key, over a nonce the app sends. No other read proves anything.

Pairing keeps strangers from reading and writing, but two apps on one phone share one paired link: the signature is what tells the owner from the rest. The box itself, its buttons and its menus never need one.

### Sessions of the owner

The owner offers a session with `owner.session`; the wearer accepts it on the box, as an offer from the dashboard. The rules are `utils/ownerSession.h` and `utils/ownerSessionRequest.h`, the flash behind them is `src/services/ownerSession.cpp`.

| The box holds | The owner may |
|---------------|---------------|
| Nothing | Offer a session |
| The owner's offer | Withdraw it (`unlock`) |
| The owner's session | Set the time left, start or end a break, unlock |
| A session of the dashboard or of the wearer | Read. Every command answers `busy` |
| The day after an emergency unlock | Read. An offer answers `invalid_state` |

- The first session wins and only the one who started it changes or ends it. While the box holds the owner's, the dashboard's word for the box is not applied, and the box tells the dashboard that another app uses it.
- A session of the dashboard that has ended on the box, while the dashboard has not answered that yet, does not hold the owner up. The box sets it aside for the time of the owner's session and goes on with it afterwards: it reports the end again and still refuses that session.
- The offer says whether the wearer has emergency unlock, and which app it is from, and the wearer sees that before accepting: Accept counts once the page has been on the screen for a second. Without it a session has an end at most seven days ahead. During the session the owner can only switch it on.
- Every time is a duration, never a date: the box may have no clock that was ever set. The box writes down how much is left: with every change of the end, at every start, every ten minutes while it is awake, before deep sleep and every four hours in it. A box that has lost all power goes on with that, says on the locked page and in the status that it lost its clock, and has the real end back as soon as it has the time. What was used of a break counts on, and so does the wait for the next one.
- When the time is up the box shows Ready to unlock, the status says `ready`, and the wearer opens the box with a press. A hidden timer ends the same way: nothing on the box or in the status tells its end before that.
- `owner.status` says how the last session ended (declined, timeout, timer, owner, emergency), so an app that was away knows.
