#Requires -Version 7.2
[CmdletBinding()]
param(
    [switch]$OpenInstaller,
    [switch]$CloseRunning,
    [switch]$KeepOpen
)

$ErrorActionPreference = 'Stop'

# A double-clicked shortcut closes its window at once, so keep failures and results readable.
trap {
    Write-Host ''
    Write-Host "Das lokale Setup ist fehlgeschlagen: $($_.Exception.Message)"
    if ($KeepOpen) { [void](Read-Host 'Enter zum Schliessen') }
    exit 1
}

$root = Split-Path -Parent $PSScriptRoot
$version = 'v' + (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
& (Join-Path $root 'release.ps1') -Platform Windows -Version $version | Out-Host
$installer = Join-Path $root "build/release/$version/OniMD-$version-windows-x64-setup.exe"
if (!(Test-Path -LiteralPath $installer -PathType Leaf)) {
    throw "Das Setup wurde nicht gefunden: $installer"
}
if (!$OpenInstaller) { return }

$target = Join-Path $env:LOCALAPPDATA 'Programs\OniMD\OniMD.exe'
$running = @(Get-CimInstance Win32_Process -Filter "Name = 'OniMD.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.ExecutablePath -and $_.ExecutablePath -eq $target })
if ($running) {
    if (!$CloseRunning) {
        Write-Warning 'OniMD laeuft noch. Bitte das Fenster schliessen, sonst kann das Setup die Dateien nicht ersetzen.'
    } else {
        foreach ($process in $running) { Stop-Process -Id $process.ProcessId -Force }
        Start-Sleep -Milliseconds 700
    }
}

Write-Host "Setup: $installer"
Start-Process -FilePath $installer -Wait
if (Test-Path -LiteralPath $target -PathType Leaf) {
    Write-Host "Starte: $target"
    Start-Process -FilePath $target -WorkingDirectory (Split-Path -Parent $target)
} else {
    Write-Warning "OniMD wurde nicht gefunden: $target"
}
if ($KeepOpen) { [void](Read-Host 'Enter zum Schliessen') }
