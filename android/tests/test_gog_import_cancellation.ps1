#!/usr/bin/env pwsh
# Exercise cancellation through the Android GOG import bridge with the original D1 installer
param([string]$Serial)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../helpers/test_helpers.ps1"
. "$PSScriptRoot/../helpers/gog_installer_test.ps1"
$source = (Get-GogTestInstaller -Game d1).LocalPath
$previousSerial = $env:ANDROID_SERIAL
$previousPackage = $env:DXX_TEST_PACKAGE
$name = "gog-test-$([guid]::NewGuid().ToString('N')).exe"
$devicePath = "/data/local/tmp/$name"
try {
    $Serial = Initialize-AndroidTestTarget -Serial $Serial
    Assert-IsolatedPhysicalTestApp
    try {
        Ensure-EmulatorHealthy | Out-Null
        Adb -AdbArgs @('logcat', '-c') | Out-Null
        if (-not (Push-VerifiedDeviceFile -LocalPath $source -DevicePath $devicePath)) { throw 'GOG installer push failed' }
        Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'mkdir', '-p', 'cache') | Out-Null
        Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'cp', $devicePath, "cache/$name") | Out-Null
        $result = Adb -Seconds 120 -AdbArgs @('shell', 'am', 'instrument', '-w', '-e', 'suite', 'gog_import_cancellation',
            '-e', 'installer', $name, "$($script:PACKAGE).test/com.dxxredux.app.RecoveryInstrumentation")
        Write-Output $result
        if ($result -notmatch 'PASS: GOG cancellation preserves existing files') { throw 'GOG cancellation test failed' }
    } finally {
        Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'rm', '-f', "cache/$name") | Out-Null
        Adb -AdbArgs @('shell', 'rm', '-f', $devicePath) | Out-Null
        New-Item -ItemType Directory -Path "$PSScriptRoot/../temp" -Force | Out-Null
        Adb -AdbArgs @('logcat', '-d') | Out-File "$PSScriptRoot/../temp/gog_import_cancellation.log" -Encoding utf8
    }
} finally {
    $env:ANDROID_SERIAL = $previousSerial
    $env:DXX_TEST_PACKAGE = $previousPackage
}
