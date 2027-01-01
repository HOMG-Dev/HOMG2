"""Import the local takes and build the separate blast, particle and screen materials."""
import json
from pathlib import Path

import unreal as ue


project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
source = project / 'Saved/Support/BlastSheets'
root = '/Game/Combat/FX/BlastSheets'
tools = ue.AssetToolsHelpers.get_asset_tools()
lib = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
args = ue.SystemLibrary.get_command_line()


def save(obj):
    if not lib.save_loaded_asset(obj, only_if_is_dirty=False):
        raise RuntimeError('Unable to save ' + obj.get_path_name())


def texture(name):
    path = root + '/' + name
    if not lib.does_asset_exist(path) or '-ReimportBlastSheets' in args:
        task = ue.AssetImportTask()
        task.filename = str(source / (name + '.tga'))
        task.destination_path = root
        task.automated = task.replace_existing = True
        task.save = False
        tools.import_asset_tasks([task])
        if not task.imported_object_paths:
            raise RuntimeError('Failed to import ' + name)
        obj = ue.load_asset(task.imported_object_paths[0])
    else:
        obj = ue.load_asset(path)
    assert isinstance(obj, ue.Texture2D), name
    obj.set_editor_properties(dict(
        lod_group=ue.TextureGroup.TEXTUREGROUP_EFFECTS,
        compression_settings=ue.TextureCompressionSettings.TC_BC7,
        srgb=False, never_stream=True, virtual_texture_streaming=False,
        mip_gen_settings=ue.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE))
    save(obj)
    return obj


def import_take(info):
    tex = {k: texture(v) for k, v in info['textures'].items()}
    name = 'DA_Blast_' + info['name']
    if lib.does_asset_exist(root + '/' + name):
        asset = ue.load_asset(root + '/' + name)
    else:
        factory = ue.DataAssetFactory()
        sheet_class = ue.load_class(None, '/Script/HOMG2.CombatBlastSheet')
        factory.set_editor_property('data_asset_class', sheet_class)
        asset = tools.create_asset(name, root, sheet_class, factory)
    asset.set_editor_properties(dict(
        ColorAtlas=tex['Color'], LightAtlas=tex['Light'], MotionAtlas=tex['Flow'], GroundAtlas=tex['Ground'],
        Columns=info['columns'], Rows=info['rows'], Duration=info['duration'],
        AspectRatio=info['aspect'], OriginUV=ue.Vector2D(*info['anchor']),
        FlowScale=info['flow_scale'], DepthRange=ue.Vector2D(*info['depth_range']),
        FrameTimes=info['frame_times'], SpeedCurve=info['speed'], ContentWidth=info['content_width'],
        DirectorOpacity=info['director_opacity'],
        ColumnSpan=info['column_span'], SmokeTint=ue.LinearColor(*info['smoke_tint'], 1.)))
    save(asset)
    ue.log(f'Blast sheet saved {name} frames={len(info["frame_times"])}')


def update_director_masks():
    records = {r['name']: r for r in json.loads((source / 'sheets.json').read_text(encoding='utf8'))}
    for name in ('Snap', 'Cinder'):
        record = records[name]
        asset = ue.load_asset(f'{root}/DA_Blast_{name}')
        if not asset or len(record.get('director_opacity', [])) != 24 * 24 * len(asset.get_editor_property('FrameTimes')):
            raise RuntimeError(f'Prepare and import the current takes before updating {name}')
        asset.set_editor_property('DirectorOpacity', record['director_opacity'])
        save(asset)
        ue.log(f'Director mask saved {name}')


