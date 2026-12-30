#!/usr/bin/env pwsh
<#
.SYNOPSIS
    Remove generated workspace temp files unattended
.DESCRIPTION
    Deletes all ignored scratch contents by default, including fresh arbitrary
    runner outputs, engine copies, reports, logs and backups. Discovers temp
    roots at any repository depth outside source assets and dependency trees
    Preserves tracked/nonignored work, nested repositories, links and live jobs
    Preview and WhatIf never delete. TemporaryOnly skips build/download scans
    Build generation retention and producer-specific cleanup remain available
.PARAMETER TemporaryPaths
    With TemporaryOnly, consider just these literal paths and their descendants
    Paths are relative to the checkout or absolute. Normal protections still apply
#>
[CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'None')]
param(
    [switch]$Preview,
    [switch]$AutoOnly,
    [switch]$BuildsOnly,
    [switch]$IncludeWorktreeBuilds,
    [string[]]$BuildRoots,
    [switch]$Producer,
    [switch]$PayloadsOnly,
    [switch]$TemporaryOnly,
    [ValidateNotNullOrEmpty()][string[]]$TemporaryPaths,
    [switch]$VSCodeJavaDumpsOnly,
    [switch]$GitTemporaryPacksOnly,
    [ValidateRange(1, 3650)][int]$GitTemporaryPackDays = 7,
    [string[]]$ExcludePaths = @(),
    [ValidateRange(0, 1048576)][double]$TargetFreeSpaceGB = 0,
    [switch]$PreserveEmulatorWorkspaces,
    [ValidateRange(0, 3600)][int]$BusyWaitSeconds = 60,
    [ValidateRange(0, 8760)][double]$PayloadGraceHours = 1,
    [ValidateRange(0, 3650)][int]$TempDays = 0,
    [ValidateRange(1, 3650)][int]$ArtifactDays = 30,
    [ValidateRange(0, 100)][int]$KeepBuildGenerations = 1,
    [ValidateRange(0, 8760)][double]$BuildGraceHours = 0,
    [string]$RepositoryRoot = ''
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'helpers/host_processes.ps1')
if ($Producer -and (-not $BuildsOnly -or -not $BuildRoots)) { throw 'Producer cleanup requires BuildsOnly and explicit BuildRoots' }
if (@($BuildsOnly, $PayloadsOnly, $TemporaryOnly, $GitTemporaryPacksOnly, $VSCodeJavaDumpsOnly | Where-Object { $_ }).Count -gt 1) { throw 'Cleanup-only modes are mutually exclusive' }
if ($GitTemporaryPacksOnly -and ($BuildRoots -or $Producer -or $IncludeWorktreeBuilds)) { throw 'GitTemporaryPacksOnly requires an unscoped idle checkout' }
if ($PreserveEmulatorWorkspaces -and -not ($TemporaryOnly -or $BuildsOnly -or $GitTemporaryPacksOnly)) { throw 'PreserveEmulatorWorkspaces requires TemporaryOnly, BuildsOnly or GitTemporaryPacksOnly' }
if ($IncludeWorktreeBuilds -and ($TemporaryOnly -or $PayloadsOnly -or $Producer -or $BuildRoots)) { throw 'IncludeWorktreeBuilds requires an unscoped normal or BuildsOnly cleanup' }
if ($TemporaryPaths -and -not $TemporaryOnly) { throw 'TemporaryPaths requires TemporaryOnly' }
Set-StrictMode -Version Latest
if (-not $RepositoryRoot) { $RepositoryRoot = Split-Path $PSScriptRoot }
$RepositoryRoot = [IO.Path]::GetFullPath($RepositoryRoot).TrimEnd('\', '/')
# Gradle uses Windows PowerShell 5.1, which lacks the automatic IsWindows variable
$windowsHost = [Environment]::OSVersion.Platform -eq [PlatformID]::Win32NT
$comparison = if ([Environment]::OSVersion.Platform -eq [PlatformID]::Unix) {
    [StringComparison]::Ordinal
} else { [StringComparison]::OrdinalIgnoreCase }
$comparer = if ($comparison -eq [StringComparison]::Ordinal) {
    [StringComparer]::Ordinal
} else { [StringComparer]::OrdinalIgnoreCase }
function Remove-VSCodeJavaDumps {
    [CmdletBinding(SupportsShouldProcess = $true, ConfirmImpact = 'None')]
    param()

    if (-not $env:APPDATA) { return }
    $storage = Join-Path $env:APPDATA 'Code/User/workspaceStorage'
    if (-not [IO.Directory]::Exists($storage)) { return }

    function Test-PlainPath([string]$Path) {
        while ($Path) {
            if ([IO.File]::GetAttributes($Path) -band [IO.FileAttributes]::ReparsePoint) { return $false }
            $Path = [IO.Path]::GetDirectoryName($Path)
        }
        return $true
    }

    $count = 0
    $removedBytes = 0L
    $removed = 0
    $bytes = 0L
    foreach ($workspace in Get-ChildItem -LiteralPath $storage -Directory) {
        if ($workspace.Name -notmatch '^[0-9a-f]{32}$') { continue }
        $metadata = Join-Path $workspace.FullName 'workspace.json'
        $java = Join-Path $workspace.FullName 'redhat.java'
        if (-not [IO.File]::Exists($metadata) -or -not [IO.Directory]::Exists($java)) { continue }
        if (-not (Test-PlainPath $metadata) -or -not (Test-PlainPath $java)) { continue }
        try {
            $uri = [uri]((Get-Content -LiteralPath $metadata -Raw | ConvertFrom-Json).folder)
            if (-not $uri.IsAbsoluteUri -or -not $uri.IsFile -or $uri.Host) { continue }
            # VS Code also writes file:///c%3A/... where LocalPath has a leading slash
            $folder = $uri.LocalPath -replace '^/(?=[A-Za-z]:/)', ''
            if (-not [IO.Path]::GetFullPath($folder).TrimEnd('\').Equals($RepositoryRoot, $comparison)) { continue }
        } catch { Write-Verbose "Skipping invalid workspace metadata: $metadata"; continue }
        foreach ($dump in Get-ChildItem -LiteralPath $java -File -Filter 'java_pid*.hprof') {
            if ($dump.Name -cnotmatch '^java_pid[0-9]+\.hprof$' -or -not (Test-PlainPath $dump.FullName)) { continue }
            Write-Verbose "$($dump.Length) bytes: $($dump.FullName)"
            $count++
            $bytes += $dump.Length
            if ($Preview -or -not $PSCmdlet.ShouldProcess($dump.FullName, 'Remove Java heap dump')) { continue }
            try {
                # An active writer prevents this open. Keep the guard until deletion
                $guard = [IO.File]::Open($dump.FullName, 'Open', 'Read', 'Delete')
                try {
                    $size = $guard.Length
                    [IO.File]::Delete($dump.FullName)
                    $removedBytes += $size
                    $removed++
                } finally { $guard.Dispose() }
            } catch [IO.IOException] { Write-Warning "Preserving busy or inaccessible dump: $($dump.FullName)" }
        }
    }
    Write-Host ("Matched {0} Java heap dumps ({1:N2} GiB); removed {2}" -f $count, ($bytes / 1GB), $removed)
    [pscustomobject]@{ Count = $removed; Bytes = $removedBytes }
}
if ($VSCodeJavaDumpsOnly) {
    if ($BuildRoots -or $Producer -or $IncludeWorktreeBuilds -or $TargetFreeSpaceGB -or $ExcludePaths) {
        throw 'VSCodeJavaDumpsOnly operates only on the selected folder workspace'
    }
    if (-not $windowsHost) { throw 'VSCodeJavaDumpsOnly currently supports Windows VS Code' }
    if (-not (Test-Path -LiteralPath (Join-Path $RepositoryRoot '.git'))) { throw 'Expected a checkout root' }
    $null = Remove-VSCodeJavaDumps
    return
}
function Resolve-CleanupSubpath {
    param([string]$Path)
    if ([string]::IsNullOrWhiteSpace($Path)) { throw 'Expected a nonempty cleanup path' }
    if (-not [IO.Path]::IsPathRooted($Path)) { $Path = Join-Path $RepositoryRoot $Path }
    $full = [IO.Path]::GetFullPath($Path).TrimEnd('\', '/')
    if (-not $full.StartsWith($RepositoryRoot + [IO.Path]::DirectorySeparatorChar, $comparison)) {
        throw "Cleanup path must be below the repository root: $Path"
    }
    return $full
}

# Published store captures are persistent, including their logs and source workspaces
$excludedTrees = @(@('android/store-assets') + $ExcludePaths | Where-Object { $_ } | ForEach-Object {
        Resolve-CleanupSubpath $_
    })
# Restrict discovery without jumping over any of the normal ancestor checks
$selectedTemp = [Collections.Generic.HashSet[string]]::new($comparer)
$tempParents = [Collections.Generic.HashSet[string]]::new($comparer)
foreach ($relative in $TemporaryPaths) {
    $full = Resolve-CleanupSubpath $relative
    $null = $selectedTemp.Add($full)
    $parent = [IO.Path]::GetDirectoryName($full)
    while ($parent -and -not $parent.Equals($RepositoryRoot, $comparison)) {
        $null = $tempParents.Add($parent)
        $parent = [IO.Path]::GetDirectoryName($parent)
    }
}
$dryRun = $Preview -or $WhatIfPreference
$now = [DateTime]::UtcNow
$candidates = [Collections.Generic.List[object]]::new()
$seen = [Collections.Generic.HashSet[string]]::new($comparer)
$protectedPaths = [Collections.Generic.HashSet[string]]::new($comparer)
$buildGenerations = [Collections.Generic.List[object]]::new()
$buildContainers = [Collections.Generic.HashSet[string]]::new($comparer)
$registeredBuilds = [Collections.Generic.HashSet[string]]::new($comparer)
$cleanupTimer = [Diagnostics.Stopwatch]::StartNew()
$script:lastCleanupStatus = -5.0

function Test-CleanupExcluded {
    param([string]$Path, [switch]$ContainsExcluded)
    if ($selectedTemp.Count) {
        $scope = $Path
        while (-not $selectedTemp.Contains($scope)) {
            $scope = [IO.Path]::GetDirectoryName($scope)
            if (-not $scope -or $scope.Equals($RepositoryRoot, $comparison)) {
                # Traverse ancestors of selected paths, but never remove them as a whole
                if ($ContainsExcluded -or -not $tempParents.Contains($Path)) { return $true }
                break
            }
        }
    }
    foreach ($excluded in $excludedTrees) {
        if ($Path.Equals($excluded, $comparison) -or
            $Path.StartsWith($excluded + [IO.Path]::DirectorySeparatorChar, $comparison) -or
            ($ContainsExcluded -and $excluded.StartsWith($Path + [IO.Path]::DirectorySeparatorChar, $comparison))) {
            return $true
        }
    }
    return $false
}

function Get-CleanupFreeBytes {
    $drive = [IO.DriveInfo]::GetDrives() | Where-Object {
        $mount = $_.Name.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
        $RepositoryRoot.Equals($_.Name, $comparison) -or $RepositoryRoot.StartsWith($mount, $comparison)
    } | Sort-Object { $_.Name.Length } -Descending | Select-Object -First 1
    if (-not $drive) { throw 'Cannot identify repository output volume' }
    return $drive.AvailableFreeSpace
}

function Write-CleanupStatus {
    param([string]$Message)
    if ($cleanupTimer.Elapsed.TotalSeconds - $script:lastCleanupStatus -ge 2) {
        Write-Host ('[{0:n0}s] {1}' -f $cleanupTimer.Elapsed.TotalSeconds, $Message)
        $script:lastCleanupStatus = $cleanupTimer.Elapsed.TotalSeconds
    }
}

function Format-CleanupBytes {
    param([long]$Bytes)
    if ($Bytes -ge 1GB) { return '{0:n2} GiB' -f ($Bytes / 1GB) }
    if ($Bytes -ge 1MB) { return '{0:n1} MiB' -f ($Bytes / 1MB) }
    return '{0:n1} KiB' -f ($Bytes / 1KB)
}

function Assert-CleanupPath {
    param([string]$Path)
    $full = [IO.Path]::GetFullPath($Path)
    if (-not $full.StartsWith($RepositoryRoot + [IO.Path]::DirectorySeparatorChar, $comparison)) {
        throw "Cleanup path is outside the repository: $full"
    }
    # Check every ancestor, including the repository itself, before traversal
    $current = $full
    while ($true) {
        $item = Get-Item -LiteralPath $current -Force
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Preserving path through a link: $current"
        }
        if ($current.Equals($RepositoryRoot, $comparison)) { break }
        $current = [IO.Path]::GetDirectoryName($current)
    }
}

function Update-ProtectedPaths {
    $protectedPaths.Clear()
    # Include untracked non-ignored work as well as tracked files, even when ignored
    foreach ($gitRoot in $gitProtectionRoots) {
        $paths = & git -C $gitRoot -c core.quotepath=false ls-files --cached --others --exclude-standard -z
        if ($LASTEXITCODE -ne 0) { throw "Cannot read Git protection list for $gitRoot; cleanup aborted" }
        foreach ($relative in (($paths -join "`n") -split "`0")) {
            if (-not $relative) { continue }
            $path = [IO.Path]::GetFullPath((Join-Path $gitRoot $relative))
            while ($path -and -not $path.Equals($RepositoryRoot, $comparison)) {
                $null = $protectedPaths.Add($path)
                $path = [IO.Path]::GetDirectoryName($path)
            }
        }
    }
}

function Test-CleanupGitProtection {
    param([string]$Path)
    $owner = $gitProtectionRoots | Where-Object {
        $Path.StartsWith($_ + [IO.Path]::DirectorySeparatorChar, $comparison)
    } | Sort-Object Length -Descending | Select-Object -First 1
    if (-not $owner.Equals($RepositoryRoot, $comparison)) {
        $top = (& git -C $owner rev-parse --show-toplevel) -join "`n"
        if ($LASTEXITCODE -ne 0 -or -not [IO.Path]::GetFullPath($top.Trim()).Equals($owner, $comparison)) { throw "Worktree root changed: $owner" }
        $common = (& git -C $RepositoryRoot rev-parse --path-format=absolute --git-common-dir) -join "`n"
        if ($LASTEXITCODE -ne 0) { throw 'Cannot recheck common Git directory' }
        $store = (& git -C $owner rev-parse --path-format=absolute --git-common-dir) -join "`n"
        if ($LASTEXITCODE -ne 0 -or -not [IO.Path]::GetFullPath($store.Trim()).Equals([IO.Path]::GetFullPath($common.Trim()), $comparison)) { throw "Worktree Git ownership changed: $owner" }
    }
    $relative = $Path.Substring($owner.Length + 1).Replace('\', '/')
    $paths = & git -C $owner --literal-pathspecs ls-files --cached --others --exclude-standard -z -- $relative
    if ($LASTEXITCODE -ne 0) { throw 'Cannot recheck Git protection; cleanup aborted' }
    return [bool]$paths
}

function Assert-CleanupIdle {
    # Do not kill processes or confuse idle Gradle/Kotlin daemons with active builds
    $idleWait = [Diagnostics.Stopwatch]::StartNew()
    while ($true) {
        $processes = @(Get-DxxHostProcessInventory)
        $producerAncestors = @($PID)
        if ($Producer) {
            # Gradle daemons launch cleanup separately from the wrapper's test/build caller
            $clients = @($PID) + @($processes | Where-Object {
                    $_.CommandLine -and $_.CommandLine.Contains($RepositoryRoot) -and $_.CommandLine -match 'GradleWrapperMain'
                } | ForEach-Object ProcessId)
            foreach ($clientId in $clients) {
                $currentId = $clientId
                if ($currentId -notin $producerAncestors) { $producerAncestors += $currentId }
                while ($currentId) {
                    $owner = $processes | Where-Object ProcessId -eq $currentId | Select-Object -First 1
                    if (-not $owner -or $owner.ParentProcessId -in $producerAncestors) { break }
                    $currentId = $owner.ParentProcessId
                    $producerAncestors += $currentId
                }
            }
        }
        $busy = @($processes | Where-Object {
                $_.ProcessId -notin $producerAncestors -and
                # Emulators use installed APKs, not the producer's scoped native build generations
                -not ($Producer -and $_.Name -match '^(emulator|qemu-system-.*)(?:\.exe)?$') -and
                -not ($PreserveEmulatorWorkspaces -and $_.Name -match '^(emulator|qemu-system-.*)(?:\.exe)?$' -and
                    $_.CommandLine -and $_.CommandLine -match '(?:^|\s)-avd(?:\s|=)' -and
                    $_.CommandLine -notmatch '(?<![A-Za-z0-9_])-(?:data|datadir|snapstorage|cache|sdcard|kernel|ramdisk|system|initdata|sysdir)(?![A-Za-z0-9_-])') -and
                (
                    ($GitTemporaryPacksOnly -and $_.Name -match '^git(?:-.*)?(?:\.exe)?$') -or
                    $_.Name -match '^(cl|cc|c\+\+|gcc|g\+\+|cc1|cc1plus|clang|clang\+\+|ninja|cmake|ctest|cargo|rustc|dxx-redux.*|d[12]x-redux|emulator|qemu-system-.*)(?:\.exe)?$' -or
                    ($_.CommandLine -and $_.CommandLine.Contains($RepositoryRoot) -and
                    $_.CommandLine -match '(GradleWrapperMain|run[_-].*tests?\.ps1|test_[^ ]+\.ps1|regenerate[^ ]*\.ps1|run_mission[^ ]*\.ps1|run-code-quality\.ps1)')
                )
            })
        if (-not $busy.Count) { break }
        if ($idleWait.Elapsed.TotalSeconds -ge $BusyWaitSeconds) {
            throw "Build/test/formatter processes are active (PIDs: $($busy.ProcessId -join ', ')); idle wait expired after $BusyWaitSeconds seconds"
        }
        Write-Progress -Activity 'Waiting for active jobs before cleanup' -Status (($busy | ForEach-Object { "$($_.Name) PID $($_.ProcessId)" }) -join ', ')
        Start-Sleep -Seconds 1
    }
    Write-Progress -Activity 'Waiting for active jobs before cleanup' -Completed
}

function Assert-CleanupLock {
    param([IO.FileSystemInfo]$Lock, [switch]$AllowEmulatorLockMarkers)
    $owner = if ($Lock -is [IO.DirectoryInfo]) { $Lock.Parent.FullName } else { $Lock.DirectoryName }
    try {
        if ($Lock -is [IO.DirectoryInfo]) {
            # Managed AVDs may use a custom data directory without an .avd suffix
            # Live emulators still block cleanup through Assert-CleanupIdle
            $orphanMarker = $AllowEmulatorLockMarkers -and
            $Lock.Name -in @('hardware-qemu.ini.lock', 'snapshot.lock.lock') -and
            (Test-Path -LiteralPath (Join-Path $owner 'config.ini') -PathType Leaf)
            if (-not $orphanMarker) { throw "Preserving directory lock: $($Lock.FullName)" }
        } else {
            $stream = [IO.File]::Open($Lock.FullName, 'Open', 'Read', 'None')
            $stream.Dispose()
        }
    } catch {
        $errorRecord = [IO.IOException]::new("Preserving locked workspace ${owner}: $($_.Exception.Message)", $_.Exception)
        $errorRecord.Data['CleanupProtectedDirectory'] = $owner
        throw $errorRecord
    }
}

function Test-CleanupEmulatorMarker {
    param([IO.FileSystemInfo]$Item)
    if ($Item.Name -like 'userdata*.img*' -or $Item.Extension -eq '.qcow2') { return $true }
    if ($Item.Name -ne 'config.ini') { return $false }
    if ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return $true }
    return [bool](Select-String -LiteralPath $Item.FullName -Pattern '^\s*image\.sysdir\.\d+\s*=' -Quiet)
}

function Assert-CleanupDirectoryLocks {
    param([string]$Path, [switch]$Temporary)
    foreach ($item in ([IO.DirectoryInfo]::new($Path)).EnumerateFileSystemInfos()) {
        if ($item.Name -match '(\.(lock|lck)(\.json)?$|^\.ninja_lock$)') {
            Assert-CleanupLock $item -AllowEmulatorLockMarkers:$Temporary
        }
        # A selected file can have a sibling marker outside the selection
        if ($Temporary -and $selectedTemp.Count) {
            if ($item.Name -in @('.git', '.hg', '.svn')) { throw "Preserving nested repository: $Path" }
            if ($PreserveEmulatorWorkspaces -and (Test-CleanupEmulatorMarker $item)) {
                throw "Preserving emulator workspace: $Path"
            }
        }
    }
}

function Get-CleanupTreeInfo {
    param([string]$Path, [switch]$AllowBuildDependencies, [switch]$IncludeCreationTime, [switch]$IgnoreRootWriteTime, [switch]$AllowEmulatorLockMarkers)
    Assert-CleanupPath $Path
    if (Test-CleanupExcluded $Path -ContainsExcluded) { throw "Preserving explicitly excluded tree: $Path" }
    $stack = [Collections.Generic.Stack[IO.FileSystemInfo]]::new()
    $stack.Push((Get-Item -LiteralPath $Path -Force))
    $bytes = 0L
    $count = 0L
    $latest = [DateTime]::MinValue
    while ($stack.Count) {
        $item = $stack.Pop()
        # On Windows, directory enumeration can cache a folder's timestamp from
        # before its last child was created. Read it directly on both scans
        if ($windowsHost -and $item -is [IO.DirectoryInfo]) { $item.Refresh() }
        if ($count % 512 -eq 0) { Write-CleanupStatus "Inspecting $Path ($count files, $(Format-CleanupBytes $bytes))" }
        if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            # Native dependencies on Unix contain file symlinks (for example chromaprint.h)
            # Count but never traverse a link whose final file remains in this owned build
            if ($AllowBuildDependencies -and [Environment]::OSVersion.Platform -eq [PlatformID]::Unix -and
                $item -is [IO.FileInfo]) {
                $owner = $item.Directory
                $ownedBuild = $false
                while ($owner -and ($owner.FullName.Equals($Path, $comparison) -or
                        $owner.FullName.StartsWith($Path + [IO.Path]::DirectorySeparatorChar, $comparison))) {
                    if (Test-Path -LiteralPath (Join-Path $owner.FullName 'CMakeCache.txt') -PathType Leaf) {
                        $ownedBuild = $true
                        break
                    }
                    $owner = $owner.Parent
                }
                $target = $item.ResolveLinkTarget($true)
                if ($ownedBuild -and $target -is [IO.FileInfo] -and $target.Exists -and
                    $target.FullName.StartsWith($Path + [IO.Path]::DirectorySeparatorChar, $comparison)) {
                    if ($item.LastWriteTimeUtc -gt $latest) { $latest = $item.LastWriteTimeUtc }
                    $count++
                    continue
                }
            }
            throw "Preserving tree containing a link: $($item.FullName)"
        }
        if ((-not $IgnoreRootWriteTime -or $item.FullName -ne $Path) -and $item.LastWriteTimeUtc -gt $latest) { $latest = $item.LastWriteTimeUtc }
        if ($IncludeCreationTime -and $item.CreationTimeUtc -gt $latest) { $latest = $item.CreationTimeUtc }
        if ($item -is [IO.DirectoryInfo]) {
            foreach ($child in $item.EnumerateFileSystemInfos()) {
                if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                    $stack.Push($child)
                    continue
                }
                if ($child.Name -in @('.git', '.hg', '.svn')) {
                    # FetchContent clones live below an owning CMake binary directory
                    $generatedClone = $false
                    $sourceRoot = $item
                    # Submodule .git files are inert files here, never paths to traverse
                    while ($AllowBuildDependencies -and $child.Name -eq '.git' -and
                        $sourceRoot.FullName.StartsWith($Path + [IO.Path]::DirectorySeparatorChar, $comparison)) {
                        if ($sourceRoot.Name -like '*-src' -and $sourceRoot.Parent.Name -eq '_deps') {
                            $binaryRoot = $sourceRoot.Parent.Parent
                            $generatedClone = Test-Path -LiteralPath (Join-Path $binaryRoot.FullName 'CMakeCache.txt') -PathType Leaf
                            if (-not $generatedClone -and $binaryRoot.Name -match '^(?<abi>armeabi-v7a|arm64-v8a|x86_64|x86)\.stale[-_].+$') {
                                # ABI rebuild recovery can leave only _deps in its stale sibling
                                $ownerCache = Join-Path $binaryRoot.Parent.FullName "$($Matches.abi)/CMakeCache.txt"
                                $generatedClone = Test-Path -LiteralPath $ownerCache -PathType Leaf
                            }
                            break
                        }
                        $sourceRoot = $sourceRoot.Parent
                    }
                    if (-not $generatedClone) {
                        throw "Preserving tree containing a nested repository: $($child.FullName)"
                    }
                }
                if ($child.Name -match '(\.(lock|lck)(\.json)?$|^\.ninja_lock$)') {
                    # CMake/Gradle leave lock files behind after releasing the lock
                    Assert-CleanupLock $child -AllowEmulatorLockMarkers:$AllowEmulatorLockMarkers
                }
                $stack.Push($child)
            }
        } else {
            if ($PreserveEmulatorWorkspaces -and (Test-CleanupEmulatorMarker $item)) {
                $errorRecord = [IO.IOException]::new("Preserving emulator workspace: $($item.DirectoryName)")
                $errorRecord.Data['CleanupProtectedDirectory'] = $item.DirectoryName
                throw $errorRecord
            }
            if ($AllowEmulatorLockMarkers -and $item.Name -eq 'config.ini' -and (Test-CleanupEmulatorMarker $item)) {
                # AVD registrations outside scratch still reference this small configuration
                $errorRecord = [InvalidOperationException]::new("Preserving emulator configuration: $($item.FullName)")
                $errorRecord.Data['CleanupProtectedFile'] = $item.FullName
                throw $errorRecord
            }
            $bytes += $item.Length
            $count++
        }
    }
    return [pscustomobject]@{ Bytes = $bytes; Count = $count; Latest = $latest }
}

function Add-CleanupCandidate {
    param([IO.FileSystemInfo]$Item, [string]$Category, [int]$Depth = 0)
    if (Test-CleanupExcluded $Item.FullName -ContainsExcluded) { return }
    if (-not $seen.Add($Item.FullName)) { return }
    if ($buildContainers.Contains($Item.FullName)) {
        # Never offer a parent that would also remove a retained build generation
        if ($Item.PSIsContainer -and -not $registeredBuilds.Contains($Item.FullName)) {
            foreach ($child in Get-ChildItem -LiteralPath $Item.FullName -Force) {
                Add-CleanupCandidate $child $Category ($Depth + 1)
            }
        }
        return
    }
    if ($Item.Name -match '\.(lock|lck)$' -or $protectedPaths.Contains($Item.FullName)) { return }
    Write-Progress -Activity 'Scanning cleanup candidates' -Status $Item.FullName
    try { $info = Get-CleanupTreeInfo $Item.FullName } catch {
        Write-Warning $_.Exception.Message
        return
    }
    $automatic = -not $Item.PSIsContainer -and $Category -eq 'scratch' -and
    $Item.Extension -in @('.log', '.tmp', '.temp')
    $age = if ($automatic) { $TempDays } else { $ArtifactDays }
    if ($info.Latest -gt $now.AddDays(-$age)) {
        # A collection with recent runs may still contain old run directories
        if ($Category -eq 'scratch' -and $Item.PSIsContainer -and $Depth -lt 2 -and
            -not (Test-Path -LiteralPath (Join-Path $Item.FullName 'CMakeCache.txt'))) {
            foreach ($child in Get-ChildItem -LiteralPath $Item.FullName -Force) {
                Add-CleanupCandidate $child $Category ($Depth + 1)
            }
        }
        return
    }
    $candidates.Add([pscustomobject]@{
            Path = $Item.FullName; Category = $Category; Automatic = $automatic
            Bytes = $info.Bytes; Count = $info.Count; Latest = $info.Latest; Days = $age; Retained = $null
        })
}

function Add-TemporaryCandidate {
    param([IO.FileSystemInfo]$Item)
    if (Test-CleanupExcluded $Item.FullName) { return }
    if ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return }
    if ($Item.PSIsContainer -and @('.git', '.hg', '.svn' | Where-Object {
                Test-Path -LiteralPath (Join-Path $Item.FullName $_)
            }).Count) { return }
    if ($Item.PSIsContainer) {
        # Check ownership before descending a Git-protected collection, too
        try { Assert-CleanupDirectoryLocks $Item.FullName -Temporary } catch { Write-Warning $_.Exception.Message; return }
    }
    if (-not $Item.PSIsContainer -and $protectedPaths.Contains($Item.FullName)) { return }
    $descend = $Item.PSIsContainer -and ($protectedPaths.Contains($Item.FullName) -or
        (Test-CleanupExcluded $Item.FullName -ContainsExcluded))
    if (-not $descend) {
        try {
            $info = Get-CleanupTreeInfo $Item.FullName -IncludeCreationTime -AllowBuildDependencies -AllowEmulatorLockMarkers
            if ($Item.Name -match '\.(lock|lck)(\.json)?$' -and -not $Item.PSIsContainer) {
                $stream = [IO.File]::Open($Item.FullName, 'Open', 'Read', 'None')
                $stream.Dispose()
            }
            if ($TempDays -eq 0 -or $info.Latest -le $now.AddDays(-$TempDays)) {
                if ($seen.Add($Item.FullName)) {
                    $candidates.Add([pscustomobject]@{
                            Path = $Item.FullName; Category = 'temporary'; Automatic = $true
                            Bytes = $info.Bytes; Count = $info.Count; Latest = $info.Latest
                            Days = $TempDays; Retained = $null
                        })
                }
                return
            }
            $descend = $Item.PSIsContainer
        } catch {
            Write-Warning $_.Exception.Message
            # A protected subtree must not strand unrelated siblings in a collection
            $lockedDirectory = $_.Exception.Data['CleanupProtectedDirectory']
            $descend = $Item.PSIsContainer -and ($_.Exception.Message -match 'containing a (link|nested repository)' -or
                $_.Exception.Data['CleanupProtectedFile'] -or
                ($lockedDirectory -and -not $Item.FullName.Equals($lockedDirectory, $comparison)))
        }
    }
    if ($descend) {
        foreach ($child in Get-ChildItem -LiteralPath $Item.FullName -Force) {
            Add-TemporaryCandidate $child
        }
    }
}

