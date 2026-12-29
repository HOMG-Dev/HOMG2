param(
    [string]$EngineRoot = 'F:\Program Files\Epic Games\UE_5.8',
    [ValidateRange(0,1000000000)][int]$Seed = 323,
    [switch]$AutoStart,
    [switch]$Trace
)

# Uses the compiled editor target in a separate, playable game window.
$ErrorActionPreference = 'Stop'
$Editor = Join-Path $EngineRoot 'Engine\Binaries\Win64\UnrealEditor.exe'
$Project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\HOMG2.uproject')).Path
if (-not (Test-Path -LiteralPath $Editor -PathType Leaf)) {
    throw "UnrealEditor.exe was not found under $EngineRoot. Set -EngineRoot to the UE installation."
}
$LaunchArguments = @($Project, '/Game/Maps/Snowford/L_Snowford', '-game', '-windowed',
    '-ResX=1600', '-ResY=900', '-NoSplash', '-CombatCombinedArms', "-CombatSeed=$Seed")
if ($AutoStart) { $LaunchArguments += '-CombatAutoStart' }
if ($Trace) { $LaunchArguments += '-CombatTrace' }
& $Editor @LaunchArguments
