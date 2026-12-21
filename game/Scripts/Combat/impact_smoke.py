"""Create the runtime gas renderer. Only the compute solver writes the volume."""
import unreal as ue

root = '/Game/Combat/Support'
name = 'M_ImpactSmoke'
edit = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
m = (ue.load_asset(root+'/'+name) if assets.does_asset_exist(root+'/'+name) else
     ue.AssetToolsHelpers.get_asset_tools().create_asset(name,root,ue.Material,ue.MaterialFactoryNew()))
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


# Sample the single evolving 3D field. The cube supplies coverage only.
# The exit surface works inside the smoke as well as outside.
shader = r"""
if(Face>0. || Fade<=.0001)return 0.;
struct FEddies
{
    float texel;
    // The shared volume has a one-texel border duplicating its first plane.
    float4 Sample(Texture3D tex,SamplerState smp,float3 p)
    {
        return tex.SampleLevel(smp,texel*.5+(1.-texel)*frac(p*.125),0);
    }
};
FEddies noise;
noise.texel=EddyTexel;
float3 dir=normalize(WPos-Eye);
float3 origin=(Eye-Center)*.01;
float3 halfSize=Extent.xyz;
float3 inv=rcp(sign(dir+1.e-9)*max(abs(dir),.00001));
float3 low=(-halfSize-origin)*inv,high=(halfSize-origin)*inv;
float3 near3=min(low,high),far3=max(low,high);
float entry=max(0.,max(near3.x,max(near3.y,near3.z)));
float back=min(far3.x,min(far3.y,far3.z));
float opaque=OpaqueZ*length(WPos-Eye)*.01/max(PixelZ,.001);
float exitT=min(back,opaque);
if(exitT<=entry)return 0.;
float3 uvScale=.5/halfSize;
float trans=1.;
float3 rgb=0.;
float3 sun=normalize(Sun.xyz);
float mu=dot(dir,sun);
float forward=pow(saturate(mu*.5+.5),5.);
float scale=max(.45,SizeFactor);
// Stretch visible incandescence only. Gas motion, opacity and white flash use Age.
float flameAge=Age/max(.01,HotPhaseDurationScale);
// Eddies expand and lose their finest structure as the plume cools.
float dispersed=smoothstep(3.,12.,Age);
float detailScale=1./max(.65,scale+.024*Age+.136*max(Age-2.9,0.));
float rise=.32*Age+2.52*(1.-exp(-1.03*Age));
float3 phase=-Drift.xyz*(.62*Age+.086*max(0.,Age-4.))-float3(0.,0.,rise);
float3 seedOffset=frac(Seed*float3(.711,.431,.629))*8.;
float formed=smoothstep(.18,.48,Age);
float body=formed*(1.-smoothstep(2.8,10.,Age));
float rangeFade=smoothstep(24.,115.,length(origin));
float dsTarget=Cell*lerp(.39,1.32,rangeFade);
float stride=max(dsTarget,(back-entry)/300.);
int steps=min(300,(int)ceil((exitT-entry)/stride));
// Screen dither only perturbs the integration offset, never the density.
float jitter=Texture2DSampleLevel(Dither,DitherSampler,(floor(Screen.xy)+.5)/256.,0).r;
float t=entry+stride*(.03+.94*jitter);
[loop] for(int j=0;j<steps;j++,t+=stride)
{
    if(t>=exitT)break;
    float3 pos=origin+t*dir;
    float3 uv=pos*uvScale+.5;
    float4 state=Gas.SampleLevel(GasSampler,uv,0);
    if(state.x+state.y<.00015)
    {
        // In empty air skip one near-field tap without changing the
        // sample phase at the next occupied interval.
        if(stride<.49*Cell && state.x+state.y==0.){ t+=stride; ++j; }
        continue;
    }
    // Backtrace the short interval between fixed GPU steps. The detail
    // displacement is transported with the same fluid as the soot.
    [branch] if(SinceStep>.00001)
        uv-=Velocity.SampleLevel(VelocitySampler,uv,0).xyz*(SinceStep*uvScale);
    float3 fromImpact=pos-Source.xyz;
    float3 flow=FlowLight.SampleLevel(FlowLightSampler,uv,0).xyz;
    float3 q=(fromImpact+phase-flow*.49)*detailScale+seedOffset;
    // The four scales drift with the fluid. Rotate between bands to avoid
    // repeating the same curls at octave multiples.
    float4 broad=noise.Sample(Eddies,EddiesSampler,q*.88);
    float3 r=q+.115*broad.xyz;
    r=float3(dot(r,float3(.36,.48,-.8)),dot(r,float3(-.8,.6,0.)),dot(r,float3(.48,.64,.6)));
    float4 fold=noise.Sample(Eddies,EddiesSampler,r*2.11+float3(3.9,1.4,5.6));
    float4 fine=noise.Sample(Eddies,EddiesSampler,(r.yzx+.105*fold.xyz)*4.91);
    float4 strand=noise.Sample(Eddies,EddiesSampler,(q.zxy+.045*fine.xyz)*10.57);
    float n=dot(float4(broad.w,fold.w,fine.w,strand.w),float4(.38,.29,.136,.06));
    float wisp=n+.123*fold.x+.114*strand.z;
    float haze=.56*broad.w+.31*fold.w+.32*broad.z+.13*fine.y;
    float3 warp=broad.xyz*.165+fold.xyz*.089+fine.xyz*.039+strand.xyz*.015;
    float3 uv2=uv+uvScale*warp*lerp(.47,1.23,formed)/detailScale;
    state=Gas.SampleLevel(GasSampler,uv2,0);
    float roughness=clamp(1.+wisp*2.35,.025,2.6);
    float above=smoothstep(.38,1.86,fromImpact.z/scale);
    float edge=smoothstep(.197,.658,state.x*max(.055,1.+2.42*wisp));
    float thin=lerp(.215,1.36,smoothstep(1.4,5.8,Age));
    float soot=state.x*lerp(2.46,(thin+8.32*edge)*(.064+.936*above),body);
    float dust=state.y*lerp(.74,1.38-1.06*above,body);
    float sigma=(soot+dust)*Fade*lerp(roughness,clamp(1.+wisp*1.35,.08,2.25),body);
    // Thin strands separate before the remaining gas mixes into the air.
    sigma*=lerp(1.,clamp(1.09+haze*2.33,.036,2.65),dispersed);
    // Optical extinction is dominated by soot but mineral dust scatters
    // substantially more light. Recover the pale streaks lifted from the
    // ground using their actual mixture, including on the underside.
    float particulate=state.y/max(.011,state.r+state.y);
    float entrained=body*particulate*(1.-smoothstep(1.26,4.32,fromImpact.z/scale));
    float ratio=lerp(dust/max(.0001,soot+dust),particulate,entrained*.88);
    float optical=state.w*Fade;
    float skyDepth=FlowLight.SampleLevel(FlowLightSampler,uv2,0).w*Fade;
    float selfLight=clamp(.95+.42*(fold.y-fine.z)+n*1.85,.13,1.74);
    float3 albedo=lerp(float3(.066,.061,.059),float3(.43,.38,.329),ratio);
    albedo+=float3(.115,.107,.096)*entrained;
    // Resolve the light-facing edges of the rolling gas. Sample the tilt
    // of both the transported gas and its sub-cell curls towards the sun.
    float3 toSun=uvScale*sun*Cell*1.28;
    float lit=Gas.SampleLevel(GasSampler,uv2+toSun,0).x;
    float shade=Gas.SampleLevel(GasSampler,uv2-toSun,0).x;
    float slope=(shade-lit)/max(.13,shade+lit);
    float3 sunR=float3(dot(sun,float3(.36,.48,-.8)),dot(sun,float3(-.8,.6,0.)),dot(sun,float3(.48,.64,.6)));
    float erode=noise.Sample(Eddies,EddiesSampler,(q+sun*.173)*.88).w;
    float peel=noise.Sample(Eddies,EddiesSampler,(r+sunR*.099)*2.11+float3(3.9,1.4,5.6)).w;
    float relief=.46*(broad.w-erode)+.24*(fold.w-peel);
    float angle=saturate(.021+1.02*slope+relief*1.11*body);
    float direct=exp(-optical*2.93);
    float openSky=exp(-.96*skyDepth);
    float upper=Gas.SampleLevel(GasSampler,uv2+float3(0.,0.,uvScale.z*Cell*1.66),0).x;
    float crest=saturate((state.r-upper)/max(.13,state.r+upper)+(.23*relief+.22*n)*body);
    float3 ambient=float3(.254,.248,.269)+float3(.46,.51,.61)*openSky;
    // Indirect light from the snow softens the lower faces of curls.
    float bounce=saturate((upper-state.r)/max(.12,upper+state.r));
    ambient+=float3(.31,.287,.25)*bounce*exp(-.22*skyDepth);
    // Skylight picks out exposed crests, even on the back of the cloud.
    ambient+=float3(1.70,1.79,1.94)*crest*crest*exp(-.72*skyDepth);
    float3 single=float3(2.35,1.98,1.64)*direct*(.42+1.52*forward)*(.12+angle);
    float directional=.145+.93*smoothstep(-.87,.18,mu);
    float rim=pow(angle,5.7)*exp(-optical*2.16)*saturate(state.r*2.82)*directional;
    float3 multiple=float3(.50,.411,.343)*exp(-optical*.57);
    // Black carbon scatters much less of the incident sun than pale dust.
    // Attenuate direct rim light most strongly and preserve the soft light
    // in the folds. Heat emission is added separately, below this step.
    float carbon=smoothstep(.12,.34,Age)*smoothstep(.12,.80,soot/max(.0001,soot+dust));
    float response=lerp(1.,saturate(SootSunResponse),carbon);
    float3 source=albedo*((ambient+multiple)*(.755+.245*response)+
        single*(.32+.68*response)+float3(43.,33.4,24.1)*rim*response);
    source+=float3(.058,.054,.045)*entrained*exp(-.33*optical);
    // Local light from the hot pocket illuminates the cooler dust for a
    // few frames, falling off rapidly outside the origin.
    float coreFalloff=exp(-1.22*length(fromImpact)/scale);
    source+=float3(8.,1.87,.22)*coreFalloff*exp(-max(0.,flameAge-.04)*14.)*selfLight;
    // Short, volumetric incandescent phase. Extinction is shared by fire
    // and particles, so the dark skin can hide the hot centre.
    float heat=state.z*exp(-max(0.,flameAge-.066)*18.)*max(.06,.72+wisp+n*2.);
    float flame=smoothstep(.17,1.4,heat);
    float3 fire=lerp(float3(4.,.24,.005),float3(86.,27.,2.),flame);
    source+=fire*flame*flame+float3(3.5,.59,.04)*heat*exp(-length(fromImpact)*1.35);
    float w=1.-exp(-stride*sigma);
    rgb+=trans*w*source;
    trans*=1.-w;
    if(trans<.006)break;
}
// Modulate the receiver by the same light-space density. Scene clipping
// keeps buildings, wheels, and people in front of the plume unobscured.
if(opaque<back && trans>.004)
{
    float3 hit=origin+dir*opaque;
    float3 groundUV=hit*uvScale+.5;
    float shadow=Gas.SampleLevel(GasSampler,groundUV,0).w;
    float amount=.61*(1.-exp(-shadow*Fade*.84));
    trans*=1.-amount;
}
// Integrate a sub-frame hot pocket at impact. Test closest approach
// against the opaque surface so a wall in front of the source stays dark.
if(Age<.085)
{
    float3 toHot=Source.xyz+float3(0,0,.58*scale)-origin;
    float centreT=dot(toHot,dir);
    float3 closest=toHot-dir*clamp(centreT,entry,exitT);
    float d2=dot(closest,closest)/(scale*scale);
    float visible=saturate((exitT-centreT+1.75*scale)/(1.5*scale));
    float peak=1.-smoothstep(.016,.071,Age);
    float energy=peak*peak*visible*(290.*exp(-d2*.81)+22.*exp(-d2*.248));
    rgb+=energy*float3(1.,.9,.72);
    trans*=exp(-energy*.17);
}
return float4(rgb/max(1.-trans,.00001),saturate(1.-trans));
"""
inputs={
    'WPos':node(ue.MaterialExpressionWorldPosition,-1250,-1080),
    'Eye':node(ue.MaterialExpressionCameraPositionWS,-1250,-920),
    'Center':node(ue.MaterialExpressionObjectPositionWS,-1250,-760),
    'Face':node(ue.MaterialExpressionTwoSidedSign,-1250,-600),
    'OpaqueZ':node(ue.MaterialExpressionSceneDepth,-1250,-440),
    'PixelZ':node(ue.MaterialExpressionPixelDepth,-1250,-280),
    'Screen':node(ue.MaterialExpressionScreenPosition,-1250,-120),
    'Dither':node(ue.MaterialExpressionTextureObject,-1250,60,texture=ue.load_asset(root+'/T_SmokeNoise'),
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_MASKS),
    'Eddies':node(ue.MaterialExpressionTextureObjectParameter,-1580,60,
        parameter_name='Eddies',texture=ue.load_asset('/Engine/EngineResources/DefaultVolumeTexture'),
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR),
    'Gas':node(ue.MaterialExpressionTextureObjectParameter,-1250,280,
        parameter_name='Gas',texture=ue.load_asset('/Engine/EngineResources/DefaultVolumeTexture'),
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR),
}
for i,key in enumerate(('Velocity','FlowLight')):
    inputs[key]=node(ue.MaterialExpressionTextureObjectParameter,-1580,280+i*230,
        parameter_name=key,texture=ue.load_asset('/Engine/EngineResources/DefaultVolumeTexture'),
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
for i,(key,value) in enumerate([('Extent',(7,7,7)),('Source',(0,0,-6)),('Sun',(.85,.21,.48)),('Drift',(1.,-.55,0.))]):
    inputs[key]=node(ue.MaterialExpressionVectorParameter,-1250,560+i*200,
        parameter_name=key,default_value=ue.LinearColor(*value,1.))
for i,(key,value) in enumerate([('Age',1.),('Fade',1.),('Cell',.15),('Seed',0.),('SizeFactor',1.),
                                 ('HotPhaseDurationScale',1.),('SinceStep',0.),('EddyTexel',1./96.),
                                 ('SootSunResponse',.20)]):
    inputs[key]=node(ue.MaterialExpressionScalarParameter,-1250,1360+i*180,parameter_name=key,default_value=value)
pins=[]
for key in inputs:
    pin=ue.CustomInput()
    pin.set_editor_property('input_name',key)
    pins.append(pin)
custom=node(ue.MaterialExpressionCustom,-650,0,code=shader,
            inputs=pins,output_type=ue.CustomMaterialOutputType.CMOT_FLOAT4)
for key,source in inputs.items():
    assert edit.connect_material_expressions(source,'PixelPosition' if key=='Screen' else '',custom,key),key
for i,prop in enumerate((ue.MaterialProperty.MP_EMISSIVE_COLOR,ue.MaterialProperty.MP_OPACITY)):
    mask=node(ue.MaterialExpressionComponentMask,-325,270*i,r=not i,g=not i,b=not i,a=bool(i))
    assert edit.connect_material_expressions(custom,'',mask,'')
    assert edit.connect_material_property(mask,'',prop)
edit.recompile_material(m)
assert assets.save_loaded_asset(m,only_if_is_dirty=False)
ue.log('FX material saved')
