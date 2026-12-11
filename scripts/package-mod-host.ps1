param(
    [Parameter(Mandatory = $true)][string]$BuildDirectory,
    [Parameter(Mandatory = $true)][string]$Destination,
    [string]$Configuration = 'Release',
    [string]$Version,
    [string]$Notes,
    [string]$HostAssetsDirectory
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$options = @(
    (Join-Path $repo 'sdk/tools/package_release.py'),
    '--build-directory', $BuildDirectory,
    '--destination', $Destination,
    '--configuration', $Configuration
)
if ($Version) { $options += @('--version', $Version) }
if ($Notes) { $options += @('--notes', $Notes) }
if ($HostAssetsDirectory) { $options += @('--host-assets-dir', $HostAssetsDirectory) }
& python @options
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
