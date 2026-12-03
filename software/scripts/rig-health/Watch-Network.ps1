# Keeps the Test Rig on its Wi-Fi network and on the tailnet. Runs once a minute
# as SYSTEM from the "RAD Rig Health Network" scheduled task; needs no login, no
# network and nobody watching.
#
# Each run reads the facts, names the first broken layer (Get-NetworkVerdict)
# and runs the most escalated repair step that is due (Select-RepairStep):
# reconnect, renew the lease, restart the adapter, restart WLAN AutoConfig,
# reload the adapter's driver and, only when switched on and nothing is using
# the rig, restart Windows. It keeps trying for as long as the fault lasts.
param(
    [string]$Root = $PSScriptRoot,
    [switch]$DryRun,
    [string]$RunStep = ''   # run one rung of the ladder by hand, for example restart-adapter
)
$ErrorActionPreference = 'Continue'
$ProgressPreference = 'SilentlyContinue'
. (Join-Path $PSScriptRoot 'RigHealth.Common.ps1')
. (Join-Path $PSScriptRoot 'RigHealth.Tasks.ps1')
$Config = Initialize-RigHealth -Root $Root -Source 'network'
$Tailscale = [string]$Config.network.tailscaleExe

function Test-TcpPort {
    param([string]$Address, [int]$Port, [int]$TimeoutMs)
    $client = New-Object System.Net.Sockets.TcpClient
    try {
        $pending = $client.BeginConnect($Address, $Port, $null, $null)
        if (-not $pending.AsyncWaitHandle.WaitOne($TimeoutMs)) { return $false }
        $client.EndConnect($pending)
        return $client.Connected
    } catch { return $false } finally { $client.Close() }
}

function Test-Ping {
    param([string]$Address, [int]$TimeoutMs = 800, [int]$Count = 2)
    $ping = New-Object System.Net.NetworkInformation.Ping
    try {
        for ($i = 0; $i -lt $Count; $i++) {
            try { if ($ping.Send($Address, $TimeoutMs).Status -eq 'Success') { return $true } } catch { }
        }
        return $false
    } finally { $ping.Dispose() }
}

function Get-WlanInterface {
    # Parsed "netsh wlan show interfaces" for one adapter. Never asks for keys.
    param([string]$Name)
    $info = @{ state = ''; ssid = ''; profile = ''; signal = '' }
    $shown = Invoke-RigExternal -File 'netsh.exe' -Arguments 'wlan show interfaces' -TimeoutSec 15
    $current = $false
    foreach ($line in ($shown.out -split "`r?`n")) {
        if ($line -match '^\s*Name\s*:\s*(.+?)\s*$') { $current = ($Matches[1] -eq $Name); continue }
        if (-not $current) { continue }
        if ($line -match '^\s*State\s*:\s*(.+?)\s*$') { $info.state = $Matches[1] }
        elseif ($line -match '^\s*SSID\s*:\s*(.+?)\s*$') { $info.ssid = $Matches[1] }
        elseif ($line -match '^\s*Profile\s*:\s*(.+?)\s*$') { $info.profile = $Matches[1] }
        elseif ($line -match '^\s*Signal\s*:\s*(.+?)\s*$') { $info.signal = $Matches[1] }
    }
    return $info
}

function Get-VisibleNetworks {
    $shown = Invoke-RigExternal -File 'netsh.exe' -Arguments 'wlan show networks' -TimeoutSec 15
    $names = @()
    foreach ($line in ($shown.out -split "`r?`n")) {
        if ($line -match '^SSID \d+\s*:\s*(.+?)\s*$') { $names += $Matches[1] }
    }
    return $names
}

function Get-SavedProfiles {
    $shown = Invoke-RigExternal -File 'netsh.exe' -Arguments 'wlan show profiles' -TimeoutSec 15
    $names = @()
    foreach ($line in ($shown.out -split "`r?`n")) {
        if ($line -match 'All User Profile\s*:\s*(.+?)\s*$') { $names += $Matches[1] }
    }
    return $names
}

