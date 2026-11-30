-- Clash of Empires 3.0: Clash of Clans style raids ("clash_of_empires").
-- 2 players: Player 1 = Attacker (no village), Player 2 = Defender (computer village in the middle).
-- The whole map is visible (mod.json "reveal_map"); nobody starts with a Town Center (mod.json
-- "player_start": "nothing": Wololoader removes the map start before the first frame, so no
-- collapsing building is ever seen).
--
-- A raid, like Clash of Clans:
--   * an Army Camp of limited space: every troop takes space (1 for a swordsman, 5 for a ram ...);
--     pick a card in the troop bar and click the map outside the red zone around the village;
--   * the troops fight on their own (scripts/troops.lua): melee and archers the nearest building,
--     scouts the economy, knights and siege the defences, petards the walls, monks convert;
--   * a raid clock (3 minutes and more for big villages) starts at the first deployment or after
--     30 seconds of scouting;
--   * stars: 50% destroyed, Town Center destroyed, 100% destroyed. One star clears the level and
--     the next raid is on a new random map with a bigger village (scripts/village.lua).
--     No star costs a life; with no lives left the game is lost.
-- Lua runs on every machine: everything that decides the game (raid state, stars, the AI) only
-- reads the synced game state; the troop bar and map clicks are local and act through commands.

local S = MOD.settings or {}
local V = require("village")
local T = require("troops")

local C = {
    MODE = "clash_of_empires",
    RES_LEVEL = "coe_level", RES_ARMY = "coe_army", RES_STATE = "coe_state", RES_STARS = "coe_stars",
    SCOUT_SECONDS = 30,
    CARDS = 8,
    SFX_CLICK = 0, SFX_SELECT = 1, SFX_CANCEL = 28,
    DIFF = { Easy = { camp = 1.25, def = 0.85 }, Normal = { camp = 1.0, def = 1.0 }, Hard = { camp = 0.85, def = 1.15 } },
}

