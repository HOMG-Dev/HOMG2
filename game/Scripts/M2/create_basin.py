"""Create a compact field from the authored M2 scene, preserving stable identities."""
import unreal

source = '/Game/Maps/M2/L_M2_Field'
target = '/Game/Maps/M2/L_M2_Field_Basin'
levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
if unreal.EditorAssetLibrary.does_asset_exist(target):
    raise RuntimeError('Destination already exists, preserving edits')
if not levels.load_level(source):
    raise RuntimeError('Could not open field')
actors = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
for actor in actors.get_all_level_actors():
    pos = actor.get_actor_location()
    if isinstance(actor, (unreal.M2SceneSpawnPoint, unreal.M2SceneTarget)):
        actor.set_actor_location(unreal.Vector(pos.x * 0.80, pos.y, pos.z), False, True)
    elif isinstance(actor, unreal.M2SceneBlocker):
        actor.set_actor_location(unreal.Vector(pos.x * 0.65, 600 if pos.x == 0 else -480, pos.z), False, True)
        actor.set_actor_scale3d(unreal.Vector(3, 8, 4))
    elif unreal.Name('M1.Field.Ground') in actor.tags:
        actor.set_actor_scale3d(unreal.Vector(82, 56, 2))
    elif isinstance(actor, unreal.M2SceneRoute):
        y = -1900 if actor.is_alternate_route() else -300
        actor.set_route_points_for_setup([unreal.Vector(-2240,-300,100),unreal.Vector(-1600,y,100),unreal.Vector(1600,y,100),unreal.Vector(2240,-300,100)])
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
if not unreal.EditorLoadingAndSavingUtils.save_map(world, target):
    raise RuntimeError('Could not save compact field')
unreal.log('Basin map saved')
