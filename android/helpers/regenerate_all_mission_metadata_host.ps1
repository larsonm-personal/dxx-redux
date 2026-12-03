#!/usr/bin/env pwsh

param(
    [switch]$NoRegressionCopy,
    [string]$D1Executable,
    [string]$D2Executable,
    [switch]$CdSourcesOnly,
    [switch]$BuiltInOnly,
    [switch]$NoBuild,
    [string]$ArchiveName = "",
    [string[]]$ArchiveNames,
    [string[]]$ArchivePaths,
    [string[]]$CdSourceIds,
    [switch]$IncludeBuiltInCounterstrike,
    [switch]$IncludeBuiltInFirstStrike,
    [string]$FlyoutMovieLibrary,
    # Idle watchdog permits long parallel scans while native checkpoints advance
    [ValidateRange(1, [int]::MaxValue)][int]$ArchiveTimeoutSeconds = 360,
    [ValidateRange(0, 128)][int]$MaxParallel = 0,
    [string]$OutputRoot,
    [switch]$InternalWorker,
    [string]$XlResourceDirectory
)

Set-StrictMode -Version 3.0
$ErrorActionPreference = "Stop"

$scriptDir = Split-Path -Parent $PSCommandPath
$androidRoot = Split-Path -Parent $scriptDir
$repoRoot = Split-Path -Parent $androidRoot
. (Join-Path $PSScriptRoot 'powershell_compat.ps1')
. (Join-Path $scriptDir "standard_game_data.ps1")
. (Join-Path $scriptDir "cd_level_metadata_sources.ps1")
. (Join-Path $scriptDir "normalized_json_text.ps1")
. (Join-Path $scriptDir "host_metadata_worker.ps1")
. (Join-Path $scriptDir "mission_archive_sources.ps1")
. (Join-Path $scriptDir "mission_archive_variants.ps1")
. (Join-Path $PSScriptRoot 'mission_rar_archive.ps1')
. (Join-Path $scriptDir "host_metadata_workspace.ps1")
. (Join-Path $scriptDir "headless_process_pool.ps1")
Initialize-RegressionProcessLifetime
$zipDir = Join-Path $repoRoot "game_data\mission_files"
if ($XlResourceDirectory) {
    $resources = Get-Item -LiteralPath $XlResourceDirectory -ErrorAction Stop
    if (-not $resources.PSIsContainer) { throw "Expected an XL resource directory: $XlResourceDirectory" }
    $XlResourceDirectory = $resources.FullName
}
if (-not $FlyoutMovieLibrary) {
    $candidateMovieLibrary = Join-Path $repoRoot 'game_data/d2 1.1 data tracks from cd image tool/OTHER-H.MVL'
    if (Test-Path -LiteralPath $candidateMovieLibrary -PathType Leaf) { $FlyoutMovieLibrary = $candidateMovieLibrary }
}
if ($FlyoutMovieLibrary) {
    $FlyoutMovieLibrary = (Resolve-Path -LiteralPath $FlyoutMovieLibrary -ErrorAction Stop).Path
}
$archiveSources = @()
if ($BuiltInOnly -and ($CdSourcesOnly -or (-not $IncludeBuiltInFirstStrike -and -not $IncludeBuiltInCounterstrike))) {
    throw 'BuiltInOnly requires an explicitly selected built-in mission'
}
if (-not $CdSourcesOnly -and -not $BuiltInOnly) {
    $archiveSources = @(Get-AvailableMissionArchiveSources -Sources (Get-MissionArchiveSources -RepoRoot $repoRoot))
}
$cdSourceManifest = Join-Path $zipDir "cd_level_metadata_sources.jsonc"
$stamp = Get-Date -Format "yyyyMMdd_HHmmss"
$outDir = if ($OutputRoot) {
    $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputRoot)
} else {
    Join-Path $androidRoot "temp\mission_zip_host_metadata\$stamp"
}
$metadataDir = Join-Path $outDir "metadata"
$rawDir = Join-Path $outDir "raw"
$logsDir = Join-Path $outDir "logs"
$stagesDir = Join-Path $outDir "stages"
$summaryJsonl = Join-Path $outDir "summary.jsonl"
$largeZipBytes = 524288000
$largeZipIncludePatterns = @("ewithin-versions.zip")
$hasArchiveFilter = $BuiltInOnly -or -not [string]::IsNullOrWhiteSpace($ArchiveName) -or
($null -ne $ArchiveNames -and $ArchiveNames.Count -gt 0) -or
($null -ne $ArchivePaths -and $ArchivePaths.Count -gt 0)
$missionVariantDirectoryMaskPrecedence = @()
$d1DataCandidates = @(Get-StandardGameDataCandidates -RepoRoot $repoRoot -Game d1)
$d2DataCandidates = @(Get-StandardGameDataCandidates -RepoRoot $repoRoot -Game d2)

function Write-Status {
    [Diagnostics.CodeAnalysis.SuppressMessageAttribute("PSAvoidUsingWriteHost", "", Justification = "Colored progress is intended for interactive batch runs")]
    param([string]$Message, [string]$Color = "Cyan")
    Write-Host "[$([DateTime]::Now.ToString('HH:mm:ss'))] $Message" -ForegroundColor $Color
}

function Get-7zaPath {
    $result = & "$androidRoot\get_deps\helpers\get_7zip.ps1"
    $candidate = @($result | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) } | Select-Object -Last 1)
    if ($candidate) { return $candidate[0] }
    throw "Verified 7za.exe not found. Run android/get_deps/helpers/get_7zip.ps1"
}

function Get-HostExecutable {
    param([Parameter(Mandatory = $true)][ValidateSet("d1", "d2")][string]$Game)

    $buildDir = if ($Game -eq "d1") { "buildd1" } else { "buildd2" }
    $base = "dxx-redux-$Game-metadata-worker"
    foreach ($name in @("$base.exe", $base)) {
        $candidate = Join-Path $repoRoot "$buildDir\main\$name"
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }
    return ""
}

function Get-PowerShellPath {
    $current = (Get-Process -Id $PID).Path
    if ($current -and (Test-Path -LiteralPath $current -PathType Leaf)) {
        return $current
    }

    $name = if ($PSVersionTable.PSEdition -eq "Core") { "pwsh" } else { "powershell" }
    $command = Get-Command $name -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($command) {
        return $command.Source
    }

    throw "$name not found for host build"
}

