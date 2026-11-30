-- Last Stand: co-op survival lobby game mode ("last_stand").
-- All players (humans and bots) are on one team (mod.json "teams": "all") and defend a shared Castle
-- against the Horde: Gaia units spawned in rounds that cannot be captured ({ Capturable = false }).
-- Rules run only when Game.Mode() == "last_stand".
-- Multiplayer-safe: everything that changes the game goes through lockstep commands, and all
-- decisions (spawn points, kills, round end) use only game time and shared game state, never
-- math.random (the only random part is the Mystery Box, and only the clicker's machine runs it).

local S = MOD.settings or {}

local MARKET_ID = 84   -- every player starts with one: the shop is on its page 2 too (an ally's Castle has no buttons for you)
local RES_CARTOGRAPHY = 50 -- MODDING.md resource table: 1 = shared vision with allies
local CASTLE_ID = 82   -- the objective: a Castle (a Wonder would start the game's own Wonder victory timer)
local WATCH_TOWER_ID = 79
local TOWN_CENTERS = { [109] = true, [71] = true, [141] = true, [142] = true }

local UNIT_MILITIA = 74
local UNIT_MAA = 75
local UNIT_SPEARMAN = 93
local UNIT_ARCHER = 4
local UNIT_SKIRMISHER = 6
local UNIT_SCOUT = 448
local UNIT_KNIGHT = 38
local UNIT_RAM = 35
local UNIT_CAPPED_RAM = 422
local UNIT_MANGONEL = 280
local UNIT_ELEPHANT = 239
local UNIT_TREBUCHET = 331 -- Packed Trebuchet (the form the game trains; unpacks by itself to attack)

-- The Horde's unit lines get stronger with the rounds, like a player going up the Ages (unit ids
-- checked in empires2_x2_p1.dat, civ 1): { first round, unit id, plural name }
local HORDE_LINES = {
    infantry = { { 1, 74, "Militia" }, { 6, 75, "Men-at-Arms" }, { 12, 77, "Long Swordsmen" },
                 { 18, 473, "Two-Handed Swordsmen" }, { 24, 567, "Champions" } },
    spear    = { { 1, 93, "Spearmen" }, { 12, 358, "Pikemen" }, { 20, 359, "Halberdiers" } },
    archer   = { { 1, 4, "Archers" }, { 12, 24, "Crossbowmen" }, { 20, 492, "Arbalests" } },
    skirm    = { { 1, 7, "Skirmishers" }, { 20, 6, "Elite Skirmishers" } },
    scout    = { { 1, 448, "Scouts" }, { 14, 546, "Light Cavalry" }, { 22, 441, "Hussars" } },
    knight   = { { 1, 38, "Knights" }, { 18, 283, "Cavaliers" }, { 26, 569, "Paladins" } },
    ram      = { { 1, 35, "Battering Rams" }, { 20, 422, "Capped Rams" }, { 28, 548, "Siege Rams" } },
    mangonel = { { 1, 280, "Mangonels" }, { 22, 550, "Onagers" }, { 30, 588, "Siege Onagers" } },
}
-- Lines used only by the themed rounds (Last Stand 2.7). Every id below was checked in
-- empires2_x2_p1.dat (civ 0 = Gaia and civ 1, tools/datfile.py, 2026-11-28).
HORDE_LINES.camel     = { { 1, 329, "Camels" }, { 24, 330, "Heavy Camels" } }
HORDE_LINES.cavarcher = { { 1, 39, "Cavalry Archers" }, { 22, 474, "Heavy Cavalry Archers" } }
HORDE_LINES.scorpion  = { { 1, 279, "Scorpions" }, { 22, 542, "Heavy Scorpions" } }

local UNIT_MONK = 125
local UNIT_BATTLE_ELEPHANT = 1132

-- Civ-flavoured unique units: { first round, civ, { { unit id, plural, elite id, elite plural }, ... } }.
-- The elite form comes from round FLAVOUR_ELITE_ROUND. Elite forms that are champions
-- (CHAMPIONS below) are never used here, so a champion is always told apart by its type.
local FLAVOUR_ELITE_ROUND = 24
local FLAVOURS = {
    { 8,  "Celtic",    { { 232, "Woad Raiders", 534, "Elite Woad Raiders" } } },
    { 8,  "Viking",    { { 692, "Berserks", 694, "Elite Berserks" }, { 41, "Huskarls" } } },
    { 10, "Mongol",    { { 11, "Mangudai", 561, "Elite Mangudai" } } },
    { 10, "Frankish",  { { 281, "Throwing Axemen", 531, "Elite Throwing Axemen" } } },
    { 11, "Japanese",  { { 291, "Samurai" } } },
    { 12, "Saracen",   { { 282, "Mamluks", 556, "Elite Mamluks" } } },
    { 13, "British",   { { 8, "Longbowmen", 530, "Elite Longbowmen" } } },
    { 14, "Byzantine", { { 40, "Cataphracts" } } },
    { 14, "Spanish",   { { 771, "Conquistadors", 773, "Elite Conquistadors" } } },
    { 15, "Aztec",     { { 725, "Jaguar Warriors", 726, "Elite Jaguar Warriors" } } },
    { 16, "Teutonic",  { { 25, "Teutonic Knights" } } },
    { 17, "Hunnic",    { { 755, "Tarkans" } } },
}

-- Named champions of the boss rounds: one elite unique unit each (no per-unit HP change exists in
-- the API, so a champion is an elite type with high HP / armour that appears nowhere else).
-- Killing one gives everyone CHAMPION_POINTS extra and counts as a boss kill.
local CHAMPIONS = {
    { 555,  "Jarl Sigurd the Unbowed", "Elite Huskarl" },
    { 560,  "Ronin Kenshin", "Elite Samurai" },
    { 554,  "Grand Master Konrad", "Elite Teutonic Knight" },
    { 553,  "Strategos Bardas", "Elite Cataphract" },
    { 757,  "Bleda the Burner", "Elite Tarkan" },
    { 1134, "The Iron Tusk", "Elite Battle Elephant" },
    { 558,  "The Grey Mountain", "Elite War Elephant" },
}
local CHAMPION_BY_TYPE = {}
for _, c in ipairs(CHAMPIONS) do CHAMPION_BY_TYPE[c[1]] = c end

-- elephants, siege and champions come in groups of 1-2 (they are big)
local BIG_UNITS = { [239] = true, [331] = true, [42] = true, [1132] = true, [279] = true, [542] = true }
for _, line in ipairs({ "ram", "mangonel" }) do
    for _, e in ipairs(HORDE_LINES[line]) do BIG_UNITS[e[2]] = true end
end
for _, c in ipairs(CHAMPIONS) do BIG_UNITS[c[1]] = true end
local function line_unit(line, r)
    local id, name = nil, nil
    for _, e in ipairs(HORDE_LINES[line]) do
        if r >= e[1] then id, name = e[2], e[3] end
    end
    return id, name
end

-- every unit type the Horde can contain: the Horde is found with Player:UnitsOfType(type)
-- (a scan of all Gaia units would also return trees, mines and animals)
local HORDE_TYPES = { 239, 331, 42, UNIT_MONK, UNIT_BATTLE_ELEPHANT } -- War Elephant, Trebuchet (packed and unpacked), Monk, Battle Elephant
for _, line in pairs(HORDE_LINES) do
    for _, e in ipairs(line) do HORDE_TYPES[#HORDE_TYPES + 1] = e[2] end
end
for _, f in ipairs(FLAVOURS) do
    for _, u in ipairs(f[3]) do
        HORDE_TYPES[#HORDE_TYPES + 1] = u[1]
        if u[3] then HORDE_TYPES[#HORDE_TYPES + 1] = u[3] end
    end
end
for _, c in ipairs(CHAMPIONS) do HORDE_TYPES[#HORDE_TYPES + 1] = c[1] end
do -- no type twice (the old per-type scan would count such units twice)
    local seen, list = {}, {}
    for _, t in ipairs(HORDE_TYPES) do
        if not seen[t] then seen[t] = true; list[#list + 1] = t end
    end
    table.sort(list)   -- pairs(HORDE_LINES) order may differ between machines (string hash seed)
    HORDE_TYPES = list
end

-- Extra Points (for everyone) when one of these dies, on top of the normal kill Points
local CHAMPION_POINTS = 50
local KILL_BONUS = { [239] = 5, [1132] = 5, [331] = 5, [42] = 5, [UNIT_MONK] = 5 }
for _, line in ipairs({ "ram", "mangonel" }) do
    for _, e in ipairs(HORDE_LINES[line]) do KILL_BONUS[e[2]] = 5 end
end
for _, c in ipairs(CHAMPIONS) do KILL_BONUS[c[1]] = CHAMPION_POINTS end

-- The Horde's blacksmith: from these rounds its player researches attack and armour upgrades
-- (only when the Horde is a real enemy player, Game.ModeEnemy). Tech ids: MODDING.md table.
local HORDE_TECHS = {
    { 8,  { 67, 74, 211, 199 },     "Forging, Scale Mail, Padded Archer Armor and Fletching" },
    { 14, { 68, 76, 212, 200, 81 }, "Iron Casting, Chain Mail, Leather Archer Armor, Bodkin Arrow and Scale Barding" },
    { 20, { 75, 77, 219, 201, 82 }, "Blast Furnace, Plate Mail, Ring Archer Armor, Bracer and Chain Barding" },
    { 26, { 80 },                   "Plate Barding" },
}

local RES_WAVE = "wave"   -- top bar: "Round"
local RES_NEXT = "next"   -- top bar: "Next round" (break countdown)
local RES_POINTS = "glory" -- top bar: "Points" (the resource key stays "glory", the name is "Points")
-- Saved games: Lua state is not in the savegame, resources are. "ls_state" (every player) is
-- 0 before the mode set up the match, else 1 + the Horde player's id (1 = Gaia Horde);
-- "ls_perks" holds each player's perk levels (PERK_SHIFT). Round and countdown are
-- RES_WAVE / RES_NEXT already.
local RES_STATE = "ls_state"
local RES_PERKS = "ls_perks"
local RES_VISION = "ls_vision"   -- map vision bought at the Castle: last round it lasts, -1 = whole game, 0 = none
-- "ls_perks" = armour level + 4 * guild level + 16 * armoury level (each 0..3: the ages bought)
local PERK_SHIFT = { LastStandJuggernaut = 1, LastStandSpeedCola = 4, LastStandPackAPunch = 16 }
-- Statistics (Last Stand 2.7), kept as hidden resources so every machine reads the same numbers
-- and a saved game keeps them. Per player: kills, Points spent, items bought (Points earned =
-- Points now + Points spent). On the host (players[1]) only: rounds lost to the clock, longest
-- round (s), champions killed, and the seconds the running round has lasted (for the round timer
-- of a loaded game; written every 5 s).
local RK = {
    kills = "ls_kills", spent = "ls_spent", items = "ls_items",                  -- per player
    missed = "ls_missed", longest = "ls_longest", bosses = "ls_bosses", elapsed = "ls_elapsed", -- host
    rescues = "ls_rescues", rescue_at = "ls_rescue_at",                         -- host (2.8)
}

local POINTS_PER_KILL = 10
local POINTS_PER_ROUND = 50

local DIFF_MULT = { Easy = 0.6, Normal = 1.0, Hard = 1.5, Insane = 2.2 }
-- Round time limit: a round's Horde must be killed within its limit, else the next break starts
-- anyway (see round_limit). Off = no limit.
local TIME_MULT = { Off = 0, Short = 0.7, Normal = 1.0, Long = 1.5 }

-- Wololoader 0.7.5+ fast queries (MODDING.md "Fast queries and batched commands"): one pass
-- over the objects instead of one UnitsOfType walk per type, search grids in C instead of Lua
-- buckets, and orders sent in shared packets. Older loaders use the code below each FAST branch.
-- (Declared up here: spawn_points uses it too; declared further down, that function saw a nil global.)
local FAST = Game.UnitsOfTypes ~= nil and Game.Snapshot ~= nil and Game.AttackMany ~= nil and Game.UnitsFlat ~= nil

local UNIT_OFFSETS = {
    {  3.5, -1.5 }, {  3.5,  0.0 }, {  3.5,  1.5 },
    { -3.5, -1.5 }, { -3.5,  0.0 }, { -3.5,  1.5 },
}
-- Last Stand 2.8 additions (Fortify, the Horde list under the HUD, rescues) keep their functions
-- and constants in this one table: the main chunk is close to Lua's limit of 200 locals.
local LS = {}

-- Tech ids. 67 68 75 (blacksmith) and the Mystery Box ids below are verified in MODDING.md (Common Technology
-- IDs table). All other ids are the standard Age of Empires II tech ids and are NOT verified against the dat:
-- armour 74 76 77 (infantry), 81 82 80 (cavalry barding), 211 212 219 (archers), 213 Wheelbarrow, 249 Hand Cart,
-- 315 Conscription, 202 203 221 wood, 55 182 gold, 39 Husbandry. A wrong id is skipped (pcall) with a log line.
-- Perk techs by age (index 1 Feudal, 2 Castle, 3 Imperial): a perk is bought once per age and
-- gives the techs of every age up to the buyer's own that were not bought yet, so it follows the
-- buyer's age instead of handing out Imperial techs in the Feudal Age.
local TECHS_ARMOUR = {
    { 74, 81, 211 },    -- Scale Mail, Scale Barding, Padded Archer Armor
    { 76, 82, 212 },    -- Chain Mail, Chain Barding, Leather Archer Armor
    { 77, 80, 219 },    -- Plate Mail, Plate Barding, Ring Archer Armor
}
local TECHS_GUILD = {
    { 213, 202, 55 },   -- Wheelbarrow, Double-Bit Axe, Gold Mining
    { 249, 203, 182, 39 }, -- Hand Cart, Bow Saw, Gold Shaft Mining, Husbandry
    { 315, 221 },       -- Conscription, Two-Man Saw
}
local TECHS_ARMOURY = {
    { 222, 67, 199 },                  -- Man-at-Arms, Forging, Fletching
    { 207, 197, 98, 100, 68, 200 },    -- Long Swordsman, Pikeman, Elite Skirmisher, Crossbowman, Iron Casting, Bodkin Arrow
    { 24, 25, 429, 237, 209, 265, 428, 75, 201 }, -- Two-Handed, Champion, Halberdier, Arbalest, Cavalier, Paladin, Hussar, Blast Furnace, Bracer
}
-- Mystery Box "free Imperial-Age tech" prizes (ids from the verified MODDING.md table)
local BOX_TECHS = {
    { 93, "Ballistics" }, { 47, "Chemistry" }, { 377, "Siege Engineers" }, { 435, "Bloodlines" },
    { 231, "Sanctity" }, { 252, "Fervor" }, { 233, "Illumination" }, { 230, "Block Printing" },
    { 380, "Heated Shot" }, { 51, "Architecture" },
}

-- mystery box random numbers: math.random on the clicker's machine only
local rand = math.random or function(a, b) return a + math.floor((Game.Time or 0) * 7) % (b - a + 1) end

-- state
local active = false
local ended = false
local start_time = 0
local players = {}          -- every player (humans and bots), without Gaia and without the Horde player
-- The Horde's owner: the mode's enemy computer player (mod.json "enemy_player": true, single player),
-- so every unit and building fights it on sight. Without one (multiplayer, 8 players) it is Gaia.
local horde_owner = nil
local function horde_player() return horde_owner or Game.Player(0) end

local castle_id = nil
local castle_seen = false
local castle_target_x, castle_target_y = nil, nil
local castle_x, castle_y = nil, nil
local castle_retry_done = false
local pre_castles = {}

local current_round = 0
local rounds_survived = 0
local state = "break"       -- "break" (countdown) | "fight" (round running)
local next_round_at = 0
local spawn_queue = {}      -- chunks of the running round: { at, id, n, x, y }
local spawn_done_at = 0     -- game time of the last spawn command of the round
local tower_count = 0

local horde_prev = {}       -- [unit id] = true: Horde units seen last second (a missing one = a kill)
local orders = {}           -- [unit id] = { x, y, at }: where a Horde unit was at the last tick, and when ordered
local last_ai_at = -100
local shown_wave, shown_next = -1, -1
local perks = {}            -- [player id][perk name] = true (local to the machine that clicked)

local rng_state = 1

-- Round timer and overlapping rounds (Last Stand 2.7)
-- (one table: the main chunk is close to Lua's limit of 200 locals)
local ST = {}
local function reset_round_state()
    ST.round_of = {}           -- [Horde unit id] = the round it came with (0 = unknown / older leftover)
    ST.round_started_at = 0    -- game time the running round started
    ST.round_deadline = nil    -- game time the running round's limit runs out (nil = no limit)
    ST.round_warned = false    -- the "30 seconds left" message was given
    ST.elapsed_written = -1    -- last value written to RK.elapsed
    -- statistics (the same on every machine; restored from the host's resources in a saved game)
    ST.stat_missed = 0         -- rounds lost to the time limit
    ST.stat_longest = 0        -- longest round in seconds (cleared or timed out)
    ST.stat_bosses = 0         -- champions killed
    ST.last_pts = nil          -- the last round's spawn points (Fortify)
    ST.rescues = 0             -- rescues given this game (LS.check_rescue)
    ST.rescue_at = -100        -- round of the last rescue
    ST.pop_peak = {}           -- [player id] = highest population seen
    ST.castle_hp_max = 0       -- highest Castle HP seen
    ST.rescue_check_at = -100
end
reset_round_state()

local function clamp(val, lo, hi, fallback)
    local n = tonumber(val) or fallback
    if n < lo then n = lo elseif n > hi then n = hi end
    return math.floor(n)
end

local AGE_INDEX = { Dark = 0, Feudal = 1, Castle = 2, Imperial = 3 }
local function get_config()
    return {
        rounds = clamp(S.rounds, 0, 100, 0),                -- 0 = endless
        break_seconds = clamp(S.break_seconds, 5, 120, 20),
        grace_seconds = clamp(S.grace_seconds, 10, 300, 90),
        difficulty = S.difficulty or "Normal",
        start_bonus = clamp(S.start_bonus, 0, 5000, 1000),
        start_age = AGE_INDEX[S.start_age or "Feudal"] or 1,
        mult = DIFF_MULT[S.difficulty] or 1.0,
        time_mult = TIME_MULT[S.round_time or "Normal"] or 1.0,   -- 0 = no round time limit
        early_help = (S.early_help or "On") ~= "Off",
        rescue = (S.rescue or "On") ~= "Off",                       -- LS.check_rescue
    }
end

-- deterministic random numbers for spawn points (same result on every machine)
local function rnd()
    rng_state = (rng_state * 1103515245 + 12345) & 0x7fffffff
    return rng_state / 2147483648
end

-- Sounds. The game's own files are played from the player's own game folder (nothing copied
-- into the mod); round_won.wav (_src3d/round_won.py) and victory.wav (_src3d/fanfare.py) are the mod's own.
-- Sound.PlayFile(path, seconds) needs Wololoader 0.7.5 to stop early; older ones play it whole.
local IFACE = "resources/_common/drs/interface/"
local STREAM = "resources/_common/sound/stream/"
local function sfx(name)
    if name == "time_warn" then Sound.Play("TownBell")
    elseif name == "time_up" then Sound.PlayFile(IFACE .. "50312.wav")          -- relic lost
    elseif name == "buy" then Sound.PlayFile(IFACE .. "50360.wav")              -- market buy
    elseif name == "early" then Sound.Play("TownRecall")
    elseif name == "round_won" then
        if not (MOD.dir and Sound.PlayFile(MOD.dir .. "\\sounds\\round_won.wav")) then Sound.Play("Objective") end
    elseif name == "victory" then   -- the mod's own fanfare (_src3d/fanfare.py); the game's music as a fallback
        if not (MOD.dir and Sound.PlayFile(MOD.dir .. "\\sounds\\victory.wav")) then Sound.PlayFile(STREAM .. "won1.mp3") end
    elseif name == "defeat" then Sound.PlayFile(STREAM .. "lost.mp3")
    end
end

local function commander(text, color)
    UI.Chat(text, { From = "Commander", Color = color })
    print("Commander: " .. text)   -- a few lines per round: makes test runs and bug reports readable
end

local function player_label(p)
    return "Player " .. tostring(p.Id)
end

local function safe_create(player, unit_id, x, y, opts)
    local ok, res = pcall(player.CreateUnit, player, unit_id, math.max(3, x), math.max(3, y), opts)
    if not ok then
        print("LastStand: CreateUnit failed for type " .. tostring(unit_id) .. ": " .. tostring(res))
        return false
    end
    return true
end

-- Take an object off the map without a death: no collapsing building, rubble, corpse or sound
-- (Unit:Remove, Wololoader 0.7.5). Unit:Delete is the player's delete key and plays the death.
local function remove_unit(u)
    if u.Remove then return pcall(u.Remove, u) end
    return pcall(u.Delete, u)
end

local function find_player_tcs(p)
    local list = {}
    for _, u in ipairs(p:Units()) do
        if TOWN_CENTERS[u.Type] then
            list[#list + 1] = u
        end
    end
    return list
end

-- The Castle stands in the middle of the map. Random maps put the players on a circle around the
-- map centre, so the average of every player's Town Center (bots included) is the centre and the
-- players start around the Castle. Near-by spots are tried if a building is already there.
local function compute_castle_spot()
    local sx, sy, n, buildings = 0, 0, 0, {}
    for _, p in ipairs(players) do
        for _, u in ipairs(p:Units()) do
            if TOWN_CENTERS[u.Type] then sx, sy, n = sx + u.X, sy + u.Y, n + 1 end
            if u.IsBuilding then buildings[#buildings + 1] = u end
        end
    end
    if n == 0 then return 30, 30 end
    local mx, my = sx / n, sy / n
    if n == 1 then mx, my = mx + 8, my end      -- a lone player: next to the Town Center
    local candidates = { { 0, 0 }, { 4, 0 }, { 0, 4 }, { -4, 0 }, { 0, -4 }, { 6, 6 }, { -6, -6 } }
    for _, off in ipairs(candidates) do
        local cx, cy = mx + off[1], my + off[2]
        local clear = cx >= 4 and cy >= 4
        for _, o in ipairs(buildings) do
            if not clear then break end
            local dx, dy = cx - o.X, cy - o.Y
            if dx * dx + dy * dy < 20 then clear = false end
        end
        if clear then return cx, cy end
    end
    return math.max(4, mx), math.max(4, my)
end

-- Players start around the Castle. The mode's own map (maps/LastStandArena.rms) does that already;
-- on any other map the Town Centers are near the map edge, so at the start every far player gets a new Town Center on a ring (RING_RADIUS tiles) around the Castle, the old
-- Town Center and houses are removed, and the starting units (villagers, scout...) are rebuilt next to
-- the new Town Center (same unit types, so civ-specific starts stay right). The ring angle comes from
-- the player's place in the sorted list, so every machine computes the same spots; the commands are
-- sent only by the machine that sends for that player (gamecmd).
local RING_RADIUS = 13
local function relocate_players(cx, cy)
    local n = #players
    for i, p in ipairs(players) do
        local a = (i - 1) * 2 * math.pi / n + math.pi / 4
        local dx, dy = math.cos(a), math.sin(a)
        local tx, ty = cx + dx * RING_RADIUS, cy + dy * RING_RADIUS
        local old_buildings, old_units = {}, {}
        for _, u in ipairs(p:Units()) do
            if u.IsBuilding then
                if u.Type ~= CASTLE_ID then old_buildings[#old_buildings + 1] = u end
            else
                old_units[#old_units + 1] = u
            end
        end
        -- the Last Stand Arena map (mod.json "map") already starts everyone near the centre:
        -- only a player whose Town Center is far away (another map, e.g. a multiplayer lobby map) moves
        local near = false
        for _, u in ipairs(old_buildings) do
            if TOWN_CENTERS[u.Type] and (u.X - cx) ^ 2 + (u.Y - cy) ^ 2 <= 24 * 24 then near = true end
        end
        if not near and (#old_buildings > 0 or #old_units > 0) then
            safe_create(p, 109, tx, ty)                   -- the new Town Center first (never zero buildings)
            for _, u in ipairs(old_buildings) do remove_unit(u) end
            -- starting units on the far side of the Town Center (away from the Castle), in rows
            local ox, oy = tx + dx * 3.5, ty + dy * 3.5
            local px, py = -dy, dx                        -- along the row
            for k, u in ipairs(old_units) do
                local row, col = (k - 1) // 4, (k - 1) % 4
                local ux = ox + dx * row * 1.2 + px * (col - 1.5) * 1.2
                local uy = oy + dy * row * 1.2 + py * (col - 1.5) * 1.2
                if safe_create(p, u.Type, ux, uy) then remove_unit(u) end
            end
        end
    end
end

-- Start kit for everyone: extra resources, shared vision with the allies (Cartography) and a
-- finished Market next to the Town Center, on the side away from the Castle (for trading; the
-- shop is on the Castle's page 2, shared with every ally).
local function equip_players(cx, cy, bonus, start_age)
    for _, p in ipairs(players) do
        if bonus > 0 then
            p:AddFood(bonus); p:AddWood(bonus); p:AddGold(bonus); p:AddStone(bonus)
        end
        pcall(p.SetResource, p, RES_CARTOGRAPHY, 1)
        if start_age > 0 then pcall(p.SetAge, p, start_age) end
        local tc = find_player_tcs(p)[1]
        if tc then
            local dx, dy = tc.X - cx, tc.Y - cy
            local len = math.sqrt(dx * dx + dy * dy)
            if len < 1 then dx, dy, len = 1, 0, 1 end
            safe_create(p, MARKET_ID, tc.X + dx / len * 7, tc.Y + dy / len * 7)
        end
    end
end

-- ---------------------------------------------------------------------------------------------
-- Castle shop (the Castle's page 2; its own page 1 buttons stay untouched)
-- ---------------------------------------------------------------------------------------------

-- player's age 1 Feudal .. 3 Imperial (0 Dark): resource 6, MODDING.md
local function age_of(p)
    return math.max(0, math.min(3, math.floor((p:GetResource(6) or 0) + 0.5)))
end
local function perk_level(p, name)
    return perks[p.Id] and perks[p.Id][name] or 0
end
local function has_perk(p, name)   -- nothing left to buy for the player's current age
    return perk_level(p, name) >= math.max(1, age_of(p))
end

local UNIT_LONGSWORD, UNIT_TWOHANDED = 77, 473
local UNIT_CROSSBOW, UNIT_ARBALEST = 24, 492
local UNIT_GUARD_TOWER, UNIT_KEEP = 234, 235
local UNIT_CAVALIER = 283
local function tier(p) return math.max(1, age_of(p)) end   -- Dark counts as Feudal
local function by_age(p, t) return t[tier(p)] end

local function research_all(p, list)
    for _, tech in ipairs(list) do
        local ok, err = pcall(p.Research, p, tech)
        if not ok then print("LastStand: Research " .. tech .. " failed: " .. tostring(err)) end
    end
end

-- Mystery Box prizes. Each one is a function(bx, by, buyer).
local TEDDY_LINES = {
    "The chest holds a wooden toy horse. The Horde is not impressed.",
    "Only a jester's hat inside. Maybe next time.",
    "The chest is full of turnips. The cooks are pleased, the soldiers are not.",
    "A forged royal letter promising reinforcements. None will come.",
}
local BOX_PRIZES = {
    { w = 25, run = function(bx, by, buyer)
        for i = 1, 6 do
            local off = UNIT_OFFSETS[i]
            safe_create(buyer, age_of(buyer) >= 3 and UNIT_CAVALIER or UNIT_KNIGHT, bx + off[1], by + off[2])
        end
        commander(player_label(buyer) .. " opened the Merchant's Chest: 6 " .. (age_of(buyer) >= 3 and "Cavaliers" or "Knights") .. " ride out!", buyer.Id)
    end },
    { w = 15, run = function(bx, by, buyer)
        for i = 1, 2 do
            local off = UNIT_OFFSETS[i]
            safe_create(buyer, UNIT_TREBUCHET, bx + off[1], by + off[2])
        end
        commander(player_label(buyer) .. " opened the Merchant's Chest: 2 Trebuchets!", buyer.Id)
    end },
    { w = 20, run = function(_, _, buyer)
        local t = BOX_TECHS[rand(1, #BOX_TECHS)]
        pcall(buyer.Research, buyer, t[1])
        commander(player_label(buyer) .. " opened the Merchant's Chest: free " .. t[2] .. "!", buyer.Id)
    end },
    { w = 20, run = function(_, _, buyer)
        buyer:AddGold(1000)
        commander(player_label(buyer) .. " opened the Merchant's Chest: +1000 Gold!", buyer.Id)
    end },
    { w = 20, run = function(_, _, buyer)
        commander(TEDDY_LINES[rand(1, #TEDDY_LINES)], buyer.Id)
    end },
}

local function open_mystery_box(bx, by, buyer)
    local roll = rand(1, 100)
    for _, prize in ipairs(BOX_PRIZES) do
        if roll <= prize.w then
            prize.run(bx, by, buyer)
            return
        end
        roll = roll - prize.w
    end
    BOX_PRIZES[#BOX_PRIZES].run(bx, by, buyer)
end

-- perk = true: bought once per player; the button is disabled afterwards
-- Map vision: a grid of map revealers (837 REVEAL, line of sight 4) over the whole map, owned by
-- the buyer; every player has Cartography (shared vision), so all allies see every enemy.
local VISION_STEP = 7
local vision_until = 0      -- 0 none, -1 whole game, else the last round it lasts
local vision_owner = nil
local vision_ending = false
local function vision_grid(owner)
    local mx, my = castle_target_x or 60, castle_target_y or 60
    for x = 3, mx * 2 - 3, VISION_STEP do
        for y = 3, my * 2 - 3, VISION_STEP do safe_create(owner, 837, x, y) end
    end
end
-- The grid's owner is whoever has more than 20 revealers (the same on every machine; only the
-- owner's machine sends the deletes).
local function vision_remove()
    for _, p in ipairs(players) do
        local list = p:UnitsOfType(837)
        if #list > 20 then for _, u in ipairs(list) do pcall(u.Delete, u) end end
    end
    vision_owner = nil
end
local function set_vision(until_round)
    vision_until = until_round
    for _, p in ipairs(players) do p:SetResource(RES_VISION, until_round) end
end


-- Fortify (shop button 3). Towers go on the road the Horde took last round: between the Castle and
-- the spawn ring, LS.FORT_DIST tiles out from the Castle (just outside the ring of Town Centers),
-- side by side across the road so they cover each other. The road with the fewest towers is used
-- (the last round's spawn points, ST.last_pts; four diagonals before round 1 or after loading a
-- game). The purchase runs on the buyer's machine only (a click), like every shop item; the tower
-- count it reads is map state, the same on every machine.
LS.FORT_TYPES = { WATCH_TOWER_ID, UNIT_GUARD_TOWER, UNIT_KEEP }
LS.FORT_CAP = 10          -- towers (any player's) within LS.FORT_RADIUS of the Castle
LS.FORT_RADIUS = 26
LS.FORT_DIST = 18
LS.FORT_STEP = 0.15       -- +15% price per standing tower
-- tower per Age and the techs of each Age (ids checked in empires2_x2_p1.dat 2026-11-29, tools/
-- datfile.py: 140 Guard Tower, 50 Masonry, 322 Murder Holes (Castle Age); 63 Keep (needs 140),
-- 51 Architecture (needs 50), 379 Hoardings, 608 Arrowslits (Imperial Age; the game adds 610/611
-- for Guard Towers / Keeps itself)). Research skips what the player has already.
LS.FORT_TOWER = { WATCH_TOWER_ID, UNIT_GUARD_TOWER, UNIT_KEEP }
LS.FORT_N = { 3, 2, 2 }
LS.FORT_NAME = { "Watch Towers", "Guard Towers", "Keeps" }
LS.FORT_TECHS = { {}, { 140, 50, 322 }, { 63, 51, 379, 608 } }

-- Towers of every player near the Castle: count and positions (cached for the game second).
function LS.fort_scan()
    local now = Game.Time or 0
    if LS.fort_at == now and LS.fort_list then return LS.fort_list end
    local cx, cy = castle_x or castle_target_x, castle_y or castle_target_y
    local list = {}
    if cx then
        local r2 = LS.FORT_RADIUS * LS.FORT_RADIUS
        local function take(x, y)
            if (x - cx) ^ 2 + (y - cy) ^ 2 <= r2 then list[#list + 1] = { x, y } end
        end
        if FAST then
            local r = Game.UnitsFlat(players, { Types = LS.FORT_TYPES })
            for i = 1, r.N do take(r.X[i], r.Y[i]) end
        else
            for _, p in ipairs(players) do
                for _, t in ipairs(LS.FORT_TYPES) do
                    for _, u in ipairs(p:UnitsOfType(t)) do take(u.X, u.Y) end
                end
            end
        end
    end
    LS.fort_at, LS.fort_list = now, list
    return list
end
function LS.fort_count() return #LS.fort_scan() end
function LS.fort_cost(item, p)
    local base = item.costs[p and tier(p) or 1]
    return math.floor(base * (1 + LS.FORT_STEP * LS.fort_count()) / 10 + 0.5) * 10
end

-- Directions (unit vectors from the Castle) the Horde can come from.
function LS.fort_roads(cx, cy)
    local roads = {}
    for _, pt in ipairs(ST.last_pts or {}) do
        local dx, dy = pt[1] - cx, pt[2] - cy
        local len = math.sqrt(dx * dx + dy * dy)
        if len > 1 then roads[#roads + 1] = { dx / len, dy / len } end
    end
    if #roads == 0 then
        local d = math.sqrt(0.5)
        roads = { { d, d }, { -d, d }, { d, -d }, { -d, -d } }
    end
    return roads
end

function LS.fortify(bx, by, buyer)
    local t = tier(buyer)
    local cx, cy = castle_x or bx, castle_y or by
    local mx, my = castle_target_x or 60, castle_target_y or 60
    local towers = LS.fort_scan()
    -- the road with the fewest towers near the spot where this one would stand (ties: the first)
    local best, best_n = nil, 1e9
    for _, rd in ipairs(LS.fort_roads(cx, cy)) do
        local px, py = cx + rd[1] * LS.FORT_DIST, cy + rd[2] * LS.FORT_DIST
        local n = 0
        for _, tw in ipairs(towers) do
            if (tw[1] - px) ^ 2 + (tw[2] - py) ^ 2 <= 64 then n = n + 1 end
        end
        if n < best_n then best, best_n = rd, n end
    end
    local n = math.min(LS.FORT_N[t], LS.FORT_CAP - #towers)
    local used = {}
    for i = 1, math.max(1, n) do
        local side = (i - (n + 1) / 2) * 4                         -- across the road, 4 tiles apart
        local d = LS.FORT_DIST + (#towers > 0 and best_n * 2 or 0)  -- a second row further out
        local x = cx + best[1] * d - best[2] * side
        local y = cy + best[2] * d + best[1] * side
        x = math.max(4, math.min(mx * 2 - 4, x))
        y = math.max(4, math.min(my * 2 - 4, y))
        if Game.FreeSpot then
            local fx, fy = Game.FreeSpot(x, y, 5)
            local clash = false
            for _, u in ipairs(used) do
                if fx and (u[1] - fx) ^ 2 + (u[2] - fy) ^ 2 < 4 then clash = true end
            end
            if fx and not clash then x, y = fx, fy end
        end
        used[#used + 1] = { x, y }
        safe_create(buyer, LS.FORT_TOWER[t], x, y)
    end
    local techs = {}
    for k = 1, t do
        for _, tech in ipairs(LS.FORT_TECHS[k]) do techs[#techs + 1] = tech end
    end
    research_all(buyer, techs)
    LS.fort_at = nil
    local what = math.max(1, n) .. " " .. LS.FORT_NAME[t]
    commander(player_label(buyer) .. " fortified the Horde's road: " .. what ..
        (t >= 2 and (t == 2 and " with Masonry and Murder Holes" or " with Architecture, Hoardings and Arrowslits") or "") ..
        " (" .. math.min(LS.FORT_CAP, #towers + math.max(1, n)) .. "/" .. LS.FORT_CAP .. " towers).", buyer.Id)
    sfx("buy")
end


local SHOP_ITEMS = {
    {
        name = "LastStandMercenaries", button = 1, icon = "hire_mercenaries", fallback_icon = 32,
        costs = { 300, 450, 650 }, label = "Hire Mercenaries",
        help_by_age = { "5 Men-at-Arms", "5 Long Swordsmen", "5 Two-Handed Swordsmen" },
        run = function(bx, by, buyer)
            local id = by_age(buyer, { UNIT_MAA, UNIT_LONGSWORD, UNIT_TWOHANDED })
            for i = 1, 5 do
                local off = UNIT_OFFSETS[i]
                safe_create(buyer, id, bx + off[1], by + off[2])
            end
            commander(player_label(buyer) .. " hired " .. by_age(buyer, { "5 Men-at-Arms", "5 Long Swordsmen", "5 Two-Handed Swordsmen" }) .. "!", buyer.Id)
            sfx("buy")
        end,
    },
    {
        name = "LastStandArchers", button = 2, icon = "archer_company", fallback_icon = 32,
        costs = { 400, 550, 750 }, label = "Archer Company",
        help_by_age = { "6 Archers", "6 Crossbowmen", "6 Arbalests" },
        run = function(bx, by, buyer)
            local id = by_age(buyer, { UNIT_ARCHER, UNIT_CROSSBOW, UNIT_ARBALEST })
            for i = 1, 6 do
                local off = UNIT_OFFSETS[i]
                safe_create(buyer, id, bx + off[1], by + off[2])
            end
            commander(player_label(buyer) .. " deployed an Archer Company!", buyer.Id)
            sfx("buy")
        end,
    },
    {
        -- Fortify (Last Stand 2.8; was "Build a Tower": one tower by the Castle was not worth its price).
        -- Towers stand on the Horde's road (LS.fortify), the age's tower and Castle defence techs
        -- come with it, and it can be bought again until LS.FORT_CAP towers stand (each standing
        -- tower makes the next purchase dearer, LS.fort_cost).
        name = "LastStandTower", button = 3, icon = "watch_tower", fallback_icon = 32,
        costs = { 450, 700, 1000 }, label = "Fortify",
        help_by_age = {
            "3 Watch Towers on the road the Horde came by last round.",
            "2 Guard Towers on the Horde's road, plus Guard Tower, Masonry and Murder Holes (every tower and the Castle).",
            "2 Keeps on the Horde's road, plus Keep, Architecture, Hoardings and Arrowslits (and the Castle Age ones).",
        },
        cost_fn = function(item, buyer) return LS.fort_cost(item, buyer) end,
        condition = function() return LS.fort_count() < LS.FORT_CAP end,
        run = function(bx, by, buyer) LS.fortify(bx, by, buyer) end,
    },
    {
        name = "LastStandSupplies", button = 4, icon = "supply_drop", fallback_icon = 49,
        costs = { 150, 250, 350 }, label = "Supply Wagon",
        help_by_age = { "+250 Food, +250 Wood, +150 Gold", "+450 Food, +450 Wood, +250 Gold", "+650 Food, +650 Wood, +350 Gold" },
        run = function(_, _, buyer)
            local f, g = by_age(buyer, { 250, 450, 650 }), by_age(buyer, { 150, 250, 350 })
            buyer:AddFood(f)
            buyer:AddWood(f)
            buyer:AddGold(g)
            commander(player_label(buyer) .. " bought a Supply Wagon! (+" .. f .. " Food, +" .. f .. " Wood, +" .. g .. " Gold)", buyer.Id)
            sfx("buy")
        end,
    },
    {
        name = "LastStandMysteryBox", button = 5, icon = "mystery_box", fallback_icon = 32,
        costs = { 950, 950, 950 }, label = "Merchant's Chest",
        help_by_age = { "A random prize: 6 Knights, 2 Trebuchets, a free tech, +1000 Gold... or nothing useful." },
        run = function(bx, by, buyer)
            Sound.Play("Relic")
            open_mystery_box(bx, by, buyer)
        end,
    },
    {
        name = "LastStandScouts", button = 9, icon = "scout_network", fallback_icon = 32,
        costs = { 1000, 1000, 1000 }, label = "Scout Network",
        help_by_age = { "Your scouts watch the whole map: every enemy is visible to all allies for the next 3 rounds." },
        run = function(_, _, buyer)
            if vision_until ~= -1 then
                -- vision_until is the synced resource (read every second): one grid for all buyers
                if vision_until == 0 then vision_owner = buyer; vision_grid(buyer) end
                set_vision(math.max(vision_until, current_round + 3))
            end
            commander(player_label(buyer) .. " set up a Scout Network: the whole map is watched until round " ..
                (vision_until == -1 and "the end" or tostring(vision_until)) .. ".", buyer.Id)
            sfx("buy")
        end,
    },
    {
        name = "LastStandCartographers", button = 10, icon = "royal_cartographers", fallback_icon = 32,
        costs = { 5000, 5000, 5000 }, label = "Royal Cartographers",
        help_by_age = { "The whole map stays visible to all allies for the rest of the game." },
        condition = function() return vision_until ~= -1 end,
        run = function(_, _, buyer)
            if vision_until == 0 then vision_owner = buyer; vision_grid(buyer) end
            set_vision(-1)
            commander(player_label(buyer) .. " hired the Royal Cartographers: the whole map is visible for the rest of the game!", buyer.Id)
            sfx("buy")
        end,
    },
    {
        name = "LastStandJuggernaut", button = 6, icon = "juggernaut", fallback_icon = 32, perk = true,
        costs = { 700, 1100, 1600 }, label = "Iron Armour", techs = TECHS_ARMOUR,
        help_by_age = { "Once per Age. The armour upgrades of your Age and the ones before it (infantry, cavalry, archers)." },
        run = function(_, _, buyer)
            commander(player_label(buyer) .. " equipped the army with Iron Armour!", buyer.Id)
            sfx("buy")
        end,
    },
    {
        name = "LastStandSpeedCola", button = 7, icon = "speed_cola", fallback_icon = 32, perk = true,
        costs = { 500, 800, 1200 }, label = "Guild Charter", techs = TECHS_GUILD,
        help_by_age = { "Once per Age. The economy upgrades of your Age and the ones before it (Wheelbarrow, Hand Cart, Conscription, gathering)." },
        run = function(_, _, buyer)
            commander(player_label(buyer) .. " signed the Guild Charter! Faster work and training.", buyer.Id)
            sfx("buy")
        end,
    },
    {
        name = "LastStandPackAPunch", button = 8, icon = "pack_a_punch", fallback_icon = 32, perk = true,
        costs = { 900, 1500, 2400 }, label = "Royal Armoury", techs = TECHS_ARMOURY,
        help_by_age = { "Once per Age. The unit line and blacksmith attack upgrades of your Age and the ones before it." },
        run = function(_, _, buyer)
            commander(player_label(buyer) .. " opened the Royal Armoury! Every unit line upgraded.", buyer.Id)
            sfx("buy")
        end,
    },
}

local function add_command_safe(spec, fallback_icon)
    local ok, err = pcall(Game.AddCommand, spec)
    if not ok then
        print("LastStand: icon fallback for " .. spec.name .. ": " .. tostring(err))
        spec.icon = fallback_icon
        Game.AddCommand(spec)
    end
end

-- The shop is on the Castle's page 2. Its commands are shared (Game.AddCommand shared = true), so
-- every ally who selects the Castle gets the same page 2 and buys with their own Points.
local SHOP_BUILDINGS = { { id = CASTLE_ID, suffix = "" } }

local shop_tier = 0   -- the Age the shop buttons were registered for
local function item_cost(item, p)
    if item.cost_fn then return item.cost_fn(item, p) end
    return item.costs[p and tier(p) or 1]
end
-- Button text and tooltip for the local player's Age (the commands are registered again on an age up).
local function item_texts(item)
    local me = Game.LocalPlayer
    local t = me and tier(me) or 1
    local cost = item_cost(item, me)
    local what = item.help_by_age[t] or item.help_by_age[1]
    if item.cost_fn then
        what = what .. " Up to " .. LS.FORT_CAP .. " towers by the Castle (" .. LS.fort_count() ..
            " now); every standing tower makes the next one 15% dearer."
    end
    return item.label .. " (" .. cost .. " Points)", "Cost: " .. cost .. " Points. " .. what
end

local function register_shop()
    if not Game.AddCommand then return end
    shop_tier = Game.LocalPlayer and tier(Game.LocalPlayer) or 1
    for _, item in ipairs(SHOP_ITEMS) do
      for _, sb in ipairs(SHOP_BUILDINGS) do
        local page, button = 2, item.button
        item.text, item.help = item_texts(item)
        add_command_safe({
            building = sb.id,
            page = page,
            button = button,
            icon = item.icon,
            name = item.name .. sb.suffix,
            text = item.text,
            help = item.help,
            condition = item.name .. sb.suffix,
            condition_action = "disable",
            shared = true,
            mode = "last_stand",   -- the shop exists only in Last Stand games (Wololoader 0.7.5)
        }, item.fallback_icon)
      end
    end
end

local function unregister_shop()
    if not Game.RemoveCommand then return end
    for _, item in ipairs(SHOP_ITEMS) do
        for _, sb in ipairs(SHOP_BUILDINGS) do Game.RemoveCommand(item.name .. sb.suffix) end
    end
end

-- Can this player buy the item now? (enough Points, perk not bought yet, item's own condition)
local function can_buy(item, buyer)
    if not active or ended or not buyer then return false end
    if item.perk and has_perk(buyer, item.name) then return false end
    if item.condition and not item.condition() then return false end
    return (buyer:GetResource(RES_POINTS) or 0) >= item_cost(item, buyer)
end

-- A purchase, run on the buyer's machine only (a button click): every effect is a game command.
local function buy_item(item, buyer)
    if not can_buy(item, buyer) then return end
    local cost = item_cost(item, buyer)
    buyer:AddResource(RES_POINTS, -cost)
    buyer:AddResource(RK.spent, cost)    -- statistics (synced resources, see RK.kills)
    buyer:AddResource(RK.items, 1)
    if item.perk then
        -- the techs of every age from the last bought one up to the buyer's own
        local from, to = perk_level(buyer, item.name) + 1, tier(buyer)
        for t = from, to do research_all(buyer, item.techs[t]) end
        perks[buyer.Id] = perks[buyer.Id] or {}
        perks[buyer.Id][item.name] = to
        buyer:AddResource(RES_PERKS, (to - from + 1) * PERK_SHIFT[item.name])
    end
    item.run(castle_x or castle_target_x or 20, castle_y or castle_target_y or 20, buyer)
end

for _, item in ipairs(SHOP_ITEMS) do
  for _, sb in ipairs(SHOP_BUILDINGS) do
    Game.CommandCondition(item.name .. sb.suffix, function(building)
        return can_buy(item, Game.LocalPlayer or (building and building.Owner))
    end)

    Game.OnCommand(item.name .. sb.suffix, function(building)
        buy_item(item, Game.LocalPlayer or (building and building.Owner))
    end)
  end
end


-- Trade goods for Points at your own Market (page 2, slots 1-4: the Market's own buttons and the
-- Sell/Buy rows stay as they are). Points are worth a lot (25 = half a survived round), and the
-- rates follow how easy a resource is to get: wood and food come without end (forests, farms), so
-- they cost the most; stone and gold mines run out. Like the game's own Market, every trade of a
-- resource makes the next one 15% dearer for that player (the clicker's machine runs it, so all
-- machines see the same commands).
local TRADE_STEP = 0.15
local MARKET_TRADES = {
    { name = "LastStandSellFood",  res = 0, base = 500, button = 1, label = "Food",  icon = "trade_food",  fallback = 30 },
    { name = "LastStandSellWood",  res = 1, base = 700, button = 2, label = "Wood",  icon = "trade_wood",  fallback = 29 },
    { name = "LastStandSellStone", res = 2, base = 300, button = 3, label = "Stone", icon = "trade_stone", fallback = 31 },
    { name = "LastStandSellGold",  res = 3, base = 250, button = 4, label = "Gold",  icon = "trade_gold",  fallback = 28 },
}
local TRADE_POINTS = 25
local trades_done = {}   -- [resource] = trades made by the local player
local function trade_amount(t)
    local n = trades_done[t.res] or 0
    return math.floor(t.base * (1 + TRADE_STEP) ^ n / 10 + 0.5) * 10
end
local function register_trades()
    if not Game.AddCommand then return end
    for _, t in ipairs(MARKET_TRADES) do
        local amount = trade_amount(t)
        local spec = {
            building = MARKET_ID, page = 2, button = t.button, icon = t.icon, name = t.name,
            text = "Trade " .. amount .. " " .. t.label .. " for " .. TRADE_POINTS .. " Points",
            help = "Give " .. amount .. " " .. t.label .. " for " .. TRADE_POINTS .. " Points to spend at the Castle. Each trade raises the price of the next one.",
            condition = t.name, condition_action = "disable", mode = "last_stand",
        }
        if not pcall(Game.AddCommand, spec) then spec.icon = t.fallback; pcall(Game.AddCommand, spec) end
    end
end
local function unregister_trades()
    if not Game.RemoveCommand then return end
    for _, t in ipairs(MARKET_TRADES) do Game.RemoveCommand(t.name) end
end
for _, t in ipairs(MARKET_TRADES) do
    Game.CommandCondition(t.name, function()
        local me = Game.LocalPlayer
        return active and not ended and me ~= nil and (me:GetResource(t.res) or 0) >= trade_amount(t)
    end)
    Game.OnCommand(t.name, function()
        local me = Game.LocalPlayer
        local amount = trade_amount(t)
        if not (active and not ended and me) or (me:GetResource(t.res) or 0) < amount then return end
        me:AddResource(t.res, -amount)
        me:AddResource(RES_POINTS, TRADE_POINTS)
        trades_done[t.res] = (trades_done[t.res] or 0) + 1
        register_trades()        -- the new price on the button
        sfx("buy")
    end)
end

-- The shop's names, costs and units follow the local player's Age: refresh the buttons on an age up.
Game.OnAgeUp(function(p)
    local me = Game.LocalPlayer
    if active and not ended and me and p and p.Id == me.Id then register_shop() end
end)

-- ---------------------------------------------------------------------------------------------
-- The Horde: what a round contains
-- ---------------------------------------------------------------------------------------------

local build_round
do
-- Normal mix: { unit line, weight, first round }: rounds 1-2 are Militia only (round 1 is smaller,
-- see build_round), Scouts join in round 3, Spearmen in round 4. No weaker unit works: villagers
-- were put to work by the enemy AI and animals cannot attack buildings (seen 2026-11-26).
local MIX = {
    { "infantry", 50, 1 },
    { "scout",    15, 3 },
    { "spear",    20, 4 },
    { "archer",   20, 5 },
    { "knight",   15, 9 },
    { "skirm",    10, 12 },
}

-- What a round is (Last Stand 2.7):
--   * every 5th round: BOSS round (elephants / siege as before) led by named champions
--   * every 3rd round from round 6 (not a boss round): a SPECIAL themed wave, the themes take turns
--     (cavalry raid, archer volley, siege push, civ warband, crusade with monks, elephant stampede)
--   * other rounds: the normal mix; from round 8 a civ-flavoured group of unique units (15%) joins
-- Everything comes from the round number and rnd() (seeded with the round in start_round), so
-- every machine builds the same round.
local SPECIAL_FIRST = 6
local function is_boss(r) return r % 5 == 0 end
local function is_special(r) return r >= SPECIAL_FIRST and r % 3 == 0 and not is_boss(r) end

local THEMES = {
    { id = "cavalry",   first = 6,  name = "Cavalry Raid" },
    { id = "archers",   first = 6,  name = "Archer Volley" },
    { id = "siege",     first = 9,  name = "Siege Push" },
    { id = "warband",   first = 9,  name = "Warband" },
    { id = "crusade",   first = 12, name = "Crusade" },
    { id = "elephants", first = 15, name = "Stampede" },
}
-- the k-th special round takes the next theme among the ones open by then (a rotation, no state)
local function special_theme(r)
    local k = 0
    for i = SPECIAL_FIRST, r do if is_special(i) then k = k + 1 end end
    local open = {}
    for _, t in ipairs(THEMES) do if r >= t.first then open[#open + 1] = t end end
    return open[(k - 1) % #open + 1]
end

local function flavours_open(r)
    local open = {}
    for _, f in ipairs(FLAVOURS) do if r >= f[1] then open[#open + 1] = f end end
    return open
end
local function flavour_unit(u, r)
    if u[3] and r >= FLAVOUR_ELITE_ROUND then return u[3], u[4] end
    return u[1], u[2]
end

-- returns { {id, label, count}, ... }, announcement or nil, kind ("normal" | "special" | "boss")
function build_round(r, mult)
    local groups = {}
    local function add(uid, label, n)
        n = math.floor(n + 0.5)
        if not uid or n < 1 then return end
        for _, g in ipairs(groups) do   -- the same unit twice: one group
            if g.id == uid then g.count = g.count + n; return end
        end
        groups[#groups + 1] = { id = uid, label = label, count = n }
    end
    local function add_line(line, n) local id, name = line_unit(line, r); add(id, name, n) end
    -- the normal mix for `want` units
    local function add_mix(want)
        local sum, live = 0, {}
        for _, m in ipairs(MIX) do
            if r >= m[3] then live[#live + 1] = m; sum = sum + m[2] end
        end
        for _, m in ipairs(live) do add_line(m[1], math.max(1, want * m[2] / sum)) end
    end
    -- one civ's unique units for `want` units; returns the civ name
    local function add_flavour(f, want)
        local units = f[3]
        for _, u in ipairs(units) do
            local id, name = flavour_unit(u, r)
            add(id, name, math.max(1, want / #units))
        end
        return f[2]
    end

    local total = math.min(160, math.floor((6 + 3 * r) * mult + 0.5))
    if r == 1 then total = math.max(3, math.floor(5 * mult + 0.5)) end -- an easy start
    local msg, kind = nil, "normal"

    if is_boss(r) then
        kind = "boss"
        local tier = r // 5
        if r % 10 == 0 then
            -- every 10th round: something wild
            add(UNIT_ELEPHANT, "War Elephants", (1 + tier) * mult)
            add(UNIT_TREBUCHET, "Trebuchets", math.min(6, tier) * mult)
            local rid, rname = line_unit("ram", math.max(r, 20))   -- at least Capped Rams
            add(rid, rname, (1 + tier) * mult)
            add_line("mangonel", tier * mult)
            msg = "ROUND " .. r .. ": THE APOCALYPSE! Elephants, trebuchets and rams are coming!"
        elseif tier % 2 == 1 and tier % 3 ~= 0 then
            add(UNIT_ELEPHANT, "War Elephants", (1 + tier) * mult)
            msg = "ROUND " .. r .. ": BOSS ROUND! The War Elephants are coming!"
        else
            add(UNIT_TREBUCHET, "Trebuchets", math.min(4, 1 + tier // 2) * mult)
            add_line("ram", (1 + tier) * mult)
            msg = "ROUND " .. r .. ": BOSS ROUND! Siege engines march on the Castle!"
        end
        -- the champions: one more every 20 rounds, taking turns through CHAMPIONS
        local n = 1 + r // 20
        local names = {}
        for i = 1, n do
            local c = CHAMPIONS[((tier - 1) + (i - 1)) % #CHAMPIONS + 1]
            add(c[1], c[2] .. " (" .. c[3] .. ")", 1)
            names[#names + 1] = c[2] .. " (" .. c[3] .. ")"
        end
        msg = msg .. " Leading them: " .. table.concat(names, " and ") .. "!"
        add_mix(total * 0.6)   -- the escort
        return groups, msg, kind
    end

    if is_special(r) then
        kind = "special"
        local t = special_theme(r)
        if t.id == "cavalry" then
            -- fast and strong: fewer of them
            local want = total * 0.75
            add_line("scout", want * 0.45)
            if r >= 9 then add_line("knight", want * 0.3) else add_line("scout", want * 0.3) end
            if r >= 12 then add_line("camel", want * 0.25) else add_line(r >= 9 and "knight" or "spear", want * 0.25) end
            msg = "ROUND " .. r .. ": CAVALRY RAID! Riders sweep in from every side - get your spears ready!"
        elseif t.id == "archers" then
            local want = total * 0.9
            add_line("archer", want * 0.45)
            add_line("skirm", want * 0.15)
            add_line("cavarcher", want * 0.2)
            add_line("infantry", want * 0.2)   -- a screen in front of the bows
            msg = "ROUND " .. r .. ": ARCHER VOLLEY! A cloud of arrows is coming - send cavalry and skirmishers!"
        elseif t.id == "siege" then
            add_line("ram", (1 + r // 6) * mult)
            if r >= 12 then add_line("mangonel", (r // 8) * mult) end
            add_line("scorpion", (1 + r // 8) * mult)
            add_mix(total * 0.6)
            msg = "ROUND " .. r .. ": SIEGE PUSH! Rams and catapults march on your walls - cut them down before they arrive!"
        elseif t.id == "warband" then
            local open = flavours_open(r)
            local f = open[1 + math.floor(rnd() * #open)]
            local civ = add_flavour(f, total * 0.4)   -- unique units are strong: 85% of a round in all
            add_mix(total * 0.45)
            msg = "ROUND " .. r .. ": A " .. string.upper(civ) .. " WARBAND! Their finest warriors join the Horde!"
        elseif t.id == "crusade" then
            add(UNIT_MONK, "Monks", math.min(8, 2 + r // 6))
            add_line("knight", total * 0.25)
            add_line("spear", total * 0.2)
            add_line("infantry", total * 0.25)
            msg = "ROUND " .. r .. ": CRUSADE! Monks march with the Horde - kill them before they turn your army!"
        else -- elephants
            add(UNIT_ELEPHANT, "War Elephants", (2 + r // 8) * mult)
            add(UNIT_BATTLE_ELEPHANT, "Battle Elephants", (1 + r // 10) * mult)
            add_line("archer", total * 0.25)
            add_line("skirm", total * 0.15)
            msg = "ROUND " .. r .. ": STAMPEDE! Elephants charge the Castle - pikes and monks to the front!"
        end
        return groups, msg, kind
    end

    -- a normal round; from round 8 a civ's unique units take 15% of it
    local want = total
    if r >= 8 then
        local open = flavours_open(r)
        add_flavour(open[1 + math.floor(rnd() * #open)], total * 0.15)
        want = total * 0.85
    end
    add_mix(want)
    if r >= 14 then
        add_line("ram", (1 + (r - 14) // 3) * math.max(1, mult))
    end
    if r >= 18 then
        add_line("mangonel", (1 + (r - 18) // 4) * math.max(1, mult))
    end
    return groups, msg, kind
end
end -- do (build_round)

-- ---------------------------------------------------------------------------------------------
-- Spawn points: a ring 25..40 tiles outside the players' bases
-- ---------------------------------------------------------------------------------------------

local function base_bounds()
    local minx, miny, maxx, maxy = 1e9, 1e9, -1e9, -1e9
    local found = false
    local function take(u)
        found = true
        if u.X < minx then minx = u.X end
        if u.X > maxx then maxx = u.X end
        if u.Y < miny then miny = u.Y end
        if u.Y > maxy then maxy = u.Y end
    end
    for _, p in ipairs(players) do
        for _, u in ipairs(p:Units()) do
            if u.IsBuilding then take(u) end
        end
    end
    if not found then
        for _, p in ipairs(players) do
            for _, u in ipairs(p:Units()) do take(u) end
        end
    end
    if not found then
        local x, y = castle_x or 30, castle_y or 30
        return x, y, 6, 6
    end
    return (minx + maxx) / 2, (miny + maxy) / 2, math.max(6, (maxx - minx) / 2), math.max(6, (maxy - miny) / 2)
end

-- Collect static obstacle positions (Gaia trees/rocks/mines/fish + player buildings) once per round
-- so raiders never spawn trapped inside forests, cliffs, ponds, or buildings.
local function collect_obstacles()
    local obs = {}
    local gaia = Game.Player(0)
    if gaia then
        for _, u in ipairs(gaia:Units()) do
            obs[#obs + 1] = { u.X, u.Y }
        end
    end
    for _, p in ipairs(players) do
        for _, u in ipairs(p:Units()) do
            if u.IsBuilding then
                obs[#obs + 1] = { u.X, u.Y }
            end
        end
    end
    return obs
end

local function min_obstacle_dist2(x, y, obs)
    local best = 1e18
    for i = 1, #obs do
        local dx = x - obs[i][1]
        local dy = y - obs[i][2]
        local d2 = dx * dx + dy * dy
        if d2 < best then best = d2 end
    end
    return best
end

-- Map tiles the Horde must not spawn on: every Gaia object except animals (trees, mines, bushes,
-- cliffs, relics...), one entry per map tile. Rebuilt at each round start (trees get cut). Units
-- created on such a tile were stuck inside the forest (seen in a multiplayer game 2026-11-28).
local GAIA_WALKABLE = { [58] = true, [9] = true }   -- classes: livestock (sheep), prey animals
local blocked = {}
local function rebuild_blocked()
    blocked = {}
    local ok, list = pcall(Game.Player(0).Units, Game.Player(0))
    if not ok or not list then return end
    for _, u in ipairs(list) do
        if not GAIA_WALKABLE[u.Class or -1] then
            blocked[(math.floor(u.X)) * 4096 + math.floor(u.Y)] = true
        end
    end
end
-- the free tile nearest to (x, y), searched in growing squares up to 10 tiles away. Wololoader
-- 0.7.3+ has Game.FreeSpot, which sees every tree on the map (a Lua unit list holds only the first
-- 2048 Gaia objects, so big forests looked empty and the Horde spawned inside them, 2026-11-28).
local function free_spot_lua(x, y, taken)
    local tx, ty = math.floor(x), math.floor(y)
    for r = 0, 10 do
        for dx = -r, r do
            for dy = -r, r do
                if math.max(math.abs(dx), math.abs(dy)) == r then
                    local k = (tx + dx) * 4096 + (ty + dy)
                    if tx + dx >= 3 and ty + dy >= 3 and not blocked[k] and not taken[k] then
                        taken[k] = true
                        return tx + dx + 0.5, ty + dy + 0.5
                    end
                end
            end
        end
    end
    return x, y
end
local function free_spot(x, y, taken)
    if Game.FreeSpot then
        local fx, fy = Game.FreeSpot(x, y, 12)
        if fx then
            local k = math.floor(fx) * 4096 + math.floor(fy)
            if not taken[k] then taken[k] = true; return fx, fy end
        end
    end
    return free_spot_lua(x, y, taken)
end

-- The Horde comes from the edge of the map: points on a ring a few tiles inside the map border
-- (the Castle stands at the map centre, so the map is about 2 * Castle tiles wide), spread around
-- the map, each one the clearest of several tries (away from trees, mines and cliffs).
local function spawn_points(r)
    local mx, my = castle_target_x or 60, castle_target_y or 60
    local radius = math.max(20, math.min(mx, my) - 9)
    local count = math.min(8, 4 + r // 4)
    local base = rnd() * 2 * math.pi
    local CLEAR_D2 = 4.5 * 4.5  -- chunk footprint is ~3 tiles wide; 4.5 tiles keeps every unit clear of trees
    -- FAST: two search grids (every Gaia object; the players' buildings) instead of a Lua list of
    -- up to 2048 Gaia objects tested 24 times per point (the old list also missed big forests).
    local obs, snaps
    if FAST then
        snaps = { Game.Snapshot(0, { All = true }), Game.Snapshot(players, { Buildings = true }) }
    else
        obs = collect_obstacles()
    end
    local function clearance2(px, py)
        if not snaps then return min_obstacle_dist2(px, py, obs) end
        local best = 1e18
        for _, sn in ipairs(snaps) do
            local _, _, _, d = sn:Nearest(px, py, 5)
            if d and d * d < best then best = d * d end
        end
        return best
    end
    local pts = {}
    for i = 1, count do
        local sector = base + (i - 1) * 2 * math.pi / count
        local best_x, best_y, best_d2 = nil, nil, -1
        for attempt = 1, 24 do
            local spread = (attempt <= 8) and 0.35 or 0.9
            local a = sector + (rnd() - 0.5) * spread
            local d = radius - rnd() * 8
            local px = math.max(6, math.min(mx * 2 - 6, mx + math.cos(a) * d))
            local py = math.max(6, math.min(my * 2 - 6, my + math.sin(a) * d))
            local d2 = clearance2(px, py)
            if d2 > best_d2 then
                best_d2 = d2
                best_x, best_y = px, py
            end
            if d2 >= CLEAR_D2 then break end
        end
        pts[i] = { best_x or 10, best_y or 10 }
    end
    return pts
end

-- The round's spawn points are shown for REVEAL_SECONDS: a flare on the map and the minimap
-- (unit 274 FLARE2) and a few revealers (837 REVEAL, line of sight 4) that lift the fog there. They
-- belong to the first player and every player has Cartography (equip_players), so all allies see
-- them. Removed again by hide_spawn_points.
local REVEAL_SECONDS = 8
local REVEAL_OFFSETS = { { 0, 0 }, { 5, 0 }, { -5, 0 }, { 0, 5 }, { 0, -5 } }
local reveal_until = nil
local shown_points = {}     -- spawn points shown this round (their revealers are removed after REVEAL_SECONDS)
local function reveal_spawn_points(pts, used, now)
    local owner = players[1]
    if not owner then return end
    if vision_until ~= 0 then return end   -- the map is watched already; deleting these later would cut holes in the grid
    for i = 1, math.min(#pts, used) do
        local x, y = pts[i][1], pts[i][2]
        shown_points[#shown_points + 1] = { x, y }
        safe_create(owner, 274, x, y)
        for _, off in ipairs(REVEAL_OFFSETS) do safe_create(owner, 837, x + off[1], y + off[2]) end
    end
    reveal_until = now + REVEAL_SECONDS
end
local function hide_spawn_points(now)
    if not reveal_until or now < reveal_until then return end
    reveal_until = nil
    local owner = players[1]
    if not owner then return end
    for _, t in ipairs({ 837, 274 }) do
        for _, u in ipairs(owner:UnitsOfType(t)) do
            for _, pt in ipairs(shown_points) do
                if (u.X - pt[1]) ^ 2 + (u.Y - pt[2]) ^ 2 <= 49 then pcall(u.Delete, u) break end
            end
        end
    end
    shown_points = {}
end

-- Round time limit (seconds, nil = none): time to walk in from the map edge (longer when slow
-- units come: siege, elephants, monks) plus time per unit, times the "Round time limit" setting.
-- The last round of a game with a round count has no limit (nothing comes after it: clear the map
-- to win). Never shorter than the spawn window + 90 s.
-- Last Stand 2.8: about 50% longer than 2.7 (players found the clock too short): round 1 on Normal
-- is 2:00 (was 1:15), Short 1:30, Long 3:00; later rounds grow 1.5x as fast, up to 10:30.
local function is_slow(id) return BIG_UNITS[id] or id == UNIT_MONK or id == 25 end
local function round_limit_of(groups, r, cfg, window)
    if cfg.time_mult <= 0 or (cfg.rounds > 0 and r >= cfg.rounds) then return nil end
    local normal, big, slow = 0, 0, false
    for _, g in ipairs(groups) do
        if BIG_UNITS[g.id] then big = big + g.count else normal = normal + g.count end
        if is_slow(g.id) then slow = true end
    end
    local t = (90 + (slow and 70 or 0) + 3 * normal + 6 * big) * cfg.time_mult
    t = math.max(math.max(90, 120 * cfg.time_mult), math.min(630, t), window + 90)
    return math.floor(t / 5 + 0.5) * 5
end
local function spawn_window(r) return math.min(20, 10 + r) end
-- the same limit again for a loaded game (build_round is deterministic: same seed, same round)
local function round_limit(r, cfg)
    rng_state = (r * 7919 + 31337) & 0x7fffffff
    local groups = build_round(r, cfg.mult)
    return round_limit_of(groups, r, cfg, spawn_window(r))
end
local function clock(secs)
    secs = math.max(0, math.ceil(secs))
    return string.format("%d:%02d", secs // 60, secs % 60)
end

-- Early help (setting "Early help", default On): the first waves come before a town can pay for
-- much, so the king sends a little help that stops mattering by the mid game. Rounds 1-4: two
-- infantry of the starting age next to each player's Town Center; rounds 1-3: one more villager;
-- rounds 1-5: kills are worth 50% more Points (on_kills). Everything goes through safe_create
-- like equip_players, so it is the same on every machine.
local EARLY_LEVY_ROUNDS, EARLY_SETTLER_ROUNDS, EARLY_BOUNTY_ROUNDS = 4, 3, 5
local LEVY_BY_AGE = { [0] = 74, [1] = 75, [2] = 77, [3] = 77 }   -- Militia, Man-at-Arms, Long Swordsman
local LEVY_NAME = { [74] = "Militia", [75] = "Men-at-Arms", [77] = "Long Swordsmen" }
local VILLAGER_ID = 83
local function early_aid(r, cfg)
    if not cfg.early_help or r > EARLY_LEVY_ROUNDS then return end
    local levy = LEVY_BY_AGE[cfg.start_age] or 75
    for _, p in ipairs(players) do
        local tc = find_player_tcs(p)[1]
        local x, y = tc and tc.X or castle_x, tc and tc.Y or castle_y
        if x and y then
            safe_create(p, levy, x + 3, y + 2)
            safe_create(p, levy, x + 2, y + 3)
            if r <= EARLY_SETTLER_ROUNDS then safe_create(p, VILLAGER_ID, x - 2, y + 2) end
        end
    end
    local what = "2 " .. (LEVY_NAME[levy] or "soldiers") .. (r <= EARLY_SETTLER_ROUNDS and " and a settler" or "")
    commander("The King sends " .. what .. " to every town" ..
              (r == 1 and " (early help: rounds 1-4, and kills pay 50% more until round 5)." or "."), 6)
    sfx("early")
end

local function start_round(now)
    local cfg = get_config()
    current_round = current_round + 1
    local r = current_round
    rng_state = (r * 7919 + 31337) & 0x7fffffff

    local groups, boss_msg, kind = build_round(r, cfg.mult)
    -- the Horde's blacksmith (a real enemy player only; Research skips techs it already has)
    if horde_owner then
        for _, t in ipairs(HORDE_TECHS) do
            if r == t[1] then
                for _, tech in ipairs(t[2]) do pcall(horde_owner.Research, horde_owner, tech) end
                commander("The Horde's smiths have learned " .. t[3] .. "!", 2)
            end
        end
    end
    if not Game.FreeSpot then rebuild_blocked() end   -- only the Lua fallback of free_spot needs it
    local pts = spawn_points(r)
    for _, pt in ipairs(pts) do pt[1], pt[2] = free_spot(pt[1], pt[2], {}) end  -- flare/reveal on open ground

    -- chunks of up to 5 units (1-2 for siege), mixed and spread over 10..20 s
    local chunks = {}
    local parts = {}
    for _, g in ipairs(groups) do
        parts[#parts + 1] = g.count .. " " .. g.label
        local size = BIG_UNITS[g.id] and 2 or 5
        local left = g.count
        while left > 0 do
            local n = math.min(size, left)
            chunks[#chunks + 1] = { id = g.id, n = n }
            left = left - n
        end
    end
    for i = #chunks, 2, -1 do -- shuffle (deterministic rnd)
        local j = 1 + math.floor(rnd() * i)
        chunks[i], chunks[j] = chunks[j], chunks[i]
    end
    local window = spawn_window(r)
    for i, c in ipairs(chunks) do
        local pt = pts[((i - 1) % #pts) + 1]
        spawn_queue[#spawn_queue + 1] = {
            at = now + math.floor((i - 1) * window / #chunks),
            id = c.id, n = c.n, x = pt[1], y = pt[2],
        }
    end
    reveal_spawn_points(pts, #chunks, now)
    ST.last_pts = pts            -- Fortify puts its towers on these roads
    state = "fight"
    spawn_done_at = now + window
    ST.round_started_at = now
    local limit = round_limit_of(groups, r, cfg, window)
    ST.round_deadline = limit and (now + limit) or nil
    ST.round_warned = false

    local summary = table.concat(parts, ", ")
    local timing = limit and (" Time limit: " .. clock(limit) .. ".") or
        ((cfg.rounds > 0 and r >= cfg.rounds) and " The last round: clear the map to win!" or "")
    if boss_msg then
        commander(boss_msg .. " (" .. summary .. ")" .. timing, 2)
        Sound.Play(kind == "boss" and "TownBell" or "Attack")
    else
        local lines = {
            "Round " .. r .. "... they're coming!",
            "Round " .. r .. "! Hold the line!",
            "Round " .. r .. " begins. Don't let them reach the Castle!",
            "Round " .. r .. "... brace yourselves!",
        }
        commander(lines[((r - 1) % #lines) + 1] .. " (" .. summary .. ")" .. timing, 2)
        Sound.Play("Attack")
    end
    early_aid(r, cfg)
end

-- spawn the chunks that are due (game time, same on every machine)
local function run_spawn_queue(now)
    if #spawn_queue == 0 then return end
    local owner = horde_player()
    local opts = (not horde_owner) and { Capturable = false } or nil
    local rest = {}
    local taken = {}
    for _, c in ipairs(spawn_queue) do
        if c.at <= now then
            local cols = 3
            local bx, by = free_spot(c.x, c.y, taken)   -- one open spot per group, units around it
            for i = 1, c.n do
                local dx = ((i - 1) % cols - 1) * 1.1
                local dy = ((i - 1) // cols) * 1.1
                safe_create(owner, c.id, bx + dx, by + dy, opts)
            end
        else
            rest[#rest + 1] = c
        end
    end
    spawn_queue = rest
end

-- ---------------------------------------------------------------------------------------------
-- The Horde's brain (cheap: one scan of the players' units per tick, one target per map cell)
-- ---------------------------------------------------------------------------------------------

-- (FAST: see the top of the file)

local function scan_horde()
    local owner = horde_player()
    local cur, n = {}, 0
    if FAST then
        local h = Game.UnitsOfTypes(owner, HORDE_TYPES)
        for i = 1, h.N do cur[h.Id[i]] = { Id = h.Id[i], X = h.X[i], Y = h.Y[i], Type = h.Type[i] } end
        return cur, h.N
    end
    for _, t in ipairs(HORDE_TYPES) do
        for _, u in ipairs(owner:UnitsOfType(t)) do
            cur[u.Id] = u
            n = n + 1
        end
    end
    return cur, n
end

-- one representative (preferably a building) per 8x8 tile cell of everything the players own
local function build_targets()
    local cells = {}
    for _, p in ipairs(players) do
        for _, u in ipairs(p:Units()) do
            local key = (u.X // 8) * 4096 + (u.Y // 8)
            local c = cells[key]
            if not c or (u.IsBuilding and not c.b) then
                cells[key] = { x = u.X, y = u.Y, b = u.IsBuilding, id = u.Id }
            end
        end
    end
    local reps = {}
    for _, c in pairs(cells) do reps[#reps + 1] = c end
    if castle_x then reps[#reps + 1] = { x = castle_x, y = castle_y, b = true, id = castle_id } end -- the Castle is always a target
    return reps
end

local FIGHTERS = { Archer = true, Infantry = true, Cavalry = true, Siege = true, CavalryArcher = true } -- MODDING.md class list

-- Other players' army attacks the nearest Horde unit within 30 tiles (at most 60 orders).
-- Only idle units get an order (a unit that moved since the last check is busy) and nobody is
-- ordered twice within 15 s unless its target is dead: repeating orders froze marching units.
local ally_orders = {}   -- [unit id] = { x, y, at, target }
local FIGHTER_CLASS = { [0] = true, [6] = true, [12] = true, [13] = true, [36] = true } -- same classes by number

local function ally_assist_fast(cur)
    if next(cur) == nil then return end
    local horde = Game.Snapshot(horde_player(), { Types = HORDE_TYPES, All = true })
    local me = Game.LocalPlayer
    local now = Game.Time or 0
    local sent = 0
    local by_target = {}
    for _, p in ipairs(players) do
        if not (me and p.Id == me.Id) then
            local r = Game.UnitsFlat(p, { Buildings = false })
            for i = 1, r.N do
                if sent >= 60 then break end
                if FIGHTER_CLASS[r.Class[i]] then
                    local uid, ux, uy = r.Id[i], r.X[i], r.Y[i]
                    local o = ally_orders[uid]
                    local moving = o and ((ux - o.x) ^ 2 + (uy - o.y) ^ 2 > 0.25)
                    local target_alive = o and o.target and cur[o.target]
                    local due = not o or (not moving and (not target_alive or now - o.at >= 15))
                    if o then o.x, o.y = ux, uy end
                    if due then
                        local tid = horde:Nearest(ux, uy, 30)
                        if tid then
                            local list = by_target[tid]
                            if not list then list = {}; by_target[tid] = list end
                            list[#list + 1] = uid
                            ally_orders[uid] = { x = ux, y = uy, at = now, target = tid }
                            sent = sent + 1
                        end
                    end
                end
            end
        end
    end
    for tid, ids in pairs(by_target) do Game.AttackMany(ids, tid) end
end

local function ally_assist(cur)
    if FAST then return ally_assist_fast(cur) end
    local list = {}
    for _, h in pairs(cur) do list[#list + 1] = h end
    if #list == 0 then return end
    local me = Game.LocalPlayer
    local now = Game.Time or 0
    local sent = 0
    for _, p in ipairs(players) do
        if not (me and p.Id == me.Id) then
            for _, u in ipairs(p:Units()) do
                if sent >= 60 then return end
                if not u.IsBuilding and FIGHTERS[u.ClassName or ""] then
                    local o = ally_orders[u.Id]
                    local moving = o and ((u.X - o.x) ^ 2 + (u.Y - o.y) ^ 2 > 0.25)
                    local target_alive = o and o.target and cur[o.target]
                    local due = not o or (not moving and (not target_alive or now - o.at >= 15))
                    if o then o.x, o.y = u.X, u.Y end
                    if due then
                        local best, bd = nil, 900
                        for i = 1, #list do
                            local dx, dy = list[i].X - u.X, list[i].Y - u.Y
                            local d = dx * dx + dy * dy
                            if d < bd then best, bd = list[i], d end
                        end
                        if best then
                            pcall(u.Attack, u, best.Id)
                            ally_orders[u.Id] = { x = u.X, y = u.Y, at = now, target = best.Id }
                            sent = sent + 1
                        end
                    end
                end
            end
        end
    end
end

-- The Horde marches on the Castle, but it does not walk past the players: a Horde unit with a
-- player's unit or building within AGGRO_RANGE tiles fights that first (the nearest one), then goes
-- on to the Castle. Orders: a fresh unit, a new target, a walking unit every 20 s, a standing one
-- every 10 s (repeating orders more often froze marching units).
local AGGRO_RANGE = 7
local NOT_TARGETS = { [837] = true, [274] = true } -- the spawn point revealers and flares

local function horde_ai_fast(cur, now)
    local castle_ref = (castle_seen and castle_id) and { x = castle_x, y = castle_y, id = castle_id } or nil
    local targets = Game.Snapshot(players, { ExceptTypes = { 837, 274 } })
    if targets:Count() == 0 and not castle_ref then return end
    local attack = {}   -- [target id] = { horde unit ids }
    local sent = 0
    for id, u in pairs(cur) do
        if sent >= 400 then break end -- orders share packets of 60 now; this only bounds one tick
        local tid, tx, ty = targets:Nearest(u.X, u.Y, AGGRO_RANGE)
        local best
        if tid then
            best = { x = tx, y = ty, id = tid }
        elseif castle_ref then
            best = castle_ref
        else
            tid, tx, ty = targets:Nearest(u.X, u.Y)   -- the nearest player thing while the Castle is unknown
            if tid then best = { x = tx, y = ty, id = tid } end
        end
        local o = orders[id]
        local go = false
        if not o then
            go = true
        else
            local mx, my = u.X - o.x, u.Y - o.y
            if best and best.id ~= o.target then
                go = true
            elseif mx * mx + my * my > 0.36 then
                go = (now - o.at >= 20)
            else
                go = (now - o.at >= 10)
            end
            o.x, o.y = u.X, u.Y
        end
        if go and best then
            local list = attack[best.id]
            if not list then list = {}; attack[best.id] = list end
            list[#list + 1] = id
            orders[id] = { x = u.X, y = u.Y, at = now, target = best.id }
            sent = sent + 1
        end
    end
    for tid, ids in pairs(attack) do Game.AttackMany(ids, tid) end
    for id in pairs(orders) do
        if not cur[id] then orders[id] = nil end
    end
end

local function horde_ai(cur, now)
    if FAST then return horde_ai_fast(cur, now) end
    local castle_ref = (castle_seen and castle_id) and { x = castle_x, y = castle_y, id = castle_id } or nil
    local reps = castle_ref and {} or build_targets()
    if #reps == 0 and not castle_ref then return end
    -- the players' things, in 8x8 tile buckets for the near-by search
    local buckets = {}
    for _, p in ipairs(players) do
        for _, pu in ipairs(p:Units()) do
            if not NOT_TARGETS[pu.Type] then
                local key = (pu.X // 8) * 4096 + (pu.Y // 8)
                local bk = buckets[key]
                if not bk then bk = {}; buckets[key] = bk end
                bk[#bk + 1] = pu
            end
        end
    end
    local r2 = AGGRO_RANGE * AGGRO_RANGE
    local sent = 0
    for id, u in pairs(cur) do
        if sent >= 80 then break end -- at most 80 orders per tick (the command queue is limited)
        local best, bd = nil, r2
        local cx, cy = u.X // 8, u.Y // 8
        for gx = cx - 1, cx + 1 do
            for gy = cy - 1, cy + 1 do
                local bk = buckets[gx * 4096 + gy]
                if bk then
                    for i = 1, #bk do
                        local t = bk[i]
                        local dx, dy = t.X - u.X, t.Y - u.Y
                        local d = dx * dx + dy * dy
                        if d < bd then best, bd = { x = t.X, y = t.Y, id = t.Id }, d end
                    end
                end
            end
        end
        if not best then
            best, bd = castle_ref, 1e18
            for i = 1, (castle_ref and 0 or #reps) do   -- the nearest player cell while the Castle is unknown
                local dx, dy = reps[i].x - u.X, reps[i].y - u.Y
                local d = dx * dx + dy * dy
                if d < bd then best, bd = reps[i], d end
            end
        end
        local o = orders[id]
        local go = false
        if not o then
            go = true                                   -- fresh Horde unit
        else
            local mx, my = u.X - o.x, u.Y - o.y
            if best and best.id ~= o.target then
                go = true                               -- something closer to fight (or back to the Castle)
            elseif mx * mx + my * my > 0.36 then
                go = (now - o.at >= 20)                 -- walking: retarget now and then
            else
                go = (now - o.at >= 10)                 -- standing (idle or stuck): attack again
            end
            o.x, o.y = u.X, u.Y
        end
        if go and best then
            if not (best.id and u.Attack and pcall(u.Attack, u, best.id)) then
                pcall(u.MoveTo, u, best.x, best.y)
            end
            orders[id] = { x = u.X, y = u.Y, at = now, target = best.id }
            sent = sent + 1
        end
    end
    for id in pairs(orders) do
        if not cur[id] then orders[id] = nil end
    end
end

-- ---------------------------------------------------------------------------------------------
-- End of the game
-- ---------------------------------------------------------------------------------------------

local function res_int(p, key) return math.floor((p:GetResource(key) or 0) + 0.5) end
local function host_stat(key, value)   -- a global statistic, kept on the host for saved games
    if players[1] then pcall(players[1].SetResource, players[1], key, value) end
end

-- Rescue (Last Stand 2.8, setting "Rescue", default On): when the defence is breaking in any round,
-- the King sends a relief force. Checked every 5 game seconds of a round, from game state only
-- (the Castle's hit points, units on the map, the players' population: the same on every machine
-- at the same game time), and the units come through safe_create like early_aid, so every
-- machine agrees and only one sends each command. It triggers when
--   * the Castle is below half of the most hit points it had, or
--   * at least 10 Horde units are within LS.RESCUE_NEAR tiles of the Castle and they outnumber the
--     players' soldiers there 3 to 1 (plus 4), or
--   * a player lost most of their people (population at most 40% of their best, which was 15+).
-- At most LS.RESCUE_MAX rescues a game and at most one every LS.RESCUE_EVERY rounds. Each player gets
-- 2 infantry and 2 archers of their own Age at the Castle; a player who lost most of their people
-- also gets 3 villagers and +150 Food, +150 Wood at their Town Center.
LS.RESCUE_MAX = 3
LS.RESCUE_EVERY = 3
LS.RESCUE_NEAR = 18
LS.RESCUE_FORCE = { { UNIT_MAA, UNIT_ARCHER }, { UNIT_LONGSWORD, UNIT_CROSSBOW }, { UNIT_TWOHANDED, UNIT_ARBALEST } }
function LS.rescue(why, collapsed)
    ST.rescues = ST.rescues + 1
    ST.rescue_at = current_round
    host_stat(RK.rescues, ST.rescues)
    host_stat(RK.rescue_at, current_round)
    local cx, cy = castle_x or castle_target_x, castle_y or castle_target_y
    local total, k = 4 * #players, 0
    for _, p in ipairs(players) do
        local f = LS.RESCUE_FORCE[tier(p)]
        for j = 1, 4 do
            local a = 2 * math.pi * k / total   -- a ring round the Castle (4x4 tiles)
            k = k + 1
            safe_create(p, f[(j - 1) // 2 + 1], cx + math.cos(a) * 4.5, cy + math.sin(a) * 4.5)
        end
    end
    local helped = {}
    for _, p in ipairs(collapsed) do
        local tc = find_player_tcs(p)[1]
        local x, y = tc and tc.X or cx, tc and tc.Y or cy
        for j = 1, 3 do safe_create(p, VILLAGER_ID, x - 3 + j * 1.2, y + 3) end
        p:AddFood(150)
        p:AddWood(150)
        helped[#helped + 1] = player_label(p)
        ST.pop_peak[p.Id] = nil          -- counted again from now on
    end
    commander("The King has heard the alarm (" .. why .. "): 2 swordsmen and 2 archers for every player are at the Castle" ..
        (#helped > 0 and ("; " .. table.concat(helped, ", ") .. " also get 3 settlers, +150 Food and +150 Wood") or "") ..
        ". (Rescue " .. ST.rescues .. " of " .. LS.RESCUE_MAX .. ")", 6)
    sfx("early")
end
function LS.check_rescue(cur, now, cfg)
    if not cfg.rescue or state ~= "fight" or now - ST.rescue_check_at < 5 then return end
    ST.rescue_check_at = now
    -- population: best seen per player (resource 11, synced), and who lost most of it
    local collapsed = {}
    for _, p in ipairs(players) do
        local pop = p.Population or 0
        local peak = ST.pop_peak[p.Id] or 0
        if pop > peak then ST.pop_peak[p.Id] = pop; peak = pop end
        if peak >= 15 and pop <= peak * 0.4 then collapsed[#collapsed + 1] = p end
    end
    local cx, cy = castle_x, castle_y
    if not cx or not castle_seen then return end
    -- the Castle's hit points (FAST lists have Hp; the old loaders' Unit tables do not)
    local hp
    if FAST then
        local r = Game.UnitsFlat(players[1], { Types = { CASTLE_ID } })
        for i = 1, r.N do if r.Id[i] == castle_id then hp = r.Hp[i] end end
    end
    if hp and hp > ST.castle_hp_max then ST.castle_hp_max = hp end
    if ST.rescues >= LS.RESCUE_MAX or current_round - ST.rescue_at < LS.RESCUE_EVERY then return end
    if hp and ST.castle_hp_max > 0 and hp < ST.castle_hp_max * 0.5 then
        return LS.rescue("the Castle is burning", collapsed)
    end
    local r2 = LS.RESCUE_NEAR * LS.RESCUE_NEAR
    local horde_near = 0
    for _, u in pairs(cur) do
        if u.X and (u.X - cx) ^ 2 + (u.Y - cy) ^ 2 <= r2 then horde_near = horde_near + 1 end
    end
    if horde_near >= 10 then
        local army = 0
        if FAST then
            local r = Game.UnitsFlat(players, { Buildings = false })
            for i = 1, r.N do
                if FIGHTER_CLASS[r.Class[i]] and (r.X[i] - cx) ^ 2 + (r.Y[i] - cy) ^ 2 <= r2 then army = army + 1 end
            end
        else
            for _, p in ipairs(players) do
                for _, u in ipairs(p:Units()) do
                    if FIGHTERS[u.ClassName] and (u.X - cx) ^ 2 + (u.Y - cy) ^ 2 <= r2 then army = army + 1 end
                end
            end
        end
        if horde_near >= 3 * army + 4 then
            return LS.rescue("the Horde swarms the Castle", collapsed)
        end
    end
    if #collapsed > 0 then
        local names = {}
        for _, p in ipairs(collapsed) do names[#names + 1] = player_label(p) end
        return LS.rescue(table.concat(names, ", ") .. (#names == 1 and " has" or " have") .. " lost most of their people", collapsed)
    end
end

-- Statistics for the end-of-game screen (Game.SetModeStats, Wololoader 0.7.5+; skipped when the
-- loader does not have it). Per-player numbers are synced resources, so every machine shows the
-- same table. Called once a second and at the end.
local function publish_stats()
    if not Game.SetModeStats then return end
    local values = {}
    for _, p in ipairs(players) do
        local spent, left = res_int(p, RK.spent), res_int(p, RES_POINTS)
        values[p.Id] = { res_int(p, RK.kills), left + spent, spent, res_int(p, RK.items), left }
    end
    local summary = "Rounds survived: " .. rounds_survived .. "  -  Lost to the clock: " .. ST.stat_missed ..
        "  -  Longest round: " .. clock(ST.stat_longest) .. "  -  Champions killed: " .. ST.stat_bosses ..
        "  -  Reached round " .. current_round ..
        (ST.rescues > 0 and ("  -  Rescues: " .. ST.rescues) or "")
    local ok, err = pcall(Game.SetModeStats, {
        title = "Last Stand",
        columns = { "Kills", "Points earned", "Points spent", "Items bought", "Points left" },
        values = values,
        summary = summary,
    })
    if not ok and not ST.publish_stats_failed then
        ST.publish_stats_failed = true
        print("LastStand: SetModeStats failed: " .. tostring(err))
    end
end

local function rounds_text(n) return n .. (n == 1 and " round" or " rounds") end
local function result_line()
    return "You survived " .. rounds_text(rounds_survived) ..
        (ST.stat_missed > 0 and (" (" .. rounds_text(ST.stat_missed) .. " lost to the clock)") or "") ..
        (ST.stat_bosses > 0 and (", " .. ST.stat_bosses .. (ST.stat_bosses == 1 and " champion" or " champions") .. " slain") or "") .. "."
end

local function trigger_defeat(reason)
    if ended then return end
    ended = true
    commander(reason, 2)
    commander("Game over! " .. result_line(), 2)
    sfx("defeat")
    publish_stats()
    for _, p in ipairs(players) do
        p:Defeat()
    end
end

local function trigger_victory(total)
    if ended then return end
    ended = true
    commander("All " .. total .. " rounds are over and the map is clear: the Castle stands - VICTORY! " .. result_line())
    sfx("victory")
    publish_stats()
    for _, p in ipairs(players) do
        p:Win(true)
    end
end

local function set_bar(round, secs)
    if round ~= shown_wave or secs ~= shown_next then
        shown_wave, shown_next = round, secs
        for _, p in ipairs(players) do
            p:SetResource(RES_WAVE, round)
            p:SetResource(RES_NEXT, secs)
        end
    end
end

-- Loaded savegame: nothing is created again; the Castle, the Horde player, the round, the
-- countdown and the perks come back from the saved game state.
local function resume_saved_game(saved)
    local enemy_id = saved - 1
    horde_owner = nil
    if enemy_id > 0 then
        horde_owner = (Game.SetModeEnemy and Game.SetModeEnemy(enemy_id)) or Game.Player(enemy_id)
    end
    for _, p in ipairs(Game.Players()) do
        if not (horde_owner and p.Id == horde_owner.Id) then players[#players + 1] = p end
    end
    table.sort(players, function(a, b) return a.Id < b.Id end)
    if #players == 0 then ended = true return end
    local host = players[1]
    -- the Castle: the host's Castle nearest to the middle of the players' Town Centers
    local cx, cy = compute_castle_spot()
    local best, bd = nil, 1e18
    for _, u in ipairs(host:UnitsOfType(CASTLE_ID)) do
        local d = (u.X - cx) ^ 2 + (u.Y - cy) ^ 2
        if d < bd then best, bd = u, d end
    end
    castle_target_x, castle_target_y = cx, cy
    if best then
        castle_id, castle_x, castle_y, castle_seen = best.Id, best.X, best.Y, true
    end
    castle_retry_done = true
    for _, p in ipairs(players) do
        local bits = math.floor((p:GetResource(RES_PERKS) or 0) + 0.5)
        for name, shift in pairs(PERK_SHIFT) do
            local lv = (bits // shift) % 4
            if lv > 0 then perks[p.Id] = perks[p.Id] or {}; perks[p.Id][name] = lv end
        end
    end
    -- spawn point flares and revealers saved while showing (not the map vision grid: a saved
    -- vision keeps its revealers)
    local saved_vision = math.floor((host:GetResource(RES_VISION) or 0) + 0.5)
    for _, u in ipairs(host:UnitsOfType(274)) do pcall(u.Delete, u) end
    if saved_vision == 0 then
        for _, u in ipairs(host:UnitsOfType(837)) do pcall(u.Delete, u) end
    end
    tower_count = #host:UnitsOfType(WATCH_TOWER_ID)
    vision_until = math.floor((host:GetResource(RES_VISION) or 0) + 0.5)
    if vision_until ~= 0 then
        for _, p in ipairs(players) do                 -- whoever owns the saved revealer grid
            if #p:UnitsOfType(837) > 20 then vision_owner = p break end
        end
    end
    register_shop()
    register_trades()
    local now = math.max(0, Game.Time or 0)
    start_time = now
    current_round = math.floor((host:GetResource(RES_WAVE) or 0) + 0.5)
    local secs = math.floor((host:GetResource(RES_NEXT) or 0) + 0.5)
    -- statistics and the round timer (host resources, see RK)
    ST.stat_missed = res_int(host, RK.missed)
    ST.stat_longest = res_int(host, RK.longest)
    ST.stat_bosses = res_int(host, RK.bosses)
    ST.rescues = res_int(host, RK.rescues)
    if ST.rescues > 0 then ST.rescue_at = res_int(host, RK.rescue_at) end
    if current_round > 0 and secs == 0 then
        state = "fight"                         -- a round was running: it ends when its Horde is gone
        spawn_done_at = now
        rounds_survived = math.max(0, current_round - 1 - ST.stat_missed)
        -- the round's limit is rebuilt from the round number (deterministic); the time it had
        -- already lasted was saved every 5 s. Every Horde unit on the map counts as this round's
        -- (the round each unit came with is not in the saved game).
        local elapsed = res_int(host, RK.elapsed)
        ST.elapsed_written = elapsed
        ST.round_started_at = now - elapsed
        local limit = round_limit(current_round, get_config())
        ST.round_deadline = limit and (ST.round_started_at + limit) or nil
        ST.round_warned = ST.round_deadline ~= nil and ST.round_deadline - now <= 30
    else
        state = "break"
        next_round_at = now + (secs > 0 and secs or get_config().break_seconds)
        rounds_survived = math.max(0, current_round - ST.stat_missed)
    end
    shown_wave, shown_next = current_round, secs
    commander("Last Stand continues: round " .. current_round .. (state == "break" and (", next in " .. secs .. "s.") or " is on!"))
end

-- Enemies left (top right, this machine only): the Horde on the map plus the part of the round
-- that has not come out yet.
local counter_frame, counter_label, counter_text = nil, nil, nil
-- Parchment HUD (Wololoader 0.7.5+, UI Font support): a scroll under the resource bar with the
-- round in the Cinzel title font, then enemies and time with the mod's own icons. Older loaders
-- get the plain one-line box below.
local hud = nil          -- { title, left, right, left_icon, right_icon } or false when not available
local hud_last = {}
local function make_hud()
    local ok, f = pcall(UI.CreateFrame, UI, { Anchor = "TopRight", Position = { 6, 34 }, Size = { 280, 66 },
        Image = "icons/ui/hud_banner.png", Color = false, BorderColor = false })
    if not ok then return false end
    local function label(props)
        props.Parent = f
        local ok2, l = pcall(UI.CreateLabel, UI, props)
        return ok2 and l or nil
    end
    local title = label({ Text = "", Position = { 0, 11 }, Size = { 280, 20 }, Align = "Center", TextColor = "#4a2a10", Color = false })
    if not title or not pcall(function() title.Font = "Title"; title.TextSize = 15 end) then
        pcall(f.Destroy, f)
        return false
    end
    local function icon(img, x)
        local ok3, e = pcall(UI.CreateFrame, UI, { Parent = f, Position = { x, 32 }, Size = { 22, 22 }, Image = img,
            Color = false, BorderColor = false })
        return ok3 and e or nil
    end
    local left_icon = icon("icons/wave.png", 52)
    local left = label({ Text = "", Position = { 76, 33 }, Size = { 80, 20 }, TextColor = "#2b1a0c", Color = false })
    local right_icon = icon("icons/next.png", 160)
    local right = label({ Text = "", Position = { 184, 33 }, Size = { 70, 20 }, TextColor = "#2b1a0c", Color = false })
    for _, l in ipairs({ left, right }) do
        if l then pcall(function() l.Font = "BodyBold"; l.TextSize = 16 end) end
    end
    return { frame = f, title = title, left = left, right = right, left_icon = left_icon, right_icon = right_icon }
end
local function hud_set(key, el, prop, value)
    if not el or hud_last[key] == value then return end
    hud_last[key] = value
    pcall(function() el[prop] = value end)
end
-- The Horde list under the HUD (Last Stand 2.8, needs Game.UnitIcon, Wololoader 0.7.5+): one row per
-- Horde unit type on the map or still to come this round, the game's own unit icon and "x12",
-- most numerous first, at most LS.LIST_ROWS rows and a "+N more" line. Local to each machine.
-- The background is a label (labels let clicks through to the map); only the icons catch clicks.
-- The column hugs the right edge of the screen under the banner's right end (player feedback): each
-- row is the count, right-aligned, then the icon flush right.
-- 2.8.1 (player feedback): smaller, no dark box behind it, and a "hide list / show list" switch
-- under the banner (this machine only). Rows: 18 px icon, count in small gold text.
LS.LIST_ROWS = 5
LS.ROW_H = 20
LS.LIST_W = 90
LS.LIST_Y = 100
function LS.make_list()
    if not Game.UnitIcon then return false end
    local x = 8                                   -- the banner's right edge (make_hud: TopRight, x 6)
    local ok, tg = pcall(UI.CreateButton, UI, { Anchor = "TopRight", Position = { x, LS.LIST_Y }, Size = { 62, 15 },
        Text = "hide list", TextColor = "#f2dc9b", Color = "#2b1a0c", Transparency = 0.45, BorderColor = false })
    if not ok then return false end
    pcall(function() tg.Font = "Italic"; tg.TextSize = 12 end)
    local rows = {}
    for i = 1, LS.LIST_ROWS + 1 do
        local y = LS.LIST_Y + 18 + (i - 1) * LS.ROW_H
        local ok1, ic = pcall(UI.CreateFrame, UI, { Anchor = "TopRight", Position = { x, y },
            Size = { 18, 18 }, Color = false, BorderColor = false, Visible = false })
        local ok2, lb = pcall(UI.CreateLabel, UI, { Anchor = "TopRight", Position = { x + 22, y + 1 },
            Size = { LS.LIST_W - 26, 18 }, Text = "", TextColor = "#f7e3a8", Color = false, Align = "Right", Visible = false })
        if ok2 then pcall(function() lb.Font = "BodyBold"; lb.TextSize = 14 end) end
        rows[i] = { icon = ok1 and ic or nil, label = ok2 and lb or nil }
    end
    local L = { toggle = tg, rows = rows, shown = {}, hidden = false }
    pcall(tg.OnClick, tg, function()
        L.hidden = not L.hidden
        pcall(function() tg.Text = L.hidden and "show list" or "hide list" end)
        L.shown = {}                              -- redraw every row on the next update
        LS.update_list(LS.last_cur)
    end)
    return L
end
function LS.ui_set(cache, key, el, prop, value)
    if not el or cache[key] == value then return end
    cache[key] = value
    pcall(function() el[prop] = value end)
end
function LS.update_list(cur)
    if LS.list == nil then LS.list = LS.make_list() end
    local L = LS.list
    if not L then return end
    LS.last_cur = cur
    local count = {}
    for _, u in pairs(cur or {}) do
        if u.Type then count[u.Type] = (count[u.Type] or 0) + 1 end
    end
    for _, c in ipairs(spawn_queue) do count[c.id] = (count[c.id] or 0) + c.n end
    local types = {}
    for t, n in pairs(count) do if n > 0 then types[#types + 1] = t end end
    table.sort(types, function(a, b)
        if count[a] ~= count[b] then return count[a] > count[b] end
        return a < b
    end)
    local shown = math.min(#types, LS.LIST_ROWS)
    local more = 0
    for i = LS.LIST_ROWS + 1, #types do more = more + count[types[i]] end
    LS.ui_set(L.shown, "tgv", L.toggle, "Visible", #types > 0)
    for i = 1, LS.LIST_ROWS + 1 do
        local r = L.rows[i]
        local t = (not L.hidden and i <= shown) and types[i] or nil
        local img = t and Game.UnitIcon(t) or nil
        if img then LS.ui_set(L.shown, "img" .. i, r.icon, "Image", img) end
        LS.ui_set(L.shown, "iv" .. i, r.icon, "Visible", img ~= nil)
        local text = ""
        if not L.hidden then
            text = t and ("x" .. count[t]) or (i == shown + 1 and more > 0 and ("+" .. more .. " more")) or ""
        end
        LS.ui_set(L.shown, "tx" .. i, r.label, "Text", text)
        local lx = img and 22 or 0                 -- no icon ("+N more"): the text goes flush right too
        if r.label and L.shown["lx" .. i] ~= lx then
            L.shown["lx" .. i] = lx
            pcall(function() r.label.Position = { 8 + lx, LS.LIST_Y + 18 + (i - 1) * LS.ROW_H + 1 } end)
        end
        LS.ui_set(L.shown, "lv" .. i, r.label, "Visible", text ~= "")
    end
end

local function update_counter(alive, cur)
    local queued = 0
    for _, c in ipairs(spawn_queue) do queued = queued + c.n end
    -- every Horde unit on the map counts, also the ones left over from a round lost to the clock
    local enemies = alive + queued
    local now = math.max(0, Game.Time or 0)
    if hud == nil then hud = make_hud() end
    if hud then
        local title, left, right, warn
        if state == "fight" then
            title = "ROUND " .. current_round
            left = enemies .. (enemies == 1 and " enemy" or " enemies")
            if ST.round_deadline then
                local t = ST.round_deadline - now
                right, warn = clock(t), t <= 30
            else
                right = "--:--"
            end
        else
            title = "NEXT: ROUND " .. (current_round + 1)
            left = enemies > 0 and (enemies .. " left") or "all clear"
            right = clock(math.max(0, math.ceil(next_round_at - now)))
        end
        hud_set("title", hud.title, "Text", title)
        hud_set("left", hud.left, "Text", left)
        hud_set("right", hud.right, "Text", right)
        hud_set("warn", hud.right, "TextColor", warn and "#9c1c12" or "#2b1a0c")
        LS.update_list(cur)
        return
    end
    if not counter_label then
        -- solid background: a translucent one kept the old text visible under a changed one
        local ok, f = pcall(UI.CreateFrame, UI, { Anchor = "TopRight", Position = { 8, 40 }, Size = { 300, 30 },
            Color = "#2b2116", Transparency = 0, BorderColor = "#c8a046" })
        if not ok then return end
        counter_frame = f
        local ok2, l = pcall(UI.CreateLabel, UI, { Parent = f, Text = "", Position = { 0, 5 }, Size = { 300, 22 },
            Align = "Center", Bold = true, TextColor = "#f2dc9b", Color = false })
        if not ok2 then return end
        counter_label = l
    end
    local text
    if state == "fight" then
        text = "Round " .. current_round .. " - Enemies left: " .. enemies
        if ST.round_deadline then text = text .. " - " .. clock(ST.round_deadline - now) end
    else
        text = "Round " .. (current_round + 1) .. " in " .. math.max(0, math.ceil(next_round_at - now)) .. "s"
        if enemies > 0 then text = text .. " - Enemies left: " .. enemies end
    end
    if text ~= counter_text then counter_text = text; pcall(counter_label.SetText, counter_label, text) end
end

Game.OnStart(function()
    active = (Game.Mode() == "last_stand")
    ended = false
    players = {}
    castle_id = nil
    castle_seen = false
    castle_target_x, castle_target_y = nil, nil
    castle_x, castle_y = nil, nil
    castle_retry_done = false
    pre_castles = {}
    current_round = 0
    rounds_survived = 0
    state = "break"
    spawn_queue = {}
    spawn_done_at = 0
    tower_count = 0
    horde_prev = {}
    orders = {}
    last_ai_at = -100
    shown_wave, shown_next = -1, -1
    perks = {}
    trades_done = {}
    vision_until, vision_owner = 0, nil
    reset_round_state()
    LS.fort_list, LS.fort_at, LS.fort_shown = nil, nil, nil

    if not active then
        unregister_shop()
        unregister_trades()
        return
    end

    if not Game.LocalPlayer then
        ended = true
        return
    end

    -- a loaded savegame: continue where it was (see RES_STATE)
    local saved = 0
    for _, p in ipairs(Game.Players()) do
        saved = math.max(saved, math.floor((p:GetResource(RES_STATE) or 0) + 0.5))
    end
    if saved > 0 then
        resume_saved_game(saved)
        return
    end

    horde_owner = Game.ModeEnemy and Game.ModeEnemy() or nil
    for _, p in ipairs(Game.Players()) do
        if not (horde_owner and p.Id == horde_owner.Id) then players[#players + 1] = p end
    end
    if horde_owner then
        -- the Horde starts with nothing: Wololoader already removed its map start (Town Center,
        -- villagers, scout) before the first frame (mod.json "enemy_start": false); this only
        -- catches what is left, without a death either
        for _, u in ipairs(horde_owner:Units()) do remove_unit(u) end
    end
    table.sort(players, function(a, b) return a.Id < b.Id end)
    if #players == 0 then
        ended = true
        return
    end

    -- the shared Castle belongs to the lowest-id player, at the midpoint of all Town Centers
    local host = players[1]
    for _, u in ipairs(host:UnitsOfType(CASTLE_ID)) do
        pre_castles[u.Id] = true
    end
    castle_target_x, castle_target_y = compute_castle_spot()
    castle_x, castle_y = castle_target_x, castle_target_y
    safe_create(host, CASTLE_ID, castle_target_x, castle_target_y)
    relocate_players(castle_target_x, castle_target_y)
    equip_players(castle_target_x, castle_target_y, get_config().start_bonus, get_config().start_age)

    register_shop()
    register_trades()
    local mark = 1 + (horde_owner and horde_owner.Id or 0)
    for _, p in ipairs(Game.Players()) do p:SetResource(RES_STATE, mark) end

    local cfg = get_config()
    start_time = math.max(0, Game.Time or 0)
    next_round_at = start_time + cfg.grace_seconds
    set_bar(0, cfg.grace_seconds)

    commander("Last Stand (" .. cfg.difficulty .. "): defend the Castle together" ..
        (cfg.rounds > 0 and (" for " .. cfg.rounds .. " rounds") or " for as long as you can") ..
        ". Round 1 in " .. cfg.grace_seconds .. "s. Spend Points at the Castle (page 2).")
end)

-- No Game.OnUnitDied here: registering it makes the loader scan every unit of every player
-- each game-second (tens of ms in big games, even when Last Stand is not the mode), and the
-- Castle check below already notices a lost Castle within a second.

-- Horde units that vanished since the last second (`dead`: their last { X, Y, Type }). Every
-- player gets the same Points per kill (+2 every 5 rounds, more for siege, elephants, monks and
-- champions). For the statistics a kill goes to the player who owns the unit or building nearest
-- to where the Horde unit was last seen (no killer is known; the same answer on every machine).
local function on_kills(dead)
    local base = POINTS_PER_KILL + 2 * (current_round // 5)
    if current_round <= EARLY_BOUNTY_ROUNDS and get_config().early_help then base = base * 3 // 2 end  -- early help
    local pts, by_player, boss = 0, {}, false
    local snap, list = nil, nil
    if FAST then
        snap = Game.Snapshot(players, { ExceptTypes = { 837, 274 } })
    else
        list = {}
        for _, p in ipairs(players) do
            for _, u in ipairs(p:Units()) do
                if not NOT_TARGETS[u.Type] then list[#list + 1] = { u.X, u.Y, p.Id } end
            end
        end
    end
    for _, u in ipairs(dead) do
        pts = pts + base + (KILL_BONUS[u.Type] or 0)
        local owner = nil
        if snap then
            local id, _, _, _, _, o = snap:Nearest(u.X, u.Y)
            if id then owner = type(o) == "table" and o.Id or o end
        else
            local bd = 1e18
            for i = 1, #list do
                local d = (list[i][1] - u.X) ^ 2 + (list[i][2] - u.Y) ^ 2
                if d < bd then bd, owner = d, list[i][3] end
            end
        end
        if owner then by_player[owner] = (by_player[owner] or 0) + 1 end
        local c = CHAMPION_BY_TYPE[u.Type]
        if c then
            boss = true
            ST.stat_bosses = ST.stat_bosses + 1
            commander(c[2] .. " has fallen! (+" .. CHAMPION_POINTS .. " Points for everyone)", 2)
        end
    end
    for _, p in ipairs(players) do
        p:AddResource(RES_POINTS, pts)
        local k = by_player[p.Id]
        if k then p:AddResource(RK.kills, k) end
    end
    if boss then
        host_stat(RK.bosses, ST.stat_bosses)
        Sound.Play("Objective")
    end
end

-- Console commands (Wololoader 0.7.5+, Dev console: cmds(), cmd("next")). Single player, or the
-- multiplayer host with cheats on; the command reaches every machine in the same turn, so the
-- Lua state below changes the same way everywhere.
if Game.OnConsoleCommand then
    -- { mode = ... }: listed by cmds() and runnable only in a Last Stand game (Wololoader 0.7.5)
    local LS_ONLY = { mode = "last_stand" }
    Game.OnConsoleCommand("next", "Last Stand: start the next round now (a running round counts as lost)", function()
        if not active or ended then return end
        local now = math.max(0, Game.Time or 0)
        if state == "fight" then
            ST.round_deadline = now      -- the round flow ends it as lost by the clock
            ST.skip_break = true         -- ... and goes straight on to the next round
        else
            next_round_at = now
        end
        commander("Console: skipping to round " .. (current_round + 1) .. ".", 6)
    end, LS_ONLY)
    Game.OnConsoleCommand("round", "Last Stand: cmd(\"round\", n) jumps to round n (the next round started is n)", function(n)
        if not active or ended or not n or n < 1 then return end
        local now = math.max(0, Game.Time or 0)
        current_round = math.max(0, n - 1)
        if state == "fight" then ST.round_deadline = now; ST.skip_break = true else next_round_at = now end
        commander("Console: round " .. n .. " comes next.", 6)
    end, LS_ONLY)
    Game.OnConsoleCommand("points", "Last Stand: cmd(\"points\", n) gives every player n Points", function(n)
        if not active or ended or not n then return end
        for _, p in ipairs(players) do p:AddResource(RES_POINTS, n) end
        commander("Console: +" .. n .. " Points for everyone.", 6)
    end, LS_ONLY)
end

Game.OnSecond(function()
    if not active or ended then return end

    local cfg = get_config()
    local now = math.max(0, Game.Time or 0)
    local host = players[1]

    -- 1. Track or verify the Castle objective
    if host then
        local castles = host:UnitsOfType(CASTLE_ID)
        if not castle_seen then
            for _, u in ipairs(castles) do
                if not pre_castles[u.Id] then
                    castle_id = u.Id
                    castle_x, castle_y = u.X, u.Y
                    castle_seen = true
                    break
                end
            end
            if not castle_seen and not castle_retry_done and (now - start_time) >= 12 then  -- multiplayer runs the first commands ~4 s late
                castle_retry_done = true
                local tc = find_player_tcs(host)[1]
                local rx = tc and (tc.X + 6) or (castle_target_x + 4)
                local ry = tc and (tc.Y + 6) or (castle_target_y - 4)
                castle_target_x, castle_target_y = math.max(4, rx), math.max(4, ry)
                safe_create(host, CASTLE_ID, castle_target_x, castle_target_y)
            end
        else
            local alive = false
            for _, u in ipairs(castles) do
                if u.Id == castle_id then
                    castle_x, castle_y = u.X, u.Y
                    alive = true
                    break
                end
            end
            if not alive then
                trigger_defeat("The Castle has fallen!")
                return
            end
        end
    end

    -- 2. Spawn the due groups, then look at the Horde: a unit that vanished is a kill
    run_spawn_queue(now)
    hide_spawn_points(now)
    local cur, alive = scan_horde()
    local dead = {}
    for id, u in pairs(horde_prev) do
        if not cur[id] then dead[#dead + 1] = u; ST.round_of[id] = nil end
    end
    if current_round == 0 then dead = {} end   -- the enemy player's map start being removed is no kill
    horde_prev = cur
    -- which round each Horde unit came with: a round is won when ITS units are gone, so the
    -- leftovers of a round lost to the clock do not hold up the next ones
    local round_alive = 0
    for id in pairs(cur) do
        local tag = ST.round_of[id]
        if not tag then
            tag = (state == "fight") and current_round or 0
            ST.round_of[id] = tag
        end
        if tag == current_round then round_alive = round_alive + 1 end
    end
    if #dead > 0 then on_kills(dead) end
    LS.check_rescue(cur, now, cfg)

    -- 3. Horde brain every 5 s; computer allies fight the Horde too (they ignore Gaia units on
    --    their own). Commands for other humans' units are not sent from this machine.
    if alive > 0 and now - last_ai_at >= 5 then
        last_ai_at = now
        horde_ai(cur, now)
        if not horde_owner then ally_assist(cur) end   -- a real enemy is fought by the AI on its own
    end

    -- 4. Round flow: break -> fight -> break ... A round is survived when its own Horde is dead.
    --    With a time limit, a round that is not won in time is lost: no round bonus, its Horde
    --    stays on the map and keeps fighting, and the next break starts anyway. The last round
    --    (cfg.rounds) has no limit and needs the whole map clear.
    if state == "fight" then
        local final = cfg.rounds > 0 and current_round >= cfg.rounds
        local all_out = #spawn_queue == 0 and now >= spawn_done_at + 5
        local won = all_out and (final and alive == 0 or (not final and round_alive == 0))
        local lost = not won and not final and ST.round_deadline ~= nil and now >= ST.round_deadline
        if not won and not lost and ST.round_deadline and not ST.round_warned and ST.round_deadline - now <= 30 then
            ST.round_warned = true
            commander("30 seconds left in round " .. current_round .. "! " .. round_alive ..
                (round_alive == 1 and " of its raiders is" or " of its raiders are") .. " still standing.", 2)
            sfx("time_warn")
        end
        if won or lost then
            local dur = math.floor(now - ST.round_started_at + 0.5)
            if dur > ST.stat_longest then ST.stat_longest = dur; host_stat(RK.longest, dur) end
            ST.round_deadline = nil
            ST.elapsed_written = 0
            host_stat(RK.elapsed, 0)
            if lost then
                ST.stat_missed = ST.stat_missed + 1
                host_stat(RK.missed, ST.stat_missed)
            end
            rounds_survived = current_round - ST.stat_missed
            if won then
                for _, p in ipairs(players) do
                    p:AddResource(RES_POINTS, POINTS_PER_ROUND)
                end
            end
            if won and final then
                trigger_victory(cfg.rounds)
                return
            end
            state = "break"
            next_round_at = now + (ST.skip_break and 0 or cfg.break_seconds)
            ST.skip_break = nil
            if won then
                local rest = alive > 0 and (" " .. alive .. " stragglers from earlier rounds are still out there.") or ""
                commander("Round " .. current_round .. " survived in " .. clock(dur) .. "! (+" .. POINTS_PER_ROUND ..
                    " Points) Next round in " .. cfg.break_seconds .. "s." .. rest)
                sfx("round_won")
            else
                commander("Time's up! Round " .. current_round .. " is lost (no round bonus): its " .. round_alive ..
                    (round_alive == 1 and " raider stays" or " raiders stay") .. " on the field and keep fighting. Next round in " .. cfg.break_seconds .. "s!", 2)
                sfx("time_up")
            end
            if current_round % 4 == 0 then -- bonus drop every 4th round
                for _, p in ipairs(players) do
                    p:AddFood(200)
                    p:AddWood(200)
                    p:AddGold(100)
                end
                commander("A supply caravan arrives! (+200 Food, +200 Wood, +100 Gold for everyone)")
                Sound.Play("Tribute")
            end
        end
    elseif now >= next_round_at then
        start_round(now)
    end

    -- shop prices follow the local player's Age (also an age set before the first age-up event)
    local me = Game.LocalPlayer
    if me and tier(me) ~= shop_tier then register_shop() end
    local fc = LS.fort_count()   -- Fortify's price and "(n now)" follow the towers on the map
    if fc ~= LS.fort_shown then LS.fort_shown = fc; register_shop() end

    -- 5. Map vision bought at the Castle ends after its last round (the value is a synced resource:
    --    the purchase ran on the buyer's machine only)
    if players[1] then vision_until = math.floor((players[1]:GetResource(RES_VISION) or 0) + 0.5) end
    if vision_until > 0 and current_round >= vision_until and state == "break" and not vision_ending then
        vision_ending = true        -- the resource change arrives a turn later: do this once
        vision_remove()
        set_vision(0)
        commander("The Scout Network is called back: the map is in the fog again.")
    end
    if vision_until <= 0 then vision_ending = false end
    update_counter(alive, cur)

    -- 6. Top bar: Round and break countdown
    local secs = (state == "break") and math.max(0, math.ceil(next_round_at - now)) or 0
    set_bar(current_round, secs)

    -- 7. How long the running round has lasted, for a saved game's round timer (every 5 s)
    if state == "fight" then
        local e = math.floor((now - ST.round_started_at) / 5) * 5
        if e ~= ST.elapsed_written then ST.elapsed_written = e; host_stat(RK.elapsed, e) end
    end

    -- 8. End-of-game statistics
    publish_stats()
end)

-- Saved games (Wololoader 0.7.5+, MODDING.md "Saved games"). The resources above (RES_STATE, the
-- round, the countdown, perks, statistics) still bring a game saved without it back roughly
-- (resume_saved_game, from Game.OnStart). Game.State carries the rest exactly: the part of the round
-- that has not come out yet (spawn queue), the round each Horde unit came with, the deterministic
-- spawn dice, the Horde's and the allies' last orders, the map vision, the spawn point markers and
-- the Market trades. Game.OnLoad puts it back after Game.OnStart has resumed from the resources.
-- Players are saved by id (Player objects cannot be saved). Game.StateVersion = format of Game.State.ls.
Game.StateVersion = 1
-- one log line with what a saved game has to bring back (written when saving and after loading)
function LS.state_line()
    local queued, tagged = 0, 0
    for _, q in ipairs(spawn_queue) do queued = queued + q.n end
    for _ in pairs(ST.round_of) do tagged = tagged + 1 end
    return string.format("round %d (%s), survived %d, %d raiders still to come, next round at %.0f, deadline %s, rng %d, champions %d, Horde tagged %d, castle %s",
        current_round, state, rounds_survived, queued, next_round_at, tostring(ST.round_deadline), rng_state, ST.stat_bosses, tagged, tostring(castle_id))
end

function LS.save_state()
    if not active or ended then return end
    local prev = {}
    for id, u in pairs(horde_prev) do prev[id] = { Id = id, X = u.X, Y = u.Y, Type = u.Type } end
    local st = {
        round = current_round, survived = rounds_survived, state = state, next_round_at = next_round_at,
        spawn_queue = spawn_queue, spawn_done_at = spawn_done_at, start_time = start_time,
        tower_count = tower_count, horde_prev = prev, orders = orders, ally_orders = ally_orders,
        last_ai_at = last_ai_at, perks = perks, trades_done = trades_done, rng = rng_state,
        vision_until = vision_until, vision_owner = vision_owner and vision_owner.Id or nil, vision_ending = vision_ending,
        reveal_until = reveal_until, shown_points = shown_points,
        castle = { id = castle_id, seen = castle_seen, x = castle_x, y = castle_y, tx = castle_target_x,
                   ty = castle_target_y, retry_done = castle_retry_done, pre = pre_castles },
        horde = horde_owner and horde_owner.Id or nil,
        st = {},
    }
    for k, v in pairs(ST) do st.st[k] = v end
    Game.State.ls = st
    print("LastStand: state saved: " .. LS.state_line())
end

function LS.load_state(st, version)
    if version ~= 1 then print("LastStand: saved state version " .. tostring(version) .. " is not known") return end
    current_round, rounds_survived, state = st.round or current_round, st.survived or rounds_survived, st.state or state
    next_round_at, spawn_queue, spawn_done_at = st.next_round_at or next_round_at, st.spawn_queue or {}, st.spawn_done_at or 0
    start_time, tower_count = st.start_time or start_time, st.tower_count or tower_count
    horde_prev, orders, ally_orders = st.horde_prev or {}, st.orders or {}, st.ally_orders or {}
    last_ai_at, perks, trades_done, rng_state = st.last_ai_at or -100, st.perks or perks, st.trades_done or {}, st.rng or rng_state
    vision_until, vision_ending = st.vision_until or vision_until, st.vision_ending or false
    vision_owner = st.vision_owner and Game.Player(st.vision_owner) or vision_owner
    reveal_until, shown_points = st.reveal_until, st.shown_points or {}
    local c = st.castle or {}
    if c.id then
        castle_id, castle_seen, castle_x, castle_y = c.id, c.seen, c.x, c.y
        castle_target_x, castle_target_y, castle_retry_done, pre_castles = c.tx, c.ty, c.retry_done, c.pre or {}
    end
    reset_round_state()
    for k, v in pairs(st.st or {}) do ST[k] = v end
    shown_wave, shown_next = -1, -1           -- the top bar is written again on the next second
    register_shop()
    register_trades()
    print("LastStand: state loaded: " .. LS.state_line())
end

if Game.OnSave then
    Game.OnSave(LS.save_state)
    Game.OnLoad(function(st, version)
        if active and not ended and st.ls then LS.load_state(st.ls, version) end
    end)
end
