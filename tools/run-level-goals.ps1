#Requires -Version 7.0
param(
    [int[]]$Level,
    [ValidateSet('r80','native','standard')][string]$Mode = 'r80',
    [string]$GameDirectory = (Join-Path $env:TEMP 'chlorium-port-dd1001f/orbit-2091/game'),
    [switch]$Run
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$goals = @(Get-Content -LiteralPath (Join-Path $PSScriptRoot 'level-goals.json') -Raw | ConvertFrom-Json)
if ($Level) {
    foreach ($id in $Level) { if ($id -notin $goals.level) { throw "Unknown level $id" } }
    $goals = @($goals | Where-Object { $_.level -in $Level })
}
if (!$Run) { $goals | Select-Object level,name,fps,from,to; return }

# The regular installation and its profile must never be staging directories.
$game = [IO.Path]::GetFullPath($GameDirectory)
$name = 'ChloriumOrbit2091_dd1001f'
$exe = Join-Path $game "$name.exe"
$profile = Join-Path $env:LOCALAPPDATA $name
$mods = Join-Path $game 'geode/mods'
function Assert-LocalFolder([string]$Path) {
    $folder = Get-Item -LiteralPath $Path -Force
    if (!$folder.PSIsContainer) { throw "Directory required: $Path" }
    while ($folder) {
        if ($folder.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Linked directory: $folder" }
        $folder = $folder.Parent
    }
}
function Get-FileDigest([string]$Path) {
    if ((Get-Item -LiteralPath $Path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Refusing a linked file: $Path"
    }
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}
function Assert-Package([string]$Path,[string]$Id,[string]$Marker) {
    $archive = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $meta = [IO.StreamReader]::new($archive.GetEntry('mod.json').Open())
        try { $manifest = $meta.ReadToEnd() | ConvertFrom-Json } finally { $meta.Dispose() }
        if ($manifest.id -ne $Id -or $manifest.geode -ne '6.0.0' -or $manifest.gd.win -ne '2.2091') {
            throw "Incorrect package target: $Path"
        }
        $dll = $archive.GetEntry("$Id.dll")
        if (!$dll -or $dll.Length -gt 64MB) { throw "Invalid DLL: $Path" }
        $reader = [IO.StreamReader]::new($dll.Open(),[Text.Encoding]::ASCII,$false)
        try { if (!$reader.ReadToEnd().Contains($Marker)) { throw "Missing $Marker in $Path" } }
        finally { $reader.Dispose() }
    } finally { $archive.Dispose() }
}

$pinned = @{
    "$name.exe" = '4EEE06D5C2E2213B4BA2B1F6233DD426BBDD0E9B29D7C375E499516B6F8F69D5'
    'Geode.dll' = '03957F271967146333DF0567D3694506A9232289A3AB3A509B53C93606B7FFC5'
    'libcocos2d.dll' = '79C2F6567E5851225520803F460C6C5F6F49A2EAC9AFB8F3BD88D4C5697BEF4E'
    'Resources/GJ_GameSheet.png' = '210D0D16A27730024452CD4842B20E79403AA2BB8F535B1E5F60E2847A8DDCEE'
    'Resources/GJ_GameSheet.plist' = '82BA30AB2AC843A8030A487DBA350518D48C759CDB5B9C30FC3F9DCC80F0D42E'
    'Resources/game_bg_01_001.png' = '13B9957C35540AE48DE1A6FA8730650867D184AC94468854821183F35F464C74'
    'Resources/bigFont.fnt' = '7832D92D1CC56406FE13A4B8CA2E7F12F10622AF35A39D9A7CF40626273C8071'
    'geode/mods/geode.node-ids.geode' = 'AE4F7B0C8A327B6F01313EDA5A03AB6C40AB3F7351ECD13B687491E8EEAC98A7'
}
$packages = @{'local.chlorium.audit' = (Join-Path $root 'dist-goals-2091/local.chlorium.audit.geode')}
$markers = @{'local.chlorium.audit' = 'CHLORIUM_FRAME_GOALS_2091'}
if ($Mode -ne 'native') {
    $dir = if ($Mode -eq 'r80') { 'dist-resident-2091' } else { 'dist' }
    $packages['local.chlorium'] = Join-Path $root "$dir/local.chlorium.geode"
    if ($Mode -eq 'standard' -and !(Test-Path -LiteralPath $packages['local.chlorium'])) {
        $packages['local.chlorium'] = Join-Path (Split-Path -Parent $game) 'packages/normal/dist/local.chlorium.geode'
    }
    $markers['local.chlorium'] = if ($Mode -eq 'r80') { 'CHLORIUM_RESIDENT_GROUPS_GD2091' } else { 'CHLORIUM_NATIVE_CANONICAL_BACKEND_V10' }
}
$python = (Get-Command python.exe -CommandType Application | Select-Object -First 1).Source
$campaign = Join-Path $root ("audit-artifacts/goals-" + [DateTime]::UtcNow.ToString('yyyyMMdd-HHmmss') + "-" + $Mode)
if (Test-Path -LiteralPath $campaign) { throw "Report already exists: $campaign" }
$missed = @()
foreach ($goal in $goals) {
    if (Get-Process -Name $name,GeometryDash -ErrorAction SilentlyContinue) { throw 'A game instance is running' }
    foreach ($path in @($game,"$game/Resources",$mods,$profile,"$profile/geode")) { Assert-LocalFolder $path }
    if ((Test-Path -LiteralPath "$game/GeometryDash.exe") -or (Test-Path -LiteralPath "$game/geode/update")) {
        throw 'Use the dedicated copy without the main executable or queued updates'
    }
    foreach ($item in $pinned.GetEnumerator()) {
        if ((Get-FileDigest (Join-Path $game $item.Key)) -ne $item.Value) { throw "Changed fixture: $($item.Key)" }
    }
    if (Get-ChildItem -LiteralPath $mods -Force | Where-Object Name -ne 'geode.node-ids.geode') {
        throw 'The isolated mods folder must contain only Node IDs before staging'
    }
    $folder = Join-Path $campaign ([string]$goal.level)
    New-Item -ItemType Directory -Path $folder | Out-Null
    $report = Join-Path $folder "auto-$($goal.level)-$Mode.jsonl"
    $staged = @{}
    $process = $null
    try {
        foreach ($id in $packages.Keys) {
            $source = $packages[$id]
            $hash = Get-FileDigest $source
            Assert-Package $source $id $markers[$id]
            $dest = Join-Path $mods "$id.geode"
            [IO.File]::Copy($source,$dest,$false)
            $staged[$id] = $hash
            if ((Get-FileDigest $dest) -ne $hash) { throw "Package changed during staging: $id" }
        }
        $info = [Diagnostics.ProcessStartInfo]::new($exe)
        $info.WorkingDirectory = $game
        $info.UseShellExecute = $false
        foreach ($key in @($info.Environment.Keys)) { if ($key -like 'CHLORIUM_*') { $info.Environment.Remove($key) | Out-Null } }
        $info.Environment['CHLORIUM_EXPECTED_SAVE_DIR'] = $profile
        $info.Environment['CHLORIUM_AUDIT_OUTPUT'] = $report
        $info.Environment['CHLORIUM_BENCHMARK_LEVEL'] = [string]$goal.level
        $info.Environment['CHLORIUM_BENCHMARK_SECONDS'] = '600'
        $info.Environment['CHLORIUM_KEEP_CAMERA_SHAKE'] = '1'
        if ($Mode -eq 'native') { $info.Environment['CHLORIUM_AUDIT_NATIVE'] = '1' }
        $receipt = @{started_utc=[DateTime]::UtcNow.ToString('o'); goal=$goal; mode=$Mode; game=$pinned; packages=$staged}
        $receipt | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$report.provenance.json"
        Write-Output "$($goal.name) | $($goal.fps) FPS | $Mode | $report"
        $process = [Diagnostics.Process]::Start($info)
        $process.WaitForExit()
        if (!(Test-Path -LiteralPath $report)) { throw "Game exited without a report, code $($process.ExitCode)" }
        $data = Join-Path $folder "references/level-$($goal.level).level"
        if (Test-Path -LiteralPath $data) { $receipt.level_sha256 = Get-FileDigest $data }
        $receipt.events_sha256 = Get-FileDigest $report
        if (Test-Path -LiteralPath "$report.frames.csv") { $receipt.frames_sha256 = Get-FileDigest "$report.frames.csv" }
        $receipt.exit_code = $process.ExitCode
        $receipt | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath "$report.provenance.json"
    } finally {
        if (!$process -or $process.HasExited) {
            Assert-LocalFolder $mods
            foreach ($id in $staged.Keys) {
                $dest = Join-Path $mods "$id.geode"
                if ((Test-Path -LiteralPath $dest) -and (Get-FileDigest $dest) -eq $staged[$id]) {
                    Remove-Item -LiteralPath $dest
                }
            }
        }
    }
    $result = & $python -B (Join-Path $PSScriptRoot 'score-level-goals.py') $report
    $scoreStatus = $LASTEXITCODE
    $result | Set-Content -LiteralPath "$report.score.json"
    if ($scoreStatus -notin @(0,3) -or $process.ExitCode) { throw "Invalid traversal. $result" }
    $summary = $result | ConvertFrom-Json
    if (!$summary.valid) { throw "Invalid score. $result" }
    if (($scoreStatus -eq 0) -ne $summary.passed) { throw 'Inconsistent score status' }
    if (!$summary.passed) { $missed += $goal.name }
    $summary | Select-Object passed,missing_percent_bins
    $summary.overall | Select-Object frames,average_fps,over_budget,longest_over_budget_run,p99_ms,worst
}
if ($missed) { Write-Warning ("Frame goals missed: " + ($missed -join ', ')); exit 3 }
