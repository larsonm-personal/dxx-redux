#!/usr/bin/env pwsh

[CmdletBinding()]
param(
    [ValidateSet('Headless', 'Headed', 'Desktop')][string]$Mode = 'Headless',
    [string[]]$MissionJson,
    [switch]$ExactMissionJson,
    # Validated, isolated stage supplied by the exact-owner corpus adapter
    [string]$PreparedMissionStage,
    [string]$MissionMetadataRoot,
    [int[]]$Level,
    [int[]]$MissionTargetIndex,
    [string[]]$LevelFileFilter,
    [ValidateRange(0.000001, 1.0)][double]$SampleFraction = 1.0,
    [ValidateRange(0, [int]::MaxValue)][int]$SampleSeed = 0,
    [string]$SampleStatePath,
    [ValidateRange(1, 20)][int]$Repeat = 1,
    [ValidateRange(100, 200)][int]$TestSpeedPercent = 160,
    # Wall-clock watchdog includes CPU contention across parallel workers
    [ValidateRange(10, 7200)][int]$LevelTimeoutSeconds = 360,
    [ValidateRange(0, 128)][int]$MaxParallel = 0,
    [string]$HogDir,
    [string]$D1InD2HogDir,
    [string]$OutputRoot,
    [switch]$NoBuild,
    [switch]$WriteRegression,
    [switch]$RoutingDevelopmentSet,
    [switch]$DryRun,
    [string]$DryRunJsonOut,
    [string]$HeadlessExecutable,
    [string]$DesktopExecutable,
    # Explicit single-level authored exit, without changing canonical regressions
    [ValidateRange(-1, 32766)][int]$ExitTrigger = -1,
    [switch]$LeaveHeadedRunning
)

Set-StrictMode -Version 3.0
$ErrorActionPreference = 'Stop'
if ($ExitTrigger -ge 0 -and ($Mode -ne 'Desktop' -or $WriteRegression)) {
    throw 'ExitTrigger requires Desktop mode without WriteRegression'
}
if ($TestSpeedPercent -ne 160 -and ($WriteRegression -or $Mode -eq 'Headed')) {
    throw 'Noncanonical test speed requires native Headless/Desktop mode without WriteRegression'
}
$scriptDir = Split-Path -Parent $PSCommandPath
$androidRoot = Split-Path -Parent $scriptDir
$repoRoot = Split-Path -Parent $androidRoot
$androidPackage = if ($env:DXX_TEST_PACKAGE) {
    $env:DXX_TEST_PACKAGE
} elseif ($env:ANDROID_SERIAL -and $env:ANDROID_SERIAL -notmatch '^emulator-\d+$') {
    'com.dxxredux.app.nsdtest'
} else {
    'com.dxxredux.app'
}
. (Join-Path $PSScriptRoot 'powershell_compat.ps1')
. (Join-Path $scriptDir 'test_host_platform.ps1')
. (Join-Path $scriptDir 'standard_game_data.ps1')
$missionRoot = if ($MissionMetadataRoot) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($MissionMetadataRoot)
} else {
    Join-Path $repoRoot 'game_data\mission_files'
}
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$runRoot = if ($OutputRoot) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputRoot)
} else {
    Join-Path $androidRoot "temp\guidebot_simulation_regression\$stamp"
}
$rawRoot = Join-Path $runRoot 'raw'
$stageRoot = Join-Path $runRoot 'stages'
$logRoot = Join-Path $runRoot 'logs'
$resultRoot = Join-Path $runRoot 'results'
$exe = if ($HeadlessExecutable) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($HeadlessExecutable)
} else {
    Join-RegressionPath $repoRoot 'buildd2' 'main' (Get-RegressionHostExecutableNames -BaseName 'dxx-redux-d2-headless-route')[0]
}
$desktopExe = if ($DesktopExecutable) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DesktopExecutable)
} else {
    Join-RegressionPath $repoRoot 'buildd2' 'main' (Get-RegressionHostExecutableNames -BaseName 'd2x-redux')[0]
}
$batchStart = [DateTime]::UtcNow
. (Join-Path $scriptDir 'guidebot_simulation_regression.ps1')
. (Join-Path $scriptDir 'mission_archive_variants.ps1')
. (Join-Path $PSScriptRoot 'mission_rar_archive.ps1')
. (Join-Path $scriptDir 'runtime_targeted_sampling.ps1')
. (Join-Path $scriptDir 'cd_level_metadata_sources.ps1')
. (Join-Path $scriptDir 'headless_process_pool.ps1')
Initialize-RegressionProcessLifetime
. (Join-Path $scriptDir 'routing_development_missions.ps1')

if ($RoutingDevelopmentSet) {
    $MissionJson = @(Get-RoutingDevelopmentMissions | ForEach-Object Json)
}

function Write-GuidebotStatus {
    param([string]$Message, [string]$Color = 'Cyan')
    Write-Host "[$([DateTime]::Now.ToString('HH:mm:ss'))] $Message" -ForegroundColor $Color
}

