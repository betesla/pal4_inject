param(
    [Parameter(Mandatory = $true)][string]$BuildDirectory,
    [Parameter(Mandatory = $true)][string]$Destination,
    [Parameter(Mandatory = $true)][string]$GameExe,
    [string]$Configuration = 'Release',
    [string]$Version,
    [string]$Notes
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$options = @(
    (Join-Path $repo 'sdk/tools/package_release.py'),
    '--build-directory', $BuildDirectory,
    '--destination', $Destination,
    '--game-exe', $GameExe,
    '--configuration', $Configuration
)
if ($Version) { $options += @('--version', $Version) }
if ($Notes) { $options += @('--notes', $Notes) }
& python @options
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
