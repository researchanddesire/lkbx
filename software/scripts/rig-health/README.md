# Test Rig host health

Watchdogs that keep the shared Windows Test Rig reachable and usable without
anybody watching it: on its Wi-Fi network and the tailnet, with memory to
spare and with room on the system drive. They are plain Windows PowerShell 5.1
scripts run by Task Scheduler as SYSTEM, so they need no login session, no
stored password, no network and no agent. They serve every firmware product
that uses the rig; this directory is their only source.

The hardware harness in `../hil` owns the fixtures. Nothing here opens a serial
port, talks to a device, takes a fixture lock or touches the RS-485 guard.

## What runs

| Task | Every | Script | Job |
| --- | --- | --- | --- |
| RAD Rig Health Network | minute, and 30 s after start | `Watch-Network.ps1` | Finds the first broken layer between the adapter and the tailnet and repairs it, escalating for as long as the fault lasts |
| RAD Rig Health Resources | 2 minutes | `Watch-Resources.ps1` | Watches memory and free disk space, ends runaway programs, starts the janitor when the drive runs low |
| RAD Rig Health Janitor | day at 04:20, and on demand | `Invoke-Janitor.ps1` | Removes build trees, evidence, logs and temporary files by retention rules |
| RAD Rig Health Deadman | 10 minutes | `Watch-Deadman.ps1` | Puts back any of the other tasks that was removed, disabled or has stalled, and starts `sshd` if it stopped |

`Watch-Network.ps1` in turn puts the deadman task back, so no single task is
the one the rest depend on.

### Network

Each minute the watchdog reads the facts (does anything on the internet
answer, do names resolve, is the adapter there, enabled, associated, does it
hold an address, does the gateway answer, what does Tailscale report) and names
one verdict. The repair for that verdict comes from a ladder
(`Get-RepairLadder` in `RigHealth.Common.ps1`): every step has a minimum age of
the fault and a cooldown, the most escalated step that is due runs, and lower
steps repeat in between. A Wi-Fi that stays disconnected gets:

| After | Step |
| --- | --- |
| at once, then every minute | join the network that worked last (`netsh wlan connect`) |
| 4 min, then every 10 | switch the adapter off and on |
| 8 min, then every 20 | restart WLAN AutoConfig |
| 12 min, then every 30 | restart the adapter's device, which reloads its driver |
| 30 min | restart Windows, only if every condition below holds |

It never gives up. A fault upstream of the access point only renews the lease
and the association; it never reloads a driver or restarts anything. Tailscale
is started, brought up or restarted when the network under it works and it
does not. A Tailscale that asks for a sign-in is logged, since only a person
can do that.

Restarting Windows is off by default (`network.allowReboot`). A restart powers
every device on the rig through a boot, and the OSSM must not boot or home
without a fresh guard, so switch it on only when that is acceptable. Even then
it needs all of: no maintenance flag, no fixture lock held, no runner job, no
release job, 30 minutes of uptime, every lower step tried during this outage,
at most two restarts a day six hours apart, and the Wi-Fi network visible on
the air (so an access point that is off never restarts the rig).

### Memory

A sample of memory, disk and the largest processes goes to the event log every
30 minutes. At 80 % of the commit limit a warning records the ten largest
processes. At 90 % for two runs (or 96 % at once) the programs the host lists
as expendable (`memory.expendableProcesses`) are ended; if none is running,
the largest unprotected process above `memory.runawayPrivateMB` is. Protected
and never ended: Windows itself, remote access, and everything that belongs to
a runner job, a remote session, the guard, the harness or a fixture lock
holder, together with its child processes.

### Disk

The janitor removes only what a rule in `disk.rules` names. An item goes when
the newest write anywhere inside it is older than the rule's retention for the
current mode and older than the mode's minimum age (48, 24 and 6 hours). The
mode follows the free space on `disk.drive`:

| Mode | When | Retention |
| --- | --- | --- |
| daily | every day | the longest |
| pressure | under 40 GB free, hourly | shorter |
| emergency | under 15 GB free, every 10 minutes | the shortest |

It never follows a link or junction, never leaves a rule's root, and never
touches a path matched by `disk.neverDelete` (the harness, tools, fixture
identities, locks, the guard, backups, this installation, runner binaries).
Outside an emergency, rules marked `skipWhenBusy` wait for a hardware job to
end, rules marked `keepGitWork` keep a checkout that may hold work that exists
nowhere else (below), and rules marked `olderThanBoot` keep what was written
since Windows started. Every run writes what it removed, and what it kept for
holding work and why, to `state\janitor-last-<mode>.txt`.

