# Scriptorium v2 — web UI architecture and API contract

v1 (Win32 controls) looked dated. v2 keeps the C backend (catalog.c, modio.c,
sc_zlib.c, ../src/datbuild.c, ../src/json.c) and replaces the Win32 UI with an
HTML/CSS/JS front end shown in an app-mode browser window ("Electron-like" but
using the browser already installed, so the exe stays small and fast).

## Process

`Scriptorium.exe [--game "<dir>"] [--port N] [--no-window] [--selftest]`

1. Find the game dir (exe in `<game>\wololoader\`, or `--game`).
2. Load the catalog once (kept in memory).
3. Start an HTTP/1.1 server (Winsock, single thread is fine) bound to
   **127.0.0.1 only**, port `--port` or a free one (bind port 0, read it back).
   A random 32-hex token is generated at start; every `/api/*` request must
   carry header `X-Scriptorium-Token: <token>` (the page gets it from the URL
   `http://127.0.0.1:PORT/#token=...`). Requests without it get 403. Reject
   requests whose `Host` is not `127.0.0.1:PORT` (DNS rebinding).
4. Open the app window (unless `--no-window`):
   - Windows: first found of Edge (`%ProgramFiles(x86)%\Microsoft\Edge\Application\msedge.exe`,
     `%ProgramFiles%\...`), Chrome (`%ProgramFiles%\Google\Chrome\Application\chrome.exe`,
     `%LocalAppData%\Google\Chrome\Application\chrome.exe`) with
     `--app=URL --user-data-dir=%LOCALAPPDATA%\Scriptorium\browser --window-size=1280,820`;
     else `ShellExecute(URL)` (normal browser tab).
   - Under Wine (detect: `GetProcAddress(GetModuleHandle("ntdll"),"wine_get_version")`):
     run `start /unix <browser> --app=URL --user-data-dir=<home>/.cache/scriptorium-browser --window-size=1280,820`
     trying `/usr/bin/google-chrome-stable`, `/usr/bin/google-chrome`, `/usr/bin/chromium`,
     `/usr/bin/chromium-browser`, `/usr/bin/brave-browser`, `/usr/bin/microsoft-edge`
     (check existence through `Z:` path); else `winebrowser URL`.
     (`<home>`: from env `WINEHOMEDIR` -> unix path, or `HOME` if set, else `/tmp`.)
5. Lifetime: the page POSTs `/api/ping` every 2 s. If no ping for 15 s after the
   first one, the server exits (window closed). Also exits on `POST /api/quit`.
6. Static files (index.html, app.css, app.js and assets under `ui/`) are
   **embedded in the exe** (Makefile generates `build/ui_files.h` with `xxd -i`
   or a small script) and served with correct Content-Type. No external CDNs:
   everything works offline.

## JSON API (all bodies UTF-8 JSON; errors -> HTTP 4xx/5xx `{ "error": "message" }`)

| Method + path | Body | Response |
|---|---|---|
| `GET /api/info` | | `{ "game_dir", "mods_dir", "version": "2.0" }` |
| `GET /api/catalog` | | `{ "civs":[{id,name}], "units":[{id,type,class,icon,size:[x,y],hidden,graphic,internal,name}], "techs":[{id,icon,internal,name}], "terrains":[{id,enabled,draw_as,colors:[3],tree,tree_density,name,texture}], "stats":[{field,label}] }` (icon = dat icon_id, -1 if unknown; size = size_radius in tiles; hidden = hide_in_editor; graphic = standing graphic; terrains: every slot of the dat terrain block, texture = stem of `_common/terrain/textures/<stem>_00_color.png`, tree = first terrain unit, -1 if none) (stats = SC_STAT_FIELD/LABEL order) |
| `GET /api/stats?civ=C&unit=U` | | `{ "<field>": number, ... }` only fields the unit has; 404 if none |
| `GET /api/mods[?all=1]` | | `[{ "folder", "name", "version", "author", "enabled": bool, "description", "game_modes": n, "resources": n, "settings": n (lengths of those mod.json lists), "has_scripts" (scripts/main.lua exists), "has_taunts" (taunts/), "has_files" (resources/), "civs": ["file.json", ...], "has_icon": bool, "modified": unix seconds of the last change to mod.json or civs/ (0 = unknown) }]`. A mod whose mod.json does not parse is listed as `{ "folder", "name": folder, "enabled": false, "civs": [], "broken": "<parser message>" }` (it cannot be opened; the UI shows the message and an Open folder button). WololoaderBase (Wololoader's own feature switches) is left out unless `all=1`. |
| `GET /api/scenarios?folder=F[&game=1]` | | `{ "mod": [{ name, size, modified }], "game"?: [...] }`: scenario files (`.aoe2scenario .scx .scx2 .scn`) in `<mod>/scenarios` and, with `game=1`, in `<game>/resources/_common/scenario` (read only; at most 2000). Names must be ASCII letters, digits, space and `. _ - ( ) ' , ! +`, max 120, no device names; others are left out |
| `POST /api/scenarios/import` | `{ folder, name, overwrite? }` | copies the game's `resources/_common/scenario/<name>` into `<mod>/scenarios/` (the game's file is not changed); 409 when the mod has that name and `overwrite` is not true |
| `POST /api/scenarios/rename` | `{ folder, from, to }` | renames a file in `<mod>/scenarios` (409 when `to` exists) |
| `POST /api/scenarios/remove` | `{ folder, name }` | moves the file to `<mod>/.trash/` (never deletes); the editor's sidecar `<name>.wl.json` moves with it (also on rename) |
| `GET /api/scenario-file?folder=F&name=N[&game=1][&part=meta]` | | raw bytes of `<mod>/scenarios/N` (scenario editor, `ui/scnformat.js`); `game=1` reads `<game>/resources/_common/scenario/N` instead (read only); `part=meta` is the editor's sidecar `<mod>/scenarios/N.wl.json`. N follows the `/api/scenarios` name rule |
| `PUT /api/scenario-file?folder=F&name=N[&part=meta]` | raw bytes | atomic write into `<mod>/scenarios/` (created when missing), max 20 MB |
| `GET /api/mod-civs` | | `[{ id, base, name, mod }]`: custom civilizations (35+) from `<game>/wololoader/cache/civs.txt` (as the game numbered them at its last start; `[]` before that) |
| `GET /api/campaigns?folder=F` | | `{ "campaigns": [{ name, size, modified }] }`: `.aoe2campaign` files in `<mod>/campaigns` (the DLL serves that folder as `resources/_common/campaign`) |
| `GET/PUT /api/campaign-file?folder=F&path=P` | raw bytes (PUT) | a file under `<mod>/campaigns`: P is `Name.ext` or `Dir/Name.ext` (scenario name characters), ext `.aoe2campaign .json .wlcamp .png .jpg .jpeg`; PUT is atomic and makes the folder |
| `POST /api/campaigns/remove` | `{ folder, name }` | moves `<stem>.aoe2campaign`, `<stem>.json` and `<stem>.wlcamp` to `<mod>/.trash/` |
| `POST /api/testit` | `{ "mod", "civ": "<file.json>" \| "<civ name>" \| id, "game_mode"?: "<mod.json mode id>" \| 0..11, "map", "size", "ai", "ai_civ", "difficulty", "resources", "reveal_map", "cheats", "scenario"?: "<file in <mod>/scenarios, extension optional>", "launch"?: bool }` | switches the mod on, writes `<game>/wololoader/autostart.json` and starts the game through Steam unless it runs (`"launch": false` only writes the file). `game_mode` is passed to autostart.json when it is a number 0..11 or a key of letters, digits and `_`. `scenario` is written as `"<mod>/<file>"` only when that file is in the mod's `scenarios` folder (else 404). Response `{ ok, civ_id, mod_was_enabled, game_running, launched, civ_name, status, message }` |
| `GET /api/mod/<folder>` (the folder is %-encoded by the UI and decoded by the server, so folders with spaces work since 0.7.5) | | `{ "folder", "mod": <mod.json object as-is>, "civs": { "<file.json>": <civ object as-is> } }` |
| `PUT /api/mod/<folder>` | `{ "mod": {...}, "civs": { "<file>": {...} }, "deleted_civs": ["<file>"] }` | `{ "ok": true }` — each object is re-serialized pretty (2 spaces, key order kept) and written atomically; deleted civ files removed. File names must match `^[A-Za-z0-9_\-]+\.json$`, folder `^[A-Za-z0-9_\- ]+$` (reject `..`, slashes). |
| `POST /api/mods` | `{ "name": "My Mod" }` | `{ "folder" }` — creates `mods/<Folder>/mod.json` (`name`, `version` "0.1", `author` "", `description` "") and `civs/`. Folder = name with unsafe chars removed; 409 if exists. |
| `POST /api/validate` | same as PUT body + `"folder"` | `{ "ok": bool, "error": "...", "civs_built": n }` — writes the given state to a temp mods dir containing only this mod, runs `wl_dat_build` to a temp out dir, cleans up. Never touches the real mod. |
| `GET /api/icon/<folder>` | | the mod's `icon.png` (image/png) or 404. Needs the token header, so the UI fetches it and shows a blob URL (an `<img src>` cannot send the header) |
| `GET /api/icon-library`, `GET /api/icon-library/<category>/<id>.png` | | the built-in icon library (embedded in the exe from `scriptorium/icon_library`): catalog `[{id,name,category,tags,svg,png}]` (`png` = `<category>/<id>.png`, 64x64) and the PNGs (image/png). Needs the token header. The UI (`iconlib.js`) copies a chosen PNG into the mod with `PUT /api/file`. |
| `POST /api/upload?folder=F&name=N` | raw bytes | `{ "file": "N" }` — copies a sound / slp / icon into the mod folder (N: safe file name, max 20 MB) |
| `POST /api/open-folder` | `{ "folder"?: "F" }` | opens the mods dir or that mod's dir (shell.c logic: winebrowser under Wine) |
| `GET /api/game-file?path=P` | | the game's file `resources/P` (`.slp .bina .mp3 .wav .png` only; P relative, forward slashes, no `..`, no drive letters; 404 if missing) |
| `GET /api/game-list?dir=D` | | `{ "files": [{name, size}], "truncated": bool }` (allowed extensions only, max 20000 entries) |
| `GET /api/unit-anims?unit=U[&civ=C]` | | `{ "unit", "civ", "anims": { "standing" \| "standing2" \| "dying" \| "decay" \| "walking" \| "running" \| "attack": <graphic> \| null } }` (Sprite Studio; civ default 0 = Gaia; the names are the civ json `"graphics"` keys). `<graphic>` = `{ id, name, slp, frames, angles, mirror, stored_angles, slp_frames, frame_rate, replay_delay, layer }`; `stored_angles` = directions in the SLP (`angles / 2 + 1` when `mirror` != 0), `slp_frames` = `frames * stored_angles` |
| `GET /api/graphic?id=G`, `GET /api/graphic?slp=S` | | one `<graphic>`, or every graphic that draws SLP S (`[]` when none) |
| `GET /api/mod-tree?folder=F` | | `[{ "path": "taunts/43 x.mp3", "size": n }]` every file of the mod folder, below it too ("/" separators, max 4000 files, 6 folder levels). Hidden names, `civs/` and `mod.json` are left out. |
| `GET /api/files?folder=F&dir=D` | | the file names directly in `D` (folders left out) |
| `GET /api/file?folder=F&path=P`, `PUT` (raw bytes body), `DELETE` | | one file of the mod folder. P: relative, `/` between 1..6 segments of `[A-Za-z0-9_.- ]`, no `..`. Not `mod.json` and not `civs/` (those go through `PUT /api/mod/<folder>`). Max 20 MB. |
| `POST /api/pack/encode` | a `.wlpack` object `{ "wlpack": 1, "name", "mods": [{ "id", "version"? }] }` | `{ "code": "WLP1....", "text": "<the .wlpack file's text>", "pack": {...} }` (made by `src/modlist.c`, the code the game reads packs with; 400 with the reason when the pack is not valid) |
| `POST /api/pack/decode` | `{ "text": "<share code or .wlpack text>" }` | same as encode |
| `POST /api/pack/save` | a `.wlpack` object | `{ "ok": true, "file": "<name>.wlpack", "dir" }` written to `<game>/wololoader/packs/` (file name = pack name, unsafe characters replaced) |
| `POST /api/pack/open-folder` | | opens `<game>/wololoader/packs` |
| `POST /api/ping`, `POST /api/quit` | | `{ "ok": true }` |

Mod/civ json keys: see SPEC.md "Mod format". The front end edits these objects
directly and must keep keys it does not know.

## Front end (0.7.5)

Files: `index.html`; `app.js` (home, mod list, New mod wizard, save / check / revert, the
`window.Scriptorium` bridge); `sections.js` (editor nav and pages, `window.ModSections`);
`basic.js` (civilization elements); `graph.js` (visual scripts); `studio.js` (Overview page,
Test in game dialog, undo/redo of mod.json + civs, Find palette Ctrl+K, shortcuts);
`hub.js`, `packs.js`, `slpviewer.js`, `slpcreator.js`, `iconlib.js`; `spritecodec.js` (SLP 2.0N codec with
outline commands, palette mapping, dithering, shadows, GIF decoder; tested by `tools/test_spritecodec.js`) and
`spritestudio.js` / `.css` (Sprite Studio, a full-window workspace like the scenario editor). CSS: `app.css`, `graph.css`,
`basic.css`, ... `theme.css`, `workspace.css`, then `studio.css` last: it sets the design tokens
(parchment pages, dark wood frame, gold/brown) and the fonts Cinzel and EB Garamond
(`ui/fonts/*.woff2`, Latin subsets made with pyftsubset from `art/fonts`, SIL OFL, licence files
beside them). Textures are SVG noise in CSS; no game art is needed for the look.

Keyboard: Ctrl+S save, Ctrl+K find, Ctrl+Z / Ctrl+Y undo / redo (outside text boxes), Alt+1..9
pages of the mod, ? shortcuts.

## Front end, first design (v2, kept for reference; ui/index.html, ui/app.css, ui/app.js — vanilla JS, no build step)

Modern, friendly, AoE2-flavoured: warm dark wood sidebar, parchment content
cards, gold accents, rounded corners, soft shadows, smooth hover/transition,
serif headings (`"Cinzel", "Trajan Pro", Georgia, serif` — local fonts only),
clean sans body text. Responsive down to 1000 px wide. Keyboard: Ctrl+S save.

- **Sidebar**: app title "Scriptorium", search box, mod cards (icon or initial
  letter badge, name, version, enabled dot), "+ New mod", "Open mods folder".
- **Mod header**: name, version, author, enabled toggle switch, Save (primary),
  Validate, Revert; "unsaved" badge when the state differs from the loaded one
  (compare JSON, so loading never marks it dirty).
- **Tabs**: Overview (mod.json fields + civ cards + "New civilization"),
  then per selected civ: Identity, Bonuses, Units, Tech tree (as in SPEC.md, but
  modern widgets):
  - Identity: name, dat_name (auto, ASCII, max 19), base civ select with names,
    description editor with live preview (`<b>..<b>` bold, `\n` lines) and
    "Generate from bonuses", AI names as removable chips, sound / interface art
    file pickers (upload).
  - Bonuses: preset cards with a toggle and a number input each (SPEC.md list),
    plus an "Advanced effects" table with type as a named select
    (0 Set attribute, 1 Resource, 2 Enable unit, 3 Upgrade unit, 4 Add attribute,
    5 Multiply attribute, 6 Multiply resource, 101 Tech cost, 102 Disable tech,
    103 Tech time) and team-bonus switch per row.
  - Units: searchable virtualised list (1389 units: only render visible rows)
    with name, internal name, id; detail panel with each stat as a number input,
    the base civ's original value shown, changed values highlighted, reset per
    field / per unit; "modified only" filter.
  - Tech tree: searchable lists of techs and units with a 3-state segmented
    control (Base / Enabled / Disabled); unique techs as two searchable selects.
- Toasts for save / validate results; confirm dialogs for delete and for
  leaving unsaved changes. All text English.