function Find-TemporaryFiles {
    # Discover by scratch role, not timestamp format or a list of individual runs
    $pending = [Collections.Generic.Stack[string]]::new()
    $pending.Push($RepositoryRoot)
    while ($pending.Count) {
        $directory = $pending.Pop()
        Write-CleanupStatus "Discovering scratch roots in $directory"
        foreach ($item in Get-ChildItem -LiteralPath $directory -Force) {
            if (Test-CleanupExcluded $item.FullName) { continue }
            if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
            if ($item.PSIsContainer) {
                if ($item.Name -match '^(temp(?:[_-].*)?|tmp(?:[_-].*)?|\.tmp|\.temp|test-results|test-reports|regression-results|regression-output)$') {
                    Add-TemporaryCandidate $item
                } elseif ($item.Name -notin @('.git', '.hg', '.svn', 'game_data', 'game_data_to_copy_to_emulator',
                        'regression_demos', 'fixtures', 'node_modules', 'vcpkg_installed', '_deps', '.gradle', '.cxx') -and
                    -not $item.FullName.Equals((Join-Path $RepositoryRoot 'server/target'), $comparison) -and
                    $item.Name -notmatch '^build(?:$|[_-]|d[12]|2)' -and
                    -not (Test-Path -LiteralPath (Join-Path $item.FullName '.git')) -and
                    -not (Test-Path -LiteralPath (Join-Path $item.FullName '.hg')) -and
                    -not (Test-Path -LiteralPath (Join-Path $item.FullName '.svn'))) {
                    $pending.Push($item.FullName)
                }
            } elseif ($item.Extension -in @('.tmp', '.temp', '.log')) {
                Add-TemporaryCandidate $item
            }
        }
    }
}

