-- Optional world-space hit flash. Supply your own assets (docs/LUA-EFFECTS.md).
-- No effect support or files? Leave the original hit and its feedback alone.
local fx = rm.fx
if not fx or fx.version ~= 1 or not fx.available() then return end
local flash, why = fx.load("effects/flash.efkefc", {"point_NoMip.png", "rays_NoMip.png"})
if not flash then
    rm.log("warn", why)
    return
end

local sub, err = rm.hook("game.hit.settle", rm.AFTER, 0, function(call)
    local h = rm.hit_context(call)
    if not h or not h.positive or not h.is_local or h.aggregate or not h.world_pos then return end
    -- Drop a missed flash. A retry on a later frame would mark the wrong hit.
    if fx.ready(flash) then fx.play(flash, h.world_pos) end
end)
if not sub then rm.log("warn", err) end
