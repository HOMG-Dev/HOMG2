"""Create the original, mono, finite rifle transients used by Snowford, then import in UE.

Run once with normal Python (NumPy/SciPy), then with Unreal's PythonScript commandlet.
No external samples or runtime Python are required.
"""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Combat"))
from combat_audio import generate_rifles, make_submix

RATE = 48000
RPM = 800
INTERVAL = RATE * 60 // RPM
assert INTERVAL * RPM == RATE * 60
NAMES = [f"SW_Rifle{RPM}_{count}_{variant}" for count in (3, 4, 5) for variant in range(3)]
WAVS = Path(__file__).resolve().parents[2] / "Saved" / "Snowford" / "Rifle"


def generate():
    generate_rifles()


def import_waves(ue):
    submix = make_submix(ue)
    tasks = []
    for name in NAMES:
        task = ue.AssetImportTask()
        task.filename = str(WAVS / (name + ".wav"))
        task.destination_path = "/Game/Maps/Snowford/Audio"
        task.automated = task.replace_existing = task.save = True
        tasks.append(task)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for task in tasks:
        sound = ue.load_asset(task.imported_object_paths[0])
        assert isinstance(sound, ue.SoundWave)
        sound.set_editor_properties(dict(looping=False, sound_submix_object=submix, enable_base_submix=True))
        sound.set_editor_property("loading_behavior", ue.SoundWaveLoadingBehavior.FORCE_INLINE)
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        ue.EditorAssetLibrary.save_loaded_asset(sound, only_if_is_dirty=False)
        ue.log("Snowford rifle one-shot " + sound.get_path_name())


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        generate()
    else:
        import_waves(unreal)
