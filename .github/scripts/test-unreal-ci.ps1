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

    # Fake Win32_Process rows (name, process id, executable path): the three properties the matching reads.
    $engine = 'C:\Users\SDK_Admin\Epic Games\UE_5.5'
    $bin = "$engine\Engine\Binaries\Win64"
    $fakes = @(
        @('UnrealEditor.exe', 10, "$bin\UnrealEditor.exe"),
        @('UnrealEditor-Cmd.exe', 11, "$bin\UnrealEditor-Cmd.exe"),
        @('LiveCodingConsole.exe', 12, "$bin\LiveCodingConsole.exe"),
        @('unrealeditor.exe', 13, "$($bin.ToLowerInvariant())\unrealeditor.exe"),
        @('UnrealEditor.exe', 20, 'C:\Users\SDK_Admin\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe'),
        @('UnrealEditor.exe', 21, 'C:\Users\SDK_Admin\Epic Games\UE_5.55\Engine\Binaries\Win64\UnrealEditor.exe'),
        @('UnrealEditor.exe', 22, 'C:\Users\SDK_Admin\Epic Games\UE_5.5_copy\Engine\Binaries\Win64\UnrealEditor.exe'),
        @('UnrealEditor.exe', 30, $null),
        @('UnrealEditor.exe', 31, ''),
        @('UnrealBuildTool.exe', 40, "$engine\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe"),
        @('pwsh.exe', 41, 'C:\Program Files\PowerShell\7\pwsh.exe'),
        @('UnrealEditor.exe', 50, "$bin\UnrealEditor.exe")
    ) | ForEach-Object { [pscustomobject]@{ Name = $_[0]; ProcessId = $_[1]; ExecutablePath = $_[2] } }
    $ids = { param($root, $except) (@(Select-EngineEditor $fakes $root $except) | ForEach-Object { $_.ProcessId }) -join ',' }
    Assert-That 'the engine editors, the console helper and the lower-case path match, nothing else' ((& $ids $engine 50) -eq '10,11,12,13')
    Assert-That 'the process running the script is never matched' ((& $ids $engine 10) -eq '11,12,13,50')
    Assert-That 'a trailing backslash on the root changes nothing' ((& $ids "$engine\" 50) -eq '10,11,12,13')
    Assert-That 'forward slashes in the root change nothing' ((& $ids ($engine -replace '\\', '/') 50) -eq '10,11,12,13')
    Assert-That 'the 5.8 root matches only 5.8 processes' ((& $ids 'C:\Users\SDK_Admin\Epic Games\UE_5.8' 50) -eq '20')
    Assert-That 'a root that holds no process matches nothing' ((& $ids 'D:\Other\UE_5.5' 50) -eq '')
    Assert-That 'no processes at all give an empty result' (@(Select-EngineEditor @() $engine 50).Count -eq 0)
    Assert-That 'a CI run on Windows may stop processes' (Test-MayStop $true 'true')
    Assert-That 'a local run on Windows may not' (-not (Test-MayStop $true $null))
    Assert-That 'a CI run off Windows may not' (-not (Test-MayStop $false 'true'))
    Assert-That 'a local run off Windows may not' (-not (Test-MayStop $false $null))
    if (-not $IsWindows) {
        $previous = $env:GITHUB_ACTIONS
        $env:GITHUB_ACTIONS = 'true'
        $returned = $false
        try { Stop-EngineEditors; $returned = $true } catch { Write-Host $_.Exception.Message } finally { $env:GITHUB_ACTIONS = $previous }
        Assert-That 'off Windows the stop function returns before it reads any process' $returned
    }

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
