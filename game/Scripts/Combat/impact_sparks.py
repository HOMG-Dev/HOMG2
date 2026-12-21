"""Build the instanced, depth-tested impact spark material."""
import unreal as ue

root='/Game/Combat/Support'
assets=ue.EditorAssetLibrary
edit=ue.MaterialEditingLibrary
prop=ue.MaterialProperty

def create(name,**settings):
    global material,existing
    material=(ue.load_asset(root+'/'+name) if assets.does_asset_exist(root+'/'+name) else
        ue.AssetToolsHelpers.get_asset_tools().create_asset(name,root,ue.Material,ue.MaterialFactoryNew()))
    existing=list(edit.get_material_expressions(material))
    material.set_editor_properties(settings)

def node(kind,x,y,**params):
    result=next((n for n in existing if isinstance(n,kind) and
                tuple(edit.get_material_expression_node_position(n))==(x,y)),None)
    if not result:result=edit.create_material_expression(material,kind,x,y)
    result.set_editor_properties(params)
    return result

def finish():
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material,only_if_is_dirty=False)

create('M_ImpactSpark',used_with_instanced_static_meshes=True,
    shading_model=ue.MaterialShadingModel.MSM_UNLIT,blend_mode=ue.BlendMode.BLEND_ADDITIVE,
    cast_ray_traced_shadows=False)
temperature=node(ue.MaterialExpressionPerInstanceCustomData,-1150,0,data_index=0,const_default_value=.72)
value=node(ue.MaterialExpressionVertexInterpolator,-870,0)
assert edit.connect_material_expressions(temperature,'',value,'')
uv=node(ue.MaterialExpressionTextureCoordinate,-870,245)
inputs=[]
for key in ['Heat','UV']:
    pin=ue.CustomInput()
    pin.set_editor_property('input_name',key)
    inputs.append(pin)
# The sphere is stretched along its polar axis to match velocity.
# Each streak has a white hot tip and a fading, amber tail.
shader=r"""
float u=saturate(.5+.5*cos(UV.y*3.14159265));
float energy=Heat*Heat;
float hot=smoothstep(.23,.98,Heat)*smoothstep(.18,.9,u);
float3 tint=lerp(float3(21.,3.3,.17),float3(192.,108.,33.),hot);
return energy*tint*(.055+.945*pow(u,1.75));
"""
shade=node(ue.MaterialExpressionCustom,-490,80,inputs=inputs,code=shader,
           output_type=ue.CustomMaterialOutputType.CMOT_FLOAT3)
assert edit.connect_material_expressions(value,'',shade,'Heat')
assert edit.connect_material_expressions(uv,'',shade,'UV')
assert edit.connect_material_property(shade,'',prop.MP_EMISSIVE_COLOR)
one=node(ue.MaterialExpressionConstant,-500,410,r=1.)
assert edit.connect_material_property(one,'',prop.MP_OPACITY)
finish()
ue.log('Spark material saved')
