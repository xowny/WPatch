<#
measure_boot.ps1 - measure the game's boot, and record which build and config produced it.

WHY THIS EXISTS

The performance criterion asks for before/after numbers. No log WPatch writes
carries one: the plugin has no clock on its own lines, so it can describe what it
did but not how long the game took. That leaves an external measurement, and this
script is that measurement, so the exercise is one command instead of a
hand-assembled stopwatch.

WHAT IT MEASURES, AND WHAT THAT IS NOT

It times process start -> the game's first visible window. That is a real,
comparable number for boot work (B2/B4/E2 all act in the pre-window stretch), and
it is NOT frame time, NOT time-to-main-menu, and NOT the same thing as "the game
is ready to play". It is labelled that way in the output and in the CSV so nobody
downstream reads more into it than it says.

WHY IT DOES NOT CLOSE THE GAME

An automated A/B needs the game started and stopped N times, which means killing
a process the user may be playing. This does one run, leaves the game running for
them, and records a row. Two rows - one with a key off, one with it on - are the
A/B, and the CSV is where both land.

USAGE

    # measure one boot and leave the game running
    powershell -File tools\measure_boot.ps1 -Label "LazyBootRegistry=1"

    # re-parse the existing log without launching anything (no game, no side effects)
    powershell -File tools\measure_boot.ps1 -DryRun

The CSV is analysis/scratch/wave15/boot_measurements.csv. Nothing else is written.
#>
[CmdletBinding()]
param(
    [string]$Label   = "",
    [int]   $TimeoutSeconds = 180,
    [string]$GameDir = "C:\Program Files (x86)\Steam\steamapps\common\WWE 2K23",
    [string]$Exe     = "WWE2K23_x64.exe",
    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$root = "D:\DESKTOP\wwe23-mf\wpatch"
$csv  = Join-Path $root "analysis\scratch\wave15\boot_measurements.csv"
$exePath = Join-Path $GameDir $Exe
$logPath = Join-Path $GameDir "WPatch.log"
$iniPath = Join-Path $GameDir "WPatch.ini"

function Read-LogFacts {
    param([string]$Path)
    $facts = [ordered]@{ build = ""; version = ""; keys_on = ""; game_version = ""; applied = ""; faults = "" }
    if (-not (Test-Path $Path)) { return $facts }
    foreach ($line in [System.IO.File]::ReadAllLines($Path)) {
        if ($line -match '^WPatch (\S+)$')                        { $facts.version = $Matches[1] }
        elseif ($line -match 'self: build id=(0x[0-9a-f]+)')      { $facts.build = $Matches[1] }
        elseif ($line -match '^host: game version=(\S+) ')        { $facts.game_version = $Matches[1] }
        elseif ($line -match '^patches: on=(.*)$')                { $facts.keys_on = $Matches[1] }
        elseif ($line -match 'init: game patches: (\d+) applied') { $facts.applied = $Matches[1] }
        elseif ($line -match 'hook faults seen this session: (\d+)') { $facts.faults = $Matches[1] }
    }
    return $facts
}

function Read-IniState {
    param([string]$Path)
    if (-not (Test-Path $Path)) { return @{} }
    $h = @{}
    foreach ($line in [System.IO.File]::ReadAllLines($Path)) {
        if ($line -match '^\s*([A-Za-z][A-Za-z0-9]*)\s*=\s*([^;#]*)') {
            $h[$Matches[1]] = $Matches[2].Trim()
        }
    }
    return $h
}

if ($DryRun) {
    Write-Host "DRY RUN - parsing the existing log only, nothing is launched, nothing is written."
    $f = Read-LogFacts $logPath
    $i = Read-IniState $iniPath
    Write-Host ("  version      : {0}" -f $f.version)
    Write-Host ("  build id     : {0}" -f $f.build)
    Write-Host ("  game version : {0}" -f $f.game_version)
    Write-Host ("  applied      : {0}" -f $f.applied)
    Write-Host ("  faults       : {0}" -f $f.faults)
    Write-Host ("  keys on      : {0}" -f $f.keys_on)
    Write-Host ("  ini keys     : {0} (Diagnostics={1}, Enabled={2})" -f $i.Count, $i['Diagnostics'], $i['Enabled'])
    if (-not $f.build) { Write-Host "  NOTE: no 'self: build id' line found - is the log from a WPatch session?" }
    exit 0
}

if (-not (Test-Path $exePath)) { throw "game executable not found: $exePath" }

# The log is rewritten per launch, so a stale one cannot be read as this run's.
$logBefore = if (Test-Path $logPath) { (Get-Item $logPath).LastWriteTimeUtc } else { [datetime]::MinValue }

Write-Host "launching $exePath"
$start = Get-Date
$proc  = Start-Process -FilePath $exePath -WorkingDirectory $GameDir -PassThru

$visible = $null
$deadline = $start.AddSeconds($TimeoutSeconds)
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 25
    $p = Get-Process -Id $proc.Id -ErrorAction SilentlyContinue
    if (-not $p) { break }                       # exited early: report that, do not invent a number
    $p.Refresh()
    if ($p.MainWindowHandle -ne 0) {
        $visible = (Get-Date) - $start
        break
    }
}

if ($null -eq $visible) {
    Write-Host "NO MEASUREMENT: the process never produced a visible main window within $TimeoutSeconds s."
    Write-Host "  Nothing was written to the CSV - a missing number is not a number."
    exit 2
}

# Let the plugin finish writing its startup block before reading it.
Start-Sleep -Seconds 3
$f = Read-LogFacts $logPath
$i = Read-IniState $iniPath

if ((Test-Path $logPath) -and (Get-Item $logPath).LastWriteTimeUtc -le $logBefore) {
    Write-Host "WARNING: WPatch.log was not rewritten by this launch, so the build id below may describe an older run."
}

if (-not (Test-Path (Split-Path $csv))) { New-Item -ItemType Directory -Force -Path (Split-Path $csv) | Out-Null }
if (-not (Test-Path $csv)) {
    "utc,label,boot_to_first_window_ms,build_id,plugin_version,game_version,patches_applied,keys_on_count,diagnostics" |
        Set-Content -Encoding ASCII $csv
}
$keysOn = if ($f.keys_on) { ($f.keys_on -split ',').Count } else { 0 }
$row = "{0},{1},{2},{3},{4},{5},{6},{7},{8}" -f `
    (Get-Date).ToUniversalTime().ToString("s"), `
    ($(if ($Label) { $Label } else { "unlabelled" })), `
    [int]$visible.TotalMilliseconds, $f.build, $f.version, $f.game_version, $f.applied, $keysOn, $i['Diagnostics']
Add-Content -Encoding ASCII $csv $row

Write-Host ""
Write-Host ("boot to first visible window : {0} ms" -f [int]$visible.TotalMilliseconds)
Write-Host ("build id                     : {0}" -f $f.build)
Write-Host ("plugin / game version        : {0} / {1}" -f $f.version, $f.game_version)
Write-Host ("patches applied              : {0}   (keys on: {1})" -f $f.applied, $keysOn)
Write-Host ("row appended to              : {0}" -f $csv)
Write-Host ""
Write-Host "The game is still running. Close it, change ONE key in WPatch.ini, run this again"
Write-Host "with a new -Label, and the CSV holds the A/B. Do not compare runs whose build id differs."
