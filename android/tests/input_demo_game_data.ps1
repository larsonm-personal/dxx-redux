#!/usr/bin/env pwsh
# Shared host-side game-data resolver for input-demo tests.

. (Join-Path (Split-Path $PSScriptRoot) 'helpers' 'standard_game_data.ps1')

function Get-InputDemoGameConfig {
    param(
        [Parameter(Mandatory)][string]$RepoRoot,
        [Parameter(Mandatory)][ValidateSet('d1', 'd2')][string]$Game,
        [ValidateSet('retail', 'shareware')][string]$DataEdition = 'retail'
    )

    if ($DataEdition -eq 'shareware') {
        . (Join-Path (Split-Path $PSScriptRoot) 'helpers/shareware_test_data.ps1')
        return Get-SharewareTestGameConfig -RepoRoot $RepoRoot -Game $Game
    }
    # A replay needs only the base archives. Extra palettes and sound banks are optional
    $required = if ($Game -eq 'd1') { 'DESCENT.HOG', 'DESCENT.PIG' } else { 'DESCENT2.HOG', 'DESCENT2.HAM', 'GROUPA.PIG' }
    $defaults = if ($Game -eq 'd1') {
        'game_data/extracted/d1 mac extracted', 'game_data_to_copy_to_emulator/data', 'game_data_to_copy_to_emulator/temp'
    } else {
        'game_data_to_copy_to_emulator/data', 'game_data_to_copy_to_emulator/temp', 'game_data/extracted/descent 2 demo 1-0_extracted'
    }
    return @{
        Name = $Game
        Mission = $Game
        TitleArg = if ($Game -eq 'd1') { '-notitles' } else { '-nomovies' }
        RequiredFiles = $required
        RequiredHashes = @(Get-StandardGameDataDeps | Where-Object file -in $required)
        DefaultDataDirs = @($defaults | ForEach-Object { Join-Path $RepoRoot $_ })
    }
}

function Get-InputDemoIndexedDataDirCandidates {
    param(
        [Parameter(Mandatory)][string]$RepoRoot,
        [Parameter(Mandatory)][hashtable]$Config
    )

    if (-not $Config.ContainsKey('RequiredHashes')) {
        return @()
    }

    $index = Read-StandardGameDataIndex -RepoRoot $RepoRoot
    if (-not $index) {
        return @()
    }

    $dirs = @()
    foreach ($entry in $Config.RequiredHashes) {
        $path = $index[$entry.Sha256.ToLowerInvariant()]
        if (-not $path) {
            return @()
        }
        $dirs += (Split-Path -Parent $path)
    }

    $uniqueDirs = @($dirs | Select-Object -Unique)
    if ($uniqueDirs.Count -eq 1) {
        return $uniqueDirs
    }
    return @()
}

function Get-InputDemoDiscoveredDataDirCandidates {
    param(
        [Parameter(Mandatory)][string]$RepoRoot,
        [Parameter(Mandatory)][hashtable]$Config
    )

    $firstRequired = $Config.RequiredFiles[0]
    $roots = if ($env:DXX_TEST_GAME_DATA_ROOT) {
        Get-TestGameDataRoot -RepoRoot $RepoRoot
    } else {
        Join-Path $RepoRoot 'game_data_to_copy_to_emulator'
        Join-Path $RepoRoot 'game_data/extracted'
        Join-Path $RepoRoot 'game_data/CD images'
        Join-Path $RepoRoot 'game_data/gog installers'
    }
    $roots | Where-Object { Test-Path -LiteralPath $_ -PathType Container } |
        ForEach-Object { Get-ChildItem -LiteralPath $_ -Recurse -File -ErrorAction SilentlyContinue } |
        Where-Object Name -eq $firstRequired | Select-Object -ExpandProperty DirectoryName | Sort-Object -Unique
}

function Get-InputDemoDataDirCandidates {
    param([string]$RepoRoot, [hashtable]$Config, [string]$RequestedDataDir, [switch]$NoExtraction)

    # A staged capture must never consult live data or index generators
    if ($RequestedDataDir) { return $RequestedDataDir }

    # Stream in priority order so a match skips later scans and extraction
    Get-InputDemoIndexedDataDirCandidates -RepoRoot $RepoRoot -Config $Config
    if (-not $env:DXX_TEST_GAME_DATA_ROOT) { $Config.DefaultDataDirs }
    Get-InputDemoDiscoveredDataDirCandidates -RepoRoot $RepoRoot -Config $Config
    if ($NoExtraction) { return }

    $extractors = @(Get-LocalGameDataExtractors -RepoRoot $RepoRoot)
    foreach ($extractor in $extractors) {
        Invoke-LocalGameDataExtractor -RepoRoot $RepoRoot -ScriptPath $extractor
        Get-InputDemoIndexedDataDirCandidates -RepoRoot $RepoRoot -Config $Config
    }
    if ($extractors) {
        Get-InputDemoDiscoveredDataDirCandidates -RepoRoot $RepoRoot -Config $Config
    }
}

function Resolve-InputDemoDataDir {
    param(
        [Parameter(Mandatory)][string]$RepoRoot,
        [Parameter(Mandatory)][hashtable]$Config,
        [string]$RequestedDataDir,
        [string]$Purpose = 'input-demo test',
        [switch]$NoExtraction
    )

    $problems = [Collections.Generic.List[string]]::new()
    $found = Get-InputDemoDataDirCandidates -RepoRoot $RepoRoot -Config $Config -RequestedDataDir $RequestedDataDir -NoExtraction:$NoExtraction |
        Where-Object {
            $candidate = $_
            if (-not (Test-Path -LiteralPath $candidate -PathType Container)) {
                $problems.Add("${candidate} missing: directory not found")
                return $false
            }
            $names = @(Get-ChildItem -LiteralPath $candidate -File -Name -ErrorAction SilentlyContinue)
            $missing = @($Config.RequiredFiles | Where-Object { $_ -notin $names })
            if ($missing) { $problems.Add("${candidate} missing: $($missing -join ', ')") }
            return -not $missing
        } | Select-Object -First 1
    if ($found) { return (Resolve-Path -LiteralPath $found).Path }

    $gameName = if ($Config.ContainsKey('Name')) { $Config.Name } else { 'game' }
    $details = ($problems | Select-Object -Unique) -join "`n"
    throw "Could not find a valid data dir for $gameName ($Purpose)`n$details"
}
