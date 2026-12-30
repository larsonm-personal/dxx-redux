# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 6 -NoBuild:$NoBuild -ExpectedObjectives @(
    'blue key',
    'Fly-through trigger 0',
    'red key',
    'Reactor',
    'Exit'
) -CheckRun {
    param($result, $log)
    if ($log -notmatch 'ROUTE-CONFIRM incidental trigger=4 seg=184 side=5 ') {
        throw 'The route must cross trigger 4 on its way to the reactor'
    }
}
