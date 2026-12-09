#!/usr/bin/env pwsh
# Checks for unreal-ci.ps1 that need no engine and no Windows, so a hosted runner can run them.
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingWriteHost', '', Justification = 'Output goes to the Actions log')]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$script = Join-Path $PSScriptRoot 'unreal-ci.ps1'
. $script -EngineRoot 'unused' -Mode check

$failures = 0
function Assert-That([string]$Name, [bool]$Condition) {
    if ($Condition) { Write-Host "ok   $Name" }
    else { Write-Host "FAIL $Name"; $script:failures++ }
}

$root = Join-Path ([IO.Path]::GetTempPath()) "unreal-ci-ps1-test-$PID"
New-Item -ItemType Directory -Force -Path $root | Out-Null
try {
    $missing = @(Get-DirectoryName (Join-Path $root 'does not exist'))
    Assert-That 'a missing folder gives an empty list' ($missing.Count -eq 0)

    $empty = Join-Path $root 'empty'
    New-Item -ItemType Directory -Path $empty | Out-Null
    Assert-That 'an empty folder gives an empty list' (@(Get-DirectoryName $empty).Count -eq 0)

    $full = Join-Path $root 'with entries'
    New-Item -ItemType Directory -Path (Join-Path $full '4.8'), (Join-Path $full '4.8.1') | Out-Null
    Set-Content -LiteralPath (Join-Path $full 'a file') -Value 'x'
    $names = @(Get-DirectoryName $full) | Sort-Object
    Assert-That 'a folder with entries lists only its sub-folders' (($names -join ',') -eq '4.8,4.8.1')

    # A one-line tripwire: it does not see aliases or a result held in a variable, so the samples keep it honest.
    $pattern = '(?m)^[^#\n]*\(\s*Get-ChildItem[^\n]*\)\s*\.\w'
    Assert-That 'the lint matches the broken form' ('$d = (Get-ChildItem -LiteralPath $p -Directory).Name' -match $pattern)
    Assert-That 'the lint matches the broken form inside an array' ('@(Get-ChildItem $p).Name' -match $pattern)
    Assert-That 'the lint passes the helper form' (-not ('Get-ChildItem -LiteralPath $p | ForEach-Object { $_.Name }' -match $pattern))
    $source = Get-Content -LiteralPath $script -Raw
    Assert-That 'no member access on a Get-ChildItem result' ($source -notmatch $pattern)
}
finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures -gt 0) { throw "$failures check(s) failed" }
Write-Host 'all checks passed'
