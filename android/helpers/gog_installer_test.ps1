# Dot-source after test_helpers.ps1

function Get-GogTestInstaller {
    param(
        [Parameter(Mandatory)][ValidateSet('d1', 'd2')][string]$Game,
        [string]$GogInstallerPath,
        [string]$InstallerVariant
    )

    if (-not $InstallerVariant) {
        $InstallerVariant = if ($GogInstallerPath -like '*.pkg') { "$($Game)_mac_pkg" } else { "$($Game)_windows_exe" }
    }

    # Both the device path and the installer label come from the launcher script
    $scripts = @{ d1 = 'test_gog_installer_d1_unified.jsonc'; d2 = 'test_gog_installer_redbook_unified.jsonc' }
    $scriptName = $scripts[$Game]
    $params = Get-ScriptParams -ScriptPath (Join-Path $script:ANDROID_ROOT "game_scripts/$scriptName")
    $option = $params.INSTALLER_VARIANT.options.$InstallerVariant
    if (-not $option.INSTALLER_DEVICE_PATH) { throw "No $InstallerVariant installer in $scriptName" }

    if ($GogInstallerPath) {
        $leaf = Split-Path -Leaf $GogInstallerPath
        $other = if ($Game -eq 'd1') { 'd2' } else { 'd1' }
        $otherParams = Get-ScriptParams -ScriptPath (Join-Path $script:ANDROID_ROOT "game_scripts/$($scripts[$other])")
        foreach ($entry in $otherParams.INSTALLER_VARIANT.options.PSObject.Properties) {
            if ($leaf -eq (Split-Path -Leaf $entry.Value.INSTALLER_DEVICE_PATH)) {
                throw "Use the $other installer test for $leaf"
            }
        }
    } else {
        $root = if ($env:DXX_TEST_GAME_DATA_ROOT) { $env:DXX_TEST_GAME_DATA_ROOT } else { Join-Path $script:REPO_ROOT 'game_data' }
        $leaf = Split-Path -Leaf $option.INSTALLER_DEVICE_PATH
        $GogInstallerPath = Join-Path $root "gog installers/$leaf"
    }
    if (-not (Test-Path -LiteralPath $GogInstallerPath -PathType Leaf)) {
        throw "Installer not found at $GogInstallerPath. Pass -GogInstallerPath"
    }
    return @{
        LocalPath = $GogInstallerPath
        DevicePath = $option.INSTALLER_DEVICE_PATH
        Label = $option.INSTALLER_LABEL
        Variant = $InstallerVariant
        ScriptName = $scriptName
    }
}

function Invoke-GogInstallerTest {
    param(
        [Parameter(Mandatory)][ValidateSet('d1', 'd2')][string]$Game,
        [string]$GogInstallerPath,
        [string]$InstallerVariant,
        [switch]$SkipPush,
        [int]$TimeoutSeconds = 300,
        [string]$Serial
    )

    $installer = Get-GogTestInstaller -Game $Game -GogInstallerPath $GogInstallerPath -InstallerVariant $InstallerVariant
    $testSet = if ($Game -eq 'd1') { 'gog_d1_test' } else { 'gog_redbook_test' }
    $previousSerial = $env:ANDROID_SERIAL
    $previousPackage = $env:DXX_TEST_PACKAGE
    try {
        $Serial = Initialize-AndroidTestTarget -Serial $Serial
        Assert-IsolatedPhysicalTestApp
        Ensure-EmulatorHealthy | Out-Null
        Write-Status "Using installer variant: $($installer.Label)"
        if (-not (Push-VerifiedDeviceFile -LocalPath $installer.LocalPath -DevicePath $installer.DevicePath -SkipPush:$SkipPush)) {
            throw 'GOG installer push failed'
        }
        try {
            & "$PSScriptRoot/run_test.ps1" -ScriptName $installer.ScriptName -TimeoutSeconds $TimeoutSeconds -Game $Game -Params @{
                INSTALLER_VARIANT = $installer.Variant
            }
            if ($LASTEXITCODE) { throw "$($installer.Label) test failed" }
        } finally {
            if (-not $SkipPush) {
                Adb -AdbArgs @('shell', "rm -f '$($installer.DevicePath)'") | Out-Null
            }
            # Close native audio handles and release only the named test set
            if (-not (Start-SetupActivity -Serial $Serial)) { throw "Could not release $testSet" }
            $broadcast = @('shell', 'am', 'broadcast', '-a', 'com.dxxredux.SETUP_COMMAND',
                '-p', $script:PACKAGE, '--es', 'command')
            $state = Adb -AdbArgs @('shell', 'run-as', $script:PACKAGE, 'cat', 'files/file_sets.json')
            if ($Game -eq 'd2' -and $state -and ($state | ConvertFrom-Json).active -eq $testSet) {
                # The shared playlist outlives the set. Never clear another set's sources
                $result = Adb -AdbArgs ($broadcast + 'clear_audio_sources')
                if ($result -notmatch 'Broadcast completed: result=0') { throw "Failed to release $testSet audio ($result)" }
            }
            $result = Adb -AdbArgs ($broadcast + @('delete_set', '--es', 'name', $testSet))
            if ($result -notmatch 'Broadcast completed: result=0') { throw "Failed to delete $testSet ($result)" }
        }
    } finally {
        $env:ANDROID_SERIAL = $previousSerial
        $env:DXX_TEST_PACKAGE = $previousPackage
    }
}
