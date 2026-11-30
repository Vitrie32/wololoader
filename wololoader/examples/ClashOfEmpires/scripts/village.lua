-- Clash of Empires: the defender's village (require("village")).
--
-- Works on a tile grid, like the game: a building of size s (s x s tiles) with its top-left tile at
-- (x0, y0) stands at (x0 + s/2, y0 + s/2), so 4x4 / 2x2 buildings sit on whole numbers and 3x3 / 1x1
-- ones on .5 (the old place() rule). Every tile a building, wall, gate or walkway takes is recorded,
-- so nothing overlaps, and trees, mines and cliffs (Gaia objects) are avoided.
--
-- Layout, Clash of Clans style: the Town Center in the middle, the defences (towers, Castles) on the
-- walls and spread around it, the other buildings inside a walled compound with a one-tile walkway
-- around each, and the "collectors" (Mill with farms, Lumber Camp, Mining Camp, more houses) in the
-- suburbs outside the walls. The compound grows with what it must hold.
--
-- Deterministic: the random numbers come from an LCG seeded from the level and the map (the Gaia
-- objects are the same on every machine), only arrays are walked (no pairs() over string keys), and
-- nothing is read back from objects created here (creates are commands that land later).

local V = {}

-- Footprint in tiles (dat size_radius * 2, checked with tools/datfile.py on empires2_x2_p1.dat)
V.SIZE = {
    [109] = 4, [82] = 4, [84] = 4, [49] = 4, [209] = 4,
    [104] = 3, [12] = 3, [87] = 3, [101] = 3, [103] = 3, [50] = 3,
    [68] = 2, [70] = 2, [562] = 2, [584] = 2,
    [79] = 1, [234] = 1, [235] = 1, [236] = 1,
}
local NAME = {
    [109] = "Town Center", [82] = "Castle", [84] = "Market", [49] = "Siege Workshop", [209] = "University",
    [104] = "Monastery", [12] = "Barracks", [87] = "Archery Range", [101] = "Stable", [103] = "Blacksmith",
    [68] = "Mill", [70] = "House", [562] = "Lumber Camp", [584] = "Mining Camp",
}
V.NAME = NAME

-- Gaia objects that do not block a building: animals walk away (prey, predators, livestock, birds)
local MOBILE_CLASS = { [9] = true, [10] = true, [11] = true, [58] = true, [1] = true, [30] = true }
local TREE_CLASS = 15
local GOLD, STONE = 66, 102

-- ---------------------------------------------------------------------------------------------
local rng = 1
local function rnd()
    rng = (rng * 1103515245 + 12345) & 0x7fffffff
    return rng / 2147483648
end
local function rint(a, b) return a + math.floor(rnd() * (b - a + 1)) end
local function key(x, y) return y * 1024 + x end

