#!/usr/bin/env pwsh

param(
    [string]$MissionZip = "",
    [ValidateSet("d1", "d2")]
    [string]$Game = "d2",
    [switch]$BaseGame,
    [int]$RobotNumber = 0,
    [string]$ExpectedAttackRole = "",
    [int]$ExpectedWeapon = -1,
    [int]$ExpectedWeaponModel = -1,
    [string]$ExpectedAssetArchive = "",
    [hashtable]$ExpectedBossWeaponModels = @{},
    [ValidateSet("", "normal", "large")]
    [string]$ExpectedCameraTier = "",
    [double]$ExpectedMinProjectileRenderScale = 0,
    [double]$ExpectedMaxProjectileRenderScale = 0,
    [int]$Seed = 6042,
    [int]$TimeoutSeconds = 180,
    [string]$Serial = "emulator-5554"
)

$ErrorActionPreference = "Stop"
$testsDir = Split-Path -Parent $PSCommandPath
$androidRoot = Split-Path -Parent $testsDir
$repoRoot = Split-Path -Parent $androidRoot
. (Join-Path $androidRoot "helpers\test_helpers.ps1")

if (-not $BaseGame -and -not $MissionZip) {
    $MissionZip = Join-Path $repoRoot "game_data\mission_files\Obsidian.zip"
}
$MissionZip = if ($BaseGame) { "" } else { (Resolve-Path -LiteralPath $MissionZip).Path }
$deviceZip = "robot_preview_smoke_$Seed.zip"
$deviceScript = "robot_preview_smoke_$Seed.jsonc"
$localScript = Join-Path $androidRoot "temp\robot_preview_smoke\$deviceScript"
$selectionFile = "files/robot_preview_smoke_selection.json"
$introspectionFile = "files/robot_preview_introspect.json"
$previousSerial = $env:ANDROID_SERIAL
$env:ANDROID_SERIAL = $Serial

function Read-AppJson {
    param([Parameter(Mandatory = $true)][string]$Path)
    $text = Adb-Timeout -AdbArgs @("shell", "run-as", $script:PACKAGE, "cat", $Path) -Seconds 8
    if (-not $text -or $text -match "No such file") { return $null }
    try { return ($text | ConvertFrom-Json) } catch { return $null }
}

function Assert-Near {
    param(
        [Parameter(Mandatory = $true)][double]$Actual,
        [Parameter(Mandatory = $true)][double]$Expected,
        [Parameter(Mandatory = $true)][string]$Description,
        [double]$Tolerance = 0.001
    )
    if ([Math]::Abs($Actual - $Expected) -gt $Tolerance) {
        throw "$Description expected $Expected, got $Actual"
    }
}

