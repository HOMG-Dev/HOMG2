"""Build the light function for flashes against solid surfaces. Distances are in cm."""
import unreal as ue

root = '/Game/Combat/Support'
name = 'M_ImpactFlash'
path = root + '/' + name
assets = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
mat = (ue.load_asset(path) if assets.does_asset_exist(path) else
       ue.AssetToolsHelpers.get_asset_tools().create_asset(name, root, ue.Material, ue.MaterialFactoryNew()))
mat.set_editor_properties(dict(material_domain=ue.MaterialDomain.MD_LIGHT_FUNCTION,
                               shading_model=ue.MaterialShadingModel.MSM_UNLIT))
edit.delete_all_material_expressions(mat)


def node(kind, x, y, **settings):
    result = edit.create_material_expression(mat, kind, x, y)
    if settings:
        result.set_editor_properties(settings)
    return result


position = node(ue.MaterialExpressionWorldPosition, -1100, -180)
contact = node(ue.MaterialExpressionVectorParameter, -1100, 40,
               parameter_name='ContactPoint', default_value=ue.LinearColor(0, 0, 0, 1))
normal = node(ue.MaterialExpressionVectorParameter, -810, 240,
              parameter_name='ContactNormal', default_value=ue.LinearColor(0, 0, 1, 1))
relative = node(ue.MaterialExpressionSubtract, -790, -130)
distance = node(ue.MaterialExpressionDotProduct, -540, -70)
# The physical impact is the projectile centre, up to 5.8 cm from the facade.
# Keep the front face lit and fade out inside the wall.
mask = node(ue.MaterialExpressionSmoothStep, -280, -70, const_min=-15., const_max=-6.)
for source, target, pin in ((position, relative, 'A'), (contact, relative, 'B'),
                            (relative, distance, 'A'), (normal, distance, 'B'),
                            (distance, mask, 'Value')):
    assert edit.connect_material_expressions(source, '', target, pin), pin
assert edit.connect_material_property(mask, '', ue.MaterialProperty.MP_EMISSIVE_COLOR)
edit.recompile_material(mat)
assert assets.save_loaded_asset(mat, only_if_is_dirty=False)
ue.log('Saved impact flash mask ' + mat.get_path_name())
