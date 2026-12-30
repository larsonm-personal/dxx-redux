param(
    [string]$Serial,
    [string]$AudioFile,
    [switch]$Install
)

$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot 'test_helpers.ps1')
if (-not $AudioFile) {
    $root = Get-TestGameDataRoot -RepoRoot $script:REPO_ROOT
    $AudioFile = Join-Path $root 'music/D1 macplay mp3/03 The Escape.mp3'
}
if (-not (Test-Path -LiteralPath $AudioFile -PathType Leaf)) { throw "Pass -AudioFile with an MP3 longer than 20 seconds" }
$previousSerial = $env:ANDROID_SERIAL
$previousPackage = $env:DXX_TEST_PACKAGE
$devicePath = $null
$appPath = $null
try {
    $Serial = Initialize-AndroidTestTarget -Serial $Serial
    Assert-IsolatedPhysicalTestApp
    Ensure-EmulatorHealthy | Out-Null
    if ($Install -and -not (Install-ApkOnDevice -Serial $Serial)) { throw 'APK installation failed' }
    $apiLevel = [int](Adb-Timeout -AdbArgs @('shell', 'getprop', 'ro.build.version.sdk') -Seconds 15)
    if ($Install -and $apiLevel -ge 33) {
        $instrumentationApk = Get-AndroidTestApkPath -Instrumentation
        $installed = Adb-Timeout -AdbArgs @('install', '-r', '-t', $instrumentationApk) -Seconds 180
        if ($installed -notmatch 'Success') { throw 'Preview media instrumentation installation failed' }
    }
    $name = "preview-media-$([guid]::NewGuid().ToString('N')).mp3"
    $devicePath = "/data/local/tmp/$name"
    if (-not (Push-VerifiedDeviceFile -LocalPath $AudioFile -DevicePath $devicePath)) { throw 'MP3 push failed' }

    # The older launcher script expects a fixed fixture name
    if ($apiLevel -lt 33) { $name = 'preview-media-test.mp3' }
    Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'mkdir', '-p', 'files') | Out-Null
    & $script:ADB -s $Serial shell run-as $script:PACKAGE cp $devicePath "files/$name"
    if ($LASTEXITCODE -ne 0) { throw "MP3 staging failed" }
    $appPath = "files/$name"
    Adb -AdbArgs @('logcat', '-c') | Out-Null
    if ($apiLevel -ge 33) {
        # Observe the exact global media-key recipient before the unchanged control assertions
        Adb-Timeout -AdbArgs @('shell', 'am', 'force-stop', $script:PACKAGE) -Seconds 15 | Out-Null
        $result = Adb-Timeout -AdbArgs @('shell', 'am', 'instrument', '-w', '-e', 'suite', 'preview_media_controls', '-e', 'audio_path', $name,
            "$($script:PACKAGE).test/com.dxxredux.app.RecoveryInstrumentation") -Seconds 180
        Write-Output $result
        $testExitCode = if ($result -match 'PASS: platform-routed MIDI, CD and MP3 preview controls' -and
            $result -notmatch 'FAIL:|INSTRUMENTATION_FAILED|Process crashed') { 0 } else { 1 }
        $controls = Adb-Timeout -AdbArgs @('logcat', '-d', '-v', 'threadtime', '-s', 'DXX-Launcher:V', '*:S') -Seconds 15
        ($controls -split '\r?\n' | Where-Object { $_ -match 'preview-media-test' } | Select-Object -Last 50) | ForEach-Object { Write-Host $_ }
    } else {
        & (Join-Path $PSScriptRoot "run_test.ps1") -ScriptName test_launcher_media_controls.jsonc -Game d2 -Serial $Serial -TimeoutSeconds 180
        $testExitCode = $LASTEXITCODE
    }
    if ($testExitCode -ne 0) {
        # Keep the original failure while retaining platform routing evidence
        try {
            $setup = Adb-Timeout -AdbArgs @('shell', 'settings', 'get', 'secure', 'user_setup_complete') -Seconds 15
            $provisioned = Adb-Timeout -AdbArgs @('shell', 'settings', 'get', 'global', 'device_provisioned') -Seconds 15
            Write-Host "Media routing prerequisites: user_setup_complete=$setup device_provisioned=$provisioned"
            $sessions = Adb-Timeout -AdbArgs @('shell', 'dumpsys', 'media_session') -Seconds 15
            Write-Host 'Media routing state after failed preview controls:'
            ($sessions -split '\r?\n' | Select-Object -First 40) | ForEach-Object { Write-Host $_ }
            $routing = Adb-Timeout -AdbArgs @('logcat', '-d', '-v', 'threadtime', '-s', 'MediaSessionService:V', 'MediaSessionStack:V', '*:S') -Seconds 15
            Write-Host 'Recent platform media-key routing:'
            ($routing -split '\r?\n' | Select-Object -Last 40) | ForEach-Object { Write-Host $_ }
        } catch {
            Write-Warning "Media routing diagnostics unavailable: $_"
        }
    }
} finally {
    if ($appPath) { Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'rm', '-f', $appPath) | Out-Null }
    if ($devicePath) { Adb -AdbArgs @('shell', 'rm', '-f', $devicePath) | Out-Null }
    $env:ANDROID_SERIAL = $previousSerial
    $env:DXX_TEST_PACKAGE = $previousPackage
}
exit $testExitCode
