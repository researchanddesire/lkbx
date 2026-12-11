# Tests for the Test Rig health watchdogs: the decision logic, and the janitor
# end to end in a temporary tree. Touches nothing on the machine but a temporary
# directory. Windows PowerShell 5.1:
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File Test-RigHealth.ps1
#
# -Smoke also runs the network and resource watchdogs once with -DryRun, which
# reads the machine's state and changes nothing.
param([switch]$Smoke)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'RigHealth.Common.ps1')

$script:Failures = 0
$script:Checks = 0
function Check {
    param([string]$Name, $Actual, $Expected)
    $script:Checks++
    if ([string]$Actual -ne [string]$Expected) {
        $script:Failures++
        Write-Output ("FAIL {0}: expected <{1}>, got <{2}>" -f $Name, $Expected, $Actual)
    }
}

# ---- verdicts
$healthy = @{ internet = $true; dns = $true; wifiPresent = $true; wifiEnabled = $true; wlanService = 'Running'; wifiConnected = $true; hasAddress = $true
              gatewayReachable = $true; tsInstalled = $true; tsService = 'Running'; tsBackend = 'Running'; tsOnline = $true }
function With { param([hashtable]$Change) $copy = $healthy.Clone(); foreach ($key in $Change.Keys) { $copy[$key] = $Change[$key] }; return $copy }
Check 'healthy' (Get-NetworkVerdict $healthy) 'healthy'
Check 'adapter gone' (Get-NetworkVerdict (With @{ internet = $false; wifiPresent = $false })) 'adapter-missing'
Check 'adapter disabled' (Get-NetworkVerdict (With @{ internet = $false; wifiEnabled = $false })) 'adapter-disabled'
Check 'disconnected' (Get-NetworkVerdict (With @{ internet = $false; wifiConnected = $false })) 'wifi-disconnected'
Check 'wlan service stopped' (Get-NetworkVerdict (With @{ internet = $false; wifiConnected = $false; wlanService = 'Stopped' })) 'wlan-service-stopped'
Check 'wlan service unknown' (Get-NetworkVerdict (With @{ internet = $false; wifiConnected = $false; wlanService = '' })) 'wifi-disconnected'
Check 'no lease' (Get-NetworkVerdict (With @{ internet = $false; hasAddress = $false })) 'no-address'
Check 'gateway silent' (Get-NetworkVerdict (With @{ internet = $false; gatewayReachable = $false })) 'gateway-unreachable'
Check 'upstream down' (Get-NetworkVerdict (With @{ internet = $false })) 'no-internet'
Check 'names fail' (Get-NetworkVerdict (With @{ dns = $false })) 'dns-broken'
Check 'cable carries it' (Get-NetworkVerdict (With @{ wifiPresent = $false })) 'healthy'
Check 'ts service' (Get-NetworkVerdict (With @{ tsService = 'Stopped' })) 'tailscale-service-stopped'
Check 'ts stopped' (Get-NetworkVerdict (With @{ tsBackend = 'Stopped' })) 'tailscale-stopped'
Check 'ts login' (Get-NetworkVerdict (With @{ tsBackend = 'NeedsLogin' })) 'tailscale-needs-login'
Check 'ts offline' (Get-NetworkVerdict (With @{ tsOnline = $false })) 'tailscale-offline'
Check 'ts starting' (Get-NetworkVerdict (With @{ tsBackend = 'Starting' })) 'tailscale-not-ready'
Check 'ts absent' (Get-NetworkVerdict (With @{ tsInstalled = $false; tsService = '' })) 'healthy'
# Tailscale is never blamed while the network under it is down.
Check 'network first' (Get-NetworkVerdict (With @{ internet = $false; wifiConnected = $false; tsOnline = $false })) 'wifi-disconnected'

Check 'category link' (Get-VerdictCategory 'no-address') 'link'
Check 'category upstream' (Get-VerdictCategory 'no-internet') 'upstream'
Check 'category tailscale' (Get-VerdictCategory 'tailscale-offline') 'tailscale'
Check 'category healthy' (Get-VerdictCategory 'healthy') 'healthy'
foreach ($row in (Get-RepairLadder)) { Check "ladder verdict $($row.verdict) is known" ((Get-VerdictCategory $row.verdict) -ne 'unknown') $true }

