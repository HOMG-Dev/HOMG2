"""Author and import the game's original battle reports.

Normal Python generates deterministic 48 kHz mono PCM with NumPy/SciPy.
UE Python imports those same WAVs and creates the shared battle safety limiter.
The rifle interval is encoded in PCM, so playback never changes firing cadence.
"""
from pathlib import Path
import math
import wave

ROOT = Path(__file__).resolve().parents[2]
SUPPORT = ROOT / "Saved/Support/Source"
RIFLE = ROOT / "Saved/Snowford/Rifle"
RATE = 48000
INTERVAL = 3600  # 800 rounds/minute
RIFLE_NAMES = [f"SW_Rifle800_{n}_{v}" for n in (3, 4, 5) for v in range(3)]
SUPPORT_NAMES = (
    [f"SW_LMG800_{n}" for n in range(6, 10)]
    + ["SW_Blast", "SW_Blast_1", "SW_Blast_2"]
    + [f"SW_Frag_{n}" for n in range(3)]
    + ["SW_Launch"]
)


def _noise(rng, t, low, high, decay, attack=0.0001):
    import numpy as np
    from scipy.signal import butter, sosfilt
    signal = sosfilt(butter(2, [low, high], btype="band", fs=RATE, output="sos"),
                     rng.standard_normal(len(t)))
    signal /= max(1e-8, signal.std())
    return signal * np.exp(-t / decay) * (1 - np.exp(-t / attack))


def _field_tail(direct, rng, seconds, decay, level):
    """Irregular wall/ground returns and a quiet, diffuse exterior decay."""
    import numpy as np
    from scipy.signal import butter, sosfilt, fftconvolve
    n = round(seconds * RATE)
    ir = np.zeros(n)
    ir[0] = 1
    for delay, gain in ((.031, .14), (.057, .092), (.102, .058), (.171, .032)):
        k = round((delay + rng.uniform(-.007, .007)) * RATE)
        # Spread each reflection over a few samples rather than copy a hard spike.
        ir[k:k + 31] += gain * np.hanning(31) / 15
    t = np.arange(n) / RATE
    diffuse = sosfilt(butter(2, [110, 4200], btype="band", fs=RATE, output="sos"),
                      rng.standard_normal(n))
    # Wet energy is intentionally quiet. This is the street's short return,
    # not a long indoor reverb pasted over each shot.
    diffuse *= level / max(1e-8, diffuse.std()) / math.sqrt(RATE)
    ir += diffuse * np.exp(-t / decay) * np.clip((t - .026) / .085, 0, 1)
    return fftconvolve(direct, ir)[:n]


def _envelope_compress(x, ratio):
    """Reduce the transient's level with a smooth gain envelope, not waveshaping."""
    import numpy as np
    from scipy.ndimage import maximum_filter1d, gaussian_filter1d
    envelope = maximum_filter1d(np.abs(x), size=481)
    gain = np.minimum(1.0, (.20 / np.maximum(envelope, .20)) ** (1 - 1 / ratio))
    return x * gaussian_filter1d(gain, 48)


def _clean(x, ceiling):
    """Remove subsonic energy and leave real headroom. Never clip or tanh."""
    import numpy as np
    from scipy.signal import butter, sosfilt
    x = sosfilt(butter(2, 36, btype="highpass", fs=RATE, output="sos"), x)
    x[:48] *= np.linspace(0, 1, 48)
    x[-2400:] *= np.linspace(1, 0, min(2400, len(x)))
    x *= ceiling / max(1e-8, np.abs(x).max())
    return x


def _write(folder, name, x, ceiling):
    import numpy as np
    folder.mkdir(parents=True, exist_ok=True)
    x = _clean(x, ceiling)
    assert np.isfinite(x).all() and np.max(np.abs(x)) < .9
    with wave.open(str(folder / (name + ".wav")), "wb") as wav:
        wav.setparams((1, 2, RATE, 0, "NONE", "NONE"))
        wav.writeframes(np.rint(x * 32767).astype("<i2").tobytes())


