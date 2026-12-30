# Boots our disk in a Hyper-V Generation 1 machine (open item 95) and keeps
# what it wrote in OUT: serial1.txt (Limine and the bash that init starts on
# the first serial port), serial2.txt (the kernel log), each with a .times
# file of when each piece came ("ms offset"), and pictures of the screen.
#
#   hyperv-run.ps1 -Disk VHD -Out DIR [-Cpus N] [-Boot S] [-Keys LINE,...]
#                  [-Say LINE,...] [-Wait S] [-PowerOff | -Shutdown]
#                  [-LegacyNet] [-BeforeKeys LINE]
#
# Run it in Windows' PowerShell, by an account in the Hyper-V Administrators
# group. VHD is the disk that starts by itself as a fixed VHD, which the
# machine gets a copy of:
#   qemu-img convert -f raw -O vpc -o subformat=fixed,force_size=on image/syllable.img VHD
# The machine has 512 MB, the disk on the first IDE port, a network card on
# the Default Switch (Hyper-V's own, or with -LegacyNet the emulated one) and
# its serial ports on named pipes; it is removed at the end. After Boot
# seconds the Keys lines are typed on its keyboard (the shell on the screen),
# after an optional BeforeKeys command on the serial shell. Then the
# Say lines and a last echo are
# sent to the bash on the first serial port, as image_talk.sh does, and the
# run waits up to Wait seconds for that echo. With -PowerOff, "poweroff -f"
# is sent last and the machine must turn itself off within 60 seconds; with
# -Shutdown Hyper-V asks for that instead, through its shutdown service. If it
# does not, the kernel debugger on the second port is asked what every
# thread waits for, as run_qemu.sh does. File names such as com1.txt are
# Windows devices: the files are named serial1.txt and serial2.txt.
# After the Say lines, each Mouse line does something with the machine's mouse,
# half a second apart: "to X Y" in pixels, "down N" and "up N" (button),
# "wheel N" (120 a step) or "screen FILE", which keeps the screen in FILE.
# They do not wait until the Say lines are done.
# SlaveDisk and ScsiDisk are further disks, used as they are and not copied:
# the second of the first IDE channel, and one on the SCSI controller.
param(
    [Parameter(Mandatory = $true)][string]$Disk,
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$Cpus = 2,
    [int]$Boot = 45,
    [string[]]$Keys = @(),
    [string[]]$Say = @(),
    [string[]]$Mouse = @(),
    [int]$Wait = 60,
    [switch]$PowerOff,
    [switch]$Shutdown,
    [switch]$LegacyNet,
    [string]$SlaveDisk,
    [string]$ScsiDisk,
    [string]$Name = "syllable-test",
    [string]$BeforeKeys
)
$ErrorActionPreference = "Stop"
# Hyper-V needs a full path
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$ns = "root\virtualization\v2"
$com1in = Join-Path $Out "serial1.in"

function Save-Screen($file) {
    try {
        Add-Type -AssemblyName System.Drawing
        $svc = Get-WmiObject -Namespace $ns -Class Msvm_VirtualSystemManagementService
        $vs = Get-WmiObject -Namespace $ns -Query "SELECT * FROM Msvm_VirtualSystemSettingData WHERE ElementName='$Name' AND VirtualSystemType='Microsoft:Hyper-V:System:Realized'"
        # as large as the screen is now
        $head = Get-WmiObject -Namespace $ns -Query "SELECT * FROM Msvm_VideoHead WHERE SystemName='$($vm.Id)'" | Sort-Object CurrentHorizontalResolution | Select-Object -Last 1
        $w = [int]$head.CurrentHorizontalResolution; $h = [int]$head.CurrentVerticalResolution
        "screen: $file, $w x $h"
        if ($w -eq 0 -or $h -eq 0) { $w = 800; $h = 600 }
        $p = $svc.GetMethodParameters("GetVirtualSystemThumbnailImage")
        $p.TargetSystem = $vs.__PATH; $p.WidthPixels = $w; $p.HeightPixels = $h
        $r = $svc.InvokeMethod("GetVirtualSystemThumbnailImage", $p, $null)
        if ($r.ReturnValue -ne 0 -or $null -eq $r.ImageData) { "screen: return value " + $r.ReturnValue; return }
        $data = [byte[]]$r.ImageData
        # the picture ends the data; what comes before it is the length
        $skip = $data.Length - $w * $h * 2
        $bmp = New-Object System.Drawing.Bitmap($w, $h, [System.Drawing.Imaging.PixelFormat]::Format16bppRgb565)
        $lock = $bmp.LockBits((New-Object System.Drawing.Rectangle(0, 0, $w, $h)), [System.Drawing.Imaging.ImageLockMode]::WriteOnly, $bmp.PixelFormat)
        for ($y = 0; $y -lt $h; $y++) {
            [System.Runtime.InteropServices.Marshal]::Copy($data, [int]($skip + $y * $w * 2), [IntPtr]($lock.Scan0.ToInt64() + $y * $lock.Stride), [int]($w * 2))
        }
        $bmp.UnlockBits($lock)
        $bmp.Save((Join-Path $Out $file), [System.Drawing.Imaging.ImageFormat]::Png)
        $bmp.Dispose()
    } catch { "screen: " + $_.Exception.Message }
}

