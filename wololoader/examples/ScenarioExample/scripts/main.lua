-- Scenario Example: Lua objectives for one scenario of this mod.
--
-- The scenario file is <mod>\scenarios\Frontier Trial.aoe2scenario (see scenarios\HOW_TO.txt).
-- Scripts run in every game, so everything is guarded by Game.IsScenario(). Handlers are
-- registered once, here at the top level; Game.OnScenario only resets the state at the start
-- of a match of that scenario.
--
-- Multiplayer: every machine runs this script and reads the same game state, so all of them
-- reach the same decision on the same second; Win/Defeat are lockstep commands that only one
-- machine sends (see MODDING.md "Game commands").

local SCENARIO = "Frontier Trial"
local VILLAGER_GOAL = 15
local HOLD_SECONDS = 10 * 60
local TOWN_CENTER = 109

local active = false
local step = 0            -- 1 villagers, 2 Feudal Age, 3 hold out, 4 done
local had_tc = false
local hold_until = 0
local counter = nil

local function villagers(p)
    return #p:Units("Villager")
end

local function town_centers(p)
    local n = 0
    for _, u in ipairs(p:UnitsOfType(TOWN_CENTER)) do
        if u.Built then n = n + 1 end
    end
    return n
end

local function objective(text)
    UI.Message(text)
    Sound.Play("Objective")
end

Game.OnStart(function()
    active = false
    if counter then counter:Destroy(); counter = nil end
end)

Game.OnScenario(SCENARIO, function()
    active = true
    step = 1
    had_tc = false
    counter = UI:CreateCounter("")
    objective("Frontier Trial: grow your village to " .. VILLAGER_GOAL .. " villagers.")
end)

Game.OnSecond(function()
    if not active or step >= 4 then return end
    local me = Game.Player(1)
    if not me then return end

    -- Defeat: player 1 lost every Town Center it had.
    local tcs = town_centers(me)
    if tcs > 0 then had_tc = true end
    if had_tc and tcs == 0 then
        step = 4
        counter:SetText("Objectives failed")
        me:Defeat()
        return
    end

    if step == 1 then
        local n = villagers(me)
        counter:SetText("Villagers: " .. n .. " / " .. VILLAGER_GOAL)
        if n >= VILLAGER_GOAL then
            step = 2
            objective("Well done. Now advance to the Feudal Age.")
        end
    elseif step == 2 then
        counter:SetText("Advance to the Feudal Age")
        if me.Age >= 1 then
            step = 3
            hold_until = Game.Time + HOLD_SECONDS
            objective("The frontier is restless. Hold out for " .. (HOLD_SECONDS // 60) .. " minutes!")
        end
    elseif step == 3 then
        local left = math.max(0, math.floor(hold_until - Game.Time))
        counter:SetText(string.format("Hold out: %d:%02d", left // 60, left % 60))
        if left <= 0 then
            step = 4
            counter:SetText("Victory!")
            me:Win()
        end
    end
end)
