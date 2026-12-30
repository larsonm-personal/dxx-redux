#!/usr/bin/env pwsh
<#
.SYNOPSIS
  D1 GOG installer regression test (unified launcher+game script).

.DESCRIPTION
  Pushes the selected D1 GOG installer variant to the emulator, then invokes
  run_test.ps1 with the unified JSONC script that handles both launcher import
  verification and the in-game D1 level-load checks.

  D1 variants covered by this wrapper:
  - game_data\gog installers\setup_descent_1.4a_(16596).exe
  - game_data\gog installers\descent_enUS_1_0_35122.pkg

  Companion D2 regression still targets:
  - game_data\gog installers\setup_descent_2_1.1_(16596).exe
  - game_data\gog installers\descent_2_enUS_1_0_51877.pkg

  Note: The Mac and PC GOG installers appear to ship the same PC game data.
  The Mac package seems to wrap the DOS build rather than include original
  Mac-specific assets, which keeps the D1 exe/pkg test paths unified.

.PARAMETER GogInstallerPath
  Local path to the selected D1 GOG installer (.exe or .pkg). Defaults to the
  known location for the selected installer variant.

.PARAMETER InstallerVariant
  Which D1 installer variant to run: d1_windows_exe or d1_mac_pkg.

.PARAMETER SkipPush
  Skip pushing the selected installer (assumes it's already on the emulator).

.EXAMPLE
  .\test_gog_installer_d1_unified.ps1
  .\test_gog_installer_d1_unified.ps1 -InstallerVariant d1_mac_pkg
  .\test_gog_installer_d1_unified.ps1 -SkipPush
#>
param(
    [Alias('GogExePath')]
    [string]$GogInstallerPath,
    [ValidateSet('d1_windows_exe', 'd1_mac_pkg')]
    [string]$InstallerVariant,
    [switch]$SkipPush,
    [int]$TimeoutSeconds = 300,
    [string]$Serial
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\helpers\test_helpers.ps1"
. "$PSScriptRoot/../helpers/gog_installer_test.ps1"
Invoke-GogInstallerTest -Game d1 @PSBoundParameters