function Read-Serial1 {
    $s = [System.IO.File]::Open((Join-Path $Out "serial1.txt"), 'Open', 'Read', 'ReadWrite')
    try { (New-Object System.IO.StreamReader($s)).ReadToEnd() } finally { $s.Close() }
}

# what is sent to the first serial port goes through serial1.in, which its
# reader passes on
function Send-Line($line, $file = $com1in, $end = "`n") {
    $s = [System.IO.File]::Open($file, 'Append', 'Write', 'ReadWrite')
    try { $b = [System.Text.Encoding]::ASCII.GetBytes($line + $end); $s.Write($b, 0, $b.Length) } finally { $s.Close() }
}

$old = Get-VM -Name $Name -ErrorAction SilentlyContinue
if ($null -ne $old) {
    Stop-VM -VM $old -TurnOff -Force -ErrorAction SilentlyContinue
    Remove-VM -VM $old -Force
}
if (Test-Path $Out) { Remove-Item -Recurse -Force $Out }
New-Item -ItemType Directory -Force $Out | Out-Null
New-Item -ItemType File $com1in | Out-Null
$com2in = Join-Path $Out "serial2.in"
New-Item -ItemType File $com2in | Out-Null
$vhd = Join-Path $Out "disk.vhd"
Copy-Item $Disk $vhd

$vm = New-VM -Name $Name -Generation 1 -MemoryStartupBytes 512MB -NoVHD -Path $Out
Set-VM -VM $vm -CheckpointType Disabled -AutomaticStartAction Nothing -AutomaticStopAction TurnOff
Set-VMMemory -VM $vm -DynamicMemoryEnabled $false
Set-VMProcessor -VM $vm -Count $Cpus
Add-VMHardDiskDrive -VM $vm -ControllerType IDE -ControllerNumber 0 -ControllerLocation 0 -Path $vhd
if ($SlaveDisk) { Add-VMHardDiskDrive -VM $vm -ControllerType IDE -ControllerNumber 0 -ControllerLocation 1 -Path $SlaveDisk }
if ($ScsiDisk) { Add-VMHardDiskDrive -VM $vm -ControllerType SCSI -Path $ScsiDisk }
Get-VMNetworkAdapter -VM $vm | Remove-VMNetworkAdapter
Add-VMNetworkAdapter -VM $vm -IsLegacy ([bool]$LegacyNet) -SwitchName "Default Switch"
Set-VMComPort -VM $vm -Number 1 -Path "\\.\pipe\$Name-com1"
Set-VMComPort -VM $vm -Number 2 -Path "\\.\pipe\$Name-com2"
Set-VMBios -VM $vm -StartupOrder @("IDE", "CD", "LegacyNetworkAdapter", "Floppy")

# One reader per serial port; each waits for its pipe, which Hyper-V makes
# when the machine starts, and copies it to a file until the machine stops.
# Each reader also sends what is added to serial1.in or serial2.in.
$reader = {
    param($pipe, $file, $infile, $ms)
    $f = [System.IO.File]::Open($file, 'Create', 'Write', 'ReadWrite')
    # when each piece came, in ms from the start: "ms offset" lines
    $times = New-Object System.IO.StreamWriter(($file -replace '\.txt$', '.times'))
    $clock = [System.Diagnostics.Stopwatch]::StartNew()
    try {
        $c = New-Object System.IO.Pipes.NamedPipeClientStream(".", $pipe, [System.IO.Pipes.PipeDirection]::InOut, [System.IO.Pipes.PipeOptions]::Asynchronous)
        $c.Connect($ms)
        $buf = New-Object byte[] 4096
        $sent = 0
        $t = $c.ReadAsync($buf, 0, $buf.Length)
        while ($true) {
            if ($t.Wait(200)) {
                $n = $t.Result
                if ($n -le 0) { break }
                $times.WriteLine("" + $clock.ElapsedMilliseconds + " " + $f.Position); $times.Flush()
                $f.Write($buf, 0, $n); $f.Flush()
                $t = $c.ReadAsync($buf, 0, $buf.Length)
            }
            if ($infile) {
                $s = [System.IO.File]::Open($infile, 'Open', 'Read', 'ReadWrite')
                try {
                    if ($s.Length -gt $sent) {
                        $s.Position = $sent
                        $b = New-Object byte[] ($s.Length - $sent)
                        $m = $s.Read($b, 0, $b.Length)
                        $c.Write($b, 0, $m); $c.Flush(); $sent += $m
                    }
                } finally { $s.Close() }
            }
        }
    } catch { } finally { $f.Close(); $times.Close() }
}
$jobs = @(
    (Start-Job -ScriptBlock $reader -ArgumentList "$Name-com1", (Join-Path $Out "serial1.txt"), $com1in, 60000),
    (Start-Job -ScriptBlock $reader -ArgumentList "$Name-com2", (Join-Path $Out "serial2.txt"), $com2in, 60000)
)
Start-Sleep -Seconds 3
$t0 = Get-Date
Start-VM -VM $vm
Start-Sleep -Seconds $Boot
Save-Screen "boot.png"

