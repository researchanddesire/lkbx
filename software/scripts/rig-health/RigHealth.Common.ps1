# Shared helpers and decision logic for the Test Rig health watchdogs.
# Windows PowerShell 5.1. Dot-source it, then call Initialize-RigHealth.
#
# Everything that decides (Get-NetworkVerdict, Select-RepairStep, Test-RebootAllowed,
# Get-MemoryLevel, Get-DiskMode, Test-JanitorCandidate) is a pure function of its
# arguments, so Test-RigHealth.ps1 exercises it without touching the machine.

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
