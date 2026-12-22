# Watches memory and disk space on the Test Rig. Runs every two minutes as
# SYSTEM from the "RAD Rig Health Resources" scheduled task.
#
# Memory: when Windows is close to its commit limit it first ends the programs
# the host lists as expendable (memory.expendableProcesses), then one runaway
# process, never anything that belongs to a hardware job, the guard, the runner
# or the remote-access services. Every warning records the largest processes,
# so the next "it ran out of RAM" has a name attached.
#
# Disk: below disk.pressureFreeGB it runs the janitor with shorter retention,
# below disk.emergencyFreeGB with the shortest.
param(
    [string]$Root = $PSScriptRoot,
    [switch]$DryRun
)
$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'RigHealth.Common.ps1')
$Config = Initialize-RigHealth -Root $Root -Source 'resources'

function Get-TopProcesses {
    param([int]$Count = 8)
    return @(Get-Process -ErrorAction SilentlyContinue | Sort-Object PrivateMemorySize64 -Descending | Select-Object -First $Count |
        ForEach-Object { @{ name = $_.Name; pid = $_.Id; privateMB = [int]($_.PrivateMemorySize64 / 1MB) } })
}

function Stop-ExpendableProcesses {
    # A program the host calls expendable is still left alone while it belongs to a job.
    $stopped = @()
    $protected = Get-ProtectedProcessIds -Config $Config
    foreach ($name in @($Config.memory.expendableProcesses)) {
        if (-not $name) { continue }
        $found = @(Get-Process -Name $name -ErrorAction SilentlyContinue | Where-Object { -not $protected.ContainsKey([int]$_.Id) })
        if ($found.Count -eq 0) { continue }
        $megabytes = [int](($found | Measure-Object PrivateMemorySize64 -Sum).Sum / 1MB)
        if (-not $DryRun) { $found | Stop-Process -Force -ErrorAction SilentlyContinue }
        $stopped += @{ name = $name; count = $found.Count; privateMB = $megabytes }
    }
    return $stopped
}

function Stop-RunawayProcess {
    $limit = [double]$Config.memory.runawayPrivateMB
    $protected = Get-ProtectedProcessIds -Config $Config
    $candidate = Get-Process -ErrorAction SilentlyContinue | Where-Object { $_.Id -gt 4 -and -not $protected.ContainsKey([int]$_.Id) } |
        Sort-Object PrivateMemorySize64 -Descending | Select-Object -First 1
    if (-not $candidate -or ($candidate.PrivateMemorySize64 / 1MB) -lt $limit) { return $null }
    $record = @{ name = $candidate.Name; pid = $candidate.Id; privateMB = [int]($candidate.PrivateMemorySize64 / 1MB) }
    if (-not $DryRun) { Stop-Process -Id $candidate.Id -Force -ErrorAction SilentlyContinue }
    return $record
}

function Start-Janitor {
    # The janitor has its own task and time limit and picks its retention from the
    # free space, so this watchdog is back on memory two minutes from now.
    param([string]$Why)
    $state.lastJanitorAt = $now
    Save-RigState 'resources' $state
    $started = 'scheduled task'
    try {
        Start-ScheduledTask -TaskName 'RAD Rig Health Janitor' -ErrorAction Stop
    } catch {
        $started = 'direct'
        $janitor = Join-Path $PSScriptRoot 'Invoke-Janitor.ps1'
        Start-Process -FilePath 'powershell.exe' -WindowStyle Hidden -ArgumentList ('-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "{0}" -Root "{1}" -Mode Auto' -f $janitor, $Root)
    }
    Write-RigEvent 'disk-janitor-start' @{ why = $Why; freeGB = $freeGB; how = $started }
}

# ------------------------------------------------------------------------ run

$now = Get-RigEpoch
$state = Read-RigState 'resources'
foreach ($key in 'memoryLevel', 'diskMode') { if (-not $state.ContainsKey($key)) { $state[$key] = '' } }
foreach ($key in 'criticalRuns', 'lastSampleAt', 'lastWarnAt', 'lastJanitorAt', 'lastReliefAt') { if (-not $state.ContainsKey($key)) { $state[$key] = 0 } }
$maintenance = Test-RigMaintenance

$os = Get-CimInstance Win32_OperatingSystem
$availableMB = [double]$os.FreePhysicalMemory / 1KB
$commitLimitMB = [double]$os.TotalVirtualMemorySize / 1KB
$commitMB = $commitLimitMB - ([double]$os.FreeVirtualMemory / 1KB)
$commitPct = if ($commitLimitMB -gt 0) { [math]::Round(100 * $commitMB / $commitLimitMB, 1) } else { 0 }
$level = Get-MemoryLevel -AvailableMB $availableMB -CommitPct $commitPct -Memory $Config.memory

