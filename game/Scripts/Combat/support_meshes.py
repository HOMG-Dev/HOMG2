"""Generate original loadout props in a disposable background Blender scene."""
from pathlib import Path
from math import pi, sin, cos, radians
import bpy
import sys
from mathutils import Vector

out = Path(__file__).resolve().parents[2] / 'Saved/Support/Source'
out.mkdir(exist_ok=True, parents=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'
scene.unit_settings.scale_length = .01
parts = []
mats = {k:bpy.data.materials.new(k) for k in ('Steel','Carbon','Olive','Weave','Brass','Paint','Enamel','Marker','Gauze','Seam')}

def finish(mat, bevel=0):
    part = bpy.context.object
    part.data.materials.append(mats[mat])
    if bevel:
        b = part.modifiers.new("edge", "BEVEL")
        b.width = bevel
        b.segments = 2
        b.harden_normals = True
        bpy.ops.object.modifier_apply(modifier=b.name)
        wn = part.modifiers.new("plane", "WEIGHTED_NORMAL")
        wn.keep_sharp = True
        bpy.ops.object.modifier_apply(modifier=wn.name)
    parts.append(part)
    return part

def box(mat, xyz, dims, bevel=.12, pitch=0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=xyz)
    obj = bpy.context.object
    obj.dimensions = dims
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    obj.rotation_euler[1] = radians(pitch)
    return finish(mat, min(bevel, min(dims)*.4))

def rod(mat, a, b, radius, facets=16, rim=.04):
    a,b = Vector(a),Vector(b)
    bpy.ops.mesh.primitive_cylinder_add(vertices=facets,radius=radius,depth=(b-a).length,location=(a+b)*.5)
    o=bpy.context.object
    o.rotation_euler = (b-a).to_track_quat('Z','Y').to_euler()
    return finish(mat,rim)

def ring(mat, center, radius, section, axis=(0,0,0)):
    bpy.ops.mesh.primitive_torus_add(major_segments=24,minor_segments=8,major_radius=radius,minor_radius=section,location=center,rotation=axis)
    finish(mat)

def barrel(x0,x1,r,z=9.9,mat='Steel'):
    rod(mat,(x0,0,z),(x1,0,z),r,24)

def export(name):
    if ('--rockets-only' in sys.argv and name not in ('SM_RPGTube','SM_RPGProjectile') or
            '--impact-only' in sys.argv and name!='SM_ImpactChip'):
        for part in parts:
            bpy.data.objects.remove(part,do_unlink=True)
        parts.clear()
        return
    bpy.ops.object.select_all(action='DESELECT')
    for o in parts:o.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    obj=bpy.context.object
    obj.name=obj.data.name=name
    bpy.ops.object.transform_apply(location=True,rotation=True,scale=True)
    # A single mesh and UV unwrap keep this compatible with both FBX importers.
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.uv.smart_project(angle_limit=radians(64),island_margin=.002)
    bpy.ops.object.mode_set(mode='OBJECT')
    bpy.ops.export_scene.fbx(filepath=str(out/(name+'.fbx')),use_selection=True,
        object_types={'MESH'},apply_unit_scale=True,mesh_smooth_type='FACE',bake_anim=False,
        axis_forward='-Y',axis_up='Z',add_leaf_bones=False)
    bpy.data.objects.remove(obj,do_unlink=True)
    parts.clear()

# A faceted chip of broken paving. Its nominal diameter is 10 cm.
bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=1,radius=5.)
for i,vert in enumerate(bpy.context.object.data.vertices):
    vert.co*=.78+.23*sin(i*6.7)
    vert.co.z*=.65
    vert.co.x+=vert.co.z*.4
finish('Carbon')
export('SM_ImpactChip')
if '--impact-only' in sys.argv:
    sys.exit(0)

def frame():
    box('Carbon',(-.6,0,.5),(4.2,3.3,12.8),.55,-13)
    for i in range(4):box('Steel',(-1.8+i*.22,0,-4.+i*1.5),(4.35,3.45,.42),.12,-13)
    box('Carbon',(-14,0,9.4),(20,4.3,4.7),.85)
    box('Olive',(-20,0,8.6),(11.5,5.2,7.6),.95)
    box('Carbon',(-26,0,7.9),(2,5.5,10.4),.52)
    box('Steel',(-19,0,12.55),(9.6,3.6,1.6),.5)
    box('Steel',(4.7,0,2.1),(6,1,.75))
    box('Steel',(7.5,0,4.2),(1,1,4.5))
    box('Carbon',(3,0,4.8),(1,1,3.5),.2,15)

