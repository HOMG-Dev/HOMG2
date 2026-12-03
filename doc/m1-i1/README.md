# I1 Win64 Development Package

This early package verifies that the default startup map, the M1 menu, and the battlefield map are available outside the editor. It does not wait for the remaining in-match UI work.

## Build and smoke test

Use a Windows machine with Unreal Engine 5.8 installed and enough free space for the staged package. From the repository root, run:

    .\doc\m1-i1\Package-Win64.ps1 -EngineRoot "C:\Program Files\Epic Games\UE_5.8"

The script runs BuildCookRun for Win64 Development with build, cook, stage, pak, and archive enabled. The package and smoke logs are written under game/Saved/M1I1/Win64/ and are intentionally not committed.

The script launches the packaged executable twice with Development-only smoke switches:

- M1PackageSmokeTest starts from the configured menu, calls the same start handler used by the Start button, confirms that the battlefield GameMode starts, then exits the process.
- M1PackageExitSmokeTest starts from the configured menu and calls the same exit handler used by the Exit button.

Both runs must exit successfully and write their expected log markers. The test fails on missing-package or travel-failure log messages. These switches are compiled out of Shipping builds.

## Configuration

DefaultEngine.ini sets the M1 menu as the game default map and uses AM1MenuGameMode as the global default GameMode. DefaultGame.ini explicitly lists both M1 maps in MapsToCook. The battlefield map retains its map-specific field GameMode override.

## Result record

Record the engine version, source commit, package location, both smoke-test results, and any platform-specific limitations when running the script. The package is a Development build and is intended for early workflow verification, not distribution.

### Local verification on 2026-12-03

- Unreal Engine 5.8.4 Win64 Development build, cook, stage, pak, and archive completed successfully.
- The UFS manifest contained both M1 maps after moving MapsToCook into DefaultGame.ini.
- Launching the packaged game executable, both with and without the smoke-test switch, exited with code 777006 before a game log was created. UE 5.8 defines this as CrashDuringStaticInit. The executable startup and menu-to-battlefield/exit acceptance therefore remain unverified and must not be marked complete based on the successful package build alone.

### Static-initialization diagnosis on 2026-12-03

- A Windows debug-event capture exposed the underlying `0xC0000005` access violation: a write to `0x10` while registering `UScriptStruct` reflection metadata. The stack identifies `TDeferredRegistry<UScriptStruct>::AddRegistration`, called by the generated static initializer for `FieldMatchSession.gen.cpp` at line 3056.
- A separate `-NoUnity` Development build completed build, cook, stage, pak, and archive, but its packaged executable reproduced the same null-address write during struct registration. This rules out Unity translation-unit merging as the cause.
- A `-Modular` packaging experiment did not link: the installed engine lacks `UnrealGame-SlateCore.lib`. It produced no testable package.
- Startup remains blocked before menu creation. The issue acceptance is not met; do not merge the PR or close the issue until both packaged smoke scenarios pass.
