#!/usr/bin/env pwsh
# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 5 -NoBuild:$NoBuild -ExpectedObjectives @(
    'blue key',
    'Fly-through trigger 9',
    'Shoot switch trigger 11',
    'red key',
    'Shoot switch trigger 15',
    'Shoot switch trigger 15',
    'Fly-through trigger 6',
    'Reactor',
    'Exit'
) -CheckRun {
    param($result, $log)
    if ($log -notmatch 'ROUTE-CONFIRM implicit step=5 .* label=Shoot switch trigger 15' -or
        $log -notmatch 'ROUTE-CONFIRM replan crossed path closure trigger=14' -or
        $log -notmatch 'ROUTE-CONFIRM verified switch shot .* wall=142') {
        throw 'The test must record the initial open state, replan after closure, and physically hit the recovery switch'
    }
    $recoveries = @($result.objectives | Where-Object { $null -ne $_.access_for_route_step })
    if ($recoveries.Count -ne 1 -or $recoveries[0].trigger -ne 15 -or $recoveries[0].access_for_route_step -ne 5) {
        throw 'The opening switch must be recorded as access work for the pending crossing'
    }
}
