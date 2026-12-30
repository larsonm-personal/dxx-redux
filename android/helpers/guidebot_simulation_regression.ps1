. (Join-Path $PSScriptRoot 'normalized_json_text.ps1')

$script:GuidebotSimulationSchema = 'dxx-guidebot-route-simulation-v1'
$script:GuidebotSimulationGeneration = 4
# Keep the fixed timestep and seed synchronized with route_confirmation.h
$script:GuidebotSimulationFixedHz = 60
$script:GuidebotSimulationSeed = 1
$script:GuidebotSimulationMinimumSeconds = 30
$script:GuidebotSimulationMaximumSeconds = 300
$script:GuidebotSimulationDistancePerSecond = 30.0
$script:GuidebotSimulationStatuses = @(
    'ok',
    'partial',
    'failed',
    'timeout',
    'unsupported',
    'route_mismatch',
    'nondeterministic',
    'infrastructure_error',
    'not_run',
    'stale'
)

function Get-GuidebotPropertyValue {
    param(
        [AllowNull()][object]$InputObject,
        [Parameter(Mandatory)][string]$Name,
        [AllowNull()][object]$Default = $null
    )

    if ($null -eq $InputObject) { return $Default }
    $property = $InputObject.PSObject.Properties[$Name]
    if ($null -eq $property -or $null -eq $property.Value) { return $Default }
    return $property.Value
}

function Get-GuidebotMissionEntries {
    param([Parameter(Mandatory)][string]$Path)

    $text = [IO.File]::ReadAllText($Path, [Text.Encoding]::UTF8)
    $value = $text | ConvertFrom-CompatibleJsonValue
    $entries = @($value)
    if ($entries.Count -eq 0 -or @($entries | Where-Object {
                $null -eq $_.PSObject.Properties['levels'] -or
                $null -eq $_.PSObject.Properties['mission_filename']
            }).Count -gt 0) {
        throw "Not a mission metadata JSON file: $Path"
    }
    return $entries
}

function Get-GuidebotRoutingExclusions {
    param(
        [Parameter(Mandatory)][string]$MetadataRoot,
        [string[]]$RelativePaths = @()
    )

    $python = Resolve-RegressionPythonCommand
    if (-not $python) { throw 'Python 3 is required to look up GuideBot routing exclusions' }
    $prefix = @($python.PrefixArguments)
    $data = & $python.Path @prefix -B (Join-Path $PSScriptRoot 'guidebot_routing_catalog.py') metadata-exclusions -- $MetadataRoot @RelativePaths
    if ($LASTEXITCODE -ne 0) { throw 'Could not verify the GuideBot routing exclusions' }
    $lookup = @{}
    foreach ($item in ($data | ConvertFrom-Json).PSObject.Properties) { $lookup[$item.Name] = $item.Value }
    return $lookup
}

function Get-GuidebotExclusionReason {
    param([hashtable]$Exclusions, [string]$RelativePath, [object]$Mission, [object]$LevelRecord)

    if (-not $Exclusions.Count) { return }
    $target = [int](Get-GuidebotPropertyValue $Mission 'target_index' 0)
    return $Exclusions["$RelativePath|$target|$($Mission.mission_filename)|$($LevelRecord.level_num)|$($LevelRecord.level_file)"]
}

function Get-GuidebotSimulationTimeLimitSeconds {
    param([Parameter(Mandatory)][object]$Level)

    $distance = [double](Get-GuidebotPropertyValue $Level 'travel_distance' 0)
    if ([double]::IsNaN($distance) -or [double]::IsInfinity($distance) -or $distance -lt 0) {
        $distance = 0
    }
    $seconds = $script:GuidebotSimulationMinimumSeconds +
    [Math]::Ceiling($distance / $script:GuidebotSimulationDistancePerSecond)
    return [int][Math]::Min($script:GuidebotSimulationMaximumSeconds, $seconds)
}