function Add-BuildGeneration {
    param([IO.FileSystemInfo]$Item, [string]$Family, [switch]$SplitProtectedChildren)
    if (Test-CleanupExcluded $Item.FullName -ContainsExcluded) { return }
    if (-not $registeredBuilds.Add($Item.FullName)) { return }
    # Mark the tree even if unreadable/protected so it cannot fall back to parent deletion
    $path = $Item.FullName
    while ($path -and -not $path.Equals($RepositoryRoot, $comparison)) {
        $null = $buildContainers.Add($path)
        $path = [IO.Path]::GetDirectoryName($path)
    }
    Write-Progress -Activity 'Scanning cleanup candidates' -Status $Item.FullName
    try { $info = Get-CleanupTreeInfo $Item.FullName -AllowBuildDependencies } catch {
        Write-Warning $_.Exception.Message
        $protectedDirectory = $_.Exception.Data['CleanupProtectedDirectory']
        if ($SplitProtectedChildren -and $Item.PSIsContainer -and
            (-not $protectedDirectory -or -not $Item.FullName.Equals($protectedDirectory, $comparison))) {
            foreach ($child in Get-ChildItem -LiteralPath $Item.FullName -Force) { Add-GeneratedBuildOutput $child }
        }
        return
    }
    $buildGenerations.Add([pscustomobject]@{
            Path = $Item.FullName; Family = $Family; Bytes = $info.Bytes
            Count = $info.Count; Latest = $info.Latest
        })
}

