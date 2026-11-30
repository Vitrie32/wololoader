-- Napoleonic Wars: regiments that keep their formation while they march.
--
-- A drilled group (Form Line / Form Square, or a computer player's battalion) remembers where
-- each soldier stands relative to the group's centre: `along` the front and `fwd` (towards the
-- facing). When the group is sent somewhere it moves as one block: once a second the centre
-- moves on by the slowest member's speed, and every soldier is ordered to its own slot a little
-- ahead of the centre, so fast soldiers wait for slow ones and the line stays a line. A line turns
-- to face the way it marches; a square keeps its shape. The group halts when enemy soldiers come
-- within NW.M.HALT tiles of its centre (then the soldiers fight on their own) and when it arrives.
--
-- The player's groups: their soldiers are marked with Game.TagUnits (Wololoader 0.7.5); a
-- right-click move of only marked soldiers is not sent by the game but handed to
-- Game.OnGroupOrder, which starts the march below. Any other order to marked soldiers (attack,
-- move onto an object, another drill) lets them go (group_order with x = nil).
-- Multiplayer: the player's groups exist only on the player's own machine (the orders are this
-- player's), the computer players' groups on every machine alike (driven from OnSecond with game
-- state only); every move is a normal game command.
return function(NW)
    local M = { groups = {}, of = {}, next_id = 1 }
    NW.M = M
    M.HALT = 9            -- tiles: enemy soldiers this close halt a march (muskets reach 10)
    M.LOOK = 1.4          -- seconds of marching the slots are placed ahead of the centre
    -- walking speed in tiles/s (empires2_x2_p1.dat, civ 1, checked 2026-11-29); unknown = 0.9
    M.SPEED = { [5] = 0.96, [46] = 0.96, [557] = 0.96, [36] = 0.7, [441] = 1.5, [546] = 1.5, [283] = 1.35,
                [569] = 1.35, [38] = 1.35, [771] = 1.3, [773] = 1.3, [4] = 0.96, [24] = 0.96, [492] = 0.96,
                [7] = 0.96, [6] = 0.96, [39] = 1.4, [474] = 1.4, [74] = 0.9, [75] = 0.9, [77] = 0.9,
                [473] = 0.9, [567] = 0.9, [93] = 1.0, [358] = 1.0, [359] = 1.0, [448] = 1.2, [280] = 0.6,
                [550] = 0.6, [588] = 0.6, [279] = 0.65, [542] = 0.65, [35] = 0.5, [422] = 0.5, [548] = 0.6,
                [1001] = 0.85, [1003] = 0.85, [40] = 1.35, [553] = 1.35 }

    local function rot(cx, cy, dx, dy, along, fwd)
        return cx - dy * along + dx * fwd, cy + dx * along + dy * fwd
    end

    function M.drop(id)
        local g = M.of[id]
        if not g then return end
        M.of[id] = nil
        g.off[id] = nil
        for i, u in ipairs(g.ids) do if u == id then table.remove(g.ids, i) break end end
        if g.tagged then pcall(Game.TagUnits, id, 0) end
        if #g.ids == 0 then M.groups[g.id] = nil end
    end

    -- New group from units { id, x, y, class, type } and their slots (NW.line_slots / square_slots)
    -- around (cx, cy) facing (dx, dy). tagged: the local player's group (orders are caught).
    function M.make(owner, kind, units, slots, cx, cy, dx, dy, tagged)
        local g = { id = M.next_id, owner = owner, kind = kind, ids = {}, off = {}, cx = cx, cy = cy,
                    dx = dx, dy = dy, speed = 9, tagged = tagged, cls = {}, typ = {}, tgt = {}, next_tick = 0 }
        M.next_id = M.next_id + 1
        table.sort(units, function(a, b) return a.id < b.id end)
        for _, u in ipairs(units) do
            local s = slots[u.id]
            if s then
                M.drop(u.id)
                local rx, ry = s[1] - cx, s[2] - cy
                g.off[u.id] = { -dy * rx + dx * ry, dx * rx + dy * ry }   -- along, fwd
                g.ids[#g.ids + 1] = u.id
                g.cls[u.id], g.typ[u.id] = u.class, u.type
                M.of[u.id] = g
                g.speed = math.min(g.speed, M.SPEED[u.type or -1] or 0.9)
            end
        end
        if g.speed > 5 then g.speed = 0.9 end
        if #g.ids == 0 then return nil end
        g.formed_n = #g.ids
        M.groups[g.id] = g
        if tagged and Game.TagUnits then Game.TagUnits(g.ids, g.id) end
        return g
    end

    -- Send a group to (x, y); a line turns to face the way it marches.
    -- (The line turns at the first step, after the centre was taken from where the soldiers are.)
    function M.order(g, x, y)
        x, y = NW.clamp_xy(x, y)
        g.tx, g.ty = x, y
        g.halted, g.started = nil, nil
    end

    -- Where the group's soldiers are now: its centre is moved to their average (soldiers that
    -- fought or were pushed bring the block with them). alive: { [id] = { x, y } }.
    local function recentre(g, alive)
        local sx, sy, n = 0, 0, 0
        for _, id in ipairs(g.ids) do
            local u = alive[id]
            if u then
                local o = g.off[id]
                local ox, oy = rot(0, 0, g.dx, g.dy, o[1], o[2])
                sx, sy, n = sx + u[1] - ox, sy + u[2] - oy, n + 1
            end
        end
        if n > 0 then g.cx, g.cy = sx / n, sy / n end
        return n
    end

    -- One step of every marching group (once a second). alive_of(owner) -> { [id] = {x, y} }.
    function M.step(alive_of, enemy_near)
        local ids = {}
        for id in pairs(M.groups) do ids[#ids + 1] = id end
        table.sort(ids)
        for _, gid in ipairs(ids) do
            local g = M.groups[gid]
            local alive = alive_of(g.owner)
            for i = #g.ids, 1, -1 do
                if not alive[g.ids[i]] then M.drop(g.ids[i]) end
            end
            if M.groups[gid] and not g.tx and M.discipline_snap then
                M.discipline(g, alive, M.discipline_snap(g.owner), Game.Time or 0)
            end
            if M.groups[gid] and g.tx then
                if not g.started then
                    recentre(g, alive)
                    g.started = true
                    local fx, fy = g.tx - g.cx, g.ty - g.cy
                    local fl = math.sqrt(fx * fx + fy * fy)
                    if (g.kind == "line" or g.kind == "column") and fl > 0.5 then
                        local nx, ny = fx / fl, fy / fl
                        -- about-turn: mirror the line so nobody walks through it (left stays left)
                        if nx * g.dx + ny * g.dy < 0 then
                            for _, id in ipairs(g.ids) do local o = g.off[id]; o[1] = -o[1] end
                        end
                        g.dx, g.dy = nx, ny
                    end
                end
                local dx, dy = g.tx - g.cx, g.ty - g.cy
                local dist = math.sqrt(dx * dx + dy * dy)
                if enemy_near and enemy_near(g.owner, g.cx, g.cy, M.HALT) then
                    g.tx, g.ty, g.halted, g.started = nil, nil, true, nil
                    if g.on_halt then g.on_halt(g) end
                else
                    local step = math.min(dist, g.speed)
                    if dist > 0.01 then g.cx, g.cy = g.cx + dx / dist * step, g.cy + dy / dist * step end
                    local arrive = dist - step < 0.2
                    local ahead = arrive and 0 or math.min(dist - step, g.speed * M.LOOK)
                    local ax, ay = g.cx, g.cy
                    if dist > 0.01 then ax, ay = ax + dx / dist * ahead, ay + dy / dist * ahead end
                    for _, id in ipairs(g.ids) do
                        local o = g.off[id]
                        local x, y = rot(ax, ay, g.dx, g.dy, o[1], o[2])
                        x, y = NW.clamp_xy(x, y)
                        pcall(Game.MoveMany, id, x, y)
                    end
                    if arrive then g.tx, g.ty, g.started = nil, nil, nil end
                end
            end
        end
    end

    -- ---- Line infantry discipline (1.2) for groups that stand (halted, arrived or just formed) ----
    -- Every 2 s:
    --  * gaps after losses are closed: the slots are made again for the soldiers left (same centre
    --    and facing), at most every 6 s while fighting;
    --  * a line whose front does not face the enemy turns: when the enemies in reach are more than
    --    ~50 degrees off its facing, its slots are made again facing them (a square and a column
    --    keep their shape: a square faces out on all sides anyway);
    --  * the muskets fire as a rank: every musket takes the nearest enemy within its reach that
    --    fewer than 4 comrades already aim at (fire spread over the targets in range), and keeps
    --    its target while that stays alive and in reach (no new order, so it keeps loading);
    --  * nobody chases: a soldier more than 3 tiles from its slot whose target is gone or out of
    --    reach of the slot (a fleeing enemy) is sent back to its slot; melee soldiers and riders
    --    fight what comes within 3 tiles of their slot and come back afterwards.
    -- Commands are only sent for the group's owner (game commands, multiplayer safe).
    M.REACH = 9.8       -- muskets reach 10 in this mode (main.lua NW.MUSKETS): a target in reach of the slot needs no step
    M.SHOOT = { [44] = true, [0] = true, [23] = true, [36] = true }
    local function slots_for(g, alive)
        local list = {}
        for _, id in ipairs(g.ids) do
            local p = alive[id]
            if p then list[#list + 1] = { id = id, x = p[1], y = p[2], class = g.cls[id], type = g.typ[id] } end
        end
        if #list == 0 then return nil, list end
        if g.kind == "square" then
            local foot, inner = {}, {}
            for _, u in ipairs(list) do
                if NW.C.HORSE[u.class] or NW.C.GUNS[u.class] then inner[#inner + 1] = u else foot[#foot + 1] = u end
            end
            return NW.square_slots(g.cx, g.cy, foot, inner), list
        elseif g.kind == "column" then
            return NW.column_slots(g.cx, g.cy, g.dx, g.dy, list), list
        end
        return NW.line_slots(g.cx, g.cy, g.dx, g.dy, NW.groups_of(list)), list
    end
    local function reform(g, alive)
        local slots, list = slots_for(g, alive)
        if not slots then return end
        for _, u in ipairs(list) do
            local sl = slots[u.id]
            if sl then
                local rx, ry = sl[1] - g.cx, sl[2] - g.cy
                g.off[u.id] = { -g.dy * rx + g.dx * ry, g.dx * rx + g.dy * ry }
                local x, y = NW.clamp_xy(sl[1], sl[2])
                pcall(Game.MoveMany, u.id, x, y)
            end
        end
        g.formed_n = #g.ids
    end
    function M.discipline(g, alive, snap, now)
        if g.tx or now < g.next_tick then return end
        g.next_tick = now + 2
        recentre(g, alive)
        local near = snap and snap:InRange(g.cx, g.cy, M.REACH + 4) or { N = 0 }
        -- gaps
        if #g.ids < (g.formed_n or #g.ids) and (near.N == 0 or now >= (g.reform_at or 0)) then
            reform(g, alive)
            g.reform_at = now + 6
            return
        end
        if near.N == 0 then
            -- (1.3) no enemy near: everyone back to his place in the formation. Without this a line
            -- that had fought, or soldiers that had run after a target, stayed scattered where the
            -- fight left them (the "formation lost after a march" report): the drill now holds
            -- until the player gives another order.
            for _, id in ipairs(g.ids) do
                local p = alive[id]
                if p then
                    local o = g.off[id]
                    local sx, sy = rot(g.cx, g.cy, g.dx, g.dy, o[1], o[2])
                    if (p[1] - sx) ^ 2 + (p[2] - sy) ^ 2 > 1.5 * 1.5 then
                        local x, y = NW.clamp_xy(sx, sy)
                        pcall(Game.MoveMany, id, x, y)
                    end
                end
            end
            g.tgt = {}
            return
        end
        -- face the threat
        if g.kind == "line" then
            local ex, ey = 0, 0
            for i = 1, near.N do ex, ey = ex + near.X[i], ey + near.Y[i] end
            ex, ey = ex / near.N - g.cx, ey / near.N - g.cy
            local l = math.sqrt(ex * ex + ey * ey)
            if l > 1 and (ex * g.dx + ey * g.dy) / l < 0.64 and now >= (g.turn_at or 0) then
                g.dx, g.dy = ex / l, ey / l
                g.turn_at = now + 8
                reform(g, alive)
                return
            end
        end
        -- fire by rank, and no chasing
        local count, alive_t, by_target, back = {}, {}, {}, {}
        for i = 1, near.N do alive_t[near.Id[i]] = { near.X[i], near.Y[i] } end
        for _, id in ipairs(g.ids) do
            local t = g.tgt[id]
            if t and alive_t[t] then count[t] = (count[t] or 0) + 1 else g.tgt[id] = nil end
        end
        for _, id in ipairs(g.ids) do
            local p = alive[id]
            if p then
                local o = g.off[id]
                local sx, sy = rot(g.cx, g.cy, g.dx, g.dy, o[1], o[2])
                local away = (p[1] - sx) ^ 2 + (p[2] - sy) ^ 2 > 9
                if M.SHOOT[g.cls[id]] and (p[1] - sx) ^ 2 + (p[2] - sy) ^ 2 > 4 then
                    -- (1.3) a musket more than 2 tiles from its place walked after a target: back
                    -- into the rank, it aims again from there next time (the rank holds)
                    local t = g.tgt[id]
                    if t and count[t] then count[t] = count[t] - 1 end
                    g.tgt[id] = nil
                    back[#back + 1] = { id, sx, sy }
                elseif M.SHOOT[g.cls[id]] then
                    local t = g.tgt[id]
                    local tp = t and alive_t[t]
                    if tp and (tp[1] - sx) ^ 2 + (tp[2] - sy) ^ 2 > (M.REACH + 1) ^ 2 then
                        count[t] = count[t] - 1; g.tgt[id] = nil; t = nil
                    end
                    if not t then
                        local r = snap:InRange(sx, sy, M.REACH)
                        local best, bd
                        for i = 1, r.N do
                            local c = count[r.Id[i]] or 0
                            if c < 4 then
                                local d = (r.X[i] - sx) ^ 2 + (r.Y[i] - sy) ^ 2 + c * 4
                                if not bd or d < bd or (d == bd and r.Id[i] < best) then best, bd = r.Id[i], d end
                            end
                        end
                        if best then
                            g.tgt[id] = best
                            count[best] = (count[best] or 0) + 1
                            by_target[best] = by_target[best] or {}
                            local l = by_target[best]; l[#l + 1] = id
                        elseif away then back[#back + 1] = { id, sx, sy } end
                    end
                elseif away then
                    local _, ex2, ey2 = snap:Nearest(sx, sy, 3)
                    if not ex2 then back[#back + 1] = { id, sx, sy } end
                end
            end
        end
        local ts = {}
        for t in pairs(by_target) do ts[#ts + 1] = t end
        table.sort(ts)
        for _, t in ipairs(ts) do pcall(Game.AttackMany, by_target[t], t) end
        for _, b in ipairs(back) do
            local x, y = NW.clamp_xy(b[2], b[3])
            pcall(Game.MoveMany, b[1], x, y)
        end
    end

    -- The player's right-click on the map with only drilled soldiers selected (Game.OnGroupOrder).
    function M.on_player_order(x, y, list)
        if not x then                                   -- another order took them
            print("NW: march: another order took " .. #list .. " drilled soldier(s)")
            for _, id in ipairs(list) do M.drop(id) end
            return
        end
        -- the group(s) of these soldiers; all of one group: that group marches; else they are
        -- drawn up as a new line first
        local g0, same = nil, true
        for _, id in ipairs(list) do
            local g = M.of[id]
            if not g0 then g0 = g elseif g ~= g0 then same = false end
        end
        if same and g0 and #g0.ids == #list then
            M.order(g0, x, y)
            return
        end
        local me = Game.LocalPlayer
        local sel = {}
        local want = {}
        for _, id in ipairs(list) do want[id] = true end
        local r = Game.UnitsFlat(me, { Buildings = false })
        for i = 1, r.N do
            if want[r.Id[i]] then sel[#sel + 1] = { id = r.Id[i], x = r.X[i], y = r.Y[i], class = r.Class[i], type = r.Type[i] } end
        end
        if #sel == 0 then return end
        local cx, cy = NW.centroid(sel)
        local dx, dy = x - cx, y - cy
        local len = math.sqrt(dx * dx + dy * dy)
        if len < 0.5 then return end
        dx, dy = dx / len, dy / len
        local g = M.make(me.Id, "line", sel, NW.line_slots(cx, cy, dx, dy, NW.groups_of(sel)), cx, cy, dx, dy, true)
        if g then M.order(g, x, y) end
    end

    function M.reset()
        if Game.TagUnits then
            for id, g in pairs(M.of) do if g.tagged then pcall(Game.TagUnits, id, 0) end end
        end
        M.groups, M.of, M.next_id = {}, {}, 1
    end
end
