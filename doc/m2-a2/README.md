# M2 A2 Default Mass Forces

Issue #68 moves the two six-person M2 fixtures from snapshot-only data into the world's `UUnitModel` Mass simulation while retaining the session GUIDs as the business identity.

## Runtime behavior

- M2 initializes one Mass entity for every `FFieldMemberSnapshot::Id` in both battalions.
- Each entity stores its member GUID, battalion GUID, faction, position, health, and an abstract equipment profile.
- The two editable defaults on `AFieldGameMode` are `M2DefaultForces.VanguardEquipment` (DirectFire: damage/range/radius `32 / 1400 / 0`) and `M2DefaultForces.OppositionEquipment` (AreaEffect: `20 / 1800 / 350`). Maximum health and formation spacing are also EditDefaultsOnly/Blueprint values.
- Twelve `AM2UnitMarker` cylinders mirror the Mass entities. Vanguard is blue, opposition is red, and each marker follows the stable member GUID when the model moves or re-equips the entity.
- `AFieldGameMode::EndPlay` destroys the presentation actors and performs explicit Mass ownership cleanup; a restarted world creates twelve new entities and cannot resolve the previous match's member GUIDs.
- M1 still initializes its original fixture and does not create M2 Mass forces.

## Verification

Editor automation:

```powershell
$EngineRoot = "<UE_5.8 installation directory>"
$ProjectFile = (Resolve-Path "game/HOMG2.uproject").Path
$EditorCmd = Join-Path $EngineRoot "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.Framework" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
if ($LASTEXITCODE -ne 0) { throw "Framework automation failed." }

& $EditorCmd $ProjectFile "-ExecCmds=Automation RunTests HOMG2.M2.DefaultForces" `
  "-TestExit=Automation Test Queue Empty" -unattended -nop4 -nullrhi
if ($LASTEXITCODE -ne 0) { throw "M2 default forces automation failed." }
```

The test verifies 12 Mass entities and 12 cylinders, member/battalion/faction mapping, editable default attributes, direct vs area equipment differences, model-to-marker movement synchronization, equipment replacement, duplicate-ID rejection, and stale-ID rejection after a world restart.

Packaged smoke verification remains in `doc/m2-a1/Package-Win64.ps1`. Its `-M2SingleRoundSmokeTest` path now additionally checks the 12 Mass entities, 12 unit markers, equipment replacement, movement synchronization, and previous-member cleanup across the in-game restart.
