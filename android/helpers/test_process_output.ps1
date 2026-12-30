#!/usr/bin/env pwsh

function Read-SharedProcessOutput {
    param([Parameter(Mandatory = $true)][string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return "" }
    $stream = $null
    $reader = $null
    try {
        $share = [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete
        $stream = [System.IO.FileStream]::new($Path, [System.IO.FileMode]::Open,
            [System.IO.FileAccess]::Read, $share)
        $reader = [System.IO.StreamReader]::new($stream, [System.Text.Encoding]::UTF8, $true)
        return $reader.ReadToEnd()
    } catch {
        return ""
    } finally {
        if ($reader) { $reader.Dispose() }
        elseif ($stream) { $stream.Dispose() }
    }
}

function Add-SharedProcessOutput {
    param(
        [Parameter(Mandatory = $true)][string]$Path,
        [AllowEmptyString()][string]$Text
    )

    if (-not $Text) { return $true }
    $stream = $null
    $writer = $null
    try {
        $directory = Split-Path -Parent $Path
        if ($directory -and -not (Test-Path -LiteralPath $directory -PathType Container)) {
            New-Item -Path $directory -ItemType Directory -Force | Out-Null
        }
        $share = [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete
        $stream = [System.IO.FileStream]::new($Path, [System.IO.FileMode]::Append,
            [System.IO.FileAccess]::Write, $share)
        $writer = [System.IO.StreamWriter]::new($stream, [System.Text.UTF8Encoding]::new($false))
        if ($stream.Length -gt 0) { $writer.WriteLine() }
        $writer.Write($Text)
        if (-not $Text.EndsWith("`n")) { $writer.WriteLine() }
        return $true
    } catch {
        return $false
    } finally {
        if ($writer) { $writer.Dispose() }
        elseif ($stream) { $stream.Dispose() }
    }
}

function Get-TestStatusFromExitCode {
    param(
        # A missing process result must not be coerced to a successful exit.
        [Nullable[int]]$ExitCode,
        [bool]$TimedOut = $false,
        [bool]$SkipDeclared = $false
    )

    if ($TimedOut) { return "TIMEOUT" }
    if ($ExitCode -eq 0) { return "PASS" }
    if ($ExitCode -eq 2 -and $SkipDeclared) { return "SKIP" }
    return "FAIL"
}

function Get-TestProcessOutcome {
    param([Nullable[int]]$ExitCode, [bool]$TimedOut, [string]$Stdout, [string]$Stderr)

    $marker = [regex]::Match("$Stdout`n$Stderr", '(?m)^RESULT:[ \t]*SKIP(?:[ \t]*\((?<reason>[^\r\n]*)\))?[ \t]*\r?$')
    $status = Get-TestStatusFromExitCode -ExitCode $ExitCode -TimedOut $TimedOut -SkipDeclared $marker.Success
    return @{
        Status = $status
        Reason = if ($status -eq 'SKIP') { $marker.Groups['reason'].Value } else { '' }
    }
}
