function Invoke-MissionRarArchive {
    param(
        [Parameter(Mandatory)][string]$ArchivePath,
        [Parameter(Mandatory)][string]$Destination,
        [switch]$List
    )

    # Keep the bounded extractor's strict mode local to this operation
    . (Join-Path $PSScriptRoot 'bounded_extraction.ps1')

    $tar = Get-Command bsdtar, tar -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $tar) { throw 'RAR support requires bsdtar/libarchive on PATH' }
    $ArchivePath = (Resolve-Path -LiteralPath $ArchivePath).Path
    New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    # Select the decoder before writing any files: libarchive can read the
    # first member of a solid RAR and then fail on the next one
    $limits = @{ OutputDirectory = $Destination; TimeoutSeconds = 120; MaxDiagnosticBytes = 1048576 }
    $result = Invoke-BoundedExtractor @limits -FilePath $tar.Source -ArgumentList @('-tf', $ArchivePath)
    if ($result.ExitCode -eq 0) {
        $entries = @($result.Output | Where-Object { $_ })
        $decoder = $tar.Source
        $arguments = @('-xf', $ArchivePath, '-C', $Destination)
    } elseif (($result.Output -join ' ') -match 'RAR solid archive support unavailable') {
        $sevenZip = Get-Command -Name 7zz, 7z -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if (-not $sevenZip -and $env:ProgramFiles) {
            $sevenZip = Get-Command -Name (Join-Path $env:ProgramFiles '7-Zip/7z.exe') -CommandType Application -ErrorAction SilentlyContinue
        }
        if (-not $sevenZip) { throw "Solid RAR requires a RAR-capable 7-Zip installation: $ArchivePath" }
        $decoder = $sevenZip.Source
        $result = Invoke-BoundedExtractor @limits -FilePath $decoder -ArgumentList @('l', '-slt', '-ba', '-sccUTF-8', '--', $ArchivePath)
        if ($result.ExitCode -ne 0) { throw "Solid RAR listing failed for ${ArchivePath}: $($result.Output -join ' ')" }
        if ($result.Output -match '^(Symbolic Link|Hard Link) = .+') { throw 'RAR contains a link' }
        $entries = @($result.Output | Where-Object { $_ -clike 'Path = *' } | ForEach-Object { $_.Substring(7).Replace('\', '/') })
        if (!$entries.Count) { throw "No entries found in solid RAR: $ArchivePath" }
        if ($entries -match '^/|^[A-Za-z]:|(?:^|/)\.\.(?:/|$)') { throw 'RAR contains a path outside the mission directory' }
        $arguments = @('x', '-y', '-bd', '-bb0', "-o$Destination", '--', $ArchivePath)
    } else {
        throw "RAR listing failed for ${ArchivePath}: $($result.Output -join ' ')"
    }
    if ($entries.Count -gt 4096) { throw 'RAR listing exceeds 4096 entries' }
    if ($List) { return $entries }
    $result = Invoke-BoundedExtractor @limits -FilePath $decoder -ArgumentList $arguments
    if ($result.ExitCode -ne 0) {
        throw "RAR extraction failed for ${ArchivePath}: $($result.Output -join ' ')"
    }
}
