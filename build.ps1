#Requires -Version 5.1
[CmdletBinding()]
param(
    [ValidateSet('Windows', 'Linux', 'macOS')]
    [string]$OS = 'Windows',

    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',

    [string]$BuildDirectory,
    [string]$InstallDirectory,
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+$')]
    [string]$Version = (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim(),
    [switch]$NoLaunch,
    [switch]$CloseRunning,
    [switch]$NoPause
)

$ErrorActionPreference = 'Stop'

# A double-clicked console closes the moment the script ends, so keep errors readable.
trap {
    Write-Host ''
    Write-Host "build.ps1 fehlgeschlagen: $($_.Exception.Message)"
    if (!$NoPause) { [void](Read-Host 'Enter zum Schliessen') }
    exit 1
}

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

if ($BuildDirectory) {
    $BuildDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDirectory)
} else {
    $BuildDirectory = Join-Path $PSScriptRoot 'build'
    if ($OS -ne 'Windows') {
        $BuildDirectory = Join-Path $BuildDirectory $OS.ToLowerInvariant()
    }
}

if ($InstallDirectory) {
    $InstallDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($InstallDirectory)
}

# A running OniMD keeps its executable locked, so the linker and the installer cannot replace it.
if ($hostOS -eq 'Windows') {
    $targets = @(Join-Path $BuildDirectory 'OniMD.exe')
    if ($InstallDirectory) { $targets += Join-Path $InstallDirectory 'OniMD.exe' }
    $lockedBy = @(Get-CimInstance Win32_Process -Filter "Name = 'OniMD.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.ExecutablePath -and $targets -contains $_.ExecutablePath })
    if ($lockedBy) {
        if (!$CloseRunning) {
            throw ('OniMD laeuft noch: ' + $lockedBy[0].ExecutablePath +
                '. Fenster schliessen oder build.ps1 mit -CloseRunning starten.')
        }
        foreach ($process in $lockedBy) { Stop-Process -Id $process.ProcessId -Force }
        Start-Sleep -Milliseconds 700
    }
}

$configureArguments = @(
    '-S', $PSScriptRoot
    '-B', $buildDirectory
    '-G', 'Ninja'
    "-DCMAKE_BUILD_TYPE=$Configuration"
    "-DONIMD_VERSION=$Version"
)

$toolsDirectory = $env:ONIMD_WINDOWS_TOOLS
if (!$toolsDirectory) { $toolsDirectory = Join-Path $PSScriptRoot '.tools' }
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
    if ($InstallDirectory) {
        & $cmake --install $BuildDirectory --prefix $InstallDirectory
        if ($LASTEXITCODE -ne 0) {
            throw "OniMD-Installation fehlgeschlagen (Exitcode $LASTEXITCODE)."
        }
        if ($toolchainBin) {
            $licenses = Join-Path $InstallDirectory 'licenses'
            Copy-Item -LiteralPath (Join-Path $toolsDirectory 'SDL2-2.32.10/LICENSE.txt') -Destination (Join-Path $licenses 'SDL2.txt')
            Copy-Item -LiteralPath (Join-Path $toolsDirectory 'SDL2_ttf-2.24.0/LICENSE.txt') -Destination (Join-Path $licenses 'SDL2_ttf.txt')
        }
    }
} finally {
    $env:Path = $originalPath
}

if ($OS -eq 'Windows' -and !$NoLaunch) {
    $executable = Join-Path $buildDirectory 'OniMD.exe'
    Start-Process -FilePath $executable -WorkingDirectory $buildDirectory
}
