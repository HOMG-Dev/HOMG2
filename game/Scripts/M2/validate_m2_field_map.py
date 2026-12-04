"""Validate the saved M2 field map composition without mutating it.

Run with:
  & "$EngineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" `
      "$(Resolve-Path game/HOMG2.uproject)" `
      -run=pythonscript -script="$(Resolve-Path game/Scripts/M2/validate_m2_field_map.py)" `
      -unattended -nop4 -nullrhi
"""

import unreal

MAP_PATH = "/Game/Maps/M2/L_M2_Field"
EXPECTED = {
    "spawns": (unreal.M2SceneSpawnPoint, 2),
    "targets": (unreal.M2SceneTarget, 2),
    "blockers": (unreal.M2SceneBlocker, 2),
    "covers": (unreal.M2SceneCover, 4),
    "routes": (unreal.M2SceneRoute, 2),
    "debug_markers": (unreal.M2SceneDebugMarker, 2),
    "services": (unreal.M2SceneService, 1),
}


def main():
    level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not level_subsystem.load_level(MAP_PATH):
        raise RuntimeError(f"Could not load {MAP_PATH}")

    actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    for label, (actor_class, expected) in EXPECTED.items():
        actual = sum(1 for actor in actors if isinstance(actor, actor_class))
        if actual < expected:
            raise RuntimeError(f"{label}: expected at least {expected}, found {actual}")
        unreal.log(f"M2 map validation: {label}={actual}")

    nav_volumes = [actor for actor in actors if isinstance(actor, unreal.NavMeshBoundsVolume)]
    if not nav_volumes:
        raise RuntimeError("M2 map validation: missing NavMeshBoundsVolume")
    for index, volume in enumerate(nav_volumes):
        origin, extent = volume.get_actor_bounds(False)
        unreal.log(f"M2 map validation: navVolume[{index}] origin={origin} extent={extent}")
        if extent.x < 5000.0 or extent.y < 3000.0:
            raise RuntimeError(f"M2 map validation: nav volume is too small: {extent}")

    recast_navmeshes = [actor for actor in actors if isinstance(actor, unreal.RecastNavMesh)]
    if not recast_navmeshes:
        raise RuntimeError("M2 map validation: missing RecastNavMesh actor")
    unreal.log(f"M2 map validation: recastNavMeshes={len(recast_navmeshes)}")

    ids = []
    for actor_class in (unreal.M2SceneSpawnPoint, unreal.M2SceneTarget, unreal.M2SceneBlocker,
                        unreal.M2SceneCover, unreal.M2SceneRoute, unreal.M2SceneDebugMarker):
        for actor in actors:
            if isinstance(actor, actor_class):
                stable_id = str(actor.get_stable_id()).lower()
                if stable_id in ("", "00000000-0000-0000-0000-000000000000"):
                    raise RuntimeError(f"M2 map validation: {actor.get_actor_label()} has invalid GUID")
                ids.append(stable_id)
    if len(ids) != len(set(ids)):
        raise RuntimeError("M2 map validation: stable GUIDs are not unique")

    unreal.log("M2 map validation: complete")
    print("M2 map validation: complete")


if __name__ == "__main__":
    main()
