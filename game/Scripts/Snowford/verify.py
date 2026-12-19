"""Geometry and placement checks on the exact export used by UE. Run after build.py."""
import json
from collections import Counter
import numpy as np
from geo import OUT,ROOT
from valley import Site
from shapely import Point,LineString
import math
from buildings import OPTIONS,F

def main():
    s=Site()
    doc=json.loads((OUT/'level.json').read_bytes())
    meshes={m['key']:m for m in doc['meshes']}
    assert len(meshes)==len(doc["meshes"])
    def positions(k):
        nv=meshes[k]['nv']
        return np.fromfile(OUT/(k+'.mesh'),np.float32,nv*11).reshape(-1,11)[:,:3].astype(float)
    assert len([m for m in meshes if m.startswith('Valley_')])==64
    assert len({c["id"] for c in doc["views"]})==10
    pts=[]
    counts=Counter()
    for a in doc["actors"]:
        key=a["mesh"]
        counts[key]+=len(a["transforms"])
        if meshes[key]['group']=='Land':
            p=positions(key)+a["transforms"][0][:3]
            pts.append(p)
    pts=np.vstack(pts)
    assert (pts[:,:2].min(0)==-1000).all() and (pts[:,:2].max(0)==1000).all()
    assert LineString(s.river).intersection(LineString(s.county)).geom_type=='Point'
    road_samples=0
    for key in meshes:
        if not (key in ('County',) or key.startswith(('Track_','Lane_','Access'))):continue
        v=positions(key).reshape(-1,11,3)[:,3:8,:]
        p=[v,(v[1:]+v[:-1])/2,(v[:,1:]+v[:,:-1])/2,(v[1:,1:]+v[:-1,:-1])/2]
        p=np.concatenate([t.reshape(-1,3) for t in p])
        p=p[(np.abs(p[:,:2])<999.99).all(axis=1)]
        h=p[:,2]-s.z(*p[:,:2].T)
        if h.min()<0:print('Subsurface',key,h.min(),(h<=0).sum(),p[np.argmin(h)])
        assert h.min()>0,key
        road_samples+=len(p)
    assert counts["CountyDeck"]==1 and counts["RimeCreek"]==1
    assert meshes["CountyDeck"]["collision"] and meshes["County"]["collision"]
    # Compare floor and door paths against all static triangles in local space.
    def segments(key,test):
        p=positions(key)
        info=meshes[key]
        f=np.fromfile(OUT/(key+'.mesh'),'<u4',offset=int(info['nv'])*44).reshape(-1,4)
        a,b,c=p[f[:,:3]].transpose(1,0,2);ab,ac=b-a,c-a
        for origin,end in test:
            d=np.array(end)-np.array(origin)
            h=np.cross(d,ac);det=np.einsum('ij,ij->i',ab,h)
            valid=abs(det)>1e-8
            inv=np.zeros_like(det);inv[valid]=1./det[valid]
            t=np.array(origin)-a
            u=np.einsum('ij,ij->i',t,h)*inv
            q=np.cross(t,ab)
            v=q@d*inv
            time=np.einsum('ij,ij->i',ac,q)*inv
            hit=valid&(time>1e-6)&(time<.99999)&(u>=0)&(v>=0)&(u+v<=1)
            if hit.any():
                print('Blocked segment',key,origin,end,(np.array(origin)+d*time[hit][0]).round(3))
            assert not hit.any(),key
    stair_count=0
    for idx,option in enumerate([*OPTIONS,(33.4,13.65,3)]):
        is_hall=idx==len(OPTIONS)
        width,depth,floors=option[:3]
        key='CountyHall' if is_hall else f'House_{idx:02}'
        h=3.35 if is_hall else 3.04
        entry=[((x,depth/2+3.4,z+F),(x,depth/2-.62,z+F)) for x in (-.29,0,.29) for z in (.22,.92,1.81)]
        segments(key+'_L1',entry)
        for floor in range(1,floors):
            front=-1.36 if is_hall else -.025
            p=[]
            for i in range(18):
                side=-1 if i<9 else 1
                top=F+(floor-1)*h+(i+1)*h/18
                y=front-.299*(i+.5 if i<9 else (17.5-i))
                for off in (-.27,0,.27):
                    x=.685*side+off
                    p.append(((x,y,top+.021),(x,y,top+1.86)))
            for fl in (floor,floor+1):segments(key+'_L'+str(fl),p)
            stair_count+=counts[key+'_L1']
        assert meshes[key+'_L1']['collision'] and counts[key+'_L1']==counts[key+'_Roof']
    summary=dict(road_probes=road_samples,fields=len(s.fields),trees=sum(n for k,n in counts.items() if k.startswith(('Birch','Spruce'))),
        homes=sum(n for k,n in counts.items() if k.startswith('House_') and k.endswith('_L1')),
        sheds=sum(n for k,n in counts.items() if k.startswith('Shed') and not k.endswith('Roof')),
        stairs=stair_count,placements=sum(counts.values()),actors=len(doc["actors"]),meshes=len(meshes),surfaces=len(doc['textures']),
        materials=len(doc['materials']),county_metres=round(LineString(s.county).length),river_metres=round(LineString(s.river).length))
    print('PASS',summary)
    (OUT/'checks.json').write_text(json.dumps(summary,indent=2))
if __name__=='__main__':main()
