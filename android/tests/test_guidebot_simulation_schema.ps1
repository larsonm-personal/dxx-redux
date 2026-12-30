$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $repoRoot 'android\helpers\powershell_compat.ps1')
. (Join-Path $repoRoot 'android\helpers\guidebot_simulation_regression.ps1')

function Assert-True {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) { throw $Message }
}

$mission = [pscustomobject]@{
    mission_filename = 'fixture'
    target_index = 0
    levels = @(
        [pscustomobject]@{
            level_num = 1
            level_file = 'fixture-1.rl2'
            secret = $false
            route_status = 'ok'
            route_steps = @(
                [pscustomobject]@{ index = 0; kind = 'start'; activation_kind = 'none'; seg = 0 }
                [pscustomobject]@{ index = 1; kind = 'key'; activation_kind = 'pickup_key'; seg = 2; key = 'red' }
                [pscustomobject]@{ index = 2; kind = 'exit'; activation_kind = 'enter_exit'; seg = 3; side = 1; wall = 4; trigger = 0 }
            )
        }
    )
}
$engine = [pscustomobject]@{
    status = 'confirmed'
    frames = 120
    rng_start = [pscustomobject]@{
        simulation = [pscustomobject]@{ state = 1; calls = 0 }
        effects = [pscustomobject]@{ state = 1; calls = 0 }
    }
    rng_end = [pscustomobject]@{
        simulation = [pscustomobject]@{ state = 42; calls = 5 }
        effects = [pscustomobject]@{ state = 99; calls = 2 }
    }
    objectives = @(
        [pscustomobject]@{ route_step_index = 1; kind = 'key'; activation_kind = 'pickup_key'; label = 'red key'; seconds = 1.49 }
        [pscustomobject]@{ route_step_index = 2; kind = 'exit'; activation_kind = 'enter_exit'; label = 'Exit'; seconds = 2.5 }
    )
}

$hash1 = Get-GuidebotRouteInputHash -Mission $mission -Level $mission.levels[0]
$hash2 = Get-GuidebotRouteInputHash -Mission $mission -Level $mission.levels[0]
Assert-True ($hash1 -eq $hash2 -and $hash1.Length -eq 64) 'route projection hash is not stable'

$shotLevel = $mission.levels[0].PSObject.Copy()
$shotLevel.route_steps = @([pscustomobject]@{ index = 1; kind = 'trigger'; activation_kind = 'shoot_switch'; seg = 2; wall = 7; trigger = 3 })
$ordinaryShotHash = Get-GuidebotRouteInputHash -Mission $mission -Level $shotLevel
$shotLevel.route_steps[0] | Add-Member -NotePropertyName required_weapon -NotePropertyValue 'guided_missile'
$guidedShotHash = Get-GuidebotRouteInputHash -Mission $mission -Level $shotLevel
Assert-True ($ordinaryShotHash -ne $guidedShotHash) 'guided weapon requirement did not invalidate the route input hash'
$shotLevel.route_steps[0].required_weapon = ''
Assert-True ((Get-GuidebotRouteInputHash -Mission $mission -Level $shotLevel) -eq $ordinaryShotHash) 'empty weapon requirement changed an ordinary route hash'

$levelResult = ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $engine
Assert-True ($levelResult.status -eq 'ok') 'confirmed matching route did not normalize to ok'
Assert-True ($levelResult.rng_end.state -eq 42 -and $null -eq $levelResult.rng_end.PSObject.Properties['effects']) `
    'simulation-only RNG boundary was not preserved'
Assert-True ($levelResult.objectives[0].n -eq 'red key' -and $levelResult.objectives[0].s -eq 1) `
    'key objective was not compacted and rounded'
