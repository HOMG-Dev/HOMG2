"""Create the original, mono, finite rifle transients used by Snowford, then import in UE.

Run once with normal Python (NumPy/SciPy), then with Unreal's PythonScript commandlet.
No external samples or runtime Python are required.
"""
from pathlib import Path

RATE = 48000
RPM = 800
INTERVAL = RATE * 60 // RPM
assert INTERVAL * RPM == RATE * 60
NAMES = [f"SW_Rifle{RPM}_{count}_{variant}" for count in (3, 4, 5) for variant in range(3)]
WAVS = Path(__file__).resolve().parents[2] / "Saved" / "Snowford" / "Rifle"


def generate():
    import wave
    import numpy as np
    from scipy.signal import butter, sosfilt

    WAVS.mkdir(parents=True, exist_ok=True)
    t = np.arange(round(RATE * 0.635)) / RATE
    rounds = []
    for variant in range(9):
        rng = np.random.default_rng(2076 + variant)

        def band(lo, hi, duration):
            filt = butter(2, [lo, hi], btype="band", fs=RATE, output="sos")
            x = sosfilt(filt, rng.standard_normal(t.size))
            return x / x.std() * np.exp(-t / duration)

        # One sharp attack, a short low pressure pulse and diffuse outdoor reflections.
        # Keep the tail quiet well before the following round. No delayed duplicate attack.
        f = rng.uniform(96, 115)
        body = np.sin(2 * np.pi * (f * t + 1.68 * (1 - np.exp(-101 * t)))) * np.exp(-t / .038)
        wavelet = (body * .76 + band(79, 540, .042) * .61 + band(340, 1560, .023) * .54
                   + band(1880, 11500, .0085) * .69 + band(4900, 16700, .0029) * .62)
        tail = band(125, 1280, .112) * .157 + band(720, 3900, .087) * .067
        x = wavelet + tail * np.minimum(1, t * 40)
        for echo, gain in ((.029, .12), (.053, .072), (.081, .042), (.155, .017)):
            n = round((echo + rng.uniform(-.004, .004)) * RATE)
            x[n:] += gain * wavelet[:-n]
        x = np.tanh(x * .97) * np.minimum(1, t * 8000) * np.minimum(1, (t[-1] - t) * 40)
        rounds.append(x)

    # One finite voice per trigger pull. The shots are spaced inside the PCM
    # so the mixer buffer size and frame rate cannot quantize 75 ms bursts.
    for k, name in enumerate(NAMES):
        count = 3 + k // 3
        mix = np.zeros(t.size + (count - 1) * INTERVAL)
        for i in range(count):
            start = i * INTERVAL
            mix[start:start + t.size] += rounds[(k * 4 + i * 2) % len(rounds)]
        mix *= .96 / np.max(np.abs(mix))
        with wave.open(str(WAVS / (name + ".wav")), "wb") as output:
            output.setparams((1, 2, RATE, 0, "NONE", "NONE"))
            output.writeframes((mix * 32767).astype("<i2").tobytes())


def import_waves(ue):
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
        sound.set_editor_property("looping", False)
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
