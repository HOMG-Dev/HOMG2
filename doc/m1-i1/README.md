# I1 Win64 Development Package

This early package verifies that the default startup map, the M1 menu, and the battlefield map are available outside the editor. It does not wait for the remaining in-match UI work.

## Build and smoke test

Use a Windows machine with Unreal Engine 5.8 installed and enough free space for the staged package. From the repository root, run:

    .\doc\m1-i1\Package-Win64.ps1 -EngineRoot "C:\Program Files\Epic Games\UE_5.8"

The script runs BuildCookRun for Win64 Development with build, cook, stage, pak, and archive enabled. The package and smoke logs are written under game/Saved/M1I1/Win64/ and are intentionally not committed.

The script launches the packaged executable with Development-only smoke switches:

- M1PackageSmokeTest starts from the configured menu, calls the same start handler used by the Start button, confirms that the battlefield GameMode starts, then exits the process.
- M1PackageExitSmokeTest starts from the configured menu and calls the same exit handler used by the Exit button.
- M1ReturnToMenuSmokeTest exercises Esc cancellation of an active skill selection, opens the pause menu on the next Esc, continues without resetting the match, then returns to the main menu and starts two consecutive fresh matches. It checks fresh round-one state, selection cleanup, one HUD, and one active input context after each restart before exiting.

All runs must exit successfully and write their expected log markers. The test fails on missing-package or travel-failure log messages. These switches are compiled out of Shipping builds.

## Configuration

DefaultEngine.ini sets the M1 menu as the game default map and uses AM1MenuGameMode as the global default GameMode. DefaultGame.ini explicitly lists both M1 maps in MapsToCook. The battlefield map retains its map-specific field GameMode override.

## Result record

Record the engine version, source commit, package location, both smoke-test results, and any platform-specific limitations when running the script. The package is a Development build and is intended for early workflow verification, not distribution.

### Local verification on 2026-12-03

- Unreal Engine 5.8.4 Win64 Development build, cook, stage, pak, and archive completed successfully.
- The UFS manifest contained both M1 maps after moving MapsToCook into DefaultGame.ini.
- The first package exited with code 777006 (`CrashDuringStaticInit`) before creating a game log. This was later traced to the packaging build flags and resolved; see the diagnosis and final verification below.

### Static-initialization diagnosis on 2026-12-03

- A Windows debug-event capture exposed the underlying `0xC0000005` access violation: a write to `0x10` while registering `UScriptStruct` reflection metadata. The stack identifies `TDeferredRegistry<UScriptStruct>::AddRegistration`, called by the generated static initializer for `FieldMatchSession.gen.cpp` at line 3056.
- `-NoLiveCoding` made the project's generated `FStructRegisterCompiledInInfo` entries 40 bytes while the installed UE 5.8.4 registration code iterated them with a 48-byte stride. The second entry's fields were therefore read at the wrong offsets, producing the null `Info` pointer and the startup crash. `-NoUnity` reproduced this same layout mismatch; Unity was not the cause.
- A separate `-NoUnity` Development build completed build, cook, stage, pak, and archive, but its packaged executable reproduced the same null-address write during struct registration. This rules out Unity translation-unit merging as the cause.
- A `-Modular` packaging experiment did not link: the installed engine lacks `UnrealGame-SlateCore.lib`. It produced no testable package.
- Removing `-NoLiveCoding` while retaining `-NoHotReloadFromIDE` restored the matching registration layout. The resulting packaged game passed both smoke scenarios: menu-to-battlefield and menu exit, each with exit code 0 and all expected log markers.

### Final package verification on 2026-12-03

- Engine: Unreal Engine 5.8.4; target: Win64 Development.
- Build, cook, stage, pak, and archive completed successfully with `-NoHotReloadFromIDE` and without `-NoLiveCoding`.
- Final archive: `game/Saved/M1I1/Win64-Final/`.
- `MenuToBattlefield`: passed; menu loaded, travel started, battlefield GameMode loaded, exit code 0.
- `MenuExit`: passed; menu exit handler ran, exit code 0.
- Both logs were checked for missing-package and travel-failure messages; neither reported an error.
