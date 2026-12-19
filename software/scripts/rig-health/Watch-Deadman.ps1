# Watches the watchdogs. Runs every ten minutes as SYSTEM from the "RAD Rig
# Health Deadman" scheduled task and puts back any health task that was removed,
# disabled or has stopped writing its status. Watch-Network.ps1 does the same
# for this task, so no single task is the one everything else depends on.
#
# It also starts a service the rig is reached through (rig.keepServices) when
# it has stopped, copies every blue screen and unclean shutdown from the System
# event log into the health log, and notes when one of the rig's own tasks
# (rig.observedTasks, for example the one that keeps the OSSM guard alive)
# stops being ready. It never changes those tasks: they are not ours.
param([string]$Root = $PSScriptRoot)
$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'RigHealth.Common.ps1')
. (Join-Path $PSScriptRoot 'RigHealth.Tasks.ps1')
$Config = Initialize-RigHealth -Root $Root -Source 'deadman'

$now = Get-RigEpoch
$maintenance = Test-RigMaintenance
$state = Read-RigState 'deadman'
if (-not ($state['observed'] -is [hashtable])) { $state['observed'] = @{} }
$report = @{}

foreach ($task in (Get-RigHealthTasks)) {
    if ($task.name -eq 'RAD Rig Health Deadman') { continue }
    $status = Read-RigState $task.status
    $epoch = if ($status.ContainsKey('epoch')) { [long]$status.epoch } else { 0 }
    $done = ''
    if ($maintenance) { $report[$task.name] = 'not checked: maintenance flag set'; continue }
    try { $done = Repair-RigHealthTask -Task $task -Root $Root -StatusEpoch $epoch -Now $now } catch { $done = 'repair failed: ' + $_.Exception.Message }
    if ($done) { Write-RigEvent 'deadman-repair' @{ task = $task.name; action = $done } }
    $report[$task.name] = $(if ($done) { $done } else { 'ok' })
}

$services = @{}
foreach ($name in @($Config.rig.keepServices)) {
    if (-not $name) { continue }
    $service = Get-Service -Name $name -ErrorAction SilentlyContinue
    if (-not $service) { $services[$name] = 'Missing'; continue }
    $services[$name] = [string]$service.Status
    # A service somebody disabled stays as it is; one that merely stopped is started again.
    if ($service.Status -eq 'Stopped' -and $service.StartType -ne 'Disabled' -and -not $maintenance) {
        $result = 'started'
        try { Start-Service -Name $name -ErrorAction Stop } catch { $result = 'could not be started: ' + $_.Exception.Message }
        Write-RigEvent 'service-restart' @{ service = $name; result = $result }
        $services[$name] = $result
    }
}

foreach ($name in @($Config.rig.observedTasks)) {
    if (-not $name) { continue }
    $observed = Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
    $seen = if ($observed) { [string]$observed.State } else { 'Missing' }
    if ($state.observed.ContainsKey($name) -and $state.observed[$name] -ne $seen -and @('Disabled', 'Missing') -contains $seen) {
        Write-RigEvent 'observed-task-changed' @{ task = $name; state = $seen; was = $state.observed[$name]; note = 'Not managed by rig-health; reported only.' }
    }
    $state.observed[$name] = $seen
}

# Put every blue screen and every unclean shutdown on record, with its code, so
# the next "the rig dropped off" starts from what Windows itself wrote down.
$since = (Get-Date).AddMinutes(-20)
if ($state.ContainsKey('crashLogEpoch') -and $state.crashLogEpoch) {
    $since = (New-Object datetime 1970, 1, 1, 0, 0, 0, ([DateTimeKind]::Utc)).AddSeconds([long]$state.crashLogEpoch).ToLocalTime()
}
$sources = @(
    @{ kind = 'bugcheck'; provider = 'Microsoft-Windows-WER-SystemErrorReporting'; id = 1001 }
    @{ kind = 'unclean-shutdown'; provider = 'Microsoft-Windows-Kernel-Power'; id = 41 }
)
foreach ($source in $sources) {
    $found = @(Get-WinEvent -FilterHashtable @{ LogName = 'System'; ProviderName = $source.provider; Id = $source.id; StartTime = $since } -ErrorAction SilentlyContinue)
    foreach ($entry in ($found | Sort-Object TimeCreated)) {
        $text = (([string]$entry.Message) -replace '\s+', ' ').Trim()
        if ($text.Length -gt 400) { $text = $text.Substring(0, 400) }
        Write-RigEvent $source.kind @{ at = $entry.TimeCreated.ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'); message = $text }
    }
}
$state.crashLogEpoch = $now

Save-RigState 'deadman' $state
Save-RigState 'deadman-status' @{ time = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'); epoch = $now; maintenance = $maintenance; tasks = $report; services = $services; observed = $state.observed }
exit 0
