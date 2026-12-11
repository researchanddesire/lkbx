# Shared helpers and decision logic for the Test Rig health watchdogs.
# Windows PowerShell 5.1. Dot-source it, then call Initialize-RigHealth.
#
# Everything that decides (Get-NetworkVerdict, Select-RepairStep, Test-RebootAllowed,
# Get-MemoryLevel, Get-DiskMode, Test-JanitorCandidate) is a pure function of its
# arguments, so Test-RigHealth.ps1 exercises it without touching the machine.
# Get-CheckoutWorkAtRisk reads a checkout's files and runs nothing.

# Version 1 only: a watchdog must survive a missing key in a state or status file.
Set-StrictMode -Version 1

$script:RigPaths = $null
$script:RigSource = 'rig-health'
$script:RigConfig = $null

function ConvertTo-RigHashtable {
    param($Value)
    if ($null -eq $Value) { return $null }
    if ($Value -is [System.Management.Automation.PSCustomObject]) {
        $table = @{}
        foreach ($property in $Value.PSObject.Properties) { $table[$property.Name] = ConvertTo-RigHashtable $property.Value }
        return $table
    }
    if ($Value -is [System.Collections.IDictionary]) {
        $table = @{}
        foreach ($key in @($Value.Keys)) { $table[[string]$key] = ConvertTo-RigHashtable $Value[$key] }
        return $table
    }
    if ($Value -is [System.Collections.IEnumerable] -and $Value -isnot [string]) {
        $items = @(); foreach ($item in $Value) { $items += , (ConvertTo-RigHashtable $item) }
        return , $items
    }
    return $Value
}

function Merge-RigConfig {
    param([hashtable]$Base, [hashtable]$Override)
    foreach ($key in @($Override.Keys)) {
        if ($Base.ContainsKey($key) -and $Base[$key] -is [hashtable] -and $Override[$key] -is [hashtable]) {
            Merge-RigConfig -Base $Base[$key] -Override $Override[$key]
        } else {
            $Base[$key] = $Override[$key]
        }
    }
}

function Read-RigJson {
    param([string]$Path)
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    try {
        $text = [IO.File]::ReadAllText($Path)
        if ([string]::IsNullOrWhiteSpace($text)) { return $null }
        return ConvertTo-RigHashtable ($text | ConvertFrom-Json)
    } catch { return $null }
}

function Initialize-RigHealth {
    # Root holds the scripts, config.default.json and the host's own config.json.
    param([string]$Root, [string]$Source)
    $state = Join-Path $Root 'state'
    if (-not (Test-Path -LiteralPath $state)) { New-Item -ItemType Directory -Force -Path $state | Out-Null }
    $script:RigSource = $Source
    $script:RigPaths = @{
        Root        = $Root
        State       = $state
        Events      = Join-Path $state 'events.jsonl'
        Maintenance = Join-Path $Root 'maintenance.flag'
    }
    $config = Read-RigJson (Join-Path $Root 'config.default.json')
    if ($null -eq $config) { throw "config.default.json is missing or unreadable in $Root" }
    $override = Read-RigJson (Join-Path $Root 'config.json')
    if ($override -is [hashtable]) { Merge-RigConfig -Base $config -Override $override }
    $script:RigConfig = $config
    return $config
}

function Get-RigEpoch {
    param([datetime]$When = (Get-Date))
    $start = New-Object datetime 1970, 1, 1, 0, 0, 0, ([DateTimeKind]::Utc)
    return [long][math]::Floor(($When.ToUniversalTime() - $start).TotalSeconds)
}

function Write-RigEvent {
    param([string]$Kind, [hashtable]$Data = @{})
    $record = [ordered]@{ time = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ss.fffZ'); source = $script:RigSource; kind = $Kind }
    foreach ($key in @($Data.Keys)) { $record[$key] = $Data[$key] }
    $line = ($record | ConvertTo-Json -Compress -Depth 6) + "`n"
    $path = $script:RigPaths.Events
    for ($try = 0; $try -lt 4; $try++) {
        try {
            if ((Test-Path -LiteralPath $path) -and (Get-Item -LiteralPath $path).Length -gt 2MB) {
                Move-Item -LiteralPath $path -Destination ($path -replace '\.jsonl$', '.1.jsonl') -Force
            }
            [IO.File]::AppendAllText($path, $line, (New-Object Text.UTF8Encoding $false))
            return
        } catch { Start-Sleep -Milliseconds 120 }
    }
}

function Read-RigState {
    param([string]$Name)
    $value = Read-RigJson (Join-Path $script:RigPaths.State "$Name.json")
    if ($value -is [hashtable]) { return $value }
    return @{}
}

function Save-RigState {
    param([string]$Name, [hashtable]$Value)
    $path = Join-Path $script:RigPaths.State "$Name.json"
    $temp = "$path.$PID.tmp"
    try {
        [IO.File]::WriteAllText($temp, ($Value | ConvertTo-Json -Depth 8), (New-Object Text.UTF8Encoding $false))
        Move-Item -LiteralPath $temp -Destination $path -Force
    } catch {
        Remove-Item -LiteralPath $temp -Force -ErrorAction SilentlyContinue
    }
}

function Test-RigMaintenance {
    # maintenance.flag in the installation directory pauses every repair and
    # cleanup. A forgotten flag must not switch the watchdogs off for good, so
    # it stops counting once it is older than rig.maintenanceMaxHours.
    $flag = $script:RigPaths.Maintenance
    if (-not (Test-Path -LiteralPath $flag)) { return $false }
    $hours = 12.0
    if ($script:RigConfig -and $script:RigConfig.rig -is [hashtable] -and $script:RigConfig.rig.ContainsKey('maintenanceMaxHours')) {
        $hours = [double]$script:RigConfig.rig.maintenanceMaxHours
    }
    return (((Get-Date) - (Get-Item -LiteralPath $flag).LastWriteTime).TotalHours -lt $hours)
}

function Invoke-RigExternal {
    # Run a program with a time limit. Never throws.
    param([string]$File, [string]$Arguments = '', [int]$TimeoutSec = 20)
    $result = @{ ok = $false; timedOut = $false; code = -1; out = ''; err = '' }
    try {
        $info = New-Object System.Diagnostics.ProcessStartInfo
        $info.FileName = $File
        $info.Arguments = $Arguments
        $info.UseShellExecute = $false
        $info.RedirectStandardOutput = $true
        $info.RedirectStandardError = $true
        $info.CreateNoWindow = $true
        $process = New-Object System.Diagnostics.Process
        $process.StartInfo = $info
        [void]$process.Start()
        $out = $process.StandardOutput.ReadToEndAsync()
        $err = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit($TimeoutSec * 1000)) {
            try { $process.Kill() } catch { }
            $result.timedOut = $true
            $result.err = "timed out after $TimeoutSec s"
            return $result
        }
        $process.WaitForExit()
        $result.code = $process.ExitCode
        $result.ok = ($process.ExitCode -eq 0)
        $result.out = [string]$out.Result
        $result.err = [string]$err.Result
    } catch {
        $result.err = $_.Exception.Message
    }
    return $result
}