function ConvertTo-GuidebotRouteProjection {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][object]$Level
    )

    $steps = foreach ($step in @(Get-GuidebotPropertyValue -InputObject $Level -Name 'route_steps' -Default @())) {
        $projectedStep = [ordered]@{
            index = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'index' -Default -1)
            kind = [string](Get-GuidebotPropertyValue -InputObject $step -Name 'kind' -Default '')
            activation_kind = [string](Get-GuidebotPropertyValue -InputObject $step -Name 'activation_kind' -Default '')
            seg = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'seg' -Default -1)
            side = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'side' -Default -1)
            wall = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'wall' -Default -1)
            trigger = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'trigger' -Default -1)
            key = [string](Get-GuidebotPropertyValue -InputObject $step -Name 'key' -Default '')
            key_carrier_objnum = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'key_carrier_objnum' -Default -1)
        }
        $requiredWeapon = [string](Get-GuidebotPropertyValue -InputObject $step -Name 'required_weapon' -Default '')
        if ($requiredWeapon.Length -gt 0) { $projectedStep.required_weapon = $requiredWeapon }
        $projectedStep
    }
    return [ordered]@{
        mission_filename = [string](Get-GuidebotPropertyValue -InputObject $Mission -Name 'mission_filename' -Default '')
        target_index = [int](Get-GuidebotPropertyValue -InputObject $Mission -Name 'target_index' -Default 0)
        level_num = [int](Get-GuidebotPropertyValue -InputObject $Level -Name 'level_num' -Default 0)
        secret = [bool](Get-GuidebotPropertyValue -InputObject $Level -Name 'secret' -Default $false)
        level_file = [string](Get-GuidebotPropertyValue -InputObject $Level -Name 'level_file' -Default '')
        route_status = [string](Get-GuidebotPropertyValue -InputObject $Level -Name 'route_status' -Default '')
        route_steps = @($steps)
    }
}

function Get-GuidebotSha256 {
    param([Parameter(Mandatory)][string]$Text)

    $bytes = [Text.Encoding]::UTF8.GetBytes($Text)
    $algorithm = [Security.Cryptography.SHA256]::Create()
    try {
        return ([BitConverter]::ToString($algorithm.ComputeHash($bytes))).Replace('-', '')
    } finally {
        $algorithm.Dispose()
    }
}

function Get-GuidebotRouteInputHash {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][object]$Level
    )

    $projection = ConvertTo-GuidebotRouteProjection -Mission $Mission -Level $Level
    $json = $projection | ConvertTo-Json -Depth 20 -Compress
    return Get-GuidebotSha256 -Text $json
}

function Get-GuidebotExpectedObjectives {
    param([Parameter(Mandatory)][object]$Level)

    return @(
        foreach ($step in @(Get-GuidebotPropertyValue -InputObject $Level -Name 'route_steps' -Default @())) {
            $kind = [string](Get-GuidebotPropertyValue -InputObject $step -Name 'kind' -Default '')
            if ($kind -eq 'start') { continue }
            [pscustomobject][ordered]@{
                route_step_index = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'index' -Default -1)
                kind = $kind
                activation_kind = [string](Get-GuidebotPropertyValue -InputObject $step -Name 'activation_kind' -Default '')
                wall = [int](Get-GuidebotPropertyValue -InputObject $step -Name 'wall' -Default -1)
            }
        }
    )
}

function Test-GuidebotObjectiveProjectionMatch {
    param(
        [Parameter(Mandatory)][object]$Level,
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Actual,
        [switch]$AllowPrefix
    )

    $expected = @(Get-GuidebotExpectedObjectives -Level $Level)
    $expectedByIndex = @{}
    foreach ($expectedItem in $expected) { $expectedByIndex[[int]$expectedItem.route_step_index] = $expectedItem }
    $seen = @{}
    $nextExpected = 0
    foreach ($actualItem in $Actual) {
        $stepIndex = [int](Get-GuidebotPropertyValue $actualItem 'route_step_index' -1)
        if (-not $expectedByIndex.ContainsKey($stepIndex)) { return $false }
        $expectedItem = $expectedByIndex[$stepIndex]
        $restoredWall = Get-GuidebotPropertyValue $actualItem 'restores_switch_wall' $null
        $accessStep = Get-GuidebotPropertyValue $actualItem 'access_for_route_step' $null
        if ($null -ne $accessStep) {
            # Access work does not complete or replace the pending objective
            # A reclosed prerequisite can also refer back to an already completed step
            if ($null -ne $restoredWall -or [int]$accessStep -ne $stepIndex -or
                [string](Get-GuidebotPropertyValue $actualItem 'kind' '') -ne 'trigger' -or
                [int](Get-GuidebotPropertyValue $actualItem 'trigger' -1) -lt 0 -or
                [string](Get-GuidebotPropertyValue $actualItem 'activation_kind' '') -notin
                @('shoot_switch', 'fly_through_trigger', 'pass_through_trigger') -or
                $nextExpected -ge $expected.Count -or
                ($stepIndex -ne $expected[$nextExpected].route_step_index -and -not $seen.ContainsKey($stepIndex))) {
                return $false
            }
            continue
        }
        if ($null -ne $restoredWall) {
            # A certified recovery is additional work; the planned switch remains required
            if ($expectedItem.kind -ne 'trigger' -or $expectedItem.activation_kind -ne 'shoot_switch' -or
                $expectedItem.wall -lt 0 -or [int]$restoredWall -ne $expectedItem.wall -or
                [string](Get-GuidebotPropertyValue $actualItem 'kind' '') -ne 'trigger' -or
                [string](Get-GuidebotPropertyValue $actualItem 'activation_kind' '') -notin
                @('shoot_switch', 'fly_through_trigger', 'pass_through_trigger') -or
                $nextExpected -ge $expected.Count -or $stepIndex -ne $expected[$nextExpected].route_step_index) {
                return $false
            }
            continue
        }
        if ([string](Get-GuidebotPropertyValue $actualItem 'kind' '') -ne $expectedItem.kind -or
            [string](Get-GuidebotPropertyValue $actualItem 'activation_kind' '') -ne $expectedItem.activation_kind) {
            return $false
        }
        if ($seen.ContainsKey($stepIndex)) { continue }
        if ($nextExpected -ge $expected.Count -or $stepIndex -ne $expected[$nextExpected].route_step_index) {
            return $false
        }
        $seen[$stepIndex] = $true
        $nextExpected++
    }
    return $AllowPrefix -or $nextExpected -eq $expected.Count
}

