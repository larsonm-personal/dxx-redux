#!/usr/bin/env pwsh
param(
    [ValidateSet('none', 'address')][string]$Sanitizer = 'none',
    [string]$DemoPath,
    [string]$SearchRoot,
    [switch]$Interactive,
    [ValidateSet('auto', 'd1', 'd2')]
    [string]$Game = 'auto',
    [ValidateSet('prompt', 'realtime', 'accelerated')]
    [string]$Mode = 'prompt',
    [ValidateSet('auto', 'default', 'legacy-texmerge', 'compat-texture-formats', 'lowres-assets')]
    [string]$RenderProfile = 'auto',
    [int]$TimeoutSeconds = 300,
    [ValidateRange(0.01, 1048576)][double]$MinimumFreeSpaceGB = 4,
    [Alias('HogDir')]
    [string]$DataDir,
    # Owned supplemental mission resources used by XL and other custom missions
    [string]$ExtraDir,
    [ValidateSet('retail', 'shareware')][string]$DataEdition = 'retail',
    [string]$Pilot,
    [switch]$NoRender,
    [switch]$PreferHeadlessConsole,
    [ValidateSet('auto', 'hide', 'show')]
    [string]$ReplayRobotLabels = 'auto',
    [switch]$ReplayDebugLog,
    [ValidateSet('auto', 'visual', 'fast', 'windowed-no-present', 'headless-console')]
    [string]$Runner = 'auto',
    [switch]$ReuseSandbox,
    [switch]$KeepSandbox,
    [string]$SandboxSuffix,
    [switch]$ListOnly,
    [string]$StateLogPath,
    [switch]$TraceState,
    [switch]$CompareStateTrace,
    [switch]$ResolveDataDirOnly,
    [string]$RngLogPath,
    [switch]$TraceRng,
    [switch]$CompareRngTrace,
    [switch]$SkipExpectedChecks,
    [switch]$AllowUnverifiedAssets,
    [switch]$StrictComparison,
    [switch]$RequireCleanExit,
    [string]$ResultCopyPath,
    [string]$ReferenceResultPath,
    [switch]$D1InD2,
    # D2-native recording made with D1 assets; no cross-engine translation
    [switch]$D1Mission,
    [switch]$D1InD2StartFromLevel,
    [switch]$AllowMissingActualResult,
    [ValidateSet(1, 2)]
    [int]$HeadlessConsoleOutput = 1,
    [Alias('RebuildBeforeRun')]
    [switch]$BuildBeforeRun,
    [switch]$RequireFreshBuild,
    [string]$ExecutablePath,
    [string]$RepositoryRoot
)

$ErrorActionPreference = 'Stop'

$repoRoot = if ($RepositoryRoot) { [IO.Path]::GetFullPath($RepositoryRoot) } else { Split-Path (Split-Path $PSScriptRoot) }
. (Join-Path $PSScriptRoot 'input_demo_host_build_guard.ps1')
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'helpers/test_host_platform.ps1')
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'helpers/input_demo_replay_menu.ps1')
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'helpers/input_demo_fixture_catalog.ps1')
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'helpers/input_demo_assets.ps1')
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'helpers/output_disk_space.ps1')
. (Join-Path (Split-Path $PSScriptRoot -Parent) 'helpers/headless_process_pool.ps1')
$script:InputDemoSanitizer = $Sanitizer
$outRoot = Join-Path $repoRoot 'temp\input_demo_runtime_wrapper'
if ($Sanitizer -eq 'address') { $outRoot = Join-Path $repoRoot 'temp/input_demo_runtime_wrapper_asan' }

function Write-AsciiFile {
    param(
        [string]$Path,
        [string]$Content
    )

    [System.IO.File]::WriteAllText($Path, $Content, [System.Text.Encoding]::ASCII)
}

function Write-ReplayConfig {
    param([string]$Path, [hashtable]$Header)

    $width = 640
    $height = 480
    $aspectX = 3
    $aspectY = 4
    if ($Header -and $Header.ContainsKey('view_projection')) {
        $projection = $Header.view_projection
        foreach ($field in @('screen_width', 'screen_height', 'aspect')) {
            if ($projection[$field] -isnot [int] -and $projection[$field] -isnot [long]) {
                throw "Recorded view projection requires an integer $field"
            }
        }
        $width = [long]$projection.screen_width
        $height = [long]$projection.screen_height
        $aspect = [long]$projection.aspect
        if ($width -lt 320 -or $width -gt 16384 -or $height -lt 200 -or $height -gt 16384 -or $aspect -le 0 -or $aspect -gt [int]::MaxValue) {
            throw 'Recorded view projection exceeds native replay configuration bounds'
        }
        # Support the normalized projection used by native widescreen captures
        # Other projections retain the native 3:4 profile and its strict check
        # Do not tune arbitrary aspect values to satisfy corrupted replay metadata
        if ($aspect -eq 65536) {
            $a = $height
            $b = $width
            while ($b) {
                $remainder = $a % $b
                $a = $b
                $b = $remainder
            }
            $aspectX = [long]($height / $a)
            $aspectY = [long]($width / $a)
        }
    }

    $configText = @"
ResolutionX=$width
ResolutionY=$height
AspectX=$aspectX
AspectY=$aspectY
WindowMode=1
BorderlessWindow=0
GrabInput=0
VSync=0
FPSIndicator=0
"@

    Write-AsciiFile -Path $Path -Content $configText
}

function ConvertFrom-JsonLine {
    param([string]$Line)

    if (-not $Line) {
        throw 'Missing json line content'
    }
    return ConvertFrom-CompatibleJsonHashtable -Json $Line.Trim()
}

function Test-DemoJsonRecordLine {
    param([string]$Line)

    if ($null -eq $Line) {
        return $false
    }
    $trimmed = $Line.Trim()
    return $trimmed.Length -gt 0 -and -not $trimmed.StartsWith('//')
}

function Get-RelativeRepoPath {
    param([string]$Path)

    return Get-CompatibleRelativePath -BasePath $repoRoot -TargetPath $Path
}

function Test-PathUnderDirectory {
    param(
        [string]$Path,
        [string]$Directory
    )

    if (-not $Path -or -not $Directory) {
        return $false
    }

    $fullPath = [System.IO.Path]::GetFullPath($Path)
    $trimChars = @([System.IO.Path]::DirectorySeparatorChar, [System.IO.Path]::AltDirectorySeparatorChar)
    $fullDirectory = [System.IO.Path]::GetFullPath($Directory).TrimEnd($trimChars)
    $fullDirectory = $fullDirectory + [System.IO.Path]::DirectorySeparatorChar
    return $fullPath.StartsWith($fullDirectory, [System.StringComparison]::OrdinalIgnoreCase)
}

function Stop-ReplayProcess {
    param(
        [System.Diagnostics.Process]$Process
    )

    if (-not $Process) {
        return
    }
    try {
        $Process.Refresh()
        if (-not $Process.HasExited) {
            Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue
            $Process.WaitForExit(2000) | Out-Null
        }
    } catch {
        try { Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue } catch {}
    }
}

function Save-ReplayFailureDiagnostics {
    param([string]$SandboxDirectory, [System.Collections.IDictionary]$Details)

    $prefix = if ($ResultCopyPath -and -not (Test-PathUnderDirectory -Path $ResultCopyPath -Directory $SandboxDirectory)) {
        (Resolve-AbsolutePath -Path $ResultCopyPath) + '.failure_'
    } else {
        Join-Path (Join-Path $outRoot 'failures') ($sandboxName + '_')
    }
    $destination = $prefix + (Get-Date -Format 'yyyyMMdd_HHmmss_fff')
    & (Join-Path (Split-Path $PSScriptRoot) 'helpers/retain-recent-artifacts.ps1') -Artifacts $destination -RepositoryRoot $repoRoot
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    # Preserve diagnostics, not the staged executable and dependency package
    foreach ($name in @('gamelog.txt', 'stdout.txt', 'stderr.txt', 'sanitizer.log', 'descent.cfg', 'results/result.actual.json')) {
        $source = Join-Path $SandboxDirectory $name
        if (Test-Path -LiteralPath $source -PathType Leaf) {
            Copy-Item -LiteralPath $source -Destination (Join-Path $destination ([IO.Path]::GetFileName($name)))
        }
    }
    $Details | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $destination 'failure.json') -Encoding utf8
    Write-Host "Failure diagnostics: $destination"
}

function Stop-StaleReplayProcessesInDirectory {
    param([string]$Directory)

    if (-not $Directory) {
        return
    }

    $targets = @(Get-Process -ErrorAction SilentlyContinue |
            Where-Object {
                $_.ProcessName -like 'dxx-redux-d*' -and
                (Test-PathUnderDirectory -Path $_.Path -Directory $Directory)
            })

    foreach ($target in $targets) {
        Stop-ReplayProcess -Process $target
    }
}

function Resolve-AbsolutePath {
    param([string]$Path)

    if (-not $Path) {
        return $null
    }
    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
}

function Invoke-StateTraceComparison {
    param(
        [string]$DemoPath,
        [string]$ActualPath,
        [switch]$Silent
    )

    $expectedDir = Split-Path -Path $ActualPath -Parent
    $expectedPath = Join-Path $expectedDir ([System.IO.Path]::GetFileNameWithoutExtension($DemoPath) + '.expected_state.jsonl')
    $pwsh = (Get-Process -Id $PID).Path
    $exportScript = Join-Path $PSScriptRoot 'export_input_demo_state_trace.ps1'
    $compareScript = Join-Path $PSScriptRoot 'compare_input_demo_state_trace.ps1'

    & $pwsh -NoProfile -ExecutionPolicy Bypass -File $exportScript -DemoPath $DemoPath -OutputPath $expectedPath
    if ($LASTEXITCODE -ne 0) {
        throw "Expected state trace export failed with exit code $LASTEXITCODE"
    }

    $compareOutput = & $pwsh -NoProfile -ExecutionPolicy Bypass -File $compareScript -ExpectedPath $expectedPath -ActualPath $ActualPath -CompareFrameMetadata 2>&1
    $compareExitCode = $LASTEXITCODE
    $mismatchLines = New-Object System.Collections.Generic.List[string]
    foreach ($line in $compareOutput) {
        $text = [string]$line
        if ($text) {
            if (-not $Silent) {
                Write-Host $text
            }
            if ($text -match '^frame=') {
                $mismatchLines.Add($text.Trim())
            }
        }
    }
    return @{
        ExpectedPath = $expectedPath
        ExitCode = $compareExitCode
        MismatchLines = $mismatchLines
    }
}

function Invoke-RngTraceComparison {
    param(
        [string]$DemoPath,
        [string]$ActualPath,
        [switch]$Silent
    )

    $expectedPath = [System.IO.Path]::GetFullPath($DemoPath + '.rngtrace.jsonl')
    $pwsh = (Get-Process -Id $PID).Path
    $compareScript = Join-Path $PSScriptRoot 'compare_input_demo_rng_trace.ps1'

    if (-not (Test-Path -LiteralPath $expectedPath)) {
        throw "Recorded rng trace not found: $expectedPath"
    }

    $compareOutput = & $pwsh -NoProfile -ExecutionPolicy Bypass -File $compareScript -ExpectedPath $expectedPath -ActualPath $ActualPath 2>&1
    if (-not $Silent) {
        foreach ($line in $compareOutput) {
            if ($line) {
                Write-Host ([string]$line)
            }
        }
    }
    return @{
        ExpectedPath = $expectedPath
        ExitCode = $LASTEXITCODE
    }
}