frame()
box('Steel',(8,0,9.6),(28,7.4,9.5),.65)
box('Carbon',(9,0,14.25),(27,8,3),.5)
box('Steel',(8,0,16.25),(24,3.3,1))
for i in range(19):box('Carbon',(-3+i*1.23,0,17.05),(.72,4.45,.65),.08)
barrel(2,10,2.04,20.1,'Carbon')
box('Steel',(6,0,18),(5.8,3.5,2.4))
barrel(9.96,10.14,1.56,20.1,'Enamel')
barrel(18,70,1.42)
barrel(65,73,1.72,mat='Carbon')
barrel(73,73.12,.96,mat='Carbon')
barrel(21,46,.99,6.25)
box('Olive',(29,0,8.6),(21,6.5,6.4),.8)
for i in range(11):
    box('Carbon',(20+i*1.72,0,8.25),(.86,6.94,6.53),.22)
for side in (-1,1):
    for x in (-3,3,17,20):
        rod('Carbon',(x,side*3.65,9.7),(x,side*3.99,9.7),.59,8)
    rod('Steel',(49,side*1.2,7.6),(64,side*2.65,5.3),.53)
    rod('Carbon',(62,side*2.4,5.58),(67,side*2.9,4.85),.85)
    box('Carbon',(12,side*3.65,11),(9,.45,3.3))
box('Steel',(49,0,9.5),(3.5,4.8,7.6))
box('Carbon',(49,0,14),(1.8,1.3,4))
ring('Carbon',(49,0,16),1.35,.27,(0,pi/2,0))
box('Weave',(15,0,-2.0),(14,12.8,14.1),1.3)
box('Olive',(15,0,4.4),(14.6,13.2,1.9),.46)
for x in (10,20):box('Olive',(x,0,-2.0),(1.5,13.2,14.3),.28)
for i in range(8):
    t=i*.34
    y=-3.85-5.4*sin(t)
    z=6.5+5.4*cos(t)
    rod('Brass',(11,y,z),(18,y,z),.55,10)
    rod('Steel',(13,y,z),(15,y,z),.62,10)
export('SM_SupportLMG')

# A stylised shoulder tube and a separate finned projectile. +X follows
# the pose grip on the tube, +Z is the flight axis on the projectile.
def taper(mat, a, b, r0, r1, sides=28):
    a, b = Vector(a), Vector(b)
    bpy.ops.mesh.primitive_cone_add(vertices=sides, radius1=r0, radius2=r1,
        depth=(b-a).length, location=(a+b)*.5)
    obj=bpy.context.object
    obj.rotation_euler=(b-a).to_track_quat('Z','Y').to_euler()
    finish(mat,.045)

barrel(-52,45,3.45,12,'Steel')
barrel(-45,-8,4.22,12,'Olive')
for j in range(13):
    a=j*2*pi/13
    rod('Weave',(-43,4.04*sin(a),12+4.04*cos(a)),(-9,4.04*sin(a),12+4.04*cos(a)),.33,8)
for x in [-46,-24,-10,2,18,40]:
    barrel(x,x+1.8,4.53,12,'Carbon')
taper('Steel',(-66,0,12),(-51,0,12),7.6,3.55)
barrel(-66.8,-65.6,7.85,12,'Carbon')
barrel(-66.86,-66.72,6.83,12,'Carbon')
barrel(43,47,4.12,12,'Steel')
barrel(46.8,47.05,3.35,12,'Carbon')
barrel(36,37.5,3.56,12,'Marker')
box('Steel',(5,0,7),(15,5,5),.6)
for x in [0,25]:
    box('Carbon',(x,0,1.4),(4,3.8,13.5),.6,-10)
    for k in range(5):
        box('Weave',(x-.9+k*.3,0,-2.8+k*1.8),(4.3,4,.62),.13,-10)
box('Steel',(4,0,.8),(7,1,1))
box('Steel',(7,0,3.7),(1,1,5.8))
box('Carbon',(-4,-3.4,16.2),(7,4.8,7.2),.5)
rod('Steel',(-10,-4.9,19),(5,-4.9,19),2.45,24)
rod('Enamel',(5,-4.9,19),(5.3,-4.9,19),1.91,24)
box('Steel',(36,0,18.1),(1.6,1.5,6.3))
ring('Carbon',(36,0,21.8),1.86,.28,(0,pi/2,0))
export('SM_RPGTube')

rod('Steel',(0,0,-25),(0,0,-2),2.20,24)
rod('Carbon',(0,0,-25.7),(0,0,-23),2.35,24)
for i in range(4):
    a=i*pi/2
    fin=box('Olive',(2.44*cos(a),2.44*sin(a),-19.8),(2.8,.25,7.4),.06)
    fin.rotation_euler[2]=a
