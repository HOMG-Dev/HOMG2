"""Ground scorching and fast-moving grit accompanying the 3D gas plume."""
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

create('M_ImpactChip',used_with_instanced_static_meshes=True)
random=node(ue.MaterialExpressionPerInstanceRandom,-700,-140)
dark=node(ue.MaterialExpressionConstant3Vector,-700,10,constant=ue.LinearColor(.013,.012,.01,1.))
light=node(ue.MaterialExpressionConstant3Vector,-700,210,constant=ue.LinearColor(.142,.123,.10,1.))
color=node(ue.MaterialExpressionLinearInterpolate,-430,40)
for v,key in [(random,'Alpha'),(dark,'A'),(light,'B')]:
    assert edit.connect_material_expressions(v,'',color,key)
assert edit.connect_material_property(color,'',prop.MP_BASE_COLOR)
assert edit.connect_material_property(node(ue.MaterialExpressionConstant,-400,280,r=.95),'',prop.MP_ROUGHNESS)
finish()

create('M_ImpactResidue',material_domain=ue.MaterialDomain.MD_DEFERRED_DECAL,blend_mode=ue.BlendMode.BLEND_TRANSLUCENT)
shader=r"""
float2 p=2.*(UV-.5);
float r=length(p);
float a=atan2(p.y,p.x+.00001);
float s=sin(8.*a+.16*Seed)+.61*cos(13.*a+.52*Seed);
float2 q=p+Seed*.73;
float coarse=Texture2DSampleLevel(Field,FieldSampler,q*.025,0).r;
float mid=Texture2DSampleLevel(Field,FieldSampler,q*.12,0).r;
float fine=Texture2DSampleLevel(Field,FieldSampler,q*.52,0).r;
float speck=Texture2DSampleLevel(Field,FieldSampler,q*1.6,0).r;
float n=dot(float4(coarse,mid,fine,speck)-.5,float4(.43,.32,.20,.14));
float d=r*(1.+.14*s+.37*n)+n*.39;
float scorch=1.-smoothstep(.04,.56,d);
float grit=(1.-smoothstep(.28,.86,d))*smoothstep(.20,.28,n+.22*speck);
float radial=saturate(.5+.25*s+.25*sin(30.*a+.5*n))*(1.-smoothstep(.20,.83,r));
float edge=1.-smoothstep(.81,.98,r);
float ash=lerp(.013,.092,saturate(.42+1.9*n+.36*speck));
float3 rgb=float3(1.,.88,.73)*ash;
float coverage=.87*scorch+.47*grit+.27*radial;
return float4(rgb,edge*Strength*saturate(coverage));
"""
pins={'UV':node(ue.MaterialExpressionTextureCoordinate,-1180,-30),
      'Seed':node(ue.MaterialExpressionScalarParameter,-1180,120,parameter_name='Seed',default_value=1.),
      'Strength':node(ue.MaterialExpressionScalarParameter,-1180,310,parameter_name='Strength',default_value=1.),
      'Field':node(ue.MaterialExpressionTextureObject,-1180,500,texture=ue.load_asset(root+'/T_SmokeNoise'),
                   sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_MASKS)}
inputs=[]
for key in pins:
    i=ue.CustomInput()
    i.set_editor_property('input_name',key)
    inputs.append(i)
custom=node(ue.MaterialExpressionCustom,-755,0,inputs=inputs,code=shader,output_type=ue.CustomMaterialOutputType.CMOT_FLOAT4)
for label,source in pins.items():
    assert edit.connect_material_expressions(source,'',custom,label)
for i,out in enumerate([prop.MP_BASE_COLOR,prop.MP_OPACITY]):
    mask=node(ue.MaterialExpressionComponentMask,-360,270*i,r=not i,g=not i,b=not i,a=bool(i))
    assert edit.connect_material_expressions(custom,'',mask,'')
    assert edit.connect_material_property(mask,'',out)
finish()
ue.log('FX material saved')