function ConvertTo-GuidebotRngBoundary {
    param([AllowNull()][object]$Boundary)

    $simulation = Get-GuidebotPropertyValue $Boundary 'simulation'
    return [ordered]@{
        state = [uint32](Get-GuidebotPropertyValue $simulation 'state' 0)
        calls = [uint32](Get-GuidebotPropertyValue $simulation 'calls' 0)
    }
}

function ConvertTo-GuidebotObjectiveName {
    param([Parameter(Mandatory)][object]$Objective)

    $label = ([string](Get-GuidebotPropertyValue $Objective 'label' '')).Trim().ToLowerInvariant()
    if ($label -match '^shoot switch trigger (\d+)$') { return "switch $($Matches[1])" }
    if ($label -match '^fly-through trigger (\d+)$') { return "fly-through $($Matches[1])" }
    if ($label -match '^pass through trigger (\d+)$') { return "pass-through $($Matches[1])" }
    switch ($label) {
        'destroy blastable wall' { return 'blastable wall' }
        'boss robot' { return 'boss' }
        'open hidden door' { return 'hidden door' }
        default {
            if ($label) { return $label }
            return ([string](Get-GuidebotPropertyValue $Objective 'kind' 'objective')).ToLowerInvariant()
        }
    }
}

function ConvertTo-GuidebotLevelSimulationResult {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][object]$Level,
        [Parameter(Mandatory)][object]$EngineResult
    )
    if ($null -ne (Get-GuidebotPropertyValue $EngineResult 'start_state')) {
        throw 'Saved-world verification cannot be published as an authored-start regression'
    }
    if ($null -ne (Get-GuidebotPropertyValue $EngineResult 'verification_goal')) {
        throw 'Objective-only verification cannot be published as a completed-mine regression'
    }

    $engineStatus = [string](Get-GuidebotPropertyValue $EngineResult 'status' 'failed')
    $actualObjectives = @(Get-GuidebotPropertyValue $EngineResult 'objectives' @())
    $allowPrefix = $engineStatus -ne 'confirmed'
    $projectionMatches = Test-GuidebotObjectiveProjectionMatch -Level $Level -Actual $actualObjectives -AllowPrefix:$allowPrefix
    $status = switch ($engineStatus) {
        'confirmed' { 'ok' }
        'partial' { 'partial' }
        'timeout' { 'timeout' }
        'unsupported' { 'unsupported' }
        default { 'failed' }
    }
    if (-not $projectionMatches) { $status = 'route_mismatch' }
    $objectives = @(
        foreach ($objective in $actualObjectives) {
            [pscustomobject][ordered]@{
                n = ConvertTo-GuidebotObjectiveName -Objective $objective
                s = [int][Math]::Round(
                    [double](Get-GuidebotPropertyValue $objective 'seconds' 0),
                    0,
                    [MidpointRounding]::AwayFromZero
                )
            }
        }
    )
    $record = [ordered]@{
        level_num = [int](Get-GuidebotPropertyValue $Level 'level_num' 0)
        level_file = [string](Get-GuidebotPropertyValue $Level 'level_file' '')
        route_input_sha256 = Get-GuidebotRouteInputHash -Mission $Mission -Level $Level
        status = $status
        rng_start = ConvertTo-GuidebotRngBoundary (Get-GuidebotPropertyValue $EngineResult 'rng_start')
        objectives = $objectives
        total_frames = [uint32](Get-GuidebotPropertyValue $EngineResult 'frames' 0)
        rng_end = ConvertTo-GuidebotRngBoundary (Get-GuidebotPropertyValue $EngineResult 'rng_end')
    }
    $notes = @(Get-GuidebotPropertyValue $EngineResult 'notes' @())
    $escape = Get-GuidebotPropertyValue $EngineResult 'reactor_escape'
    if ($engineStatus -eq 'confirmed' -and $null -ne $escape) {
        $countdown = [double]$escape.countdown_seconds
        $travel = [double]$escape.simulated_seconds
        $record.reactor_escape = $escape
        # Completed simulation travel is not a shortest-path proof; flag only extreme mismatches
        if (($countdown -le 0 -and $travel -ge 5) -or
            ($countdown -gt 0 -and $travel -gt 3 * $countdown -and $travel -gt $countdown + 30)) {
            $notes += [string]::Format([Globalization.CultureInfo]::InvariantCulture,
                'Likely insufficient reactor escape time: simulated reactor-to-exit travel {0:0.0}s, countdown {1:0.0}s (difficulty {2}); countdown paused during route verification',
                $travel, $countdown, $escape.difficulty)
        }
    }
    if ($notes.Count) { $record.notes = $notes }
    if ($status -ne 'ok') {
        $problem = if (-not $projectionMatches) {
            'live objective sequence differs from route input'
        } else {
            [string](Get-GuidebotPropertyValue $EngineResult 'problem' $engineStatus)
        }
        $record.problem = $problem
    }
    return [pscustomobject]$record
}

