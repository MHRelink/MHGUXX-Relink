local mhgu = assert(load(rm.asset_read('lib/mhgu.lua')))()
assert(rm.content_meta_get('monster', 6002) == 'native')
assert(rm.content_claim('monster', 6003) and rm.content_meta('monster', 6003, 'lua'))
assert(rm.instance_create('monster', 6003, 0))
assert(rm.shared_set('monster_test', 'test'))
assert(rm.pcm_v1{op=rm.PCM_STORE, samples='x'} == -1)
assert(rm.pcm_v1{op=rm.PCM_STORE, samples=string.char(0,16,0,16)} == 0)
assert(not rm.register_monsters_v2('{}', false))
assert(not pcall(mhgu.native_rows, {}, function() end))
assert(rm.guest_arena_stats().version == 1)
assert(rm.setting_bool{id='sound', default=true} and rm.setting_locale('sound','label.sound','help.sound'))
local panel = assert(rm.ui_panel('Creature', function() end))
assert(rm.monster_observation_v1() == nil and rm.monster_cue_v1(0) == rm.CUE_NONE)
assert(rm.monster_spatial_v1({1, 2, 3}) == nil)
local shot = {kind=rm.ACTION_LAUNCH, slot=0, radius=6, frames=9, velocity={0,0,40}, group=5, priority=9}
local ray = {start={0,10,0}, ["end"]={0,-10,0}}
assert(rm.monster_trace_v1(ray) == nil)
assert(rm.monster_world_v1() == nil)
assert(rm.monster_action_state_v1(3) == nil and not rm.monster_action_v1(shot))
local monster = {id=3385, name='Lua', resource_template=57, ailments={allow_capture=false},
    controller={callback=true, initial=0, slain=1, platform={radius=55},
    observations={joints={0,1}},
    moves={{id=0,clip=1,next=0},{id=1,clip=2,next=1}}}}