# ---- the ladder, minute by minute, for a Wi-Fi that stays down for six hours
function Simulate {
    param([string]$Verdict, [int]$Minutes)
    $times = @{}; $log = @()
    for ($minute = 0; $minute -le $Minutes; $minute++) {
        $now = 1000000 + 60 * $minute
        $row = Select-RepairStep -Verdict $Verdict -AgeSec (60 * $minute) -StepTimes $times -Now $now
        if ($row) { $times[$row.step] = $now; $log += @{ minute = $minute; step = $row.step } } else { $log += @{ minute = $minute; step = '' } }
    }
    return $log
}
$run = Simulate 'wifi-disconnected' 360
function FirstMinute { param($Log, [string]$Step) return ($Log | Where-Object { $_.step -eq $Step } | Select-Object -First 1).minute }
Check 'reconnect at once' (FirstMinute $run 'reconnect-wifi') 0
Check 'adapter restart after 4 min' (FirstMinute $run 'restart-adapter') 4
Check 'service restart after 8 min' (FirstMinute $run 'restart-wlan-service') 8
Check 'driver reload after 12 min' (FirstMinute $run 'reload-driver') 12
Check 'restart of Windows only after 30 min' (FirstMinute $run 'reboot') 30
Check 'never an idle minute' (@($run | Where-Object { -not $_.step }).Count) 0
Check 'adapter restarts repeat' (@($run | Where-Object { $_.step -eq 'restart-adapter' }).Count -ge 20) $true
Check 'driver reloads repeat' (@($run | Where-Object { $_.step -eq 'reload-driver' }).Count -ge 8) $true
$upstream = Simulate 'no-internet' 360
Check 'upstream fault never restarts Windows' (@($upstream | Where-Object { $_.step -eq 'reboot' }).Count) 0
Check 'upstream fault never reloads the driver' (@($upstream | Where-Object { $_.step -match 'reload-driver|restart-wlan-service' }).Count) 0
Check 'upstream fault first goes back to the known network' (FirstMinute $upstream 'reconnect-wifi') 2
Check 'upstream fault renews its lease after 5 min' (FirstMinute $upstream 'renew-dhcp') 5
Check 'stopped wlan service is started at once' (FirstMinute (Simulate 'wlan-service-stopped' 10) 'restart-wlan-service') 0
foreach ($verdict in @(Get-RepairLadder | Where-Object { $_.step -eq 'reboot' } | ForEach-Object { $_.verdict } | Select-Object -Unique)) {
    Check "restart for $verdict has lower steps to try first" (@(Get-LowerSteps -Verdict $verdict).Count -ge 1) $true
}
Check 'needs-login has no step' ($null -eq (Select-RepairStep -Verdict 'tailscale-needs-login' -AgeSec 99999 -StepTimes @{} -Now 5)) $true
Check 'healthy has no step' ($null -eq (Select-RepairStep -Verdict 'healthy' -AgeSec 99999 -StepTimes @{} -Now 5)) $true
Check 'ts offline waits 5 min' ($null -eq (Select-RepairStep -Verdict 'tailscale-offline' -AgeSec 240 -StepTimes @{} -Now 5)) $true
Check 'ts offline then restarts' (Select-RepairStep -Verdict 'tailscale-offline' -AgeSec 300 -StepTimes @{} -Now 5).step 'restart-tailscale'

# ---- the restart gate: every condition is needed
$config = @{ network = @{ allowReboot = $true; rebootMinUptimeMinutes = 30; rebootMinGapHours = 6; maxRebootsPerDay = 2 } }
function Gate {
    param([hashtable]$Change = @{})
    $a = @{ Config = $config; Verdict = 'wifi-disconnected'; Maintenance = $false; Busy = $false; UptimeMin = 120
            LowerStepsTried = $true; RebootTimes = [long[]]@(); TargetNetworkVisible = $true; Now = [long]2000000 }
    foreach ($key in $Change.Keys) { $a[$key] = $Change[$key] }
    return (Test-RebootAllowed @a).allowed
}
Check 'gate open' (Gate) $true
Check 'gate: switched off' (Gate @{ Config = @{ network = @{ allowReboot = $false; rebootMinUptimeMinutes = 30; rebootMinGapHours = 6; maxRebootsPerDay = 2 } } }) $false
Check 'gate: maintenance' (Gate @{ Maintenance = $true }) $false
Check 'gate: job running' (Gate @{ Busy = $true }) $false
Check 'gate: fresh boot' (Gate @{ UptimeMin = 10 }) $false
Check 'gate: lower steps first' (Gate @{ LowerStepsTried = $false }) $false
Check 'gate: recent restart' (Gate @{ RebootTimes = [long[]]@(2000000 - 3600) }) $false
Check 'gate: daily limit' (Gate @{ RebootTimes = [long[]]@((2000000 - 80000), (2000000 - 30000)) }) $false
Check 'gate: old restarts forgotten' (Gate @{ RebootTimes = [long[]]@((2000000 - 90000), (2000000 - 100000)) }) $true
Check 'gate: network not on the air' (Gate @{ TargetNetworkVisible = $false }) $false
Check 'gate: adapter gone needs no network' (Gate @{ TargetNetworkVisible = $false; Verdict = 'adapter-missing' }) $true
Check 'gate: stopped wlan service needs no network' (Gate @{ TargetNetworkVisible = $false; Verdict = 'wlan-service-stopped' }) $true

Check 'epoch seconds' (Get-RigEpoch ([datetime]'2026-01-01T00:00:00Z')) 1767225600

# ---- memory and disk levels
$memory = @{ warnCommitPct = 80; criticalCommitPct = 90; warnAvailableMB = 1500; criticalAvailableMB = 600 }
Check 'memory ok' (Get-MemoryLevel -AvailableMB 6000 -CommitPct 40 -Memory $memory) 'ok'
Check 'memory warn by commit' (Get-MemoryLevel -AvailableMB 6000 -CommitPct 80 -Memory $memory) 'warn'
Check 'memory warn by free' (Get-MemoryLevel -AvailableMB 1499 -CommitPct 40 -Memory $memory) 'warn'
Check 'memory critical by commit' (Get-MemoryLevel -AvailableMB 6000 -CommitPct 90 -Memory $memory) 'critical'
Check 'memory critical by free' (Get-MemoryLevel -AvailableMB 599 -CommitPct 40 -Memory $memory) 'critical'
$disk = @{ pressureFreeGB = 40; emergencyFreeGB = 15 }
Check 'disk daily' (Get-DiskMode -FreeGB 99 -Disk $disk) 'daily'
Check 'disk pressure' (Get-DiskMode -FreeGB 39.9 -Disk $disk) 'pressure'
Check 'disk emergency' (Get-DiskMode -FreeGB 14.9 -Disk $disk) 'emergency'

