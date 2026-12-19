"""Optional editor-only authoring for the two small unlit muzzle and tracer materials."""
import unreal as ue
tools=ue.AssetToolsHelpers.get_asset_tools()
edit=ue.MaterialEditingLibrary
for name,rgb in (('M_RifleFlash',(17.0,6.8,1.55)),('M_RifleTrace',(4.2,1.89,.43))):
    path='/Game/Maps/Snowford/Effects'
    if ue.EditorAssetLibrary.does_asset_exist(path+'/'+name):
        continue
    m=tools.create_asset(name,path,ue.Material,ue.MaterialFactoryNew())
    m.set_editor_property('shading_model',ue.MaterialShadingModel.MSM_UNLIT)
    c=edit.create_material_expression(m,ue.MaterialExpressionConstant3Vector,-420,0)
    c.set_editor_property("constant",ue.LinearColor(*rgb,1))
    edit.connect_material_property(c,'',ue.MaterialProperty.MP_EMISSIVE_COLOR)
    edit.recompile_material(m)
    ue.EditorAssetLibrary.save_loaded_asset(m,False)
