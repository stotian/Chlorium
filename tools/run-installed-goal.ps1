# Windows / Steam only. Run once with -Run after closing GD normally.
[CmdletBinding()]
param(
    [int]$Level=127429461,
    [ValidateSet('r80','reference')][string]$Mode='r80',
    [string]$GameDirectory,
    [switch]$Run
)
$ErrorActionPreference='Stop'
$root=Split-Path -Parent $PSScriptRoot
$goal=@(Get-Content (Join-Path $PSScriptRoot 'level-goals.json') -Raw | ConvertFrom-Json | Where-Object level -eq $Level)
if ($goal.Count -ne 1) {throw 'Select one of the three auto level IDs in level-goals.json'}
if (!$Run) {$goal;return}
if (!$GameDirectory) {
    $steam=(Get-ItemProperty 'HKCU:/Software/Valve/Steam').SteamPath
    $GameDirectory=Join-Path $steam 'steamapps/common/Geometry Dash'
}
$game=(Resolve-Path -LiteralPath $GameDirectory).Path
$exe=Join-Path $game 'GeometryDash.exe'
$mods=Join-Path $game 'geode/mods'
$target=Join-Path $mods 'local.chlorium.audit.geode'
$source=Join-Path $root 'dist-installed-goals/local.chlorium.audit.geode'
$renderer=Join-Path $mods 'local.chlorium.geode'
$python=(Get-Command python -CommandType Application | Select-Object -First 1).Source
function Get-GoalHash([string]$Path) {
    if ((Get-Item -LiteralPath $Path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw "Linked path $Path"}
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}
if (Get-Process -Name GeometryDash -ErrorAction SilentlyContinue) {throw 'Close the running game normally before launching the measurement'}
if ((Get-GoalHash $exe) -ne '4EEE06D5C2E2213B4BA2B1F6233DD426BBDD0E9B29D7C375E499516B6F8F69D5') {throw 'Expected GD 2.2091'}
if (Test-Path -LiteralPath $target) {throw 'An audit package already exists. It will not be overwritten.'}
if ((Get-Item -LiteralPath $mods).Attributes -band [IO.FileAttributes]::ReparsePoint) {throw 'Linked mod folder'}
Add-Type -AssemblyName System.IO.Compression.FileSystem
function Assert-GoalMarker([string]$Path,[string]$Dll,[string]$Marker) {
    $zip=[IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $reader=[IO.StreamReader]::new($zip.GetEntry($Dll).Open(),[Text.Encoding]::ASCII,$false)
        try {if (!$reader.ReadToEnd().Contains($Marker)) {throw "Wrong package $Path"}}
        finally {$reader.Dispose()}
    } finally {$zip.Dispose()}
}
Assert-GoalMarker $source 'local.chlorium.audit.dll' 'CHLORIUM_INSTALLED_GOALS_2091'
Assert-GoalMarker $renderer 'local.chlorium.dll' 'CHLORIUM_RESIDENT_GROUPS_GD2091'
if ($Mode -eq 'reference') {Assert-GoalMarker $renderer 'local.chlorium.dll' 'CHLORIUM_R80_REFERENCE_2091'}
$token=[Guid]::NewGuid().ToString('N')
$report=Join-Path $env:LOCALAPPDATA "GeometryDash/geode/mods/local.chlorium.audit/measurements/$token"
$events=Join-Path $report 'events.jsonl'
$hash=Get-GoalHash $source
$receipt=@{level=$Level;mode=$Mode;renderer=(Get-GoalHash $renderer);audit=$hash;geode=(Get-GoalHash (Join-Path $game 'Geode.dll'));started=[DateTime]::UtcNow.ToString('o')}
$info=[Diagnostics.ProcessStartInfo]::new($exe)
$info.WorkingDirectory=$game
$info.UseShellExecute=$false
foreach ($key in @($info.Environment.Keys)) {if ($key -like 'CHLORIUM_*') {$info.Environment.Remove($key) | Out-Null}}
$info.Environment['CHLORIUM_INSTALLED_LEVEL']=[string]$Level
$info.Environment['CHLORIUM_INSTALLED_MODE']=$Mode
$info.Environment['CHLORIUM_INSTALLED_TOKEN']=$token
Write-Output "report=$report"
[IO.File]::Copy($source,$target,$false)
try {
    if ((Get-GoalHash $target) -ne $hash) {throw 'Package changed during staging'}
    $process=[Diagnostics.Process]::Start($info)
    $clock=[Diagnostics.Stopwatch]::StartNew()
    $previous=''
    do {
        $exited=$process.WaitForExit(2000)
        if (Test-Path -LiteralPath $events) {
            $last=Get-Content -LiteralPath $events -Tail 1 -ErrorAction SilentlyContinue
            if ($last -and $last -ne $previous) {
                $previous=$last
                if ($last -notmatch '"event":"mods"') {Write-Output $last}
                if ($last -match '"event":"end"') {break}
            }
        } elseif ($clock.Elapsed.TotalSeconds -gt 120) {throw 'The game did not arm the installed probe'}
        if ($exited) {throw "Game exited before reporting, code $($process.ExitCode)"}
        if ($clock.Elapsed.TotalMinutes -gt 16) {throw 'No final report. Leaving the game open.'}
    } while ($true)
    $receipt.events=Get-GoalHash $events
    $receipt.frames=Get-GoalHash (Join-Path $report 'frames.csv')
    $receipt | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $report 'provenance.json')
} finally {
    # Never remove an existing or changed package, close the game, or touch saves.
    if ((Test-Path -LiteralPath $target) -and (Get-GoalHash $target) -eq $hash) {Remove-Item -LiteralPath $target}
}
$score=& $python -B (Join-Path $PSScriptRoot 'score-installed-goal.py') $report
$code=$LASTEXITCODE
$score | Set-Content -LiteralPath (Join-Path $report 'score.json')
$score | ConvertFrom-Json | Select-Object valid,passed,frames,average_fps,p99_ms,worst_ms,over_budget,error
exit $code
