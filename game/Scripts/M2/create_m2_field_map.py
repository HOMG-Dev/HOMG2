"""Idempotently create or rebuild /Game/Maps/M2/L_M2_Field.

If the map exists it is loaded and actors tagged M2.Scene are destroyed before
being recreated. Non-scene level dressing (ground, lighting, player start and nav
bounds) is preserved. Run with UnrealEditor-Cmd -ExecutePythonScript.
"""

import unreal

MAP_PACKAGE = "/Game/Maps/M2/L_M2_Field"
SCENE_TAG = "M2.Scene"
FIELD_TAG = "M2.Field"
LOG_PREFIX = "[M2B1-MAP] "


def log(message):
    unreal.log(LOG_PREFIX + str(message))


def fail(message):
    unreal.log_error(LOG_PREFIX + "FAILED: " + str(message))
    raise RuntimeError(message)


def spawn(actor_class, location, label=None, rotation=None):
    actor_subsystem = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    actor = actor_subsystem.spawn_actor_from_class(
        actor_class,
        location,
        rotation if rotation is not None else unreal.Rotator(0.0, 0.0, 0.0),
        False,
    )
    if not actor:
        fail("could not spawn %s" % actor_class.static_class().get_name())
    actor.set_actor_label(label or actor_class.static_class().get_name())
    return actor


def add_tag(actor, tag):
    tag_name = unreal.Name(tag)
    if tag_name not in actor.tags:
        actor.tags.append(tag_name)


def tag_scene_actor(actor):
    add_tag(actor, SCENE_TAG)
    add_tag(actor, FIELD_TAG)


def set_identity(actor, guid, label):
    actor.set_editor_property("stable_guid", "{%s}" % guid)
    actor.set_editor_property("scene_label", label)
    tag_scene_actor(actor)


def set_team(actor, team):
    actor.set_editor_property("team", team)


def get_actors():
    return unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()


def find_actor(actor_class, tag=None, label=None):
    for actor in get_actors():
        if not isinstance(actor, actor_class):
            continue
        if tag and unreal.Name(tag) not in actor.tags:
            continue
        if label and actor.get_actor_label() != label:
            continue
        return actor
    return None


def set_static_mesh(actor, mesh_path, material_path, scale):
    try:
        component = actor.static_mesh_component
    except Exception:
        component = actor.get_component_by_class(unreal.StaticMeshComponent)
    mesh = unreal.load_asset(mesh_path)
    material = unreal.load_asset(material_path)
    if not component or not mesh or not material:
        fail("could not configure static mesh actor %s" % actor.get_actor_label())
    component.set_static_mesh(mesh)
    component.set_material(0, material)
    actor.set_actor_scale3d(unreal.Vector(float(scale[0]), float(scale[1]), float(scale[2])))


# ---------------------------------------------------------------------------
# Load or create the map. Never calls new_level when the asset already exists.
# ---------------------------------------------------------------------------
level_subsystem = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
asset_library = unreal.EditorAssetLibrary
map_exists = asset_library.does_asset_exist(MAP_PACKAGE)
log("map exists=%s; %s" % (map_exists, "loading" if map_exists else "creating"))
if map_exists:
    if not level_subsystem.load_level(MAP_PACKAGE):
        fail("could not load existing M2 map")
else:
    asset_library.make_directory("/Game/Maps/M2")
    if not level_subsystem.new_level(MAP_PACKAGE, False):
        fail("could not create M2 map")

# Rebuild only this deliverable's scene layer. Base level dressing is preserved.
removed = 0
for actor in list(get_actors()):
    if unreal.Name(SCENE_TAG) in actor.tags:
        if unreal.get_editor_subsystem(unreal.EditorActorSubsystem).destroy_actor(actor):
            removed += 1
        else:
            fail("could not destroy stale scene actor %s" % actor.get_actor_label())
log("destroyed stale scene actors=%d" % removed)

