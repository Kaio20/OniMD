#Requires -Version 7.2
[CmdletBinding()]
param(
    [ValidatePattern('^v[0-9]+\.[0-9]+\.[0-9]+$')]
    [string]$Version = ('v' + (Get-Content -LiteralPath (Join-Path $PSScriptRoot 'VERSION') -Raw).Trim()),
    [ValidateSet('Windows', 'Linux', 'Switch')]
    [string[]]$Platform = @('Windows', 'Linux', 'Switch'),
    [string]$WslDistribution,
    [string]$DevkitPro,
    [string]$DevkitA64,
    [string]$KeyboardTacoSources,
    [string]$KeyboardTacoKip,
    [string]$KeyboardTacoNro,
    [switch]$Publish,
    [string]$NotesFile
)

$ErrorActionPreference = 'Stop'
$Platform = @($Platform | Select-Object -Unique)

function Invoke-Checked {
    param([string]$Program, [string[]]$Arguments)
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Program failed (exit code $LASTEXITCODE)."
    }
}

if ($Platform -contains 'Windows' -and !$IsWindows) {
    throw 'Build the Windows package on Windows.'
}
if ($Platform -contains 'Linux' -and !($IsLinux -or $IsWindows)) {
    throw 'Build the Linux package on Linux or on Windows with WSL.'
}

$repository = 'Kaio20/OniMD'
if ($Publish) {
    if ($Platform.Count -ne 3) { throw 'Publishing requires Windows, Linux and Switch in the same run.' }
    $gh = (Get-Command gh -CommandType Application).Source
    if ($NotesFile) { $NotesFile = (Resolve-Path -LiteralPath $NotesFile).Path }
    $dirty = Invoke-Checked git @('-C', $PSScriptRoot, 'status', '--porcelain')
    if ($dirty) { throw 'Commit the release sources before publishing.' }
    $commit = Invoke-Checked git @('-C', $PSScriptRoot, 'rev-parse', 'HEAD')
    $tagCommit = Invoke-Checked gh @('api', "repos/$repository/commits/$Version", '--jq', '.sha')
    if ($tagCommit -ne $commit) { throw "GitHub tag $Version must point to the current commit." }
}

$releaseDirectory = Join-Path $PSScriptRoot "build/release/$Version"
$workDirectory = Join-Path $releaseDirectory ([Guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $workDirectory -Force
$assets = @()
try {
    foreach ($target in $Platform) {
        Write-Host "Building $target $Version"
        switch ($target) {
            'Windows' {
                $package = Join-Path $workDirectory 'OniMD'
                & (Join-Path $PSScriptRoot 'build.ps1') -OS Windows -Configuration Release -Version $Version.Substring(1) -NoLaunch -NoPause `
                    -BuildDirectory (Join-Path $workDirectory 'windows') -InstallDirectory $package
                $asset = Join-Path $workDirectory "OniMD-$Version-windows-x64.zip"
                Compress-Archive -LiteralPath $package -DestinationPath $asset
                $installer = Join-Path $workDirectory "OniMD-$Version-windows-x64-setup.exe"
                & (Join-Path $PSScriptRoot 'tools/build-windows-installer.ps1') -PackageDirectory $package `
                    -OutputFile $installer -Version $Version.Substring(1)
                $assets += $installer
            }
            'Linux' {
                $asset = Join-Path $workDirectory "OniMD-$Version-linux-x86_64.tar.gz"
                $script = Join-Path $PSScriptRoot 'tools/build-linux-release.sh'
                if ($IsWindows) {
                    $wslArgs = @()
                    if ($WslDistribution) { $wslArgs += @('--distribution', $WslDistribution) }
                    $wslScript = Invoke-Checked wsl.exe ($wslArgs + @('--exec', 'wslpath', '-a', $script))
                    $wslWork = Invoke-Checked wsl.exe ($wslArgs + @('--exec', 'wslpath', '-a', $workDirectory))
                    $wslAsset = "$wslWork/$(Split-Path -Leaf $asset)"
                    Invoke-Checked wsl.exe ($wslArgs + @('--exec', 'bash', $wslScript, $wslAsset, $Version.Substring(1)))
                } else {
                    Invoke-Checked bash @($script, $asset, $Version.Substring(1))
                }
            }
            'Switch' {
                $switchArgs = @{ BuildDirectory = (Join-Path $workDirectory 'switch'); Version = $Version.Substring(1) }
                if ($DevkitPro) { $switchArgs.DevkitPro = $DevkitPro }
                if ($DevkitA64) { $switchArgs.DevkitA64 = $DevkitA64 }
                if ($KeyboardTacoSources) { $switchArgs.KeyboardTacoSources = $KeyboardTacoSources }
                if ($KeyboardTacoKip) { $switchArgs.KeyboardTacoKip = $KeyboardTacoKip }
                & (Join-Path $PSScriptRoot 'build-switch.ps1') @switchArgs
                $asset = Join-Path $workDirectory "OniMD-$Version-switch.nro"
                Copy-Item -LiteralPath (Join-Path $switchArgs.BuildDirectory 'OniMD.nro') -Destination $asset
                if ($KeyboardTacoNro) {
                    $sd = Join-Path $workDirectory 'sd-card/switch'
                    $oniFolder = Join-Path $sd 'OniMD'
                    $keyboardFolder = Join-Path $sd 'KeyboardTaco'
                    $null = New-Item -ItemType Directory -Path $oniFolder, $keyboardFolder -Force
                    Copy-Item -LiteralPath $asset -Destination (Join-Path $oniFolder 'OniMD.nro')
                    Copy-Item -LiteralPath $KeyboardTacoNro -Destination (Join-Path $keyboardFolder 'KeyboardTacoClassic.nro')
                    $bundle = Join-Path $workDirectory "OniMD-$Version-switch.zip"
                    Compress-Archive -LiteralPath $sd -DestinationPath $bundle
                    $assets += $bundle
                }
            }
        }
        $assets += $asset
    }

    foreach ($asset in $assets) {
        if ((Get-Item -LiteralPath $asset).Length -le 0) { throw "Empty package: $asset" }
    }
    $publishedPaths = foreach ($asset in $assets) {
        $destination = Join-Path $releaseDirectory (Split-Path -Leaf $asset)
        Move-Item -LiteralPath $asset -Destination $destination -Force
        Write-Host $destination
        $destination
    }

    if ($Publish) {
        $arguments = @('release', 'create', $Version) + $publishedPaths + @(
            '--repo', $repository, '--verify-tag', '--title', "OniMD $Version"
        )
        if ($NotesFile) { $arguments += @('--notes-file', $NotesFile) }
        else { $arguments += '--generate-notes' }
        Invoke-Checked $gh $arguments
    }
} finally {
    # Delete only the per-run directory created above.
    if ((Split-Path -Parent (Get-Item -LiteralPath $workDirectory).FullName) -eq
        (Get-Item -LiteralPath $releaseDirectory).FullName) {
        Remove-Item -LiteralPath $workDirectory -Recurse -Force
    }
}