function Get-RigLockHolders {
    # The fixture locks of the hardware harness (rig_lock in software/scripts/hil):
    # "<lock>.holder" names the process that holds a fixture, "<lock>.preempt" a
    # pull-request run that is waiting for it. Read-only: never touches a lock file.
    param([hashtable]$Config)
    $found = @()
    foreach ($directory in @($Config.rig.lockDirs)) {
        if (-not $directory -or -not (Test-Path -LiteralPath $directory)) { continue }
        foreach ($file in @(Get-ChildItem -LiteralPath $directory -File -ErrorAction SilentlyContinue | Where-Object { $_.Name -match '\.(holder|preempt)$' })) {
            $record = Read-RigJson $file.FullName
            $entry = @{ file = $file.FullName; lock = $file.BaseName; kind = $file.Extension.TrimStart('.'); pid = 0; owner = ''; alive = $false
                ageMinutes = ((Get-Date) - $file.LastWriteTime).TotalMinutes }
            if ($record -is [hashtable]) {
                if ($record.ContainsKey('pid') -and $record.pid) { $entry.pid = [int]$record.pid }
                if ($record.ContainsKey('owner')) { $entry.owner = [string]$record.owner }
            }
            if ($entry.pid -gt 0 -and (Get-Process -Id $entry.pid -ErrorAction SilentlyContinue)) { $entry.alive = $true }
            $found += $entry
        }
    }
    return $found
}

function Get-RigBusy {
    # A hardware job owns the rig when a fixture lock has a live holder, a
    # pull-request run is waiting for one, a runner job is executing or the
    # release queue has a job on file.
    param([hashtable]$Config)
    $reasons = @()
    foreach ($entry in @(Get-RigLockHolders -Config $Config)) {
        if ($entry.kind -eq 'holder') {
            if ($entry.alive) { $reasons += ('fixture lock held: {0} (pid {1}, {2})' -f $entry.lock, $entry.pid, $entry.owner) }
            elseif ($entry.pid -eq 0 -and $entry.ageMinutes -lt 10) { $reasons += ('fixture lock holder being written: {0}' -f $entry.lock) }
        } elseif ($entry.ageMinutes -lt 15) {
            $reasons += ('pull-request run waiting for {0}' -f $entry.lock)
        }
    }
    foreach ($name in @($Config.rig.busyProcesses)) {
        if ($name -and (Get-Process -Name $name -ErrorAction SilentlyContinue)) { $reasons += "job process running: $name" }
    }
    foreach ($path in @($Config.rig.busyFiles)) {
        if ($path -and (Test-Path -LiteralPath $path)) { $reasons += "job on file: $path" }
    }
    return @{ busy = ($reasons.Count -gt 0); reasons = @($reasons) }
}

# ---------------------------------------------------------------- network logic

function Get-TailscaleVerdict {
    param([hashtable]$Facts)
    if (-not $Facts.tsInstalled) { return 'healthy' }
    if ($Facts.tsService -ne 'Running') { return 'tailscale-service-stopped' }
    switch ([string]$Facts.tsBackend) {
        'Running' { if ($Facts.tsOnline -eq $false) { return 'tailscale-offline' } else { return 'healthy' } }
        'Stopped' { return 'tailscale-stopped' }
        'NeedsLogin' { return 'tailscale-needs-login' }
        'NeedsMachineAuth' { return 'tailscale-needs-login' }
        default { return 'tailscale-not-ready' }
    }
}

function Get-NetworkVerdict {
    # Facts: internet, dns, wifiPresent, wifiEnabled, wlanService, wifiConnected,
    # hasAddress, gatewayReachable, tsInstalled, tsService, tsBackend, tsOnline.
    # The first broken layer names the fault; a working internet path (through
    # any adapter, a cable included) outranks the state of the Wi-Fi adapter.
    param([hashtable]$Facts)
    if ($Facts.internet) {
        if (-not $Facts.dns) { return 'dns-broken' }
        return (Get-TailscaleVerdict $Facts)
    }
    if (-not $Facts.wifiPresent) { return 'adapter-missing' }
    if (-not $Facts.wifiEnabled) { return 'adapter-disabled' }
    if ($Facts.wlanService -and $Facts.wlanService -ne 'Running') { return 'wlan-service-stopped' }
    if (-not $Facts.wifiConnected) { return 'wifi-disconnected' }
    if (-not $Facts.hasAddress) { return 'no-address' }
    if (-not $Facts.gatewayReachable) { return 'gateway-unreachable' }
    return 'no-internet'
}

