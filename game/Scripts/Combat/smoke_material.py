"""Build the shared soft, depth-clipped smoke volume material in UE's editor."""
import unreal as ue

path='/Game/Combat/Support'
tools=ue.AssetToolsHelpers.get_asset_tools()
lib=ue.EditorAssetLibrary
edit=ue.MaterialEditingLibrary
name='M_FieldSmoke'
m=ue.load_asset(path+'/'+name) if lib.does_asset_exist(path+'/'+name) else tools.create_asset(name,path,ue.Material,ue.MaterialFactoryNew())
edit.delete_all_material_expressions(m)
m.set_editor_properties(dict(shading_model=ue.MaterialShadingModel.MSM_UNLIT,
    blend_mode=ue.BlendMode.BLEND_TRANSLUCENT,two_sided=True,disable_depth_test=True,
    cast_ray_traced_shadows=False))
def node(ty,x,y,**kwargs):
    obj=edit.create_material_expression(m,ty,x,y)
    if kwargs:obj.set_editor_properties(kwargs)
    return obj

# Sample a height-compressed sphere. Clip integration at scene depth, including
# when the spectator enters the cloud. Packed R/G hold adjacent slices of noise.
code=r"""
struct FNoise
{
  float N(Texture2D tex, SamplerState smp, float3 p)
  {
    float3 i=floor(p);
    float3 f=frac(p);
    f=f*f*(3.0-2.0*f);
    float2 uv=(i.xy+float2(37,17)*i.z+f.xy+0.5)/256.0;
    float2 v=Texture2DSampleLevel(tex,smp,uv,0).rg;
    return lerp(v.r,v.g,f.z);
  }
};
FNoise turbulence;
float3 extent=max(Extent.xyz,1.);
float3 ray=normalize(WPos-Eye);
float3 o=(Eye-Center)/extent;
float3 d=ray/extent;
float b=dot(o,d);
float dd=dot(d,d);
float h=b*b-dd*(dot(o,o)-1.0);
if(h<=0. || dot(WPos-Center,d/extent)<0. || Strength<0.001)return 0;
h=sqrt(h);
float entry=max(0.,(-b-h)/dd);
float farD=min((-b+h)/dd,OpaqueZ*(length(WPos-Eye)/max(PixelZ,.001)));
if(farD<=entry)return 0;
const int Steps=18;
float stride=(farD-entry)/Steps;
float3 rgb=0;
float transmission=1.;
float3 motion=float3(-.18,.11,-.37)*Age + frac(Center*.00037)*73.;
float3 sun=float3(-.36,-.25,.85);
[loop] for (int k=0; k<Steps; ++k)
{
    float3 p=o+d*(entry+(k+.5)*stride);
    float3 q=p*float3(4.2,4.2,2.85)+motion;
    float n=turbulence.N(Field,FieldSampler,q)*.56+
            turbulence.N(Field,FieldSampler,q*2.25+Age*.14)*.29+
            turbulence.N(Field,FieldSampler,q*5.75)*.15;
    float mask=1.-length(p);
    float density=smoothstep(.0,.43,mask+(n-.58)*1.32)*smoothstep(.0,.19,mask);
    float dw=1.-exp2(-density*Strength*stride/extent.x*13.5);
    float light=saturate(.44+.48*dot(p,sun)+.72*(n-.48)-.18*density);
    float3 smokeTint=lerp(float3(.138,.166,.189),float3(.754,.777,.805),light);
    float3 dustTint=lerp(float3(.034,.029,.024),float3(.234,.202,.167),light);
    float3 tint=lerp(smokeTint,dustTint,Dust);
    tint+=Dust*float3(17.,4.,.32)*saturate(1.-Age*5.)*max(0.,1.-length(p)*1.45);
    rgb+=tint*dw*transmission;
    transmission*=1.-dw;
    if(transmission<.009)break;
}
return float4(rgb/max(1.-transmission,.0001),saturate(1.-transmission));
"""
custom=node(ue.MaterialExpressionCustom,-640,0,code=code,output_type=ue.CustomMaterialOutputType.CMOT_FLOAT4)
inputs={
 'WPos':node(ue.MaterialExpressionWorldPosition,-1270,-880),
 'Eye':node(ue.MaterialExpressionCameraPositionWS,-1270,-700),
 'Center':node(ue.MaterialExpressionObjectPositionWS,-1270,-520),
 'Extent':node(ue.MaterialExpressionVectorParameter,-1270,-340,parameter_name='Extent',default_value=ue.LinearColor(710.,710.,355.,1.)),
 'OpaqueZ':node(ue.MaterialExpressionSceneDepth,-1270,-50),
 'PixelZ':node(ue.MaterialExpressionPixelDepth,-1270,140),
 'Field':node(ue.MaterialExpressionTextureObject,-1270,320,texture=ue.load_asset(path+'/T_SmokeNoise'),sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_MASKS),
 'Age':node(ue.MaterialExpressionScalarParameter,-1270,630,parameter_name='Age',default_value=1.0),
 'Strength':node(ue.MaterialExpressionScalarParameter,-1270,820,parameter_name='Strength',default_value=1.0),
 'Dust':node(ue.MaterialExpressionScalarParameter,-1270,1010,parameter_name='Dust',default_value=0.0),
}
pins=[]
for key in inputs:
    pin=ue.CustomInput()
    pin.set_editor_property('input_name',key)
    pins.append(pin)
custom.set_editor_property('inputs',pins)
for key,source in inputs.items():
    assert edit.connect_material_expressions(source,'',custom,key),key
for i,prop in enumerate((ue.MaterialProperty.MP_EMISSIVE_COLOR,ue.MaterialProperty.MP_OPACITY)):
    mask=node(ue.MaterialExpressionComponentMask,-325,260*i,r=not i,g=not i,b=not i,a=bool(i))
    assert edit.connect_material_expressions(custom,'',mask,'')
    assert edit.connect_material_property(mask,'',prop)
edit.recompile_material(m)
assert lib.save_loaded_asset(m,only_if_is_dirty=False)
