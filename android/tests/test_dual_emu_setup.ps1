#!/usr/bin/env pwsh
# test_dual_emu_setup.ps1 -- Launch two Android emulators with full
# multiplayer infrastructure ready for manual testing.
#
# Sets up: APK install, game data push, matchmaking server, and app
# launch on both emulators. Uses emulator 36.5+ shared Wi-Fi for
# direct LAN connectivity (no relay or port redirections needed).
#
# Usage:
#   .\test_dual_emu_setup.ps1                          # full build + launch
#   .\test_dual_emu_setup.ps1 -NoBuild                 # skip gradle + cargo builds
#   .\test_dual_emu_setup.ps1 -NoData                  # skip game data push
#   .\test_dual_emu_setup.ps1 -NoServer                # skip matchmaking server
#   .\test_dual_emu_setup.ps1 -KillOnExit              # stop emulators started by this run
#   .\test_dual_emu_setup.ps1 -InteractiveNat         # show the NAT menu from test_dual_emu.ps1

param(
    [switch]$NoBuild,
    [switch]$NoData,
    [switch]$NoServer,
    [switch]$InteractiveNat,
    [switch]$KillOnExit
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

. (Join-Path $PSScriptRoot '../helpers/test_helpers.ps1')

$EMU1_SERIAL = $PRIMARY_EMULATOR_SERIAL
$EMU2_SERIAL = $SECONDARY_EMULATOR_SERIAL
$avds = [ordered]@{ $EMU1_SERIAL = $PRIMARY_AVD_NAME; $EMU2_SERIAL = $SECONDARY_AVD_NAME }
$ownedEmulatorSerials = [Collections.Generic.List[string]]::new()
$script:serverProcess = $null
$dockerNatActive = $false

$script:LogFile = Join-Path $REPO_ROOT "temp\dual_emu_log.txt"
New-Item -Path (Join-Path $REPO_ROOT "temp") -ItemType Directory -Force -ErrorAction SilentlyContinue | Out-Null
try { [IO.File]::WriteAllText($script:LogFile, [Environment]::NewLine, [Text.UTF8Encoding]::new($false)) } catch {}

function Read-NumberedChoice {
    param(
        [string]$Prompt,
        [int]$OptionCount,
        [int]$DefaultChoice = 1
    )

    while ($true) {
        $choice = Read-Host $Prompt
        if ([string]::IsNullOrWhiteSpace($choice)) {
            return $DefaultChoice
        }

        $selected = 0
        if ([int]::TryParse($choice, [ref]$selected) -and $selected -ge 1 -and $selected -le $OptionCount) {
            return $selected
        }

        Write-Status "Enter a number between 1 and $OptionCount" "Yellow"
    }
}

$NAT_PRESETS = @(
    @{ Label = "No NAT simulation (direct STUN)"; NatA = $null; NatB = $null }
    @{ Label = "Full-cone <-> Full-cone"; NatA = "full-cone"; NatB = "full-cone" }
    @{ Label = "Full-cone <-> Symmetric"; NatA = "full-cone"; NatB = "symmetric" }
    @{ Label = "Port-restricted <-> Symmetric"; NatA = "port-restricted"; NatB = "symmetric" }
    @{ Label = "Symmetric <-> Symmetric (relay only)"; NatA = "symmetric"; NatB = "symmetric" }
    @{ Label = "Full-cone <-> Port-restricted"; NatA = "full-cone"; NatB = "port-restricted" }
    @{ Label = "Port-restricted <-> Port-restricted"; NatA = "port-restricted"; NatB = "port-restricted" }
    @{ Label = "Symmetric-seq <-> Symmetric-seq"; NatA = "symmetric-seq"; NatB = "symmetric-seq" }
)

function Show-NatMenu {
    Write-Host ""
    Write-Host "=== NAT Simulation Mode ===" -ForegroundColor Cyan
    Write-Host ""
    for ($i = 0; $i -lt $NAT_PRESETS.Count; $i++) {
        $p = $NAT_PRESETS[$i]
        $tag = if ($p.NatA) { "[$($p.NatA) / $($p.NatB)]" } else { "[direct]" }
        Write-Host "  $($i + 1)) $($p.Label)  $tag"
    }
    Write-Host ""
    $idx = Read-NumberedChoice -Prompt "Select NAT mode (1-$($NAT_PRESETS.Count))" -OptionCount $NAT_PRESETS.Count
    return $NAT_PRESETS[$idx - 1]
}

function Start-ManualMatchmakingServer {
    Write-Status "--- Starting matchmaking server ---" "White"
    $serverDir = Join-Path $REPO_ROOT 'server'
    $release = Join-RegressionPath $serverDir 'target' 'release'
    if (-not $NoBuild) {
        Write-Status "  Building matchmaking server..."
        $manifest = Join-Path $serverDir 'Cargo.toml'
        $buildOut = & cargo build --release --manifest-path $manifest 2>&1
        if ($LASTEXITCODE -ne 0) {
            $buildOut | Select-Object -Last 10 | ForEach-Object { Write-Status "  $_" "Yellow" }
            throw 'Matchmaking server build failed'
        }
    }
    $serverBin = Resolve-RegressionBuildTool -Directory $release -BaseName 'dxx-matchmaking'
    if (-not $serverBin) { throw 'No release server found. Run without -NoBuild or build first.' }

    $serverLog = Join-Path $REPO_ROOT "temp\server.log"
    $serverErr = Join-Path $REPO_ROOT "temp\server_err.log"
    $serverEnv = @{
        SKIP_GPGS_VERIFY  = "true"
        RUST_LOG          = "info"
        # Emulators access host at 10.0.2.2; relay listens on 0.0.0.0:9001
        RELAY_PUBLIC_ADDR = "10.0.2.2:9001"
        LOG_DIR           = (Join-Path $REPO_ROOT "temp")
    }
    if (-not $InteractiveNat) {
        # Generate a self-signed TLS cert so the server can serve wss://
        # (the Android client always connects via wss:// to private IPs)
        $tlsDir = Join-Path $REPO_ROOT "temp\tls"
        New-Item -Path $tlsDir -ItemType Directory -Force -ErrorAction SilentlyContinue | Out-Null
        $tlsCert = Join-Path $tlsDir "server.crt"
        $tlsKey = Join-Path $tlsDir "server.key"
        if (-not (Test-Path $tlsCert) -or -not (Test-Path $tlsKey)) {
            Write-Status "  Generating self-signed TLS certificate..."
            $opensslExe = Resolve-RegressionOpenSslTool -DepBase $DEP_BASE
            & $opensslExe req -x509 -newkey rsa:2048 -keyout $tlsKey -out $tlsCert `
                -days 365 -nodes -subj "/CN=localhost" 2>&1 | Out-Null
            if (-not (Test-Path $tlsCert) -or -not (Test-Path $tlsKey)) {
                Write-Status "  WARNING: Failed to generate TLS cert, server will run without TLS" "Yellow"
            } else {
                Write-Status "  TLS cert generated" "Green"
            }
        }

        if ((Test-Path $tlsCert) -and (Test-Path $tlsKey)) {
            $serverEnv["TLS_CERT_PATH"] = $tlsCert
            $serverEnv["TLS_KEY_PATH"] = $tlsKey
        }
    }

    # Pass the test settings to the child only, even if startup fails
    $previous = @{}
    try {
        foreach ($kv in $serverEnv.GetEnumerator()) {
            $previous[$kv.Key] = [Environment]::GetEnvironmentVariable($kv.Key)
            [Environment]::SetEnvironmentVariable($kv.Key, $kv.Value)
        }
        $script:serverProcess = Start-Process -FilePath $serverBin `
            -WorkingDirectory $serverDir `
            -PassThru -NoNewWindow `
            -RedirectStandardOutput $serverLog `
            -RedirectStandardError $serverErr
    } finally {
        # Use the Env provider so a missing variable stays absent
        foreach ($key in $previous.Keys) {
            Set-Item -LiteralPath "Env:$key" -Value $previous[$key]
        }
    }
    if (-not (Wait-MatchmakingServer -Process $script:serverProcess)) {
        throw 'Server did not start on port 9000. See temp/server_err.log'
    }
}

function Show-ManualEmulatorCommands {
    Write-Status ""
    Write-Status "========================================" "White"
    Write-Status "  Dual emulator setup complete" "Green"
    Write-Status "========================================" "White"
    Write-Status ""
    Write-Status "Emulators:" "White"
    Write-Status "  EMU1: $EMU1_SERIAL ($PRIMARY_AVD_NAME) -- Player 1 / Host"
    Write-Status "  EMU2: $EMU2_SERIAL ($SECONDARY_AVD_NAME) -- Player 2 / Joiner"
    Write-Status ""
    Write-Status "Network (emulator 36.5+ shared Wi-Fi, no relay needed):" "White"
    if (-not $NoServer) {
        Write-Status "  Matchmaking server: 10.0.2.2:9000 (PID $($script:serverProcess.Id))"
        Write-Status "  Server relay: 10.0.2.2:9001 (UDP)"
        Write-Status "  Server log: temp\server.log / temp\server_err.log"
    }
    Write-Status ""
    if ($NoServer) {
        Write-Status "LAN manual connection (shared Wi-Fi):" "White"
        Write-Status "  EMU1: Start New Multiplayer Game (host)" "Gray"
        Write-Status "  EMU2: Join Game > scan LAN or enter host's wlan0 IP" "Gray"
    } else {
        Write-Status "Quick test commands:" "White"
        Write-Status '  # Connect both to server:' "Gray"
        Write-Status "  adb -s $EMU1_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command set_callsign --es callsign Host" "Gray"
        Write-Status "  adb -s $EMU1_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command connect" "Gray"
        Write-Status "  adb -s $EMU2_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command set_callsign --es callsign Join" "Gray"
        Write-Status "  adb -s $EMU2_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command connect" "Gray"
        Write-Status '  # Create lobby + join:' "Gray"
        Write-Status "  adb -s $EMU1_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command create_lobby --es game d2 --es mission d2 --es mode anarchy" "Gray"
        Write-Status "  adb -s $EMU2_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command refresh_lobbies" "Gray"
        Write-Status "  adb -s $EMU2_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command join_first_lobby" "Gray"
        Write-Status '  # Start game (server relay on port 9001 handles routing):' "Gray"
        Write-Status "  adb -s $EMU1_SERIAL shell am broadcast -a com.dxxredux.MP_COMMAND --es command start_game" "Gray"
        Write-Status ""
        Write-Status '  # Run existing multiplayer test:' "Gray"
        Write-Status "  .\test_mp.ps1 -SkipBuild" "Gray"
    }
    if ($dockerNatActive) {
        Write-Status "  NAT A ($($natPreset.NatA)): 10.0.2.2:13478/13479 -> STUN :3478/:3479"
        Write-Status "  NAT B ($($natPreset.NatB)): 10.0.2.2:23478/23479 -> STUN :3478/:3479"
        Write-Status ""
        Write-Status '  # View Docker NAT logs:' "Gray"
        Write-Status "  docker compose -f android\docker\nat-testbed\docker-compose.yml logs -f" "Gray"
        Write-Status '  # Switch NAT mode (re-run from menu):' "Gray"
        Write-Status "  .\android\tests\test_dual_emu.ps1 -NoBuild -NoData" "Gray"
    }
}

Write-Status "=== Dual Emulator Launch ===" "White"
if (-not $NoServer -and (Test-MatchmakingServer)) {
    throw "Port 9000 is already in use. Stop its server before starting this setup"
}

try {
    Initialize-EmulatorPair -AvdMap $avds -Started $ownedEmulatorSerials -NoBuild:$NoBuild -NoData:$NoData
    if (-not $NoServer) { Start-ManualMatchmakingServer }

    Write-Status "--- Launching app on both emulators ---" "White"
    foreach ($serial in $avds.Keys) {
        if (-not (Start-SetupActivity -Serial $serial)) {
            Write-Status "  ${serial}: setup screen not confirmed (app may still be loading)" "Yellow"
        }
    }

    if ($InteractiveNat) {
        $natPreset = Show-NatMenu
        if ($natPreset.NatA) {
            $dockerNatActive = Start-DockerNat -NatA $natPreset.NatA -NatB $natPreset.NatB
            if ($dockerNatActive) {
                Send-MpCommand -Serial $EMU1_SERIAL -Command 'stun_override' -Extras @('--es', 'addrs', '10.0.2.2:13478,10.0.2.2:13479')
                Send-MpCommand -Serial $EMU2_SERIAL -Command 'stun_override' -Extras @('--es', 'addrs', '10.0.2.2:23478,10.0.2.2:23479')
            } else {
                Write-Status 'Continuing without NAT simulation' 'Yellow'
            }
        }
    }

    Show-ManualEmulatorCommands
    Read-Host 'Press Ctrl+C or Enter to exit'
} finally {
    Write-Status "Cleaning up..." "White"
    if ($dockerNatActive) {
        foreach ($serial in $avds.Keys) {
            try { Send-MpCommand -Serial $serial -Command 'stun_override_clear' } catch { Write-Warning $_ }
        }
        try { Stop-DockerNat } catch { Write-Warning $_ }
    }
    if ($script:serverProcess) { Stop-MatchmakingServer -Process $script:serverProcess }
    if ($KillOnExit) {
        foreach ($serial in $ownedEmulatorSerials) {
            try { Stop-ManagedEmulator -Serial $serial | Out-Null } catch { Write-Warning $_ }
        }
    }
}
Write-Status "Done" "Green"
