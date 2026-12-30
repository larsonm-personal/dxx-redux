# TEST-SUPPORT: owner=test_guidebot_route_regressions
param([switch]$NoBuild)

$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'counterstrike_route.ps1') -Level 24 -NoBuild:$NoBuild -ExpectedObjectives @(
    'blue key',
    'Shoot switch trigger 6',
    'gold key',
    'Shoot switch trigger 0',
    'red key',
    'Boss robot',
    'Exit'
)
