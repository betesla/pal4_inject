$ErrorActionPreference = "Stop"
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$releaseScript = Join-Path $repoRoot "scripts/release.ps1"
$parseErrors = $null
$tokens = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($releaseScript, [ref]$tokens, [ref]$parseErrors)
if ($parseErrors.Count) { throw "Release script parse failed: $parseErrors" }

# Import only these function definitions; never execute packaging or publishing.
foreach ($name in @("Invoke-GitHubJson", "Assert-ReleaseNotesMatch", "Get-ReleaseNotes", "Get-ReleaseAssetContentType")) {
    $definition = $ast.EndBlock.Statements | Where-Object {
        $_ -is [System.Management.Automation.Language.FunctionDefinitionAst] -and $_.Name -eq $name
    }
    if (-not $definition) { throw "Missing release helper: $name" }
    Invoke-Expression $definition.Extent.Text
}

function Invoke-RestMethod {
    param($Method, $Uri, $Headers, $ContentType, $Body)
    if ($Body -isnot [byte[]]) { throw "GitHub JSON must be sent as explicit UTF-8 bytes." }
    if ($ContentType -ne "application/json; charset=utf-8") { throw "Incorrect JSON charset." }
    $decoder = New-Object System.Text.UTF8Encoding($false, $true)
    return ($decoder.GetString($Body) | ConvertFrom-Json)
}

$notesPath = Join-Path $repoRoot "docs/release_notes_v0.2.3.md"
$notes = Get-ReleaseNotes -Version "v0.2.3" -ReleaseNotesPath $notesPath
if ($notes -notmatch '[\u4e00-\u9fff]') { throw "Test fixture must contain Chinese text." }
$result = Invoke-GitHubJson -Method Post -Uri "https://example.invalid" -Headers @{} -Body @{body=$notes;name="v0.2.3"}
Assert-ReleaseNotesMatch -Expected $notes -Actual $result.body -Platform "mock"
Assert-ReleaseNotesMatch -Expected $notes -Actual ($notes.Replace("`r`n", "`n").Replace("`n", "`r`n")) -Platform "mock"
$rejected = $false
try {
    Assert-ReleaseNotesMatch -Expected $notes -Actual ($notes -replace '[\u4e00-\u9fff]', '?') -Platform "mock"
} catch { $rejected = $true }
if (-not $rejected) { throw "Corrupted release notes were accepted." }
Write-Output "Release notes UTF-8 transport and read-back checks passed."

# Both sites read forms from the default branch. Do not let their required
# fields or migration instructions drift apart when one template changes.
$decoder = New-Object System.Text.UTF8Encoding($false, $true)
$forms = foreach ($site in @(".github", ".gitee")) {
    $path = Join-Path $repoRoot "$site/ISSUE_TEMPLATE/mod-submission.yml"
    [IO.File]::ReadAllText($path, $decoder).Replace("`r`n", "`n")
}
if ($forms[0] -cne $forms[1]) { throw "MOD author enrollment forms differ between GitHub and Gitee." }
Write-Output "MOD author enrollment forms match."

# A bare /issues/new opens a blank editor on Gitee, not the template picker.
foreach ($file in @("src/launcher/development_links.h", "README.md", "docs/mod_author_guide.md", "sdk/skills/pal4-mod-author/SKILL.md")) {
    $content = [IO.File]::ReadAllText((Join-Path $repoRoot $file), $decoder)
    foreach ($domain in @("gitee.com", "github.com")) {
        $url = "https://$domain/betesla/pal4_inject/issues/new?template=mod-submission.yml"
        if (-not $content.Contains($url)) { throw "Missing direct author form in ${file}: $url" }
    }
}

foreach ($type in @{exe='application/octet-stream'; zip='application/zip'; json='application/json'}.GetEnumerator()) {
    if ((Get-ReleaseAssetContentType "release.$($type.Key)") -ne $type.Value) {
        throw "Incorrect upload content type for $($type.Key)"
    }
}