function Get-GuidebotMissionFiles {
    $files = @(Get-ChildItem -LiteralPath $missionRoot -Recurse -File -Filter '*.json' |
            Where-Object {
                $_.Name -notlike '*.simulation.json' -and
                $_.Name -notlike '*.tracklist.json' -and
                $_.Name -notin @('cd_level_metadata_sources.json', 'summary.json')
            } | Sort-Object FullName)
    if ($MissionJson) {
        $files = @($files | Where-Object {
                $relative = $_.FullName.Substring($missionRoot.Length).TrimStart('\', '/').Replace('\', '/')
                if ($RoutingDevelopmentSet -or $ExactMissionJson) { return $relative -cin $MissionJson }
                foreach ($pattern in $MissionJson) {
                    if ($_.Name -like $pattern -or $_.BaseName -like $pattern -or $relative -like $pattern) { return $true }
                }
                return $false
            })
        if ($files.Count -eq 0) { throw "No mission JSON matched: $($MissionJson -join ', ')" }
    }
    return @($files | Where-Object {
            try {
                $entries = @(Get-GuidebotMissionEntries -Path $_.FullName)
                return @($entries | Where-Object {
                        [string](Get-GuidebotPropertyValue $_ 'game' '') -in @('d1', 'd2')
                    }).Count -gt 0
            } catch {
                return $false
            }
        })
}

function Get-GuidebotWorkItems {
    param([Parameter(Mandatory)][IO.FileInfo[]]$Files)

    $items = foreach ($file in $Files) {
        $relative = $file.FullName.Substring($missionRoot.Length).TrimStart('\', '/').Replace('\', '/')
        foreach ($mission in @(Get-GuidebotMissionEntries -Path $file.FullName)) {
            $game = [string](Get-GuidebotPropertyValue $mission 'game' '')
            if ($game -notin @('d1', 'd2')) { continue }
            $selectedTargetIndex = [int](Get-GuidebotPropertyValue $mission 'target_index' 0)
            if ($null -ne $MissionTargetIndex -and $MissionTargetIndex.Count -gt 0 -and $selectedTargetIndex -notin $MissionTargetIndex) { continue }
            $targetIndex = $selectedTargetIndex
            foreach ($levelRecord in @(Get-GuidebotPropertyValue $mission 'levels' @())) {
                $levelNumber = [int](Get-GuidebotPropertyValue $levelRecord 'level_num' 0)
                if ($null -ne $Level -and $Level.Count -gt 0 -and $levelNumber -notin $Level) { continue }
                if ($LevelFileFilter -and [string](Get-GuidebotPropertyValue $levelRecord 'level_file' '') -notin $LevelFileFilter) { continue }
                $levelFile = [string](Get-GuidebotPropertyValue $levelRecord 'level_file' '')
                $identity = "$relative|$targetIndex|$levelNumber|$levelFile"
                $reason = Get-GuidebotExclusionReason $routeExclusions $relative $mission $levelRecord
                if ($reason -and $ExitTrigger -lt 0) {
                    $excludedItems.Add([pscustomobject]@{ identity = $identity; reason = $reason })
                    continue
                }
                [pscustomobject]@{
                    Name = $identity
                    Identity = $identity
                    MetadataFile = $file
                    RelativeMetadata = $relative
                    Mission = $mission
                    Game = $game
                    D1InD2 = $game -eq 'd1'
                    Level = $levelRecord
                    LevelNumber = $levelNumber
                    EngineLevelNumber = if ($levelNumber -eq 0) { 1 } else { $levelNumber }
                    SimulationTimeLimitSeconds = Get-GuidebotSimulationTimeLimitSeconds -Level $levelRecord
                    RouteHash = Get-GuidebotRouteInputHash -Mission $mission -Level $levelRecord
                }
            }
        }
    }
    return @($items)
}

function Get-GuidebotSevenZip {
    $candidate = @(& (Join-Path $androidRoot 'get_deps\helpers\get_7zip.ps1') |
            Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } |
            Select-Object -Last 1)
    if ($candidate.Count -eq 0) { throw 'Verified 7za.exe was not found' }
    return $candidate[0]
}

function Expand-GuidebotMissionArchive {
    param(
        [Parameter(Mandatory)][IO.FileInfo]$Archive,
        [Parameter(Mandatory)][string]$Destination
    )

    New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    if ($Archive.Extension -eq '.rar') {
        Invoke-MissionRarArchive -ArchivePath $Archive.FullName -Destination $Destination
        return
    }
    if ($Archive.Extension.Equals('.7z', [StringComparison]::OrdinalIgnoreCase)) {
        $output = & (Get-GuidebotSevenZip) x -y "-o$Destination" -- $Archive.FullName 2>&1
        if ($LASTEXITCODE -ne 0) { throw "7z extraction failed for $($Archive.Name): $($output -join ' ')" }
        return
    }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    Expand-MissionZipContent -ArchivePath $Archive.FullName -Destination $Destination
}

function Copy-GuidebotFlatStage {
    param(
        [Parameter(Mandatory)][string]$Source,
        [Parameter(Mandatory)][string]$Destination
    )

    New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    $used = @{}
    foreach ($file in @(Get-ChildItem -LiteralPath $Source -Recurse -File | Sort-Object FullName)) {
        $key = $file.Name.ToLowerInvariant()
        if ($used.ContainsKey($key)) { continue }
        $used[$key] = $true
        $target = Join-Path $Destination $file.Name
        if ($file.Extension.ToLowerInvariant() -in @('.msn', '.mn2')) {
            # Match host metadata staging for DOS end-of-file markers
            $text = [IO.File]::ReadAllText($file.FullName).Replace(([char]0x1a).ToString(), '')
            [IO.File]::WriteAllText($target, $text, [Text.UTF8Encoding]::new($false))
        } else {
            Copy-Item -LiteralPath $file.FullName -Destination $target -Force
        }
    }
}

function Initialize-GuidebotMissionStage {
    param([Parameter(Mandatory)][IO.FileInfo]$MetadataFile)

    if ($PreparedMissionStage) {
        return [pscustomobject]@{ ExtraDir = $PreparedMissionStage; Source = 'prepared-exact-owner' }
    }
    if ($MetadataFile.Name -in @('Counterstrike.json', 'FirstStrike.json')) {
        return [pscustomobject]@{ ExtraDir = ''; Source = 'builtin' }
    }
    $archive = @(
        foreach ($extension in @('.zip', '.7z', '.rar')) {
            $candidate = Join-Path $MetadataFile.DirectoryName ($MetadataFile.BaseName + $extension)
            if (Test-Path -LiteralPath $candidate -PathType Leaf) { Get-Item -LiteralPath $candidate }
        }
    ) | Select-Object -First 1
    $relativeMetadata = $MetadataFile.FullName.Substring($missionRoot.Length).TrimStart('\', '/').Replace('\', '/')
    $safeName = [regex]::Replace($MetadataFile.BaseName, '[^A-Za-z0-9_.-]+', '_') + '_' +
    (Get-GuidebotSha256 -Text $relativeMetadata).Substring(0, 10)
    $stage = Join-Path $stageRoot $safeName
    if ($archive) {
        $raw = Join-Path $rawRoot $safeName
        Expand-GuidebotMissionArchive -Archive $archive -Destination $raw
        Copy-GuidebotFlatStage -Source $raw -Destination (Join-Path $stage 'missions')
        return [pscustomobject]@{ ExtraDir = $stage; Source = $archive.FullName }
    }
    $manifestPath = Join-Path $missionRoot 'cd_level_metadata_sources.jsonc'
    if (Test-Path -LiteralPath $manifestPath -PathType Leaf) {
        $cdSource = @(Resolve-CdLevelMetadataSources -RepoRoot $repoRoot -ManifestPath $manifestPath -OutputDir $missionRoot |
                Where-Object { $_.OutputPath -eq $MetadataFile.FullName } | Select-Object -First 1)
        if ($cdSource.Count -gt 0) {
            Copy-GuidebotFlatStage -Source $cdSource[0].SourceDir -Destination (Join-Path $stage 'missions')
            # Base-named CD HOGs must also be visible to the engine's root lookup
            # Metadata staging exposes both layouts, including Destination Saturn's descent.hog
            foreach ($hog in Get-ChildItem -LiteralPath (Join-Path $stage 'missions') -File -Filter '*.hog') {
                Copy-Item -LiteralPath $hog.FullName -Destination (Join-Path $stage $hog.Name) -Force
            }
            return [pscustomobject]@{ ExtraDir = $stage; Source = $cdSource[0].SourceDir }
        }
    }
    throw "Could not resolve mission assets for $($MetadataFile.FullName)"
}

function New-GuidebotNotRunResult {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][object]$LevelRecord,
        [ValidateSet('not_run', 'stale')][string]$Status = 'not_run'
    )

    return [pscustomobject][ordered]@{
        level_num = [int](Get-GuidebotPropertyValue $LevelRecord 'level_num' 0)
        level_file = [string](Get-GuidebotPropertyValue $LevelRecord 'level_file' '')
        route_input_sha256 = Get-GuidebotRouteInputHash -Mission $Mission -Level $LevelRecord
        status = $Status
    }
}

function Test-GuidebotLevelAssetUnavailable {
    param([Parameter(Mandatory)][object]$LevelRecord)

    $problem = [string](Get-GuidebotPropertyValue $LevelRecord 'route_problem' '')
    if (-not $problem) { $problem = [string](Get-GuidebotPropertyValue $LevelRecord 'problems' '') }
    return $problem -match '(?i)level file is missing|unsupported level version [0-9]+|invalid level header'
}

function New-GuidebotUnsupportedResult {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][object]$LevelRecord
    )

    $problem = [string](Get-GuidebotPropertyValue $LevelRecord 'route_problem' '')
    if (-not $problem) { $problem = [string](Get-GuidebotPropertyValue $LevelRecord 'problems' 'level is unavailable') }
    return [pscustomobject][ordered]@{
        level_num = [int](Get-GuidebotPropertyValue $LevelRecord 'level_num' 0)
        level_file = [string](Get-GuidebotPropertyValue $LevelRecord 'level_file' '')
        route_input_sha256 = Get-GuidebotRouteInputHash -Mission $Mission -Level $LevelRecord
        status = 'unsupported'
        problem = $problem
    }
}