function Initialize-HostExecutable {
    if ($D1Executable -or $D2Executable) {
        if (-not $D1Executable -or -not $D2Executable -or
            -not (Test-Path -LiteralPath $D1Executable -PathType Leaf) -or
            -not (Test-Path -LiteralPath $D2Executable -PathType Leaf)) {
            throw 'Both explicit metadata workers must exist'
        }
        return @{ d1 = $D1Executable; d2 = $D2Executable }
    }
    if (-not $NoBuild) {
        Write-Status "Incrementally building Windows metadata executables"
        if ($env:OS -eq "Windows_NT") {
            $powershell = Get-PowerShellPath
            & $powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $repoRoot "run-windows-build.ps1") -Target both 2>&1 |
                ForEach-Object { Write-Host ([string]$_) }
        } else {
            $bash = Get-Command bash -ErrorAction SilentlyContinue | Select-Object -First 1
            if (-not $bash) { throw "bash not found for host build" }
            & $bash.Source (Join-Path $repoRoot "run-linux-build.sh") --target both 2>&1 |
                ForEach-Object { Write-Host ([string]$_) }
        }
        if ($LASTEXITCODE -ne 0) { throw "Host build failed with exit code $LASTEXITCODE" }
    }

    $d1 = Get-HostExecutable -Game d1
    $d2 = Get-HostExecutable -Game d2
    if ($d1 -and $d2) {
        return @{ d1 = $d1; d2 = $d2 }
    }

    Write-Status "Building missing host metadata executables"
    if ($env:OS -eq "Windows_NT") {
        $powershell = Get-PowerShellPath
        & $powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -File (Join-Path $repoRoot "run-windows-build.ps1") -Target both 2>&1 |
            ForEach-Object { Write-Host ([string]$_) }
    } else {
        $bash = Get-Command bash -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $bash) {
            throw "bash not found for host build"
        }
        & $bash.Source (Join-Path $repoRoot "run-linux-build.sh") --target both 2>&1 |
            ForEach-Object { Write-Host ([string]$_) }
    }
    if ($LASTEXITCODE -ne 0) {
        throw "Host build failed with exit code $LASTEXITCODE"
    }

    $d1 = Get-HostExecutable -Game d1
    $d2 = Get-HostExecutable -Game d2
    if (-not $d1 -or -not $d2) {
        throw "Host metadata executables were not found after build"
    }
    return @{ d1 = $d1; d2 = $d2 }
}


function Get-SafeLabel {
    param([Parameter(Mandatory = $true)][string]$Name)

    $stem = [IO.Path]::GetFileNameWithoutExtension($Name).ToLowerInvariant()
    $safe = ([regex]::Replace($stem, '[^a-z0-9._-]+', '_')).Trim('_')
    if (-not $safe) { return "mission_zip" }
    return $safe
}

function Test-LargeMissionZipIncluded {
    param([Parameter(Mandatory = $true)][string]$Name)

    foreach ($pattern in $largeZipIncludePatterns) {
        if ($Name -like $pattern) {
            return $true
        }
    }
    return $false
}

. (Join-Path $PSScriptRoot 'atomic_text_file.ps1')

function Add-Utf8NoBomText {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][AllowEmptyString()][string]$Text
    )

    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    [System.IO.File]::AppendAllText($Path, $Text, [System.Text.UTF8Encoding]::new($false))
}

function Write-HostMetadataText {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$Text
    )

    # Preserve existing bytes and timestamps when the canonical producer is unchanged
    if ([IO.File]::Exists($Path) -and [IO.File]::ReadAllText($Path) -ceq $Text) { return }
    Write-Utf8NoBomTextAtomically -Path $Path -Text $Text
}

function Write-JsonValue {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)]$Value,
        [switch]$MissionMetadata
    )

    $json = ConvertTo-Json -InputObject $Value -Depth 100
    Write-HostMetadataText -Path $Path -Text (ConvertTo-NormalizedJsonText -Text $json -MissionMetadata:$MissionMetadata)
}

function Write-FailureJson {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [Parameter(Mandatory = $true)][string]$Reason
    )

    $short = ($Reason -replace '[\r\n\t]+', ' ') -replace '\s{2,}', ' '
    $short = $short.Trim()
    if ($short.Length -gt 240) {
        $short = $short.Substring(0, 237).TrimEnd() + "..."
    }
    Write-JsonValue -Path $Path -Value ([ordered]@{ failure_text = $short })
}

function Get-Prop {
    param($Object, [string]$Name, $Default = $null)

    if ($null -eq $Object) { return $Default }
    $prop = $Object.PSObject.Properties[$Name]
    if ($prop) { return $prop.Value }
    return $Default
}

function Get-CheckedInMissionJson {
    param(
        [Parameter(Mandatory = $true)][string]$RawPath,
        [int]$TargetIndex,
        [string]$SourceName = '',
        [string]$MissionFilename = '',
        [string]$MissionPath = ''
    )
    return Invoke-MetadataKotlinWorker -Worker $script:metadataKotlinWorker -Request ([ordered]@{
            op = 'project'; raw_path = $RawPath; target_index = $TargetIndex
            source_name = $SourceName; mission_filename = $MissionFilename; mission_path = $MissionPath
        })
}

function Copy-StageAlias {
    param(
        [Parameter(Mandatory = $true)][string]$Source,
        [Parameter(Mandatory = $true)][string]$Target
    )

    $sourcePath = (Resolve-Path -LiteralPath $Source).Path
    $targetPath = [IO.Path]::GetFullPath($Target)
    if ($sourcePath -ceq $targetPath) { return }
    # PowerShell equality ignores case even on Linux. An absent case-only alias
    # must be created; existing aliases must still reflect the source bytes.
    if ($sourcePath -eq $targetPath -and (Test-Path -LiteralPath $targetPath -PathType Leaf) -and
        (Get-FileHash -LiteralPath $sourcePath).Hash -eq (Get-FileHash -LiteralPath $targetPath).Hash) {
        return
    }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Target) | Out-Null
    Copy-Item -LiteralPath $Source -Destination $Target -Force
}

