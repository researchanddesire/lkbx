# The scheduled tasks behind the Test Rig health watchdogs. Dot-sourced by
# Install-RigHealth.ps1 (to create them) and by Watch-Deadman.ps1 and
# Watch-Network.ps1 (to put back one that was removed, disabled or has stalled).
#
# Every task runs as SYSTEM: no stored password, no login session, and nothing
# that depends on the network.

function Get-RigHealthTasks {
    # staleSeconds: how old the task's status file may get before the deadman
    # starts the task again. 0 = no status file to watch.
    return @(
        @{ name = 'RAD Rig Health Network';   script = 'Watch-Network.ps1';   arguments = '';            everyMinutes = 1;  bootDelay = 'PT30S'; limitMinutes = 5;   status = 'network-status';   staleSeconds = 300 }
        @{ name = 'RAD Rig Health Resources'; script = 'Watch-Resources.ps1'; arguments = '';            everyMinutes = 2;  bootDelay = 'PT2M';  limitMinutes = 10;  status = 'resources-status'; staleSeconds = 900 }
        @{ name = 'RAD Rig Health Janitor';   script = 'Invoke-Janitor.ps1';  arguments = '-Mode Auto';  dailyAt = '04:20';                      limitMinutes = 120; status = 'janitor-status';   staleSeconds = 0 }
        @{ name = 'RAD Rig Health Deadman';   script = 'Watch-Deadman.ps1';   arguments = '';            everyMinutes = 10; bootDelay = 'PT5M';  limitMinutes = 5;   status = 'deadman-status';   staleSeconds = 1800 }
    )
}

function Register-RigHealthTask {
    param([hashtable]$Task, [string]$Root)
    $script = Join-Path $Root $Task.script
    $arguments = ('-NoProfile -NonInteractive -WindowStyle Hidden -ExecutionPolicy Bypass -File "{0}" -Root "{1}" {2}' -f $script, $Root, $Task.arguments).Trim()
    $action = New-ScheduledTaskAction -Execute (Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe') -Argument $arguments -WorkingDirectory $Root
    $triggers = @()
    if ($Task.ContainsKey('dailyAt')) {
        $triggers += New-ScheduledTaskTrigger -Daily -At $Task.dailyAt
    } else {
        $boot = New-ScheduledTaskTrigger -AtStartup
        $boot.Delay = $Task.bootDelay
        $triggers += $boot
        $triggers += New-ScheduledTaskTrigger -Once -At ([datetime]::Today) -RepetitionInterval (New-TimeSpan -Minutes $Task.everyMinutes)
    }
    $principal = New-ScheduledTaskPrincipal -UserId 'S-1-5-18' -LogonType ServiceAccount -RunLevel Highest
    $settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable `
        -MultipleInstances IgnoreNew -RestartCount 3 -RestartInterval (New-TimeSpan -Minutes 1) `
        -ExecutionTimeLimit (New-TimeSpan -Minutes $Task.limitMinutes)
    Register-ScheduledTask -TaskName $Task.name -Action $action -Trigger $triggers -Principal $principal -Settings $settings `
        -Description 'Test Rig self-healing watchdog. Source: software/scripts/rig-health in the LKBX repository.' -Force | Out-Null
}

function Repair-RigHealthTask {
    # Puts one task back in working order. Returns what it had to do ('' = nothing).
    # StatusEpoch is the epoch second of the task's last status file, 0 if none.
    param([hashtable]$Task, [string]$Root, [long]$StatusEpoch, [long]$Now)
    $existing = Get-ScheduledTask -TaskName $Task.name -ErrorAction SilentlyContinue
    if (-not $existing) {
        Register-RigHealthTask -Task $Task -Root $Root
        return 'registered again (it was missing)'
    }
    if ($existing.State -eq 'Disabled') {
        Enable-ScheduledTask -TaskName $Task.name -ErrorAction SilentlyContinue | Out-Null
        return 'enabled again (it was disabled)'
    }
    if ($Task.staleSeconds -gt 0 -and $StatusEpoch -gt 0 -and ($Now - $StatusEpoch) -gt $Task.staleSeconds) {
        if ($existing.State -eq 'Running') { Stop-ScheduledTask -TaskName $Task.name -ErrorAction SilentlyContinue }
        Start-ScheduledTask -TaskName $Task.name -ErrorAction SilentlyContinue
        return ('started again (no status for {0} s)' -f ($Now - $StatusEpoch))
    }
    return ''
}
