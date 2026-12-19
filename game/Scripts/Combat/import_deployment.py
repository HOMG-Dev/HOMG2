"""Import the pre-rendered UI atlas. Run in the UE Python commandlet."""
from pathlib import Path
import unreal as ue

source=Path(__file__).resolve().parents[2]/'Saved/Support/Deployment/T_Deployment.png'
task=ue.AssetImportTask()
task.filename=str(source)
task.destination_path='/Game/Combat/UI'
task.automated=task.save=task.replace_existing=True
ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
assert task.imported_object_paths,source
atlas=ue.load_asset(task.imported_object_paths[0])
assert isinstance(atlas,ue.Texture2D)
atlas.set_editor_properties(dict(srgb=True,never_stream=True,
    compression_settings=ue.TextureCompressionSettings.TC_EDITOR_ICON,
    lod_group=ue.TextureGroup.TEXTUREGROUP_UI,
    mip_gen_settings=ue.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE))
assert ue.EditorAssetLibrary.save_loaded_asset(atlas,only_if_is_dirty=False)
ue.log("Deployment atlas imported")
