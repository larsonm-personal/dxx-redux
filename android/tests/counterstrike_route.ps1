# Run one Counterstrike scenario twice, checking the live flight and its published record
param(
    [Parameter(Mandatory)][int]$Level,
    [Parameter(Mandatory)][string[]]$ExpectedObjectives,
    [scriptblock]$CheckRun,
    [switch]$NoBuild
)

$ErrorActionPreference = 'Stop'
$repoRoot = Split-Path (Split-Path $PSScriptRoot)
$runner = Join-Path $repoRoot 'android/helpers/regenerate_all_guidebot_simulations.ps1'
$output = Join-Path $repoRoot "android/temp/counterstrike_level_$Level/run_$(Get-Date -Format 'yyyyMMdd_HHmmss_fff')"
& $runner -Mode Headless -MissionJson Counterstrike.json -ExactMissionJson -Level $Level -Repeat 2 -NoBuild:$NoBuild -OutputRoot $output
if ($LASTEXITCODE -ne 0) { throw "Counterstrike level $Level simulation failed" }

$results = Join-Path $output 'results'
$files = @(Get-ChildItem -LiteralPath $results -File -Filter '*_run_*.json' |
        Where-Object Name -Match '_run_[0-9]+\.json$' | Sort-Object Name)
if ($files.Count -ne 2) { throw "Expected two Counterstrike level $Level results, found $($files.Count)" }

$first = $null
foreach ($file in $files) {
    $text = [IO.File]::ReadAllText($file.FullName)
    $result = $text | ConvertFrom-Json
    if ($result.status -ne 'confirmed') {
        throw "Counterstrike level $Level was $($result.status): $($result.problem)"
    }
    $labels = @($result.objectives.label)
    if (Compare-Object $ExpectedObjectives $labels -SyncWindow 0 -CaseSensitive) {
        throw "Counterstrike level $Level objectives changed: $($labels -join ', ')"
    }
    if ($CheckRun) {
        $log = [IO.File]::ReadAllText((Join-Path $output "logs/$($file.BaseName).log"))
        & $CheckRun $result $log
    }
    if ($null -ne $first -and $first -cne $text) { throw "Counterstrike level $Level repeated runs differed" }
    $first = $text
}

$record = Get-Content -LiteralPath (Join-Path $results 'Counterstrike.simulation.json') -Raw | ConvertFrom-Json
$entry = @($record.levels | Where-Object level_num -eq $Level)
if ($entry.Count -ne 1 -or $entry[0].status -ne 'ok') { throw "Counterstrike level $Level completion disagrees with metadata" }
Write-Host "Counterstrike level $Level passed twice in $($result.frames) frames"
