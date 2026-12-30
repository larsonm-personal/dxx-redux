#!/usr/bin/env pwsh
# test_dual_emu.ps1 -- Interactive dual-emulator multiplayer test setup.
#
# Launches two emulators, installs APK + game data, starts the matchmaking
# server, and then presents a menu to optionally configure Docker NAT
# simulation. Uses emulator 36.5+ shared Wi-Fi (no relay needed).
# Waits for manual testing when ready.
#
# Usage:
#   .\test_dual_emu.ps1                   # full build + launch
#   .\test_dual_emu.ps1 -NoBuild          # skip gradle + cargo builds
#   .\test_dual_emu.ps1 -NoData           # skip game data push
#   .\test_dual_emu.ps1 -KillOnExit       # stop emulators started by this run

param(
    [switch]$NoBuild,
    [switch]$NoData,
    [switch]$KillOnExit
)

& (Join-Path $PSScriptRoot 'test_dual_emu_setup.ps1') @PSBoundParameters -InteractiveNat
