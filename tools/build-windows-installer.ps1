#Requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string]$PackageDirectory,
    [Parameter(Mandatory)]
    [string]$OutputFile,
    [Parameter(Mandatory)]
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+$')]
    [string]$Version,
    [string]$MakeNsis = $env:ONIMD_MAKENSIS
)

$ErrorActionPreference = 'Stop'
if (!$MakeNsis) {
    $compiler = Get-Command makensis.exe -CommandType Application -ErrorAction SilentlyContinue
    $portable = Join-Path $PSScriptRoot '../.tools/nsis/makensis.exe'
    $MakeNsis = if ($compiler) { $compiler.Source }
        elseif (Test-Path -LiteralPath $portable -PathType Leaf) { $portable }
        else { Join-Path ${env:ProgramFiles(x86)} 'NSIS/makensis.exe' }
}
if (!(Test-Path -LiteralPath $MakeNsis -PathType Leaf)) {
    throw 'Install NSIS 3 or set ONIMD_MAKENSIS to the path of makensis.exe.'
}
$MakeNsis = (Resolve-Path -LiteralPath $MakeNsis).Path
$package = (Resolve-Path -LiteralPath $PackageDirectory).Path
$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputFile)
if (!(Test-Path -LiteralPath (Join-Path $package 'OniMD.exe') -PathType Leaf)) {
    throw 'PackageDirectory must contain the installed Windows build.'
}

# Remove only paths shipped by this installer so files added later stay intact.
$manifest = Join-Path (Split-Path -Parent $output) "uninstall-$([Guid]::NewGuid().ToString('N')).nsh"
try {
    $commands = foreach ($entry in Get-ChildItem -LiteralPath $package -Recurse | Sort-Object { $_.FullName.Length } -Descending) {
        $path = [IO.Path]::GetRelativePath($package, $entry.FullName).Replace('$', '$$')
        if ($entry.PSIsContainer) { 'RMDir "$INSTDIR\{0}"' -f $path }
        else { 'Delete "$INSTDIR\{0}"' -f $path }
    }
    Set-Content -LiteralPath $manifest -Value $commands -Encoding utf8BOM

    $icon = Join-Path $PSScriptRoot '../assets/onimd.ico'
    $compilerArgs = @('/WX', "/DVERSION=$Version", "/DPACKAGE_DIR=$package", "/DOUTPUT_FILE=$output",
                      "/DAPP_ICON=$icon", "/DUNINSTALL_MANIFEST=$manifest", (Join-Path $PSScriptRoot 'windows-installer.nsi'))
    & $MakeNsis @compilerArgs
    if ($LASTEXITCODE -ne 0) { throw "NSIS build failed ($LASTEXITCODE)." }
} finally {
    if (Test-Path -LiteralPath $manifest) { Remove-Item -LiteralPath $manifest }
}
