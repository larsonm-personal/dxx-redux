#!/usr/bin/env pwsh

$ErrorActionPreference = "Stop"
$androidRoot = Split-Path -Parent $PSScriptRoot
. (Join-Path $PSScriptRoot 'input_demo_game_data.ps1')

$tempParent = [IO.Path]::GetFullPath((Join-Path $androidRoot "temp"))
$tempRoot = [IO.Path]::GetFullPath((Join-Path $tempParent "standard_game_data_resolution_$PID"))
if (-not $tempRoot.StartsWith($tempParent + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Temporary test directory is outside android/temp"
}

$previousDataRoot = $env:DXX_TEST_GAME_DATA_ROOT
$fixtureLock = $null
& (Join-Path $androidRoot 'helpers/retain-recent-artifacts.ps1') -Artifacts $tempRoot -DirectoryPrefix standard_game_data_resolution_
New-Item -ItemType Directory -Path $tempRoot -ErrorAction Stop | Out-Null
try {
    $env:DXX_TEST_GAME_DATA_ROOT = $null
    $fixtureLock = [IO.File]::Open((Join-Path $tempRoot 'producer.lock'), [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
    $wrongDir = Join-Path $tempRoot "wrong"
    $validDir = Join-Path $tempRoot "game_data/CD images/retail disc/data_tracks/descent"
    New-Item -ItemType Directory -Force -Path $wrongDir, $validDir | Out-Null
    Set-Content -LiteralPath (Join-Path $wrongDir "DESCENT.HOG") -Value "wrong hog" -NoNewline
    Set-Content -LiteralPath (Join-Path $wrongDir "DESCENT.PIG") -Value "wrong pig" -NoNewline
    Set-Content -LiteralPath (Join-Path $validDir "DESCENT.HOG") -Value "expected hog" -NoNewline
    Set-Content -LiteralPath (Join-Path $validDir "DESCENT.PIG") -Value "expected pig" -NoNewline

    $dependencies = @(
        @{file = "descent.hog"; sha256 = (Get-FileHash -LiteralPath (Join-Path $validDir "DESCENT.HOG") -Algorithm SHA256).Hash }
        @{file = "descent.pig"; sha256 = (Get-FileHash -LiteralPath (Join-Path $validDir "DESCENT.PIG") -Algorithm SHA256).Hash }
    )
    $selection = Resolve-StandardGameDataDirectory -Candidates @($wrongDir, $validDir) -Dependencies $dependencies -Label "test"
    if ($selection.Path -cne (Resolve-Path -LiteralPath $validDir).Path) {
        throw "Resolver accepted a filename-only candidate with mismatched hashes"
    }
    if ($selection.Hashes.Count -ne 2) {
        throw "Resolver did not report every validated hash"
    }

    $discovered = @(Get-StandardGameDataCandidates -RepoRoot $tempRoot -Game d1)
    $fromMedia = Resolve-StandardGameDataDirectory -Candidates $discovered -Dependencies $dependencies -Label 'extracted media'
    if ($fromMedia.Path -cne $selection.Path) { throw 'Extracted uppercase CD data was not discovered and validated' }

    $rejected = $false
    try {
        Resolve-StandardGameDataDirectory -Candidates @($wrongDir) -Dependencies $dependencies -Label "test" | Out-Null
    } catch {
        $rejected = $_.Exception.Message -like "*matching pinned hashes not found*"
    }
    if (-not $rejected) {
        throw "Resolver did not reject the mismatched candidate"
    }

    $standardD1 = @(Get-StandardGameDataDeps | Where-Object { $_.file -in @("descent.hog", "descent.pig") })
    if ($standardD1.Count -ne 2 -or $standardD1[1].sha256 -cne "093f9cc029200e9d71d5e14f2f06e5e876a658dd64dc664d6911c5d24d7b64fe") {
        throw "Pinned DOS D1 data dependencies changed unexpectedly"
    }

    $otherDisc = Join-Path $tempRoot 'other disc'
    New-Item -ItemType Directory -Path $otherDisc | Out-Null
    Move-Item -LiteralPath (Join-Path $validDir 'DESCENT.PIG') -Destination $otherDisc
    $sources = @($wrongDir, $validDir, $otherDisc)
    $stagePath = Join-Path $tempRoot 'combined data'
    $stage = New-StandardGameDataStage -Destination $stagePath -Candidates $sources -Dependencies $dependencies
    if ($stage.Hashes.Count -ne 2 -or (Get-ChildItem -LiteralPath $stage.Path -File | Where-Object Name -ceq 'descent.hog').Count -ne 1) {
        throw 'Combined data stage did not validate and normalize filenames'
    }
    Set-Content -LiteralPath (Join-Path $stage.Path 'descent.hog') -Value 'changed copy'
    if ((Get-FileHash -LiteralPath (Join-Path $validDir 'DESCENT.HOG')).Hash -ne $dependencies[0].sha256) {
        throw 'Changing staged data modified its source'
    }
    $rejected = $false
    try { New-StandardGameDataStage -Destination $stagePath -Candidates $sources -Dependencies $dependencies | Out-Null }
    catch { $rejected = $_ -match 'already exists' }
    if (-not $rejected -or (Get-Content -LiteralPath (Join-Path $stagePath 'descent.hog') -Raw).Trim() -ne 'changed copy') {
        throw 'Staging replaced an existing directory'
    }

    # The corpus adapter passes only HogDir, leaving D1-in-D2 automatic staging
    $splitRoot = Join-Path $tempRoot 'split-retail'
    $splitDependencies = @(Get-StandardGameDataDeps)
    foreach ($dependency in $splitDependencies) {
        $game = if ($dependency.file -in @('descent.hog', 'descent.pig')) { 'd1' } else { 'd2' }
        $directory = Join-Path $splitRoot "game_data/retail-ci/$game"
        New-Item -ItemType Directory -Force -Path $directory | Out-Null
        $file = Join-Path $directory $dependency.file
        [IO.File]::WriteAllText($file, "synthetic $($dependency.file)")
        $dependency.sha256 = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash
    }
    $splitCandidates = @(Get-StandardGameDataCandidates -RepoRoot $splitRoot -Game d2) +
    @(Get-StandardGameDataCandidates -RepoRoot $splitRoot -Game d1)
    $env:DXX_TEST_GAME_DATA_ROOT = Join-Path $splitRoot 'game_data'
    foreach ($game in @('d1', 'd2')) {
        $candidates = @(Get-StandardGameDataCandidates -RepoRoot $tempRoot -Game $game)
        if ((Join-Path $env:DXX_TEST_GAME_DATA_ROOT "retail-ci/$game") -notin $candidates -or $validDir -in $candidates) {
            throw "External $game lookup mixed the checkout and shared game files"
        }
    }
    $hostConfig = Get-InputDemoGameConfig -RepoRoot $tempRoot -Game d1
    if ($hostConfig.RequiredHashes.Count -ne 2 -or (Get-InputDemoGameConfig -RepoRoot $tempRoot -Game d2).RequiredHashes.Count -ne 3) {
        throw 'Retail replay requires the two D1 or three D2 base files'
    }
    $hostConfig.RequiredHashes = @($splitDependencies | Where-Object file -in $hostConfig.RequiredFiles)
    $hostConfig.DefaultDataDirs = @($stagePath)
    $externalD1 = Join-Path $env:DXX_TEST_GAME_DATA_ROOT 'retail-ci/d1'
    $found = Resolve-InputDemoDataDir -RepoRoot $tempRoot -Config $hostConfig
    if ($found -cne $externalD1) { throw 'The replay resolver chose the checkout despite an external data root' }
    $index = Join-Path $env:DXX_TEST_GAME_DATA_ROOT 'game_data_index.txt'
    $rows = @($hostConfig.RequiredHashes | ForEach-Object { "$($_.sha256)  game_data/retail-ci/d1/$($_.file)" })
    Set-Content -LiteralPath $index -Value ($rows + 'unused  game_data/missing')
    $fromIndex = @(Get-InputDemoIndexedDataDirCandidates -RepoRoot $tempRoot -Config $hostConfig)
    if ($fromIndex.Count -ne 1 -or $fromIndex[0] -cne $externalD1) { throw 'Replay index paths must use the external data root' }
    & {
        function Get-InputDemoIndexedDataDirCandidates { throw 'Explicit data must bypass index generation' }
        $explicit = Resolve-InputDemoDataDir -RepoRoot $tempRoot -Config $hostConfig -RequestedDataDir $stagePath
        if ($explicit -cne $stagePath) { throw 'Explicit replay data lost priority' }
        $incomplete = Join-Path $tempRoot 'incomplete'
        New-Item -ItemType Directory -Path $incomplete | Out-Null
        Set-Content -LiteralPath (Join-Path $incomplete 'Descent.HOG') -Value 'staged'
        try {
            Resolve-InputDemoDataDir -RepoRoot $tempRoot -Config $hostConfig -RequestedDataDir $incomplete | Out-Null
            throw 'An incomplete staged capture silently used other game files'
        } catch {
            if ($_.Exception.Message -notlike '*incomplete missing: DESCENT.PIG*') { throw }
        }
    }
    $cdScript = Join-Path $tempRoot 'game_data/extract_all_cds.ps1'
    Set-Content -LiteralPath $cdScript -Value "throw 'Read-only fixtures must not run extractors'"
    $previousSkip = $env:DXX_SKIP_AUTO_EXTRACT_GAME_DATA
    try {
        $env:DXX_SKIP_AUTO_EXTRACT_GAME_DATA = $null
        if (Get-LocalGameDataExtractors -RepoRoot $tempRoot) { throw 'External media enabled local extraction' }
        $env:DXX_TEST_GAME_DATA_ROOT = $null
        if ((Get-LocalGameDataExtractors -RepoRoot $tempRoot) -cne $cdScript) { throw 'Local disc sources were not discovered' }
        $env:DXX_SKIP_AUTO_EXTRACT_GAME_DATA = '1'
        if (Get-LocalGameDataExtractors -RepoRoot $tempRoot) { throw 'Disabled local extraction was offered' }
    } finally {
        $env:DXX_SKIP_AUTO_EXTRACT_GAME_DATA = $previousSkip
    }
    $combined = New-StandardGameDataStage -Destination (Join-Path $tempRoot 'd1-in-d2') -Candidates $splitCandidates -Dependencies $splitDependencies
    if ($combined.Hashes.Count -ne 11) { throw 'Split retail inputs did not produce the complete D1-in-D2 stage' }
    [IO.File]::WriteAllText((Join-Path $splitRoot 'game_data/retail-ci/d2/descent2.ham'), 'wrong edition')
    $rejected = $false
    try { New-StandardGameDataStage -Destination (Join-Path $tempRoot 'bad-d1-in-d2') -Candidates $splitCandidates -Dependencies $splitDependencies | Out-Null }
    catch { $rejected = $_ -match 'matching pinned hash not found' }
    if (-not $rejected) { throw 'Combined retail staging accepted a mismatched D2 dependency' }

    $failedStage = Join-Path $tempRoot 'failed stage'
    $originalResolver = ${function:Resolve-StandardGameDataDirectory}
    try {
        function Resolve-StandardGameDataDirectory {
            param($Candidates, $Dependencies, $Label)
            if (-not (Test-Path -LiteralPath (Join-Path $Candidates[0] 'descent.hog'))) { throw 'Fixture failed before copying data' }
            throw 'Injected stage verification failure'
        }
        $rejected = $false
        try { New-StandardGameDataStage -Destination $failedStage -Candidates $sources -Dependencies $dependencies | Out-Null }
        catch { $rejected = $_ -match 'Injected stage verification failure' }
        if (-not $rejected -or (Test-Path -LiteralPath $failedStage)) { throw 'Failed verification left copied game data behind' }
    } finally { Set-Item Function:Resolve-StandardGameDataDirectory -Value $originalResolver }

    Write-Host 'PASS: pinned data discovery, mixed-source staging, source isolation, existing-directory protection and failure cleanup'
} finally {
    $env:DXX_TEST_GAME_DATA_ROOT = $previousDataRoot
    if ($fixtureLock) { $fixtureLock.Dispose() }
    if (Test-Path -LiteralPath $tempRoot) {
        Remove-Item -LiteralPath $tempRoot -Recurse -Force
    }
}
