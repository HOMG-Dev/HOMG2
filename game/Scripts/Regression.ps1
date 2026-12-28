param(
    [string]$EngineRoot = 'F:/Program Files/Epic Games/UE_5.8',
    [string]$Map = '/Game/Maps/Snowford/L_Snowford',
    [ValidateRange(1,86400)][int]$TimeoutSeconds = 300,
    [switch]$ExportBaseline
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = Split-Path $PSScriptRoot -Parent
$project = Join-Path $root 'HOMG2.uproject'
$directory = Join-Path $root 'Saved/Regression'
$baseline = Join-Path $PSScriptRoot 'Regression.baseline.gz'
$sourceHash = 'DC2E05BAB9E99E40652CA9ECE69A6AF006B30E0DE51DD8A74C6375EA78104F8D'
$utf8 = [Text.UTF8Encoding]::new($false,$true)

function Read-Events([string]$Path) {
    $started = $false
    foreach ($line in [IO.File]::ReadLines($Path,$utf8)) {
        if ($line -cmatch '^(?:\[[^\]]+\])*LogCombat: (.*)$') {
            $eventText = $Matches[1] -creplace '^Display: ',''
            if ($eventText -cmatch '^Round ') { $started = $true }
            if ($started) { $eventText }
        }
    }
    if ($line -cnotmatch 'Log file closed, ') { throw "Incomplete log: $Path" }
}

function Assert-Rounds([string[]]$Events) {
    if ($Events.Count -ne 12785) { throw "Invalid baseline size: $($Events.Count)" }
    $start = 0
    foreach ($round in 5001,5002) {
        $end = if ($round -eq 5001) { 6784 } else { 12768 }
        if ($Events[$start] -cnotmatch "^Round $round ready\. 16 soldiers\." -or
            $Events[$end] -cnotmatch '^end (\d+\.\d+) winner=[01] elimination remaining \d+ \d+$') {
            throw "Missing round boundary for $round"
        }
        $time = $Matches[1]
        for ($id=0; $id -lt 16; $id++) {
            if (!$Events[$end+1+$id].StartsWith("unit $time $id ",[StringComparison]::Ordinal)) {
                throw "Missing final unit $id in round $round"
            }
        }
        $start = $end+17
    }
}

# Reproduce the checked-in fixture only from the original, byte-identical log.
if ($ExportBaseline) {
    $source = Join-Path $directory 'Before.log'
    if ((Get-FileHash -LiteralPath $source).Hash -ne $sourceHash) { throw 'Unexpected Before.log' }
    $events = @(Read-Events $source)
    Assert-Rounds $events
    $bytes = $utf8.GetBytes(($events -join "`n"))
    $file = [IO.File]::Open($baseline,[IO.FileMode]::CreateNew)
    try {
        $gzip = [IO.Compression.GZipStream]::new($file,[IO.Compression.CompressionMode]::Compress)
        try { $gzip.Write($bytes,0,$bytes.Length) } finally { $gzip.Dispose() }
    } finally { $file.Dispose() }
    (Get-FileHash -LiteralPath $baseline).Hash
    return
}

if ((Get-FileHash -LiteralPath $baseline).Hash -ne 'F6D7C693FCA80E413BDB478E8A0CE6C35A6950BA3A23505F4985547A62FF0791') {
    throw 'Baseline fingerprint mismatch'
}
$file = [IO.File]::OpenRead($baseline)
try {
    $gzip = [IO.Compression.GZipStream]::new($file,[IO.Compression.CompressionMode]::Decompress)
    $reader = [IO.StreamReader]::new($gzip,$utf8)
    try { $expected = $reader.ReadToEnd().Split("`n") } finally { $reader.Dispose() }
} finally { $file.Dispose() }
Assert-Rounds $expected
if ($Map -notmatch '^/Game/[\w/]+$') { throw 'Use a /Game/... map package name' }
$editor = Join-Path $EngineRoot 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
[IO.Directory]::CreateDirectory($directory) | Out-Null
$log = Join-Path $directory ("Run-{0:yyyyMMdd-HHmmss-fff}-$PID.log" -f (Get-Date))
Write-Host "Log: $log"
$launch = @("`"$project`"",$Map,'-game','-nullrhi','-unattended','-nosound','-nop4','-NoSplash',
    '-UseFixedTimeStep','-FPS=60','-CombatCheck','-CombatTrace','-CombatSeed=5001',
    '-CombatRounds=2','-CombatAuditLimit=1200',"-abslog=`"$log`"")
$process = Start-Process -FilePath $editor -ArgumentList $launch -WorkingDirectory $root -PassThru -WindowStyle Hidden
if (!$process.WaitForExit($TimeoutSeconds*1000)) {
    $process.Kill()
    throw "Regression timed out after $TimeoutSeconds seconds"
}
if ($process.ExitCode -ne 0) { throw "Editor exit $($process.ExitCode)" }
$i = 0
Read-Events $log | ForEach-Object {
    if ($i -ge $expected.Count) { throw "Extra event #$($i+1): $_" }
    if (![string]::Equals($expected[$i],$_,[StringComparison]::Ordinal)) {
        throw "First difference #$($i+1)`nExpected: $($expected[$i])`nActual: $_"
    }
    $i++
}
if ($i -lt $expected.Count) { throw "Missing event #$($i+1): $($expected[$i])" }
Write-Output "PASS exit=0 events=$i Before.sha256=$sourceHash"
Write-Output "5001 (6801): $($expected[6784])"
Write-Output "5002 (5984): $($expected[12768])"
