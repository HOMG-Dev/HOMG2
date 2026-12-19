"""Fetch CC0 source scans for the offline Snowford surface bake. The game never downloads assets."""
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor
import hashlib, time, json
import requests

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'Saved' / 'Snowford'
CACHE = OUT / "scans"
UA = {"User-Agent":"HOMG2 Snowford/1.0 (local environment authoring)"}
NAMES = """snow_02 snow_03 snow_04 snow_05 snow_field_aerial asphalt_snow asphalt_02 gravel_road
farm_soil withered_grass cracked_concrete_wall concrete_wall_004 dirty_concrete
blue_plaster_weathered rough_plaster_brick_02 painted_plaster_wall worn_cracked_plaster
rusty_corrugated_iron corrugated_iron_02 corrugated_iron_03 red_brick_03 old_linoleum_flooring_01
old_wood_floor red_bricks_04 stone_wall_03 pine_bark birch_bark brown_planks_09
weathered_peeling_timber wood_peeling_paint_weathered gravel_floor_03 grey_plaster_03
cobblestone_pavement weathered_planks rusted_shutter rusty_metal_sheet tree_bark_03
worn_plaster_wall stone_wall_05 old_stone_wall_02 snow_01 white_plaster_rough_01
dirty_tiles old_planks_02 wood_floor_worn rough_plaster_brick_04""".split()

def get(url):
    for i in range(4):
        try:
            r = requests.get(url, headers=UA, timeout=30)
            r.raise_for_status()
            return r.content
        except requests.RequestException:
            if i == 3: raise
            time.sleep(1+i*2)

def download(k):
    f = CACHE/(k+'.json')
    if not f.exists(): f.write_bytes(get('https://api.polyhaven.com/files/'+k))
    d = json.loads(f.read_bytes())
    size = "2k" if k in ("snow_field_aerial","snow_04","snow_02","asphalt_02","asphalt_snow","rusty_corrugated_iron","old_wood_floor","blue_plaster_weathered","rough_plaster_brick_02","farm_soil") else "1k"
    for ch in ("Diffuse","nor_dx"):
        if ch not in d: continue
        data=d[ch][size]["jpg"]
        dest=CACHE/(k+"_"+ch+".jpg")
        if dest.exists() and hashlib.md5(dest.read_bytes()).hexdigest() == data["md5"]: continue
        raw=get(data["url"])
        if hashlib.md5(raw).hexdigest() != data["md5"]: raise RuntimeError(k)
        dest.write_bytes(raw)
    print(k,flush=True)

if __name__=='__main__':
    CACHE.mkdir(parents=True,exist_ok=True)
    db = OUT / 'textures.json'
    if not db.exists(): db.write_bytes(get('https://api.polyhaven.com/assets?t=textures'))
    info=json.loads(db.read_bytes())
    with ThreadPoolExecutor(5) as pool:
        jobs = {k:pool.submit(download,k) for k in NAMES if k in info}
        for k,j in jobs.items():
            try: j.result()
            except Exception as e: print(k,e)
