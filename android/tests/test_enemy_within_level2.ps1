#!/usr/bin/env pwsh
param([string]$Serial, [switch]$NoEmulatorRecovery)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../helpers/test_helpers.ps1')
$repoRoot = Split-Path (Split-Path $PSScriptRoot)
$previousSerial = $env:ANDROID_SERIAL
$Serial = Initialize-AndroidTestTarget -Serial $Serial
Assert-IsolatedPhysicalTestApp
$fixtures = Join-Path $repoRoot 'android/temp/enemy-within-fixtures'
& (Join-Path $PSScriptRoot '../helpers/retain-recent-artifacts.ps1') -Artifacts $fixtures
New-Item -ItemType Directory -Force $fixtures | Out-Null
$enemy = Join-Path $fixtures 'ewithin-rebirth.zip'
if (-not (Test-Path -LiteralPath $enemy)) {
    $source = Join-Path (Get-TestGameDataRoot -RepoRoot $repoRoot) 'mission_files/ewithin-versions.zip'
    $archive = [IO.Compression.ZipFile]::OpenRead($source)
    try {
        $entry = @($archive.Entries | Where-Object { $_.Name -eq 'ewithin-rebirth.zip' })
        if ($entry.Count -ne 1) { throw 'Expected one rebirth campaign in fixture' }
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry[0], $enemy)
    } finally { $archive.Dispose() }
}
if ((Get-FileHash -LiteralPath $enemy -Algorithm SHA256).Hash.ToLowerInvariant() -ne
    'bf8e9f58ef6993f44df5b94f38efd0235bb407485267948a4d0eaaa0a6aa8c84') {
    throw 'Enemy Within fixture differs from the phone report'
}
$remote = '/data/local/tmp/ewithin-rebirth.zip'
$fixture = 'files/mission_zip_batch_cache/ewithin-rebirth.zip'
try {
    Adb -AdbArgs @('push', $enemy, $remote) -Seconds 180 | Out-Null
    Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'mkdir', '-p', 'files/mission_zip_batch_cache') | Out-Null
    Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'cp', $remote, $fixture) -Seconds 180 | Out-Null
    $stagedSize = Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'stat', '-c', '%s', $fixture)
    if ("$stagedSize".Trim() -ne "$((Get-Item -LiteralPath $enemy).Length)") { throw 'Could not stage complete mission fixture' }
    # Release the transfer copy before import and extraction allocate their working space
    Adb -AdbArgs @('shell', 'rm', '-f', $remote) | Out-Null
    Adb -AdbArgs @('logcat', '-c') | Out-Null
    & (Join-Path $PSScriptRoot '../helpers/run_test.ps1') -Serial $Serial -ScriptName test_enemy_within_level2.jsonc `
        -Game d2 -TimeoutSeconds 180 -NoEmulatorRecovery:$NoEmulatorRecovery
    if ($LASTEXITCODE -ne 0) { throw 'Enemy Within Level 2 integration failed' }
} finally {
    Adb -AdbArgs @('shell', 'am', 'force-stop', $script:PACKAGE) | Out-Null
    Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'rm', '-f', $fixture) | Out-Null
    Adb -AdbArgs @('shell', 'rm', '-f', $remote) | Out-Null
    if ($previousSerial) { $env:ANDROID_SERIAL = $previousSerial } else { Remove-Item Env:\ANDROID_SERIAL -ErrorAction SilentlyContinue }
}