try {
    if (-not (Test-DeviceOnline -Serial $Serial)) { throw "Android device $Serial is not online" }
    if (Test-PhysicalTestTarget -Serial $Serial) { Wake-AndroidTestTarget }
    Reset-DeviceGameState -Serial $Serial
    if (-not $BaseGame) {
        $temporaryZip = "/data/local/tmp/$deviceZip"
        Adb -AdbArgs @("push", $MissionZip, $temporaryZip) | Out-Null
        Adb -AdbArgs @("shell", "run-as", $script:PACKAGE, "mkdir", "-p", "files/mission_zip_batch_cache") | Out-Null
        Adb -AdbArgs @(
            "shell", "run-as", $script:PACKAGE, "cp", $temporaryZip,
            "files/mission_zip_batch_cache/$deviceZip"
        ) | Out-Null
        Adb -AdbArgs @("shell", "rm", "-f", $temporaryZip) | Out-Null
    }

    $templateName = if ($BaseGame) { "test_base_robot_preview.jsonc" } else { "test_robot_preview.jsonc" }
    $template = Get-Content -LiteralPath (Join-Path $androidRoot "game_scripts\$templateName") -Raw
    $body = $template.Replace('${MISSION_ZIP}', $deviceZip)
    $body = $body.Replace('${GAME}', $Game)
    $body = $body.Replace('"${ROBOT_NUMBER}"', "$RobotNumber")
    $body = $body.Replace('"${SEED}"', "$Seed")
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $localScript) | Out-Null
    [IO.File]::WriteAllText($localScript, $body + "`n", [Text.UTF8Encoding]::new($false))
    $temporaryScript = "/data/local/tmp/$deviceScript"
    Adb -AdbArgs @("push", $localScript, $temporaryScript) | Out-Null
    Adb -AdbArgs @("shell", "run-as", $script:PACKAGE, "cp", $temporaryScript, "files/$deviceScript") | Out-Null
    Adb -AdbArgs @("shell", "rm", "-f", $temporaryScript) | Out-Null
    Adb -AdbArgs @(
        "shell", "run-as", $script:PACKAGE, "rm", "-f", $selectionFile, $introspectionFile,
        "$introspectionFile.tmp", "files/automation_result.json"
    ) | Out-Null

    if (-not (Start-SetupActivity -Serial $Serial)) { throw "SetupActivity did not become ready" }
    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.SETUP_AUTOMATE", "--es", "script", $deviceScript
    ) | Out-Null

    $selection = $null
    $initial = $null
    $ready = Wait-ForCondition -Description "robot preview introspection" -TimeoutSec $TimeoutSeconds -PollMs 1000 -Condition {
        $result = Read-AppJson -Path "files/automation_result.json"
        if ($result -and $result.result -eq "FAIL") { throw "Launcher automation failed: $($result.reason)" }
        $script:selection = Read-AppJson -Path $selectionFile
        Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
        Start-Sleep -Milliseconds 200
        $script:initial = Read-AppJson -Path $introspectionFile
        return $script:selection -and $script:initial -and $script:initial.level_preview.active -and
        $script:initial.level_preview.schema -eq "dxx-robot-preview-introspection-v1" -and
        [long]$script:initial.level_preview.frame_count -gt 0 -and
        [int]$script:initial.framebuffer_probe.gl_error -eq 0 -and
        [long]$script:initial.framebuffer_probe.visible_pixels -gt 0
    }
    if (-not $ready) { throw "Robot preview did not produce a live introspection snapshot" }
    if ([int]$initial.level_preview.robot_number -ne [int]$selection.robot_number) {
        throw "Previewed robot does not match the selected replacement"
    }
    if ([int]$initial.level_preview.model_number -lt 0 -or -not $initial.level_preview.palette_ready) {
        throw "Robot preview did not resolve a model and palette"
    }
    if ($ExpectedAttackRole -and $initial.level_preview.attack_role -ne $ExpectedAttackRole) {
        throw "Expected attack role '$ExpectedAttackRole', got '$($initial.level_preview.attack_role)'"
    }
    if ($null -eq $initial.level_preview.animated_joint_count -or
        $null -eq $initial.level_preview.motion_updates) {
        throw "Robot preview did not report HAM/HXM joint animation"
    }
    if ([int]$initial.level_preview.animated_joint_count -gt 0 -and
        [long]$initial.level_preview.motion_updates -le 0 -and
        $initial.level_preview.attack_role -ne "non-firing") {
        throw "Robot preview has animated joints but did not move them"
    }
    if ([int]$initial.framebuffer_probe.gl_error -ne 0 -or [long]$initial.framebuffer_probe.visible_pixels -le 0) {
        throw "Robot preview did not produce a visible framebuffer"
    }
    if (-not $initial.level_preview.preserve_aspect -or
        [int]$initial.level_preview.source_width -le 0 -or
        [int]$initial.level_preview.source_height -le 0 -or
        [int]$initial.level_preview.draw_width -le 0 -or
        [int]$initial.level_preview.draw_height -le 0) {
        throw "Robot preview did not report aspect-preserving output geometry"
    }
    $aspectError = [Math]::Abs(
        [long]$initial.level_preview.draw_width * [long]$initial.level_preview.source_height -
        [long]$initial.level_preview.draw_height * [long]$initial.level_preview.source_width
    )
    if ($aspectError -gt [Math]::Max(
            [int]$initial.level_preview.source_width,
            [int]$initial.level_preview.source_height
        )) {
        throw "Robot preview output geometry changed the framebuffer aspect ratio"
    }

    $navigationNumbers = @($initial.level_preview.navigation_numbers)
    if ($ExpectedAssetArchive -and -not (@($initial.physfs.search_path) | Where-Object { $_.EndsWith($ExpectedAssetArchive) })) {
        throw "Robot preview did not mount mission asset archive $ExpectedAssetArchive"
    }
    if ($navigationNumbers.Count -ne [int]$initial.level_preview.robot_count -or
        [int]$initial.level_preview.robot_number -notin $navigationNumbers) {
        throw "Robot preview did not report a valid navigation list"
    }
    if (-not $BaseGame) {
        $requestState = Read-AppJson -Path "cache/robot_preview/$([string]$selection.request_id)/request.json"
        if (-not $requestState -or $requestState.request_id -ne $selection.request_id -or
            $requestState.game -ne $Game -or $selection.game -ne $Game -or
            $requestState.level_num -ne $selection.level_num -or
            $requestState.level_file -ne $selection.level_file -or
            $initial.level_preview.level_file -ne $selection.level_file) {
            throw "The selected replacement, preview request and loaded level disagree"
        }
        $requestedNumbers = @($requestState.robot_navigation | ForEach-Object { $_.robot_number })
        if ($requestedNumbers.Count -le 0 -or $requestedNumbers.Count -gt $selection.candidate_robot_count -or
            (@($requestedNumbers | ForEach-Object { [int]$_ }) -join ",") -ne
            (@($navigationNumbers | ForEach-Object { [int]$_ }) -join ",")) {
            throw "Mod robot navigation did not match the modified-robot list"
        }
    }
    if ([double]$initial.level_preview.model_radius -le 0 -or
        [double]$initial.level_preview.camera_view_radius -le 0 -or
        [double]$initial.level_preview.normal_camera_view_radius -le 0 -or
        [double]$initial.level_preview.large_camera_view_radius -lt
        [double]$initial.level_preview.normal_camera_view_radius -or
        $initial.level_preview.camera_tier -notin @("normal", "large")) {
        throw "Robot preview did not report a valid fixed camera tier"
    }
    if ($ExpectedCameraTier -and $initial.level_preview.camera_tier -ne $ExpectedCameraTier) {
        throw "Expected camera tier '$ExpectedCameraTier', got '$($initial.level_preview.camera_tier)'"
    }
    $expectedDisplayRatio = [double]$initial.level_preview.model_radius /
    [double]$initial.level_preview.camera_view_radius
    Assert-Near -Actual ([double]$initial.level_preview.display_radius_ratio) `
        -Expected $expectedDisplayRatio -Description "World-scale robot display ratio"

    $robotCount = [int]$initial.level_preview.robot_count
    $currentNavigationIndex = [int]$initial.level_preview.navigation_index
    $nextIndex = ($currentNavigationIndex + 1) % $robotCount
    $nextRobot = [int]$navigationNumbers[$nextIndex]
    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
        "--es", "command", "next"
    ) | Out-Null
    Start-Sleep -Milliseconds 500
    Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
    Start-Sleep -Milliseconds 300
    $navigated = Read-AppJson -Path $introspectionFile
    if (-not $navigated -or [int]$navigated.level_preview.robot_number -ne $nextRobot) {
        throw "Robot preview did not advance to the next robot"
    }
    if (-not $BaseGame -and
        $navigated.level_preview.level_file -ne $requestState.robot_navigation[$nextIndex].level_file) {
        throw "Robot preview did not load the next replacement's source level"
    }
    if ($initial.level_preview.level_file -eq $navigated.level_preview.level_file -and
        $initial.level_preview.camera_tier -eq "normal" -and
        $navigated.level_preview.camera_tier -eq "normal" -and
        [Math]::Abs(
            [double]$navigated.level_preview.camera_view_radius -
            [double]$initial.level_preview.camera_view_radius
        ) -gt 0.001) {
        throw "Ordinary robots used different zoom levels"
    }
    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
        "--es", "command", "previous"
    ) | Out-Null
    Start-Sleep -Milliseconds 500

    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
        "--es", "command", "attack", "--ez", "enabled", "true"
    ) | Out-Null
    $attackMode = Wait-ForCondition -Description "robot preview attack simulation" -TimeoutSec 12 -PollMs 500 -Condition {
        Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
        Start-Sleep -Milliseconds 200
        $script:attackState = Read-AppJson -Path $introspectionFile
        if (-not $script:attackState -or -not $script:attackState.level_preview.attack_enabled) { return $false }
        $preview = $script:attackState.level_preview
        $hasBehavior = $preview.behavior -and $preview.behavior_source -and [long]$preview.attack_frames -gt 2
        $hasMovementStats = $null -ne $preview.max_speed -and $null -ne $preview.circle_distance -and
        $null -ne $preview.evade_speed -and $null -ne $preview.firing_wait
        $hasWeaponFlight = switch ($preview.attack_role) {
            "non-firing" { [long]$preview.shots_fired -eq 0 -and [long]$preview.active_projectiles -eq 0 }
            "melee" { [int]$preview.attack_type -ne 0 -and [long]$preview.shots_fired -eq 0 }
            "mine dropper" {
                $preview.weapon -and [long]$preview.mines_dropped -gt 0 -and
                [long]$preview.projectile_updates -gt 0 -and
                ([long]$preview.actual_weapon_renders + [long]$preview.fallback_weapon_renders) -gt 0
            }
            default {
                $preview.weapon -and [long]$preview.shots_fired -gt 0 -and
                [long]$preview.projectile_updates -gt 0 -and
                ([long]$preview.actual_weapon_renders + [long]$preview.fallback_weapon_renders) -gt 0
            }
        }
        return $hasBehavior -and $hasMovementStats -and $hasWeaponFlight
    }
    if (-not $attackMode) { throw "Robot preview did not model AI movement and weapon flight" }

    $preview = $script:attackState.level_preview
    if ($ExpectedWeaponModel -ge 0 -and [int]$preview.weapon.model_number -ne $ExpectedWeaponModel) {
        throw "Expected projectile model $ExpectedWeaponModel, got $($preview.weapon.model_number)"
    }
    Write-Status "Attack weapon=$($preview.weapon.number) model=$($preview.weapon.model_number)"
    if ($null -eq $preview.dps -or $null -eq $preview.dps.total -or
        $preview.dps.assumption -ne "all direct damaging attacks connect") {
        throw "Robot preview did not report sustained direct-hit DPS"
    }
    $channels = @($preview.dps.channels)
    $channelTotal = 0.0
    foreach ($channel in $channels) {
        if ([double]$channel.cycle_attacks -le 0 -or [double]$channel.cycle_seconds -le 0) {
            throw "DPS channel '$($channel.kind)' has an invalid attack cycle"
        }
        $expectedRate = [double]$channel.cycle_attacks / [double]$channel.cycle_seconds
        Assert-Near -Actual ([double]$channel.attacks_per_second) -Expected $expectedRate `
            -Description "DPS channel '$($channel.kind)' attack rate"
        $expectedChannelDps = [double]$channel.damage_per_hit * $expectedRate
        Assert-Near -Actual ([double]$channel.dps) -Expected $expectedChannelDps `
            -Description "DPS channel '$($channel.kind)' damage"
        $channelTotal += [double]$channel.dps
    }
    Assert-Near -Actual ([double]$preview.dps.total) -Expected $channelTotal `
        -Description "Total sustained DPS"

    switch ($preview.attack_role) {
        "non-firing" {
            if ($channels.Count -ne 0) { throw "Non-firing robot reported damaging DPS channels" }
            Assert-Near -Actual ([double]$preview.dps.total) -Expected 0 `
                -Description "Non-firing robot DPS"
        }
        "melee" {
            if ($channels.Count -ne 1 -or $channels[0].kind -ne "melee") {
                throw "Melee robot did not report one melee DPS channel"
            }
            Assert-Near -Actual ([double]$channels[0].damage_per_hit) `
                -Expected ([int]$preview.difficulty + 1) -Description "Melee damage per hit"
        }
        "mine dropper" {
            if ($channels.Count -ne 1 -or $channels[0].kind -ne "mine") {
                throw "Mine dropper did not report one mine DPS channel"
            }
            $expectedMineWait = if ($Game -eq "d1") { 5.0 } else { (10 - [int]$preview.difficulty) / 2.0 }
            Assert-Near -Actual ([double]$channels[0].cycle_seconds) -Expected $expectedMineWait `
                -Description "Mine drop interval"
        }
        default {
            $primary = @($channels | Where-Object { $_.kind -eq "primary" })
            if ($primary.Count -ne 1) { throw "Ranged robot did not report one primary DPS channel" }
            $burstAttacks = [Math]::Max(1, [int]$preview.rapidfire_count)
            if ($preview.dps.randomized_timing_average -and [int]$preview.rapidfire_count -gt 0) {
                $burstAttacks *= 2
            }
            $shortWait = [Math]::Min(0.125, [double]$preview.firing_wait / 2.0)
            $expectedCycle = [double]$preview.firing_wait + ($burstAttacks - 1) * $shortWait
            Assert-Near -Actual ([double]$primary[0].cycle_attacks) -Expected $burstAttacks `
                -Description "Primary rapid-fire cycle attacks"
            Assert-Near -Actual ([double]$primary[0].cycle_seconds) -Expected $expectedCycle `
                -Description "Primary rapid-fire cycle duration"
            $secondary = @($channels | Where-Object { $_.kind -eq "secondary" })
            if ($secondary.Count -gt 0) {
                Assert-Near -Actual ([double]$secondary[0].cycle_seconds) `
                    -Expected ([double]$preview.firing_wait2) -Description "Secondary firing interval"
            }
        }
    }

    if ($preview.attack_role -eq "ranged") {
        $retiredOffscreen = Wait-ForCondition -Description "off-screen projectile retirement" -TimeoutSec 8 `
            -PollMs 300 -Condition {
            Adb -AdbArgs @(
                "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE
            ) | Out-Null
            Start-Sleep -Milliseconds 150
            $script:attackState = Read-AppJson -Path $introspectionFile
            return $script:attackState -and
            [long]$script:attackState.level_preview.projectiles_retired_offscreen -gt 0
        }
        if (-not $retiredOffscreen) { throw "Robot projectiles did not retire after leaving the preview" }
        $preview = $script:attackState.level_preview
    } elseif ($preview.attack_role -eq "mine dropper") {
        $mineCap = Wait-ForCondition -Description "two newest preview mines" -TimeoutSec 14 -PollMs 400 -Condition {
            Adb -AdbArgs @(
                "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE
            ) | Out-Null
            Start-Sleep -Milliseconds 150
            $script:attackState = Read-AppJson -Path $introspectionFile
            return $script:attackState -and [long]$script:attackState.level_preview.mines_dropped -ge 3
        }
        if (-not $mineCap -or [int]$script:attackState.level_preview.active_mines -ne 2 -or
            [int]$script:attackState.level_preview.max_active_mines -ne 2) {
            throw "Mine-dropping robot did not retain exactly its two newest mines"
        }
        $preview = $script:attackState.level_preview
    }
    if ($ExpectedWeapon -ge 0 -and [int]$script:attackState.level_preview.weapon.number -ne $ExpectedWeapon) {
        throw "Expected preview weapon $ExpectedWeapon, got $($script:attackState.level_preview.weapon.number)"
    }
    if ($ExpectedWeapon -ge 0 -and [long]$preview.actual_weapon_renders -le 0) {
        throw "Expected weapon $ExpectedWeapon did not produce an actual projectile render"
    }
    if ($preview.weapon.homing -and [long]$preview.homing_direction_reversals -ne 0) {
        throw "Homing projectile reversed direction in the preview"
    }
    if ($ExpectedMinProjectileRenderScale -gt 0 -and
        [double]$preview.last_projectile_render_scale -lt $ExpectedMinProjectileRenderScale) {
        throw "Expected projectile render scale of at least $ExpectedMinProjectileRenderScale, got $($preview.last_projectile_render_scale)"
    }
    if ($ExpectedMaxProjectileRenderScale -gt 0 -and
        [double]$preview.last_projectile_render_scale -gt $ExpectedMaxProjectileRenderScale) {
        throw "Expected projectile render scale of at most $ExpectedMaxProjectileRenderScale, got $($preview.last_projectile_render_scale)"
    }
    if ($script:attackState.level_preview.attack_role -eq "ranged" -and
        [int]$script:attackState.level_preview.weapon.speed_variance -eq 128 -and
        [double]$script:attackState.level_preview.weapon.thrust -eq 0 -and
        [Math]::Abs(
            [double]$script:attackState.level_preview.last_projectile_initial_speed -
            [double]$script:attackState.level_preview.weapon.speed
        ) -gt 0.01) {
        throw "Preview projectile speed does not match the loaded constant-speed weapon"
    }

    $firstShotCount = [long]$script:attackState.level_preview.shots_fired
    $firstDirection = @($script:attackState.level_preview.last_projectile_direction) -join ","

    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
        "--es", "command", "attack", "--ez", "enabled", "false"
    ) | Out-Null
    Start-Sleep -Milliseconds 300

    if ($script:attackState.level_preview.attack_role -in @("ranged", "mine dropper")) {
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "rotate", "--ei", "heading", "8192", "--ei", "pitch", "4096"
        ) | Out-Null
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "attack", "--ez", "enabled", "true"
        ) | Out-Null
        $orientedShot = Wait-ForCondition -Description "orientation-dependent robot shot" -TimeoutSec 8 -PollMs 400 -Condition {
            Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
            Start-Sleep -Milliseconds 150
            $script:orientedState = Read-AppJson -Path $introspectionFile
            $direction = @($script:orientedState.level_preview.last_projectile_direction) -join ","
            return $script:orientedState -and [long]$script:orientedState.level_preview.shots_fired -gt $firstShotCount -and
            $direction -ne $firstDirection
        }
        if (-not $orientedShot) { throw "Projectile direction did not follow robot rotation" }
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "attack", "--ez", "enabled", "false"
        ) | Out-Null
        Start-Sleep -Milliseconds 300
    }

    if ($preview.weapon.homing) {
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "reset"
        ) | Out-Null
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "rotate", "--ei", "heading", "-16384", "--ei", "pitch", "0"
        ) | Out-Null
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "attack", "--ez", "enabled", "true"
        ) | Out-Null
        $stageRightHit = Wait-ForCondition -Description "stage-right homing projectile exit" -TimeoutSec 10 `
            -PollMs 300 -Condition {
            Adb -AdbArgs @(
                "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE
            ) | Out-Null
            Start-Sleep -Milliseconds 150
            $script:homingState = Read-AppJson -Path $introspectionFile
            return $script:homingState -and
            [double]$script:homingState.level_preview.last_projectile_direction[0] -gt 0.8 -and
            [long]$script:homingState.level_preview.projectile_hits -gt 0
        }
        if (-not $stageRightHit -or [long]$script:homingState.level_preview.homing_direction_reversals -ne 0) {
            throw "Stage-right homing projectile did not exit without reversing"
        }
        Adb -AdbArgs @(
            "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
            "--es", "command", "attack", "--ez", "enabled", "false"
        ) | Out-Null
        Start-Sleep -Milliseconds 300
    }

    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
        "--es", "command", "sounds", "--ez", "enabled", "true"
    ) | Out-Null
    $playedSound = Wait-ForCondition -Description "robot preview sound" -TimeoutSec 8 -PollMs 500 -Condition {
        Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
        Start-Sleep -Milliseconds 200
        $script:soundState = Read-AppJson -Path $introspectionFile
        return $script:soundState -and $script:soundState.level_preview.sounds_enabled -and
        [long]$script:soundState.level_preview.sounds_played -gt 0 -and
        [int]$script:soundState.level_preview.last_sound -ge 0 -and
        [int]$script:soundState.level_preview.last_sound_sample -eq [int]$script:soundState.audio.sfx_last_soundnum -and
        $script:soundState.level_preview.last_sound_kind -in @("see", "attack", "claw") -and
        [long]$script:soundState.audio.sfx_probe_count -gt 0 -and
        [int]$script:soundState.audio.sfx_last_soundnum -ge 0
    }
    if (-not $playedSound) { throw "Robot preview did not schedule a robot sound" }

    $oldPitch = [int]$initial.level_preview.pitch
    Adb -AdbArgs @(
        "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
        "--es", "command", "rotate", "--ei", "heading", "1200", "--ei", "pitch", "800"
    ) | Out-Null
    Start-Sleep -Milliseconds 500
    Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
    Start-Sleep -Milliseconds 300
    $rotated = Read-AppJson -Path $introspectionFile
    if (-not $rotated -or [int]$rotated.level_preview.pitch -eq $oldPitch) {
        throw "Robot preview did not respond to rotation input"
    }

    # Walk the full mission chain, including source-level changes and wraparound
    $verifiedBossWeapons = [Collections.Generic.HashSet[int]]::new()
    if (-not $BaseGame) {
        foreach ($direction in @("next", "previous")) {
            for ($step = 1; $step -le $robotCount; $step++) {
                $offset = if ($direction -eq "next") { $step } else { - $step }
                $expectedIndex = ($currentNavigationIndex + $offset + $robotCount) % $robotCount
                $expectedEntry = $requestState.robot_navigation[$expectedIndex]
                Adb -AdbArgs @(
                    "shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_COMMAND", "-p", $script:PACKAGE,
                    "--es", "command", $direction
                ) | Out-Null
                $entryReady = Wait-ForCondition -Description "robot navigation entry $expectedIndex" -TimeoutSec 15 -PollMs 300 -Condition {
                    Adb -AdbArgs @("shell", "am", "broadcast", "-a", "com.dxxredux.ROBOT_PREVIEW_INTROSPECT", "-p", $script:PACKAGE) | Out-Null
                    Start-Sleep -Milliseconds 200
                    $state = Read-AppJson -Path $introspectionFile
                    $script:navigationState = $state
                    return $state -and [int]$state.level_preview.navigation_index -eq $expectedIndex -and
                    [int]$state.level_preview.robot_number -eq [int]$expectedEntry.robot_number -and
                    $state.level_preview.level_file -eq $expectedEntry.level_file -and
                    [double]$state.level_preview.model_radius -gt 0 -and
                    (@($state.level_preview.navigation_numbers) -join ",") -eq ($navigationNumbers -join ",")
                }
                if (-not $entryReady) { throw "Robot navigation failed at $direction entry $expectedIndex" }
                $bossPreview = $script:navigationState.level_preview
                if ($bossPreview.boss -and $ExpectedBossWeaponModels.Count -gt 0 -and $direction -eq 'next') {
                    Write-Status "Boss robot=$($bossPreview.robot_number) primary=$($bossPreview.configured_weapon) secondary=$($bossPreview.configured_weapon2)"
                }
                foreach ($bossWeapon in @([int]$bossPreview.configured_weapon, [int]$bossPreview.configured_weapon2)) {
                    if (-not $bossPreview.boss -or -not $ExpectedBossWeaponModels.ContainsKey($bossWeapon) -or
                        $verifiedBossWeapons.Contains($bossWeapon)) { continue }
                    $renderCount = [long]$bossPreview.actual_weapon_renders
                    Adb -AdbArgs @('shell', 'am', 'broadcast', '-a', 'com.dxxredux.ROBOT_PREVIEW_COMMAND',
                        '-p', $script:PACKAGE, '--es', 'command', 'attack', '--ez', 'enabled', 'true') | Out-Null
                    $bossFired = Wait-ForCondition -Description "boss missile $bossWeapon rendering" -TimeoutSec 15 -PollMs 300 -Condition {
                        Adb -AdbArgs @('shell', 'am', 'broadcast', '-a', 'com.dxxredux.ROBOT_PREVIEW_INTROSPECT', '-p', $script:PACKAGE) | Out-Null
                        Start-Sleep -Milliseconds 200
                        $script:bossState = Read-AppJson -Path $introspectionFile
                        return $script:bossState -and [long]$script:bossState.level_preview.actual_weapon_renders -gt $renderCount -and
                        [int]$script:bossState.level_preview.weapon.number -eq $bossWeapon
                    }
                    if (-not $bossFired -or [int]$script:bossState.level_preview.weapon.model_number -ne [int]$ExpectedBossWeaponModels[$bossWeapon]) {
                        throw "Boss missile $bossWeapon did not render expected model $($ExpectedBossWeaponModels[$bossWeapon])"
                    }
                    Write-Status "Boss robot=$($bossPreview.robot_number) weapon=$bossWeapon model=$($script:bossState.level_preview.weapon.model_number) rendered"
                    [void]$verifiedBossWeapons.Add($bossWeapon)
                    Adb -AdbArgs @('shell', 'am', 'broadcast', '-a', 'com.dxxredux.ROBOT_PREVIEW_COMMAND',
                        '-p', $script:PACKAGE, '--es', 'command', 'attack', '--ez', 'enabled', 'false') | Out-Null
                }
            }
        }
    }
    foreach ($weapon in $ExpectedBossWeaponModels.Keys) {
        if (-not $verifiedBossWeapons.Contains([int]$weapon)) { throw "No boss rendered expected missile $weapon" }
    }

    # Exercise Android Back dispatch and native cleanup, including target SDK 36
    Adb -AdbArgs @("shell", "input", "keyevent", "KEYCODE_BACK") | Out-Null
    $script:previewBackAttempts = 1
    $closed = Wait-ForCondition -Description "robot preview closes" -TimeoutSec 30 -PollMs 500 -Condition {
        $activities = Adb-Timeout -AdbArgs @("shell", "dumpsys", "activity", "activities") -Seconds 8
        $requestState = Adb-Timeout -AdbArgs @(
            "shell", "run-as", $script:PACKAGE, "find", "cache/robot_preview", "-maxdepth", "1",
            "-name", ([string]$selection.request_id), "-print"
        ) -Seconds 8
        $setupResumed = $activities -match "(?m)^\s*(?:topResumedActivity|mResumedActivity|ResumedActivity)[=:].*SetupActivity"
        # A physical device's system dialog can consume Back before the preview receives it
        $previewResumed = $activities -match "(?m)^\s*(?:topResumedActivity|mResumedActivity|ResumedActivity)[=:].*RobotPreviewD[12]Activity"
        if ($previewResumed -and (Test-PhysicalTestTarget -Serial $Serial) -and $script:previewBackAttempts -lt 3) {
            Start-Sleep -Milliseconds 500
            Adb -AdbArgs @('shell', 'input', 'keyevent', 'KEYCODE_BACK') | Out-Null
            $script:previewBackAttempts++
        }
        return $setupResumed -and $requestState -notmatch [regex]::Escape([string]$selection.request_id)
    }
    if (-not $closed) { throw "Robot preview did not close cleanly" }
    Write-Status "PASS: robot $($selection.robot_number) preserved aspect, navigated, played sound, animated, and rotated" "Green"
} finally {
    try {
        if (Test-DeviceOnline -Serial $Serial) {
            if (-not $BaseGame) {
                Adb -AdbArgs @(
                    "shell", "am", "broadcast", "-a", "com.dxxredux.SETUP_COMMAND", "-p", $script:PACKAGE,
                    "--es", "command", "delete_mod", "--es", "filename", $deviceZip
                ) | Out-Null
            }
            Adb -AdbArgs @("shell", "am", "force-stop", $script:PACKAGE) | Out-Null
            $cleanupFiles = @("shell", "run-as", $script:PACKAGE, "rm", "-f", "files/$deviceScript")
            if (-not $BaseGame) { $cleanupFiles += "files/mission_zip_batch_cache/$deviceZip" }
            Adb -AdbArgs $cleanupFiles | Out-Null
        }
    } catch {
        Write-Warning "Robot preview cleanup failed: $($_.Exception.Message)"
    }
    if ($previousSerial) { $env:ANDROID_SERIAL = $previousSerial } else { Remove-Item Env:\ANDROID_SERIAL -ErrorAction SilentlyContinue }
}