# ---------------------------------------------------------------------------
# Base level dressing, created only when missing (so existing dressing survives).
# ---------------------------------------------------------------------------
basic_material = "/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"
cube_mesh = "/Engine/BasicShapes/Cube.Cube"
ground = find_actor(unreal.StaticMeshActor, tag="M1.Field.Ground")
if not ground:
    ground = spawn(unreal.StaticMeshActor, unreal.Vector(0.0, 0.0, -100.0), "Ground")
    set_static_mesh(ground, cube_mesh, basic_material, (120.0, 72.0, 2.0))
    add_tag(ground, "M1.Field.Ground")

player_start = find_actor(unreal.PlayerStart, tag="M1.Field.PlayerStart")
if not player_start:
    player_start = spawn(unreal.PlayerStart, unreal.Vector(0.0, 0.0, 115.0), "PlayerStart")
    add_tag(player_start, "M1.Field.PlayerStart")

if not find_actor(unreal.DirectionalLight, label="Sun"):
    sun = spawn(unreal.DirectionalLight, unreal.Vector(0.0, 0.0, 1800.0), "Sun", unreal.Rotator(-48.0, -25.0, 0.0))
    sun.set_editor_property("intensity", 5.0)
if not find_actor(unreal.SkyLight, label="Sky Fill"):
    sky = spawn(unreal.SkyLight, unreal.Vector(0.0, 0.0, 1500.0), "Sky Fill")
    sky.set_editor_property("intensity", 1.0)
    sky.set_editor_property("real_time_capture", True)
if not find_actor(unreal.SkyAtmosphere, label="Sky Atmosphere"):
    spawn(unreal.SkyAtmosphere, unreal.Vector(0.0, 0.0, 0.0), "Sky Atmosphere")

nav_bounds = find_actor(unreal.NavMeshBoundsVolume, tag="M2.Field.NavBounds")
if not nav_bounds:
    nav_bounds = find_actor(unreal.NavMeshBoundsVolume, label="M2_NavMeshBounds")
if not nav_bounds:
    nav_bounds = spawn(unreal.NavMeshBoundsVolume, unreal.Vector(0.0, 0.0, 100.0), "M2_NavMeshBounds")
    nav_bounds.set_actor_scale3d(unreal.Vector(60.0, 40.0, 10.0))
    add_tag(nav_bounds, "M2.Field.NavBounds")

# ---------------------------------------------------------------------------
# M2.Scene actors. Stable GUID strings are serialized in the .umap.
# ---------------------------------------------------------------------------
service = spawn(unreal.M2SceneService, unreal.Vector(0.0, 0.0, 0.0), "M2_Scene_Service")
tag_scene_actor(service)
service.set_debug_drawing_enabled(False)
service.set_editor_property("validation_los_start", unreal.Vector(-1100.0, -1600.0, 140.0))
service.set_editor_property("validation_los_end", unreal.Vector(1100.0, -1600.0, 140.0))
service.set_editor_property("validation_cover_guid", "{77777777-7777-4777-8777-777777777777}")

vanguard_spawn = spawn(unreal.M2SceneSpawnPoint, unreal.Vector(-2800.0, -300.0, 100.0), "M2_Spawn_Vanguard")
set_identity(vanguard_spawn, "11111111-1111-4111-8111-111111111111", "Vanguard spawn")
set_team(vanguard_spawn, unreal.M2SceneTeam.VANGUARD)

opposition_spawn = spawn(unreal.M2SceneSpawnPoint, unreal.Vector(2800.0, 300.0, 100.0), "M2_Spawn_Opposition")
set_identity(opposition_spawn, "22222222-2222-4222-8222-222222222222", "Opposition spawn")
set_team(opposition_spawn, unreal.M2SceneTeam.OPPOSITION)

vanguard_target = spawn(unreal.M2SceneTarget, unreal.Vector(2800.0, -300.0, 100.0), "M2_Target_Vanguard")
set_identity(vanguard_target, "33333333-3333-4333-8333-333333333333", "Vanguard objective")
set_team(vanguard_target, unreal.M2SceneTeam.VANGUARD)

opposition_target = spawn(unreal.M2SceneTarget, unreal.Vector(-2800.0, 300.0, 100.0), "M2_Target_Opposition")
set_identity(opposition_target, "44444444-4444-4444-8444-444444444444", "Opposition objective")
set_team(opposition_target, unreal.M2SceneTeam.OPPOSITION)

