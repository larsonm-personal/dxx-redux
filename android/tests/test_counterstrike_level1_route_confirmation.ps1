# TEST-SUPPORT: owner=test_guidebot_route_regressions
param(
    [switch] $NoBuild,
    [string] $OutputRoot,
    [string] $HeadlessExecutable,
    [string] $HogDir,
    [string] $MissionMetadataRoot
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$runner = Join-Path $repoRoot 'android\helpers\regenerate_all_guidebot_simulations.ps1'
. (Join-Path $PSScriptRoot 'guidebot_navigation_host.ps1')

if ($OutputRoot) {
    $OutputRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputRoot)
    if (Test-Path -LiteralPath $OutputRoot) { throw "Route test needs a fresh output directory: $OutputRoot" }
} else {
    $OutputRoot = Join-Path $repoRoot "android/temp/counterstrike_level_1/run_$(Get-Date -Format 'yyyyMMdd_HHmmss_fff')"
    & (Join-Path $repoRoot 'android/helpers/retain-recent-artifacts.ps1') -Artifacts $OutputRoot
}

# Both player flights reuse the campaign that the route runner opened
$stage = $null
try {
    if (-not $HogDir) {
        $stage = New-GuidebotNavigationData -RepoRoot $repoRoot -OutputRoot $OutputRoot
        $HogDir = $stage
    }
    & $runner -Mode Headless -MissionJson Counterstrike.json -Level 1 -Repeat 2 -MaxParallel 1 `
        -OutputRoot $OutputRoot -NoBuild:$NoBuild -HeadlessExecutable $HeadlessExecutable `
        -HogDir $HogDir -MissionMetadataRoot $MissionMetadataRoot

    $resultFile = Get-ChildItem -LiteralPath (Join-Path $outputRoot 'results') `
        -Filter '*_run_1.json' -File | Select-Object -First 1
    $logFile = Get-ChildItem -LiteralPath (Join-Path $outputRoot 'logs') `
        -Filter '*_run_1.log' -File | Select-Object -First 1
    if (-not $resultFile -or -not $logFile) {
        throw 'Counterstrike level 1 route artifacts are missing'
    }

    $result = Get-Content -LiteralPath $resultFile.FullName -Raw | ConvertFrom-Json
    $log = Get-Content -LiteralPath $logFile.FullName -Raw
    if ($result.status -ne 'confirmed' -or @($result.objectives).Count -ne 3) {
        throw "Counterstrike level 1 route was not confirmed: status=$($result.status) objectives=$(@($result.objectives).Count)"
    }
    $reactor = @($result.objectives | Where-Object { $_.label -eq 'Reactor' })[0]
    $exit = @($result.objectives | Where-Object { $_.label -eq 'Exit' })[0]
    if (-not $reactor -or -not $exit -or
        ([int] $exit.frame - [int] $reactor.frame) -ge 180) {
        throw "Counterstrike level 1 paused before its exit: reactor=$($reactor.frame) exit=$($exit.frame)"
    }
    if ($log -notmatch 'ROUTE-CONFIRM flare wall=\d+ seg=120' -or
        $log -notmatch 'ROUTE-CONFIRM extend_frontier attempt=1 actor_seg=120 semantic=159 navigation=159') {
        throw 'Counterstrike level 1 did not flare and immediately route through its red-door frontier'
    }

    Write-Host "Counterstrike level 1 route confirmation passed: frames=$($result.frames)"

    $launch = Get-Content -LiteralPath ($resultFile.FullName + '.launch.json') -Raw | ConvertFrom-Json
    $dataIndex = [array]::IndexOf($launch.arguments, '-hogdir')
    if ($dataIndex -lt 0) { throw 'Counterstrike route launch receipt has no base data directory' }

    $flight = @{}
    foreach ($mode in 'ordinary', 'zero-thrust') {
        $directory = Join-Path $OutputRoot "player-flight-$mode"
        $user = Join-Path $directory 'user'
        $receipt = Join-Path $directory 'result.json'
        New-Item -ItemType Directory -Path $user -Force | Out-Null
        $arguments = @('-hogdir', $launch.arguments[$dataIndex + 1], '-mission', 'd2', '-level', '1',
            '-route-confirm-player-flight', '-route-confirm-timeout-seconds', '4',
            '-route-confirm-user-dir', $user, '-route-confirm-json-out', $receipt)
        if ($mode -eq 'zero-thrust') { $arguments += '-route-confirm-zero-thrust' }
        $expectedExit = if ($mode -eq 'ordinary') { 0 } else { 2 }
        Invoke-GuidebotNavigationProcess -Exe $launch.executable -Arguments $arguments -RepoRoot $directory `
            -LogPath (Join-Path $directory 'engine.log') -TimeoutSeconds 60 -ExpectedExitCode $expectedExit
        $flight[$mode] = Get-Content -LiteralPath $receipt -Raw | ConvertFrom-Json
    }
} finally {
    if ($stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
}

$positive = $flight.ordinary
$negative = $flight['zero-thrust']
$crossing = $positive.player_crossing
$goal = $positive.verification_goal
if ($positive.status -ne 'confirmed' -or $positive.method.actor -ne 'player' -or
    $positive.method.execution -ne 'ordinary_input' -or $positive.method.zero_thrust -or
    !$crossing -or $crossing.frame -ne $positive.frames -or
    $crossing.from_segment -ne $goal.from_segment -or $crossing.side -ne $goal.side -or
    $crossing.to_segment -ne $goal.to_segment -or $crossing.from_segment -eq $crossing.to_segment -or
    $positive.last_actor_state.segment -ne $crossing.to_segment -or $positive.route_confirmation) {
    throw 'A physical player crossing must bind the planned directional portal, native actor and exit frame'
}
if ($negative.status -ne 'timeout' -or !$negative.method.zero_thrust -or
    $negative.player_crossing -or $negative.route_confirmation -or
    $negative.seed -ne $positive.seed -or $negative.difficulty -ne $positive.difficulty -or
    ($negative.start_state | ConvertTo-Json -Compress) -ne ($positive.start_state | ConvertTo-Json -Compress) -or
    ($negative.verification_goal | ConvertTo-Json -Compress) -ne ($goal | ConvertTo-Json -Compress)) {
    throw 'Zero thrust from the same authored start and plan must not earn a player crossing'
}
Write-Host "Counterstrike player crossing passed with a matched zero-thrust control: frame=$($crossing.frame)"