Assert-True ($levelResult.objectives[1].n -eq 'exit' -and $levelResult.objectives[1].s -eq 3) `
    'exit objective was not compacted and rounded'
$switchName = ConvertTo-GuidebotObjectiveName -Objective ([pscustomobject]@{
        kind = 'trigger'; label = 'Shoot switch trigger 22'
    })
Assert-True ($switchName -eq 'switch 22') 'switch objective name was not shortened'

$record = New-GuidebotMissionSimulationRecord -Mission $mission -Levels @($levelResult)
$validation = Test-GuidebotMissionSimulationRecord -Record $record
Assert-True $validation.Valid "valid simulation record was rejected: $($validation.Errors -join '; ')"
Assert-True ($record.status -eq 'ok' -and $record.level_counts.ok -eq 1) 'mission summary is incorrect'
$d1Mission = $mission.PSObject.Copy()
$d1Mission | Add-Member -NotePropertyName game -NotePropertyValue 'd1'
$d1Record = New-GuidebotMissionSimulationRecord -Mission $d1Mission -Levels @($levelResult)
Assert-True ($d1Record.engine_mode -eq 'd1_in_d2') 'D1 simulation output must identify the D2 engine mode'

$mismatchEngine = $engine.PSObject.Copy()
$mismatchEngine.objectives = @(
    [pscustomobject]@{ route_step_index = 1; kind = 'reactor'; activation_kind = 'destroy_reactor'; label = 'Reactor'; seconds = 1.0 }
)
$mismatch = ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $mismatchEngine
Assert-True ($mismatch.status -eq 'route_mismatch') 'objective drift was not classified as route_mismatch'

$restorerEngine = $engine.PSObject.Copy()
$restorerEngine.objectives = @(
    [pscustomobject]@{ route_step_index = 1; kind = 'key'; activation_kind = 'pickup_key'; label = 'red key'; seconds = 1.0 }
    [pscustomobject]@{ route_step_index = 1; kind = 'key'; activation_kind = 'pickup_key'; label = 'red key'; seconds = 1.5 }
    [pscustomobject]@{ route_step_index = 2; kind = 'exit'; activation_kind = 'enter_exit'; label = 'Exit'; seconds = 2.0 }
)
$restorer = ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $restorerEngine
Assert-True ($restorer.status -eq 'ok') 'a valid repeated restorer objective was rejected'

# A live switch restoration may precede, but must never replace, the planned switch
$switchLevel = [pscustomobject]@{
    route_steps = @([pscustomobject]@{
            index = 1; kind = 'trigger'; activation_kind = 'shoot_switch'; wall = 81
        })
}
$recoveryObjective = [pscustomobject]@{
    route_step_index = 1; kind = 'trigger'; activation_kind = 'fly_through_trigger'; restores_switch_wall = 81
}
$switchObjective = [pscustomobject]@{
    route_step_index = 1; kind = 'trigger'; activation_kind = 'shoot_switch'
}
Assert-True (Test-GuidebotObjectiveProjectionMatch -Level $switchLevel -Actual @($recoveryObjective, $switchObjective)) `
    'certified restoration followed by its planned switch was rejected'
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $switchLevel -Actual @($recoveryObjective))) `
    'restoration incorrectly completed the planned switch'
$wrongRecovery = $recoveryObjective.PSObject.Copy()
$wrongRecovery.restores_switch_wall = 82
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $switchLevel -Actual @($wrongRecovery, $switchObjective))) `
    'restoration of an unrelated wall was accepted'
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $switchLevel -Actual @($switchObjective, $recoveryObjective))) `
    'out-of-order restoration was accepted'

$accessLevel = [pscustomobject]@{
    route_steps = @([pscustomobject]@{ index = 1; kind = 'exit'; activation_kind = 'enter_exit'; wall = 10 })
}
$accessObjective = [pscustomobject]@{
    route_step_index = 1; kind = 'trigger'; activation_kind = 'shoot_switch'; trigger = 6; access_for_route_step = 1
}
$exitObjective = [pscustomobject]@{ route_step_index = 1; kind = 'exit'; activation_kind = 'enter_exit' }
Assert-True (Test-GuidebotObjectiveProjectionMatch -Level $accessLevel -Actual @($accessObjective, $exitObjective)) `
    'access recovery followed by the original exit was rejected'
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $accessLevel -Actual @($accessObjective))) `
    'access recovery replaced a required exit'
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $accessLevel -Actual @($exitObjective, $accessObjective))) `
    'access recovery was accepted after its objective completed'
