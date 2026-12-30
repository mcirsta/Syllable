# Windows PowerShell, with the two fixed VHDs from benchmark-profiles.py.
param([Parameter(Mandatory = $true)][string]$Directory)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Directory).Path
$profiles = 'i686', 'sse2', 'sse2', 'i686'
for ($i = 0; $i -lt $profiles.Length; ++$i) {
    $cpu = $profiles[$i]
    $disk = Join-Path $root "$cpu.vhd"
    $folder = Join-Path $root "hyperv-$i-$cpu"
    $vm = "syllable-bench-" + [guid]::NewGuid().ToString('N')
    if (Test-Path -LiteralPath $folder) { throw "Already exists: $folder" }
    if (!(Test-Path -LiteralPath $disk -PathType Leaf)) { throw "Missing $disk" }
    $clients = if ($i -lt 2) { 'i686 sse2' } else { 'sse2 i686' }
    Write-Output $folder
    & "$PSScriptRoot\hyperv-run.ps1" -Disk $disk -Out $folder -Cpus 2 -Boot 6 -Name $vm -BeforeKeys 'sh /boot/profile-setup' -Keys 'syllable' -Say "sh /boot/profile-run $clients long" -Wait 300 -PowerOff
    $log = Get-Content -Raw -LiteralPath (Join-Path $folder 'serial1.txt')
    if ($log -notmatch 'prepared42' -or $log -notmatch 'profile-complete' -or $log -notmatch 'hvdone42') {
        throw "Incomplete run in $folder"
    }
}