def material(name):
    screen = name == 'M_ScreenSheet'
    puff = name == 'M_BlastPuff'
    solid = name == 'M_BlastChunk'
    ember = name == 'M_BlastEmber'
    path = root + '/' + name
    mat = (ue.load_asset(path) if lib.does_asset_exist(path) else
           tools.create_asset(name, root, ue.Material, ue.MaterialFactoryNew()))
    settings = dict(cast_ray_traced_shadows=False)
    if solid or ember or puff:
        settings.update(used_with_instanced_static_meshes=True)
    if not solid:
        settings.update(shading_model=ue.MaterialShadingModel.MSM_UNLIT,
                        blend_mode=ue.BlendMode.BLEND_ADDITIVE if ember else ue.BlendMode.BLEND_TRANSLUCENT,
                        two_sided=not ember, disable_depth_test=not (puff or ember),
                        enable_responsive_aa=True)
    mat.set_editor_properties(settings)
    # Reuse nodes by position. Commandlet imports may retain orphaned
    # expression objects after a bulk delete on an existing material.
    existing = list(edit.get_material_expressions(mat))

    def node(kind, x, y, **props):
        obj = next((e for e in existing if isinstance(e, kind) and
                    tuple(edit.get_material_expression_node_position(e)) == (x, y)), None)
        if obj is None:
            obj = edit.create_material_expression(mat, kind, x, y)
        if props:
            obj.set_editor_properties(props)
        return obj

    if solid or ember:
        tint = (3., .74, .07) if ember else (.073, .051, .033)
        rgb = node(ue.MaterialExpressionConstant3Vector, -360, 0, constant=ue.LinearColor(*tint, 1.))
        prop = ue.MaterialProperty.MP_EMISSIVE_COLOR if ember else ue.MaterialProperty.MP_BASE_COLOR
        assert edit.connect_material_property(rgb, '', prop)
        if solid:
            roughness = node(ue.MaterialExpressionConstant, -360, 200, r=.95)
            assert edit.connect_material_property(roughness, '', ue.MaterialProperty.MP_ROUGHNESS)
        edit.recompile_material(mat)
        save(mat)
        return

    inputs = {
        'OpaqueZ': node(ue.MaterialExpressionSceneDepth, -1430, -290),
        'PixelZ': node(ue.MaterialExpressionPixelDepth, -1430, -105),
    }
    if puff:
        inputs['UV'] = node(ue.MaterialExpressionTextureCoordinate, -1430, -475)
        for i, key in enumerate(['CellId', 'Coverage', 'Tone', 'Glow']):
            source_value = node(ue.MaterialExpressionPerInstanceCustomData, -1780, i*190+150,
                                data_index=i, const_default_value=0.0)
            interp = node(ue.MaterialExpressionVertexInterpolator, -1390, i*190+150)
            assert edit.connect_material_expressions(source_value, '', interp, '')
            inputs[key] = interp
        textures = [('PuffAtlas', root + '/T_Blast_Puffs')]
        vectors, scalars = [], []
    else:
        inputs.update({
            'Eye': node(ue.MaterialExpressionCameraPositionWS, -1430, -1030),
            'WPos': node(ue.MaterialExpressionWorldPosition, -1430, -845),
            'Center': node(ue.MaterialExpressionObjectPositionWS, -1430, -660),
            'Face': node(ue.MaterialExpressionTwoSidedSign, -1430, -475),
        })
        textures = [('ColorAtlas', root + '/T_Blast_Snap_Color'), ('LightAtlas', root + '/T_Blast_Snap_Light'),
                    ('MotionAtlas', root + '/T_Blast_Snap_Flow'), ('GroundAtlas', root + '/T_Blast_Snap_Ground')]
        vectors = [('Layout', (12., 7., 83.)), ('PivotUV', (.5, .91, 1.)), ('MotionDepth', (.03, 0., 0.)),
                   ('Sun', (.85, .21, .48)), ('Source', (0., 0., -3.))]
        scalars = [('Age', .3), ('Seed', 1.), ('FramePos', 17.), ('Span', 12.)]
        if screen:
            vectors.append(('Drift', (.6, -.1, 0.)))
            textures.append(('Eddies', '/Engine/EngineResources/DefaultVolumeTexture'))
            scalars.extend([('ScreenMode', 1.), ('SizeFactor', 1.), ('Strength', 1.)])
        else:
            vectors.append(('Contact', (0., 0., 1.)))
            scalars.extend([('Progress', 0.), ('Tail', .8), ('Wall', 0.), ('FlashReach', 4.62), ('DomeReach', 0.)])
    for i, (key, asset) in enumerate(textures):
        inputs[key] = node(ue.MaterialExpressionTextureObjectParameter, -1860, -1230+i*270,
                           parameter_name=key, texture=ue.load_asset(asset),
                           sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    for i, (key, rgb) in enumerate(vectors):
        inputs[key] = node(ue.MaterialExpressionVectorParameter, -1750, 190+i*185,
                           parameter_name=key, default_value=ue.LinearColor(*rgb, 1.))
    for i, (key, value) in enumerate(scalars):
        inputs[key] = node(ue.MaterialExpressionScalarParameter, -1410, 160+i*170,
                           parameter_name=key, default_value=value)
    pins = []
    for key in inputs:
        pin = ue.CustomInput()
        pin.set_editor_property('input_name', key)
        pins.append(pin)
    code = (project / 'Shaders/Combat' / (name[2:] + '.ush')).read_text(encoding='utf8')
    effect = node(ue.MaterialExpressionCustom, -720, -210, code=code, inputs=pins,
                  output_type=ue.CustomMaterialOutputType.CMOT_FLOAT4)
    for key, value in inputs.items():
        assert edit.connect_material_expressions(value, '', effect, key), key
    for i, prop in enumerate((ue.MaterialProperty.MP_EMISSIVE_COLOR, ue.MaterialProperty.MP_OPACITY)):
        mask = node(ue.MaterialExpressionComponentMask, -305, i*245, r=not i, g=not i, b=not i, a=bool(i))
        assert edit.connect_material_expressions(effect, '', mask, '')
        assert edit.connect_material_property(mask, '', prop)
    edit.recompile_material(mat)
    save(mat)
    ue.log('Blast sheet material saved ' + mat.get_path_name())


if '-BlastDirectorOnly' in args:
    update_director_masks()
else:
    if '-BlastMaterialOnly' not in args:
        texture('T_Blast_Puffs')
        for record in json.loads((source / 'sheets.json').read_text(encoding='utf8')):
            import_take(record)
    if '-BlastTexturesOnly' not in args:
        for asset_name in ['M_BlastSheet', 'M_ScreenSheet', 'M_BlastPuff', 'M_BlastChunk', 'M_BlastEmber']:
            material(asset_name)