function Get-SearchRoots {
    param([string]$RequestedRoot)

    if ($RequestedRoot) {
        if (-not (Test-Path -LiteralPath $RequestedRoot -PathType Container)) {
            throw "Search root not found: $RequestedRoot (expected a directory)"
        }
        return @((Resolve-Path -LiteralPath $RequestedRoot).Path)
    }

    $roots = @((Join-Path $repoRoot 'android/regression_demos'))
    if (-not $Interactive) {
        $roots += @((Join-Path $repoRoot 'android/temp_game_logs'), (Join-Path $repoRoot 'temp'))
    }
    $roots += @(Get-InputDemoFixtureRoots -RepoRoot $repoRoot)
    return $roots | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -Unique
}

function Get-DemoHeader {
    param([string]$Path)

    foreach ($line in [System.IO.File]::ReadLines($Path)) {
        if (-not (Test-DemoJsonRecordLine -Line $line)) {
            continue
        }
        $record = ConvertFrom-JsonLine $line
        if ($record.type -ne 'header') {
            throw "Demo file does not start with a header record: $Path"
        }
        return $record
    }
    throw "Demo file is missing a header record: $Path"
}

function Get-DemoCheckpointRecord {
    param([string]$Path)

    $recordIndex = 0
    foreach ($line in [System.IO.File]::ReadLines($Path)) {
        if (-not (Test-DemoJsonRecordLine -Line $line)) {
            continue
        }
        $recordIndex++
        if ($recordIndex -ne 2) {
            continue
        }
        $record = ConvertFrom-JsonLine $line
        if ($record.type -eq 'checkpoint') {
            return $record
        }
        return $null
    }
    return $null
}

function Get-DemoResultRecord {
    param([string]$Path)

    $line = $null
    foreach ($candidate in [System.IO.File]::ReadLines($Path)) {
        if (Test-DemoJsonRecordLine -Line $candidate) {
            $line = $candidate
        }
    }
    if (-not $line) {
        throw "Demo file is missing a result record: $Path"
    }
    $record = ConvertFrom-JsonLine $line
    if ($record.type -ne 'result') {
        throw "Demo file does not end with a result record: $Path"
    }
    return $record.result
}

function Get-DemoApproximateReplayFps {
    param(
        [string]$Path,
        [int]$MaxFps
    )

    $totalFrameTime = [int64]0
    $count = 0
    $lastFrameTime = $null

    foreach ($line in [System.IO.File]::ReadLines($Path)) {
        if (-not (Test-DemoJsonRecordLine -Line $line)) { continue }
        $trimmed = $line.Trim()
        if ($trimmed -notmatch '"type"\s*:\s*"frame"') {
            continue
        }
        $record = ConvertFrom-JsonLine $trimmed
        if ($record.type -ne 'frame') { continue }
        if ($record.ContainsKey('ft')) {
            $lastFrameTime = [int]$record.ft
        }
        if ($null -ne $lastFrameTime -and $lastFrameTime -gt 0) {
            $totalFrameTime += [int64]$lastFrameTime
            $count++
        }
    }

    if ($count -le 0 -or $totalFrameTime -le 0) {
        return 25
    }

    $fps = [int][Math]::Round((65536.0 * $count) / $totalFrameTime)
    if ($fps -lt 1) {
        $fps = 1
    }
    if ($fps -gt $MaxFps) {
        $fps = $MaxFps
    }
    return $fps
}

function Get-GameConfig {
    param([string]$Name)

    if ($DataEdition -eq 'shareware') {
        . (Join-Path (Split-Path $PSScriptRoot) 'helpers/shareware_test_data.ps1')
        $public = Get-SharewareTestGameConfig -RepoRoot $repoRoot -Game $Name
        $public.Exe = Get-InputDemoExecutablePath -RepoRoot $repoRoot -GameName $Name
        $public.MaxFps = if ($Name -eq 'd1') { 200 } else { 1000 }
        return $public
    }

    switch ($Name) {
        'd1' {
            return @{
                Name = 'd1'
                Exe = Get-InputDemoExecutablePath -RepoRoot $repoRoot -GameName 'd1'
                TitleArg = '-notitles'
                RequiredFiles = @('DESCENT.HOG', 'DESCENT.PIG')
                RequiredHashes = @(
                    @{ File = 'DESCENT.HOG'; Sha256 = '83d76ff0c46bb2e7348a49bdd287ad764abeda0d851bfb16b42c1ede93b21052' },
                    @{ File = 'DESCENT.PIG'; Sha256 = '093f9cc029200e9d71d5e14f2f06e5e876a658dd64dc664d6911c5d24d7b64fe' }
                )
                DefaultDataDirs = @(
                    (Join-RegressionPath $repoRoot 'game_data' 'extracted' 'd1 mac extracted'),
                    (Join-RegressionPath $repoRoot 'game_data_to_copy_to_emulator' 'data'),
                    (Join-RegressionPath $repoRoot 'game_data_to_copy_to_emulator' 'temp')
                )
                MaxFps = 200
            }
        }
        'd2' {
            return @{
                Name = 'd2'
                Exe = Get-InputDemoExecutablePath -RepoRoot $repoRoot -GameName 'd2'
                TitleArg = '-nomovies'
                RequiredFiles = @('DESCENT2.HOG', 'DESCENT2.HAM', 'GROUPA.PIG')
                RequiredHashes = @(
                    @{ File = 'DESCENT2.HOG'; Sha256 = 'f1abf516512739c97b43e2e93611a2398fc9f8bc7a014095ebc2b6b2fd21b703' },
                    @{ File = 'DESCENT2.HAM'; Sha256 = '5233242206c677d65db7f075dd61f2b0a1b7bbe8cd65f56d769efaee1cc38b4d' },
                    @{ File = 'GROUPA.PIG'; Sha256 = 'facdde6cf8a2cab99ea39ba06931872a1fe5636fe211e61fb58c57d706bf627b' }
                )
                DefaultDataDirs = @(
                    (Join-RegressionPath $repoRoot 'game_data_to_copy_to_emulator' 'data'),
                    (Join-RegressionPath $repoRoot 'game_data_to_copy_to_emulator' 'temp'),
                    (Join-RegressionPath $repoRoot 'game_data' 'extracted' 'descent 2 demo 1-0_extracted')
                )
                MaxFps = 1000
            }
        }
    }

    throw "Unsupported game: $Name"
}

function Get-D1InD2GameConfig {
    $config = Get-GameConfig -Name 'd2'
    $native = Get-GameConfig -Name 'd1'
    $config.RequiredFiles = $native.RequiredFiles
    $config.RequiredHashes = $native.RequiredHashes
    $config.DefaultDataDirs = $native.DefaultDataDirs
    return $config
}

function Read-GameDataHashIndex {
    $indexFile = Join-RegressionPath $repoRoot 'game_data' 'game_data_index.txt'
    $generator = Join-RegressionPath $repoRoot 'game_data' 'generate_game_data_index.ps1'

    if (-not (Test-Path -LiteralPath $indexFile) -and (Test-Path -LiteralPath $generator)) {
        $pwsh = Get-RegressionCurrentPwshPath
        & $pwsh -NoProfile -ExecutionPolicy Bypass -File $generator | Out-Null
    }
    if (-not (Test-Path -LiteralPath $indexFile)) {
        return $null
    }

    $index = @{}
    foreach ($line in [System.IO.File]::ReadLines($indexFile)) {
        if ($line -match '^\s*(#|$)') {
            continue
        }
        $parts = $line -split '\s{2}', 2
        if ($parts.Count -ne 2) {
            continue
        }
        $path = Join-Path $repoRoot $parts[1]
        if (Test-Path -LiteralPath $path -PathType Leaf) {
            $index[$parts[0].ToLowerInvariant()] = (Resolve-Path -LiteralPath $path).Path
        }
    }
    return $index
}

function Get-IndexedDataDirCandidates {
    param([hashtable]$Config)

    if (-not $Config.ContainsKey('RequiredHashes')) {
        return @()
    }

    $index = Read-GameDataHashIndex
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

function Get-CaseInsensitiveChildFile {
    param(
        [string]$Directory,
        [string]$Name
    )

    if (-not (Test-Path -LiteralPath $Directory -PathType Container)) {
        return $null
    }
    return Get-ChildItem -LiteralPath $Directory -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Name.Equals($Name, [System.StringComparison]::OrdinalIgnoreCase) } |
        Select-Object -First 1
}

function Get-DiscoveredDataDirCandidates {
    param([hashtable]$Config)

    $firstRequired = $Config.RequiredFiles[0]
    $roots = @(
        (Join-RegressionPath $repoRoot 'game_data_to_copy_to_emulator'),
        (Join-RegressionPath $repoRoot 'game_data' 'extracted'),
        (Join-RegressionPath $repoRoot 'game_data' 'CD images'),
        (Join-RegressionPath $repoRoot 'game_data' 'gog installers')
    ) | Where-Object { Test-Path -LiteralPath $_ -PathType Container } | Select-Object -Unique

    $dirs = New-Object System.Collections.Generic.List[string]
    foreach ($root in $roots) {
        Get-ChildItem -LiteralPath $root -Recurse -File -ErrorAction SilentlyContinue |
            Where-Object { $_.Name.Equals($firstRequired, [System.StringComparison]::OrdinalIgnoreCase) } |
            ForEach-Object {
                if (-not $dirs.Contains($_.DirectoryName)) {
                    $dirs.Add($_.DirectoryName)
                }
            }
    }
    return @($dirs | Sort-Object)
}

function Get-HeadlessConsoleExe {
    param([string]$GameName)

    if ($Runner -eq 'headless-console' -and $ExecutablePath) {
        return [IO.Path]::GetFullPath($ExecutablePath)
    }
    return Get-InputDemoExecutablePath -RepoRoot $repoRoot -GameName $GameName -PreferHeadlessConsole
}

function Resolve-DemoGame {
    param(
        [hashtable]$Header,
        [string]$RequestedGame
    )

    if ($RequestedGame -ne 'auto') {
        return $RequestedGame
    }
    if (-not $Header.ContainsKey('game') -or [string]::IsNullOrWhiteSpace([string]$Header.game)) {
        throw 'Demo header is missing game metadata'
    }
    return [string]$Header.game
}

function Test-DataDirMatchesGame {
    param(
        [string]$Path,
        [hashtable]$Config
    )

    if (-not (Test-Path -LiteralPath $Path)) {
        return $false
    }
    foreach ($requiredFile in $Config.RequiredFiles) {
        if (-not (Get-CaseInsensitiveChildFile -Directory $Path -Name $requiredFile)) {
            return $false
        }
    }
    return $true
}

