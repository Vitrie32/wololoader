-- Napoleonic Wars: gunpowder-age battle mode ("napoleonic_wars"), for 1v1, team games and games
-- against the computer (the computer plays its army like any other; the objectives are a bonus for
-- whoever takes them).
--
-- The loop (version 1.1):
--   * The mode's own map (resources/_common/random-map-scripts/NapoleonicField.rms): farmland,
--     rivers with fords, hills, villages. Every player starts in the Imperial Age (setting) in a
--     military camp instead of a Town Center and villagers (mod.json "player_start": "nothing",
--     camp.lua), with Chemistry, extra resources and a corps drawn up in line: Hand Cannoneers,
--     Janissary grenadiers, Hussars, Cuirassiers (Cavaliers) and Bombard Cannons. Archers that are
--     trained are re-armed with muskets (setting). Money comes from the war chest (camp.lua).
--   * (1.2) Line, Square and Column are formations in the game's formation buttons (Game.AddFormation);
--     drilled groups fire by rank, close gaps and face threats (march.lua M.discipline).
--   * Drilled groups keep their formation while they march (march.lua); the computer players
--     are led by ai.lua; objectives and camps stand on reachable dry land (terrain.lua).
--   * Lettered objectives (A = the middle, worth double) are marked with the game's own flags in the
--     holder's colour. Soldiers standing at an objective take it (faster in close order, see
--     NW.capture_rate); every held objective adds Victory Points each second. The first side
--     (team) to the target wins; conquest still works as in a normal game.
--   * Drill (local buttons, Alt+L / Alt+S / Alt+V / Alt+C): Form Line facing the nearest enemy, Form
--     Square, Volley Fire (the shooters split their fire over the nearest enemies, each rank on
--     what is in front of it) and Charge (cavalry go for the enemy guns first).
--   * War Office: regiments raised at once at the headquarters (camp.lua; a Castle, page 2), with a cooldown.
--   * Era events on a timetable: reinforcement columns, General Winter (soldiers far from supply
--     and not in close order freeze), and the Grande Armee for the side that is behind.
--
-- Multiplayer: everything that changes the game is a lockstep command; the mode's state (teams,
-- objectives, Victory Points, events) is computed from shared game state and game time on every
-- machine alike, and anything that issues commands walks arrays in a fixed order (never pairs()).
-- Buttons and hotkeys run on the clicking player's machine and only order that player's units.
-- The main chunk keeps its functions and constants in a few tables (Lua's 200-locals limit).

local S = MOD.settings or {}
local MODE = "napoleonic_wars"

-- Unit ids, checked in empires2_x2_p1.dat (civ 1, tools/datfile.py, 2026-11-29):
-- 5 HCANR class 44, 46 JANNI class 44, 557 UJANI (Elite Janissary) class 44, 36 BCANN class 13,
-- 441 HUSSAR class 12, 283 PALDN (= Cavalier) class 12, 569 HEROC (= Paladin) class 12,
-- 771 CONQI class 23, 4 ARCHR / 24 CARCH / 492 ACOAR class 0, 39 CVRCH / 474 HCVAR class 36,
-- 600..604 FLAGA..FLAGE (type 20, class 30), 109 RTWC Town Center.
local U = {
    HC = 5, JAN = 46, EJAN = 557, BOMB = 36, HUSSAR = 441, CAV = 283, PALADIN = 569, CONQ = 771,
    REVEALER = 837, FLAGS = { 600, 601, 602, 603, 604 },
    TC = { [109] = true, [71] = true, [141] = true, [142] = true },
    REARM = { [4] = 5, [24] = 5, [492] = 5, [39] = 771, [474] = 771 },   -- archer -> musket
    REARM_TYPES = { 4, 24, 39, 474, 492 },
}
-- Techs (verified in the dat): 47 Chemistry (University), 428 Hussar, 209 Cavalier.
local TECH_CHEMISTRY = 47

-- Unit classes (MODDING.md class table + the dat): 0 archer, 6 infantry, 12 cavalry, 13 siege,
-- 23 conquistador, 36 cavalry archer, 44 hand cannon, 47 scout, 51/54 trebuchet, 55 scorpion.
local C = {
    MILITARY = { [0] = true, [6] = true, [12] = true, [13] = true, [23] = true, [35] = true, [36] = true,
                 [44] = true, [47] = true, [51] = true, [54] = true, [55] = true },
    FRONT = { [44] = true, [0] = true },            -- muskets (and bows) form the firing line
    INFANTRY = { [6] = true },                      -- melee foot: the rank behind
    HORSE = { [12] = true, [23] = true, [36] = true, [47] = true },
    GUNS = { [13] = true, [51] = true, [54] = true, [55] = true, [35] = true },
    SHOOTERS = { [44] = true, [0] = true, [23] = true, [36] = true },
}

local RES = { vp = "nw_vp", state = "nw_state", caps = "nw_caps", regs = "nw_regs", frozen = "nw_frozen", drill = "nw_drill" }

-- The game's own sounds, played from the player's own game folder (nothing copied into the mod).
-- Ids from the dat: 5451..5453 can1..3.wav (Hand Cannoneer / Bombard attack), 5343 knight1.wav,
-- 5423 readym.wav (unit ready), 5032 CSTL.wav; interface 50360 (market), stream won1 / lost.
local SND = {
    volley = { "resources/_common/drs/sounds/5451.wav", "resources/_common/drs/sounds/5452.wav", "resources/_common/drs/sounds/5453.wav" },
    charge = "resources/_common/drs/sounds/5343.wav",
    ready = "resources/_common/drs/sounds/5423.wav",
    fort = "resources/_common/drs/sounds/5032.wav",
    buy = "resources/_common/drs/interface/50360.wav",
    won = "resources/_common/sound/stream/won1.mp3",
    -- the mod's own march (public-domain tune, the mod's own recording), looped on the Music channel
    march = "sounds/british_grenadiers.mp3",
    lost = "resources/_common/sound/stream/lost.mp3",
}

local OBJ_NAMES = { "Pratzen Heights", "Hougoumont", "La Haye Sainte", "the Borodino Redoubt", "the Bridge at Arcole" }
local OBJ_LETTERS = { "A", "B", "C", "D", "E" }

-- Mode state and helpers (one table: see the header)
local NW = {
    active = false, ended = false, start = 0,
    players = {}, teams = {}, team_of = {},   -- teams: { lead, members = { player ... }, vp, x, y }
    objs = {},                                -- { x, y, value, letter, name, team, meter, owner_pid, flag_at }
    reinf_done = 0, ga_done = 0, winter_warned = 0, winter_last = -100, winters = 0, ga_count = 0,
    force = {},
    rng = 1,
}
NW.CAP_R = 4          -- tiles around an objective that count
NW.VOLLEY_R = 12      -- tiles: enemies a volley may aim at (muskets reach 10 in this mode, NW.MUSKETS)
-- Longer muskets for this mode only (1.2): every player's Hand Cannoneers +3 range and +3 line of
-- sight (7 -> 10, 9 -> 12), Janissaries +2 / +2 (8 -> 10, 10 -> 12), Bombard Cannons +2 / +2
-- (12 -> 14, 14 -> 16, so the guns still outrange the muskets). p:ModifyAttribute is a game
-- command run on every machine in the same turn, like a technology (attribute 12 = range,
-- 1 = line of sight); a saved game keeps it.
NW.MUSKETS = { { 5, 3, 3 }, { 46, 2, 2 }, { 557, 2, 2 }, { 36, 2, 2 } }
-- Horsemen against formed muskets (1.3). The engine has no attack bonus of a unit against a
-- class it was not made with (the add/multiply of attribute 9 only change an attack class the
-- unit already has, re/FINDINGS.md "Unit attributes"), and no bonus for one unit, so the drill
-- bonus is per player and per moment: while one of a player's LINES has enemy riders within 6
-- tiles, that player's muskets (Hand Cannoneer, Janissary, Elite Janissary) fire with pierce
-- attack x 1.4 (17 -> 24, 22 -> 31); while one of its SQUARES has, x 1.8 (17 -> 31, 22 -> 40).
-- 4 s after the last rider left it goes back (x 0.71 / x 0.56 give exactly 17 and 22 again).
-- Loose muskets get nothing of their own: horsemen still beat scattered infantry and gunners,
-- and their stats are not touched (Hussar 75 HP, 2 pierce armour). Multiply = attribute 9 with
-- the value class * 256 + percent (pierce = class 3), op "mul", like a technology on every machine.
NW.FORMED_MUSKETS = { 5, 46, 557 }
NW.FORMED_PCT = { [1] = { 140, 71 }, [2] = { 180, 56 } }     -- level: { on %, back % }
NW.sq_on, NW.sq_last = {}, {}
function NW.formed_bonus(now)
    if not Game.Player(1) or not Game.Player(1).ModifyAttribute then return end
    for _, p in ipairs(NW.players) do
        local level = 0
        local snap = NW.enemy_snap(p)
        if snap then
            for _, g in pairs(NW.M.groups) do
                if g.owner == p.Id and (g.kind == "line" or g.kind == "square") then
                    local r = snap:InRange(g.cx, g.cy, 6)
                    for i = 1, r.N do
                        if NW.AI.CAV[r.Class[i]] then level = math.max(level, g.kind == "square" and 2 or 1) break end
                    end
                end
            end
        end
        local cur = NW.sq_on[p.Id] or 0
        if level > 0 then NW.sq_last[p.Id] = now end
        if level == 0 and cur > 0 and NW.sq_last[p.Id] and now - NW.sq_last[p.Id] < 4 then level = cur end
        if level ~= cur then
            for _, t in ipairs(NW.FORMED_MUSKETS) do
                if cur > 0 then pcall(p.ModifyAttribute, p, t, 9, 3 * 256 + NW.FORMED_PCT[cur][2], "mul") end
                if level > 0 then pcall(p.ModifyAttribute, p, t, 9, 3 * 256 + NW.FORMED_PCT[level][1], "mul") end
            end
            NW.sq_on[p.Id] = level
            print("NW: formed fire " .. ({ [0] = "off", "line", "square" })[level] .. " for player " .. p.Id)
        end
    end
end

