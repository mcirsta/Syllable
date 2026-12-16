# Measures the network between Windows and our system in a Hyper-V machine
# (open item 180): ping, and 50 MB each way over TCP.
#
#   hyperv-net.ps1 -Disk VHD -Out DIR [-Cpus N] [-LegacyNet]
#
# The machine is the one of hyperv-run.ps1, which this starts; VHD, OUT and
# -LegacyNet are the same. Its address is the one that Windows has seen for its
# network card.
param(
    [Parameter(Mandatory = $true)][string]$Disk,
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$Cpus = 2,
    [switch]$LegacyNet
)
$bytes = 800 * 65536
$say = 'dd if=/dev/zero bs=65536 count=800 | nc -l -p 5000 > /dev/null; nc -l -p 5001 < /dev/null | wc -c; sleep 15'
$run = Start-Job -ScriptBlock {
    param($s, $d, $o, $c, $say, $l)
    & $s -Disk $d -Out $o -Cpus $c -Boot 40 -Say $say -Wait 100 -Shutdown -LegacyNet:$l
} -ArgumentList (Join-Path $PSScriptRoot "hyperv-run.ps1"), $Disk, $Out, $Cpus, $say, ([bool]$LegacyNet)
$ip = $null
$end = (Get-Date).AddSeconds(90)
Start-Sleep -Seconds 20
while ($null -eq $ip -and (Get-Date) -lt $end) {
    Start-Sleep -Seconds 1
    $a = Get-VMNetworkAdapter -VMName syllable-test -ErrorAction SilentlyContinue
    if ($null -eq $a -or $a.MacAddress -match '^0*$') { continue }
    $mac = ($a.MacAddress -replace '(..)(?!$)', '$1-')
    $n = Get-NetNeighbor -AddressFamily IPv4 -LinkLayerAddress $mac -ErrorAction SilentlyContinue | Where-Object { $_.State -ne 'Unreachable' } | Select-Object -First 1
    if ($n) { $ip = $n.IPAddress }
}
"guest: mac $mac ip $ip"
function Connect-Guest($port) {
    $e = (Get-Date).AddSeconds(60)
    while ((Get-Date) -lt $e) {
        $c = New-Object System.Net.Sockets.TcpClient
        try { $c.Connect($ip, $port); return $c } catch { Start-Sleep -Milliseconds 500 }
    }
}
if ($ip) {
    ping.exe -n 4 $ip | Select-Object -Last 6
    $buf = New-Object byte[] 65536
    $c = Connect-Guest 5000
    if ($c) {
        $s = $c.GetStream(); $t = [System.Diagnostics.Stopwatch]::StartNew(); $sum = 0
        while (($n = $s.Read($buf, 0, $buf.Length)) -gt 0) { $sum += $n }
        "from the guest: $sum bytes, {0:n1} MB/s" -f ($sum / 1e6 / $t.Elapsed.TotalSeconds); $c.Close()
    } else { "no connection to port 5000" }
    $c = Connect-Guest 5001
    if ($c) {
        $s = $c.GetStream(); $t = [System.Diagnostics.Stopwatch]::StartNew()
        $sent = 0
        try {
            while ($sent -lt $bytes -and $t.Elapsed.TotalSeconds -lt 20) {
                $s.Write($buf, 0, $buf.Length); $sent += $buf.Length
                if ($sent % ($bytes / 10) -eq 0) { "  $sent at {0:n2} s" -f $t.Elapsed.TotalSeconds }
            }
            $c.Client.Shutdown('Send'); [void]$s.Read($buf, 0, 1)
        } catch { $_.Exception.Message }
        "to the guest: $sent bytes, {0:n1} MB/s" -f ($sent / 1e6 / $t.Elapsed.TotalSeconds); $c.Close()
    } else { "no connection to port 5001" }
}
Wait-Job $run -Timeout 260 | Out-Null
Receive-Job $run; Remove-Job $run -Force