function Get-NetworkFacts {
    param([hashtable]$State)
    $facts = @{
        internet = $false; dns = $false
        wifiPresent = $false; wifiEnabled = $false; wlanService = ''; wifiConnected = $false
        wifiName = ''; wifiPnpId = ''; ssid = ''; profile = ''; signal = ''
        hasAddress = $false; gateway = ''; gatewayReachable = $false
        tsInstalled = $false; tsService = ''; tsBackend = ''; tsOnline = $null
    }

    foreach ($probe in @($Config.network.internetProbes)) {
        if (Test-TcpPort -Address ([string]$probe.address) -Port ([int]$probe.port) -TimeoutMs 2500) { $facts.internet = $true; break }
    }
    if ($facts.internet) {
        foreach ($name in @($Config.network.dnsProbes)) {
            try {
                if (Resolve-DnsName -Name $name -Type A -DnsOnly -QuickTimeout -ErrorAction Stop) { $facts.dns = $true; break }
            } catch { }
        }
    }

    $wifi = $null
    try {
        # A disabled adapter reports no medium, so also take the one that worked last and anything named like Wi-Fi.
        $all = @(Get-NetAdapter -Physical -ErrorAction Stop | Where-Object {
                $_.NdisPhysicalMedium -eq 9 -or $_.PhysicalMediaType -match '802\.11' -or
                ($State.lastGoodPnpId -and $_.PnPDeviceID -eq $State.lastGoodPnpId) -or
                $_.Name -match 'Wi-?Fi|WLAN|Wireless' -or $_.InterfaceDescription -match 'Wi-?Fi|WLAN|Wireless|802\.11'
            })
        $match = [string]$Config.network.adapterMatch
        if ($match) { $all = @($all | Where-Object { $_.Name -match $match -or $_.InterfaceDescription -match $match }) }
        # Prefer the adapter that worked last, then one that is up.
        $wifi = $all | Sort-Object @{ Expression = { $_.PnPDeviceID -eq $State.lastGoodPnpId }; Descending = $true }, @{ Expression = { $_.Status -eq 'Up' }; Descending = $true } | Select-Object -First 1
    } catch { }
    if ($wifi) {
        $facts.wifiPresent = $true
        $facts.wifiName = [string]$wifi.Name
        $facts.wifiPnpId = [string]$wifi.PnPDeviceID
        $facts.wifiEnabled = ($wifi.Status -ne 'Disabled' -and $wifi.Status -ne 'Not Present')
        $wlanService = Get-Service -Name 'WlanSvc' -ErrorAction SilentlyContinue
        if ($wlanService) { $facts.wlanService = [string]$wlanService.Status }
        $wlan = Get-WlanInterface -Name $facts.wifiName
        $facts.wifiConnected = ($wlan.state -eq 'connected')
        $facts.ssid = $wlan.ssid; $facts.profile = $wlan.profile; $facts.signal = $wlan.signal
        try {
            $address = Get-NetIPAddress -InterfaceIndex $wifi.ifIndex -AddressFamily IPv4 -ErrorAction Stop |
                Where-Object { $_.IPAddress -notmatch '^169\.254\.' } | Select-Object -First 1
            $route = Get-NetRoute -InterfaceIndex $wifi.ifIndex -DestinationPrefix '0.0.0.0/0' -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($address -and $route) {
                $facts.hasAddress = $true
                $facts.gateway = [string]$route.NextHop
                # Some access points drop pings, so an answered ARP also counts. The verdict
                # only reads this when the internet probes failed too.
                $facts.gatewayReachable = (Test-Ping -Address $facts.gateway)
                if (-not $facts.gatewayReachable) {
                    $neighbor = Get-NetNeighbor -InterfaceIndex $wifi.ifIndex -IPAddress $facts.gateway -ErrorAction SilentlyContinue | Select-Object -First 1
                    if ($neighbor -and $neighbor.LinkLayerAddress -match '[1-9A-Fa-f]' -and @('Reachable', 'Stale', 'Delay', 'Probe', 'Permanent') -contains [string]$neighbor.State) {
                        $facts.gatewayReachable = $true
                    }
                }
            }
        } catch { }
    }

    if ($Tailscale -and (Test-Path -LiteralPath $Tailscale)) {
        $facts.tsInstalled = $true
        $service = Get-Service -Name 'Tailscale' -ErrorAction SilentlyContinue
        $facts.tsService = if ($service) { [string]$service.Status } else { 'Missing' }
        if ($facts.tsService -eq 'Running') {
            $status = Invoke-RigExternal -File $Tailscale -Arguments 'status --json' -TimeoutSec 12
            if ($status.out) {
                try {
                    $parsed = $status.out | ConvertFrom-Json
                    $facts.tsBackend = [string]$parsed.BackendState
                    # Self.Online is the coordination server's last word and goes stale once the
                    # node is cut off, so the daemon's own health warnings decide as well.
                    $online = $true
                    if ($parsed.Self -and $parsed.Self.Online -eq $false) { $online = $false }
                    $pattern = [string]$Config.network.tailscaleUnhealthyPattern
                    if ($pattern -and (@($parsed.Health) -join ' ') -match $pattern) { $online = $false }
                    $facts.tsOnline = $online
                } catch { $facts.tsBackend = 'Unreadable' }
            } else { $facts.tsBackend = 'NoAnswer' }
        }
    }
    return $facts
}

