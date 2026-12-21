#!/usr/bin/env pwsh
# Checks for unreal-ci.ps1 that need no engine and no Windows, so a hosted runner can run them.
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingWriteHost', '', Justification = 'Output goes to the Actions log')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingPositionalParameters', '', Justification = 'Join-Path with several segments')]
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

    # Test-AudienceZip: a zip built entry by entry, with the layouts a release could get wrong.
    function Build-TestZip([string]$Name, [string[]]$Entries) {
        $path = Join-Path $root $Name
        $archive = [IO.Compression.ZipFile]::Open($path, 'Create')
        try {
            foreach ($entry in $Entries) {
                $stream = $archive.CreateEntry($entry).Open()
                $stream.Dispose()
            }
        }
        finally { $archive.Dispose() }
        return $path
    }
    $good = Build-TestZip 'good.zip' @('ImmutableAudience/ImmutableAudience.uplugin', 'ImmutableAudience/LICENSE', 'ImmutableAudience/Source/A.cpp', 'ImmutableAudience/Source/')
    Assert-That 'a zip with one ImmutableAudience folder passes and counts files, not folders' ((Test-AudienceZip $good) -eq 3)
    $threw = { param($zip) try { $null = Test-AudienceZip $zip; $false } catch { $true } }
    Assert-That 'a zip with the plugin one folder down is refused' (& $threw (Build-TestZip 'nested.zip' @('Plugins/ImmutableAudience/ImmutableAudience.uplugin')))
    Assert-That 'a zip with a second top folder is refused' (& $threw (Build-TestZip 'two.zip' @('ImmutableAudience/ImmutableAudience.uplugin', 'Other/file.txt')))
    Assert-That 'a zip with no .uplugin is refused' (& $threw (Build-TestZip 'nouplugin.zip' @('ImmutableAudience/LICENSE')))
    Assert-That 'an empty zip is refused' (& $threw (Build-TestZip 'empty.zip' @()))

    # Get-GameProblem and friends: sample game logs, stores and a secret.
    $problems = { param($lines) @(Get-GameProblem $lines).Count }
    $zen = 'LogHttp: Verbose: POST http://[::1]:8558//z$/$rpc -> 200 (sent 179 bytes, received 61 bytes, 0.001 seconds)'
    Assert-That 'a clean log has no problem' ((& $problems @('LogInit: Display: Game Engine Initialized.', $zen)) -eq 0)
    Assert-That 'a rejected key is refused' ((& $problems @('[2026.12.15-08.31.33:238][  5]LogImmutableAudience: Warning: Unauthorized (check the publishable key), will retry with 401: {}')) -eq 1)
    Assert-That 'a blocked request is refused' ((& $problems @('[2026.12.15-08.31.33:238][  5]LogImmutableAudience: Warning: Forbidden (check the publishable key, or a firewall or proxy may be blocking the API), will retry with 403: {}')) -eq 1)
    Assert-That 'a network failure is refused' ((& $problems @('LogImmutableAudience: Warning: Request failed (offline, timeout or DNS)')) -eq 1)
    Assert-That 'an Init refusal is refused' ((& $problems @('LogImmutableAudience: Warning: Init: publishable_key is required')) -eq 1)
    Assert-That 'a missing key is refused' ((& $problems @('LogImmutableAudience: Log: Auto Init is on but no Publishable Key is set')) -eq 1)
    Assert-That 'a crash is refused' ((& $problems @('LogWindows: Error: appError called: Assertion failed: Ptr != nullptr')) -eq 2)
    Assert-That 'the message names the warning without its time stamp' ((@(Get-GameProblem @('[2026.12.15-08.31.33:238][  5]LogImmutableAudience: Warning: Unauthorized')) -join '') -eq 'the Audience SDK warned: LogImmutableAudience: Warning: Unauthorized')
    Assert-That 'an empty log has no log problem' ((& $problems @()) -eq 0)
    Assert-That 'only the production API is an allowed base URL' ((Test-ProductionBaseUrl 'https://api.immutable.com') -and
        -not (Test-ProductionBaseUrl 'https://api.dev.immutable.com') -and -not (Test-ProductionBaseUrl '') -and -not (Test-ProductionBaseUrl 'http://api.immutable.com') -and
        -not (Test-ProductionBaseUrl 'https://api.immutable.com/') -and -not (Test-ProductionBaseUrl 'https://API.immutable.com') -and -not (Test-ProductionBaseUrl 'https:') -and
        -not (Test-ProductionBaseUrl 'https://api.immutable.com/v1') -and -not (Test-ProductionBaseUrl ' https://api.immutable.com') -and -not (Test-ProductionBaseUrl 'https://api.sandbox.immutable.com'))
    $store = { param($files, $queued) @(Get-GameStoreProblem $files $queued).Count }
    Assert-That 'a store with both files and an empty queue has no problem' ((& $store @('identity', 'app_version') @()) -eq 0)
    Assert-That 'other queued events do not matter' ((& $store @('identity', 'app_version') @('scene_loaded')) -eq 0)
    Assert-That 'a missing identity file is refused' ((& $store @('app_version') @()) -eq 1)
    Assert-That 'an empty store is refused' ((& $store @() @()) -eq 2)
    Assert-That 'game_launch still queued is refused' ((& $store @('identity', 'app_version') @('game_launch')) -eq 1)
    Assert-That 'both first events still queued are refused' ((& $store @('identity', 'app_version') @('session_start', 'game_launch')) -eq 2)
    Assert-That 'an unreadable queue file is refused' ((& $store @('identity', 'app_version') @('unreadable c.json')) -eq 1)
    Assert-That 'only a publishable key is accepted' ((Test-PublishableKey 'pk_imapik-abcdefgh12345678') -and -not (Test-PublishableKey '') -and -not (Test-PublishableKey 'a') -and
        -not (Test-PublishableKey 'pk_imapik-') -and -not (Test-PublishableKey 'pk_imapik-abc') -and -not (Test-PublishableKey 'abcdefgh12345678') -and -not (Test-PublishableKey "pk_imapik-abcd`nefgh1234"))

    $queue = Join-Path $root 'queue'
    New-Item -ItemType Directory -Force -Path $queue | Out-Null
    Set-Content -LiteralPath (Join-Path $queue 'a.json') -Value '{"type":"track","eventName":"game_launch"}'
    Set-Content -LiteralPath (Join-Path $queue 'b.json') -Value '{"type":"identify"}'
    Assert-That 'queued event names are read and other messages skipped' ((@(Get-QueuedEventName $queue) -join ',') -eq 'game_launch')
    Set-Content -LiteralPath (Join-Path $queue 'c.json') -Value 'not json'
    Set-Content -LiteralPath (Join-Path $queue 'd.json') -Value ''
    $names = @(Get-QueuedEventName $queue)
    Assert-That 'a queue file that cannot be parsed is listed as unreadable' (($names -contains 'unreadable c.json') -and ($names -contains 'unreadable d.json') -and ($names -contains 'game_launch'))
    Assert-That 'a missing queue folder gives nothing' (@(Get-QueuedEventName (Join-Path $root 'no-queue')).Count -eq 0)

    # Get-RequestUrl reads the URL the engine logs for a request. An unquoted ini value was once cut at // so the SDK sent to "http:".
    $cut = "[2026.12.15-08.41.50:324][130]LogHttp: Verbose: 00000A4A17222300: Verb='POST' URL='http:/v1/audience/messages'"
    $prod = "[2026.12.15-08.41.50:324][130]LogHttp: Verbose: 00000A4A17222301: Verb='POST' URL='https://api.immutable.com/v1/audience/messages'"
    $cache = "[2026.12.15-08.41.50:324][130]LogHttp: Verbose: 00000A4A17222302: Verb='POST' URL='http://[::1]:8558/health/ready'"
    Assert-That 'the cut URL is read as it was logged' ((Get-RequestUrl @($cache, $cut) '/v1/audience/') -eq 'http:/v1/audience/messages')
    Assert-That 'the production URL is read, skipping the cache server request' ((Get-RequestUrl @($cache, $prod) '/v1/audience/') -eq 'https://api.immutable.com/v1/audience/messages')
    Assert-That 'no Audience request gives nothing' ($null -eq (Get-RequestUrl @($cache, 'other') '/v1/audience/'))

    $Out = Join-Path $root 'secret-out'
    New-Item -ItemType Directory -Force -Path (Join-Path $Out 'hosts' 'cpp' 'Saved'), (Join-Path $Out 'hosts' 'cpp' 'Plugins'), (Join-Path $Out 'report') | Out-Null
    Set-Content -LiteralPath (Join-Path $Out 'game.log') -Value 'a clean log'
    Set-Content -LiteralPath (Join-Path $Out 'hosts' 'cpp' 'Plugins' 'big.bin') -Value 'pk-secret-value in a binary the scan never reads'
    Assert-That 'a tree without the key hides nothing' (@(Hide-Secret 'pk-secret-value' 'cpp').Count -eq 0)
    $clean = $true
    try { Assert-NoSecret 'pk-secret-value' 'cpp' } catch { $clean = $false }
    Assert-That 'a tree without the key passes the secret scan' $clean
    Set-Content -LiteralPath (Join-Path $Out 'results.txt') -Value 'RESULT x pk-secret-value y'
    Set-Content -LiteralPath (Join-Path $Out 'hosts' 'cpp' 'Saved' 'copy.log') -Value "Adding header 'key: pk-secret-value'"
    Set-Content -LiteralPath (Join-Path $Out 'report' 'index.json') -Value '{}'
    $before = [IO.File]::ReadAllBytes((Join-Path $Out 'report' 'index.json')).Length
    $caught = $false
    try { Assert-NoSecret 'pk-secret-value' 'cpp' } catch { $caught = $true }
    Assert-That 'a tree holding the key fails the secret scan' $caught
    $hidden = @(Hide-Secret 'pk-secret-value' 'cpp')
    Assert-That 'the key is hidden in the results and the host Saved folder' ($hidden.Count -eq 2)
    Assert-That 'the hidden files keep their other text' ((Get-Content (Join-Path $Out 'results.txt')) -eq 'RESULT x *** y')
    $clean = $true
    try { Assert-NoSecret 'pk-secret-value' 'cpp' } catch { $clean = $false }
    Assert-That 'after hiding, the scan passes' $clean
    Assert-That 'a file without the key is not rewritten' ([IO.File]::ReadAllBytes((Join-Path $Out 'report' 'index.json')).Length -eq $before)
    # A process that still holds a log open for writing (the Zen cache server inherits the redirected handles) must not block
    # the scan or the rewrite. A file nobody can read fails clearly instead of being skipped.
    Set-Content -LiteralPath (Join-Path $Out 'held.log') -Value 'x pk-secret-value y'
    $holder = [IO.File]::Open((Join-Path $Out 'held.log'), [IO.FileMode]::Open, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite)
    try {
        $caught = $false
        try { Assert-NoSecret 'pk-secret-value' 'cpp' } catch { $caught = $true }
        Assert-That 'a log held open for writing is still scanned' $caught
        Assert-That 'a log held open for writing is still hidden' ((@(Hide-Secret 'pk-secret-value' 'cpp') -join ',') -eq 'held.log')
    }
    finally { $holder.Dispose() }
    $locked = [IO.File]::Open((Join-Path $Out 'held.log'), [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    Set-Variable -Name LockSecs -Value 1  # read by Open-Shared
    try {
        $message = ''
        try { Assert-NoSecret 'pk-secret-value' 'cpp' } catch { $message = $_.Exception.Message }
        Assert-That 'a log nobody can read fails the scan and names the file' ($message -like '*held.log is still locked*')
    }
    finally { $locked.Dispose(); Set-Variable -Name LockSecs -Value 10 }
    foreach ($name in 'a.log', 'stuck.log', 'z.log') { Set-Content -LiteralPath (Join-Path $Out $name) -Value 'key pk-secret-value' }
    $stuck = [IO.File]::Open((Join-Path $Out 'stuck.log'), [IO.FileMode]::Open, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    Set-Variable -Name LockSecs -Value 1
    try {
        $threw = $false
        try { $null = Hide-Secret 'pk-secret-value' 'cpp' } catch { $threw = $true }
        Assert-That 'a log that cannot be read does not stop the hiding of the others' (-not $threw)
        Assert-That 'the logs around it are hidden' (-not ((Get-Content (Join-Path $Out 'a.log')) -like '*pk-secret-value*') -and -not ((Get-Content (Join-Path $Out 'z.log')) -like '*pk-secret-value*'))
    }
    finally { $stuck.Dispose(); Set-Variable -Name LockSecs -Value 10 }
    $stillThere = $false
    try { Assert-NoSecret 'pk-secret-value' 'cpp' } catch { $stillThere = $true }
    Assert-That 'a log that could not be hidden is deleted or fails the scan' ((-not (Test-Path (Join-Path $Out 'stuck.log'))) -or $stillThere)
    Assert-That 'the host binaries are outside the scan' ((Get-Content (Join-Path $Out 'hosts' 'cpp' 'Plugins' 'big.bin')) -like '*pk-secret-value*')

    # A one-line tripwire: it does not see aliases or a result held in a variable, so the samples keep it honest.
    $pattern = '(?m)^[^#\n]*\(\s*Get-ChildItem[^\n]*\)\s*\.\w'
    Assert-That 'the lint matches the broken form' ('$d = (Get-ChildItem -LiteralPath $p -Directory).Name' -match $pattern)
    Assert-That 'the lint matches the broken form inside an array' ('@(Get-ChildItem $p).Name' -match $pattern)
    Assert-That 'the lint passes the helper form' (-not ('Get-ChildItem -LiteralPath $p | ForEach-Object { $_.Name }' -match $pattern))
    $source = Get-Content -LiteralPath $script -Raw
    Assert-That 'no member access on a Get-ChildItem result' ($source -notmatch $pattern)

    # Get-E2eResult: logs as the sample game prints them, with the engine's own prefix in front of each line.
    $prefix = '[2026.12.15-01.02.03:456][  0]LogAudienceE2E: Display: AUDIENCE_E2E'
    function Write-GameLog([string]$Name, [string[]]$Lines) {
        $path = Join-Path $root $Name
        Set-Content -LiteralPath $path -Value $Lines
        return $path
    }
    $steps = @("$prefix step=config result=pass detail=baseUrl=https://api.immutable.com testMode=true", "$prefix step=cpp.init result=pass detail=",
        "$prefix step=cpp.flush result=pass detail=every queued event was sent", "$prefix step=bp.flush result=pass detail=every queued event was sent",
        "$prefix step=bp.shutdown result=pass detail=")
    $good = Write-GameLog 'good.log' (@('LogInit: Display: noise') + $steps + "$prefix summary result=pass steps=5 failed=0")
    $found = Get-E2eResult $good
    Assert-That 'a good log has no problems' (@($found.Problems).Count -eq 0)
    Assert-That 'a good log gives one line per step, with the detail when there is one' (($found.Steps -join '|') -like 'e2e: config pass (baseUrl=https://api.immutable.com testMode=true)|e2e: cpp.init pass|e2e: cpp.flush pass (every queued event was sent)*')
    $bad = Write-GameLog 'bad.log' (@($steps[0], $steps[1]) + "$prefix step=cpp.flush result=fail detail=Unauthorized (check the publishable key)" + "$prefix summary result=fail steps=3 failed=1")
    $found = Get-E2eResult $bad
    Assert-That 'a failed step is named in the problems' (($found.Problems -join '|') -like '*failed steps: cpp.flush*')
    Assert-That 'a summary that says fail is a problem' (($found.Problems -join '|') -like '*the summary says fail*')
    Assert-That 'a failed step shows as FAIL with its detail' ($found.Steps -contains 'e2e: cpp.flush FAIL (Unauthorized (check the publishable key))')
    $cut = Write-GameLog 'cut.log' $steps
    Assert-That 'a log with no summary line is a problem' (((Get-E2eResult $cut).Problems -join '|') -like '*no AUDIENCE_E2E summary line*')
    Assert-That 'a missing log is a problem, not an error' (@((Get-E2eResult (Join-Path $root 'missing.log')).Problems).Count -eq 1)
    Assert-That 'a missing second file is ignored when the first holds the summary' (@((Get-E2eResult $good, (Join-Path $root 'missing.log')).Problems).Count -eq 0)
    $short = Write-GameLog 'short.log' ($steps + "$prefix summary result=pass steps=9 failed=0")
    Assert-That 'a summary that counts other steps than the log shows is a problem' (((Get-E2eResult $short).Problems -join '|') -like '*the summary counts 9 steps but the log shows 5*')
    $only = Write-GameLog 'only.log' ("$prefix summary result=pass steps=0 failed=0")
    Assert-That 'a summary with no step lines is a problem' (@((Get-E2eResult $only).Problems).Count -ge 1)
    $noBp = Write-GameLog 'nobp.log' (@($steps[0], $steps[1], $steps[2]) + "$prefix summary result=pass steps=3 failed=0")
    Assert-That 'a run that never reached the Blueprint pass is a problem' (((Get-E2eResult $noBp).Problems -join '|') -like '*did not pass or did not run: bp.flush, bp.shutdown*')

    # Get-E2eVerdict: the exit code on top of the log.
    $clean = Get-E2eResult $good
    Assert-That 'exit 0 with a good log is no problem' (@(Get-E2eVerdict 0 $clean).Count -eq 0)
    Assert-That 'exit 1 is a problem even with a good log' ((@(Get-E2eVerdict 1 $clean) -join '|') -like '*exited with status 1*')
    Assert-That 'exit 124 says the time limit was hit' ((@(Get-E2eVerdict 124 $clean) -join '|') -like '*time limit*')
    Assert-That 'exit 0 with a bad log keeps the log problems' (@(Get-E2eVerdict 0 (Get-E2eResult $bad)).Count -ge 2)

    # Remove-KeyLeak: only a file that holds the whole key is deleted.
    $key = 'pk_imapik-NOTAREALKEY'
    $leakDir = Join-Path $root 'leak'
    New-Item -ItemType Directory -Path (Join-Path $leakDir 'sub') | Out-Null
    Set-Content -LiteralPath (Join-Path $leakDir 'clean.log') -Value 'nothing here'
    Set-Content -LiteralPath (Join-Path $leakDir 'half.log') -Value 'pk_imapik-NOTAREAL'
    Set-Content -LiteralPath (Join-Path $leakDir 'leaks.log') -Value "oops $key"
    Set-Content -LiteralPath (Join-Path (Join-Path $leakDir 'sub') 'deep.log') -Value "deep $key"
    $removed = @(Remove-KeyLeak $leakDir $key) | Sort-Object
    Assert-That 'the files that held the key are named' (($removed -join ',') -eq 'deep.log,leaks.log')
    Assert-That 'those files are deleted and the others kept' ((-not (Test-Path (Join-Path $leakDir 'leaks.log'))) -and (-not (Test-Path (Join-Path (Join-Path $leakDir 'sub') 'deep.log'))) -and
        (Test-Path (Join-Path $leakDir 'clean.log')) -and (Test-Path (Join-Path $leakDir 'half.log')))

    # A file another process still has open for writing (the game's redirected output) can be read, and is named.
    $heldPath = Join-Path $leakDir 'held.log'
    $held = [IO.File]::Open($heldPath, 'Create', 'Write', 'ReadWrite, Delete')
    try {
        $bytes = [Text.Encoding]::UTF8.GetBytes("held $key")
        $held.Write($bytes, 0, $bytes.Length)
        $held.Flush()
        $removed = @(Remove-KeyLeak $leakDir $key)
    }
    finally { $held.Dispose() }
    Assert-That 'a file held open for writing is read and named' (($removed -join ',') -eq 'held.log')

    Set-Content -LiteralPath (Join-Path $leakDir 'again.log') -Value "x $key"
    Assert-That 'a key with surrounding whitespace still matches' (@(Remove-KeyLeak $leakDir "  $key`r`n") -contains 'again.log')
    Assert-That 'an empty key matches nothing' (@(Remove-KeyLeak $leakDir '  ').Count -eq 0 -and (Test-Path (Join-Path $leakDir 'clean.log')))
    if (-not $IsWindows -and (id -u) -ne '0') {
        $locked = Join-Path $leakDir 'locked.log'
        Set-Content -LiteralPath $locked -Value 'unreadable'
        chmod 000 $locked
        $removed = @(Remove-KeyLeak $leakDir $key)
        Assert-That 'a file that cannot be read counts as a leak and is removed' (($removed -contains 'locked.log') -and -not (Test-Path $locked))
    }
}
finally {
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue
}

if ($failures -gt 0) { throw "$failures check(s) failed" }
Write-Host 'all checks passed'