$wrongAccess = $accessObjective.PSObject.Copy()
$wrongAccess.access_for_route_step = 2
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $accessLevel -Actual @($wrongAccess, $exitObjective))) `
    'access recovery for a different objective was accepted'
$wrongAccess = $accessObjective.PSObject.Copy()
$wrongAccess.trigger = -1
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $accessLevel -Actual @($wrongAccess, $exitObjective))) `
    'access recovery without a source trigger was accepted'

$reclosedLevel = [pscustomobject]@{
    route_steps = @(
        [pscustomobject]@{ index = 1; kind = 'hidden_door'; activation_kind = 'open_hidden_door'; wall = 8 },
        [pscustomobject]@{ index = 2; kind = 'exit'; activation_kind = 'enter_exit'; wall = 10 }
    )
}
$doorObjective = [pscustomobject]@{ route_step_index = 1; kind = 'hidden_door'; activation_kind = 'open_hidden_door' }
$laterExit = $exitObjective.PSObject.Copy()
$laterExit.route_step_index = 2
Assert-True (Test-GuidebotObjectiveProjectionMatch -Level $reclosedLevel -Actual @($doorObjective, $accessObjective, $laterExit)) `
    'reopening a completed prerequisite before a later objective was rejected'
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $reclosedLevel -Actual @($accessObjective, $laterExit))) `
    'reopening a prerequisite replaced its original completion'
Assert-True (-not (Test-GuidebotObjectiveProjectionMatch -Level $reclosedLevel -Actual @($doorObjective, $laterExit, $accessObjective))) `
    'access recovery was accepted after the full route completed'

$emptyFailureEngine = $engine.PSObject.Copy()
$emptyFailureEngine.status = 'timeout'
$emptyFailureEngine.objectives = @()
$emptyFailureEngine | Add-Member -NotePropertyName problem -NotePropertyValue 'no progress'
$emptyFailure = ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $emptyFailureEngine
Assert-True ($emptyFailure.status -eq 'timeout') 'an empty controlled failure did not normalize to timeout'

$partialRecord = New-GuidebotMissionSimulationRecord -Mission $mission -Levels @(
    $levelResult,
    [pscustomobject]@{
        level_num = 2
        level_file = 'fixture-2.rl2'
        route_input_sha256 = ('0' * 64)
        status = 'not_run'
        rng_start = $levelResult.rng_start
        objectives = @()
        total_frames = 0
        rng_end = $levelResult.rng_end
    }
)
Assert-True ($partialRecord.status -eq 'partial') 'mixed mission summary did not normalize to partial'

$negative = $partialRecord.levels[1].PSObject.Copy()
$negative | Add-Member -NotePropertyName exclusion_reason -NotePropertyValue 'no_normal_exit'
$mixed = New-GuidebotMissionSimulationRecord -Mission $mission -Levels @($levelResult) -ExcludedLevels @($negative)
Assert-True ($mixed.status -eq 'ok' -and $mixed.level_counts.ok -eq 1 -and $null -eq $mixed.level_counts.not_run) `
    'Excluded levels changed the status or counts of an eligible mission'
Assert-True ((Test-GuidebotMissionSimulationRecord -Record $mixed).Valid) 'Mixed record failed validation'
$duplicate = New-GuidebotMissionSimulationRecord -Mission $mission -Levels @($negative) -ExcludedLevels @($negative)
Assert-True (-not (Test-GuidebotMissionSimulationRecord -Record $duplicate).Valid) 'One level entered both partitions'
$misplaced = New-GuidebotMissionSimulationRecord -Mission $mission -Levels @($negative)
Assert-True (-not (Test-GuidebotMissionSimulationRecord -Record $misplaced).Valid) 'Excluded result counted as eligible'
$badDiagnostic = $negative.PSObject.Copy()
$badDiagnostic.status = 'invalid'
$invalidExcluded = New-GuidebotMissionSimulationRecord -Mission $mission -Levels @() -ExcludedLevels @($badDiagnostic)
Assert-True (-not (Test-GuidebotMissionSimulationRecord -Record $invalidExcluded).Valid) 'Invalid excluded result passed validation'