-- A quiet place for the tests: the land tile farthest from every building and soldier (8-tile
-- grid), with room 14 tiles to its east.
function NW.quiet_spot()
    local all = {}
    for _, p in ipairs(NW.players) do all[#all + 1] = p.Id end
    local snap = Game.Snapshot(all, { ExceptTypes = NW.NOT_SOLDIER })
    local bsnap = Game.Snapshot(all, { Buildings = true })
    local m = NW.map_size()
    local x, y, best
    for gy = 10, m - 10, 8 do
        for gx = 10, m - 24, 8 do
            if NW.T.good(gx, gy, 3) and NW.T.good(gx + 14, gy, 2) then
                local _, _, _, d = snap:Nearest(gx + 7, gy, 60)
                local _, _, _, db = bsnap:Nearest(gx + 7, gy, 60)
                d = math.min(d or 60, db or 60)
                if not best or d > best then x, y, best = gx + 0.5, gy + 0.5, d end
            end
        end
    end
    return x, y
end

-- cmd("drilltest") steps: form a line, march 12 tiles east, stand 60 s, 3 Hussars attack, 40 s
-- later and 30 s after that the spread is logged (mean distance of the soldiers from their slots)
function NW.dtest_step(now)
    local d = NW.dtest
    if not d or now < d.at then return end
    local function spread()
        local g = d.g
        if not g or NW.M.groups[g.id] ~= g then return "group gone" end
        local r, pos = Game.UnitsFlat(1, { Buildings = false }), {}
        for i = 1, r.N do pos[r.Id[i]] = { r.X[i], r.Y[i] } end
        local sum, n = 0, 0
        for _, id in ipairs(g.ids) do
            local p, o = pos[id], g.off[id]
            if p then
                local sx = g.cx - g.dy * o[1] + g.dx * o[2]
                local sy = g.cy + g.dx * o[1] + g.dy * o[2]
                sum, n = sum + math.sqrt((p[1] - sx) ^ 2 + (p[2] - sy) ^ 2), n + 1
            end
        end
        local snap = NW.enemy_snap(Game.Player(1))
        local near = snap and snap:InRange(g.cx, g.cy, NW.M.REACH + 4) or { N = 0 }
        local tg = 0
        for _ in pairs(g.tgt) do tg = tg + 1 end
        local en = {}
        for i = 1, math.min(3, near.N) do
            en[#en + 1] = string.format("%d@%.1f hp%.0f", near.Type[i], math.sqrt((near.X[i] - g.cx) ^ 2 + (near.Y[i] - g.cy) ^ 2), near.Hp[i] or -1)
        end
        return string.format("%d soldiers, mean %.2f tiles from their places, marching %s, enemies near %d (%s), aiming %d",
            n, n > 0 and sum / n or 0, g.tx and "yes" or "no", near.N, table.concat(en, " "), tg)
    end
    if d.stage == 1 then
        local r, units = Game.UnitsOfTypes(1, { U.HC }), {}
        for i = 1, r.N do
            if not d.before[r.Id[i]] and math.abs(r.X[i] - d.x - 4) < 16 and math.abs(r.Y[i] - d.y) < 16 then units[#units + 1] = { id = r.Id[i], x = r.X[i], y = r.Y[i], class = 44, type = U.HC } end
        end
        local cx, cy = NW.centroid(units)
        local slots = NW.line_slots(cx, cy, 1, 0, NW.groups_of(units))
        NW.move_to_slots(slots, units)
        d.g = NW.M.make(1, "line", units, slots, cx, cy, 1, 0, false)
        d.stage, d.at = 2, now + 8
    elseif d.stage == 2 then
        print("NW: drilltest formed: " .. spread())
        NW.M.order(d.g, d.x + 12, d.y)
        d.stage, d.at = 3, now + 20
    elseif d.stage == 3 then
        print("NW: drilltest after the march: " .. spread())
        d.stage, d.at = 4, now + 60
    elseif d.stage == 4 then
        print("NW: drilltest after 60 s standing: " .. spread())
        local t = {}
        for i = 1, 3 do table.insert(t, d.x + 24); table.insert(t, d.y - 2 + i) end
        Game.Player(2):CreateUnits(U.HUSSAR, t)
        d.stage, d.at = 41, now + 3
    elseif d.stage == 41 then
        local r, ids = Game.UnitsOfTypes(2, { U.HUSSAR }), {}
        NW.duel_ids = NW.duel_ids or {}
        for i = 1, r.N do
            if (r.X[i] - d.x - 24) ^ 2 + (r.Y[i] - d.y) ^ 2 < 25 then ids[#ids + 1] = r.Id[i]; NW.duel_ids[r.Id[i]] = true end
        end
        if #ids > 0 and d.g and d.g.ids[1] then pcall(Game.AttackMany, ids, d.g.ids[1]) end
        d.stage, d.at = 5, now + 40
    elseif d.stage == 5 then
        print("NW: drilltest 40 s after the hussars came: " .. spread())
        d.stage, d.at = 6, now + 30
    elseif d.stage == 6 then
        print("NW: drilltest 30 s later: " .. spread())
        NW.dtest = nil
    end
end

-- the balance test of cmd("duel") (console commands run on every machine, so this does too)
function NW.ctest_step(now)
    local d = NW.ctest
    if not d or now < d.at then return end
    local r = Game.UnitsFlat({ 1, 2 }, { Buildings = false, Alive = true })
    local new = {}
    for i = 1, r.N do
        if not d.before[r.Id[i]] then
            new[#new + 1] = { id = r.Id[i], x = r.X[i], y = r.Y[i], type = r.Type[i], class = 44, owner = r.Owner[i] }
        end
    end
    if d.stage == 1 then
        local hc = {}
        for _, u in ipairs(new) do if u.type == U.HC and u.x > d.x + 6 then hc[#hc + 1] = u end end
        if #hc > 0 then
            local cx, cy = NW.centroid(hc)
            local slots = NW.line_slots(cx, cy, -1, 0, NW.groups_of(hc))
            NW.move_to_slots(slots, hc)
            NW.M.make(1, "line", hc, slots, cx, cy, -1, 0, false)
        end
        d.stage, d.at = 2, now + 30
    else
        local c = { line = 0, bomb = 0, loose = 0, hus = 0, hd = 0 }
        for _, u in ipairs(new) do
            if u.type == U.HUSSAR then c.hus = c.hus + 1; c.hd = c.hd + math.sqrt((u.x - d.x - 8) ^ 2 + (u.y - d.y) ^ 2)
            elseif u.type == U.BOMB then c.bomb = c.bomb + 1
            elseif u.type == U.HC and u.x > d.x + 6 and math.abs(u.y - d.y) < 6 then c.line = c.line + 1
            elseif u.type == U.HC then c.loose = c.loose + 1 end
        end
        print(string.format("NW: cavtest %d after 30 s: line %d/8, bombard %d, loose muskets %d, hussars %d/6 (mean %.1f tiles from the line)",
            d.n, c.line, c.bomb, c.loose, c.hus, c.hus > 0 and c.hd / c.hus or 0))
        NW.ctest = nil
    end
end

function NW.duel_step(now)
    local d = NW.duel
    if not d or now < d.at then return end
    local function near(pid, t, x, y)
        local r, out = Game.UnitsOfTypes(pid, { t }), {}
        for i = 1, r.N do if not d.before[r.Id[i]] and (r.X[i] - x) ^ 2 + (r.Y[i] - y) ^ 2 < 100 then out[#out + 1] = { id = r.Id[i], x = r.X[i], y = r.Y[i], class = 44, type = t } end end
        return out
    end
    if d.stage == 1 then
        d.hc, d.hus = near(1, U.HC, d.x, d.y + 1), near(2, U.HUSSAR, d.hx, d.hy)
        d.hc_ids, NW.duel_ids = {}, {}
        for _, u in ipairs(d.hc) do d.hc_ids[#d.hc_ids + 1] = u.id end
        for _, u in ipairs(d.hus) do NW.duel_ids[u.id] = true end
        if d.kind ~= "loose" and #d.hc > 0 then
            local cx, cy = NW.centroid(d.hc)
            local slots = d.kind == "line" and NW.line_slots(cx, cy, d.fx, d.fy, NW.groups_of(d.hc)) or NW.square_slots(cx, cy, d.hc, {})
            NW.move_to_slots(slots, d.hc)
            NW.M.make(1, d.kind, d.hc, slots, cx, cy, d.fx, d.fy, false)
        end
        d.stage, d.at = 2, now + 4
    elseif d.stage == 2 then
        local ids = {}
        for _, u in ipairs(d.hus) do ids[#ids + 1] = u.id end
        if #ids > 0 and d.hc[1] then pcall(Game.AttackMany, ids, d.hc[1].id) end
        d.stage, d.at, d.started = 3, now + 45, now
    elseif d.stage == 3 then
        local hc, hus = 0, 0
        local alive = {}
        local r = Game.UnitsFlat({ 1, 2 }, { Buildings = false })
        for i = 1, r.N do alive[r.Id[i]] = true end
        for _, id in ipairs(d.hc_ids) do if alive[id] then hc = hc + 1 end end
        for id in pairs(NW.duel_ids) do if alive[id] then hus = hus + 1 end end
        NW.say(string.format("Duel (%s) after 45 s: muskets %d/%d, hussars %d/%d", d.kind, hc, #d.hc_ids, hus, #d.hus), 6)
        NW.duel, NW.duel_ids = nil, nil
    end
end

NW.METER_MAX = 12     -- capture meter (a lone soldier needs 12 s, a formed company 3-4 s)
NW.SUPPLY_R = 15      -- tiles from an own building (or 10 from a held objective) = in supply
NW.WINTER_FIRST, NW.WINTER_EVERY, NW.WINTER_LEN = 600, 720, 150
NW.GA_FIRST, NW.GA_EVERY = 900, 600

local function cfg()
    local function num(v, lo, hi, d) v = tonumber(v) or d; return math.floor(math.max(lo, math.min(hi, v))) end
    local ev = S.events or "On"
    return {
        target = num(S.victory_points, 300, 5000, 1500),
        many = (S.objectives or "Normal") ~= "Few",
        corps = S.corps or "Normal",
        imperial = (S.start_age or "Imperial") ~= "Castle",
        bonus = num(S.start_bonus, 0, 5000, 1000),
        rearm = S.rearm ~= false,
        events = ev ~= "Off",
        winter = ev == "On",
        reinf = num(S.reinforce_minutes, 2, 10, 4) * 60,
    }
end

-- Shared with the modules (scripts/*.lua, Wololoader's require): constants and settings.
NW.U, NW.C, NW.RES, NW.SND, NW.cfg = U, C, RES, SND, cfg
require("terrain")(NW)     -- NW.T: land, reachable area, spots for objectives and buildings
require("camp")(NW)        -- NW.camp: the military camp at the start, the war chest
require("march")(NW)       -- NW.M: drilled groups that march in formation
require("ai")(NW)          -- NW.AI: the computer players' generals

-- Objective letters on the map (Wololoader 0.7.5 UI "World" / "MinimapAt"): a big letter over each
-- flag in the holder's colour (dark outline under it), and a small one on the minimap. Local to
-- each player; created after the objectives are known, updated once a second.
NW.labels = {}
function NW.labels_destroy()
    for _, l in ipairs(NW.labels) do
        for _, e in ipairs(l) do pcall(e.Destroy, e) end
    end
    NW.labels = {}
end
function NW.labels_make()
    NW.labels_destroy()
    for i, o in ipairs(NW.objs) do
        local made = {}
        local function lab(props)
            local ok, e = pcall(UI.CreateLabel, UI, props)
            if ok and e then made[#made + 1] = e return e end
        end
        local function setp(e, k, v) if e then pcall(function() e[k] = v end) end end
        local shadow = lab({ Text = o.letter, Size = { 64, 56 }, Position = { 2, -44 }, Align = "Center", TextColor = "#1a1008", Color = false })
        local main = lab({ Text = o.letter, Size = { 64, 56 }, Position = { 0, -46 }, Align = "Center", TextColor = "#e8dcc0", Color = false })
        -- minimap: the letter in the holder's colour with a dark outline (four dark copies around it)
        for _, d in ipairs({ { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } }) do
            local sh = lab({ Text = o.letter, Size = { 18, 18 }, Position = d, Align = "Center", TextColor = "#120a04", Color = false })
            setp(sh, "Bold", true); setp(sh, "TextSize", 13); setp(sh, "MinimapAt", { o.x, o.y })
        end
        local mini = lab({ Text = o.letter, Size = { 18, 18 }, Position = { 0, 0 }, Align = "Center", TextColor = "#ffffff", Color = false })
        for _, e in ipairs({ shadow, main }) do
            setp(e, "Font", "Title"); setp(e, "TextSize", 48); setp(e, "World", { o.x, o.y })
        end
        setp(mini, "Bold", true); setp(mini, "TextSize", 13); setp(mini, "MinimapAt", { o.x, o.y })
        -- without World support (older Wololoader) the labels would sit at the screen's corner
        if not (main and main.World) then for _, e in ipairs(made) do pcall(e.Destroy, e) end made = {} end
        NW.labels[i] = made
        made.main, made.mini = main, mini
    end
end
-- The holder's player colour (the game's default colour of that player number: 1 blue, 2 red,
-- 3 green, 4 yellow, 5 cyan, 6 purple, 7 grey, 8 orange); neutral = parchment; fighting = amber.
-- Returns the letter colour and the plate border colour.
NW.PLAYER_COLOURS = { "#4f7dff", "#f0352c", "#36c445", "#f6d61e", "#3ed9d9", "#bb55ea", "#b4b4b4", "#ff9022" }
function NW.objective_colours(o)
    if o.contested then return "#ffffff", "#ffa020" end
    if o.team and o.owner_pid and o.owner_pid > 0 then
        local c = NW.PLAYER_COLOURS[o.owner_pid] or "#ffffff"
        return c, c
    end
    return "#e6dcc4", "#7a6c58"
end
function NW.labels_update()
    for i, o in ipairs(NW.objs) do
        local l = NW.labels[i]
        if l and l.main then
            local text = NW.objective_colours(o)
            NW.hud_set("lbl" .. i, l.main, "TextColor", text)
            NW.hud_set("lmb" .. i, l.mini, "TextColor", text)
        end
    end
end

function NW.say(text, color)
    UI.Chat(text, { From = "Headquarters", Color = color })
    print("NW: " .. text)
end

function NW.play(path)
    if type(path) == "table" then path = path[1 + math.floor((Game.Time or 0) * 3) % #path] end
    pcall(Sound.PlayFile, path)
end

-- The march (1.2): mod.json "music" of the game mode (Wololoader 0.7.5 plays it at the start of
-- every match of the mode, also a loaded one, and stops it at the end screen; the setting "music"
-- switches it off). The script only stops it at the victory.
function NW.music(on)
    if not on and Sound.StopMusic then Sound.StopMusic() end
end

function NW.clock(s)
    s = math.max(0, math.floor(s + 0.5))
    return string.format("%d:%02d", s // 60, s % 60)
end

function NW.map_size() return (Game.MapSize and Game.MapSize()) or 120 end

function NW.clamp_xy(x, y)
    local m = NW.map_size()
    return math.max(2, math.min(m - 3, x)), math.max(2, math.min(m - 3, y))
end

function NW.res(p, key) return math.floor((p:GetResource(key) or 0) + 0.5) end

-- ---------------------------------------------------------------------------------------------
-- Teams: players that are not enemies of each other (both ways) are one side. The lead is the
-- lowest player id; lists are sorted by id so every machine walks them in the same order.
-- ---------------------------------------------------------------------------------------------
function NW.build_teams()
    local ps = Game.Players()
    table.sort(ps, function(a, b) return a.Id < b.Id end)
    NW.players, NW.teams, NW.team_of = ps, {}, {}
    for _, p in ipairs(ps) do
        local home = nil
        for _, t in ipairs(NW.teams) do
            local lead = t.members[1]
            if not p:IsEnemy(lead) and not lead:IsEnemy(p) then home = t break end
        end
        if not home then home = { lead = p.Id, members = {}, vp = 0 }; NW.teams[#NW.teams + 1] = home end
        home.members[#home.members + 1] = p
        NW.team_of[p.Id] = home
    end
end

function NW.team_name(t)
    if not t then return "nobody" end
    if #t.members == 1 then return "Player " .. t.lead end
    local ids = {}
    for _, p in ipairs(t.members) do ids[#ids + 1] = tostring(p.Id) end
    return "Players " .. table.concat(ids, ", ")
end

function NW.my_team() local me = Game.LocalPlayer return me and NW.team_of[me.Id] end

-- Enemy SOLDIERS near a point. Snapshots of enemy units must leave out the map revealers (837)
-- every player has at every objective, and flares (274): with them in, a marching group "met the
-- enemy" at every objective and stopped there, and volleys were fired at revealers (1.1 bug:
-- troops stopped after taking an objective, the AI bunched on it). Cached for one game moment.
NW.NOT_SOLDIER = { 837, 274 }
NW.snap_cache = {}
function NW.enemy_snap(p)
    local t = Game.Time or 0
    local c = NW.snap_cache[p.Id]
    if c and c.t == t then return c.s end
    local ids = NW.enemy_ids(p)
    local snap = #ids > 0 and Game.Snapshot(ids, { Buildings = false, Alive = true, ExceptTypes = NW.NOT_SOLDIER }) or nil
    NW.snap_cache[p.Id] = { t = t, s = snap }
    return snap
end

function NW.enemy_ids(p)
    local out = {}
    for _, q in ipairs(NW.players) do if q.Id ~= p.Id and p:IsEnemy(q) then out[#out + 1] = q.Id end end
    return out
end

-- where a player's reinforcements appear: the headquarters (camp.lua), else the first Town
-- Center (a map without the mode's camp), else any building
function NW.home(p)
    local hq = NW.hq_of and NW.hq_of[p.Id]
    if hq then return hq[1], hq[2] end
    local r = Game.UnitsFlat(p, { Buildings = true })
    for i = 1, r.N do if U.TC[r.Type[i]] and r.Built[i] then return r.X[i], r.Y[i] end end
    for i = 1, r.N do if U.TC[r.Type[i]] then return r.X[i], r.Y[i] end end
    if r.N > 0 then return r.X[1], r.Y[1] end
    return nil
end

-- ---------------------------------------------------------------------------------------------
-- Drawing up troops: slots for a line or a square, and which unit goes where
-- ---------------------------------------------------------------------------------------------
-- Line slots around (cx, cy) facing (dx, dy) (unit vector). groups = { front, infantry, horse, guns },
-- each a list of { id, x, y }. Returns { [id] = { x, y } }.
function NW.line_slots(cx, cy, dx, dy, groups)
    local px, py = -dy, dx                     -- along the line
    local SP, RS, WIDTH = 1.0, 1.15, 14
    local out, rank, half_w = {}, 0, 2
    local function place(list, offset_fn)
        local slots = {}
        for i = 1, #list do local sx, sy = offset_fn(i, #list); slots[i] = { cx + px * sx + dx * sy, cy + py * sx + dy * sy } end
        -- left-to-right units take left-to-right slots, so nobody walks through the line
        local function along(x, y) return (x - cx) * px + (y - cy) * py end
        table.sort(list, function(a, b) local pa, pb = along(a.x, a.y), along(b.x, b.y) if pa ~= pb then return pa < pb end return a.id < b.id end)
        table.sort(slots, function(a, b) return along(a[1], a[2]) < along(b[1], b[2]) end)
        for i, u in ipairs(list) do out[u.id] = slots[i] end
    end
    local function ranks(list)
        if #list == 0 then return end
        local per = math.min(WIDTH, math.max(1, math.ceil(#list / math.ceil(#list / WIDTH))))
        local first = rank
        place(list, function(i, n)
            local r = (i - 1) // per
            local in_row = math.min(per, n - r * per)
            local j = (i - 1) % per
            return (j - (in_row - 1) / 2) * SP + ((first + r) % 2) * 0.5, -(first + r) * RS
        end)
        rank = first + math.ceil(#list / per)
        half_w = math.max(half_w, (per - 1) / 2 * SP + 0.5)
    end
    ranks(groups[1])
    ranks(groups[2])
    -- cavalry on both wings, two deep, two tiles clear of the line's ends
    local horse = groups[3]
    if #horse > 0 then
        local left, right = {}, {}
        for i, u in ipairs(horse) do if i % 2 == 1 then left[#left + 1] = u else right[#right + 1] = u end end
        local function wing(list, side)
            place(list, function(i)
                local col, row = (i - 1) // 2, (i - 1) % 2
                return side * (half_w + 2 + col * 1.3), -row * 1.4 - 0.3
            end)
        end
        wing(left, -1); wing(right, 1)
    end
    -- guns behind the middle of the line
    place(groups[4], function(i, n) return (i - (n + 1) / 2) * 2.2, -(math.max(rank, 1) * RS + 2.5) end)
    return out
end

-- Square: the foot on the four sides (facing out), horse and guns inside.
function NW.square_slots(cx, cy, foot, inner)
    local out = {}
    local n = #foot
    if n > 0 then
        local side = math.max(2, math.ceil(n / 4)) * 1.0
        local per_side = math.ceil(n / 4)
        local slots = {}
        local corners = { { -1, -1, 1, 0 }, { 1, -1, 0, 1 }, { 1, 1, -1, 0 }, { -1, 1, 0, -1 } }
        for s = 1, 4 do
            local c = corners[s]
            for k = 0, per_side - 1 do
                if #slots < n then
                    local t = per_side > 1 and (k / per_side) * 2 * side or 0
                    slots[#slots + 1] = { cx + c[1] * side + c[3] * t, cy + c[2] * side + c[4] * t }
                end
            end
        end
        local function ang(x, y) return math.atan(y - cy, x - cx) end
        table.sort(foot, function(a, b) local pa, pb = ang(a.x, a.y), ang(b.x, b.y) if pa ~= pb then return pa < pb end return a.id < b.id end)
        table.sort(slots, function(a, b) return ang(a[1], a[2]) < ang(b[1], b[2]) end)
        for i, u in ipairs(foot) do out[u.id] = slots[i] end
    end
    local cols = math.max(1, math.ceil(math.sqrt(#inner)))
    table.sort(inner, function(a, b) return a.id < b.id end)
    for i, u in ipairs(inner) do
        local r, c = (i - 1) // cols, (i - 1) % cols
        out[u.id] = { cx + (c - (cols - 1) / 2) * 1.2, cy + (r - (cols - 1) / 2) * 1.2 }
    end
    return out
end

-- Split units into the line's groups by class
function NW.groups_of(units)
    local g = { {}, {}, {}, {} }
    for _, u in ipairs(units) do
        local k = C.FRONT[u.class] and 1 or C.INFANTRY[u.class] and 2 or C.HORSE[u.class] and 3 or C.GUNS[u.class] and 4 or 2
        g[k][#g[k] + 1] = u
    end
    return g
end

-- Where is the enemy? Nearest enemy soldier to (x, y), else building, else the map middle.
function NW.enemy_dir(p, x, y)
    local ids = NW.enemy_ids(p)
    local tx, ty
    if #ids > 0 then
        local _, ux, uy = NW.enemy_snap(p):Nearest(x, y)
        if ux then tx, ty = ux, uy else
            local _, bx, by = Game.Snapshot(ids, { Buildings = true }):Nearest(x, y)
            tx, ty = bx, by
        end
    end
    if not tx then local m = NW.map_size() / 2; tx, ty = m, m end
    local dx, dy = tx - x, ty - y
    local len = math.sqrt(dx * dx + dy * dy)
    if len < 0.5 then return 1, 0, tx, ty end
    return dx / len, dy / len, tx, ty
end

-- Send everyone to their slot (each unit its own point: one move order per unit)
function NW.move_to_slots(slots, units)
    for _, u in ipairs(units) do
        local s = slots[u.id]
        if s then
            local x, y = NW.clamp_xy(s[1], s[2])
            pcall(Game.MoveMany, u.id, x, y)
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- Drill orders (the local player's selection). Each returns false and a reason when it cannot.
-- ---------------------------------------------------------------------------------------------
NW.DRILL = {}
function NW.my_soldiers(filter)
    local me = Game.LocalPlayer
    if not me then return {}, me end
    local out = {}
    for _, u in ipairs(Game.Selected()) do
        if u.Owner and u.Owner.Id == me.Id and not u.IsBuilding and C.MILITARY[u.Class] and (not filter or filter[u.Class]) then
            out[#out + 1] = { id = u.Id, x = u.X, y = u.Y, class = u.Class, type = u.Type }
        end
    end
    return out, me
end
function NW.centroid(list)
    local sx, sy = 0, 0
    for _, u in ipairs(list) do sx, sy = sx + u.x, sy + u.y end
    return sx / #list, sy / #list
end

function NW.DRILL.line()
    local units, me = NW.my_soldiers()
    if #units == 0 then return false, "Select some soldiers first." end
    local cx, cy = NW.centroid(units)
    local dx, dy = NW.enemy_dir(me, cx, cy)
    local slots = NW.line_slots(cx, cy, dx, dy, NW.groups_of(units))
    NW.move_to_slots(slots, units)
    -- a drilled group: a right-click move now marches it in this formation (march.lua)
    NW.M.make(me.Id, "line", units, slots, cx, cy, dx, dy, true)
    return true, "Form line! (" .. #units .. " soldiers; right-click to march in line)"
end

function NW.DRILL.square()
    local units = NW.my_soldiers()
    if #units == 0 then return false, "Select some soldiers first." end
    local cx, cy = NW.centroid(units)
    local foot, inner = {}, {}
    for _, u in ipairs(units) do
        if C.HORSE[u.class] or C.GUNS[u.class] then inner[#inner + 1] = u else foot[#foot + 1] = u end
    end
    local slots = NW.square_slots(cx, cy, foot, inner)
    NW.move_to_slots(slots, units)
    local all = {}
    for _, u in ipairs(foot) do all[#all + 1] = u end
    for _, u in ipairs(inner) do all[#all + 1] = u end
    NW.M.make(Game.LocalPlayer.Id, "square", all, slots, cx, cy, 1, 0, true)
    return true, "Form square! (" .. #units .. " soldiers; right-click to march in square)"
end

-- Volley: the shooters split their fire over the nearest enemies (about 4 muskets per target),
-- each part of the line on the enemy in front of it, instead of everyone on one man.
-- Column: two files one behind the other, facing (dx, dy); muskets first, then the other foot,
-- the cavalry, the guns at the tail.
function NW.column_slots(cx, cy, dx, dy, units)
    local g = NW.groups_of(units)
    local order = {}
    for _, k in ipairs({ 1, 2, 3, 4 }) do
        table.sort(g[k], function(a, b) return a.id < b.id end)
        for _, u in ipairs(g[k]) do order[#order + 1] = u end
    end
    local px, py = -dy, dx
    local rows = math.ceil(#order / 2)
    local out = {}
    for i, u in ipairs(order) do
        local along = ((i - 1) % 2 == 0) and -0.6 or 0.6
        local fwd = (rows - 1) / 2 * 1.2 - ((i - 1) // 2) * 1.2
        out[u.id] = { cx + px * along + dx * fwd, cy + py * along + dy * fwd }
    end
    return out
end

function NW.DRILL.column()
    local units, me = NW.my_soldiers()
    if #units == 0 then return false, "Select some soldiers first." end
    local cx, cy = NW.centroid(units)
    local dx, dy = NW.enemy_dir(me, cx, cy)
    local slots = NW.column_slots(cx, cy, dx, dy, units)
    NW.move_to_slots(slots, units)
    NW.M.make(me.Id, "column", units, slots, cx, cy, dx, dy, true)
    return true, "Form column! (" .. #units .. " soldiers; right-click to march)"
end

function NW.volley(p, shooters)
    local cx, cy = NW.centroid(shooters)
    local ids = NW.enemy_ids(p)
    if #ids == 0 then return false, "No enemy to fire at." end
    local snap = NW.enemy_snap(p)
    local r = snap:InRange(cx, cy, NW.VOLLEY_R)
    local cand = {}
    for i = 1, r.N do
        local d = (r.X[i] - cx) ^ 2 + (r.Y[i] - cy) ^ 2
        cand[#cand + 1] = { id = r.Id[i], x = r.X[i], y = r.Y[i], d = d }
    end
    if #cand == 0 then
        local id, x, y = snap:Nearest(cx, cy, 20)
        if not id then return false, "No enemy within range." end
        cand[1] = { id = id, x = x, y = y, d = 0 }
    end
    table.sort(cand, function(a, b) if a.d ~= b.d then return a.d < b.d end return a.id < b.id end)
    local ntar = math.max(1, math.min(#cand, math.ceil(#shooters / 4)))
    local targets = {}
    for i = 1, ntar do targets[i] = cand[i] end
    local dx, dy = (targets[1].x - cx), (targets[1].y - cy)
    local px, py = -dy, dx
    local function along(x, y) return (x - cx) * px + (y - cy) * py end
    table.sort(shooters, function(a, b) local pa, pb = along(a.x, a.y), along(b.x, b.y) if pa ~= pb then return pa < pb end return a.id < b.id end)
    table.sort(targets, function(a, b) local pa, pb = along(a.x, a.y), along(b.x, b.y) if pa ~= pb then return pa < pb end return a.id < b.id end)
    local per = math.ceil(#shooters / ntar)
    for t = 1, ntar do
        local grp = {}
        for i = (t - 1) * per + 1, math.min(#shooters, t * per) do grp[#grp + 1] = shooters[i].id end
        if #grp > 0 then pcall(Game.AttackMany, grp, targets[t].id) end
    end
    return true, "Volley fire! " .. #shooters .. " muskets on " .. ntar .. (ntar == 1 and " target" or " targets")
end

-- Volley: the shooters split their fire over the nearest enemies (about 4 muskets per target),
-- each part of the line on the enemy in front of it, instead of everyone on one man.
function NW.DRILL.volley()
    local shooters, me = NW.my_soldiers(C.SHOOTERS)
    if #shooters == 0 then return false, "Select musketeers (Hand Cannoneers, Janissaries, Conquistadors) first." end
    for _, u in ipairs(shooters) do NW.M.drop(u.id) end       -- they leave their marching group
    local ok, msg = NW.volley(me, shooters)
    if ok then NW.play(SND.volley) end
    return ok, msg
end

-- Charge: cavalry ride for the guns first, then the muskets, then whatever is nearest (3 per target).
NW.CHARGE_PRIORITY = { { [13] = true, [55] = true, [51] = true, [54] = true }, { [44] = true, [0] = true, [23] = true }, nil }
function NW.charge(p, riders)
    local cx, cy = NW.centroid(riders)
    local ids = NW.enemy_ids(p)
    if #ids == 0 then return false, "No enemy to charge." end
    local r = NW.enemy_snap(p):InRange(cx, cy, 16)
    local best = {}
    for pri = 1, 3 do
        local want = NW.CHARGE_PRIORITY[pri]
        for i = 1, r.N do
            if not want or want[r.Class[i]] then
                best[#best + 1] = { id = r.Id[i], d = (r.X[i] - cx) ^ 2 + (r.Y[i] - cy) ^ 2 }
            end
        end
        if #best > 0 then break end
    end
    if #best == 0 then return false, "No enemy within 16 tiles to charge." end
    table.sort(best, function(a, b) if a.d ~= b.d then return a.d < b.d end return a.id < b.id end)
    table.sort(riders, function(a, b) return a.id < b.id end)
    local ntar = math.max(1, math.min(#best, math.ceil(#riders / 3)))
    for t = 1, ntar do
        local grp = {}
        for i = t, #riders, ntar do grp[#grp + 1] = riders[i].id end
        pcall(Game.AttackMany, grp, best[t].id)
    end
    return true, "Charge! " .. #riders .. " riders"
end
function NW.DRILL.charge()
    local riders, me = NW.my_soldiers(C.HORSE)
    if #riders == 0 then return false, "Select cavalry first." end
    for _, u in ipairs(riders) do NW.M.drop(u.id) end
    local ok, msg = NW.charge(me, riders)
    if ok then NW.play(SND.charge) end
    return ok, msg
end

function NW.run_drill(name)
    if not NW.active or NW.ended then return end
    local ok, msg = NW.DRILL[name]()
    if ok then
        local me = Game.LocalPlayer
        if me then me:AddResource(RES.drill, 1) end
        UI.Message(msg)
    else
        Sound.Play("CantDo")
        UI.Message(msg)
    end
end

-- ---------------------------------------------------------------------------------------------
-- Drill panel (bottom left, above the game's help-text box over the command panel). Local to each player.
-- ---------------------------------------------------------------------------------------------
-- The drill (1.2): Line, Square and Column are formations in the game's own formation buttons
-- (Game.AddFormation, Wololoader 0.7.5: next to Line, Box, Staggered and Flank in a military unit's
-- command panel); the small panel keeps Volley and Charge. All five keep their hotkeys.
NW.DRILL_BUTTONS = {
    { key = "volley", icon = "icons/commands/volley.png",       hotkey = "Alt+V", text = "Volley Fire (Alt+V): the selected muskets split their fire over the nearest enemies." },
    { key = "charge", icon = "icons/commands/charge.png",       hotkey = "Alt+C", text = "Charge (Alt+C): the selected cavalry ride for the enemy guns, then the muskets." },
}
NW.FORMATIONS = {
    { key = "line",   name = "NWFormLine",   icon = "drill_line",   hotkey = "Alt+L", text = "Line (Alt+L)",
      help = "Napoleonic line: muskets in two ranks facing the nearest enemy, other foot behind, cavalry on the wings, guns behind. Right-click to march in line; it halts, fires by rank and closes its gaps." },
    { key = "square", name = "NWFormSquare", icon = "drill_square", hotkey = "Alt+S", text = "Square (Alt+S)",
      help = "Square against cavalry: foot soldiers on four sides facing out, cavalry and guns inside. It marches as a square." },
    { key = "column", name = "NWFormColumn", icon = "reg_line",     hotkey = "Alt+K", text = "Column (Alt+K)",
      help = "March column: two files behind each other, the quickest way to move; it deploys into line when you choose Line." },
}
function NW.make_drill_panel()
    if NW.drill_ui ~= nil then return end
    -- bottom right, above the minimap: the game's help text for a command button grows up from the
    -- bottom left (long tooltips of the Castle's units reached y 440 at 768 px) and the 1.1 panel
    -- sat on top of it
    local ok, frame = pcall(UI.CreateFrame, UI, { Anchor = "BottomRight", Position = { 8, 182 }, Size = { 102, 70 },
        Color = "#2b1a0c", Transparency = 0.35, BorderColor = "#c8a046" })
    if not ok then NW.drill_ui = false return end
    local _, cap = pcall(UI.CreateLabel, UI, { Parent = frame, Position = { 6, 3 }, Size = { 90, 16 }, Text = "FIRE",
        TextColor = "#f2dc9b", Color = false, Align = "Left" })
    if cap then pcall(function() cap.Font = "Title"; cap.TextSize = 13 end) end
    local _, tip = pcall(UI.CreateLabel, UI, { Anchor = "BottomRight", Position = { 8, 256 }, Size = { 330, 46 }, Text = "",
        TextColor = "#f7e3a8", Color = "#2b1a0c", Transparency = 0.25, Visible = false })
    if tip then pcall(function() tip.Font = "Body"; tip.TextSize = 13 end) end
    for i, b in ipairs(NW.DRILL_BUTTONS) do
        local okb, btn = pcall(UI.CreateButton, UI, { Parent = frame, Position = { 6 + (i - 1) * 47, 22 }, Size = { 42, 42 },
            Text = "", Image = b.icon, Hotkey = b.hotkey, Color = false, BorderColor = false })
        if okb then
            btn:OnClick(function() NW.run_drill(b.key) end)
            btn:OnHover(function() if tip then tip.Text = b.text; tip.Visible = true end end)
            btn:OnLeave(function() if tip then tip.Visible = false end end)
        end
    end
    -- hotkeys of the formations: one-pixel buttons without a look (a hotkey fires only while its
    -- button is shown)
    for i, f in ipairs(NW.FORMATIONS) do
        local okb, btn = pcall(UI.CreateButton, UI, { Parent = frame, Position = { i, 68 }, Size = { 1, 1 }, Text = "",
            Hotkey = f.hotkey, Color = false, BorderColor = false })
        if okb then btn:OnClick(function() NW.run_drill(f.key) end) end
    end
    NW.drill_ui = { frame = frame, tip = tip }
end
function NW.register_formations()
    if not Game.AddFormation then return false end
    for _, f in ipairs(NW.FORMATIONS) do
        local spec = { name = f.name, icon = f.icon, text = f.text, help = f.help, mode = MODE, condition = false }
        if not pcall(Game.AddFormation, spec) then spec.icon = 32; pcall(Game.AddFormation, spec) end
    end
    return true
end
for _, f in ipairs(NW.FORMATIONS) do
    Game.OnCommand(f.name, function() NW.run_drill(f.key) end)
end
function NW.show_drill(on)
    if NW.drill_ui then pcall(function() NW.drill_ui.frame.Visible = on end) end
end

-- ---------------------------------------------------------------------------------------------
-- War Office: regiments at the headquarters (a Castle), page 2 (buttons 1..6). Runs on the clicker's machine.
-- ---------------------------------------------------------------------------------------------
NW.REGIMENTS = {
    { name = "NWLineInfantry", label = "Line Infantry", unit = U.HC, n = 8, cost = { food = 300, gold = 340 }, icon = "reg_line", fallback = 32,
      help = "8 Hand Cannoneers, drawn up in line by the headquarters." },
    { name = "NWGrenadiers", label = "Grenadiers", unit = U.JAN, n = 5, cost = { food = 250, gold = 230 }, icon = "reg_grenadier", fallback = 32,
      help = "5 Janissaries: tough musketeers for the front rank." },
    { name = "NWHussars", label = "Hussars", unit = U.HUSSAR, n = 5, cost = { food = 340 }, icon = "reg_hussar", fallback = 32,
      help = "5 Hussars: fast light cavalry, good against guns and skirmishers." },
    { name = "NWCuirassiers", label = "Cuirassiers", unit = U.CAV, n = 4, cost = { food = 220, gold = 260 }, icon = "reg_cuirassier", fallback = 32,
      help = "4 Cavaliers in breastplates: heavy cavalry to break a line." },
    { name = "NWArtillery", label = "Artillery Battery", unit = U.BOMB, n = 2, cost = { wood = 400, gold = 400 }, icon = "reg_artillery", fallback = 32,
      help = "2 Bombard Cannons: knock down buildings and break up squares." },
    { name = "NWDragoons", label = "Dragoons", unit = U.CONQ, n = 4, cost = { food = 220, gold = 250 }, icon = "reg_dragoon", fallback = 32,
      help = "4 Conquistadors: mounted musketeers." },
}
NW.REG_COOLDOWN = 45
-- the War Office is page 2 of the headquarters (a Castle, camp.lua); its page 2 is free
NW.REG_BUTTONS = { 1, 2, 3, 4, 5, 6 }
NW.reg_ready = {}    -- [regiment name] = game time it can be raised again (the local player's)
NW.RES_ID = { food = 0, wood = 1, stone = 2, gold = 3 }

function NW.cost_text(cost)
    local parts = {}
    for _, k in ipairs({ "food", "wood", "gold" }) do
        if cost[k] then parts[#parts + 1] = cost[k] .. " " .. k:sub(1, 1):upper() .. k:sub(2) end
    end
    return table.concat(parts, ", ")
end

function NW.can_raise(reg, p)
    if not NW.active or NW.ended or not p then return false end
    if (Game.Time or 0) < (NW.reg_ready[reg.name] or 0) then return false end
    for k, v in pairs(reg.cost) do
        if (p:GetResource(NW.RES_ID[k]) or 0) < v then return false end
    end
    return true
end

-- Spawn n units of one type drawn up in line near (x, y), facing the enemy (towards the map middle
-- when there is none). Used for regiments, the corps, reinforcements and the Grande Armee.
function NW.spawn_line(p, list, x, y)
    local dx, dy = NW.enemy_dir(p, x, y)
    local cx, cy = NW.clamp_xy(x + dx * 5, y + dy * 5)
    local fx, fy = NW.T.spot(cx, cy, 1, 12)        -- dry land the army can leave (terrain.lua)
    if not fx then fx, fy = Game.FreeSpot(cx, cy, 8) end
    if fx then cx, cy = fx, fy end
    local units, k = {}, 0
    for _, e in ipairs(list) do
        for _ = 1, e[2] do
            k = k + 1
            units[#units + 1] = { id = k, x = cx, y = cy, class = e[3], type = e[1] }
        end
    end
    local slots = NW.line_slots(cx, cy, dx, dy, NW.groups_of(units))
    table.sort(units, function(a, b) return a.id < b.id end)
    local by_type, order = {}, {}
    for _, u in ipairs(units) do
        local s = slots[u.id]
        local sx, sy = NW.clamp_xy(s[1], s[2])
        if not by_type[u.type] then by_type[u.type] = {}; order[#order + 1] = u.type end
        local c = by_type[u.type]
        c[#c + 1] = sx; c[#c + 1] = sy
    end
    for _, t in ipairs(order) do
        local ok, err = pcall(p.CreateUnits, p, t, by_type[t])
        if not ok then print("NW: CreateUnits " .. t .. " failed: " .. tostring(err)) end
    end
end

-- class of a unit type, for the line (from the table above; unknown = infantry rank)
NW.CLASS_OF = { [U.HC] = 44, [U.JAN] = 44, [U.EJAN] = 44, [U.BOMB] = 13, [U.HUSSAR] = 12, [U.CAV] = 12,
                [U.PALADIN] = 12, [U.CONQ] = 23 }
function NW.army(spec)    -- { {type, n}, ... } -> { {type, n, class}, ... } without empty entries
    local out = {}
    for _, e in ipairs(spec) do
        if e[2] > 0 then out[#out + 1] = { e[1], e[2], NW.CLASS_OF[e[1]] or 6 } end
    end
    return out
end

function NW.register_war_office()
    if not Game.AddCommand then return end
    for i, reg in ipairs(NW.REGIMENTS) do
        local spec = {
            building = NW.camp.HQ, page = 2, button = NW.REG_BUTTONS[i], icon = reg.icon, name = reg.name,
            text = "Raise " .. reg.label .. " (" .. NW.cost_text(reg.cost) .. ")",
            help = "War Office: " .. reg.help .. " Cost: " .. NW.cost_text(reg.cost) .. ". Ready again " .. NW.REG_COOLDOWN .. " s later.",
            condition = reg.name, condition_action = "disable",
        }
        if not pcall(Game.AddCommand, spec) then spec.icon = reg.fallback; pcall(Game.AddCommand, spec) end
    end
end
function NW.unregister_war_office()
    if not Game.RemoveCommand then return end
    for _, reg in ipairs(NW.REGIMENTS) do pcall(Game.RemoveCommand, reg.name) end
end
for _, reg in ipairs(NW.REGIMENTS) do
    Game.CommandCondition(reg.name, function(b) return NW.can_raise(reg, Game.LocalPlayer) end)
    Game.OnCommand(reg.name, function(b)
        local me = Game.LocalPlayer
        if not NW.can_raise(reg, me) then return end
        for k, v in pairs(reg.cost) do me:AddResource(NW.RES_ID[k], -v) end
        me:AddResource(RES.regs, 1)
        NW.reg_ready[reg.name] = (Game.Time or 0) + NW.REG_COOLDOWN
        local x, y = b.X, b.Y
        if not x then x, y = NW.home(me) end
        if x then NW.spawn_line(me, NW.army({ { reg.unit, reg.n } }), x, y) end
        NW.play(SND.ready)
        UI.Message(reg.label .. " raised!")
    end)
end

-- ---------------------------------------------------------------------------------------------
-- Objectives
-- ---------------------------------------------------------------------------------------------
-- Layout from the start positions: A in the middle of all of them (worth 2), one objective
-- between every two neighbouring sides (the flanks), and with "Normal" one forward post in front of
-- each side, at most 5. Every machine computes the same places.
function NW.layout_objectives(many)
    local sx, sy, n = 0, 0, 0
    for _, t in ipairs(NW.teams) do
        local tx, ty, k = 0, 0, 0
        for _, p in ipairs(t.members) do
            local s0 = NW.start_of[p.Id]
            if s0 then tx, ty, k = tx + s0[1], ty + s0[2], k + 1 end
        end
        if k > 0 then t.x, t.y = tx / k, ty / k; sx, sy, n = sx + tx, sy + ty, n + k end
    end
    local m = NW.map_size()
    local cx, cy = m / 2, m / 2
    if n > 0 then cx, cy = sx / n, sy / n end
    local pts = { { cx, cy, 2 } }
    local dirs, rad = {}, 0
    for _, t in ipairs(NW.teams) do
        if t.x then
            local d = math.sqrt((t.x - cx) ^ 2 + (t.y - cy) ^ 2)
            dirs[#dirs + 1] = { a = math.atan(t.y - cy, t.x - cx), lead = t.lead }
            rad = rad + d
        end
    end
    if #dirs >= 2 then
        rad = rad / #dirs
        table.sort(dirs, function(a, b) if a.a ~= b.a then return a.a < b.a end return a.lead < b.lead end)
        for i = 1, #dirs do
            local a1, a2 = dirs[i].a, dirs[i % #dirs + 1].a
            if a2 <= a1 then a2 = a2 + 2 * math.pi end
            local a = (a1 + a2) / 2
            if #pts < 5 then pts[#pts + 1] = { cx + math.cos(a) * rad * 0.62, cy + math.sin(a) * rad * 0.62, 1 } end
        end
        if many then
            for _, d in ipairs(dirs) do
                if #pts < 5 then pts[#pts + 1] = { cx + math.cos(d.a) * rad * 0.42, cy + math.sin(d.a) * rad * 0.42, 1 } end
            end
        end
    end
    NW.objs = {}
    -- each on walkable land of the players' area (no water, forest, shallows; terrain.lua),
    -- searched outwards from the planned point, at least 8 tiles from the others
    local placed = {}
    for _, q in ipairs(pts) do
        local x, y = NW.clamp_xy(q[1], q[2])
        x, y = math.max(6, math.min(m - 7, x)), math.max(6, math.min(m - 7, y))
        local ox, oy = NW.T.spot(x, y, 2, 30)
        local far = ox ~= nil
        for _, o in ipairs(placed) do
            if ox and (o.x - ox) ^ 2 + (o.y - oy) ^ 2 < 64 then far = false end
        end
        if far then
            local i = #placed + 1
            placed[i] = { x = ox, y = oy, value = q[3], letter = OBJ_LETTERS[i], name = OBJ_NAMES[i], flag = U.FLAGS[i],
                          team = nil, meter = 0, owner_pid = 0, flag_at = -100 }
        end
    end
    NW.objs = placed
end

-- Capture speed for one side at an objective: 1 per second, +1 for every 6 soldiers counting
-- formed soldiers twice (a soldier with 2 comrades within 1.6 tiles is in close order), at most 4.
function NW.capture_rate(list)
    local formed = 0
    for i = 1, #list do
        local near = 0
        for j = 1, #list do
            if i ~= j and (list[i].x - list[j].x) ^ 2 + (list[i].y - list[j].y) ^ 2 <= 1.6 * 1.6 then near = near + 1 end
        end
        if near >= 2 then formed = formed + 1 end
    end
    return math.min(4, 1 + (#list + formed) // 6)
end

-- One second of the objectives: who stands where, the meters, Victory Points.
function NW.update_objectives(flat, now)
    for _, o in ipairs(NW.objs) do
        local by_team, teams_here = {}, {}
        for i = 1, flat.N do
            local dx, dy = flat.X[i] - o.x, flat.Y[i] - o.y
            if dx * dx + dy * dy <= NW.CAP_R * NW.CAP_R and C.MILITARY[flat.Class[i]] then
                local t = NW.team_of[flat.Owner[i]]
                if t then
                    if not by_team[t] then by_team[t] = {}; teams_here[#teams_here + 1] = t end
                    local l = by_team[t]
                    l[#l + 1] = { x = flat.X[i], y = flat.Y[i], owner = flat.Owner[i] }
                end
            end
        end
        o.contested = #teams_here > 1
        o.capturing = nil
        if #teams_here == 1 then
            local t = teams_here[1]
            local rate = NW.capture_rate(by_team[t])
            if o.team == t then
                o.meter = math.min(NW.METER_MAX, o.meter + rate)
            else
                o.capturing = t
                if o.team then
                    o.meter = o.meter - rate
                    if o.meter <= 0 then
                        NW.say(o.letter .. " (" .. o.name .. ") is lost by " .. NW.team_name(o.team) .. "!", 2)
                        o.team, o.meter, o.owner_pid = nil, 0, 0
                    end
                else
                    if o.capt_team ~= t then o.capt_team, o.meter = t, 0 end   -- another side's progress is lost
                    o.meter = o.meter + rate
                    if o.meter >= NW.METER_MAX then
                        -- the flag goes to the side's player with most soldiers there (lowest id on a tie)
                        local count = {}
                        for _, u in ipairs(by_team[t]) do count[u.owner] = (count[u.owner] or 0) + 1 end
                        local best, bn = t.lead, -1
                        for _, p in ipairs(t.members) do
                            if (count[p.Id] or 0) > bn then best, bn = p.Id, count[p.Id] or 0 end
                        end
                        o.team, o.meter, o.owner_pid = t, NW.METER_MAX, best
                        Game.Player(best):AddResource(RES.caps, 1)
                        local mine = NW.my_team() == t
                        NW.say(o.letter .. " (" .. o.name .. ") is taken by " .. NW.team_name(t) .. "!", mine and 3 or 2)
                        if mine then NW.play(SND.fort) else Sound.Play("Attack") end
                    end
                end
            end
        end
        if o.team then o.team.vp = o.team.vp + o.value end
    end
end

-- Flags: one flag of the objective's letter, owned by the holder (Gaia when nobody holds it).
-- Wrong flags are taken away (Remove: no death); a missing one is made again after 6 s.
function NW.update_flags(now)
    local ids = { 0 }
    for _, p in ipairs(NW.players) do ids[#ids + 1] = p.Id end
    local r = Game.UnitsOfTypes(ids, U.FLAGS)
    for _, o in ipairs(NW.objs) do
        local want = o.team and o.owner_pid or 0
        local kept = false
        for i = 1, r.N do
            if r.Type[i] == o.flag and (r.X[i] - o.x) ^ 2 + (r.Y[i] - o.y) ^ 2 <= 9 then
                if r.Owner[i] == want and not kept then kept = true
                else pcall(Game.RemoveMany, r.Id[i]) end
            end
        end
        if not kept and now - o.flag_at >= 6 then
            o.flag_at = now
            local p = Game.Player(want)
            local ok, err
            if want == 0 then ok, err = pcall(p.CreateUnit, p, o.flag, o.x, o.y, { Capturable = false })
            else ok, err = pcall(p.CreateUnit, p, o.flag, o.x, o.y) end
            if not ok then print("NW: flag " .. o.letter .. " failed: " .. tostring(err)) end
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- Era events
-- ---------------------------------------------------------------------------------------------
NW.REINFORCEMENTS = {
    { "Line infantry from the depots", { { U.HC, 6 }, { U.HUSSAR, 2 } } },
    { "A grenadier battalion", { { U.JAN, 4 }, { U.CAV, 2 } } },
    { "A foot battery with its escort", { { U.HC, 5 }, { U.BOMB, 1 } } },
    { "Dragoons and light horse", { { U.CONQ, 3 }, { U.HUSSAR, 3 } } },
}
function NW.reinforce(k)
    local e = NW.REINFORCEMENTS[(k - 1) % #NW.REINFORCEMENTS + 1]
    local grow = 1 + (k - 1) // #NW.REINFORCEMENTS * 0.5
    local spec = {}
    for _, u in ipairs(e[2]) do spec[#spec + 1] = { u[1], math.floor(u[2] * grow + 0.5) } end
    for _, p in ipairs(NW.players) do
        local x, y = NW.home(p)
        if x then NW.spawn_line(p, NW.army(spec), x, y) end
    end
    NW.say("Reinforcements arrive at every headquarters: " .. e[1] .. ".")
    Sound.Play("TownRecall")
end

function NW.grande_armee()
    local lo, hi = nil, nil
    for _, t in ipairs(NW.teams) do
        if not lo or t.vp < lo.vp then lo = t end
        if not hi or t.vp > hi.vp then hi = t end
    end
    if not lo or #NW.teams < 2 then return end
    NW.ga_count = NW.ga_count + 1
    local target = cfg().target
    if hi.vp - lo.vp < target * 0.1 then
        -- nobody is far behind: a levee for everyone
        for _, p in ipairs(NW.players) do
            local x, y = NW.home(p)
            if x then NW.spawn_line(p, NW.army({ { U.HC, 5 }, { U.HUSSAR, 2 } }), x, y) end
        end
        NW.say("Levee en masse! The battle is even: every army gets 5 Hand Cannoneers and 2 Hussars.")
        Sound.Play("TownRecall")
        return
    end
    for _, p in ipairs(lo.members) do
        local x, y = NW.home(p)
        if x then
            NW.spawn_line(p, NW.army({ { U.HC, 12 }, { U.EJAN, 6 }, { U.PALADIN, 6 }, { U.BOMB, 3 } }), x, y)
        end
    end
    local mine = NW.my_team() == lo
    NW.say("The Grande Armee marches! " .. NW.team_name(lo) .. (#lo.members == 1 and " gets" or " get") ..
        " 12 Hand Cannoneers, 6 Elite Janissaries, 6 Paladins and 3 Bombard Cannons" ..
        (#lo.members > 1 and " each." or "."), mine and 3 or 2)
    if mine then Sound.Play("Objective") else Sound.Play("Attack") end
end

-- winter number w (1, 2, ...) starts at this time after the mode began
function NW.winter_start(w) return NW.WINTER_FIRST + (w - 1) * NW.WINTER_EVERY end
function NW.winter_now(t)
    if NW.force.winter_until and t < NW.force.winter_until then return true, NW.force.winter_until - t end
    if t < NW.WINTER_FIRST then return false end
    local w = (t - NW.WINTER_FIRST) // NW.WINTER_EVERY + 1
    local s = NW.winter_start(w)
    if t < s + NW.WINTER_LEN then return true, s + NW.WINTER_LEN - t end
    return false
end

-- General Winter, every 15 s while it lasts: a soldier is out of supply farther than SUPPLY_R tiles
-- from every building of its owner and 10 tiles from every objective its side holds; out of supply
-- and not in close order (2 comrades within 1.6 tiles) it may freeze: every 8th such soldier dies
-- (at least one when there are 3 or more). The choice walks the game's object order, the same on
-- every machine; the delete is sent by the owner's machine.
function NW.winter_attrition(flat)
    NW.winter_tick_n = (NW.winter_tick_n or 0) + 1
    local me = Game.LocalPlayer
    for _, p in ipairs(NW.players) do
        local team = NW.team_of[p.Id]
        local mine = {}
        for i = 1, flat.N do
            if flat.Owner[i] == p.Id and C.MILITARY[flat.Class[i]] then mine[#mine + 1] = i end
        end
        if #mine > 0 then
            local bsnap = Game.Snapshot(p, { Buildings = true })
            local msnap = Game.Snapshot(p, { Buildings = false })
            local cand = {}
            for _, i in ipairs(mine) do
                local x, y = flat.X[i], flat.Y[i]
                local supplied = bsnap:Nearest(x, y, NW.SUPPLY_R) ~= nil
                if not supplied then
                    for _, o in ipairs(NW.objs) do
                        if o.team == team and (o.x - x) ^ 2 + (o.y - y) ^ 2 <= 100 then supplied = true break end
                    end
                end
                if not supplied and msnap:InRange(x, y, 1.6).N < 3 then cand[#cand + 1] = flat.Id[i] end
            end
            if #cand >= 3 then
                local lost = {}
                local off = NW.winter_tick_n % 8
                for k = 1, #cand do if (k + off) % 8 == 0 then lost[#lost + 1] = cand[k] end end
                if #lost == 0 then lost[1] = cand[1] end
                pcall(Game.DeleteMany, lost)
                p:AddResource(RES.frozen, #lost)
                if me and me.Id == p.Id then
                    UI.Message("General Winter: " .. #lost .. (#lost == 1 and " soldier froze" or " soldiers froze") ..
                        " far from supply. Keep your troops near your buildings and objectives, or in close order.", { Color = 2 })
                end
            end
        end
    end
end

function NW.events(flat, now)
    local c = cfg()
    if not c.events then return end
    local t = now - NW.start
    -- reinforcements every c.reinf seconds
    local k = math.floor(t / c.reinf)
    if NW.force.reinf then NW.force.reinf = nil; NW.reinf_extra = (NW.reinf_extra or 0) + 1; NW.reinforce(k + NW.reinf_extra) end
    if k > NW.reinf_done then NW.reinf_done = k; NW.reinforce(k + (NW.reinf_extra or 0)) end
    -- Grande Armee
    local g = t >= NW.GA_FIRST and ((t - NW.GA_FIRST) // NW.GA_EVERY + 1) or 0
    if NW.force.ga then NW.force.ga = nil; NW.grande_armee() end
    if g > NW.ga_done then NW.ga_done = g; NW.grande_armee() end
    -- General Winter
    if c.winter then
        local w = t >= NW.WINTER_FIRST - 60 and ((t - NW.WINTER_FIRST + 60) // NW.WINTER_EVERY + 1) or 0
        if w > NW.winter_warned then
            NW.winter_warned = w
            NW.say("General Winter is coming in 60 seconds! Soldiers far from your buildings and held objectives, and not in close order, will freeze.", 2)
            Sound.Play("TownBell")
        end
        local cold = NW.winter_now(t)
        if cold and not NW.was_cold then
            NW.winters = NW.winters + 1
            NW.say("General Winter has come. It lasts " .. NW.clock(NW.WINTER_LEN) .. ".", 2)
        elseif not cold and NW.was_cold then
            NW.say("The thaw: General Winter is over.")
        end
        NW.was_cold = cold
        if cold and now - NW.winter_last >= 15 then
            NW.winter_last = now
            NW.winter_attrition(flat)
        end
    end
end

-- the next thing on the timetable, for the HUD: title text
function NW.next_event(now)
    local c = cfg()
    local t = now - NW.start
    if not c.events then return "HOLD THE OBJECTIVES" end
    if c.winter then
        local cold, left = NW.winter_now(t)
        if cold then return "GENERAL WINTER " .. NW.clock(left) end
    end
    local best, name = math.huge, nil
    local nr = (math.floor(t / c.reinf) + 1) * c.reinf - t
    if nr < best then best, name = nr, "REINFORCEMENTS" end
    local ng = (t < NW.GA_FIRST) and (NW.GA_FIRST - t) or (NW.GA_EVERY - (t - NW.GA_FIRST) % NW.GA_EVERY)
    if ng < best then best, name = ng, "GRANDE ARMEE" end
    if c.winter then
        local nw = (t < NW.WINTER_FIRST) and (NW.WINTER_FIRST - t) or (NW.WINTER_EVERY - (t - NW.WINTER_FIRST) % NW.WINTER_EVERY)
        if nw < best then best, name = nw, "WINTER" end
    end
    return name .. " IN " .. NW.clock(best)
end

-- Archers re-armed with muskets (every 2 s): the trained archer is taken away (no death) and a Hand
-- Cannoneer (a Cavalry Archer: a Conquistador) stands in its place. Owner's machine sends both.
function NW.rearm()
    local r = Game.UnitsOfTypes(NW.players, U.REARM_TYPES)
    for i = 1, r.N do
        local p = Game.Player(r.Owner[i])
        if p and pcall(Game.RemoveMany, r.Id[i]) then
            pcall(p.CreateUnit, p, U.REARM[r.Type[i]], r.X[i], r.Y[i])
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- HUD: parchment banner at the top right (Wololoader 0.7.5 Font support; a counter line otherwise)
-- ---------------------------------------------------------------------------------------------
NW.hud_cache = {}
function NW.hud_set(key, el, prop, value)
    if not el or NW.hud_cache[key] == value then return end
    NW.hud_cache[key] = value
    pcall(function() el[prop] = value end)
end
function NW.make_hud()
    local ok, f = pcall(UI.CreateFrame, UI, { Anchor = "TopRight", Position = { 6, 34 }, Size = { 300, 92 },
        Image = "icons/ui/hud_banner.png", Color = false, BorderColor = false })
    if not ok then return false end
    local function label(props)
        props.Parent = f
        props.Color = false
        local ok2, l = pcall(UI.CreateLabel, UI, props)
        return ok2 and l or nil
    end
    local title = label({ Text = "", Position = { 0, 10 }, Size = { 300, 20 }, Align = "Center", TextColor = "#4a2a10" })
    if not title or not pcall(function() title.Font = "Title"; title.TextSize = 15 end) then
        pcall(f.Destroy, f)
        return false
    end
    pcall(UI.CreateFrame, UI, { Parent = f, Position = { 40, 40 }, Size = { 20, 20 }, Image = "icons/vp.png", Color = false, BorderColor = false })
    local us = label({ Text = "", Position = { 62, 41 }, Size = { 110, 20 }, TextColor = "#1d3f8a" })
    local foe = label({ Text = "", Position = { 160, 41 }, Size = { 104, 20 }, TextColor = "#7a1a10", Align = "Right" })
    for _, l in ipairs({ us, foe }) do if l then pcall(function() l.Font = "BodyBold"; l.TextSize = 15 end) end end
    -- objective badges: a dark plate with a border and a bold letter, both in the holder's player
    -- colour (1.2: the plain letters' colours were hard to tell apart on the parchment)
    local letters, plates = {}, {}
    for i = 1, 5 do
        local okp, pl = pcall(UI.CreateFrame, UI, { Parent = f, Position = { 0, 60 }, Size = { 24, 22 }, Color = "#1e140a",
            BorderColor = "#8a7a60", Visible = false })
        plates[i] = okp and pl or nil
        local okl, l = pcall(UI.CreateLabel, UI, { Parent = f, Text = "", Position = { 0, 61 }, Size = { 24, 20 }, Align = "Center",
            TextColor = "#d8ccb0", Color = false, Visible = false })
        if okl and l then pcall(function() l.Font = "Title"; l.TextSize = 15; l.Bold = true end) end
        letters[i] = okl and l or nil
    end
    return { frame = f, title = title, us = us, foe = foe, letters = letters, plates = plates }
end

function NW.update_hud(now)
    if NW.hud == nil then NW.hud = NW.make_hud() end
    local mine = NW.my_team()
    local foe = nil
    for _, t in ipairs(NW.teams) do if t ~= mine and (not foe or t.vp > foe.vp) then foe = t end end
    local target = cfg().target
    if not NW.hud then
        NW.counter = NW.counter or UI:CreateCounter("")
        local parts = {}
        for _, o in ipairs(NW.objs) do parts[#parts + 1] = o.letter .. (o.team == mine and "+" or o.team and "-" or "") end
        NW.counter:SetText("Victory " .. (mine and mine.vp or 0) .. "/" .. target .. "  Foe " .. (foe and foe.vp or 0) ..
            "  [" .. table.concat(parts, " ") .. "]  " .. NW.next_event(now))
        return
    end
    local h = NW.hud
    NW.hud_set("title", h.title, "Text", NW.next_event(now))
    NW.hud_set("us", h.us, "Text", (mine and mine.vp or 0) .. " / " .. target)
    NW.hud_set("foe", h.foe, "Text", foe and ("foe " .. foe.vp) or "")
    local n = #NW.objs
    for i = 1, 5 do
        local o, l, pl = NW.objs[i], h.letters[i], h.plates[i]
        NW.hud_set("lv" .. i, l, "Visible", o ~= nil)
        NW.hud_set("pv" .. i, pl, "Visible", o ~= nil)
        if o then
            local x = 150 - n * 15 + (i - 1) * 30 + 3
            NW.hud_set("lp" .. i, l, "Position", { x, 61 })
            NW.hud_set("pp" .. i, pl, "Position", { x, 60 })
            local text, border = NW.objective_colours(o)
            NW.hud_set("lc" .. i, l, "TextColor", text)
            NW.hud_set("pc" .. i, pl, "BorderColor", border)
            NW.hud_set("lt" .. i, l, "Text", o.letter)
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- Statistics, victory
-- ---------------------------------------------------------------------------------------------
function NW.publish_stats()
    if not Game.SetModeStats then return end
    local values = {}
    for _, p in ipairs(NW.players) do
        local t = NW.team_of[p.Id]
        values[p.Id] = { t and t.vp or 0, NW.res(p, RES.caps), NW.res(p, RES.regs), NW.res(p, RES.drill), NW.res(p, RES.frozen) }
    end
    local held = {}
    for _, o in ipairs(NW.objs) do held[#held + 1] = o.letter .. ": " .. (o.team and ("P" .. o.owner_pid) or "-") end
    pcall(Game.SetModeStats, {
        title = "Napoleonic Wars",
        columns = { "Victory Points", "Objectives taken", "Regiments raised", "Drill orders", "Lost to winter" },
        values = values,
        summary = "Target " .. cfg().target .. " Victory Points  -  Objectives " .. table.concat(held, ", ") ..
            "  -  Winters: " .. NW.winters .. "  -  Grande Armee / Levee: " .. NW.ga_count,
    })
end

function NW.check_victory()
    local target = cfg().target
    local best = nil
    for _, t in ipairs(NW.teams) do
        if t.vp >= target and (not best or t.vp > best.vp) then best = t end
    end
    if not best or #NW.teams < 2 then return end
    NW.ended = true
    NW.music(false)
    local mine = NW.my_team() == best
    NW.say(NW.team_name(best) .. " reached " .. target .. " Victory Points - VICTORY!", 3)
    -- a short cue only: the end screen plays the game's own victory / defeat music (1.1 played the
    -- whole won1.mp3 here, and it ran on into the main menu)
    if Sound.PlayFile then pcall(Sound.PlayFile, mine and SND.won or SND.lost, 4) end
    NW.publish_stats()
    for _, p in ipairs(best.members) do p:Win(true) end
    for _, t in ipairs(NW.teams) do
        if t ~= best then for _, p in ipairs(t.members) do p:Defeat() end end
    end
end

-- Victory Points shown on the top bar (resource nw_vp of every member = the side's total; also what
-- a saved game keeps). One command per player when the value changed.
function NW.push_vp()
    NW.vp_shown = NW.vp_shown or {}
    for _, t in ipairs(NW.teams) do
        for _, p in ipairs(t.members) do
            if NW.vp_shown[p.Id] ~= t.vp then
                NW.vp_shown[p.Id] = t.vp
                p:SetResource(RES.vp, t.vp)
            end
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- Start, saved games
-- ---------------------------------------------------------------------------------------------
-- Start positions: where the map put each player's Town Center (removed by mod.json
-- "player_start": "nothing", Game.StartPosition); on a map without one, a ring around the middle.
function NW.find_starts()
    NW.start_of = {}
    local m = NW.map_size()
    for i, p in ipairs(NW.players) do
        local x, y
        if Game.StartPosition then x, y = Game.StartPosition(p) end
        if not x then
            local a = 2 * math.pi * (i - 1) / #NW.players
            x, y = m / 2 + math.cos(a) * m * 0.33, m / 2 + math.sin(a) * m * 0.33
        end
        NW.start_of[p.Id] = { x, y }
    end
end

function NW.setup_new(now)
    local c = cfg()
    NW.find_starts()
    local starts = {}
    for _, p in ipairs(NW.players) do starts[#starts + 1] = NW.start_of[p.Id] end
    NW.T.load(starts)
    NW.layout_objectives(c.many)
    local corps = ({
        Small = { { U.HC, 6 }, { U.JAN, 2 }, { U.HUSSAR, 2 }, { U.CAV, 2 }, { U.BOMB, 1 } },
        Normal = { { U.HC, 10 }, { U.JAN, 4 }, { U.HUSSAR, 4 }, { U.CAV, 3 }, { U.BOMB, 2 } },
        Large = { { U.HC, 16 }, { U.JAN, 6 }, { U.HUSSAR, 6 }, { U.CAV, 5 }, { U.BOMB, 3 } },
    })[c.corps]
    NW.hq_of = {}
    for _, p in ipairs(NW.players) do
        p:SetAge(c.imperial and 3 or 2)
        if c.imperial then pcall(p.Research, p, TECH_CHEMISTRY) end
        if p.ModifyAttribute then
            for _, m in ipairs(NW.MUSKETS) do
                pcall(p.ModifyAttribute, p, m[1], 12, m[2])
                pcall(p.ModifyAttribute, p, m[1], 1, m[3])
            end
        end
        if c.bonus > 0 then p:AddFood(c.bonus); p:AddWood(c.bonus); p:AddGold(c.bonus) end
        local s0 = NW.start_of[p.Id]
        local hq, fx, fy = NW.camp.build(p, s0[1], s0[2])
        NW.hq_of[p.Id] = hq
        if corps then
            local x, y = NW.T.spot(hq[1] + fx * 11, hq[2] + fy * 11, 1, 10)
            NW.spawn_line(p, NW.army(corps), x or hq[1], y or hq[2])
        end
        for _, o in ipairs(NW.objs) do pcall(p.CreateUnit, p, U.REVEALER, o.x, o.y) end
        p:SetResource(RES.state, 1)
    end
    local names = {}
    for _, o in ipairs(NW.objs) do names[#names + 1] = o.letter .. " " .. o.name .. (o.value > 1 and " (x2)" or "") end
    NW.say("1805. The armies take the field. Hold the objectives (" .. table.concat(names, ", ") .. ") to earn Victory Points: " ..
        c.target .. " wins. Drill: Line, Square and Column are in your soldiers' formation buttons (Alt+L, Alt+S, Alt+K); then right-click to march in formation. Alt+V volley, Alt+C charge. " ..
        "Regiments: headquarters (Castle), page 2. The war chest pays every 10 s, more for every objective you hold.")
end

-- A loaded game: objectives come back from their flags (the letter is the flag type), Victory
-- Points from the resource, the timetable from the game time.
function NW.resume(now)
    local ids = { 0 }
    for _, p in ipairs(NW.players) do ids[#ids + 1] = p.Id end
    local r = Game.UnitsOfTypes(ids, U.FLAGS)
    NW.objs = {}
    for i, ft in ipairs(U.FLAGS) do
        for k = 1, r.N do
            if r.Type[k] == ft then
                local owner = r.Owner[k]
                local t = owner ~= 0 and NW.team_of[owner] or nil
                NW.objs[#NW.objs + 1] = { x = r.X[k], y = r.Y[k], value = (i == 1) and 2 or 1, letter = OBJ_LETTERS[i],
                    name = OBJ_NAMES[i], flag = ft, team = t, meter = t and NW.METER_MAX or 0, owner_pid = t and owner or 0, flag_at = now }
                break
            end
        end
    end
    for _, t in ipairs(NW.teams) do
        for _, p in ipairs(t.members) do t.vp = math.max(t.vp, NW.res(p, RES.vp)) end
    end
    -- headquarters: each player's first Castle (camp.lua); start positions from them
    NW.hq_of, NW.start_of = {}, {}
    local starts = {}
    for _, p in ipairs(NW.players) do
        local hq = p:UnitsOfType(NW.camp.HQ)[1]
        if hq then NW.hq_of[p.Id] = { hq.X, hq.Y }; NW.start_of[p.Id] = { hq.X, hq.Y }; starts[#starts + 1] = { hq.X, hq.Y } end
    end
    NW.T.load(starts)
    local c = cfg()
    local t = now - NW.start
    NW.reinf_done = math.floor(t / c.reinf)
    NW.ga_done = t >= NW.GA_FIRST and ((t - NW.GA_FIRST) // NW.GA_EVERY + 1) or 0
    NW.winter_warned = t >= NW.WINTER_FIRST - 60 and ((t - NW.WINTER_FIRST + 60) // NW.WINTER_EVERY + 1) or 0
    NW.was_cold = NW.winter_now(t)
    NW.say("Napoleonic Wars continues: " .. #NW.objs .. " objectives, target " .. c.target .. " Victory Points.")
end

-- Saved games (Wololoader 0.7.5+, MODDING.md "Saved games"): the mode's state is copied into
-- Game.State when the game is saved and put back when the saved game is loaded, so objectives
-- (holders, capture meters), Victory Points, the events' timetable, regiment cooldowns, drilled
-- groups and the computer generals' plans continue where they were. Sides are saved by their lead
-- player's id (Player objects cannot be saved); groups and AI plans share tables, which Game.State
-- keeps shared. Game.StateVersion is the format of Game.State.nw (raise it and convert old
-- states in NW.load_state when the format changes).
Game.StateVersion = 1
local SAVED_FIELDS = { "start", "reinf_done", "ga_done", "winter_warned", "winters", "ga_count", "winter_last",
    "winter_tick_n", "was_cold", "reinf_extra", "force", "reg_ready", "next_pay", "hq_of", "start_of", "sq_on",
    "sq_last", "rng", "duel_n" }
function NW.save_state()
    if not NW.active then return end
    local st = { objs = {}, vp = {} }
    for _, k in ipairs(SAVED_FIELDS) do st[k] = NW[k] end
    local is_team = {}
    for _, t in ipairs(NW.teams) do is_team[t] = true end
    for i, o in ipairs(NW.objs) do   -- sides (o.team, o.capt_team, ...) as { side = lead player id }
        local c = {}
        for k, v in pairs(o) do c[k] = is_team[v] and { side = v.lead } or v end
        st.objs[i] = c
    end
    for _, t in ipairs(NW.teams) do st.vp[t.lead] = t.vp end
    st.march = { groups = NW.M.groups, of = NW.M.of, next_id = NW.M.next_id }
    st.ai = NW.AI.brain
    Game.State.nw = st
    print("NW: state saved: " .. NW.state_line())
end
-- one log line with what a saved game has to bring back (written when saving and after loading)
function NW.state_line()
    local held = {}
    for _, o in ipairs(NW.objs) do
        held[#held + 1] = o.letter .. ":" .. (o.team and ("P" .. o.team.lead) or "-") .. "/" .. math.floor(o.meter or 0)
    end
    local vps = {}
    for _, t in ipairs(NW.teams) do vps[#vps + 1] = "P" .. t.lead .. "=" .. t.vp end
    local groups = 0
    for _ in pairs(NW.M.groups) do groups = groups + 1 end
    local regs = {}
    for k, v in pairs(NW.reg_ready or {}) do regs[#regs + 1] = k .. "@" .. math.floor(v) end
    table.sort(regs)
    return "objectives " .. table.concat(held, " ") .. "; VP " .. table.concat(vps, " ") .. "; reinforcements " ..
        NW.reinf_done .. ", winters " .. NW.winters .. ", grande armee " .. NW.ga_done .. ", next pay " .. NW.next_pay ..
        ", groups " .. groups .. ", cooldowns " .. table.concat(regs, " ")
end

function NW.load_state(st, version)
    if not NW.active or NW.ended or type(st) ~= "table" then return false end
    if version ~= 1 then print("NW: saved state version " .. tostring(version) .. " is not known, rebuilding from the map") return false end
    for _, k in ipairs(SAVED_FIELDS) do if st[k] ~= nil then NW[k] = st[k] end end
    NW.force, NW.reg_ready = NW.force or {}, NW.reg_ready or {}
    NW.hq_of, NW.start_of = NW.hq_of or {}, NW.start_of or {}
    NW.sq_on, NW.sq_last = NW.sq_on or {}, NW.sq_last or {}
    NW.objs = {}
    for i, c in ipairs(st.objs or {}) do
        for k, v in pairs(c) do
            if type(v) == "table" and v.side then c[k] = NW.team_of[v.side] or nil end
        end
        NW.objs[i] = c
    end
    for _, t in ipairs(NW.teams) do t.vp = (st.vp or {})[t.lead] or t.vp end
    local m = st.march or {}
    NW.M.groups, NW.M.of, NW.M.next_id = m.groups or {}, m.of or {}, m.next_id or 1
    NW.AI.brain = st.ai or {}
    -- the local player's drilled groups catch its right-clicks again (Game.TagUnits is per match)
    if Game.TagUnits then
        local ids = {}
        for gid in pairs(NW.M.groups) do ids[#ids + 1] = gid end
        table.sort(ids)
        for _, gid in ipairs(ids) do
            local g = NW.M.groups[gid]
            if g.tagged then Game.TagUnits(g.ids, g.id) end
        end
    end
    local starts = {}
    for _, p in ipairs(NW.players) do if NW.start_of[p.Id] then starts[#starts + 1] = NW.start_of[p.Id] end end
    NW.T.load(starts)
    NW.vp_shown = {}
    NW.labels_make()
    print("NW: state loaded: " .. NW.state_line())
    NW.say("Napoleonic Wars continues: " .. #NW.objs .. " objectives, target " .. cfg().target .. " Victory Points.")
    return true
end
if Game.OnSave then
    Game.OnSave(NW.save_state)
    Game.OnLoad(function(st, version)
        if not NW.active or NW.ended or not st.nw then return end
        if not NW.load_state(st.nw, version) then NW.resume(math.max(0, Game.Time or 0)); NW.labels_make() end
    end)
end

Game.OnStart(function()
    NW.active = (Game.Mode() == MODE)
    NW.ended = false
    NW.objs, NW.teams, NW.players, NW.team_of = {}, {}, {}, {}
    NW.reinf_done, NW.ga_done, NW.winter_warned, NW.winters, NW.ga_count = 0, 0, 0, 0, 0
    NW.winter_last, NW.winter_tick_n, NW.was_cold, NW.reinf_extra = -100, 0, false, 0
    NW.force, NW.reg_ready, NW.vp_shown, NW.hud_cache = {}, {}, {}, {}
    NW.M.reset()
    NW.AI.reset()
    NW.sq_on, NW.sq_last = {}, {}
    NW.hq_of, NW.start_of, NW.next_pay = {}, {}, 10
    NW.labels_destroy()
    if not NW.active then
        NW.unregister_war_office()
        NW.show_drill(false)
        if NW.hud then pcall(function() NW.hud.frame.Visible = false end) end
        return
    end
    if not Game.LocalPlayer then NW.ended = true return end
    NW.start = 0                              -- the timetable counts from the start of the match
    local now = math.max(0, Game.Time or 0)
    NW.build_teams()
    NW.register_war_office()
    NW.register_formations()
    NW.make_drill_panel()
    NW.show_drill(true)
    if NW.hud then pcall(function() NW.hud.frame.Visible = true end) end
    local saved = 0
    for _, p in ipairs(NW.players) do saved = math.max(saved, NW.res(p, RES.state)) end
    if saved > 0 then
        -- a loaded game: with Wololoader 0.7.5+ the whole mode state comes back in Game.OnLoad
        -- (NW.load_state below); a game saved without it is rebuilt from the flags and resources
        if not (Game.State and Game.State.nw) then NW.resume(now) end
    else
        NW.setup_new(now)
    end
    NW.labels_make()
    local me = Game.LocalPlayer
    print("NW: start, " .. #NW.players .. " players, " .. #NW.teams .. " sides, " .. #NW.objs .. " objectives, pop " ..
        tostring(me:GetResource(11)) .. " / headroom " .. tostring(me:GetResource(4)))
end)

Game.OnSecond(function()
    if not NW.active or NW.ended then return end
    local now = math.max(0, Game.Time or 0)
    local flat = Game.UnitsFlat(NW.players, { Buildings = false })
    NW.update_objectives(flat, now)
    NW.update_flags(now)
    NW.push_vp()
    NW.check_victory()
    if NW.ended then NW.update_hud(now) return end
    if cfg().rearm and math.floor(now) % 2 == 0 then NW.rearm() end
    NW.events(flat, now)
    if now >= NW.next_pay then NW.next_pay = now + 10; NW.camp.income() end
    -- soldiers by owner (for the marching groups) and enemies near a point
    local by_owner = {}
    for i = 1, flat.N do
        if C.MILITARY[flat.Class[i]] then
            local o = flat.Owner[i]
            by_owner[o] = by_owner[o] or {}
            by_owner[o][flat.Id[i]] = { flat.X[i], flat.Y[i] }
        end
    end
    local snaps = {}
    NW.M.discipline_snap = function(owner) return NW.enemy_snap(Game.Player(owner)) end
    NW.M.step(function(owner) return by_owner[owner] or {} end, function(owner, x, y, r)
        if not snaps[owner] then snaps[owner] = NW.enemy_snap(Game.Player(owner)) or false end
        return snaps[owner] and snaps[owner]:Nearest(x, y, r) ~= nil
    end)
    for _, p in ipairs(NW.players) do
        if p.IsComputer then NW.AI.think(p, flat, now) end
    end
    NW.formed_bonus(now)
    NW.duel_step(now)
    NW.ctest_step(now)
    NW.dtest_step(now)
    NW.update_hud(now)
    NW.labels_update()
    NW.publish_stats()
end)

-- The player's right-click with only drilled soldiers selected (march.lua): march in formation.
if Game.OnGroupOrder then
    Game.OnGroupOrder(function(x, y, ids)
        if NW.active and not NW.ended then NW.M.on_player_order(x, y, ids) end
    end)
end

-- Console commands (Dev console: cmds(), cmd("winter")). Single player, or the multiplayer host with
-- cheats on; every machine runs them in the same turn, so the mode's state changes the same way.
if Game.OnConsoleCommand then
    Game.OnConsoleCommand("vp", "Napoleonic Wars: cmd(\"vp\", n) gives n Victory Points to Player 1's side", function(n)
        if not NW.active or NW.ended then return end
        local t = NW.team_of[1] or NW.teams[1]
        if t then t.vp = t.vp + (n or 0); NW.say("Console: +" .. (n or 0) .. " Victory Points for " .. NW.team_name(t) .. ".", 6) end
    end)
    Game.OnConsoleCommand("winter", "Napoleonic Wars: General Winter starts now", function()
        if not NW.active or NW.ended then return end
        NW.force.winter_until = math.max(0, Game.Time or 0) - NW.start + NW.WINTER_LEN
    end)
    Game.OnConsoleCommand("reinforce", "Napoleonic Wars: the next reinforcements arrive now", function()
        if NW.active and not NW.ended then NW.force.reinf = true end
    end)
    Game.OnConsoleCommand("objectives", "Napoleonic Wars: writes the objectives, their holders and flags to the log", function()
        if not NW.active then return end
        local ids = { 0 }
        for _, p in ipairs(NW.players) do ids[#ids + 1] = p.Id end
        local r = Game.UnitsOfTypes(ids, U.FLAGS)
        for _, o in ipairs(NW.objs) do
            local flags = {}
            for i = 1, r.N do if r.Type[i] == o.flag then flags[#flags + 1] = "P" .. r.Owner[i] .. "@" .. math.floor(r.X[i]) .. "," .. math.floor(r.Y[i]) end end
            print(string.format("NW: %s %s at %.1f,%.1f value %d holder %s meter %d flags %s", o.letter, o.name, o.x, o.y, o.value,
                o.team and NW.team_name(o.team) or "-", o.meter, table.concat(flags, " ")))
        end
        for _, t in ipairs(NW.teams) do print("NW: side " .. NW.team_name(t) .. " " .. t.vp .. " VP") end
    end)
    -- Balance test (1.3): cmd("duel", n) puts 8 Hand Cannoneers of player 1 behind its camp
    -- (n = 1 loose, 2 in Line, 3 in Square) and 4 Hussars of player 2 14 tiles away that charge
    -- them; 45 s later the log says who is left ("NW: duel ...").
    Game.OnConsoleCommand("duel", "Napoleonic Wars: cmd(\"duel\", 1|2|3) 4 Hussars charge 8 muskets (loose, line, square)", function(n)
        if not NW.active or NW.ended or not NW.hq_of[1] or not Game.Player(2) then return end
        local kind = ({ "loose", "line", "square" })[n % 10] or "loose"
        local count = math.max(1, math.min(20, n // 10 > 0 and n // 10 or 8))
        NW.duel_n = (NW.duel_n or 0) + 1
        local x, y = NW.quiet_spot()
        local fx, fy = 1, 0
        if not x then return end
        local coords, hus = {}, {}
        for i = 1, count do
            local col, row = (i - 1) % 4, (i - 1) // 4
            local sp = kind == "loose" and 3 or 1
            table.insert(coords, x + (col - 1.5) * sp); table.insert(coords, y + row * sp)
        end
        for i = 1, 4 do table.insert(hus, x + fx * 14 + (i - 2.5) * 1.2); table.insert(hus, y + fy * 14) end
        Game.Player(1):CreateUnits(U.HC, coords)
        Game.Player(2):CreateUnits(U.HUSSAR, hus)
        NW.duel = { kind = kind, x = x, y = y, hx = x + fx * 14, hy = y + fy * 14, fx = fx, fy = fy,
                    stage = 1, at = (Game.Time or 0) + 3, count = count, before = {} }
        local r = Game.UnitsOfTypes(1, { U.HC })
        for i = 1, r.N do NW.duel.before[r.Id[i]] = true end
        NW.say("Duel (" .. kind .. "): 4 Hussars against " .. count .. " Hand Cannoneers.", 6)
    end)
    -- Drill test (1.3): cmd("drilltest") makes a Line of 10 Hand Cannoneers of player 1 at a quiet
    -- place, marches it 12 tiles, lets it stand 60 s, sends 3 Hussars of player 2 at it, and writes
    -- how far the soldiers stand from their places in the line at every step ("NW: drilltest ...").
    Game.OnConsoleCommand("drilltest", "Napoleonic Wars: a Line marches, stands, is attacked; its spread is logged", function()
        if not NW.active or NW.ended or not Game.Player(2) then return end
        local x, y = NW.quiet_spot()
        if not x then return end
        local t = {}
        for i = 1, 10 do table.insert(t, x - 3 + (i % 5)); table.insert(t, y + (i // 5) * 2) end
        local before = {}
        local r = Game.UnitsOfTypes(1, { U.HC })
        for i = 1, r.N do before[r.Id[i]] = true end
        Game.Player(1):CreateUnits(U.HC, t)
        NW.dtest = { x = x, y = y, stage = 1, at = (Game.Time or 0) + 3, before = before }
        NW.say("Drill test at " .. math.floor(x) .. ", " .. math.floor(y), 6)
    end)
    -- Cavalry test (1.3): cmd("cavtest", n) gives the AI (player 2) 6 Hussars and puts a formed
    -- Line of 8 Hand Cannoneers of player 1 eight tiles away; n = 1 also an unguarded Bombard Cannon,
    -- n = 3 also three loose muskets. The AI's choice is logged ("NW: AI 2 cavalry ...") and 30 s
    -- later what is left ("NW: cavtest ...").
    Game.OnConsoleCommand("cavtest", "Napoleonic Wars: cmd(\"cavtest\", 1|2|3) does the AI cavalry charge a line, a gun, loose men?", function(n)
        if not NW.active or NW.ended or not Game.Player(2) then return end
        local x, y = NW.quiet_spot()
        if not x then return end
        local line, hus = {}, {}
        for i = 1, 8 do table.insert(line, x + 8); table.insert(line, y - 4 + i) end
        for i = 1, 6 do table.insert(hus, x - 1 + (i % 2)); table.insert(hus, y - 2 + i // 2) end
        local before = {}
        local r = Game.UnitsFlat({ 1, 2 }, { Buildings = false })
        for i = 1, r.N do before[r.Id[i]] = true end
        Game.Player(1):CreateUnits(U.HC, line)
        Game.Player(2):CreateUnits(U.HUSSAR, hus)
        if n == 1 then Game.Player(1):CreateUnits(U.BOMB, { x + 2, y + 11 }) end
        if n == 3 then Game.Player(1):CreateUnits(U.HC, { x + 3, y - 10, x + 9, y - 12, x - 3, y - 11 }) end
        if NW.AI and NW.AI.brain[2] then NW.AI.brain[2].cav = nil end
        NW.ctest = { x = x, y = y, n = n, stage = 1, at = (Game.Time or 0) + 2, before = before }
        NW.say("Cavalry test " .. n .. " at " .. math.floor(x) .. ", " .. math.floor(y), 6)
    end)
    Game.OnConsoleCommand("grande", "Napoleonic Wars: the Grande Armee (or a levee) now", function()
        if NW.active and not NW.ended then NW.force.ga = true end
    end)
end
