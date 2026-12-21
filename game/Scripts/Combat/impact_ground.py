"""Build the transient pressure wave and the lit crater / ejecta surfaces in UE."""
from pathlib import Path
from shutil import copyfile
import unreal as ue

ROOT = '/Game/Combat/Support'
edit = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
prop = ue.MaterialProperty


def earth_scan(name, channel, normal=False):
    """Import the cached CC0 farm_soil pair once. See Snowford/SCANS.md."""
    path = ROOT + '/' + name
    if assets.does_asset_exist(path):
        return ue.load_asset(path)
    saved = Path(__file__).resolve().parents[2] / 'Saved'
    source = saved / 'Snowford' / 'scans' / ('farm_soil_' + channel + '.jpg')
    staged = saved / 'Support' / 'ImpactGround' / (name + '.jpg')
    staged.parent.mkdir(parents=True, exist_ok=True)
    copyfile(source, staged)
    task = ue.AssetImportTask()
    task.filename = str(staged)
    task.destination_path = ROOT
    task.automated = True
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    assert task.imported_object_paths, source
    image = ue.load_asset(task.imported_object_paths[0])
    assert isinstance(image, ue.Texture2D)
    if normal:
        image.set_editor_properties(dict(srgb=False,
            compression_settings=ue.TextureCompressionSettings.TC_NORMALMAP))
    assert assets.save_loaded_asset(image, only_if_is_dirty=False)
    return image


def material(name, **settings):
    global mat, existing
    path = ROOT + '/' + name
    mat = (ue.load_asset(path) if assets.does_asset_exist(path) else
           ue.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, ue.Material, ue.MaterialFactoryNew()))
    existing = list(edit.get_material_expressions(mat))
    mat.set_editor_properties(settings)


def node(kind, x, y, **settings):
    value = next((n for n in existing if isinstance(n, kind)
                  and tuple(edit.get_material_expression_node_position(n)) == (x, y)), None)
    if not value:
        value = edit.create_material_expression(mat, kind, x, y)
    if settings:
        value.set_editor_properties(settings)
    return value


def scalar(label, y, value):
    return node(ue.MaterialExpressionScalarParameter, -1100, y, parameter_name=label, default_value=value)


def constant(value, y):
    return node(ue.MaterialExpressionConstant, -300, y, r=value)


def noise(y):
    return node(ue.MaterialExpressionTextureObject, -1100, y, texture=ue.load_asset(ROOT+'/T_SmokeNoise'),
                sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_MASKS)


def custom(pins, code, out):
    inputs = []
    for name in pins:
        pin = ue.CustomInput()
        pin.set_editor_property('input_name', name)
        inputs.append(pin)
    result = node(ue.MaterialExpressionCustom, -660, 0, code=code, output_type=out, inputs=inputs)
    for name, source in pins.items():
        assert edit.connect_material_expressions(source, '', result, name), name
    return result


def finish():
    edit.recompile_material(mat)
    assert assets.save_loaded_asset(mat, only_if_is_dirty=False)
    ue.log('GroundFX saved ' + mat.get_name())


# The shell is just a depth-tested domain. Only the scene behind the pressure
# front moves, with positive and negative lobes that cancel as it passes.
material('M_BlastRefraction', blend_mode=ue.BlendMode.BLEND_TRANSLUCENT,
         shading_model=ue.MaterialShadingModel.MSM_UNLIT,
         refraction_method=ue.RefractionMode.RM_2D_OFFSET,
         two_sided=False, cast_ray_traced_shadows=False, disable_depth_test=False)
offset = custom({
    'P': node(ue.MaterialExpressionWorldPosition, -1100, -640),
    'Centre': node(ue.MaterialExpressionObjectPositionWS, -1100, -455),
    'Eye': node(ue.MaterialExpressionCameraPositionWS, -1100, -270),
    'Phase': scalar('Phase', -40, .22),
    'Strength': scalar('Strength', 155, 1.),
    'Seed': scalar('Seed', 350, 1.),
    'Field': noise(580),
}, r"""
float3 n=normalize(P-Centre);
float3 eye=normalize(Eye-Centre);
float3 radial=n-eye*dot(n,eye);
float2 v=TransformWorldVectorToView(radial).xy;
float r=length(radial);
float2 uv=v*.016+float2(Seed*.27,Seed*.34)+Phase*float2(.006,-.009);
float a=Texture2DSampleLevel(Field,FieldSampler,uv,0).r-.5;
float b=Texture2DSampleLevel(Field,FieldSampler,uv*3.71+.39,0).r-.5;
float d=r+.055*a+.026*b;
float push=exp(-pow(abs(d-.824)*8.7,2.));
float pull=exp(-pow(abs(d-.57)*6.5,2.));
float edge=1.-smoothstep(.925,.998,r);
float2 warp=(v/max(r,.07)+float2(b,-a)*.17)*(push-.39*pull);
float fade=1.-smoothstep(.10,1.,Phase);
float distanceScale=clamp(2900./max(length(Eye-Centre),100.),.36,1.18);
return warp*(edge*fade*Strength*distanceScale*.021)*(1280./max(View.ViewSizeAndInvSize.x,400.));
""", ue.CustomMaterialOutputType.CMOT_FLOAT2)
assert edit.connect_material_property(offset, '', prop.MP_REFRACTION)
assert edit.connect_material_property(constant(0., 210), '', prop.MP_OPACITY)
assert edit.connect_material_property(constant(0., 395), '', prop.MP_EMISSIVE_COLOR)
finish()

