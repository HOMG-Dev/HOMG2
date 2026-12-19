"""Run with Python from any working directory. See README for UE import and quick previews."""
import argparse, json
from geo import *
import surfaces
from valley import Site,terrain,ground_atlas,roads

def views(l,s):
    l.view(1,'Civic green',(1,0,3.2),126,-58,39,42)
    l.view(2,'County bridge',(*s.bridge,-.4),139,20,33,44)
    l.view(3,'Farmstead',(-56,18,2.7),56,63,42,38)
    l.view(4,'Reading room',(4,-18,1.5),42,-61,48,42,1)
    l.view(5,'Upper landing',(4,-18,4.7),39,-115,48,43,2)
    l.view(6,'Main street',(-13,0,2.4),58,-24,19,46)
    l.view(7,'Meadows',(316,149,10.8),126,-68,31,45)
    l.view(8,'Treeline',(-381,271,0),123,-106,29,46)
    l.view(9,'Village',(-2,7,1.5),560,-61,47,50)
    l.view(0,'Watershed',(0,0,0),3300,-90,90,59,0,2020)

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--cache',action='store_true')
    parser.add_argument('--land-only',action='store_true')
    args=parser.parse_args()
    l=Level()
    cache=OUT/'surf.json'
    if args.cache and cache.exists():
        base=json.loads(cache.read_bytes())
        l.data['textures']=base['textures']
        l.data['materials']=base['materials']
        l.mats={d['key']:d for d in l.data['materials']}
        l.textures={d['key'] for d in l.data['textures']}
    else:
        surfaces.create(l)
        cache.write_text(json.dumps(l.data))
    s=Site()
    views(l,s)
    terrain(l,s)
    roads(l,s)
    if not args.land_only:
        import village
        village.build(l,s)
    ground_atlas(l,s)
    ground_atlas(l,s,True)
    l.finish()
    winter_manifest(l.data)

def winter_manifest(data):
    keys={'Windblown','AtlasVillage','AtlasFields','Crunch','Ruts','RoofDrift',
          'Oxide','Slate','Frost','Pavement','Lane','Track'}
    surfaces=[t for t in data['textures'] if t['key'].removesuffix('N') in keys]
    (OUT/'winter.json').write_text(json.dumps(dict(light=DEFAULT_LIGHT,textures=surfaces)))
if __name__=='__main__':main()
