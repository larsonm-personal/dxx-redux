#!/usr/bin/env pwsh

param(
    [ValidateSet('Host', 'Windows', 'Emulator')][string]$Engine = 'Host',
    [ValidateRange(0.000001, 1.0)][double]$SampleFraction = 1.0,
    [ValidateRange(0, [int]::MaxValue)][int]$SampleSeed = 0,
    [string]$SampleStatePath,
    [string[]]$ArchiveNames,
    [ValidateRange(0, 128)][int]$MaxParallel = 0,
    [switch]$IncludeBuiltInCounterstrike,
    [switch]$IncludeBuiltInFirstStrike,
    [switch]$RoutingDevelopmentSet,
    [switch]$NoBuild,
    [switch]$MissingOnly,
    [string]$XlResourceDirectory
)

Set-StrictMode -Version 3.0
$ErrorActionPreference = "Stop"
if ($XlResourceDirectory -and $Engine -eq 'Emulator') {
    throw 'For emulator scans, select XL resources in the launcher file set'
}

$scriptDir = Split-Path -Parent $PSCommandPath
$androidRoot = Split-Path -Parent $scriptDir
$repoRoot = Split-Path -Parent $androidRoot
. (Join-Path $scriptDir 'test_host_platform.ps1')
$zipDir = Join-Path $repoRoot "game_data\mission_files"
$stamp = Get-Date -Format "yyyyMMdd_HHmmss"
$outDir = Join-Path $androidRoot "temp\mission_zip_batch\regen_all_metadata_only_$stamp"
& (Join-Path $scriptDir "retain-recent-artifacts.ps1") -Artifacts $outDir
$gradle = Resolve-RegressionGradleWrapper -AndroidDir $androidRoot
$batch = Join-Path $scriptDir "run_mission_zip_batch.ps1"
$hostBatch = Join-Path $scriptDir "regenerate_all_mission_metadata_host.ps1"
. (Join-Path $scriptDir 'runtime_targeted_sampling.ps1')
. (Join-Path $scriptDir 'cd_level_metadata_sources.ps1')
. (Join-Path $scriptDir 'mission_archive_sources.ps1')
. (Join-Path $scriptDir 'routing_development_missions.ps1')

$routingArchivePaths = @()
if ($RoutingDevelopmentSet) {
    $routingMissions = @(Get-RoutingDevelopmentMissions)
    $routingArchivePaths = @($routingMissions.Archive | Where-Object { $_ } | ForEach-Object { Join-Path $zipDir $_ })
    $IncludeBuiltInCounterstrike = @($routingMissions | Where-Object BuiltInGame -eq 'd2').Count -gt 0
    $IncludeBuiltInFirstStrike = @($routingMissions | Where-Object BuiltInGame -eq 'd1').Count -gt 0
}

function Write-Status {
    param([string]$Message, [string]$Color = "Cyan")
    Write-Host "[$([DateTime]::Now.ToString('HH:mm:ss'))] $Message" -ForegroundColor $Color
}

$archiveSources = @(Get-AvailableMissionArchiveSources -Sources (Get-MissionArchiveSources -RepoRoot $repoRoot))
if (-not (Test-Path -LiteralPath $gradle -PathType Leaf)) {
    throw "Gradle wrapper not found: $gradle"
}
if (-not (Test-Path -LiteralPath $batch -PathType Leaf)) {
    throw "Mission metadata batch runner not found: $batch"
}
if (-not $MissingOnly -and -not (Test-Path -LiteralPath $hostBatch -PathType Leaf)) {
    throw "Host mission metadata batch runner not found: $hostBatch"
}

$archiveItemsBySource = @{}
foreach ($source in $archiveSources) {
    $archiveItemsBySource[$source.Id] = if ($MissingOnly) {
        @(Get-MissingMissionMetadataArchives -Source $source)
    } else {
        @(Get-MissionArchives -Source $source)
    }
}
$eligibleArchiveCount = @($archiveItemsBySource.Values | ForEach-Object { $_ }).Count
if ($MissingOnly -and $eligibleArchiveCount -eq 0) {
    Write-Status "All mission archives already have regression JSON files" "Green"
    exit 0
}

if ($Engine -in @('Host', 'Windows')) {
    $hostArgs = @{ MaxParallel = $MaxParallel }
    if ($XlResourceDirectory) { $hostArgs.XlResourceDirectory = $XlResourceDirectory }
    if ($IncludeBuiltInCounterstrike) { $hostArgs.IncludeBuiltInCounterstrike = $true }
    if ($IncludeBuiltInFirstStrike) { $hostArgs.IncludeBuiltInFirstStrike = $true }
    if ($NoBuild) { $hostArgs.NoBuild = $true }
    if ($routingArchivePaths.Count -gt 0) {
        $hostArgs.ArchivePaths = $routingArchivePaths
        $routingCdSourceIds = @($routingMissions | ForEach-Object {
                $property = $_.PSObject.Properties['CdSourceId']
                if ($null -ne $property) { $property.Value }
            } | Where-Object { $_ })
        $hostArgs.CdSourceIds = if ($routingCdSourceIds.Count) { $routingCdSourceIds } else { @('__none__') }
    } elseif ($ArchiveNames) {
        $hostArgs.ArchiveNames = @($ArchiveNames)
        $hostArgs.CdSourceIds = @('__none__')
    } elseif ($MissingOnly) {
        $hostArgs.ArchiveNames = @($archiveItemsBySource.Values | ForEach-Object { $_ } | Select-Object -ExpandProperty Name)
        $hostArgs.CdSourceIds = @('__none__')
    } elseif ($SampleFraction -lt 1.0) {
        if ($SampleSeed -eq 0) { $SampleSeed = Get-Random -Minimum 1 -Maximum ([int]::MaxValue) }
        $selectedNames = @()
        foreach ($source in $archiveSources) {
            $items = @($archiveItemsBySource[$source.Id])
            $selectedNames += @(Select-RuntimeHashRingFractionItems -Items $items -Fraction $SampleFraction `
                    -Seed ($SampleSeed -bxor 401) -StatePath $SampleStatePath `
                    -RingName "regenerate:metadata:archives:$($source.Id)" | Select-Object -ExpandProperty Name)
        }
        if ($selectedNames.Count -eq 0) {
            Write-Status 'Host metadata sample selected no mission archives' 'Yellow'
            exit 0
        }
        $hostArgs.ArchiveNames = $selectedNames
        $hostArgs.CdSourceIds = @('__none__')
    }
    Write-Status 'Using host-native mission metadata regeneration'
    & $hostBatch @hostArgs
    exit $LASTEXITCODE
}

