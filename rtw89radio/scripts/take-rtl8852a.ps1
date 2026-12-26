#Requires -RunAsAdministrator
# Gives the Realtek RTL8852AE Wi-Fi card (PCI\VEN_10EC&DEV_8852) to the
# register-proxy driver, so rtw8852aprobe can drive it during M1 bring-up.
# WINDOWS LOSES WI-FI while the card is taken: keep Ethernet or USB tethering
# up first. give-rtl8852a.ps1 hands the card back to Realtek's Windows driver.
param([switch]$Force)
$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
. "$repoRoot\scripts\toolchain.ps1"
. "$repoRoot\scripts\driver-settings.ps1"

$package = $DriverSettings.PackageDir
$inf = Join-Path $package $DriverSettings.InfName
$certFile = Join-Path $package $DriverSettings.CertFile
if (-not (Test-Path $certFile)) { throw 'Run scripts\package-driver.ps1 first.' }

$card = Get-PnpDevice -PresentOnly |
  Where-Object { $_.InstanceId -like 'PCI\VEN_10EC&DEV_8852*' } |
  Select-Object -First 1
if (-not $card) { throw 'No Realtek RTL8852AE (PCI\VEN_10EC&DEV_8852) found.' }
$hardwareId = ($card.InstanceId -split '&SUBSYS')[0]

$others = Get-NetAdapter -Physical -ErrorAction SilentlyContinue |
  Where-Object { $_.Status -eq 'Up' -and $_.PnPDeviceID -ne $card.InstanceId }
if (-not $others -and -not $Force) {
  throw ('No other network connection is up. Taking the card turns Wi-Fi off; ' +
         'plug in Ethernet or USB tethering first, or pass -Force.')
}

function Show-Rtl8852aDriver($dev) {
  $cur = Get-PnpDevice -InstanceId $dev.InstanceId
  $service = (Get-PnpDeviceProperty -InstanceId $cur.InstanceId -KeyName DEVPKEY_Device_Service).Data
  $drivInf = (Get-PnpDeviceProperty -InstanceId $cur.InstanceId -KeyName DEVPKEY_Device_DriverInfPath).Data
  "Wi-Fi card: $($cur.FriendlyName)"
  "  status $($cur.Status), problem code $($cur.ConfigManagerErrorCode)"
  "  service $service, driver package $drivInf"
}

'Before:'
Show-Rtl8852aDriver $card

foreach ($store in $DriverSettings.TrustStores) {
  Import-Certificate -FilePath $certFile -CertStoreLocation "Cert:\LocalMachine\$store" | Out-Null
}
pnputil /add-driver $inf
if ($LASTEXITCODE -ne 0) { throw "pnputil could not add the package ($LASTEXITCODE)" }

$tools = Initialize-Toolchain -UmdfVersion '2.31'
if (-not $tools.DevCon -or -not (Test-Path $tools.DevCon)) {
  throw "devcon.exe not found in WDK toolchain: $($tools.DevCon)"
}
& $tools.DevCon update $inf $hardwareId
$devconExit = $LASTEXITCODE

'After:'
Show-Rtl8852aDriver $card
if ($devconExit -eq 1) { 'devcon reports that a reboot is needed.' }
if ($devconExit -gt 1) { throw "devcon could not bind the driver ($devconExit)" }