$drive = [string]$Config.disk.drive
$volume = Get-CimInstance Win32_LogicalDisk -Filter ("DeviceID='{0}'" -f $drive) -ErrorAction SilentlyContinue
$freeGB = if ($volume) { [math]::Round([double]$volume.FreeSpace / 1GB, 1) } else { -1 }
$diskMode = if ($freeGB -ge 0) { Get-DiskMode -FreeGB $freeGB -Disk $Config.disk } else { 'daily' }

$memoryFacts = @{ availableMB = [int]$availableMB; commitMB = [int]$commitMB; commitLimitMB = [int]$commitLimitMB; commitPct = $commitPct }

# A sample every half hour keeps a trend on file for the next investigation.
if (($now - [long]$state.lastSampleAt) -ge [int]$Config.memory.sampleEverySeconds) {
    Write-RigEvent 'sample' @{ memory = $memoryFacts; freeGB = $freeGB; top = (Get-TopProcesses -Count 5) }
    $state.lastSampleAt = $now
}

if ($level -ne 'ok') {
    if ($state.memoryLevel -ne $level -or ($now - [long]$state.lastWarnAt) -ge 1800) {
        Write-RigEvent "memory-$level" @{ memory = $memoryFacts; top = (Get-TopProcesses -Count 10) }
        $state.lastWarnAt = $now
    }
} elseif ($state.memoryLevel -and $state.memoryLevel -ne 'ok') {
    Write-RigEvent 'memory-recovered' @{ memory = $memoryFacts; was = $state.memoryLevel }
}

if ($level -eq 'critical') {
    $state.criticalRuns = [int]$state.criticalRuns + 1
    $urgent = ($commitPct -ge [double]$Config.memory.urgentCommitPct)
    if (($state.criticalRuns -ge 2 -or $urgent) -and -not $maintenance) {
        $stopped = @(Stop-ExpendableProcesses)
        if ($stopped.Count -gt 0) {
            Write-RigEvent 'memory-relief' @{ action = 'ended expendable programs'; stopped = $stopped; memory = $memoryFacts; dryRun = [bool]$DryRun }
            $state.lastReliefAt = $now
        } elseif ($urgent -or $state.criticalRuns -ge 3) {
            $runaway = Stop-RunawayProcess
            if ($runaway) {
                Write-RigEvent 'memory-relief' @{ action = 'ended the largest unprotected process'; stopped = @($runaway); memory = $memoryFacts; dryRun = [bool]$DryRun }
                $state.lastReliefAt = $now
            } elseif (($now - [long]$state.lastReliefAt) -ge 1800) {
                Write-RigEvent 'memory-no-relief' @{ note = 'Nothing expendable is running and no unprotected process is over the runaway limit.'; memory = $memoryFacts; top = (Get-TopProcesses -Count 10) }
                $state.lastReliefAt = $now
            }
        }
    }
} else {
    $state.criticalRuns = 0
}

if ($diskMode -ne 'daily') {
    $wait = if ($diskMode -eq 'emergency') { 600 } else { 3600 }
    if ($state.diskMode -ne $diskMode) { Write-RigEvent "disk-$diskMode" @{ drive = $drive; freeGB = $freeGB } }
    if (($now - [long]$state.lastJanitorAt) -ge $wait -and -not $maintenance -and -not $DryRun) {
        Start-Janitor -Why "free space is below the $diskMode limit"
    }
} else {
    if ($state.diskMode -and $state.diskMode -ne 'daily') {
        Write-RigEvent 'disk-recovered' @{ drive = $drive; freeGB = $freeGB; was = $state.diskMode }
    }
    # The daily run leaves some rules alone while a hardware job is active. Finish it once the rig is free.
    $last = Read-RigState 'janitor-status'
    if ($last.ContainsKey('waitingForIdle') -and $last.waitingForIdle -and ($now - [long]$state.lastJanitorAt) -ge 3600 -and
        -not $maintenance -and -not $DryRun -and -not (Get-RigBusy -Config $Config).busy) {
        Start-Janitor -Why 'rules waited for a hardware job to end'
    }
}

$state.memoryLevel = $level
$state.diskMode = $diskMode
Save-RigState 'resources' $state
Save-RigState 'resources-status' @{
    time = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'); epoch = $now
    memoryLevel = $level; memory = $memoryFacts; drive = $drive; freeGB = $freeGB; diskMode = $diskMode; maintenance = $maintenance
}
if ($DryRun) { "memory=$level commit=$commitPct% available=$([int]$availableMB) MB; $drive free=$freeGB GB ($diskMode)" }
exit 0
