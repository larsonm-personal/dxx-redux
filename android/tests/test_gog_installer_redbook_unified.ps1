#!/usr/bin/env pwsh
<#
.SYNOPSIS
  GOG Installer + Redbook regression test (unified launcher+game script).

.DESCRIPTION
  Pushes the selected D2 GOG installer variant to the emulator, then invokes
  run_test.ps1 with the unified JSONC script that handles both launcher setup
  and in-game verification.

  D2 variants covered by this wrapper:
  - game_data\gog installers\setup_descent_2_1.1_(16596).exe
  - game_data\gog installers\descent_2_enUS_1_0_51877.pkg

    Companion D1 regression targets:
  - game_data\gog installers\setup_descent_1.4a_(16596).exe
  - game_data\gog installers\descent_enUS_1_0_35122.pkg

  Note: The Mac and PC GOG installers appear to ship the same PC game data.
  The Mac package seems to wrap the DOS build rather than include original
  Mac-specific assets, which should keep the exe/pkg test paths mostly shared.

.PARAMETER GogInstallerPath
  Local path to the selected D2 GOG installer (.exe or .pkg). Defaults to the
  known location for the selected installer variant.

.PARAMETER InstallerVariant
  Which D2 installer variant to run: d2_windows_exe or d2_mac_pkg.

.PARAMETER SkipPush
  Skip pushing the selected installer (assumes it's already on the emulator).

.EXAMPLE
  .\test_gog_installer_redbook_unified.ps1
  .\test_gog_installer_redbook_unified.ps1 -InstallerVariant d2_mac_pkg
  .\test_gog_installer_redbook_unified.ps1 -SkipPush
#>
param(
    [Alias('GogExePath')]
    [string]$GogInstallerPath,
    [ValidateSet('d2_windows_exe', 'd2_mac_pkg')]
    [string]$InstallerVariant,
    [switch]$SkipPush,
    [int]$TimeoutSeconds = 300,
    [string]$Serial
)

$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\helpers\test_helpers.ps1"
. "$PSScriptRoot/../helpers/gog_installer_test.ps1"
Invoke-GogInstallerTest -Game d2 @PSBoundParameters
