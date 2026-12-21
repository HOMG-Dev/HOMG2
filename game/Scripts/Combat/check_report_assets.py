from pathlib import Path
import json
import unreal as ue

root = "/Game/Combat/Support"
report = {}
for path in [root+"/SP_CombatSafety",root+"/SM_Combat",
             root+"/SW_Blast",root+"/SW_Frag_0",
             "/Game/Maps/Snowford/Audio/SW_Rifle800_4_1"]:
    obj = ue.load_asset(path)
    row = {"class": obj.get_class().get_name()}
    if isinstance(obj, ue.SubmixEffectDynamicsProcessorPreset):
        settings = obj.get_editor_property("settings")
        row["settings"] = str(settings)
        assert settings.get_editor_property("dynamics_processor_type") == ue.SubmixEffectDynamicsProcessorType.LIMITER
        assert abs(settings.get_editor_property("threshold_db") + 11.) < .001
        assert not settings.get_editor_property("analog_mode")
    elif isinstance(obj, ue.SoundSubmix):
        row["chain"] = [x.get_path_name() for x in obj.get_editor_property("submix_effect_chain")]
        row["parent"] = str(obj.get_editor_property("parent_submix"))
    elif isinstance(obj, ue.SoundWave):
        row["base"] = str(obj.get_editor_property("enable_base_submix"))
        row["route"] = str(obj.get_editor_property("sound_submix_object"))
        assert obj.get_editor_property("sound_submix_object").get_name() == "SM_Combat"
    report[path] = row
ue.log("AUDIO_ASSET_REPORT "+json.dumps(report))
