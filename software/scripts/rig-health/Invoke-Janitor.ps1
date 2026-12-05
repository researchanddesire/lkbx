# Frees disk space on the Test Rig by retention rules. Runs as SYSTEM from the
# "RAD Rig Health Janitor" scheduled task: once a day, and whenever
# Watch-Resources.ps1 starts it because the system drive runs low. -Mode Auto
# picks the retention from the free space: Daily, Pressure (shorter) or
# Emergency (shortest).
#
# It only ever removes what a rule in the configuration names (disk.rules), and
# only when Test-JanitorCandidate agrees: inside the rule's root, not a link,
# not matched by disk.neverDelete, older than the rule's retention for this mode
# and older than the mode's minimum age. Age is the newest write anywhere inside
# the item. Rules marked skipWhenBusy wait while a hardware job or fixture lock
# is active (an emergency does not wait). Rules marked keepGitWork keep a
# checkout that holds uncommitted or unpushed work, and rules marked
# olderThanBoot keep what was written since Windows started; an emergency gives
# those up only when everything else was not enough. -DryRun lists what would
# go, and a mode named in disk.reportOnlyModes only ever lists. Every run leaves
# its list in state\janitor-last-<mode>.txt.
param(
    [string]$Root = $PSScriptRoot,
    [ValidateSet('Auto', 'Daily', 'Pressure', 'Emergency')][string]$Mode = 'Auto',
    [switch]$DryRun,
    [switch]$AssumeIdle   # with -DryRun: also list what the rules that wait for a hardware job would remove
)
$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'RigHealth.Common.ps1')
$Config = Initialize-RigHealth -Root $Root -Source 'janitor'
$modeKey = $Mode.ToLowerInvariant()
if ($modeKey -eq 'auto') {
    $modeKey = 'daily'
    $volume = Get-CimInstance Win32_LogicalDisk -Filter ("DeviceID='{0}'" -f [string]$Config.disk.drive) -ErrorAction SilentlyContinue
    if ($volume) { $modeKey = Get-DiskMode -FreeGB ([double]$volume.FreeSpace / 1GB) -Disk $Config.disk }
}

$mutex = New-Object System.Threading.Mutex($false, 'Global\RadRigHealthJanitor')
$owned = $false
try { $owned = $mutex.WaitOne(0) } catch [System.Threading.AbandonedMutexException] { $owned = $true }
if (-not $owned) { exit 0 }   # another janitor run is in progress