# ---- what the janitor may remove
function Candidate {
    param([hashtable]$Change = @{})
    $a = @{ FullPath = 'C:\rad-hil\evidence\run-1\video.mp4'; RuleRoot = 'C:\rad-hil\evidence'; AgeDays = 40; LimitDays = 30
            MinAgeHours = 48; IsReparsePoint = $false; NeverDelete = @('\\rad-hil\\(harness|venv)(\\|$)') }
    foreach ($key in $Change.Keys) { $a[$key] = $Change[$key] }
    return (Test-JanitorCandidate @a).ok
}
Check 'old file goes' (Candidate) $true
Check 'young file stays' (Candidate @{ AgeDays = 29 }) $false
Check 'minimum age wins over a zero limit' (Candidate @{ AgeDays = 1; LimitDays = 0 }) $false
Check 'rule off in this mode' (Candidate @{ LimitDays = -1 }) $false
Check 'link stays' (Candidate @{ IsReparsePoint = $true }) $false
Check 'outside the root' (Candidate @{ FullPath = 'C:\rad-hil\harness\run.py' }) $false
Check 'sibling with the same prefix' (Candidate @{ FullPath = 'C:\rad-hil\evidence-keep\a.mp4' }) $false
Check 'the root itself' (Candidate @{ FullPath = 'C:\rad-hil\evidence' }) $false
Check 'climbing out' (Candidate @{ FullPath = 'C:\rad-hil\evidence\..\harness\run.py' }) $false
Check 'protected pattern' (Candidate @{ FullPath = 'C:\rad-hil\harness\old\a.mp4'; RuleRoot = 'C:\rad-hil' }) $false
Check 'root with a trailing slash' (Candidate @{ RuleRoot = 'C:\rad-hil\evidence\' }) $true

# ---- ignore patterns, read as git reads them
function Ignored {
    param([string[]]$Lines, [string]$Path, [bool]$IsDirectory = $false)
    $rules = @($Lines | ForEach-Object { ConvertTo-IgnoreRule $_ } | Where-Object { $_ })
    return (Test-CheckoutIgnored -Lists @(@{ base = ''; rules = $rules }) -RelPath $Path -IsDirectory $IsDirectory)
}
Check 'ignore: a name at any depth' (Ignored '*.pyc' 'software/scripts/__pycache__/a.pyc') $true
Check 'ignore: a directory by name' (Ignored '.pio' 'software/firmware/.pio' $true) $true
Check 'ignore: a directory-only pattern passes a file' (Ignored 'build/' 'build') $false
Check 'ignore: a directory-only pattern takes a directory' (Ignored 'build/' 'src/build' $true) $true
Check 'ignore: a leading slash anchors' (Ignored '/build' 'src/build' $true) $false
Check 'ignore: a slash inside anchors' (Ignored 'doc/out' 'x/doc/out') $false
Check 'ignore: an anchored match' (Ignored 'doc/out' 'doc/out') $true
Check 'ignore: ** in front' (Ignored '**/gen' 'a/b/gen' $true) $true
Check 'ignore: ** in the middle' (Ignored 'a/**/z.txt' 'a/b/c/z.txt') $true
Check 'ignore: ** in the middle, no directory' (Ignored 'a/**/z.txt' 'a/z.txt') $true
Check 'ignore: ** at the end' (Ignored 'out/**' 'out/x/y.bin') $true
Check 'ignore: one star stays in its directory' (Ignored 'a/*.txt' 'a/b/c.txt') $false
Check 'ignore: generated sdkconfig' (Ignored @('sdkconfig.*', '!sdkconfig.defaults') 'software/firmware/sdkconfig.staging-r8') $true
Check 'ignore: the last match wins' (Ignored @('sdkconfig.*', '!sdkconfig.defaults') 'software/firmware/sdkconfig.defaults') $false
Check 'ignore: a range' (Ignored 'log[0-9].txt' 'log7.txt') $true
Check 'ignore: a negated range' (Ignored 'log[!0-9].txt' 'log7.txt') $false
Check 'ignore: case counts' (Ignored '*.BIN' 'a.bin') $false
Check 'ignore: comments and blank lines' (Ignored @('# notes.txt', '', '   ') 'notes.txt') $false
Check 'ignore: an escaped hash' (Ignored '\#x' '#x') $true
Check 'ignore: a pattern it cannot read ignores nothing' (Ignored '[[:digit:]].txt' '1.txt') $false
Check 'ignore: negated, it brings everything back' (Ignored @('*.txt', '![[:digit:]].txt') 'notes.txt') $false
$nested = @(@{ base = ''; rules = @(ConvertTo-IgnoreRule '*.log') }, @{ base = 'sub'; rules = @(ConvertTo-IgnoreRule '!keep.log') })
Check 'ignore: a deeper file decides' (Test-CheckoutIgnored -Lists $nested -RelPath 'sub/keep.log' -IsDirectory $false) $false
Check 'ignore: elsewhere the top file decides' (Test-CheckoutIgnored -Lists @($nested[0]) -RelPath 'other/keep.log' -IsDirectory $false) $true

# ---- configuration: defaults load, host values override, lists survive
$temp = Join-Path ([IO.Path]::GetTempPath()) ('rig-health-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force -Path $temp | Out-Null
try {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'config.default.json') -Destination $temp
    $defaults = Initialize-RigHealth -Root $temp -Source 'test'
    Check 'restart is off by default' $defaults.network.allowReboot $false
    Check 'default has probes' ($defaults.network.internetProbes.Count -ge 3) $true
    Check 'probe is a table' ($defaults.network.internetProbes[0] -is [hashtable]) $true
    foreach ($pattern in @($defaults.disk.neverDelete)) { Check "neverDelete compiles: $pattern" ('x' -match $pattern) $false }
    foreach ($rule in @($defaults.disk.rules)) {
        Check "rule $($rule.name) has a root" ([bool]$rule.root) $true
        Check "rule $($rule.name) kind" (@('files', 'children') -contains $rule.kind) $true
        Check "rule $($rule.name) has retention" ($rule.days -is [hashtable]) $true
        foreach ($protected in 'C:\rad-hil\harness\run.py', 'C:\rad-hil\venv\Scripts\python.exe', 'C:\rad-hil\fixture.json', 'C:\rad-hil\locks\ossm.lock',
            'C:\rad-hil\rs485-guard\status.json', 'C:\rad-hil\release-worker\queue-token.dpapi', 'C:\rad-hil\identity\unit.bin', 'C:\rad-hil\tools\ffmpeg-7.1\ffmpeg.exe') {
            $verdict = Test-JanitorCandidate -FullPath $protected -RuleRoot 'C:\' -AgeDays 9999 -LimitDays 0 -MinAgeHours 0 -IsReparsePoint $false -NeverDelete @($defaults.disk.neverDelete)
            Check "never deletes $protected" $verdict.ok $false
        }
    }
    '{ "network": { "allowReboot": true, "profiles": ["bench"] }, "memory": { "expendableProcesses": ["a", "b"] } }' | Set-Content -LiteralPath (Join-Path $temp 'config.json')
    $merged = Initialize-RigHealth -Root $temp -Source 'test'
    Check 'host switches restart on' $merged.network.allowReboot $true
    Check 'host names a profile' $merged.network.profiles[0] 'bench'
    Check 'other defaults stay' $merged.network.maxRebootsPerDay 2
    Check 'host list replaces the default list' ($merged.memory.expendableProcesses -join ',') 'a,b'

    # state survives a round trip, lists and nested tables included
    Save-RigState 'roundtrip' @{ steps = @{ 'reconnect-wifi' = 123 }; reboots = @(); stepsThisOutage = @('a'); downSince = 5 }
    $back = Read-RigState 'roundtrip'
    Check 'state nested table' $back.steps['reconnect-wifi'] 123
    Check 'state empty list' (@($back.reboots).Count) 0
    Check 'state one-item list' (@($back.stepsThisOutage).Count) 1
    Check 'missing state is empty' ((Read-RigState 'absent').Count) 0
    Write-RigEvent 'test' @{ n = 1 }
    Check 'event written' ((Get-Content -LiteralPath (Join-Path $temp 'state\events.jsonl') | Select-Object -Last 1 | ConvertFrom-Json).kind) 'test'

    # ---- what a checkout holds, read from its files; nothing in it is ever run
    function New-AgedFile {
        param([string]$Path, [double]$AgeDays)
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
        [IO.File]::WriteAllText($Path, 'x')
        (Get-Item -LiteralPath $Path).LastWriteTimeUtc = (Get-Date).ToUniversalTime().AddDays(-$AgeDays)
    }
    function Set-TreeAge {
        param([string]$Path, [double]$AgeDays)
        $when = (Get-Date).ToUniversalTime().AddDays(-$AgeDays)
        Get-ChildItem -LiteralPath $Path -Recurse -Force | Sort-Object { $_.FullName.Length } -Descending | ForEach-Object {
            if (-not $_.PSIsContainer -and $_.IsReadOnly) { $_.IsReadOnly = $false }   # git objects are read-only
            $_.LastWriteTimeUtc = $when
        }
        (Get-Item -LiteralPath $Path -Force).LastWriteTimeUtc = $when
    }
    $worktree = Join-Path $temp 'worktree'
    New-Item -ItemType Directory -Force -Path $worktree | Out-Null
    [IO.File]::WriteAllText((Join-Path $worktree '.git'), 'gitdir: ../elsewhere/.git/worktrees/x')
    Check 'checkout: a .git file points elsewhere' ([bool](Get-CheckoutWorkAtRisk -Path $worktree)) $true
    Check 'checkout: no .git, no checkout' (Get-CheckoutWorkAtRisk -Path $temp) ''

    $git = ''
    $found = @(Get-Command git -CommandType Application -ErrorAction SilentlyContinue)
    if ($found.Count) { $git = $found[0].Path } elseif (Test-Path -LiteralPath 'C:\Program Files\Git\cmd\git.exe') { $git = 'C:\Program Files\Git\cmd\git.exe' }
    $haveGit = [bool]$git
    $marker = Join-Path $temp 'ran.txt'
    if ($haveGit) {
        # Native stderr must not count as an error here: git reports progress on it.
        function Invoke-Git { $ErrorActionPreference = 'Continue'; & $git -c user.name=test -c user.email=test@example.invalid @args 2>&1 | Out-Null }
        $origin = Join-Path $temp 'origin.git'
        Invoke-Git init --quiet --bare $origin
        function New-Checkout {
            # A clone with a commit of its own, pushed to a branch named after the
            # directory unless -Unpushed.
            param([string]$Path, [switch]$Unpushed, [hashtable]$Files = @{ 'main.c' = 'int main;' })
            Invoke-Git clone --quiet $origin $Path
            foreach ($name in $Files.Keys) {
                $file = [IO.Path]::Combine($Path, $name)
                New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($file)) | Out-Null
                [IO.File]::WriteAllText($file, $Files[$name])
            }
            Invoke-Git -C $Path add --all
            Invoke-Git -C $Path commit --quiet -m (Split-Path -Leaf $Path)
            if (-not $Unpushed) { Invoke-Git -C $Path push --quiet origin ('HEAD:refs/heads/' + (Split-Path -Leaf $Path)); Invoke-Git -C $Path fetch --quiet origin }
        }
        function Set-CheckoutAge {
            # Ages a checkout as if it had been left alone: its files, then git's record
            # of them, which git writes after the files.
            param([string]$Path, [double]$AgeDays)
            Set-TreeAge $Path $AgeDays
            Invoke-Git -C $Path update-index -q --refresh
            Set-TreeAge (Join-Path $Path '.git') ($AgeDays - 0.001)
        }
        function Add-RunnableSettings {
            # A checkout's own settings that name programs for git to run. The file keeps its age.
            param([string]$Path)
            $config = Get-Item -LiteralPath ([IO.Path]::Combine($Path, '.git', 'config')) -Force
            $written = $config.LastWriteTimeUtc
            $command = 'echo ran >> \"' + ($marker -replace '\\', '/') + '\"'
            [IO.File]::AppendAllText($config.FullName, "[core]`n`tfsmonitor = $command`n`tpager = $command`n")
            $config.LastWriteTimeUtc = $written
        }

        $checkouts = Join-Path $temp 'checkouts'
        $at = @{}
        foreach ($name in 'pushed', 'unpushed', 'untracked', 'stash', 'staged', 'edited', 'racy', 'built', 'behind', 'detached', 'detached-commit', 'merging', 'split', 'settings') {
            $at[$name] = Join-Path $checkouts $name
            if ($name -eq 'unpushed') { New-Checkout $at[$name] -Unpushed }
            elseif ($name -eq 'built') {
                New-Checkout $at[$name] -Files @{ '.gitignore' = ".pio/`nsdkconfig.*`n!sdkconfig.defaults`n__pycache__/`n"
                    'software/firmware/sdkconfig.defaults' = 'CONFIG_X=y'; 'software/firmware/src/main.c' = 'int main;'; 'software/scripts/hook.py' = 'pass' }
            }
            else { New-Checkout $at[$name] }
        }
        [IO.File]::WriteAllText((Join-Path $at.untracked 'notes.txt'), 'work')
        [IO.File]::WriteAllText((Join-Path $at.stash 'main.c'), 'int main(void);')
        Invoke-Git -C $at.stash stash --quiet
        [IO.File]::WriteAllText((Join-Path $at.staged 'more.c'), 'int more;')
        Invoke-Git -C $at.staged add more.c
        Invoke-Git -C $at.built update-index --index-version 4
        $other = Join-Path $temp 'other'
        Invoke-Git clone --quiet --branch behind $origin $other
        [IO.File]::WriteAllText((Join-Path $other 'next.c'), 'int next;')
        Invoke-Git -C $other add next.c
        Invoke-Git -C $other commit --quiet -m next
        Invoke-Git -C $other push --quiet origin HEAD:refs/heads/behind
        Invoke-Git -C $at.behind fetch --quiet origin
        Invoke-Git -C $at.detached checkout --quiet --detach
        Invoke-Git -C $at['detached-commit'] checkout --quiet --detach
        [IO.File]::WriteAllText((Join-Path $at['detached-commit'] 'main.c'), 'int main(void);')
        Invoke-Git -C $at['detached-commit'] commit --quiet -a -m detached
        foreach ($path in $at.Values) { Set-CheckoutAge $path 100 }
        # After git last looked: a same-size edit, an index older than its files, build output git ignores.
        [IO.File]::WriteAllText((Join-Path $at.edited 'main.c'), 'int mian;')
        (Get-Item -LiteralPath (Join-Path $at.edited 'main.c')).LastWriteTimeUtc = (Get-Date).ToUniversalTime().AddDays(-99)
        (Get-Item -LiteralPath ([IO.Path]::Combine($at.racy, '.git', 'index')) -Force).LastWriteTimeUtc = (Get-Date).ToUniversalTime().AddDays(-100.5)
        foreach ($output in '.pio/build/r8/firmware.bin', 'software/firmware/sdkconfig.staging-r8', 'software/scripts/__pycache__/hook.cpython-311.pyc') {
            New-AgedFile ([IO.Path]::Combine($at.built, $output)) 99
        }
        [IO.File]::WriteAllText([IO.Path]::Combine($at.merging, '.git', 'MERGE_HEAD'), (Get-Content -LiteralPath ([IO.Path]::Combine($at.merging, '.git', 'HEAD'))))
        Invoke-Git -C $at.split update-index --split-index   # an index format this does not read
        Set-TreeAge (Join-Path $at.split '.git') 99.9
        Add-RunnableSettings $at.settings

        $why = @{}
        foreach ($name in $at.Keys) { $why[$name] = Get-CheckoutWorkAtRisk -Path $at[$name] }
        function Kept { param([string]$Name, [string]$Like) Check "checkout ${Name}: <$($why[$Name])>" ($why[$Name] -like $Like) $true }
        Check 'checkout pushed: nothing at risk' $why.pushed ''
        Check 'checkout behind its remote: nothing at risk' $why.behind ''
        Check 'checkout detached at a pushed commit: nothing at risk' $why.detached ''
        Check 'checkout with ignored build output: nothing at risk' $why.built ''
        Check 'checkout with settings that name programs: nothing at risk' $why.settings ''
        Check 'and none of them ran' (Test-Path -LiteralPath $marker) $false
        Kept 'unpushed' 'branch * has commits on no remote'
        Kept 'detached-commit' 'HEAD is at a commit on no remote'
        Kept 'untracked' 'a file git does not track: notes.txt'
        Kept 'stash' 'holds a stash'
        Kept 'staged' 'the index shows staged changes'
        Kept 'edited' 'a tracked file changed: main.c'
        Kept 'racy' 'a tracked file was written after the index: *'
        Kept 'merging' 'a git operation is unfinished (MERGE_HEAD)'
        Kept 'split' 'cannot be read: *'
        [IO.File]::WriteAllText((Join-Path $at.built 'notes.txt'), 'work')
        Check 'checkout with build output and a note: kept' ((Get-CheckoutWorkAtRisk -Path $at.built) -like 'a file git does not track: notes.txt') $true
    } else {
        'note: git not found; the checkout checks were skipped'
    }

    # busy: a live holder, a dead holder, a waiting pull-request run
    $locks = Join-Path $temp 'locks'; New-Item -ItemType Directory -Force -Path $locks | Out-Null
    $rig = @{ rig = @{ lockDirs = @($locks, (Join-Path $temp 'no-such-directory')); busyProcesses = @(); busyFiles = @((Join-Path $temp 'current.json')) } }
    Check 'idle rig' (Get-RigBusy -Config $rig).busy $false
    ('{{"pid": {0}, "owner": "test", "priority": false, "since": 1}}' -f $PID) | Set-Content -LiteralPath (Join-Path $locks 'ossm.lock.holder')
    Check 'live holder' (Get-RigBusy -Config $rig).busy $true
    $holders = @(Get-RigLockHolders -Config $rig)
    Check 'holder is read' ("{0} {1} {2} {3}" -f $holders[0].lock, $holders[0].kind, $holders[0].pid, $holders[0].alive) "ossm.lock holder $PID True"
    '{"pid": 999999, "owner": "gone", "priority": false, "since": 1}' | Set-Content -LiteralPath (Join-Path $locks 'ossm.lock.holder')
    Check 'dead holder' (Get-RigBusy -Config $rig).busy $false
    '{"pid": 1, "owner": "pr", "since": 1}' | Set-Content -LiteralPath (Join-Path $locks 'radr.lock.preempt')
    Check 'waiting pull-request run' (Get-RigBusy -Config $rig).busy $true
    Remove-Item -LiteralPath (Join-Path $locks 'radr.lock.preempt')
    '{}' | Set-Content -LiteralPath (Join-Path $temp 'current.json')
    Check 'release job on file' (Get-RigBusy -Config $rig).busy $true
    Remove-Item -LiteralPath (Join-Path $temp 'current.json'), (Join-Path $locks 'ossm.lock.holder')

    # what the memory watchdog may never end
    $rules = @{ rig = @{ lockDirs = @($locks) }
        memory = @{ protectedProcesses = @('System'); protectedTrees = @('no-such-tree'); protectedCommandLines = @('rig-health-protected-marker') } }
    $mine = Get-CimInstance Win32_Process -Filter "ProcessId=$PID"
    $spawn = { param([string]$Line) return [int](Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{ CommandLine = $Line }).ProcessId }
    $stranger = & $spawn 'cmd.exe /d /c ping -n 60 127.0.0.1 >nul'
    $marked = & $spawn 'cmd.exe /d /c ping -n 60 127.0.0.1 >nul & rem rig-health-protected-marker'
    $child = Start-Process -FilePath 'cmd.exe' -ArgumentList '/d /c ping -n 60 127.0.0.1 >nul' -WindowStyle Hidden -PassThru
    Start-Sleep -Milliseconds 1500
    try {
        $before = Get-ProtectedProcessIds -Config $rules
        Check 'this run is protected' $before.ContainsKey([int]$PID) $true
        Check 'a named system process is protected' $before.ContainsKey(4) $true
        Check 'a child of this run is protected' $before.ContainsKey([int]$child.Id) $true
        Check 'an unrelated process is not' $before.ContainsKey($stranger) $false
        Check 'a matching command line is' $before.ContainsKey($marked) $true
        $grandchild = @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$marked" | Where-Object { $_.Name -eq 'PING.EXE' })
        if ($grandchild.Count) { Check 'and so is what it started' $before.ContainsKey([int]$grandchild[0].ProcessId) $true }
        Check 'the parent of this run is not, without a lock' $before.ContainsKey([int]$mine.ParentProcessId) $false
        ('{{"pid": {0}, "owner": "test", "priority": false, "since": 1}}' -f $child.Id) | Set-Content -LiteralPath (Join-Path $locks 'dtt.lock.holder')
        $held = Get-ProtectedProcessIds -Config $rules
        Check 'a lock holder brings its parents along' $held.ContainsKey([int]$mine.ParentProcessId) $true
        Remove-Item -LiteralPath (Join-Path $locks 'dtt.lock.holder')
    } finally {
        foreach ($id in @($stranger, $marked, $child.Id)) {
            Get-CimInstance Win32_Process -Filter "ParentProcessId=$id" -ErrorAction SilentlyContinue | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
            Stop-Process -Id $id -Force -ErrorAction SilentlyContinue
        }
    }

    # the maintenance flag pauses, and a forgotten one stops counting
    $flag = Join-Path $temp 'maintenance.flag'
    Check 'no flag' (Test-RigMaintenance) $false
    'test' | Set-Content -LiteralPath $flag
    Check 'flag set' (Test-RigMaintenance) $true
    (Get-Item -LiteralPath $flag).LastWriteTime = (Get-Date).AddHours(-13)
    Check 'forgotten flag' (Test-RigMaintenance) $false
    Remove-Item -LiteralPath $flag

    # ---- the janitor, end to end, in a temporary tree
    $shell = (Get-Process -Id $PID).Path
    $janitor = Join-Path $PSScriptRoot 'Invoke-Janitor.ps1'
    $tree = Join-Path $temp 'tree'
    $outside = Join-Path $temp 'outside'
    New-AgedFile (Join-Path $outside 'precious.txt') 400
    New-AgedFile (Join-Path $tree 'builds\old\a\firmware.bin') 10
    New-AgedFile (Join-Path $tree 'builds\fresh\firmware.bin') 1
    New-AgedFile (Join-Path $tree 'builds\mixed\ancient.bin') 100
    New-AgedFile (Join-Path $tree 'builds\mixed\recent.bin') 1
    New-AgedFile (Join-Path $tree 'builds\keep-me\firmware.bin') 100
    New-AgedFile (Join-Path $tree 'builds\holds-a-link\firmware.bin') 100
    New-AgedFile (Join-Path $tree 'builds\loose-old-file.zip') 100
    & cmd.exe /d /c mklink /J (Join-Path $tree 'builds\holds-a-link\inner') $outside | Out-Null
    & cmd.exe /d /c mklink /J (Join-Path $tree 'builds\link') $outside | Out-Null
    foreach ($name in 'old', 'keep-me', 'holds-a-link') { Set-TreeAge (Join-Path $tree "builds\$name") 100 }
    (Get-Item -LiteralPath (Join-Path $outside 'precious.txt')).LastWriteTimeUtc = (Get-Date).ToUniversalTime().AddDays(-400)
    foreach ($age in 30, 25, 20, 3, 1) { New-AgedFile (Join-Path $tree "logs\Runner_$age.log") $age }
    New-AgedFile (Join-Path $tree 'logs\sub\Worker_40.log') 40
    New-AgedFile (Join-Path $tree 'logs\notes.txt') 400
    New-AgedFile (Join-Path $tree 'temp\stale\x.tmp') 4000
    Set-TreeAge (Join-Path $tree 'temp\stale') 4000
    New-AgedFile (Join-Path $tree 'dumps\MEMORY.DMP') 40
    New-AgedFile (Join-Path $tree 'dumps\other.dmp') 40
    New-AgedFile (Join-Path $tree 'dumps\deep\MEMORY.DMP') 40

    if ($haveGit) {
        foreach ($name in 'repo-pushed', 'repo-unpushed', 'repo-dirty', 'repo-stash', 'repo-settings') {
            $repo = Join-Path $tree "builds\$name"
            New-Checkout $repo -Unpushed:($name -eq 'repo-unpushed')
            if ($name -eq 'repo-dirty') { [IO.File]::WriteAllText((Join-Path $repo 'notes-not-committed.txt'), 'work') }
            if ($name -eq 'repo-stash') { [IO.File]::WriteAllText((Join-Path $repo 'main.c'), 'int main(void);'); Invoke-Git -C $repo stash --quiet }
            Set-CheckoutAge $repo 100
        }
        Add-RunnableSettings (Join-Path $tree 'builds\repo-settings')
    }

    $settings = @{
        rig = @{ lockDirs = @($locks); busyProcesses = @(); busyFiles = @() }
        disk = @{
            reportOnlyModes = @('daily')
            neverDelete = @('\\builds\\keep-me(\\|$)')
            rules = @(
                @{ name = 'builds'; root = (Join-Path $tree 'builds'); kind = 'children'; days = @{ daily = 7; pressure = 2; emergency = 0.25 }; skipWhenBusy = $true; keepGitWork = $true }
                @{ name = 'logs'; root = (Join-Path $tree 'logs'); kind = 'files'; include = @('*.log'); days = @{ daily = 14; pressure = 3; emergency = 0.04 }; keepNewest = 2 }
                @{ name = 'temp'; root = (Join-Path $tree 't*p'); kind = 'children'; days = @{ daily = 7; pressure = 2; emergency = 0.5 }; olderThanBoot = $true }
                @{ name = 'dump'; root = (Join-Path $tree 'dumps'); kind = 'files'; recurse = $false; include = @('MEMORY.DMP'); days = @{ daily = 30; pressure = 3; emergency = 0.25 } }
                @{ name = 'switched-off'; root = $outside; kind = 'children'; days = @{ daily = -1; pressure = -1; emergency = -1 } }
                @{ name = 'missing-root'; root = (Join-Path $tree 'never-created'); kind = 'children'; days = @{ daily = 1; pressure = 1; emergency = 1 } }
            )
        }
    }
    function Save-Settings { [IO.File]::WriteAllText((Join-Path $temp 'config.json'), ($settings | ConvertTo-Json -Depth 8)) }
    function Exists { param([string]$Relative) return (Test-Path -LiteralPath (Join-Path $tree $Relative)) }
    function Invoke-TestJanitor { param([string[]]$More = @(), [string]$Mode = 'Daily') return @(& $shell -NoProfile -ExecutionPolicy Bypass -File $janitor -Root $temp -Mode $Mode @More) }

    Save-Settings
    $listed = (Invoke-TestJanitor @('-DryRun')) -join "`n"
    Check 'dry run names the old build' ($listed -match [regex]::Escape((Join-Path $tree 'builds\old'))) $true
    Check 'dry run leaves no status' (Test-Path -LiteralPath (Join-Path $temp 'state\janitor-status.json')) $false
    Check 'dry run removes nothing' (Exists 'builds\old\a\firmware.bin') $true

    [void](Invoke-TestJanitor)
    Check 'report-only mode removes nothing' (Exists 'builds\old\a\firmware.bin') $true
    Check 'report-only mode says so' (Read-RigState 'janitor-status').reportOnly $true
    Check 'report-only mode lists the old build' (((Get-Content -LiteralPath (Join-Path $temp 'state\janitor-last-daily.txt')) -join "`n") -match 'builds\\old') $true

    $settings.disk.reportOnlyModes = @()
    Save-Settings
    ('{{"pid": {0}, "owner": "test", "priority": false, "since": 1}}' -f $PID) | Set-Content -LiteralPath (Join-Path $locks 'ossm.lock.holder')
    [void](Invoke-TestJanitor)
    Check 'a held fixture keeps the build rule waiting' (Exists 'builds\old\a\firmware.bin') $true
    Check 'and it is on record' (Read-RigState 'janitor-status').waitingForIdle $true
    Check 'log rule runs all the same' (Exists 'logs\Runner_30.log') $false
    Remove-Item -LiteralPath (Join-Path $locks 'ossm.lock.holder')

    [void](Invoke-TestJanitor)
    Check 'old build removed' (Exists 'builds\old') $false
    Check 'old loose file removed' (Exists 'builds\loose-old-file.zip') $false
    Check 'fresh build kept' (Exists 'builds\fresh\firmware.bin') $true
    Check 'newest write counts for the whole tree' (Exists 'builds\mixed\ancient.bin') $true
    Check 'protected name kept' (Exists 'builds\keep-me\firmware.bin') $true
    Check 'link itself kept' (Exists 'builds\link') $true
    Check 'directory holding a link removed' (Exists 'builds\holds-a-link') $false
    Check 'what a link points at is never touched' (Test-Path -LiteralPath (Join-Path $outside 'precious.txt')) $true
    Check 'a rule that is switched off removes nothing' (Test-Path -LiteralPath (Join-Path $outside 'precious.txt')) $true
    Check 'old logs removed' ("{0}{1}{2}" -f (Exists 'logs\Runner_30.log'), (Exists 'logs\Runner_25.log'), (Exists 'logs\Runner_20.log')) 'FalseFalseFalse'
    Check 'newest logs kept' ("{0}{1}" -f (Exists 'logs\Runner_3.log'), (Exists 'logs\Runner_1.log')) 'TrueTrue'
    Check 'logs in subdirectories count' (Exists 'logs\sub\Worker_40.log') $false
    Check 'other files in the log directory kept' (Exists 'logs\notes.txt') $true
    Check 'wildcard root resolved and stale temp removed' (Exists 'temp\stale') $false
    Check 'named dump removed' (Exists 'dumps\MEMORY.DMP') $false
    Check 'other dump kept' (Exists 'dumps\other.dmp') $true
    Check 'no recursion when switched off' (Exists 'dumps\deep\MEMORY.DMP') $true
    Check 'run finished idle' (Read-RigState 'janitor-status').waitingForIdle $false
    if ($haveGit) {
        Check 'pushed checkout removed' (Exists 'builds\repo-pushed') $false
        Check 'unpushed commits kept' (Exists 'builds\repo-unpushed\main.c') $true
        Check 'uncommitted work kept' (Exists 'builds\repo-dirty\notes-not-committed.txt') $true
        Check 'a stash kept' (Exists 'builds\repo-stash\main.c') $true
        Check 'a clean checkout with settings that name programs removed' (Exists 'builds\repo-settings') $false
        Check 'and nothing it names ran' (Test-Path -LiteralPath $marker) $false
        Check 'kept work is listed' (((Get-Content -LiteralPath (Join-Path $temp 'state\janitor-last-daily.txt')) -join "`n") -match 'KEPT: holds uncommitted or unpushed work') $true
    } else {
        'note: git not found; the unpushed-work checks were skipped'
    }

    # an emergency that the ordinary rules end leaves work alone; one that persists takes it too
    $settings.disk.emergencyFreeGB = 0
    Save-Settings
    Set-TreeAge (Join-Path $tree 'builds\fresh') 1   # the directory itself was made a moment ago, and its own time counts
    [void](Invoke-TestJanitor -Mode 'Emergency')
    Check 'emergency removes what is a day old' (Exists 'builds\fresh') $false
    Check 'emergency still keeps the protected name' (Exists 'builds\keep-me\firmware.bin') $true
    Check 'emergency that ended made one pass' (Read-RigState 'janitor-status').unguardedPass $false
    if ($haveGit) { Check 'emergency that ended keeps unpushed work' (Exists 'builds\repo-unpushed\main.c') $true }
    $settings.disk.emergencyFreeGB = 1000000000
    Save-Settings
    [void](Invoke-TestJanitor -Mode 'Emergency')
    Check 'emergency that persists makes a second pass' (Read-RigState 'janitor-status').unguardedPass $true
    if ($haveGit) { Check 'emergency that persists takes unpushed work' (Exists 'builds\repo-unpushed') $false }
    Check 'even then the protected name stays' (Exists 'builds\keep-me\firmware.bin') $true
    Check 'even then a link target stays' (Test-Path -LiteralPath (Join-Path $outside 'precious.txt')) $true
    Check 'even then the link stays' (Exists 'builds\link') $true

    if ($Smoke) {
        $settings.disk.Remove('emergencyFreeGB')   # back to the default limits for the look at the real machine
        Save-Settings
        foreach ($script in 'Watch-Network.ps1', 'Watch-Resources.ps1') {
            $out = @(& $shell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot $script) -Root $temp -DryRun 2>&1)
            Check "$script dry run exits cleanly" $LASTEXITCODE 0
            "--- $script -DryRun"; $out | ForEach-Object { "    $_" }
        }
    }
} finally {
    Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
}

"{0} checks, {1} failed" -f $script:Checks, $script:Failures
if ($script:Failures -gt 0) { exit 1 }
exit 0