Initialize-RegressionJavaEnvironment -RepoRoot $repoRoot

Write-Status "Building debug APK"
& $gradle -p $androidRoot assembleDebug
if ($LASTEXITCODE -ne 0) {
    throw "Debug APK build failed with exit code $LASTEXITCODE"
}

Write-Status "Regenerating mission metadata JSON"
Write-Status "Output: $outDir"
$selectedArchivesBySource = @{}
$selectedCdSourceIds = $null
if ($SampleFraction -lt 1.0) {
    if ($SampleSeed -eq 0) { $SampleSeed = Get-Random -Minimum 1 -Maximum ([int]::MaxValue) }
    $zipItemCount = 0
    foreach ($source in $archiveSources) {
        $zipItems = @($archiveItemsBySource[$source.Id])
        $selectedArchivesBySource[$source.Id] = @(Select-RuntimeHashRingFractionItems -Items $zipItems -Fraction $SampleFraction `
                -Seed ($SampleSeed -bxor 401) -StatePath $SampleStatePath `
                -RingName "regenerate:metadata:archives:$($source.Id)" | Select-Object -ExpandProperty Name)
        $zipItemCount += $zipItems.Count
    }
    $cdItems = @()
    if (-not $MissingOnly) {
        $cdManifest = Join-Path $zipDir 'cd_level_metadata_sources.jsonc'
        $cdItems = @(Resolve-CdLevelMetadataSources -RepoRoot $repoRoot -ManifestPath $cdManifest -OutputDir $zipDir |
                ForEach-Object { [pscustomobject]@{ Name = $_.Id } })
        $selectedCdSourceIds = @(Select-RuntimeHashRingFractionItems -Items $cdItems -Fraction $SampleFraction `
                -Seed ($SampleSeed -bxor 402) -StatePath $SampleStatePath `
                -RingName 'regenerate:metadata:cd-sources' | Select-Object -ExpandProperty Name)
    }
    $selectedZipCount = @($selectedArchivesBySource.Values | ForEach-Object { $_ }).Count
    $sampleDescription = if ($MissingOnly) {
        "missing archives {0}/{1} ({2:P1}), seed {3}" -f
        $selectedZipCount, $zipItemCount, $SampleFraction, $SampleSeed
    } else {
        "archives {0}/{1}, CD sources {2}/{3} ({4:P1}), seed {5}" -f
        $selectedZipCount, $zipItemCount, $selectedCdSourceIds.Count, $cdItems.Count,
        $SampleFraction, $SampleSeed
    }
    Write-Status "Metadata sample: $sampleDescription"
}

$sourceIndex = 0
$archiveBatchExit = 0
foreach ($source in $archiveSources) {
    $patterns = if ($SampleFraction -lt 1.0) {
        @($selectedArchivesBySource[$source.Id])
    } elseif ($MissingOnly) {
        @($archiveItemsBySource[$source.Id] | Select-Object -ExpandProperty Name)
    } else {
        @("*.zip", "*.7z", "*.rar")
    }
    $patterns = @($patterns)
    if ($patterns.Count -eq 0) {
        $reason = if ($MissingOnly) { "no missing regression JSON files" } else { "empty metadata sample" }
        Write-Status "Skipping $($source.Directory): $reason" "Yellow"
        continue
    }
    $batchArgs = @{
        MetadataOnly = $true
        Install = ($sourceIndex -eq 0)
        ZipDir = $source.Directory
        OutDir = Join-Path $outDir $source.Id
        Pattern = $patterns
        TimeoutSeconds = 900
    }
    Write-Status "Mission archive source: $($source.Directory)"
    & $batch @batchArgs
    $batchExit = $LASTEXITCODE
    if ($batchExit -ne 0) {
        Write-Status "Mission metadata regeneration failed with exit code $batchExit" "Red"
        if ($archiveBatchExit -eq 0) { $archiveBatchExit = $batchExit }
    }
    $sourceIndex++
}

if (-not $MissingOnly) {
    Write-Status "Regenerating CD mission metadata JSON"
    $hostArgs = @{ CdSourcesOnly = $true }
    if ($null -ne $selectedCdSourceIds) { $hostArgs.CdSourceIds = $selectedCdSourceIds }
    & $hostBatch @hostArgs
    $cdBatchExit = $LASTEXITCODE
    if ($cdBatchExit -ne 0) {
        Write-Status "CD mission metadata regeneration failed with exit code $cdBatchExit" "Red"
        if ($archiveBatchExit -eq 0) { $archiveBatchExit = $cdBatchExit }
    }
}

if ($archiveBatchExit -ne 0) {
    Write-Status "Mission metadata regeneration completed with failures" "Red"
    exit $archiveBatchExit
}

Write-Status "Mission metadata regeneration complete" "Green"
Write-Status "Output: $outDir" "Green"
