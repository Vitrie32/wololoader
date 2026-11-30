-- Napoleonic Wars: the military camp every side starts with, and the war chest (income).
--
-- mod.json "player_start": "nothing" removes the Town Center, villagers and scout the random map
-- gave each player before the first frame; Game.StartPosition(p) says where the Town Center stood.
-- The camp is built there, facing the enemy:
--   Headquarters = a Castle (it houses the War Office on its page 2, and its 20 population),
--   Barracks, Stable and Siege Workshop ("artillery park") to recruit, officers' tents (pavilions)
--   and soldiers' tents (yurts), supply wagons and hay (Gaia props), and a palisade line in front
--   with a gap in the middle.
-- There are no villagers, so the camp has no economy: the war chest pays every 10 s, a base
-- amount plus more for every objective the side holds (NW.income), and the camp gives housing
-- for a big army (resource 4, population headroom).
-- All of it are game commands sent at the start (CreateUnit / AddResource): every machine sees
-- the same camp. Unit ids checked in empires2_x2_p1.dat (civ 1): 82 Castle, 12 Barracks,
-- 101 Stable, 49 Siege Workshop, 624/625/626 Pavilions (type 80), 712..715 Yurts (type 80),
-- 72 Palisade Wall, 857 Hay Stack and 858 Broken Cart (Gaia scenery, type 10).
return function(NW)
    local K = {}
    NW.camp = K

    K.HQ = 82
    K.CAMP = {
        -- { unit, along (to the right), forward (towards the enemy), clear radius for the spot }
        { 82, 0, 0, 2 },          -- headquarters
        { 12, 7, 1, 2 },          -- barracks
        { 101, -7, 1, 2 },        -- stable
        { 49, 0, -7, 2 },         -- siege workshop: the artillery park behind
        { 624, 5, -5, 1 }, { 624, -5, -5, 1 },                -- officers' pavilions
        { 626, 9, -3, 0 }, { 625, -9, -3, 0 },
        { 712, 3, -12, 1 }, { 713, -3, -12, 1 }, { 714, 8, -10, 1 }, { 715, -8, -10, 1 },   -- tents
    }
    K.PROPS = { { 858, 3, -3 }, { 858, -3, -3 }, { 857, 4, -6 }, { 857, -4, -6 }, { 858, 0, -15 } }
    K.HOUSING = 150
    K.PALISADE = 72

    -- direction from (x, y) to the nearest enemy start (or the map middle)
    function K.facing(p, x, y)
        local best, bd
        for _, q in ipairs(NW.players) do
            if q.Id ~= p.Id and p:IsEnemy(q) then
                local s = NW.start_of[q.Id]
                if s then
                    local d = (s[1] - x) ^ 2 + (s[2] - y) ^ 2
                    if not bd or d < bd then best, bd = s, d end
                end
            end
        end
        local m = NW.map_size() / 2
        local tx, ty = best and best[1] or m, best and best[2] or m
        local dx, dy = tx - x, ty - y
        local len = math.sqrt(dx * dx + dy * dy)
        if len < 1 then return 1, 0 end
        return dx / len, dy / len
    end

    function K.build(p, sx, sy)
        local fx, fy = K.facing(p, sx, sy)
        local px, py = -fy, fx
        local T = NW.T
        local hq = nil
        for _, b in ipairs(K.CAMP) do
            local x, y = sx + px * b[2] + fx * b[3], sy + py * b[2] + fy * b[3]
            local ox, oy = T.spot(x, y, b[4], 8)
            if ox then
                local ok, err = pcall(p.CreateUnit, p, b[1], ox, oy)
                if not ok then print("NW: camp " .. b[1] .. " failed: " .. tostring(err)) end
                if b[1] == K.HQ then hq = { ox, oy } end
            end
        end
        local gaia = Game.Player(0)
        for _, b in ipairs(K.PROPS) do
            local ox, oy = T.spot(sx + px * b[2] + fx * b[3], sy + py * b[2] + fy * b[3], 0, 4)
            if ox then pcall(gaia.CreateUnit, gaia, b[1], ox, oy, { Capturable = false }) end
        end
        -- palisade in front, 12 tiles wide, with a 3-tile gap in the middle
        local coords = {}
        for k = -6, 6 do
            if math.abs(k) > 1 then
                local x, y = sx + px * k + fx * 6, sy + py * k + fy * 6
                if T.good(x, y, 0) then coords[#coords + 1] = math.floor(x) + 0.5; coords[#coords + 1] = math.floor(y) + 0.5 end
            end
        end
        if #coords > 0 then pcall(p.CreateUnits, p, K.PALISADE, coords) end
        p:AddResource(4, K.HOUSING)
        return hq or { sx, sy }, fx, fy
    end

    -- The war chest: every 10 s, per player. Base pay plus per held objective (the middle one
    -- counts double, like its Victory Points). All machines compute the same; the owner's machine
    -- sends each AddResource.
    K.BASE = { food = 30, wood = 10, gold = 20 }
    K.PER_OBJ = { food = 20, wood = 6, gold = 16 }
    function K.income()
        local held = {}
        for _, o in ipairs(NW.objs) do
            if o.team then held[o.team] = (held[o.team] or 0) + o.value end
        end
        for _, p in ipairs(NW.players) do
            local n = held[NW.team_of[p.Id]] or 0
            p:AddFood(K.BASE.food + K.PER_OBJ.food * n)
            p:AddWood(K.BASE.wood + K.PER_OBJ.wood * n)
            p:AddGold(K.BASE.gold + K.PER_OBJ.gold * n)
        end
    end
end
