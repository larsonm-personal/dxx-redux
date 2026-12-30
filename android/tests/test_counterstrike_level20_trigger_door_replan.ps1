# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 20 -NoBuild:$NoBuild -ExpectedObjectives @(
    'blue key',
    'Shoot switch trigger 18',
    'Fly-through trigger 16',
    'Fly-through trigger 15',
    'Shoot switch trigger 18',
    'Shoot switch trigger 12',
    'Fly-through trigger 35',
    'Shoot switch trigger 34',
    'red key',
    'Boss robot',
    'Exit'
) -CheckRun {
    param($result, $log)
    if ($log -notmatch 'ROUTE-CONFIRM replan crossed path closure trigger=19 ') {
        throw 'The pilot must replan after trigger 19 closes the crossing'
    }
}
