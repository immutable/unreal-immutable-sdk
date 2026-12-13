#Requires -Version 7.0
# Compiles ImmutableAudience against a real engine on Windows. unreal-ci.sh does the same on Linux and Mac. This is a
# separate script because every Windows step Unity runs on the same self-hosted machine is PowerShell, so bash there
# (Git Bash, and not the WSL one) is not guaranteed.
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode check      prints the engine, Visual Studio and disk facts, fails if the machine is not ready
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode audience   builds the sample's editor and Shipping targets, runs the in-engine tests
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode sample     compiles Samples/AudienceSample's editor and Shipping targets, and adds
#                                                        to the output of the audience run before it
#   unreal-ci.ps1 -EngineRoot <UE_ROOT> -Mode cleanup    stops engine processes left in this checkout
# Environment: UE_CI_OUT (output folder), UE_CI_VERSION (engine version this cell must have, for check), UE_CI_PIN
# (exact engine version, for check), UE_CI_MIN_FREE_GB, UE_CI_BUILD_MINUTES and UE_CI_TEST_MINUTES (time limits).
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingWriteHost', '', Justification = 'Output goes to the Actions log, where Write-Host is what shows annotations and groups')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSUseSingularNouns', '', Justification = 'Internal helper names')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSUseShouldProcessForStateChangingFunctions', '', Justification = 'A CI script, never run by hand')]
[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingPositionalParameters', '', Justification = 'Join-Path with several segments')]
param(
    [Parameter(Mandatory)] [string]$EngineRoot,
    [Parameter(Mandatory)] [ValidateSet('check', 'audience', 'sample', 'cleanup')] [string]$Mode
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$Repo = (Resolve-Path (Join-Path $PSScriptRoot '..' '..')).Path
$Out = if ($env:UE_CI_OUT) { $env:UE_CI_OUT } else { Join-Path $Repo 'ue-ci-out' }
$Sample = Join-Path $Repo 'Samples' 'ImmutableSample'
$App = Join-Path $Repo 'Samples' 'AudienceSample'
$Build = [IO.Path]::Combine($EngineRoot, 'Engine', 'Build', 'BatchFiles', 'Build.bat')
$Editor = [IO.Path]::Combine($EngineRoot, 'Engine', 'Binaries', 'Win64', 'UnrealEditor-Cmd.exe')

# 7 on every platform plus the Windows-only locked-file test. Fewer means the plugin did not load, a test file dropped
# out of the build, or the filter matched nothing.
$MinTests = 8
$BuildSecs = [int]($env:UE_CI_BUILD_MINUTES ? $env:UE_CI_BUILD_MINUTES : 30) * 60
$TestSecs = [int]($env:UE_CI_TEST_MINUTES ? $env:UE_CI_TEST_MINUTES : 15) * 60
$MinFreeGb = [int]($env:UE_CI_MIN_FREE_GB ? $env:UE_CI_MIN_FREE_GB : 10)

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
function Invoke-Tests([string]$ProjectDir) {
    $project = Join-Path $ProjectDir 'ImmutableSample.uproject'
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

# Samples/AudienceSample, the game that has a button for every Audience call. Compile only: nothing runs it here.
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
        if ($Mode -in 'check', 'cleanup', 'sample') {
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
            'cleanup' { Stop-Leftovers }
        }
    }
    catch {
        Write-Host "::error::$($_.Exception.Message)"
        $code = 1
    }
    finally {
        if ($Mode -in 'audience', 'sample') { Stop-Leftovers }
    }
    exit $code
}
