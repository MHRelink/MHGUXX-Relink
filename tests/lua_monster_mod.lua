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
local monster = {id=3385, name='Lua', resource_template=57, ailments={allow_capture=false},
    controller={callback=true, initial=0, slain=1, platform={radius=55},
    moves={{id=0,clip=1,next=0},{id=1,clip=2,next=1}}}}
mhgu.native_rows({monsters={monster}}, function(v, out)
    local f = v.base
    assert(v.size == 436 and f.size == 104 and f.instance == 7 and not out.flags)
    assert(v.lanes[3][8] == -3 and f.target[2] == 16 and v.break_remaining[8] == -1)
    if f.hp == 0 then out.flags = rm.CONTROL_DROP; out.drop_watch = -1; return end
    if f.flags == rm.MONSTER_RETIRED then return end
    if f.flags == rm.MONSTER_SPAWN then
        assert(rm.ui_panel_focus(panel, true) and not rm.ui_panel_focus(panel + 1, true))
        assert(rm.content_meta_get('monster', 6004) == 'w')
        assert(rm.pcm_v1{op=rm.PCM_QUERY_SPATIAL} == 0)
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