function Get-VerdictCategory {
    param([string]$Verdict)
    switch -Regex ($Verdict) {
        '^healthy$' { return 'healthy' }
        '^(adapter-missing|adapter-disabled|wlan-service-stopped|wifi-disconnected|no-address|gateway-unreachable)$' { return 'link' }
        '^no-internet$' { return 'upstream' }
        '^dns-broken$' { return 'dns' }
        '^tailscale-' { return 'tailscale' }
    }
    return 'unknown'
}

function Get-RepairLadder {
    # verdict, step, minAge (seconds the fault has lasted), cooldown (seconds
    # before the same step runs again). Each minute the most escalated step that
    # is due runs; cooldowns make the lower steps repeat in between, for as long
    # as the fault lasts. Nothing here gives up.
    return @(
        @{ verdict = 'wifi-disconnected';   step = 'reconnect-wifi';        minAge = 0;    cooldown = 50 }
        @{ verdict = 'wifi-disconnected';   step = 'restart-adapter';       minAge = 240;  cooldown = 600 }
        @{ verdict = 'wifi-disconnected';   step = 'restart-wlan-service';  minAge = 480;  cooldown = 1200 }
        @{ verdict = 'wifi-disconnected';   step = 'reload-driver';         minAge = 720;  cooldown = 1800 }
        @{ verdict = 'wifi-disconnected';   step = 'reboot';                minAge = 1800; cooldown = 21600 }

        @{ verdict = 'adapter-disabled';    step = 'enable-adapter';        minAge = 0;    cooldown = 50 }
        @{ verdict = 'adapter-disabled';    step = 'reload-driver';         minAge = 300;  cooldown = 1800 }

        @{ verdict = 'adapter-missing';     step = 'rescan-devices';        minAge = 0;    cooldown = 110 }
        @{ verdict = 'adapter-missing';     step = 'reload-driver';         minAge = 120;  cooldown = 900 }
        @{ verdict = 'adapter-missing';     step = 'restart-wlan-service';  minAge = 480;  cooldown = 1200 }
        @{ verdict = 'adapter-missing';     step = 'reboot';                minAge = 1800; cooldown = 21600 }

        @{ verdict = 'wlan-service-stopped'; step = 'restart-wlan-service'; minAge = 0;    cooldown = 110 }
        @{ verdict = 'wlan-service-stopped'; step = 'reboot';               minAge = 1800; cooldown = 21600 }

        @{ verdict = 'no-address';          step = 'renew-dhcp';            minAge = 0;    cooldown = 170 }
        @{ verdict = 'no-address';          step = 'restart-adapter';       minAge = 240;  cooldown = 600 }
        @{ verdict = 'no-address';          step = 'restart-wlan-service';  minAge = 480;  cooldown = 1200 }
        @{ verdict = 'no-address';          step = 'reload-driver';         minAge = 720;  cooldown = 1800 }
        @{ verdict = 'no-address';          step = 'reboot';                minAge = 1800; cooldown = 21600 }

        @{ verdict = 'gateway-unreachable'; step = 'renew-dhcp';            minAge = 60;   cooldown = 290 }
        @{ verdict = 'gateway-unreachable'; step = 'restart-adapter';       minAge = 240;  cooldown = 600 }
        @{ verdict = 'gateway-unreachable'; step = 'restart-wlan-service';  minAge = 480;  cooldown = 1200 }
        @{ verdict = 'gateway-unreachable'; step = 'reload-driver';         minAge = 720;  cooldown = 1800 }
        @{ verdict = 'gateway-unreachable'; step = 'reboot';                minAge = 1800; cooldown = 21600 }

        # The access point answers but the internet does not: the fault is
        # upstream, or the adapter joined a network without internet. Go back to
        # the network that worked last, then only refresh this machine's own
        # lease and association.
        @{ verdict = 'no-internet';         step = 'reconnect-wifi';        minAge = 120;  cooldown = 1200 }
        @{ verdict = 'no-internet';         step = 'renew-dhcp';            minAge = 300;  cooldown = 900 }
        @{ verdict = 'no-internet';         step = 'restart-adapter';       minAge = 900;  cooldown = 1800 }

        @{ verdict = 'dns-broken';          step = 'flush-dns';             minAge = 0;    cooldown = 290 }
        @{ verdict = 'dns-broken';          step = 'renew-dhcp';            minAge = 300;  cooldown = 900 }
        @{ verdict = 'dns-broken';          step = 'restart-tailscale';     minAge = 600;  cooldown = 1800 }

        @{ verdict = 'tailscale-service-stopped'; step = 'start-tailscale-service'; minAge = 0;   cooldown = 50 }
        @{ verdict = 'tailscale-stopped';         step = 'tailscale-up';            minAge = 0;   cooldown = 110 }
        @{ verdict = 'tailscale-offline';         step = 'restart-tailscale';       minAge = 300; cooldown = 900 }
        @{ verdict = 'tailscale-not-ready';       step = 'restart-tailscale';       minAge = 300; cooldown = 900 }
        # tailscale-needs-login has no row: only a person can sign in again.
    )
}

function Select-RepairStep {
    # Returns the ladder row to run now, or $null when nothing is due.
    # StepTimes maps step name to the epoch second it last ran.
    param([string]$Verdict, [long]$AgeSec, [hashtable]$StepTimes, [long]$Now)
    $best = $null
    foreach ($row in (Get-RepairLadder)) {
        if ($row.verdict -ne $Verdict -or $AgeSec -lt $row.minAge) { continue }
        $last = 0
        if ($StepTimes -and $StepTimes.ContainsKey($row.step) -and $StepTimes[$row.step]) { $last = [long]$StepTimes[$row.step] }
        if ($last -gt 0 -and ($Now - $last) -lt $row.cooldown) { continue }
        if ($null -eq $best -or $row.minAge -gt $best.minAge) { $best = $row }
    }
    return $best
}

function Get-LowerSteps {
    # Every step short of a restart that the ladder holds for this fault.
    param([string]$Verdict)
    return @(Get-RepairLadder | Where-Object { $_.verdict -eq $Verdict -and $_.step -ne 'reboot' } | ForEach-Object { $_.step })
}

