"""Import the loadout props, audio and noise texture. Run in the UE Python commandlet."""
from pathlib import Path
import unreal as ue
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from combat_audio import SUPPORT_NAMES, make_submix

root='/Game/Combat/Support'
src=Path(__file__).resolve().parents[2]/'Saved/Support/Source'
tools=ue.AssetToolsHelpers.get_asset_tools()
library=ue.EditorAssetLibrary
edit=ue.MaterialEditingLibrary
prop=ue.MaterialProperty
palette={
    'Gauze':((.84,.815,.733),0.,.97),
    'Seam':((.53,.485,.413),0.,.94),
    'Steel':((.094,.106,.115),.76,.39),
    'Carbon':((.019,.024,.028),.22,.54),
    'Olive':((.106,.122,.061),.18,.61),
    'Weave':((.175,.163,.109),0.,.87),
    'Brass':((.54,.27,.061),.83,.32),
    'Paint':((.81,.825,.805),.12,.68),
    'Enamel':((.015,.086,.108),.74,.13),
    'Marker':((.86,.44,.055),.20,.57),
}
def material(slot):
    name='M_Kit'+slot
    if library.does_asset_exist(root+'/'+name):return ue.load_asset(root+'/'+name)
    m=tools.create_asset(name,root,ue.Material,ue.MaterialFactoryNew())
    rgb,metal,rough=palette[slot]
    col=edit.create_material_expression(m,ue.MaterialExpressionConstant3Vector,-400,0)
    col.set_editor_property('constant',ue.LinearColor(*rgb,1.))
    edit.connect_material_property(col,'',prop.MP_BASE_COLOR)
    for i,(v,p) in enumerate(((metal,prop.MP_METALLIC),(rough,prop.MP_ROUGHNESS))):
        x=edit.create_material_expression(m,ue.MaterialExpressionConstant,-400,220+120*i)
        x.set_editor_property('r',v)
        edit.connect_material_property(x,'',p)
    edit.recompile_material(m)
    assert library.save_loaded_asset(m,only_if_is_dirty=False)
    return m

battle_mix=None
tasks=[]
for file in sorted(src.iterdir()):
    if 'ImpactOnly' in ue.SystemLibrary.get_command_line() and file.stem!='SM_ImpactChip':continue
    if 'OrdnanceOnly' in ue.SystemLibrary.get_command_line() and file.stem not in ('SW_Bounce','SW_Launch'):continue
    if file.suffix not in ('.png','.wav','.fbx'):continue
    t=ue.AssetImportTask()
    t.filename=str(file)
    t.destination_path=root
    t.automated=t.save=t.replace_existing=True
    if file.suffix=='.fbx':
        opts=ue.FbxImportUI()
        opts.set_editor_properties(dict(import_mesh=True,import_as_skeletal=False,import_materials=False,
            import_textures=False,import_animations=False,automated_import_should_detect_type=False,
            mesh_type_to_import=ue.FBXImportType.FBXIT_STATIC_MESH))
        opts.static_mesh_import_data.set_editor_properties(dict(combine_meshes=True,auto_generate_collision=False,
            generate_lightmap_u_vs=False,convert_scene=True,convert_scene_unit=True))
        t.options=opts
    tasks.append(t)
tools.import_asset_tasks(tasks)
for task in tasks:
    assert task.imported_object_paths,task.filename
    obj=ue.load_asset(task.imported_object_paths[0])
    if isinstance(obj,ue.StaticMesh):
        slots=[str(x.material_slot_name) for x in obj.get_editor_property('static_materials')]
        ue.log('SUPPORT_MESH '+obj.get_name()+' '+str(obj.get_bounds())+' '+str(slots))
        for i,key in enumerate(slots):
            obj.set_material(i,material(key))
    elif isinstance(obj,ue.SoundWave):
        obj.set_editor_properties(dict(looping=False,loading_behavior=ue.SoundWaveLoadingBehavior.FORCE_INLINE))
        obj.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        if obj.get_name() in SUPPORT_NAMES:
            if battle_mix is None:battle_mix=make_submix(ue)
            obj.set_editor_properties(dict(sound_submix_object=battle_mix,enable_base_submix=True))
    else:
        assert isinstance(obj,ue.Texture2D)
        obj.set_editor_properties(dict(srgb=False,compression_settings=ue.TextureCompressionSettings.TC_MASKS))
    assert library.save_loaded_asset(obj,only_if_is_dirty=False)
