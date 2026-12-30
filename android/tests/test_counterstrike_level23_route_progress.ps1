# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 23 -NoBuild:$NoBuild -ExpectedObjectives @(
    'Fly-through trigger 10',
    'Shoot switch trigger 8',
    'blue key',
    'gold key',
    'red key',
    'Fly-through trigger 5',
    'Pass through trigger 3',
    'Pass through trigger 4',
    'Pass through trigger 17',
    'Fly-through trigger 1',
    'Pass through trigger 6',
    'Reactor',
    'Exit'
) -CheckRun {
    param($result, $log)
    if ($log -notmatch 'ROUTE-CONFIRM verified switch shot .* wall=84\b') {
        throw 'The pilot must hit switch 8 through the available firing lane'
    }
}
