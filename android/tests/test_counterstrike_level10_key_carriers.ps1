# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 10 -NoBuild:$NoBuild -ExpectedObjectives @(
    'Destroy robot carrying blue key',
    'Destroy robot carrying gold key',
    'Destroy robot carrying red key',
    'Shoot switch trigger 18',
    'Fly-through trigger 1',
    'Shoot switch trigger 25',
    'Reactor',
    'Exit'
) -CheckRun {
    param($result, $log)
    $access = @($result.objectives | Where-Object { $null -ne $_.access_for_route_step })
    if ($access.Count -ne 1 -or $access[0].trigger -ne 1 -or $access[0].access_for_route_step -ne 5) {
        throw 'Trigger 1 must give access to switch 25 without replacing it'
    }
}