$json1 = ConvertTo-GuidebotNormalizedJsonText -Value $record
$json2 = ConvertTo-GuidebotNormalizedJsonText -Value $record
Assert-True ($json1 -ceq $json2) 'normalized JSON is not byte-stable'
Assert-True ($json1 -notmatch '"effects"' -and $json1 -notmatch 'objective_seconds') `
    'retired RNG or objective fields remain in normalized JSON'
Assert-True ($json1 -match '"n": "red key"' -and $json1 -match '"s": 1') `
    'compact named objective fields are missing from normalized JSON'

$arrayJson1 = ConvertTo-GuidebotNormalizedJsonText -Value @($record, $partialRecord)
$arrayJson2 = ConvertTo-GuidebotNormalizedJsonText -Value @($record, $partialRecord)
Assert-True ($arrayJson1 -ceq $arrayJson2 -and $arrayJson1.TrimStart().StartsWith('[')) `
    'multi-mission array output is not byte-stable'

$invalidRecord = $record.PSObject.Copy()
$invalidRecord.levels = @($levelResult, $levelResult)
$invalidRecord.status = 'partial'
$invalidValidation = Test-GuidebotMissionSimulationRecord -Record $invalidRecord
Assert-True (-not $invalidValidation.Valid -and ($invalidValidation.Errors -join ' ') -match 'duplicate') `
    'duplicate level identities were not rejected'

Assert-True ((Get-GuidebotMissionAggregateStatus -Levels @()) -eq 'not_run') `
    'empty level arrays were rejected by the aggregate helper'
$emptyMission = [pscustomobject]@{
    game = 'd1'
    mission_filename = 'empty.msn'
    target_index = 0
    levels = @()
    status = 'failed'
    problems = @('could not mount HOG: unsupported')
}
$emptyRecord = New-GuidebotMissionSimulationRecord -Mission $emptyMission -Levels @()
Assert-True ($emptyRecord.status -eq 'failed' -and $emptyRecord.levels.Count -eq 0) `
    'empty metadata must not become a successful simulation'
Assert-True ($emptyRecord.problem -match 'could not mount HOG') 'metadata failure detail was lost'
Assert-True ((Test-GuidebotMissionSimulationRecord -Record $emptyRecord).Valid) `
    'empty failed mission record did not validate'
$emptyRoundTrip = ConvertTo-GuidebotNormalizedJsonText -Value $emptyRecord | ConvertFrom-Json
Assert-True ($emptyRoundTrip.levels -is [array] -and $emptyRoundTrip.levels.Count -eq 0) `
    'empty levels did not serialize as an array'
$emptyMission.problems = @()
Assert-True ((New-GuidebotMissionSimulationRecord -Mission $emptyMission -Levels @()).status -eq 'failed') `
    'empty metadata without an error must not report success'

# Exercise the actual finalization writer without launching any engine processes
$runnerPath = Join-Path $repoRoot 'android\helpers\regenerate_all_guidebot_simulations.ps1'
$runnerAst = [Management.Automation.Language.Parser]::ParseFile($runnerPath, [ref]$null, [ref]$null)
foreach ($functionName in @('Get-ExistingGuidebotLevelMap', 'Write-GuidebotSimulationFile', 'New-GuidebotNotRunResult', 'New-GuidebotInfrastructureErrorResult', 'Test-GuidebotExpectedProcessTimeout')) {
    $definition = $runnerAst.Find({
            param($node)
            $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $functionName
        }, $true)
    . ([scriptblock]::Create($definition.Extent.Text))
}
$missionRoot = Join-Path $repoRoot "android\temp\empty_simulation_$([guid]::NewGuid().ToString('N'))"
& (Join-Path $repoRoot 'android/helpers/retain-recent-artifacts.ps1') -Artifacts $missionRoot
New-Item -ItemType Directory -Path $missionRoot | Out-Null
$stablePath = Join-Path $missionRoot 'unchanged.simulation.json'
$legacyText = $json1.Replace('  ', "`t").Replace("`n", "`r`n")
[IO.File]::WriteAllText($stablePath, $legacyText, [Text.UTF8Encoding]::new($false))
$originalWriteTime = ([datetime]'2001-01-01T00:00:00Z').ToUniversalTime()
[IO.File]::SetLastWriteTimeUtc($stablePath, $originalWriteTime)
Write-GuidebotSimulationJson -Path $stablePath -Value $record
Assert-True ([IO.File]::ReadAllText($stablePath) -ceq $legacyText -and
    [IO.File]::GetLastWriteTimeUtc($stablePath) -eq $originalWriteTime) 'Equivalent simulation output must preserve file bytes and modification time'
Write-GuidebotSimulationJson -Path $stablePath -Value $partialRecord
Assert-True ([IO.File]::ReadAllText($stablePath) -ceq (ConvertTo-GuidebotNormalizedJsonText $partialRecord)) `
    'Changed simulation output must use the shared normalizer'