function Resolve-DataDir {
    param(
        [hashtable]$Config,
        [string]$RequestedDataDir
    )

    if ($DataEdition -eq 'shareware') {
        . (Join-Path (Split-Path $PSScriptRoot) 'helpers/shareware_test_data.ps1')
        $contentGame = if ($D1InD2 -or $D1Mission) { 'd1' } else { $Config.Name }
        try {
            return Resolve-SharewareTestData -RepoRoot $repoRoot -Game $contentGame -DataDir $RequestedDataDir
        } catch {
            if (-not $Interactive -or $RequestedDataDir) { throw }
            Write-Warning $_.Exception.Message
            $public = Get-SharewareTestGameConfig -RepoRoot $repoRoot -Game $contentGame
            Write-Host ''
            Write-Host "Prepare the pinned public $contentGame shareware data:"
            Write-Host '  [1] Extract an already cached public installer'
            Write-Host "  [2] Download and extract $($public.Archive) from $($public.DownloadUrl)"
            Write-Host '  [Q] Cancel (or prepare data separately and rerun)'
            Write-Host 'Uses the existing hash-verified bounded extractor (builds it if needed); DOS installers are never executed'
            $setupChoice = Read-NumberedChoice -Prompt 'Choose data setup [Q]' -OptionCount 2 -DefaultChoice 0 -AllowCancel
            if ($setupChoice -eq 0) {
                Write-Host 'Replay cancelled; no game data was prepared'
                return $null
            }
            Assert-OutputDiskSpace -Paths @($public.DataDir, (Join-Path $repoRoot 'android/tests/build-shareware-fixture')) -MinimumFreeGB $MinimumFreeSpaceGB
            & (Join-Path $repoRoot 'android/helpers/setup_shareware_test_data.ps1') -Game $contentGame -Download:($setupChoice -eq 2)
            return Resolve-SharewareTestData -RepoRoot $repoRoot -Game $contentGame
        }
    }
    # Paired captures supply a staged bank and must not consult live index generators
    if ($RequestedDataDir -and (Test-DataDirMatchesGame -Path $RequestedDataDir -Config $Config)) {
        return (Resolve-Path -LiteralPath $RequestedDataDir).Path
    }
    $candidates = @()
    if ($RequestedDataDir) {
        $candidates += $RequestedDataDir
    }
    $candidates += Get-IndexedDataDirCandidates -Config $Config
    $candidates += $Config.DefaultDataDirs

    foreach ($candidate in ($candidates | Select-Object -Unique)) {
        if (Test-DataDirMatchesGame -Path $candidate -Config $Config) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }

    $candidates += Get-DiscoveredDataDirCandidates -Config $Config
    foreach ($candidate in ($candidates | Select-Object -Unique)) {
        if (Test-DataDirMatchesGame -Path $candidate -Config $Config) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }

    $missingSummary = foreach ($candidate in ($candidates | Select-Object -Unique)) {
        if (Test-Path -LiteralPath $candidate) {
            $missing = @()
            foreach ($requiredFile in $Config.RequiredFiles) {
                if (-not (Get-CaseInsensitiveChildFile -Directory $candidate -Name $requiredFile)) {
                    $missing += $requiredFile
                }
            }
            if ($missing.Count -gt 0) {
                "${candidate} missing: $($missing -join ', ')"
            }
        } else {
            "${candidate} missing: directory not found"
        }
    }
    throw "Could not find a valid data dir for $($Config.Name)`n$($missingSummary -join "`n")"
}

function Get-NativeReplayProfileDirectory {
    param([string]$HomeDirectory, [string]$GameName)

    if ([Runtime.InteropServices.RuntimeInformation]::IsOSPlatform([Runtime.InteropServices.OSPlatform]::OSX)) {
        return Join-Path $HomeDirectory ("Library/Preferences/$($GameName.ToUpperInvariant())X Redux")
    }
    return Join-Path $HomeDirectory (".${GameName}x-redux")
}

function Copy-RequestedReplayPilot {
    param([string]$Name, [string]$GameName, [string]$Destination)

    # Native callsigns are at most eight characters; do not import an entire profile directory
    if ($Name -cnotmatch '^[^./\\\s]{1,8}(\.plr)?$') {
        throw 'Pilot must be a native callsign of at most eight characters, optionally followed by .plr'
    }
    $baseName = $Name -creplace '\.plr$', ''
    $sourceHome = if ($env:HOME) { $env:HOME } else { [Environment]::GetFolderPath([Environment+SpecialFolder]::UserProfile) }
    $sourceRoot = Get-NativeReplayProfileDirectory -HomeDirectory $sourceHome -GameName $GameName
    foreach ($relative in @('', 'Players')) {
        $sourceDirectory = if ($relative) { Join-Path $sourceRoot $relative } else { $sourceRoot }
        $playerFile = Get-CaseInsensitiveChildFile -Directory $sourceDirectory -Name ($baseName + '.plr')
        if (-not $playerFile) { continue }
        $targetDirectory = if ($relative) { Join-Path $Destination $relative } else { $Destination }
        New-Item -ItemType Directory -Path $targetDirectory -Force | Out-Null
        Copy-Item -LiteralPath $playerFile.FullName -Destination (Join-Path $targetDirectory ($baseName + '.plr')) -Force
        $extendedFile = Get-CaseInsensitiveChildFile -Directory $sourceDirectory -Name ($baseName + '.plx')
        if ($extendedFile) {
            Copy-Item -LiteralPath $extendedFile.FullName -Destination (Join-Path $targetDirectory ($baseName + '.plx')) -Force
        }
        return [bool]$relative
    }
    throw "Requested pilot '$Name' was not found in '$sourceRoot' or its Players directory"
}

function New-LaunchSandbox {
    param(
        [hashtable]$Config,
        [hashtable]$Header,
        [string]$SandboxName,
        [switch]$ReuseSandbox,
        [switch]$SkipExecutableCopy
    )

    $safeName = ($SandboxName -replace '[^A-Za-z0-9_.-]', '_')
    $sandboxDir = Join-Path $outRoot "$($Config.Name)\$safeName"
    $sandboxExe = $null

    Stop-StaleReplayProcessesInDirectory -Directory $sandboxDir

    if ((Test-Path -LiteralPath $sandboxDir) -and -not $ReuseSandbox) {
        Remove-Item -LiteralPath $sandboxDir -Recurse -Force
    }
    New-Item -ItemType Directory -Path $sandboxDir -Force | Out-Null

    if (-not $SkipExecutableCopy) {
        if (-not (Test-Path -LiteralPath $Config.Exe)) {
            throw "Built executable not found: $($Config.Exe)"
        }

        $sourceDir = Split-Path $Config.Exe -Parent
        $sandboxExe = Join-Path $sandboxDir (Split-Path $Config.Exe -Leaf)

        Copy-Item -LiteralPath $Config.Exe -Destination $sandboxExe -Force
        Get-RegressionRuntimeLibraries -Directory $sourceDir | Copy-Item -Destination $sandboxDir -Force
        if ($Sanitizer -eq 'address') {
            Get-ChildItem -LiteralPath $sourceDir -File -Filter '*.pdb' |
                Where-Object { $_.BaseName -eq [IO.Path]::GetFileNameWithoutExtension($Config.Exe) } |
                Copy-Item -Destination $sandboxDir -Force
        }
    }

    Write-ReplayConfig -Path (Join-Path $sandboxDir 'descent.cfg') -Header $Header

    $nativeHome = $null
    $profileDirectory = $null
    if (-not (Test-RegressionWindowsHost)) {
        # PhysFS searches HOME, not cwd; reuse engine staging without reusing a pilot
        $nativeHome = Join-Path $sandboxDir ('home-' + [guid]::NewGuid().ToString('N'))
        $profileDirectory = Get-NativeReplayProfileDirectory -HomeDirectory $nativeHome -GameName $Config.Name
        New-Item -ItemType Directory -Path $profileDirectory -Force | Out-Null
        Write-ReplayConfig -Path (Join-Path $profileDirectory 'descent.cfg') -Header $Header
    }

    return @{
        Directory = $sandboxDir
        Exe = $sandboxExe
        Home = $nativeHome
        ProfileDirectory = $profileDirectory
    }
}

function Test-CanUseHeadlessConsoleRunner {
    param(
        [string]$ResolvedGame,
        [hashtable]$Header,
        [hashtable]$LaunchMode,
        [string]$Pilot,
        [switch]$D1InD2
    )

    if ($D1InD2) {
        return $false
    }
    if ($Pilot) {
        return $false
    }
    if ($ResolvedGame -notin @('d1', 'd2')) {
        return $false
    }
    if ($LaunchMode.Name -ne 'accelerated') {
        return $false
    }
    if (-not $Header.ContainsKey('start_mode') -or [string]$Header.start_mode -notin @('save_checkpoint', 'new_level')) {
        return $false
    }

    # An explicitly selected console is built/validated below; never fall back
    if ($Runner -eq 'headless-console') { return $true }
    # Explicit full-game binaries keep their requested backend
    if ($ExecutablePath) { return $false }
    $headlessExe = Get-HeadlessConsoleExe -GameName $ResolvedGame
    return $headlessExe -and (Test-Path -LiteralPath $headlessExe)
}

function Resolve-ReplayRunnerSelection {
    param(
        [string]$RequestedRunner,
        [string]$ResolvedGame,
        [hashtable]$Header,
        [hashtable]$LaunchMode,
        [string]$Pilot,
        [switch]$NoRender,
        [switch]$PreferHeadlessConsole,
        [switch]$D1InD2
    )

    $headlessAvailable = Test-CanUseHeadlessConsoleRunner -ResolvedGame $ResolvedGame -Header $Header -LaunchMode $LaunchMode -Pilot $Pilot -D1InD2:$D1InD2

    switch ($RequestedRunner) {
        'visual' {
            if ($NoRender) {
                throw '-Runner visual cannot be combined with -NoRender'
            }
            if ($PreferHeadlessConsole) {
                throw '-Runner visual cannot be combined with -PreferHeadlessConsole'
            }
            return @{
                UseHeadlessConsole = $false
                UseNoRender = $false
                Name = 'visual-windowed'
                Description = 'full game binary with normal window, event, and render path'
                Selection = 'explicit'
            }
        }
        'windowed-no-present' {
            if ($PreferHeadlessConsole) {
                throw '-Runner windowed-no-present cannot be combined with -PreferHeadlessConsole'
            }
            return @{
                UseHeadlessConsole = $false
                UseNoRender = $true
                Name = 'fast-windowed-no-present'
                Description = 'full game binary with draw/present bypassed via -inputdemo-norender'
                Selection = 'explicit'
            }
        }
        'headless-console' {
            if ($D1InD2) {
                throw '-Runner headless-console cannot be combined with -D1InD2'
            }
            if ($NoRender) {
                throw '-Runner headless-console cannot be combined with -NoRender'
            }
            if (-not $headlessAvailable) {
                throw '-Runner headless-console is unavailable for this replay (requires native d1/d2 accelerated new-level or checkpoint replay without a pilot)'
            }
            return @{
                UseHeadlessConsole = $true
                UseNoRender = $false
                Name = 'fast-headless-console'
                Description = 'headless replay binary with dedicated console main'
                Selection = 'explicit'
            }
        }
        'fast' {
            if ($headlessAvailable -and -not $NoRender) {
                return @{
                    UseHeadlessConsole = $true
                    UseNoRender = $false
                    Name = 'fast-headless-console'
                    Description = 'headless replay binary with dedicated console main'
                    Selection = 'explicit'
                }
            }
            return @{
                UseHeadlessConsole = $false
                UseNoRender = $true
                Name = 'fast-windowed-no-present'
                Description = 'full game binary with draw/present bypassed via -inputdemo-norender'
                Selection = 'explicit'
            }
        }
        'auto' {
            if ($NoRender) {
                return @{
                    UseHeadlessConsole = $false
                    UseNoRender = $true
                    Name = 'fast-windowed-no-present'
                    Description = 'legacy -NoRender selection'
                    Selection = 'legacy'
                }
            }
            if ($PreferHeadlessConsole -and $headlessAvailable) {
                return @{
                    UseHeadlessConsole = $true
                    UseNoRender = $false
                    Name = 'fast-headless-console'
                    Description = 'legacy -PreferHeadlessConsole selection'
                    Selection = 'legacy'
                }
            }
            return @{
                UseHeadlessConsole = $false
                UseNoRender = $false
                Name = 'visual-windowed'
                Description = 'default visual replay path using the full game binary'
                Selection = 'auto-default'
            }
        }
    }

    throw "Unsupported runner selection: $RequestedRunner"
}

function Get-HeadlessConsoleLaunchArguments {
    param(
        [string]$ResolvedDataDir,
        [string]$ResolvedDemoPath,
        [string]$ActualResultPath,
        [string]$ResolvedStateLogPath,
        [string]$ResolvedRngLogPath,
        [switch]$ReplayDebugLog,
        [int]$HeadlessConsoleOutput
    )

    $launchParameters = @(
        '-hogdir', $ResolvedDataDir,
        '-inputdemo-replay', $ResolvedDemoPath,
        '-inputdemo-actual-result', $ActualResultPath
    )
    if ($ExtraDir) { $launchParameters += @('-extra-dir', (Resolve-Path -LiteralPath $ExtraDir).Path) }
    if ($resolvedStateLogPath) {
        $launchParameters += @('-inputdemo-state-log', $ResolvedStateLogPath)
    }
    if ($ResolvedRngLogPath) {
        $launchParameters += @('-inputdemo-rng-trace', $ResolvedRngLogPath)
    }
    if ($ReplayDebugLog) {
        $launchParameters += @('-inputdemo-debug-log', '-safelog')
    }
    $launchParameters += @('-headless-console-output', [string]$HeadlessConsoleOutput)
    return $launchParameters
}

function Read-NumberedChoice {
    param(
        [string]$Prompt,
        [int]$OptionCount,
        [int]$DefaultChoice = 1,
        [switch]$AllowCancel
    )

    while ($true) {
        $choice = Read-Host $Prompt
        if ($AllowCancel -and $choice.Trim() -ieq 'q') {
            return 0
        }
        if ([string]::IsNullOrWhiteSpace($choice)) {
            return $DefaultChoice
        }

        $selected = 0
        if ([int]::TryParse($choice, [ref]$selected) -and $selected -ge 1 -and $selected -le $OptionCount) {
            return $selected
        }

        if ($OptionCount -eq 2) {
            Write-Host 'Enter 1 or 2'
        } else {
            Write-Host "Enter a number between 1 and $OptionCount"
        }
    }
}

function Get-RunnerPromptDefaults {
    param(
        [string]$RequestedRunner,
        [string]$RequestedMode,
        [string]$RequestedProfile
    )

    $effectiveMode = $RequestedMode
    $effectiveProfile = $RequestedProfile

    if ($RequestedRunner -eq 'headless-console') {
        if ($effectiveMode -eq 'prompt') {
            $effectiveMode = 'accelerated'
        }
        if ($effectiveProfile -eq 'auto') {
            $effectiveProfile = 'default'
        }
    }

    return @{
        Mode = $effectiveMode
        RenderProfile = $effectiveProfile
    }
}

function Get-LaunchMode {
    param(
        [string]$RequestedMode,
        [string]$Path,
        [hashtable]$Config
    )

    $realTimeFps = Get-DemoApproximateReplayFps -Path $Path -MaxFps $Config.MaxFps

    if ($RequestedMode -eq 'prompt') {
        Write-Host ''
        Write-Host 'Replay mode:'
        Write-Host "  [1] Real time     maxfps=$realTimeFps"
        Write-Host "  [2] Accelerated   maxfps=$($Config.MaxFps) + -nonicefps"
        while ($RequestedMode -eq 'prompt') {
            $choice = Read-NumberedChoice -Prompt 'Choose replay mode (1 or 2)' -OptionCount 2
            switch ($choice) {
                1 { $RequestedMode = 'realtime' }
                2 { $RequestedMode = 'accelerated' }
            }
        }
    }

    if ($RequestedMode -eq 'realtime') {
        return @{
            Name = 'realtime'
            MaxFps = $realTimeFps
            ExtraArgs = @()
        }
    }

    return @{
        Name = 'accelerated'
        MaxFps = $Config.MaxFps
        ExtraArgs = @('-nonicefps')
    }
}

function Get-RenderProfile {
    param(
        [string]$RequestedProfile,
        [string]$RequestedMode
    )

    if ($RequestedProfile -eq 'auto' -and $RequestedMode -eq 'prompt') {
        Write-Host ''
        Write-Host 'Render profile:'
        Write-Host '  [1] Default                  baseline OpenGL path'
        Write-Host '  [2] Legacy texmerge          adds -gl_oldtexmerge'
        Write-Host '  [3] Compat texture formats   disables legacy 4-bit/2-bit internal formats'
        Write-Host '  [4] Lowres assets            adds -lowresgraphics'
        while ($RequestedProfile -eq 'auto') {
            $choice = Read-NumberedChoice -Prompt 'Choose render profile (1-4)' -OptionCount 4
            switch ($choice) {
                1 { $RequestedProfile = 'default' }
                2 { $RequestedProfile = 'legacy-texmerge' }
                3 { $RequestedProfile = 'compat-texture-formats' }
                4 { $RequestedProfile = 'lowres-assets' }
            }
        }
    }

    if ($RequestedProfile -eq 'auto') {
        $RequestedProfile = 'default'
    }

    switch ($RequestedProfile) {
        'default' {
            return @{
                Name = 'default'
                Description = 'baseline OpenGL path'
                ExtraArgs = @()
            }
        }
        'legacy-texmerge' {
            return @{
                Name = 'legacy-texmerge'
                Description = 'forces legacy texmerge path'
                ExtraArgs = @('-gl_oldtexmerge')
            }
        }
        'compat-texture-formats' {
            return @{
                Name = 'compat-texture-formats'
                Description = 'disables legacy internal texture formats'
                ExtraArgs = @(
                    '-gl_intensity4_ok', '0',
                    '-gl_luminance4_alpha4_ok', '0',
                    '-gl_rgba2_ok', '0'
                )
            }
        }
        'lowres-assets' {
            return @{
                Name = 'lowres-assets'
                Description = 'forces lowres graphics pack'
                ExtraArgs = @('-lowresgraphics')
            }
        }
    }

    throw "Unsupported render profile: $RequestedProfile"
}

function Get-LaunchArguments {
    param(
        [hashtable]$Config,
        [string]$ResolvedDataDir,
        [string]$ResolvedDemoPath,
        [string]$ActualResultPath,
        [hashtable]$LaunchMode,
        [hashtable]$RenderProfileSelection,
        [string]$Pilot,
        [switch]$NoRender,
        [switch]$ShowReplayRobotLabels,
        [switch]$ReplayDebugLog,
        [switch]$D1InD2,
        [switch]$D1InD2StartFromLevel,
        [switch]$ExitAfterReplay,
        [string]$ResolvedStateLogPath,
        [string]$ResolvedRngLogPath
    )

    $launchParameters = @(
        '-hogdir', $ResolvedDataDir,
        '-window',
        $Config.TitleArg,
        '-nomusic',
        '-nosound',
        '-maxfps', [string]$LaunchMode.MaxFps,
        '-inputdemo-replay', $ResolvedDemoPath,
        '-inputdemo-actual-result', $ActualResultPath
    )
    if ($LaunchMode.ExtraArgs.Count -gt 0) {
        $launchParameters += $LaunchMode.ExtraArgs
    }
    if ($ExtraDir) { $launchParameters += @('-extra-dir', (Resolve-Path -LiteralPath $ExtraDir).Path) }
    if ($RenderProfileSelection.ExtraArgs.Count -gt 0) {
        $launchParameters += $RenderProfileSelection.ExtraArgs
    }
    if ($NoRender) {
        $launchParameters += '-inputdemo-norender'
    }
    if ($Pilot) {
        $launchParameters += @('-pilot', $Pilot)
    }
    if ($ShowReplayRobotLabels) {
        $launchParameters += '-inputdemo-replay-labels'
    }
    if ($ReplayDebugLog) {
        # The wrapper can stop the process after its result, before buffered logs flush
        $launchParameters += @('-inputdemo-debug-log', '-safelog')
    }
    if ($Config.ContainsKey('D1Mission') -and $Config.D1Mission) {
        $launchParameters += '-d1'
    }
    if ($D1InD2) {
        $launchParameters += @('-d1', '-inputdemo-d1-in-d2')
    }
    if ($D1InD2StartFromLevel) {
        $launchParameters += '-inputdemo-d1-in-d2-start-from-level'
    }
    if ($ExitAfterReplay) { $launchParameters += '-inputdemo-exit' }
    if ($ResolvedStateLogPath) {
        $launchParameters += @('-inputdemo-state-log', $ResolvedStateLogPath)
    }
    if ($resolvedRngLogPath) {
        $launchParameters += @('-inputdemo-rng-trace', $ResolvedRngLogPath)
    }
    return $launchParameters
}

function Get-QuotedArgumentString {
    param([string[]]$Arguments)

    return (($Arguments | ForEach-Object {
                if ($_ -match '[\s"]') {
                    '"' + ($_ -replace '"', '\"') + '"'
                } else {
                    $_
                }
            }) -join ' ')
}

function Get-DemoCandidates {
    param(
        [string]$RequestedRoot,
        [ValidateSet('all', 'd1', 'd2')][string]$RecordedGame = 'all'
    )

    $items = New-Object System.Collections.Generic.List[object]

    foreach ($root in (Get-SearchRoots -RequestedRoot $RequestedRoot)) {
        foreach ($file in (Get-ChildItem -LiteralPath $root -Recurse -Filter '*.dximdemo' -File -ErrorAction SilentlyContinue)) {
            $header = Get-DemoHeader -Path $file.FullName
            $fixture = Get-InputDemoFixtureInfo -RepoRoot $repoRoot -Path $file.FullName
            if ($D1InD2 -and $fixture -and $fixture.NativeOnly) { continue }
            if ($RecordedGame -ne 'all' -and $header.game -ne $RecordedGame) {
                continue
            }
            $items.Add([pscustomobject]@{
                    Path = $file.FullName
                    Fixture = $fixture
                    HasAssetFingerprint = ($header.ContainsKey('asset_fingerprints') -and $header.asset_fingerprints.status -eq 'complete')
                    Version = if ($header.ContainsKey('version')) { [int]$header.version } else { 0 }
                    RelativePath = Get-RelativeRepoPath -Path $file.FullName
                    Game = if ($header.ContainsKey('game')) { [string]$header.game } else { '?' }
                    Mission = if ($header.ContainsKey('mission')) { [string]$header.mission } else { '?' }
                    Level = if ($header.ContainsKey('level')) { [int]$header.level } else { 0 }
                    StartMode = if ($header.ContainsKey('start_mode')) { [string]$header.start_mode } else { '?' }
                    FrameCount = if ($header.ContainsKey('frame_count')) { [int]$header.frame_count } else { 0 }
                    SizeKb = [Math]::Round($file.Length / 1KB, 1)
                    Modified = $file.LastWriteTime
                })
        }
    }

    # Keep existing recordings in their original newest-first order and append
    # tracked fixtures by path so a checkout's timestamps do not shuffle the menu
    $items | Where-Object { -not $_.Fixture } | Sort-Object -Property Modified, RelativePath -Descending
    $items | Where-Object Fixture | Sort-Object -Property RelativePath
}

function Show-DemoCandidates {
    param([object[]]$Candidates)

    if (-not $Candidates -or $Candidates.Count -eq 0) {
        Write-Host 'No .dximdemo files found'
        return
    }

    for ($i = 0; $i -lt $Candidates.Count; $i++) {
        $item = $Candidates[$i]
        $formatArgs = @(
            ($i + 1)
            $item.Game
            $item.Mission
            $item.Level
            $item.StartMode
            $item.FrameCount
            $item.SizeKb
            $item.RelativePath
        )
        $line = '[{0}] {1} {2} lvl={3} {4} fr={5} {6}KB {7}' -f $formatArgs
        if ($item.Fixture) {
            $line += ' [public fixture' + $(if ($item.Fixture.NativeOnly) { '; native only' }) + ']'
        }
        if (-not $item.HasAssetFingerprint) { $line += ' [assets unverified]' }
        if ($item.Version -lt 5) { $line += " [legacy format $($item.Version)]" }
        Write-Host $line
        if ($D1InD2 -and $item.Fixture) { Write-Host "      $($item.Fixture.ImportedNote)" -ForegroundColor Yellow }
    }
}

function Select-DemoCandidate {
    param([object[]]$Candidates, [switch]$AllowCancel)

    if (-not $Candidates -or $Candidates.Count -eq 0) {
        throw 'No .dximdemo files are available to replay'
    }

    Show-DemoCandidates -Candidates $Candidates
    $prompt = if ($AllowCancel) { 'Choose demo number (Q to cancel)' } else { 'Choose demo number' }
    $index = Read-NumberedChoice -Prompt $prompt -OptionCount $Candidates.Count -AllowCancel:$AllowCancel
    if ($index -eq 0) { return $null }
    return $Candidates[$index - 1]
}

function ConvertTo-DeepHashtableClone {
    param([hashtable]$Value)

    return ConvertFrom-CompatibleJsonHashtable -Json ($Value | ConvertTo-Json -Depth 20)
}

function Normalize-ExpectedResult {
    param(
        [hashtable]$Expected,
        [hashtable]$Header,
        [hashtable]$Checkpoint
    )

    $normalized = ConvertTo-DeepHashtableClone -Value $Expected
    if ($Header.ContainsKey('start_mode') -and $Header.start_mode -eq 'save_checkpoint' -and
        $normalized.ContainsKey('gt') -and $Checkpoint -and $Checkpoint.ContainsKey('start_gt')) {
        $normalized.gt = [int64]$normalized.gt - [int64]$Checkpoint.start_gt
    }
    return $normalized
}

function Normalize-D1InD2ExpectedResult {
    param(
        [hashtable]$Expected,
        [hashtable]$Header
    )

    if ($Header.game -cne 'd1') { throw 'Imported comparison requires a D1 recording' }
    $nativeMission = [string]$Header.mission
    $importedMission = if ($nativeMission -cin @('', 'd1', 'descent')) { 'descent' } else { $nativeMission }
    if ($Expected.game -ceq 'd1') {
        if ($Expected.mission -cne $nativeMission) { throw 'Native reference mission does not match the recording' }
    } elseif ($Expected.game -ceq 'd2') {
        if ($Expected.mission -cne $importedMission) { throw 'Imported reference mission does not match the recording' }
    } else {
        throw 'Reference result has an unexpected engine identity'
    }
    $normalized = ConvertTo-DeepHashtableClone -Value $Expected
    $normalized.game = 'd2'
    $normalized.mission = $importedMission
    return $normalized
}

function Get-TerminalExitExpectedSubset {
    param(
        [hashtable]$Expected,
        [hashtable]$Actual
    )

    $subset = [ordered]@{}
    foreach ($key in @('version', 'game', 'mission', 'level', 'difficulty', 'frame_count', 'game_time64')) {
        if ($Expected.ContainsKey($key)) {
            $subset[$key] = $Expected[$key]
        }
    }
    if ($Expected.ContainsKey('terminal_exit')) {
        $subset.terminal_exit = $Expected.terminal_exit
    } elseif ($Actual.ContainsKey('terminal_exit')) {
        $subset.terminal_exit = $Actual.terminal_exit
    }
    foreach ($key in @('player0', 'position')) {
        if ($Actual.ContainsKey($key)) {
            $subset[$key] = ConvertTo-DeepHashtableClone -Value $Actual[$key]
        }
    }
    if ($Expected.ContainsKey('level_summary')) {
        $subset.level_summary = ConvertTo-DeepHashtableClone -Value $Expected.level_summary
        if ($Actual.ContainsKey('level_summary') -and $Actual.level_summary -is [System.Collections.IDictionary] -and
            $Actual.level_summary.Contains('endlevel_completed')) {
            $subset.level_summary.endlevel_completed = $Actual.level_summary.endlevel_completed
        }
    }
    return $subset
}

function Format-CompareValue {
    param([object]$Value)

    if ($null -eq $Value) {
        return '<null>'
    }
    if ($Value -is [System.Collections.IDictionary] -or ($Value -is [System.Collections.IList] -and -not ($Value -is [string]))) {
        return ($Value | ConvertTo-Json -Compress -Depth 10)
    }
    return [string]$Value
}

function Compare-JsonDiff {
    param(
        [object]$Expected,
        [object]$Actual,
        [string]$Path = 'result'
    )

    $diffs = New-Object System.Collections.Generic.List[string]

    if ($Expected -is [System.Collections.IDictionary]) {
        if (-not ($Actual -is [System.Collections.IDictionary])) {
            $diffs.Add("${Path}: expected object, actual $(Format-CompareValue -Value $Actual)")
            return $diffs
        }
        foreach ($key in $Expected.Keys) {
            if (-not $Actual.Contains($key)) {
                $diffs.Add("${Path}.${key}: missing from actual result")
            }
        }
        foreach ($key in $Actual.Keys) {
            if (-not $Expected.Contains($key)) {
                $diffs.Add("${Path}.${key}: extra in actual result = $(Format-CompareValue -Value $Actual[$key])")
            }
        }
        foreach ($key in $Expected.Keys) {
            if (-not $Actual.Contains($key)) {
                continue
            }
            $nested = Compare-JsonDiff -Expected $Expected[$key] -Actual $Actual[$key] -Path "${Path}.${key}"
            foreach ($line in $nested) {
                $diffs.Add($line)
            }
        }
        return $diffs
    }

    if ($Expected -is [System.Collections.IList] -and -not ($Expected -is [string])) {
        if (-not ($Actual -is [System.Collections.IList])) {
            $diffs.Add("${Path}: expected array, actual $(Format-CompareValue -Value $Actual)")
            return $diffs
        }
        if ($Expected.Count -ne $Actual.Count) {
            $diffs.Add("${Path}: expected array length $($Expected.Count), actual $($Actual.Count)")
        }
        $maxShared = [Math]::Min($Expected.Count, $Actual.Count)
        for ($i = 0; $i -lt $maxShared; $i++) {
            $nested = Compare-JsonDiff -Expected $Expected[$i] -Actual $Actual[$i] -Path "${Path}[$i]"
            foreach ($line in $nested) {
                $diffs.Add($line)
            }
        }
        return $diffs
    }

    if ($Expected -ne $Actual) {
        $diffs.Add("${Path}: expected $(Format-CompareValue -Value $Expected), actual $(Format-CompareValue -Value $Actual)")
    }

    return $diffs
}

function Read-JsonFileAsHashtable {
    param([string]$Path)

    return ConvertFrom-CompatibleJsonHashtable -Json ([System.IO.File]::ReadAllText($Path))
}

function Get-TextFileLinesWithRetry {
    param(
        [string]$Path,
        [int]$RetryCount = 20,
        [int]$RetryDelayMs = 100
    )

    for ($attempt = 0; $attempt -lt $RetryCount; $attempt++) {
        try {
            $stream = [System.IO.File]::Open($Path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
            try {
                $reader = [System.IO.StreamReader]::new($stream)
                try {
                    $lines = New-Object System.Collections.Generic.List[string]
                    while ($null -ne ($line = $reader.ReadLine())) {
                        $lines.Add($line)
                    }
                    return $lines.ToArray()
                } finally {
                    $reader.Dispose()
                }
            } finally {
                $stream.Dispose()
            }
        } catch [System.IO.IOException] {
            if ($attempt -ge ($RetryCount - 1)) {
                throw
            }
            [System.Threading.Thread]::Sleep($RetryDelayMs)
        }
    }
}

function Test-ReplayUsedTerminalExitSubset {
    param(
        [string]$SandboxDirectory,
        [hashtable]$Expected,
        [hashtable]$Actual
    )

    $gamelogPath = Join-Path $SandboxDirectory 'gamelog.txt'
    if (Test-Path -LiteralPath $gamelogPath) {
        foreach ($line in Get-TextFileLinesWithRetry -Path $gamelogPath) {
            if ($line.Contains('Input demo replay level-exit:') -or $line.Contains('Input demo replay mine-exit:')) {
                return $true
            }
        }
    }

    if (-not $Expected -or -not $Actual) {
        return $false
    }

    $expectedTerminalExit = if ($Expected.ContainsKey('terminal_exit')) { [string]$Expected.terminal_exit } else { $null }
    $actualTerminalExit = if ($Actual.ContainsKey('terminal_exit')) { [string]$Actual.terminal_exit } else { $null }
    foreach ($terminalExit in @($expectedTerminalExit, $actualTerminalExit)) {
        if ($terminalExit -ne 'level_exit' -and $terminalExit -ne 'mine_exit') {
            continue
        }
        $terminalExitExpected = Get-TerminalExitExpectedSubset -Expected $Expected -Actual $Actual
        $terminalExitDiffs = Compare-JsonDiff -Expected $terminalExitExpected -Actual $Actual
        return ($terminalExitDiffs.Count -eq 0)
    }

    if (-not ($Expected.ContainsKey('level_summary') -and $Expected.level_summary -is [System.Collections.IDictionary])) {
        return $false
    }
    if (-not ($Actual.ContainsKey('level_summary') -and $Actual.level_summary -is [System.Collections.IDictionary])) {
        return $false
    }
    if (-not ($Expected.level_summary.Contains('endlevel_completed') -and $Actual.level_summary.Contains('endlevel_completed'))) {
        return $false
    }
    if ([bool]$Expected.level_summary.endlevel_completed -or -not [bool]$Actual.level_summary.endlevel_completed) {
        return $false
    }

    $rawDiffs = Compare-JsonDiff -Expected $Expected -Actual $Actual
    if ($rawDiffs.Count -eq 0) {
        return $false
    }
    foreach ($diff in $rawDiffs) {
        $separator = $diff.IndexOf(':')
        if ($separator -lt 0) {
            return $false
        }
        $path = $diff.Substring(0, $separator)
        if ($path -eq 'result.level_summary.endlevel_completed') {
            continue
        }
        if ($path -eq 'result.player0' -or $path.StartsWith('result.player0.')) {
            continue
        }
        if ($path -eq 'result.position' -or $path.StartsWith('result.position.')) {
            continue
        }
        return $false
    }

    $terminalExitExpected = Get-TerminalExitExpectedSubset -Expected $Expected -Actual $Actual
    $terminalExitDiffs = Compare-JsonDiff -Expected $terminalExitExpected -Actual $Actual
    return ($terminalExitDiffs.Count -eq 0)
}

function Wait-ForReplayResult {
    param(
        [System.Diagnostics.Process]$Process,
        [string]$ActualResultPath,
        [int]$TimeoutSeconds
    )

    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    $nextSpaceCheck = [DateTime]::MinValue
    while ([DateTime]::UtcNow -lt $deadline) {
        if ([DateTime]::UtcNow -ge $nextSpaceCheck) {
            Assert-OutputDiskSpace -Paths $script:replayOutputPaths -MinimumFreeGB $MinimumFreeSpaceGB
            $nextSpaceCheck = [DateTime]::UtcNow.AddSeconds(1)
        }
        # Observe exit before checking the file: the final write can race this poll
        $exited = $Process.HasExited
        if (Test-Path -LiteralPath $ActualResultPath) {
            return @{ ResultReady = $true; Exited = $exited; ExitCode = if ($exited) { $Process.ExitCode } else { $null } }
        }
        if ($exited) {
            return @{ ResultReady = $false; Exited = $true; ExitCode = $Process.ExitCode }
        }
        Start-Sleep -Milliseconds 100
    }

    $exited = $Process.HasExited
    return @{ ResultReady = (Test-Path -LiteralPath $ActualResultPath); Exited = $exited; ExitCode = if ($exited) { $Process.ExitCode } else { $null } }
}

if ($Interactive) {
    $engineChoice = Select-InputDemoReplayEngine
    if ($engineChoice -eq 'cancel') { exit 0 }
    $D1InD2 = $engineChoice -eq 'd1-in-d2'
    $Game = if ($D1InD2) { 'd2' } else { $engineChoice }
}

$candidateList = @()
if (-not $DemoPath -or $ListOnly) {
    $candidateGame = if ($D1InD2) { 'd1' } elseif ($Game -ne 'auto') { $Game } else { 'all' }
    $candidateList = @(Get-DemoCandidates -RequestedRoot $SearchRoot -RecordedGame $candidateGame)
}
if ($ListOnly) {
    Show-DemoCandidates -Candidates $candidateList
    exit 0
}

$selectedDemo = $null
if ($DemoPath) {
    if (-not (Test-Path -LiteralPath $DemoPath -PathType Leaf)) {
        throw "Demo file not found: $DemoPath"
    }
    $resolvedDemoPath = (Resolve-Path -LiteralPath $DemoPath).Path
} else {
    $selectedDemo = Select-DemoCandidate -Candidates $candidateList -AllowCancel:$Interactive
    if (-not $selectedDemo) { exit 0 }
    $resolvedDemoPath = $selectedDemo.Path
}

if ($Interactive) {
    $displayChoice = Select-InputDemoReplayDisplay
    if ($displayChoice -eq 'cancel') { exit 0 }
    $Runner = if ($displayChoice -eq 'headed') { 'visual' } elseif ($D1InD2) { 'windowed-no-present' } else { 'headless-console' }
    $Mode = if ($displayChoice -eq 'headed') { 'realtime' } else { 'accelerated' }
    $RenderProfile = 'default'
    $ReplayRobotLabels = 'hide'
    $NoRender = $false
    $PreferHeadlessConsole = $false
}

$header = Get-DemoHeader -Path $resolvedDemoPath
$recordedGame = Resolve-DemoGame -Header $header -RequestedGame 'auto'
$assetInfo = Invoke-InputDemoAssetCheck -RepoRoot $repoRoot -Command inspect -Paths @($resolvedDemoPath)
if ($assetInfo.mode -eq 'd1_in_d2') { $D1Mission = $true }
if ($D1Mission -and ($D1InD2 -or $recordedGame -ne 'd2' -or $Game -eq 'd1')) {
    throw '-D1Mission requires a D2 recording replayed in D2 without translation'
}
if ($assetInfo.shareware_game) {
    if ($PSBoundParameters.ContainsKey('DataEdition') -and $DataEdition -ne 'shareware') {
        throw 'Recorded asset fingerprints require shareware data'
    }
    $DataEdition = 'shareware'
}
$fixtureInfo = Get-InputDemoFixtureInfo -RepoRoot $repoRoot -Path $resolvedDemoPath
$useComparisonPilot = $false
if ($fixtureInfo) {
    if ($D1InD2 -and $fixtureInfo.NativeOnly) {
        throw 'All-weapons compact recordings are qualified only in their native engine; imported live capture does not qualify imported replay'
    }
    if (-not $D1InD2 -and $Game -ne 'auto' -and $Game -ne $recordedGame) {
        throw "This fixture was recorded in $recordedGame; select that engine (or -D1InD2 for supported D1 diagnostics)"
    }
    if ($D1InD2) {
        Write-Warning $fixtureInfo.ImportedNote
        if (-not $Pilot -and $header.ContainsKey('view_projection') -and $header.view_projection.missile_view_enabled -eq 0) {
            $Pilot = 'd1match'
            $useComparisonPilot = $true
        }
    }
    Write-Host 'Public fixture: playback compares the terminal summary, not the separate full-state/detail oracles'
}
if ($assetInfo.status -ne 'complete' -and -not $AllowUnverifiedAssets -and -not $ResolveDataDirOnly) {
    throw 'UNVERIFIED recording assets: record a fresh demo, or explicitly opt in with -AllowUnverifiedAssets'
}
if (-not $header.ContainsKey('version') -or [int]$header.version -lt 5) {
    if (-not $ExecutablePath) {
        throw 'Legacy input-demo format is unsupported by the current engine; convert with verified capture/oracle checks where supported, or record a fresh format-5 capture'
    }
    Write-Warning 'Legacy input-demo format: preserved unchanged; the current engine requires format 5. Convert with the verified public-corpus converter where supported, or record again'
}
if ($D1InD2) {
    if ($Game -eq 'd1') {
        throw '-D1InD2 runs the D2 executable; use -Game auto or -Game d2'
    }
    if ($recordedGame -ne 'd1') {
        throw "-D1InD2 requires a D1 recording, but this demo is '$recordedGame'"
    }
    if ($PreferHeadlessConsole) {
        throw '-D1InD2 cannot be combined with -PreferHeadlessConsole'
    }
    $resolvedGame = 'd2'
    $config = Get-D1InD2GameConfig
    if ($Runner -eq 'auto') {
        $Runner = if ($fixtureInfo -and -not $NoRender) { 'visual' } else { 'windowed-no-present' }
    }
} else {
    if ($D1InD2StartFromLevel) {
        throw '-D1InD2StartFromLevel requires -D1InD2'
    }
    $resolvedGame = Resolve-DemoGame -Header $header -RequestedGame $Game
    $config = if ($D1Mission) { Get-D1InD2GameConfig } else { Get-GameConfig -Name $resolvedGame }
    $config.D1Mission = [bool]$D1Mission
}
# Explicit data roots may include a recorded custom mission or companion assets
# The common fingerprint verifier checks every recorded dependency below
$resolvedDataDir = if ($DataDir -and $assetInfo.status -eq 'complete' -and (Test-Path -LiteralPath $DataDir -PathType Container)) {
    (Resolve-Path -LiteralPath $DataDir).Path
} else {
    Resolve-DataDir -Config $config -RequestedDataDir $DataDir
}
if ($Interactive -and -not $resolvedDataDir) { exit 0 }
if ($StrictComparison -and ($SkipExpectedChecks -or $AllowMissingActualResult -or $D1InD2StartFromLevel)) {
    throw 'Strict comparison requires the unchanged start state, an actual result and enabled comparisons'
}
if ($ResolveDataDirOnly) {
    if ($D1InD2) {
        Write-Host "Resolved d1-in-d2 data dir: $resolvedDataDir"
    } else {
        Write-Host "Resolved $resolvedGame data dir: $resolvedDataDir"
    }
    exit 0
}
$assetCheck = Invoke-InputDemoAssetCheck -RepoRoot $repoRoot -Command verify -Paths @($resolvedDemoPath) -DataDir $resolvedDataDir -ExtraDir $ExtraDir -Game $resolvedGame -D1InD2:$D1InD2 -AllowUnverifiedAssets:$AllowUnverifiedAssets
if ($assetCheck.status -eq 'unverified') { Write-Warning 'UNVERIFIED recording assets: explicit historical playback opt-in; this run is not verified shareware coverage' }
$runnerPromptDefaults = Get-RunnerPromptDefaults -RequestedRunner $Runner -RequestedMode $Mode -RequestedProfile $RenderProfile
$renderProfileSelection = Get-RenderProfile -RequestedProfile $runnerPromptDefaults.RenderProfile -RequestedMode $runnerPromptDefaults.Mode
$launchMode = Get-LaunchMode -RequestedMode $runnerPromptDefaults.Mode -Path $resolvedDemoPath -Config $config
if ($Interactive -and $Mode -eq 'realtime' -and -not $PSBoundParameters.ContainsKey('TimeoutSeconds')) {
    # Allow the recording's viewing time plus startup/result handling
    $TimeoutSeconds = [Math]::Max($TimeoutSeconds, [Math]::Ceiling($header.frame_count / $launchMode.MaxFps) + 120)
}
$shouldCompareStateTrace = $TraceState -or $CompareStateTrace
$shouldCompareRngTrace = $TraceRng -or $CompareRngTrace
$resolvedStateLogPath = $null
$resolvedRngLogPath = $null
if ($StateLogPath -or $TraceState -or $CompareStateTrace) {
    if ($StateLogPath) {
        $resolvedStateLogPath = Resolve-AbsolutePath -Path $StateLogPath
    } else {
        $resolvedStateLogPath = Join-Path (Join-Path $repoRoot 'temp\input_demo_state_traces') ([System.IO.Path]::GetFileNameWithoutExtension($resolvedDemoPath) + '.actual_state.jsonl.gz')
        $resolvedStateLogPath = [System.IO.Path]::GetFullPath($resolvedStateLogPath)
    }
    $stateLogDirectory = Split-Path -Path $resolvedStateLogPath -Parent
    if ($stateLogDirectory -and -not (Test-Path -LiteralPath $stateLogDirectory)) {
        New-Item -ItemType Directory -Path $stateLogDirectory -Force | Out-Null
    }
}
if ($RngLogPath -or $TraceRng -or $CompareRngTrace) {
    if ($RngLogPath) {
        $resolvedRngLogPath = Resolve-AbsolutePath -Path $RngLogPath
    } else {
        $resolvedRngLogPath = Join-Path (Join-Path $repoRoot 'temp\input_demo_state_traces') ([System.IO.Path]::GetFileNameWithoutExtension($resolvedDemoPath) + '.actual_rngtrace.jsonl')
        $resolvedRngLogPath = [System.IO.Path]::GetFullPath($resolvedRngLogPath)
    }
    $rngLogDirectory = Split-Path -Path $resolvedRngLogPath -Parent
    if ($rngLogDirectory -and -not (Test-Path -LiteralPath $rngLogDirectory)) {
        New-Item -ItemType Directory -Path $rngLogDirectory -Force | Out-Null
    }
}
$runnerSelection = Resolve-ReplayRunnerSelection -RequestedRunner $Runner -ResolvedGame $resolvedGame -Header $header -LaunchMode $launchMode -Pilot $Pilot -NoRender:$NoRender -PreferHeadlessConsole:$PreferHeadlessConsole -D1InD2:($D1InD2 -or $D1Mission)
$useHeadlessConsole = $runnerSelection.UseHeadlessConsole
$effectiveNoRender = $runnerSelection.UseNoRender
$headlessQuietConsole = $useHeadlessConsole -and ($HeadlessConsoleOutput -eq 1)
$interactiveReplaySelection = ($Mode -eq 'prompt') -or (-not $DemoPath)
$showReplayRobotLabels = $false
$replayRobotLabelsIgnored = $false
$canShowReplayRobotLabels = ($resolvedGame -eq 'd2') -and -not $useHeadlessConsole -and -not $effectiveNoRender

if ($canShowReplayRobotLabels) {
    switch ($ReplayRobotLabels) {
        'show' {
            $showReplayRobotLabels = $true
        }
        'hide' {
            $showReplayRobotLabels = $false
        }
        default {
            if ($interactiveReplaySelection) {
                Write-Host ''
                Write-Host 'Replay robot labels:'
                Write-Host '  [1] No'
                Write-Host '  [2] Yes'
                $showReplayRobotLabels = (Read-NumberedChoice -Prompt 'Show replay robot labels (1 or 2)' -OptionCount 2) -eq 2
            }
        }
    }
} elseif ($ReplayRobotLabels -eq 'show') {
    $replayRobotLabelsIgnored = $true
}

$headlessConsoleExe = if ($useHeadlessConsole) { Get-HeadlessConsoleExe -GameName $resolvedGame } else { $null }
if ($ExecutablePath) {
    if ($BuildBeforeRun -or $RequireFreshBuild) {
        throw 'An explicit executable cannot be combined with rebuild flags'
    }
    $explicitExe = (Resolve-Path -LiteralPath $ExecutablePath).Path
    if (-not (Test-Path -LiteralPath $explicitExe -PathType Leaf)) { throw "Executable is not a file: $ExecutablePath" }
    if ($useHeadlessConsole) { $headlessConsoleExe = $explicitExe } else { $config.Exe = $explicitExe }
} elseif ($useHeadlessConsole) {
    Ensure-InputDemoExecutable -RepoRoot $repoRoot -GameName $config.Name -ExecutablePath $headlessConsoleExe -Description 'Headless executable' -BuildBeforeRun:$BuildBeforeRun -RequireFreshBuild:$RequireFreshBuild
} else {
    Ensure-InputDemoExecutable -RepoRoot $repoRoot -GameName $config.Name -ExecutablePath $config.Exe -BuildBeforeRun:$BuildBeforeRun -RequireFreshBuild:$RequireFreshBuild
}
$sandboxName = [System.IO.Path]::GetFileNameWithoutExtension($resolvedDemoPath)
if ($SandboxSuffix) {
    $sandboxName = "${sandboxName}__${SandboxSuffix}"
}
$script:replayOutputPaths = @($outRoot, $resolvedStateLogPath, $resolvedRngLogPath, $ResultCopyPath) | Where-Object { $_ }
Assert-OutputDiskSpace -Paths $script:replayOutputPaths -MinimumFreeGB $MinimumFreeSpaceGB
$sandboxConfig = $config.Clone()
if ($useHeadlessConsole) { $sandboxConfig.Exe = $headlessConsoleExe }
# Windows PhysFS uses the executable directory for profiles, including console runs
$sandbox = New-LaunchSandbox -Config $sandboxConfig -Header $header -SandboxName $sandboxName -ReuseSandbox:$ReuseSandbox
$replaySucceeded = $false
$replayFailure = 'Replay did not complete'
$lastWindowTitle = $null
$process = $null
$launchExecutable = $null
$launchArgs = @()
$replayStopwatch = $null
$completedExitCode = $null
$forcedReplayStop = $false
try {
    $pilotUsesPlayersDirectory = $false
    if ($useComparisonPilot) {
        $profileDestination = if ($sandbox.ProfileDirectory) { $sandbox.ProfileDirectory } else { $sandbox.Directory }
        Copy-InputDemoComparisonPilot -RepoRoot $repoRoot -Destination $profileDestination
    } elseif ($sandbox.Home -and $Pilot) {
        $pilotUsesPlayersDirectory = Copy-RequestedReplayPilot -Name $Pilot -GameName $config.Name -Destination $sandbox.ProfileDirectory
    }
    $actualResultDirectory = Join-Path $sandbox.Directory 'results'
    if (-not (Test-Path -LiteralPath $actualResultDirectory)) {
        New-Item -ItemType Directory -Path $actualResultDirectory -Force | Out-Null
    }
    $actualResultPath = Join-Path $actualResultDirectory 'result.actual.json'
    $expectedResult = Get-DemoResultRecord -Path $resolvedDemoPath
    $checkpointRecord = Get-DemoCheckpointRecord -Path $resolvedDemoPath
    $normalizedExpectedResult = Normalize-ExpectedResult -Expected $expectedResult -Header $header -Checkpoint $checkpointRecord
    $launchArgs = if ($useHeadlessConsole) {
        Get-HeadlessConsoleLaunchArguments -ResolvedDataDir $resolvedDataDir -ResolvedDemoPath $resolvedDemoPath -ActualResultPath $actualResultPath -ResolvedStateLogPath $resolvedStateLogPath -ResolvedRngLogPath $resolvedRngLogPath -ReplayDebugLog:$ReplayDebugLog -HeadlessConsoleOutput $HeadlessConsoleOutput
    } else {
        Get-LaunchArguments -Config $config -ResolvedDataDir $resolvedDataDir -ResolvedDemoPath $resolvedDemoPath -ActualResultPath $actualResultPath -LaunchMode $launchMode -RenderProfileSelection $renderProfileSelection -Pilot $Pilot -NoRender:$effectiveNoRender -ShowReplayRobotLabels:$showReplayRobotLabels -ReplayDebugLog:$ReplayDebugLog -D1InD2:$D1InD2 -D1InD2StartFromLevel:$D1InD2StartFromLevel -ExitAfterReplay:($RequireCleanExit -or [bool]$fixtureInfo) -ResolvedStateLogPath $resolvedStateLogPath -ResolvedRngLogPath $resolvedRngLogPath
    }
    if ($pilotUsesPlayersDirectory) { $launchArgs += '-use_players_dir' }
    $launchExecutable = $sandbox.Exe
    $runnerName = $runnerSelection.Name
    $quotedArgs = Get-QuotedArgumentString -Arguments $launchArgs

    if (-not (Test-Path -LiteralPath $launchExecutable)) {
        throw "Built executable not found: $launchExecutable"
    }

    if (Test-Path -LiteralPath $actualResultPath) {
        Remove-Item -LiteralPath $actualResultPath -Force
    }
    if ($resolvedStateLogPath -and (Test-Path -LiteralPath $resolvedStateLogPath)) {
        Remove-Item -LiteralPath $resolvedStateLogPath -Force
    }
    if ($resolvedRngLogPath -and (Test-Path -LiteralPath $resolvedRngLogPath)) {
        Remove-Item -LiteralPath $resolvedRngLogPath -Force
    }

    if (-not $headlessQuietConsole) {
        Write-Host ''
        Write-Host "Demo: $(Get-RelativeRepoPath -Path $resolvedDemoPath)"
        Write-Host "Game: $resolvedGame"
        if ($D1InD2) {
            Write-Host 'Replay compatibility: D1 recording under D2 executable'
            if ($D1InD2StartFromLevel) {
                Write-Host 'Replay compatibility mode: start recording from level start'
            }
        }
        Write-Host "Runner: $runnerName"
        Write-Host "Runner selection: $($runnerSelection.Selection)"
        Write-Host "Replay path: $($runnerSelection.Description)"
        Write-Host "Mode: $($launchMode.Name)"
        Write-Host "Render profile: $($renderProfileSelection.Name) ($($renderProfileSelection.Description))"
        if ($canShowReplayRobotLabels) {
            Write-Host "Replay labels: $(if ($showReplayRobotLabels) { 'on' } else { 'off' })"
        } elseif ($replayRobotLabelsIgnored) {
            Write-Host 'Replay labels: ignored by this runner'
        }
        Write-Host "Replay debug log: $(if ($ReplayDebugLog) { 'on' } else { 'off' })"
        if ($useHeadlessConsole -and $renderProfileSelection.ExtraArgs.Count -gt 0) {
            Write-Host 'Render profile args: ignored by headless runner'
        }
        if ($effectiveNoRender -and -not $useHeadlessConsole) {
            Write-Host 'Render: no-present'
        }
        Write-Host "Data: $(Get-RelativeRepoPath -Path $resolvedDataDir)"
        Write-Host "Sandbox: $(Get-RelativeRepoPath -Path $sandbox.Directory)"
        if ($resolvedStateLogPath) {
            Write-Host "State trace: $(Get-RelativeRepoPath -Path $resolvedStateLogPath)"
        }
        if ($resolvedRngLogPath) {
            Write-Host "Rng trace: $(Get-RelativeRepoPath -Path $resolvedRngLogPath)"
        }
        if ($ReuseSandbox) {
            Write-Host 'Sandbox mode: reuse'
        }
        Write-Host "Command: $launchExecutable $quotedArgs"
    }

    $startInfo = New-Object System.Diagnostics.ProcessStartInfo
    $startInfo.FileName = $launchExecutable
    $startInfo.WorkingDirectory = $sandbox.Directory
    $startInfo.UseShellExecute = $false
    if ($sandbox.Home) {
        # Change only the child environment; selected pilot bytes were staged explicitly
        $startInfo.EnvironmentVariables['HOME'] = $sandbox.Home
    }
    $startInfo.RedirectStandardOutput = $false
    $startInfo.RedirectStandardError = $false
    if ($Sanitizer -eq 'address') {
        $startInfo.RedirectStandardOutput = $true
        $startInfo.RedirectStandardError = $true
        $startInfo.CreateNoWindow = $true
    }
    Set-CompatibleProcessArguments -StartInfo $startInfo -Arguments $launchArgs

    $replayStopwatch = [System.Diagnostics.Stopwatch]::StartNew()
    $missingActualResult = $false
    $sanitizerOutput = $null
    $sanitizerError = $null
    $sanitizerFailure = $false
    try {
        $process = [System.Diagnostics.Process]::Start($startInfo)
        if (-not $process) {
            throw 'Failed to start replay process'
        }
        if ($Sanitizer -eq 'address') {
            $sanitizerOutput = $process.StandardOutput.ReadToEndAsync()
            $sanitizerError = $process.StandardError.ReadToEndAsync()
        }

        $waitResult = Wait-ForReplayResult -Process $process -ActualResultPath $actualResultPath -TimeoutSeconds $TimeoutSeconds
        if (-not $waitResult.ResultReady) {
            $replayStopwatch.Stop()
            if (-not $waitResult.Exited) {
                $lastWindowTitle = $process.MainWindowTitle
                $forcedReplayStop = $true
                Stop-ReplayProcess -Process $process
            }
            if ($waitResult.Exited) {
                if ($AllowMissingActualResult -and $resolvedStateLogPath -and (Test-Path -LiteralPath $resolvedStateLogPath)) {
                    $missingActualResult = $true
                } else {
                    throw "Replay exited before writing an actual result`nExit code: $($waitResult.ExitCode)`nRepro: $($sandbox.Exe) $quotedArgs"
                }
            }
            if (-not $missingActualResult) {
                throw "Timed out waiting for replay result after $TimeoutSeconds seconds`nRepro: $($sandbox.Exe) $quotedArgs"
            }
        }

        # Native replay can publish the result before it finishes closing its traces
        $exitWaitMs = 2000
        if ($useHeadlessConsole -or $RequireCleanExit -or $fixtureInfo) {
            $remainingMs = 1000L * $TimeoutSeconds - $replayStopwatch.ElapsedMilliseconds
            $exitWaitMs = [Math]::Max(2000L, [Math]::Min(15000L, $remainingMs))
        }
        if (-not $process.HasExited -and -not $process.WaitForExit([int]$exitWaitMs)) {
            $lastWindowTitle = $process.MainWindowTitle
            $forcedReplayStop = $true
            Stop-ReplayProcess -Process $process
        }
        if ($process.HasExited -and -not $forcedReplayStop) { $completedExitCode = $process.ExitCode }
    } finally {
        if ($process) {
            $process.Refresh()
            if (-not $process.HasExited) {
                $lastWindowTitle = $process.MainWindowTitle
                $forcedReplayStop = $true
            } elseif (-not $forcedReplayStop) {
                $completedExitCode = $process.ExitCode
            }
        }
        Stop-ReplayProcess -Process $process
        $replayStopwatch.Stop()
        if ($Sanitizer -eq 'address' -and $sanitizerOutput -and $sanitizerError) {
            $diagnostics = $sanitizerOutput.GetAwaiter().GetResult() + $sanitizerError.GetAwaiter().GetResult()
            foreach ($nativeLog in @('stdout.txt', 'stderr.txt')) {
                $nativePath = Join-Path $sandbox.Directory $nativeLog
                if (Test-Path -LiteralPath $nativePath) { $diagnostics += Get-Content -LiteralPath $nativePath -Raw }
            }
            $diagnosticPath = Join-Path $sandbox.Directory 'sanitizer.log'
            [IO.File]::WriteAllText($diagnosticPath, $diagnostics)
            if ($ResultCopyPath) {
                $archivePath = (Resolve-AbsolutePath -Path $ResultCopyPath) + '.sanitizer.log'
                New-Item -ItemType Directory -Path (Split-Path $archivePath) -Force | Out-Null
                Copy-Item -LiteralPath $diagnosticPath -Destination $archivePath -Force
            }
            $sanitizerFailure = $diagnostics -match 'AddressSanitizer|runtime error:'
            if ($sanitizerFailure) { Write-Host $diagnostics }
            Write-Host "Sanitizer diagnostics: $diagnosticPath"
        }
    }
    if ($sanitizerFailure) { throw 'Replay reported a sanitizer error' }
    if ($forcedReplayStop -and ($useHeadlessConsole -or $RequireCleanExit -or $fixtureInfo)) {
        throw 'Replay wrote its result but did not exit cleanly'
    }
    if ($null -ne $completedExitCode -and $completedExitCode -ne 0) {
        throw "Replay exited with code $completedExitCode after writing its result"
    }
    $actualResult = $null
    if (-not $missingActualResult) {
        $actualResult = Read-JsonFileAsHashtable -Path $actualResultPath
    }
    $resolvedResultCopyPath = Resolve-AbsolutePath -Path $ResultCopyPath
    if ($actualResult -and $resolvedResultCopyPath) {
        $resultCopyDirectory = Split-Path -Path $resolvedResultCopyPath -Parent
        if (-not (Test-Path -LiteralPath $resultCopyDirectory -PathType Container)) {
            New-Item -ItemType Directory -Path $resultCopyDirectory -Force | Out-Null
        }
        Copy-Item -LiteralPath $actualResultPath -Destination $resolvedResultCopyPath -Force
    }
    $expectedForCompare = $normalizedExpectedResult
    $stateTraceCompareError = $null
    $stateTraceExpectedPath = $null
    $rngTraceCompareError = $null
    $rngTraceExpectedPath = $null
    $resolvedReferenceResultPath = Resolve-AbsolutePath -Path $ReferenceResultPath
    if ($resolvedReferenceResultPath) {
        if (-not (Test-Path -LiteralPath $resolvedReferenceResultPath -PathType Leaf)) {
            throw "Reference replay result not found: $resolvedReferenceResultPath"
        }
        $expectedForCompare = Read-JsonFileAsHashtable -Path $resolvedReferenceResultPath
    }
    if ($D1InD2) {
        $expectedForCompare = Normalize-D1InD2ExpectedResult -Expected $expectedForCompare -Header $header
    }
    if (-not $StrictComparison -and -not $resolvedReferenceResultPath -and $actualResult -and
        (Test-ReplayUsedTerminalExitSubset -SandboxDirectory $sandbox.Directory -Expected $expectedForCompare -Actual $actualResult)) {
        $expectedForCompare = Get-TerminalExitExpectedSubset -Expected $expectedForCompare -Actual $actualResult
    }
    if ($resolvedStateLogPath) {
        if (-not (Test-Path -LiteralPath $resolvedStateLogPath)) {
            $stateTraceCompareError = "Replay did not write state trace: $resolvedStateLogPath"
        } elseif ($shouldCompareStateTrace) {
            $stateTraceResult = Invoke-StateTraceComparison -DemoPath $resolvedDemoPath -ActualPath $resolvedStateLogPath -Silent:$headlessQuietConsole
            $stateTraceExpectedPath = $stateTraceResult.ExpectedPath
            if (-not $headlessQuietConsole) {
                Write-Host "Expected trace: $(Get-RelativeRepoPath -Path $stateTraceExpectedPath)"
            }
            if ($stateTraceResult.ExitCode -ne 0) {
                if ($stateTraceResult.MismatchLines -and $stateTraceResult.MismatchLines.Count -gt 0) {
                    $stateTraceCompareError = "State trace compare failed`n" + ($stateTraceResult.MismatchLines -join "`n")
                } else {
                    $stateTraceCompareError = 'State trace compare failed'
                }
            } elseif (-not $headlessQuietConsole) {
                Write-Host 'State trace compare: PASS'
            }
        }
    }
    if ($resolvedRngLogPath) {
        if (-not (Test-Path -LiteralPath $resolvedRngLogPath)) {
            $rngTraceCompareError = "Replay did not write rng trace: $resolvedRngLogPath"
        } elseif ($shouldCompareRngTrace) {
            $rngTraceResult = Invoke-RngTraceComparison -DemoPath $resolvedDemoPath -ActualPath $resolvedRngLogPath -Silent:$headlessQuietConsole
            $rngTraceExpectedPath = $rngTraceResult.ExpectedPath
            if (-not $headlessQuietConsole) {
                Write-Host "Expected rng trace: $(Get-RelativeRepoPath -Path $rngTraceExpectedPath)"
            }
            if ($rngTraceResult.ExitCode -ne 0) {
                $rngTraceCompareError = 'RNG trace compare failed'
            } elseif (-not $headlessQuietConsole) {
                Write-Host 'RNG trace compare: PASS'
            }
        }
    }
    $compareError = $null
    if ($SkipExpectedChecks) {
        $compareError = $null
    } elseif ($actualResult) {
        $compareDiffs = Compare-JsonDiff -Expected $expectedForCompare -Actual $actualResult
        if ($compareDiffs.Count -gt 0) {
            $compareError = "Result compare failed`n" + ($compareDiffs -join "`n")
        }
    } elseif (-not $AllowMissingActualResult) {
        $compareError = "Replay did not write an actual result: $actualResultPath"
    }
    $elapsedSeconds = [Math]::Round($replayStopwatch.Elapsed.TotalSeconds, 3)
    $replayFps = $null
    if ($actualResult -and $actualResult.ContainsKey('frame_count') -and $replayStopwatch.Elapsed.TotalSeconds -gt 0) {
        $replayFps = [Math]::Round(([double]$actualResult.frame_count) / $replayStopwatch.Elapsed.TotalSeconds, 2)
    }

    Write-Host ''
    if ($null -ne $replayFps) {
        Write-Host ("Elapsed: {0}s replay_fps={1}" -f $elapsedSeconds, $replayFps)
    } else {
        Write-Host ("Elapsed: {0}s" -f $elapsedSeconds)
    }
    if ($missingActualResult) {
        Write-Host 'Actual: <missing> (state trace/rng trace mode)'
    } else {
        Write-Host "Actual: $(Get-RelativeRepoPath -Path $actualResultPath)"
    }
    if ($resolvedResultCopyPath) {
        Write-Host "Result copy: $(Get-RelativeRepoPath -Path $resolvedResultCopyPath)"
    }
    if ($resolvedReferenceResultPath) {
        Write-Host "Reference: $(Get-RelativeRepoPath -Path $resolvedReferenceResultPath)"
    }
    if ($resolvedStateLogPath) {
        Write-Host "State trace: $(Get-RelativeRepoPath -Path $resolvedStateLogPath)"
    }
    if ($resolvedRngLogPath) {
        Write-Host "Rng trace: $(Get-RelativeRepoPath -Path $resolvedRngLogPath)"
    }
    if ($stateTraceExpectedPath) {
        Write-Host "Expected trace: $(Get-RelativeRepoPath -Path $stateTraceExpectedPath)"
    }
    if ($rngTraceExpectedPath) {
        Write-Host "Expected rng trace: $(Get-RelativeRepoPath -Path $rngTraceExpectedPath)"
    }
    if ($actualResult) {
        Write-Host ($actualResult | ConvertTo-Json -Depth 10)
    }
    if ($compareError -or $stateTraceCompareError -or $rngTraceCompareError) {
        $replayFailure = (@($compareError, $stateTraceCompareError, $rngTraceCompareError) | Where-Object { $_ }) -join "`n"
        Write-Host ''
        Write-Host 'RESULT: FAIL' -ForegroundColor Red
        if ($compareError) {
            Write-Host $compareError
        }
        if ($stateTraceCompareError) {
            Write-Host $stateTraceCompareError
        }
        if ($rngTraceCompareError) {
            Write-Host $rngTraceCompareError
        }
        exit 1
    }

    Write-Host ''
    if ($SkipExpectedChecks) {
        Write-Host 'RESULT: CAPTURED (expected-result comparison disabled)'
    } else {
        Write-Host $(if ($fixtureInfo) { 'RESULT: PASS (terminal summary comparison)' } else { 'RESULT: PASS' }) -ForegroundColor Green
        if ($fixtureInfo) {
            Write-Host 'Scope: terminal summary only; full-state and detailed fault oracles are not checked by this viewing helper'
            if ($D1InD2) { Write-Warning $fixtureInfo.ImportedNote }
        }
    }

    $replaySucceeded = $true
    exit 0
} catch {
    $replayFailure = $_.Exception.Message
    throw
} finally {
    if (-not $replaySucceeded) {
        try {
            Save-ReplayFailureDiagnostics -SandboxDirectory $sandbox.Directory -Details ([ordered]@{
                    error = $replayFailure
                    executable = $launchExecutable
                    executable_sha256 = if ($launchExecutable -and (Test-Path -LiteralPath $launchExecutable -PathType Leaf)) {
                        (Get-FileHash -LiteralPath $launchExecutable -Algorithm SHA256).Hash
                    } else { $null }
                    source_executable = if ($useHeadlessConsole) { $headlessConsoleExe } else { $config.Exe }
                    arguments = $launchArgs
                    runner = $runnerSelection.Name
                    demo = $resolvedDemoPath
                    data_directory = $resolvedDataDir
                    home_directory = $sandbox.Home
                    process_id = if ($process) { $process.Id } else { $null }
                    native_exit_code = $completedExitCode
                    forced_stop = $forcedReplayStop
                    elapsed_seconds = if ($replayStopwatch) { $replayStopwatch.Elapsed.TotalSeconds } else { $null }
                    last_window_title = $lastWindowTitle
                    state_trace = $resolvedStateLogPath
                    rng_trace = $resolvedRngLogPath
                })
        } catch {
            $KeepSandbox = $true
            Write-Warning "Could not archive replay diagnostics: $_. Preserving sandbox: $($sandbox.Directory)"
        }
    }
    if ($process) { $process.Dispose() }
    if (-not $KeepSandbox -and (Test-Path -LiteralPath $sandbox.Directory)) {
        # Delete only this runner's sandbox after its engine has been stopped
        $sandboxPath = [IO.Path]::GetFullPath($sandbox.Directory)
        $sandboxRoot = [IO.Path]::GetFullPath($outRoot).TrimEnd('\', '/')
        if (-not $sandboxPath.StartsWith($sandboxRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
            throw "Unexpected replay sandbox path: $sandboxPath"
        }
        $ancestor = $sandboxPath
        while ($ancestor) {
            if ((Get-Item -LiteralPath $ancestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
                throw "Preserving replay sandbox through a link: $ancestor"
            }
            $ancestor = [IO.Path]::GetDirectoryName($ancestor)
        }
        # Windows may briefly retain an image lock after the process exits
        for ($attempt = 0; $attempt -lt 11; $attempt++) {
            try {
                if (Test-Path -LiteralPath $sandboxPath) {
                    Remove-Item -LiteralPath $sandboxPath -Recurse -Force -ErrorAction Stop
                }
                break
            } catch {
                if ($attempt -eq 10) {
                    Write-Warning "Could not fully remove replay sandbox: $sandboxPath. $($_.Exception.Message)"
                } else {
                    Start-Sleep -Milliseconds 200
                }
            }
        }
    }
}