mhgu.native_rows({monsters={monster}}, function(v, out)
    local f = v.base
    assert(v.size == 436 and f.size == 104 and f.instance == 7 and not out.flags)
    assert(v.lanes[3][8] == -3 and f.target[2] == 16 and v.break_remaining[8] == -1)
    if f.move == 226 then
        local event = assert(rm.monster_world_v1()).events[1]
        assert(event.kind == rm.EVENT_PROJECTILE_HIT and event.source_row == 26)
        assert(v.signals == rm.HUNTER_SOLO + rm.HUNTER_REACTION_READY)
        assert(rm.HUNTER_REACTION_ACTIVE == 2^21 and rm.HUNTER_STRUGGLE == 2^22)
        assert(rm.HUNTER_COLD_IMMUNE == 2^23 and rm.HUNTER_HOT_DRINK == 2^24)
        local send = rm.monster_action_v1
        local track = {kind=rm.ACTION_REACTION_TRACK,slot=0,track=190,sample=12.5,yaw=0,weight=0}
        assert(not send(track))
        track.weight=1
        assert(send(track) and not send(track))
        track.kind=rm.ACTION_GRIP_TRACK
        assert(not send(track))
        assert(not send{kind=rm.ACTION_GRIP_JOINT,slot=4,rotation={0,0,0,1},weight=1})
        return 123
    end
    if f.move == 225 then
        local w = assert(rm.monster_world_v1())
        local send = rm.monster_action_v1
        if f.flags == rm.MONSTER_REPLICA then
            local event = w.events[1]
            assert(event.kind == rm.EVENT_REPLICA and event.phase == 3 and event.state == 81 and event.slot == 5)
            assert(not send{kind=rm.ACTION_VITALS,slot=0,hp=99})
            return 124
        end
        assert(w.palicos == 2 and w.threshold[rm.AILMENT_PARALYSIS] == 130)
        assert(not send{kind=rm.ACTION_TARGET,slot=0,mode=rm.TARGET_PALICO,hunter=0})
        assert(send{kind=rm.ACTION_TARGET,slot=0,mode=rm.TARGET_PALICO,hunter=1})
        local parent = {kind=rm.ACTION_FOLLOW,slot=3,species=57,revision=8,set_id=8,joint=255}
        assert(not send(parent)); parent.revision=9; parent.mirror_hp=3
        assert(not send(parent)); parent.mirror_hp=2; assert(send(parent))
        assert(not send{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_HOVER})
        assert(not send{kind=rm.ACTION_AIR_STEP,slot=0,dy=5,probe=-1})
        local hit = {kind=rm.ACTION_ATTACK,slot=32,flags=rm.ACTION_JOINT,joint=255,radius=10,frames=8}
        assert(not send(hit)); hit.joint=17; assert(not send(hit)); hit.slot=31; assert(send(hit))
        assert(send{kind=rm.ACTION_AILMENT,slot=rm.AILMENT_PARALYSIS,buildup=50,threshold=130})
        assert(not send{kind=rm.ACTION_STAGE_BREAK,slot=3,map=100})
        assert(send{kind=rm.ACTION_STAGE_BREAK,slot=3,map=71})
        assert(send{kind=rm.ACTION_HURT_BONE,slot=17,scale={2,1,1}})
        assert(not send{kind=rm.ACTION_BONE,slot=17})
        assert(not send{kind=rm.ACTION_SYNC,slot=255,phase=256})
        assert(send{kind=rm.ACTION_SYNC,slot=255,phase=3,state=81})
        assert(not send{kind=rm.ACTION_SYNC,slot=5,phase=3,state=81})
        local summon = {kind=rm.ACTION_REINFORCE,slot=0,species=57,set_type=2,limit=2}
        assert(not send(summon)); summon.species=4119; assert(send(summon))
        local route = {kind=rm.ACTION_RELOCATE,slot=3,species=57,set_id=8,revision=10,area=4}
        assert(not send(route)); route.revision=9; assert(send(route))
        assert(rm.WORLD_REINFORCE_QUEUED==256 and rm.WORLD_RELOCATE_REQUESTED==512)
        local exit = {kind=rm.ACTION_WITHDRAW,slot=1,species=4119,set_id=42,revision=2}
        assert(not send(exit)); exit.revision=3; assert(send(exit))
        assert(rm.WORLD_WITHDRAW_REQUESTED==1024 and rm.WORLD_EXTENDED_MOVES==2048)
        assert(rm.ACTION_LIMIT==64 and rm.ACTION_SLOTS==32)
        return 125
    end
    if f.move == 224 then
        local w = assert(rm.monster_world_v1())
        assert(w.flags == rm.WORLD_FLYING + rm.WORLD_EXTENDED_MOVES and w.events[1].amount == 75 and w.roster[1].revision == 9)
        local send = rm.monster_action_v1
        assert(not send{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_LAND,velocity={0,1,0}})
        assert(not send{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_MOVE,velocity={96,1,0}})
        assert(not send{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_MOVE,relative=2})
        assert(not send{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_MOVE,radius=2049})
        assert(send{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_MOVE,velocity={0,-24,0},radius=7,relative=1})
        assert(not send{kind=rm.ACTION_AIR_STEP,slot=0,dy=-24,probe=0})
        assert(rm.monster_combat_v1() == nil and rm.monster_pose_v1() == nil)
        assert(not send{kind=rm.ACTION_TARGET,slot=0,mode=rm.TARGET_LOCK,hunter=1})
        assert(send{kind=rm.ACTION_TARGET,slot=0,mode=rm.TARGET_LOCK,hunter=2})
        assert(not send{kind=rm.ACTION_CAMERA,slot=0,weight=1,fov=111})
        assert(send{kind=rm.ACTION_CAMERA,slot=0,weight=0.5,height=32,fov=60,radius=150})
        assert(not send{kind=rm.ACTION_POSE_PAIR,slot=0,move=4096,weight=.5})
        assert(send{kind=rm.ACTION_POSE_PAIR,slot=0,move=4095,weight=.5})
        local track = {kind=rm.ACTION_GRIP_TRACK,slot=0,track=42,sample=7.5,yaw=-90,weight=.5}
        for _,bad in ipairs{{"slot",1},{"track",65536},{"sample",-1},{"sample",65536},
                             {"yaw",-361},{"yaw",361},{"weight",0},{"weight",1.1}} do
            local key, old = bad[1], track[bad[1]]
            track[key] = bad[2]
            assert(not send(track))
            track[key] = old
        end
        assert(send(track) and not send(track))
        track.kind=rm.ACTION_REACTION_TRACK
        assert(not send(track))
        assert(not send{kind=rm.ACTION_GRIP_JOINT,slot=5,rotation={0,0,0,1},weight=1})
        return 127
    end
    if f.hp == 0 then
        rm.monster_action_v1(shot)
        out.flags = rm.CONTROL_DROP; out.drop_watch = -1; return
    end
    local obs = rm.monster_observation_v1()
    if f.flags == rm.MONSTER_TARGET then
        local hit = assert(rm.monster_trace_v1(ray))
        assert(hit.hit and hit.flags == rm.TRACE_HIT + rm.TRACE_NORMAL + rm.TRACE_SURFACE)
        assert(hit.object == 2 and hit.kind == 16 and hit.normal[2] == 1 and hit.fraction == .5)
        assert(rm.monster_trace_v1{start={0,10,0}} == nil)
        assert(rm.monster_trace_v1{start={0,10,0}, radius=2}.distance == 10)
        assert(not rm.monster_action_v1{kind=rm.ACTION_ATTACK,slot=0,radius=1,frames=1,group=256})
        assert(not rm.monster_action_v1{kind=rm.ACTION_LAUNCH,slot=0,radius=1,frames=1,flags=rm.ACTION_CLIP_TERRAIN})
        local s = assert(rm.monster_action_state_v1(3))
        assert(s.instance == 7 and s.remaining == 29 and s.status == rm.ACTION_ACTIVE and obs.instance == 7)
        assert(not rm.monster_action_v1{kind=rm.ACTION_BONE,slot=255})
        assert(not rm.monster_action_v1{kind=rm.ACTION_MATERIAL,slot=1,flags=rm.MATERIAL_COLOR,color={1,2,1,2}})
        assert(not rm.monster_action_v1{kind=rm.ACTION_MATERIAL,slot=1,flags=rm.MATERIAL_NORMAL_MAP,source=256})
        assert(not rm.monster_action_v1{kind=rm.ACTION_MATERIAL,slot=256,flags=rm.MATERIAL_SPECULAR_MAP,source=0})
        assert(rm.monster_action_v1(shot) and not rm.monster_action_v1(shot))
        assert(rm.monster_action_v1{kind=rm.ACTION_CANCEL,slot=3})
        assert(rm.monster_action_v1{kind=rm.ACTION_BONE,slot=0,scale={1,1,2}})
        assert(rm.monster_action_v1{kind=rm.ACTION_MATERIAL,slot=0,flags=rm.MATERIAL_COLOR+rm.MATERIAL_BASE_MAP,
                                    color={1,.5,1,1},source=5})
        assert(not rm.monster_action_v1{kind=rm.ACTION_HIT_ZONE,slot=8,value=0})
        assert(not rm.monster_action_v1{kind=rm.ACTION_HIT_ZONE,slot=0,value=8})
        assert(not rm.monster_action_v1{kind=rm.ACTION_BREAK_HP,slot=0,value=0})
        assert(not rm.monster_action_v1{kind=rm.ACTION_BREAK_HP,slot=0,value=32768})
        assert(rm.monster_action_v1{kind=rm.ACTION_HIT_ZONE,slot=0,value=7})
        assert(not rm.monster_action_v1{kind=rm.ACTION_HIT_ZONE,slot=0,value=3})
        assert(rm.monster_action_v1{kind=rm.ACTION_BREAK_HP,slot=0,value=32767})
        assert(rm.CONTROL_GRIP_TUMBLE == 16384)
        assert(not rm.monster_action_v1{kind=rm.ACTION_TRAP_BONUS,slot=1,value=60})
        assert(not rm.monster_action_v1{kind=rm.ACTION_TRAP_BONUS,slot=0,value=7201})
        assert(rm.monster_action_v1{kind=rm.ACTION_TRAP_BONUS,slot=0,value=300})
        assert(not rm.monster_action_v1{kind=rm.ACTION_TRAP_BONUS,slot=0,value=300})
        assert(not rm.monster_action_v1{kind=rm.ACTION_POSE_PAIR,slot=1,move=270,weight=.25})
        assert(not rm.monster_action_v1{kind=rm.ACTION_POSE_PAIR,slot=0,move=1024,weight=.25})
        assert(not rm.monster_action_v1{kind=rm.ACTION_POSE_PAIR,slot=0,move=270,weight=-.25})
        assert(not rm.monster_action_v1{kind=rm.ACTION_POSE_PAIR,slot=0,move=270,weight=1.1})
        assert(rm.monster_action_v1{kind=rm.ACTION_POSE_PAIR,slot=0,move=270,weight=.25})
        assert(not rm.monster_action_v1{kind=rm.ACTION_POSE_PAIR,slot=0,move=44,weight=.5})
        assert(rm.MONSTER_IN_FLIGHT==65536 and rm.MONSTER_LANDED==131072)
        assert(not rm.monster_action_v1{kind=rm.ACTION_AIR_STEP,slot=2,dy=5,probe=-1})
        assert(not rm.monster_action_v1{kind=rm.ACTION_AIR_STEP,slot=0,dy=1537,probe=1})
        assert(not rm.monster_action_v1{kind=rm.ACTION_AIR_STEP,slot=0,dy=0,probe=-.1})
        assert(rm.monster_action_v1{kind=rm.ACTION_AIR_STEP,slot=0,dy=-42,probe=64})
        assert(not rm.monster_action_v1{kind=rm.ACTION_FLIGHT,slot=0,mode=rm.FLIGHT_HOVER})
        local world = assert(rm.monster_world_v1())
        assert(world.events[1].amount == 91)
        local pose = assert(rm.monster_pose_v1())
        assert(pose.instance == 7 and pose.joint_count == 64 and pose.flags == rm.POSE_CAMERA)
        assert(pose.up[2] == 1 and pose.fov == 48 and pose.target[3] == 1 and pose.joint[63] == nil)
        assert(pose.joint[64][4][3] == -41)
        pose.joint[64][4][3] = 0
        assert(rm.monster_pose_v1().joint[64][4][3] == -41)
        local r = assert(rm.monster_combat_v1())
        assert(r.instance == 7 and r.size == 72 and r.version == 1 and #r.accepted == 8)
        assert(r.hits == 3 and r.accepted[5] == 256 and r.accepted[8] == 12 and r.last_part == 7)
        assert(r.flags == rm.COMBAT_REACTION + rm.COMBAT_GUARDED and r.reaction == 3)
        assert(r.part == 4 and r.secondary == 255 and r.bearing == -127.5)
        assert(not rm.monster_action_v1{kind=rm.ACTION_REACTION_GUARD,slot=0,value=0})
        assert(not rm.monster_action_v1{kind=rm.ACTION_REACTION_GUARD,slot=1,value=1})
        assert(not rm.monster_action_v1{kind=rm.ACTION_REACTION_GUARD,slot=0,value=4})
        assert(rm.monster_action_v1{kind=rm.ACTION_REACTION_GUARD,slot=0,value=rm.GUARD_FLINCH+rm.GUARD_SECONDARY})
        local q = {kind=rm.ACTION_GRIP_JOINT,slot=0,rotation={0,0,0,1},offset={0,50,0},weight=.75}
        assert(rm.monster_action_v1(q))
        assert(not rm.monster_action_v1{kind=rm.ACTION_GRIP_TRACK,slot=0,track=42,weight=1})
        q.slot = 1
        assert(not rm.monster_action_v1(q))
        q.offset = nil
        q.slot = 20
        assert(not rm.monster_action_v1(q))
        q.slot = 0
        q.rotation[4] = 0
        assert(not rm.monster_action_v1(q))
        return 126
    end
    assert(rm.monster_action_state_v1(3) == nil and rm.monster_combat_v1() == nil)
    if f.flags == rm.MONSTER_END then
        assert(obs.size == 684 and obs.version == 1 and obs.instance == f.instance)
        assert(obs.previous_move == f.move and obs.previous_sample == 177.5 and obs.before_seek == f.sample)
        assert(obs.joint_count == rm.OBS_EXTRA_JOINTS and obs.joint_mask[1] == 2^31 and obs.joint_mask[2] == 2^15)
        assert(not obs.joint[1] and obs.joint[32] and obs.joint[48][1] == 3)
        local cut = obs.end_exclusive == 179
        local flags = rm.OBS_PREVIOUS + rm.OBS_MOTION_END + rm.OBS_CAMERA + rm.OBS_LISTENER + rm.OBS_LOCAL_HIT
        assert(obs.flags == flags + (cut and rm.OBS_LIMIT or 0))
        local s = assert(rm.monster_spatial_v1(obs.joint[48], 4))
        assert(s.distance == 3 and s.to_listener[1] == -3 and math.abs(s.pan-.6) < .001)
        assert(not pcall(rm.monster_spatial_v1, {1,2}))
        f.sample, obs.last, obs.joint[48][1] = 0, 0, 0
        assert(rm.monster_observation_v1().joint[48][1] == 3)
        assert(rm.monster_cue_v1(178) == rm.CUE_CROSSED and rm.monster_cue_v1(180) == rm.CUE_NONE)
        assert(rm.monster_cue_v1(180, 4) == (cut and rm.CUE_NONE or rm.CUE_TAIL))
        out.flags, out.speed = rm.CONTROL_SPEED, 2
        return cut and 125 or 124
    end
    assert(not obs and rm.monster_cue_v1(178) == rm.CUE_NONE)
    if f.flags == rm.MONSTER_RETIRED then return end
    if f.flags == rm.MONSTER_SPAWN then
        assert(rm.ui_panel_focus(panel, true) and not rm.ui_panel_focus(panel + 1, true))
        assert(rm.content_meta_get('monster', 6004) == 'w')
        assert(rm.pcm_v1{op=rm.PCM_QUERY_SPATIAL} == 0)
        assert(rm.pcm_v1{op=rm.PCM_SET_MIX_GUARDED, actor=9, ratio=2, release_s=.05} == 0)
        assert(rm.pcm_v1{op=rm.PCM_STOP, actor=9} == 0)
        assert(rm.pcm_v1{op=rm.PCM_PLAY_SPATIAL, actor=7, tag=1, count=2, rate=48000, left=1, right=.5} == 0)
        assert(rm.scene_atlas_v1(1,1,'rgba') == 0)
        local a = {0,0,0,1,0,0,0xFFFFFFFF}
        assert(rm.scene_submit_v1(rm.SCENE_TEXTURED_V1, {a,a,a}) == 0)
    end
    out.flags, out.speed = rm.CONTROL_SPEED + rm.CONTROL_PLATFORM, v.joint[1][1] / 12
    return f.move + 3
end)
mhgu.finalize()
assert(not rm.register_monsters_v2('{}', function() end))