### Checkouts that may hold work

The janitor decides from a checkout's files and never runs git, or anything
else, inside the folders it scans (`Get-CheckoutWorkAtRisk` in
`RigHealth.Common.ps1`). It reads `.git` (`HEAD`, refs, `packed-refs`, reflogs
of remote-tracking refs, `FETCH_HEAD`, the index) and compares the index with
the working tree. A checkout is kept when:

- `.git` is not a plain directory (a linked worktree or a submodule);
- a merge, rebase, cherry-pick, revert or bisect is unfinished, a git command
  was interrupted (`index.lock`), or other worktrees or submodule repositories
  hang off it;
- it holds a stash;
- a local branch, or a detached HEAD, is at a commit no remote is known to have
  had: no remote-tracking ref holds or once held it, and the last fetch did not
  bring it;
- the index shows something staged or a conflict;
- a tracked file is missing, differs in size or modification time from what the
  index recorded, or was written after the index;
- any other file is not ignored by the checkout's `.gitignore` files or
  `.git/info/exclude` (patterns are matched case-sensitively; one it cannot
  translate ignores nothing);
- anything of this cannot be read or is in a form it does not know (a split or
  sparse index, the reftable format).

This is stricter than `git status`: a branch at a commit its remote has but no
remote-tracking ref ever pointed at, a cached tree that `git add` or
`git reset` left incomplete, or a file only a user's global ignore settings
cover keeps a checkout as well. Such a checkout goes in an emergency, or by
hand. Only an item that is itself a checkout is examined, as before: a
checkout nested inside a plain folder is not.

### Who writes to the scanned roots

The janitor runs as SYSTEM, and the roots of the `keepGitWork` rules are
written by other accounts. These are the accounts expected to write there:

| Root | Rule | Expected writers |
| --- | --- | --- |
| `C:\rb` | `scratch-builds` | People building firmware on the rig, under their own accounts, and the tools they start there |
| `C:\rad-build` | `old-build-trees` | The same |
| `C:\rad-hil\manual-pr-evidence` | `bench-evidence` | Bench operators running a manual pull-request session |
| `C:\rad-hil\evidence` | `rig-evidence` | The hardware harness and the release queue worker (the runner service's dedicated account, the bench operator's account) |

So everything below them is treated as untrusted: the janitor reads names,
times, `.gitignore` files and what is under `.git` there, follows no link out
of them and executes nothing from them. Keep it that way for every rule: never call git or
another program on a scanned folder. The roots' ACLs are not recorded here;
check them on the rig (`icacls C:\rb`, and so on) and give write access to the
accounts above only.

## Install