function Restart-ServiceBounded {
    param([string]$Name)
    $stop = Invoke-RigExternal -File 'sc.exe' -Arguments "stop $Name" -TimeoutSec 20
    for ($i = 0; $i -lt 25; $i++) {
        $service = Get-Service -Name $Name -ErrorAction SilentlyContinue
        if (-not $service -or $service.Status -eq 'Stopped') { break }
        Start-Sleep -Seconds 1
    }
    $start = Invoke-RigExternal -File 'sc.exe' -Arguments "start $Name" -TimeoutSec 20
    return ('stop rc={0}; start rc={1}' -f $stop.code, $start.code)
}

function Invoke-RepairStep {
    # Runs one step. Returns a short description of what happened. Never throws.
    param([string]$Step, [hashtable]$Facts, [hashtable]$State)
    $name = if ($Facts.wifiName) { $Facts.wifiName } else { [string]$State.lastGoodAdapter }
    $pnpId = if ($Facts.wifiPnpId) { $Facts.wifiPnpId } else { [string]$State.lastGoodPnpId }
    try {
        switch ($Step) {
            'reconnect-wifi' {
                $wanted = @(@($Config.network.profiles) + @([string]$State.lastGoodProfile) + @(Get-SavedProfiles) | Where-Object { $_ } | Select-Object -Unique)
                if ($wanted.Count -eq 0) { return 'no saved Wi-Fi profile to connect to' }
                $visible = @(Get-VisibleNetworks)
                $choice = $wanted | Where-Object { $visible -contains $_ } | Select-Object -First 1
                $note = ''
                if (-not $choice) { $choice = $wanted[0]; $note = ' (not on the air right now)' }
                $done = Invoke-RigExternal -File 'netsh.exe' -Arguments ('wlan connect name="{0}" interface="{1}"' -f $choice, $name) -TimeoutSec 20
                return ('asked to join "{0}"{1}: {2}' -f $choice, $note, (($done.out + ' ' + $done.err).Trim() -replace '\s+', ' '))
            }
            'enable-adapter' {
                Enable-NetAdapter -Name $name -Confirm:$false -ErrorAction Stop
                return "enabled adapter $name"
            }
            'renew-dhcp' {
                $done = Invoke-RigExternal -File 'ipconfig.exe' -Arguments ('/renew "{0}"' -f $name) -TimeoutSec 45
                Clear-DnsClientCache -ErrorAction SilentlyContinue
                return ('lease renewal rc={0}{1}; name cache cleared' -f $done.code, $(if ($done.timedOut) { ' (timed out)' } else { '' }))
            }
            'flush-dns' {
                Clear-DnsClientCache -ErrorAction Stop
                return 'name cache cleared'
            }
            'restart-adapter' {
                Disable-NetAdapter -Name $name -Confirm:$false -ErrorAction Stop
                Start-Sleep -Seconds 4
                Enable-NetAdapter -Name $name -Confirm:$false -ErrorAction Stop
                return "adapter $name switched off and on"
            }
            'restart-wlan-service' {
                return ('WLAN AutoConfig restarted: ' + (Restart-ServiceBounded -Name 'WlanSvc'))
            }
            'rescan-devices' {
                $done = Invoke-RigExternal -File 'pnputil.exe' -Arguments '/scan-devices' -TimeoutSec 40
                return "device rescan rc=$($done.code)"
            }
            'reload-driver' {
                if (-not $pnpId) { return 'no adapter on record to reload' }
                $done = Invoke-RigExternal -File 'pnputil.exe' -Arguments ('/restart-device "{0}"' -f $pnpId) -TimeoutSec 60
                if (-not $done.ok) {
                    Disable-PnpDevice -InstanceId $pnpId -Confirm:$false -ErrorAction SilentlyContinue
                    Start-Sleep -Seconds 4
                    Enable-PnpDevice -InstanceId $pnpId -Confirm:$false -ErrorAction SilentlyContinue
                }
                [void](Invoke-RigExternal -File 'pnputil.exe' -Arguments '/scan-devices' -TimeoutSec 40)
                return "adapter device restarted (pnputil rc=$($done.code))"
            }
            'start-tailscale-service' {
                Start-Service -Name 'Tailscale' -ErrorAction Stop
                return 'Tailscale service started'
            }
            'tailscale-up' {
                # Bare "up" only sets WantRunning. With any flag Tailscale insists on every
                # non-default setting being repeated and would refuse.
                $done = Invoke-RigExternal -File $Tailscale -Arguments 'up' -TimeoutSec 30
                return "tailscale up rc=$($done.code)"
            }
            'restart-tailscale' {
                return ('Tailscale service restarted: ' + (Restart-ServiceBounded -Name 'Tailscale'))
            }
            'reboot' {
                $done = Invoke-RigExternal -File 'shutdown.exe' -Arguments '/r /t 60 /c "RAD Rig Health: Wi-Fi could not be recovered; restarting Windows."' -TimeoutSec 15
                return "Windows restart requested in 60 s (rc=$($done.code))"
            }
            default { return "unknown step $Step" }
        }
    } catch {
        return ('failed: ' + $_.Exception.Message)
    }
}

