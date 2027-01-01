[CmdletBinding()]
param(
    [string] $DevkitPro = $env:DEVKITPRO,
    [string] $DevkitA64 = $env:DEVKITA64,
    [string] $KeyboardTacoSources,
    [string] $KeyboardTacoKip,
    [string] $BuildDirectory = (Join-Path $PSScriptRoot 'build/switch'),
    [string] $Version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()
)

$ErrorActionPreference = 'Stop'
$isWindowsHost = $PSVersionTable.PSEdition -eq 'Desktop' -or $IsWindows
if (!$DevkitPro) {
    $DevkitPro = if ($isWindowsHost) { 'C:/devkitPro' } else { '/opt/devkitpro' }
}
if (!$DevkitA64) { $DevkitA64 = Join-Path $DevkitPro 'devkitA64' }
if (!$KeyboardTacoSources) { $KeyboardTacoSources = Join-Path $PSScriptRoot '../KeyboardTaco' }
$compilerPath = (Resolve-Path -LiteralPath $DevkitA64).Path
$sdkPath = (Resolve-Path -LiteralPath $DevkitPro).Path
$tacoPath = (Resolve-Path -LiteralPath $KeyboardTacoSources).Path
$buildPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
$toolchain = Join-Path $PSScriptRoot 'cmake/Switch.cmake'
$cmake = Join-Path $PSScriptRoot '.tools/cmake-4.2.0-windows-x86_64/bin/cmake.exe'
$ninja = Join-Path $PSScriptRoot '.tools/ninja.exe'
if (!$isWindowsHost -or !(Test-Path -LiteralPath $cmake)) { $cmake = (Get-Command cmake -CommandType Application).Source }
if (!$isWindowsHost -or !(Test-Path -LiteralPath $ninja)) { $ninja = (Get-Command ninja -CommandType Application).Source }
$arguments = @("-DCMAKE_TOOLCHAIN_FILE=$toolchain", "-DONIMD_KEYBOARD_TACO_DIR=$tacoPath",
               "-DCMAKE_MAKE_PROGRAM=$ninja", "-DONIMD_SWITCH_VERSION=$Version", '-DCMAKE_BUILD_TYPE=Release')
if ($KeyboardTacoKip) {
    $arguments += "-DONIMD_KEYBOARD_TACO_KIP=$((Resolve-Path -LiteralPath $KeyboardTacoKip).Path)"
} else {
    $arguments += '-DONIMD_KEYBOARD_TACO_KIP='
}

$previousSdk = $env:DEVKITPRO
$previousCompiler = $env:DEVKITA64
try {
    $env:DEVKITPRO = $sdkPath.Replace('\', '/')
    $env:DEVKITA64 = $compilerPath.Replace('\', '/')
    & $cmake -S $PSScriptRoot -B $buildPath -G Ninja @arguments
    if ($LASTEXITCODE -ne 0) { throw "Switch configuration failed ($LASTEXITCODE)." }
    & $cmake --build $buildPath --target OniMD_nro
    if ($LASTEXITCODE -ne 0) { throw "Switch build failed ($LASTEXITCODE)." }
} finally {
    $env:DEVKITPRO = $previousSdk
    $env:DEVKITA64 = $previousCompiler
}

Write-Host "Built $buildPath/OniMD.nro"
