# Installs or updates the Test Rig health watchdogs. Run it elevated from a
# reviewed checkout on the rig:
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File Install-RigHealth.ps1
#
# It copies the scripts to C:\rad-hil\rig-health, registers the four SYSTEM
# scheduled tasks and, unless -SkipHardening is given or a hardware job is
# active, stops Windows from powering the Wi-Fi adapter down and makes the
# connected Wi-Fi profile reconnect on its own. The host's own config.json and
# the state directory are kept.
#
#   -SmallCrashDump   write a small crash dump instead of a kernel dump, so a
#                     blue screen spends seconds, not minutes, before it restarts
#   -Retire <names>   disable older scheduled tasks this replaces
#   -Uninstall        remove the tasks (files, config and state stay)
param(
    [string]$Destination = 'C:\rad-hil\rig-health',
    [switch]$SkipHardening,
    [switch]$SmallCrashDump,
    [string[]]$Retire = @(),
    [switch]$Uninstall
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'RigHealth.Common.ps1')
. (Join-Path $PSScriptRoot 'RigHealth.Tasks.ps1')

$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
if (-not (New-Object Security.Principal.WindowsPrincipal $identity).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run this from an elevated PowerShell.'
}
$target = [IO.Path]::GetFullPath($Destination)
if ($target -match '(^|[\\/])_work([\\/]|$)' -or $target.TrimEnd('\') -eq [IO.Path]::GetPathRoot($target)) {
    throw 'Install outside runner work directories and drive roots.'
}

if ($Uninstall) {
    # The tasks put each other back, so hold them with the maintenance flag and
    # stop all of them before the first one is removed.
    $flag = Join-Path $target 'maintenance.flag'
    $hadFlag = Test-Path -LiteralPath $flag
    if ((Test-Path -LiteralPath $target) -and -not $hadFlag) { Set-Content -LiteralPath $flag -Value 'uninstalling' }
    foreach ($task in (Get-RigHealthTasks)) { Stop-ScheduledTask -TaskName $task.name -ErrorAction SilentlyContinue }
    Start-Sleep -Seconds 2
    foreach ($task in (Get-RigHealthTasks)) {
        if (Get-ScheduledTask -TaskName $task.name -ErrorAction SilentlyContinue) {
            Unregister-ScheduledTask -TaskName $task.name -Confirm:$false
            "Removed task: $($task.name)"
        }
    }
    if (-not $hadFlag) { Remove-Item -LiteralPath $flag -Force -ErrorAction SilentlyContinue }
    return
}

$changes = @()
New-Item -ItemType Directory -Force -Path $target, (Join-Path $target 'state') | Out-Null
$source = (Resolve-Path $PSScriptRoot).Path
$hashes = @{}
if ($source.TrimEnd('\') -ne $target.TrimEnd('\')) {
    Get-ChildItem -LiteralPath $source -File | Where-Object { $_.Extension -eq '.ps1' -or $_.Name -in 'config.default.json', 'README.md' } |
        Copy-Item -Destination $target -Force
}
Get-ChildItem -LiteralPath $target -File | Where-Object { $_.Extension -eq '.ps1' -or $_.Name -eq 'config.default.json' } |
    ForEach-Object { $hashes[$_.Name] = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash }
# Only administrators and SYSTEM may change what SYSTEM runs; everyone else may read the status and the log.
& icacls $target /inheritance:r /grant:r '*S-1-5-32-544:(OI)(CI)F' '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-545:(OI)(CI)RX' /Q | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Could not protect the installation directory.' }

foreach ($task in (Get-RigHealthTasks)) {
    Register-RigHealthTask -Task $task -Root $target
    $changes += "task registered: $($task.name)"
}

$previous = @{}
if (-not $SkipHardening) {
    $busy = Get-RigBusy -Config (Initialize-RigHealth -Root $target -Source 'install')
    if ($busy.busy) {
        $SkipHardening = $true
        $changes += ('adapter settings left alone, a hardware job is active (' + ($busy.reasons -join '; ') + '); run the installer again when the rig is free')
    }
}
if (-not $SkipHardening) {
    $wifi = @(Get-NetAdapter -Physical -ErrorAction SilentlyContinue | Where-Object { $_.NdisPhysicalMedium -eq 9 -and $_.Status -eq 'Up' })
    foreach ($adapter in $wifi) {
        # "Allow the computer to turn off this device to save power" = off.
        $prefix = [string]$adapter.PnPDeviceID
        $power = @(Get-CimInstance -Namespace root\wmi -ClassName MSPower_DeviceEnable -ErrorAction SilentlyContinue |
            Where-Object { $_.InstanceName -like "$prefix*" })
        foreach ($entry in $power) {
            if ($entry.Enable) {
                Set-CimInstance -InputObject $entry -Property @{ Enable = $false }
                $previous["powerDown:$($adapter.Name)"] = $true
                $changes += "Wi-Fi adapter '$($adapter.Name)': Windows may no longer power it down"
            }
        }
        $shown = (& netsh.exe wlan show interfaces) -join "`n"
        if ($shown -match '(?m)^\s*Profile\s*:\s*(.+?)\s*$') {
            $joined = $Matches[1]
            $detail = (& netsh.exe wlan show profile "name=$joined") -join "`n"
            if ($detail -notmatch 'Connection mode\s*:\s*Connect automatically') {
                & netsh.exe wlan set profileparameter "name=$joined" connectionmode=auto | Out-Null
                $changes += 'the connected Wi-Fi profile now reconnects automatically'
            }
        }
    }
}

if ($SmallCrashDump) {
    # Through WMI the change applies to the running system; the registry value alone waits for a restart.
    $recovery = Get-CimInstance Win32_OSRecoveryConfiguration
    if ($recovery.DebugInfoType -ne 3 -or -not $recovery.AutoReboot) {
        $previous['DebugInfoType'] = [int]$recovery.DebugInfoType
        $previous['AutoReboot'] = [bool]$recovery.AutoReboot
        Set-CimInstance -InputObject $recovery -Property @{ DebugInfoType = [uint32]3; AutoReboot = $true }
        $changes += "crash dump type $($previous['DebugInfoType']) -> 3 (small memory dump), restart after a crash on"
    }
}

foreach ($name in $Retire) {
    $old = Get-ScheduledTask -TaskName $name -ErrorAction SilentlyContinue
    if ($old -and $old.State -ne 'Disabled') {
        Disable-ScheduledTask -TaskName $name | Out-Null
        $previous["task:$name"] = [string]$old.State
        $changes += "older task disabled: $name"
    }
}

$receipt = Join-Path $target 'installed.json'
$history = @()
if (Test-Path -LiteralPath $receipt) { try { $history = @((Get-Content -LiteralPath $receipt -Raw | ConvertFrom-Json).history) } catch { } }
$history += @{ time = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'); by = $identity.Name; changes = $changes; previous = $previous }
@{ files = $hashes; history = $history } | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $receipt -Encoding UTF8

foreach ($task in (Get-RigHealthTasks)) { if (-not $task.ContainsKey('dailyAt')) { Start-ScheduledTask -TaskName $task.name } }
$changes
"Installed in $target. Host settings go in config.json there; state and events.jsonl are under state\."
