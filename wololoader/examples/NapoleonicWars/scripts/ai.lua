-- Napoleonic Wars: the computer players' generals.
--
-- The game's own AI knows nothing of objectives, lines or volleys, and without villagers it has
-- no economy to run. So every 4 seconds each computer player's army is led from here:
--   * the foot (muskets and other infantry) form one battalion in line (NW.M group) and march in
--     formation to the objective it wants: the nearest one its side does not hold, or, when the
--     side holds them all, the nearest enemy headquarters;
--   * on contact the battalion halts (NW.M) and fires by rank, its muskets spread over the enemies
--     in reach (NW.M.discipline); when the enemy is gone it marches on;
--   * (1.2) it marches on the enemy army when it is near, else on the objectives the enemy holds,
--     then contested and free ones; at every objective it takes it leaves a guard of 3 muskets;
--   * the cavalry waits in reserve behind a flank of the battalion and charges only good chances
--     (unprotected guns, enemy cavalry, loose infantry, enemies the battalion is already fighting),
--     never a formed line or square head-on, then rides back; 25 s between charges (A.cavalry);
--   * the guns follow behind the battalion and fire at what is in range;
--   * the war chest raises regiments at the headquarters when it can pay (cheaper first when the
--     army is small; cavalry when the foot outnumbers it 3 to 1, guns now and then).
-- Multiplayer: this runs on every machine from OnSecond with game state only (unit positions,
-- resources, game time), in a fixed order; the game commands for a computer player are sent by
-- one machine only (the lowest human player's, Wololoader's rule for computer players), so the
-- computer armies do the same everywhere.
return function(NW)
    local A = { brain = {} }
    NW.AI = A
    local C = NW.C
    A.EVERY = 4

    local function split(owner, flat)
        local foot, horse, guns = {}, {}, {}
        for i = 1, flat.N do
            if flat.Owner[i] == owner and not (NW.duel_ids and NW.duel_ids[flat.Id[i]]) then
                local c = flat.Class[i]
                local u = { id = flat.Id[i], x = flat.X[i], y = flat.Y[i], class = c, type = flat.Type[i] }
                if C.HORSE[c] then horse[#horse + 1] = u
                elseif C.GUNS[c] then guns[#guns + 1] = u
                elseif C.MILITARY[c] then foot[#foot + 1] = u end
            end
        end
        return foot, horse, guns
    end

    -- What the battalion should march on (1.2, more purposeful):
    --  1. enemy soldiers within 18 tiles of it: march on them (and fight there);
    --  2. else the best objective: held by the enemy (counts as nearer), then contested, then nobody
    --     holds it; the middle one weighs more; objectives the side holds are left to their guards;
    --  3. else the nearest enemy headquarters or building.
    local function target_for(p, x, y, esnap)
        if esnap then
            local id, ex, ey = esnap:Nearest(x, y, 18)
            if id then return ex, ey, "army" end
        end
        local team = NW.team_of[p.Id]
        local best, bd
        for _, o in ipairs(NW.objs) do
            if o.team ~= team or o.contested then
                local d = (o.x - x) ^ 2 + (o.y - y) ^ 2
                if o.team and o.team ~= team then d = d * 0.5 end          -- take back what the enemy holds
                if o.contested then d = d * 0.6 end
                if o.value > 1 then d = d * 0.7 end
                if not bd or d < bd then best, bd = o, d end
            end
        end
        if best then return best.x, best.y, best end
        local ids = NW.enemy_ids(p)
        if #ids == 0 then return nil end
        local _, bx, by = Game.Snapshot(ids, { Buildings = true }):Nearest(x, y)
        return bx, by, "camp"
    end

    -- A small guard stays at every objective the side took: the 3 muskets of the battalion nearest
    -- to it form a short line there facing the enemy; the battalion marches on.
    local function leave_guard(p, b, g, o, foot)
        if #g.ids < 8 then return end
        b.guards = b.guards or {}
        local old = b.guards[o.letter]
        if old and NW.M.groups[old.id] == old and #old.ids > 0 then return end
        local cand = {}
        for _, u in ipairs(foot) do
            if NW.M.of[u.id] == g and NW.C.SHOOTERS[u.class] then
                cand[#cand + 1] = { u = u, d = (u.x - o.x) ^ 2 + (u.y - o.y) ^ 2 }
            end
        end
        table.sort(cand, function(a1, b1) if a1.d ~= b1.d then return a1.d < b1.d end return a1.u.id < b1.u.id end)
        local guards = {}
        for i = 1, math.min(3, #cand) do guards[i] = cand[i].u end
        if #guards == 0 then return end
        local dx, dy = NW.enemy_dir(p, o.x, o.y)
        local slots = NW.line_slots(o.x, o.y, dx, dy, NW.groups_of(guards))
        NW.move_to_slots(slots, guards)
        b.guards[o.letter] = NW.M.make(p.Id, "line", guards, slots, o.x, o.y, dx, dy, false)
    end

    local function recruit(p, b, foot, horse, guns)
        if (Game.Time or 0) < (b.recruit_at or 0) then return end
        local want
        if #foot > 3 * (#horse + 1) then want = "NWHussars"
        elseif #guns < 2 and #foot >= 10 then want = "NWArtillery"
        elseif #foot > 2 * (#horse + 1) then want = "NWCuirassiers"
        elseif (b.raised or 0) % 3 == 2 then want = "NWGrenadiers"
        else want = "NWLineInfantry" end
        for _, reg in ipairs(NW.REGIMENTS) do
            if reg.name == want then
                for k, v in pairs(reg.cost) do
                    if (p:GetResource(NW.RES_ID[k]) or 0) < v then return end
                end
                for _, k in ipairs({ "food", "wood", "gold" }) do
                    if reg.cost[k] then p:AddResource(NW.RES_ID[k], -reg.cost[k]) end
                end
                p:AddResource(NW.RES.regs, 1)
                b.raised = (b.raised or 0) + 1
                b.recruit_at = (Game.Time or 0) + NW.REG_COOLDOWN
                local hq = NW.hq_of[p.Id]
                if hq then NW.spawn_line(p, NW.army({ { reg.unit, reg.n } }), hq[1], hq[2]) end
                return
            end
        end
    end

    function A.think(p, flat, now)
        local b = A.brain[p.Id]
        if not b then b = { next = now + (p.Id % A.EVERY) }; A.brain[p.Id] = b end
        if now < b.next then return end
        b.next = now + A.EVERY
        local foot, horse, guns = split(p.Id, flat)
        recruit(p, b, foot, horse, guns)
        local enemies = NW.enemy_ids(p)
        if #enemies == 0 then return end
        local esnap = NW.enemy_snap(p)

        -- 1. the battalion
        local g = b.group and NW.M.groups[b.group.id] == b.group and b.group or nil
        local loose = {}
        for _, u in ipairs(foot) do if not NW.M.of[u.id] then loose[#loose + 1] = u end end
        if #foot > 0 and (not g or #loose >= 4) then
            local members = {}
            for _, u in ipairs(foot) do
                local og = NW.M.of[u.id]
                if not og or og == g then members[#members + 1] = u end      -- guards stay guards
            end
            if #members > 0 then
                local cx, cy = NW.centroid(members)
                local tx, ty = target_for(p, cx, cy, esnap)
                local dx, dy = 1, 0
                if tx then
                    local l = math.sqrt((tx - cx) ^ 2 + (ty - cy) ^ 2)
                    if l > 0.5 then dx, dy = (tx - cx) / l, (ty - cy) / l end
                end
                local slots = NW.line_slots(cx, cy, dx, dy, NW.groups_of(members))
                g = NW.M.make(p.Id, "line", members, slots, cx, cy, dx, dy, false)
                b.group = g
            end
        end
        if g then
            -- an objective it stands on that the side now holds: leave a guard there
            for _, o in ipairs(NW.objs) do
                if o.team == NW.team_of[p.Id] and (o.x - g.cx) ^ 2 + (o.y - g.cy) ^ 2 < 64 then leave_guard(p, b, g, o, foot) end
            end
            local near = esnap and esnap:InRange(g.cx, g.cy, NW.M.REACH) or { N = 0 }
            if near.N == 0 then
                -- nothing to shoot at: march on (re-aim every think, so a taken objective is left
                -- behind for the next one and a fleeing enemy is not followed forever)
                local tx, ty = target_for(p, g.cx, g.cy, esnap)
                if tx and (not g.tx or (g.tx - tx) ^ 2 + (g.ty - ty) ^ 2 > 4) then
                    NW.M.order(g, tx, ty)
                end
            end
            -- in reach: the battalion halts by itself (march.lua) and fires by rank (M.discipline)
        end

        -- 2. the cavalry (1.3): a reserve behind the battalion's flank that charges only good chances
        if #horse > 0 then A.cavalry(p, b, g, horse, esnap, now) end

        -- 3. the guns: fire at what is in range, else follow the battalion
        if #guns > 0 then
            local gx, gy = NW.centroid(guns)
            local id = esnap and esnap:Nearest(gx, gy, 13)
            if not id then id = Game.Snapshot(enemies, { Buildings = true }):Nearest(gx, gy, 13) end
            if id then
                local list = {}
                for _, u in ipairs(guns) do list[#list + 1] = u.id end
                pcall(Game.AttackMany, list, id)
            elseif g then
                local bx, by = g.cx - g.dx * 5, g.cy - g.dy * 5
                local slots = NW.line_slots(bx, by, g.dx, g.dy, { {}, {}, {}, guns })
                NW.move_to_slots(slots, guns)
            end
        end
    end

    -- ---- Cavalry discipline (1.3) ------------------------------------------------------------
    -- The cavalry waits behind a flank of the battalion (9 tiles to the side, 3 behind) and charges
    -- only when it sees, within 16 tiles:
    --   * guns with no enemy soldier of another kind within 4 tiles (unprotected artillery);
    --   * enemy cavalry;
    --   * loose infantry: a foot soldier with at most one comrade within 3 tiles (scattered, fleeing);
    --   * enemies its own battalion is already fighting (within 10 tiles of the battalion, which then
    --     stands and fires): a flank charge into an engaged enemy.
    -- Never into a formed line or square head-on: a foot soldier with 3 or more comrades within 2
    -- tiles is "formed" and only counts when the battalion is fighting it. A charge lasts 12 s at
    -- most, then the riders ride back to the reserve, and the next charge waits 25 s.
    A.CAV = { [12] = true, [23] = true, [36] = true, [47] = true }
    A.GUN = { [13] = true, [55] = true, [51] = true, [54] = true }
    function A.cavalry(p, b, g, horse, esnap, now)
        local hx, hy = NW.centroid(horse)
        b.cav = b.cav or { state = "reserve", next = 0, until_t = 0 }
        local cv = b.cav
        local function reserve_spot()
            if not g then return nil end
            local side = (p.Id % 2 == 0) and 1 or -1
            return g.cx + (-g.dy) * side * 9 - g.dx * 3, g.cy + g.dx * side * 9 - g.dy * 3
        end
        if cv.state == "charge" and now < cv.until_t then return end      -- let the charge run
        if cv.state == "charge" then
            cv.state, cv.next = "reserve", now + 25
        end
        local targets, sent = {}, 0
        if esnap and now >= cv.next then
            -- candidates: enemies within 16 tiles of the riders' centre or 12 of any rider (riders
            -- spread over the field, e.g. new ones from the stable, saw nothing near the centre)
            local cand, seen = {}, {}
            local function add(rr)
                for i = 1, rr.N do
                    if not seen[rr.Id[i]] then
                        seen[rr.Id[i]] = true
                        cand[#cand + 1] = { rr.Id[i], rr.Class[i], rr.X[i], rr.Y[i], rr.Type[i] }
                    end
                end
            end
            add(esnap:InRange(hx, hy, 16))
            for _, u in ipairs(horse) do add(esnap:InRange(u.x, u.y, 12)) end
            local engaged = g and not g.tx and esnap:InRange(g.cx, g.cy, 10).N > 0
            local r = { N = #cand, Id = {} }
            for i, cd in ipairs(cand) do r.Id[i] = cd[1] end
            for i = 1, r.N do
                local c, x, y = cand[i][2], cand[i][3], cand[i][4]
                local near = esnap:InRange(x, y, 4)
                local kind = nil
                if A.GUN[c] then
                    local guarded = false
                    for k = 1, near.N do if not A.GUN[near.Class[k]] then guarded = true break end end
                    if not guarded then kind = 3 end
                elseif A.CAV[c] then
                    kind = 2
                else
                    local close, packed = 0, 0
                    for k = 1, near.N do
                        if near.Id[k] ~= r.Id[i] then
                            local d = (near.X[k] - x) ^ 2 + (near.Y[k] - y) ^ 2
                            if d <= 9 then close = close + 1 end
                            if d <= 4 then packed = packed + 1 end
                        end
                    end
                    local in_fight = engaged and (x - g.cx) ^ 2 + (y - g.cy) ^ 2 <= 144
                    if close <= 1 then kind = 2
                    elseif in_fight then kind = 1
                    elseif packed < 3 then kind = nil end          -- neither loose nor engaged: wait
                end
                if kind then
                    targets[#targets + 1] = { id = r.Id[i], pri = kind, d = (x - hx) ^ 2 + (y - hy) ^ 2, t = cand[i][5], x = x, y = y }
                end
            end
        end
        if #targets > 0 then
            table.sort(targets, function(a1, b1)
                if a1.pri ~= b1.pri then return a1.pri > b1.pri end
                if a1.d ~= b1.d then return a1.d < b1.d end
                return a1.id < b1.id
            end)
            -- each target gets the (at most 3) nearest free riders within 20 tiles; riders left
            -- over stay in the reserve. Ties by id: the same choice on every machine.
            local used = {}
            for _, t in ipairs(targets) do
                local near = {}
                for _, u in ipairs(horse) do
                    local d = (u.x - t.x) ^ 2 + (u.y - t.y) ^ 2
                    if not used[u.id] and d <= 400 then near[#near + 1] = { u.id, d } end
                end
                table.sort(near, function(a1, b1) if a1[2] ~= b1[2] then return a1[2] < b1[2] end return a1[1] < b1[1] end)
                local grp = {}
                for k = 1, math.min(3, #near) do grp[k] = near[k][1]; used[near[k][1]] = true end
                if #grp > 0 then pcall(Game.AttackMany, grp, t.id); sent = sent + #grp end
            end
            if sent == 0 then targets = {} end
        end
        if #targets > 0 then
            cv.state, cv.until_t = "charge", now + 12
            print(string.format("NW: AI %d cavalry: %d of %d riders charge, first %s: type %d at %.0f,%.0f", p.Id, sent, #horse,
                ({ "engaged foot", "cavalry or loose foot", "unguarded guns" })[targets[1].pri], targets[1].t, targets[1].x, targets[1].y))
            return
        end
        -- back to the reserve (only riders more than 3 tiles from their place are ordered)
        local rx, ry = reserve_spot()
        if not rx then return end
        if cv.said ~= now // 30 then
            cv.said = now // 30
            print(string.format("NW: AI %d cavalry (%d riders) in reserve, next charge in %d s", p.Id, #horse, math.floor(math.max(0, cv.next - now))))
        end
        local slots = NW.line_slots(rx, ry, g.dx, g.dy, { horse, {}, {}, {} })
        for _, u in ipairs(horse) do
            local sl = slots[u.id]
            if sl and (u.x - sl[1]) ^ 2 + (u.y - sl[2]) ^ 2 > 9 then
                local x, y = NW.clamp_xy(sl[1], sl[2])
                pcall(Game.MoveMany, u.id, x, y)
            end
        end
    end

    function A.reset() A.brain = {} end
end