function Find-RegressionPayloads {
    # Only these runners define raw/stages as reproducible mission asset copies
    foreach ($collection in @('mission_zip_host_metadata', 'guidebot_simulation_regression')) {
        $container = Join-Path $RepositoryRoot "android/temp/$collection"
        if (-not (Test-Path -LiteralPath $container -PathType Container)) { continue }
        Assert-CleanupPath $container
        foreach ($run in Get-ChildItem -LiteralPath $container -Directory -Force) {
            if ($run.Name -notmatch '^\d{8}_\d{6}$') { continue }
            Assert-CleanupPath $run.FullName
            $workspaces = @($run.FullName)
            $workers = Join-Path $run.FullName 'workers'
            if (Test-Path -LiteralPath $workers -PathType Container) {
                Assert-CleanupPath $workers
                $workspaces += @(Get-ChildItem -LiteralPath $workers -Directory -Force | ForEach-Object { $_.FullName })
            }
            foreach ($workspace in $workspaces) {
                foreach ($role in @('raw', 'stages')) {
                    $parent = Join-Path $workspace $role
                    if (-not (Test-Path -LiteralPath $parent -PathType Container)) { continue }
                    Assert-CleanupPath $parent
                    # Group pure payload trees, but preserve raw JSON reports in mixed directories
                    $entries = @(Get-ChildItem -LiteralPath $parent -Force)
                    $grouped = $false
                    if ($entries.Count -gt 0 -and @($entries | Where-Object { -not $_.PSIsContainer }).Count -eq 0 -and
                        -not $protectedPaths.Contains($parent)) {
                        try {
                            # Removing old children changes the parent's write time, not its remaining payloads
                            $groupInfo = Get-CleanupTreeInfo $parent -IncludeCreationTime -IgnoreRootWriteTime
                            if ($groupInfo.Latest -le $now.AddHours(-$PayloadGraceHours)) {
                                $candidates.Add([pscustomobject]@{
                                        Path = $parent; Category = 'regression-payload-group'; Automatic = $true
                                        Bytes = $groupInfo.Bytes; Count = $groupInfo.Count; Latest = $groupInfo.Latest
                                        Days = $PayloadGraceHours / 24; Retained = $null
                                    })
                                $null = $seen.Add($parent)
                                $grouped = $true
                            }
                        } catch { Write-Warning $_.Exception.Message }
                    }
                    if ($grouped) { continue }
                    foreach ($payload in $entries | Where-Object PSIsContainer) {
                        $null = $seen.Add($payload.FullName)
                        if ($protectedPaths.Contains($payload.FullName)) { continue }
                        try { $info = Get-CleanupTreeInfo $payload.FullName -IncludeCreationTime } catch {
                            Write-Warning $_.Exception.Message
                            continue
                        }
                        if ($info.Latest -gt $now.AddHours(-$PayloadGraceHours)) { continue }
                        $candidates.Add([pscustomobject]@{
                                Path = $payload.FullName; Category = 'regression-payload'; Automatic = $true
                                Bytes = $info.Bytes; Count = $info.Count; Latest = $info.Latest
                                Days = $PayloadGraceHours / 24; Retained = $null
                            })
                    }
                }
            }
        }
    }
}

