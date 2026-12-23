"""Generate the depth-clipped, advected rocket effects material in Unreal Editor."""
import unreal as ue

path = '/Game/Combat/Support'
name = 'M_OrdnanceFlow'
edit = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
m = (ue.load_asset(path+'/'+name) if assets.does_asset_exist(path+'/'+name) else
     ue.AssetToolsHelpers.get_asset_tools().create_asset(name,path,ue.Material,ue.MaterialFactoryNew()))
# Reuse the nodes on re-import, including when the live controller holds the material.
existing = list(edit.get_material_expressions(m))
m.set_editor_properties(dict(shading_model=ue.MaterialShadingModel.MSM_UNLIT,
    blend_mode=ue.BlendMode.BLEND_TRANSLUCENT, two_sided=True, disable_depth_test=True,
    cast_ray_traced_shadows=False))


def node(kind, x, y, **properties):
    n = next((e for e in existing if isinstance(e, kind)
              and tuple(edit.get_material_expression_node_position(e)) == (x, y)), None)
    if n is None:
        n = edit.create_material_expression(m,kind,x,y)
    if properties:
        n.set_editor_properties(properties)
    return n


# The mesh only bounds the integration. Density comes from a plume or a
# continuous trail in world space, never the surface of the bounding mesh.
shader = r"""
struct FFlow
{
    float N(Texture2D tex, SamplerState smp, float3 p)
    {
        float3 i=floor(p);
        float3 t=frac(p); t=t*t*(3.-2.*t);
        float2 uv=(i.xy+float2(37,17)*i.z+t.xy+.5)/256.;
        // Fetch the same channel on both planes. Block compression can
        // otherwise make the end of one slice differ from the next start.
        return lerp(Texture2DSampleLevel(tex,smp,uv,0).r,
                    Texture2DSampleLevel(tex,smp,uv+float2(37,17)/256.,0).r,t.z);
    }
    float F(Texture2D tex, SamplerState smp, float3 p)
    {
        float a=N(tex,smp,p);
        float b=N(tex,smp,p.yzx*2.11+7.);
        float c=N(tex,smp,p.zxy*4.29+25.);
        return a*.55+b*.30+c*.15;
    }
};
FFlow noise;
float3 dir=normalize(Axis.xyz);
float3 side=normalize(cross(abs(dir.z)<.93?float3(0,0,1):float3(0,1,0),dir));
float3 up=cross(dir,side);
float3 ext=max(Extent.xyz,1.);
float3 ray=normalize(WPos-Eye);
float3 v=Eye-Center;
float3 ro=float3(dot(v,dir),dot(v,side),dot(v,up))/ext;
float3 rd=float3(dot(ray,dir),dot(ray,side),dot(ray,up))/ext;
float b=dot(ro,rd);
float dd=dot(rd,rd);
float h=b*b-dd*(dot(ro,ro)-1.);
// Test the back face in normalized volume space. A world-space
// dot would clip the far half of a long, obliquely viewed trail.
if(h<=0. || dot(ro+rd*length(WPos-Eye),rd)<0. || Power<.0001)return 0;
h=sqrt(h);
float entry=max(0.,(-b-h)/dd);
float last=min((-b+h)/dd,OpaqueZ*length(WPos-Eye)/max(PixelZ,.001));
if(last<=entry)return 0;
int steps=Mode<.5?26:18;
float stride=(last-entry)/steps;
float trans=1.;
float3 rgb=0;
float3 sun=normalize(float3(-.46,-.28,.85));
float3 drift=float3(dot(Wind.xyz,dir),dot(Wind.xyz,side),dot(Wind.xyz,up));
float heat=saturate(1.-Age*3.6);
[loop] for(int j=0;j<steps;j++)
{
    float3 u=ro+rd*(entry+(j+.5)*stride);
    float3 p=u*ext;
    float density=0.;
    float3 tint=0;
    if(Mode<.5)
    {
        // Tilted jets of dark ejecta with scalloped holes. The lower edge
        // hugs the ground while the individual tips fold over downwind.
        float3 q=u*float3(3.7,3.5,3.1)+float3(Seed,Seed*.8,-Age*.43);
        float3 warp=float3(noise.N(Field,FieldSampler,q.yzx+Age*.31),
                           noise.N(Field,FieldSampler,q.zxy-Age*.21+9.),
                           noise.N(Field,FieldSampler,q+Age*.19))-.5;
        float n=noise.F(Field,FieldSampler,q*1.34+warp*1.35+Age*.09);
        float3 r=u+warp*.37;
        r.xy-=r.z*float2(.20,.14)*sin(Seed+Age*.41);
        float ridge=1.-abs(r.z)*.86;
        float w=length(r.xy*float2(1.12,1.27))/max(.28,ridge);
        float a=atan2(r.y,r.x+.001);
        float spikes=.14*sin(5.*a+Seed+r.z*3.)+.09*cos(9.*a-Age*.5);
        float body=1.-max(w+spikes,abs(r.z)*1.25);
        float edge=body+(n-.57)*2.45;
        density=smoothstep(-.15,.39,edge)*smoothstep(.0,.18,1.-length(u));
        density*=lerp(.52,1.25,n);
        float lighting=saturate(.48+.48*dot(u,sun)+(n-.5)*.83-.24*density);
        tint=lerp(float3(.010,.011,.013),float3(.149,.139,.132),lighting*lighting);
        tint+=float3(11.,2.15,.16)*heat*heat*saturate(n*2.-.76)*saturate(1.-w);
        // Advected edges lose opacity before the dense, shaded interior.
        density*=lerp(8.2,3.5,smoothstep(.35,5.,Age))/max(ext.y,1.);
        density*=lerp(1.,smoothstep(.20,.66,n),smoothstep(.4,4.,Age));
    }
    else if(Mode<1.5)
    {
        // Phase uses distance along the full trail. Neighbouring sections
        // share eddies, even as their wind advection and birth times differ.
        float s=p.x+Seed;
        float t=max(0.,Age-p.x/max(Speed,1.));
        // A contact shreds only the terminal portion of the old wake. The
        // pressure front travels back along the entire trail, not per mesh.
        float remaining=max(0.,TrailLength-s);
        float wake=smoothstep(.0,.115,ImpactAge-remaining*.000068)*(1.-smoothstep(298.,971.,remaining));
        float bend=saturate(smoothstep(.01,2.45,t)+.42*wake);
        float2 ripple=float2(sin(s*.008+t*1.72)+.44*cos(s*.019+t*.7),
                            cos(s*.011-t*1.19)+.46*sin(s*.022+t*2.03));
        float2 delta=p.yz-ripple*(2.+bend*64.)-(drift.yz*.43+float2(0,28.))*(t-Age);
        delta-=wake*float2(17.*sin(s*.025-ImpactAge*6.),15.+14.*cos(s*.019+ImpactAge*4.));
        float radius=11.+7.*smoothstep(.01,.16,t)+19.*t+10.*sqrt(t)+wake*12.;
        float3 q=float3(s*.012,delta/radius*1.6)+float3(t*.51,-t*.69,-t*.95);
        float n=noise.F(Field,FieldSampler,q);
        float fibre=noise.N(Field,FieldSampler,q*4.+n);
        float crossSection=length(delta)/radius;
        float body=1.-crossSection+(n-.5)*(1.77+1.54*bend)+(fibre-.5)*.55;
        float cap=1.-smoothstep(HalfLength-9.,HalfLength+9.,abs(p.x));
        density=smoothstep(-.15,.6,body)*cap*lerp(.75,1.15,n);
        density*=lerp(1.,smoothstep(.29,.66,n),bend)*1.12/radius;
        // Fray only the two ends of the entire wake. Internal segment
        // boundaries share the same falloff, even when the tip has landed.
        float endDist=min(s,TrailLength-s);
        float breakup=smoothstep(.025,.32,t);
        float envelope=endDist/lerp(38.,72.+radius*2.85,breakup);
        density*=smoothstep(-.06,1.,envelope+(n-.51)*.69+(fibre-.5)*.21);
        // Smoke blooms behind the motor, leaving the warhead visible.
        density*=smoothstep(.001,.010,t)*lerp(.5,1.,smoothstep(.01,.11,t));
        float disturbed=saturate(wake+(n-.5)*.32*wake);
        density*=pow(1.-disturbed,2.)*lerp(1.,smoothstep(.24,.57,n+.31*(fibre-.5)),breakup);
        tint=lerp(float3(.46,.41,.35),float3(1.65,1.56,1.4),saturate(n+u.z*.21));
    }
    else if(Mode<2.5)
    {
        float3 q=u*float3(3.,4.6,4.6)+float3(-Age*1.4,Seed,-Age*.75);
        float n=noise.F(Field,FieldSampler,q);
        float cone=length(u.yz)/max(.08,.60+.35*u.x);
        float body=1.-max(cone,abs(u.x)*1.1)+(n-.54)*1.95;
        density=smoothstep(-.12,.58,body)*smoothstep(0.,.19,1.-length(u))*3.9/ext.y;
        tint=lerp(float3(.13,.12,.102),float3(1.14,1.07,.91),saturate(.13+n+u.z*.21));
        tint+=float3(16.,3.1,.3)*saturate(1.-Age*6.)*saturate(1.-cone*1.35);
    }
    else
    {
        // Thin hot core, expanding turbulent exhaust and intermittent wisps.
        float x=saturate(u.x*.5+.5);
        float3 q=float3(p.x*.066-Age*54.,p.yz*.23);
        float n=noise.F(Field,FieldSampler,q);
        float2 shear=float2(noise.N(Field,FieldSampler,q.zxy*.37+Age*7.),
                            noise.N(Field,FieldSampler,q.yzx*.43-Age*11.))-.5;
        float r=length(u.yz+shear*(.07+x*.34));
        float width=lerp(.12,.57,smoothstep(0.,.20,x))*(1.-.72*x);
        float gas=saturate(1.-r/width+(n-.55)*1.95);
        float core=exp2(-29.*r*r)*saturate(1.16-1.63*x+(n-.5)*.57);
        float fade=smoothstep(0.,.065,x)*(1.-smoothstep(.33,1.,x));
        density=(core+gas*(.26+n))*fade*1.75/ext.y;
        tint=lerp(float3(6.7,.63,.02),float3(108.,20.,1.2),gas*gas);
        tint+=float3(204.,152.,56.)*core;
    }
    float w=1.-exp2(-density*Power*stride);
    rgb+=trans*w*tint;
    trans*=1.-w;
    if(trans<.012)break;
}
return float4(rgb/max(1.-trans,.0001),saturate(1.-trans));
"""
# All time and parameter inputs come from the simulation, including paused PIE.
inputs = {
    'WPos':node(ue.MaterialExpressionWorldPosition,-1270,-940),
    'Eye':node(ue.MaterialExpressionCameraPositionWS,-1270,-770),
    'Center':node(ue.MaterialExpressionObjectPositionWS,-1270,-600),
    'OpaqueZ':node(ue.MaterialExpressionSceneDepth,-1270,-425),
    'PixelZ':node(ue.MaterialExpressionPixelDepth,-1270,-250),
    'Field':node(ue.MaterialExpressionTextureObject,-1270,-75,texture=ue.load_asset(path+'/T_SmokeNoise'),
                 sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_MASKS),
}
for i,(key,value) in enumerate([('Extent',(200,120,160)),('Axis',(1,0,0)),('Wind',(117,-57,0))]):
    inputs[key]=node(ue.MaterialExpressionVectorParameter,-1270,190+i*200,
        parameter_name=key,default_value=ue.LinearColor(*value,1.))
