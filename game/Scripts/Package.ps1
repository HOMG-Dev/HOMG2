param(
    [Alias('Config')][ValidateSet('Development','Shipping')][string]$Configuration = 'Development',
    [string]$EngineRoot = 'F:/Program Files/Epic Games/UE_5.8',
    [string]$ArchiveDirectory,
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$root = Split-Path $PSScriptRoot -Parent
$project = (Get-Item -LiteralPath (Join-Path $root 'HOMG2.uproject')).FullName
$uat = (Get-Item -LiteralPath (Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat')).FullName
$v = Get-Content -LiteralPath (Join-Path $EngineRoot 'Engine/Build/Build.version') -Raw | ConvertFrom-Json
$version = '{0}.{1}.{2}-{3}+{4}' -f $v.MajorVersion,$v.MinorVersion,$v.PatchVersion,$v.Changelist,$v.BranchName
$maps = @()
$inPackaging = $false
foreach ($line in Get-Content -LiteralPath (Join-Path $root 'Config/DefaultGame.ini') -Encoding UTF8) {
    if ($line -match '^\s*\[([^\]]+)\]') {
        $inPackaging = $Matches[1] -eq '/Script/UnrealEd.ProjectPackagingSettings'
    }
    if (!$inPackaging -or $line -notmatch '^\s*([+.!-]?)MapsToCook\s*=') { continue }
    $op = $Matches[1]
    if ($op -eq '!') { $maps = @(); continue }
    if ($line -notmatch 'FilePath\s*=\s*"(/[^"+]+)"') { throw "Invalid MapsToCook: $line" }
    $map = $Matches[1]
    if ($op -eq '-') { $maps = @($maps -ne $map) }
    elseif ($map -notin $maps) { $maps += $map }
}
if (!$maps.Count) { throw 'Empty MapsToCook in DefaultGame.ini' }
$commit = git -C $root rev-parse HEAD
if ($LASTEXITCODE) { throw 'Cannot resolve git HEAD' }
$status = git -C $root status --porcelain
if ($LASTEXITCODE) { throw 'Cannot read git status' }
if (!$ArchiveDirectory) {
    $ArchiveDirectory = Join-Path $root ("Saved/Packages/Win64/$Configuration/{0:yyyyMMdd-HHmmss-fff}-$PID" -f (Get-Date))
}
$archive = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($ArchiveDirectory)
$log = Join-Path $archive 'BuildCookRun.log'
$manifest = Join-Path $archive 'Version.json'
$uatArgs = @('BuildCookRun',"-project=$project","-archivedirectory=$archive",'-platform=Win64',
    "-clientconfig=$Configuration","-map=$($maps -join '+')",'-noP4','-unattended','-ubtargs=-NoHotReloadFromIDE',
    '-build','-cook','-stage','-pak','-package','-archive','-utf8output')
$record = [ordered]@{
    StartedUtc = [DateTime]::UtcNow.ToString('o'); Platform = 'Win64'; Configuration = $Configuration
    EngineVersion = $version; GitCommit = $commit; GitDirty = [bool]$status; MapsToCook = $maps
    Archive = $archive; Log = $log; Executable = $null; Status = 'Failed'; UatExitCode = $null
}
Write-Host "UE $version Git $commit dirty=$($record.GitDirty)"
Write-Host "`"$uat`" $($uatArgs -join ' ')"
if ($DryRun) { return }
if ((Test-Path -LiteralPath $archive) -and (Get-ChildItem -LiteralPath $archive -Force)) {
    throw "Choose an empty archive directory: $archive"
}
[IO.Directory]::CreateDirectory($archive) | Out-Null
try {
    & $uat @uatArgs 2>&1 | Tee-Object -FilePath $log
    $record.UatExitCode = $LASTEXITCODE
    if ($record.UatExitCode -ne 0) { throw "BuildCookRun failed ($LASTEXITCODE). See $log" }
    $binary = if ($Configuration -eq 'Shipping') { 'HOMG2-Win64-Shipping.exe' } else { 'HOMG2.exe' }
    foreach ($folder in 'Windows','') {
        $exe = Join-Path $archive "$folder/HOMG2/Binaries/Win64/$binary"
        if ((Test-Path -LiteralPath $exe -PathType Leaf) -and (Get-Item -LiteralPath $exe).Length -gt 0) {
            $record.Executable = (Get-Item -LiteralPath $exe).FullName
            break
        }
    }
    if (!$record.Executable) { throw "Missing archived $binary under $archive" }
    $record.Status = 'Succeeded'
    Write-Host "Executable: $($record.Executable)"
} finally {
    $record | ConvertTo-Json | Set-Content -LiteralPath $manifest -Encoding UTF8
    Write-Host "Version: $manifest"
}