function Get-GuidebotMissionAggregateStatus {
    param([Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Levels)

    if ($Levels.Count -eq 0) { return 'not_run' }
    $statuses = @($Levels | ForEach-Object { [string]$_.status })
    if (@($statuses | Where-Object { $_ -ne 'ok' }).Count -eq 0) { return 'ok' }
    if (@($statuses | Where-Object { $_ -in @('ok', 'partial') }).Count -gt 0) { return 'partial' }
    if (@($statuses | Where-Object { $_ -eq 'not_run' }).Count -eq $statuses.Count) { return 'not_run' }
    if (@($statuses | Where-Object { $_ -eq 'stale' }).Count -eq $statuses.Count) { return 'stale' }
    return 'failed'
}

function New-GuidebotMissionSimulationRecord {
    param(
        [Parameter(Mandatory)][object]$Mission,
        [Parameter(Mandatory)][AllowEmptyCollection()][object[]]$Levels,
        [object[]]$ExcludedLevels = @()
    )

    $counts = [ordered]@{}
    foreach ($status in $script:GuidebotSimulationStatuses) {
        $count = @($Levels | Where-Object { $_.status -eq $status }).Count
        if ($count -gt 0) { $counts[$status] = $count }
    }
    $record = [ordered]@{
        schema = $script:GuidebotSimulationSchema
        mission_filename = [string](Get-GuidebotPropertyValue $Mission 'mission_filename' '')
        target_index = [int](Get-GuidebotPropertyValue $Mission 'target_index' 0)
    }
    if ([string](Get-GuidebotPropertyValue $Mission 'game' '') -eq 'd1') {
        $record.engine_mode = 'd1_in_d2'
    }
    $record.generation = $script:GuidebotSimulationGeneration
    $record.fixed_hz = $script:GuidebotSimulationFixedHz
    $record.seed = $script:GuidebotSimulationSeed
    $record.status = Get-GuidebotMissionAggregateStatus -Levels $Levels
    if ($Levels.Count -eq 0 -and $ExcludedLevels.Count -gt 0) {
        $record.status = 'excluded'
    } elseif ($Levels.Count -eq 0) {
        $record.status = 'failed'
        $details = @(Get-GuidebotPropertyValue $Mission 'problems' @()) -join '; '
        $record.problem = 'Mission metadata contains no levels' + $(if ($details) { ": $details" } else { '' })
    }
    $record.level_counts = [pscustomobject]$counts
    $record.levels = @($Levels)
    if ($ExcludedLevels.Count) { $record.excluded_levels = $ExcludedLevels }
    return [pscustomobject]$record
}

function ConvertTo-GuidebotNormalizedJsonText {
    param([Parameter(Mandatory)][object]$Value)

    if ($Value -is [array] -and $Value.Count -eq 0) { return ConvertTo-NormalizedJsonText -Text '[]' }
    return ConvertTo-NormalizedJsonText -Text ($Value | ConvertTo-Json -Depth 30)
}

function Write-GuidebotSimulationJson {
    param(
        [Parameter(Mandatory)][string]$Path,
        [Parameter(Mandatory)][object]$Value
    )

    $content = ConvertTo-GuidebotNormalizedJsonText -Value $Value
    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        $existing = [IO.File]::ReadAllText($Path)
        if ($existing -ceq $content) { return }
        try {
            if ((ConvertTo-NormalizedJsonText -Text $existing) -ceq $content) { return }
        } catch {
            # A complete regenerated record can replace malformed prior output
        }
    }
    $parent = Split-Path -Parent $Path
    if ($parent) { New-Item -ItemType Directory -Path $parent -Force | Out-Null }
    $temporaryPath = "$Path.$([Guid]::NewGuid().ToString('N')).tmp"
    try {
        [IO.File]::WriteAllText(
            $temporaryPath,
            $content,
            [Text.UTF8Encoding]::new($false)
        )
        Move-Item -LiteralPath $temporaryPath -Destination $Path -Force
    } finally {
        Remove-Item -LiteralPath $temporaryPath -Force -ErrorAction SilentlyContinue
    }
}

