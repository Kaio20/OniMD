#Requires -Version 5.1
[CmdletBinding()]
param(
    [ValidateSet('Windows', 'Linux', 'macOS')]
    [string]$OS = 'Windows',

    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug'
)

$ErrorActionPreference = 'Stop'

if ($PSVersionTable.PSEdition -eq 'Desktop' -or $IsWindows) {
    $hostOS = 'Windows'
} elseif ($IsLinux) {
    $hostOS = 'Linux'
} elseif ($IsMacOS) {
    $hostOS = 'macOS'
} else {
    throw 'Dieses Betriebssystem wird vom Build-Skript nicht unterstützt.'
}

if ($OS -ne $hostOS) {
    throw "Für -OS $OS muss das Skript unter $OS laufen. Aktuelles System: $hostOS."
}

$buildDirectory = Join-Path $PSScriptRoot 'build'
if ($OS -ne 'Windows') {
    $buildDirectory = Join-Path $buildDirectory $OS.ToLowerInvariant()
}

$configureArguments = @(
    '-S', $PSScriptRoot
    '-B', $buildDirectory
    '-G', 'Ninja'
    "-DCMAKE_BUILD_TYPE=$Configuration"
)

$toolsDirectory = Join-Path $PSScriptRoot '.tools'
$portableCMake = Join-Path $toolsDirectory 'cmake-4.2.0-windows-x86_64/bin/cmake.exe'
$toolchainBin = $null
if ($OS -eq 'Windows' -and (Test-Path -LiteralPath $portableCMake -PathType Leaf)) {
    $cmake = $portableCMake
    $ninja = Join-Path $toolsDirectory 'ninja.exe'
    $toolchainBin = Join-Path $toolsDirectory 'llvm-mingw-20251216-ucrt-x86_64/bin'
    $compiler = Join-Path $toolchainBin 'clang++.exe'
    $resourceCompiler = Join-Path $toolchainBin 'windres.exe'
    $sdl = Join-Path $toolsDirectory 'SDL2-2.32.10/x86_64-w64-mingw32/lib/cmake/SDL2'
    $sdlTtf = Join-Path $toolsDirectory 'SDL2_ttf-2.24.0/x86_64-w64-mingw32/lib/cmake/SDL2_ttf'

    foreach ($toolPath in @($ninja, $compiler, $resourceCompiler, $sdl, $sdlTtf)) {
        if (-not (Test-Path -LiteralPath $toolPath)) {
            throw "Die lokale Windows-Toolchain ist unvollständig. Fehlender Pfad: $toolPath"
        }
    }

    $configureArguments += @(
        "-DCMAKE_MAKE_PROGRAM=$ninja"
        "-DCMAKE_CXX_COMPILER=$compiler"
        "-DCMAKE_RC_COMPILER:FILEPATH=$($resourceCompiler.Replace('\', '/'))"
        "-DSDL2_DIR=$sdl"
        "-DSDL2_ttf_DIR=$sdlTtf"
    )
} else {
    $cmakeCommand = Get-Command cmake -CommandType Application -ErrorAction SilentlyContinue
    if (-not $cmakeCommand) {
        throw 'CMake wurde nicht gefunden. Installiere CMake und füge es zum PATH hinzu.'
    }
    $cmake = $cmakeCommand.Source
}

$originalPath = $env:Path
try {
    # Existing CMake build trees may refer to windres by name.
    if ($toolchainBin) { $env:Path = "$toolchainBin;$originalPath" }

    & $cmake @configureArguments
    if ($LASTEXITCODE -ne 0) {
        throw "CMake-Konfiguration fehlgeschlagen (Exitcode $LASTEXITCODE)."
    }

    & $cmake --build $buildDirectory
    if ($LASTEXITCODE -ne 0) {
        throw "OniMD-Build fehlgeschlagen (Exitcode $LASTEXITCODE)."
    }
} finally {
    $env:Path = $originalPath
}

if ($OS -eq 'Windows') {
    $executable = Join-Path $buildDirectory 'OniMD.exe'
    Start-Process -FilePath $executable -WorkingDirectory $buildDirectory
}