-- What a level brings. diff: 0.85 (Easy) .. 1.15 (Hard) scales the defenders.
function V.plan(l, diff)
    local P = { inner = {}, outer = {}, towers = {} }
    if l >= 9 then P.wall = 155 elseif l >= 5 then P.wall = 117 elseif l >= 2 then P.wall = 72 end  -- level 1: open
    if P.wall == 72 then P.gate_ns, P.gate_we = 789, 793          -- Palisade Gate (along X / along Y)
    elseif P.wall == 117 then P.gate_ns, P.gate_we = 64, 88         -- Stone Gate
    elseif P.wall == 155 then P.gate_ns, P.gate_we = 63, 85 end     -- Fortified Gate
    P.gates = (l <= 3) and 1 or (l <= 9) and 2 or 3
    P.keep_wall = l >= 10                                           -- inner wall around the Town Center

    local inner = P.inner
    if l >= 7 then inner[#inner + 1] = 82 end                       -- Castle
    if l >= 12 then inner[#inner + 1] = 82 end
    if l >= 6 then inner[#inner + 1] = 84 end                       -- Market
    if l >= 8 then inner[#inner + 1] = 209 end                      -- University
    if l >= 9 then inner[#inner + 1] = 49 end                       -- Siege Workshop
    if l >= 2 then inner[#inner + 1] = 12 end                       -- Barracks
    if l >= 3 then inner[#inner + 1] = 87 end                       -- Archery Range
    if l >= 4 then inner[#inner + 1] = 103 end                      -- Blacksmith
    if l >= 5 then inner[#inner + 1] = 101 end                      -- Stable
    if l >= 7 then inner[#inner + 1] = 104 end                      -- Monastery
    local houses = math.min(8, 2 + l // 2)
    for h = 1, houses do
        if h <= 2 then inner[#inner + 1] = 70 else P.outer[#P.outer + 1] = 70 end
    end
    if l >= 2 then P.outer[#P.outer + 1] = 562 end                  -- Lumber Camp
    if l >= 4 then P.outer[#P.outer + 1] = 584 end                  -- Mining Camp
    P.farms = math.min(6, 2 + l // 3)

    local nt = math.min(7, 1 + l // 2)
    for i = 1, nt do
        local t = (l <= 4) and 79 or (l <= 8) and 234 or 235
        if l >= 12 and i % 2 == 0 then t = 236 end                  -- Bombard Towers in the late levels
        P.towers[i] = t
    end
    P.defenders = math.max(1, math.min(12, math.floor((2 + l * 0.7) * (diff or 1) + 0.5)))
    return P
end

-- ---------------------------------------------------------------------------------------------
-- The grid
-- ---------------------------------------------------------------------------------------------
local G   -- { occ = {}, bld = {}, res = {}, map = n }

local function blocked(x, y)
    if x < 2 or y < 2 or x > G.map - 3 or y > G.map - 3 then return true end
    local k = key(x, y)
    return G.occ[k] or G.bld[k] or G.res[k]
end

-- Gaia objects near the village: trees block their tile, everything else (mines, cliffs, rocks)
-- a 3x3 square around it. Also remembers trees and mines for the camps.
local function scan_gaia(cx, cy, R)
    G.occ, G.trees, G.mines = {}, {}, {}
    local r = Game.UnitsFlat and Game.UnitsFlat(0) or nil
    if not r then return 0 end
    local hash = 0
    for i = 1, r.N do
        local x, y = r.X[i], r.Y[i]
        if i <= 400 then hash = (hash * 31 + math.floor(x * 7) + math.floor(y * 13)) & 0xffffff end
        if math.abs(x - cx) <= R and math.abs(y - cy) <= R and not MOBILE_CLASS[r.Class[i]] then
            local tx, ty = math.floor(x), math.floor(y)
            if r.Class[i] == TREE_CLASS then
                G.occ[key(tx, ty)] = true
                G.trees[#G.trees + 1] = { tx, ty }
            else
                for dy = -1, 1 do for dx = -1, 1 do G.occ[key(tx + dx, ty + dy)] = true end end
                if r.Type[i] == GOLD or r.Type[i] == STONE then G.mines[#G.mines + 1] = { tx, ty } end
            end
        end
    end
    return hash
end

-- Can a size-s building have its top-left tile at (x0, y0)? opt.zone "in" keeps it inside the
-- walls with a walkway, "out" outside the walls; opt.margin keeps one free tile to other buildings.
local function fits(x0, y0, s, opt)
    local C = G.c
    if opt.zone == "in" then
        if x0 < C.x - C.hx + 2 or y0 < C.y - C.hy + 2 or x0 + s - 1 > C.x + C.hx - 2 or y0 + s - 1 > C.y + C.hy - 2 then
            return false
        end
    elseif opt.zone == "out" then
        if x0 + s - 1 >= C.x - C.hx - 1 and x0 <= C.x + C.hx + 1 and y0 + s - 1 >= C.y - C.hy - 1 and y0 <= C.y + C.hy + 1 then
            return false
        end
    end
    for y = y0, y0 + s - 1 do
        for x = x0, x0 + s - 1 do
            if blocked(x, y) then return false end
        end
    end
    if opt.margin then
        for y = y0 - 1, y0 + s do
            for x = x0 - 1, x0 + s do
                if (y == y0 - 1 or y == y0 + s or x == x0 - 1 or x == x0 + s) and G.bld[key(x, y)] then return false end
            end
        end
    end
    return true
end

local function take(id, x0, y0, s, list, tag)
    for y = y0, y0 + s - 1 do
        for x = x0, x0 + s - 1 do G.bld[key(x, y)] = tag or id end
    end
    list[#list + 1] = { id = id, x = x0 + s / 2, y = y0 + s / 2, s = s }
end

-- Nearest fitting spot to the point (px, py), searching square rings outwards.
local function spiral(id, px, py, maxr, opt, list)
    local s = V.SIZE[id] or 2
    local bx, by = math.floor(px - s / 2 + 0.5), math.floor(py - s / 2 + 0.5)
    for r = 0, maxr do
        for dy = -r, r do
            local step = (dy == -r or dy == r) and 1 or 2 * r
            for dx = -r, r, math.max(1, step) do
                if fits(bx + dx, by + dy, s, opt) then
                    take(id, bx + dx, by + dy, s, list)
                    return list[#list]
                end
            end
        end
    end
    return nil
end

-- ---------------------------------------------------------------------------------------------
-- Building the plan
-- ---------------------------------------------------------------------------------------------
-- ctx: { level, map_tiles, diff, seed_extra }. Returns the village:
-- { cx, cy, hx, hy, walls = {{x, y}}, gates = {{id, x, y}}, buildings = {{id, x, y, s}},
--   farms = {...}, towers = {...}, posts = {{x, y}}, wall = id, style = n, plan = P }
function V.generate(ctx)
    local l, M = ctx.level, ctx.map_tiles
    local P = V.plan(l, ctx.diff)
    G = { bld = {}, res = {}, map = M }

    -- compound size from what must stand inside (footprint + walkway), at least 6 tiles out
    local area = 25 + #P.towers * 4
    for _, id in ipairs(P.inner) do area = area + (V.SIZE[id] + 1) ^ 2 end
    local H = math.max(6, math.ceil((math.sqrt(area * 1.7) + 3) / 2))

    local hash = scan_gaia(M // 2, M // 2, H + 30)
    rng = (l * 7919 + M * 31 + hash * 17 + (ctx.seed_extra or 0) * 104729 + 29) & 0x7fffffff
    for _ = 1, 3 do rnd() end
    local style = rint(1, 3)               -- 1 corner towers, 2 gatehouses, 3 spread out
    local d = rint(-1, 1)
    local hx, hy = H + d, H - d

    -- centre: the clearest spot near the middle of the map (fewest blocked tiles in the compound)
    local best, bx, by = 1e9, M // 2, M // 2
    local off = { { 0, 0 }, { 3, 0 }, { -3, 0 }, { 0, 3 }, { 0, -3 }, { 3, 3 }, { -3, -3 }, { 3, -3 }, { -3, 3 } }
    for _, o in ipairs(off) do
        local cx, cy = M // 2 + o[1], M // 2 + o[2]
        local n = 0
        for y = cy - hy - 1, cy + hy + 1 do
            for x = cx - hx - 1, cx + hx + 1 do
                if G.occ[key(x, y)] then n = n + 1 end
            end
        end
        if o[1] ~= 0 or o[2] ~= 0 then n = n + 0.5 end   -- the exact middle wins a tie
        if n < best then best, bx, by = n, cx, cy end
    end
    local cx = math.max(hx + 12, math.min(M - hx - 12, bx))
    local cy = math.max(hy + 12, math.min(M - hy - 12, by))
    G.c = { x = cx, y = cy, hx = hx, hy = hy }

    local vil = { cx = cx, cy = cy, hx = hx, hy = hy, walls = {}, gates = {}, buildings = {}, farms = {},
                  towers = {}, posts = {}, wall = P.wall, style = style, plan = P }

    -- 1. the wall ring and its gates (tiles first, objects created at the end)
    local ring = {}           -- array of { x, y } in a fixed order
    local on_ring = {}
    local function add_ring(x, y)
        local k = key(x, y)
        if not on_ring[k] then on_ring[k] = #ring + 1; ring[#ring + 1] = { x, y } end
    end
    for x = cx - hx, cx + hx do add_ring(x, cy - hy) end
    for y = cy - hy + 1, cy + hy do add_ring(cx + hx, y) end
    for x = cx + hx - 1, cx - hx, -1 do add_ring(x, cy + hy) end
    for y = cy + hy - 1, cy - hy + 1, -1 do add_ring(cx - hx, y) end
    for _, t in ipairs(ring) do G.res[key(t[1], t[2])] = true end

    local gate_tiles = {}
    if P.wall then
        local sides = { "N", "E", "S", "W" }
        local first = rint(1, 4)
        local order = { first, ((first + 1) % 4) + 1, (first % 4) + 1, ((first + 2) % 4) + 1 }  -- 1st, opposite, next, ...
        for gi = 1, P.gates do
            local side = sides[order[gi]]
            local along_x = (side == "N" or side == "S")
            local h = along_x and hx or hy
            local c = along_x and cx or cy
            local fixed = (side == "N") and (cy - hy) or (side == "S") and (cy + hy) or (side == "W") and (cx - hx) or (cx + hx)
            -- gate tiles g-2..g+1 along the side; try offsets from the middle outwards, clear of trees
            local tries = {}
            local mid = c + rint(-2, 2)
            for k = 0, h do tries[#tries + 1] = mid + k; if k > 0 then tries[#tries + 1] = mid - k end end
            for _, g in ipairs(tries) do
                if g - 2 >= c - h + 2 and g + 1 <= c + h - 2 then
                    local clear = true
                    for a = -2, 1 do
                        for depth = -2, 2 do
                            local x, y
                            if along_x then x, y = g + a, fixed + depth else x, y = fixed + depth, g + a end
                            if G.occ[key(x, y)] then clear = false end
                        end
                    end
                    if clear then
                        for a = -2, 1 do
                            for depth = -2, 2 do
                                local x, y
                                if along_x then x, y = g + a, fixed + depth else x, y = fixed + depth, g + a end
                                G.res[key(x, y)] = true            -- walkway through the gate stays free
                                if depth == 0 then gate_tiles[key(x, y)] = true end
                            end
                        end
                        if along_x then
                            vil.gates[#vil.gates + 1] = { id = P.gate_ns, x = g, y = fixed + 0.5, side = side }
                        else
                            vil.gates[#vil.gates + 1] = { id = P.gate_we, x = fixed + 0.5, y = g, side = side }
                        end
                        break
                    end
                end
            end
        end
    end

    -- 2. Town Center in the middle, inner wall around it in the late levels
    take(109, cx - 2, cy - 2, 4, vil.buildings)
    if P.keep_wall and P.wall then
        local kr = 4                     -- TC tiles cx-2..cx+1; one tile walkway, then the wall
        local gside = rint(1, 4)
        for y = cy - kr, cy + kr - 1 do
            for x = cx - kr, cx + kr - 1 do
                if x == cx - kr or x == cx + kr - 1 or y == cy - kr or y == cy + kr - 1 then
                    local opening = (gside == 1 and y == cy - kr and (x == cx - 1 or x == cx)) or
                                    (gside == 2 and x == cx + kr - 1 and (y == cy - 1 or y == cy)) or
                                    (gside == 3 and y == cy + kr - 1 and (x == cx - 1 or x == cx)) or
                                    (gside == 4 and x == cx - kr and (y == cy - 1 or y == cy))
                    G.bld[key(x, y)] = opening and "path" or "keep"
                    if not opening and not G.occ[key(x, y)] then vil.walls[#vil.walls + 1] = { x + 0.5, y + 0.5 } end
                elseif not G.bld[key(x, y)] then
                    G.res[key(x, y)] = true
                end
            end
        end
        -- the walkway out of the keep's opening
        for k = 1, 2 do
            local ox = (gside == 2) and (cx + kr - 1 + k) or (gside == 4) and (cx - kr - k) or nil
            local oy = (gside == 1) and (cy - kr - k) or (gside == 3) and (cy + kr - 1 + k) or nil
            for a = -1, 0 do
                if ox then G.res[key(ox, cy + a)] = true else G.res[key(cx + a, oy)] = true end
            end
        end
    end

    -- 3. towers: on the wall (corners or beside the gates) or spread inside
    local tower_spots = {}
    local function add_spot(x, y)
        if not gate_tiles[key(x, y)] and not G.occ[key(x, y)] then tower_spots[#tower_spots + 1] = { x, y } end
    end
    if P.wall and style == 1 then
        add_spot(cx - hx, cy - hy); add_spot(cx + hx, cy + hy); add_spot(cx + hx, cy - hy); add_spot(cx - hx, cy + hy)
    elseif P.wall and style == 2 then
        for _, g in ipairs(vil.gates) do
            if g.side == "N" or g.side == "S" then
                local wy = math.floor(g.y); add_spot(g.x - 3, wy); add_spot(g.x + 2, wy)
            else
                local wx = math.floor(g.x); add_spot(wx, g.y - 3); add_spot(wx, g.y + 2)
            end
        end
    end
    local placed_t = {}
    local function tower_ok(x, y, need)
        for _, t in ipairs(placed_t) do
            local dx, dy = t[1] - x, t[2] - y
            if dx * dx + dy * dy < need * need then return false end
        end
        return true
    end
    for _, id in ipairs(P.towers) do
        local spot = nil
        while #tower_spots > 0 and not spot do
            local t = table.remove(tower_spots, 1)
            if tower_ok(t[1], t[2], 3) then spot = t end
        end
        if not spot then
            -- spread: the inside tile next to the walkway farthest from the other towers (sampled)
            local bestd, bt = -1, nil
            for _ = 1, 48 do
                local x, y
                if rnd() < 0.5 then
                    x = rint(cx - hx + 2, cx + hx - 2); y = (rnd() < 0.5) and (cy - hy + 2) or (cy + hy - 2)
                else
                    y = rint(cy - hy + 2, cy + hy - 2); x = (rnd() < 0.5) and (cx - hx + 2) or (cx + hx - 2)
                end
                if not P.wall then  -- no walls (level 1): close to the Town Center instead
                    x = cx + rint(-4, 3); y = cy + rint(-4, 3)
                end
                if fits(x, y, 1, { margin = true }) then
                    local dmin = 1e9
                    for _, t in ipairs(placed_t) do
                        local dx, dy = t[1] - x, t[2] - y
                        dmin = math.min(dmin, dx * dx + dy * dy)
                    end
                    if dmin > bestd then bestd, bt = dmin, { x, y } end
                end
            end
            spot = bt
        end
        if spot then
            local x, y = spot[1], spot[2]
            G.res[key(x, y)] = nil
            on_ring[key(x, y)] = on_ring[key(x, y)] and -1 or nil      -- a tower on the wall replaces that piece
            take(id, x, y, 1, vil.towers)
            placed_t[#placed_t + 1] = { x, y }
        end
    end

    -- 4. the other buildings inside, biggest first, at random spots with a walkway around each
    table.sort(P.inner, function(a, b)
        if V.SIZE[a] ~= V.SIZE[b] then return V.SIZE[a] > V.SIZE[b] end
        return a < b
    end)
    local cand = {}
    for y = cy - hy + 2, cy + hy - 2 do
        for x = cx - hx + 2, cx + hx - 2 do cand[#cand + 1] = { x, y } end
    end
    for i = #cand, 2, -1 do local j = rint(1, i); cand[i], cand[j] = cand[j], cand[i] end
    local leftover = {}
    for _, id in ipairs(P.inner) do
        local s = V.SIZE[id]
        local done = false
        for _, c in ipairs(cand) do
            if fits(c[1], c[2], s, { zone = "in", margin = true }) then
                take(id, c[1], c[2], s, vil.buildings)
                done = true
                break
            end
        end
        if not done then leftover[#leftover + 1] = id end
    end

    -- 5. the suburbs: Mill with farms, camps by the trees and mines, houses, anything that did not fit
    local function out_point(ang, dist)
        return cx + math.cos(ang) * (hx + dist), cy + math.sin(ang) * (hy + dist)
    end
    local mill_ang = rnd() * 2 * math.pi
    local mx, my = out_point(mill_ang, 6)
    local mill = spiral(68, mx, my, 8, { zone = "out", margin = true }, vil.buildings)
    if mill then
        -- farms next to the Mill and to each other (no walkway between them, like the game's own)
        for _ = 1, P.farms do
            local f = spiral(50, mill.x + math.cos(mill_ang) * 2.5, mill.y + math.sin(mill_ang) * 2.5, 6,
                             { zone = "out", margin = false }, vil.farms)
            if not f then break end
        end
    end
    local function nearest_of(list, px, py, maxd)
        local bd, b = maxd * maxd, nil
        for _, t in ipairs(list) do
            local dx, dy = t[1] - px, t[2] - py
            local d2 = dx * dx + dy * dy
            if d2 < bd and (math.abs(t[1] - cx) > hx + 3 or math.abs(t[2] - cy) > hy + 3) then bd, b = d2, t end
        end
        return b
    end
    for _, id in ipairs(P.outer) do
        local px, py = out_point(rnd() * 2 * math.pi, 4 + rnd() * 4)
        if id == 562 then
            local t = nearest_of(G.trees, cx, cy, hx + 22)
            if t then px, py = t[1] + (cx - t[1]) * 0.12, t[2] + (cy - t[2]) * 0.12 end
        elseif id == 584 then
            local t = nearest_of(G.mines, cx, cy, hx + 26)
            if t then px, py = t[1] + (cx - t[1]) * 0.12, t[2] + (cy - t[2]) * 0.12 end
        end
        spiral(id, px, py, 10, { zone = "out", margin = true }, vil.buildings)
    end
    for _, id in ipairs(leftover) do
        local px, py = out_point(rnd() * 2 * math.pi, 5)
        spiral(id, px, py, 12, { zone = "out", margin = true }, vil.buildings)
    end

    -- 6. walls: every ring tile that is not a gate, a tower or a tree
    if P.wall then
        for _, t in ipairs(ring) do
            local k = key(t[1], t[2])
            if on_ring[k] and on_ring[k] > 0 and not gate_tiles[k] and not G.occ[k] then
                vil.walls[#vil.walls + 1] = { t[1] + 0.5, t[2] + 0.5 }
            end
        end
    end

    -- 7. guard posts for the defenders: free tiles inside, near the Town Center and the gates
    local posts = {}
    for _, c in ipairs(cand) do
        if #posts >= P.defenders then break end
        local k = key(c[1], c[2])
        if not G.bld[k] and not G.occ[k] then posts[#posts + 1] = { c[1] + 0.5, c[2] + 0.5 } end
    end
    vil.posts = posts
    return vil
end

-- Creates everything for player p. create(p, id, x, y) sends one create (safe_create of main.lua);
-- CreateUnits batches when available. Returns the number of non-wall buildings made.
function V.spawn(p, vil, create)
    local function many(id, pts)
        if #pts == 0 then return end
        if p.CreateUnits then
            local flat = {}
            for _, t in ipairs(pts) do flat[#flat + 1] = t[1]; flat[#flat + 1] = t[2] end
            local ok = pcall(p.CreateUnits, p, id, flat)
            if ok then return end
        end
        for _, t in ipairs(pts) do create(p, id, t[1], t[2]) end
    end
    if vil.wall then many(vil.wall, vil.walls) end
    for _, g in ipairs(vil.gates) do create(p, g.id, g.x, g.y) end
    for _, b in ipairs(vil.buildings) do create(p, b.id, b.x, b.y) end
    for _, b in ipairs(vil.towers) do create(p, b.id, b.x, b.y) end
    local fpts = {}
    for _, f in ipairs(vil.farms) do fpts[#fpts + 1] = { f.x, f.y } end
    many(50, fpts)
    return #vil.buildings + #vil.towers
end

return V
