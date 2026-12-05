param(
    [Parameter(Mandatory = $true)][string]$BuildDirectory,
    [Parameter(Mandatory = $true)][string]$Destination,
    [Parameter(Mandatory = $true)][string]$GameExe,
    [string]$Configuration = 'Release',
    [string]$Version,
    [string]$ReferenceRoot,
    [string]$BuildId,
    [string]$Notes,
    [string]$OfficialKey,
    [string]$OfficialPackages,
    [string]$CsScriptsArchive
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $ReferenceRoot) {
    $ReferenceRoot = (Resolve-Path (Join-Path $repo '../..')).Path
}
$options = @(
    (Join-Path $repo 'sdk/tools/package_release.py'),
    '--build-directory', $BuildDirectory,
    '--destination', $Destination,
    '--game-exe', $GameExe,
    '--configuration', $Configuration,
    '--reference-root', $ReferenceRoot
)
if ($Version) { $options += @('--version', $Version) }
if ($BuildId) { $options += @('--build-id', $BuildId) }
if ($Notes) { $options += @('--notes', $Notes) }
if ($OfficialKey) { $options += @('--official-key', $OfficialKey) }
if ($OfficialPackages) { $options += @('--official-packages', $OfficialPackages) }
if ($CsScriptsArchive) { $options += @('--cs-scripts-archive', $CsScriptsArchive) }
& python @options
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
