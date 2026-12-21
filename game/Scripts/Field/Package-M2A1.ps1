param(
	[Parameter(Mandatory = $true)]
	[string]$EngineRoot,
	[string]$ArchiveDirectory
)

$ErrorActionPreference = "Stop"
$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "../../..")).Path
$SourceCommit = (& git -C $RepositoryRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $SourceCommit.Length -lt 12) {
	throw "Could not determine the source commit for this package."
}

if ([string]::IsNullOrWhiteSpace($ArchiveDirectory)) {
	$ArchiveDirectory = Join-Path $RepositoryRoot "game/Saved/M2A1/Win64-$($SourceCommit.Substring(0, 12))"
}
$ArchiveDirectory = [System.IO.Path]::GetFullPath($ArchiveDirectory)
$M1PackageScript = Join-Path $PSScriptRoot "Package-M1I1.ps1"
& $M1PackageScript -EngineRoot $EngineRoot -ArchiveDirectory $ArchiveDirectory
if ($LASTEXITCODE -ne 0) {
	throw "Base Win64 package build or M1 smoke tests failed."
}

$PackageRoot = $ArchiveDirectory
$GameExe = Join-Path $PackageRoot "HOMG2/Binaries/Win64/HOMG2.exe"
if (-not (Test-Path -LiteralPath $GameExe)) {
	$PackageRoot = Join-Path $ArchiveDirectory "Windows"
	$GameExe = Join-Path $PackageRoot "HOMG2/Binaries/Win64/HOMG2.exe"
}
if (-not (Test-Path -LiteralPath $GameExe)) {
	throw "Packaged executable was not found: $GameExe"
}

$LogFile = Join-Path $ArchiveDirectory "SmokeLogs/M2SingleRoundRestart.log"
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $LogFile) | Out-Null
$Process = Start-Process -WindowStyle Hidden -FilePath $GameExe `
	-ArgumentList @("/Game/Maps/M1/L_M1_Menu", "-M2SingleRoundSmokeTest", "-unattended", "-nop4", "-abslog=$LogFile") `
	-WorkingDirectory $PackageRoot -PassThru -Wait
if ($Process.ExitCode -ne 0) {
	throw "M2 single-round smoke exited with code $($Process.ExitCode). See $LogFile"
}
if (-not (Test-Path -LiteralPath $LogFile)) {
	throw "M2 single-round smoke did not produce a log: $LogFile"
}

$LogText = Get-Content -LiteralPath $LogFile -Raw
$Expected = @(
	"M2 single-round smoke: menu started two six-person sides with 15+95+10 budget",
	"Starting battlefield travel: /Game/Maps/M2/L_M2_Field",
	"M2 scene smoke: map=L_M2_Field composition=complete targetsReachable=2 alternateRoute=1 losBlocked=1 coverRemoval=1",
	"M2 scene smoke: scenario API passed; covers=16 routes=2 blockers=2 targets=2",
	"M2 single-round smoke: default Mass forces verified; entities=12 unitMarkers=12 vanguard=6 opposition=6",
	"M2 single-round smoke: Mass position and equipment replacement verified",
	"M2 single-round smoke: final settlement retained; completion=1 winner=1 reason=2 steps=1 ",
	"M2 single-round smoke: restarted from settlement",
	"M2 single-round smoke: restart cleared previous Mass member and recreated 12 entities",
	"M2 single-round smoke: world actors clean; HUDs=1 controllers=1 battalionMarkers=2 unitMarkers=12",
	"M2 single-round smoke: final settlement retained; completion=2 winner=1 reason=5 steps=1900 ",
	"M2 single-round smoke: simultaneous headquarters draw and untouched timeout draw passed across two clean matches"
)
foreach ($Marker in $Expected) {
	if ($LogText -notmatch [regex]::Escape($Marker)) {
		throw "M2 smoke did not log '$Marker'. See $LogFile"
	}
}
if ($LogText -match "M2 single-round smoke: FAILED:") {
	throw "M2 smoke reported a failure. See $LogFile"
}

Write-Output "M2SingleRoundRestart: passed (exit $($Process.ExitCode)); log: $LogFile"
Write-Output "M2 Win64 package: $PackageRoot"
Write-Output "Source commit: $SourceCommit"
