# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 17 -NoBuild:$NoBuild -ExpectedObjectives @(
    'Destroy robot carrying blue key',
    'gold key',
    'Fly-through trigger 14',
    'Shoot switch trigger 16',
    'red key',
    'Pass through trigger 22',
    'Reactor',
    'Exit'
)