for i,(key,value) in enumerate([('Age',1.),('Power',1.),('Mode',0.),('Seed',0.),('HalfLength',50.),('Speed',22500.),('TrailLength',10000.),('ImpactAge',0.)]):
    inputs[key]=node(ue.MaterialExpressionScalarParameter,-1270,800+i*180,parameter_name=key,default_value=value)
pins=[]
for key in inputs:
    pin=ue.CustomInput()
    pin.set_editor_property('input_name',key)
    pins.append(pin)
custom=node(ue.MaterialExpressionCustom,-650,0,code=shader,inputs=pins,output_type=ue.CustomMaterialOutputType.CMOT_FLOAT4)
for key,source in inputs.items():
    assert edit.connect_material_expressions(source,'',custom,key),key
for i,prop in enumerate((ue.MaterialProperty.MP_EMISSIVE_COLOR,ue.MaterialProperty.MP_OPACITY)):
    mask=node(ue.MaterialExpressionComponentMask,-325,270*i,r=not i,g=not i,b=not i,a=bool(i))
    assert edit.connect_material_expressions(custom,'',mask,'')
    assert edit.connect_material_property(mask,'',prop)
edit.recompile_material(m)
assert assets.save_loaded_asset(m,only_if_is_dirty=False)
ue.log('FX material saved')