function Find-BuildGenerations {
    param([IO.FileSystemInfo]$Item, [int]$Depth = 0)
    if ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint) { return }
    if (Test-CleanupExcluded $Item.FullName) { return }
    if (-not $Item.PSIsContainer) {
        # Versioned packages emitted by the build scripts, including unique deploy suffixes
        if ($Item.Name -match '^(?<family>.+)-v\d+(?:-[a-f0-9]{32})?(?<ext>\.(?:apk|aab|zip))$') {
            $packageFamily = $Matches.family -replace '[-_]\d{8}[-_]\d{6}$', ''
            Add-BuildGeneration $Item "package|$($Item.DirectoryName)|$packageFamily|$($Matches.ext)"
        }
        return
    }
    Assert-CleanupPath $Item.FullName
    if (Test-Path -LiteralPath (Join-Path $Item.FullName '.git')) { return }
    # Explicit zero retention includes source-declared Gradle and Cargo outputs
    if ($KeepBuildGenerations -eq 0 -and
        (($Item.Name -eq 'build' -and
            ((Test-Path -LiteralPath (Join-Path $Item.Parent.FullName 'build.gradle') -PathType Leaf) -or
            (Test-Path -LiteralPath (Join-Path $Item.Parent.FullName 'build.gradle.kts') -PathType Leaf))) -or
        ($Item.Name -eq 'target' -and
        (Test-Path -LiteralPath (Join-Path $Item.Parent.FullName 'Cargo.toml') -PathType Leaf)))) {
        Add-GeneratedBuildOutput $Item
        return
    }
    if ($Item.Name -match '^\.cxx(?:$|[-_])') {
        # AGP stores a separate configuration-hash family for each build type
        foreach ($variant in Get-ChildItem -LiteralPath $Item.FullName -Directory -Force) {
            if ($variant.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
            foreach ($generation in Get-ChildItem -LiteralPath $variant.FullName -Directory -Force) {
                if ($generation.Name -match '^[a-z0-9]{8}$') {
                    if ($generation.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
                    $abis = @(Get-ChildItem -LiteralPath $generation.FullName -Directory -Force | Where-Object {
                            $_.Name -match '^(armeabi-v7a|arm64-v8a|x86|x86_64|riscv64)$'
                        })
                    if ($abis.Count) { Add-BuildGeneration $generation "cxx|$($variant.FullName)" }
                }
            }
        }
        return
    }
    $cache = Join-Path $Item.FullName 'CMakeCache.txt'
    if (Test-Path -LiteralPath $cache -PathType Leaf) {
        Assert-CleanupPath $cache
        $settings = @{}
        foreach ($line in Get-Content -LiteralPath $cache) {
            if ($line -match '^([^#/:][^:]*):[^=]+=(.*)$') { $settings[$Matches[1]] = $Matches[2] }
        }
        if ($settings['CMAKE_HOME_DIRECTORY'] -and $settings['CMAKE_GENERATOR']) {
            # Keep separate source projects, configurations, architectures, and feature sets
            $keys = @('CMAKE_HOME_DIRECTORY', 'CMAKE_BUILD_TYPE', 'CMAKE_GENERATOR',
                'CMAKE_GENERATOR_PLATFORM', 'CMAKE_GENERATOR_TOOLSET', 'CMAKE_TOOLCHAIN_FILE',
                'VCPKG_TARGET_TRIPLET', 'ANDROID_ABI', 'BUILD_TESTING', 'BUILD_SHARED_LIBS',
                'ASM', 'EDITOR', 'OPENGL', 'OPENGLMERGE', 'PNG', 'SDLMIXER', 'UDP', 'TRACKER', 'TRACE_IN_RELEASE')
            $keys += @($settings.Keys | Where-Object { $_ -match '^(DXX_|ANDROID_USE_|CMAKE_(C|CXX)_FLAGS|USE_|ENABLE_)' } | Sort-Object)
            $identity = ($keys | ForEach-Object { "$_=$($settings[$_])" }) -join '|'
            if ($KeepBuildGenerations -eq 0) {
                # Preserve linked dependencies and selected evidence without stranding outputs
                Add-GeneratedBuildOutput $Item
            } else { Add-BuildGeneration $Item "cmake|$identity" }
            return
        }
    }
    if ($Depth -ge 4) { return }
    foreach ($child in Get-ChildItem -LiteralPath $Item.FullName -Force) {
        Find-BuildGenerations $child ($Depth + 1)
    }
}

function Add-GeneratedBuildOutput {
    param([IO.FileSystemInfo]$Item)
    if ($Item.Attributes -band [IO.FileAttributes]::ReparsePoint -or (Test-CleanupExcluded $Item.FullName)) { return }
    if ($Item.Name -in @('.git', '.hg', '.svn')) { return }
    if ($Item.PSIsContainer) {
        if (@('.git', '.hg', '.svn' | Where-Object { Test-Path -LiteralPath (Join-Path $Item.FullName $_) }).Count) { return }
        try { Assert-CleanupDirectoryLocks $Item.FullName } catch { Write-Warning $_.Exception.Message; return }
    }
    if ($protectedPaths.Contains($Item.FullName) -or (Test-CleanupExcluded $Item.FullName -ContainsExcluded)) {
        # Explicit zero retention may clean generated siblings without touching retained outputs
        if ($Item.PSIsContainer) {
            foreach ($child in Get-ChildItem -LiteralPath $Item.FullName -Force) { Add-GeneratedBuildOutput $child }
        }
        return
    }
    Add-BuildGeneration $Item "generated|$($Item.FullName)" -SplitProtectedChildren
}

function Get-RegisteredCleanupWorktrees {
    $common = (& git -C $RepositoryRoot rev-parse --path-format=absolute --git-common-dir) -join "`n"
    if ($LASTEXITCODE -ne 0) { throw 'Cannot identify common Git directory' }
    $common = [IO.Path]::GetFullPath($common.Trim())
    $listing = & git -C $RepositoryRoot worktree list --porcelain -z
    if ($LASTEXITCODE -ne 0) { throw 'Cannot enumerate registered worktrees' }
    foreach ($field in (($listing -join "`n") -split "`0")) {
        if (-not $field.StartsWith('worktree ')) { continue }
        $path = [IO.Path]::GetFullPath($field.Substring(9))
        if (-not $path.StartsWith($RepositoryRoot + [IO.Path]::DirectorySeparatorChar, $comparison) -or
            (Test-CleanupExcluded $path) -or -not (Test-Path -LiteralPath $path -PathType Container)) { continue }
        Assert-CleanupPath $path
        $top = (& git -C $path rev-parse --show-toplevel) -join "`n"
        if ($LASTEXITCODE -ne 0 -or -not [IO.Path]::GetFullPath($top.Trim()).Equals($path, $comparison)) { throw "Worktree root changed: $path" }
        $store = (& git -C $path rev-parse --path-format=absolute --git-common-dir) -join "`n"
        if ($LASTEXITCODE -ne 0 -or -not [IO.Path]::GetFullPath($store.Trim()).Equals($common, $comparison)) { throw "Worktree Git ownership changed: $path" }
        $path
    }
}

function Find-CargoIncrementalCaches {
    param([string]$Target)
    $pending = [Collections.Generic.Stack[string]]::new()
    $pending.Push($Target)
    while ($pending.Count) {
        $path = $pending.Pop()
        if ((Test-CleanupExcluded $path) -or
            @('.git', '.hg', '.svn' | Where-Object { Test-Path -LiteralPath (Join-Path $path $_) }).Count -or
            @($candidates | Where-Object { $path.Equals($_.Path, $comparison) -or $path.StartsWith($_.Path + [IO.Path]::DirectorySeparatorChar, $comparison) }).Count) { continue }
        Assert-CleanupPath $path
        $incremental = Join-Path $path 'incremental'
        if ((Test-Path -LiteralPath $incremental -PathType Container) -and
            ((Split-Path $path -Leaf) -in @('debug', 'release') -or
            ((Test-Path -LiteralPath (Join-Path $path '.fingerprint') -PathType Container) -and
            (Test-Path -LiteralPath (Join-Path $path 'deps') -PathType Container)))) {
            $null = $registeredBuilds.Add($incremental)
            $parent = $incremental
            while ($parent -and -not $parent.Equals($RepositoryRoot, $comparison)) {
                $null = $buildContainers.Add($parent)
                $parent = [IO.Path]::GetDirectoryName($parent)
            }
            if (-not $protectedPaths.Contains($incremental)) {
                try {
                    $info = Get-CleanupTreeInfo $incremental
                    $candidates.Add([pscustomobject]@{
                            Path = $incremental; Category = 'build-cache'; Automatic = $true
                            Bytes = $info.Bytes; Count = $info.Count; Latest = $info.Latest
                            Days = 0; Retained = $null
                        })
                } catch { Write-Warning $_.Exception.Message }
            }
        }
        foreach ($child in Get-ChildItem -LiteralPath $path -Directory -Force) {
            if ($child.Name -notin @('incremental', 'deps', 'build', '.fingerprint', 'examples') -and
                -not ($child.Attributes -band [IO.FileAttributes]::ReparsePoint)) { $pending.Push($child.FullName) }
        }
    }
}

function Get-AuxiliaryCMakeBuilds {
    param([string]$Workspace)
    # Native tools and extraction tests build outside the main game output roots
    $parents = @((Join-Path $Workspace 'android/tests'))
    $tools = Join-Path $Workspace 'android/tools'
    if (Test-Path -LiteralPath $tools -PathType Container) {
        Assert-CleanupPath $tools
        $parents += @(Get-ChildItem -LiteralPath $tools -Directory -Force |
                Where-Object { -not ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) } |
                ForEach-Object { $_.FullName })
    }
    foreach ($parent in $parents) {
        if (-not (Test-Path -LiteralPath $parent -PathType Container) -or (Test-CleanupExcluded $parent)) { continue }
        Assert-CleanupPath $parent
        if (Test-Path -LiteralPath (Join-Path $parent '.git')) { continue }
        foreach ($build in Get-ChildItem -LiteralPath $parent -Directory -Force) {
            if ($build.Name -notmatch '^build(?:$|[-_])' -or
                ($build.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
                (Test-CleanupExcluded $build.FullName)) { continue }
            $cache = Join-Path $build.FullName 'CMakeCache.txt'
            if (-not (Test-Path -LiteralPath $cache -PathType Leaf)) { continue }
            Assert-CleanupPath $cache
            $sourceEntries = @(Get-Content -LiteralPath $cache | Where-Object { $_ -match '^CMAKE_HOME_DIRECTORY:[^=]+=' })
            if ($sourceEntries.Count -ne 1) { continue }
            $source = [IO.Path]::GetFullPath(($sourceEntries[0] -split '=', 2)[1])
            if (-not $source.StartsWith($Workspace + [IO.Path]::DirectorySeparatorChar, $comparison) -or
                -not (Test-Path -LiteralPath (Join-Path $source 'CMakeLists.txt') -PathType Leaf)) { continue }
            Assert-CleanupPath (Join-Path $source 'CMakeLists.txt')
            $build
        }
    }
}

function Find-GitTemporaryPacks {
    # Never follow a linked worktree's common directory outside this checkout
    $store = Join-Path $RepositoryRoot '.git'
    if (-not (Test-Path -LiteralPath $store -PathType Container)) { throw 'Git temporary-pack cleanup requires a local .git directory' }
    $packRoot = Join-Path $store 'objects/pack'
    if (-not (Test-Path -LiteralPath $packRoot -PathType Container)) { return }
    Assert-CleanupPath $packRoot
    $files = @(Get-ChildItem -LiteralPath $packRoot -File -Force)
    $canonical = @($files | Where-Object { $_.Name -match '^pack-[a-f0-9]{40,64}\.(pack|idx|rev)$' })
    foreach ($item in $files) {
        $extension = if ($item.Name -match '^\.tmp-\d+-pack-[a-f0-9]{40,64}\.(pack|idx|rev)$') {
            $item.Extension
        } elseif ($item.Name -match '^tmp_pack_[A-Za-z0-9]+$') { '.pack' } else { continue }
        if (Test-CleanupExcluded $item.FullName) { continue }
        try {
            $info = Get-CleanupTreeInfo $item.FullName -IncludeCreationTime
            if ($info.Latest -gt $now.AddDays(-$GitTemporaryPackDays)) { continue }
            $digest = $null
            foreach ($other in $canonical | Where-Object { $_.Extension -eq $extension -and $_.Length -eq $item.Length }) {
                Assert-CleanupPath $other.FullName
                if (Test-CleanupExcluded $other.FullName) { continue }
                if (-not $digest) { $digest = (Get-FileHash -LiteralPath $item.FullName -Algorithm SHA256).Hash }
                if ((Get-FileHash -LiteralPath $other.FullName -Algorithm SHA256).Hash -ne $digest) { continue }
                $candidates.Add([pscustomobject]@{
                        Path = $item.FullName; Category = 'git-temporary-duplicate'; Automatic = $true
                        Bytes = $info.Bytes; Count = $info.Count; Latest = $info.Latest
                        Days = $GitTemporaryPackDays; Retained = $other.FullName; Digest = $digest
                    })
                break
            }
        } catch { Write-Warning "Preserving temporary pack $($item.FullName): $($_.Exception.Message)" }
    }
}

# Restrict discovery to known output roles, never arbitrary ignored trees
$gitRoot = & git -C $RepositoryRoot rev-parse --show-toplevel
if ($LASTEXITCODE -ne 0 -or -not ([IO.Path]::GetFullPath($gitRoot)).Equals($RepositoryRoot, $comparison)) {
    throw 'RepositoryRoot must be the root of a Git working tree'
}
Write-Host 'Reading Git protection list'
$gitProtectionRoots = @($RepositoryRoot)
if ($IncludeWorktreeBuilds) { $gitProtectionRoots += @(Get-RegisteredCleanupWorktrees) }
Update-ProtectedPaths
if ($TargetFreeSpaceGB -gt 0 -and (Get-CleanupFreeBytes) -ge $TargetFreeSpaceGB * 1GB) {
    Write-Host "Free-space target already met: $TargetFreeSpaceGB GiB; no cleanup needed"
    return
}
# Scoped producer discovery is read-only and may find nothing to delete
# Every deletion below still requires idle processes and a fresh path check
if (-not $dryRun -and -not $Producer) { Assert-CleanupIdle }
$javaCleanup = $null
# A space-targeted run accounts for its repository volume and stops at its target
if ($windowsHost -and -not ($BuildsOnly -or $BuildRoots -or $TemporaryOnly -or $PayloadsOnly -or $GitTemporaryPacksOnly -or $TargetFreeSpaceGB)) {
    try { $javaCleanup = Remove-VSCodeJavaDumps } catch { Write-Warning "Could not finish VS Code heap dump cleanup: $($_.Exception.Message)" }
}
if ($GitTemporaryPacksOnly) { Find-GitTemporaryPacks }
if ($PayloadsOnly) { Find-RegressionPayloads }
if (-not $BuildsOnly -and -not $PayloadsOnly -and -not $GitTemporaryPacksOnly) { Find-TemporaryFiles }
$roots = [Collections.Generic.List[object]]::new()
foreach ($workspace in $gitProtectionRoots) {
    foreach ($nativeBuild in Get-AuxiliaryCMakeBuilds $workspace) {
        $roots.Add([pscustomobject]@{ Item = $nativeBuild; Category = 'build'; Children = $false })
    }
    foreach ($parentRelative in @('', 'android', 'server')) {
        $parent = if ($parentRelative) { Join-Path $workspace $parentRelative } else { $workspace }
        if (-not (Test-Path -LiteralPath $parent)) { continue }
        foreach ($item in Get-ChildItem -LiteralPath $parent -Force) {
            if ($item.Name -match '^(temp(?:[_-].*)?|\.tmp|test-results|test-reports|regression-results|regression-output|downloads|download-cache)$') {
                $roots.Add([pscustomobject]@{ Item = $item; Category = if ($item.Name -match 'download') { 'downloads' } else { 'scratch' }; Children = $item.PSIsContainer })
            } elseif ($item.Name -match '^build(?:$|[_-]|d[12]|2)' -and $item.PSIsContainer) {
                $roots.Add([pscustomobject]@{ Item = $item; Category = 'build'; Children = $item.Name -eq 'build-outputs' })
            }
        }
    }
    foreach ($relative in @('android/.cxx', 'android/.gradle', 'android/.kotlin',
            'android/app/build', 'android/app/.cxx', 'android/app/.gradle',
            'android/mission-metadata-core/build', 'android/mission-metadata-cli/build',
            'd1/out', 'd2/out', 'server/target')) {
        $path = Join-Path $workspace $relative
        if (Test-Path -LiteralPath $path) {
            $roots.Add([pscustomobject]@{ Item = Get-Item -LiteralPath $path -Force; Category = 'build'; Children = $false })
        }
    }
    $androidRoot = Join-Path $workspace 'android'
    if (Test-Path -LiteralPath $androidRoot) {
        foreach ($module in Get-ChildItem -LiteralPath $androidRoot -Directory -Force) {
            if ($module.Attributes -band [IO.FileAttributes]::ReparsePoint) { continue }
            $moduleBuild = Join-Path $module.FullName 'build'
            if ((Test-Path -LiteralPath $moduleBuild -PathType Container) -and
                ((Test-Path -LiteralPath (Join-Path $module.FullName 'build.gradle') -PathType Leaf) -or
                (Test-Path -LiteralPath (Join-Path $module.FullName 'build.gradle.kts') -PathType Leaf))) {
                $roots.Add([pscustomobject]@{ Item = Get-Item -LiteralPath $moduleBuild -Force; Category = 'build'; Children = $false })
            }
            foreach ($nativeRoot in Get-ChildItem -LiteralPath $module.FullName -Directory -Force | Where-Object { $_.Name -match '^\.cxx(?:$|[-_])' }) {
                $roots.Add([pscustomobject]@{ Item = $nativeRoot; Category = 'build'; Children = $false })
            }
        }
    }
}
if ($BuildRoots) {
    $roots.Clear()
    foreach ($buildRoot in $BuildRoots) {
        $full = [IO.Path]::GetFullPath($buildRoot)
        if (-not (Test-Path -LiteralPath $full -PathType Container)) { continue }
        Assert-CleanupPath $full
        $item = Get-Item -LiteralPath $full -Force
        if ($item.Name -notmatch '^(\.cxx(?:$|[-_])|build-outputs$)') {
            throw "Explicit build roots must be .cxx or build-outputs directories: $full"
        }
        $roots.Add([pscustomobject]@{ Item = $item; Category = 'build'; Children = $false })
    }
}
$discoveredBuildRoots = [Collections.Generic.HashSet[string]]::new($comparer)
foreach ($root in $roots) {
    if ($PayloadsOnly -or $TemporaryOnly -or $GitTemporaryPacksOnly) { break }
    if (-not $BuildsOnly -and $root.Category -eq 'scratch') { continue }
    if ($root.Category -notin @('build', 'scratch')) { continue }
    if (-not $discoveredBuildRoots.Add($root.Item.FullName)) { continue }
    Write-Host "Finding build generations in $($root.Item.FullName)"
    try { Find-BuildGenerations $root.Item } catch { Write-Warning $_.Exception.Message }
}
foreach ($family in $buildGenerations | Group-Object Family) {
    $ranked = @($family.Group | Sort-Object @{ Expression = 'Latest'; Descending = $true }, Path)
    foreach ($keep in $ranked | Select-Object -First $KeepBuildGenerations) {
        Write-Host "[KEEP] newest build generation: $($keep.Path)"
    }
    foreach ($generation in $ranked | Select-Object -Skip $KeepBuildGenerations) {
        # Rank ties by path and honor an explicitly requested grace period
        if (($BuildGraceHours -gt 0 -and $generation.Latest -gt $now.AddHours(-$BuildGraceHours)) -or
            $protectedPaths.Contains($generation.Path)) { continue }
        $candidates.Add([pscustomobject]@{
                Path = $generation.Path; Category = 'superseded-build'; Automatic = $true
                Bytes = $generation.Bytes; Count = $generation.Count; Latest = $generation.Latest
                Days = $BuildGraceHours / 24; Retained = if ($KeepBuildGenerations -gt 0) { $ranked[0].Path } else { $null }
            })
    }
}
# Cargo target directories can nest custom CARGO_TARGET_DIR and target-triple layouts
if (-not $TemporaryOnly -and -not $PayloadsOnly -and -not $GitTemporaryPacksOnly -and -not $BuildRoots) {
    foreach ($workspace in $gitProtectionRoots) {
        $cargoTarget = Join-Path $workspace 'server/target'
        if ((Test-Path -LiteralPath $cargoTarget -PathType Container) -and
            -not @($candidates | Where-Object Path -eq $cargoTarget).Count) {
            Find-CargoIncrementalCaches $cargoTarget
        }
    }
}
foreach ($root in $roots) {
    if ($BuildsOnly -or $PayloadsOnly -or $TemporaryOnly -or $GitTemporaryPacksOnly) { break }
    if ($root.Category -eq 'scratch') { continue }
    Write-Host "Scanning $($root.Item.FullName)"
    try { Assert-CleanupPath $root.Item.FullName } catch { Write-Warning $_.Exception.Message; continue }
    if ($root.Children) {
        foreach ($child in Get-ChildItem -LiteralPath $root.Item.FullName -Force) {
            Add-CleanupCandidate $child $root.Category
        }
    } else { Add-CleanupCandidate $root.Item $root.Category }
}

$ordered = @($candidates | Sort-Object Bytes -Descending)
Write-Progress -Activity 'Scanning cleanup candidates' -Completed
$totalBytes = 0L
foreach ($item in $ordered) { $totalBytes += $item.Bytes }
Write-Host "Automatic cleanup: $($ordered.Count) artifacts ($(Format-CleanupBytes $totalBytes))"
$removed = 0
$reclaimed = 0L
$processed = 0
foreach ($candidate in $ordered) {
    if ($TargetFreeSpaceGB -gt 0 -and (Get-CleanupFreeBytes) -ge $TargetFreeSpaceGB * 1GB) { break }
    $processed++
    Write-CleanupStatus "Checking artifact $processed/$($ordered.Count), removed $removed ($(Format-CleanupBytes $reclaimed)): $($candidate.Path)"
    Write-Verbose "[AUTO] $(Format-CleanupBytes $candidate.Bytes) | $($candidate.Category) | $($candidate.Path)"
    Write-Progress -Activity 'Removing generated artifacts' -Status $candidate.Path
    if ($dryRun) { continue }
    Assert-CleanupIdle
    if (Test-CleanupGitProtection $candidate.Path) { Write-Warning "Now protected by Git: $($candidate.Path)"; continue }
    try {
        if ($candidate.Category -eq 'superseded-build' -or $selectedTemp.Count) {
            # Split generated outputs still belong to their enclosing producer's locks
            $parent = [IO.Path]::GetDirectoryName($candidate.Path)
            while ($parent -and -not $parent.Equals($RepositoryRoot, $comparison)) {
                Assert-CleanupPath $parent
                Assert-CleanupDirectoryLocks $parent -Temporary:($candidate.Category -eq 'temporary')
                $parent = [IO.Path]::GetDirectoryName($parent)
            }
        }
        if ($candidate.Category -eq 'git-temporary-duplicate') {
            Assert-CleanupPath $candidate.Retained
            if ((Get-FileHash -LiteralPath $candidate.Retained -Algorithm SHA256).Hash -ne $candidate.Digest -or
                (Get-FileHash -LiteralPath $candidate.Path -Algorithm SHA256).Hash -ne $candidate.Digest) {
                Write-Warning "Duplicate pack bytes changed; preserving $($candidate.Path)"
                continue
            }
            # Hashing large packs takes time; recheck producer activity afterwards
            Assert-CleanupIdle
        } elseif ($candidate.Retained) {
            $replacement = Get-CleanupTreeInfo $candidate.Retained -AllowBuildDependencies
            if ($replacement.Latest -lt $candidate.Latest) {
                Write-Warning "Newer retained build is no longer available; preserving $($candidate.Path)"
                continue
            }
        }
        $current = Get-CleanupTreeInfo $candidate.Path -AllowBuildDependencies:($candidate.Category -in @('superseded-build', 'temporary')) `
            -IncludeCreationTime:($candidate.Category -like 'regression-payload*' -or $candidate.Category -in @('temporary', 'git-temporary-duplicate')) `
            -IgnoreRootWriteTime:($candidate.Category -eq 'regression-payload-group') `
            -AllowEmulatorLockMarkers:($candidate.Category -eq 'temporary')
        if ($current.Latest -ne $candidate.Latest -or $current.Bytes -ne $candidate.Bytes -or
            $current.Count -ne $candidate.Count -or ($candidate.Days -gt 0 -and $current.Latest -gt [DateTime]::UtcNow.AddDays(-$candidate.Days))) {
            Write-Warning "Changed since scan; preserving $($candidate.Path)"
            continue
        }
        if ($PSCmdlet.ShouldProcess($candidate.Path, 'Delete generated artifact')) {
            # The full tree and its ancestors were checked immediately above
            Write-CleanupStatus "Deleting $(Format-CleanupBytes $current.Bytes), $($current.Count) files: $($candidate.Path)"
            Remove-Item -LiteralPath $candidate.Path -Recurse -Force -ErrorAction Stop
            $removed++
            $reclaimed += $current.Bytes
        }
    } catch { Write-Warning "Preserved or incompletely removed $($candidate.Path): $($_.Exception.Message)" }
}
Write-Progress -Activity 'Removing generated artifacts' -Completed
if ($dryRun) { Write-Host 'Preview only: no files deleted and no prompts answered' }
if ($javaCleanup) {
    $removed += $javaCleanup.Count
    $reclaimed += $javaCleanup.Bytes
}
Write-Host "Removed $removed artifacts ($(Format-CleanupBytes $reclaimed)); sizes are logical bytes, not guaranteed disk savings"
if ($TargetFreeSpaceGB -gt 0) {
    $free = Get-CleanupFreeBytes
    Write-Host ('Free space: {0:n2} GiB; target: {1:n2} GiB' -f ($free / 1GB), $TargetFreeSpaceGB)
    if (-not $dryRun -and $free -lt $TargetFreeSpaceGB * 1GB) {
        throw 'Eligible cleanup did not reach the requested free-space target'
    }
}
