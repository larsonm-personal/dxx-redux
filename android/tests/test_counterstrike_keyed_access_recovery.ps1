#!/usr/bin/env pwsh
# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 16 -NoBuild:$NoBuild -ExpectedObjectives @(
    'blue key',
    'Shoot switch trigger 3',
    'gold key',
    'Fly-through trigger 10',
    'Fly-through trigger 11',
    'Fly-through trigger 12',
    'red key',
    'Fly-through trigger 16',
    'Fly-through trigger 31',
    'Shoot switch trigger 22',
    'Fly-through trigger 13',
    'Fly-through trigger 15',
    'Fly-through trigger 14',
    'Boss robot',
    'Exit'
) -CheckRun {
    param($result, $log)
    if ($log -notmatch 'ROUTE-CONFIRM physical_target semantic=28 navigation=327 .* frontier_keyed=1' -or
        $log -notmatch 'ROUTE-CONFIRM flare wall=25 seg=327 side=5' -or
        $log -notmatch 'ROUTE-CONFIRM complete step=8 .* label=Fly-through trigger 13') {
        throw 'The access route must stop at the owned-key door, open it physically, and cross the return trigger'
    }
    $recoveries = @($result.objectives | Where-Object { $null -ne $_.access_for_route_step })
    if (($recoveries.trigger -join '|') -cne '16|31|22|13|15|14' -or @($recoveries | Where-Object access_for_route_step -ne 8).Count -ne 0) {
        throw 'The distinct access triggers must preserve the original boss objective'
    }
}