-- Troops: id, name, housing space, level it unlocks, upgrade line (a newer unit replaces the card).
-- Icons: icons/units/u<id>.png (from the game's 50730.slp).
C.CATALOG = {
    { id = 74,  name = "Militia",    h = 1, lvl = 1,  line = "sword" },
    { id = 93,  name = "Spearman",   h = 1, lvl = 1,  line = "spear" },
    { id = 4,   name = "Archer",     h = 1, lvl = 1,  line = "archer" },
    { id = 448, name = "Scout",      h = 2, lvl = 1,  line = "scout" },
    { id = 440, name = "Petard",     h = 2, lvl = 2 },
    { id = 7,   name = "Skirmish",   h = 1, lvl = 2 },
    { id = 75,  name = "M-at-Arms",  h = 1, lvl = 3,  line = "sword" },
    { id = 35,  name = "Bat. Ram",   h = 5, lvl = 3,  line = "ram" },
    { id = 38,  name = "Knight",     h = 3, lvl = 4,  line = "knight" },
    { id = 125, name = "Monk",       h = 3, lvl = 4 },
    { id = 281, name = "Axe Throw",  h = 2, lvl = 4 },
    { id = 692, name = "Berserk",    h = 2, lvl = 5 },
    { id = 24,  name = "Crossbow",   h = 1, lvl = 5,  line = "archer" },
    { id = 358, name = "Pikeman",    h = 1, lvl = 5,  line = "spear" },
    { id = 280, name = "Mangonel",   h = 5, lvl = 5,  line = "mango" },
    { id = 77,  name = "Longsword",  h = 1, lvl = 6,  line = "sword" },
    { id = 546, name = "Light Cav",  h = 2, lvl = 6,  line = "scout" },
    { id = 8,   name = "Longbow",    h = 2, lvl = 6 },
    { id = 755, name = "Tarkan",     h = 3, lvl = 6 },
    { id = 25,  name = "Teutonic",   h = 3, lvl = 7 },
    { id = 279, name = "Scorpion",   h = 4, lvl = 7 },
    { id = 422, name = "Capped Ram", h = 5, lvl = 8,  line = "ram" },
    { id = 331, name = "Trebuchet",  h = 8, lvl = 8 },
    { id = 239, name = "Elephant",   h = 6, lvl = 8 },
    { id = 283, name = "Cavalier",   h = 3, lvl = 9,  line = "knight" },
    { id = 473, name = "2H Sword",   h = 1, lvl = 9,  line = "sword" },
    { id = 5,   name = "Hand Can.",  h = 2, lvl = 9 },
    { id = 441, name = "Hussar",     h = 2, lvl = 10, line = "scout" },
    { id = 492, name = "Arbalester", h = 1, lvl = 10, line = "archer" },
    { id = 550, name = "Onager",     h = 6, lvl = 10, line = "mango" },
    { id = 359, name = "Halberdier", h = 1, lvl = 11, line = "spear" },
    { id = 36,  name = "Bombard",    h = 6, lvl = 11 },
    { id = 567, name = "Champion",   h = 1, lvl = 12, line = "sword" },
    { id = 569, name = "Paladin",    h = 3, lvl = 12, line = "knight" },
    { id = 548, name = "Siege Ram",  h = 6, lvl = 12, line = "ram" },
}

-- Technologies for both sides (instant, p:Research). The attacker gets the anti-building techs
-- (Arson 602, Siege Engineers 377) and attack upgrades so a small army can take a village.
C.TECH_ATT = {
    { lvl = 1, techs = { 602, 377, 67, 68, 75, 199, 200, 215, 435 } },
    { lvl = 3, techs = { 74, 211, 201, 47 } },
    { lvl = 5, techs = { 76, 212 } },
    { lvl = 7, techs = { 77, 219 } },
}
C.TECH_DEF = {
    { lvl = 1, techs = { 67, 199, 215 } },
    { lvl = 3, techs = { 68, 200, 74, 211 } },
    { lvl = 5, techs = { 75, 201, 76, 212 } },
    { lvl = 7, techs = { 77, 219, 140, 194 } },
}

-- ---------------------------------------------------------------------------------------------
-- State (one table: the main chunk stays far from Lua's 200 locals)
-- ---------------------------------------------------------------------------------------------
local ST = {}
local function reset_state()
    ST.active, ST.ended = false, false
    ST.attacker, ST.defender, ST.vil = nil, nil, nil
    ST.level, ST.state, ST.state_until = 1, "idle", 0
    ST.capacity, ST.camp_est, ST.last_spend_at = 0, 0, -100
    ST.raid_start, ST.raid_end = nil, 0
    ST.stars, ST.pct, ST.tc_dead, ST.initial = 0, 0, false, 0
    ST.empty_since = nil
    ST.researched = {}
    ST.map_tiles = 144
    ST.red = nil
    ST.warned30 = false
    ST.deployed, ST.tc_seen, ST.camp_ready = 0, false, false
    T.reset(); T.home = {}
end
reset_state()

local function chat(text) UI.Chat(text, { From = "Clash of Empires" }) end
local function num(v, d) v = tonumber(v); return v and math.floor(v + 0.5) or d end
local function sess(k, d) return Game.GetSession and num(Game.GetSession(k), d) or d end

local function cfg_diff() return C.DIFF[S.difficulty or "Normal"] or C.DIFF.Normal end
local function cfg_lives() return math.max(1, math.min(9, num(S.lives, 3))) end

local function safe_create(p, id, x, y)
    local m = ST.map_tiles
    local ok, err = pcall(p.CreateUnit, p, id, math.max(2, math.min(m - 3, x)), math.max(2, math.min(m - 3, y)))
    if not ok then print("ClashOfEmpires: CreateUnit " .. tostring(id) .. " failed: " .. tostring(err)) end
    return ok
end

local function level_age(l)
    if l <= 2 then return 0 elseif l <= 5 then return 1 elseif l <= 9 then return 2 end
    return 3
end

local function advance_tech(p, l, steps)
    pcall(p.SetAge, p, level_age(l))
    ST.researched[p.Id] = ST.researched[p.Id] or {}
    local done = ST.researched[p.Id]
    for _, step in ipairs(steps) do
        if l >= step.lvl then
            for _, t in ipairs(step.techs) do
                if not done[t] then done[t] = true; pcall(p.Research, p, t) end
            end
        end
    end
end

-- Army Camp space of a level: Clash of Clans grows it slowly, so do we (16 at level 1, 56 at most)
local function camp_space(l)
    return math.floor(math.min(56, 16 + 2 * (l - 1)) * cfg_diff().camp + 0.5)
end
-- Raid clock: 3 minutes, 10 s more per level from level 4, at most 5 minutes
local function raid_seconds(l) return math.min(300, 180 + 10 * math.max(0, l - 3)) end

-- Upgrade lines: the newest unit of a line replaces the older card
local function unlocked(l)
    local out, at = {}, {}
    for _, e in ipairs(C.CATALOG) do
        if e.lvl <= l then
            if e.line and at[e.line] then out[at[e.line]] = e
            else out[#out + 1] = e; if e.line then at[e.line] = #out end end
        end
    end
    return out
end
local function min_space(l)
    local m = 99
    for _, e in ipairs(unlocked(l)) do m = math.min(m, e.h) end
    return m
end

-- ---------------------------------------------------------------------------------------------
-- Troop bar (local UI: each machine draws its own; clicks act through game commands)
-- ---------------------------------------------------------------------------------------------
local U = { cards = {}, page = 1, collapsed = false, multiplier = 1, selected = nil, stars = {}, star_img = {} }

local function set_selected(e)
    U.selected = e
    if Game.SetMapClickCapture then
        Game.SetMapClickCapture(e ~= nil and (ST.state == "fight" or ST.state == "scout"))
    end
end

local function clock(s)
    s = math.max(0, math.floor(s + 0.5))
    return string.format("%d:%02d", s // 60, s % 60)
end

function U.refresh()
    if not U.bar then return end
    local now = Game.Time or 0
    if ST.attacker and now - ST.last_spend_at > 3 then
        ST.camp_est = num(ST.attacker:GetResource(C.RES_ARMY), 0)
    end
    local t
    if ST.state == "scout" then t = "Scout: " .. clock(ST.state_until - now)
    elseif ST.state == "fight" then t = clock(ST.raid_end - now)
    else t = "" end
    U.timer.Text = t
    U.timer.TextColor = (ST.state == "fight" and ST.raid_end - now <= 30) and "#ff7a5c" or "#ffe28a"
    U.hdr.Text = "LEVEL " .. ST.level .. "   |   CAMP " .. ST.camp_est .. "/" .. ST.capacity ..
        "   |   " .. ST.pct .. "%" .. (U.selected and ("   |   " .. U.selected.name) or "")
    for k = 1, 3 do
        local img = (ST.stars >= k) and "icons/ui/star_on.png" or "icons/ui/star_off.png"
        if U.star_img[k] ~= img then U.stars[k].Image = img; U.star_img[k] = img end
    end
    U.mult.Text = "x" .. U.multiplier
    if U.selected then U.cancel:Show() else U.cancel:Hide() end

    local list = unlocked(ST.level)
    local pages = math.max(1, (#list + C.CARDS - 1) // C.CARDS)
    U.page = math.max(1, math.min(pages, U.page))
    if U.collapsed then
        for i = 1, C.CARDS do U.cards[i].box:Hide() end
        U.prev:Hide(); U.next:Hide()
        U.hide.Text = "Show"
        if U.bg ~= "mini" then U.bar.Image = "icons/ui/bar_mini.png"; U.bg = "mini" end
        U.bar:SetSize(736, 38)
        return
    end
    U.hide.Text = "Hide"
    if U.bg ~= "full" then U.bar.Image = "icons/ui/bar_bg.png"; U.bg = "full" end
    U.bar:SetSize(736, 134)
    if pages > 1 then
        U.prev:Show(); U.next:Show()
        U.prev.TextColor = (U.page > 1) and "#ffdf7e" or "#6e6250"
        U.next.TextColor = (U.page < pages) and "#ffdf7e" or "#6e6250"
    else
        U.prev:Hide(); U.next:Hide()
    end
    for i = 1, C.CARDS do
        local c = U.cards[i]
        local e = list[(U.page - 1) * C.CARDS + i]
        c.entry = e
        if e then
            local afford = ST.camp_est >= e.h
            local img = "icons/units/u" .. e.id .. ".png"
            if c.last_img ~= img then c.icon.Image = img; c.last_img = img end
            local bg = (U.selected and U.selected.id == e.id) and "icons/ui/card_sel.png" or "icons/ui/card.png"
            if c.last_bg ~= bg then c.box.Image = bg; c.last_bg = bg end
            c.name.Text = e.name
            c.cost.Text = "Space " .. e.h
            c.name.TextColor = afford and "#f7eed8" or "#8c7f6c"
            c.cost.TextColor = afford and "#ffd85c" or "#8c644c"
            c.box:Show()
        else
            c.box:Hide()
        end
    end
end

function U.destroy()
    set_selected(nil)
    if U.bar then pcall(U.bar.Destroy, U.bar) end
    if U.panel then pcall(U.panel.Destroy, U.panel) end
    U.bar, U.panel, U.bg = nil, nil, nil
    U.cards, U.stars, U.star_img = {}, {}, {}
end

function U.create()
    if U.bar then U.refresh(); return end
    U.bar = UI:CreateFrame({ Anchor = "Bottom", Position = { 0, 192 }, Size = { 736, 134 },
        Image = "icons/ui/bar_bg.png", Color = false, BorderColor = false })
    U.bg = "full"
    U.hdr = UI:CreateLabel({ Parent = U.bar, Text = "", Position = { 14, 11 }, Size = { 330, 20 },
        TextColor = "#ffe28a", TextSize = 13, Bold = true })
    for k = 1, 3 do
        U.stars[k] = UI:CreateFrame({ Parent = U.bar, Position = { 346 + (k - 1) * 24, 9 }, Size = { 22, 22 },
            Image = "icons/ui/star_off.png", Color = false, BorderColor = false })
    end
    U.timer = UI:CreateLabel({ Parent = U.bar, Text = "", Position = { 422, 11 }, Size = { 108, 20 },
        TextColor = "#ffe28a", TextSize = 13, Bold = true })
    U.cancel = UI:CreateButton({ Parent = U.bar, Text = "Cancel", Position = { 536, 8 }, Size = { 62, 24 },
        Color = "#6e2a22", BorderColor = "#c98574", TextColor = "#fff0e8", TextSize = 12 })
    U.cancel:OnClick(function() pcall(Sound.Play, C.SFX_CANCEL); set_selected(nil); U.refresh() end)
    U.cancel:Hide()
    U.mult = UI:CreateButton({ Parent = U.bar, Text = "x1", Position = { 604, 8 }, Size = { 46, 24 },
        Color = "#5e4e3a", BorderColor = "#bfa472", TextColor = "#ffe28a", TextSize = 12, Bold = true })
    U.mult:OnClick(function()
        pcall(Sound.Play, C.SFX_CLICK)
        U.multiplier = (U.multiplier == 1) and 3 or ((U.multiplier == 3) and 5 or 1)
        U.refresh()
    end)
    U.hide = UI:CreateButton({ Parent = U.bar, Text = "Hide", Position = { 656, 8 }, Size = { 66, 24 },
        Color = "#5e4e3a", BorderColor = "#bfa472", TextColor = "#f5ead4", TextSize = 12 })
    U.hide:OnClick(function() pcall(Sound.Play, C.SFX_CLICK); U.collapsed = not U.collapsed; U.refresh() end)
    U.prev = UI:CreateButton({ Parent = U.bar, Text = "<", Position = { 10, 58 }, Size = { 22, 48 },
        Color = "#574836", BorderColor = "#bfa472", TextColor = "#ffe28a", Bold = true })
    U.prev:OnClick(function() if U.page > 1 then pcall(Sound.Play, C.SFX_CLICK); U.page = U.page - 1; U.refresh() end end)
    U.next = UI:CreateButton({ Parent = U.bar, Text = ">", Position = { 704, 58 }, Size = { 22, 48 },
        Color = "#574836", BorderColor = "#bfa472", TextColor = "#ffe28a", Bold = true })
    U.next:OnClick(function()
        if U.page < (#unlocked(ST.level) + C.CARDS - 1) // C.CARDS then
            pcall(Sound.Play, C.SFX_CLICK); U.page = U.page + 1; U.refresh()
        end
    end)
    for i = 1, C.CARDS do
        local box = UI:CreateButton({ Parent = U.bar, Text = "", Position = { 38 + (i - 1) * 83, 42 }, Size = { 79, 82 },
            Image = "icons/ui/card.png", Color = false, BorderColor = false })
        local slot = {
            box = box,
            icon = UI:CreateButton({ Parent = box, Text = "", Position = { 21, 5 }, Size = { 36, 36 }, Color = false, BorderColor = false }),
            name = UI:CreateLabel({ Parent = box, Text = "", Position = { 4, 46 }, Size = { 71, 16 }, Align = "Center", TextSize = 11, TextColor = "#f7eed8" }),
            cost = UI:CreateLabel({ Parent = box, Text = "", Position = { 4, 61 }, Size = { 71, 15 }, Align = "Center", TextSize = 11, Bold = true, TextColor = "#ffd85c" }),
            last_bg = "icons/ui/card.png",
        }
        local function pick()
            if not slot.entry or not (ST.state == "fight" or ST.state == "scout") then return end
            if U.selected and U.selected.id == slot.entry.id then
                pcall(Sound.Play, C.SFX_CANCEL); set_selected(nil)
            elseif ST.camp_est < slot.entry.h then
                UI.Message("Not enough space left in the Army Camp!")
                pcall(Sound.Play, "CantDo")
                return
            else
                pcall(Sound.Play, C.SFX_SELECT); set_selected(slot.entry)
            end
            U.refresh()
        end
        box:OnClick(pick)
        slot.icon:OnClick(pick)
        U.cards[i] = slot
    end
    U.refresh()
end

-- Centre panel: loading and raid result (title, three stars, a line of text)
function U.show_panel(title, sub, stars)
    if U.bar then U.bar:Hide() end
    if U.panel then pcall(U.panel.Destroy, U.panel) end
    U.panel = UI:CreateFrame({ Anchor = "Center", Position = { 0, 0 }, Size = { 480, 136 },
        Image = "icons/ui/load_bg.png", Color = false, BorderColor = false })
    local y = 22
    UI:CreateLabel({ Parent = U.panel, Text = title, Position = { 20, y }, Size = { 440, 30 },
        Align = "Center", TextSize = 20, Bold = true, TextColor = "#ffe28a" })
    if stars then
        for k = 1, 3 do
            UI:CreateFrame({ Parent = U.panel, Position = { 186 + (k - 1) * 38, 52 }, Size = { 34, 34 },
                Image = (stars >= k) and "icons/ui/star_on.png" or "icons/ui/star_off.png", Color = false, BorderColor = false })
        end
        y = 90
    else
        y = 66
    end
    UI:CreateLabel({ Parent = U.panel, Text = sub, Position = { 20, y }, Size = { 440, 40 },
        Align = "Center", TextSize = 13, TextColor = "#eee2c8" })
end
function U.hide_panel()
    if U.panel then pcall(U.panel.Destroy, U.panel); U.panel = nil end
    if U.bar then U.bar:Show() end
end

-- ---------------------------------------------------------------------------------------------
-- Deploying troops: a left click on the map outside the red zone (local, sends commands)
-- ---------------------------------------------------------------------------------------------
local DEPLOY = { { 0, 0 }, { 1.1, 0 }, { -1.1, 0 }, { 0, 1.1 }, { 0, -1.1 }, { 1.1, 1.1 }, { -1.1, -1.1 } }

Game.OnMapClick(function(tx, ty, btn)
    if not ST.active or ST.ended or not U.selected or not (ST.state == "fight" or ST.state == "scout") then return end
    if btn == "right" then
        pcall(Sound.Play, C.SFX_CANCEL); set_selected(nil); U.refresh()
        return
    end
    -- red zone: 4 tiles around any building of the village
    if ST.red and ST.red:Nearest(tx, ty, 4) then
        UI.Message("Too close to the village! Deploy outside the red zone.")
        pcall(Sound.Play, "CantDo")
        return
    end
    local e = U.selected
    local count = math.min(U.multiplier, ST.camp_est // e.h)
    if count <= 0 then
        UI.Message("Not enough space left in the Army Camp!")
        pcall(Sound.Play, "CantDo")
        set_selected(nil); U.refresh()
        return
    end
    ST.camp_est = ST.camp_est - count * e.h
    ST.last_spend_at = Game.Time or 0
    ST.attacker:AddResource(C.RES_ARMY, -count * e.h)
    for k = 1, count do
        local o = DEPLOY[((k - 1) % #DEPLOY) + 1]
        local sx, sy = tx + o[1], ty + o[2]
        if Game.FreeSpot then
            local fx, fy = Game.FreeSpot(sx, sy, 4)
            if fx then sx, sy = fx, fy end
        end
        safe_create(ST.attacker, e.id, sx, sy)
    end
    pcall(Sound.Play, "Villager")
    if ST.camp_est < min_space(ST.level) then set_selected(nil) end
    U.refresh()
end)

-- ---------------------------------------------------------------------------------------------
-- The raid
-- ---------------------------------------------------------------------------------------------
local R = {}

-- Destruction from the synced game state: buildings standing (walls, gates and farms do not count,
-- like walls in Clash of Clans), the Town Center, the troops alive.
function R.status()
    local D = T.scan_defender(ST.defender)
    if D.n_bld > ST.initial then ST.initial = D.n_bld end
    local pct = (ST.initial > 0) and math.floor((1 - D.n_bld / ST.initial) * 100) or 0
    if D.n_bld == 0 and ST.initial > 0 then pct = 100 end
    return D, math.max(0, math.min(100, pct))
end

function R.stars_of(pct, tc_dead)
    return ((pct >= 50) and 1 or 0) + (tc_dead and 1 or 0) + ((pct >= 100) and 1 or 0)
end

function R.update_stats()
    if not Game.SetModeStats or not ST.attacker then return end
    Game.SetModeStats({
        title = "Clash of Empires",
        columns = { "Level", "Stars", "Raids won", "Best raid", "Army space used" },
        values = { [ST.attacker.Id] = { ST.level, sess("coe_stars_total", 0) + ST.stars, sess("coe_raids_won", 0),
                                        math.max(sess("coe_best", 0), ST.pct) .. "%", sess("coe_troops", 0) + ST.deployed } },
        summary = "Lives left: " .. sess("coe_lives", cfg_lives()),
    })
end

function R.build(now)
    local l = ST.level
    advance_tech(ST.defender, l, C.TECH_DEF)
    advance_tech(ST.attacker, l, C.TECH_ATT)
    ST.vil = V.generate({ level = l, map_tiles = ST.map_tiles, diff = cfg_diff().def,
                          seed_extra = sess("coe_attempt", 0) })
    V.spawn(ST.defender, ST.vil, safe_create)
    -- defenders at their posts: the newest units of the level's lines (no siege)
    local pool = {}
    for _, e in ipairs(unlocked(l)) do
        if not T.ROLE[e.id] or T.ROLE[e.id] == "tank" or T.ROLE[e.id] == "raider" then pool[#pool + 1] = e end
    end
    for i, post in ipairs(ST.vil.posts) do
        local e = pool[((i * 7 + l) % #pool) + 1]
        safe_create(ST.defender, e.id, post[1], post[2])
    end
    ST.capacity = camp_space(l)
    ST.attacker:SetResource(C.RES_ARMY, ST.capacity)
    ST.attacker:SetResource(C.RES_LEVEL, l)
    ST.attacker:SetResource(C.RES_STARS, sess("coe_stars_total", 0))
    ST.camp_est, ST.last_spend_at = ST.capacity, now
    ST.initial, ST.stars, ST.pct, ST.tc_dead, ST.tc_seen, ST.camp_ready, ST.deployed = 0, 0, 0, false, false, false, 0
    ST.state, ST.state_until = "scout", now + C.SCOUT_SECONDS
    ST.raid_start, ST.warned30 = nil, false
    U.hide_panel()
    U.create()
    local P = ST.vil.plan
    local walls = P.wall and ({ [72] = "palisade", [117] = "stone", [155] = "fortified" })[P.wall] .. " walls" or "no walls"
    chat("Level " .. l .. ": " .. #ST.vil.buildings + #ST.vil.towers .. " buildings, " .. #P.towers .. " towers, " ..
         walls .. ", " .. #ST.vil.posts .. " defenders. Army Camp: " .. ST.capacity .. " space. Raid time " ..
         clock(raid_seconds(l)) .. ". Scout the village, then pick troops below and click the map!")
end

function R.start_raid(now)
    ST.state = "fight"
    ST.raid_start = now
    ST.raid_end = now + raid_seconds(ST.level)
    pcall(Sound.Play, "TownBell")
    chat("The raid has begun! " .. clock(raid_seconds(ST.level)) .. " on the clock.")
end

function R.end_raid(now, why)
    set_selected(nil)
    ST.state = "result"
    ST.state_until = now + 6
    local stars, pct = ST.stars, ST.pct
    local total = sess("coe_stars_total", 0) + stars
    local won = stars >= 1
    local lives = sess("coe_lives", cfg_lives())
    if Game.SetSession then
        Game.SetSession("coe_stars_total", total)
        Game.SetSession("coe_troops", sess("coe_troops", 0) + ST.deployed)
        Game.SetSession("coe_best", math.max(sess("coe_best", 0), pct))
        if won then
            Game.SetSession("coe_raids_won", sess("coe_raids_won", 0) + 1)
            Game.SetSession("coe_level", ST.level + 1)
            Game.SetSession("coe_attempt", 0)
        else
            lives = lives - 1
            Game.SetSession("coe_lives", lives)
            Game.SetSession("coe_level", ST.level)
            Game.SetSession("coe_attempt", sess("coe_attempt", 0) + 1)
        end
    end
    R.update_stats()
    local goal = num(S.levels, 0)
    ST.next = won and ((goal > 0 and ST.level >= goal) and "victory" or "next") or ((lives > 0) and "retry" or "defeat")
    local sub
    if ST.next == "victory" then sub = pct .. "% destroyed. Every level conquered!"
    elseif ST.next == "next" then sub = pct .. "% destroyed (" .. why .. "). Next: Level " .. (ST.level + 1) .. " on a new map."
    elseif ST.next == "retry" then sub = pct .. "% destroyed (" .. why .. "). No star: " .. lives .. (lives == 1 and " life" or " lives") .. " left, try again."
    else sub = pct .. "% destroyed (" .. why .. "). No lives left." end
    U.show_panel(won and ("RAID WON - LEVEL " .. ST.level) or "RAID FAILED", sub, stars)
    chat("Raid over (" .. why .. "): " .. stars .. (stars == 1 and " star, " or " stars, ") .. pct .. "% destroyed.")
    pcall(Sound.Play, won and "Objective" or "CantDo")
end

-- Next raid: a new random map (single player), else the village is rebuilt where it was.
function R.next_raid(now)
    if ST.next == "victory" or ST.next == "defeat" then
        ST.ended = true
        if Game.SetUnitControlDisabled then Game.SetUnitControlDisabled(false) end
        if Game.ClearSession then Game.ClearSession() end
        if ST.next == "victory" then pcall(ST.attacker.Win, ST.attacker, true) else pcall(ST.attacker.Defeat, ST.attacker) end
        return
    end
    ST.state = "idle"
    if Game.Restart and Game.Restart() then return end
    -- multiplayer (no restart): clear the field without deaths and build the next village in place
    local ids = {}
    for _, p in ipairs({ ST.defender, ST.attacker }) do
        local r = Game.UnitsFlat(p, { All = true })
        for i = 1, r.N do ids[#ids + 1] = r.Id[i] end
    end
    if Game.RemoveMany then Game.RemoveMany(ids) end
    ST.level = sess("coe_level", ST.level)
    ST.state, ST.state_until = "building", now + 3
    T.reset(); T.home = {}
    U.show_panel("PREPARING LEVEL " .. ST.level, "Building the enemy village...")
end

-- Keep the defender a village: no resources, no villagers, no foundations of its own AI.
function R.lock_defender()
    local d = ST.defender
    for r = 0, 3 do
        if (d:GetResource(r) or 0) > 0 then pcall(d.SetResource, d, r, 0) end
    end
    local r = Game.UnitsFlat(d)
    local drop = {}
    for i = 1, r.N do
        if r.Class[i] == 4 or (r.Building[i] and not r.Built[i] and T.ROLE[r.Type[i]] ~= "treb") then drop[#drop + 1] = r.Id[i] end
    end
    if #drop > 0 and Game.RemoveMany then Game.RemoveMany(drop) end
end

function R.tick(now)
    if ST.state == "building" then
        if now >= ST.state_until then R.build(now) end
        return
    end
    if ST.state == "result" then
        if now >= ST.state_until then R.next_raid(now) end
        return
    end
    if ST.state ~= "scout" and ST.state ~= "fight" then return end

    ST.red = Game.Snapshot and Game.Snapshot(ST.defender, { Buildings = true }) or nil
    R.lock_defender()
    -- the Army Camp is a synced resource; its SetResource (a command) lands a moment after R.build
    local camp = num(ST.attacker:GetResource(C.RES_ARMY), 0)
    if camp == ST.capacity then ST.camp_ready = true end
    if ST.camp_ready then ST.deployed = math.max(ST.deployed, ST.capacity - camp) end
    if ST.state == "scout" and ((ST.camp_ready and camp < ST.capacity) or now >= ST.state_until) then R.start_raid(now) end

    local D, pct = R.status()
    local alive = T.attack_tick(ST.attacker, D, now, ST.map_tiles)
    T.guard_tick(ST.defender, ST.attacker, ST.vil, now)
    ST.pct = pct
    if D.tc then ST.tc_seen = true elseif ST.tc_seen then ST.tc_dead = true end
    local stars = R.stars_of(pct, ST.tc_dead)
    if stars > ST.stars then
        ST.stars = stars
        pcall(Sound.Play, "Objective")
        chat(stars == 1 and "First star!" or (stars == 2 and "Second star!" or "Three stars! The village is razed!"))
    end
    U.refresh()
    R.update_stats()
    if ST.state ~= "fight" then return end

    if pct >= 100 then R.end_raid(now, "village razed") return end
    if now >= ST.raid_end then R.end_raid(now, "time is up") return end
    if not ST.warned30 and ST.raid_end - now <= 30 then
        ST.warned30 = true
        pcall(Sound.Play, "Attack")
        chat("30 seconds left!")
    end
    -- no troops on the field and no space for another: the raid is over (after 4 s, deploys are commands)
    if alive == 0 and ST.camp_ready and camp < min_space(ST.level) then
        ST.empty_since = ST.empty_since or now
        if now - ST.empty_since >= 4 then R.end_raid(now, "no troops left") end
    else
        ST.empty_since = nil
    end
end

-- ---------------------------------------------------------------------------------------------
-- Match lifecycle
-- ---------------------------------------------------------------------------------------------
Game.OnStart(function()
    reset_state()
    U.destroy()
    ST.active = (Game.Mode() == C.MODE)
    if Game.SetUnitControlDisabled then Game.SetUnitControlDisabled(ST.active) end
    if not ST.active then return end
    if not (Game.UnitsFlat and Game.AttackMany and Game.Snapshot) then
        chat("Clash of Empires 3 needs Wololoader 0.7.5 or newer.")
        ST.ended = true
        return
    end
    -- Raid music: the game mode's "music" list in mod.json (Wololoader plays it, see MODDING.md).
    ST.map_tiles = (Game.MapSize and Game.MapSize()) or 144
    ST.attacker = Game.Player(1)
    ST.defender = (Game.ModeEnemy and Game.ModeEnemy()) or Game.Player(2)
    if not ST.attacker or not ST.defender or ST.attacker.Id == ST.defender.Id then
        chat("Clash of Empires needs 2 players (Player 1: Attacker, Player 2: Defender).")
        ST.ended = true
        return
    end

    -- a loaded savegame: continue the raid with a fresh clock
    local saved = num(ST.attacker:GetResource(C.RES_STATE), 0)
    local saved_level = num(ST.attacker:GetResource(C.RES_LEVEL), 0)
    if saved > 0 and saved_level > 0 then
        if Game.SetModeEnemy then Game.SetModeEnemy(ST.defender.Id) end
        ST.level = saved_level
        ST.capacity = camp_space(ST.level)
        ST.camp_est = num(ST.attacker:GetResource(C.RES_ARMY), 0)
        local r = Game.UnitsFlat(ST.defender, { Buildings = true })
        local cx, cy, n = 0, 0, 0
        for i = 1, r.N do cx, cy, n = cx + r.X[i], cy + r.Y[i], n + 1 end
        local h = 6 + ST.level // 2
        ST.vil = { cx = n > 0 and cx / n or ST.map_tiles / 2, cy = n > 0 and cy / n or ST.map_tiles / 2, hx = h, hy = h, posts = {} }
        ST.state, ST.camp_ready = "fight", true
        ST.raid_start = Game.Time or 0
        ST.raid_end = ST.raid_start + raid_seconds(ST.level)
        U.create()
        chat("Clash of Empires: the Level " .. ST.level .. " raid goes on.")
        return
    end

    ST.level = sess("coe_level", 0)
    if ST.level < 1 then
        ST.level = math.max(1, math.min(30, num(S.start_level, 1)))
        if Game.SetSession then Game.SetSession("coe_lives", cfg_lives()) end
    end
    -- the map start is already gone (mod.json "player_start": "nothing", before the first frame);
    -- anything a script or an older Wololoader left is taken away without a death
    local ids = {}
    for _, p in ipairs({ ST.attacker, ST.defender }) do
        local r = Game.UnitsFlat(p)
        for i = 1, r.N do ids[#ids + 1] = r.Id[i] end
    end
    if #ids > 0 and Game.RemoveMany then Game.RemoveMany(ids) end
    ST.attacker:SetResource(C.RES_STATE, 1 + ST.defender.Id)
    ST.defender:SetResource(C.RES_STATE, 1 + ST.defender.Id)
    ST.state, ST.state_until = "building", (Game.Time or 0) + 2
    U.show_panel("PREPARING LEVEL " .. ST.level, "Building the enemy village in the middle of the map...")
    R.update_stats()
end)

Game.OnSecond(function()
    if not ST.active or ST.ended or not ST.attacker or not ST.defender then return end
    R.tick(Game.Time or 0)
end)

-- Saved games (Wololoader 0.7.5+, MODDING.md "Saved games"): the raid state goes into Game.State
-- when the game is saved and comes back in Game.OnLoad, after Game.OnStart resumed the raid from
-- the resources (level, Army Camp). The raid clock, stars, destruction, the village layout, the
-- troops' orders and guard posts and the campaign (level, lives, totals: Game.GetSession, which
-- only lives as long as the game runs) continue exactly. Players by id; the snapshot (ST.red) is
-- not saved, it is made again every second. Game.StateVersion = format of Game.State.coe.
Game.StateVersion = 1
local SESSION_KEYS = { "coe_level", "coe_lives", "coe_stars_total", "coe_raids_won", "coe_best", "coe_troops", "coe_attempt" }
if Game.OnSave then Game.OnSave(function()
    if not ST.active or ST.ended then return end
    local st = { st = {}, orders = T.orders, home = T.home, session = {} }
    for k, v in pairs(ST) do
        if k ~= "attacker" and k ~= "defender" and k ~= "red" then st.st[k] = v end
    end
    if Game.GetSession then
        for _, k in ipairs(SESSION_KEYS) do st.session[k] = Game.GetSession(k) end
    end
    Game.State.coe = st
end)
Game.OnLoad(function(state, version)
    local st = state.coe
    if not ST.active or ST.ended or not st or version ~= 1 then return end
    for k, v in pairs(st.st or {}) do ST[k] = v end
    T.orders, T.home = st.orders or {}, st.home or {}
    if Game.SetSession then
        for k, v in pairs(st.session or {}) do Game.SetSession(k, v) end
    end
    if ST.state == "scout" or ST.state == "fight" then U.hide_panel() U.refresh() end
    R.update_stats()
    print(string.format("ClashOfEmpires: state loaded: level %d, %s, %d stars, %d%%, raid ends at %.0f", ST.level, tostring(ST.state),
        ST.stars, ST.pct, ST.raid_end or 0))
end) end

-- Console commands (Dev console: cmds(), cmd("stars")), only in this mode
if Game.OnConsoleCommand then
    local ONLY = { mode = C.MODE }
    Game.OnConsoleCommand("raze", "Clash of Empires: remove every building of the village (3 stars)", function()
        if not ST.active or ST.ended or not ST.defender then return end
        local r = Game.UnitsFlat(ST.defender, { Buildings = true })
        local ids = {}
        for i = 1, r.N do ids[#ids + 1] = r.Id[i] end
        Game.DeleteMany(ids)
    end, ONLY)
    Game.OnConsoleCommand("level", "Clash of Empires: cmd(\"level\", n) makes the next raid level n", function(n)
        if not ST.active or not n or n < 1 then return end
        if Game.SetSession then Game.SetSession("coe_level", n) end
        ST.level = n
        chat("Console: the next raid is Level " .. n .. ".")
    end, ONLY)
    Game.OnConsoleCommand("camp", "Clash of Empires: cmd(\"camp\", n) adds n Army Camp space", function(n)
        if not ST.active or not ST.attacker or not n then return end
        ST.capacity = ST.capacity + n
        ST.attacker:AddResource(C.RES_ARMY, n)
    end, ONLY)
end