# ------------------------------------------------------------------------ run

$now = Get-RigEpoch
$state = Read-RigState 'network'
foreach ($key in 'verdict', 'category', 'lastGoodProfile', 'lastGoodAdapter', 'lastGoodPnpId') { if (-not $state.ContainsKey($key)) { $state[$key] = '' } }
foreach ($key in 'downSince', 'lastNoteAt') { if (-not $state.ContainsKey($key)) { $state[$key] = 0 } }
if (-not ($state['steps'] -is [hashtable])) { $state['steps'] = @{} }
if (-not $state.ContainsKey('reboots')) { $state['reboots'] = @() }
if (-not $state.ContainsKey('stepsThisOutage')) { $state['stepsThisOutage'] = @() }

if ($RunStep) {
    # Exercising a rung by hand shows that it works on this adapter before it is needed.
    if ($RunStep -eq 'reboot' -or @(Get-RepairLadder | ForEach-Object { $_.step }) -notcontains $RunStep) {
        "Not a step that can be run by hand: $RunStep"
        exit 2
    }
    $result = Invoke-RepairStep -Step $RunStep -Facts (Get-NetworkFacts -State $state) -State $state
    Write-RigEvent 'network-step-by-hand' @{ step = $RunStep; result = $result }
    $result
    exit 0
}

# A hole in the minute-by-minute record is a finding of its own: Windows was
# not running (a crash, a hang, a power cut) or this task was not.
$previous = Read-RigState 'network-status'
if ($previous.ContainsKey('epoch') -and ($now - [long]$previous.epoch) -gt 300 -and -not $DryRun) {
    $bootedAt = 0
    try { $bootedAt = Get-RigEpoch ((Get-CimInstance Win32_OperatingSystem -ErrorAction Stop).LastBootUpTime) } catch { }
    Write-RigEvent 'watchdog-gap' @{
        lastSeen = $previous.time; gapSeconds = ($now - [long]$previous.epoch)
        windowsRestarted = ($bootedAt -gt [long]$previous.epoch); secondsSinceStart = $(if ($bootedAt) { $now - $bootedAt } else { -1 })
        lastVerdict = $previous.verdict
    }
}

$facts = Get-NetworkFacts -State $state
$verdict = Get-NetworkVerdict $facts
$category = Get-VerdictCategory $verdict
$maintenance = Test-RigMaintenance
$action = $null