$Mode = 'Headless'
foreach ($size in 0, 1, 2) {
    $metadataPath = Join-Path $missionRoot "$size.json"
    $outputPath = Join-Path $missionRoot "$size.simulation.json"
    $value = if ($size) { , (@($emptyMission) * $size) } else { $emptyMission }
    [IO.File]::WriteAllText($metadataPath, (ConvertTo-Json -InputObject $value -Depth 20))
    Write-GuidebotSimulationFile -MetadataFile (Get-Item -LiteralPath $metadataPath) `
        -ResultsByIdentity @{} -Destination $outputPath
    $output = [IO.File]::ReadAllText($outputPath) | ConvertFrom-CompatibleJsonValue
    Assert-True (($output -is [array]) -eq ($size -gt 1)) 'finalization changed the single-mission record format'
    $written = @($output)
    Assert-True ($written.Count -eq [Math]::Max($size, 1)) 'finalization lost empty mission entries'
    foreach ($entry in $written) {
        Assert-True ($entry.status -eq 'failed' -and $entry.levels.Count -eq 0) 'finalization misreported empty metadata'
    }
}

# Collection publication must preserve other missions and refresh its snapshot on the next write
$collectionMissions = @(foreach ($index in @(0, 1)) {
        $entry = $mission.PSObject.Copy()
        $entry.target_index = $index
        $entry | Add-Member -NotePropertyName game -NotePropertyValue d2 -Force
        $entry
    })
$collectionMetadata = Join-Path $missionRoot 'collection.json'
$collectionOutput = Join-Path $missionRoot 'collection.simulation.json'
Write-GuidebotSimulationJson -Path $collectionMetadata -Value $collectionMissions
$collectionRecords = @(foreach ($entry in $collectionMissions) {
        $result = ConvertTo-GuidebotLevelSimulationResult -Mission $entry -Level $entry.levels[0] -EngineResult $engine
        New-GuidebotMissionSimulationRecord -Mission $entry -Levels @($result)
    })
Write-GuidebotSimulationJson -Path $collectionOutput -Value $collectionRecords
$untouched = ConvertTo-GuidebotNormalizedJsonText $collectionRecords[1]
$updated = $collectionRecords[0].levels[0].PSObject.Copy()
$updated.status = 'timeout'
Write-GuidebotSimulationFile -MetadataFile (Get-Item $collectionMetadata) -Destination $collectionOutput `
    -ResultsByIdentity @{ 'collection.json|0|1|fixture-1.rl2' = $updated }
Write-GuidebotSimulationFile -MetadataFile (Get-Item $collectionMetadata) -Destination $collectionOutput -ResultsByIdentity @{}
$published = @(ConvertFrom-CompatibleJsonItems -Json (Get-Content $collectionOutput -Raw))
Assert-True ($published.Count -eq 2 -and $published[0].levels[0].status -eq 'timeout') `
    'Repeated publication did not retain the latest collection result'
Assert-True ((ConvertTo-GuidebotNormalizedJsonText $published[1]) -ceq $untouched) `
    'Publishing one mission changed another mission in the collection'

$writeCollection = @{ MetadataFile = Get-Item $collectionMetadata; Destination = $collectionOutput; ResultsByIdentity = @{} }
$reject = @{ 'collection.json|0|fixture|1|fixture-1.rl2' = 'no_normal_exit' }
Write-GuidebotSimulationFile @writeCollection -RoutingExclusions $reject
$segregated = @(ConvertFrom-CompatibleJsonItems -Json (Get-Content $collectionOutput -Raw))
Assert-True ($segregated[0].status -eq 'excluded' -and $segregated[0].levels.Count -eq 0 -and
    $segregated[0].excluded_levels[0].exclusion_reason -eq 'no_normal_exit' -and
    $segregated[0].excluded_levels[0].status -eq 'timeout') 'An excluded mission lost its original diagnostic'
Assert-True ((ConvertTo-GuidebotNormalizedJsonText $segregated[1]) -ceq $untouched) 'A different target was excluded'
Write-GuidebotSimulationFile @writeCollection
$readmitted = @(ConvertFrom-CompatibleJsonItems -Json (Get-Content $collectionOutput -Raw))
Assert-True ($readmitted[0].levels[0].status -eq 'stale' -and $null -eq $readmitted[0].excluded_levels) `
    'A readmitted level reused an excluded simulation result'

$failureCases = @(
    @{ Text = 'Route engine infrastructure failure for fixture, exit -1073741819, log={0}'; Problem = 'Route engine infrastructure failure'; Exit = -1073741819 },
    @{ Text = 'Desktop route infrastructure failure for fixture, exit 1, log={0}'; Problem = 'Route engine infrastructure failure'; Exit = 1 },
    @{ Text = 'Route engine process timeout after 180 seconds for fixture, log={0}'; Problem = 'Route engine process timeout'; Timeout = 180 },
    @{ Text = 'Desktop route process timeout after 300 seconds for fixture, log={0}'; Problem = 'Route engine process timeout'; Timeout = 300 },
    @{ Text = 'Route engine could not start for fixture: missing {0}'; Problem = 'Route engine could not start' },
    @{ Text = 'Route engine result could not be read for fixture: invalid JSON in {0}'; Problem = 'Route engine result could not be read' },
    @{ Text = 'Could not stage mission at {0}'; Problem = 'Simulation setup or execution failed' }
)
foreach ($case in $failureCases) {
    $firstFailure = New-GuidebotInfrastructureErrorResult -Mission $mission -LevelRecord $mission.levels[0] `
        -Problem ($case.Text -f 'C:\workspace one\temp\20260904_174756\result.log')
    $secondFailure = New-GuidebotInfrastructureErrorResult -Mission $mission -LevelRecord $mission.levels[0] `
        -Problem ($case.Text -f '/different/workspace/temp/20260905_010000/result.log')
    Assert-True ((ConvertTo-GuidebotNormalizedJsonText $firstFailure) -ceq (ConvertTo-GuidebotNormalizedJsonText $secondFailure)) `
        'run-specific diagnostics changed the regression record'
    Assert-True ($firstFailure.problem -eq $case.Problem) 'failure category was lost'
    if ($case.ContainsKey('Exit')) { Assert-True ($firstFailure.exit_code -eq $case.Exit) 'native exit code was lost' }
    if ($case.ContainsKey('Timeout')) { Assert-True ($firstFailure.timeout_seconds -eq $case.Timeout) 'timeout budget was lost' }
}