central_blocker = spawn(unreal.M2SceneBlocker, unreal.Vector(0.0, 0.0, 200.0), "M2_Blocker_Center")
set_identity(central_blocker, "55555555-5555-4555-8555-555555555555", "Central blocking wall")
central_blocker.set_actor_scale3d(unreal.Vector(2.0, 16.0, 4.0))

east_blocker = spawn(unreal.M2SceneBlocker, unreal.Vector(1700.0, 0.0, 200.0), "M2_Blocker_East")
set_identity(east_blocker, "66666666-6666-4666-8666-666666666666", "East blocking redoubt")
east_blocker.set_actor_scale3d(unreal.Vector(2.0, 6.0, 4.0))


def spawn_cover(label, guid, location, scale):
    cover = spawn(unreal.M2SceneCover, unreal.Vector(float(location[0]), float(location[1]), float(location[2])), label)
    set_identity(cover, guid, label.replace("M2_Cover_", ""))
    cover.set_actor_scale3d(unreal.Vector(float(scale[0]), float(scale[1]), float(scale[2])))
    return cover

spawn_cover("M2_Cover_Validation", "77777777-7777-4777-8777-777777777777", (0.0, -1600.0, 140.0), (2.4, 0.6, 2.2))
spawn_cover("M2_Cover_North", "88888888-8888-4888-8888-888888888888", (-450.0, 520.0, 140.0), (1.8, 0.7, 2.0))
spawn_cover("M2_Cover_South", "99999999-9999-4999-8999-999999999999", (450.0, -520.0, 140.0), (1.8, 0.7, 2.0))
spawn_cover("M2_Cover_West", "aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa", (-1150.0, -900.0, 140.0), (1.2, 1.8, 2.0))

main_route = spawn(unreal.M2SceneRoute, unreal.Vector(0.0, 0.0, 0.0), "M2_Route_Main")
set_identity(main_route, "bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb", "Central approach")
main_route.set_route_points_for_setup([
    unreal.Vector(-2800.0, -300.0, 100.0),
    unreal.Vector(-1350.0, -300.0, 100.0),
    unreal.Vector(1350.0, -300.0, 100.0),
    unreal.Vector(2800.0, -300.0, 100.0),
])

alternate_route = spawn(unreal.M2SceneRoute, unreal.Vector(0.0, 0.0, 0.0), "M2_Route_Alternate")
set_identity(alternate_route, "cccccccc-cccc-4ccc-8ccc-cccccccccccc", "South flanking route")
alternate_route.set_alternate_route(True)
alternate_route.set_route_points_for_setup([
    unreal.Vector(-2800.0, -300.0, 100.0),
    unreal.Vector(-2200.0, -1900.0, 100.0),
    unreal.Vector(1200.0, -1900.0, 100.0),
    unreal.Vector(2400.0, -1200.0, 100.0),
])

spawn_marker = spawn(unreal.M2SceneDebugMarker, unreal.Vector(0.0, -2200.0, 250.0), "M2_Debug_Spawns")
set_identity(spawn_marker, "dddddddd-dddd-4ddd-8ddd-dddddddddddd", "Spawn/target debug note")
spawn_marker.set_editor_property("debug_text", "SPAWNS / STABLE OBJECTIVES")

route_marker = spawn(unreal.M2SceneDebugMarker, unreal.Vector(0.0, -1900.0, 210.0), "M2_Debug_Route")
set_identity(route_marker, "eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee", "Alternate route debug note")
route_marker.set_editor_property("debug_text", "ALT ROUTE / COVER IDS")

# Route GFX is set through the reflected editor property; log the actual value.
log("alternate route reflected=%s" % alternate_route.is_alternate_route())

# Force native gameplay mode on the independent map.
editor_world = unreal.EditorLevelLibrary.get_editor_world()
world_settings = editor_world.get_world_settings()
world_settings.set_editor_property("default_game_mode", unreal.FieldGameMode)

if not level_subsystem.save_current_level():
    fail("could not save %s" % MAP_PACKAGE)
log("saved %s; scene actors=15; stable GUIDs serialized" % MAP_PACKAGE)
