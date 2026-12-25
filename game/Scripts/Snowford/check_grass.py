"""Verify the packed grass meshes, transformation data and field alignment before UE import."""
import json
import numpy as np
from collections import Counter
from geo import OUT
from valley import Site
from grass import VARIANTS, MATERIAL

def examine(item):
    a=np.fromfile(OUT/(item["key"]+'.mesh'),'<f4',count=item['nv']*11).reshape(-1,11)
    t=np.fromfile(OUT/(item["key"]+'.mesh'),'<u4',offset=item['nv']*44).reshape(-1,4)[:,:3]
    assert len(t)==item['nt'] and np.max(t)<len(a)
    assert np.isfinite(a[:,:10]).all()
    assert np.all(np.abs(np.linalg.norm(a[:,3:6],axis=1)-1.)<.001)
    assert not np.any(a[a[:,2]<-.02,8]>.01),item['key']
    # All ring sweeps have both caps. Every directed edge has one reverse edge.
    edges=np.vstack([t[:,[0,1]],t[:,[1,2]],t[:,[2,0]]]).astype(np.int64)
    x,y=edges.T
    assert np.array_equal(np.sort(x*len(a)+y),np.sort(y*len(a)+x)),item['key']
    assert len(np.unique(x*len(a)+y))==len(x)
    area=np.linalg.norm(np.cross(a[t[:,1],:3]-a[t[:,0],:3],a[t[:,2],:3]-a[t[:,0],:3]),axis=1)
    assert area.min()>1.e-13,(item['key'],area.min())
    return a,t

def verify():
    level=json.loads((OUT/'level.json').read_text())
    s=Site()
    plants={m['key']:m for m in level["meshes"] if m["group"]=='HarvestGrass'}
    assert len(plants)==sum(VARIANTS.values())
    assert all('DryStems' not in item['materials'] for item in level['meshes'])
    fiber=next(d for d in level['materials'] if d['key']==MATERIAL)
    assert fiber['wind'] and not fiber['mask'] and not fiber['two']
    instances=Counter()
    samples=Counter()
    floating=Counter()
    worst=Counter()
    tris=0
    for name,p in plants.items():
        assert p['materials']==[MATERIAL] and not p['shadow'] and not p['collision']
        assert len(p['lods'])==3
        high,t=examine(p)
        tris+=p['nt']
        counts=[p["nt"]]
        for d in p['lods']:
            examine(d)
            counts.append(d["nt"])
        assert np.all(np.diff(counts)<0),name
        kind=name.split('_')[0]
        data=np.vstack([np.asarray(o['transforms']) for o in level['actors'] if o['mesh']==name and o['folder']!='08 Undergrowth/Planters'])
        instances[kind]+=len(data)
        x,y,z,yaw,sx,sy,sz,pitch,roll=data.T
        ca,sa=np.cos(np.radians(yaw)),np.sin(np.radians(yaw))
        cp,sp=np.cos(np.radians(pitch)),np.sin(np.radians(pitch))
        cr,sr=np.cos(np.radians(roll)),np.sin(np.radians(roll))
        # Sample extrema of the buried root envelope after pitch, yaw, scale and roll.
        if kind=='Barley':
            points=[(a,b,-.174) for a in (-2.,-1.,0.,1.,2.) for b in (-.67,.0,.67)]
        else:
            points=[(a,b,-.084) for a in (-.27,0,.27) for b in (-.27,.0,.27)]
        for u,v,h in points:
            fx=u*sx*cp+v*sy*sr*sp-h*sz*cr*sp
            fy=v*sy*cr+h*sz*sr
            fz=u*sx*sp-v*sy*cp*sr+h*sz*cr*cp
            gap=z+fz-s.z(x+fx*ca-fy*sa,y+fx*sa+fy*ca)
            samples[kind]+=len(gap)
            floating[kind]+=int(np.count_nonzero(gap>.005))
            worst[kind]=max(worst[kind],float(gap.max()))
    result=dict(opaque_meshes=len(plants),closed_lods=len(plants)*4,lod0_triangles=tris,ground_instances=instances,
                root_probes=samples,raised_roots=floating,max_gap_metres=worst)
    print(json.dumps(result,indent=2))
    (OUT/'FieldPass').mkdir(exist_ok=True)
    (OUT/'FieldPass'/'geometry.json').write_text(json.dumps(result,indent=2))
    assert not any(floating.values()),'Root envelope intersects open air'
    return result

if __name__=='__main__':verify()
