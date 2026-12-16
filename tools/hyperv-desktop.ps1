# Starts the newest image in a Hyper-V Generation 1 machine and opens its
# window, to use the desktop by hand (open item 95); hyperv-run.ps1 is for
# runs without a person. Each run starts from scratch: the machine of the run
# before is turned off, and what was changed in it is gone.
#
#   hyperv-desktop.ps1 [-Build TREE] [-Dir DIR] [-Name NAME] [-Cpus N] [-NoWindow]
#
# Run it in Windows' PowerShell, by an account in the Hyper-V Administrators
# group; it needs no elevation:
#   powershell -ExecutionPolicy Bypass -File hyperv-desktop.ps1
# TREE is the build tree in the home directory in WSL whose image is used.
# The machine has 512 MB, a network card on the Default Switch and a
# copy of the image in DIR, which has to be on a disk of Windows.
param(
    [string]$Build = "build-gui",
    [string]$Dir = "",
    [string]$Name = "Syllable",
    [int]$Cpus = 2,
    [switch]$NoWindow
)
$ErrorActionPreference = "Stop"
$distro = "archlinux"

if ($Dir -eq "") {
    # beside this file, unless that is in WSL
    $Dir = if ($PSScriptRoot.StartsWith("\\")) { Join-Path $env:USERPROFILE "syllable-vm" } else { Join-Path $PSScriptRoot "vm" }
}
# Hyper-V needs a full path
$Dir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Dir)
$disk = Join-Path $Dir "syllable.vhd"

$vm = Get-VM -Name $Name -ErrorAction SilentlyContinue
if ($null -ne $vm) {
    if ($vm.State -ne "Off") { Stop-VM -VM $vm -TurnOff -Force }
    Remove-VM -VM $vm -Force
}
New-Item -ItemType Directory -Force $Dir | Out-Null

$image = (wsl.exe -d $distro -- printenv HOME) + "/$Build/image/syllable.img"
"Copying the image of " + (Get-Item ("\\wsl.localhost\$distro" + $image.Replace("/", "\"))).LastWriteTime
$target = "/mnt/" + $disk.Substring(0, 1).ToLower() + $disk.Substring(2).Replace("\", "/")
wsl.exe -d $distro -- qemu-img convert -f raw -O vpc -o "subformat=fixed,force_size=on" $image $target
if ($LASTEXITCODE -ne 0) { throw "qemu-img could not make $disk" }

$vm = New-VM -Name $Name -Generation 1 -MemoryStartupBytes 512MB -NoVHD -Path $Dir
Set-VM -VM $vm -CheckpointType Disabled -AutomaticStartAction Nothing -AutomaticStopAction TurnOff
Set-VMMemory -VM $vm -DynamicMemoryEnabled $false
Set-VMProcessor -VM $vm -Count $Cpus
Add-VMHardDiskDrive -VM $vm -ControllerType IDE -ControllerNumber 0 -ControllerLocation 0 -Path $disk
Get-VMNetworkAdapter -VM $vm | Remove-VMNetworkAdapter
Add-VMNetworkAdapter -VM $vm -SwitchName "Default Switch"
Start-VM -VM $vm
"$Name is " + (Get-VM -Name $Name).State
if (-not $NoWindow) { vmconnect.exe localhost $Name }