if ($BeforeKeys) {
    Send-Line ($BeforeKeys + ' && echo prepared$((40+2))')
    $end = (Get-Date).AddSeconds(30)
    while ((Get-Date) -lt $end -and (Read-Serial1) -notmatch "prepared42") { Start-Sleep -Milliseconds 100 }
    if ((Read-Serial1) -notmatch "prepared42") {
        Write-Warning "Guest setup failed"
        $Keys = @()
        $Say = @()
    }
}
if ($Keys.Count -gt 0) {
    $kb = Get-WmiObject -Namespace $ns -Query "SELECT * FROM Msvm_Keyboard WHERE SystemName='$($vm.Id)'"
    foreach ($line in $Keys) { [void]$kb.TypeText($line); [void]$kb.TypeKey(13); Start-Sleep -Seconds 1 }
}
if ($Say.Count -gt 0 -or $PowerOff -or $Shutdown) {
    foreach ($line in $Say) { Send-Line $line }
    if ($Mouse.Count -gt 0) {
        $m = Get-WmiObject -Namespace $ns -Query "SELECT * FROM Msvm_SyntheticMouse WHERE SystemName='$($vm.Id)'"
        foreach ($line in $Mouse) {
            Start-Sleep -Milliseconds 500
            $word = -split $line
            $r = switch ($word[0]) {
                'to' { $m.SetAbsolutePosition([int]$word[1], [int]$word[2]) }
                'down' { $m.SetButtonState([int]$word[1], $true) }
                'up' { $m.SetButtonState([int]$word[1], $false) }
                'wheel' { $m.SetScrollPosition([int]$word[1]) }
                'screen' { Save-Screen $word[1] }
            }
            if ($word[0] -ne 'screen' -and $r.ReturnValue -ne 0) { "mouse: ${line}: return value " + $r.ReturnValue }
        }
    }
    Send-Line 'echo hvdone$((40+2))'
    $end = (Get-Date).AddSeconds($Wait)
    while ((Get-Date) -lt $end -and (Read-Serial1) -notmatch "hvdone42") { Start-Sleep -Seconds 1 }
    if ((Read-Serial1) -match "hvdone42") { "the shell on the first serial port answered" } else { "no answer on the first serial port after $Wait s" }
    Save-Screen "end.png"
}
Get-VMIntegrationService -VM $vm | Where-Object { $_.PrimaryStatusDescription } | ForEach-Object { "service: " + $_.Name + ": " + $_.PrimaryStatusDescription }
if ($PowerOff -or $Shutdown) {
    if ($Shutdown) { Stop-VM -VM $vm -Force } else { Send-Line "poweroff -f" }
    $end = (Get-Date).AddSeconds(60)
    while ((Get-Date) -lt $end -and (Get-VM -Name $Name).State -ne "Off") { Start-Sleep -Seconds 1 }
}
$state = (Get-VM -Name $Name).State
"state: $state after " + [int]((Get-Date) - $t0).TotalSeconds + " s"
if ($state -ne "Off") {
    # as run_qemu.sh does: what every thread waits for, from the kernel
    # debugger on the second port; the first, empty line is for what may be
    # left in its buffer
    Save-Screen "stuck.png"
    foreach ($command in "", "ps", "ls_sleep", "ls_sem") { Send-Line $command $com2in "`r"; Start-Sleep -Seconds 3 }
    # whether the clock still moves: the periodic threads sleep again
    Start-Sleep -Seconds 5
    Send-Line "ls_sleep" $com2in "`r"; Start-Sleep -Seconds 3
    Stop-VM -VM $vm -TurnOff -Force
}
$jobs | Wait-Job -Timeout 20 | Out-Null
foreach ($j in $jobs) { Receive-Job $j -ErrorAction Continue; Remove-Job $j -Force }
Remove-VM -VM $vm -Force
foreach ($f in "serial1.txt", "serial2.txt") { "$f " + (Get-Item (Join-Path $Out $f)).Length + " bytes" }