function Test-RebootAllowed {
    # A restart is the last rung and the only one that can hurt a job or the
    # OSSM, so every condition must hold. Returns @{ allowed; reason }.
    param(
        [hashtable]$Config, [string]$Verdict, [bool]$Maintenance, [bool]$Busy,
        [double]$UptimeMin, [bool]$LowerStepsTried, [long[]]$RebootTimes,
        [bool]$TargetNetworkVisible, [long]$Now
    )
    $network = $Config.network
    if (-not $network.allowReboot) { return @{ allowed = $false; reason = 'restart is switched off (network.allowReboot)' } }
    if ($Maintenance) { return @{ allowed = $false; reason = 'maintenance flag is set' } }
    if ($Busy) { return @{ allowed = $false; reason = 'a hardware job or fixture lock is active' } }
    if ($UptimeMin -lt [double]$network.rebootMinUptimeMinutes) { return @{ allowed = $false; reason = 'the machine started too recently' } }
    if (-not $LowerStepsTried) { return @{ allowed = $false; reason = 'the lower repair steps have not all been tried yet' } }
    $recent = @($RebootTimes | Where-Object { $_ -and ($Now - $_) -lt 86400 })
    if ($recent.Count -ge [int]$network.maxRebootsPerDay) { return @{ allowed = $false; reason = 'daily restart limit reached' } }
    $gap = [long]$network.rebootMinGapHours * 3600
    if (@($recent | Where-Object { ($Now - $_) -lt $gap }).Count -gt 0) { return @{ allowed = $false; reason = 'a restart was already made recently' } }
    # With the adapter or the WLAN service gone the air cannot be scanned at all.
    if (@('adapter-missing', 'wlan-service-stopped') -notcontains $Verdict -and -not $TargetNetworkVisible) {
        return @{ allowed = $false; reason = 'the Wi-Fi network is not on the air, so a restart cannot help' }
    }
    return @{ allowed = $true; reason = 'all restart conditions hold' }
}

# -------------------------------------------------------------- resource logic

function Get-MemoryLevel {
    param([double]$AvailableMB, [double]$CommitPct, [hashtable]$Memory)
    if ($CommitPct -ge [double]$Memory.criticalCommitPct -or $AvailableMB -lt [double]$Memory.criticalAvailableMB) { return 'critical' }
    if ($CommitPct -ge [double]$Memory.warnCommitPct -or $AvailableMB -lt [double]$Memory.warnAvailableMB) { return 'warn' }
    return 'ok'
}

function Get-DiskMode {
    param([double]$FreeGB, [hashtable]$Disk)
    if ($FreeGB -lt [double]$Disk.emergencyFreeGB) { return 'emergency' }
    if ($FreeGB -lt [double]$Disk.pressureFreeGB) { return 'pressure' }
    return 'daily'
}

function Get-ProtectedProcessIds {
    # What the memory watchdog never ends: the processes Windows and remote
    # access need (memory.protectedProcesses, by name), and everything that
    # belongs to a hardware job, the guard, the runner or a remote session with
    # all of its descendants (memory.protectedTrees by name,
    # memory.protectedCommandLines by command line, fixture lock holders by
    # process id, together with the chain of parents that started them).
    param([hashtable]$Config)
    $all = @(Get-CimInstance Win32_Process -ErrorAction SilentlyContinue)
    $children = @{}
    $parents = @{}
    foreach ($process in $all) {
        $parent = [int]$process.ParentProcessId
        $parents[[int]$process.ProcessId] = $parent
        if (-not $children.ContainsKey($parent)) { $children[$parent] = @() }
        $children[$parent] += [int]$process.ProcessId
    }
    $names = @($Config.memory.protectedProcesses | ForEach-Object { ([string]$_).ToLowerInvariant() })
    $trees = @($Config.memory.protectedTrees | ForEach-Object { ([string]$_).ToLowerInvariant() })
    $patterns = @($Config.memory.protectedCommandLines | Where-Object { $_ })
    $protected = @{}
    $roots = @($PID)
    foreach ($process in $all) {
        $id = [int]$process.ProcessId
        $base = ([IO.Path]::GetFileNameWithoutExtension([string]$process.Name)).ToLowerInvariant()
        if ($names -contains $base) { $protected[$id] = $true }
        if ($trees -contains $base) { $roots += $id; continue }
        $line = [string]$process.CommandLine
        foreach ($pattern in $patterns) { if ($line -match $pattern) { $roots += $id; break } }
    }
    foreach ($entry in @(Get-RigLockHolders -Config $Config)) {
        if ($entry.kind -ne 'holder' -or -not $entry.alive) { continue }
        $roots += [int]$entry.pid
        $id = [int]$entry.pid
        for ($depth = 0; $depth -lt 32 -and $parents.ContainsKey($id) -and $parents[$id] -gt 4; $depth++) {
            $id = $parents[$id]
            $protected[$id] = $true
        }
    }
    $queue = New-Object System.Collections.Queue
    foreach ($id in $roots) { $queue.Enqueue($id) }
    $seen = @{}
    while ($queue.Count -gt 0) {
        $id = $queue.Dequeue()
        if ($seen.ContainsKey($id)) { continue }
        $seen[$id] = $true
        $protected[$id] = $true
        if ($children.ContainsKey($id)) { foreach ($child in $children[$id]) { $queue.Enqueue($child) } }
    }
    return $protected
}