function Test-FileUnderDirectory {
    param(
        [Parameter(Mandatory = $true)][string]$FilePath,
        [Parameter(Mandatory = $true)][string]$DirectoryPath
    )

    $directoryPrefix = [IO.Path]::GetFullPath($DirectoryPath).TrimEnd([char[]]@('\', '/')) + [IO.Path]::DirectorySeparatorChar
    return [IO.Path]::GetFullPath($FilePath).StartsWith($directoryPrefix, [StringComparison]::OrdinalIgnoreCase)
}

function Test-PairedMissionHog {
    param([Parameter(Mandatory = $true)][System.IO.FileInfo]$Descriptor)

    return $null -ne (Get-ChildItem -LiteralPath $Descriptor.DirectoryName -File | Where-Object {
            $_.BaseName.Equals($Descriptor.BaseName, [StringComparison]::OrdinalIgnoreCase) -and
            $_.Extension.Equals(".hog", [StringComparison]::OrdinalIgnoreCase)
        } | Select-Object -First 1)
}

function Get-MissionVariantMaskSelection {
    param([Parameter(Mandatory = $true)][string]$RawDirPath)

    $descriptors = @(Get-ChildItem -LiteralPath $RawDirPath -Recurse -File | Where-Object {
            $_.Extension.ToLowerInvariant() -in @(".msn", ".mn2")
        })
    $selections = @()
    foreach ($group in @($descriptors | Group-Object {
                "$($_.Directory.Parent.FullName.ToLowerInvariant())|$($_.BaseName.ToLowerInvariant())"
            })) {
        $members = @($group.Group)
        if ($members.Count -lt 2) { continue }
        $labels = @($members | ForEach-Object { $_.Directory.Name.ToUpperInvariant() })
        if (@($labels | Select-Object -Unique).Count -ne $labels.Count) { continue }
        if (@($labels | Where-Object { $_ -notin $missionVariantDirectoryMaskPrecedence }).Count -gt 0) { continue }
        if (@($members | Where-Object { -not (Test-PairedMissionHog -Descriptor $_) }).Count -gt 0) { continue }
        if (@($members | ForEach-Object { (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash } | Select-Object -Unique).Count -ne 1) {
            continue
        }

        $selectedLabel = $missionVariantDirectoryMaskPrecedence | Where-Object { $_ -in $labels } | Select-Object -First 1
        $selected = $members | Where-Object { $_.Directory.Name.Equals($selectedLabel, [StringComparison]::OrdinalIgnoreCase) } | Select-Object -First 1
        $maskedDirectories = @($members | Where-Object { $_.FullName -ne $selected.FullName } | ForEach-Object { $_.Directory.FullName })
        $testDirectory = Join-Path $selected.Directory.Parent.FullName "TEST"
        if (Test-Path -LiteralPath $testDirectory -PathType Container) {
            $pairedTestDescriptors = @(Get-ChildItem -LiteralPath $testDirectory -File | Where-Object {
                    $_.Extension.ToLowerInvariant() -in @(".msn", ".mn2")
                } | Where-Object { Test-PairedMissionHog -Descriptor $_ })
            if ($pairedTestDescriptors.Count -gt 0) {
                $maskedDirectories += $testDirectory
            }
        }
        $selections += [pscustomobject]@{
            SelectedDirectory = $selected.Directory.FullName
            MaskedDirectories = @($maskedDirectories)
        }
    }
    if ($selections.Count -ne 1) { return $null }
    return $selections[0]
}

function Get-RawMissionDescriptorPath {
    param(
        [Parameter(Mandatory = $true)][string]$RawDirPath,
        [Parameter(Mandatory = $true)][System.IO.FileInfo]$StagedDescriptor,
        [AllowNull()]$VariantSelection
    )

    $candidates = @(Get-ChildItem -LiteralPath $RawDirPath -Recurse -File | Where-Object {
            $_.Name.Equals($StagedDescriptor.Name, [StringComparison]::OrdinalIgnoreCase)
        })
    if ($VariantSelection) {
        $candidates = @($candidates | Where-Object {
                $candidate = $_
                @($VariantSelection.MaskedDirectories | Where-Object {
                        Test-FileUnderDirectory -FilePath $candidate.FullName -DirectoryPath $_
                    }).Count -eq 0
            })
    }
    if ($candidates.Count -ne 1) { return "" }
    $rootPrefix = [IO.Path]::GetFullPath($RawDirPath).TrimEnd([char[]]@('\', '/')) + [IO.Path]::DirectorySeparatorChar
    $fullPath = [IO.Path]::GetFullPath($candidates[0].FullName)
    if (-not $fullPath.StartsWith($rootPrefix, [StringComparison]::OrdinalIgnoreCase)) { return "" }
    return $fullPath.Substring($rootPrefix.Length).Replace('\', '/')
}

function Copy-RawMissionFileSet {
    param(
        [Parameter(Mandatory = $true)][string]$RawDirPath,
        [Parameter(Mandatory = $true)][string]$StageDir,
        [AllowNull()]$VariantSelection,
        [hashtable]$ProvenanceDates = @{}
    )

    $stageFull = [IO.Path]::GetFullPath($StageDir)
    $stagesFull = [IO.Path]::GetFullPath($stagesDir)
    if (-not $stageFull.StartsWith($stagesFull, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Stage directory is outside host metadata temp root: $StageDir"
    }
    if (Test-Path -LiteralPath $StageDir) {
        Remove-Item -LiteralPath $StageDir -Recurse -Force
    }
    New-Item -ItemType Directory -Force -Path $StageDir | Out-Null
    if ($null -eq $VariantSelection) {
        $VariantSelection = Get-MissionVariantMaskSelection -RawDirPath $RawDirPath
    }
    $used = @{}
    $descriptors = [Collections.Generic.List[IO.FileInfo]]::new()
    $selectedDates = @()
    foreach ($file in Get-ChildItem -LiteralPath $RawDirPath -Recurse -File) {
        if ($VariantSelection -and @($VariantSelection.MaskedDirectories | Where-Object {
                    Test-FileUnderDirectory -FilePath $file.FullName -DirectoryPath $_
                }).Count -gt 0) {
            continue
        }
        $leaf = $file.Name
        if (-not $leaf -or $leaf -eq "." -or $leaf -eq "..") {
            continue
        }
        $relative = [IO.Path]::GetRelativePath($RawDirPath, $file.FullName).Replace('\', '/')
        if ($relative -match '^mods/[^/]+/.+') {
            # Native XL lookup resolves these resources beneath the selected mission's mod directory.
            $target = Join-Path $StageDir $relative
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
            Copy-Item -LiteralPath $file.FullName -Destination $target -Force
            if ($ProvenanceDates.ContainsKey($relative)) { $selectedDates += $ProvenanceDates[$relative] }
            continue
        }
        $key = $leaf.ToLowerInvariant()
        if ($used.ContainsKey($key)) {
            continue
        }
        $used[$key] = $true
        if ($ProvenanceDates.ContainsKey($relative)) { $selectedDates += $ProvenanceDates[$relative] }
        $target = Join-Path $StageDir $leaf
        Copy-Item -LiteralPath $file.FullName -Destination $target -Force
        $ext = [IO.Path]::GetExtension($leaf).ToLowerInvariant()
        if ($ext -in @(".msn", ".mn2")) { $descriptors.Add((Get-Item -LiteralPath $target)) }
        if ($ext -in @(".msn", ".mn2", ".hog", ".rdl", ".rl2", ".sdl", ".sl2")) {
            $lower = $leaf.ToLowerInvariant()
            Copy-StageAlias -Source $target -Target (Join-Path $StageDir $lower)
            Copy-StageAlias -Source $target -Target (Join-Path (Join-Path $StageDir "missions") $leaf)
            Copy-StageAlias -Source $target -Target (Join-Path (Join-Path $StageDir "missions") $lower)
        }
    }
    $engineSongList = Get-ChildItem -LiteralPath $StageDir -File | Where-Object {
        $_.Name.ToLowerInvariant() -in @("descent.sng", "dxx-r.sng")
    }
    $legacySongLists = @(Get-ChildItem -LiteralPath $StageDir -File -Filter "*.sng" | Where-Object {
            $_.Name.ToLowerInvariant() -notin @("descent.sng", "dxx-r.sng")
        })
    if (-not $engineSongList -and $legacySongLists.Count -eq 1) {
        Copy-StageAlias -Source $legacySongLists[0].FullName -Target (Join-Path $StageDir "descent.sng")
    }
    Write-JsonValue -Path (Join-Path $StageDir '.provenance-dates.json') -Value ([object[]]@($selectedDates | Sort-Object { $_.file }))
    return @($descriptors.ToArray() | Sort-Object Name)
}

function Copy-CdMissionFileSet {
    param(
        [Parameter(Mandatory = $true)]$Source,
        [Parameter(Mandatory = $true)][string]$StageDir
    )

    $stageFull = [IO.Path]::GetFullPath($StageDir)
    $stagesFull = [IO.Path]::GetFullPath($stagesDir)
    if (-not $stageFull.StartsWith($stagesFull, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Stage directory is outside host metadata temp root: $StageDir"
    }
    if (Test-Path -LiteralPath $StageDir) {
        Remove-Item -LiteralPath $StageDir -Recurse -Force
    }
    New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

    $sourceFiles = if ($Source.Discover) {
        @(
            Get-ChildItem -LiteralPath $Source.SourceDir -Recurse -File |
                Where-Object { $_.Extension.ToLowerInvariant() -in @(".msn", ".mn2", ".hog", ".rdl", ".rl2") } |
                Sort-Object FullName
        )
    } else {
        @($Source.Files)
    }
    $used = @{}
    $descriptors = [Collections.Generic.List[IO.FileInfo]]::new()
    foreach ($file in $sourceFiles) {
        $key = $file.Name.ToLowerInvariant()
        if ($used.ContainsKey($key)) {
            continue
        }
        $used[$key] = $true
        $target = Join-Path $StageDir $file.Name
        if ($file.Extension.ToLowerInvariant() -in @(".msn", ".mn2")) {
            $descriptorText = [IO.File]::ReadAllText($file.FullName).Replace(([char]0x1a).ToString(), "")
            [IO.File]::WriteAllText($target, $descriptorText, [Text.UTF8Encoding]::new($false))
            $descriptors.Add((Get-Item -LiteralPath $target))
        } else {
            Copy-Item -LiteralPath $file.FullName -Destination $target -Force
        }
        $lower = $file.Name.ToLowerInvariant()
        $upper = $file.Name.ToUpperInvariant()
        Copy-StageAlias -Source $target -Target (Join-Path $StageDir $lower)
        Copy-StageAlias -Source $target -Target (Join-Path $StageDir $upper)
        Copy-StageAlias -Source $target -Target (Join-Path (Join-Path $StageDir "missions") $file.Name)
        Copy-StageAlias -Source $target -Target (Join-Path (Join-Path $StageDir "missions") $lower)
        Copy-StageAlias -Source $target -Target (Join-Path (Join-Path $StageDir "missions") $upper)
    }
    return @($descriptors.ToArray() | Sort-Object Name)
}

function Expand-MissionArchive {
    param(
        [Parameter(Mandatory = $true)][System.IO.FileInfo]$Archive,
        [Parameter(Mandatory = $true)][string]$RawArchiveDir
    )

    if (Test-Path -LiteralPath $RawArchiveDir) {
        Remove-Item -LiteralPath $RawArchiveDir -Recurse -Force
    }
    New-Item -ItemType Directory -Force -Path $RawArchiveDir | Out-Null
    if ($Archive.Extension -eq '.rar') {
        Invoke-MissionRarArchive -ArchivePath $Archive.FullName -Destination $RawArchiveDir
        return
    }
    if ($Archive.Extension.Equals(".7z", [StringComparison]::OrdinalIgnoreCase)) {
        $sevenZip = Get-7zaPath
        $output = & $sevenZip x -y "-o$RawArchiveDir" -- $Archive.FullName 2>&1
        if ($LASTEXITCODE -ne 0) {
            throw "7z extract failed for $($Archive.Name): $($output -join ' ')"
        }
        return
    }
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    Expand-MissionZipContent -ArchivePath $Archive.FullName -Destination $RawArchiveDir
}

function Get-MissionDescriptorInfo {
    param([Parameter(Mandatory = $true)][System.IO.FileInfo]$Descriptor)
    $parsed = Invoke-MetadataKotlinWorker -Worker $script:metadataKotlinWorker -Request ([ordered]@{ op = 'descriptor'; path = $Descriptor.FullName })
    if (-not [bool]$parsed.valid) { throw "Invalid mission descriptor $($Descriptor.Name): $($parsed.problem)" }
    return [pscustomobject]@{
        DisplayName = [string]$parsed.display_name
        Filename = [string]$parsed.filename
        Type = [string]$parsed.type
        ModeFlags = @($parsed.mode_flags)
        NormalLevelFiles = @($parsed.normal_level_files)
        SecretLevelFiles = @($parsed.secret_level_files)
    }
}

function New-MetadataKotlinWorker {
    param([Parameter(Mandatory = $true)][string]$CliPath)
    $executable = $CliPath
    $workerArguments = @('--server')
    if (Test-RegressionWindowsHost) {
        $executable = $env:ComSpec
        $workerArguments = @('/d', '/c', $CliPath, '--server')
    }
    return New-MetadataWorker -Executable $executable -Arguments $workerArguments
}

function Invoke-MetadataKotlinWorker {
    param([Parameter(Mandatory = $true)]$Worker, [Parameter(Mandatory = $true)][System.Collections.IDictionary]$Request)
    $process = $Worker.Process
    if ($process.HasExited) { throw "Kotlin metadata worker exited with code $($process.ExitCode)" }
    $process.StandardInput.WriteLine(($Request | ConvertTo-Json -Compress))
    $process.StandardInput.Flush()
    while ($true) {
        $line = $process.StandardOutput.ReadLine()
        if ($null -eq $line) { throw 'Kotlin metadata worker closed its output unexpectedly' }
        if ($line.StartsWith("DXXKOTLIN`t", [StringComparison]::Ordinal)) {
            return $line.Substring(10) | ConvertFrom-Json
        }
    }
}

function Invoke-HeadlessScan {
    param(
        [Parameter(Mandatory = $true)][System.IO.FileInfo]$Descriptor,
        [Parameter(Mandatory = $true)][string]$StageDir,
        [Parameter(Mandatory = $true)][hashtable]$Executables,
        [Parameter(Mandatory = $true)][hashtable]$DataDirs,
        [Parameter(Mandatory = $true)][string]$RawOutputPath,
        [Parameter(Mandatory = $true)][string]$LogPath,
        [int]$TimeoutSeconds = 120,
        [switch]$DescriptorHogOnly
    )

    $game = if ($Descriptor.Extension.Equals(".msn", [StringComparison]::OrdinalIgnoreCase)) { "d1" } else { "d2" }
    $mission = [IO.Path]::GetFileNameWithoutExtension($Descriptor.Name)
    $descriptorInfo = Get-MissionDescriptorInfo -Descriptor $Descriptor
    $dataDir = $DataDirs[$game]
    # Mission collections contain unrelated and sometimes malformed HOGs
    # Let the engine resolve the descriptor's HOG and any declared override
    $seenHogs = @{}
    $missionHogs = if ($DescriptorHogOnly) { @() } else {
        @(Get-ChildItem -LiteralPath $StageDir -File -Filter '*.hog' | Where-Object {
                $key = $_.Name.ToLowerInvariant()
                if ($seenHogs.ContainsKey($key)) { return $false }
                $seenHogs[$key] = $true
                return $true
            } | ForEach-Object { $_.FullName })
    }
    $request = [ordered]@{
        schema = 'dxx-level-metadata-request-v1'; request_id = [guid]::NewGuid().ToString('N')
        game = $game; source_name = $descriptorInfo.DisplayName; source_type = 'mission_files'
        data_dir = $dataDir; extra_data_dir = $StageDir; mission_name = $mission
        mission_display_name = $descriptorInfo.DisplayName; mission_filename = $descriptorInfo.Filename
        mission_type = $descriptorInfo.Type; mission_mode_flags = @($descriptorInfo.ModeFlags)
        level_file = ''; level_num = 0; hog_path = ''; hog_paths = @($missionHogs)
        normal_level_files = @($descriptorInfo.NormalLevelFiles); secret_level_files = @($descriptorInfo.SecretLevelFiles)
    }
    if ($game -eq 'd2' -and $XlResourceDirectory) { $request.xl_resource_directory = $XlResourceDirectory }
    $dateManifest = Join-Path $StageDir '.provenance-dates.json'
    if (Test-Path -LiteralPath $dateManifest) { $request.provenance_file_dates = @([IO.File]::ReadAllText($dateManifest) | ConvertFrom-Json) }
    return Invoke-MetadataWorker -Worker $Executables[$game] -Request $request -RawOutputPath $RawOutputPath -LogPath $LogPath -TimeoutSeconds $TimeoutSeconds
}

function Invoke-BuiltinHeadlessScan {
    param(
        [Parameter(Mandatory = $true)][ValidateSet("d1", "d2")][string]$Game,
        [Parameter(Mandatory = $true)][hashtable]$Executables,
        [Parameter(Mandatory = $true)][hashtable]$DataDirs,
        [Parameter(Mandatory = $true)][string]$RawOutputPath,
        [Parameter(Mandatory = $true)][string]$LogPath
    )

    $request = [ordered]@{
        schema = 'dxx-level-metadata-request-v1'; request_id = [guid]::NewGuid().ToString('N')
        game = $Game; source_name = $(if ($Game -eq 'd1') { 'Descent' } else { 'Descent 2' })
        source_type = 'base_game'; data_dir = $DataDirs[$Game]; extra_data_dir = ''
        mission_name = ''; mission_display_name = ''; mission_filename = ''
        mission_type = 'normal'; mission_mode_flags = @(); level_file = ''; level_num = 0
        hog_path = ''; hog_paths = @(); normal_level_files = @(); secret_level_files = @()
    }
    if ($Game -eq 'd2' -and $FlyoutMovieLibrary) { $request.flyout_movie_library = $FlyoutMovieLibrary }
    if ($Game -eq 'd2' -and $XlResourceDirectory) { $request.xl_resource_directory = $XlResourceDirectory }
    return Invoke-MetadataWorker -Worker $Executables[$Game] -Request $request -RawOutputPath $RawOutputPath -LogPath $LogPath
}

function Write-SummaryRecord {
    param([Parameter(Mandatory = $true)][System.Collections.IDictionary]$Record)

    Add-Utf8NoBomText -Path $summaryJsonl -Text (($Record | ConvertTo-Json -Depth 30 -Compress) + "`n")
}

& (Join-Path $scriptDir "retain-recent-artifacts.ps1") -Artifacts $outDir
New-Item -ItemType Directory -Force -Path $metadataDir, $rawDir, $logsDir, $stagesDir | Out-Null
if (-not (Test-Path -LiteralPath $zipDir -PathType Container)) {
    throw "Mission metadata source directory not found: $zipDir"
}

$metadataKotlinCli = Initialize-MetadataKotlinCli
$script:missionArchiveVariantCli = $metadataKotlinCli
$missionVariantDirectoryMaskPrecedence = @(& $metadataKotlinCli --directory-precedence)
if ($LASTEXITCODE -ne 0 -or $missionVariantDirectoryMaskPrecedence.Count -eq 0) {
    throw 'Mission variant precedence could not be loaded from the shared Kotlin policy'
}
$script:metadataKotlinWorker = $null
$executables = @{ d1 = $null; d2 = $null }
try {
    $script:metadataKotlinWorker = New-MetadataKotlinWorker -CliPath $metadataKotlinCli
    $workerExecutables = Initialize-HostExecutable
    $executables.d1 = New-MetadataWorker -Executable $workerExecutables.d1
    $executables.d2 = New-MetadataWorker -Executable $workerExecutables.d2
    $standardDeps = @(Get-StandardGameDataDeps)
    $d1Dependencies = @($standardDeps | Where-Object { $_.file -in @("descent.hog", "descent.pig") })
    $d2Dependencies = @($standardDeps | Where-Object { $_.file -in @("descent2.hog", "descent2.ham", "groupa.pig") })
    $dataSelections = @{
        d1 = Resolve-StandardGameDataDirectory -Candidates $d1DataCandidates -Dependencies $d1Dependencies -Label "D1"
        d2 = Resolve-StandardGameDataDirectory -Candidates $d2DataCandidates -Dependencies $d2Dependencies -Label "D2"
    }
    $dataDirs = @{
        d1 = $dataSelections.d1.Path
        d2 = $dataSelections.d2.Path
    }

    Write-Status "Host mission metadata output: $outDir"
    if ($XlResourceDirectory) { Write-Status "Selected XL resources: $XlResourceDirectory" }
    Write-Status "D1 data: $($dataDirs.d1)"
    Write-Status "D1 hashes: $(($dataSelections.d1.Hashes.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ', ')"
    Write-Status "D2 data: $($dataDirs.d2)"
    Write-Status "D2 hashes: $(($dataSelections.d2.Hashes.GetEnumerator() | ForEach-Object { "$($_.Key)=$($_.Value)" }) -join ', ')"
    if ($FlyoutMovieLibrary) {
        Write-Status "Fly-out movies: $FlyoutMovieLibrary (SHA256 $((Get-FileHash -LiteralPath $FlyoutMovieLibrary -Algorithm SHA256).Hash.ToLowerInvariant()))"
    }

    $results = @()
    $batchStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    $seenCdDescriptorHashes = @{}

    $allCdSources =
    if ($hasArchiveFilter -and (-not $CdSourceIds -or $CdSourceIds -contains '__none__')) {
        @()
    } else {
        @(Resolve-CdLevelMetadataSources -RepoRoot $repoRoot -ManifestPath $cdSourceManifest -OutputDir $zipDir)
    }
    $selectedCdSourceIds = if ($CdSourceIds) {
        [Collections.Generic.HashSet[string]]::new([string[]]$CdSourceIds, [StringComparer]::OrdinalIgnoreCase)
    } else { $null }
    foreach ($source in $allCdSources) {
        if ($selectedCdSourceIds -and -not $selectedCdSourceIds.Contains([string]$source.Id)) {
            Add-CdLevelMetadataSourceDescriptorHashes -Source $source -SeenHashes $seenCdDescriptorHashes
            continue
        }
        $runStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
        $label = "cd_$($source.Id)"
        $metadataPath = Join-Path $metadataDir ([IO.Path]::GetFileName($source.OutputPath))
        $stageDir = Join-Path $stagesDir $label
        $record = [ordered]@{
            source = $source.SourceDir
            name = $source.Id
            status = "pending"
            metadata_json = $metadataPath
            regression_json = $source.OutputPath
        }
        Write-Status "Host CD metadata: $($source.Id)"
        try {
            $stagedDescriptors = @(Copy-CdMissionFileSet -Source $source -StageDir $stageDir)
            $descriptors = if ($source.Discover) {
                $stagedDescriptors
            } else {
                @(Get-Item -LiteralPath (Join-Path $stageDir $source.Descriptor.Name))
            }
            $missions = @()
            $descriptorFailures = @()
            foreach ($descriptor in $descriptors) {
                $descriptorHash = Get-CdLevelMetadataDescriptorHash -Descriptor $descriptor
                if ($seenCdDescriptorHashes.ContainsKey($descriptorHash)) {
                    continue
                }
                $seenCdDescriptorHashes[$descriptorHash] = $true
                if ($descriptor.Name.ToLowerInvariant() -in $source.ExcludeDescriptors) {
                    Write-Status "  EXCLUDED $($descriptor.Name)" "DarkGray"
                    continue
                }
                $descriptorInfo = Get-MissionDescriptorInfo -Descriptor $descriptor
                if ($descriptorInfo.Type -eq "anarchy") {
                    continue
                }
                $rawOutputPath = Join-Path $rawDir "$label.$($descriptor.BaseName).metadata.json"
                $logPath = Join-Path $logsDir "$label.$($descriptor.BaseName).log"
                try {
                    $raw = Invoke-HeadlessScan -Descriptor $descriptor -StageDir $stageDir -Executables $executables -DataDirs $dataDirs -RawOutputPath $rawOutputPath -LogPath $logPath -TimeoutSeconds 30 -DescriptorHogOnly
                    if ($raw.status -eq 'failed') {
                        throw "Metadata analysis failed: $(@($raw.problems) -join '; ')"
                    }
                } catch {
                    $reason = $_.Exception.Message
                    $descriptorFailures += [pscustomobject]@{ Name = $descriptor.Name; Reason = $reason }
                    Write-Status "  UNANALYZABLE $($descriptor.Name): $reason" "Yellow"
                    continue
                }
                $missions += Get-CheckedInMissionJson -RawPath $rawOutputPath -TargetIndex $missions.Count -SourceName $descriptorInfo.DisplayName -MissionFilename $descriptorInfo.Filename
            }
            if ($missions.Count -eq 0) {
                throw "CD metadata source has no new non-anarchy mission descriptors"
            }
            Remove-HostMetadataPayloads -RunRoot $outDir -Paths @($stageDir)
            Write-JsonValue -Path $metadataPath -Value ([object[]]$missions) -MissionMetadata
            if ($descriptorFailures.Count -gt 0) {
                $failureNames = @($descriptorFailures | ForEach-Object { $_.Name }) -join ", "
                throw "$($descriptorFailures.Count) CD mission descriptors were unanalyzable: $failureNames"
            }
            if (-not $NoRegressionCopy) {
                Write-HostMetadataText -Path $source.OutputPath -Text ([System.IO.File]::ReadAllText($metadataPath))
            }
            $record["status"] = "passed"
            $record["mission_count"] = $missions.Count
            $record["level_count"] = @($missions | ForEach-Object { $_.level_count } | Measure-Object -Sum).Sum
        } catch {
            $record["status"] = "failed"
            $record["reason"] = $_.Exception.Message
        } finally {
            Remove-HostMetadataPayloads -RunRoot $outDir -Paths @($stageDir)
            if ($record["status"] -eq "failed") {
                Write-FailureJson -Path $metadataPath -Reason $record["reason"]
            }
            $runStopwatch.Stop()
            $record["elapsed_ms"] = $runStopwatch.ElapsedMilliseconds
            $results += [pscustomobject]$record
            Write-SummaryRecord -Record $record
            $color = if ($record["status"] -eq "passed") { "Green" } else { "Red" }
            Write-Status "$($record["status"].ToUpperInvariant()): $($source.Id) in $([Math]::Round($runStopwatch.Elapsed.TotalSeconds, 1))s" $color
            if ($record.Contains("reason") -and $record["reason"]) {
                Write-Status "  reason: $($record["reason"])" $color
            }
        }
    }

    if (-not $CdSourcesOnly) {
        if (-not $hasArchiveFilter -or $IncludeBuiltInFirstStrike) {
            $firstStrikeRawPath = Join-Path $rawDir "FirstStrike.metadata.json"
            $firstStrikeLogPath = Join-Path $logsDir "FirstStrike.log"
            $firstStrikeMetadataPath = Join-Path $metadataDir "FirstStrike.json"
            $firstStrikeRegressionPath = Join-Path $zipDir "FirstStrike.json"
            Write-Status "Host metadata: built-in First Strike"
            $firstStrikeRaw = Invoke-BuiltinHeadlessScan -Game d1 -Executables $executables -DataDirs $dataDirs -RawOutputPath $firstStrikeRawPath -LogPath $firstStrikeLogPath
            $firstStrike = Get-CheckedInMissionJson -RawPath $firstStrikeRawPath -TargetIndex 0 -SourceName "descent.hog" -MissionFilename "descent"
            Write-JsonValue -Path $firstStrikeMetadataPath -Value $firstStrike -MissionMetadata
            if (-not $NoRegressionCopy) {
                Write-HostMetadataText -Path $firstStrikeRegressionPath -Text ([System.IO.File]::ReadAllText($firstStrikeMetadataPath))
            }
            $record = [ordered]@{ name = 'FirstStrike'; source = 'builtin'; status = 'passed'; metadata_json = $firstStrikeMetadataPath; regression_json = $firstStrikeRegressionPath }
            $results += [pscustomobject]$record
            Write-SummaryRecord -Record $record
            Write-Status "PASSED: built-in First Strike" "Green"
        }
        if (-not $hasArchiveFilter -or $IncludeBuiltInCounterstrike) {
            $counterstrikeRawPath = Join-Path $rawDir "Counterstrike.metadata.json"
            $counterstrikeLogPath = Join-Path $logsDir "Counterstrike.log"
            $counterstrikeMetadataPath = Join-Path $metadataDir "Counterstrike.json"
            $counterstrikeRegressionPath = Join-Path $zipDir "Counterstrike.json"
            Write-Status "Host metadata: built-in Counterstrike"
            $counterstrikeRaw = Invoke-BuiltinHeadlessScan -Game d2 -Executables $executables -DataDirs $dataDirs -RawOutputPath $counterstrikeRawPath -LogPath $counterstrikeLogPath
            $counterstrike = Get-CheckedInMissionJson -RawPath $counterstrikeRawPath -TargetIndex 0 -SourceName "descent2.hog" -MissionFilename "d2"
            Write-JsonValue -Path $counterstrikeMetadataPath -Value $counterstrike -MissionMetadata
            if (-not $NoRegressionCopy) {
                Write-HostMetadataText -Path $counterstrikeRegressionPath -Text ([System.IO.File]::ReadAllText($counterstrikeMetadataPath))
            }
            $record = [ordered]@{ name = 'Counterstrike'; source = 'builtin'; status = 'passed'; metadata_json = $counterstrikeMetadataPath; regression_json = $counterstrikeRegressionPath }
            $results += [pscustomobject]$record
            Write-SummaryRecord -Record $record
            Write-Status "PASSED: built-in Counterstrike" "Green"
        }

        if (-not $BuiltInOnly) {
            $archives = @(
                foreach ($source in $archiveSources) {
                    Get-ChildItem -LiteralPath $source.Directory -File |
                        Where-Object { $_.Extension.ToLowerInvariant() -in @(".zip", ".7z", ".rar") } |
                        ForEach-Object { [pscustomobject]@{ Archive = $_; Source = $source } }
                    }
                ) | Sort-Object @{ Expression = { $_.Source.Id } }, @{ Expression = { $_.Archive.Name } }
                $archives = @($archives)
                $requestedArchiveNames = @(if ($ArchiveNames) { $ArchiveNames } elseif ($ArchiveName) { $ArchiveName })
                if ($requestedArchiveNames.Count -gt 0) {
                    $requestedArchiveSet = [Collections.Generic.HashSet[string]]::new([string[]]$requestedArchiveNames, [StringComparer]::OrdinalIgnoreCase)
                    $archives = @(
                        $archives | Where-Object {
                            $requestedArchiveSet.Contains($_.Archive.Name)
                        }
                    )
                }
                if ($null -ne $ArchivePaths -and $ArchivePaths.Count -gt 0) {
                    $requestedArchivePaths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
                    foreach ($path in $ArchivePaths) {
                        $requestedArchivePaths.Add([IO.Path]::GetFullPath($path)) | Out-Null
                    }
                    $archives = @($archives | Where-Object { $requestedArchivePaths.Contains($_.Archive.FullName) })
                }
                if ($archives.Count -eq 0) {
                    throw $(if ($requestedArchiveNames.Count -gt 0) { "Requested mission archives not found: $($requestedArchiveNames -join ', ')" } else { "No mission archives found in $zipDir" })
                }

                $archiveWorkerCount = Get-HeadlessProcessWorkerCount -Requested $MaxParallel `
                    -ItemCount $archives.Count -AutomaticLimit 8
                if (-not $InternalWorker -and $archiveWorkerCount -gt 1) {
                    Write-Status "Host metadata workers: $archiveWorkerCount for $($archives.Count) archives on $([Environment]::ProcessorCount) logical processors"
                    $powershell = Get-PowerShellPath
                    $workerTasks = [Collections.Generic.List[object]]::new()
                    $workerIndex = 0
                    # Start larger archives first so collection scans overlap the smaller jobs
                    foreach ($archiveRecord in ($archives | Sort-Object { $_.Archive.Length } -Descending)) {
                        $workerIndex++
                        $workerRoot = Join-Path $outDir "workers\$('{0:d4}' -f $workerIndex)"
                        $arguments = @(
                            '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $PSCommandPath,
                            '-NoBuild', '-InternalWorker', '-MaxParallel', '1', '-ArchivePaths', $archiveRecord.Archive.FullName,
                            '-ArchiveTimeoutSeconds', [string]$ArchiveTimeoutSeconds, '-OutputRoot', $workerRoot
                        )
                        if ($NoRegressionCopy) { $arguments += '-NoRegressionCopy' }
                        if ($XlResourceDirectory) { $arguments += @('-XlResourceDirectory', $XlResourceDirectory) }
                        if ($D1Executable) { $arguments += @('-D1Executable', $D1Executable, '-D2Executable', $D2Executable) }
                        $workerTasks.Add([pscustomobject]@{
                                FilePath = $powershell; Arguments = $arguments; TimeoutSeconds = 0; WorkingDirectory = $repoRoot
                                ArchiveRecord = $archiveRecord; WorkerRoot = $workerRoot; Index = $workerIndex
                            })
                    }
                    $parallelProgress = @{ Started = 0; Retired = 0 }
                    $parallelResults = [Collections.Generic.List[object]]::new()
                    Invoke-HeadlessProcessPool -Tasks @($workerTasks) -MaxParallel $archiveWorkerCount -OnStarted {
                        param($task)
                        $parallelProgress.Started++
                        Write-Status "[$($parallelProgress.Started)/$($archives.Count)] Host metadata started: $($task.ArchiveRecord.Archive.Name)"
                    } -OnCompleted {
                        param($task, $processResult)
                        $parallelProgress.Retired++
                        Remove-HostMetadataPayloads -RunRoot $task.WorkerRoot
                        $summaryPath = Join-Path $task.WorkerRoot 'summary.json'
                        $workerLogPath = Join-Path $task.WorkerRoot 'worker.log'
                        $workerLog = ($processResult.StandardOutput + "`n" + $processResult.StandardError).Trim()
                        Write-HostMetadataWorkerLog -Path $workerLogPath -Text ($workerLog + $(if ($workerLog) { "`n" } else { '' }))
                        $workerResults = if (-not $processResult.StartError -and -not $processResult.TimedOut -and
                            (Test-Path -LiteralPath $summaryPath -PathType Leaf)) {
                            @(Get-Content -LiteralPath $summaryPath -Raw | ConvertFrom-CompatibleJsonValue)
                        } else { @() }
                        $workerResults = @($workerResults)
                        if ($workerResults.Count -eq 0) {
                            $reason = if ($processResult.StartError) {
                                $processResult.StartError
                            } elseif ($processResult.TimedOut) {
                                'metadata archive worker timed out'
                            } else {
                                "metadata archive worker exited $($processResult.ExitCode); log=$workerLogPath"
                            }
                            $workerResults = @([pscustomobject][ordered]@{
                                    zip = $task.ArchiveRecord.Archive.FullName
                                    name = $task.ArchiveRecord.Archive.Name
                                    source = $task.ArchiveRecord.Source.Id
                                    size_bytes = $task.ArchiveRecord.Archive.Length
                                    status = 'failed'
                                    reason = $reason
                                })
                        }
                        foreach ($record in $workerResults) {
                            $recordMetadataPath = Get-Prop $record 'metadata_json' ''
                            if ($recordMetadataPath -and (Test-Path -LiteralPath $recordMetadataPath -PathType Leaf)) {
                                $combinedMetadataPath = Join-Path $metadataDir ([IO.Path]::GetFileName([string]$record.metadata_json))
                                Write-HostMetadataText -Path $combinedMetadataPath -Text ([IO.File]::ReadAllText([string]$record.metadata_json))
                                $record.metadata_json = $combinedMetadataPath
                            }
                            $parallelResults.Add($record)
                            $summaryRecord = [ordered]@{}
                            foreach ($property in $record.PSObject.Properties) { $summaryRecord[$property.Name] = $property.Value }
                            Write-SummaryRecord -Record $summaryRecord
                        }
                        $primary = $workerResults[0]
                        $color = if ($primary.status -eq 'passed') { 'Green' } elseif ($primary.status -like 'skipped*') { 'Yellow' } else { 'Red' }
                        Write-Status "[$($parallelProgress.Retired)/$($archives.Count)] $($primary.status.ToUpperInvariant()): $($task.ArchiveRecord.Archive.Name)" $color
                        $primaryReason = Get-Prop $primary 'reason' ''
                        if ($primaryReason) { Write-Status "  reason: $primaryReason" $color }
                    }
                    $results += @($parallelResults)
                } else {
                    $index = 0
                    foreach ($archiveRecord in $archives) {
                        $archive = $archiveRecord.Archive
                        $index++
                        $runStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
                        $artifactName = if ($archiveRecord.Source.Id -eq "mission_files") { $archive.BaseName } else { "$($archiveRecord.Source.Id)_$($archive.BaseName)" }
                        $label = Get-SafeLabel -Name $artifactName
                        $metadataPath = Join-Path $metadataDir "$($archive.BaseName).json"
                        if ($archiveRecord.Source.Id -ne "mission_files") {
                            $metadataPath = Join-Path $metadataDir "$artifactName.json"
                        }
                        $regressionPath = Join-Path $archive.DirectoryName "$($archive.BaseName).json"
                        $rawArchiveDir = Join-Path $rawDir $label
                        $stageDir = Join-Path $stagesDir $label
                        $counts = @{
                            passed = @($results | Where-Object { $_.status -eq "passed" }).Count
                            skipped = @($results | Where-Object { $_.status -like "skipped*" }).Count
                            failed = @($results | Where-Object { $_.status -eq "failed" }).Count
                        }
                        Write-Progress -Activity "Host mission metadata batch" -Status "Running ${index}/$($archives.Count): $($archive.Name)" -PercentComplete ([int](($index - 1) * 100 / $archives.Count))
                        Write-Status ("[{0}/{1}] Host metadata: {2} ({3} MB, elapsed {4:n1}s, passed {5}, skipped {6}, failed {7})" -f
                            $index, $archives.Count, $archive.Name, [Math]::Round($archive.Length / 1MB, 1),
                            $batchStopwatch.Elapsed.TotalSeconds, $counts.passed, $counts.skipped, $counts.failed)

                        $record = [ordered]@{
                            zip = $archive.FullName
                            name = $archive.Name
                            source = $archiveRecord.Source.Id
                            size_bytes = $archive.Length
                            status = "pending"
                            metadata_json = $metadataPath
                            regression_json = $regressionPath
                        }
                        try {
                            if ($archive.Length -gt $largeZipBytes -and -not (Test-LargeMissionZipIncluded -Name $archive.Name)) {
                                $record["status"] = "skipped_large"
                                $record["reason"] = "archive is larger than the configured host metadata limit"
                                Write-FailureJson -Path $metadataPath -Reason $record["reason"]
                                continue
                            }
                            Expand-MissionArchive -Archive $archive -RawArchiveDir $rawArchiveDir
                            $variantSelection = Get-MissionVariantMaskSelection -RawDirPath $rawArchiveDir
                            $archiveDateResult = Invoke-MetadataKotlinWorker -Worker $script:metadataKotlinWorker -Request ([ordered]@{ op = 'archive_dates'; path = $archive.FullName })
                            $archiveDates = @{}
                            foreach ($property in $archiveDateResult.PSObject.Properties) { $archiveDates[$property.Name] = $property.Value }
                            # Keep original descriptor identity; aliases are runtime lookup names
                            $descriptors = @(Copy-RawMissionFileSet -RawDirPath $rawArchiveDir -StageDir $stageDir -VariantSelection $variantSelection -ProvenanceDates $archiveDates)
                            if ($descriptors.Count -eq 0) {
                                $record["status"] = "skipped_no_descriptor"
                                $record["reason"] = "archive contains no .msn or .mn2 mission descriptor"
                                Write-FailureJson -Path $metadataPath -Reason $record["reason"]
                                continue
                            }
                            $missions = @()
                            $targetIndex = 0
                            foreach ($descriptor in $descriptors) {
                                $rawOutputPath = Join-Path $rawDir "$label.$($descriptor.BaseName).metadata.json"
                                $logPath = Join-Path $logsDir "$label.$($descriptor.BaseName).log"
                                $descriptorInfo = Get-MissionDescriptorInfo -Descriptor $descriptor
                                $missionPath = Get-RawMissionDescriptorPath -RawDirPath $rawArchiveDir -StagedDescriptor $descriptor -VariantSelection $variantSelection
                                $raw = Invoke-HeadlessScan -Descriptor $descriptor -StageDir $stageDir -Executables $executables -DataDirs $dataDirs -RawOutputPath $rawOutputPath -LogPath $logPath -TimeoutSeconds $ArchiveTimeoutSeconds -DescriptorHogOnly:($descriptors.Count -gt 1)
                                $missions += Get-CheckedInMissionJson -RawPath $rawOutputPath -TargetIndex $targetIndex -SourceName $descriptorInfo.DisplayName -MissionFilename $descriptorInfo.Filename -MissionPath $missionPath
                                $targetIndex++
                            }
                            Remove-HostMetadataPayloads -RunRoot $outDir -Paths @($rawArchiveDir, $stageDir)
                            Write-JsonValue -Path $metadataPath -Value ([object[]]$missions) -MissionMetadata
                            if (-not $NoRegressionCopy) {
                                Write-HostMetadataText -Path $regressionPath -Text ([System.IO.File]::ReadAllText($metadataPath))
                            }
                            $record["status"] = "passed"
                            $record["mission_count"] = $missions.Count
                            $record["level_count"] = @($missions | ForEach-Object { $_.level_count } | Measure-Object -Sum).Sum
                        } catch {
                            $record["status"] = "failed"
                            $record["reason"] = $_.Exception.Message
                        } finally {
                            Remove-HostMetadataPayloads -RunRoot $outDir -Paths @($rawArchiveDir, $stageDir)
                            if ($record["status"] -eq "failed") {
                                Write-FailureJson -Path $metadataPath -Reason $record["reason"]
                            }
                            $runStopwatch.Stop()
                            $record["elapsed_ms"] = $runStopwatch.ElapsedMilliseconds
                            $results += [pscustomobject]$record
                            Write-SummaryRecord -Record $record
                            $color = if ($record["status"] -eq "passed") { "Green" } elseif ($record["status"] -like "skipped*") { "Yellow" } else { "Red" }
                            Write-Status ("[{0}/{1}] {2}: {3} in {4:n1}s" -f $index, $archives.Count, $record["status"].ToUpperInvariant(), $archive.Name, $runStopwatch.Elapsed.TotalSeconds) $color
                            if ($record.Contains("reason") -and $record["reason"]) {
                                Write-Status "  reason: $($record["reason"])" $color
                            }
                        }
                    }
                }
            }

        }
        $batchStopwatch.Stop()
        Write-Progress -Activity "Host mission metadata batch" -Completed
        $orderedResults = @($results | Sort-Object source, name, zip)
        Write-JsonValue -Path (Join-Path $outDir "summary.json") -Value ([object[]]$orderedResults)
        $failed = @($orderedResults | Where-Object { $_.status -eq "failed" })
        $skipped = @($orderedResults | Where-Object { $_.status -like "skipped*" })
        $passed = @($orderedResults | Where-Object { $_.status -eq "passed" })
        $failedLines = @($failed | ForEach-Object { "$($_.name)`t$($_.reason)" })
        Write-Utf8NoBomTextAtomically -Path (Join-Path $outDir "failed_zips.txt") -Text (($failedLines -join "`n") + $(if ($failedLines.Count) { "`n" } else { "" }))
        Write-Status "Host mission metadata complete: $($results.Count) total, $($passed.Count) passed, $($skipped.Count) skipped, $($failed.Count) failed in $([Math]::Round($batchStopwatch.Elapsed.TotalSeconds, 1))s"
        Write-Status "Output: $outDir"
        if ($failed.Count -gt 0) {
            exit 1
        }
        exit 0
    } finally {
        Stop-MetadataWorkerProcess -Worker $executables.d1
        Stop-MetadataWorkerProcess -Worker $executables.d2
        Stop-MetadataWorkerProcess -Worker $script:metadataKotlinWorker
    }