# The known large-level timeout must not hide unrelated infrastructure failures
$uneasyIdentity = 'Uneasy4.json|0|0|Uneasy4.rl2'
$uneasyTimeout = "Route engine process timeout after 360 seconds for $uneasyIdentity, log=fixture.log"
Assert-True (Test-GuidebotExpectedProcessTimeout -Identity $uneasyIdentity -Problems @($uneasyTimeout)) `
    'Uneasy4 process timeout must be accepted'
Assert-True (Test-GuidebotExpectedProcessTimeout -Identity $uneasyIdentity -Problems @($uneasyTimeout, $uneasyTimeout)) `
    'Repeated Uneasy4 timeouts must be accepted'
foreach ($identity in @('Counterstrike.json|0|1|d2leva-1.rl2', 'Uneasy4.json|1|0|Uneasy4.rl2', 'Uneasy4.json|0|1|Uneasy4.rl2')) {
    Assert-True (-not (Test-GuidebotExpectedProcessTimeout -Identity $identity -Problems @($uneasyTimeout))) `
        'Timeout exception escaped the exact Uneasy4 level'
}
foreach ($problem in @('Route engine could not start', 'Route engine result could not be read', 'Route engine infrastructure failure for fixture, exit 1, log=fixture.log', 'Could not stage mission')) {
    Assert-True (-not (Test-GuidebotExpectedProcessTimeout -Identity $uneasyIdentity -Problems @($problem))) `
        'Uneasy4 non-timeout failure must remain fatal'
    Assert-True (-not (Test-GuidebotExpectedProcessTimeout -Identity $uneasyIdentity -Problems @($uneasyTimeout, $problem))) `
        'An accepted timeout must not hide a different failure on a repeat'
}
Assert-True (-not (Test-GuidebotExpectedProcessTimeout -Identity $uneasyIdentity -Problems @())) `
    'Successful Uneasy4 runs must not be classified as expected timeouts'

# Escape timing is advisory and must not turn a physically confirmed route into a failure
foreach ($case in @(
        @{ Countdown = 0; Travel = 8; Warn = $true },
        @{ Countdown = -1; Travel = 8; Warn = $true },
        @{ Countdown = 0; Travel = 4; Warn = $false },
        @{ Countdown = 45; Travel = 50; Warn = $false },
        @{ Countdown = 45; Travel = 135; Warn = $false },
        @{ Countdown = 10; Travel = 40; Warn = $false },
        @{ Countdown = 45; Travel = 136; Warn = $true }
    )) {
    $escapeEngine = $engine.PSObject.Copy()
    $escapeEngine | Add-Member -NotePropertyName notes -NotePropertyValue @('invalid texture 999, 2 occurrences') -Force
    $escapeEngine | Add-Member -NotePropertyName reactor_escape -NotePropertyValue ([pscustomobject]@{
            countdown_seconds = $case.Countdown; simulated_seconds = $case.Travel; difficulty = 2
        }) -Force
    $escapeRecord = ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $escapeEngine
    Assert-True ($escapeRecord.status -eq 'ok') 'escape warning changed route completion status'
    Assert-True ($escapeRecord.notes[0] -eq 'invalid texture 999, 2 occurrences') 'escape warning lost the texture note'
    Assert-True (($escapeRecord.notes.Count -eq 2) -eq $case.Warn) 'escape warning threshold is incorrect'
    Assert-True ($escapeRecord.reactor_escape.simulated_seconds -eq $case.Travel) 'escape timing evidence was lost'
    $escapeEngine.status = 'timeout'
    $incompleteEscape = ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $escapeEngine
    Assert-True ($incompleteEscape.notes.Count -eq 1) 'incomplete navigation must not be treated as a proven escape duration'
}

$savedEngine = $engine.PSObject.Copy()
$savedEngine | Add-Member -NotePropertyName start_state -NotePropertyValue ([pscustomobject]@{ kind = 'saved_world' })
$rejected = $false
try {
    ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $savedEngine | Out-Null
} catch {
    if ($_.Exception.Message -ne 'Saved-world verification cannot be published as an authored-start regression') { throw }
    $rejected = $true
}
Assert-True $rejected 'saved-world result was accepted as a canonical regression'

$objectiveEngine = $engine.PSObject.Copy()
$objectiveEngine | Add-Member -NotePropertyName verification_goal -NotePropertyValue ([pscustomobject]@{ kind = 'key_pickup'; key = 'blue' })
$rejected = $false
try {
    ConvertTo-GuidebotLevelSimulationResult -Mission $mission -Level $mission.levels[0] -EngineResult $objectiveEngine | Out-Null
} catch {
    if ($_.Exception.Message -ne 'Objective-only verification cannot be published as a completed-mine regression') { throw }
    $rejected = $true
}
Assert-True $rejected 'key-only result was accepted as a completed mine'

Write-Host 'GuideBot simulation schema tests passed'
