#!/usr/bin/env pwsh
# Target selection, child inheritance and physical-device recovery boundaries
$ErrorActionPreference = 'Stop'
$script:NoEmulatorRecovery = $true
. "$PSScriptRoot/../helpers/test_helpers.ps1"
if (-not $script:NoEmulatorRecovery) { throw 'Helper initialization overwrote the caller recovery policy' }
$script:NoEmulatorRecovery = $false
. "$PSScriptRoot/../helpers/run_all_tests_profile_menu.ps1"

function Assert-Equal($Expected, $Actual, [string]$Context) {
    if ($Expected -cne $Actual) { throw "$Context expected '$Expected', got '$Actual'" }
}

$priorSerial = $env:ANDROID_SERIAL
$priorPackage = $env:DXX_TEST_PACKAGE
$priorAndroidRoot = $script:ANDROID_ROOT
$emulatorEnvironment = @{}
foreach ($key in @('DXX_TEST_PRIMARY_SERIAL', 'DXX_TEST_SECONDARY_SERIAL', 'DXX_TEST_PRIMARY_AVD', 'DXX_TEST_SECONDARY_AVD', 'RUST_LOG')) {
    $emulatorEnvironment[$key] = [Environment]::GetEnvironmentVariable($key)
}
function Restore-EmulatorEnvironment {
    foreach ($key in $emulatorEnvironment.Keys) {
        Set-Item -LiteralPath "Env:$key" -Value $emulatorEnvironment[$key]
    }
}
try {
    # Execute the actual game prelaunch callback without launching a device
    $runnerAst = [Management.Automation.Language.Parser]::ParseFile((Join-Path $PSScriptRoot '../helpers/run_test.ps1'), [ref]$null, [ref]$null)
    $callback = $runnerAst.Find({ param($node)
            $node -is [Management.Automation.Language.AssignmentStatementAst] -and $node.Left.Extent.Text -eq '$preLaunch'
        }, $true)
    if (-not $callback) { throw 'Missing game prelaunch callback' }
    . ([scriptblock]::Create($callback.Extent.Text))
    $script:resetCalls = 0
    function Reset-GameState { $script:resetCalls++ }
    $PreserveState = $true
    & $preLaunch
    Assert-Equal 0 $script:resetCalls 'Preserved game launch does not reset settings'
    $PreserveState = $false
    & $preLaunch
    Assert-Equal 1 $script:resetCalls 'Ordinary game launch resets settings'

    # Gradle can leave a stale outputs APK beside a newer intermediates APK
    $fixture = Join-Path $priorAndroidRoot ('temp/test_apk_resolution/run_' + [guid]::NewGuid().ToString('N'))
    & (Join-Path $priorAndroidRoot 'helpers/retain-recent-artifacts.ps1') -Artifacts $fixture -DirectoryPrefix run_
    $script:ANDROID_ROOT = $fixture
    Assert-Equal $null (Get-AndroidTestApkPath) 'Missing build has no APK'
    foreach ($relative in @('debug/app-debug.apk', 'androidTest/debug/app-debug-androidTest.apk')) {
        foreach ($directory in @('outputs', 'intermediates')) {
            $path = Join-Path $fixture "app/build/$directory/apk/$relative"
            New-Item -ItemType Directory -Path (Split-Path $path) -Force | Out-Null
            [IO.File]::WriteAllText($path, 'APK path fixture')
            (Get-Item -LiteralPath $path).LastWriteTimeUtc = [datetime]'2000-01-01'
        }
        $latest = Join-Path $fixture "app/build/intermediates/apk/$relative"
        (Get-Item -LiteralPath $latest).LastWriteTimeUtc = [datetime]'2000-01-02'
        Assert-Equal $latest (Get-AndroidTestApkPath -Instrumentation:($relative.StartsWith('androidTest'))) 'Select fresh APK for base and instrumentation'
    }
    # An existing game data tree can provision a linked worktree without regenerating either index
    & {
        $previousRepo = $script:REPO_ROOT
        $previousData = $env:DXX_TEST_GAME_DATA_ROOT
        $previousIndex = $script:GameDataIndex
        try {
            $script:REPO_ROOT = $fixture
            $script:GameDataIndex = $null
            $env:DXX_TEST_GAME_DATA_ROOT = Join-Path $fixture 'external media'
            $local = Join-Path $fixture 'game_data'
            New-Item -ItemType Directory -Path $env:DXX_TEST_GAME_DATA_ROOT, $local | Out-Null
            $asset = Join-Path $env:DXX_TEST_GAME_DATA_ROOT 'Test mine.hog'
            Set-Content -LiteralPath $asset -Value 'fixture'
            $hash = (Get-FileHash -LiteralPath $asset -Algorithm SHA256).Hash
            $externalIndex = Join-Path $env:DXX_TEST_GAME_DATA_ROOT 'game_data_index.txt'
            Set-Content -LiteralPath $externalIndex -Value "$hash  game_data/Test mine.hog"
            $localIndex = Join-Path $local 'game_data_index.txt'
            Set-Content -LiteralPath $localIndex -Value "$hash  game_data/missing.hog"
            function Update-StandardGameDataIndex { throw 'External media must not regenerate the local index' }
            function Try-ExtractLocalGameDataSources { throw 'External media must not run extractors' }
            $index = Read-GameDataIndex
            Assert-Equal $asset $index[$hash] 'External game data lookup'
            $primaryRoot = $env:DXX_TEST_GAME_DATA_ROOT
            $env:DXX_TEST_GAME_DATA_ROOT = Join-Path $fixture 'second media'
            New-Item -ItemType Directory -Path $env:DXX_TEST_GAME_DATA_ROOT | Out-Null
            $second = Join-Path $env:DXX_TEST_GAME_DATA_ROOT 'Test mine.hog'
            Copy-Item -LiteralPath $asset -Destination $second
            Copy-Item -LiteralPath $externalIndex -Destination $env:DXX_TEST_GAME_DATA_ROOT
            Assert-Equal $second (Read-GameDataIndex)[$hash] 'Index follows the selected game data root'
            $env:DXX_TEST_GAME_DATA_ROOT = $primaryRoot
            Remove-Item -LiteralPath $asset
            $deps = @(@{ file = 'Test mine.hog'; sha256 = $hash })
            Assert-Equal $false (Resolve-GameDataDeps -Deps $deps) 'Do not provision missing external files'
            Assert-Equal "$hash  game_data/missing.hog" (Get-Content -LiteralPath $localIndex) 'Keep the worktree index intact'
            Assert-Equal "$hash  game_data/Test mine.hog" (Get-Content -LiteralPath $externalIndex) 'Keep the source index intact'
        } finally {
            $script:REPO_ROOT = $previousRepo
            $script:GameDataIndex = $previousIndex
            $env:DXX_TEST_GAME_DATA_ROOT = $previousData
        }
    }

    # Use the real installer and data wrapper. Only the device calls are simulated.
    & {
        $pair = [ordered]@{ 'emulator-1' = 'First'; 'emulator-2' = 'Second' }
        $started = [Collections.Generic.List[string]]::new()
        $calls = [Collections.Generic.List[string]]::new()
        function Get-AndroidInstallApkPath { return Get-AndroidTestApkPath }
        function Test-DeviceOnline { param($Serial); return $Serial -eq 'emulator-1' }
        function Start-ManagedEmulator {
            param($Serial, $AvdName)
            Assert-Equal $pair[$Serial] $AvdName 'Pair serial and AVD'
            return $true
        }
        function Adb-Dev-Timeout {
            param($Serial, $AdbArgs, $Seconds, [switch]$IncludeStandardError)
            Assert-Equal 'install' $AdbArgs[0] 'Install the selected APK'
            $calls.Add("apk $Serial")
            if ($Serial -eq $failInstall) { return 'Failure' }
            return 'Success'
        }
        function Ensure-StandardGameDataOnDevice {
            param($Serial)
            $calls.Add("data $Serial")
            return $Serial -ne $failData
        }

        $failInstall = $failData = ''
        Initialize-EmulatorPair -AvdMap $pair -Started $started -NoBuild
        Assert-Equal 'emulator-2' ($started -join ',') 'Only own the newly started emulator'
        Assert-Equal 'apk emulator-1,data emulator-1,apk emulator-2,data emulator-2' ($calls -join ',') 'Install once per device'

        $calls.Clear()
        $started.Clear()
        Initialize-EmulatorPair -AvdMap $pair -Started $started -NoBuild -NoData
        Assert-Equal 'apk emulator-1,apk emulator-2' ($calls -join ',') 'NoData still installs both APKs'

        foreach ($noData in @($true, $false)) {
            $calls.Clear()
            $started.Clear()
            $failInstall = if ($noData) { 'emulator-1' } else { '' }
            $failData = 'emulator-1'
            try {
                Initialize-EmulatorPair -AvdMap $pair -Started $started -NoBuild -NoData:$noData
                throw 'Provisioning failure ignored'
            } catch {
                Assert-Equal 'Could not provision emulator-1' $_.Exception.Message 'Stop setup on install or data failure'
            }
            if ($calls -match 'emulator-2') { throw 'Setup continued after provisioning failure' }
        }
    }

    # Run the manual pair setup against local stand-ins. The second emulator belongs to this run
    & {
        $root = Join-Path $fixture 'manual-pair'
        $scripts = [IO.Directory]::CreateDirectory((Join-Path $root 'android/tests')).FullName
        $helpers = [IO.Directory]::CreateDirectory((Join-Path $root 'android/helpers')).FullName
        foreach ($name in @('test_dual_emu_setup.ps1', 'test_dual_emu.ps1')) {
            Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $scripts
        }
        Set-Content -LiteralPath (Join-Path $root 'dependency_base.txt') -Value $root
        Set-Content -LiteralPath (Join-Path $helpers 'test_env.ps1') -Value ''
        Set-Content -LiteralPath (Join-Path $helpers 'test_helpers.ps1') -Value @'
$script:REPO_ROOT = Split-Path (Split-Path $PSScriptRoot)
$script:PRIMARY_EMULATOR_SERIAL = 'emulator-5678'
$script:SECONDARY_EMULATOR_SERIAL = 'emulator-5680'
$script:PRIMARY_AVD_NAME = 'First'
$script:SECONDARY_AVD_NAME = 'Second'
function Resolve-RegressionAndroidSdkTool { 'unused' }
function Write-Status {}
function Test-MatchmakingServer { $false }
function Initialize-EmulatorPair {
    param($AvdMap, $Started, [switch]$NoBuild, [switch]$NoData)
    $events.Add("start $($AvdMap.Keys -join ',') $($AvdMap.Values -join ',') $NoBuild $NoData")
    if (-not $reuseBoth) { $Started.Add($SECONDARY_EMULATOR_SERIAL) }
    if ($failPair) { throw 'fixture setup failed' }
}
function Start-SetupActivity {
    if ($launchFails) { throw 'fixture launch failed' }
    return $true
}
function Join-RegressionPath { 'release' }
function Resolve-RegressionBuildTool { if (-not $missingServer) { 'fixture-server' } }
function cargo { throw 'NoBuild should not invoke Cargo' }
function Start-Process {
    $events.Add("server $env:RUST_LOG")
    return [pscustomobject]@{ Id = 7 }
}
function Wait-MatchmakingServer { $true }
function Stop-MatchmakingServer { $events.Add('stop server') }
function Read-Host { '2' }
function Start-DockerNat { $events.Add('start NAT'); $true }
function Stop-DockerNat { $events.Add('stop NAT') }
function Send-MpCommand { param($Serial, $Command); $events.Add("$Command $Serial") }
function Stop-ManagedEmulator { param($Serial); $events.Add("stop $Serial") }
'@
        $events = [Collections.Generic.List[string]]::new()
        $expected = 'start emulator-5678,emulator-5680 First,Second True True'
        $reuseBoth = $failPair = $false
        $launchFails = $true
        foreach ($kill in @($true, $false)) {
            $events.Clear()
            try {
                & (Join-Path $scripts 'test_dual_emu_setup.ps1') -NoBuild -NoData -NoServer -KillOnExit:$kill
                throw 'Expected launch failure'
            } catch { Assert-Equal 'fixture launch failed' $_.Exception.Message 'Propagate app launch failure' }
            $calls = if ($kill) { "$expected;stop emulator-5680" } else { $expected }
            Assert-Equal $calls ($events -join ';') 'Honor manual targets and KillOnExit after launch failure'
        }
        $events.Clear()
        $failPair = $true
        try {
            & (Join-Path $scripts 'test_dual_emu.ps1') -NoBuild -NoData -KillOnExit
            throw 'Expected pair failure'
        } catch { Assert-Equal 'fixture setup failed' $_.Exception.Message 'Propagate interactive setup failure' }
        Assert-Equal "$expected;stop emulator-5680" ($events -join ';') 'Interactive setup owns only its new emulator'

        $failPair = $launchFails = $false
        $events.Clear()
        $reuseBoth = $true
        & (Join-Path $scripts 'test_dual_emu_setup.ps1') -NoBuild -NoData -NoServer -KillOnExit | Out-Null
        Assert-Equal $expected ($events -join ';') 'Keep both reused emulators'
        $reuseBoth = $false
        $events.Clear()
        $missingServer = $true
        try {
            & (Join-Path $scripts 'test_dual_emu.ps1') -NoBuild -NoData -KillOnExit
            throw 'Expected missing server failure'
        } catch {
            if ($_.Exception.Message -notlike 'No release server found*') { throw }
        }
        Assert-Equal "$expected;stop emulator-5680" ($events -join ';') 'NoBuild reports a missing binary and cleans up'
        $missingServer = $false
        $expectedEvents = @(
            $expected, 'server info', 'start NAT', 'stun_override emulator-5678', 'stun_override emulator-5680',
            'stun_override_clear emulator-5678', 'stun_override_clear emulator-5680', 'stop NAT', 'stop server', 'stop emulator-5680'
        )
        foreach ($logLevel in @($null, 'warn')) {
            $events.Clear()
            $env:RUST_LOG = $logLevel
            & (Join-Path $scripts 'test_dual_emu.ps1') -NoBuild -NoData -KillOnExit | Out-Null
            Assert-Equal $logLevel $env:RUST_LOG 'Leave the parent logging configuration intact'
            Assert-Equal ($expectedEvents -join ';') ($events -join ';') 'Interactive setup cleans up in reverse order'
        }
    }

    & {
        function docker { throw [Management.Automation.CommandNotFoundException]::new('Docker unavailable') }
        Assert-Equal $false (Start-DockerNat) 'Missing Docker allows direct play'
    }

    # Use a noisy child as the suite server. Both redirected pipes must drain before the startup marker
    & {
        $worker = Join-Path $fixture 'noisy-server.ps1'
        $readyPath = Join-Path $fixture 'ready.txt'
        Set-Content -LiteralPath $worker -Value @'
param($Marker)
foreach ($i in 1..256) {
    [Console]::Out.WriteLine('x' * 2048)
    [Console]::Error.WriteLine('y' * 2048)
}
[IO.File]::WriteAllText($Marker, 'ready')
Start-Sleep -Seconds 30
'@
        function Test-MatchmakingServer { Test-Path -LiteralPath $readyPath }
        $start = [Diagnostics.ProcessStartInfo]::new((Get-Process -Id $PID).Path)
        $start.UseShellExecute = $false
        $start.CreateNoWindow = $true
        $start.RedirectStandardOutput = $start.RedirectStandardError = $true
        Set-CompatibleProcessArguments -StartInfo $start -Arguments @('-NoProfile', '-NonInteractive', '-File', $worker, $readyPath)
        $child = Start-SuiteMatchmakingProcess -StartInfo $start
        if (-not $child) { throw 'Redirected server output blocked startup' }
        $childId = $child.Id
        Stop-MatchmakingServer -Process $child
        if (Get-Process -Id $childId -ErrorAction SilentlyContinue) { throw 'Owned suite server is still running' }
    }

    $script:ANDROID_ROOT = $priorAndroidRoot
    Assert-Equal 'SingleDevice' (Select-RunAllTestsProfile -ReadChoice { 's' }) 'Single-device suite menu'
    $env:ANDROID_SERIAL = ''
    $env:DXX_TEST_PACKAGE = ''
    Assert-Equal (Get-AndroidTestEmulatorSettings).PrimarySerial (Initialize-AndroidTestTarget -NonInteractive) 'Unattended default'
    Assert-Equal 'com.dxxredux.app' $script:PACKAGE 'Emulator package'
    $env:DXX_TEST_PRIMARY_SERIAL = 'emulator-5678'
    $env:DXX_TEST_SECONDARY_SERIAL = 'emulator-5680'
    $env:DXX_TEST_PRIMARY_AVD = 'FixturePrimary'
    $env:DXX_TEST_SECONDARY_AVD = 'FixtureSecondary'
    $configured = Get-AndroidTestEmulatorSettings
    Assert-Equal 'emulator-5678' (Initialize-AndroidTestTarget -Serial emulator -NonInteractive) 'Configured emulator alias'
    Assert-Equal 'emulator-5680' $configured.SecondarySerial 'Configured secondary'
    Assert-Equal 'FixturePrimary' $configured.PrimaryAvd 'Configured primary AVD'
    Assert-Equal 'FixtureSecondary' $configured.SecondaryAvd 'Configured secondary AVD'
    Restore-EmulatorEnvironment
    # A protected fixture must not replace its profile if that emulator disappears
    $script:NoEmulatorRecovery = $true
    $script:fixtureEmulatorReady = $true
    function Test-EmulatorReadyForTests { return $script:fixtureEmulatorReady }
    function Test-EmulatorHealthy { throw 'Unexpected recovery health probe' }
    function Reconnect-AdbDevice { throw 'Unexpected recovery transport mutation' }
    Assert-Equal $true (Ensure-EmulatorHealthy) 'Owned healthy emulator remains usable'
    $script:fixtureEmulatorReady = $false
    $refused = $false
    try { Ensure-EmulatorHealthy | Out-Null } catch { $refused = $_ -match 'caller-owned emulator recovery is disabled' }
    Assert-Equal $true $refused 'Unavailable owned emulator fails before recovery'
    $refused = $false
    try { Invoke-LauncherStartupRecovery | Out-Null } catch { $refused = $_ -match 'caller-owned emulator recovery is disabled' }
    Assert-Equal $true $refused 'Owned launcher failure cannot restart an emulator'
    $script:NoEmulatorRecovery = $false
    $defaultRecovery = $false
    try { Invoke-LauncherStartupRecovery | Out-Null } catch { $defaultRecovery = $_ -match 'Unexpected recovery transport mutation' }
    Assert-Equal $true $defaultRecovery 'Disposable runner recovery remains available without the option'

    $ownerAst = [Management.Automation.Language.Parser]::ParseFile((Join-Path $PSScriptRoot 'test_xl_pog_runtime.ps1'), [ref]$null, [ref]$null)
    $identityFunction = $ownerAst.Find({ param($node)
            $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq 'Get-PogAvdName'
        }, $true)
    . ([scriptblock]::Create($identityFunction.Extent.Text))
    $script:avdReply = "OwnedFixture`r`nOK`r`n"
    $script:bootAvdReply = ''
    function Invoke-PogAdb {
        param($Arguments)
        switch ($Arguments -join ' ') {
            'emu avd name' { return $script:avdReply }
            'shell getprop ro.boot.qemu.avd_name' { return $script:bootAvdReply }
            default { throw "Unexpected identity command: $Arguments" }
        }
    }
    Assert-Equal 'OwnedFixture' (Get-PogAvdName) 'Capture caller-owned emulator name'
    Assert-Equal 'OwnedFixture' (Get-PogAvdName -Expected OwnedFixture) 'Allow restoration on the same profile'
    $script:avdReply = "OtherFixture`r`nOK`r`n"
    $refused = $false
    try { Get-PogAvdName -Expected OwnedFixture | Out-Null } catch { $refused = $_ -match 'refusing app mutation and restoration' }
    Assert-Equal $true $refused 'Refuse restoration onto a replacement profile'
    $script:avdReply = 'OK'
    $refused = $false
    try { Get-PogAvdName | Out-Null } catch { $refused = $_ -match 'Cannot verify' }
    Assert-Equal $true $refused 'Missing console and boot-property names are not an identity'
    $script:bootAvdReply = 'OwnedFixture'
    Assert-Equal 'OwnedFixture' (Get-PogAvdName -Expected OwnedFixture) 'Boot property identifies an empty console response'
    $script:bootAvdReply = 'OtherFixture'
    $refused = $false
    try { Get-PogAvdName -Expected OwnedFixture | Out-Null } catch { $refused = $_ -match 'refusing app mutation and restoration' }
    Assert-Equal $true $refused 'Boot-property fallback cannot restore onto a replacement profile'
    $script:bootAvdReply = ''

    function Get-FakeAdbDevices {
        'List of devices attached'
        'retroid device product:RP4Pro model:Retroid_Pocket_4_Pro transport_id:1'
        'unauthorized unauthorized transport_id:2'
        'offline offline transport_id:3'
        'emulator-5554 device model:sdk_gphone64 transport_id:4'
        'emulator-5556 device model:sdk_gphone64 transport_id:5'
        'phone2 device model:Second_Phone transport_id:6'
    }
    $discovered = @(Get-AndroidTestTargets -AdbPath Get-FakeAdbDevices)
    Assert-Equal "$((Get-AndroidTestEmulatorSettings).PrimarySerial),retroid,phone2" ($discovered.Serial -join ',') 'Discovery excludes unavailable transports and duplicate emulator choices'
    Assert-Equal 'Retroid Pocket 4 Pro [retroid]' $discovered[1].Label 'Device label'
    $targets = @(
        [pscustomobject]@{ Serial = 'emulator-5554'; Label = 'emulator' },
        [pscustomobject]@{ Serial = 'retroid'; Label = 'Retroid Pocket 4 Pro' },
        [pscustomobject]@{ Serial = 'phone2'; Label = 'Second phone' }
    )
    $script:choices = [Collections.Queue]::new()
    foreach ($choice in @('wrong', '0', '4', '2')) { $script:choices.Enqueue($choice) }
    Assert-Equal 'retroid' (Select-AndroidTestTarget -Targets $targets -ReadChoice { $script:choices.Dequeue() }) 'Picker validation'
    Assert-Equal 'emulator-5554' (Select-AndroidTestTarget -Targets $targets -ReadChoice { '' }) 'Picker default'
    Assert-Equal 'phone2' (Initialize-AndroidTestTarget -Serial 'phone2' -NonInteractive) 'Explicit serial overrides environment'
    Assert-Equal 'com.dxxredux.app.nsdtest' $script:PACKAGE 'Isolated physical package'
    Assert-Equal 'phone2' (Initialize-AndroidTestTarget -NonInteractive) 'Inherited selection'
    $child = & (Get-Process -Id $PID).Path -NoProfile -NonInteractive -Command '$env:ANDROID_SERIAL, $env:DXX_TEST_PACKAGE'
    Assert-Equal 0 $LASTEXITCODE 'Child process exit code'
    Assert-Equal 'phone2|com.dxxredux.app.nsdtest' ($child -join '|') 'Child target inheritance'
    $broadcast = @('shell', 'am', 'broadcast', '-a', 'com.dxxredux.AUTOMATE')
    $scoped = @(Get-TestPackageAdbArguments -Arguments $broadcast)
    Assert-Equal '-p,com.dxxredux.app.nsdtest' ($scoped[-2..-1] -join ',') 'Broadcast package isolation'
    Assert-Equal ($scoped -join ',') ((Get-TestPackageAdbArguments -Arguments $scoped) -join ',') 'Broadcast scope is idempotent'

    $script:powerCalls = @()
    function Adb {
        param($AdbArgs)
        $script:powerCalls += ($AdbArgs -join ' ')
        if ($AdbArgs[1] -eq 'settings') { return '0' }
    }
    function Adb-Dev {
        param($Serial, $AdbArgs)
        Assert-Equal 'phone2' $Serial 'Restore the leased target even if the current target changes'
        $script:powerCalls += ($AdbArgs -join ' ')
        if ($AdbArgs[2] -eq 'get') { return '0' }
    }
    $powerSession = Start-AndroidTestPowerSession
    $env:ANDROID_SERIAL = 'emulator-5554'
    Stop-AndroidTestPowerSession -Session $powerSession
    Assert-Equal $true ($script:powerCalls -contains 'shell svc power stayon true') 'Enable test stay-awake'
    Assert-Equal $true ($script:powerCalls -contains 'shell settings put global stay_on_while_plugged_in 0') 'Restore original power setting'
    $callCount = $script:powerCalls.Count
    Assert-Equal $null (Start-AndroidTestPowerSession) 'Emulator power settings are unchanged'
    Assert-Equal $callCount $script:powerCalls.Count 'No emulator power calls'
    $env:ANDROID_SERIAL = 'phone2'

    $script:logPriority = ''
    $script:unverifiedLogPriority = $false
    function Adb {
        param($AdbArgs)
        if ($AdbArgs[1] -eq 'getprop' -and $script:unverifiedLogPriority) { return 'I' }
        if ($AdbArgs[1] -eq 'getprop') { return $script:logPriority }
        if ($AdbArgs[1] -eq 'setprop') { $script:logPriority = $AdbArgs[3] }
    }
    function Adb-Dev {
        param($Serial, $AdbArgs)
        Assert-Equal 'phone2' $Serial 'Restore log priority on the original target'
        if ($AdbArgs[1] -eq 'getprop') { return $script:logPriority }
        if ($AdbArgs[1] -eq 'setprop') {
            $script:logPriority = if ($AdbArgs[3] -eq "''") { '' } else { $AdbArgs[3] }
        }
    }
    foreach ($originalPriority in @('', 'I', 'D')) {
        $script:logPriority = $originalPriority
        $logSession = Start-AndroidTestDebugLogSession
        Assert-Equal 'D' $script:logPriority 'Enable diagnostic debug records'
        $env:ANDROID_SERIAL = 'emulator-5554'
        Stop-AndroidTestDebugLogSession -Session $logSession
        Assert-Equal $originalPriority $script:logPriority 'Restore prior diagnostic log priority'
        $env:ANDROID_SERIAL = 'phone2'
    }
    $script:logPriority = 'I'
    $script:unverifiedLogPriority = $true
    $failed = $false
    try { Start-AndroidTestDebugLogSession | Out-Null } catch { $failed = $_ -match 'Cannot enable' }
    Assert-Equal $true $failed 'Refuse an unverified diagnostic log priority'
    Assert-Equal 'I' $script:logPriority 'Roll back after log priority verification fails'
    $script:unverifiedLogPriority = $false

    function Confirm-EmulatorHealthWithAdbRecovery { return $false }
    $failed = $false
    try { Ensure-EmulatorHealthy | Out-Null } catch { $failed = $_ -match 'unavailable' }
    Assert-Equal $true $failed 'Offline physical target must fail without starting an emulator'
    function Reconnect-AdbDevice { }
    function Confirm-EmulatorHealthWithAdbRecovery { return $true }
    function Wake-AndroidTestTarget { }
    function Start-PrimarySetupActivity { return $true }
    Assert-Equal $true (Invoke-LauncherStartupRecovery) 'Physical recovery restarts only the app'

    # Exercise the real suite preflight with mocked transports and provisioning
    $suitePath = Join-Path $PSScriptRoot '../run_all_tests.ps1'
    $suiteAst = [Management.Automation.Language.Parser]::ParseFile($suitePath, [ref]$null, [ref]$null)
    foreach ($functionName in @('Install-SuiteTarget', 'Invoke-PrimaryEmulatorPreflight')) {
        $functionAst = $suiteAst.Find({ param($node)
                $node -is [Management.Automation.Language.FunctionDefinitionAst] -and $node.Name -eq $functionName
            }, $true)
        . ([scriptblock]::Create($functionAst.Extent.Text))
    }
    $script:suiteRequiresStandardGameData = $true
    $script:singleTestSerial = 'phone2'
    function Ensure-EmulatorHealthy { return $true }
    function Install-AppAndData { param($Serial); Assert-Equal 'phone2' $Serial 'Provision selected phone'; return $true }
    function Invoke-SetupActivityPreflight { param($Serial, [switch]$RequireStandardGameData); return $Serial -eq 'phone2' -and $RequireStandardGameData }
    function Start-SingleEmulator { throw 'Physical preflight must never boot an emulator' }
    Assert-Equal 'phone2' (Invoke-PrimaryEmulatorPreflight -RequireStandardGameData) 'Physical suite preflight'
    function Install-AppAndData { param($Serial); return $false }
    Assert-Equal $null (Invoke-PrimaryEmulatorPreflight -RequireStandardGameData) 'Failed device provisioning must stop preflight'
    Write-Host 'PASS: Android target selection, child inheritance and physical recovery'
} finally {
    Restore-EmulatorEnvironment
    $script:ANDROID_ROOT = $priorAndroidRoot
    $env:ANDROID_SERIAL = $priorSerial
    $env:DXX_TEST_PACKAGE = $priorPackage
}
