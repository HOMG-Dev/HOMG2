param(
	[Parameter(Mandatory = $true)]
	[string]$EngineRoot,
	[string]$ArchiveDirectory
)

$ErrorActionPreference = "Stop"
$RepositoryRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$SourceCommit = (& git -C $RepositoryRoot rev-parse HEAD).Trim()
if ($LASTEXITCODE -ne 0 -or $SourceCommit.Length -lt 12) {
	throw "Could not determine the source commit for this package."
}
if ([string]::IsNullOrWhiteSpace($ArchiveDirectory)) {
	$ArchiveDirectory = Join-Path $RepositoryRoot "game/Saved/M2B1/Win64-$($SourceCommit.Substring(0, 12))"
}

$PackageScript = Join-Path $RepositoryRoot "doc/m2-a1/Package-Win64.ps1"
& $PackageScript -EngineRoot $EngineRoot -ArchiveDirectory $ArchiveDirectory
exit $LASTEXITCODE
