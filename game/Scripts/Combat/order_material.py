"""Generate the world-space, counter-rotating order decal in Unreal Editor."""
import unreal as ue


path = '/Game/Combat/UI'
wall = '-orderwall' in ue.SystemLibrary.get_command_line().lower().split()
name = 'M_OrderWall' if wall else 'M_OrderGround'
assets = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
if assets.does_asset_exist(path + '/' + name):
    material = ue.load_asset(path + '/' + name)
else:
    material = ue.AssetToolsHelpers.get_asset_tools().create_asset(
        name, path, ue.Material, ue.MaterialFactoryNew())
# The player controller loads this material at startup. Reuse existing nodes
# so repeated commandlet runs never delete rooted material expressions.
existing = list(edit.get_material_expressions(material))
material.set_editor_properties(dict(material_domain=ue.MaterialDomain.MD_DEFERRED_DECAL,
                                    blend_mode=ue.BlendMode.BLEND_TRANSLUCENT))


def node(kind, x, y, **properties):
    expression = next((e for e in existing if isinstance(e, kind)
                       and tuple(edit.get_material_expression_node_position(e)) == (x, y)), None)
    if expression is None:
        expression = edit.create_material_expression(material, kind, x, y)
    if properties:
        expression.set_editor_properties(properties)
    return expression


# The outer edge lies at 5/6 of the projection half-width. The controller uses
# this same ratio to land the paths on the visible rim. Filter in decal space
# so the whole graphic recedes with the surface, including its stroke widths.
shader = r"""
float2 p = (UV - 0.5) * 132.0;
float r = length(p);
float aa = max(0.01, 0.5 * fwidth(r));
float a = degrees(atan2(p.y, p.x + 0.00001));
float outer = frac((a - Seconds * 48.0) / 120.0) * 120.0;
float inner = frac((a + Seconds * 76.0 + 18.0) / 180.0) * 180.0;
float2 phase = float2(outer, inner);
float2 arc = max(step(phase, float2(83,112)),
                 step(float2(91,126),phase) * step(phase,float2(103,147)));
float2 lead = step(phase, float2(16,30));
float2 width = lerp(float2(1.0,0.9), float2(2.6,2.1), arc) + lead * float2(0.35,1.1);
float2 offset = abs(r - float2(52.4,36.5));
float2 band = saturate((width + aa - offset)/(2.0*aa)) - saturate((aa - width - offset)/(2.0*aa));
float2 fade = 0.16 + 0.34 * arc;
float ink = max(band.x * fade.x, band.y * fade.y);
float2 edge = saturate((width + 1.55 + aa - offset)/(2.0*aa))
            - saturate((aa - width - 1.55 - offset)/(2.0*aa)) - band;
float border = max(edge.x * fade.x, edge.y * fade.y) * 0.56;
float opacity = ink + border;
// Recover contrast as the bands fall below one pixel at town overview.
// The radii, stroke widths and alpha remain in decal space.
float light = 1.0 + 4.0 * smoothstep(2.5, 8.0, aa);
// Reject the sides of walls and kerbs within the shallow projection volume.
float3 n = cross(ddx(Position), ddy(Position));
float facing = abs(n.z) * rsqrt(max(dot(n,n), 1.e-12));
float white = ink / max(opacity, 0.0001);
return float2(white * light, opacity * SURFACE_MASK);
"""
# Facades use the same counter-rotating rings. Suppress horizontal
# fragments at the foot of the wall and on nearby window sills.
surface_mask = '(1.0 - smoothstep(0.25, 0.55, facing))' if wall else 'smoothstep(0.60, 0.85, facing)'
shader = shader.replace('SURFACE_MASK', surface_mask)
inputs = {
    'UV': node(ue.MaterialExpressionTextureCoordinate, -1100, -220),
    'Seconds': node(ue.MaterialExpressionTime, -1100, -60),
    'Position': node(ue.MaterialExpressionWorldPosition, -1100, 120),
}
pins = []
for label in inputs:
    pin = ue.CustomInput()
    pin.set_editor_property('input_name', label)
    pins.append(pin)
ring = node(ue.MaterialExpressionCustom, -830, -100, code=shader, inputs=pins,
            output_type=ue.CustomMaterialOutputType.CMOT_FLOAT2)
for label, source in inputs.items():
    assert edit.connect_material_expressions(source, '', ring, label)
white = node(ue.MaterialExpressionComponentMask, -530, -180, r=True, g=False)
opacity = node(ue.MaterialExpressionComponentMask, -530, 170, r=False, g=True)
emissive = node(ue.MaterialExpressionMultiply, -280, -50, const_b=0.78)
for mask in (white, opacity):
    assert edit.connect_material_expressions(ring, '', mask, '')
assert edit.connect_material_expressions(white, '', emissive, 'A')
assert edit.connect_material_property(white, '', ue.MaterialProperty.MP_BASE_COLOR)
assert edit.connect_material_property(emissive, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
assert edit.connect_material_property(opacity, '', ue.MaterialProperty.MP_OPACITY)
edit.recompile_material(material)
assert assets.save_loaded_asset(material, only_if_is_dirty=False)
ue.log(f'Order decal {name} saved')
