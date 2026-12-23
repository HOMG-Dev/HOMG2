param(
	[Parameter(Mandatory = $true)]
	[string]$EngineRoot,
	[string]$ArchiveDirectory = (Join-Path $PSScriptRoot "../../Saved/M1I1/Win64")
)

$ErrorActionPreference = "Stop"
$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "../../..")).Path
$ProjectFile = Join-Path $RepositoryRoot "game/HOMG2.uproject"
$RunUAT = Join-Path $EngineRoot "Engine/Build/BatchFiles/RunUAT.bat"

if (-not (Test-Path -LiteralPath $RunUAT)) {
	throw "RunUAT.bat was not found under EngineRoot: $EngineRoot"
}

$ArchiveDirectory = [System.IO.Path]::GetFullPath($ArchiveDirectory)
New-Item -ItemType Directory -Force -Path $ArchiveDirectory | Out-Null

$BuildArguments = @(
	"-project=$ProjectFile",
	"-archivedirectory=$ArchiveDirectory",
	"-platform=Win64",
	"-clientconfig=Development",
	"-noP4",
	"-ubtargs=-NoHotReloadFromIDE",
	"-build",
	"-cook",
	"-stage",
	"-pak",
	"-archive",
	"-utf8output"
)
& $RunUAT BuildCookRun @BuildArguments
if ($LASTEXITCODE -ne 0) {
	throw "BuildCookRun failed with exit code $LASTEXITCODE"
}

$PackageRoot = $ArchiveDirectory
$GameExe = Join-Path $PackageRoot "HOMG2/Binaries/Win64/HOMG2.exe"
if (-not (Test-Path -LiteralPath $GameExe)) {
	$PackageRoot = Join-Path $ArchiveDirectory "Windows"
	$GameExe = Join-Path $PackageRoot "HOMG2/Binaries/Win64/HOMG2.exe"
}
if (-not (Test-Path -LiteralPath $GameExe)) {
	throw "Packaged game executable was not found: $GameExe"
}

$LogDirectory = Join-Path $ArchiveDirectory "SmokeLogs"
New-Item -ItemType Directory -Force -Path $LogDirectory | Out-Null
$Scenarios = @(
	@{ Name = "MenuToBattlefield"; Argument = "-M1PackageSmokeTest"; Expected = @("M1 package smoke: menu loaded", "Starting battlefield travel:", "M1 package smoke: battlefield loaded: L_M1_Field") },
	@{ Name = "MenuExit"; Argument = "-M1PackageExitSmokeTest"; Expected = @("Quitting game from the M1 menu") },
	@{ Name = "ReturnToMenuAndRestart"; Argument = "-M1ReturnToMenuSmokeTest"; Expected = @("M1 return smoke: continue preserved this session", "M1 return smoke: returned to menu", "M1 return smoke: previous field input context removed", "M1 return smoke: reopened cleanly with one HUD and input context", "M1 return smoke: returned for second restart", "M1 return smoke: complete") },
	@{ Name = "M1FinalAcceptance"; Argument = "-M1FinalAcceptanceSmokeTest"; Expected = @("M1 final acceptance: started from the main menu", "M1 final acceptance: shop refresh and purchases passed", "M1 final acceptance: dual-slot equipment and empty-inventory rejection passed", "M1 final acceptance: roster modification and full-capacity rejection passed", "M1 final acceptance: insufficient-gold rejection passed", "M1 final acceptance: battalion order committed", "M1 final acceptance: hospital preserved identity and equipment", "M1 final acceptance: spectating phase reached and screenshot requested", "M1 final acceptance: reached round two deployment", "M1 final acceptance: returned to menu after round two", "M1 final acceptance: reopened cleanly with one HUD and input context", "M1 final acceptance: complete; exiting") }
)

foreach ($Scenario in $Scenarios) {
	$LogFile = Join-Path $LogDirectory "$($Scenario.Name).log"
	$LaunchOptions = @{ FilePath = $GameExe; ArgumentList = @("/Game/Maps/M1/L_M1_Menu", $Scenario.Argument, "-unattended", "-nop4", "-abslog=$LogFile"); WorkingDirectory = $PackageRoot; PassThru = $true; Wait = $true }
	$Process = Start-Process -WindowStyle Hidden @LaunchOptions
	if ($Process.ExitCode -ne 0) {
		throw "$($Scenario.Name) exited with code $($Process.ExitCode). See $LogFile"
	}
	if (-not (Test-Path -LiteralPath $LogFile)) {
		throw "$($Scenario.Name) did not produce a log: $LogFile"
	}
	$LogText = Get-Content -LiteralPath $LogFile -Raw
	foreach ($Marker in $Scenario.Expected) {
		if ($LogText -notmatch [regex]::Escape($Marker)) {
			throw "$($Scenario.Name) did not log '$Marker'. See $LogFile"
		}
	}
	if ($LogText -match "Failed to load package|Couldn't find file for package|Battlefield map unavailable|Battlefield travel failed") {
		throw "$($Scenario.Name) reported a map or travel error. See $LogFile"
	}
	Write-Output "$($Scenario.Name): passed (exit $($Process.ExitCode)); log: $LogFile"
}

$EvidenceDirectory = Join-Path $PackageRoot "HOMG2/Saved/M1I2/AcceptanceEvidence"
foreach ($Screenshot in @("Deployment.png", "Spectating.png")) {
	$ScreenshotPath = Join-Path $EvidenceDirectory $Screenshot
	if (-not (Test-Path -LiteralPath $ScreenshotPath) -or (Get-Item -LiteralPath $ScreenshotPath).Length -eq 0) {
		throw "M1 final acceptance screenshot is missing or empty: $ScreenshotPath"
	}
}
Write-Output "M1 final acceptance screenshots: passed; directory: $EvidenceDirectory"

Write-Output "Packaged executable: $GameExe"
