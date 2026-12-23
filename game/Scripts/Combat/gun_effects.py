"""Build the pooled gun gas and instanced grit materials in the editor."""
from pathlib import Path
import unreal as ue

root = '/Game/Combat/Support'
edit = ue.MaterialEditingLibrary
assets = ue.EditorAssetLibrary
property_id = ue.MaterialProperty


def begin(name, **settings):
    global material, existing
    material = (ue.load_asset(root + '/' + name) if assets.does_asset_exist(root + '/' + name) else
                ue.AssetToolsHelpers.get_asset_tools().create_asset(name, root, ue.Material, ue.MaterialFactoryNew()))
    material.set_editor_properties(settings)
    existing = list(edit.get_material_expressions(material))


def node(kind, x, y, **settings):
    obj = next((e for e in existing if isinstance(e, kind) and
                tuple(edit.get_material_expression_node_position(e)) == (x, y)), None)
    if obj is None:
        obj = edit.create_material_expression(material, kind, x, y)
    if settings:
        obj.set_editor_properties(settings)
    return obj


def custom_expr(shader, sources, rgba=True):
    pins = []
    for key in sources:
        pin = ue.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
    typ = ue.CustomMaterialOutputType
    out = node(ue.MaterialExpressionCustom, -630, 0, code=shader, inputs=pins,
               output_type=typ.CMOT_FLOAT4 if rgba else typ.CMOT_FLOAT3)
    for key, source in sources.items():
        assert edit.connect_material_expressions(source, '', out, key), key
    return out


def finish():
    edit.recompile_material(material)
    assert assets.save_loaded_asset(material, only_if_is_dirty=False)
    ue.log('FX material saved ' + material.get_path_name())


begin('M_SmallArmsGas', shading_model=ue.MaterialShadingModel.MSM_UNLIT,
      blend_mode=ue.BlendMode.BLEND_TRANSLUCENT, two_sided=True, disable_depth_test=True,
      cast_ray_traced_shadows=False)
inputs = {
    'Eye': node(ue.MaterialExpressionCameraPositionWS, -1290, -1040),
    'WPos': node(ue.MaterialExpressionWorldPosition, -1290, -860),
    'Center': node(ue.MaterialExpressionObjectPositionWS, -1290, -680),
    'Face': node(ue.MaterialExpressionTwoSidedSign, -1290, -500),
    'OpaqueZ': node(ue.MaterialExpressionSceneDepth, -1290, -320),
    'PixelZ': node(ue.MaterialExpressionPixelDepth, -1290, -140),
    'Eddies': node(ue.MaterialExpressionTextureObjectParameter, -1590, 70,
                   parameter_name='Eddies', texture=ue.load_asset('/Engine/EngineResources/DefaultVolumeTexture'),
                   sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR),
    'Terrain': node(ue.MaterialExpressionTextureObjectParameter, -1590, 320,
                    parameter_name='Terrain', texture=ue.load_asset('/Engine/EngineResources/WhiteSquareTexture'),
                    sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_COLOR)
}
for i, (key, rgb) in enumerate([('Extent', (40, 40, 60)), ('BasisX', (1, 0, 0)), ('BasisZ', (0, 0, 1)),
                                ('Offset', (0, 0, 30)), ('Shape', (0, .03, 1)), ('Sun', (0, .5, .8)),
                                ('GroundSample', (.5, .5, 0))]):
    inputs[key] = node(ue.MaterialExpressionVectorParameter, -1290, 80+i*180, parameter_name=key,
                       default_value=ue.LinearColor(*rgb, 1.))
for i, (key, value) in enumerate([('Seed', 1.), ('Power', 1.), ('EddyTexel', 1./96.)]):
    inputs[key] = node(ue.MaterialExpressionScalarParameter, -1290, 1360+175*i, parameter_name=key, default_value=value)
# Embed the source when authoring. Runtime and cooked builds only use the saved asset.
source = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir())) / 'Shaders/Combat/SmallArms.ush'
out = custom_expr(source.read_text(encoding='utf8'), inputs)
for i, prop in enumerate((property_id.MP_EMISSIVE_COLOR, property_id.MP_OPACITY)):
    mask = node(ue.MaterialExpressionComponentMask, -325, 270*i, r=not i, g=not i, b=not i, a=bool(i))
    assert edit.connect_material_expressions(out, '', mask, '')
    assert edit.connect_material_property(mask, '', prop)
finish()

# Each instance encodes a linear reflectance and a warm-earth tint. Actual
# geometry and the scene lights carry the individual chips into shadow.
begin('M_StrikeGrain', used_with_instanced_static_meshes=True)
value = node(ue.MaterialExpressionPerInstanceCustomData, -1240, 0, data_index=0, const_default_value=.15)
interp = node(ue.MaterialExpressionVertexInterpolator, -950, 0)
assert edit.connect_material_expressions(value, '', interp, '')
out = custom_expr('return abs(Value)*(Value<0.?float3(1.,.63,.33):float3(.91,.96,1.));',
                  {'Value': interp}, False)
assert edit.connect_material_property(out, '', property_id.MP_BASE_COLOR)
assert edit.connect_material_property(node(ue.MaterialExpressionConstant, -500, 300, r=.91), '', property_id.MP_ROUGHNESS)
finish()
