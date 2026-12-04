# M2 A1 Single-Round Entry

The M2 startup configuration reuses the M1 menu, camera, HUD, and lifecycle entry point. It is selected by launching the packaged game with `-M2SingleRound`; pressing the existing Start button then opens the M2 URL option. Since M2 B1 (#70), the M2 menu and restart path load the independent `/Game/Maps/M2/L_M2_Field` map, while the normal M1 launch still uses `/Game/Maps/M1/L_M1_Field`.

M2 starts with two six-person fixture battalions and a 15-second deployment, 95-second spectating phase, and 10-second settlement. At the end of settlement, the round-one snapshot remains visible, the match clock stops, and the HUD offers Restart match. Restart reloads the M2 field with a new session, which also clears the previous world, HUD, markers, and timers.

## Build And Verify

On Windows with Unreal Engine 5.8.4 installed, run:

```powershell
.\doc\m2-a1\Package-Win64.ps1 -EngineRoot "F:\Program Files\Epic Games\UE_5.8"
```

The script builds a Win64 Development package, runs the existing M1 package smoke scenarios, then launches the same executable with `-M2SingleRoundSmokeTest`. That scenario starts through the menu, verifies the two sides and production time budget, shortens the clock for a fast smoke run, reaches single-round settlement twice through the in-game restart action, and checks fresh session, HUD, controller, marker, and clock state after reopening.

For a manual packaged launch, start `HOMG2.exe` with `-M2SingleRound`, then choose Start from the menu. Generated packages and logs are written under `game/Saved/M2A1/` and are not committed.
