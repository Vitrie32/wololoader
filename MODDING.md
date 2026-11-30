# Wololoader Modding Guide

Wololoader is a modular runtime mod loader and patcher for **Age of Empires II HD (Edition 5.8)** (`AoK HD.exe`, 32-bit). It hooks file operations and game routines via a `version.dll` proxy, allowing you to add **brand new civilizations** beyond the hardcoded 31-civ limit, customize unit stats, create unique bonuses and tech trees, replace or add game assets, script random maps and AIs, and raise the population cap to 1000 — all **without replacing your original game data files**.

---

## Table of Contents

1. [Install](#1-install)
2. [Folder Layout of a Mod](#2-folder-layout-of-a-mod)
3. [mod.json](#3-modjson)
4. [Adding a Civilization](#4-adding-a-civilization)
5. [Units](#5-units)
   - [Supported Unit Fields Table](#supported-unit-fields-table)
   - [Unit graphics](#unit-graphics-graphics)
   - [Common Unit IDs Table](#common-unit-ids-table)
   - [Common Unit Classes Table](#common-unit-classes-table)
6. [Effects and Bonuses](#6-effects-and-bonuses)
   - [Effect Command Types](#effect-command-types)
   - [Resource IDs Table](#resource-ids-table)
   - [Attribute IDs Table](#attribute-ids-table)
   - [Common Bonus Recipes](#common-bonus-recipes)
7. [Tech Tree Changes](#7-tech-tree-changes)
   - [Common Technology IDs Table](#common-technology-ids-table)
8. [Unique Techs](#8-unique-techs)
9. [Replacing and Adding Game Files](#9-replacing-and-adding-game-files)
   - [Asset Overrides](#asset-overrides)
   - [New Maps and AI Scripts](#new-maps-and-ai-scripts)
10. [Text and Description Formatting](#10-text-and-description-formatting)
11. [Multiplayer and Vanilla Mode](#11-multiplayer-and-vanilla-mode)
12. [Scriptorium (Visual Mod Creator)](#12-scriptorium-visual-mod-creator)
13. [Troubleshooting and Diagnostics](#13-troubleshooting-and-diagnostics)
14. [Lua scripting](#14-lua-scripting)
   - [Scripting API](#scripting-api)
   - [Low-level `wl` API](#low-level-wl-api)
15. [Scenarios](#scenarios)

---

## 1. Install

Download the setup for your system from the [Releases page](https://github.com/Vitrie32/wololoader/releases/latest).

- **Windows**: run `wololoader-windows-setup.exe`. It finds the game through Steam (or pick the folder that holds `AoK HD.exe` with **Browse**) and installs `version.dll` and the `wololoader\` folder next to the game. Run it again to uninstall.
  On Windows the setup also clears the ASLR flag in the header of `AoK HD.exe` (one bit; the untouched exe is kept in `wololoader\backup\`, Uninstall sets the flag back): Wololoader patches the game at fixed addresses, and with ASLR Windows loads the game somewhere else. After Steam updates or verifies the game files, run the setup again (Wololoader tells you so when the game starts).
- **Linux / Steam Deck (Steam Proton)**: in a terminal,
  ```bash
  curl -fsSL https://wololoader.vercel.app/install.sh | sh
  ```
  (or download `wololoader-linux-setup.sh` and run `sh wololoader-linux-setup.sh`; options: a game folder, `--no-examples`, `--uninstall`). Then, in Steam, right-click **Age of Empires II HD** &rarr; **Properties** &rarr; **Launch Options**, and put:
  ```bash
  WINEDLLOVERRIDES="version=n,b" %command%
  ```
  *(This makes Wine load Wololoader's `version.dll` before its own.)*

Start the game: the main menu shows "Wololoader" with its version, and the **Mods** button lists the mods.

### Installing Mods

Every mod lives in its own folder inside:
```
<game>/wololoader/mods/<ModFolder>/
```
At every start Wololoader reads the `mod.json` of each folder, notices changed files and rebuilds its cache by itself. Turn mods on and off with the **Mods** button of the main menu (restart the game after a change).

---

## 2. Folder Layout of a Mod

A Wololoader mod is completely self-contained. The folder structure looks like this:

```
<game>/wololoader/mods/MyMod/
├── mod.json                          # Required: Mod metadata and enabled state
├── icon.png                          # Optional: shown in mod menus (any size, scaled automatically)
├── scripts/                          # Optional: Lua scripts (section 14)
│   ├── main.lua                      #   runs at start; loads the other scripts with require
│   ├── ai/economy.lua                #   a module: require("ai.economy")
│   └── visual.lua                    #   written by Scriptorium from the node graphs (do not edit)
├── scenarios/                        # Optional: Scenarios (.aoe2scenario / .scx), see "Scenarios"
├── civs/                             # Optional: Custom civilizations
│   └── my_civ.json                   # One JSON file per civilization
├── resources/                        # Optional: Mirrors the game's resources/ folder
│   ├── _common/
│   │   ├── drs/
│   │   │   └── graphics/             # Custom SLP sprite overrides
│   │   └── sound/                    # Custom sound and music overrides
│   ├── random-map-scripts/           # Custom .rms scripts (appear directly in lobby)
│   └── ai/                           # Custom .ai and .per scripts (appear in lobby)
├── select.mp3                        # Optional: Audio played on civ selection
└── game_b.slp                        # Optional: Custom in-game bottom HUD interface art
```

---

## 3. mod.json

Every mod must include a `mod.json` file at its root.

### Supported Keys

| Key | Type | Default | Description |
|---|---|---|---|
| `name` | string | Folder name | Human-readable name of the mod displayed in the in-game Mods screen and Scriptorium. |
| `version` | string | `""` | Version string (e.g. `"1.0"`, `"0.2"`). |
| `author` | string | `""` | Author name or handle. |
| `description` | string | `""` | Short description of what the mod provides. |
| `enabled` | boolean | `true` | When `false`, Wololoader skips loading this mod, and its civs and assets are excluded from the game. |
| `settings` | array | none | Options the player changes on the Mods screen (**Settings** button); see [Mod settings](#mod-settings). |
| `game_modes` | array | none | Custom lobby game modes added to the Game Mode dropdown (IDs 12..63); see [Custom Game Modes](#custom-game-modes). |

### Example `mod.json`

```json
{
  "name": "Monklanians",
  "version": "0.2",
  "author": "ali",
  "description": "Adds the Monklanians, a Briton-based civilization of tough, fast-walking monks with longer conversion range.",
  "enabled": true
}
```

### Mod settings

A mod can declare options in `mod.json`. The player changes them on the Mods screen (select the mod, **Settings**); your Lua reads them from `MOD.settings`.

```json
"settings": [
  { "id": "extra_pop", "name": "Extra population", "type": "number", "min": 0, "max": 100, "step": 5, "default": 0 },
  { "id": "fast_vills", "name": "Fast villagers", "type": "bool", "default": true },
  { "id": "mode", "name": "Difficulty", "type": "choice", "choices": ["Easy", "Normal", "Hard"], "default": "Normal" }
]
```

| Key | Description |
|---|---|
| `id` | Name in `MOD.settings` (letters, digits, `_`). |
| `name` | Text shown on the Mods screen. |
| `type` | `bool`, `number` (with `min`, `max`, `step`) or `choice` (with `choices`). |
| `default` | Value until the player changes it. |

```lua
if MOD.settings.fast_vills then
  -- ...
end
wl.log("difficulty", MOD.settings.mode, "extra pop", MOD.settings.extra_pop)
```

- The player's values are saved in `wololoader/settings/<mod folder>.json`, outside the mod folder, so a Mod Hub update keeps them.
- A change applies when the player leaves the Mods screen or presses **Reload Mods** (the mod's scripts restart). No game restart.
- Settings are part of the multiplayer mod check: all players need the same values.

---

## 4. Adding a Civilization

Civilizations are defined as JSON files placed inside the `civs/` folder of your mod (e.g. `mods/MyMod/civs/my_civ.json`).

Custom civilizations receive IDs starting at **35** (IDs 0..31 are base game civilizations, and 32, 33, 34 are reserved by the engine for RANDOM, SPECTATOR, and MIRROR). Wololoader bridges the gap automatically.

### Changing a civilization of the game (`extend`)

Instead of a new civilization, a civ file can change one of the game's own (1..31) in place:

```json
{
  "extend": 1,
  "units": { "4": { "hit_points": 40 } },
  "effects": [ { "type": 1, "a": 3, "b": 1, "d": 100 } ],
  "unique_building": { "copy_from": 104, "name": "Longbow Range", "commands": [ { "button": 1, "train": 4 } ] }
}
```

Allowed with `extend`: `units` (with `graphics`), `resources`, `effects`, `team_bonus_effects` (added to the civ's own team bonus), `enabled_techs`, `disabled_techs`, `enabled_units`, `disabled_units` and `unique_building`. The civ keeps its name, AI names, unique unit and unique techs. Several mods may extend the same civ; their changes add up in mod order.

### All Supported Keys in Civ JSON

Both the C builder (`datbuild.c`) and reference builder (`build.py`) strictly validate civ JSON files. Any unknown key will trigger a validation build error.

| Key | Type | Required | Default | Description |
|---|---|---|---|---|
| `name` | string | **Yes** | — | Display name shown in menus, lobby civ picker, and tech tree. |
| `dat_name` | string | **Yes** | — | Internal dat name. **Must be ASCII** and at most **19 characters** (e.g. `"Monklanians"`). |
| `base` | integer | **Yes** | — | Base civilization ID (1..31) to clone default units, building graphics, sounds, and tech tree from. |
| `description` | string | No | `""` | Civ bonus summary shown on the selection rollover and tech tree screen. Supports `\n` line breaks and `<b>` bold tags. UTF-8 text, no `&` character. |
| `ai_names` | list of strings | No | Base civ's AI names | Player names used by the AI in the lobby when playing this civilization (up to 40 names). |
| `sound` | string | No | Base civ selection sound | Relative path to an audio file inside the mod folder (e.g. `"select.mp3"`). Played when clicked in the lobby civ picker. |
| `interface_slp` | string | No | Base civ interface art | Relative path to an SLP file inside the mod folder (e.g. `"game_b.slp"`) overriding the in-game bottom HUD frame. |
| `history` | object | No | Base civ description fallback | Custom history entry for the in-game History screen. Keys: `title` (string), `text_file` (relative path to `.txt`), `text` (inline string), `image` (top-right illustration PNG), `side_image` (bottom-left illustration PNG). |
| `enabled_techs` | list of ints | No | `[]` | Technology IDs to enable that were previously forbidden in the base civ (removes engine `type=102` bans). |
| `disabled_techs` | list of ints | No | `[]` | Technology IDs to ban/hide in the tech tree (injects engine `type=102` bans). |
| `enabled_units` | list of ints | No | `[]` | Unit IDs to enable (injects engine `type=2, a=unit, b=1`). |
| `disabled_units` | list of ints | No | `[]` | Unit IDs to disable (injects engine `type=2, a=unit, b=0`). |
| `unique_techs` | list of 2 ints | No | Base civ unique techs | Two technology IDs: `[castle_tech_id, imperial_tech_id]` researchable at the Castle. |
| `effects` | list of objects | No | `[]` | Custom effect commands appended to the civilization's tech tree effect. |
| `team_bonus_effects` | list of objects | No | `[]` | Custom effect commands applied as team bonuses to the player and allies. |
| `units` | object | No | `{}` | Direct per-unit stat overrides: `"<unit_id>": { "<field>": value }`. |
| `resources` | object | No | `{}` | Direct starting resource overrides: `"<resource_index>": value`. |
| `tech_tree` | integer | No | Base civ tech tree ID | Base tech tree effect ID to clone before applying custom overrides. |
| `team_bonus` | integer | No | Base civ team bonus ID | Base team bonus effect ID. |

### Base Civilization IDs (1..31)

*Verified directly against the game's data file:*

| ID | Civilization | ID | Civilization | ID | Civilization | ID | Civilization |
|---|---|---|---|---|---|---|---|
| **1** | Britons (`British`) | **9** | Saracens | **17** | Huns | **25** | Ethiopians |
| **2** | Franks (`French`) | **10** | Turks | **18** | Koreans | **26** | Malians |
| **3** | Goths | **11** | Vikings | **19** | Italians | **27** | Berbers |
| **4** | Teutons | **12** | Mongols | **20** | Indians | **28** | Khmer |
| **5** | Japanese | **13** | Celts | **21** | Incas | **29** | Malay |
| **6** | Chinese | **14** | Spanish | **22** | Magyars | **30** | Burmese |
| **7** | Byzantines (`Byzantine`) | **15** | Aztecs | **23** | Slavs | **31** | Vietnamese |
| **8** | Persians | **16** | Mayans (`Mayan`) | **24** | Portuguese | | |

### Full Working Example: Monklanians (`monklanians.json`)

```json
{
  "name": "Monklanians",
  "dat_name": "Monklanians",
  "base": 1,
  "description": "<b>Monklanians<b> \nMonk civilization \n\n· Monks have +50% HP (45) and move 20% faster \n· Monks convert from +2 range and see +1 further \n· Start with +100 gold \n· Redemption and Bloodlines enabled \n· Cavalier disabled \n· Villagers have 40 HP \n\n<b>Team Bonus:<b> \nMonasteries work 20% faster",
  "ai_names": ["Abbot Wololo", "Sister Ayoyo", "Brother Rogan", "Prior Halleluja", "Father Mumbles"],
  "sound": "select.mp3",
  "interface_slp": "game_b.slp",
  "history": {
    "title": "The Monklanians",
    "text_file": "history/monklanians.txt",
    "image": "history/monklanians.png",
    "side_image": "history/monklanians_side.png"
  },
  "enabled_techs": [316, 435],
  "disabled_techs": [209],
  "disabled_units": [283],
  "effects": [
    { "type": 1, "a": 3, "b": 1, "c": -1, "d": 100.0 }
  ],
  "team_bonus_effects": [
    { "type": 5, "a": 104, "b": -1, "c": 13, "d": 1.2 },
    { "type": 5, "a": 30, "b": -1, "c": 13, "d": 1.2 }
  ],
  "unique_techs": [3, 461],
  "units": {
    "125": { "hit_points": 45, "speed": 0.84, "max_range": 11, "line_of_sight": 12, "search_radius": 12 },
    "286": { "hit_points": 45, "speed": 0.84, "max_range": 11, "line_of_sight": 12, "search_radius": 12 },
    "83":  { "hit_points": 40 },
    "293": { "hit_points": 40 }
  }
}
```

### In-Game History Screen (`history`)

Wololoader integrates modded civilizations into the game's **History** screen (**Main Menu > History**).

A toggle button (**Mod civs: Off** / **Mod civs: On**) appears at the top above the history listbox:
- **Mod civs: Off**: Displays the vanilla 52 historical topics and civilizations with original artwork, narration sounds, and texts.
- **Mod civs: On**: Populates the list with all active custom mod civilizations (IDs 35+). Selecting a mod civilization displays its custom title, formatted history text (with `<B>` bold heading support), top-right artwork, and bottom-left side illustration, while playing the civilization's selection sound (`"sound"` key).

#### Defining Civ History in JSON

In your civilization's JSON (`mods/<mod>/civs/<civ>.json`), add an optional `"history"` object:

```json
"history": {
  "title": "The Monklanians",
  "text_file": "history/monklanians.txt",
  "image": "history/monklanians.png",
  "side_image": "history/monklanians_side.png"
}
```

- **`title`** *(string, optional)*: Header title shown above the history text and in the listbox. Defaults to civilization `name`.
- **`text_file`** *(string, optional)*: Path relative to your mod directory to a UTF-8 text file containing the civilization's history article. Supports newline characters and formatting tags such as `<B>Title<B>`, which are parsed through the engine's rich text formatter.
- **`text`** *(string, optional)*: Inline history text if `text_file` is not used.
- **`image`** *(string, optional)*: Path relative to your mod directory to a PNG image (e.g. `history/monklanians.png`). Scaled and displayed in the main illustration panel above the article text (x=710, y=90, w=280, h=240).
- **`side_image`** *(string, optional)*: Path relative to your mod directory to a PNG image (e.g. `history/monklanians_side.png`). Displayed in the bottom-left illustration panel below the topic listbox (x=184, y=514, w=280, h=206). If omitted, the bottom-left slot remains empty with vanilla pictures hidden so no stale image remains.
- **Sound**: When selected, the civ's audio defined in `"sound"` (e.g. `"sound": "select.mp3"`) is played via the game's sound system. If omitted, no sound plays. Sound automatically stops when clicking Back, toggling Mod civs off, or selecting another topic.
- **Fallback**: If no `"history"` object is provided, the civilization's `"description"` text is used, ensuring every mod civilization has an entry on the History screen.

---

## 5. Units

Unit stats can be modified in two ways:
1. **Direct overrides in `units` object**: Permanently alters the unit's base stats for your civilization (e.g. `"125": { "hit_points": 45 }`).
2. **Civ Effects (`effects`)**: Applies dynamic bonuses or multipliers via effect commands (e.g. multiply attribute 0 by 1.5).

### Supported Unit Fields Table

The Genie engine uses an inheritance hierarchy across unit types:
- `Type 10`: Unit (base for all objects)
- `Type 20/25`: UnitFlag (moving units, flags)
- `Type 30`: UnitDeadFish
- `Type 40`: UnitBird
- `Type 50`: UnitType50 (combat units and weapons)
- `Type 60`: UnitProjectile (projectiles)
- `Type 70`: UnitCreatable (trained units, siege, ships, villagers)
- `Type 80`: UnitBuilding (buildings and structures)

*All 146 supported unit fields from `datbuild.c` grouped by category:*

#### General & Identity (Supported by all unit types: 10, 20, 30, 40, 50, 60, 70, 80)
- `hit_points` (int16): Unit maximum health points.
- `line_of_sight` (float32): Distance the unit reveals in fog of war.
- `id`, `id2`, `id3` (int16): Internal unit identifiers.
- `type` (uint8): Unit type category (10..80).
- `class_` (int16): Unit class ID (e.g. 4=Villager, 6=Infantry, 12=Cavalry, 18=Monk).
- `enabled` (int16): Whether the unit is available by default (1=enabled, 0=disabled).
- `civilization` (int8): Owning civilization filter ID.
- `garrison_capacity` (int8): Number of units this unit can garrison.
- `editor_radius` (list of 2 float32): Editor selection bounds `[x, y]`.
- `selection_radius` (list of 2 float32): Clickable selection radius `[x, y]`.
- `size_radius` (list of 2 float32): Physical collision radius `[x, y]`.
- `hp_bar_height1`, `hp_bar_height2` (float32): Vertical offset of health bar.
- `icon_id` (int16): Inventory / UI icon ID.
- `standing_graphic` (list of 2 int16): Idle sprite IDs `[normal, snow]`.
- `dying_graphic` (list of 2 int16): Death animation sprite IDs.
- `dead_unit_id` (int16): Unit spawned on death (corpse/rubble).
- `dying_sound` (int16): Sound played when unit dies.
- `selection_sound` (int16): Sound played when unit is clicked.
- `train_sound` (list of 2 int16): Sound played when unit creation starts.
- `unselectable` (int8): 1 if player cannot select unit.
- `hide_in_editor` (int8): 1 if hidden from scenario editor.
- `terrain_restriction` (int16): Terrain passability table index.
- `placement_mode` (int8), `placement_terrain` (list of 2 int16), `placement_bypass_terrain` (list of 2 int16).
- `interaction_mode`, `air_mode`, `fly_mode`, `hill_mode`, `death_mode`, `trigger_type`, `blast_armor_level`, `command_attribute`, `attribute`, `selection_shape`, `selection_shape_type`, `selection_mask`, `selection_effect`, `editor_selection_colour`, `minimap_mode`, `minimap_color`, `visible_in_fog`, `convert_terrain`, `hotkey`, `language_dll_name`, `language_dll_creation`, `language_dll_help`, `language_dll_hotkey_text`, `name_length`, `unknown1`, `unknown6`, `unknown7`, `unknown8`, `unknown3a`.

#### Movement & Pathfinding (Types >= 20; all except Type 10)
- `speed` (float32): Movement speed (tiles per second). E.g. Villagers: 0.8, Monks: 0.7, Knights: 1.35.
- `rotation_speed` (float32, Types >= 30): Turn rate speed.
- `walking_graphic` (list of 2 int16, Types >= 30): Walk animation sprite IDs `[normal, snow]`.
- `tracking_unit`, `tracking_unit_density`, `tracking_unit_used` (Types >= 30).

#### Vision, Animals & Tasks (Types >= 40)
- `search_radius` (float32): Range at which unit automatically spots and engages enemies.
- `work_rate` (float32): Gathering, building, and work speed multiplier (default 1.0).
- `villager_mode` (int8): Task mode flag for villagers.
- `animal_mode` (int8): Wild/domestic animal behavior mode.
- `sheep_conversion` (int16): Automatic team conversion behavior.
- `move_sound` (int16): Sound played when ordered to move.
- `attack_sound` (int16): Sound played when attacking.
- `drop_site` (list of 2 int16): Building unit IDs where gathered resources can be deposited.

#### Combat, Range & Armor (Types >= 50: Combat Units, Projectiles, Creatable Units, Buildings)
- `max_range` (float32): Maximum attack/conversion range. E.g. Monks: 9.0, Archers: 4.0.
- `min_range` (float32): Minimum attack range (e.g. Skirmishers: 1.0, Mangonels: 3.0, Trebuchets: 16.0).
- `reload_time` (float32): Attack interval in seconds (lower means faster attacks).
- `accuracy_percent` (int16): Base attack accuracy percentage (0..100).
- `accuracy_error_radius` (float32): Spread radius on missed shots.
- `frame_delay` (int16): Animation frame delay before projectile release or strike.
- `default_armor` (int16): Base armor class.
- `blast_width` (float32): Area-of-effect blast diameter in tiles.
- `blast_attack_level` (int8): Blast damage drop-off curve.
- `projectile_unit_id` (int16): Unit ID of fired projectile (e.g. arrow, stone).
- `displayed_attack` (int16): Attack value shown in the UI panel.
- `displayed_range` (float32): Range shown in the UI panel.
- `displayed_reload_time` (float32): Reload time shown in the UI panel.
- `displayed_melee_armour` (int16): Melee armor shown in the UI panel.
- `tower_mode` (int8): 1 if building behaves as a defensive tower.
- `attack_graphic` (int16): Attack animation sprite ID.
- `attack_count`, `armour_count` (uint16): Internal counts.
- `ter_restriction_for_dmg_multiplier` (int16), `graphic_displacement` (list of 3 float32).

#### Creatable Units & Buildings (Types 70 and 80)
- `train_time` (int16): Production time in seconds.
- `train_location_id` (int16): Unit ID of the building that trains this unit (e.g. 12=Barracks, 101=Stable, 104=Monastery).
- `button_id` (int8): Placement slot in the creation command panel.
- `hero_mode` (int8): 1 for hero status (regenerates health, immune to conversion).
- `special_ability` (int8): Secondary special abilities.
- `displayed_pierce_armour` (int16): Pierce armor shown in the UI panel.
- `total_projectiles` (float32): Base number of arrows/projectiles fired simultaneously.
- `max_total_projectiles` (int8): Maximum extra projectiles when garrisoned.
- `projectile_spawning_area` (list of 3 float32): Relative origin coordinates `[x, y, z]` where projectiles spawn.
- `secondary_projectile_unit` (int32): Secondary projectile ID.
- `garrison_graphic` (int32), `special_graphic` (int32).

#### Buildings Only (Type 80)
- `construction_graphic_id` (int16): Construction scaffold sprite ID.
- `construction_sound` (int16): Hammering construction sound.
- `garrison_heal_rate` (float32): Health points restored per second while garrisoned.
- `garrison_type` (int8): Allowed garrison unit type flag.
- `disappears_when_built` (int8): 1 for foundations that vanish once completed.
- `adjacent_mode` (int8): Wall/gate adjacency connection behavior.
- `foundation_terrain_id` (int16): Terrain change under foundation.
- `graphics_angle` (int16): Isometric perspective angle.
- `head_unit`, `pile_unit`, `stack_unit_id` (int16): Multi-tile construction helpers.
- `research_id` (int16): Technology automatically unlocked upon building completion.
- `transform_unit` (int16): Transformation target unit ID.
- `snow_graphic_id` (int16): Snow-covered building graphic ID.
- `old_terrain_like_id` (int16), `looting_table` (list of 6 int8).

#### Projectiles Only (Type 60)
- `projectile_arc` (float32): Parabolic flight trajectory curve.
- `stretch_mode` (int8), `compensation_mode` (int8), `drop_animation_mode` (int8), `penetration_mode` (int8).

> [!NOTE]
> **Read-Only / Structured Fields**: Fields with complex nested sub-structures (`damage_graphics`, `attacks`, `armours`, `annexes`, `resource_costs`, `resource_storages`, and `name`) cannot be overridden via simple JSON values in `units`. Overriding them will trigger a build validation error. Use [civ effects](#6-effects-and-bonuses) to modify attack, armor, or costs instead.

---

### Unit graphics (`graphics`)

A unit can get its own sprites. Put `"graphics"` in a unit's override (`"units": {"125": {"graphics": {...}}}`), in `unique_unit` (also `"elite_graphics"` for the elite; without it the elite gets the same), or in a unique building's `train` command:

```json
"graphics": {
  "standing": 15010,
  "walking": 15011,
  "attack": { "slp": 15012, "frames": 12 },
  "dying": 15013
}
```

| Animation | Unit field | Notes |
|---|---|---|
| `standing`, `standing2` | `standing_graphic` [0], [1] | every unit |
| `dying`, `decay` | `dying_graphic` [0], [1] | `decay` = the corpse left behind |
| `walking`, `running` | `walking_graphic` [0], [1] | moving units |
| `attack` | `attack_graphic` | combat units |

For each animation Wololoader copies the unit's current graphic and points the copy at your SLP, `<mod>/resources/_common/drs/graphics/<slp>.slp`. Everything else comes from the copied graphic: frame and angle counts, speed, sounds, and its extra parts (shadows, the monk's halo, ...). So draw your SLP with the same number of frames and angles as the game's one, or set `"frames"` (1..1000) and `"angles"` (1..64) in the object form; when `angles` changes, the per-angle attack sounds of the copy are dropped. The easiest start is to export the game's own SLP for that animation and repaint it, keeping its frame layout: [Sprite Studio](#sprite-studio) in Scriptorium does that, converts pictures to SLP and writes this key. SLP ids from 15000 up are unused by the game. The unit must already have the animation (a unit without a running graphic cannot get `running`).

### Common Unit IDs Table

*Verified directly against the game data:*

| Unit ID | In-Game Name | Internal Name | Class ID | Unit Type | Description |
|---|---|---|---|---|---|
| **83** | Villager (Male) | `VMBAS` | 4 | 70 | Male base villager. |
| **293** | Villager (Female) | `VFBAS` | 4 | 70 | Female base villager. |
| **125** | Monk | `MONKX` | 18 | 70 | Monastery monk healer & converter. |
| **286** | Monk with Relic | `RMONK` | 43 | 70 | Monk carrying a relic. |
| **4** | Archer | `ARCHR` | 0 | 70 | Archery Range foot archer. |
| **7** | Skirmisher | `XBOWM` | 0 | 70 | Anti-archer ranged skirmisher. |
| **24** | Crossbowman | `CARCH` | 0 | 70 | Castle Age archer upgrade. |
| **39** | Cavalry Archer | `CVRCH` | 36 | 70 | Mounted ranged cavalry. |
| **474** | Heavy Cavalry Archer | `HCVAR` | 36 | 70 | Imperial Age cavalry archer. |
| **5** | Hand Cannoneer | `HCANR` | 44 | 70 | Gunpowder infantry. |
| **8** | Longbowman | `LNGBW` | 0 | 70 | Britons unique archer unit. |
| **74** | Militia | `SPRMN` | 6 | 70 | Dark Age basic infantry. |
| **75** | Man-at-Arms | `SWDMN` | 6 | 70 | Feudal Age sword infantry. |
| **77** | Long Swordsman | `THSWD` | 6 | 70 | Castle Age sword infantry. |
| **473** | Two-Handed Swordsman | `HTHSW` | 6 | 70 | Imperial Age sword infantry. |
| **567** | Champion | `HEROI` | 6 | 70 | Final swordsman upgrade. |
| **93** | Spearman | `PKEMN` | 6 | 70 | Anti-cavalry infantry. |
| **358** | Pikeman | `ISPKM` | 6 | 70 | Castle Age anti-cavalry upgrade. |
| **359** | Halberdier | `HLBDM` | 6 | 70 | Imperial Age anti-cavalry upgrade. |
| **448** | Scout Cavalry | `SCOUT` | 47 | 70 | Light reconnaissance cavalry. |
| **546** | Light Cavalry | `LTCAV` | 12 | 70 | Castle Age light cavalry upgrade. |
| **441** | Hussar | `HUSSAR` | 12 | 70 | Imperial Age light cavalry upgrade. |
| **38** | Knight | `KNGHT` | 12 | 70 | Heavy shock cavalry. |
| **283** | Cavalier | `PALDN` | 12 | 70 | Castle & Imperial heavy cavalry upgrade. |
| **569** | Paladin | `HEROC` | 12 | 70 | Final heavy cavalry upgrade. |
| **329** | Camel | `CVLRY` | 12 | 70 | Anti-cavalry desert unit. |
| **330** | Heavy Camel | `HCLRY` | 12 | 70 | Upgraded camel unit. |
| **35** | Battering Ram | `BTRAM` | 13 | 70 | Anti-building siege ram. |
| **422** | Capped Ram | `CBATR` | 13 | 70 | Upgraded battering ram. |
| **548** | Siege Ram | `SGRAM` | 13 | 70 | Final siege ram upgrade. |
| **280** | Mangonel | `MANGO` | 13 | 70 | Catapult firing splash stones. |
| **550** | Onager | `ONAGR` | 13 | 70 | Upgraded mangonel. |
| **279** | Scorpion | `SCBAL` | 55 | 70 | Bolt thrower with pierce damage. |
| **542** | Heavy Scorpion | `HWBAL` | 55 | 70 | Upgraded bolt thrower. |
| **36** | Bombard Cannon | `BCANN` | 13 | 70 | Gunpowder siege weapon. |
| **42** | Trebuchet | `TREBU` | 54 | 80 | Long-range siege engine (unpacked). |
| **12** | Barracks | `BRKS` | 3 | 80 | Infantry training building. |
| **87** | Archery Range | `ARRG` | 3 | 80 | Archer training building. |
| **101** | Stable | `STBL` | 3 | 80 | Cavalry training building. |
| **49** | Siege Workshop | `SIWS` | 3 | 80 | Siege weapon building. |
| **104** | Monastery | `CRCH` | 3 | 80 | Monk training & relic storage building. |
| **30** | Monastery (Variant) | `CRCH2` | 3 | 80 | Secondary monastery slot. |
| **82** | Castle | `CSTL` | 3 | 80 | Stronghold building. |
| **109** | Town Center | `RTWC` | 3 | 80 | Primary command building. |
| **84** | Market | `MRKT` | 3 | 80 | Trade cart & commodity exchange. |
| **68** | Mill | `MILL` | 3 | 80 | Food collection depot. |
| **70** | House | `HOUS` | 3 | 80 | Residential population building. |
| **79** | Watch Tower | `WCTW` | 52 | 80 | Defensive outpost tower. |
| **209** | University | `UNIV` | 3 | 80 | Academic technology research center. |
| **276** | Wonder | `WNDR` | 3 | 80 | Monument structure. |

*(Note: Villager job variants 56, 57, 118, 120, 122, 124, 156, 206, 218, 220, 222 share the base stats of Villagers 83/293).*

---

### Common Unit Classes Table

When applying effects to entire unit groups using `b=<class_id>`, use these verified class codes:

| Class ID | Class Description | Typical Member Units |
|---|---|---|
| **0** | Archer | Archer (4), Skirmisher (7), Crossbowman (24), Arbalest |
| **2** | Trade Unit | Trade Cog (17), Trade Cart (128) |
| **3** | Building | Barracks (12), Stable (101), Monastery (104), Town Center (109), Castle (82) |
| **4** | Civilian / Villager | Male Villager (83), Female Villager (293), all task variants |
| **6** | Infantry | Militia (74), Man-at-Arms (75), Long Swordsman (77), Spearman (93), Champion (567) |
| **12** | Cavalry | Knight (38), Cavalier (283), Paladin (569), Light Cav (546), Camel (329) |
| **13** | Siege Weapon | Battering Ram (35), Mangonel (280), Bombard Cannon (36) |
| **18** | Monk | Monk (125) |
| **20** | Transport Ship | Transport Ship (545) |
| **21** | Fishing Ship | Fishing Ship (13) |
| **22** | Warship | Galley (21), War Galley (442), Galleon (539), Fire Ship (527) |
| **27** | Wall / Gate | Stone Wall (117), Fortified Wall (155), Palissade Wall (72) |
| **36** | Cavalry Archer | Cavalry Archer (39), Heavy Cavalry Archer (474) |
| **43** | Monk with Relic | Monk with Relic (286) |
| **44** | Gunpowder Hand Cannon | Hand Cannoneer (5), Janissary |
| **47** | Scout Cavalry | Scout Cavalry (448) |
| **49** | Farm | Farm (50) |
| **52** | Tower | Watch Tower (79), Guard Tower (234), Keep (235) |
| **54** | Trebuchet | Trebuchet (42) |
| **55** | Scorpion | Scorpion (279), Heavy Scorpion (542) |

---

## 6. Effects and Bonuses

Civilization bonuses are written as effect commands inside the `effects` array (for civ bonuses) or `team_bonus_effects` array (for team bonuses).

Each command is an object with five parameters:
```json
{ "type": 5, "a": -1, "b": 18, "c": 0, "d": 1.5 }
```
- `type`: Operation code (0..6, 101..103).
- `a`: Target Unit ID (`-1` = any/all).
- `b`: Target Unit Class ID (`-1` = any/all) or mode.
- `c`: Target Attribute ID (`-1` = none).
- `d`: Numeric value, amount, or multiplier.

### Effect Command Types

| Type | Operation | Parameter `a` | Parameter `b` | Parameter `c` | Parameter `d` |
|---|---|---|---|---|---|
| **0** | Set Attribute | Unit ID (or -1) | Class ID (or -1) | Attribute ID | New value to assign |
| **1** | Modify Resource | Resource ID | Mode: `0`=Set, `1`=Add | `-1` | Amount to set or add |
| **2** | Enable / Disable Unit | Unit ID | `0`=Disable, `1`=Enable | `-1` | `0.0` |
| **3** | Upgrade Unit | From Unit ID | To Unit ID | `-1` | `0.0` |
| **4** | Add Attribute | Unit ID (or -1) | Class ID (or -1) | Attribute ID | Amount to add |
| **5** | Multiply Attribute | Unit ID (or -1) | Class ID (or -1) | Attribute ID | Multiplier (e.g. `1.2` = +20%) |
| **6** | Multiply Resource | Resource ID | Mode (`0`) | `-1` | Multiplier |
| **101** | Modify Tech Cost | Tech ID | Cost mode | Resource ID | Cost modifier |
| **102** | Disable Tech | `-1` | `-1` | `-1` | Tech ID to forbid |
| **103** | Modify Tech Time | Tech ID | Mode | `-1` | Time multiplier |

---

### Resource IDs Table

*Verified directly against the game data:*

| Resource ID | Resource Name | Usage & Verified Examples |
|---|---|---|
| **0** | Food | Primary food resource stockpile. |
| **1** | Wood | Primary wood resource stockpile. |
| **2** | Stone | Primary stone resource stockpile. |
| **3** | Gold | Primary gold resource stockpile. |
| **4** | Population Headroom | Current maximum housing capacity provided by houses/castles (up to pop cap). E.g. Huns bonus sets resource 4 to 1000. |
| **6** | Current Age | `0`=Dark Age, `1`=Feudal Age, `2`=Castle Age, `3`=Imperial Age. |
| **11** | Current Population | Number of active player units alive. |
| **27** | Atonement | Enables Monks to convert enemy monks (`1.0` = enabled). |
| **28** | Redemption | Enables Monks to convert buildings and siege (`1.0` = enabled). |
| **32** | Bonus Population Cap | Extra population ceiling beyond match cap (e.g. Goths +10 pop in Imperial Age). |
| **35** | Illumination | Faster monk faith recovery. |
| **36** | Farm Food Amount | Base food capacity of farms (Crop Rotation, Heavy Plow, Horse Collar). |
| **46** | Tribute Inefficiency | Tribute tax (Coinage, Banking). *(not verified)* |
| **50** | Cartography | Shared exploration vision with allies (`1.0` = enabled). |
| **77** | Conversion Resistance | Resistance against enemy monk conversion (Faith, Teutons bonus). |
| **78** | Market Trade Fee | Fee multiplier for buying/selling goods (Guilds). |
| **84** | Starting Villagers Count | Starting villager count adjustment (Chinese: +6, Mayans: +4). |
| **91** | Starting Food Offset | Match startup food offset (Chinese: -200, Persians: +50, Mayans: -50). |
| **92** | Starting Wood Offset | Match startup wood offset (Persians: +50, Huns: -100). |
| **94** | Starting Gold Offset | Match startup gold offset (Aztecs: +50). |
| **192** | Heresy | Converted units instantly die instead of switching teams (`1.0` = enabled). |
| **193** | Theocracy | Only one monk in a group loses faith upon completing conversion. |

---

### Attribute IDs Table

*Verified directly against the game data:*

| Attr ID | Attribute Name | Description & Verified Examples |
|---|---|---|
| **0** | Hit Points | Maximum health points (e.g. Loom adds +15 HP; Ship HP x1.10). |
| **1** | Line of Sight | Vision range in fog of war (e.g. Town Watch adds +4 LOS; Magyars team bonus adds +2). |
| **2** | Garrison Capacity | Garrison unit capacity (e.g. Town Center garrison, Transport Ship). |
| **5** | Movement Speed | Velocity in tiles/second (e.g. Husbandry multiplies cavalry speed by 1.10). |
| **8** | Armor | Base armor. Encoded as `(armor_class * 256) + armor_amount`. |
| **9** | Attack | Base damage. Encoded as `(attack_class * 256) + damage_amount`. |
| **10** | Reload Time | Attack cooldown interval in seconds (e.g. Japanese infantry x0.75 for 25% faster attack). |
| **11** | Accuracy % | Hit probability percentage (e.g. Thumb Ring sets archer accuracy to 100%). |
| **12** | Max Range | Maximum attack/conversion range (e.g. Fletching adds +1 range). |
| **13** | Work Rate | Working/gathering/training rate multiplier (e.g. Monasteries 1.2 for 20% faster; Slavs farmers 1.15). |
| **14** | Carry Capacity | Resource carrying capacity of villagers (Heavy Plow, Wheelbarrow). |
| **19** | Projectile Guidance | Ballistics tracking enabler (`1.0` = shots track moving targets). |
| **20** | Minimum Range | Minimum firing distance (e.g. Murder Holes removes min range). |
| **21** | Garrison Housing / Heal | Health restoration rate while garrisoned. |
| **22** | Blast Width | Area-of-effect blast damage diameter (Druzhina, Logistica). |
| **23** | Search Radius | Target acquisition distance (Tracking adds +2). |
| **100** | Resource Cost (Wood/Primary) | Production cost discount multiplier. |
| **101** | Train / Build Time | Production duration discount multiplier. |
| **102** | Extra Projectiles | Number of additional arrows/shots fired (Yasama adds +3). |
| **103** | Food Cost | Unit food cost multiplier. |
| **104** | Gold / Wood Cost | Multiplier for unit gold or wood cost. |
| **105** | Gold Cost | Unit gold cost multiplier (e.g. `0.85` = -15% gold cost). |
| **106** | Stone Cost | Building stone cost multiplier. |
| **107** | Max Total Projectiles | Maximum arrows fired when garrisoned. |
| **108** | Garrison Heal Multiplier | Herbal Medicine heal rate multiplier (x4). |
| **109** | Health Regeneration Rate | Passive hit point regeneration rate (Berber Maghrebi Camels). |

---

### Common Bonus Recipes

#### 1. Start with +100 Gold
```json
{ "type": 1, "a": 3, "b": 1, "c": -1, "d": 100.0 }
```
*(Type 1: a=3 [Gold], b=1 [Add], d=100.0).*

#### 2. Start with +100 Food and +50 Wood
```json
[
  { "type": 1, "a": 0, "b": 1, "c": -1, "d": 100.0 },
  { "type": 1, "a": 1, "b": 1, "c": -1, "d": 50.0 }
]
```

#### 3. Villagers gather and work 15% faster
```json
{ "type": 5, "a": -1, "b": 4, "c": 13, "d": 1.15 }
```
*(Type 5: a=-1 [All units], b=4 [Class 4: Villager], c=13 [Work rate], d=1.15).*

#### 4. Monks have +50% Hit Points
```json
{ "type": 5, "a": -1, "b": 18, "c": 0, "d": 1.5 }
```
*(Type 5: a=-1, b=18 [Class 18: Monk], c=0 [Hit points], d=1.5).*

#### 5. Infantry move 15% faster
```json
{ "type": 5, "a": -1, "b": 6, "c": 5, "d": 1.15 }
```
*(Type 5: a=-1, b=6 [Class 6: Infantry], c=5 [Speed], d=1.15).*

#### 6. Team Bonus: Monasteries work 20% faster
Put this into the `team_bonus_effects` array:
```json
[
  { "type": 5, "a": 104, "b": -1, "c": 13, "d": 1.2 },
  { "type": 5, "a": 30,  "b": -1, "c": 13, "d": 1.2 }
]
```
*(Type 5: a=104 & a=30 [Monastery units], c=13 [Work rate], d=1.2).*

---

## 7. Tech Tree Changes

Wololoader gives you complete control over your civilization's tech tree without manually editing thousands of binary bytes:

- `"enabled_techs": [id, ...]`: Removes base civ technology restrictions, making those technologies researchable.
- `"disabled_techs": [id, ...]`: Injects tech bans, hiding and preventing those technologies from being researched.
- `"enabled_units": [id, ...]`: Enables production of units not originally available in the base civ.
- `"disabled_units": [id, ...]`: Disables production of units originally available in the base civ.

### Example

To give Britons base access to Redemption and Bloodlines, while removing Cavalier and the Cavalier upgrade:
```json
{
  "enabled_techs": [316, 435],
  "disabled_techs": [209],
  "disabled_units": [283]
}
```

---

### Common Technology IDs Table

*Verified directly against the game data:*

| Tech ID | Technology Name | Internal Dat Name | Building |
|---|---|---|---|
| **101** | Feudal Age | `Middle Age` | Town Center |
| **102** | Castle Age | `Feudal Age` | Town Center |
| **103** | Imperial Age | `Imperial Age` | Town Center |
| **22** | Loom | `Loom` | Town Center |
| **8** | Town Watch | `Town Watch` | Town Center |
| **316** | Redemption | `Redemption` | Monastery |
| **319** | Atonement | `Atonement` | Monastery |
| **231** | Sanctity | `Sanctity` | Monastery |
| **252** | Fervor | `Fervor` | Monastery |
| **233** | Illumination | `Illumination` | Monastery |
| **230** | Block Printing | `Block Printing` | Monastery |
| **438** | Theocracy | `Theocracy` | Monastery |
| **439** | Heresy | `Heresy` | Monastery |
| **441** | Herbal Medicine | `Herbal Medicine` | Monastery |
| **435** | Bloodlines | `Bloodlines` | Stable |
| **39** | Husbandry | `Husbandry` | Stable |
| **209** | Cavalier | `Cavalier` | Stable |
| **265** | Paladin | `Paladin` | Stable |
| **67** | Forging | `Forging` | Blacksmith |
| **68** | Iron Casting | `Iron casting` | Blacksmith |
| **75** | Blast Furnace | `Blast Furnace` | Blacksmith |
| **81** | Scale Barding Armor | `Scale Barding Armor` | Blacksmith |
| **82** | Chain Barding Armor | `Chain Barding Armor` | Blacksmith |
| **199** | Fletching | `Fletching` | Blacksmith |
| **200** | Bodkin Arrow | `Bodkin Arrow` | Blacksmith |
| **201** | Bracer | `Bracer` | Blacksmith |
| **211** | Padded Archer Armor | `Padded Archer Armor` | Blacksmith |
| **212** | Leather Archer Armor | `Leather Archer Armor` | Blacksmith |
| **219** | Ring Archer Armor | `Ring Archer Armor` | Blacksmith |
| **93** | Ballistics | `Ballistics` | University |
| **47** | Chemistry | `Chemistry` | University |
| **51** | Architecture | `Architecture` | University |
| **140** | Guard Tower | `Guard Tower` | University |
| **377** | Siege Engineers | `Siege Engineers` | University |
| **379** | Hoardings | `Hoardings` | Castle |
| **380** | Heated Shot | `Heated Shot` | University |

---

### Castle unique unit (`unique_unit`)

Gives the civilization its own castle unit and elite upgrade. Confirmed in-game: training at the castle, name, rich button tooltip (cost, help, HP / attack / armor / range), tech tree slot and tooltip. Known limits: the tech tree box label shows the unit's internal name (fix in progress), and the tech tree opened from the menu (outside a game) cannot fill the stat tags, so they show as `<invalid tag>`; inside a game they are filled. AI use is not tested.

```json
"unique_unit": {
  "copy_from": 125,
  "name": "Wololo Monk",
  "elite_name": "Elite Wololo Monk",
  "help": "Tough castle monk of the Monklanians.",
  "units": { "hit_points": 60, "max_range": 11 },
  "elite_units": { "hit_points": 80 },
  "elite_cost": { "food": 1000, "gold": 800 },
  "elite_time": 60
}
```

| Key | Required | Meaning |
|---|---|---|
| `copy_from` | yes | Unit id to clone (must be a trainable unit, type 70). |
| `elite_copy_from` | no | Unit id cloned for the elite version (default `copy_from`). |
| `name` / `elite_name` | `name` yes | Display names (`elite_name` defaults to "Elite " + name). |
| `help` | no | Help text. |
| `units` / `elite_units` | no | Field overrides like the civ `units` key; `elite_units` is applied on top of `units` for the elite. |
| `elite_cost` | no | Elite upgrade cost (default food 1000, gold 800). |
| `elite_time` | no | Elite upgrade research time in seconds (default 60). |

Second example: `examples/Woodlanders` clones the Knight (`"copy_from": 38`) into the Axe Rider, a melee cavalry unique unit, so its tooltip shows attack and armor values:

```json
"unique_unit": {
  "copy_from": 38,
  "name": "Axe Rider",
  "help": "Heavy forest cavalry of the Woodlanders. Strong against buildings and infantry.",
  "units": { "hit_points": 110, "line_of_sight": 6 },
  "elite_units": { "hit_points": 140 }
}
```

How it works: the unit and its elite go into free dat slots (1224 and up, two per civ), trained at the castle (button 1). Two techs are cloned from the base civilization's own unique unit techs: one makes the unit available in the Castle Age, one is the elite upgrade at the castle. Names use string ids 28500 + (civ - 35) * 20 + 0..9 (must stay below 32768: the game reads them as signed 16-bit), served by Wololoader.

---

### Unique building (`unique_building`)

A building only this civ can build, cloned from an existing building and placed on the villager's build menu:

```json
"unique_building": {
  "copy_from": 104,
  "name": "Abbey",
  "help": "The great abbey of the Monklanians.",
  "page": "mods",
  "button": 1,
  "age": 2,
  "slp": 15001,
  "units": { "hit_points": 2400 }
}
```

| Key | Required | Meaning |
|---|---|---|
| `copy_from` | yes | Building to clone (type 80): its size, stats, construction and destruction graphics. |
| `name`, `help` | name yes | Button name and tooltip text (served by Wololoader). |
| `page` | no | `"mods"` (default): a third villager build page for mod buildings, reached with the next-page button (economy -> military -> mod buildings); or `"economy"` / `"military"`. |
| `button` | no | Button slot 1..13 on that page (default 13; slots 14 and 15 belong to the game's own buttons). On the economy page 13 is the Portuguese Feitoria's slot. |
| `age` | no | 0 Dark, 1 Feudal, 2 Castle (default), 3 Imperial: when it becomes available. |
| `slp` | no | SLP id of the building's own picture, a file `<mod>/resources/_common/drs/graphics/<slp>.slp`. Without it the copied building's picture is used. |
| `units` | no | Field overrides, same names as in `units`. |

The building goes into a free unit slot (1400 down, the castle unique units count up from 1224) and a free tech makes it available in the chosen age. Units are trained where their own `train_location_id` says, so a copy of the Monastery trains no monks. It does not appear on the tech tree screen.

**What the building does: `commands`.** A list of buttons for the building's own panel (slot 1..15):

```json
"commands": [
  { "button": 1, "train": 125 },
  { "button": 2, "train": { "copy_from": 125, "name": "Abbot", "help": "A senior monk.", "units": { "hit_points": 60 } } },
  { "button": 6, "research": { "name": "Holy Bells", "help": "Monks +20 HP.", "cost": { "food": 100, "gold": 200 },
                               "time": 40, "effects": [ { "type": 4, "a": -1, "b": 18, "c": 0, "d": 20 } ] } },
  { "button": 11, "lua": "Bless", "text": "Bless", "help": "Pay 50 gold for a monk.", "icon": 49 }
]
```

- `train`: a unit trained here. The game allows one training building per unit, so this is a copy of the unit (same name unless you give `name`/`help`; `units` overrides fields). Effects by unit class, such as monk technologies, apply to the copy too.
- `research`: a new technology researched here: `name`, `help`, `cost` (up to 3 of food/wood/stone/gold), `time` in seconds, `effects` (same format as civ `effects`), `age` (default: the building's age), `icon` (technology icon number), `copy_from` (technology whose other fields are kept, default 22 Loom).
- `lua`: a button that runs the mod's Lua code: `Game.OnCommand("Bless", function(building) ... end)`. `icon` is a frame number of the command icon sheet `50721.slp` (default `32`) or the name of a custom PNG icon in `<mod>/icons/commands/<name>.png` (e.g. `"icon": "trade"`). It runs only for the player who pressed it; send game commands (`AddGold`, `CreateUnit` ...) from it as usual.

**Finding it in game:** mod buildings have their own villager page. Open it with the **Mod Buildings** button (hammer with the Wololoader shield) on the villager's panel, or with the next-page button (economy -> military -> mod buildings). They use unit slots 1400 down to 1300.

**Extra icons:** a mod can add icons to the game's icon sheets:
- **Command button PNGs (recommended):** drop PNG files of any size into `<mod>/icons/commands/<name>.png`. At startup (and Level 2 main-menu reload), Wololoader scales each PNG to `50721.slp`'s frame size (`36x36`), encodes it as a 32-bit SLP frame, appends it to the merged `50721.slp`, and writes `<mod>\t<name>\t<frame>` to `wololoader/cache/cmdicons.txt`. Reference them by name (e.g. `icon = "trade"`) in `Game.AddCommand` or civ JSON `lua` commands.
- **Raw SLP frames:** put single-frame SLPs in `<mod>/icons/<sheet>/<name>.slp`, where `<sheet>` is `50721` for command buttons, `buildings` for building icons (added to all four culture sheets `50705..50708`), or `units` (`50730`). They get deterministic indices after the game's own frames, in sorted mod-id and file-name order.

PNG command icons are kept in full 32-bit colour with per-pixel alpha (no palette quantization or colour loss); player colour is not applied to them. If an icon needs dynamic player-colour remapping, provide a palette-indexed `.slp` frame in `<mod>/icons/<sheet>/<name>.slp` instead.

**Making the picture:** `wololoader/art/buildings/abbey.py` (Blender) shows the pipeline the original game art used. It builds a 3D model, renders it with the game's 2:1 camera (one tile = 96 px wide, sun from the left) at double size with CC0 Poly Haven textures. `to_palette.py` then shrinks it, draws contour lines from a normals pass and maps it to the game palette, with magenta = player colour. `to_slp.py` writes the SLP using `wololoader/tools/slpwrite.py`. Run `blender -b -P abbey.py -- OUT`, then `python3 to_palette.py OUT 50500.bina OUT/abbey` and `python3 to_slp.py OUT abbey 15001.slp`.

## 8. Unique Techs

Every civilization in Age of Empires II has two unique Castle technologies: one unlocked in Castle Age, and one unlocked in Imperial Age.

You configure unique techs with the `unique_techs` key:
```json
{
  "unique_techs": [castle_tech_id, imperial_tech_id]
}
```
If omitted, your civilization automatically inherits the unique technologies of its `base` civilization.

### Verified Unique Technology IDs

| Civ | Castle Unique Tech (ID) | Imperial Unique Tech (ID) |
|---|---|---|
| **Britons** | Yeomen (`3`) | Warwolf (`461`) |
| **Franks** | Chivalry (`493`) | Bearded Axe (`83`) |
| **Goths** | Anarchy (`16`) | Perfusion (`457`) |
| **Teutons** | Ironclad (`489`) | Crenellations (`11`) |
| **Japanese** | Yasama (`484`) | Kataparuto (`59`) |
| **Chinese** | Great Wall (`462`) | Rocketry (`52`) |
| **Byzantines** | Greek Fire (`464`) | Logistica (`61`) |
| **Persians** | Boiling Oil (`488`) | Mahouts (`63`) |
| **Saracens** | Madrasah (`490`) | Zealotry (`9`) |
| **Turks** | Sipahi (`491`) | Artillery (`10`) |
| **Vikings** | Chieftains (`463`) | Berserkergang (`49`) |
| **Mongols** | Nomads (`487`) | Drill (`6`) |
| **Celts** | Stronghold (`482`) | Furor Celtica (`5`) |
| **Spanish** | Inquisition (`492`) | Supremacy (`440`) |
| **Aztecs** | Atlatl (`460`) | Garland Wars (`24`) |
| **Mayans** | Obsidian Arrows (`485`) | El Dorado (`4`) |
| **Huns** | Marauders (`483`) | Atheism (`21`) |

---

## 9. Replacing and Adding Game Files

Wololoader includes a transparent file-system virtualization hook in `files.c`.

### Asset Overrides

Any file placed under your mod's `resources/` folder overrides the corresponding file in `<game>/resources/`.
- The directory path inside `resources/` must mirror the game's path (case-insensitive).
- **Zero modification to game files**: Files are redirected on the fly in memory when the game calls `CreateFileA`/`W`.
- **Conflict Resolution**: If multiple enabled mods override the same file, the mod that comes later in the mods list (normally the folder name, alphabetically) takes precedence.
- The Mods screen marks such mods with **(!)** and names the other mod and which one wins on the **Conflicts** line. Two mods that `extend` the same game civilization are reported there too.
- **New sprites never clash.** A sprite you add as `resources/_common/drs/graphics/<id>.slp` with an id the game does not use is yours. If another enabled mod ships the same id, Wololoader gives one of the two copies a free id (90000 and up) when it loads and changes the `"slp"` values in that mod's civ files to match. The first mod by folder name keeps its id. You do not have to coordinate ids with other modders; the log names every renumbered sprite. Replacing a sprite the game already has is an override, and the rule above applies.

### New Maps and AI Scripts

Wololoader hooks directory enumeration (`FindFirstFileA` / `FindNextFileA`). Any new files your mod provides that do not exist in the vanilla game folder are dynamically inserted into the game's directory listings!
- **Random Maps**: Any `.rms` file placed in `resources/random-map-scripts/` appears directly in the single-player and multiplayer map dropdowns.
- **Custom AIs**: Any `.ai` and `.per` files placed in `resources/ai/` appear directly in the lobby computer AI selector.

### Example File Tree

```
wololoader/mods/MyMod/
├── mod.json
├── civs/
│   └── my_civ.json
└── resources/
    ├── _common/
    │   └── drs/
    │       └── graphics/
    │           └── 50035.slp           # Overrides vanilla sprite 50035
    ├── random-map-scripts/
    │   └── holy_mountain.rms           # Injected: appears in game map list!
    └── ai/
        ├── monk_ai.ai                  # Injected: appears in AI list!
        └── monk_ai.per
```

---

## 10. Text and Description Formatting

The game's text system uses **UTF-8**. Save your JSON files as UTF-8; Wololoader passes the text through unchanged and only replaces invalid bytes with `?` (an invalid byte would otherwise freeze the game's text layout). To ensure your text displays cleanly in-game:

### Crucial Text Rules

1. **Never use the `&` ampersand character**:
   The engine's font renderer interprets `&` as a Windows menu hotkey accelerator. An ampersand will either disappear or corrupt the surrounding text. Always write out `"and"` instead.
2. **Bold Tags use `<b>...<b>`**:
   The game engine's markup parser does not use closing tags with slashes. Both the opening and closing tags are `<b>`.
   - **Correct**: `<b>Monk civilization<b>`
   - **Incorrect**: `<b>Monk civilization</b>`
3. **Line Breaks**:
   Use standard `\n` line breaks in JSON strings for multi-line formatting.
4. **Bullet Points**:
   Characters like `·` (`\u00b7`) work when the file is saved as UTF-8.

---

## Wololoader Base (built-in features)

Wololoader's own gameplay and UI features come as a normal mod, `mods/WololoaderBase`, so they can be
switched off like any other mod on the Mods screen. Single features are its [mod settings](#mod-settings):
select **Wololoader Base** on the Mods screen and press **Settings**.

| Setting | What it does |
|---|---|
| Population cap 1000 | population limit option 1000 (restart) |
| Select up to 250 units | orders, circles and the +N slot for 250 units (restart) |
| Borderless window | borderless fullscreen instead of exclusive fullscreen, Alt+Tab works (restart) |
| Formations tab | Formations button in the military command page (restart) |
| Monks convert nearby enemies | idle monks start converting enemies in range (off by default) |
| Dev Panel and Lua console | the Dev Panel and Ctrl+Shift+C console (multiplayer: only with cheats on) |
| Camera zoom | in a match, **Ctrl + mouse wheel** (or **Ctrl+PageDown** / **Ctrl+PageUp**) zooms the map in and out: 250, 200, 170, 150, 125, 100, 90 ... down to the zoom-out limit below. A "Zoom N%" label shows the level for a moment (restart to switch the feature on or off). Only the map is drawn bigger or smaller, the interface keeps its size; it changes nothing in the game, so it is safe in multiplayer. Each new match starts at 100% |
| Camera zoom out limit | how far it zooms out: **Far (smooth)** (default: 25% at 1920x1080, 18% at 1366x768), **Whole map (slow)** (as far as the graphics card allows: 12% at 1920x1080, a whole Normal map and most of a Giant one; slower with many objects in view), 25%, 50% or 75% |

An older `mod.json` with only a `"features"` object gets the settings list added once at start, with its
values kept. If the folder is missing (older installs) every feature is on. Installing never overwrites this file.
Multiplayer: everyone in a game should use the same settings.

## 11. Multiplayer and Vanilla Mode

### Playing Multiplayer with Mods

- Players who all have the **same Wololoader version** and the **same mods** (same versions, same settings) can play together. The lobby checks this and helps to get there: see Match Host below.
- If a player without Wololoader attempts to join a modded lobby, the game will reject the connection or desync due to dat checksum differences.

### Match Host: the same mods as the lobby host

Different mods, a missing mod or another mod version put a multiplayer match out of sync. The lobby therefore compares everybody and lets a joiner fix it with one button:

1. Every player's lobby sends a hidden line `[WL] <Wololoader version> <checksum>` (the checksum covers the files and settings of the mods that are switched on). The lobby chat says who has the same mods, other mods, another Wololoader version or no Wololoader.
2. The **host** also sends its mod settings (`[WLS] <mod id> <part>/<parts>|<json>`; the others use them for this lobby) and its **mod list**: every mod that is switched on, with its version and whether the Mod Hub has it in that version. The list is the text form of a mod pack (see [Mod Packs](#mod-packs)), cut into pieces of 96 characters and sent as `[WLS] @mods <part>/<parts>|<piece>`. None of these lines are shown in the chat.
3. A joiner whose mods differ reads *"your mods differ from the host's (1 missing, 1 other version, 2 to switch off). Click Active Mods, then Match Host."* in the lobby chat.
4. **Active Mods** > **Match Host** lists every difference and what will be done about it:
   - **Download / Update**: the mod is missing or has another version, and the Mod Hub has the host's version: it is downloaded (verified like every Mod Hub install).
   - **Switch on / Switch off**: the mod is there but off, or on while the host does not use it.
   - **Ask the host**: the Mod Hub does not have the mod (or only another version than the host's). Wololoader names these mods; get them from the host (or the host updates) and press Match Host again.
5. Press **Match Host**. The work runs in the background; the screen then says what was done. **Leave the lobby**: back at the main menu the mods are loaded (no restart, see [Main-Menu Mod Hot Reload](#main-menu-mod-hot-reload-level-2)). **Join the lobby again**: the chat now says you have the same mods.

Nothing is deleted: mods the host does not use are only switched off, and a copy of your own that is replaced by the Mod Hub's version is first moved to `wololoader/trash/<mod>-local-<date>`. The game keeps running the mods it has loaded until you are back at the main menu. Everyone needs the same Wololoader version (0.7.5 or newer for Match Host); Wololoader itself is updated from the main menu.

### Strict mods (anti-cheat)

Mods run on every player's machine, so a player could try to play with a changed copy of a mod (more gold in a script, a stronger unit, a see-through forest). **Strict mods** is Wololoader's protection. It is a Wololoader Base setting ("Strict mods in multiplayer (anti-cheat)", on by default); the lobby host's value counts, like all mod settings. In a match with **cheats on** it only warns and nothing below is refused.

**What is compared.** For every switched-on mod, five groups: *data* (`mod.json` by meaning, `civs/`), *scripts* (everything under `scripts/`), *files* (every other file of the mod: random maps, AI, scenarios, sounds, graphics, icons), *settings* (the effective values) and *loaded scripts* (the Lua code the player's game actually ran, so editing a file after starting the game, or putting the original back, is caught). Left out: names starting with `.` (`.hub.json`, `.git`) and folders at the top of the mod whose name starts with `_` (keep sources such as `_src3d` there: Wololoader never reads them). Line endings count: share mods through the Mod Hub or a zip, not a copy that changes them.

**In the lobby** the `[WL]` tag carries the checksum of all of this, and every player also sends its groups (hidden `[WLS] @sums` lines), so the chat names the difference: *"Bob has different mods: Last Stand (scripts). Click Active Mods, then Match Host."*

**At match start** every player sends its groups again as game commands, so every machine sees all reports in the same turn and comes to the same verdict:
- all equal: *"Wololoader: mod check: 4 player(s), the same mods."*
- a player differs and **most players agree**: *"Player 3's mods differ from Player 1's: Last Stand (scripts). Removed from the match (Strict mods)."* The player is defeated on every machine in that turn.
- no majority (1 against 1, 2 against 2): both sides are named and nobody is removed (there is no way to tell who is right).
- a player who sends no report (an older Wololoader) is named after 30 seconds.
A hot reload (multiplayer: cheats only) sends a new report.

**During the match**, every 30 seconds of game time the players compare a hash of the game state (every player's resources and object counts) and per mod its loaded code, settings and custom resources. A difference is named: *"state check 4:30: Player 2 differs from Player 1: Last Stand, game state. The game may be out of sync."* Nobody is removed for this (a desync has no culprit); it tells you which mod to look at.

**Commands are checked when they arrive**, on every machine alike: amounts and stat values must be real numbers within ±10,000,000, vanilla resources 0..3, ages 0..3, positions on the map, console commands of mods (`Game.OnConsoleCommand`) only run when the match has cheats on, and at most 400 Wololoader commands per player and game second.

**Button and click handlers.** `Game.OnCommand`, UI `OnClick`/hotkeys, `Game.OnMapClick` and `Game.OnGroupOrder` run on the clicking player's machine only. In a strict match they may still order and remove any units, and change the clicking player, its allies and Gaia; but resources, technologies, ages, unit stats and new units for an **enemy**, the defeat of anyone but yourself, and any `Win` are refused (the call returns `false`, the log says why). Do such things in events, timers or console commands, which run on every machine. Examples that stay allowed: Last Stand's shop (buys for `Game.LocalPlayer`, Scout Network sets a resource of every ally), Age of Miracles' miracles (the caster's own units and Faith; Plague deletes enemy units, which is an order on units).

**Fog of war.** In those same handlers, unit queries (`p:Units`, `Game.UnitsFlat`, `UnitsOfType`, `Game.Snapshot`) leave out enemy objects that the local player cannot see right now (allies, Gaia and your own objects are always there). Events, timers and console commands see everything, as before: the script host decides for everyone there, so they must not depend on one player's view. This changes one example: Age of Miracles' Plague (a button) strikes only enemy villagers the caster can see.

**Who sent a command.** The game's network layer knows which player a command came from; Wololoader reads it and checks every Wololoader command against it, on every machine alike (so a refusal cannot cause a desync):
- a mod check report or a state report must name its own sender; the state round trigger and console commands only come from the host (the lowest-numbered human player; for the round trigger, the lowest human still in the match);
- in a strict match, resources, technologies, ages, unit stats and new units are accepted only for the sender, Gaia, the sender's allies or neutrals, and for computer players only from the host; a defeat or a victory only for the sender, or for a computer from the host;
- a packet shorter than its command is refused, and nothing is judged when the sender is not known (recorded games, single player).
A refused packet is written to `wololoader.log` ("REFUSED ... from player 2 naming player 3") and the chat says once per player: "Player 2 sent a Wololoader command that is not allowed". Nobody is removed for it. Commands that your own mods send never trip this (they follow the same rules on the sending side).

**What it cannot stop.** A player who changes Wololoader itself can still do what the rules above allow a player to do (give resources to an ally, order or remove any units, which Age of Miracles' Plague uses), and can send nothing the sender checks refuse. Which player a command came from is the game's own information: if a game ever numbers players differently from lobby slots, Wololoader notices (most reports from another slot than they name) and switches the sender rules off for that match. Overlays that a mod draws from timers (which see everything) are the mod author's responsibility. Single player is never affected.

**Testing alone**: in the [multiplayer rehearsal](#multiplayer-rehearsal-testing-alone), an extra empty file `wololoader/ac_selftest.txt` treats the match as cheat-free and adds two pretend players (the first two player numbers that are neither you nor the mode's enemy) and, at 12 seconds, six packets that test the sender checks (four wrong ones refused and logged, two right ones allowed): one equal to you, one with different scripts in your first mod (removed at once) and, at the second state check (1:00), a different game state. The log also shows what the fog of war says about every player's first object.

### Vanilla Mode

Wololoader includes a zero-friction **Vanilla Mode** so you can play in official multiplayer lobbies with friends who do not use mods, without deleting files or uninstalling.

#### How to Toggle Vanilla Mode:
1. **In-Game**: Click the **Mods** button on the main menu (which replaces the Steam Workshop button), then toggle **Vanilla Mode**.
2. **File System**: Create an empty file named `vanilla.flag` in the `<game>/wololoader/` folder:
   ```bash
   touch "<game>/wololoader/vanilla.flag"
   ```
   *(To re-enable mods, simply delete `wololoader/vanilla.flag`).*

While `vanilla.flag` is present:
- All mod loading, dat redirects, and civ hooks are disabled.
- The main menu label displays `Wololoader (Vanilla)`.
- The game loads the original untouched `empires2_x2_p1.dat`.
- **Restart Required**: Because Age of Empires II only reads its data file once upon launching, switching into or out of Vanilla Mode requires restarting the game.

### Population Cap 1000

Wololoader patches the hardcoded population limits in the executable:
- Adds a `"1000"` selection to the population dropdown on the game setup screen and lobby browser filters.
- Lifts the engine clamps on player resources 4 (population headroom) and 32 (bonus population cap) from 500 to 1000.
- Civilizations with population bonuses (such as Huns) receive the full 1000 headroom without building houses.
- Standard population settings (25..500) operate exactly as in vanilla. All players in a 1000 pop multiplayer game must have Wololoader installed.

---

## 12. Scriptorium (Visual Mod Creator)

> [!NOTE]
> Scriptorium is not part of the 0.3 release yet. It can be built from source (`make` builds `build/Scriptorium.exe`); when `Scriptorium.exe` is in the `wololoader` folder, the Mods screen shows a **Mod Creator** button.

Wololoader includes a dedicated visual editor: **Scriptorium** (`<game>/wololoader/Scriptorium.exe`).

Runs natively on Windows and on Linux under Wine/Proton. Scriptorium provides an interactive web-based UI served locally to an application window.

### Features
- **Mod Manager**: Create, enable, disable, and package mods.
- **Mod Packs**: pick Mod Hub mods, name the pack and share it as a short code or a `.wlpack` file (see [Mod Packs](#mod-packs)).
- **Scripts**: `scripts/main.lua`, new modules (`New script`, a name like `ai.economy` makes `scripts/ai/economy.lua`) with `Add require to main.lua`, and visual scripts. The node graphs are compiled into `scripts/visual.lua`, which `main.lua` loads with `require("visual")`.
- **Civ Wizard**: Configure civilization identity, pick base civs, configure AI names, and upload sound/art assets.
- **Bonus Builder**: Pre-configured bonus presets (starting resources, unit HP boosts, gathering rate multipliers) plus an advanced effect command editor.
- **Unit Catalog**: Searchable list of all 1300+ game units with base statistics, stat overrides, and side-by-side difference highlighting.
- **Tech Tree Matrix**: 3-state toggles (Base / Enabled / Disabled) for technologies and units.
- **Sprite Studio**: unit graphics from your own pictures, see [Sprite Studio](#sprite-studio) below.

### Sprite Studio

Open it from the **Sprites** page of a mod (or Find, Ctrl+K: "Sprite Studio"). It makes the SLP files of the [`graphics`](#unit-graphics-graphics) key and sets that key for you. Work from top to bottom in the left panel; the stage on the right shows the result as the game will draw it.

1. **Picture**: drop (or choose) PNG / JPG / WebP files, one per frame (sorted by name, numbers in order); or **one sprite sheet** (columns = frames, rows = directions; set the grid); or an **animated GIF**; or an **SLP**. All frames must have the same size: the anchor is the same point in each. Optional: a **player colour mask** and a **shadow picture** with the same layout (their opaque pixels mark player colour / shadow). **Scale** resizes (Nearest keeps pixel art sharp, Smooth for painted art).
2. **Frames and angles**: the angle count of the game graphic and **Mirrored**. The game's 8-angle units keep 5 directions in their SLP, in this order: south (facing you), south-west, west, north-west, north; the game mirrors them for the east side. So 50 pictures for an 8-angle mirrored graphic are 10 frames x 5 directions, direction by direction (16 angles mirrored: 9 directions). Seconds per frame and the pause after a loop are for the preview; in the game the copied graphic's own speed is used.
3. **Anchor**: the point that stands on the ground at the unit's position (the feet). **Feet** finds it (middle and bottom of the drawn pixels); or click the stage in the Single view. The diamond is one game tile, the white ellipse the unit's footprint.
4. **Colours**: the picture is mapped onto the game palette (only the 212 colours the game's own unit sprites use). Dithering: None (best for pixel art), Floyd-Steinberg, Atkinson, Ordered. **Player colour**: magenta parts (`#FF00FF` is the main shade; darker magenta = darker shade, pinker = lighter), the game's player-1 blue, a colour you pick (its hue; lightness picks the shade), or the mask picture.
5. **Shadow and outline**: **Make one from the silhouette** (direction, length, flatness, softness, size; "Like the game's units" resets it), from the picture (half-transparent black pixels, what exported sheets contain), a separate shadow picture, or none. Shadows are written with the shadow command, which the game draws see-through (like trees and buildings); "Solid dark (palette 0)" writes them the way the game's own unit sprites do, which HD draws as solid dark pixels. **Outline behind buildings** adds the player-colour silhouette the game shows when the unit is behind a building (the game's own rule: the transparent pixels outside the unit that touch it).
6. **Assign to a unit**: the civilization file, then a unit of the game (search the Unit Catalog), a custom unit, the unique unit or the elite unique unit of that file, and the animation (`standing`, `walking`, `attack`, `dying`, `decay`, `running`, `standing2`; animations the unit does not have are greyed out). The SLP id is the first free one from 15000 (not used by the game or this mod). The panel checks your frames and angles against the game graphic Wololoader copies: when they match, Save writes `"walking": 15000`; when they differ it writes `{"slp": 15000, "frames": 6}` (and `angles`); when they cannot fit (the number of pictures does not split into the directions, or Mirrored differs from the game graphic) Save is blocked and says why.

**Save to mod** writes `<mod>/resources/_common/drs/graphics/<id>.slp` and the `graphics` entry, and saves the mod. **Test it** opens the Test in game dialog.

Preview (toolbar): **Single** (one direction, animated; arrows or the turn buttons change the direction), **All angles** (every angle around the unit, mirrored ones marked), **Frames** (every frame of the SLP), **Compare** (next to the game's own graphic of the chosen unit and animation, same direction). Speed: Slow / Normal / Fast like the game's speeds; 8 player colour swatches; **Behind building** shows only the outline.

**Starting from a game sprite**: **Open game sprite...** shows any unit's animation (or any SLP number) from the game's files (read only) with all frames and directions. **Export PNG** saves them as one sheet (frames in columns, directions in rows, the same cell size and anchor for all; player colour as magenta, shadow as half-transparent black) into the mod's `sprite-src` folder and as a download; the file name holds the grid and anchor. Repaint it, drop it back, and the studio cuts it with the same grid and anchor. **Use as template** loads the game sprite into the studio with its frames, angles, anchors and the unit and animation selected; saving it unchanged gives the same pixels as the game's file. **Open mod sprite...** opens an SLP of this mod again (Save writes back to it).

- **Live Validator**: Runs the dat builder in-memory to catch syntax and logic errors before launching the game.

---

## 13. Troubleshooting and Diagnostics

### 1. Log File: `wololoader.log`
Whenever the game starts, Wololoader creates or truncates:
```
<game>/wololoader/wololoader.log
```
Check this log first if something does not appear as expected. It records:
- Detected and active mods.
- Redirect rules and indexed asset overrides.
- Civilization registration steps and assigned IDs.
- Vectored crash exception dumps (EIP, registers, call stack addresses) if a crash occurs.

### 2. Build Validation Errors
If a civ JSON file contains errors, the builder logs the problem and falls back safely to prevent crashing. Common error messages:
- `missing required key 'name'` / `'dat_name'` / `'base'`: Ensure all three required keys are present.
- `dat_name '...' must be ASCII`: The internal dat name cannot contain non-ASCII characters.
- `unknown key(s) [...]`: Check spelling of JSON keys.
- `unit id ... does not exist in civ ...`: The specified unit ID is out of range for the chosen base civ.
- `field '...' is a structured/raw field and cannot be overridden`: Fields like `attacks`, `armours`, and `damage_graphics` cannot be set directly; use effect commands instead.

### 3. Automatic Cache Rebuilding
The compiled runtime files live in:
```
<game>/wololoader/cache/empires2_x2_p1.dat
<game>/wololoader/cache/civs.txt
```
Wololoader fingerprints your mods and civ files automatically. Whenever you modify a JSON file or toggle a mod, the cache is rebuilt automatically on next startup. You never need to manually delete the cache folder.

---

## 14. Lua scripting

A mod can ship a Lua 5.4 script that reacts to game events. Wololoader embeds the Lua runtime, so nothing has to be installed.

```
<game>/wololoader/mods/MyMod/scripts/main.lua
```

The file is run once at startup, after all mods are scanned (not in Vanilla Mode, and not for disabled mods). Working examples: `wololoader/examples/Monklanians/scripts/main.lua` and `wololoader/examples/DevPanel/scripts/main.lua`. A larger mod can split its code over several files, see [Modules](#modules-require).

```lua
print("loaded " .. MOD.name)
Game.OnStart(function()
    UI.Message("Monklanians: Wololo!")
end)
```

### Scripting API

Every script also gets a simple high-level API, written on top of `wl.*` (which stays available):

| Name | What it is |
|---|---|
| `Game.LocalPlayer`, `Game.Players()`, `Game.Player(id)` | players |
| `Game.OnCommand(name, fn(building))` | a Lua button of a building was pressed (from `unique_building` `commands` or `Game.AddCommand`) |
| `Game.AddCommand(spec)` | register a runtime Lua command button on any building (including vanilla Market, Town Center, etc.); returns `true` (see below) |
| `Game.RemoveCommand(name)` | remove a runtime command button registered by this mod; returns `true` if removed |
| `Game.CommandCondition(name, fn(building))` | control whether a command button is enabled/visible (return truthy to allow, falsy to disable or hide) |
| `Game.Time`, `Game.Selected()` | game time in seconds (stops while paused); the units you have selected (first 60) |
| Player | `.Id`, `.IsLocal`, `.Food`, `.Wood`, `.Stone`, `.Gold`, `.Age` (0..3), `.AgeName` ("Dark".."Imperial"), `.Population`, `.Civ` (civ id: 1..31 game civs, 35+ mod civs), `:IsEnemy(other)`, `:Units(filter)`, `:UnitsOfType(id)` (every unit of one type; `Game.Player(0)` is Gaia) |
| `p:Units()` / `p:Units("Monk")` / `p:Units(function(u) ... end)` | units; class names: Archer, Trade, Building, Villager, Infantry, Cavalry, Siege, Monk, Transport, FishingShip, Warship, Wall, CavalryArcher, MonkWithRelic |
| Unit | `.Id`, `.X`, `.Y`, `.Type` (dat unit id), `.Class`, `.ClassName`, `.IsBuilding`, `.Built` (a finished building, not a foundation), `.Owner`, `:Delete()` (like the player's delete key: the unit dies, a building collapses into rubble), `:Remove()` (gone at once: no death animation, rubble, corpse or sound; use it to tidy the map at the start of a mode), `:MoveTo(x, y)` (walk to a map tile; works for Gaia units too) |
| `p:AddGold(n)`, `p:AddFood(n)`, `p:AddWood(n)`, `p:AddStone(n)`, `p:AddResource(res, n)`, `p:SetResource(res, n)`, `p:GetResource(res)` | read, add (or subtract), or set vanilla or custom resources by key/name or numeric id (multiplayer-safe lockstep commands) |
| `Game.Resources()` | list all custom resources declared by enabled mods (`{ id, mod, key, name, icon, start, max, show, description }`) |
| `Game.ResourceDeposit(key)` | Gaia deposit unit id for a gatherable custom resource (or `nil`) |
| `Game.GatherInfo(key)` | `{ resource, deposit, male, female }` unit/resource ids for a gatherable custom resource (or `nil`) |
| `Game.Mode()` | key (`"id"`) of the active custom lobby game mode, or `nil` for vanilla modes |
| `Game.FreeSpot(x, y [, radius])` | nearest open map tile to (x, y) within `radius` tiles (default 10, at most 24) with no tree, mine, rock, cliff or building, and open tiles around it: returns `x, y` or `nil`. Sees every object on the map. Cheap to call many times in a row: the blocked tiles are collected once per game moment, not once per call |
| `Game.UnitsFlat(players [, filter])` | fast unit list for big games: `players` is a player, a player id (0 = Gaia) or a list of them. Returns ONE table of parallel arrays `{ N, Id, Type, X, Y, Hp, Class, Owner, Building, Built }` (unit `i` is `r.Id[i]`, `r.X[i]`, ...; `Owner` is a player id), in the game's object order, **without the 2048 limit** of `p:Units()` and far cheaper. See "Fast queries and batched commands" below |
| `Game.UnitsOfTypes(players, {typeIds})`, `p:UnitsOfTypes({typeIds})` | every unit of several types in one pass over the objects (instead of one `UnitsOfType` call per type): flat arrays like `UnitsFlat` / a list of Unit tables (with `.Hp`) |
| `Game.Snapshot(players [, filter])` | the same units frozen in a search grid: `s:Count()`, `s:Nearest(x, y [, radius])` -> `id, x, y, distance, type, owner` (or `nil`), `s:InRange(x, y, radius)` -> flat arrays, `s:Flat()` |
| `Game.AttackMany(units, target)`, `Game.MoveMany(units, x, y)`, `Game.DeleteMany(units)`, `Game.RemoveMany(units)` | one command for many units (`units`: an id, a Unit or a list of them). Returns `sent, skipped` (units that are gone are skipped, no error). Attack and move orders travel in shared packets of up to 60 units |
| `p:CreateUnits(unitId, { x1, y1, x2, y2, ... } [, { Capturable = false }])` | create many units of one type; returns `sent, skipped`. Creates travel in shared packets of up to 25 units. A unit whose tile is blocked (tree, rock, cliff, building, another unit, water for a land unit, land for a ship) is put on the nearest free tile instead (also for `p:CreateUnit`), so a batch never stacks its units; this happens on every machine alike. Many units made at once play no creation sound each |
| `Game.SetModeStats(t)` | the game mode's own numbers on the end-of-game statistics screen, as an extra tab next to Timeline: `{ title = "Last Stand", columns = { "Kills", ... }, values = { [playerId] = { 12, 340, ... } }, summary = "..." }`; `nil` clears it. Call it as often as you like, the last call is shown; cleared when a new match starts. See [Mode statistics](#mode-statistics-gamesetmodestats) |
| `Game.OnConsoleCommand(name, help, fn(n))` | a console command of your mod (name up to 32 chars). The Dev console runs it with `cmd("name" [, n])` (`cmds()` lists all); `n` is an integer (0 if left out). Allowed in single player, MP rehearsal, and for the **multiplayer host with cheats on**; the command travels as a lockstep packet and `fn` runs on **every** machine in the same turn, so it may change the mode's state. Also `Game.ConsoleCommand(name [, n])` (returns `true` or `false, reason`) and `Game.ConsoleCommands()` (list of `{ Name, Help [, Mode] }`). A game mode's commands: `Game.OnConsoleCommand(name, help, fn, { mode = "last_stand" })` lists and runs the command only while that mode is played (`Game.Mode()`), so `cmds()` in another game does not show it; two modes may then use the same name |
| `Game.UnitIcon(typeId)` | the unit type's own icon from the game (the one the selection panel shows), as a PNG path you can use as `Image` (36x36; it is scaled to the element's size), or `nil` (no game running, unknown type). Made once from the player's own game files into `<game>\wololoader\cache\uniticons` and reused; nothing of the game is shipped with your mod. Units only (buildings use other icon sheets). Reading only: multiplayer safe |
| `Game.TerrainGrid()` | the map's tiles: `{ W, H, Terrain, Elevation, At }`; `Terrain` and `Elevation` are strings of `W * H` bytes, tile (x, y) at index `y * W + x + 1` (`g.Terrain:byte(i)` = terrain id: 1, 15, 22, 23, 57, 58 are water, 4 and 59 shallows, 10, 13, 17..21, 48..50, 55, 56 forest), `g.At(x, y)` returns terrain, elevation. `nil` without a map. Read once and keep it (the map does not change). Reading only: multiplayer safe. Example: `examples/NapoleonicWars/scripts/terrain.lua` (objectives only on reachable dry land) |
| `Game.StartPosition(p)` | `x, y` where the map put the player's Town Center when the game mode's `player_start` removed it (`nil` otherwise): the place to build the mode's own start. The same on every machine |
| `p.IsComputer` | `true` for a computer player |
| `p:ModifyAttribute(unitId, attr, value [, "add" | "set" | "mul"])` | change a unit type's attribute for this player, like a technology does (dat attribute ids: 0 hit points, 1 line of sight, 5 speed, 12 range, ...); existing units change too, a saved game keeps it. A game command: every machine applies it in the same turn. For a mode's own balance without touching the dat (Napoleonic Wars: longer musket range) |
| `Game.AddFormation{ name, icon, text, help, mode, condition }` | a formation of your own next to the game's formation buttons (Line, Box, Staggered, Flank) of selected military units: in the formations page (Wololoader Base "Formations tab") or after the game's buttons on the first page. `icon` and the other keys work as in `Game.AddCommand`; `Game.OnCommand(name, fn)` runs on the clicking player's machine, read `Game.Selected()` and order the units (and `Game.TagUnits` them to march in that formation). Example: Napoleonic Wars' Line, Square and Column |
| `Game.TagUnits(units, group)`, `Game.OnGroupOrder(fn(x, y, ids))` | marching groups: mark some of the **local** player's units with a group number (`0` unmarks). When the player right-clicks the ground with only marked units selected, the game does not send that move; `fn(x, y, ids)` runs on the next frame and the script moves them itself (for example as a block that keeps its formation). Any other order to marked units (attack, move onto an object) is sent as usual and reported as `fn(nil, nil, ids)`, so the script can let them go. Local (only this player's orders): the script's moves are normal commands. Example: `examples/NapoleonicWars/scripts/march.lua` |
| `Game.Scenario()`, `Game.ScenarioMod()`, `Game.IsScenario(name)`, `Game.OnScenario(name, fn)` | the running scenario's file name (`"Frontier Trial.aoe2scenario"`, `nil` outside scenarios) and the mod that ships it; see [Scenarios](#scenarios) |
| `Game.Area(x1, y1, x2, y2)`, `Game.InArea(area, x, y)`, `Game.UnitsInArea(players, area [, filter])`, `Game.CountInArea(players, area [, filter])`, `Game.OnAreaEnter(players, area, fn(id, owner, type) [, filter])` | tile rectangles (both corners included, as in the scenario editor; a plain `{x1, y1, x2, y2}` works too) and the units in them; `OnAreaEnter` checks once a second and calls `fn` for each unit that came in. See [Scripting a scenario](#scripting-a-scenario) |
| `p:LookAt(x, y)` | scrolls player `p`'s view to the tile (the game's Change View trigger effect); only `p`'s own screen moves |
| `p:SetDiplomacy(other, "Ally" \| "Neutral" \| "Enemy")` | sets `p`'s stance towards `other` (one direction, like the Change Diplomacy trigger effect; call it for both players for an alliance). A game command, multiplayer safe |
| `UI.Objective(key, text)`, `UI.CompleteObjective(key [, sound])`, `UI.RemoveObjective(key)`, `UI.ClearObjectives()` | an objectives list on screen (top left); completing one ticks it and plays the objective sound. Local drawing only |
| `Game.ModeEnemy()` | the active game mode's enemy player (`"enemy_player": true` modes), or `nil` |
| `Game.MapSize()` | side of the (square) map in tiles, from the lobby map size (`nil` if unknown) |
| `Game.OnMapClick(fn(x, y, button))` | map click event while `Game.SetMapClickCapture(true)` is active (`x`, `y` in tiles, `button` is `"left"` or `"right"`; left-button drag emits throttled clicks); returns a connection with `:Disconnect()` |
| `Game.SetMapClickCapture(on)` | when `true`, captures map clicks (and left-button drags) in the main view for `Game.OnMapClick` instead of forwarding them to the game (reset to `false` on match start / restart) |
| `Game.SetUnitControlDisabled(off)` | when `true`, disables manual right-click unit move/attack orders in the main view (reset to `false` on match start / restart) |
| `Game.Restart()` | restarts the current single-player match on a fresh random map while keeping session values; returns `true` if queued (`false` in multiplayer or when unavailable) |
| `Game.SetSession(key, value)`, `Game.GetSession(key)`, `Game.ClearSession()` | key-value store (up to 32 keys; numbers or strings, `nil` deletes a key) that survives `Game.Restart()` and is cleared automatically on a new lobby match |
| `Game.State`, `Game.StateVersion`, `Game.OnSave(fn)`, `Game.OnLoad(fn(state, version))`, `Game.IsLoadedGame()`, `Game.CanSave(v)` | script state that travels with a saved game, see [Saved games](#saved-games-gamestate-gameonsave-gameonload) |
| `p:Win([team])`, `p:Defeat()` | mark a player (`1..8`) as winner (`team = true` also awards mutual allies with allied victory) or defeated immediately via lockstep commands |
| `p:CreateUnit(unitId, x, y)` | create a unit (dat unit id, e.g. 125 Monk, 4 Archer) at tile x, y |
| `p:Research(techId)` | finish a technology instantly (skipped if already researched) |
| `p:SetAge(age)` | `0`..`3` or `"Dark"`..`"Imperial"`. Up: the age-up techs are researched. Down: the age goes back and the age-ups can be researched again; units, buildings and bonuses already unlocked stay (the game cannot undo tech effects) |
| `Game.OnStart(fn)`, `Game.OnSecond(fn)` | events; they return a connection with `:Disconnect()` |
| `Game.OnAgeUp(fn(player, ageName))`, `Game.OnUnitCreated(fn(unit))`, `Game.OnUnitDied(fn(id, player))` | checked once a second (up to 1 s late); "died" also fires when a unit is converted or deleted |
| `Game.OnResearch(fn(player, techId))`, `Game.OnBuildingDone(fn(unit))` | a technology was researched (also age-ups and free techs); a building was finished (not when its foundation is placed). Checked once a second; what a player has at the start of a game does not fire |
| `UI.Message(text, {Color=n})`, `UI.Chat(text, {From=, Color=})`, `UI.Dialog(text)` | screen output (Message color: a game palette index, default 36) |
| `local c = UI:CreateCounter(text)` | a line in the countdown area: `c:SetText(t)`, `c:Hide()`, `c:Show()`, `c:Destroy()`; several counters share the line, joined with "  \|  " |
| `UI:CreateFrame(props)`, `UI:CreateLabel(props)`, `UI:CreateButton(props)`, `UI:CreateTextBox(props)` | on-screen panels, text and buttons that do **not** pause the game (see below) |
| `UI.Ask(text)` | Yes/No dialog, returns true/false (nil in multiplayer); `UI.Ask(text, fn)` for a callback |
| `Sound.Play(name)` | `Chat`, `CantDo`, `Tribute`, `Attack`, `TownBell`, `TownRecall`, `Objective`, `Relic`, `Villager` (Town Center villager spawn sound `5353.wav`) |
| `Sound.PlayFile(path)` | play a WAV/MP3 sound file through the game's SFX channel (`path` relative to the game folder, e.g. `"resources/_common/drs/sounds/5353.wav"`); returns `true` on success |
| `Sound.PlayMusic(path or {paths} [, { Loop = true, Shuffle = false }])`, `Sound.StopMusic()` | background music (MP3 or WAV) on the game's **Music** channel, so the Music volume slider applies. One path or a list of up to 16 (a playlist: one after another, the whole list again with `Loop`, in a random order with `Shuffle`). A path is inside the mod folder (`"sounds/march.mp3"`), one of the game's files (`"resources/..."`) or a full path; missing files are left out (`false` when none is left). While it plays the game's own soundtrack is silent. A new call replaces the playlist (for example a harder list for a final wave). It stops at the start of the next match, on the statistics screen and in the main menu, together with the script's `Sound.PlayFile` sounds; `Sound.StopMusic()` during a match gives the game its soundtrack back. A game mode can declare its music in mod.json instead (`"music"`, see Custom Game Modes). Local to each player (sound only) |
| `Time.Wait(s)`, `Time.After(s, fn)`, `Time.Every(s, fn)`, `Time.Cancel(h)` | timers in game seconds: they stop while the game is paused (F3, F10 menu) and follow the game speed (`Time.Wait` only inside events/timers) |

`MOD.civs` lists the civ ids of your mod's own civilizations. Mod scripts run in every game, so a civ mod should check it, e.g. `if Game.LocalPlayer.Civ == MOD.civs[1] then ... end`.


Reading players and units never changes the game, so it is multiplayer safe. Examples: `examples/Monklanians/scripts/main.lua`, and `examples/DevPanel` (a testing panel: resources, ages, spawning, cloning, deleting).

**Building command buttons (`Game.AddCommand`).** A script can attach custom Lua command buttons to any owned, finished building — including vanilla buildings like the Market (`84`) or Town Center (`109`) — without touching `.dat` files:

```lua
Game.AddCommand({
    building = 84,           -- Market (109 = Town Center)
    button = 10,             -- 1..15 (3x5 grid); 10 is free on Market, 4 is always free on TC
    icon = "trade",          -- PNG name in <mod>/icons/commands/<name>.png, or frame number in 50721.slp (default 32)
    text = "Trade",          -- tooltip title (default = name)
    help = "Swap 100 food for 50 gold.",
    name = "Trade",          -- command name for Game.OnCommand
    civ = -1,                -- -1 = any civ (default), or a specific civ id
    condition = "Trade",     -- Game.CommandCondition name (default = name; false to disable)
    condition_action = "disable", -- "disable" (default) or "hide"
})

Game.CommandCondition("Trade", function(building)
    return building.Owner.Food >= 100
end)

Game.OnCommand("Trade", function(building)
    building.Owner:AddFood(-100)
    building.Owner:AddGold(50)
end)
```

- **Parameters**: `building` (required integer unit id), `button` (required integer `1..15`; slot `15` is available on single-page buildings unless protected), `name` (required non-empty string), `icon` (optional integer frame in `50721.slp` or string name of a PNG in `<mod>/icons/commands/<name>.png` owned by the calling mod; default `32`, unknown names log once and fall back to `32`), `text` (optional string, default `name`), `help` (optional string, default `""`), `civ` (optional integer, default `-1` for any civilization), `page` (optional integer `>= 1`, default `1`), `condition` (optional string or `false`, default `name`), `condition_action` (`"disable"` default, or `"hide"`), `shared` (optional boolean, default `false`: when `true`, allies of the building's owner who select it also see this button on the same page and can click it; they see only the shared buttons, none of the owner's own, and the handler runs on the clicking player's machine with `Game.LocalPlayer` = that player). `mode` (optional string, a game mode key: the button exists only while that game mode is played, `Game.Mode()`; use it for a mode's shop so it never shows in other games, even if the script does not remove it). Calling `Game.AddCommand` again with the same `name` from the same mod updates the button in place.
- **Removing**: `Game.RemoveCommand(name)` removes a command registered by your mod (returns `true` if removed, `false` otherwise). Commands belong to the mod that registered them and are removed automatically on mod unload, hot reload, or full script restart. Adding, updating, or removing a command mid-game refreshes an already-open building panel immediately.
- **Free slots & protected built-ins**: On the Market (`84`), `button = 10` (and `15` on a 1-page panel) is free; slots `6` and `11` hold the `"Sell"` and `"Buy"` labels and are protected. On the Town Center (`109`), `button = 4` is always free (`2, 3, 12, 13, 14` are free in normal games); `5` (Gather Point), `9` (Back to Work), `10` (Ungarrison), and `15` (Town Bell) are protected and never overwritten.
- **Multiplayer**: Clicks run `Game.OnCommand` only on the clicking player's machine. Always apply gameplay changes through lockstep game commands (`AddGold`, `CreateUnit`, `Delete`, `MoveTo`, etc.) targeting `building.Owner` / `Game.LocalPlayer` rather than mutating shared Lua state directly.

**On-screen UI.** Frames, labels and buttons are drawn over the game every frame; the game keeps running and you click them while playing. Create them once (at the top of `main.lua`) and change their properties later:

```lua
local panel = UI:CreateFrame({ Anchor = "TopRight", Position = {10, 60}, Size = {190, 70} })
local label = UI:CreateLabel({ Parent = panel, Text = "Gold: 0", Position = {0, 6}, Size = {190, 22}, Align = "Center" })
local button = UI:CreateButton({ Parent = panel, Text = "+50 gold", Position = {10, 34}, Size = {170, 28}, Hotkey = "F5" })
button:OnClick(function(b) Game.LocalPlayer:AddGold(50); b.Text = "Done!" end)
button:OnHover(function(b) b.TextColor = "#ffff00" end)
button:OnLeave(function(b) b.TextColor = "#ffffff" end)
Game.OnSecond(function() label.Text = "Gold: " .. math.floor(Game.LocalPlayer.Gold) end)
```

| Property | Value |
|---|---|
| `Text` | text (labels wrap, buttons are one centered line) |
| `Position`, `Size` | `{x, y}` / `{w, h}` in pixels; Position is measured from the `Anchor` edge inwards |
| `Anchor` | `TopLeft` (default), `Top`, `TopRight`, `Left`, `Center`, `Right`, `BottomLeft`, `Bottom`, `BottomRight`: where it sticks inside its parent (or the screen) |
| `Parent` | another element: position is relative to it, it hides and is destroyed with it |
| `Visible` | `true`/`false` (also `:Show()`, `:Hide()`) |
| `Color`, `TextColor`, `BorderColor` | `"#RRGGBB"` or `{r, g, b}`; `Color = false` / `BorderColor = false` removes the background / border |
| `Transparency` | background 0 (solid) .. 1 (invisible) |
| `Placeholder`, `MaxLength`, `Numeric` | text boxes: grey hint while empty, max characters (default 32), digits only |
| `TextSize`, `Bold`, `Align` | pixels (default 16), `true`/`false`, `Left`/`Center`/`Right` |
| `Hotkey` | `"F5"`, `"A"`.`"Z"`, `"0"`.`"9"`, `"F1"`.`"F12"`, with optional `"Ctrl+"`, `"Shift+"`, `"Alt+"` prefixes (e.g. `"Ctrl+S"`, `"Alt+F4"`); fires a click when pressed while the button is shown |
| `World` | `{x, y}`: the element sticks to that map tile and moves with the camera (centred on the tile, `Position` is an offset in pixels); hidden while the tile is outside the map view. For labels over objectives, flags and the like. `false` = normal screen element. Root elements only |
| `MinimapAt` | `{x, y}`: the element sits on the minimap at that tile (centred; `Position` = offset) |
| `Image` | path to a PNG file relative to the mod folder (e.g. `"icons/gold.png"`), or a path returned by `Game.UnitIcon`; drawn scaled into the element rect (frames and buttons; labels draw no image); buttons with both text and image show the image left of the text |

Text boxes: click to type (the game gets no keys meanwhile), Enter submits, Esc or a click elsewhere leaves; `box.Text` is the current text, `:OnChanged(fn(box, text))` fires on every edit, `:OnSubmit(fn(box, text))` on Enter, `:Focus()` puts the cursor in it.

Methods: `:OnClick(fn(element))`, `:OnHover(fn(element))`, `:OnLeave(fn(element))` (buttons and frames; each returns a connection with `:Disconnect()`, and `Time.Wait` works inside the handlers), `:SetText(t)`, `:SetPosition(x, y)`, `:SetSize(w, h)`, `:Show()`, `:Hide()`, `:Destroy()`; `.Destroyed` tells whether it is gone. Clicks on frames and buttons do not reach the game below them; labels let clicks through. The UI is hidden automatically when another screen (F10 game menu, pause dialogs) is on top of the game screen. At most 256 elements, 64 cached images. The UI is local: each player sees only what the scripts on their own machine made, and click/hover handlers run only on the clicking player's machine, so game commands sent from a handler (like `AddGold` above, before any `Time.Wait`) are always sent from that machine.

**Game commands** (`Add*`, `CreateUnit`, `Research`, `Delete`) go through the game's own command system, so in multiplayer every player sees the same result on the same turn. Every player runs the same scripts, so only one machine sends each command: the owner's machine for a human player, the lowest-numbered human player's machine for computer players and Gaia. The call returns `true` on the machine that sent it and `false` on the others; you can write `Game.Player(2):AddGold(100)` without checking `IsLocal`. Wrong arguments (unknown unit id, no game running) raise an error. At most 100 commands a second go to the game; more wait in a queue and follow on the next frames (up to 4096 waiting), so `for i = 1, 1000 do p:CreateUnit(...) end` works, it just takes 10 seconds. All players need the same Wololoader version.

### Modules: `require`

`main.lua` can load other Lua files of the same mod with `require`. Put them in the `scripts/` folder of the mod. A dot in the name is a folder:

```
scripts/main.lua               runs at start, loads the modules below
scripts/economy.lua            require("economy")
scripts/ai/economy.lua         require("ai.economy")
scripts/visual.lua             written by Scriptorium from the visual scripts; main.lua loads it with require("visual")
```

```lua
-- scripts/main.lua
local economy = require("ai.economy")
economy.start()
```

```lua
-- scripts/ai/economy.lua
local M = {}

function M.start()
    Game.OnSecond(function()
        -- ...
    end)
end

return M
```

- **Names**: 1 to 64 characters, letters, digits and `_`, with a single `.` between parts. Anything else is an error (`bad module name`): `..`, `/`, `\`, `:` (so `C:` and absolute paths), spaces, an empty name. Only the `scripts/` folder of your own mod is read; no other file of the game or of another mod can be loaded.
- **Same environment**: a module runs in the same environment as `main.lua`. Its globals, `Game`, `UI`, `Time` and `wl` are the same as in `main.lua`.
- **Runs once**: the first `require` runs the file. The returned value is kept, and the next `require` of the same name returns it without running the file again. A module that returns nothing gives `true`; one that returns `false` gives `false`. The cache lasts as long as the game runs (it is not reset when a new game starts).
- **Errors**: an error in a module is written to `wololoader.log` with the file name (`...\scripts\ai\economy.lua:3: ...`) and raised in the code that required it. A module that failed is not cached, so the next `require` runs it again.
- **Circular requires** (a module that requires itself, directly or through other modules) are an error: `circular require of 'name'`.
- **Text only**: precompiled Lua (binary chunks) is refused.
- **Budget**: the instructions of a module count against the same 10 million instruction limit as the script that required it.
- **Top level**: `Time.Wait` / `wl.wait` cannot be used while a module is being loaded (the same as at the top level of `main.lua`). Call it from a function the module defines, and run that function from an event.
- Not available: `package`, `package.loaded` and `package.path`, `dofile`, `loadfile`. A module cannot be replaced or reloaded from a script.

### Low-level `wl` API

The Scripting API above is built on these functions; they stay available.

### Sandbox

- Available: `assert, error, pcall, xpcall, select, type, tostring, tonumber, pairs, ipairs, next, rawget, rawset, rawequal, rawlen, getmetatable, setmetatable, collectgarbage`, the libraries `string`, `table`, `math`, `utf8`, `coroutine`, and `require` for the mod's own modules.
- Not available: `io`, `os`, `package`, `debug`, `dofile`, `loadfile`, `load`, `warn`, `string.dump`. Scripts cannot read or write files or run programs. Precompiled (binary) Lua is rejected.
- `require` exists, but it is the mod's own: it only loads `scripts/<name>.lua` of the same mod, with the rules in [Modules](#modules-require). The file name is checked before any path is built, so `require("../x")`, `require("/x")`, `require("C:x")` and `require("a\\b")` are refused and nothing outside `scripts/` is read.
- `collectgarbage` only accepts `"collect"`, `"count"` and `"step"`. `getmetatable("")` returns `"locked"` (the string metatable is shared by all mods and cannot be changed).
- `xpcall(f, handler, ...)` calls `handler` after `f` has failed (with the error message), not while the error is being raised, so the handler gets no traceback of `f`.
- Pattern functions (`string.find`, `match`, `gmatch`, `gsub`, and the same methods on strings) refuse a pattern that could take too long on the given text (many `*`, `-`, `+` on a long text): they raise "pattern too complex". Use plain `find(text, s, 1, true)` or simpler patterns.
- Every mod runs in its own environment: globals you assign are private to your mod, and your copies of `string`, `table`, `math` etc. are not shared with other mods.
- `print(...)` is the same as `wl.log(...)`.
- A single script run or event handler is aborted with an error after 10 million Lua instructions (so an endless loop cannot freeze the game). The count includes every coroutine the call runs, and the abort cannot be caught with `pcall`, `xpcall` or `coroutine.resume`. A `require` inside the call shares this count. The Lua state is limited to 64 MB.
- Errors never crash the game. They are written to `wololoader.log` as `[lua:<mod id>] ...` (a module's errors name the module file). A handler that raises an error is disabled (the other handlers keep running); an error in `main.lua` itself keeps the handlers registered before it.
- Log lines longer than about 250 characters are cut off. A mod writes at most 2000 log lines per game; after that its output is not logged until the next game.
- UI images (`Image`) must be files inside the mod folder: absolute paths and `..` are refused. The only exception are the unit icons `Game.UnitIcon` makes (`<game>\wololoader\cache\uniticons\<name>.png`, checked in C: that folder, a plain file name, `.png`).

### The `MOD` table

`MOD.id` (folder name), `MOD.name`, `MOD.version` (from `mod.json`, empty string if missing), `MOD.dir` (absolute mod folder).

### The `wl` API

| Function | What it does |
|---|---|
| `wl.log(...)` | Writes the arguments (tab separated, like `print`) to `wololoader.log` as `[lua:<mod id>] ...`. |
| `wl.on(event, fn)` | Registers `fn` for the event. Several handlers per event and per mod are allowed; they run in mod order, then registration order. Events with an integer argument pass it to `fn`. |
| `wl.message(text)` | Shows a short message in the game.  |
| `wl.dialog(text)` | Shows a dialog box with the text. Same fallback as `wl.message`. |
| `wl.chat(text [, sender [, player]])` | Adds a line to the in-game chat history. `sender` is the name shown before the text (default: none, a system line). `player` 1..8 uses that player's colour (default and out-of-range values: the game's neutral system colour). |
| `wl.ask(text, callback)` | Shows a Yes/No dialog and later calls `callback(true)` (Yes) or `callback(false)` (No). One dialog is open at a time, shared with `wl.dialog`; more are queued. **In multiplayer no dialog is opened**: the text appears as a notification and `callback(nil)` is called on the next frame. Always handle `nil`. |
| `wl.sound(name_or_id)` | plays a game UI sound now. Names: `chat`, `cantdo`, `tribute`, `attack`, `townbell`, `townrecall`, `objective`, `relic`; or an id 0..50 (full table in `re/research/sound_counter.md`). Only the local player hears it. |
| `wl.counter(text)` | shows one line of your own text in the game's countdown-clock area (where `Wonder: 300 Years` appears) and keeps showing it until you change it; call it again as often as you like (e.g. from `wl.every(1, ...)`) to update the text. `wl.counter(nil)` or `wl.counter("")` hides it. Text is cut to 100 characters. There is one line per game (the last panel of the game's ten timer panels): if the game itself shows ten timers at once, your line is not shown. It is cleared when a new game starts. Local to each player. |
| `wl.after(seconds, fn)` | Calls `fn()` once after `seconds` (game time). Returns a handle. |
| `wl.every(seconds, fn)` | Calls `fn()` every `seconds` (game time, minimum 0.05). Returns a handle. |
| `wl.cancel(handle)` | Cancels a timer from `wl.after` / `wl.every`. Returns `true` if it was still active. |
| `wl.wait(seconds)` | Pauses the running event handler or timer callback for `seconds` (game time) and then continues. Only works inside handlers, timer callbacks and ask callbacks (they run as coroutines); calling it at the top level of `main.lua` raises an error. Call it directly from the handler, not from your own `coroutine.create` threads. |
| `wl.version` | The Wololoader version string, for example `"0.3"`. |

### Fast queries and batched commands

For game modes with thousands of units (`p:Units()` builds a table per unit and stops at 2048 objects):

```lua
-- every unit of the players, as parallel arrays (no table per unit, no limit)
local r = Game.UnitsFlat(Game.Players())
for i = 1, r.N do
  if r.Hp[i] < 10 and not r.Building[i] then print(r.Id[i], r.Type[i], r.X[i], r.Y[i], r.Owner[i]) end
end

-- filters: a class name, or a table
Game.UnitsFlat(1, "Villager")
Game.UnitsFlat({ 1, 2 }, { Buildings = true })              -- only buildings (false: no buildings)
Game.UnitsFlat(0, { Types = { 59, 66, 102 } })              -- only these unit types
Game.UnitsFlat(1, { ExceptTypes = { 837, 274 }, Class = "Infantry" })
Game.UnitsFlat(1, { All = true })     -- also objects the game keeps apart (flags, map revealers)
Game.UnitsFlat(2, { Alive = true })   -- leave out units that are dying or lie dead (hp 0)
Game.UnitsOfTypes(0, { 59, 66, 102 }) -- = UnitsFlat with Types and All

-- "what is near?": freeze the targets once, then ask as often as needed
local targets = Game.Snapshot(Game.Players(), { ExceptTypes = { 837, 274 } })
local horde = Game.UnitsOfTypes(enemy, HORDE_TYPES)
for i = 1, horde.N do
  local id, x, y, dist = targets:Nearest(horde.X[i], horde.Y[i], 7)   -- nil: nothing within 7 tiles
  if id then Game.AttackMany(horde.Id[i], id) end
end

-- many units, one order
Game.AttackMany(horde.Id, castleId)        --> sent, skipped
Game.MoveMany({ 1203, 1204, 1207 }, 60, 60)
enemy:CreateUnits(74, { 10.5, 10.5, 11.5, 10.5, 12.5, 10.5 })
```

- The arrays are in the game's object order (per player, in the order of `players`), the same on every machine at the same game time. `Nearest` picks the earlier unit when two are equally far. A snapshot does not follow the game: make a new one each time you look (it costs about as much as one `UnitsFlat`).
- `Hp` is the current hit points. `Built` is true for a finished building. `Class` is the class number (see the unit class table); a filter takes the name or the number.
- Batching also happens on its own: `unit:Attack(t)`, `unit:MoveTo(x, y)` and `p:CreateUnit(...)` calls made in the same moment share packets (attack: same target; move: same point; creates: one after another for the same player). 1000 creates are 40 packets instead of 1000. Units that died before the order runs are dropped from it; every unit of a shared order walks on its own (no formation).
- Commands are sent on the next frame, at most 100 packets a second. In multiplayer they wait until 3 s after the start of the match (earlier ones were lost) and all players execute them on the same turn.
- The polled events (`Game.OnUnitCreated`, `OnUnitDied`, `OnBuildingDone`) compare unit ids in C and only build tables for units that changed; they also see every unit now (no 2048 limit). They cost nothing when no script uses them.

### Mode statistics (`Game.SetModeStats`)

A game mode can add its own table to the game's end-of-game statistics screen (the one with the Score, Military, Economy, Technology, Society and Timeline tabs). It shows up as an extra tab to the right of **Timeline**, drawn with the game's own tab art and fonts. Clicking it shows one row per player (the same rows, names and team shields as the game's tabs) with the mode's columns; the `summary` line is shown under the table.

```lua
Game.SetModeStats({
    title = "Last Stand",                          -- tab and table title
    columns = { "Kills", "Points earned", "Items" }, -- up to 8 column names
    values = {                                     -- per player id (1..8): numbers or short strings
        [1] = { 12, 340, 3 },
        [2] = { 7, 120, "-" },
    },
    summary = "Survived 14 rounds",                -- optional
})
Game.SetModeStats(nil)                             -- no tab
```

- Call it whenever the numbers change (once a second, or at the end of the match): the last call before the statistics screen opens is shown. A new match clears it.
- Numbers: whole numbers as they are, others with one decimal. Booleans show as Yes / No. Strings are cut to 31 bytes (cells), 47 (column names), 63 (title) and 255 (summary); new lines become spaces.
- Players without a row in `values` get empty cells. Cells beyond the named columns are ignored; without `columns`, the widest row decides how many (unnamed) columns are shown.
- Every machine runs the same script, so in multiplayer every player sees the same table. It sends no game commands and never changes the game.
- Without a call (or after `nil`) the statistics screen stays exactly as the game made it.

### Saved games (`Game.State`, `Game.OnSave`, `Game.OnLoad`)

Everything a script keeps in Lua variables is gone when a player saves the match and loads it later:
the game saves its own world (units, resources, techs), not the scripts. `Game.State` is the part of
a mod's script state that travels with the saved game (Wololoader 0.7.5+).

| API | What it does |
|---|---|
| `Game.State` | this mod's table that is written into the saved game. A fresh `{}` at every match start; the saved table again when a saved game is loaded (before `Game.OnStart`). You may replace it (`Game.State = { ... }`). |
| `Game.StateVersion` | integer >= 0 (default `1`), saved with `Game.State` and given to `Game.OnLoad`: raise it when the layout of your state changes and convert old states there |
| `Game.OnSave(fn())` | called just before the game writes a saved game: copy what you need into `Game.State` |
| `Game.OnLoad(fn(state, version))` | called after `Game.OnStart` when a saved game was loaded: `state` is `Game.State`, `version` the saved `Game.StateVersion`, or `nil` when the save holds nothing of this mod (saved without it, or by an older Wololoader) |
| `Game.IsLoadedGame()` | `true` in a match that was loaded from a saved game |
| `Game.CanSave(value)` | `true, bytes` or `false, reason`: the same check `Game.State` gets when the game is saved |

```lua
local score, raid_ends_at, hero_id = 0, nil, nil
Game.StateVersion = 2
Game.OnStart(function()
    if Game.IsLoadedGame() then return end      -- Game.OnLoad below continues a loaded game
    score, raid_ends_at = 0, Game.Time + 180    -- times as game time: they stay right in a saved game
end)
Game.OnSave(function()
    Game.State.score = score
    Game.State.raid_ends_at = raid_ends_at
    Game.State.hero_id = hero_id                -- units and players by Id, never the object
end)
Game.OnLoad(function(st, version)
    if not version then return end              -- an old save: rebuild from the map instead
    if version < 2 then st.score = (st.points or 0) * 10 end   -- migrate an older layout
    score, raid_ends_at = st.score, st.raid_ends_at
    hero_id = st.hero_id
    -- rebuild what is not data: labels, counters, timers (Time.After(raid_ends_at - Game.Time, ...))
end)
```

Order on a loaded game: `Game.State` is restored, then `Game.OnStart` handlers run (`Game.IsLoadedGame()` is
`true`), then `Game.OnLoad` handlers, all before the first `Game.OnSecond` and the first timer. On a new
match `Game.OnLoad` is not called.

What can be saved: `nil`, booleans, numbers (integers stay integers, floats keep every bit), strings (any
bytes) and tables of them, nested up to 64 levels. A table used in two places stays one table after
loading, and cycles (`t.self = t`) are kept. Keys must be strings, numbers or booleans. Refused, with a
message that names the place (`Game.State.units[3].owner: a table with a metatable ... save its Id
instead`): functions, coroutines, userdata (`Game.Snapshot` results), tables with a metatable (`Unit`,
`Player` and UI objects) and tables as keys. At most 1 MB per mod (encoded). A mod whose state cannot be
saved gets a notification and is left out; the other mods are still saved, and the game's own save is
never affected.

Not saved: `wl.after` / `wl.every` / `Time` timers, waiting coroutines, UI elements, music,
`Game.TagUnits` marks, console commands and Lua-side caches. Keep deadlines as game times
(`Game.Time` continues in a loaded game) and make timers, labels and marks again in `Game.OnLoad`. The
mode's mod.json `"music"` starts again by itself.

How it is stored: the state block (all mods, with each mod's id, version and `StateVersion`, plus a
checksum) is appended to the saved game file itself (`.aoe2spgame`, `.aoe2mpgame`), after the game's
own compressed data, which the game reads up to its end and no further. So it travels with the file
(rename, copy, overwrite), the game and other tools read the file as before, and a saved game loaded
without Wololoader just plays without the mod state. A saved game made before 0.7.5 loads with
`version == nil` in `Game.OnLoad`. A state block whose game time does not match the loaded game (another
file) or whose checksum is wrong is ignored (logged). A mod that is not enabled any more keeps nothing;
a newer mod version gets the old state with its old `StateVersion`.

Multiplayer: every machine writes its own copy of the save at the same game moment, with the state its
own scripts have, and restores it from its own copy, so the state is the same everywhere as long as the
scripts keep their state from shared game data and game time (the rule for multiplayer scripts anyway).
Keep machine-local things (the local player's UI, its selection groups) separate from the mode's shared
state. Recorded games (`.aoe2record`) are not touched; a replay starts at time 0 and gets no state.

### Timers, waiting and multiplayer

- Timers and `wl.wait` use **game time**: they stop while the game is paused (F3, F10 menu) and follow the game speed. They are driven from the game screen's per-frame update.
- All timers, waiting coroutines and open questions are dropped when a new game starts or the game screen goes away. Create them from `game_start` (or later), not at the top level of `main.lua`.
- An error in a timer callback or in a coroutine after a `wl.wait` is logged and ends only that call (a repeating timer keeps running). The 10 million instruction limit applies to every resume separately. At most 64 timers, 64 waiting coroutines and 16 open questions per game.
- **Multiplayer**: dialogs that pause or block the game are never shown (`wl.dialog` and `wl.ask` become notification lines, see above). Timers run on each player's machine separately; to change the game, use the game commands of the Scripting API (`AddGold`, `CreateUnit`, ...), which are sent from one machine only and arrive for everyone on the same turn.

### Events

| Event | Argument | Status |
|---|---|---|
| `game_start` | none | fired when a game starts (`Game.OnStart`) |
| `every_second` | none | fired once per game second (`Game.OnSecond`) |
| `game_save` | none | the game is writing a saved game (`Game.OnSave`) |
| `game_load` | `StateVersion` (-1 = none) | after `game_start` of a loaded game (`Game.OnLoad`) |
| `game_end` | none | planned, not fired yet |

## Custom taunts

Put sound files in a `taunts/` folder of your mod, named like the game's own taunts: the number, a space, a name, `.mp3` (for example `taunts/43 wololo again.mp3`). Typing `43` in chat then plays it. The game ships taunts 1 to 42; chat accepts numbers up to 256. A file with the same number and name as a game taunt (for example `30 wololo.mp3`) replaces it. Taunts are sent as chat text, so they do not change the game data, but other players only hear the sound if they have the mod too. Mod taunts also show in the in-game taunt list (F11).

## Dev Panel and console

Wololoader includes an in-game **Dev Panel** and standalone **Lua console** as part of `mods/WololoaderBase` (can be disabled via `"dev_panel": false` in `WololoaderBase/mod.json`).

- **Toggle**: click the **DEV** button (top-left) or press `Ctrl+Shift+D` for the Dev Panel. Press `Ctrl+Shift+C` or click the **Console** button in the Dev Panel to toggle the Lua console window (`Esc` closes it).
- **Actions**: add/reset resources, change age, research economy/blacksmith techs, spawn 1–1000 units, clone/delete selected units, and kill/raze enemies. Actions use the multiplayer-safe command path (`gamecmd.c`).
- **Lua console**: opens as a dark, slightly transparent panel docked on the right side of the screen (40% width, between the top resource bar and bottom command panel, adapting to resolution and window resizes) and automatically focuses the bottom input line without leaking typed keys to the game. Press `Enter` to run expressions or statements (auto-returns expressions; `= expr` is also supported). Use the mouse wheel, `PageUp`/`PageDown`, or `^`/`v` to scroll, `Up`/`Down` for command history, and `Clr` or `clear()` to clear. Built-in helpers: `help()` (prints the grouped `Game`, `Player`, `Unit`, `UI`, and `Events` API), shortcuts `me` (`Game.LocalPlayer`), `sel` (`Game.Selected()`), and `players` (`Game.Players()`), pretty-printing of tables (one level deep with keys) and `Player`/`Unit` objects, and `print(...)` to console output. Runs in a dedicated sandboxed environment with the same instruction/memory limits as mod scripts (no `io`, `os`, or bytecode loading).
- **Multiplayer rule**: in single player the Dev Panel and console are always available. In multiplayer (`Game:IsMultiplayer()`), they are disabled unless cheats are enabled in the match settings (`Game:CheatsEnabled()`), enforced in both Lua and C.

## Per-Civilization Victory Sound (`victory_sound`)

A custom civilization JSON can specify an optional `"victory_sound"` identity key pointing to an `.mp3` or `.wav` file inside your mod folder (for example `"victory_sound": "sounds/victory.mp3"`). You can also set it in Scriptorium under the civilization editor's **Theme Audio** section.

- When a match ends and the **local player** has won, Wololoader plays that civilization's `victory_sound` on the music channel instead of the game's default victory music (`won1.mp3` / `won2.mp3`).
- If the local player lost, or if their civilization has no `victory_sound` (or the file is missing/unreadable), vanilla victory/defeat music plays as usual.

---

## Custom Units (`custom_units`)

Any civilization JSON (including `"extend"` mods) can define an optional `"custom_units"` array to add brand-new trainable units. Each entry allocates a deterministic unit slot in the `1224..1400` `RESERVED` pool (right after `unique_unit` slots), assigns string IDs in `strings.txt`, and enables the unit **only** for that civilization at the chosen age.

```json
"custom_units": [
  {
    "id": "forest_tracker",
    "name": "Forest Tracker",
    "copy_from": 4,
    "help": "Light woodland bowman with extra speed and sight.",
    "cost": { "wood": 25, "gold": 40 },
    "hit_points": 35,
    "attack": 5,
    "armor": { "melee": 0, "pierce": 1 },
    "speed": 1.05,
    "line_of_sight": 7,
    "available_in_age": 1,
    "icon": 15000,
    "graphics": {
      "standing": 15010,
      "walking": 15011,
      "attack": { "slp": 15012, "frames": 10 },
      "dying": 15013
    },
    "trained_at": {
      "building": 87,
      "page": 1,
      "button": 6
    }
  }
]
```

### Supported Keys

| Key | Required | Description |
|---|---|---|
| `id` | **Yes** | Short unique string key within this civilization (1–64 chars). |
| `name` | **Yes** | Display name (also truncated to 30 ASCII chars for the internal dat name). |
| `copy_from` | **Yes** | Template unit ID (must be a trainable unit, type `70`). |
| `help` | No | Tooltip description (defaults to `name`). |
| `cost` | No | Object with any 1–3 of `food`, `wood`, `stone`, `gold` (`0..32767`). Preserves population cost when using up to 2 resources. |
| `hit_points` | No | Maximum HP (integer). |
| `attack` | No | Base attack damage (integer `0..32767`, updates `displayed_attack` and primary melee/pierce attack). |
| `armor` | No | Integer for melee armor, or `{"melee": n, "pierce": n}`. |
| `pierce_armor` | No | Pierce armor (integer `0..32767`). |
| `range` | No | Sets both `max_range` and `displayed_range`. |
| `speed` | No | Movement speed in tiles/sec. |
| `line_of_sight` | No | Fog-of-war vision radius. |
| `train_time` | No | Training duration in seconds. |
| `units` | No | Advanced field overrides using the same dat field names as top-level `units` (applied before convenience stat keys). |
| `graphics` | No | Custom animation SLPs (`standing`, `standing2`, `walking`, `running`, `attack`, `dying`, `decay`) in `<mod>/resources/_common/drs/graphics/<slp>.slp`. |
| `icon` | No | Vanilla unit icon frame index (`0..999` in `50730.slp`) or name/number of a 1-frame SLP in `<mod>/icons/units/<name>.slp` (merged into `50730.slp` starting at frame 249). |
| `available_in_age` | No | Age when the unit unlocks: `0` Dark (default), `1` Feudal, `2` Castle, `3` Imperial. |
| `trained_at` | No | `{ "building": <unit_id or "unique_building">, "page": n, "button": 1..14 }` — registers a train button in the building's command panel via `commands.txt`. |

---

## Quick-Testing a Civilization (`Test it` / `autostart.json`)

Scriptorium includes a **Test it** button on each civilization row and in the civilization editor header to drop you straight into a single-player Random Map match with your civilization, skipping all menus.

- **How it works**: Scriptorium saves any pending edits, enables the mod if it was disabled, writes `<game>/wololoader/autostart.json`, and launches AoE2 HD via Steam (`steam://rungameid/221380`) if it is not already running. If the game is already running in a match, return to the Main Menu — Wololoader polls `autostart.json` while the Main Menu is active (~0.5 s), deletes the file immediately, configures single-player `GameSettings`, and launches the match automatically.
- **Match options popover** (caret button next to **Test it**): choose map (`Arabia`, `Arena`, `Black Forest`, `Islands`, etc.), map size (`tiny`..`giant`), AI count (`0..7`), AI civilization (`random`, `mirror`, or any vanilla civ), difficulty (`easiest`..`hardest`), starting resources (`standard`, `low`, `medium`, `high`), reveal map, and cheats enabled. Defaults are **Arabia, Tiny, 1 Easiest AI, Standard resources, cheats on**, remembered in `localStorage`.
- **Manual use**: you can also write `<game>/wololoader/autostart.json` by hand:

```json
{
  "civ": 35,
  "map": "Arabia",
  "size": "tiny",
  "ai": 1,
  "ai_civ": "random",
  "difficulty": "easiest",
  "resources": "standard",
  "reveal_map": false,
  "cheats": true
}
```

`"scenario": "MyMod/Arena"` starts a scenario of a mod instead of a random map (see [Scenarios](#scenarios)); the scenario then decides map, players and civs.

*(Never runs in Vanilla Mode or in multiplayer.)*

---

## Multiplayer rehearsal (testing alone)

Create an empty file `wololoader/mp_rehearsal.txt` in the game folder and restart: the main menu label ends with "MP rehearsal". A single-player game then takes Wololoader's multiplayer code paths, so a game mode can be checked without a second player:

- the lobby applies a mode's rules the way a multiplayer host does (one locked team, the `enemy_player` computer slot, the mode's map and size, hidden map controls), and `Game.ModeEnemy()` is read from the lobby settings;
- script commands wait the first 3 seconds of a match and are spread out, as in multiplayer;
- `Game.IsMultiplayer()` returns `true`, so scripts take their multiplayer branches (hot reload and the Dev Panel follow the multiplayer rules: cheats only).

The game itself stays single player (nothing goes over a network), so it does not replace a real match: it catches errors in your mode's multiplayer logic. Delete the file to turn it off.

**Match Host alone**: in the rehearsal, a file `wololoader/mp_rehearsal_host.txt` holding a pack code or the text of a `.wlpack` file is a pretend host's mod list. **Mods** > **Install Pack** then offers it as "rehearsal host list" with the lobby's rules (equal versions, other mods switched off), so the Match Host screen can be tried without a second player.

## Hot Reload (Lua scripts)

Wololoader automatically watches `<mod>/scripts/*.lua` (including subfolders) for every enabled mod while a game is running (checked about once per second with a 250 ms debounce so half-written saves are not loaded):

- **Clean per-mod reset**: Only the changed mod is unloaded and re-run in a fresh sandbox with a cleared `require` cache. Everything that mod registered is removed first: event handlers (`Game.On*`, `wl.on`), `Game.AddCommand` buttons, `Game.CommandCondition`, timers (`Time.After`/`Every`), waiting coroutines and `UI.Ask` callbacks, UI elements (frames, labels, buttons, text boxes, hotkeys), and counters. Other mods are untouched.
- **Mid-game `Game.OnStart`**: When a mod reloads while a match is already in progress, its `Game.OnStart` handlers run again right after `main.lua` succeeds so match-start timers and UI setup work without restarting the match.
- **Errors**: On a syntax or runtime error, the mod stays unloaded, the full error is written to `wololoader.log`, and a short in-game notification (`Reload failed: <mod>: <error>`) is shown; on success, `Reloaded <mod>` is shown.
- **Manual reload**: Run `reload("<mod>")` or `reload()` (all changed mods) in the Dev Console, or call `wl.reload("<mod>")` / `wl.reload()` from Lua.
- **Multiplayer**: Both automatic and manual hot reloads are disabled in multiplayer unless cheats are enabled.

---

## In-Game Mod Hub

You can browse, install, update, and uninstall community mods directly inside Age of Empires II HD without opening Scriptorium:

1. From the Main Menu, open **Mods** and click **Mod Hub** in the top-right corner. (The Mod Hub button is hidden in the multiplayer lobby read-only view.)
2. Browse the paged mod list (icon, name, version, author, and Installed/Update badge). Select any mod to view its description, size, tags, and dependencies.
3. Click **Install** or **Update** to download and verify the archive (SHA-256, size, and safe ZIP checks run in a background thread with live progress in the status line; dependencies are installed first). Click **Uninstall** to move a Hub-installed mod to `wololoader/trash/`.
4. Click **Refresh** to reload the remote index, or **Back** to return to the **Mods** screen (which rescans installed mods and hot-reloads changes when returning to the Main Menu).

---

## Mod Packs

A mod pack is a name and a list of Mod Hub mods, so a group of friends gets the same mods with one action.

**Making one**: in Scriptorium open the **Mod Packs** tab, tick the mods, name the pack and press **Copy code** (a short text to paste into a chat), **Download .wlpack** (a file to send) or **Save to my game**. In the game, **Mods** > **Install Pack** > **Copy My Mods** copies a pack code of the mods you have switched on.

**Installing one**: copy the code (or put the `.wlpack` file into `<game>/wololoader/packs/`), open **Mods** and press **Install Pack**. The screen lists what is missing, too old or switched off; **Install Pack** downloads the missing mods from the Mod Hub and switches the pack's mods on. Your other mods are not touched. Mods the Mod Hub does not have are named, not skipped: ask who made the pack for them. With several packs (clipboard and files) the arrows at the top right switch between them; **Refresh** reads the clipboard and the folder again.

**The `.wlpack` file** is JSON:

```json
{
  "wlpack": 1,
  "name": "Friday night",
  "mods": [
    { "id": "LastStand", "version": "2.5" },
    { "id": "MerchantCaravans" }
  ]
}
```

- `id`: the mod's folder name (its Mod Hub id). At most 64 mods.
- `version` (optional): the lowest version that will do. A player with an older copy gets the Mod Hub's version; without `version` any installed copy is fine. A plain string (`"LastStand"`) may be written instead of the object.

**The share code** is the same list as one line of text, `1|<name>|<id>:<version>:<flags>|<id>...` (flags: `h` = on the Mod Hub, `x` = switched off; empty fields at the end are left out), written as `WLP1.<base64url of that text>.<4 hex check digits>`. White space inside a code is ignored and it may sit inside other text. The lobby host's mod list (see [Match Host](#match-host-the-same-mods-as-the-lobby-host)) is this same text, compared strictly (equal versions, other mods off). The code lives in `wololoader/src/modlist.c` and is shared by the game and Scriptorium (`POST /api/pack/encode`, `/decode`, `/save`).

---

## Main-Menu Mod Hot Reload (Level 2)

Wololoader applies content-mod changes **without restarting the game** whenever you are at the Main Menu (outside any match, editor, or lobby):

- **Automatic trigger**: Leaving the in-game **Mods** screen (or returning from **Mod Hub** and clicking **Back**) automatically detects enabled/disabled mods, Hub installs/updates/uninstalls, and external edits made in Scriptorium or directly on disk.
- **Manual trigger**: Click **Reload Mods** in the top-right corner of the **Mods** screen, or run `reload_mods()` in the Dev Console / `wl.reload_mods()` from Lua (only permitted at the Main Menu when no match or lobby is active).
- **What reloads live**:
  - `.dat` data changes (units, techs, effects, bonuses, custom civilizations) — rebuilt into `wololoader/cache/empires2_x2_p1.dat`, with cached `GameDataSet` CRC32 invalidated so multiplayer lobby checks use the new `.dat`.
  - Custom civilizations (added, removed, or modified) — reconciled in the game's civ registry (`DlcPackage`, `Civilization` registry, and unique-tech table); persistent Profile `GameSettings` slots referencing a disabled custom civ are reset to **Random**.
  - Custom strings, descriptions, history entries, selection/victory sounds, interface art, merged icon sheets (`50721`, `50705..50708`, `50730`), RMS/AI/taunt directory listings, and asset overrides.
  - DRS packages (`graphics`, `sounds`, `terrain`, and `interface` when brand-new filenames are added/removed).
  - All Lua mod scripts (full runtime restart) and the multiplayer content checksum (`[WL]` lobby tag).
- **What still requires a restart**:
  - **Vanilla Mode** (on/off).
  - **Wololoader Base** binary engine patches applied at startup (`popcap_1000`, `selection_250`, `borderless`, `formations_tab`). When any of these change, Wololoader reports `Restart required for: ...` on the Mods screen and Main Menu label.
- **Error recovery**: If a mod fails validation during reload, Wololoader logs the error, clears the broken cache so the game stays playable with the original `.dat`, and shows the error on the Mods screen.

---

## Custom Resources

Mods can declare any number of custom resources (assigned deterministic numeric IDs from `211` up to `32766`) that work natively with unit/building/tech costs, refunds, tech effects, savegames, Lua scripts, tooltips, and the top HUD bar.

### 1. Declaring resources in `mod.json`

Add a `"resources"` array to `mod.json` (no civilization JSON is required):

```json
{
  "name": "Faith and Relics",
  "version": "1.0",
  "author": "Wololoader",
  "resources": [
    {
      "id": "faith",
      "name": "Faith",
      "icon": "icons/faith.png",
      "start": 0,
      "max": 0,
      "show": true,
      "description": "Generated by Monks (+1 per Monk every 10 seconds)."
    }
  ]
}
```

| Field | Default | Meaning |
|---|---|---|
| `id` | *(required)* | Short key (no `:`, tab, or newline; must not conflict with `food`/`wood`/`stone`/`gold` or numbers). |
| `name` | `id` | Display name shown in tooltips, `"Not enough <Name>."` messages, and the `"Show all"` panel. |
| `icon` | `""` | PNG path relative to the mod folder (e.g. `icons/faith.png`, drawn at 16x16 in the top bar and 18x18 in the panel). |
| `start` | `0` | Starting amount given to every civilization (including Gaia). |
| `max` | `0` | Optional cap (`0` = no cap). Enforced deterministically on additions and `SetResource`. |
| `show` | `true` | Whether to show the resource inline in the top resource bar (`false` keeps it in the `"Show all"` panel only). |
| `hidden` | `false` | When `true`, hides the resource completely from the top bar, `+N` badge, and `"Show all"` panel (useful for internal / save-game state resources). |
| `game_mode` | `""` | Optional custom game mode `id` (e.g. `"last_stand"`). When set, the resource is only shown in the HUD during that game mode. |
| `description` | `""` | Optional tooltip text when hovering the resource in the top bar. |
| `gather` | *(none)* | Optional object making the resource gatherable from Gaia map deposits by villagers; see [Gatherable custom resources](#gatherable-custom-resources). |

IDs are assigned deterministically in sorted enabled-mod folder order, then declaration order, starting at `211`. The builder grows `civ.resources` identically on every civilization and writes `wololoader/cache/resources.txt` for the DLL.

#### Gatherable custom resources

Add an optional `"gather"` object inside a resource entry in `mod.json` to have the builder generate a Gaia map deposit and matching male/female villager miner units:

```json
{
  "id": "crystal",
  "name": "Crystal",
  "icon": "icons/crystal.png",
  "start": 0,
  "show": true,
  "gather": {
    "deposit_name": "Crystal Deposit",
    "amount": 800,
    "copy_from": 66,
    "miner_name": "Crystal Miner",
    "work_rate": 0.45,
    "carry": 10,
    "drop_sites": [109, 584],
    "minimap_color": 92,
    "deposit_slp": 90001,
    "carry_male_slp": 90002,
    "carry_female_slp": 90003
  }
}
```

| Field | Default | Meaning |
|---|---|---|
| `deposit_name` | `"<name> Deposit"` | Display and internal name of the Gaia deposit unit (1–128 chars, no tab/newline). |
| `amount` | template's amount (`800` for Gold Mine `66`) | Starting resource amount stored in each deposit (`1..65535`). |
| `copy_from` | `66` (Gold Mine) | Gaia deposit template unit ID to clone (e.g. `66` Gold Mine, `102` Stone Mine, `59` Forage Bush). Presence/absence per civ mirrors the template. |
| `miner_name` | `"<name> Miner"` | Display and internal name of the male/female villager task-swap miners (1–128 chars, no tab/newline). |
| `work_rate` | template's (`0.38`) | Gathering speed (`> 0` and `<= 1000`). |
| `carry` | template's (`10`) | Villager carry capacity (`resource_capacity`, integer `1..32767`). |
| `drop_sites` | `[109, 584]` (TC, Mining Camp) | List of 1 or 2 building unit IDs where villagers drop off the resource (e.g. `[109, 584]`, `[109, 68]`, or `[109]`). |
| `minimap_color` | template's (`65`) | Optional palette index (`0..255`) for the deposit's minimap dot. |
| `deposit_slp` | template's SLP (`2561`) | Optional custom SLP ID (`<mod>/resources/_common/drs/graphics/<id>.slp`) for the deposit's standing graphic. |
| `carry_male_slp` | template's SLP (`2117`) | Optional custom SLP ID for the male miner's carrying animation. |
| `carry_female_slp` | template's SLP (`2218`) | Optional custom SLP ID for the female miner's carrying animation. |

For each gatherable resource, the builder deterministically allocates 3 `RESERVED` unit slots right after `unique_unit` and `custom_units` (`deposit`, `male miner`, `female miner`), clones the deposit in Gaia (`civ 0`) with `resource_storages[0]` set to the custom resource ID, clones the Gold Miner pair (`579`/`581`) in every civ with villagers with their Gather task (`type 5`) retargeted to the new deposit and custom resource (`resource_productivity_multiplier = -1`), and writes `key<TAB>resource_id<TAB>deposit_id<TAB>male_id<TAB>female_id` to `wololoader/cache/gather.txt`. See `wololoader/examples/CrystalMines/` for a complete example mod (including `scripts/main.lua` spawning deposits near each player's Town Center).

At runtime Wololoader also:
- **Unit info panel**: draws the resource's PNG icon and remaining/carried integer amount in the bottom-left unit panel when a custom deposit or a villager carrying that resource is selected (matching vanilla gold/stone placement).
- **Random Map Scripts (RMS)**: appends `#const WL_DEPOSIT_<KEY> <deposit_id>` (with `<KEY>` uppercased) to a cached copy of `random_map.def` (`gamedata_x2` and `gamedata_x1`), so any `.rms` script can spawn deposits with `create_object WL_DEPOSIT_CRYSTAL` without hardcoding dynamic unit IDs.
- **Lua helpers**: `Game.ResourceDeposit(key)` returns the deposit unit ID (or `nil`), and `Game.GatherInfo(key)` returns `{ resource = ..., deposit = ..., male = ..., female = ... }` (or `nil`).

### 2. Using custom resources in Civ JSON

Custom resources can be referenced by key (`"faith"`), qualified key (`"FaithAndRelics:faith"`), or numeric ID (`211`) in:

- **Starting resources**: `"resources": { "faith": 50 }`
- **Unit, building, and tech costs** (in `units.<id>.cost`, `custom_units[].cost`, `unique_unit.units.cost`, `unique_unit.elite_cost`, `unique_building.units.cost`, `unique_building.commands[].research.cost`):
  - Array form: `"cost": [ { "resource": "food", "amount": 50 }, { "resource": "faith", "amount": 25 } ]` (optional `"enabled": 0` for non-consumed prerequisites on units)
  - Object form: `"cost": { "food": 50, "faith": 25 }`
- **Effects** (`effects`, `team_bonus_effects`, research `effects`): `"a"` (or `"resource"`) accepts keys, e.g. `{ "type": 1, "resource": "faith", "b": 1, "d": 25 }`.

Command panel and Tech Tree `<cost>` tooltips expand custom costs automatically (e.g. `Cost: 50 Food, 25 Faith`), and missing-resource clicks show `"Not enough <Name>."`.

### 3. Lua API & HUD

- `p:GetResource("faith")` — returns the player's current amount (accepts keys, vanilla names, or numeric IDs).
- `p:AddResource("faith", 10)` / `p:SetResource("faith", 100)` — multiplayer-safe lockstep game commands (12-byte marked `0x05` packets with `int16` resource ID).
- `Game.Resources()` — returns an array of `{ id, mod, key, name, icon, start, max, show, description }`.
- `Game.ResourceDeposit(key)` — returns the Gaia deposit unit ID for a gatherable custom resource (or `nil`).
- `Game.GatherInfo(key)` — returns `{ resource, deposit, male, female }` for a gatherable custom resource (or `nil`).
- **HUD**: Visible custom resources are drawn in the top bar right of the vanilla resources using the game's font and colours. When they do not all fit (or hidden resources exist), a `"+N"` / `"All"` button opens a scrollable panel listing every custom resource (closed by clicking the button again, clicking `X`, or pressing `Esc`).

See `wololoader/examples/FaithAndRelics/` for a complete working example.

---

## Custom Game Modes

Mods can add custom game modes directly to the lobby **Game Mode** dropdown (alongside Random Map, Regicide, Death Match, etc.). Wololoader relocates the game's 12-slot `GameMode` table to a 64-slot table (custom IDs `12..63`, assigned deterministically in sorted enabled-mod folder order then declaration order). Custom modes behave like Random Map by default (standard map generation, starting resources, victory dropdown, savegames, and native multiplayer packet `0x5a` sync), while your Lua script implements the mode's rules.

### 1. Declaring game modes in `mod.json`

Add a `"game_modes"` array to `mod.json`:

```json
{
  "name": "Last Town Standing",
  "version": "1.0",
  "author": "Wololoader",
  "game_modes": [
    {
      "id": "last_town_standing",
      "name": "Last Town Standing",
      "description": "Protect your Town Centers! Lose all of them and you are defeated at once.",
      "script_event": true
    }
  ]
}
```

| Field | Default | Meaning |
|---|---|---|
| `id` | *(required)* | Unique mode key returned by `Game.Mode()` in Lua (e.g. `"battle_royale"`). |
| `name` | `id` | Display name shown in the lobby Game Mode dropdown, Objectives dialog, and Mods screen. |
| `description` | `""` | Hover tooltip shown in the lobby Game Mode dropdown. |
| `script_event` | `true` | Marks the mode as script-driven (check `Game.Mode()` in `Game.OnStart`). |
| `teams` | `""` | `"all"`: every player, computer players included, is put on one locked team at start (single player). |
| `map` | *(none)* | The mode's own random map: `{ "script": "resources/_common/random-map-scripts/MyMap.rms", "base": "arena", "min_size": "medium", "lock": true }`. In a single-player lobby the mode selects it as the Custom map and keeps it selected (picking another map snaps back). If `"lock": true` (or top-level `"map_lock": true`), Map Style and Location are hidden in the single-player lobby, and if `"min_size"` is set, Map Size is also hidden and locked to that size. If the script is not found in the lobby list, `base` (`arabia`, `fortress`, `arena` or `nomad`) is used and its script is served from the mod. In a multiplayer lobby the host picks the map by hand. Example: `examples/LastStand`. |
| `default_visibility` | *(none)* | `"normal"` (fog of war), `"explored"` or `"all"`: the lobby's Reveal Map is set to it when the mode is picked (single player and the multiplayer host); players can still change it. |
| `enemy_player` | `false` | `true`: at start (single player) one more computer player is added on its own team as the mode's enemy; Lua gets it with `Game.ModeEnemy()`. It is not defeated while it owns nothing, so the script can spawn its waves for it. It cannot resign either (its resign command is ignored on every machine). Needs a free player slot (else `Game.ModeEnemy()` is `nil`). |
| `player_start` | `"default"` | What every player keeps of the start the random map gives it: `"default"` (Town Center, villagers, scout), `"no_town_center"` (only the Town Center and its parts are removed), `"nothing"` (everything is removed), or a list of unit ids to remove (`[83, 293, 448]` = villagers and scout; a Town Center id removes the whole Town Center). Wololoader removes them at game start, before the first frame and without any death animation (no collapsing building, rubble or corpses), on every machine alike (no command is sent, so nothing is late in multiplayer). A loaded savegame is not touched. Clash of Empires and Napoleonic Wars use `"nothing"`; `Game.StartPosition(p)` tells the script where the removed Town Center stood. |
| `enemy_start` | like `player_start` | The same for the mode's enemy (`enemy_player`): `false` (or `"nothing"`) = the enemy starts with nothing (Last Stand), `true` / `"default"` keeps its start, and the other values of `player_start` work too. Left out, the enemy follows `player_start`. |
| `reveal_map` | `false` | `true`: the match starts with the map fully visible (lobby Reveal Map = All Visible, no fog of war). Clash of Empires uses it. |
| `player_count` | `0` | `2`..`8`: forces the exact player count in a single-player lobby (`0` keeps the lobby setting). With `player_count: 2` and `"enemy_player": true`, Player 1 is locked on Team 1 and Player 2 on Team 2 as `Game.ModeEnemy()`. When `player_count` is `2`..`8`, `teams: "all"` is not applied. |
| `music` | *(none)* | The mode's own music, played on the Music channel from the start of each of its matches (also a loaded one) and stopped at the statistics screen and in the menu; the game's soundtrack is silent meanwhile. `"sounds/music/march.mp3"`, a list `["a.mp3", "b.mp3"]`, or `{ "tracks": [...], "shuffle": false, "setting": "music" }`: the tracks play one after another and the list starts again; `shuffle` plays them in a random order; `setting` names a bool setting of the mod that switches the music off. Paths are inside the mod (up to 12 tracks; MP3 or WAV). Scriptorium's game mode editor has a **Music** tab for it (tracks copied to `sounds/music/`, order, shuffle, on/off setting, credits in `sounds/music/CREDITS.txt`). Scripts can change it during a match with `Sound.PlayMusic({...})`. Examples: Clash of Empires, Napoleonic Wars |
| `no_auto_defeat` | `false` | `true`: ignores the engine's automatic defeat check (e.g. when a player has no starting village or loses all units) until the match is won; Lua `p:Defeat()` still works. |
| `defeat_grace` | `0` | Seconds (1..120) after the start during which the engine's automatic defeat is ignored. For a mode that builds its start with script commands (`player_start`: `"nothing"`): in multiplayer those commands wait the first seconds of the match, and without a grace the engine finds no units and defeats every player at once ("Game over"). Later the engine's defeat works as usual; the clock is the match clock, the same on every machine. |

*(Custom game modes are loaded at startup before the game initializes its mode table; toggling a mod that adds game modes requires restarting the game. If a player disables a mode mod whose ID was saved in their profile or a savegame, Wololoader automatically falls back to Random Map.)*

**A mode's own map.** Napoleonic Wars (`examples/NapoleonicWars`) ships its map as a random map script, `resources/_common/random-map-scripts/NapoleonicField.rms` (rivers from a water base with player lands, shallow fords from connections, hills, few woods, Gaia villages), and selects it with `"map": { "script": ..., "lock": true }`. A random map script is generated by the game from the match's map seed, so every machine of a multiplayer match gets the same map without any script work; a Lua-built map would have to send every terrain change as a command. The script places only a Town Center per player; `"player_start": "nothing"` removes it before the first frame and the mode builds its camp at `Game.StartPosition(p)`. In a multiplayer lobby the host picks the map by hand, so the mode works on other maps too.

### 2. Scripting mode rules in Lua

Check `Game.Mode()` inside `Game.OnStart`, and use `p:Defeat()` / `p:Win([team])` to end players or matches deterministically in both single-player and multiplayer:

```lua
local active = false
Game.OnStart(function()
    active = (Game.Mode() == "last_town_standing")
end)
```

See `wololoader/examples/LastTownStanding/` for a complete working example.

---

## Scenarios

A mod can ship scenarios: put the files in its `scenarios` folder.

```
<game>/wololoader/mods/MyMod/
├── mod.json
├── scenarios/
│   └── Frontier Trial.aoe2scenario   # .scx, .scx2 and .scn work too
└── scripts/main.lua                  # optional: objectives for it
```

- **Where it shows up**: while the mod is on, the scenario is listed under **Single Player > Standard Game > Game: Scenario...** and in the **Map Editor > Edit Scenario** list, like the game's own scenarios (they live in `<game>/resources/_common/scenario/`). Switch the mod off and it is gone. Nothing is copied into the game folder. The Mods screen shows "N scenarios" for the mod.
- **Mod civilizations** can play in a scenario: the editor lists them (Players). A scenario stores the civ number the game gave the civ at start (35, 36, ... in the order of the enabled mods), so players need the same mods on, in the same order.
- **Script**: the scenario editor's Script page writes `scripts/scenarios/<name>.lua` (required from `main.lua`) with a starter that fits the scenario, and puts areas, points and object ids picked on the map into it.
- **Making one in Scriptorium**: Scenarios page > **New scenario**, or **Edit** on a scenario of the mod. The editor shows the map as the game does and sets players (civilization, colour, age, resources, diplomacy) and the texts (instructions, hints, history, victory and defeat), paints terrain and hills, places units, buildings, resources and trees, and makes the game's own triggers and victory settings; **Test in game** starts it.
- **Making one**: build it with the game's own Scenario Editor (Map Editor > Create Scenario) and save it; the game writes `<game>/resources/_common/scenario/<name>.aoe2scenario`. Move that file into your mod's `scenarios` folder.
- **Names**: the file name is what players see and what scripts test, so make it unique (for example start it with your mod's name). If two mods ship the same name, the mod later in the list wins (the log says so). A file of the same name in the game's own scenario folder always wins: editing a mod scenario in the Map Editor and saving it writes a copy into the game folder, and that copy is what then loads, until you move it back into the mod.
- **Multiplayer**: every player needs the same mods (the lobby check compares them), so everyone has the file.

### Campaigns

A mod can ship campaigns: put `.aoe2campaign` files in its `campaigns` folder (Scriptorium's **Campaigns** builder on the Scenarios page makes them from the mod's scenarios).

```
MyMod/
├── campaigns/
│   ├── Frontier Saga.aoe2campaign    # the scenarios, copied in, in order
│   ├── Frontier Saga.json            # optional map screen: chapter names, positions, mouse-over texts
│   └── Frontier Saga.wlcamp          # Scriptorium's project file (the game ignores it)
```

- **Where it shows up**: Single Player > Campaign Menu > **Community Campaigns**, while the mod is on. Winning a chapter opens the next; the game keeps the progress in the player's profile.
- **Map screen** (`<name>.json`, the game's own format, see `resources/_packages/custom-campaign-fallback/map_screen_data_info.md`): `ButtonPlacementInfo` sets each chapter's name, position (top-left of the button, in pixels of a 1366 x 768 screen) and mouse-over text. The picture keys of that file (`BackgroundImageFileName` and the button images) are not used by HD 5.8 for these campaigns: the game keeps its parchment map.
- A campaign holds copies of its scenarios: change a scenario, then save the campaign again in Scriptorium to update it.

### Scripting a scenario

Mod scripts run in every game, so check which scenario is running:

| Name | What it is |
|---|---|
| `Game.Scenario()` | file name of the running scenario (`"Frontier Trial.aoe2scenario"`), or `nil` (random map, other modes). Also for the game's own scenarios |
| `Game.ScenarioMod()` | folder name of the mod that ships it, or `nil` |
| `Game.IsScenario(name)` | `true` when the running scenario is `name` (case does not matter, the extension may be left out) |
| `Game.OnScenario(name, fn)` | `fn()` at the start of every match of that scenario (after `Game.OnStart` handlers registered before it) |

Register your handlers once, at the top of `main.lua`, and switch them on in `Game.OnScenario`; handlers registered inside it would be added again in every match:

```lua
local active, counter = false, nil
Game.OnStart(function() active = false end)
Game.OnScenario("Frontier Trial", function()
    active = true
    counter = UI:CreateCounter("Villagers: 0 / 15")
    UI.Message("Grow your village to 15 villagers.")
end)
Game.OnSecond(function()
    if not active then return end
    local me = Game.Player(1)
    local n = #me:Units("Villager")
    counter:SetText("Villagers: " .. n .. " / 15")
    if n >= 15 then active = false; me:Win() end
end)
```

Scenario helpers (areas, objectives, camera, diplomacy):

```lua
local FORD = Game.Area(24, 62, 32, 68)        -- Scriptorium's scenario editor: Script > Insert area
Game.OnScenario("Frontier Trial", function()
    UI.Objective("ford", "Bring an army to the ford")
    UI.Objective("tc", "Destroy the enemy Town Center")
end)
Game.OnAreaEnter(1, FORD, function(id, owner, unitType)
    if not Game.IsScenario("Frontier Trial") then return end
    UI.CompleteObjective("ford")
    Game.Player(1):LookAt(90, 60)                -- show the player the next goal
    Game.Player(3):SetDiplomacy(1, "Ally")       -- a neutral player joins you
    Game.Player(1):SetDiplomacy(3, "Ally")
end)
```

Objectives use the usual tools: `UI.Message`, `UI:CreateCounter`, `Sound.Play("Objective")`, `Game.OnSecond`, `Game.OnUnitDied`, `Time.After`, and `p:Win([team])` / `p:Defeat()` to end the match. A large scenario script can live in its own module (`scripts/scenarios/frontier.lua`, loaded with `require("scenarios.frontier")`). The scenario's own triggers from the Scenario Editor keep working next to the script.

Multiplayer: every machine runs the same script and `Game.Scenario()` is the same everywhere (it comes from the lobby settings), so decisions made from game state are the same on every machine; `Win`, `Defeat`, `Add*` and `CreateUnit` are lockstep commands that only one machine sends. Keep `UI.Ask` and button handlers (local to one player) out of the scenario's rules.

Complete example: `wololoader/examples/ScenarioExample/` (villagers, Feudal Age, hold out 10 minutes, defeat when the Town Center falls). It ships no scenario file; `scenarios/HOW_TO.txt` says how to make the "Frontier Trial" it expects.

### Testing quickly

`<game>/wololoader/autostart.json` starts a scenario straight from the main menu (single player):

```json
{ "scenario": "ScenarioExample/Frontier Trial", "auto_launch": true }
```

`"Mod/Name"` or just `"Name"`; the extension may be left out (`.aoe2scenario` is tried first). The game shows the scenario's instructions screen first; press OK.
