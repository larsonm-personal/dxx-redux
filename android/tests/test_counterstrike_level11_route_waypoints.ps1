# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 11 -NoBuild:$NoBuild -ExpectedObjectives @(
    'blue key',
    'Shoot switch trigger 4',
    'gold key',
    'Shoot switch trigger 10',
    'Shoot switch trigger 38',
    'red key',
    'Shoot switch trigger 14',
    'Shoot switch trigger 13',
    'Reactor',
    'Fly-through trigger 24',
    'Exit'
)
