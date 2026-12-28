"""Author M_ProceduralBlast. Only the saved material is needed by a game build."""
from pathlib import Path
import unreal as ue

root = '/Game/Combat/Support'
name = 'M_ProceduralBlast'
path = root + '/' + name
assets = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
mat = (ue.load_asset(path) if assets.does_asset_exist(path) else
       ue.AssetToolsHelpers.get_asset_tools().create_asset(name, root, ue.Material, ue.MaterialFactoryNew()))
mat.set_editor_properties(dict(shading_model=ue.MaterialShadingModel.MSM_UNLIT,
                               blend_mode=ue.BlendMode.BLEND_TRANSLUCENT, two_sided=True,
                               disable_depth_test=True, enable_responsive_aa=True, cast_ray_traced_shadows=False))
# The actor class can already be referencing the graph in a commandlet.
existing = list(edit.get_material_expressions(mat))


def node(kind, x, y, **settings):
    obj = next((n for n in existing if isinstance(n, kind) and
                tuple(edit.get_material_expression_node_position(n)) == (x, y)), None)
    if obj is None:
        obj = edit.create_material_expression(mat, kind, x, y)
    if settings:
        obj.set_editor_properties(settings)
    return obj


inputs = {
    'Eye': node(ue.MaterialExpressionCameraPositionWS, -1240, -1080),
    'WPos': node(ue.MaterialExpressionWorldPosition, -1240, -900),
    'Center': node(ue.MaterialExpressionObjectPositionWS, -1240, -720),
    'Face': node(ue.MaterialExpressionTwoSidedSign, -1240, -540),
    'OpaqueZ': node(ue.MaterialExpressionSceneDepth, -1240, -360),
    'PixelZ': node(ue.MaterialExpressionPixelDepth, -1240, -180),
    'Eddies': node(ue.MaterialExpressionTextureObjectParameter, -1550, 40,
                   parameter_name='Eddies', texture=ue.load_asset('/Engine/EngineResources/DefaultVolumeTexture'),
                   sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR),
}
for i, key in enumerate(('Gas', 'FlowLight')):
    inputs[key] = node(ue.MaterialExpressionTextureObjectParameter, -1550, 260+i*240,
                       parameter_name=key, texture=ue.load_asset('/Engine/EngineResources/DefaultVolumeTexture'),
                       sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
for i, (key, rgb) in enumerate([('Extent', (7., 7., 7.)), ('Drift', (.6, -.1, 0.)),
                                ('Sun', (.85, .21, .48)), ('Source', (0., 0., -6.)),
                                ('GroundSample', (.5, .5, 0.)), ('ParticleMin', (-7., -7., -1.)),
                                ('ParticleMax', (7., 7., 13.))]):
    x, y = (-1240, 80 + i*185) if i<5 else (-1550, 1000 + (i-5)*200)
    inputs[key] = node(ue.MaterialExpressionVectorParameter, x, y,
                       parameter_name=key, default_value=ue.LinearColor(*rgb, 1.))
inputs['Terrain'] = node(ue.MaterialExpressionTextureObjectParameter, -1550, 740,
                         parameter_name='Terrain', texture=ue.load_asset('/Engine/EngineResources/WhiteSquareTexture'),
                         sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
for i, (key, v) in enumerate([('Age', 1.), ('Seed', .7), ('SizeFactor', 1.), ('Cell', .17), ('Fade', 1.),
                              ('SootDensityScale', 1.), ('SurfaceKind', 1.), ('HotPhaseDurationScale', 1.5),
                              ('EddyTexel', 1./96.)]):
    inputs[key] = node(ue.MaterialExpressionScalarParameter, -1240, 1090 + i*175,
                       parameter_name=key, default_value=v)
pins = []
for key in inputs:
    pin = ue.CustomInput()
    pin.set_editor_property('input_name', key)
    pins.append(pin)
source = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())) / 'Shaders/Combat/ProceduralBlast.ush'
shader = node(ue.MaterialExpressionCustom, -640, -100, code=source.read_text(encoding='utf8'), inputs=pins,
              output_type=ue.CustomMaterialOutputType.CMOT_FLOAT4)
for name, value in inputs.items():
    assert edit.connect_material_expressions(value, '', shader, name), name
for i, prop in enumerate((ue.MaterialProperty.MP_EMISSIVE_COLOR, ue.MaterialProperty.MP_OPACITY)):
    mask = node(ue.MaterialExpressionComponentMask, -320, 270*i, r=not i, g=not i, b=not i, a=bool(i))
    assert edit.connect_material_expressions(shader, '', mask, '')
    assert edit.connect_material_property(mask, '', prop)
edit.recompile_material(mat)
assert assets.save_loaded_asset(mat, only_if_is_dirty=False)
ue.log('Procedural blast saved ' + mat.get_path_name())