On the rig, from a reviewed checkout, in an elevated PowerShell:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File Test-RigHealth.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File Install-RigHealth.ps1
```

The installer copies the scripts to `C:\rad-hil\rig-health`, lets only
administrators and SYSTEM change that directory (everyone else may read the
status and the log), registers the four tasks, stops Windows from powering the
Wi-Fi adapter down and makes the connected Wi-Fi profile reconnect on its own.
While a hardware job is active it leaves the adapter and the profile alone;
run it again when the rig is free. Run it again to update as well; the host's
`config.json` and `state\` are kept. `installed.json` records file hashes and
every setting the installer changed, with the previous value.

- `-SmallCrashDump` writes a small crash dump instead of a kernel dump, so a
  blue screen spends seconds, not minutes, before Windows restarts.
- `-Retire <task names>` disables older scheduled tasks this replaces.
- `-SkipHardening` leaves the adapter and the Wi-Fi profile as they are.
- `-Uninstall` removes the tasks. Files, configuration and state stay.

## Configuration

`config.default.json` holds the defaults and is replaced on every install.
Host values go in `C:\rad-hil\rig-health\config.json`, which only needs the
keys that differ; tables merge, lists replace. Keep the rig's network name,
host name and anything else that identifies the site in that file, never in
this repository.

| Key | Meaning |
| --- | --- |
| `network.profiles` | Wi-Fi profiles to join, in order. Empty: the profile that worked last, then every saved one |
| `network.adapterMatch` | Regular expression for the adapter, when the rig has more than one wireless adapter |
| `network.allowReboot` | Allow the last rung of the ladder |
| `memory.expendableProcesses` | Process names that may be ended first under memory pressure |
| `disk.extraRules`, `disk.disabledRules` | Add host rules, or switch default rules off by name |
| `disk.reportOnlyModes` | Modes in which the janitor only lists, for example `["daily"]` while a new rule set is reviewed |
| `rig.keepServices` | Services the deadman starts again when they have stopped |
| `rig.lockDirs`, `rig.busyProcesses`, `rig.busyFiles` | How a hardware job in progress is recognized |

A rule: `name`, `root` (wildcards allowed), `kind` (`children` judges each
entry of the root as a whole, `files` judges single files below it), `include`
(name patterns), `days` per mode (`-1` switches the rule off in that mode),
and optionally `keepNewest`, `recurse`, `minAgeHours` per mode,
`skipWhenBusy`, `keepGitWork`, `olderThanBoot`, `removeEmptyDirs`.

## Operating it

- `state\events.jsonl` is the log: one JSON object per line with `time`,
  `source` and `kind` (`network-fault`, `network-repair`, `network-recovered`,
  `reboot-withheld`, `memory-warn`, `memory-relief`, `disk-pressure`,
  `janitor-done`, `deadman-repair`, `service-restart`, `watchdog-gap`,
  `bugcheck`, `sample`, ...). It
  rotates at 2 MB.
- `state\<name>-status.json` is each task's last result.
- `maintenance.flag` in the installation directory pauses every repair and
  cleanup while you work on the rig's network or disks; the watchdogs keep
  observing and logging. Remove it afterwards. A flag older than 12 hours is
  ignored, so a forgotten one cannot switch the watchdogs off for good.
- Every script takes `-DryRun`: it reports what it sees and what it would do.
- `Watch-Network.ps1 -RunStep <step>` runs one rung of the ladder by hand
  (`reconnect-wifi`, `restart-adapter`, `restart-wlan-service`,
  `reload-driver`, ...), to prove it works on this adapter before it is
  needed. Each one interrupts the network for some seconds.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\rad-hil\rig-health\Watch-Network.ps1 -DryRun
powershell -NoProfile -ExecutionPolicy Bypass -File C:\rad-hil\rig-health\Invoke-Janitor.ps1 -Mode Pressure -DryRun
Get-Content C:\rad-hil\rig-health\state\events.jsonl -Tail 20
```

## When the rig was unreachable

The watchdogs log every fault they see, and a hole in their own record is a
finding too: the per-minute network status stops only when Windows stops.
Check in this order:

1. `state\events.jsonl` around the time: `network-fault` and `network-repair`
   mean the network was down and what was tried. `watchdog-gap` means nothing
   ran for more than five minutes and says whether Windows restarted in
   between; `bugcheck` and `unclean-shutdown` carry what Windows logged about
   a blue screen.
2. The System event log: Kernel-Power 41 (Windows did not shut down cleanly),
   BugCheck 1001 (a blue screen and its code), EventLog 6008 and 6005 (when it
   stopped and when it came back). A long gap between the two is a machine that
   hung on its way down or back up, which nothing on the machine can repair.
3. `C:\Windows\Minidump` holds one small dump per blue screen; the faulting
   driver is on its stack.
4. WLAN AutoConfig's operational log lists every Wi-Fi disconnect with a
   reason, and `tailscaled`'s log under `C:\ProgramData\Tailscale` shows
   whether the tailnet was reachable up to the last second.

## Changing it

The decisions (`Get-NetworkVerdict`, `Select-RepairStep`, `Test-RebootAllowed`,
`Get-MemoryLevel`, `Get-DiskMode`, `Test-JanitorCandidate`) are pure functions
in `RigHealth.Common.ps1`; `Get-CheckoutWorkAtRisk` only reads files.
`Test-RigHealth.ps1` covers them, builds checkouts with git in the states
listed above (pushed, behind, unpushed, stashed, staged, edited, built,
mid-merge, ...), and runs the janitor end to end in a temporary tree, links,
unpushed checkouts and checkouts whose own settings name programs to run
included.
Run it on Windows PowerShell 5.1 before installing a change; add a case for
every new verdict, ladder row or rule option. Keep the scripts ASCII: Windows
PowerShell reads a file without a byte order mark in the system code page.