function New-GuidebotInfrastructureErrorResult {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][object]$LevelRecord,
        [Parameter(Mandatory)][string]$Problem
    )

    # Detailed exception text belongs in the per-run summary, not regression JSON
    $failure = [ordered]@{ problem = 'Simulation setup or execution failed' }
    if ($Problem -match '^(?:Route engine|Desktop route) infrastructure failure .*?, exit (-?\d+), log=') {
        $failure.problem = 'Route engine infrastructure failure'
        $failure.exit_code = [int]$Matches[1]
    } elseif ($Problem -match '^(?:Route engine|Desktop route) process timeout after (\d+) seconds') {
        $failure.problem = 'Route engine process timeout'
        $failure.timeout_seconds = [int]$Matches[1]
    } elseif ($Problem -match '^Route engine could not start') {
        $failure.problem = 'Route engine could not start'
    } elseif ($Problem -match '^Route engine result could not be read') {
        $failure.problem = 'Route engine result could not be read'
    }
    $record = [ordered]@{
        level_num = [int](Get-GuidebotPropertyValue $LevelRecord 'level_num' 0)
        level_file = [string](Get-GuidebotPropertyValue $LevelRecord 'level_file' '')
        route_input_sha256 = Get-GuidebotRouteInputHash -Mission $Mission -Level $LevelRecord
        status = 'infrastructure_error'
    }
    foreach ($key in $failure.Keys) { $record[$key] = $failure[$key] }
    return [pscustomobject]$record
}

function Test-GuidebotExpectedProcessTimeout {
    param([string]$Identity, [string[]]$Problems)

    # Uneasy4's large route-planning workload may exceed the process watchdog
    # Accept only that known headless timeout; crashes and setup errors still fail
    if ($Identity -ne 'Uneasy4.json|0|0|Uneasy4.rl2' -or $Problems.Count -eq 0) { return $false }
    foreach ($problem in $Problems) {
        if ($problem -notmatch '^Route engine process timeout after \d+ seconds for ') { return $false }
    }
    return $true
}

function Invoke-GuidebotDesktopLevel {
    param(
        [Parameter(Mandatory)][object]$WorkItem,
        [Parameter(Mandatory)][object]$Stage
    )

    $missionName = [IO.Path]::GetFileNameWithoutExtension(
        [string](Get-GuidebotPropertyValue $WorkItem.Mission 'mission_filename' 'd2')
    )
    $safeIdentity = [regex]::Replace($WorkItem.Identity, '[^A-Za-z0-9_.-]+', '_')
    $output = Join-Path $resultRoot "${safeIdentity}_desktop.json"
    $log = Join-Path $logRoot "${safeIdentity}_desktop.log"
    $errorLog = "$log.stderr"
    $sandbox = Join-Path $runRoot 'desktop_sandbox'
    New-Item -ItemType Directory -Path $sandbox -Force | Out-Null
    $workItemHogDir = if ($WorkItem.D1InD2) { $resolvedD1InD2HogDir } else { $resolvedHogDir }
    $arguments = @(
        '-window', '-nomovies', '-nosound', '-nomusic',
        '-hogdir', $workItemHogDir,
        '-route-confirm-user-dir', $sandbox,
        '-mission', $missionName,
        '-level', [string]$WorkItem.EngineLevelNumber,
        '-route-confirm-timeout-seconds', [string]$WorkItem.SimulationTimeLimitSeconds,
        '-route-confirm-speed-percent', [string]$TestSpeedPercent,
        '-route-confirm-json-out', $output
    )
    if ($Stage.ExtraDir) { $arguments += @('-extra-dir', $Stage.ExtraDir) }
    if ($ExitTrigger -ge 0) { $arguments += @('-route-confirm-exit-trigger', [string]$ExitTrigger, '-route-confirm-capture') }
    $processArguments = @($arguments | ForEach-Object {
            $argument = [string]$_
            if ($argument -match '[\s"]') { '"' + $argument.Replace('"', '\"') + '"' } else { $argument }
        }) -join ' '
    $process = Start-Process -FilePath $desktopExe -ArgumentList $processArguments -PassThru `
        -WorkingDirectory $sandbox -RedirectStandardOutput $log -RedirectStandardError $errorLog
    $processTimeoutSeconds = [Math]::Max(
        $LevelTimeoutSeconds,
        $WorkItem.SimulationTimeLimitSeconds + 60
    )
    if (-not $process.WaitForExit($processTimeoutSeconds * 1000)) {
        $process.Kill($true)
        $process.WaitForExit()
        throw "Desktop route process timeout after $processTimeoutSeconds seconds for $($WorkItem.Identity), log=$log"
    }
    $exitCode = $process.ExitCode
    if (Test-Path -LiteralPath $errorLog -PathType Leaf) {
        Add-Content -LiteralPath $log -Value (Get-Content -LiteralPath $errorLog -Raw)
    }
    if ($exitCode -ne 0 -or -not (Test-Path -LiteralPath $output -PathType Leaf)) {
        throw "Desktop route infrastructure failure for $($WorkItem.Identity), exit $exitCode, log=$log"
    }
    $engineResult = Get-Content -LiteralPath $output -Raw | ConvertFrom-Json
    if ($ExitTrigger -ge 0) { return $engineResult }
    return ConvertTo-GuidebotLevelSimulationResult -Mission $WorkItem.Mission -Level $WorkItem.Level `
        -EngineResult $engineResult
}

