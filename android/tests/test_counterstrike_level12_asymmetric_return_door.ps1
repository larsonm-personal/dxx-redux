# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 12 -NoBuild:$NoBuild -ExpectedObjectives @(
    'Shoot switch trigger 11',
    'blue key',
    'Shoot switch trigger 7',
    'gold key',
    'red key',
    'Boss robot',
    'Exit'
)
