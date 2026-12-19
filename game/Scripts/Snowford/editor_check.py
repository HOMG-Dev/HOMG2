"""Optional UE editor checks. Auto-exit is restricted to explicit unattended verification sessions."""
import unreal, json, math
from pathlib import Path
root=Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()))/'Snowford'
def verify():
    ed=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    w=ed.get_editor_world()
    a=unreal.get_editor_subsystem(unreal.EditorActorSubsystem).get_all_level_actors()
    unreal.log('SNOWFORD SAVED VIEW '+str(ed.get_level_viewport_camera_info()))
    unreal.log('SNOWFORD OPEN '+w.get_path_name()+' actors '+str(len(a)))
    by_label={obj.get_actor_label():obj for obj in a}
    mode=w.get_world_settings().get_editor_property('default_game_mode')
    unreal.log('SNOWFORD MODE '+str(mode))
    def ray(p,q,r=0):
        opts=[unreal.TraceTypeQuery.TRACE_TYPE_QUERY1,False,[],unreal.DrawDebugTrace.NONE,True]
        v1=unreal.Vector(*p);v2=unreal.Vector(*q)
        if r:return unreal.SystemLibrary.capsule_trace_single(w,v1,v2,r,86.,*opts)
        return unreal.SystemLibrary.line_trace_single(w,v1,v2,*opts)
    issues=[]
    meshes={}
    planted=0
    asset_tools=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for actor in a:
        for comp in actor.get_components_by_class(unreal.InstancedStaticMeshComponent):
            sm=comp.static_mesh
            if not sm:continue
            k=sm.get_name()
            if k.startswith(('SM_Stubble','SM_Reeds','SM_Thorn')):
                issues.append('legacy grass '+k)
            if '/HarvestGrass/' not in sm.get_path_name():continue
            planted+=comp.get_instance_count()
            if k in meshes:continue
            meshes[k]=asset_tools.get_lod_count(sm)
            mat=comp.get_material(0)
            if not mat or mat.get_name()!='M_WinterFibre' or meshes[k]!=4:issues.append('plant asset '+k)
    if len(meshes)!=23:issues.append('unexpected plant variants')
    unreal.log('SNOWFORD GRASS '+str(len(meshes))+' meshes / '+str(planted)+' instances / LODs '+str(set(meshes.values())))
    (root/'plant_assets.json').write_text(json.dumps({'instances':planted,'lods':meshes,'issues':issues},indent=2))
    counts={'main_doors':0,'stairs':0,'steps':0,'bridge':0}
    def probe(z,targ,expect,name,r=0):
        hit=ray(z,targ,r)
        is_hit=hit is not None and hit.to_tuple()[0]
        if bool(is_hit)!=expect:issues.append(name)
    for actor in a:
        label=actor.get_actor_label()
        if not (label.startswith('Homestead') or label.startswith('Town Hall')):continue
        if label.endswith('Roof'):continue
        mesh=actor.static_mesh_component.static_mesh.get_name()
        is_hall=label.startswith('Town Hall')
        key=label.rsplit(' ',1)[0]
        pos=actor.get_actor_location()
        yaw=math.radians(actor.get_actor_rotation().yaw)
        def loc(x,y,z):
            return (pos.x+100*(x*math.cos(yaw)-y*math.sin(yaw)),pos.y+100*(y*math.cos(yaw)+x*math.sin(yaw)),pos.z+100*z)
        if label.endswith('Ground'):
            d=13.65 if is_hall else [9.2,10.2,9.4,8.4,10.6,9.6,9.,10.4,9.,9.4,10.7,10.][int(mesh.split('_')[2])]
            probe(loc(0,d*.5+1.16,1.36),loc(0,d*.5-.654,1.36),False,label+' door',30)
            probe(loc(0,d*.5-.65,1.39),loc(0,d*.5-.65,-.04),True,label+' floor')
            probe(loc(1.28,d*.5+.61,1.4),loc(1.28,d*.5-.61,1.4),True,label+' wall')
            counts['main_doors']+=1
        if label.endswith('Ground') and key+' First' in by_label or label.endswith('First') and key+' Second' in by_label:
            h=3.35 if is_hall else 3.04
            front=-1.36 if is_hall else -.025
            for i in range(18):
                f=-1 if i<9 else 1
                top=.41+(h if label.endswith('First') else 0)+(i+1)*h/18
                y=front-.299*(i+.5 if i<9 else (17.5-i))
                probe(loc(f*.685,y,top+.19),loc(f*.685,y,top-.09),True,label+' step '+str(i))
                probe(loc(f*.685,y,top+.037),loc(f*.685,y,top+1.82),False,label+' clearance '+str(i))
                counts['steps']+=1
            counts['stairs']+=1
    probe((-43476,35619,100),(-43476,35619,-88),True,'deck')
    counts['bridge']+=1
    unreal.log('SNOWFORD PHYSICS '+str(counts)+' problems '+str(issues[:20]))
    (root/'physics.json').write_text(json.dumps({'probes':counts,'problems':issues},indent=2))

def enter():
    ticks=0
    def tick(dt):
        nonlocal ticks
        ticks+=1
        try:
            if ticks==24:verify()
            if ticks==106:
                unreal.SystemLibrary.execute_console_command(None,'HighResShot 1 filename='+str(root/'Editor.png').replace(chr(92),'/'))
            if ticks>164:
                unreal.unregister_slate_post_tick_callback(handle)
                flags=unreal.SystemLibrary.get_command_line().lower().split()
                if '-snowfordcheck' in flags and '-unattended' in flags:
                    unreal.SystemLibrary.execute_console_command(None,'QUIT_EDITOR')
        except Exception as exc:
            import traceback
            unreal.log_error('SNOWFORD CHECK '+traceback.format_exc())
    handle=unreal.register_slate_post_tick_callback(tick)
enter()
