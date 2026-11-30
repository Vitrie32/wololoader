-- Clash of Empires: what the troops do on their own (require("troops")).
-- The attacker cannot give orders (Game.SetUnitControlDisabled): like Clash of Clans, every troop
-- picks its own target by its role, and the defenders guard their posts in the village.
--
-- Runs once a game second on every machine with the same game state (the same unit lists in the
-- same order), so every machine sends the same orders; only the owner's machine really sends them
-- (Game.AttackMany / MoveMany, gamecmd.c). Only arrays are walked when orders are made.

local T = {}

-- Roles by unit type. Trebuchets are buildings in the dat (type 80, class 51 packed / 54 unpacked),
-- so a "not a building" test leaves them out: that is why they never moved (Clash of Empires 2.0).
T.ROLE = {
    [440] = "breaker",                                   -- Petard: walls and gates first
    [35] = "ram", [422] = "ram", [548] = "ram",          -- rams: buildings only
    [280] = "siege", [550] = "siege", [279] = "siege", [36] = "siege",
    [331] = "treb", [42] = "treb",                       -- packed / unpacked Trebuchet
    [125] = "monk",
    [448] = "raider", [546] = "raider", [441] = "raider", -- scouts: the economy first (CoC goblins)
    [38] = "tank", [283] = "tank", [569] = "tank", [239] = "tank", [755] = "tank",  -- defences first (CoC giants)
}
T.TREB_PACKED, T.TREB_UNPACKED = 331, 42
-- How far a unit hits (tiles, a little under the dat range so it really is in range)
local RANGE_BY_CLASS = { [0] = 4.5, [36] = 3.5, [44] = 6, [13] = 6.5, [55] = 6.5, [18] = 8, [51] = 15, [54] = 15 }
local RANGE_BY_TYPE = { [36] = 11, [8] = 5.5, [5] = 6, [492] = 5, [24] = 4.5, [281] = 2.5, [35] = 0.8, [422] = 0.8, [548] = 0.8 }
-- Classes of the attacker's army (no projectiles, corpses, flags or map revealers)
T.COMBAT = { [0] = true, [6] = true, [12] = true, [13] = true, [18] = true, [35] = true, [36] = true,
             [44] = true, [47] = true, [51] = true, [54] = true, [55] = true, [23] = true }
local NOT_ARMY = { [837] = true, [274] = true }
-- Town Center annex parts (618..621, 890: dat annexes of unit 109) are not targets of their own
T.TC_PARTS = { [618] = true, [619] = true, [620] = true, [621] = true, [890] = true }
local WALL_CLASS, GATE_CLASS, FARM_CLASS, TOWER_CLASS = 27, 39, 49, 52
local ECO = { [68] = true, [70] = true, [562] = true, [584] = true, [84] = true }   -- "collectors"
local DEFENCE = { [82] = true, [109] = true }                                       -- + towers (class 52)

function T.is_army(r, i)
    if NOT_ARMY[r.Type[i]] then return false end
    if T.ROLE[r.Type[i]] == "treb" then return true end
    return (not r.Building[i]) and T.COMBAT[r.Class[i]] == true
end

local function range_of(r, i)
    return RANGE_BY_TYPE[r.Type[i]] or RANGE_BY_CLASS[r.Class[i]] or 0.8
end