def gun_round(rng, heavy=False):
    import numpy as np
    t = np.arange(round(RATE * .92)) / RATE
    # One pressure transient, a short broadband crack, and low-mid body.
    pulse = (1 - t / .0024) * np.exp(-t / .0024)
    x = 1.7 * pulse
    x += _noise(rng, t, 2100, 16400, .0021) * .28
    x += _noise(rng, t, 430, 4800, .009) * .36
    x += _noise(rng, t, 70, 640, .034 if heavy else .024) * (.49 if heavy else .34)
    # Small mechanism impulse, without adding another shot-like transient.
    click = _noise(rng, t, 1350, 7100, .0027) * .065
    k = round(RATE * .012)
    x[k:] += click[:-k]
    return _envelope_compress(_field_tail(x, rng, .92, .19 if heavy else .16, .32), 2.2)


def generate_rifles():
    import numpy as np
    for k, name in enumerate(RIFLE_NAMES):
        rng = np.random.default_rng(82361 + k)
        count = 3 + k // 3
        shots = [gun_round(rng) for _ in range(count)]
        mix = np.zeros(len(shots[0]) + INTERVAL * (count - 1))
        for i, shot in enumerate(shots):
            mix[i * INTERVAL:i * INTERVAL + len(shot)] += shot * rng.uniform(.94, 1.0)
        _write(RIFLE, name, mix, .78)


def blast(rng, large):
    import numpy as np
    seconds = 3.55 if large else 2.75
    t = np.arange(round(RATE * seconds)) / RATE
    # A short shock front feeds the body. Avoid the sustained, saturated white
    # noise which sounds like microphone overload after distance filtering.
    tau = .0085 if large else .0048
    x = 2.0 * (1 - t / tau) * np.exp(-t / tau)
    x += _noise(rng, t, 1500, 12800, .004 if large else .003) * .29
    x += _noise(rng, t, 350, 3300, .027 if large else .018) * .43
    x += _noise(rng, t, 48, 195, .17 if large else .095, .006) * .83
    x += _noise(rng, t, 125, 780, .18 if large else .105, .009) * .41
    x += _noise(rng, t, 60, 350, .48 if large else .28, .055) * .16
    # Low level fragments/ground scatter, with irregular spacing and no hiss bed.
    for _ in range(14 if large else 9):
        start = rng.uniform(.09, .77 if large else .53)
        k = round(start * RATE)
        hit = _noise(rng, t, 420, 4700, rng.uniform(.003, .012), .0003)
        x[k:] += hit[:-k] * rng.uniform(.008, .027)
    return _envelope_compress(_field_tail(x, rng, seconds, .48 if large else .30, .38), 3.0)


def generate_support():
    import numpy as np
    for count in range(6, 10):
        rng = np.random.default_rng(9107 + count)
        shots = [gun_round(rng, True) for _ in range(count)]
        mix = np.zeros(len(shots[0]) + INTERVAL * (count - 1))
        for i, shot in enumerate(shots):
            mix[i * INTERVAL:i * INTERVAL + len(shot)] += shot * rng.uniform(.94, 1.0)
        _write(SUPPORT, f"SW_LMG800_{count}", mix, .78)
    for large in (False, True):
        for i in range(3):
            rng = np.random.default_rng(48310 + i + (30 if large else 0))
            name = ("SW_Blast" + (f"_{i}" if i else "")) if large else f"SW_Frag_{i}"
            _write(SUPPORT, name, blast(rng, large), .74)
    generate_launch()


def generate_launch():
    import numpy as np
    from scipy.signal import butter, sosfilt
    rng = np.random.default_rng(17393)
    t = np.arange(round(RATE * 1.45)) / RATE
    # Short pressure front, broad crack and falling tube resonance.
    pulse = t / .0023
    front = 1.65 * pulse * (2 - pulse) * np.exp(-pulse)
    front += .45 * _noise(rng, t, 380, 7900, .009)
    front += .54 * _noise(rng, t, 85, 820, .037)
    front += .38 * np.sin(2*np.pi*(82*t + 1.35*(1-np.exp(-t/.016)))) * np.exp(-t/.043)
    # Turbulent exhaust opens behind the crack, then loses its high end first.
    u = np.maximum(t - .012, 0)
    flutter = np.interp(t, t[::720], rng.uniform(.68, 1.25, len(t[::720])))
    jet = .18 * _noise(rng, u, 130, 1350, .19, .011)
    jet += .13 * _noise(rng, u, 1100, 5600, .091, .005)
    jet += .081 * _noise(rng, u, 65, 460, .31, .052)
    jet += .065 * _noise(rng, t, 380, 2100, .55) * np.exp(-((t-.19)/.092)**2)
    report = _field_tail(front + flutter*jet, rng, 1.45, .32, .34)
    # Distant, darker returns decay independently of the exhaust.
    returns = sosfilt(butter(2, 1050, fs=RATE, output='sos'), report)
    for delay, level in ((.139, .101), (.247, .066), (.381, .035)):
        k = round(delay * RATE)
        report[k:] += level * returns[:-k]
    _write(SUPPORT, "SW_Launch", report, .66)


