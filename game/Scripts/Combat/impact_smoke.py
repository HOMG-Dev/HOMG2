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
// Only dust lifted from the surface can contain snow. The hot carbon
// fraction keeps its own albedo, even when it rises over a white field.
float3 earth=Texture2DSampleLevel(Terrain,TerrainSampler,GroundSample.xy,0).rgb;
float snow=GroundSample.z*smoothstep(.14,.55,earth.b);
float3 mineral=SurfaceKind<.5?float3(.66,.57,.48):
    SurfaceKind>1.5?float3(.49,.47,.44):float3(.49,.36,.25);
// Stretch visible incandescence only. Gas motion, opacity and white flash use Age.
float flameAge=Age/max(.01,HotPhaseDurationScale);
// Eddies expand and lose their finest structure as the plume cools.
float dispersed=smoothstep(7.,18.,Age);
float detailScale=1./max(.65,scale+.024*Age+.136*max(Age-2.9,0.));
float rise=.12*Age+1.35*(1.-exp(-.62*Age));
float3 phase=-Drift.xyz*(.62*Age+.086*max(0.,Age-4.))-float3(0.,0.,rise);
float3 seedOffset=frac(Seed*float3(.711,.431,.629))*8.;
float formed=smoothstep(.14,.44,Age);
// Keep the dark inner body thick and connected as it rises. Fine wisps can
// peel at its perimeter while this slow envelope carries the main smoke.
float body=formed*(1.-smoothstep(6.,16.,Age));
float split=smoothstep(.08,.45,Age);
float billow=smoothstep(.19,.54,Age)*(1.-smoothstep(1.68,3.9,Age));
bool flying=Age<2.1;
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
    float solids=flying?max(0.,-Velocity.SampleLevel(VelocitySampler,uv,0).w):0.;
    if(state.x+state.y+solids<.00015)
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
    float3 q=(fromImpact+phase-flow*lerp(.49,.72,billow))*detailScale+seedOffset;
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
    float3 uv2=uv+uvScale*warp*lerp(.31,1.04,formed)/detailScale;
    state=Gas.SampleLevel(GasSampler,uv2,0);
    float roughness=clamp(1.+wisp*2.35,.025,2.6);
    float above=smoothstep(.38,1.86,fromImpact.z/scale);
    float edge=smoothstep(.197,.658,state.x*max(.055,1.+2.42*wisp));
    float thin=lerp(.51,1.36,smoothstep(3.6,9.,Age));
    float soot=state.x*lerp(1.34,(thin+5.18*edge)*(.36+.64*above),body);
    float fringe=smoothstep(.56,2.1,length(fromImpact.xy)/scale);
    float skirt=fringe*(1.-smoothstep(.85,4.5,Age));
    float lowDust=skirt*(1.-smoothstep(.72,2.81,fromImpact.z/scale));
    float dust=state.y*(lerp(1.24,1.53-1.13*above,body)+2.48*lowDust);
    float sprayEdge=smoothstep(.05,.48,state.y*(.88+1.78*wisp));
    dust*=lerp(1.,.39+1.83*sprayEdge,lowDust);
    float grit=skirt*smoothstep(.061,.19,Age);
    soot+=state.x*grit*(1.-above)*1.92;
    // Thicken the core after the flash. A lighter adjustment at the edge
    // leaves the fine curls legible and keeps dust and ballistic tips separate.
    float sootBoost=lerp(1.,SootDensityScale,smoothstep(.22,.68,Age)*lerp(.30,1.,edge));
    soot*=sootBoost;
    float3 gritWarp=(warp*lerp(.16,.88,split)+.013*fine.yzx+.009*strand.zxy)*scale;
    float3 grainUV=pos*uvScale+.5+uvScale*gritWarp;
    float lifted=flying?max(0.,-Velocity.SampleLevel(VelocitySampler,grainUV,0).w):0.;
    float raw=lifted*clamp(.94+wisp*(1.91+split*2.34)+.19*strand.z,.015,2.8);
    float grains=raw*lerp(8.43,1.55,split)*(.031+.969*smoothstep(.17,.96,raw));
    float sigmaGas=(soot+dust)*lerp(roughness,clamp(1.+wisp*1.65,.055,2.25),body);
    float fraction=grains/max(.0001,grains+sigmaGas);
    // Preserve a dense, rolling body after the hot launch. The hold rises
    // gradually so the plume does not pop into a flat opaque blob at impact.
    float lateHold=1.+.30*smoothstep(.53,1.51,Age);
    float sigma=(sigmaGas+grains)*Fade*lateHold;
    // Thin strands separate before the remaining gas mixes into the air.
    sigma*=lerp(1.,clamp(1.09+haze*2.33,.036,2.65),dispersed);
    // Optical extinction is dominated by soot but mineral dust scatters
    // substantially more light. Recover the pale streaks lifted from the
    // ground using their actual mixture, including on the underside.
    float particulate=state.y/max(.011,state.r+state.y);
    float entrained=body*particulate*(1.-smoothstep(1.26,4.32,fromImpact.z/scale));
    float ratio=lerp(dust/max(.0001,soot+dust),particulate,entrained*.88);
    float sootShadow=(sootBoost-1.)*state.x/max(.03,state.x+state.y);
    float optical=state.w*Fade*(1.+.50*sootShadow);
    float skyDepth=FlowLight.SampleLevel(FlowLightSampler,uv2,0).w*Fade*(1.+.35*sootShadow);
    float selfLight=clamp(.95+.42*(fold.y-fine.z)+n*1.85,.13,1.74);
    float icy=snow*fringe*(1.-smoothstep(2.2,5.,Age))*smoothstep(.31,.86,particulate)*(1.-.6*above);
    float3 powder=lerp(mineral,float3(.82,.91,1.02),saturate(icy+snow*lowDust*particulate*.78));
    float3 albedo=lerp(float3(.14,.12,.10),powder,ratio);
    albedo+=float3(.102,.098,.091)*entrained;
    // Resolve the light-facing edges of the rolling gas. Sample the tilt
    // of both the transported gas and its sub-cell curls towards the sun.
    float3 toSun=uvScale*sun*Cell*1.28;
    float2 mixWeight=float2(1.,.67*ratio);
    float lit=dot(Gas.SampleLevel(GasSampler,uv2+toSun,0).xy,mixWeight);
    float shade=dot(Gas.SampleLevel(GasSampler,uv2-toSun,0).xy,mixWeight);
    float slope=(shade-lit)/max(.13,shade+lit);
    float3 sunR=float3(dot(sun,float3(.36,.48,-.8)),dot(sun,float3(-.8,.6,0.)),dot(sun,float3(.48,.64,.6)));
    float erode=noise.Sample(Eddies,EddiesSampler,(q+sun*.173)*.88).w;
    float peel=noise.Sample(Eddies,EddiesSampler,(r+sunR*.099)*2.11+float3(3.9,1.4,5.6)).w;
    float relief=.46*(broad.w-erode)+.24*(fold.w-peel);
    float angle=saturate(.021+1.02*slope+relief*1.11*max(body,skirt));
    float direct=exp(-optical*2.93);
    float openSky=exp(-.96*skyDepth);
    float upper=Gas.SampleLevel(GasSampler,uv2+float3(0.,0.,uvScale.z*Cell*1.66),0).x;
    float crest=saturate((state.r-upper)/max(.13,state.r+upper)+(.23*relief+.22*n)*body);
    float3 ambient=float3(.204,.204,.227)+float3(.48,.52,.60)*openSky;
    // Indirect light from the snow softens the lower faces of curls.
    float bounce=saturate((upper-state.r)/max(.12,upper+state.r));
    float carbon=smoothstep(.12,.34,Age)*smoothstep(.12,.80,soot/max(.0001,soot+dust));
    float ambientScale=lerp(1.,1.08,carbon);
    ambient+=float3(.31,.287,.25)*bounce*exp(-.22*skyDepth)*ambientScale;
    // Skylight picks out exposed crests, even on the back of the cloud.
    ambient+=float3(1.55,1.58,1.68)*crest*crest*exp(-.82*skyDepth)*ambientScale;
    float3 single=float3(1.78,1.42,1.04)*direct*(.42+1.52*forward)*(.075+.98*angle);
    float directional=.30+1.08*smoothstep(-.87,.18,mu);
    float rim=pow(angle,5.7)*exp(-optical*2.16)*saturate(state.r*2.82)*directional;
    float3 multiple=float3(.91,.75,.61)*exp(-optical*.59)*ambientScale;
    // Black carbon scatters much less of the incident sun than pale dust.
    // Attenuate direct rim light most strongly and preserve the soft light
    // in the folds. Heat emission is added separately, below this step.
    float response=lerp(1.,saturate(SootSunResponse),carbon);
    float3 source=albedo*((ambient+multiple)*(.62+.38*response)+
        single*(.13+.87*response)+float3(15.5,11.8,8.3)*rim*response);
    // Thin sunlit ridges remain visible as the heavy jets shed soot. Keep
    // the shadowed core dense, with the strongest relief on the first roll.
    float exposed=saturate(.23+.86*slope+1.58*relief+.9*n);
    // Sunlit, upturned edges are visible even before the last soil tips
    // break up. Let self-shadow, rather than a uniform tint, cut the folds.
    float rimAge=smoothstep(.18,.39,Age)*(1.-smoothstep(1.70,4.1,Age));
    float wrap=saturate(-.07+1.19*slope+.20*crest+1.18*relief);
    float edgeLight=pow(wrap,2.18)*exp(-optical*.86)*saturate(3.4*state.r);
    source+=float3(7.6,6.12,4.69)*rimAge*above*carbon*edgeLight*(.76+.63*exposed)*response*directional;
    source*=lerp(1.,.56+.91*exposed,skirt*ratio);
    source+=lowDust*ratio*exp(-.54*skyDepth)*float3(.96,1.01,1.09)*exposed*exposed;
    source+=float3(.058,.054,.045)*entrained*exp(-.33*optical);
    // Heavy soil, char and grit catch a narrow grazing highlight. Derive
    // both the terminator and cast shadow from the actual spray, not from
    // the camera. A cold dark recess separates neighbouring bright crests.
    [branch] if(lifted>.001)
    {
        float front=max(0.,-Velocity.SampleLevel(VelocitySampler,grainUV+toSun*.56,0).w);
        float behind=max(0.,-Velocity.SampleLevel(VelocitySampler,grainUV-toSun*.56,0).w);
        float facing=saturate((behind-front)/max(.17,behind+front+lifted*.32)+relief*.73+.14*fine.z);
        float outer=exp(-optical*1.72-front*.12);
        float3 clod=lerp(float3(.078,.055,.04),float3(.082,.074,.067),step(1.5,SurfaceKind));
        float3 colour=clod*(.38+openSky*.85+.24*exposed);
        colour+=float3(14.8,12.6,9.34)*outer*pow(facing,2.78)*(.39+.78*directional+.41*forward);
        colour+=float3(.093,.084,.074)*exp(-skyDepth*1.6)*exposed;
        colour+=float3(.73,.55,.43)*facing*exp(-optical*1.03);
        source=lerp(source,colour,fraction);
    }
    // Local light from the hot pocket illuminates the cooler dust for a
    // few frames, falling off rapidly outside the origin.
    float coreFalloff=exp(-1.5*length(fromImpact)/scale);
    source+=float3(15.9,3.71,.49)*coreFalloff*exp(-max(0.,flameAge-.04)*15.5)*selfLight;
    // Short, volumetric incandescent phase. Extinction is shared by fire
    // and particles, so the dark skin can hide the hot centre.
    float heat=state.z*exp(-max(0.,flameAge-.066)*18.)*max(.05,.68+wisp+n*2.4);
    float flame=smoothstep(.147,1.51,heat);
    float3 fire=lerp(float3(7.5,.436,.012),float3(92.,32.,3.7),flame);
    float glow=pow(saturate(state.z*.8),2.)*(1.-smoothstep(.102,.234,flameAge));
    source+=fire*flame*flame+float3(2.12,.54,.074)*heat*exp(-length(fromImpact)*1.68);
    float warmWake=pow(saturate(state.z*.64),.70)*smoothstep(.045,.105,Age)*
        (1.-smoothstep(.78,1.55,Age))*exp(-Age*1.34);
    float plumeInterior=exp(-.11*dot(fromImpact.xy,fromImpact.xy)/(scale*scale)-.035*fromImpact.z*fromImpact.z/(scale*scale));
    source+=float3(5.2,1.86,.43)*warmWake*plumeInterior*(.24+.76*saturate(.45+slope*1.8+relief))*exp(-optical*1.52);
    source+=float3(2.15,.47,.046)*glow*smoothstep(-.13,.21,wisp)*exp(-.94*optical);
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
    float3 rimDistance=min(groundUV,1.-groundUV);
    float boundary=smoothstep(.0,.14,min(rimDistance.x,rimDistance.y));
    float amount=.61*(1.-exp(-shadow*Fade*.84))*boundary;
    trans*=1.-amount;
}
// Integrate a sub-frame hot pocket at impact. Test closest approach
// against the opaque surface so a wall in front of the source stays dark.
if(Age<.25)
{
    float3 toHot=Source.xyz+float3(0,0,.58*scale)-origin;
    float centreT=dot(toHot,dir);
    float3 closest=toHot-dir*clamp(centreT,entry,exitT);
    float d2=dot(closest,closest)/(scale*scale);
    float visible=saturate((exitT-centreT+1.75*scale)/(1.5*scale));
    float peak=1.-smoothstep(.025,.091,Age);
    float energy=peak*peak*visible*(510.*exp(-d2*.84)+14.*exp(-d2*.23));
    rgb+=energy*float3(1.,.9,.72);
    float flash=1.-smoothstep(.06,.25,Age);
    float sparks=1.-smoothstep(.06,.171,Age);
    rgb+=visible*(float3(51.,29.,8.)*sparks*sparks*exp(-d2*5.1)+float3(2.11,.64,.16)*flash*flash*exp(-d2*.29));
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
    'Terrain':node(ue.MaterialExpressionTextureObjectParameter,-1580,795,
        parameter_name='Terrain',texture=ue.load_asset('/Engine/EngineResources/WhiteSquareTexture'),
        sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR),
    'GroundSample':node(ue.MaterialExpressionVectorParameter,-1580,1020,
        parameter_name='GroundSample',default_value=ue.LinearColor(.5,.5,0.,1.)),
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
                                 ('SootSunResponse',.31),('SurfaceKind',0.),('SootDensityScale',1.)]):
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