taper('Olive',(0,0,-6),(0,0,6),2.35,5.85)
rod('Steel',(0,0,5.8),(0,0,6.8),5.92,28)
taper('Olive',(0,0,6.8),(0,0,25.1),5.88,1.2)
taper('Marker',(0,0,8.2),(0,0,9.3),5.59,5.32)
rod('Steel',(0,0,25),(0,0,26.6),1.24,24)
export('SM_RPGProjectile')

for smoke in (False,True):
    if smoke:
        rod('Weave',(0,0,-6.8),(0,0,6.4),3.08,24)
        for z in (-6.8,6.3):rod('Steel',(0,0,z),(0,0,z+.5),3.27,24)
        for z in (-4.1,3.5):rod('Paint',(0,0,z),(0,0,z+.8),3.14,24)
        top=6.6
    else:
        bpy.ops.mesh.primitive_uv_sphere_add(segments=20,ring_count=12,radius=3.65)
        bpy.context.object.scale[2]=1.23
        finish('Olive')
        for z in (-2.,0,2.):ring('Carbon',(0,0,z),3.55*(1-(z/4.5)**2)**.5,.14)
        top=4.1
    rod('Steel',(0,0,top-.4),(0,0,top+1.6),1.46)
    box('Carbon',(.7,0,top+1.72),(5.,1.75,.75))
    box('Steel',(3.57,0,top-1.62),(.55,1.55,7.4),.1,-8)
    ring('Steel',(-2.5,0,top+.94),1.5,.165,(pi/2,0,0))
    export('SM_ScreenCanister' if smoke else 'SM_Frag')
# Rounded canvas pack, external pockets, straps and identifying band.
box('Weave',(0,0,0),(18,34,40),3.5)
box('Olive',(-8,0,1),(8.8,30,35),2.8)
box('Weave',(-13,0,-6.3),(6.3,26,16),1.45)
for side in (-1,1):
    box('Olive',(-2,side*17,-6),(12,8,22),1.65)
    box('Carbon',(-2,side*17,2.7),(12.8,8.4,2.4))
    box('Carbon',(-11.8,side*10,1),(2.8,3.2,34),.5)
    box('Steel',(-13.4,side*10,6),(1.8,4.6,4),.35)
for z in (-11,-6,-1):box('Olive',(-16,0,z),(1.25,24,2.5))
box('Marker',(-12.54,0,11),(1,14,2.4))
export('SM_SupportPack')

# Bandage follows the mannequin's left forearm, +X towards the wrist.
# The taper, overlapping fabric and stitched hems remain visible at close range.
def gauze(mat, x0, x1, r0, r1, skew=0., angle=0.):
    n=40
    points=[]
    for j in range(n):
        t=2*pi*j/n
        curl=skew*sin(t+angle)
        irregular=.035*sin(3*t+angle)+.014*sin(7*t)
        for x,r in [(x0,r0-.16),(x0,r0-.035),(x0+.07,r0),
                    (x1-.07,r1),(x1,r1-.035),(x1,r1-.16)]:
            radius=r+irregular
            points.append((x+curl,radius*cos(t),radius*sin(t)))
    faces=[]
    for j in range(n):
        for k in range(6):
            a,b=6*j,6*((j+1)%n)
            p=(k+1)%6
            faces.append((a+k,b+k,b+p,a+p))
    mesh=bpy.data.meshes.new('Wrap')
    mesh.from_pydata(points,[],faces)
    mesh.update()
    obj=bpy.data.objects.new('Wrap',mesh)
    scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active=obj
    for f in mesh.polygons:f.use_smooth=True
    finish(mat)

gauze('Seam',-5.9,5.9,6.24,4.91)
gauze('Gauze',-5.66,-.51,6.39,5.80,.18)
gauze('Gauze',.94,5.65,5.62,5.06,.21,2.)
gauze('Seam',-2.02,2.60,6.20,5.68,.92)
gauze('Gauze',-1.89,2.43,6.27,5.79,.92)
for x in (-5.35,-5.12,4.92,5.16):
    ring('Seam',(x,0,0),5.73-.114*x,.045,(0,pi/2,0))
export('SM_FieldDressing')
rod('Gauze',(-2.7,0,0),(2.7,0,0),2.75,32,.13)
for side in (-1.,1.):
    for r in (1.25,1.68,2.12,2.52):
        ring('Seam',(side*2.69,0,0),r,.038,(0,pi/2,0))
    rod('Weave',(side*2.68,0,0),(side*2.75,0,0),.82,24,.03)
export('SM_GauzeRoll')
