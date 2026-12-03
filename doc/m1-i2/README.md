# M1-I2 Final Acceptance Build

This is the versioned Win64 Development package for the M1 end-to-end acceptance path. The package is built from the current source commit, and its `BuildInfo.json` records the commit and engine version. The generated package, logs, screenshots, and archive are kept under `game/Saved/M1I2/` and are not committed.

## Build

From the repository root on Windows with Unreal Engine 5.8.4 installed:

```powershell
.\doc\m1-i2\Package-Win64.ps1 -EngineRoot "F:\Program Files\Epic Games\UE_5.8"
```

The version is `M1-I2-<12-character source commit>`. The package runs four smoke scenarios: menu-to-battlefield, menu exit, return and two restarts, and the full final acceptance path. The last scenario exercises shop refresh and purchases, both specialization slots, empty inventory rejection, roster replacement and full-capacity rejection, an insufficient-gold purchase, battalion orders, spectating, round two, return to menu, clean restart, and process exit.

## Evidence

The package build fails if any scenario exits unsuccessfully, misses an expected acceptance log marker, or fails to produce non-empty deployment and spectating screenshots. Logs and screenshots are in the versioned package directory:

- `HOMG2/SmokeLogs/`
- `HOMG2/Saved/M1I2/AcceptanceEvidence/Deployment.png`
- `HOMG2/Saved/M1I2/AcceptanceEvidence/Spectating.png`
- `HOMG2/BuildInfo.json`

After acceptance, publish the versioned package as a GitHub release asset and link the release and evidence from issue #39.