function Get-TreeFacts {
    # Size and newest write time of everything below a directory. Skips links.
    param([string]$Path)
    $facts = @{ bytes = [long]0; newest = [datetime]::MinValue; files = 0 }
    $stack = New-Object System.Collections.Stack
    $stack.Push($Path)
    while ($stack.Count -gt 0) {
        $directory = $stack.Pop()
        try {
            foreach ($entry in [IO.Directory]::EnumerateFileSystemEntries($directory)) {
                try {
                    $attributes = [IO.File]::GetAttributes($entry)
                    if ($attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
                    if ($attributes -band [IO.FileAttributes]::Directory) { $stack.Push($entry); continue }
                    $info = New-Object IO.FileInfo $entry
                    $facts.bytes += $info.Length
                    $facts.files++
                    if ($info.LastWriteTimeUtc -gt $facts.newest) { $facts.newest = $info.LastWriteTimeUtc }
                } catch { }
            }
        } catch { }
    }
    return $facts
}

function Test-GitWorkAtRisk {
    # True when a checkout holds work that exists nowhere else: uncommitted or
    # untracked files, commits on no remote, or a stash. True as well when that
    # cannot be told, so doubt keeps the directory.
    param([string]$Path)
    if (-not (Test-Path -LiteralPath (Join-Path $Path '.git'))) { return $false }
    $git = [string]$Config.disk.gitExe
    if (-not $git -or -not (Test-Path -LiteralPath $git)) { return $true }
    # --no-optional-locks: looking must not rewrite the index, or the tree would look freshly used.
    $base = '--no-optional-locks -c safe.directory=* -C "{0}" ' -f $Path
    foreach ($question in 'status --porcelain', 'log --branches --not --remotes --oneline -n 1', 'stash list') {
        $answer = Invoke-RigExternal -File $git -Arguments ($base + $question) -TimeoutSec 120
        if (-not $answer.ok -or $answer.out.Trim()) { return $true }
    }
    return $false
}

function Remove-Unit {
    param([string]$Path, [bool]$IsDirectory)
    try {
        if ($IsDirectory) {
            # rd copes with paths longer than 260 characters; Remove-Item does not.
            [void](Invoke-RigExternal -File 'cmd.exe' -Arguments ('/d /c rd /s /q "\\?\{0}"' -f $Path) -TimeoutSec 600)
            return (-not (Test-Path -LiteralPath $Path))
        }
        [IO.File]::SetAttributes($Path, [IO.FileAttributes]::Normal)
        [IO.File]::Delete($Path)
        return $true
    } catch { return $false }
}

function Get-RuleUnits {
    # Yields @{ path; isDirectory; bytes; newest } for everything the rule covers.
    param([hashtable]$Rule, [string]$RuleRoot)
    $include = @($Rule.include | Where-Object { $_ })
    if ($include.Count -eq 0) { $include = @('*') }
    $units = New-Object 'System.Collections.Generic.List[object]'
    if ($Rule.kind -eq 'children') {
        foreach ($child in @(Get-ChildItem -LiteralPath $RuleRoot -Force -ErrorAction SilentlyContinue)) {
            if (-not (@($include | Where-Object { $child.Name -like $_ }).Count)) { continue }
            if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
            if ($child.PSIsContainer) {
                $facts = Get-TreeFacts -Path $child.FullName
                $newest = if ($facts.newest -gt $child.LastWriteTimeUtc) { $facts.newest } else { $child.LastWriteTimeUtc }
                $units.Add(@{ path = $child.FullName; isDirectory = $true; bytes = $facts.bytes; newest = $newest })
            } else {
                $units.Add(@{ path = $child.FullName; isDirectory = $false; bytes = [long]$child.Length; newest = $child.LastWriteTimeUtc })
            }
        }
    } else {
        $stack = New-Object System.Collections.Stack
        $stack.Push($RuleRoot)
        while ($stack.Count -gt 0) {
            $directory = $stack.Pop()
            try {
                foreach ($entry in [IO.Directory]::EnumerateFileSystemEntries($directory)) {
                    try {
                        $attributes = [IO.File]::GetAttributes($entry)
                        if ($attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
                        if ($attributes -band [IO.FileAttributes]::Directory) { if ($Rule.recurse -ne $false) { $stack.Push($entry) }; continue }
                        $leaf = [IO.Path]::GetFileName($entry)
                        if (-not (@($include | Where-Object { $leaf -like $_ }).Count)) { continue }
                        $info = New-Object IO.FileInfo $entry
                        $units.Add(@{ path = $entry; isDirectory = $false; bytes = [long]$info.Length; newest = $info.LastWriteTimeUtc })
                    } catch { }
                }
            } catch { }
        }
    }
    return $units
}

function Remove-EmptyDirectories {
    param([string]$RuleRoot)
    $directories = @(Get-ChildItem -LiteralPath $RuleRoot -Recurse -Directory -Force -ErrorAction SilentlyContinue | Sort-Object { $_.FullName.Length } -Descending)
    foreach ($directory in $directories) {
        if ($directory.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
        try { if (-not [IO.Directory]::EnumerateFileSystemEntries($directory.FullName).GetEnumerator().MoveNext()) { [IO.Directory]::Delete($directory.FullName) } } catch { }
    }
}

function Invoke-Rules {
    # One pass over the rules. Guarded: keep checkouts that hold work and what
    # was written since Windows started. Adds to the script-level totals.
    param([bool]$Guarded)
    foreach ($rule in $script:Rules) {
        $limit = -1
        if ($rule.days -is [hashtable] -and $rule.days.ContainsKey($modeKey)) { $limit = [double]$rule.days[$modeKey] }
        if ($limit -lt 0) { continue }
        if ($rule.skipWhenBusy -and $busy.busy -and $modeKey -ne 'emergency' -and -not ($DryRun -and $AssumeIdle)) {
            $script:Summary += @{ rule = $rule.name; skipped = 'a hardware job is active' }
            $script:Waiting = $true
            continue
        }
        $ruleMinAge = $minAgeHours
        if ($rule.minAgeHours -is [hashtable] -and $rule.minAgeHours.ContainsKey($modeKey)) { $ruleMinAge = [double]$rule.minAgeHours[$modeKey] }
        $roots = @()
        # Get-Item -Force also follows a wildcard root through hidden directories such as AppData.
        try { $roots = @(Get-Item -Path ([string]$rule.root) -Force -ErrorAction SilentlyContinue | Where-Object { $_.PSIsContainer -and -not ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) } | ForEach-Object { $_.FullName }) } catch { }
        $removed = 0; $bytes = [long]0; $failed = 0
        foreach ($ruleRoot in $roots) {
            $units = @(Get-RuleUnits -Rule $rule -RuleRoot $ruleRoot | Sort-Object { $_.newest } -Descending)
            $keep = 0
            if ($rule.ContainsKey('keepNewest') -and $rule.keepNewest) { $keep = [int]$rule.keepNewest }
            $index = 0
            foreach ($unit in $units) {
                $index++
                if ($index -le $keep) { continue }
                $ageDays = ($nowUtc - $unit.newest).TotalDays
                $verdict = Test-JanitorCandidate -FullPath $unit.path -RuleRoot $ruleRoot -AgeDays $ageDays -LimitDays $limit `
                    -MinAgeHours $ruleMinAge -IsReparsePoint $false -NeverDelete $never
                $line = ('{0,10:N1} MB  {1,7:N1} d  [{2}] {3}' -f ($unit.bytes / 1MB), $ageDays, $rule.name, $unit.path)
                if ($verdict.ok -and $Guarded) {
                    if ($rule.olderThanBoot -and $unit.newest -ge $bootUtc) { $verdict = @{ ok = $false; reason = 'written since Windows started' } }
                    elseif ($rule.keepGitWork -and $unit.isDirectory -and (Test-GitWorkAtRisk -Path $unit.path)) {
                        $verdict = @{ ok = $false; reason = 'holds uncommitted or unpushed work' }
                        $script:Report.Add(@{ bytes = $unit.bytes; line = ($line + '  KEPT: holds uncommitted or unpushed work') })
                    }
                }
                if (-not $verdict.ok) {
                    # What is large and stays is the first thing to look at when the drive keeps filling.
                    if ($unit.bytes -ge 500MB) { $script:Kept += @{ path = $unit.path; MB = [int]($unit.bytes / 1MB); ageDays = [math]::Round($ageDays, 1); why = $verdict.reason } }
                    continue
                }
                if ($reportOnly -or (Remove-Unit -Path $unit.path -IsDirectory $unit.isDirectory)) {
                    $removed++; $bytes += $unit.bytes
                    $script:Report.Add(@{ bytes = $unit.bytes; line = $line })
                } else { $failed++ }
            }
            if ($rule.kind -ne 'children' -and $rule.removeEmptyDirs -eq $true -and -not $reportOnly -and $removed -gt 0) {
                Remove-EmptyDirectories -RuleRoot $ruleRoot
            }
        }
        if ($removed -gt 0 -or $failed -gt 0) {
            $script:Summary += @{ rule = $rule.name; removed = $removed; freedMB = [int]($bytes / 1MB); failed = $failed; guarded = $Guarded }
            $script:TotalBytes += $bytes
            $script:Removed += $removed
        }
    }
}

function Get-FreeGB {
    $volume = Get-CimInstance Win32_LogicalDisk -Filter ("DeviceID='{0}'" -f [string]$Config.disk.drive) -ErrorAction SilentlyContinue
    if ($volume) { return [math]::Round([double]$volume.FreeSpace / 1GB, 1) }
    return -1
}

# ------------------------------------------------------------------------ run

try {
    $started = Get-Date
    $freeBefore = Get-FreeGB
    $busy = Get-RigBusy -Config $Config
    $maintenance = Test-RigMaintenance
    $minAgeHours = [double]$Config.disk.minAgeHours[$modeKey]
    $never = @($Config.disk.neverDelete | Where-Object { $_ })
    $nowUtc = (Get-Date).ToUniversalTime()
    $reportOnly = [bool]($DryRun -or $maintenance -or (@($Config.disk.reportOnlyModes) -contains $modeKey))
    $bootUtc = [datetime]::MinValue
    try { $bootUtc = (Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).LastBootUpTime.ToUniversalTime() } catch { }
    $script:Rules = @(@($Config.disk.rules) + @($Config.disk.extraRules) | Where-Object { $_ -is [hashtable] -and @($Config.disk.disabledRules) -notcontains $_.name })
    $script:Summary = @()
    $script:Report = New-Object 'System.Collections.Generic.List[object]'
    $script:Kept = @()
    $script:Waiting = $false
    $script:TotalBytes = [long]0
    $script:Removed = 0

    Invoke-Rules -Guarded $true
    # An emergency first removes everything that costs nothing. Only when that
    # was not enough do checkouts with unpushed work and files written since
    # Windows started go as well: a full drive stops every job on the rig.
    $unguarded = $false
    if ($modeKey -eq 'emergency' -and -not $reportOnly) {
        $free = Get-FreeGB
        if ($free -ge 0 -and $free -lt [double]$Config.disk.emergencyFreeGB) {
            $unguarded = $true
            $script:Kept = @()
            Invoke-Rules -Guarded $false
        }
    }

    $kept = @($script:Kept | Sort-Object { $_.MB } -Descending | Select-Object -First 8)
    $result = @{
        mode = $modeKey; reportOnly = $reportOnly; freedMB = [int]($script:TotalBytes / 1MB); rules = $script:Summary
        waitingForIdle = $script:Waiting; unguardedPass = $unguarded; largestKept = $(if ($modeKey -eq 'daily') { @() } else { $kept })
        freeGBBefore = $freeBefore; freeGBAfter = (Get-FreeGB)
        seconds = [int]((Get-Date) - $started).TotalSeconds; busy = $busy.busy
    }
    $headline = ('{0} {1}: {2} {3:N1} GB in {4} items' -f (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'), $modeKey,
        $(if ($reportOnly) { 'would free' } else { 'freed' }), ($script:TotalBytes / 1GB), $script:Removed)
    $lines = @($script:Report | Sort-Object { $_.bytes } -Descending | ForEach-Object { $_.line })
    if ($DryRun) {
        $headline
        foreach ($entry in $script:Summary) { ($entry | ConvertTo-Json -Compress) }
        foreach ($entry in $kept) { ('kept: ' + ($entry | ConvertTo-Json -Compress)) }
        ''
        $lines
    } else {
        Write-RigEvent 'janitor-done' $result
        Save-RigState 'janitor-status' (@{ time = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'); epoch = (Get-RigEpoch) } + $result)
        $listing = @($headline) + @($lines | Select-Object -First 3000)
        try { [IO.File]::WriteAllLines((Join-Path $script:RigPaths.State "janitor-last-$modeKey.txt"), [string[]]$listing, (New-Object Text.UTF8Encoding $false)) } catch { }
    }
} finally {
    try { $mutex.ReleaseMutex() } catch { }
    $mutex.Dispose()
}
exit 0
