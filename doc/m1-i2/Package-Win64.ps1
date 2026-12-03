param(
	[Parameter(Mandatory = $true)]
	[string]$EngineRoot
)

$ErrorActionPreference = "Stop"
$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$SourceCommit = (& git -C $RepositoryRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $SourceCommit.Length -lt 12) {
	throw "Could not determine the source commit for this build."
}

$BuildVersion = "M1-I2-$($SourceCommit.Substring(0, 12))"
$ArchiveDirectory = Join-Path $RepositoryRoot "game/Saved/M1I2/$BuildVersion"
$PackageScript = Join-Path $RepositoryRoot "doc/m1-i1/Package-Win64.ps1"
& $PackageScript -EngineRoot $EngineRoot -ArchiveDirectory $ArchiveDirectory
if ($LASTEXITCODE -ne 0) {
	throw "The M1-I2 package build or acceptance smoke failed."
}

$Manifest = [ordered]@{
	Version = $BuildVersion
	SourceCommit = $SourceCommit
	Engine = "Unreal Engine 5.8.4"
	Target = "Win64 Development"
	BuiltAtUtc = [DateTime]::UtcNow.ToString("yyyy-MM-ddTHH:mm:ssZ")
	Acceptance = "Passed"
}
$PackageRoot = $ArchiveDirectory
if (-not (Test-Path -LiteralPath (Join-Path $PackageRoot "HOMG2/Binaries/Win64/HOMG2.exe"))) {
	$PackageRoot = Join-Path $ArchiveDirectory "Windows"
}
$ManifestPath = Join-Path $PackageRoot "HOMG2/BuildInfo.json"
$ManifestDirectory = Split-Path -Parent $ManifestPath
New-Item -ItemType Directory -Force -Path $ManifestDirectory | Out-Null
[System.IO.File]::WriteAllText($ManifestPath, ($Manifest | ConvertTo-Json -Depth 4) + [Environment]::NewLine, [System.Text.UTF8Encoding]::new($false))

Write-Output "Build version: $BuildVersion"
Write-Output "Source commit: $SourceCommit"
Write-Output "Build manifest: $ManifestPath"
Write-Output "Package directory: $(Join-Path $PackageRoot 'HOMG2')"