function Test-GuidebotMissionSimulationRecord {
    param(
        [Parameter(Mandatory)][object]$Record,
        [switch]$ThrowOnError
    )

    $errors = [Collections.Generic.List[string]]::new()
    if ([string](Get-GuidebotPropertyValue $Record 'schema' '') -ne $script:GuidebotSimulationSchema) {
        $errors.Add('invalid schema')
    }
    $levels = @(Get-GuidebotPropertyValue $Record 'levels' @())
    $excluded = @(Get-GuidebotPropertyValue $Record 'excluded_levels' @())
    foreach ($level in $levels) {
        if ($level.PSObject.Properties['exclusion_reason']) { $errors.Add('eligible level has an exclusion reason') }
    }
    foreach ($level in $excluded) {
        if (-not (Get-GuidebotPropertyValue $level 'exclusion_reason' '')) { $errors.Add('missing exclusion reason') }
    }
    $identities = @{}
    foreach ($level in ($levels + $excluded)) {
        $identity = "$(Get-GuidebotPropertyValue $level 'level_num' 0)|$(Get-GuidebotPropertyValue $level 'level_file' '')"
        if ($identities.ContainsKey($identity)) { $errors.Add("duplicate level identity $identity") }
        $identities[$identity] = $true
        $status = [string](Get-GuidebotPropertyValue $level 'status' '')
        if ($status -notin $script:GuidebotSimulationStatuses) { $errors.Add("unknown level status $status") }
        $previous = -1.0
        foreach ($objective in @(Get-GuidebotPropertyValue $level 'objectives' @())) {
            $name = [string](Get-GuidebotPropertyValue $objective 'n' '')
            $seconds = Get-GuidebotPropertyValue $objective 's' -1
            if (-not $name) { $errors.Add("empty objective name for $identity") }
            if ([double]$seconds -ne [Math]::Truncate([double]$seconds)) {
                $errors.Add("noninteger objective seconds for $identity")
            }
            if ([double]$seconds -lt $previous) { $errors.Add("nonmonotonic objective seconds for $identity") }
            $previous = [double]$seconds
        }
    }
    $expectedAggregate = Get-GuidebotMissionAggregateStatus -Levels $levels
    if ($levels.Count -eq 0 -and $excluded.Count) {
        $expectedAggregate = 'excluded'
    } elseif ($levels.Count -eq 0 -and [string](Get-GuidebotPropertyValue $Record 'problem' '')) {
        $expectedAggregate = 'failed'
    }
    if ([string](Get-GuidebotPropertyValue $Record 'status' '') -ne $expectedAggregate) {
        $errors.Add('mission aggregate status does not match levels')
    }
    if ($ThrowOnError -and $errors.Count -gt 0) { throw ($errors -join '; ') }
    return [pscustomobject]@{ Valid = $errors.Count -eq 0; Errors = @($errors) }
}