-- The defender's side, sorted into target lists ({ id, x, y, kind }).
function T.scan_defender(defender)
    local r = Game.UnitsFlat(defender)
    local D = { bld = {}, walls = {}, eco = {}, def = {}, units = {}, alive = {}, n_bld = 0, tc = false }
    for i = 1, r.N do
        local id, ty, cl = r.Id[i], r.Type[i], r.Class[i]
        local t = { id = id, x = r.X[i], y = r.Y[i] }
        if r.Building[i] and T.ROLE[ty] ~= "treb" then
            if cl == WALL_CLASS or cl == GATE_CLASS then
                D.walls[#D.walls + 1] = t; D.alive[id] = true
            elseif cl ~= FARM_CLASS and not T.TC_PARTS[ty] and r.Built[i] then
                t.r = (ty == 109 or ty == 82 or ty == 84 or ty == 49 or ty == 209) and 2.0 or (cl == TOWER_CLASS and 0.5 or 1.5)
                D.bld[#D.bld + 1] = t; D.alive[id] = true
                D.n_bld = D.n_bld + 1
                if ty == 109 then D.tc = true end
                if ECO[ty] then D.eco[#D.eco + 1] = t end
                if DEFENCE[ty] or cl == TOWER_CLASS then D.def[#D.def + 1] = t end
            end
        elseif T.is_army(r, i) then
            D.units[#D.units + 1] = t; D.alive[id] = true
        end
    end
    return D
end

local function nearest(list, x, y, load, skip)
    local best, bd = nil, 1e18
    for _, t in ipairs(list) do
        if t.id ~= skip then
            local dx, dy = t.x - x, t.y - y
            local d = dx * dx + dy * dy + (load and (load[t.id] or 0) * 12 or 0)
            if d < bd then best, bd = t, d end
        end
    end
    return best, bd
end

-- orders[id] = { t = target id, x, y (where it was), at (when it last moved), stall, kind }
T.orders = {}
function T.reset() T.orders = {} end

-- One tick of the attacker's troops. Returns the number of troops alive.
function T.attack_tick(attacker, D, now, map_tiles)
    local r = Game.UnitsFlat(attacker)
    local orders = T.orders
    local load = {}
    for i = 1, r.N do
        local o = orders[r.Id[i]]
        if o and o.t and not o.unit then load[o.t] = (load[o.t] or 0) + 1 end
    end
    local attack = {}      -- target id -> list of unit ids (sent together)
    local attack_order = {}
    local moves = {}
    local seen = {}
    local n = 0
    local cxs, cys, cn = 0, 0, 0
    for i = 1, r.N do
        if T.is_army(r, i) and T.ROLE[r.Type[i]] ~= "monk" then
            cxs, cys, cn = cxs + r.X[i], cys + r.Y[i], cn + 1
        end
    end
    for i = 1, r.N do
        if T.is_army(r, i) then
            n = n + 1
            local id, x, y, ty = r.Id[i], r.X[i], r.Y[i], r.Type[i]
            seen[id] = true
            local role = T.ROLE[ty] or "melee"
            local o = orders[id]
            local want, target_unit = nil, false
            -- is the current order still good?
            local need = (o == nil) or (o.t and not D.alive[o.t])
            if not need and o then
                local dx, dy = x - o.x, y - o.y
                if dx * dx + dy * dy > 0.16 then
                    o.x, o.y, o.at = x, y, now                 -- it moves: fine
                elseif now - o.at >= 4 and not o.in_range then
                    need = true; o.stall = (o.stall or 0) + 1  -- stuck (a wall, a crowd)
                elseif now - o.at >= 12 then
                    need = true                                -- refresh now and then
                end
                -- melee and archers turn on a defender that comes close
                if not need and not o.unit and (role == "melee" or role == "raider" or role == "tank" and #D.def == 0) then
                    local u, d2 = nearest(D.units, x, y)
                    if u and d2 < 20 then need = true end
                end
            end
            if need then
                local stall = o and o.stall or 0
                if role == "breaker" then
                    want = nearest(D.walls, x, y) or nearest(D.bld, x, y)
                elseif role == "monk" then
                    local u, d2 = nearest(D.units, x, y)
                    if u and d2 < 144 then want, target_unit = u, true
                    elseif cn > 0 then
                        moves[#moves + 1] = { id, cxs / cn, cys / cn }
                    end
                elseif role == "ram" then
                    want = nearest(D.bld, x, y, load, stall > 0 and o.t or nil)
                elseif role == "siege" or role == "treb" or role == "tank" then
                    want = nearest(#D.def > 0 and D.def or D.bld, x, y, load, stall > 0 and o.t or nil)
                else
                    local u, d2 = nearest(D.units, x, y)
                    if u and d2 < 25 and role ~= "raider" then want, target_unit = u, true
                    else
                        local list = (role == "raider" and #D.eco > 0) and D.eco or D.bld
                        want = nearest(list, x, y, load, stall > 0 and o.t or nil)
                    end
                end
                -- stuck: break through the wall piece in the way (right away when one is close,
                -- else after a second stall; the game does not path through walls on its own)
                if stall >= 1 and #D.walls > 0 and role ~= "monk" then
                    local w, d2 = nearest(D.walls, x, y)
                    if w and (d2 < 9 or (stall >= 2 and d2 < 100)) then want, target_unit = w, false end
                end
                if not want and role ~= "monk" then
                    want, target_unit = nearest(D.units, x, y), true
                end
                if want then
                    local dx, dy = want.x - x, want.y - y
                    local reach = range_of(r, i) + (want.r or 0.5) + 0.6
                    orders[id] = { t = want.id, x = x, y = y, at = now, stall = (stall >= 2) and 0 or stall,
                                   unit = target_unit, in_range = (dx * dx + dy * dy <= reach * reach) }
                    if not attack[want.id] then attack[want.id] = {}; attack_order[#attack_order + 1] = want.id end
                    local list = attack[want.id]
                    list[#list + 1] = id
                    if not target_unit then load[want.id] = (load[want.id] or 0) + 1 end
                else
                    orders[id] = { x = x, y = y, at = now, stall = 0 }
                end
            elseif o and o.t then
                -- keep in_range current: a unit standing still in range is working, not stuck
                local t = nil
                for _, list in ipairs({ D.bld, D.walls, D.units }) do
                    if not t then for _, c in ipairs(list) do if c.id == o.t then t = c; break end end end
                end
                if t then
                    local dx, dy = t.x - x, t.y - y
                    local reach = range_of(r, i) + (t.r or 0.5) + 0.6
                    o.in_range = dx * dx + dy * dy <= reach * reach
                end
            end
        end
    end
    for _, tid in ipairs(attack_order) do Game.AttackMany(attack[tid], tid) end
    for _, m in ipairs(moves) do
        local mx = math.max(2, math.min(map_tiles - 3, m[2]))
        local my = math.max(2, math.min(map_tiles - 3, m[3]))
        Game.MoveMany(m[1], mx, my)
    end
    -- forget the dead (ids are numbers: the order of this walk does not matter)
    for id in pairs(orders) do if not seen[id] then orders[id] = nil end end
    return n
end

-- The defenders stay at their posts and only fight troops that come into the village.
T.home = {}
function T.guard_tick(defender, attacker, vil, now)
    local cx, cy = vil.cx, vil.cy
    local R = math.max(vil.hx or 8, vil.hy or 8)
    local r = Game.UnitsFlat(defender, { Buildings = false })
    local a = Game.UnitsFlat(attacker)
    local threats = {}
    for i = 1, a.N do
        if T.is_army(a, i) then
            local dx, dy = a.X[i] - cx, a.Y[i] - cy
            if math.abs(dx) <= R + 5 and math.abs(dy) <= R + 5 then threats[#threats + 1] = { id = a.Id[i], x = a.X[i], y = a.Y[i] } end
        end
    end
    local attack, order = {}, {}
    local alive = {}
    for i = 1, r.N do
        if T.is_army(r, i) then
            local id, x, y = r.Id[i], r.X[i], r.Y[i]
            alive[id] = true
            local h = T.home[id]
            if not h then h = { x = x, y = y }; T.home[id] = h end
            local out = math.abs(x - cx) > R + 3 or math.abs(y - cy) > R + 3
            local t, d2 = nearest(threats, x, y)
            if t and d2 <= 100 and not out then
                if h.t ~= t.id or now - (h.at or 0) >= 3 then
                    h.t, h.at = t.id, now
                    if not attack[t.id] then attack[t.id] = {}; order[#order + 1] = t.id end
                    local l = attack[t.id]; l[#l + 1] = id
                end
            else
                local dx, dy = x - h.x, y - h.y
                if (dx * dx + dy * dy > 4) and (h.t ~= -1 or now - (h.at or 0) >= 4) then
                    h.t, h.at = -1, now
                    Game.MoveMany(id, h.x, h.y)
                end
            end
        end
    end
    for _, tid in ipairs(order) do Game.AttackMany(attack[tid], tid) end
    for id in pairs(T.home) do if not alive[id] then T.home[id] = nil end end
end

return T
