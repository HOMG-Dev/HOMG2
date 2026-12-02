param(
	[Parameter(Mandatory = $true)]
	[string]$EngineRoot,
	[string]$ArchiveDirectory = (Join-Path $PSScriptRoot "../../game/Saved/M1I1/Win64")
)

$ErrorActionPreference = "Stop"
$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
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
	"-ubtargs=-NoLiveCoding -NoHotReloadFromIDE",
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

$GameExe = Get-ChildItem -LiteralPath $ArchiveDirectory -Filter "HOMG2.exe" -File -Recurse |
	Select-Object -First 1 -ExpandProperty FullName
if (-not $GameExe) {
	throw "Packaged HOMG2.exe was not found under $ArchiveDirectory"
}

$LogDirectory = Join-Path $ArchiveDirectory "SmokeLogs"
New-Item -ItemType Directory -Force -Path $LogDirectory | Out-Null
$Scenarios = @(
	@{ Name = "MenuToBattlefield"; Argument = "-M1PackageSmokeTest"; Expected = @("M1 package smoke: menu loaded", "Starting battlefield travel:", "M1 package smoke: battlefield loaded:") },
	@{ Name = "MenuExit"; Argument = "-M1PackageExitSmokeTest"; Expected = @("Quitting game from the M1 menu") }
)

foreach ($Scenario in $Scenarios) {
	$LogFile = Join-Path $LogDirectory "$($Scenario.Name).log"
	$LaunchOptions = @{ FilePath = $GameExe; ArgumentList = @($Scenario.Argument, "-unattended", "-nop4", "-log=$LogFile"); PassThru = $true; Wait = $true }
	$Process = Start-Process @LaunchOptions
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

Write-Output "Packaged executable: $GameExe"
