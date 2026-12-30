# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 2 -NoBuild:$NoBuild -ExpectedObjectives @(
    'Shoot switch trigger 17',
    'Shoot switch trigger 23',
    'Open hidden door',
    'Shoot switch trigger 21',
    'red key',
    'Shoot switch trigger 19',
    'Fly-through trigger 20',
    'Shoot switch trigger 3',
    'Reactor',
    'Exit'
)