function Get-GuidebotAdb {
    if (-not $env:ANDROID_SERIAL) { $env:ANDROID_SERIAL = 'emulator-5554' }
    return Resolve-RegressionAndroidSdkTool -DepBase (Get-RegressionDependencyBase -RepoRoot $repoRoot) `
        -Subdir 'platform-tools' -ToolName 'adb' -EnvironmentVariable 'ADB'
}

function Push-GuidebotMissionArchive {
    param([Parameter(Mandatory)][string]$ArchivePath)

    $adb = Get-GuidebotAdb
    $deviceName = [IO.Path]::GetFileName($ArchivePath)
    & $adb push $ArchivePath "/data/local/tmp/$deviceName" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Could not push headed mission archive $ArchivePath" }
    & $adb shell run-as $androidPackage mkdir -p files/mission_zip_batch_cache | Out-Null
    & $adb shell run-as $androidPackage cp "/data/local/tmp/$deviceName" "files/mission_zip_batch_cache/$deviceName" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Could not stage headed mission archive $deviceName" }
    & $adb shell rm -f "/data/local/tmp/$deviceName" | Out-Null
    return $deviceName
}

function New-GuidebotHeadedArchive {
    param(
        [Parameter(Mandatory)][object]$Stage,
        [Parameter(Mandatory)][object]$WorkItem
    )

    if ($Stage.Source -eq 'builtin') { return '' }
    if (Test-Path -LiteralPath $Stage.Source -PathType Leaf) { return $Stage.Source }
    $safeIdentity = [regex]::Replace($WorkItem.Identity, '[^A-Za-z0-9_.-]+', '_')
    $archive = Join-Path $runRoot "$safeIdentity.headed.zip"
    Compress-Archive -Path (Join-Path $Stage.ExtraDir '*') -DestinationPath $archive -Force
    return $archive
}

function New-GuidebotHeadedScript {
    param(
        [Parameter(Mandatory)][object]$WorkItem,
        [string]$DeviceArchiveName,
        [Parameter(Mandatory)][string]$Path
    )

    $missionName = [string](Get-GuidebotPropertyValue $WorkItem.Mission 'mission_name' '')
    if (-not $missionName) {
        $missionName = [IO.Path]::GetFileNameWithoutExtension(
            [string](Get-GuidebotPropertyValue $WorkItem.Mission 'mission_filename' 'd2')
        )
    }
    $steps = [Collections.Generic.List[object]]::new()
    $dependencies = [Collections.Generic.List[object]]::new()
    $dependencies.Add([ordered]@{ file = 'descent2.hog'; sha256 = 'f1abf516512739c97b43e2e93611a2398fc9f8bc7a014095ebc2b6b2fd21b703' })
    $dependencies.Add([ordered]@{ file = 'descent2.ham'; sha256 = '5233242206c677d65db7f075dd61f2b0a1b7bbe8cd65f56d769efaee1cc38b4d' })
    $dependencies.Add([ordered]@{ file = 'groupa.pig'; sha256 = 'facdde6cf8a2cab99ea39ba06931872a1fe5636fe211e61fb58c57d706bf627b' })
    $dependencies.Add([ordered]@{ file = 'descent2.s22'; sha256 = '4f10632dd4efcbffe532c35b6763edd22817135442bbcc4171381706f3893728' })
    if ($WorkItem.D1InD2) {
        $dependencies.Add([ordered]@{ file = 'descent.hog'; sha256 = '83d76ff0c46bb2e7348a49bdd287ad764abeda0d851bfb16b42c1ede93b21052' })
        $dependencies.Add([ordered]@{ file = 'descent.pig'; sha256 = '093f9cc029200e9d71d5e14f2f06e5e876a658dd64dc664d6911c5d24d7b64fe' })
    }
    $steps.Add([ordered]@{ _info = [ordered]@{
                games = @('d2')
                _deps = @($dependencies)
            }
        })
    $steps.Add([ordered]@{ action = 'enter_launcher' })
    $steps.Add([ordered]@{ action = 'reset_state' })
    $steps.Add([ordered]@{ action = 'clear_mods' })
    $steps.Add([ordered]@{ action = 'setup_command'; command = 'clear_save_files'; post_delay_ms = 250 })
    if ($DeviceArchiveName) {
        $steps.Add([ordered]@{
                action = 'import_mission_zip'
                file = $DeviceArchiveName
                label = 'guidebot_manual'
                display_name = $DeviceArchiveName
            })
        $steps.Add([ordered]@{ action = 'tap_button'; text = 'Launch Descent 2'; launches_game = $true })
    } else {
        $steps.Add([ordered]@{ action = 'enter_game'; game = 'd2' })
    }
    $steps.Add([ordered]@{ action = 'wait_for'; field = 'intro_active'; value = 'true'; timeout_ms = 20000; optional = $true })
    $steps.Add([ordered]@{ action = 'skip_intro'; timeout_ms = 20000; post_delay_ms = 200 })
    $steps.Add([ordered]@{ action = 'wait_for'; field = 'screen_mode'; value = 'menu'; timeout_ms = 20000 })
    $steps.Add([ordered]@{ action = 'select'; text = 'Ok'; post_delay_ms = 100; timeout_ms = 5000; optional = $true })
    $steps.Add([ordered]@{ action = 'select'; text = 'New game'; post_delay_ms = 100; timeout_ms = 10000 })
    $steps.Add([ordered]@{ action = 'select_mission'; text = $missionName; post_delay_ms = 100; timeout_ms = 10000 })
    $steps.Add([ordered]@{ action = 'wait_ms'; ms = 300 })
    $steps.Add([ordered]@{ action = 'key'; key = 'backspace'; post_delay_ms = 100 })
    foreach ($digit in ([string]$WorkItem.EngineLevelNumber).ToCharArray()) {
        $steps.Add([ordered]@{ action = 'key'; key = [string]$digit; post_delay_ms = 100 })
    }
    $steps.Add([ordered]@{ action = 'select'; text = 'Ok'; post_delay_ms = 100; timeout_ms = 5000 })
    $steps.Add([ordered]@{ action = 'select'; text = 'Rookie'; post_delay_ms = 100; timeout_ms = 10000 })
    $steps.Add([ordered]@{ action = 'skip_briefing'; timeout_ms = 60000; post_delay_ms = 100 })
    $steps.Add([ordered]@{ action = 'wait_for'; field = 'in_game'; value = 'true'; timeout_ms = 30000 })
    $steps.Add([ordered]@{
            action = 'set_debug'
            field = 'start_route_confirmation'
            value = [string]$WorkItem.SimulationTimeLimitSeconds
        })
    $steps.Add([ordered]@{
            action = 'wait_for'
            field = 'route_confirmation_terminal'
            value = 'true'
            # Fixed simulation time can advance slower than wall time on an emulator
            timeout_ms = [Math]::Max($LevelTimeoutSeconds, $WorkItem.SimulationTimeLimitSeconds + 15) * 1000
        })
    $steps.Add([ordered]@{ action = 'introspect' })
    [IO.File]::WriteAllText(
        $Path,
        (($steps | ConvertTo-Json -Depth 12) -replace "`r`n", "`n") + "`n",
        [Text.UTF8Encoding]::new($false)
    )
}

function Read-GuidebotHeadedIntrospection {
    $adb = Get-GuidebotAdb
    $text = (& $adb exec-out run-as $androidPackage cat files/introspect.json) | Out-String
    if ($LASTEXITCODE -ne 0 -or -not $text.Trim()) { throw 'Could not read headed route introspection' }
    return $text | ConvertFrom-Json
}

function Invoke-GuidebotHeadedLevel {
    param(
        [Parameter(Mandatory)][object]$WorkItem,
        [Parameter(Mandatory)][object]$Stage,
        [switch]$Install
    )

    $archivePath = New-GuidebotHeadedArchive -Stage $Stage -WorkItem $WorkItem
    $referenceText = ''
    $referenceResult = $null
    for ($run = 1; $run -le $Repeat; $run++) {
        $deviceArchive = if ($archivePath) { Push-GuidebotMissionArchive -ArchivePath $archivePath } else { '' }
        $safeIdentity = [regex]::Replace($WorkItem.Identity, '[^A-Za-z0-9_.-]+', '_')
        $scriptPath = Join-Path $resultRoot "${safeIdentity}_headed_${run}.jsonc"
        New-GuidebotHeadedScript -WorkItem $WorkItem -DeviceArchiveName $deviceArchive -Path $scriptPath
        $automationTimeoutSeconds = [Math]::Max(
            $LevelTimeoutSeconds,
            $WorkItem.SimulationTimeLimitSeconds + 15
        ) + 120
        $arguments = @(
            $scriptPath,
            '-Game', 'd2',
            '-TimeoutSeconds', [string]$automationTimeoutSeconds
        )
        if ($Install -and $run -eq 1) { $arguments += '-Install' }
        if ($LeaveHeadedRunning -and $run -eq $Repeat) { $arguments += '-LeaveRunning' }
        $pwsh = (Get-Process -Id $PID).Path
        $automationLog = Join-Path $logRoot "${safeIdentity}_headed_${run}.log"
        & $pwsh -NoProfile -File (Join-Path $scriptDir 'run_test.ps1') @arguments 2>&1 |
            Tee-Object -FilePath $automationLog | ForEach-Object { Write-Host $_ }
        $automationExitCode = $LASTEXITCODE
        if ($automationExitCode -ne 0) { throw "Headed route automation failed for $($WorkItem.Identity)" }
        $introspection = Read-GuidebotHeadedIntrospection
        $engineResult = $introspection.route_confirmation
        $resultPath = Join-Path $resultRoot "${safeIdentity}_headed_${run}.json"
        [IO.File]::WriteAllText($resultPath, ($engineResult | ConvertTo-Json -Depth 20), [Text.UTF8Encoding]::new($false))
        $compactResult = ConvertTo-GuidebotLevelSimulationResult -Mission $WorkItem.Mission -Level $WorkItem.Level `
            -EngineResult $engineResult
        $normalized = ($compactResult | ConvertTo-Json -Depth 20 -Compress)
        if ($run -eq 1) {
            $referenceText = $normalized
            $referenceResult = $compactResult
        } elseif ($normalized -cne $referenceText) {
            $referenceResult.status = 'nondeterministic'
            $referenceResult | Add-Member -NotePropertyName problem -NotePropertyValue "headed repeat $run differed" -Force
            return $referenceResult
        }
    }
    return $referenceResult
}

