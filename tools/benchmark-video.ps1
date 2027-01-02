# Wrap a disposable guest runner. The shell's own exit status and test
# markers are mandatory even when the VM shut down successfully.
param(
    [Parameter(Mandatory)][string]$Out,
    [ValidateSet('bench','short','release','overload','soak','resume','commands')][string]$Mode = 'short',
    [string]$Disk,
    [string]$VirtualBoxRunner,
    [switch]$VerifyOnly,
    [switch]$Device
)
$ErrorActionPreference = 'Stop'
$audio = if ($VirtualBoxRunner -or $Device) { 'device' } else { 'timed' }
if ($Mode -in 'commands','resume' -and $audio -ne 'device') { throw 'This mode needs a disposable HDA test guest' }
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
if (!$VerifyOnly) {
    if (!$Disk -or (Test-Path -LiteralPath $Out)) { throw 'Supply a disposable VHD and a new output directory' }
    $start = '/usr/bin/appserver > /boot/appserver.log 2>&1 & sleep 4'
    $test = 'sh /boot/playback-checks.sh ' + $audio + ' ' + $Mode + '; echo playback_rc=$?'
    $diskPath = (Resolve-Path -LiteralPath $Disk).Path
    if ($VirtualBoxRunner) {
        & $VirtualBoxRunner -ProfileDisk $diskPath -Out $Out -Cpus 2 -Say @($start,$test) -Wait 600 |
            Where-Object { $_ -notmatch "^Guest checks passed" }
    } else {
        $name = 'syllable-playback-' + [guid]::NewGuid().ToString('N')
        & "$PSScriptRoot\hyperv-run.ps1" -Disk $diskPath -Out $Out -Cpus 2 -Boot 6 -Say "$start; $test" -Wait 900 -PowerOff -Name $name
    }
}
$log = Get-Content -Raw -LiteralPath (Join-Path $Out 'serial1.txt')
# A console reset can immediately precede the next test's first line.
$log = $log -replace '\x1b\[[0-9;]*m', ''
if (!$log -or $log -match 'core dumped|[a-z]+ failure (line )?\d+|(?m)^playback_rc=[1-9]') {
    throw "Guest failure in $Out"
}
$kernel = Get-Content -Raw -LiteralPath (Join-Path $Out 'serial2.txt')
if (!$kernel -or $kernel -match 'panic|general protection fault|invalid pagefault|floating-point error|assertion failure|killed by signal|unimplemented system call|TLB flush timeout|HDA: Timeout waiting for response') {
    throw "Missing or failed kernel log in $Out"
}
function Assert-PlaybackLines([string]$Pattern, [int]$Count = 1) {
    if ([regex]::Matches($log, "(?m)^$Pattern\r?$").Count -ne $Count) {
        throw "Expected $Count occurrences of '$Pattern' in $Out"
    }
}
Assert-PlaybackLines 'playback_rc=0'
if ($Mode -eq 'commands') {
    Assert-PlaybackLines 'late codec replies passed'
    Assert-PlaybackLines 'codec reopen and format retry passed'
    Assert-PlaybackLines 'playing codec recovery passed .*'
    Assert-PlaybackLines 'permanent codec failure bounded'
    Assert-PlaybackLines 'playback commands passed device'
    if ($kernel -notmatch 'HDA codec commands=\d+ irq=\d+ replies=\d+ max_us=\d+ resets=\d+ expired=7\b') {
        throw 'Missing command measurements or unexpected timeout count'
    }
    foreach ($event in @('HDA test fault=1 pending=0 result=0', 'HDA test fault=2 pending=1 result=0',
                         'HDA: codec recovered initial=1', 'HDA: codec recovery failed')) {
        if ([regex]::Matches($kernel, $event).Count -ne 1) { throw "Expected one $event" }
    }
    if ([regex]::Matches($kernel, 'HDA: codec recovered initial=0').Count -ne 2 -or
        [regex]::Matches($kernel, 'HDA test fault=3 pending=1 result=-\d+').Count -ne 3 -or
        [regex]::Matches($kernel, 'HDA test fault=4 pending=1 result=-\d+').Count -ne 2) {
        throw 'Unexpected codec retry count'
    }
    Write-Output "Verified codec timeout recovery in $Out"
    return
}
if ($Mode -eq 'resume') {
    Assert-PlaybackLines 'paused suspend and reopen passed'
    Assert-PlaybackLines 'playing suspend and resume passed .*'
    Assert-PlaybackLines 'playback resume passed device'
    if ([regex]::Matches($kernel, 'HDA resume test status=0').Count -ne 2) { throw 'Expected two HDA resumes' }
    Write-Output "Verified both HDA interruptions in $Out"
    return
}
if ($Mode -eq 'soak') {
    Assert-PlaybackLines 'sustained seconds=300 .* error=0,0'
    foreach ($id in 0,1) {
        Assert-PlaybackLines "companion $id played=\d+ underruns=\d+ starved=\d+"
    }
    Assert-PlaybackLines 'soak passed drift_ms=[\d.-]+ growth_KiB=-?\d+ cache_KiB=-?\d+ other_KiB=-?\d+ starved=\d+ recoveries=\d+'
    Assert-PlaybackLines "playback soak passed $audio"
    if ($log -match '(?m)^(sustained |companion |soak passed ).*(underruns|recoveries)=[1-9]') {
        Write-Warning "Playback completed with interruptions. Review the stream counters in $Out"
    }
    Write-Output "Verified five-minute playback and drain on $audio output in $Out"
    return
}
Assert-PlaybackLines 'pacing passed'
Assert-PlaybackLines 'phases startup=\d+ startup_slow=\d+ startup_max_ms=[\d.]+ steady=\d+ steady_slow=\d+( steady_ms=[\d./]+)?' 4
foreach ($clip in '1280x720p60 window','1280x720p60 full','1920x1080p30 full','1920x1080p60 full') {
    Assert-PlaybackLines "pace $clip .* error=0,0.*"
}
if ($Mode -ne 'bench') {
    Assert-PlaybackLines 'backlog .* audio_end_ms=\d+.*' 4
    Assert-PlaybackLines 'mix_work polls=\d+ sockets=\d+ timeouts=\d+ requests=\d+ pushes=\d+ positions=\d+ published=\d+ writes=\d+ switches=\d+ cpu_us=\d+ cpu_per_write_us=[\d.]+' 4
    Assert-PlaybackLines 'startup fps=\d+ .* total_us=\d+' 4
}
if ($Mode -eq 'overload') {
    Assert-PlaybackLines "overload passed $audio"
    Assert-PlaybackLines 'backlog stall=1 .*' 4
} elseif ($Mode -eq 'bench') {
    Assert-PlaybackLines "playback benchmark passed $audio"
    Assert-PlaybackLines 'mix direct .*' 3
    Assert-PlaybackLines 'mix shared .*' 21
    if ($audio -eq 'device') { Assert-PlaybackLines 'device passed' 3 }
    else { Assert-PlaybackLines 'mix passed' 3 }
} else {
    Assert-PlaybackLines "playback checks passed $audio"
    Assert-PlaybackLines 'indexed recovery, pixels, rewind and fallback passed'
    Assert-PlaybackLines 'CPU state .* migrations \d+'
    $sessions = if ($Mode -eq 'release') { 256 } else { 16 }
    Assert-PlaybackLines "resampling passed sessions=$sessions clips=\d+"
    Assert-PlaybackLines 'events passed' $(if ($audio -eq 'device') { 2 } else { 1 })
    Assert-PlaybackLines 'resize geometry_us=\d+ paint_us=\d+ cached_us=-?\d+ fresh_us=\d+ .* error=0,0'
    Assert-PlaybackLines 'transitions passed .*'
    Assert-PlaybackLines 'pressure recovery passed'
    Assert-PlaybackLines 'fullscreen desktop round trip passed'
    Assert-PlaybackLines 'background playlist, tail and minimized completion passed'
    if ($audio -eq 'device') { Assert-PlaybackLines 'recovery passed' }
    Assert-PlaybackLines 'decoder video .*' 4
    Assert-PlaybackLines 'decoder audio .*' 4
    Assert-PlaybackLines 'latency start_us=\d+ threads=\d+ .* writes=\d+/.*' 4
    Assert-PlaybackLines 'delivery .*' 4
    Assert-PlaybackLines 'refills .* gap_step=\d+ before_poll_us=-?\d+ poll_us=-?\d+ excess_us=-?\d+' 4
}
Write-Output "Verified $Mode playback on $audio output in $Out"
