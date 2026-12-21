#Requires -Version 7.0
# Compiles ImmutableAudience against a real engine on Windows. unreal-ci.sh does the same on Linux and Mac. This is a
# separate script because every Windows step Unity runs on the same self-hosted machine is PowerShell, so bash there
# (Git Bash, and not the WSL one) is not guaranteed.
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode check      prints the engine, Visual Studio and disk facts, fails if the machine is not ready
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode audience   builds the sample's editor and Shipping targets, runs the in-engine tests
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode e2e        runs the sample game built by the sample mode, with no window, against the production
#                                                        API with a key from a test project (AUDIENCE_TEST_PUBLISHABLE_KEY, AUDIENCE_TEST_BASE_URL)
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode sample     compiles Samples/AudienceSample's editor and Shipping targets, and adds
#                                                        to the output of the audience run before it
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode zip        unzips dist\ImmutableAudience-*.zip into a fresh host project (UE_CI_HOST is cpp
#                                                        or blueprint), builds its editor and runs the plugin's in-engine tests
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode game       runs the host the zip mode built as a game for UE_CI_GAME_SECONDS (default 40) and fails
#                                                        unless the Audience SDK started, nothing crashed and its first events (flagged as test
#                                                        events, sent with UE_CI_AUDIENCE_KEY to the production API) left its queue with no SDK warning
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode cleanup    stops engine processes left in this checkout
# Environment: UE_CI_OUT (output folder), UE_CI_VERSION (engine version this cell must have, for check), UE_CI_PIN
# (exact engine version, for check), UE_CI_MIN_FREE_GB, UE_CI_BUILD_MINUTES and UE_CI_TEST_MINUTES (time limits),
# UE_CI_HOST (zip and game modes), UE_CI_GAME_SECONDS (game mode).
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingWriteHost', '', Justification = 'Output goes to the Actions log, where Write-Host is what shows annotations and groups')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSUseSingularNouns', '', Justification = 'Internal helper names')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSUseShouldProcessForStateChangingFunctions', '', Justification = 'A CI script, never run by hand')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingPositionalParameters', '', Justification = 'Join-Path with several segments')]
param(
    [Parameter(Mandatory)] [string]$EngineRoot,
    [Parameter(Mandatory)] [ValidateSet('check', 'audience', 'sample', 'zip', 'game', 'e2e', 'cleanup')] [string]$Mode
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

$Repo = (Resolve-Path (Join-Path $PSScriptRoot '..' '..')).Path
$Out = if ($env:UE_CI_OUT) { $env:UE_CI_OUT } else { Join-Path $Repo 'ue-ci-out' }
$Sample = Join-Path $Repo 'Samples' 'ImmutableSample'
$App = Join-Path $Repo 'Samples' 'AudienceSample'
$Blueprint = Join-Path $Repo 'Samples' 'ImmutableBlueprintSample'
$Build = [IO.Path]::Combine($EngineRoot, 'Engine', 'Build', 'BatchFiles', 'Build.bat')
$Editor = [IO.Path]::Combine($EngineRoot, 'Engine', 'Binaries', 'Win64', 'UnrealEditor-Cmd.exe')

# 7 on every platform plus the Windows-only locked-file test. Fewer means the plugin did not load, a test file dropped
# out of the build, or the filter matched nothing.
$MinTests = 8
$BuildSecs = [int]($env:UE_CI_BUILD_MINUTES ? $env:UE_CI_BUILD_MINUTES : 30) * 60
$TestSecs = [int]($env:UE_CI_TEST_MINUTES ? $env:UE_CI_TEST_MINUTES : 15) * 60
$MinFreeGb = [int]($env:UE_CI_MIN_FREE_GB ? $env:UE_CI_MIN_FREE_GB : 10)
$GameSecs = [int]($env:UE_CI_GAME_SECONDS ? $env:UE_CI_GAME_SECONDS : 40)

$script:LastExit = 0
$script:Problems = 0

# Names of the sub-folders, empty for a missing or empty folder. Never write (Get-ChildItem ...).Name: under strict mode
# that throws when nothing is found, which is the case the checks use it for.
function Get-DirectoryName([string]$Path) {
    Get-ChildItem -LiteralPath $Path -Directory -ErrorAction SilentlyContinue | ForEach-Object { $_.Name }
}

function Write-Result([string]$Text) {
    Write-Host "RESULT $Text"
    Add-Content -LiteralPath (Join-Path $Out 'results.txt') -Value "RESULT $Text"
}

# Kills the engine tools that point into this checkout or output folder, so a hung or cancelled job cannot leave them
# running on a shared machine (a build still holding the UnrealBuildTool mutex blocks the next job). Matching by name
# as well as by path keeps it away from this script and the runner. A local run never kills an open editor.
function Stop-Leftovers {
    if (-not $IsWindows -or -not $env:GITHUB_ACTIONS) { return }
    $names = 'UnrealEditor.exe', 'UnrealEditor-Cmd.exe', 'UnrealBuildTool.exe', 'dotnet.exe', 'ShaderCompileWorker.exe',
        'cl.exe', 'link.exe', 'lib.exe', 'rc.exe', 'clang-cl.exe', 'lld-link.exe', 'MSBuild.exe', 'CrashReportClient.exe',
        'UnrealLightmass.exe', 'UnrealPak.exe'
    $roots = @($Repo, $Out)
    $found = Get-CimInstance Win32_Process | Where-Object {
        $line = $_.CommandLine
        $_.ProcessId -ne $PID -and $names -contains $_.Name -and $line -and
        ($roots | Where-Object { $line.IndexOf($_, [StringComparison]::OrdinalIgnoreCase) -ge 0 })
    }
    foreach ($proc in $found) {
        Write-Host "stopping $($proc.Name) ($($proc.ProcessId)) left behind"
        Stop-Process -Id $proc.ProcessId -Force -ErrorAction SilentlyContinue
    }
}

# UnrealBuildTool will not build (exit code 6) while any editor, game or Live Coding helper of the same engine install is
# open, and people run samples by hand on the runner PC from other folders, which Stop-Leftovers cannot match. Matching by
# executable path under the engine root leaves other engine versions alone. A null path never matches.
$EditorNames = 'UnrealEditor.exe', 'UnrealEditor-Cmd.exe', 'LiveCodingConsole.exe'

function Select-EngineEditor($Processes, [string]$Root, [int]$Except) {
    $prefix = ($Root -replace '/', '\').TrimEnd('\') + '\'
    $Processes | Where-Object {
        $path = $_.ExecutablePath
        $_.ProcessId -ne $Except -and $EditorNames -contains $_.Name -and $path -and
        ($path -replace '/', '\').StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)
    }
}

# Only a CI run on Windows may stop processes: a local run never closes an open editor.
function Test-MayStop([bool]$OnWindows, [string]$InActions) {
    return ($OnWindows -and [bool]$InActions)
}

function Stop-EngineEditors {
    if (-not (Test-MayStop $IsWindows $env:GITHUB_ACTIONS)) { return }
    $editors = @(Get-CimInstance Win32_Process | Where-Object { $EditorNames -contains $_.Name })
    $found = @(Select-EngineEditor $editors $EngineRoot $PID)
    foreach ($proc in @($editors | Where-Object { $found.ProcessId -notcontains $_.ProcessId })) {
        Write-Host "leaving $($proc.Name) ($($proc.ProcessId)) alone, path: $($proc.ExecutablePath ?? 'unreadable')"
    }
    foreach ($proc in $found) {
        Write-Host "closing $($proc.Name) ($($proc.ProcessId)) from $($proc.ExecutablePath): it blocks the build"
        Stop-Process -Id $proc.ProcessId -Force -ErrorAction SilentlyContinue -ErrorVariable failed
        if ($failed) { Write-Host "::warning::could not stop it: $($failed[0].Exception.Message)" }
    }
    if ($found.Count -eq 0) { return }
    Wait-Process -Id $found.ProcessId -Timeout 30 -ErrorAction SilentlyContinue
    foreach ($left in Get-Process -Id $found.ProcessId -ErrorAction SilentlyContinue) {
        Write-Host "::warning::$($left.ProcessName) ($($left.Id)) is still running 30 seconds after it was stopped"
    }
}

# Invoke-Limited <seconds> <name> <file> <argument line>: 0 seconds means no limit. The output goes to <name>.log and
# <name>.err.log, then to the screen. Past the limit the process and everything it started are killed. The exit code
# (124 on a timeout) is left in $script:LastExit, so nothing here pollutes a return value.
function Invoke-Limited([int]$Seconds, [string]$Name, [string]$File, [string]$ArgumentLine) {
    $log = Join-Path $Out "$Name.log"
    $err = Join-Path $Out "$Name.err.log"
    if ($IsWindows -and $File -like '*.bat') {
        # cmd keeps inner quotes only with /s. Without it a quoted batch path (the engine sits in "Epic Games") plus a
        # quoted argument loses its outer quotes and the path breaks at the space.
        $ArgumentLine = "/d /s /c `"`"$File`" $ArgumentLine`""
        $File = $env:ComSpec
    }
    $process = Start-Process -FilePath $File -ArgumentList $ArgumentLine -PassThru -NoNewWindow `
        -RedirectStandardOutput $log -RedirectStandardError $err
    $null = $process.Handle  # without this the exit code can read as empty
    $finished = if ($Seconds -gt 0) { $process.WaitForExit($Seconds * 1000) } else { $process.WaitForExit(); $true }
    if ($finished) {
        $script:LastExit = $process.ExitCode
    }
    else {
        Write-Host "::error::$Name timed out after $Seconds seconds, killing it and what it started"
        try { $process.Kill($true) } catch { Write-Host "kill failed: $($_.Exception.Message)" }
        $null = $process.WaitForExit(30000)
        Stop-Leftovers
        $script:LastExit = 124
    }
    Write-Host "::group::$Name output"
    foreach ($file in $log, $err) {
        if ((Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).Length -gt 0) { Get-Content -LiteralPath $file | Out-Host }
    }
    Write-Host '::endgroup::'
}

# Build-Target <project dir> <target> <configuration> <log name> [project name]: true when the build succeeded.
function Build-Target([string]$ProjectDir, [string]$Target, [string]$Configuration, [string]$Name, [string]$ProjectName = 'ImmutableSample') {
    $project = Join-Path $ProjectDir "$ProjectName.uproject"
    Stop-EngineEditors
    Invoke-Limited $BuildSecs $Name $Build "$Target Win64 $Configuration -Project=`"$project`" -WaitMutex -NoUBA"
    if ($script:LastExit -ne 0) { Write-Host "::warning::$Target ($Configuration) build ended with exit code $($script:LastExit), see $Name.log" }
    return ($script:LastExit -eq 0)
}

# Build-Pair <project dir> <log prefix>: the editor target, then the Shipping game target. The game links one binary,
# so duplicate symbols between two plugins only show there.
function Build-Pair([string]$ProjectDir, [string]$Prefix) {
    return ((Build-Target $ProjectDir 'ImmutableSampleEditor' 'Development' "$Prefix-editor") -and
        (Build-Target $ProjectDir 'ImmutableSample' 'Shipping' "$Prefix-shipping"))
}

# The checkout's build output from an earlier job must not reach this one. The machine keeps its workspace. Only a CI run
# deletes build output, so a local run keeps a developer's own; the Plugins copy is this script's and always goes.
function Clear-Outputs([string]$ProjectDir = $Sample) {
    $names = if ($env:GITHUB_ACTIONS) { 'Intermediate', 'Binaries', 'Saved', 'DerivedDataCache', 'Plugins' } else { @('Plugins') }
    foreach ($name in $names) {
        Remove-Item -LiteralPath (Join-Path $ProjectDir $name) -Recurse -Force -ErrorAction SilentlyContinue
    }
    $copy = Join-Path $ProjectDir 'Plugins'
    if (Test-Path -LiteralPath $copy) { throw "could not remove $copy (a file in it is probably still open); copying into it would nest a second copy" }
    if (-not $env:GITHUB_ACTIONS) { return }
    foreach ($plugin in Get-ChildItem -LiteralPath (Join-Path $Repo 'Plugins') -Directory) {
        foreach ($name in 'Intermediate', 'Binaries') {
            Remove-Item -LiteralPath (Join-Path $plugin.FullName $name) -Recurse -Force -ErrorAction SilentlyContinue
        }
    }
}

# Runs the in-engine tests of a host project. The editor's exit code is not a reliable pass or fail, so the report decides.
function Invoke-Tests([string]$ProjectDir, [string]$ProjectName = 'ImmutableSample') {
    $project = Join-Path $ProjectDir "$ProjectName.uproject"
    $report = Join-Path $Out 'report'
    Invoke-Limited $TestSecs 'automation' $Editor ("`"$project`" -ExecCmds=`"Automation RunTests Immutable.Audience; Quit`" " +
        "-unattended -nullrhi -nosplash -NoSound -stdout -FullStdOutLogOutput -ReportExportPath=`"$report`"")
    Copy-Item -LiteralPath (Join-Path $ProjectDir 'Saved' 'Logs') -Destination (Join-Path $Out 'engine-logs') -Recurse -ErrorAction SilentlyContinue
}

# Every listed test must have passed (a newer engine can report them as "succeeded with warnings").
function Assert-TestReport {
    $path = Join-Path $Out 'report' 'index.json'
    if (-not (Test-Path -LiteralPath $path)) {
        throw 'the editor wrote no test report: it crashed, hung past the time limit, or the plugin did not load (see automation.log)'
    }
    $report = [IO.File]::ReadAllText($path).TrimStart([char]0xFEFF) | ConvertFrom-Json
    $count = { param($name) if ($report.PSObject.Properties[$name]) { [int]$report.$name } else { 0 } }
    $ok = (& $count 'succeeded') + (& $count 'succeededWithWarnings')
    $failed = & $count 'failed'
    $notRun = & $count 'notRun'
    $total = if ($report.PSObject.Properties['tests']) { @($report.tests).Count } else { 0 }
    Write-Result "Automation: $ok passed, $failed failed, $notRun not run, $total reported"
    if ($failed -or $notRun -or $ok -ne $total -or $total -lt $MinTests) {
        throw "Automation tests failed, did not all run, or fewer than the $MinTests expected ran"
    }
}

function Invoke-Audience {
    Stop-Leftovers
    Clear-Outputs
    # The sample finds the plugin in its own Plugins folder, as a studio's project does. A copy, not a link: it is the
    # plain layout, and the build writes into the copy only.
    Copy-Item -LiteralPath (Join-Path $Repo 'Plugins') -Destination (Join-Path $Sample 'Plugins') -Recurse

    # The game target compiles the code paths that WITH_EDITOR switches off, which the editor build never touches.
    if (-not (Build-Pair $Sample 'sample')) { throw 'the build failed (see the sample-editor and sample-shipping logs)' }
    Invoke-Tests $Sample
    Assert-TestReport
}

# Test-AudienceZip <zip>: throws unless the zip has one top folder, ImmutableAudience/, holding the .uplugin. Returns the
# file count.
function Test-AudienceZip([string]$ZipPath) {
    $archive = [IO.Compression.ZipFile]::OpenRead($ZipPath)
    try { $files = @($archive.Entries | Where-Object { $_.Name } | ForEach-Object { $_.FullName }) }
    finally { $archive.Dispose() }
    $tops = @($files | ForEach-Object { $_.Split('/')[0] } | Sort-Object -Unique)
    if ($tops.Count -ne 1 -or $tops[0] -ne 'ImmutableAudience') {
        throw "the zip must have one top folder, ImmutableAudience/, not: $($tops -join ', ')"
    }
    if ($files -notcontains 'ImmutableAudience/ImmutableAudience.uplugin') { throw 'ImmutableAudience/ImmutableAudience.uplugin is missing from the zip' }
    return $files.Count
}

# The one release zip in dist\.
function Get-ReleaseZip {
    $zips = @(Get-ChildItem -LiteralPath (Join-Path $Repo 'dist') -Filter 'ImmutableAudience-*.zip' -File -ErrorAction SilentlyContinue)
    if ($zips.Count -ne 1) { throw "expected one dist\ImmutableAudience-*.zip, found $($zips.Count)" }
    return $zips[0].FullName
}

# The host project of a zip run: where its sources are, its project name and the editor target to build.
function Get-ZipHost([string]$Kind) {
    switch ($Kind) {
        'cpp' { return @{ Source = $Sample; Name = 'ImmutableSample'; Target = 'ImmutableSampleEditor' } }
        'blueprint' { return @{ Source = $Blueprint; Name = 'ImmutableBlueprintSample'; Target = 'ImmutableBlueprintSampleEditor' } }
        default { throw "UE_CI_HOST must be cpp or blueprint, not '$Kind'" }
    }
}

# The release zip in dist\ goes into a fresh host project, as a studio unzips it into Plugins\, and that project's editor is
# built and tested. cpp is Samples\ImmutableSample. blueprint is Samples\ImmutableBlueprintSample, which has no Source
# folder: UnrealBuildTool sees the enabled code plugin and writes a temporary ImmutableBlueprintSampleEditor target. The
# engine's own UnrealEditor target is not used: it also tried to build an engine plugin module (CaptureDataUtils) that
# the Launcher install ships no binary for, and failed to link it inside the engine folder.
function Invoke-ZipTest {
    Stop-Leftovers
    $kind = $env:UE_CI_HOST
    $info = Get-ZipHost $kind
    $source = $info.Source
    $name = $info.Name
    $target = $info.Target
    $zip = Get-ReleaseZip
    $listed = Test-AudienceZip $zip
    $hostDir = Join-Path $Out 'hosts' $kind
    New-Item -ItemType Directory -Force -Path (Join-Path $hostDir 'Plugins') | Out-Null
    $skip = 'Plugins', 'Binaries', 'Intermediate', 'Saved', 'DerivedDataCache'
    Get-ChildItem -LiteralPath $source -Force | Where-Object { $skip -notcontains $_.Name } | Copy-Item -Destination $hostDir -Recurse
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, (Join-Path $hostDir 'Plugins'))
    $unpacked = @(Get-ChildItem -LiteralPath (Join-Path $hostDir 'Plugins' 'ImmutableAudience') -Recurse -File -Force)
    if ($unpacked.Count -ne $listed) { throw "the zip lists $listed files but $($unpacked.Count) were unpacked" }
    $sha = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.Substring(0, 16).ToLowerInvariant()
    Write-Result "zip: $(Split-Path -Leaf $zip), $($unpacked.Count) files in Plugins\ImmutableAudience, sha256 $sha"

    if (-not (Build-Target $hostDir $target 'Development' "$kind-editor" $name)) { throw "the $kind editor build failed (see $kind-editor.log)" }
    if (-not (Test-Built $hostDir 'ImmutableAudience')) { throw 'the editor build made no ImmutableAudience library' }
    Write-Result "$kind host: editor built with the plugin from the zip"
    Invoke-Tests $hostDir $name
    Assert-TestReport
}

# The only server a game run may talk to. It is also the plugin's own default, but a run always sets it explicitly.
$GameBaseUrl = 'https://api.immutable.com'

function Test-ProductionBaseUrl([string]$Url) { return $Url -ceq 'https://api.immutable.com' }

# A publishable key starts like this, and a stray short value would make Hide-Secret rewrite every log.
function Test-PublishableKey([string]$Key) { return $Key -cmatch '^pk_imapik-\S{8,}$' }

# Get-GameProblem <log lines>: what is wrong with a game log, an empty list for a clean one. The SDK logs nothing when it
# starts and sends, so a clean run is one with no warning or error from it: no refused Init, no missing key, no network
# failure, no "Unauthorized" (a rejected key) and no rejected batch.
function Get-GameProblem([string[]]$Lines) {
    $problems = [Collections.Generic.List[string]]::new()
    foreach ($line in $Lines | Where-Object { $_ -match 'LogImmutableAudience: (Warning|Error)' } | Select-Object -First 3) {
        $problems.Add("the Audience SDK warned: $(($line -replace '^\[[^\]]*\]\[[^\]]*\]', '').Trim())")
    }
    $text = $Lines -join "`n"
    if ($text -match 'LogImmutableAudience: Log: Auto Init is on but no Publishable Key') { $problems.Add('the Audience settings were not read: no Publishable Key') }
    foreach ($crash in 'Fatal error', 'Assertion failed', 'appError called', 'Unhandled Exception', 'Critical error') {
        if ($text.Contains($crash)) { $problems.Add("the log holds '$crash'") }
    }
    return $problems
}

# Get-QueuedEventName <queue folder>: the eventName of each queued event file. A file that cannot be parsed is listed as
# "unreadable <name>", so it is never mistaken for an empty queue.
function Get-QueuedEventName([string]$Folder) {
    foreach ($file in Get-ChildItem -LiteralPath $Folder -File -ErrorAction SilentlyContinue) {
        try { $message = [IO.File]::ReadAllText($file.FullName) | ConvertFrom-Json } catch { $message = $null }
        if ($null -eq $message) { "unreadable $($file.Name)"; continue }
        $property = $message.PSObject.Properties['eventName']
        if ($property -and $property.Value) { $property.Value }
    }
}

# Get-GameStoreProblem <SDK files after the run> <event names still queued>: the on-disk side of a clean run. The identity
# file is only written when a message is built under at least Anonymous consent, so it shows the settings were read and
# events were made. An event leaves the queue only when the server answers 2xx (or rejects the batch, which warns), so
# session_start and game_launch still queued mean they were never accepted.
function Get-GameStoreProblem([string[]]$Files, [string[]]$Queued) {
    $problems = [Collections.Generic.List[string]]::new()
    foreach ($name in 'identity', 'app_version') {
        if ($Files -notcontains $name) { $problems.Add("the SDK never wrote its $name file, so it did not start or built no events") }
    }
    foreach ($event in 'session_start', 'game_launch') {
        if ($Queued -contains $event) { $problems.Add("$event was still queued at the end: the server never accepted it") }
    }
    foreach ($name in $Queued | Where-Object { $_ -like 'unreadable *' }) { $problems.Add("a queued event file could not be read ($name), so the queue is not shown to be empty") }
    return $problems
}

# Get-RequestUrl <log lines> <path part>: the URL of the first request the engine logged whose URL holds the path part, or
# nothing. Needs LogHttp at Verbose, which also prints every header, so only a run with a throwaway key may use it.
function Get-RequestUrl([string[]]$Lines, [string]$PathPart) {
    foreach ($line in $Lines) {
        if ($line -match "LogHttp: Verbose: \S+: Verb='[A-Z]+' URL='([^']*)'" -and $Matches[1].Contains($PathPart)) { return $Matches[1] }
    }
    return $null
}

# The files a run leaves for upload or for the next job: the logs and results at the top of the output folder, the test
# report, the copied engine logs and the host's own Saved and Config folders. The built host's binaries are not read.
function Get-ScanFile([string]$Kind) {
    $found = [Collections.Generic.List[object]]::new()
    foreach ($item in Get-ChildItem -LiteralPath $Out -File -Force -ErrorAction SilentlyContinue) { $found.Add($item) }
    foreach ($folder in 'report', 'engine-logs', (Join-Path 'hosts' $Kind 'Saved'), (Join-Path 'hosts' $Kind 'Config')) {
        foreach ($item in Get-ChildItem -LiteralPath (Join-Path $Out $folder) -Recurse -File -Force -ErrorAction SilentlyContinue) { $found.Add($item) }
    }
    return $found
}

# Open-Shared <path> <mode> <access>: a stream that does not mind other processes holding the file for reading or writing:
# a background service the engine started (the Zen cache server) inherits the redirected log handles and outlives the game.
# A file that is locked outright is retried for $LockSecs seconds, then fails with its name.
$LockSecs = 10

function Open-Shared([string]$Path, [IO.FileMode]$Mode, [IO.FileAccess]$Access) {
    $share = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
    $deadline = [DateTime]::UtcNow.AddSeconds($LockSecs)
    while ($true) {
        try { return [IO.File]::Open($Path, $Mode, $Access, $share) }
        catch [IO.IOException] {
            if ([DateTime]::UtcNow -ge $deadline) { throw "$([IO.Path]::GetFileName($Path)) is still locked by another process after $LockSecs seconds: $($_.Exception.Message)" }
            Start-Sleep -Milliseconds 500
        }
    }
}

# Read as Latin1 so the other bytes of an engine log (it can hold UTF-16 fragments) are written back unchanged.
function Read-SharedText([string]$Path) {
    $stream = Open-Shared $Path ([IO.FileMode]::Open) ([IO.FileAccess]::Read)
    try { return [IO.StreamReader]::new($stream, [Text.Encoding]::Latin1).ReadToEnd() } finally { $stream.Dispose() }
}

# Hide-Secret <key> <kind>: replaces the key with *** in every scanned file that holds it and returns the names of those
# files. A file that cannot be read or rewritten is deleted, because the logs are uploaded even when the run fails.
function Hide-Secret([string]$Secret, [string]$Kind) {
    $hidden = [Collections.Generic.List[string]]::new()
    foreach ($file in Get-ScanFile $Kind) {
        try {
            $text = Read-SharedText $file.FullName
            if (-not $text.Contains($Secret)) { continue }
            $stream = Open-Shared $file.FullName ([IO.FileMode]::Truncate) ([IO.FileAccess]::Write)
            try { $bytes = [Text.Encoding]::Latin1.GetBytes($text.Replace($Secret, '***')); $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
            $hidden.Add($file.FullName.Substring($Out.Length + 1))
        }
        catch {
            Write-Host "::warning::could not hide the key in $($file.Name), deleting it: $($_.Exception.Message)"
            Remove-Item -LiteralPath $file.FullName -Force -ErrorAction SilentlyContinue
        }
    }
    return $hidden
}

# Fails if the key is still in a scanned file, which means Hide-Secret could not find or rewrite it. A file that cannot be
# read fails the scan too.
function Assert-NoSecret([string]$Secret, [string]$Kind) {
    $left = @(Get-ScanFile $Kind | Where-Object { (Read-SharedText $_.FullName).Contains($Secret) })
    if ($left.Count -gt 0) { throw "the test key is still in $($left.Count) file(s) after it was hidden: $(($left | ForEach-Object { $_.Name }) -join ', ')" }
}

function Stop-Game([Diagnostics.Process]$Process) {
    # A close request finds no window on the runner, so the process is simply ended.
    try { $Process.Kill($true) } catch { Write-Host "kill failed: $($_.Exception.Message)" }
    $null = $Process.WaitForExit(30000)
    Stop-Leftovers
}

# Writes the plugin settings into the host copy. The URL is quoted: an ini value is cut at // otherwise, and the SDK then
# sends to "https:" plus the path.
function Set-GameSettings([string]$HostDir, [string]$Key) {
    $ini = Join-Path $HostDir 'Config' 'DefaultGame.ini'
    New-Item -ItemType Directory -Force -Path (Join-Path $HostDir 'Config') | Out-Null
    Set-Content -LiteralPath $ini -Encoding utf8NoBOM -Value @(
        '[/Script/ImmutableAudience.ImmutableAudienceSettings]',
        "PublishableKey=$Key",
        'DefaultConsent=Anonymous',
        'bTestMode=True',
        "BaseUrl=`"$GameBaseUrl`"")
    $written = @(Get-Content -LiteralPath $ini | Where-Object { $_ -match '^BaseUrl=' })
    if ($written.Count -ne 1 -or -not (Test-ProductionBaseUrl $written[0].Substring('BaseUrl='.Length).Trim('"'))) { throw 'the settings file does not point at the production API' }
}

# Start-Game <project> <name> <extra arguments>: the host as a game, with no window. Output goes to <name>.log and
# <name>-engine.log in the output folder.
function Start-Game([string]$Project, [string]$Name, [string]$Extra = '') {
    $process = Start-Process -FilePath $Editor -PassThru -NoNewWindow -RedirectStandardOutput (Join-Path $Out "$Name.log") `
        -RedirectStandardError (Join-Path $Out "$Name.err.log") -ArgumentList ("`"$Project`" -game -nullrhi -unattended -nosplash -NoSound -stdout " +
            "-FullStdOutLogOutput -forcelogflush -ABSLOG=`"$(Join-Path $Out "$Name-engine.log")`" $Extra")
    $null = $process.Handle  # without this the exit code can read as empty
    return $process
}

# Wait-GameLog <process> <log> <pattern> <seconds>: true once the pattern is in the log, false if the process ends or the
# time runs out first.
function Wait-GameLog([Diagnostics.Process]$Process, [string]$Log, [string]$Pattern, [int]$Seconds) {
    $deadline = [DateTime]::UtcNow.AddSeconds($Seconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Select-String -LiteralPath $Log -Pattern $Pattern -Quiet -ErrorAction SilentlyContinue) { return $true }
        if ($Process.HasExited) { return $false }
        Start-Sleep -Seconds 1
    }
    return $false
}

# Prints a game's output as a group, unless nothing was written.
function Write-GameOutput([string]$Name) {
    Write-Host "::group::$Name output"
    foreach ($file in (Join-Path $Out "$Name.log"), (Join-Path $Out "$Name.err.log")) {
        if ((Test-Path -LiteralPath $file) -and (Get-Item -LiteralPath $file).Length -gt 0) { Get-Content -LiteralPath $file | Out-Host }
    }
    Write-Host '::endgroup::'
}

# The host the zip mode built runs as a game, as a studio's player would start it, for UE_CI_GAME_SECONDS (40) after the
# engine finished starting. The settings are written into this fresh copy only, from the repository's publishable key
# (UE_CI_AUDIENCE_KEY, never printed or written anywhere else): Anonymous consent so session_start and game_launch are
# sent, bTestMode so they are flagged as test events, and the production API as BaseUrl. A -game launch has GIsEditor false, so
# nothing else marks its events as test traffic.
# A first launch with a throwaway key and LogHttp at Verbose reads the URL the SDK really sends to, and the real key is only
# written once that is the production API, so a BaseUrl the settings file cut short can never send the key elsewhere.
# -benchmark -seconds is not used: it is game time, the engine skips the waits and ends in about a second.
function Invoke-Game {
    Stop-Leftovers
    $kind = $env:UE_CI_HOST
    $name = (Get-ZipHost $kind).Name
    $key = "$($env:UE_CI_AUDIENCE_KEY)".Trim()
    if (-not $key) { throw 'UE_CI_AUDIENCE_KEY is empty: the repository secret AUDIENCE_PROD_PUBLISHABLE_KEY is not set, so the game run has no key' }
    if (-not (Test-PublishableKey $key)) { throw 'UE_CI_AUDIENCE_KEY is not shaped like a publishable key (pk_imapik-...), check the repository secret AUDIENCE_PROD_PUBLISHABLE_KEY' }
    # Child processes (the engine and the cache server it leaves running) must not inherit it.
    Remove-Item Env:UE_CI_AUDIENCE_KEY -ErrorAction SilentlyContinue
    if (-not (Test-ProductionBaseUrl $GameBaseUrl)) { throw "the game run may only talk to https://api.immutable.com, not $GameBaseUrl" }
    $hostDir = Join-Path $Out 'hosts' $kind
    $project = Join-Path $hostDir "$name.uproject"
    if (-not (Test-Path -LiteralPath $project)) { throw "no built host at ${hostDir}, run the zip mode first" }
    $header = [IO.File]::ReadAllText((Join-Path $hostDir 'Plugins' 'ImmutableAudience' 'Source' 'ImmutableAudience' 'Public' 'ImmutableAudienceSettings.h'))
    foreach ($setting in 'PublishableKey', 'DefaultConsent', 'BaseUrl', 'bTestMode') {
        if ($header -notmatch "\b$setting\b") { throw "the plugin has no $setting setting: the game run would not use the production API, so it will not start" }
    }
    $ini = Join-Path $hostDir 'Config' 'DefaultGame.ini'
    $store = Join-Path $hostDir 'Saved' 'imtbl_audience'
    $log = Join-Path $Out 'game.log'
    $problems = [Collections.Generic.List[string]]::new()
    $found = [Collections.Generic.List[string]]::new()
    $ran = 0
    try {
        # Can the runner reach the production API at all? A plain GET, no key.
        try {
            $timer = [Diagnostics.Stopwatch]::StartNew()
            $answer = Invoke-WebRequest -Uri $GameBaseUrl -Method Get -SkipHttpErrorCheck -TimeoutSec 20
            Write-Result "game: GET $GameBaseUrl answered $([int]$answer.StatusCode) in $($timer.ElapsedMilliseconds) ms"
        }
        catch { Write-Result "game: GET $GameBaseUrl failed: $($_.Exception.Message)" }
        # Probe: the first request the SDK makes, with a throwaway key.
        Set-GameSettings $hostDir 'ci-probe-not-a-real-key'
        $probe = Start-Game $project 'probe' '-LogCmds="LogHttp Verbose"'
        $probeLog = Join-Path $Out 'probe.log'
        if (Wait-GameLog $probe $probeLog "Verb='[A-Z]+' URL='[^']*/v1/audience/" 150) {
            $null = Wait-GameLog $probe $probeLog 'LogImmutableAudience: Warning' 15  # what the server made of the throwaway key
        }
        Stop-Game $probe
        foreach ($line in @(Get-Content -LiteralPath $probeLog -ErrorAction SilentlyContinue | Where-Object { $_ -match 'LogImmutableAudience: (Warning|Error)' } | Select-Object -First 2)) {
            Write-Result "game probe, throwaway key: $(($line -replace '^\[[^\]]*\]\[[^\]]*\]', '').Trim())"
        }
        $url = Get-RequestUrl @(Get-Content -LiteralPath (Join-Path $Out 'probe.log') -ErrorAction SilentlyContinue) '/v1/audience/'
        if (-not $url) { throw 'the probe launch made no request to the Audience API within 150 seconds, so the URL it sends to is unknown (see probe.log)' }
        if (-not $url.StartsWith("$GameBaseUrl/", [StringComparison]::Ordinal)) { throw "the SDK would send to $url, not to $GameBaseUrl, so the test key was not used (see probe.log)" }
        Write-Result "game: the SDK sends to $url"

        # The run itself, with the real key and no HTTP logging (it would print the key).
        Remove-Item -LiteralPath $store -Recurse -Force -ErrorAction SilentlyContinue
        if (Test-Path -LiteralPath $store) { throw "could not remove $store, so files from the probe launch would pass for this run" }
        Set-GameSettings $hostDir $key
        $process = Start-Game $project 'game'
        if ($process.HasExited -or -not (Wait-GameLog $process $log 'LogInit: Display: Game Engine Initialized' 180)) {
            $problems.Add("the game did not finish starting (exit code $(if ($process.HasExited) { $process.ExitCode } else { 'none, still running' }))")
            if (-not $process.HasExited) { Stop-Game $process }
        }
        else {
            $began = Get-Date
            if ($process.WaitForExit($GameSecs * 1000)) {
                $problems.Add("the game exited by itself with code $($process.ExitCode) before the $GameSecs second window ended")
            }
            else { Stop-Game $process }
            $ran = [int]((Get-Date) - $began).TotalSeconds
        }
    }
    finally {
        Stop-Leftovers
        Remove-Item -LiteralPath $ini -Force -ErrorAction SilentlyContinue
        # An error that skips the code below still leaves the logs to be uploaded.
        try { foreach ($place in @(Hide-Secret $key $kind)) { $found.Add($place) } } catch { Write-Warning "could not hide the test key: $($_.Exception.Message)" }
    }
    # The key is hidden before anything is printed or uploaded (the runner masks the secret in its own log, but not in
    # uploaded files). Where it was found is said, then a second scan checks nothing was missed.
    $hide = {
        foreach ($place in @($found) + @(Hide-Secret $key $kind)) { Write-Result "game: the test key was found in $place and replaced with ***" }
        $found.Clear()
        try { Assert-NoSecret $key $kind } catch { if ($problems -notcontains $_.Exception.Message) { $problems.Add($_.Exception.Message) } }
    }
    & $hide
    if (-not (Test-Path -LiteralPath $log)) { $problems.Add('game.log was deleted because the test key could not be hidden in it') }
    Write-GameOutput 'game'

    $lines = @(Get-Content -LiteralPath $log -ErrorAction SilentlyContinue)
    foreach ($problem in @(Get-GameProblem $lines)) { $problems.Add($problem) }
    $files = @(Get-ChildItem -LiteralPath $store -File -ErrorAction SilentlyContinue | ForEach-Object { $_.Name })
    $queued = @(Get-QueuedEventName (Join-Path $store 'queue'))
    foreach ($problem in @(Get-GameStoreProblem $files $queued)) { $problems.Add($problem) }

    Write-Result "game: $kind host ran as a game for $ran seconds after the engine finished starting, then was stopped"
    Write-Result "game: SDK files on disk: $($files -join ', '); events still queued: $(if ($queued.Count) { $queued -join ', ' } else { 'none' })"
    foreach ($line in @($lines | Where-Object { $_ -match 'LogImmutableAudience: (Warning|Error)' } | Select-Object -First 5)) {
        Write-Result "game SDK warning: $(($line -replace '^\[[^\]]*\]\[[^\]]*\]', '').Trim())"
    }
    foreach ($line in @($lines | Where-Object { $_ -match 'api\.immutable\.com' } | Select-Object -First 3)) {
        Write-Result "game log: $(($line -replace '^\[[^\]]*\]\[[^\]]*\]', '').Trim())"
    }
    & $hide
    if ($problems.Count -gt 0) { throw "the game run failed: $($problems -join '; ') (see game.log)" }
    Write-Result "game: the SDK made its ids, sent its first events to $GameBaseUrl and the server accepted them (nothing left in the queue, no SDK warning); no log or result file holds the test key"
}

# Samples/AudienceSample, the game that has a button for every Audience call. Compile only: Invoke-E2e runs it.
function Invoke-Sample {
    Stop-Leftovers
    Clear-Outputs $App
    # A copy of the plugin in the project's own Plugins folder, as the audience mode does.
    Copy-Item -LiteralPath (Join-Path $Repo 'Plugins') -Destination (Join-Path $App 'Plugins') -Recurse

    $editor = Build-Target $App 'AudienceSampleEditor' 'Development' 'sample-editor' 'AudienceSample'
    if (-not $editor) { throw 'the sample editor build failed (see sample-editor.log)' }
    if (-not (Test-Built $App 'AudienceSample')) { throw "the sample's editor build made no AudienceSample library" }
    Write-Result 'sample: AudienceSampleEditor built'

    # Shipping, as for the host project: the strictest configuration, with engine logging compiled out.
    $shipping = Build-Target $App 'AudienceSample' 'Shipping' 'sample-shipping' 'AudienceSample'
    if (-not $shipping) { throw 'the sample Shipping build failed (see sample-shipping.log)' }
    Write-Result 'sample: AudienceSample game target (Shipping) built'
}

# Get-E2eResult <log files>: reads the AUDIENCE_E2E lines the sample game prints. Steps are RESULT lines, one per step.
# Problems says what is wrong with the log: no summary line (a crash, a hang, or a run that never started), a summary that
# says fail, a step that failed, a summary that counts other steps than the log shows, or a step that must have run and
# passed (both flushes and the last shutdown) that did not. It is empty for a good log. The exit code is Get-E2eVerdict's.
function Get-E2eResult([string[]]$Path) {
    $steps = [Collections.Generic.List[string]]::new()
    $failed = [Collections.Generic.List[string]]::new()
    $passed = [Collections.Generic.HashSet[string]]::new()
    $summary = ''
    $counted = -1
    foreach ($file in $Path | Where-Object { Test-Path -LiteralPath $_ }) {
        foreach ($hit in Select-String -LiteralPath $file -Pattern 'AUDIENCE_E2E (step|summary)') {
            if ($hit.Line -match 'AUDIENCE_E2E step=(\S+) result=(pass|fail) detail=(.*)$') {
                $detail = $Matches[3].Trim()
                $outcome = if ($Matches[2] -eq 'fail') { 'FAIL' } else { 'pass' }
                $steps.Add("e2e: $($Matches[1]) $outcome$(if ($detail) { " ($detail)" })")
                if ($Matches[2] -eq 'fail') { $failed.Add($Matches[1]) } else { $null = $passed.Add($Matches[1]) }
            }
            elseif ($hit.Line -match 'AUDIENCE_E2E summary result=(pass|fail) steps=(\d+) failed=\d+') {
                $summary = $Matches[1]
                $counted = [int]$Matches[2]
            }
        }
    }
    $problems = [Collections.Generic.List[string]]::new()
    if (-not $summary) { $problems.Add('the log has no AUDIENCE_E2E summary line: the game crashed, hung or never ran the sequence') }
    elseif ($summary -ne 'pass') { $problems.Add('the summary says fail') }
    if ($failed.Count -gt 0) { $problems.Add("failed steps: $($failed -join ', ')") }
    if ($summary) {
        if ($counted -ne $steps.Count) { $problems.Add("the summary counts $counted steps but the log shows $($steps.Count)") }
        $missing = @('cpp.flush', 'bp.flush', 'bp.shutdown') | Where-Object { -not $passed.Contains($_) }
        if ($missing) { $problems.Add("steps that did not pass or did not run: $($missing -join ', ')") }
    }
    return [pscustomobject]@{ Steps = $steps.ToArray(); Problems = $problems.ToArray() }
}

# Get-E2eVerdict <exit code> <Get-E2eResult output>: every problem with the run, empty when it was good. 124 is the time
# limit (Invoke-Limited killed the game).
function Get-E2eVerdict([int]$ExitCode, $Found) {
    $problems = @($Found.Problems)
    if ($ExitCode -eq 124) { $problems += 'the game did not finish within the time limit and was killed' }
    elseif ($ExitCode -ne 0) { $problems += "the game exited with status $ExitCode" }
    return $problems
}

# Remove-KeyLeak <folder> <key>: deletes every file under the folder that contains the key and returns their names. The
# key is compared inside this process, never passed as an argument. Fails closed: a file that cannot be read counts as a
# leak, because it would be uploaded unchecked. Files are opened with every share flag because a helper the game started
# can still hold its redirected output open after the game is gone; if such a file cannot be deleted it is emptied.
function Remove-KeyLeak([string]$Folder, [string]$Key) {
    $Key = $Key.Trim()
    if (-not $Key) { return @() }
    $leaked = @()
    foreach ($file in Get-ChildItem -LiteralPath $Folder -Recurse -File -ErrorAction SilentlyContinue) {
        try {
            $stream = [IO.File]::Open($file.FullName, 'Open', 'Read', 'ReadWrite, Delete')
            try { $found = [IO.StreamReader]::new($stream).ReadToEnd().Contains($Key) }
            finally { $stream.Dispose() }
        }
        catch { $found = $true }
        if (-not $found) { continue }
        try { Remove-Item -LiteralPath $file.FullName -Force -ErrorAction Stop }
        catch { [IO.File]::Open($file.FullName, 'Truncate', 'Write', 'ReadWrite, Delete').Dispose() }
        $leaked += $file.Name
    }
    return $leaked
}

# Runs the game the sample mode built, as a -game launch with no window, against the production API with a publishable key
# from a test project, in test mode so its events are flagged as test events. The game makes every Audience call and ends
# with exit code 0 only if each step passed (see AudienceSampleE2E.h). It adds to the output folder of the sample run before
# it in the same job.
# AUDIENCE_TEST_PUBLISHABLE_KEY: the key. Only the environment carries it, so it is never on a command line or in a process
#   list. Empty means the run has no secret (a Dependabot pull request): it is skipped and the step passes, unless
#   AUDIENCE_E2E_REQUIRE_KEY is true, which the workflow sets for every event but pull_request, where a missing secret
#   must not look like a pass.
# AUDIENCE_TEST_BASE_URL: must be exactly the production API. It is checked before the game starts, so a typo or an empty
#   value can never send the key anywhere else.
# UE_CI_E2E_MINUTES: the time limit, 5 by default.
function Invoke-E2e {
    $key = "$env:AUDIENCE_TEST_PUBLISHABLE_KEY".Trim()
    if (-not $key) {
        if ($env:AUDIENCE_E2E_REQUIRE_KEY -eq 'true') { throw 'AUDIENCE_TEST_PUBLISHABLE_KEY is empty: the secret is missing or not shared with this run' }
        Write-Host "::notice::AUDIENCE_TEST_PUBLISHABLE_KEY is empty (a Dependabot pull request has no secrets), so the sample's end to end run was skipped"
        Write-Result 'e2e: skipped, no key'
        return
    }
    $baseUrl = 'https://api.immutable.com'
    if ($env:AUDIENCE_TEST_BASE_URL -cne $baseUrl) {
        throw "AUDIENCE_TEST_BASE_URL must be $baseUrl (the production API), not '$($env:AUDIENCE_TEST_BASE_URL)'"
    }
    if (-not (Test-Built $App 'AudienceSample')) { throw 'the sample is not built: run the sample mode first' }
    $minutes = if ($env:UE_CI_E2E_MINUTES) { $env:UE_CI_E2E_MINUTES } else { '5' }
    if ($minutes -notmatch '^[1-9][0-9]*$') { throw "UE_CI_E2E_MINUTES must be a whole number of minutes, at least 1, not '$minutes'" }
    $seconds = [int]$minutes * 60
    $project = Join-Path $App 'AudienceSample.uproject'
    Stop-Leftovers
    $leaked = @()
    try {
        Invoke-Limited $seconds 'e2e' $Editor ("`"$project`" -game -AudienceE2E -AudienceBaseUrl=$baseUrl -AudienceTestMode=true " +
            '-nullrhi -unattended -nosplash -NoSound -stdout -FullStdOutLogOutput')
        $exitCode = $script:LastExit
    }
    finally {
        Stop-Leftovers
        # Also when the run threw: the upload step still runs, so nothing may be left in the folder that holds the key.
        $leaked = @(Remove-KeyLeak $Out $key)
    }
    if ($leaked) { throw "the publishable key was found in $($leaked -join ', '): deleted before upload" }

    $found = Get-E2eResult (Join-Path $Out 'e2e.log'), (Join-Path $Out 'e2e.err.log')
    foreach ($line in $found.Steps) { Write-Result $line }
    $problems = @(Get-E2eVerdict $exitCode $found)
    if ($problems.Count -gt 0) {
        Write-Result "e2e: FAIL, $($problems -join '; ')"
        throw "e2e failed: $($problems -join '; ')"
    }
    Write-Result "e2e: $($found.Steps.Count) steps passed"
}

# Test-Built <folder> <module>: true when the engine produced that module's library under the folder.
function Test-Built([string]$Folder, [string]$Module) {
    return [bool](Get-ChildItem -LiteralPath $Folder -Recurse -Filter "UnrealEditor-$Module.dll" -ErrorAction SilentlyContinue | Select-Object -First 1)
}

# Prints what the job depends on and fails, naming each problem, when the machine is not ready.
function Invoke-Check {
    $summary = $env:GITHUB_STEP_SUMMARY
    function Show([string]$Name, [string]$Value) {
        Write-Host "${Name}: $Value"
        if ($summary) { Add-Content -LiteralPath $summary -Value "- ${Name}: $Value" }
    }
    function Add-Problem([string]$Message) {
        Write-Host "::error::$Message"
        if ($summary) { Add-Content -LiteralPath $summary -Value "- PROBLEM: $Message" }
        $script:Problems++
    }
    # Says what vswhere does see (an install still being modified shows complete=False), so "not found" can be acted on.
    function Show-VisualStudioInstalls([string]$Vswhere) {
        if (-not (Test-Path -LiteralPath $Vswhere)) { Show 'vswhere' "missing at $Vswhere"; return }
        try {
            $all = @(& $Vswhere -all -products '*' -format json | ConvertFrom-Json)
            if ($all.Count -eq 0) { Show 'Installed' 'vswhere lists no Visual Studio at all' }
            foreach ($item in $all | Select-Object displayName, installationVersion, isComplete) {
                Show 'Installed' "$($item.displayName) $($item.installationVersion) complete=$($item.isComplete)"
            }
        }
        catch { Write-Host "could not list the installs: $($_.Exception.Message)" }
    }
    if ($summary) { Add-Content -LiteralPath $summary -Value "### Runner check (Windows, engine $($env:UE_CI_VERSION ? $env:UE_CI_VERSION : 'unspecified'))" }

    Show 'Engine root' $EngineRoot
    $file = [IO.Path]::Combine($EngineRoot, 'Engine', 'Build', 'Build.version')
    if (-not (Test-Path -LiteralPath $file)) {
        Add-Problem "no Engine\Build\Build.version under $EngineRoot : is the engine root variable right and the engine installed?"
    }
    else {
        try {
            $v = Get-Content -LiteralPath $file -Raw | ConvertFrom-Json
            $version = "$($v.MajorVersion).$($v.MinorVersion).$($v.PatchVersion)"
            Show 'Engine Build.version' "$version (branch $($v.BranchName), changelist $($v.Changelist))"
            if ($env:UE_CI_VERSION -and "$($v.MajorVersion).$($v.MinorVersion)" -ne $env:UE_CI_VERSION) {
                Add-Problem "this cell is for engine $($env:UE_CI_VERSION) but $EngineRoot holds $($v.MajorVersion).$($v.MinorVersion)"
            }
            if ($env:UE_CI_PIN -and $version -ne $env:UE_CI_PIN -and -not $version.StartsWith("$($env:UE_CI_PIN).")) {
                Add-Problem "the engine is $version but the pinned version is $($env:UE_CI_PIN) (did the Epic Launcher update it?)"
            }
        }
        catch { Add-Problem "Build.version could not be read: $($_.Exception.Message)" }
    }
    if (-not (Test-Path -LiteralPath $Build)) { Add-Problem "build script missing: $Build" }
    if (-not (Test-Path -LiteralPath $Editor)) { Add-Problem "editor binary missing: $Editor" }
    Show 'Editor binary' $Editor

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio' 'Installer' 'vswhere.exe'
    $vs = if (Test-Path -LiteralPath $vswhere) {
        & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json | ConvertFrom-Json | Select-Object -First 1
    }
    if ($vs) {
        Show 'Visual Studio' "$($vs.displayName) $($vs.installationVersion)"
        $toolsets = Join-Path $vs.installationPath 'VC' 'Tools' 'MSVC'
        $toolsetNames = @(Get-DirectoryName $toolsets)
        if ($toolsetNames) { Show 'MSVC toolsets' ($toolsetNames -join ', ') }
        else { Add-Problem "no MSVC toolset folder under $toolsets, the C++ tools install looks damaged" }
    }
    else {
        Add-Problem 'no Visual Studio with the C++ x64 tools was found (vswhere)'
        Show-VisualStudioInstalls $vswhere
    }

    # The engine's build rules stop with "Could not find NetFxSDK install dir" without it, a few seconds into the build.
    $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits' 'NETFXSDK'
    $netfx = @(Get-DirectoryName $kits)
    $netfxKey = Test-Path -LiteralPath 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Microsoft SDKs\NETFXSDK'
    if ($netfx -or $netfxKey) { Show '.NET Framework SDK' $(if ($netfx) { $netfx -join ', ' } else { 'registry key only, no Windows Kits folder' }) }
    else { Add-Problem 'no .NET Framework SDK (4.6 or newer) was found: add the ".NET Framework 4.8 SDK" component to Visual Studio, or the engine build stops at once' }

    # Facts only: a failure to read one must not fail the job.
    try {
        $longPaths = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem' -Name LongPathsEnabled -ErrorAction SilentlyContinue
        Show 'Windows long paths' $(if ($longPaths -and $longPaths.LongPathsEnabled -eq 1) { 'enabled' } else { 'not enabled' })
        Show 'PowerShell' $PSVersionTable.PSVersion.ToString()
    }
    catch { Write-Host "could not read some machine facts: $($_.Exception.Message)" }

    $free = [math]::Floor([IO.DriveInfo]::new((Split-Path -Path $Repo -Qualifier)).AvailableFreeSpace / 1GB)
    Show 'Free disk' "$free GB (needs $MinFreeGb)"
    if ($free -lt $MinFreeGb) { Add-Problem "only $free GB free, at least $MinFreeGb needed" }
    if ($script:Problems -gt 0) { throw "the runner is not ready ($($script:Problems) problem(s) above)" }
}

# Dot-sourcing this file (. ./unreal-ci.ps1 ...) loads the functions without running anything.
if ($MyInvocation.InvocationName -ne '.') {
    $code = 0
    try {
        if ($Mode -in 'check', 'cleanup', 'sample', 'game', 'e2e') {
            New-Item -ItemType Directory -Force -Path $Out | Out-Null
        }
        else {
            Remove-Item -LiteralPath $Out -Recurse -Force -ErrorAction SilentlyContinue
            New-Item -ItemType Directory -Force -Path $Out | Out-Null
        }
        switch ($Mode) {
            'check' { Invoke-Check }
            'audience' { Invoke-Audience }
            'sample' { Invoke-Sample }
            'zip' { Invoke-ZipTest }
            'game' { Invoke-Game }
            'cleanup' {
                Stop-Leftovers
                # A cancelled game run never reached its own cleanup, and that ini holds the test key.
                Remove-Item -Path (Join-Path $Out 'hosts' '*' 'Config' 'DefaultGame.ini') -Force -ErrorAction SilentlyContinue
            }
            'e2e' { Invoke-E2e }
        }
    }
    catch {
        Write-Host "::error::$($_.Exception.Message)"
        $code = 1
    }
    finally {
        if ($Mode -in 'audience', 'sample', 'zip', 'game') { Stop-Leftovers }
    }
    exit $code
}