function Get-ExistingGuidebotLevelMap {
    param(
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Records,
        [Parameter(Mandatory)][int]$TargetIndex
    )

    $map = @{}
    $map['__contract_current'] = $false
    $record = @($records | Where-Object { [int]$_.target_index -eq $TargetIndex } | Select-Object -First 1)
    if ($record.Count -eq 0) { return $map }
    $map['__contract_current'] =
    [int](Get-GuidebotPropertyValue $record[0] 'generation' -1) -eq $script:GuidebotSimulationGeneration -and
    [int](Get-GuidebotPropertyValue $record[0] 'fixed_hz' -1) -eq $script:GuidebotSimulationFixedHz -and
    [uint32](Get-GuidebotPropertyValue $record[0] 'seed' 0) -eq $script:GuidebotSimulationSeed
    foreach ($levelRecord in (@($record[0].levels) + @(Get-GuidebotPropertyValue $record[0] 'excluded_levels' @()))) {
        $map["$($levelRecord.level_num)|$($levelRecord.level_file)"] = $levelRecord
    }
    return $map
}

function Write-GuidebotSimulationFile {
    param(
        [Parameter(Mandatory)][IO.FileInfo]$MetadataFile,
        [Parameter(Mandatory)][hashtable]$ResultsByIdentity,
        [Parameter(Mandatory)][string]$Destination,
        [hashtable]$RoutingExclusions = @{},
        [Collections.Generic.List[object]]$HeadedComparisons,
        [string]$ComparisonIdentity
    )

    $entries = @(Get-GuidebotMissionEntries -Path $MetadataFile.FullName)
    $simulationPath = Join-Path $MetadataFile.DirectoryName ($MetadataFile.BaseName + '.simulation.json')
    $relative = $MetadataFile.FullName.Substring($missionRoot.Length).TrimStart('\', '/').Replace('\', '/')
    # A collection has many missions sharing one simulation file
    # Take one fresh snapshot per publication instead of reparsing it for every mission
    $existingRecords = @()
    if (Test-Path -LiteralPath $simulationPath -PathType Leaf) {
        $existingValue = [IO.File]::ReadAllText($simulationPath) | ConvertFrom-CompatibleJsonValue
        $existingRecords = @($existingValue)
    }
    $simulationEntries = foreach ($mission in $entries) {
        if ([string](Get-GuidebotPropertyValue $mission 'game' '') -notin @('d1', 'd2')) { continue }
        $targetIndex = [int](Get-GuidebotPropertyValue $mission 'target_index' 0)
        $existing = Get-ExistingGuidebotLevelMap -Records $existingRecords -TargetIndex $targetIndex
        $excludedLevels = [Collections.Generic.List[object]]::new()
        $levels = @(foreach ($levelRecord in @($mission.levels)) {
                $levelNumber = [int]$levelRecord.level_num
                $levelFile = [string]$levelRecord.level_file
                $identity = "$relative|$targetIndex|$levelNumber|$levelFile"
                $existingKey = "$levelNumber|$levelFile"
                $reason = Get-GuidebotExclusionReason $RoutingExclusions $relative $mission $levelRecord
                if ($reason) {
                    $diagnostic = if ($ResultsByIdentity.ContainsKey($identity)) {
                        $ResultsByIdentity[$identity]
                    } elseif ($existing.ContainsKey($existingKey)) {
                        $existing[$existingKey]
                    } else {
                        New-GuidebotNotRunResult -Mission $mission -LevelRecord $levelRecord
                    }
                    $diagnostic | Add-Member -NotePropertyName exclusion_reason -NotePropertyValue $reason -Force
                    $excludedLevels.Add($diagnostic)
                    continue
                }
                if ($ResultsByIdentity.ContainsKey($identity)) {
                    if ($Mode -eq 'Headed' -and $null -ne $HeadedComparisons -and $identity -eq $ComparisonIdentity) {
                        $canonical = if ($existing.ContainsKey($existingKey)) { $existing[$existingKey] } else { $null }
                        $headed = $ResultsByIdentity[$identity]
                        $HeadedComparisons.Add([ordered]@{
                                identity = $identity
                                canonical_present = $null -ne $canonical
                                semantic_match = $null -ne $canonical -and
                                [string]$canonical.route_input_sha256 -eq [string]$headed.route_input_sha256 -and
                                [string]$canonical.status -eq [string]$headed.status -and
                                (@($canonical.objectives.n) -join "`0") -ceq
                                (@($headed.objectives.n) -join "`0")
                                canonical_status = if ($canonical) { [string]$canonical.status } else { '' }
                                headed_status = [string]$headed.status
                                canonical_frames = if ($canonical) { Get-GuidebotPropertyValue $canonical 'total_frames' $null } else { $null }
                                headed_frames = Get-GuidebotPropertyValue $headed 'total_frames' $null
                            })
                    }
                    $ResultsByIdentity[$identity]
                    continue
                }
                $currentHash = Get-GuidebotRouteInputHash -Mission $mission -Level $levelRecord
                if ($existing.ContainsKey($existingKey)) {
                    $old = $existing[$existingKey]
                    $currentContract = -not $old.PSObject.Properties['exclusion_reason'] -and [bool]$existing['__contract_current'] -and
                    [string]$old.route_input_sha256 -eq $currentHash
                    if ($currentContract) { $old } else { New-GuidebotNotRunResult -Mission $mission -LevelRecord $levelRecord -Status stale }
                } else {
                    New-GuidebotNotRunResult -Mission $mission -LevelRecord $levelRecord
                }
            })
        $record = New-GuidebotMissionSimulationRecord -Mission $mission -Levels $levels -ExcludedLevels $excludedLevels.ToArray()
        Test-GuidebotMissionSimulationRecord -Record $record -ThrowOnError | Out-Null
        $record
    }
    $outputValue = if ([IO.File]::ReadAllText($MetadataFile.FullName).TrimStart().StartsWith('[')) {
        @($simulationEntries)
    } else {
        $simulationEntries[0]
    }
    Write-GuidebotSimulationJson -Path $Destination -Value $outputValue
}

$files = @(Get-GuidebotMissionFiles)
# Avoid reading every reviewed archive for a single-mission regression
$relativePaths = @(foreach ($file in $files) {
        $file.FullName.Substring($missionRoot.Length).TrimStart('\', '/').Replace('\', '/')
    })
$routeExclusions = Get-GuidebotRoutingExclusions -MetadataRoot $missionRoot -RelativePaths $relativePaths
$excludedItems = [Collections.Generic.List[object]]::new()
$allItems = @(Get-GuidebotWorkItems -Files $files)
$selectedItems = $allItems
if ($SampleFraction -lt 1.0 -and $allItems.Count) {
    if ($SampleSeed -eq 0) { $SampleSeed = Get-Random -Minimum 1 -Maximum ([int]::MaxValue) }
    $selectedItems = @(Select-RuntimeHashRingFractionItems -Items $allItems -Fraction $SampleFraction `
            -Seed ($SampleSeed -bxor 611) -StatePath $SampleStatePath `
            -RingName 'regenerate:guidebot-simulation:levels')
}

if ($PreparedMissionStage) {
    if ($Mode -notin @('Headless', 'Desktop') -or -not $ExactMissionJson -or $WriteRegression -or
        $allItems.Count -ne 1 -or $selectedItems.Count -ne 1 -or
        -not (Test-Path -LiteralPath (Join-Path $PreparedMissionStage 'missions') -PathType Container)) {
        throw 'Prepared mission staging requires exactly one native owner without regression writes'
    }
}
if ($ExitTrigger -ge 0 -and $selectedItems.Count -ne 1) {
    throw 'ExitTrigger requires exactly one selected level'
}

Write-GuidebotStatus "GuideBot simulation work: $($selectedItems.Count)/$($allItems.Count) levels, mode $Mode"
if ($DryRun) {
    if ($DryRunJsonOut) {
        Write-GuidebotSimulationJson -Path $DryRunJsonOut -Value @($selectedItems | ForEach-Object {
                [ordered]@{
                    identity = $_.Identity
                    engine_mode = if ($_.D1InD2) { 'd1_in_d2' } else { 'd2' }
                    engine_level = $_.EngineLevelNumber
                    simulation_time_limit_seconds = $_.SimulationTimeLimitSeconds
                    route_input_sha256 = $_.RouteHash
                }
            })
    }
    $selectedItems | Select-Object Identity, SimulationTimeLimitSeconds, RouteHash
    exit 0
}
& (Join-Path $scriptDir "retain-recent-artifacts.ps1") -Artifacts $runRoot
New-Item -ItemType Directory -Path $runRoot -Force | Out-Null
$producerLock = $null
$automaticDataStage = $null
$automaticD2DataStage = $null
try {
    $producerLock = [IO.File]::Open((Join-Path $runRoot 'producer.lock'), [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    $resolvedHogDir = $null
    $resolvedD1InD2HogDir = $null
    $d1InD2Selected = @($selectedItems | Where-Object D1InD2).Count -gt 0
    if ($selectedItems.Count -and $Mode -in @('Headless', 'Desktop')) {
        $dependencies = @(Get-StandardGameDataDeps)
        $d2Candidates = @(Get-StandardGameDataCandidates -RepoRoot $repoRoot -Game d2)
        if ($HogDir) {
            $hogPath = if ([IO.Path]::IsPathRooted($HogDir)) { $HogDir } else { Join-Path $repoRoot $HogDir }
            $resolvedHogDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($hogPath)
            if (-not (Test-Path -LiteralPath $resolvedHogDir -PathType Container)) { throw "D2 HOG directory not found: $resolvedHogDir" }
        } else {
            $d2Dependencies = @($dependencies | Where-Object file -notin @('descent.hog', 'descent.pig'))
            # Shared source directories can expose native D1 beside a D2 conversion named DESCENT
            $stage = New-StandardGameDataStage -Destination (Join-Path $runRoot 'd2-base-data') -Candidates $d2Candidates -Dependencies $d2Dependencies
            $automaticD2DataStage = $stage.Path
            $resolvedHogDir = $stage.Path
        }
        if ($d1InD2Selected) {
            if ($D1InD2HogDir) {
                $dataPath = if ([IO.Path]::IsPathRooted($D1InD2HogDir)) { $D1InD2HogDir } else { Join-Path $repoRoot $D1InD2HogDir }
                $resolvedD1InD2HogDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($dataPath)
                $present = @(Get-ChildItem -LiteralPath $resolvedD1InD2HogDir -File | ForEach-Object Name)
                $missing = @('descent2.hog', 'descent2.ham', 'groupa.pig', 'descent.hog', 'descent.pig') | Where-Object { $_ -notin $present }
                if ($missing) { throw "D1-in-D2 data directory is missing $($missing -join ', '): $resolvedD1InD2HogDir" }
            } else {
                $candidates = @($resolvedHogDir) + $d2Candidates + @(Get-StandardGameDataCandidates -RepoRoot $repoRoot -Game d1)
                $stage = New-StandardGameDataStage -Destination (Join-Path $runRoot 'base-data') -Candidates $candidates -Dependencies $dependencies
                $automaticDataStage = $stage.Path
                $resolvedD1InD2HogDir = $stage.Path
            }
        }
    }
    if ($Mode -eq 'Headed' -and $WriteRegression) {
        Write-GuidebotStatus 'Warning: headed results are noncanonical and will update regression files only because -WriteRegression was explicit' 'Yellow'
    }
    if ($selectedItems.Count -and -not $NoBuild) {
        if ($Mode -in @('Headless', 'Desktop')) {
            Invoke-RegressionHostBuild -RepoRoot $repoRoot -Target d2
        } else {
            Initialize-RegressionJavaEnvironment -RepoRoot $repoRoot
            & (Resolve-RegressionGradleWrapper -AndroidDir $androidRoot) -p $androidRoot :app:assembleDebug
            if ($LASTEXITCODE -ne 0) { throw "Android build failed with exit code $LASTEXITCODE" }
        }
    }
    if ($selectedItems.Count -and $Mode -eq 'Headless' -and -not (Test-Path -LiteralPath $exe -PathType Leaf)) { throw "Route executable not found: $exe" }
    if ($selectedItems.Count -and $Mode -eq 'Desktop' -and -not (Test-Path -LiteralPath $desktopExe -PathType Leaf)) { throw "Desktop route executable not found: $desktopExe" }
    New-Item -ItemType Directory -Path $runRoot, $rawRoot, $stageRoot, $logRoot, $resultRoot -Force | Out-Null

    if ($ExitTrigger -ge 0) {
        # Objective-only evidence must never enter the completed-mine regression format
        $item = $selectedItems[0]
        $stage = Initialize-GuidebotMissionStage -MetadataFile $item.MetadataFile
        $result = Invoke-GuidebotDesktopLevel -WorkItem $item -Stage $stage
        Write-GuidebotSimulationJson -Path (Join-Path $runRoot 'exit-scenario.json') -Value ([ordered]@{
                schema = 'dxx-guidebot-rendered-exit-scenario-v1'
                identity = $item.Identity
                exit_trigger = $ExitTrigger
                executable = $desktopExe
                executable_sha256 = (Get-FileHash -LiteralPath $desktopExe -Algorithm SHA256).Hash.ToLowerInvariant()
                stage = $stage.ExtraDir
                result = $result
            })
        Write-GuidebotStatus "Exit scenario recorded: $($result.status), $($item.Identity)"
        exit 0
    }

    $selectedByIdentity = @{}
    foreach ($item in $selectedItems) { $selectedByIdentity[$item.Identity] = $item }
    $resultsByIdentity = @{}
    $infrastructureFailures = [Collections.Generic.List[object]]::new()
    $expectedTimeouts = [Collections.Generic.List[object]]::new()
    $changedFiles = [Collections.Generic.List[string]]::new()
    $headedComparisons = [Collections.Generic.List[object]]::new()
    $stageByMetadata = @{}
    $publicationState = @{}
    foreach ($item in $selectedItems) {
        $publicationKey = $item.MetadataFile.FullName
        if (-not $publicationState.ContainsKey($publicationKey)) {
            $publicationState[$publicationKey] = @{ Remaining = 0; Pending = 0; LastWrite = [DateTime]::UtcNow }
        }
        $publicationState[$publicationKey].Remaining++
    }
    $installHeaded = $Mode -eq 'Headed' -and -not $NoBuild

    function Publish-GuidebotResult {
        param([Parameter(Mandatory)]$Item)

        # Engine results are durable individually; checkpoint shared collection JSON in batches
        # Headed comparisons still run for every result against the canonical snapshot
        $publication = $publicationState[$Item.MetadataFile.FullName]
        $publication.Remaining--
        $publication.Pending++
        if ($Mode -eq 'Headless' -and $publication.Remaining -gt 0 -and
            $publication.Pending -lt 32 -and
            ([DateTime]::UtcNow - $publication.LastWrite).TotalSeconds -lt 30) { return }

        $simulationPath = Join-Path $Item.MetadataFile.DirectoryName ($Item.MetadataFile.BaseName + '.simulation.json')
        $incrementalPath = if ($WriteRegression) {
            $simulationPath
        } else {
            Join-Path $resultRoot $Item.MetadataFile.Name.Replace('.json', '.simulation.json')
        }
        Write-GuidebotSimulationFile -MetadataFile $Item.MetadataFile `
            -ResultsByIdentity $resultsByIdentity -Destination $incrementalPath -RoutingExclusions $routeExclusions `
            -HeadedComparisons $headedComparisons -ComparisonIdentity $Item.Identity
        if ($WriteRegression -and -not $changedFiles.Contains($simulationPath)) { $changedFiles.Add($simulationPath) }
        $publication.Pending = 0
        $publication.LastWrite = [DateTime]::UtcNow
    }

    if ($Mode -eq 'Headless') {
        $runStates = @{}
        $processTasks = [Collections.Generic.List[object]]::new()
        $progressState = @{ Retired = 0 }
        foreach ($item in $selectedItems) {
            $metadataKey = $item.MetadataFile.FullName.ToLowerInvariant()
            if (Test-GuidebotLevelAssetUnavailable -LevelRecord $item.Level) {
                $resultsByIdentity[$item.Identity] = New-GuidebotUnsupportedResult `
                    -Mission $item.Mission -LevelRecord $item.Level
                $progressState.Retired++
                Write-GuidebotStatus "[$($progressState.Retired)/$($selectedItems.Count)] Recorded: $($item.Identity)"
                Publish-GuidebotResult -Item $item
                continue
            }
            try {
                if (-not $stageByMetadata.ContainsKey($metadataKey)) {
                    $stageByMetadata[$metadataKey] = Initialize-GuidebotMissionStage -MetadataFile $item.MetadataFile
                }
                $stage = $stageByMetadata[$metadataKey]
                $missionName = [IO.Path]::GetFileNameWithoutExtension(
                    [string](Get-GuidebotPropertyValue $item.Mission 'mission_filename' 'd2')
                )
                $safeIdentity = [regex]::Replace($item.Identity, '[^A-Za-z0-9_.-]+', '_')
                $workItemHogDir = if ($item.D1InD2) { $resolvedD1InD2HogDir } else { $resolvedHogDir }
                $runStates[$item.Identity] = [pscustomobject]@{
                    Item = $item; Completed = 0; Runs = @{}; Problems = [Collections.Generic.List[string]]::new()
                }
                for ($run = 1; $run -le $Repeat; $run++) {
                    $output = Join-Path $resultRoot "${safeIdentity}_run_${run}.json"
                    $log = Join-Path $logRoot "${safeIdentity}_run_${run}.log"
                    $arguments = @(
                        '-hogdir', $workItemHogDir, '-mission', $missionName,
                        '-level', [string]$item.EngineLevelNumber,
                        '-route-confirm-timeout-seconds', [string]$item.SimulationTimeLimitSeconds,
                        '-route-confirm-speed-percent', [string]$TestSpeedPercent,
                        '-route-confirm-json-out', $output
                    )
                    if ($stage.ExtraDir) { $arguments += @('-extra-dir', $stage.ExtraDir) }
                    $processTasks.Add([pscustomobject]@{
                            FilePath = $exe; Arguments = $arguments; TimeoutSeconds = $LevelTimeoutSeconds
                            WorkingDirectory = ''; Item = $item; Run = $run; Output = $output; Log = $log
                        })
                }
            } catch {
                $problem = $_.Exception.Message
                $resultsByIdentity[$item.Identity] = New-GuidebotInfrastructureErrorResult `
                    -Mission $item.Mission -LevelRecord $item.Level -Problem $problem
                $infrastructureFailures.Add([ordered]@{ identity = $item.Identity; problem = $problem })
                $progressState.Retired++
                Write-GuidebotStatus "[$($progressState.Retired)/$($selectedItems.Count)] FAILED: $($item.Identity): $problem" 'Red'
                Publish-GuidebotResult -Item $item
            }
        }

        if ($processTasks.Count -gt 0) {
            $engineHash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
            # Keep the exact image and available symbols even if a later build replaces them
            $engineSnapshot = Join-Path $runRoot 'engine'
            New-Item -ItemType Directory -Path $engineSnapshot | Out-Null
            $engineArtifacts = @((Get-Item -LiteralPath $exe)) + @(Get-RegressionRuntimeLibraries -Directory (Split-Path $exe))
            $enginePdb = [IO.Path]::ChangeExtension($exe, '.pdb')
            if (Test-Path -LiteralPath $enginePdb) { $engineArtifacts += Get-Item -LiteralPath $enginePdb }
            $artifactHashes = @($engineArtifacts | ForEach-Object {
                    $destination = Join-Path $engineSnapshot $_.Name
                    Copy-Item -LiteralPath $_.FullName -Destination $destination
                    [ordered]@{ name = $_.Name; sha256 = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash }
                })
            $exe = Join-Path $engineSnapshot ([IO.Path]::GetFileName($exe))
            if ((Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash -ne $engineHash) {
                throw 'Route engine changed while creating its diagnostic snapshot; retry after the build completes'
            }
            [IO.File]::WriteAllText((Join-Path $engineSnapshot 'files.json'), (ConvertTo-Json -InputObject $artifactHashes), [Text.UTF8Encoding]::new($false))
            foreach ($processTask in $processTasks) {
                $processTask.FilePath = $exe
                $userDirectory = $processTask.Output + '.user'
                if (Test-Path -LiteralPath $userDirectory) {
                    throw "Refusing to reuse route worker settings; choose a fresh OutputRoot: $userDirectory"
                }
                New-Item -ItemType Directory -Path $userDirectory | Out-Null
                $processTask.Arguments += @('-route-confirm-user-dir', $userDirectory)
                $reproduction = [ordered]@{
                    identity = $processTask.Item.Identity
                    route_input_sha256 = Get-GuidebotRouteInputHash -Mission $processTask.Item.Mission -Level $processTask.Item.Level
                    executable = $exe
                    executable_sha256 = $engineHash
                    arguments = $processTask.Arguments
                    working_directory = (Get-Location).Path
                    timeout_seconds = $processTask.TimeoutSeconds
                }
                [IO.File]::WriteAllText(($processTask.Output + '.launch.json'), ($reproduction | ConvertTo-Json -Depth 10), [Text.UTF8Encoding]::new($false))
            }
            $workerCount = Get-HeadlessProcessWorkerCount -Requested $MaxParallel -ItemCount $processTasks.Count
            Write-GuidebotStatus "Headless workers: $workerCount for $($processTasks.Count) engine runs on $([Environment]::ProcessorCount) logical processors"
            # Long budgets first keep slow levels from becoming a single-worker tail
            $scheduledTasks = @($processTasks | Sort-Object { $_.Item.SimulationTimeLimitSeconds } -Descending)
            Invoke-HeadlessProcessPool -Tasks $scheduledTasks -MaxParallel $workerCount -OnCompleted {
                param($task, $processResult)

                [IO.File]::WriteAllText(($task.Output + '.process.json'), ([ordered]@{
                            exit_code = $processResult.ExitCode
                            timed_out = $processResult.TimedOut
                            start_error = $processResult.StartError
                        } | ConvertTo-Json), [Text.UTF8Encoding]::new($false))
                $logText = ($processResult.StandardOutput + "`n" + $processResult.StandardError).Trim()
                [IO.File]::WriteAllText($task.Log, $logText + $(if ($logText) { "`n" } else { '' }), [Text.UTF8Encoding]::new($false))
                $state = $runStates[$task.Item.Identity]
                $problem = ''
                if ($processResult.StartError) {
                    $problem = "Route engine could not start for $($task.Item.Identity): $($processResult.StartError)"
                } elseif ($processResult.TimedOut) {
                    $problem = "Route engine process timeout after $LevelTimeoutSeconds seconds for $($task.Item.Identity), log=$($task.Log)"
                } elseif ($processResult.ExitCode -notin @(0, 2) -or -not (Test-Path -LiteralPath $task.Output -PathType Leaf)) {
                    $problem = "Route engine infrastructure failure for $($task.Item.Identity), exit $($processResult.ExitCode), log=$($task.Log)"
                } else {
                    try {
                        $state.Runs[$task.Run] = [pscustomobject]@{
                            Hash = (Get-FileHash -LiteralPath $task.Output -Algorithm SHA256).Hash
                            Result = Get-Content -LiteralPath $task.Output -Raw | ConvertFrom-Json
                        }
                    } catch {
                        $problem = "Route engine result could not be read for $($task.Item.Identity): $($_.Exception.Message)"
                    }
                }
                if ($problem) { $state.Problems.Add($problem) }
                $state.Completed++
                if ($state.Completed -ne $Repeat) { return }

                if ($state.Problems.Count -gt 0) {
                    $problem = $state.Problems[0]
                    $resultsByIdentity[$task.Item.Identity] = New-GuidebotInfrastructureErrorResult `
                        -Mission $task.Item.Mission -LevelRecord $task.Item.Level -Problem $problem
                    if (Test-GuidebotExpectedProcessTimeout -Identity $task.Item.Identity -Problems $state.Problems.ToArray()) {
                        $expectedTimeouts.Add([ordered]@{ identity = $task.Item.Identity; problem = $problem })
                        $color = 'Yellow'
                        $progressLabel = 'EXPECTED_TIMEOUT'
                    } else {
                        $infrastructureFailures.Add([ordered]@{ identity = $task.Item.Identity; problem = $problem })
                        $color = 'Red'
                        $progressLabel = 'INFRASTRUCTURE_ERROR'
                    }
                } else {
                    $reference = $state.Runs[1]
                    $result = ConvertTo-GuidebotLevelSimulationResult -Mission $task.Item.Mission `
                        -Level $task.Item.Level -EngineResult $reference.Result
                    foreach ($run in 2..$Repeat) {
                        if ($Repeat -gt 1 -and $state.Runs[$run].Hash -ne $reference.Hash) {
                            $result.status = 'nondeterministic'
                            $result | Add-Member -NotePropertyName problem -NotePropertyValue "headless repeat $run differed" -Force
                            break
                        }
                    }
                    $resultsByIdentity[$task.Item.Identity] = $result
                    # Routing outcomes belong in the regression JSON; console errors mean broken infrastructure
                    $color = 'Cyan'
                    $progressLabel = 'Recorded'
                }
                $progressState.Retired++
                Write-GuidebotStatus "[$($progressState.Retired)/$($selectedItems.Count)] ${progressLabel}: $($task.Item.Identity)" $color
                Publish-GuidebotResult -Item $task.Item
            }
        }
    } else {
        $index = 0
        foreach ($item in $selectedItems) {
            $index++
            Write-GuidebotStatus "[$index/$($selectedItems.Count)] $($item.Identity) budget=$($item.SimulationTimeLimitSeconds)s"
            $metadataKey = $item.MetadataFile.FullName.ToLowerInvariant()
            try {
                if (Test-GuidebotLevelAssetUnavailable -LevelRecord $item.Level) {
                    $resultsByIdentity[$item.Identity] = New-GuidebotUnsupportedResult `
                        -Mission $item.Mission -LevelRecord $item.Level
                    Write-GuidebotStatus "Recorded: $($item.Identity)"
                } else {
                    if (-not $stageByMetadata.ContainsKey($metadataKey)) {
                        $stageByMetadata[$metadataKey] = Initialize-GuidebotMissionStage -MetadataFile $item.MetadataFile
                    }
                    $resultsByIdentity[$item.Identity] = if ($Mode -eq 'Desktop') {
                        Invoke-GuidebotDesktopLevel -WorkItem $item -Stage $stageByMetadata[$metadataKey]
                    } else {
                        Invoke-GuidebotHeadedLevel -WorkItem $item -Stage $stageByMetadata[$metadataKey] -Install:$installHeaded
                    }
                    $installHeaded = $false
                }
            } catch {
                $problem = $_.Exception.Message
                Write-GuidebotStatus "FAILED: $($item.Identity): $problem" 'Red'
                $resultsByIdentity[$item.Identity] = New-GuidebotInfrastructureErrorResult `
                    -Mission $item.Mission -LevelRecord $item.Level -Problem $problem
                $infrastructureFailures.Add([ordered]@{ identity = $item.Identity; problem = $problem })
            }
            Publish-GuidebotResult -Item $item
        }
    }

    foreach ($file in $files) {
        $simulationPath = Join-Path $file.DirectoryName ($file.BaseName + '.simulation.json')
        $targetPath = if ($WriteRegression) { $simulationPath } else { Join-Path $resultRoot $file.Name.Replace('.json', '.simulation.json') }
        Write-GuidebotSimulationFile -MetadataFile $file -ResultsByIdentity $resultsByIdentity `
            -Destination $targetPath -RoutingExclusions $routeExclusions
        if ($WriteRegression -and -not $changedFiles.Contains($simulationPath)) { $changedFiles.Add($simulationPath) }
    }

    $summary = [ordered]@{
        schema = 'dxx-guidebot-route-simulation-batch-v1'
        mode = $Mode.ToLowerInvariant()
        selected_levels = $selectedItems.Count
        total_levels = $allItems.Count
        write_regression = [bool]$WriteRegression
        changed_files = @($changedFiles)
        elapsed_seconds = [Math]::Round(([DateTime]::UtcNow - $batchStart).TotalSeconds, 3)
        selected_work_items = @($selectedItems | ForEach-Object { $_.Identity })
        excluded_work_items = $excludedItems.ToArray()
        infrastructure_failures = @($infrastructureFailures)
        expected_timeouts = @($expectedTimeouts)
        headed_comparisons = @($headedComparisons)
        run_root = $runRoot
    }
    Write-GuidebotSimulationJson -Path (Join-Path $runRoot 'summary.json') -Value $summary
    Write-GuidebotStatus "GuideBot simulation complete: $($selectedItems.Count) levels" 'Green'
    Write-GuidebotStatus "Output: $runRoot" 'Green'
    if ($infrastructureFailures.Count) {
        foreach ($failure in $infrastructureFailures) {
            Write-GuidebotStatus "$($failure.identity): $($failure.problem)" 'Red'
        }
        exit 1
    }
    exit 0
} finally {
    try {
        foreach ($dataStage in @($automaticDataStage, $automaticD2DataStage)) {
            if ($dataStage -and (Test-Path -LiteralPath $dataStage)) {
                Remove-Item -LiteralPath $dataStage -Recurse -Force
            }
        }
    } finally {
        if ($producerLock) { $producerLock.Dispose() }
    }
}
