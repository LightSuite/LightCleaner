# Checks the bundled data\winapp2.ini against the upstream MoscaDotTo/Winapp2
# base database (Non-CCleaner flavor). Without -Update it only reports whether
# upstream is newer; with -Update it replaces the local snapshot and prints the
# new version, entry count and SHA-256 for the commit message.
param(
    [switch]$Update,
    [string]$Url = 'https://raw.githubusercontent.com/MoscaDotTo/Winapp2/master/Non-CCleaner/Winapp2.ini'
)
$ErrorActionPreference = 'Stop'
$local = Join-Path $PSScriptRoot '..\data\winapp2.ini'
$local = (Resolve-Path $local).Path

function Get-VersionInfo([string]$text) {
    $v = ''
    $n = ''
    foreach ($line in ($text -split "`r?`n" | Select-Object -First 12)) {
        if ($line -match '^;\s*Version:\s*(\d+)') { $v = $Matches[1] }
        if ($line -match '^;\s*#\s*of entries:\s*([\d,]+)') { $n = $Matches[1] }
    }
    return [PSCustomObject]@{ Version = $v; Entries = $n }
}

if (-not (Test-Path $local)) { throw "missing $local" }
$localInfo = Get-VersionInfo (Get-Content $local -Raw -TotalCount 12 -ErrorAction SilentlyContinue)

$tmp = Join-Path $env:TEMP ("winapp2-check-" + [guid]::NewGuid().ToString('N') + ".ini")
try {
    Invoke-WebRequest -Uri $Url -OutFile $tmp -UseBasicParsing -TimeoutSec 120
    $upstreamInfo = Get-VersionInfo (Get-Content $tmp -Raw)
    Write-Host "local:    version $($localInfo.Version), $($localInfo.Entries) entries"
    Write-Host "upstream: version $($upstreamInfo.Version), $($upstreamInfo.Entries) entries"
    if ($localInfo.Version -eq $upstreamInfo.Version -and $localInfo.Entries -eq $upstreamInfo.Entries) {
        Write-Host 'UP_TO_DATE'
        exit 0
    }
    if (-not $Update) {
        Write-Host 'UPDATE_AVAILABLE (run with -Update to replace data\winapp2.ini)'
        exit 0
    }
    Copy-Item $tmp $local -Force
    $hash = (Get-FileHash $local -Algorithm SHA256).Hash
    Write-Host "UPDATED -> version $($upstreamInfo.Version), $($upstreamInfo.Entries) entries, SHA256 $hash"
    exit 0
} finally {
    if (Test-Path $tmp) { Remove-Item $tmp -Force -ErrorAction SilentlyContinue }
}
