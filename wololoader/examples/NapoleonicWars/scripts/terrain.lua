-- Napoleonic Wars: where things can stand. Objectives and camp buildings must be on dry land
-- that the armies can walk to: not water, not forest, not a cliff or a tree, and in the same land
-- area as the players' start positions (a lake island would be "land" but nobody could reach it).
--
-- Uses Game.TerrainGrid() (Wololoader 0.7.5: the terrain id of every tile) once per match, a
-- flood fill over the walkable tiles from the start positions, and Game.FreeSpot for objects.
-- Everything here only reads the map, which is the same on every machine: the answers are the
-- same everywhere (multiplayer safe).
return function(NW)
    local T = {}
    NW.T = T

    -- Terrain ids (empires2_x2_p1.dat, checked with tools/datfile.py 2026-11-29): land units cannot
    -- enter 1, 15, 22, 23, 47, 57, 58, 95..99 (the Hand Cannoneer's terrain restriction, also the
    -- Bombard Cannon's and the cavalry's). Forest terrains (trees on them): 10, 13, 17..21, 48..50,
    -- 55, 56. Shallows (4, 59) can be walked on but nothing should stand there.
    T.WATER = { [1] = true, [15] = true, [22] = true, [23] = true, [47] = true, [57] = true, [58] = true,
                [95] = true, [96] = true, [97] = true, [98] = true, [99] = true }
    T.FOREST = { [10] = true, [13] = true, [17] = true, [18] = true, [19] = true, [20] = true, [21] = true,
                 [48] = true, [49] = true, [50] = true, [55] = true, [56] = true }
    T.SHALLOW = { [4] = true, [59] = true, [54] = true }

    -- Read the grid and flood the walkable land from the start positions. reach[i] = area number
    -- (1 = the area most players start in); i = y * w + x + 1.
    function T.load(starts)
        T.grid, T.reach, T.main = nil, nil, nil
        if not Game.TerrainGrid then return false end
        local g = Game.TerrainGrid()
        if not g then return false end
        T.grid = g
        local w, h, ter = g.W, g.H, g.Terrain
        local walk = {}
        for i = 1, w * h do
            local t = ter:byte(i)
            walk[i] = not T.WATER[t] and not T.FOREST[t]
        end
        T.walk = walk
        local area, n = {}, 0
        local count = {}
        local function fill(sx, sy)
            local s = sy * w + sx + 1
            if not walk[s] or area[s] then return area[s] end
            n = n + 1
            local queue, head = { s }, 1
            area[s] = n
            while head <= #queue do
                local i = queue[head]; head = head + 1
                local x, y = (i - 1) % w, (i - 1) // w
                if x > 0 then local j = i - 1 if walk[j] and not area[j] then area[j] = n; queue[#queue + 1] = j end end
                if x < w - 1 then local j = i + 1 if walk[j] and not area[j] then area[j] = n; queue[#queue + 1] = j end end
                if y > 0 then local j = i - w if walk[j] and not area[j] then area[j] = n; queue[#queue + 1] = j end end
                if y < h - 1 then local j = i + w if walk[j] and not area[j] then area[j] = n; queue[#queue + 1] = j end end
            end
            return n
        end
        for _, s in ipairs(starts) do
            local x, y = math.floor(s[1]), math.floor(s[2])
            -- the start tile may be under the removed Town Center's footprint edge: search a little
            local a
            for r = 0, 4 do
                for dy = -r, r do
                    for dx = -r, r do
                        local xx, yy = x + dx, y + dy
                        if not a and xx >= 0 and yy >= 0 and xx < w and yy < h and walk[yy * w + xx + 1] then a = fill(xx, yy) end
                    end
                end
                if a then break end
            end
            if a then count[a] = (count[a] or 0) + 1 end
        end
        local best, bn = nil, -1
        for a = 1, n do if (count[a] or 0) > bn then best, bn = a, count[a] or 0 end end
        T.reach, T.main = area, best
        return true
    end

    -- A tile where an objective or a building may go: in the main walkable area, not on shallows,
    -- and the tiles around it (radius `clear`) walkable too (no water edge, no wood edge).
    function T.good(x, y, clear)
        if not T.grid then return true end
        local w, h = T.grid.W, T.grid.H
        x, y = math.floor(x), math.floor(y)
        clear = clear or 1
        if x - clear < 1 or y - clear < 1 or x + clear >= w - 1 or y + clear >= h - 1 then return false end
        local i = y * w + x + 1
        if T.reach[i] ~= T.main or T.SHALLOW[T.grid.Terrain:byte(i)] then return false end
        for dy = -clear, clear do
            for dx = -clear, clear do
                local j = (y + dy) * w + (x + dx) + 1
                if not T.walk[j] or T.SHALLOW[T.grid.Terrain:byte(j)] then return false end
            end
        end
        return true
    end

    -- Nearest good spot to (x, y): rings outwards up to `maxr` tiles, then Game.FreeSpot there
    -- (trees, rocks, cliffs, buildings are objects, not terrain). Returns x, y (tile centres) or nil.
    function T.spot(x, y, clear, maxr)
        maxr = maxr or 24
        x, y = math.floor(x), math.floor(y)
        for r = 0, maxr do
            local best, bd
            for dy = -r, r do
                for dx = -r, r do
                    if math.max(math.abs(dx), math.abs(dy)) == r and T.good(x + dx, y + dy, clear) then
                        local d = dx * dx + dy * dy
                        if not bd or d < bd then best, bd = { x + dx, y + dy }, d end
                    end
                end
            end
            if best then
                local fx, fy = Game.FreeSpot(best[1] + 0.5, best[2] + 0.5, 3)
                if fx and T.good(fx, fy, 0) then return math.floor(fx) + 0.5, math.floor(fy) + 0.5 end
                if not Game.FreeSpot then return best[1] + 0.5, best[2] + 0.5 end
            end
        end
        return nil
    end
end
