-- Replay-only rows. No map, quest or TEX assets are included; do not install as a content pack.
local load_mhgu = assert(load(rm.asset_read("lib/mhgu.lua")))
local bad = load_mhgu()
bad.weapon("test:sparse", {native=true, name="Sparse", kind="gs", data_id=31004,
    stats={attack=12}, obtain={forge={materials={[1]={item=100},[3]={item=101}}}}})
local ok, err = pcall(bad.finalize)
assert(not ok and tostring(err):find("materials"))
local smithy = load_mhgu()
smithy.weapon("test:wrong", {name="Wrong", kind="gs", stats={attack=20}, smithy={infusions="light"}})
ok, err = pcall(smithy.finalize)
assert(not ok and tostring(err):find("smithy"))
local typed = load_mhgu()
typed.weapon_type("test:carrier", {name="Carrier",kind="gs"})
typed.weapon("test:mixed", {name="Mixed",type="test:carrier",native=true,data_id=31004,stats={attack=12}})
ok, err = pcall(typed.finalize)
assert(not ok and tostring(err):find("cannot mix native"))
local bound = load_mhgu()
bound.style("test:custom", {name="Custom",custom=true,style_id=60002,controller="swap_x_a",kinds={7},art_slots=0})
bound.weapon_type("test:carrier", {name="Carrier",kind="gs",style="test:custom"})
ok, err = pcall(bound.finalize)
assert(not ok and tostring(err):find("select custom styles"))
local m = load_mhgu()
m.map("test:rock", {name="Ridge",native={id=71,areas=2}})
m.monster("test:variant", {name="Ridge variant",native={id=0x0b39,template=57}})
m.quest("test:hunt", {name="Ridge trial",native={quest_id=11000021,category="hub",star=3,
    group={0,0,0},required_species=0x0b39,required_map=71,unlock={kind="always"}}})
m.item("test:seal", {name="Seal\t01",native={id=5302}})
m.weapon("test:icon", {name="Icon", kind="gs", data_id=31003, native=true,
    price=220, max_level=1, slots=2, obtain={shop=true}, icon="badge", icon_slot=201, model_id=1, stats={attack=110}})
m.recipe("test:forge", {native=true, kind="forge", target="test:icon",materials={{item="test:seal",qty=2}}})
local missing = load_mhgu()
missing.style("test:missing", {name="No Controller",custom=true,style_id=60002,controller="registered",kinds={7},art_slots=0})
ok, err = pcall(missing.finalize)
assert(not ok and tostring(err):find("controller_input"))
local function blade(frame, near)
    return {frame=frame, duration=10, template=5, power=30, sweep={
        hts="player\\hit\\test_edge", joint=8, radius=10, spine={1,1}, near=near,
        rails={{{-4,0,0},{-4,0,100}},{{0,0,0},{0,0,100}},{{4,0,0},{4,0,100}}}}}
end
m.style("test:zero", {name="No Arts",custom=true,style_id=60002,controller="registered",controller_input="stock",kinds={7},art_slots=0,
    moves={{id=5, button="x", motion=5102, ["end"]=45, hits={blade(1),blade(11,{direct={0,0,10}}),
        blade(21,{wide={0,0,10}}),blade(31,{offset={0,0,10}})}}}})
m.native_rows({
    amulets={tiers={{id=15,name="Test",details="Tier",price=7777,rarity=10}},
        skill_pools={{pool=7,skill_type=42,min_value=3,max_value=10}},
        slot_pools={{pool=3,probs={10,30,40,20}}}},
    effect_presets={["test:spark"]={template="spark", params={size=1.5}}},
    trait_presets={["test:boost"]={template="boost"}},
    icons={{slot=202,path="GUI\\test_class"}},
    resources={{kind="arc",path="test\\archive"}},
    styles={{id=60009,weapon=200,weapon_type={name="Test class",icon=202,ranged=false},
        controller="stock",name="Independent",details="Test",art_slots=1}},
    weapons={{weapon=200,equipments={{id=32001,name="Test class weapon",details="Test",levels={{attack=91}}}}}},
    monsters={{id=0xc39,name="Independent",atlas=11,no_terrain=true,behavior=true,
        resources={{slot=0,path="enemy\\test"}},hunter_rank_points=15,alerts_hunters=true,
        bgm={path="sound\\test",track=12}}},
    rewards={{species=0xc39,rank=2,groups={{condition="capture",entries={{item=5302,quantity=2,weight=100}}}}}},
})
m.finalize()
assert(not m.give("test:icon"))
assert(not m.equip("test:icon"))
assert(rm.content_meta_get("style_id",60002):find('"custom":true',1,true))