function Test-JanitorCandidate {
    # May this path be removed under this rule? Pure: the caller supplies the
    # facts. Returns @{ ok; reason }.
    param(
        [string]$FullPath, [string]$RuleRoot, [double]$AgeDays, [double]$LimitDays,
        [double]$MinAgeHours, [bool]$IsReparsePoint, [string[]]$NeverDelete
    )
    $root = $RuleRoot.TrimEnd('\') + '\'
    if (-not $FullPath.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { return @{ ok = $false; reason = 'outside the rule root' } }
    if ($FullPath -match '(^|\\)\.\.(\\|$)') { return @{ ok = $false; reason = 'relative path segment' } }
    if ($IsReparsePoint) { return @{ ok = $false; reason = 'link or junction' } }
    foreach ($pattern in @($NeverDelete)) {
        if ($pattern -and $FullPath -match $pattern) { return @{ ok = $false; reason = "protected by $pattern" } }
    }
    if ($LimitDays -lt 0) { return @{ ok = $false; reason = 'rule is off in this mode' } }
    if (($AgeDays * 24) -lt $MinAgeHours) { return @{ ok = $false; reason = 'newer than the minimum age' } }
    if ($AgeDays -lt $LimitDays) { return @{ ok = $false; reason = 'within retention' } }
    return @{ ok = $true; reason = 'older than retention' }
}

# ------------------------------------------------------- reading a checkout
#
# Rules marked keepGitWork keep a checkout that may hold work that exists
# nowhere else. The folders they cover are written by accounts that are not
# administrators, and a repository's own files can name programs for git to
# run, so the janitor (SYSTEM) never runs git or anything else there: it reads
# the files under .git and compares them with the working tree. Whatever it
# cannot read or does not understand keeps the folder.

function Read-CheckoutText {
    # A plain file as text, or $null when there is none. Throws on a link or
    # anything else that is not a plain file.
    param([string]$Path, [long]$MaxBytes = 64MB)
    if (-not [IO.File]::Exists($Path)) { return $null }
    if ([IO.File]::GetAttributes($Path) -band [IO.FileAttributes]::ReparsePoint) { throw "a link: $Path" }
    if ((New-Object IO.FileInfo $Path).Length -gt $MaxBytes) { throw "too large: $Path" }
    return [IO.File]::ReadAllText($Path, [Text.Encoding]::UTF8)
}

function Get-CheckoutFiles {
    # Every plain file below a directory inside .git, as @{ full; rel } with
    # '/' in rel. Throws on a link.
    param([string]$Directory)
    $files = @()
    if (-not [IO.Directory]::Exists($Directory)) { return $files }
    $stack = New-Object System.Collections.Stack
    $stack.Push(@{ full = $Directory; rel = '' })
    while ($stack.Count -gt 0) {
        $item = $stack.Pop()
        foreach ($entry in [IO.Directory]::EnumerateFileSystemEntries($item.full)) {
            $attributes = [IO.File]::GetAttributes($entry)
            if ($attributes -band [IO.FileAttributes]::ReparsePoint) { throw "a link: $entry" }
            $rel = [IO.Path]::GetFileName($entry)
            if ($item.rel) { $rel = $item.rel + '/' + $rel }
            if ($attributes -band [IO.FileAttributes]::Directory) { $stack.Push(@{ full = $entry; rel = $rel }) }
            else { $files += @{ full = $entry; rel = $rel } }
        }
    }
    return $files
}

function Get-CheckoutRefs {
    # What the refs under .git say: local branches (name to commit id), HEAD,
    # whether there is a stash, and every commit id a remote is known to have
    # had (held or once held by a remote-tracking ref, or brought by the last
    # fetch). Loose refs override packed ones.
    param([string]$GitDir)
    $refs = @{ heads = @{}; known = (New-Object 'System.Collections.Generic.HashSet[string]'); stash = $false; head = '' }
    $id = '([0-9a-f]{40}|[0-9a-f]{64})'
    $note = {
        param([string]$Name, [string]$Commit)
        $Commit = $Commit.ToLowerInvariant()
        if ($Name -like 'refs/heads/*') { $refs.heads[$Name] = $Commit }
        elseif ($Name -like 'refs/remotes/*') { [void]$refs.known.Add($Commit) }
        elseif ($Name -eq 'refs/stash') { $refs.stash = $true }
    }
    $packed = Read-CheckoutText (Join-Path $GitDir 'packed-refs')
    if ($packed) {
        foreach ($line in ($packed -split "`n")) { if ($line -match "^$id (refs/\S+)\s*$") { & $note $Matches[2] $Matches[1] } }
    }
    foreach ($file in @(Get-CheckoutFiles (Join-Path $GitDir 'refs'))) {
        if ($file.rel -like '*.lock') { throw 'a ref update was interrupted' }
        $text = ([string](Read-CheckoutText $file.full)).Trim()
        if ($text -match "^$id$") { & $note ('refs/' + $file.rel) $Matches[1] }
        elseif (-not $text.StartsWith('ref: ')) { throw "unreadable ref refs/$($file.rel)" }
    }
    foreach ($file in @(Get-CheckoutFiles ([IO.Path]::Combine($GitDir, 'logs', 'refs', 'remotes')))) {
        foreach ($line in ([string](Read-CheckoutText $file.full) -split "`n")) {
            if ($line -match "^$id $id ") {
                foreach ($commit in $Matches[1], $Matches[2]) { if ($commit -notmatch '^0+$') { [void]$refs.known.Add($commit.ToLowerInvariant()) } }
            }
        }
    }
    if (Test-Path -LiteralPath ([IO.Path]::Combine($GitDir, 'logs', 'refs', 'stash'))) { $refs.stash = $true }
    $fetched = Read-CheckoutText (Join-Path $GitDir 'FETCH_HEAD')
    if ($fetched) {
        foreach ($line in ($fetched -split "`n")) { if ($line -match "^$id\t") { [void]$refs.known.Add($Matches[1].ToLowerInvariant()) } }
    }
    $head = Read-CheckoutText (Join-Path $GitDir 'HEAD')
    if ($null -eq $head) { throw 'no HEAD' }
    $refs.head = $head.Trim()
    return $refs
}

function Read-BigEndian {
    param([byte[]]$Bytes, [int]$At, [int]$Size = 4)
    $value = [long]0
    for ($k = 0; $k -lt $Size; $k++) { $value = $value * 256 + $Bytes[$At + $k] }
    return $value
}

function Read-CheckoutIndex {
    # Git's record of the tracked files (.git/index, versions 2 to 4): each
    # entry's path, mode, size, modification time and flags, and whether its
    # cached tree is whole. Staging a change breaks the cached tree until the
    # next commit or checkout. Throws on anything else (a split or sparse
    # index, a damaged file), so the caller keeps the folder.
    param([string]$Path, [int]$HashBytes)
    if ([IO.File]::GetAttributes($Path) -band [IO.FileAttributes]::ReparsePoint) { throw 'the index is a link' }
    $bytes = [IO.File]::ReadAllBytes($Path)
    $end = $bytes.Length - $HashBytes
    if ($end -lt 12 -or [Text.Encoding]::ASCII.GetString($bytes, 0, 4) -ne 'DIRC') { throw 'not an index' }
    $version = Read-BigEndian $bytes 4
    $count = Read-BigEndian $bytes 8
    if ($version -lt 2 -or $version -gt 4) { throw "index version $version" }
    if ($count -gt $bytes.Length) { throw 'damaged index' }
    $entries = New-Object 'System.Collections.Generic.List[object]'
    $at = 12
    $previous = New-Object byte[] 0
    for ($i = 0; $i -lt $count; $i++) {
        $start = $at
        $flagsAt = $start + 40 + $HashBytes
        if ($flagsAt + 2 -gt $end) { throw 'damaged index' }
        $flags = Read-BigEndian $bytes $flagsAt 2
        $nameAt = $flagsAt + 2
        $extended = 0
        if ($flags -band 0x4000) {
            if ($version -lt 3) { throw 'damaged index' }
            $extended = Read-BigEndian $bytes $nameAt 2
            $nameAt += 2
        }
        $kept = 0
        if ($version -eq 4) {
            # Version 4 stores a path as how many bytes of the previous one to drop, then the rest.
            $c = [int]$bytes[$nameAt]; $nameAt++
            $drop = $c -band 127
            while ($c -band 128) { $c = [int]$bytes[$nameAt]; $nameAt++; $drop = ($drop + 1) * 128 + ($c -band 127) }
            if ($drop -gt $previous.Length) { throw 'damaged index' }
            $kept = $previous.Length - $drop
        }
        if ($nameAt -ge $end) { throw 'damaged index' }
        $stop = [Array]::IndexOf($bytes, [byte]0, $nameAt, $end - $nameAt)
        if ($stop -lt 0) { throw 'damaged index' }
        $name = New-Object byte[] ($kept + $stop - $nameAt)
        [Array]::Copy($previous, 0, $name, 0, $kept)
        [Array]::Copy($bytes, $nameAt, $name, $kept, $stop - $nameAt)
        $previous = $name
        if ($version -eq 4) { $at = $stop + 1 }
        else { $at = $start + ((($nameAt - $start) + ($stop - $nameAt) + 8) -band -8) }
        $entries.Add(@{
            path = [Text.Encoding]::UTF8.GetString($name)
            sec = Read-BigEndian $bytes ($start + 8); nsec = Read-BigEndian $bytes ($start + 12)
            mode = Read-BigEndian $bytes ($start + 24); size = Read-BigEndian $bytes ($start + 36)
            stage = ($flags -shr 12) -band 3
            skipWorktree = [bool]($extended -band 0x4000); intentToAdd = [bool]($extended -band 0x2000)
        })
    }
    $treeWhole = $false
    while ($at + 8 -le $end) {
        $signature = [Text.Encoding]::ASCII.GetString($bytes, $at, 4)
        $data = $at + 8
        $size = Read-BigEndian $bytes ($at + 4)
        if ($data + $size -gt $end) { throw 'damaged index' }
        if ($signature -ceq 'TREE' -and $size -gt 0) {
            # The root comes first: an empty path, then "<entries> <subtrees>"; -1 entries once something was staged.
            $line = [Array]::IndexOf($bytes, [byte]10, $data, $size)
            $treeWhole = ($bytes[$data] -eq 0 -and $line -gt $data -and
                [Text.Encoding]::ASCII.GetString($bytes, $data + 1, $line - $data - 1) -match '^\d+ \d+$')
        } elseif ($signature -cmatch '^[a-z]') {
            throw "index extension $signature"   # git itself must understand these (a split or sparse index)
        }
        $at = $data + $size
    }
    if ($at -ne $end) { throw 'damaged index' }
    return @{ entries = $entries; treeWhole = $treeWhole }
}

function ConvertTo-IgnoreRule {
    # One line of a .gitignore file as @{ regex; negate; dirOnly; anchored },
    # or $null for a blank line or a comment. Matching is case-sensitive. A
    # pattern this cannot translate ignores nothing, or re-includes everything
    # when it is negated, so a doubt counts a file as work.
    param([string]$Line)
    $text = $Line.TrimEnd("`r")
    while ($text.EndsWith(' ') -and -not $text.EndsWith('\ ')) { $text = $text.Substring(0, $text.Length - 1) }
    if (-not $text -or $text.StartsWith('#')) { return $null }
    $rule = @{ negate = $false; dirOnly = $false; anchored = $false; regex = $null }
    if ($text.StartsWith('!')) { $rule.negate = $true; $text = $text.Substring(1) }
    if ($text.EndsWith('/')) { $rule.dirOnly = $true; $text = $text.Substring(0, $text.Length - 1) }
    $rule.anchored = $text.Contains('/')
    if ($text.StartsWith('/')) { $text = $text.Substring(1) }
    $pattern = ConvertFrom-GitWildcard $text
    if ($pattern) { try { $rule.regex = New-Object regex ($pattern, [Text.RegularExpressions.RegexOptions]::CultureInvariant) } catch { $rule.regex = $null } }
    if ($null -eq $rule.regex) {
        if (-not $rule.negate -or -not $text) { return $null }
        $rule.regex = New-Object regex '^'
        $rule.dirOnly = $false
    }
    return $rule
}

function ConvertFrom-GitWildcard {
    # A gitignore pattern as an anchored regular expression over '/'-separated
    # paths, or $null when it uses what this does not translate.
    param([string]$Pattern)
    if (-not $Pattern) { return $null }
    $out = New-Object Text.StringBuilder '^'
    $n = $Pattern.Length
    $i = 0
    while ($i -lt $n) {
        $c = $Pattern[$i]
        if ($c -eq '*') {
            $j = $i
            while ($j -lt $n -and $Pattern[$j] -eq '*') { $j++ }
            $wholeSegment = ($j - $i -ge 2) -and ($i -eq 0 -or $Pattern[$i - 1] -eq '/') -and ($j -eq $n -or $Pattern[$j] -eq '/')
            if (-not $wholeSegment) { [void]$out.Append('[^/]*') }
            elseif ($j -eq $n) { [void]$out.Append('.*') }
            else { [void]$out.Append('(?:.*/)?'); $j++ }
            $i = $j
        } elseif ($c -eq '?') {
            [void]$out.Append('[^/]'); $i++
        } elseif ($c -eq '\') {
            if ($i + 1 -ge $n) { return $null }
            [void]$out.Append([regex]::Escape([string]$Pattern[$i + 1])); $i += 2
        } elseif ($c -eq '[') {
            $j = $i + 1
            $negated = $false
            if ($j -lt $n -and ($Pattern[$j] -eq '!' -or $Pattern[$j] -eq '^')) { $negated = $true; $j++ }
            $set = New-Object Text.StringBuilder
            $first = $true
            $closed = $false
            while ($j -lt $n) {
                $ch = $Pattern[$j]
                if ($ch -eq ']' -and -not $first) { $closed = $true; break }
                $first = $false
                if ($ch -eq '[' -and $j + 1 -lt $n -and $Pattern[$j + 1] -eq ':') { return $null }
                if ($ch -eq '\') { $j++; if ($j -ge $n) { return $null }; $ch = $Pattern[$j] }
                [void]$set.Append(('\u{0:X4}' -f [int][char]$ch))
                if ($j + 2 -lt $n -and $Pattern[$j + 1] -eq '-' -and $Pattern[$j + 2] -ne ']') {
                    if ($Pattern[$j + 2] -eq '\' -or $Pattern[$j + 2] -eq '[') { return $null }
                    [void]$set.Append(('-\u{0:X4}' -f [int][char]$Pattern[$j + 2]))
                    $j += 2
                }
                $j++
            }
            if (-not $closed) { return $null }
            if ($negated) { [void]$out.Append('[^/' + $set.ToString() + ']') }
            else { [void]$out.Append('(?!/)[' + $set.ToString() + ']') }
            $i = $j + 1
        } else {
            [void]$out.Append([regex]::Escape([string]$c)); $i++
        }
    }
    [void]$out.Append('$')
    return $out.ToString()
}

function Test-CheckoutIgnored {
    # Does git ignore this untracked path? Lists holds @{ base; rules }:
    # .git/info/exclude first, then the .gitignore files from the top of the
    # checkout down to the path's own directory. The deepest list with a
    # matching pattern decides, and within it the last matching pattern.
    param([object[]]$Lists, [string]$RelPath, [bool]$IsDirectory)
    $name = $RelPath.Substring($RelPath.LastIndexOf('/') + 1)
    for ($k = $Lists.Count - 1; $k -ge 0; $k--) {
        $list = $Lists[$k]
        $local = $RelPath
        if ($list.base) { $local = $RelPath.Substring($list.base.Length + 1) }
        for ($r = $list.rules.Count - 1; $r -ge 0; $r--) {
            $rule = $list.rules[$r]
            if ($rule.dirOnly -and -not $IsDirectory) { continue }
            $subject = $name
            if ($rule.anchored) { $subject = $local }
            if ($rule.regex.IsMatch($subject)) { return (-not $rule.negate) }
        }
    }
    return $false
}

function Read-IgnoreList {
    param([string]$Path, [string]$Base)
    $text = Read-CheckoutText $Path 1MB
    if ($null -eq $text) { return $null }
    $rules = @(foreach ($line in ($text -split "`n")) { ConvertTo-IgnoreRule $line })
    return @{ base = $Base; rules = @($rules | Where-Object { $_ }) }
}

function Find-UntrackedFile {
    # The first file of the working tree that the index does not list and no
    # ignore rule covers, or ''. Links are not followed; an ignored directory
    # is not entered, as git does not look into one either.
    param([string]$Root, $Tracked, [object[]]$Lists)
    $stack = New-Object System.Collections.Stack
    $stack.Push(@{ full = $Root; rel = ''; lists = $Lists })
    while ($stack.Count -gt 0) {
        $item = $stack.Pop()
        $lists = @($item.lists)
        $own = Read-IgnoreList (Join-Path $item.full '.gitignore') $item.rel
        if ($own) { $lists += $own }
        foreach ($entry in [IO.Directory]::EnumerateFileSystemEntries($item.full)) {
            $name = [IO.Path]::GetFileName($entry)
            if (-not $item.rel -and $name -eq '.git') { continue }
            $attributes = [IO.File]::GetAttributes($entry)
            if ($attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
            $rel = $name
            if ($item.rel) { $rel = $item.rel + '/' + $name }
            if ($attributes -band [IO.FileAttributes]::Directory) {
                if (-not (Test-CheckoutIgnored -Lists $lists -RelPath $rel -IsDirectory $true)) { $stack.Push(@{ full = $entry; rel = $rel; lists = $lists }) }
            } elseif (-not $Tracked.Contains($rel) -and -not (Test-CheckoutIgnored -Lists $lists -RelPath $rel -IsDirectory $false)) {
                return $rel
            }
        }
    }
    return ''
}

function Get-CheckoutWorkAtRisk {
    # Why a directory may hold work that exists nowhere else, or '' when it is
    # no checkout or its files show a clean one whose commits a remote has.
    # Reads files only and never runs anything. In order, a checkout is kept
    # when:
    #   - .git is not a plain directory (a file there points at a repository
    #     elsewhere: a linked worktree or a submodule);
    #   - a merge, rebase, cherry-pick, revert or bisect is in progress, a git
    #     command was interrupted, or other worktrees or submodule
    #     repositories hang off it;
    #   - it holds a stash;
    #   - a local branch, or a detached HEAD, is at a commit no remote is known
    #     to have had (no remote-tracking ref holds or held it, and the last
    #     fetch did not bring it), or HEAD names a branch without a commit;
    #   - the index shows something staged (its cached tree is not whole) or
    #     in conflict;
    #   - a tracked file is missing, differs in size or modification time from
    #     what the index recorded, or was written after the index;
    #   - any other file is not ignored by the checkout's .gitignore files or
    #     .git/info/exclude;
    #   - anything of the above cannot be read or is not understood.
    param([string]$Path)
    $gitDir = Join-Path $Path '.git'
    try {
        if (-not ([IO.Directory]::Exists($gitDir) -or [IO.File]::Exists($gitDir))) { return '' }
        $attributes = [IO.File]::GetAttributes($gitDir)
        if (-not ($attributes -band [IO.FileAttributes]::Directory) -or ($attributes -band [IO.FileAttributes]::ReparsePoint)) {
            return '.git is not a plain directory'
        }
        foreach ($name in 'MERGE_HEAD', 'CHERRY_PICK_HEAD', 'REVERT_HEAD', 'BISECT_LOG', 'rebase-merge', 'rebase-apply', 'sequencer', 'index.lock') {
            if (Test-Path -LiteralPath (Join-Path $gitDir $name)) { return "a git operation is unfinished ($name)" }
        }
        foreach ($name in 'worktrees', 'modules', 'reftable') {
            if (Test-Path -LiteralPath (Join-Path $gitDir $name)) { return "other repositories or refs hang off it ($name)" }
        }
        $refs = Get-CheckoutRefs $gitDir
        if ($refs.stash) { return 'holds a stash' }
        foreach ($branch in @($refs.heads.Keys | Sort-Object)) {
            if (-not $refs.known.Contains($refs.heads[$branch])) { return ('branch {0} has commits on no remote' -f $branch.Substring(11)) }
        }
        if ($refs.head.StartsWith('ref: ')) {
            $target = $refs.head.Substring(5).Trim()
            if (-not $refs.heads.ContainsKey($target)) { return 'HEAD names a branch without a commit' }
            $headId = $refs.heads[$target]
        } elseif ($refs.head -match '^([0-9a-f]{40}|[0-9a-f]{64})$') {
            $headId = $refs.head.ToLowerInvariant()
            if (-not $refs.known.Contains($headId)) { return 'HEAD is at a commit on no remote' }
        } else {
            return 'HEAD cannot be read'
        }

        $comparer = [StringComparer]::Ordinal
        if ([IO.Path]::DirectorySeparatorChar -eq '\') { $comparer = [StringComparer]::OrdinalIgnoreCase }
        $tracked = New-Object 'System.Collections.Generic.HashSet[string]' $comparer
        $indexPath = Join-Path $gitDir 'index'
        if ([IO.Directory]::Exists($indexPath)) { return 'the index cannot be read' }
        if ([IO.File]::Exists($indexPath)) {
            $index = Read-CheckoutIndex -Path $indexPath -HashBytes ($headId.Length / 2)
            if (-not $index.treeWhole) { return 'the index shows staged changes' }
            $indexWritten = [IO.File]::GetLastWriteTimeUtc($indexPath)
            $epochTicks = (New-Object datetime 1970, 1, 1, 0, 0, 0, ([DateTimeKind]::Utc)).Ticks
            foreach ($entry in $index.entries) {
                if ($entry.stage -ne 0) { return 'a merge conflict is unresolved' }
                if ($entry.intentToAdd) { return 'a new file is marked to be added' }
                $type = $entry.mode -band 0xF000
                if ($type -eq 0x4000) { return 'the index is sparse' }
                if ($entry.path -match '(^|/)\.\.?(/|$)|^/|\\|:') { return 'the index names a path outside the checkout' }
                [void]$tracked.Add($entry.path)
                if ($entry.skipWorktree -or $type -eq 0xE000) { continue }   # not checked out, or a submodule (its files count as untracked)
                $file = New-Object IO.FileInfo ([IO.Path]::Combine($Path, $entry.path))
                if (-not $file.Exists) { return ('a tracked file is missing: {0}' -f $entry.path) }
                $remainder = [long]0
                $seconds = [Math]::DivRem($file.LastWriteTimeUtc.Ticks - $epochTicks, [long]10000000, [ref]$remainder)
                if ($file.Length % [long]4294967296 -ne $entry.size -or $seconds -ne $entry.sec -or
                    ($entry.nsec -ne 0 -and [Math]::Floor($entry.nsec / 100) -ne $remainder)) {
                    return ('a tracked file changed: {0}' -f $entry.path)
                }
                if ($file.LastWriteTimeUtc -gt $indexWritten) { return ('a tracked file was written after the index: {0}' -f $entry.path) }
            }
        }
        $lists = @()
        $exclude = Read-IgnoreList ([IO.Path]::Combine($gitDir, 'info', 'exclude')) ''
        if ($exclude) { $lists += $exclude }
        $untracked = Find-UntrackedFile -Root $Path -Tracked $tracked -Lists $lists
        if ($untracked) { return ('a file git does not track: {0}' -f $untracked) }
        return ''
    } catch {
        return ('cannot be read: {0}' -f $_.Exception.Message)
    }
}