if ($category -eq 'healthy') {
    if ($state.category -and $state.category -ne 'healthy') {
        Write-RigEvent 'network-recovered' @{
            was = $state.verdict; downSeconds = ($now - [long]$state.downSince)
            steps = @($state.stepsThisOutage); ssid = $facts.ssid; signal = $facts.signal
        }
    }
    $state.downSince = 0
    $state.stepsThisOutage = @()
    if ($facts.wifiConnected -and $facts.profile) {
        $state.lastGoodProfile = $facts.profile
        $state.lastGoodAdapter = $facts.wifiName
        $state.lastGoodPnpId = $facts.wifiPnpId
    }
} else {
    if ($state.category -ne $category -or -not $state.downSince) {
        $state.downSince = $now
        $state.stepsThisOutage = @()
        Write-RigEvent 'network-fault' @{ verdict = $verdict; ssid = $facts.ssid; adapter = $facts.wifiName; tailscale = $facts.tsBackend }
    } elseif ($state.verdict -ne $verdict) {
        Write-RigEvent 'network-fault-changed' @{ verdict = $verdict; was = $state.verdict }
    }
    $age = $now - [long]$state.downSince
    $row = Select-RepairStep -Verdict $verdict -AgeSec $age -StepTimes $state.steps -Now $now
    if ($row -and $row.step -eq 'reboot') {
        $busy = Get-RigBusy -Config $Config
        $uptime = ((Get-Date) - (Get-CimInstance Win32_OperatingSystem).LastBootUpTime).TotalMinutes
        $wanted = @(@($Config.network.profiles) + @([string]$state.lastGoodProfile) | Where-Object { $_ })
        $visible = @(Get-VisibleNetworks)
        $onAir = (@($wanted | Where-Object { $visible -contains $_ }).Count -gt 0)
        $untried = @(Get-LowerSteps -Verdict $verdict | Where-Object { @($state.stepsThisOutage) -notcontains $_ })
        $gate = Test-RebootAllowed -Config $Config -Verdict $verdict -Maintenance $maintenance -Busy $busy.busy `
            -UptimeMin $uptime -LowerStepsTried ($untried.Count -eq 0) `
            -RebootTimes ([long[]]@($state.reboots)) -TargetNetworkVisible $onAir -Now $now
        if (-not $gate.allowed) {
            if (($now - [long]$state.lastNoteAt) -ge 1800) {
                Write-RigEvent 'reboot-withheld' @{ verdict = $verdict; downSeconds = $age; reason = $gate.reason; busy = @($busy.reasons) }
                $state.lastNoteAt = $now
            }
            # Fall back to the most escalated step short of a restart.
            $state.steps['reboot'] = $now - 21600 + 600   # look at the restart again in ten minutes
            $row = Select-RepairStep -Verdict $verdict -AgeSec $age -StepTimes $state.steps -Now $now
            if ($row -and $row.step -eq 'reboot') { $row = $null }
        } else {
            $state.reboots = @(@($state.reboots | Where-Object { $_ -and ($now - $_) -lt 86400 }) + $now)
        }
    }
    if ($row) {
        if ($maintenance -or $DryRun) {
            $action = @{ step = $row.step; result = $(if ($DryRun) { 'dry run: not executed' } else { 'maintenance flag set: not executed' }) }
        } else {
            $state.steps[$row.step] = $now
            $state.stepsThisOutage = @(@($state.stepsThisOutage) + $row.step)
            Save-RigState 'network' $state   # on record before a step that may cut this run short
            $action = @{ step = $row.step; result = (Invoke-RepairStep -Step $row.step -Facts $facts -State $state) }
        }
        Write-RigEvent 'network-repair' @{ verdict = $verdict; downSeconds = $age; step = $action.step; result = $action.result }
    } elseif ($verdict -eq 'tailscale-needs-login' -and ($now - [long]$state.lastNoteAt) -ge 3600) {
        Write-RigEvent 'tailscale-needs-login' @{ note = 'Tailscale asks for a sign-in. Only a person can do that.' }
        $state.lastNoteAt = $now
    }
}

$state.verdict = $verdict
$state.category = $category
Save-RigState 'network' $state
Save-RigState 'network-status' @{
    time = (Get-Date).ToUniversalTime().ToString('yyyy-MM-ddTHH:mm:ssZ'); epoch = $now
    verdict = $verdict; downSince = $state.downSince; maintenance = $maintenance
    adapter = $facts.wifiName; ssid = $facts.ssid; signal = $facts.signal
    internet = $facts.internet; dns = $facts.dns; gatewayReachable = $facts.gatewayReachable
    tailscale = $facts.tsBackend; tailscaleOnline = $facts.tsOnline
    lastAction = $action
}
if ($DryRun) { "verdict=$verdict"; $facts | ConvertTo-Json -Depth 4; if ($action) { $action | ConvertTo-Json } }

# Watch the task that watches this one.
if (-not $DryRun -and -not $maintenance) {
    try {
        $deadman = Get-RigHealthTasks | Where-Object { $_.name -eq 'RAD Rig Health Deadman' }
        $seen = Read-RigState $deadman.status
        $epoch = if ($seen.ContainsKey('epoch')) { [long]$seen.epoch } else { 0 }
        $done = Repair-RigHealthTask -Task $deadman -Root $Root -StatusEpoch $epoch -Now $now
        if ($done) { Write-RigEvent 'deadman-repair' @{ task = $deadman.name; action = $done } }
    } catch { }
}
exit 0