# UV0 is measured in metres. UV1 stores distance to the broken lip in
# normalized crater coordinates and which surface was disturbed.
soil_color = earth_scan('T_ImpactSoil', 'Diffuse')
soil_normal = earth_scan('T_ImpactSoilN', 'nor_dx', normal=True)
material('M_CraterBed', two_sided=True)
soil_uv = node(ue.MaterialExpressionTextureCoordinate, -1410, 322, u_tiling=.69, v_tiling=.69)
grain = node(ue.MaterialExpressionTextureSample, -1110, 318, texture=soil_color)
assert edit.connect_material_expressions(soil_uv, '', grain, 'UVs')
profile = node(ue.MaterialExpressionTextureCoordinate, -1150, -225, coordinate_index=1)
rock = custom({
    'UV': node(ue.MaterialExpressionTextureCoordinate, -1150, -435, coordinate_index=0),
    'Profile': profile,
    'Loam': grain,
    'Field': noise(-20),
}, r"""
float2 p=UV;
float d=saturate(Profile.x*.88);
float paved=saturate(Profile.y);
float a=Texture2DSample(Field,FieldSampler,p*.011).r;
float b=Texture2DSample(Field,FieldSampler,p*.046).r;
float c=Texture2DSample(Field,FieldSampler,p*.19).r;
float f=Texture2DSample(Field,FieldSampler,p*.64).r;
float3 band=float3(.018,.011,.0065);
float3 earth=lerp(band,float3(.105,.055,.027),saturate(.34*a+.43*b+.31*c));
// Preserve the photographed granularity through the darker, churned centre.
float3 soil=max(.002,Loam.rgb*float3(.78,.72,.71));
earth=lerp(earth,soil,.69);
float3 rubble=lerp(float3(.033,.029,.027),float3(.23,.207,.169),saturate(.22*a+.36*b+.47*c));
float4 nn=float4(a,b,c,f)-.5;
float noise=dot(nn,float4(.46,.32,.22,.19));
float rim=smoothstep(.45,.90,d+noise*.45);
float3 base=lerp(earth,rubble,paved*(.18+.82*rim));
float crack=1.;
if(paved>.1)
{
    float2 q=p*5.5+float2(b-.5,c-.5)*.12;
    float2 cell=floor(q);
    float2 local=frac(q);
    float2 dist=float2(8.,8.);
    [unroll] for(int i=-1;i<=1;i++) [unroll] for(int j=-1;j<=1;j++)
    {
        float2 o=float2(i,j);
        float2 site=frac(sin(float2(dot(cell+o,float2(11.7,41.3)),dot(cell+o,float2(73.2,17.21))))*4571.43);
        float2 delta=o+.13+.74*site-local;
        float z=dot(delta,delta);
        dist=float2(min(dist.x,z),min(dist.y,max(dist.x,z)));
    }
    float aa=max(.024,.7*fwidth(q.x)+.7*fwidth(q.y));
    crack=lerp(1.,.22+.78*smoothstep(.0,aa+.036,dist.y-dist.x),rim*saturate(1.-aa));
}
float grit=smoothstep(.66,.82,.35*b+.65*f);
float charred=lerp(.21,1.,smoothstep(.08,.88,d+noise*.62));
float3 color=base*(.62+1.13*c+noise*.58)*charred*crack;
color+=grit*float3(.068,.057,.044)*(.4+.6*rim);
return float4(max(color,.002),saturate(.82+.15*b-.12*grit));
""", ue.CustomMaterialOutputType.CMOT_FLOAT4)
for i, out in enumerate((prop.MP_BASE_COLOR, prop.MP_ROUGHNESS)):
    mask = node(ue.MaterialExpressionComponentMask, -310, 260*i, r=not i, g=not i, b=not i, a=bool(i))
    assert edit.connect_material_expressions(rock, '', mask, '')
    assert edit.connect_material_property(mask, '', out)
# Reuse the project's high-frequency stone relief. These texture coordinates
# are independent of the pavement paint, so stripes end at the torn edge.
detail = node(ue.MaterialExpressionTextureSample, -600, 620,
              texture=ue.load_asset('/Game/Maps/Snowford/Surfaces/T_SillN'),
              sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_NORMAL)
loam_normal = node(ue.MaterialExpressionTextureSample, -1100, 851,
                   texture=soil_normal, sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_NORMAL)
assert edit.connect_material_expressions(soil_uv, '', loam_normal, 'UVs')
paved_mask = node(ue.MaterialExpressionComponentMask, -608, 980, r=False, g=True, b=False, a=False)
assert edit.connect_material_expressions(profile, '', paved_mask, '')
relief = node(ue.MaterialExpressionLinearInterpolate, -270, 695)
for source, pin in [(loam_normal, 'A'), (detail, 'B'), (paved_mask, 'Alpha')]:
    assert edit.connect_material_expressions(source, '', relief, pin)
assert edit.connect_material_property(relief, '', prop.MP_NORMAL)
finish()

for label, dark, light in (
        ('M_DirtClod', (.009, .005, .003), (.088, .048, .020)),
        ('M_PavingChip', (.046, .045, .046), (.32, .31, .293))):
    material(label, used_with_instanced_static_meshes=True)
    rand = node(ue.MaterialExpressionPerInstanceRandom, -850, -200)
    mix = node(ue.MaterialExpressionLinearInterpolate, -330, 5)
    for source, key in [(rand, 'Alpha'),
                        (node(ue.MaterialExpressionConstant3Vector, -850, 0, constant=ue.LinearColor(*dark, 1.)), 'A'),
                        (node(ue.MaterialExpressionConstant3Vector, -850, 200, constant=ue.LinearColor(*light, 1.)), 'B')]:
        assert edit.connect_material_expressions(source, '', mix, key)
    assert edit.connect_material_property(mix, '', prop.MP_BASE_COLOR)
    assert edit.connect_material_property(constant(.93, 310), '', prop.MP_ROUGHNESS)
    finish()