def make_submix(ue):
    root = "/Game/Combat/Support"
    library = ue.EditorAssetLibrary
    tools = ue.AssetToolsHelpers.get_asset_tools()
    effect_path = root + "/SP_CombatSafety"
    effect = ue.load_asset(effect_path) if library.does_asset_exist(effect_path) else None
    if not effect:
        factory = ue.SoundSubmixEffectFactory()
        factory.set_editor_property("sound_effect_submix_preset_class",
                                    ue.SubmixEffectDynamicsProcessorPreset)
        effect = tools.create_asset("SP_CombatSafety", root,
                                    ue.SubmixEffectDynamicsProcessorPreset, factory)
    assert effect
    settings = ue.SubmixEffectDynamicsProcessorSettings()
    settings.set_editor_properties(dict(
        dynamics_processor_type=ue.SubmixEffectDynamicsProcessorType.LIMITER,
        peak_mode=ue.SubmixEffectDynamicsPeakMode.PEAK,
        link_mode=ue.SubmixEffectDynamicsChannelLinkMode.PEAK,
        input_gain_db=0.0, output_gain_db=0.0, threshold_db=-11.0, analog_mode=False,
        ratio=20.0, knee_bandwidth_db=0.0, look_ahead_msec=5.0,
        attack_time_msec=1.0, release_time_msec=120.0,
    ))
    # SetSettings alone updates the runtime copy, which is not serialized.
    # Persist the editor property as well so reopening PIE and cooking keep it.
    effect.set_editor_property("settings", settings)
    effect.set_settings(settings)
    assert library.save_loaded_asset(effect, only_if_is_dirty=False)
    path = root + "/SM_Combat"
    submix = ue.load_asset(path) if library.does_asset_exist(path) else None
    if not submix:
        submix = tools.create_asset("SM_Combat", root, ue.SoundSubmix, ue.SoundSubmixFactory())
    assert submix
    submix.set_editor_property("submix_effect_chain", [effect])
    assert library.save_loaded_asset(submix, only_if_is_dirty=False)
    return submix


def import_reports(ue):
    submix = make_submix(ue)
    tasks = []
    for names, src, target in (
        (RIFLE_NAMES, RIFLE, "/Game/Maps/Snowford/Audio"),
        (SUPPORT_NAMES, SUPPORT, "/Game/Combat/Support"),
    ):
        for name in names:
            task = ue.AssetImportTask()
            task.filename = str(src / (name + ".wav"))
            task.destination_path = target
            task.automated = task.replace_existing = task.save = True
            tasks.append(task)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    for task in tasks:
        assert task.imported_object_paths, task.filename
        sound = ue.load_asset(task.imported_object_paths[0])
        assert isinstance(sound, ue.SoundWave)
        sound.set_editor_properties(dict(
            looping=False, loading_behavior=ue.SoundWaveLoadingBehavior.FORCE_INLINE,
            sound_submix_object=submix, enable_base_submix=True,
        ))
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
        assert ue.EditorAssetLibrary.save_loaded_asset(sound, only_if_is_dirty=False)
        ue.log("COMBAT_AUDIO " + sound.get_path_name())


if __name__ == "__main__":
    try:
        import unreal
    except ImportError:
        generate_rifles()
        generate_support()
        print(f"Generated {len(RIFLE_NAMES) + len(SUPPORT_NAMES)} battle reports")
    else:
        import_reports(unreal)
