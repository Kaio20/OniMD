#Requires -Version 7.2
[CmdletBinding()]
param([switch]$OpenInstaller)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$version = 'v' + (Get-Content -LiteralPath (Join-Path $root 'VERSION') -Raw).Trim()
& (Join-Path $root 'release.ps1') -Platform Windows -Version $version | Out-Host
$installer = Join-Path $root "build/release/$version/OniMD-$version-windows-x64-setup.exe"
if ($OpenInstaller) { Start-Process -FilePath $installer }
