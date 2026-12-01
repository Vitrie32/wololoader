# Wololoader — AoE2 HD reverse engineering notes

Target: `AoK HD.exe` (HD 5.8, source branch `age2hd_archive_5.7_with_hotfix`, 32-bit, ImageBase `0x400000`).
Game runs under Wine/Proton (logs show `Z:\run\media\...`).

## Tools
- Ghidra 12.2: `~/tools/ghidra_12.2_PUBLIC` (`JAVA_HOME=/usr/lib/jvm/java-21-openjdk`)
- Project: `~/tools/ghidra_projects/AoE2HD`
- Pseudo-C dump: `re/out/decompiled.c` (15,465 functions), function list `re/out/functions.tsv`
- Scripts: `re/scripts/` (ExportAll, VtableDump, SymFind)
- Ghidra's RTTI analysis didn't convert class names to symbols. vtables extracted from raw RTTI (`re/scripts/rtti.py`).
- Compiler: `i686-w64-mingw32-g++` installed, so proxy DLL can be built here.

## Dat loading
| Address | What |
|---|---|
| `0x72ee50` | `loadDatFile()`: World/GameData loader. `this[0x57]` = civilization count read from dat, `this[0x56]` = civilization array. Each civilization read via `FUN_0084add0`. |
| `0x72ee50` caller | `decompiled.c` line ~506351 |

Result: **Civilization count is read dynamically from dat file.** Adding a new civilization on the dat side is possible.

## Hard-coded civilization lists (main obstacle)
- `0x5ca530`: `CivType` reflection enum. Order is: GAIA, BRITON … VIETNAMESE (0x1f), **NULL_CIV, RANDOM_CIV, SPECTATOR_CIV, MIRROR_RANDOM_CIV**.
  So civilization number 32 conflicts with `NULL_CIV`. For new civilizations, either make room at the end of the enum or remap special values.
- `0x4f5960`: switch for AI script symbols (`BRITON-CIV`…`VIETNAMESE-CIV`). Unrecognized civilization id is silently skipped here, so it doesn't crash but AI `civ-selected` checks don't recognize the new civilization.
- Classes: `Civilization`, `DlcPackageCivilization`, `LimitedCivPool`, `CivilizationMode`.
- To do: list of all places comparing against `0x1f`/`0x20` constants (civilization selection screen, tech tree, name/icon tables).

## Game's own mod system
- `0x7cd3b0`: `ModManager` Step 2, scans local mod folders (each folder `0x38` byte record, package object `0x440` bytes).
- `NOMODS` command line flag exists.
- Logs: `Logs/<date>/Mod.txt`, `mod-status.txt`.
- Source files: `modmanager.cpp`, `modpackage.cpp`, `gamedataset.cpp`.

## Main menu (for Wololoader label)
- `MainMenuScreen` vtable: `0x9d66a8` (59 slots)
- Constructor: `0x6e0c30` (loads `ui\main-menu\default` layout, source `mainmenuscreen.cpp`)
- To do: find text label creation call in constructor. This way "Wololoader vX — N mods loaded" label can be added to bottom-left using the same method. If this doesn't work, backup plan is d3d9 `EndScene` overlay.

## Proposed Wololoader architecture
1. **Proxy DLL** (e.g. `version.dll`; requires `WINEDLLOVERRIDES="version=n,b"` in Wine). Loads without touching the game and scans `wololoader/mods/*` folder.
2. **Data patching:** Each mod carries a small JSON/patch file. Applied to original dat before game starts and creates merged dat (dat format according to genieutils structure).
3. **Code patching:** Hooks for `CivType` limit, civilization selection list, AI symbols and name/icon tables.
4. **Main menu label:** Hook to `MainMenuScreen` constructor.

## Main menu label (verified: static analysis, not run)
- Main menu layout comes from JSON (`resources/_common/textures/ui/main-menu/default/main-menu.json`), but there's no free label in JSON. Texts are `TextPanel` objects created in code (vftable `0x9b28a4`, size `0x210`, ctor `0x492c80`).
- **Label creator `0x48ff40`**: `__thiscall`, ecx = screen (MainMenuScreen), 12 stack arguments, `ret 0x30`, returns TextPanel*. Arguments: `parent(=screen), const char* text, x, y, w, h, Font ref_ptr[4]*, f24, f28, f2c, strId(-1 = plain text), f34`.
- Example call in ctor `0x6e19b7` (x=375 y=720 w=250 h=20, font id 0xa, flags 1,0,0,-1,0); others `0x6e1ddf`, `0x6e1ec2`.
- Font array: `0x472500(thiscall, ecx=ref_ptr[4], int fontId)` ret 4 (ctor uses 0xa and 1).
- Panel adds itself to parent in base ctor `0x482b10` (`0x4836b0`). No need to do anything extra afterwards.
- Coordinates are "reference" units; `0x491190` multiplies by screen scale (`screen+0xc0/+0x130`, `+0xc4/+0x134`) to pixels. Reference size = window's `GetClientRect` size when screen is created (`0x456060`), at screen+0x130/+0x134. Label history: 0.7.2 bottom-left (x=10, y=ref_h-28) overlapped the Exit button (main-menu.json button 7: 174,631 230x137); 0.7.3 on the empty small sign top right of background.jpg (843..1052, 77..114) collided with game text in the user's Steam-online setup (the ctor's sign panel 0x6e1ddf at 782,20 344x36 gets text from 0x6eb650). Since 0.7.4: our own plaque ui\menu_plaque.png (200x50 DrawablePanel) at 392,664 (scaled by ref size) with two labels on it; free cobblestones above the version text (0x6e19b7, 375,720 250x20). Other ctor text panel: 0x6e1ec2 (690,660 450x120 copyright). A 0x48ff40 label shows one line only ('\n' does not break).
- Change text later: `vtbl[54]` (+0xd8) = `0x497040(this, const char*, 12 byte empty vector)` ret 0x10. Empty vector = 3 zero dwords (`0x48ff40` calls it this way too).
- Hook: `MainMenuScreen::ctor 0x6e0c30` (`__thiscall(this, a, b)`, `ret 8`, returns this). First 5 bytes `55 8b ec 6a ff` (no relocation needed). Object 0x5f4 bytes, always created with `(0,0)` arguments.
- Backup plan: `TDrawSystem*` global `0xad20b4`, D3D9 device = `*(IDirect3DDevice9**)(TDrawSystem+0x48)` (`CreateDevice` call `0x453c10`, EndScene call in `0x4548b0`/`0x455940` at vtbl+0xa8). IDirect3D9 = `TDrawSystem+0x44` / `0xad20a8`.

## Main menu sign (0.7.5, verified in the hidden game 2026-11-30)
- Main menu buttons: `ref_ptr` at `screen + id*0xc + 0x298`, the panel pointer is its first dword (`+0`); class vtable `0x9b1534`. Exit = id 6 (`screen+0x2e0`). Panel pixel rect at `+0xb8/+0xbc/+0xc0/+0xc4`: Exit read `174,631 230x137` at 1366x768, exactly its main-menu.json ButtonRect, so json -> pixel transform can be derived from it (menu.c `menu_transform`).
- `MainMenuScreen` vtable `0x9d66a8` slots 27/28 = `0x4907c0` / `0x490800` (same as ScreenPanel `0x9b24ac`, read from .rdata): menu.c hooks them for the sign's click and hover (return 1 from mouse down = the game's panels do not get the click).
- DrawablePanel picture size: neither fit mode `{1,1,1}` nor `{3,1,1}` (set with drawable vtbl[3] before the panel ctor) changed the drawn size: a 500x276 PNG in a 250x138 panel was drawn at 500x276. Pictures must be scaled to the pixel size first (menu.c uses `wl_image_scaled`, WIC).
- Hidden game: the game keeps a 1366x768 back buffer on a 1024x768 Xvfb, with `WINE_FULLSCREEN_FAKE_CURRENT_RES`, and after resizing its window, so a real 4:3 layout was not seen; the sign only uses the Exit button's rect, so it follows whatever the game does.

## Main menu label — verified in-game (2026-11-14)
Just calling `0x48ff40` is not enough, label stays invisible. Need the same sequence as in constructor:
1. `screen->0x48d390(&pair, &pair)` (ret 8); `pair = {*(0xada500), *(0xada504)}`, at runtime `00000000 00bf0000`
2. `screen->0x48d3c0(0)` (ret 4)
3. Create panel with `0x48ff40(...)`
4. `screen->0x48d550(panel)` (ret 4); panel `+0x144` and `+0x15c` values set to 2 (visible state)
On 1366x768 screen `ref` and `cur` are the same. Label at position `(10, ref_h-28, 360, 20)`, font 0xa. Implementation in `wololoader/src/menu.c`.

## Civ limits (2nd round, verified)
Summary: Civilizations are no longer a fixed array, but in a **runtime registry** (global `std::map<int,Civilization*>` @ `0xaf25ec`). Main obstacle is special values (RANDOM=32...) conflicting with 32+ ids and a few `1..31` range checks.

### Special civ values (verified, from `0x5ca530` pushes)
`NULL_CIV=-1 (0xFFFFFFFF)`, `RANDOM_CIV=0x20`, `SPECTATOR_CIV=0x21`, `MIRROR_RANDOM_CIV=0x22`. (Previous note said NULL=32, incorrect.)
- `CivilizationMode` (4 elements, `DAT_00af28c0`, static init `0x41e0f0`): mode0 = specific (value 0), mode1 = random `push 0x20` @0x41e21b (text 0x281e), mode2 = spectator `0x21` @0x41e2b2 (0x281d), mode3 = mirror `0x22` @0x41e349 (0x281c). `0x59df50(idx)` reads this table (idx<4).
- `0x607490` `CivChoice::setFromInt(int)`: `cmp edi,0x20/0x21/0x22` @0x6074c9/0x607540/0x607586; other values mode0 + `map.find(id)`, if not found defaults to Briton(1). Callers send constants: `push 0x20` @0x60fac8, `push 0x21` @0x6159b1.
- `0x607820` `toInt()`: if mode==0 then `civ->id` (+8), else `mode+0x20`. `0x607840`: same but 0x21 for spectator.
- Dropdown special entries in `0x65e700`: `push 0x20` @0x65eb8d, `0x22` @0x65ec20, `0x21` @0x65ecc0; `0x65f050` `mov [edi+0x8d0],0x22/0x20` @0x65f14b/0x65f1ff; `0x59f5d0` `mov [esi+8],0x20` @0x59f5f6; `0x615540` `cmp eax,0x21` @0x615574; `0x75ef60` `cmp eax,0x21` @0x75f01e.
- Recommendation (minimal patching): add new civs with **id 35+** (32-34 placeholders in dat). Don't touch special values.

### Civ registry (clean way to add new civs)
- `0x5c9640` (cdecl): `reg(pkg, id, "x.mp3", nameStrId, bonusBaseStrId, uniqueTech1, uniqueTech2, playable)`. Inside searches `0xaf25ec` map with `0x59c990`, if not found creates `new Civilization(0x3c)` (ctor `0x5c9330`, fields: +8 id, +0xc mp3, +0x10 name string id, +0x14 bonus-string base, +0x18/+0x1c two unique-tech ids, +0x20 playable byte), then creates `DlcPackageCivilization(0x24)` and adds to package list (+0x10 = `0x4eb5+id` or `0x1d555+id`, description string id, depends on package flag).
- Calling wrappers (per package): `0x5c9d00` (Gaia + 1..13), `0x5c9a30` (14..18), `0x5c9af0` (19..23 Forgotten), `0x5c9bc0` (24..27 African K.), `0x5c9c60` (28..31 Rajas). All called from within `FUN_005d8ac0` (DLC list constructor): 0x5d9991/0x5dad54, 0x5d9edb/0x5dafe5, 0x5db2bd, 0x5db8e4, 0x5dbda0. Hook point: detour one of these wrappers, call original, then call `0x5c9640(pkg,...)` for new civs.
- Unique tech ids also written to global vector (`0xaf25e0..e4`) (`0x5ca0e0` membership check, used by `0x70ee80`). For Briton (3, 0x1cd=461) = Yeomen/Warwolf (from my own knowledge, not certain).

### Name string ids (verified)
- `0x62f080` `civNameStrId(int)`: `0->0x2776 (10102)`, `1..31 -> map.find(id)->[+0x10]` (`lea eax,[ecx-1]; cmp eax,0x1e; ja` @0x62f0af), `0x20->0x281e (10270)`, `0x21->0x281d`, `0x22->0x281c`, else `-2`. In registry name id = `10270+id` (Briton 0x281f=10271 ... Vietnamese 0x283d=10301). So for id 35, 10305 is natural choice, but 10302..10304 remain empty; or any desired id can be given during registration.
- This function called by `0x62f430` (UI text provider, vtable `0x9ceec4`, `case 0x69`). **PATCH NEEDED:** for id>=35 returns `-2` (empty text). Extend `0x62f0af` check `ja` -> (e.g. instead of `cmp eax,0x1e / ja`, make id 35+ redirect to registry).
- Civ bonus list: `0x5c98b0(civ,n)` = string `[civ+0x14]+n+1`; `0x5c9970` = `atoi(string([civ+0x14]))` (bonus line count). Briton 4400, each civ +20 (e.g. Khmer 0x19e60). New civ needs 20 consecutive strings.

### Game setup dropdown (verified, NO limit)
`0x65e700` (8 slots, `param_1+0x2e8+i*0x70`): builds `Civilization*` vector appropriate for slot with `0x75ef60`, for each `itoa(civ[+0x10])` -> text -> `0x47b480(listbox,text,icon,value=civ id)`; then Random(0x20), Mirror(0x22), Spectator(0x21). Element count comes from vector, saw no hard upper limit. Icon tied to **DLC package** not civ (`ui\*-icon-16x16.png`, package table `0x422250`: basegame/kings/conquerors/forgotten/dlc2/dlc3), special entries `ui\random|mirror|spectator-icon-16x16.png`.
- Random civ resolution at launch `0x75f5a0`/`0x75ed90`/`0x760160` (launchlevel.cpp), vector-based, no fixed array.
- `0x607860` (caller `0x61e240`): if selected civ not in `0x5c97d0(vec,3)` list, falls back to Briton. `0x5c97d0` = civs with playable(+0x20) and ownership level >= 3.

### DLC gate
- Package constructor `0x5d2620` (0xbc bytes, vtable `0x9c97e8`), package indices 0..6 (retail1..5 + dlc3). Ownership `0x46fd10`: if `pkg+0x40` flag set returns `pkg+0x44` value (forced), else Steam `SteamApps()` returns 3 (owner) / 2 / `(pkg[2]==0)`. Civ access = max ownership in civ's packages (`0x5c99d0`) >= 3. **For installer:** if new civ package has `+0x40=1, +0x44=3`, DLC ownership is disabled (this setup is Steam-less anyway).
- `LimitedCivPool` (`0xa0` bytes, constructor `0x5dd8d0/0x5dd990`, populate `0x5ddae0`): seed `% 0xb4`, selects 5-7 civs based on package flags, counter array `+0x14..+0x9b` (34 ints) -> safe up to 34-element list (didn't verify list element count, estimate).

### Hard limits / harmless ones
- `0xaae130` (32 ints, alphabetical order -> civ id) only History screen `0x6cd400` (`cmp esi,0x1f` @0x6cd7cc, text `0x514b+index`, `history\%s.txt`): cosmetic for new civs; if >=32 uses `random.mp3`.
- Statistics/achievements: `0x5bf4ba` (`cmp al,0x1f`, table `0xaad6a4`), `0x5bfe33` (table `0xaad5c8`): `civ<0x20` protected, new civ skipped, doesn't crash. "Every civ" achievement loops fixed at 32 (`0x3a..0x5a`, `3..0x23`), won't break. Player record has civ as **byte** (+0x53, +0x1f).
- AI: `0x4f5960` jump tables (`cmp eax,0x1e` @0x4f5d4b, `cmp eax,0x1f` @0x4f660f) only for fixed symbol/definition, >=32 silently skipped. `my-civ`/`civ-selected`/`players-civ` return raw int, works.
- `loadDatFile` allocates civ array by count (`0x8ea479(count,4)` @0x72ee50), no hard upper limit.
- `CivType` reflection enum (`0x5ca530`, name hash -> value): only for settings read from text; if new civ not entered, won't be recognized this way.
- Hard-coded civ special cases: `0x70ee80` (`cmp [x+0x2d8], 0xb/0xe/0x12/0x13/0x15/0x18/0x1b/0x1f`), semantics not verified.

## Custom civilization — verified in-game (2026-11-14, Wololoader v0.2)
| Address | Usage |
|---|---|
| `0x448370` | string table `thiscall(table, const char* key) -> const char*`, ret 4. Hooked, 9000000+ ids are our texts. |
| `0x5c9c60` | Rajas registration function, cdecl(pkg). Runs last. Hook calls original then registers 35+ with `0x5c9640`. |
| `0x62f080` | civ id -> name string id. Hook for 35+. |
| `0x6c5aa9` | `game_b%d.slp` civ id. Custom civ uses base civ (6 byte call patch). Without patch crashes at `0x45a496`. |
| `0x5d63e0` | DLC civ count, only called by tech tree (`0x68bcf0`, `0x84f860`). Raised to largest custom id. Without patch crashes at `0x84fd7b`. |
| CreateFileA/W IAT | `empires2_x2_p1.dat` -> `wololoader\cache\` redirection |
Dat: `civilization` field in sound records must be copied for new civ, otherwise units are silent.

## Mods screen (static analysis, not run; 2026-11-14)
Helper: `re/scripts/UiBytes.py <exe> <n> <va...>` (first n bytes at VA).

### 1. Main menu click dispatch
- Global `0xaf3eec/0xaf3ef0` (vector begin/end, 16 byte record `{id, const char* name, flag, handler}`) filled by static init `0x423580`: about(0,h `0x6e8c00`), single-player(1,`0x6ea280`), multi-player(2,`0x6e95f0`), tutorial(5,`0x6ea520`), history(4,`0x6e9210`), options(7,`0x6e8d70`), **mod-manager(id 8, flag 0, handler `0x6e9380`)**, map-editor(3,`0x6e9ed0`), exit(6,`0x6e90c0`). Name strings `0x9d6640..0x9d669c`.
- Ctor `0x6e0c30` -> `0x6e8430(screen, layout)` creates button for each record with `0x6e7da0(id, flag, layoutDef, handler)` (`ButtonDrawableControlPanel`, vtbl `0x9b1534`), button at `screen+id*0xc+0x298` (ref_ptr). mod-manager button = `screen+0x2f8`.
- Click -> functor (vtbl `0x9d6da8`, slot2 `0x6e44b0`) -> `0x6e9af0(screen; id, flag, str*, handler) ret 0x10` -> `mov ecx,screen; call handler` (0x6e9ca8). So handler is **`__fastcall(MainMenuScreen* ecx)`, `ret` (no args)**.
- `0x6e9380` = mod-manager handler: `new 0x390; memset; ModManagerScreen ctor 0x6ee030(ecx=obj, push parent); ecx=[0xada4b4]; push obj; call 0x48a8e0`. Bytes: `55 8b ec 6a ff 68 02 10 96 00` -> **hook: `wl_hook(0x6e9380, fn, 5)`**, don't call original (replace completely). No other callers (function pointer in one place only).
- Button id not needed: handler itself is unique. (Button text is `STEAM_WORKSHOP` key; if desired can return "Mods" in `0x448370` hook, not verified.)

### 2. Screen management
- Two global managers: `[0xada4b4]` = screen list/stack, `[0xada3f0]` = screen registry by name.
- `0x48a8e0` thiscall(ecx=[0xada4b4], screen) `ret 4`: brings screen to top (deactivates previous with `0x484c30(0)`, `screen+0x258`=flag in list, shows with `0x48aad0`).
- `0x48a930` thiscall(ecx=[0xada4b4], const char* name) `ret 4`: find by name and set-current (return to main menu: name `"Main Menu"` = `0x9d09b4`, MainMenuScreen's name).
- `0x485e00` thiscall(ecx=[0xada3f0], const char* name) `ret 4`: find by name and delete with `vtbl[0](1)`.
- Deletion: ScreenPanel dtor body `0x489dc0` (deletes children, removes from list with `0x48a9f0`; if deleted is current, reactivates list's new top with `0x48aad0`) => **deleting screen returns to main menu**, no separate set-current needed.
- Safe close (from within click handler, don't kill button): game's ModManager "Close" path uses `0x4382e0(std::function*)` (cdecl, 1 arg) deferred call queue; functor class vtbl `0x9d7e18` (`[0]=0x9d7e18,[4]=screen,[0x24]=&itself`, 0x28 bytes), slot2 `0x6a5390` = `screen->vtbl[0](1)`. 0x6f17a0 builds this on stack and calls `0x4382e0`.

### 3. Screen class selection
- `ScreenPanel` (vtbl `0x9b24ac`, 59 slots) **size 0x27c** (dtor `0x489e80` `0x8d480f(this,0x27c)`). Ctor `0x489d50` thiscall(ecx=obj, `const char* name`) `ret 4` (name at `screen+0x58`, pointer stored -> give static string; registers itself with manager via `0x48a9e0`). Plain example: "Blank Screen" `0x541ec0` = `new 0x27c; memset; ctor(name 0x9c02c8); 0x48a8e0`.
- Preference (b): own vtbl copy (copy 59 dwords, change slot 49). Object must be allocated from game heap with `operator new 0x8d47df` (cdecl) (dtor deletes with `0x8d480f`); memset `0x8d62f0` cdecl.
- **Slot 49 (+0xc4)**: `thiscall(ecx=screen; panel*, int code, int p3, int p4) ret 0x10`; default `0x48d430`. Buttons (`0x479xxx`, 0x4796be/0x479631) `parent=[btn+0x10]` -> `[vtbl+0xc4](btn, code, ..)`; **code 3 = left click release**, 2 = press, 5/6 right click, 1 = list selection. If handled return 1, else forward to original slot 49. ModManager `0x6f17a0` does exactly this (`param_2==screen[0x2c0]` pointer comparison).
- Background: `0x48a1c0(ecx=screen, const char* name, int id, int 0) ret 0xc` (-> `0x4917b0`). ModManager: `("scr2p", 0xc3a4, 0)` (file `resources/_common/slp/scr2p_32.slp`); CampaignMenu `("scr3", 0xc385, 0)`.
- Then `0x491250(ecx=screen, int[2]* {w,h}) ret 4` reference size (`+0x130/+0x134`), ModManager `{0x556, 0x300}` (1366x768). If not given scale division may break (estimate).
- Style array same as ModManager `0x6ee1b1..0x6ee1e4` (`screen+0x194..0x1a4`), i.e. same as main menu's 0x48d390/0x48d3c0.

### 4. Buttons
- `0x48df30` **raw text button**: `thiscall(ecx=screen)` + stack `(screen, const char* text, const char* text2|NULL, x, y, w, h, 0, 0, 0)`, `ret 0x28`, returns `ButtonDrawableControlPanel*`. Text copied (callers use 0x78 stack buffer). Example `0x6ed279`: `push 0,0,0, 0x20(h), 0x6e(w), 0x20d(y), 0x96(x), 0(text2), str, edi; ecx=edi`. Last three args font/sound etc. (all 0; meanings not verified).
- `0x48ddf0` = string-id wrapper (stack: screen, strId, strId2, x,y,w,h,0,0,0 + 0x28 bytes std::function by value, `ret 0x50`); About screen `0x69d759`.
- Binding: in preference (b) store button pointer, in slot 49 compare `code==3 && panel==btn`. Alternative: functor with `0x4667c0(ecx=btn+0x5d0, std::function*)` (game's About/other screens).
- Focus chain (optional): `0x484fd0(ecx=screen; panel** arr, short n)` and `0x484c90(ecx=screen; panel)` ret 4.
- Text label (in-screen): `0x48fe60` `thiscall(ecx=screen)` stack `(screen, TextPanel** out, const char* text, x,y,w,h, int fontId, f24, f28, f2c)` `ret 0x2c`, fills `*out` (inside font array + `0x48fdb0` -> `0x48ff40`). Example ModManager title: `x0,y0xf,w0x556,h0x28,font1,(1,1,0)`; About: font 0xb, (0,0,0); main menu 0xa (1,0,0).

### 5. Visibility / per-frame
- Didn't see separate style call for buttons (not in About/ModManager); only for TextPanel the main menu sequence 0x48d390/0x48d3c0/0x48d550 (verified in-game). No per-frame requirement (draw slot 15 `0x489f80` + children).
- Slot 48 (`+0xc0`) active/inactive notification (calls `0x484c30`), slot 17 (+0x44) tick.

## Mods screen v2 (image/text) — static analysis, not run; 2026-11-14
Helpers: `scripts/UiRet.py <full.asm> <va..>` (ret N list), `scripts/UiImgPanel.py <full.asm>` (ret N of all functions in chain), `scripts/UiVtbl.py <exe> <vtbl> [n]` (vtbl dump).

### A. Image panel from PNG file (DLC banner path, `0x6e5400`)
- Classes (RTTI): `ui::ImageFactory` ctor `0x4979a0` global `0xada4e4`; loader chain = 12 byte vector global **`[0xada9f4]`**, single element `ui::ImageFileDrawableLoader` (vtbl `0x9b29ec`, slot2 `0x476cb0` -> `0x4763e0`). `DrawablePanel` (vtbl `0x9b1920`, **size 0x134**).
- **Load**: `0x49f1f0` = `__thiscall(ecx=*(void**)0xada9f4, void** outDrawable, const char* path)`, **ret 8**, returns out (inside does `*out=0`; error -> out stays NULL, log "Failed to load texture"). Chain `0x49ee10` (ret 0xc, loader vtbl+8).
- **Path resolution**: loader passes `path` **as-is** to `D3DXCreateTextureFromFileExA(DAT_00ad20ac, path, 0xffffffff, 0xffffffff, 1, 0, fmt 0x15 A8R8G8B8, pool 2, ...)` (`0x4763e0`), cache key is also this string (`0x476020`). So raw file path: **absolute path (Z:\...) works, doesn't have to be under resources**; if relative then relative to process CWD. DLC banner first converts {storage-id 0x19, "ui\main-menu\default\dlc\dlcN.png"} -> real path with `0x43a500` (`0x828670`: storage 0 = raw path); we skip this and give absolute path directly. File format: anything D3DX reads (PNG ok). Risk: ANSI API, non-ASCII characters in path may cause issues in Wine (not verified); prefer power-of-2 sizes (16/32/64).
- **Panel**: `p = game_new(0x134); memset(p,0,0x134); 0x47a5d0(ecx=p, parent=screen, int rect[4]={x,y,w,h}, drawable)` **ret 0xc**, returns p. Ctor adds itself to parent (base `0x482b10`), `screen` is direct parent. `drawable` (+4 refcount) consumed by panel like "by-value ref" (ctor net 0): passing ref from loader as-is = transferring ownership to panel (banner code also inc + releases its own ref, equivalent). For freshly created (rc=0) object first do `rc=1`, else ctor may delete.
- **Coordinate**: label factory converts rect with `0x491190(ecx=screen, int out[4], const int in[4])` ret 8 ref->pixel; DrawablePanel ctor doesn't convert. For same behavior convert with same function (when 1366x768 ref=pixel not needed).
- **Scaling**: draw (vtbl slot15 `0x47a760` -> drawable vtbl[2] `0x475970` -> `0x498550`) uses 3-field mode structure, drawable `+0xc=mode, +0x10=vAlign, +0x14=hAlign`; default `{0,1,1}`. mode 0 = natural size, 1 = fit preserving ratio, **3 = stretch to rect**, alignment 0 left/top, 1 center, 2 right/bottom. Set: `drawable->vtbl[3]` = `0x476e80` `thiscall(drawable, int p[3]={3,1,1})` **ret 4** (before or after panel ctor; new ImageFileDrawable created each load, not shared). Natural size: `vtbl[4]` = `0x4761e0` `thiscall(drawable, int wh[2])` ret 4.
- Recipe: `chain=*(void**)0xada9f4; void* d=0; ((LoadImg_t)0x49f1f0)(chain,&d,"Z:\\...\\icon.png"); if(d){int m[3]={3,1,1}; (*(void***)d)[3] -> SetFit(d,m); int r[4]={x,y,w,h}; ScaleRect(screen,rs,r); p=new(0x134); memset; DrawablePanelCtor(p,screen,rs,d);}`
- Frame/background (optional): `ui::SolidColorDrawable` ctor `0x4a0350(ecx=obj(0x10 bytes), const Color* 8 bytes)` ret 4 (slot2 `0x4a0430` = fill rect) can be given to DrawablePanel, but Color format not verified (`0xada500/0xada508...` named color globals; `0x414b40`). Cheap way: stretch own PNG (with border) with mode 3.

### B. TextPanel (vtbl `0x9b28a4`, 60 slots)
- **SetText = slot 54 (+0xd8) `0x497040`**: `thiscall(panel, const char* text, int z0, int z1, int z2)` **ret 0x10** (verified; 3 dwords = by-value empty `std::vector`, give zeros). Inside calls slot 59 (+0xec, `0x4936b0`: delete lines, relayout flag) then slot 57 (+0xe4, `0x495f40`, same signature ret 0x10). Text copied; draw every frame (slot 15 `0x496260`) from line list -> **no extra layout/redraw call needed**. "" = single empty line.
- **Line break**: `0x495f40` splits text on '\n' (10) (each line separate line object) -> `\n` always works.
- **Word wrap**: `+0x1ac` byte (= `0x48fe60`'s **f2c** argument -> `0x495790`) if 0 only '\n'; **≠0 then `0x4973a0` word wrapping** (breaks on \r \n and space, width = panel width-10 px, with binary search). For long text f2c=1, give height sufficient for line count.
- **f24 / f28** (`0x48ff40` inside `0x4951d0(f24^1, f28^1, 0)`): `f24^1` -> `rec[0]+0xc` -> `0x494be0` flags: 0 -> 5 (DT_CENTER|DT_VCENTER), 1 -> 4 (DT_LEFT|DT_VCENTER), 2 -> 6 (right). So **f24=1 horizontal CENTER, f24=0 LEFT** (About uses f24=0). `f28^1` -> panel `+0x198`; in `0x493f70` if 0 text block **vertically centered**, ≠0 starts from top: **f28=1 vertical center, 0 top**. Confidence: medium-high (flag values match D3DX DT_*; not tested in-game). Current ui_mods.c `(1,center,0)` -> lines may come out horizontally centered; to left-align try f24=0.
- **Color**: panel has 3 style blocks `+0x134/+0x14c/+0x164` (0x18 bytes: `{Color main(8), Color shadow(8), mode, flag}`; ctor main=`0xada508`, shadow=`0xada500`, `0x48d550` sets mode=2 (shadowed); `0x4a0b20` draws by mode). Color 8 bytes (two dwords), format and which block is "normal" not clear -> **not verified**. For selected line highlight we recommend button SetChecked (below) instead of color.

### C. Button state / visibility
- **Persistent "selected"**: `0x477450` `thiscall(button, char checked)` **ret 4** (non-virtual; `[btn+0x16c]=checked`). Main menu click handler `0x6e9af0` does `SetChecked(0)` on previous button, `SetChecked(1)` on new one and stores id at `screen+0x27c` (`0x6e9c26/0x6e9c5a`). Draw `0x4772f0`: when not mouse-over state = checked ? 1 : 0 (hover: checked?2... ), so pressed/selected appearance persists. Valid for 0x48df30 button too since it's ButtonDrawableControlPanel (static; not tested in-game).
- **Change button text (SetText)**: `0x479ce0` `thiscall(ecx=button, int slot, const char* text)` **ret 8**. Used by in-game ModManager (`0x6ef720`, `0x6ef780`, `0x6ef800`) to change button texts (Disable/Enable etc.). slot 0 is main text. Does `std::string` copy, safely releases old text.
- **Enable/disable**: `ButtonPanel` vtbl slot 7 (+0x1c) `0x479840` `thiscall(btn, char disabled)` **ret 4** (`+0xc9`, `+0x24`). (Previous note said slot 61, vtable dump verified it's slot 7).
- **Hide/show**: Panel `+0x1c` (int, 1 in ctor `0x482b6d`) = visible/active flag: screen draw `0x490490`, child draw wrapper slot 20 `0x4845d0`, input `0x483df0/0x4840b0/0x4841a0` and tick `0x4847e0` all skip if `[this+0x1c]==0`. No separate setter function; write directly `*(int*)(panel+0x1c)=0/1`. Confidence: medium (static, not tested). Alternative recipe: create as many labels as needed and use SetText instead of recreating lines.
- Focus: `+0xc8` = focus flag (key handler slot 22 `0x483f80` checks this), set with `0x484c30`.

## Population limit (pop cap 1000) — 2026-11-14, agy research + Claude verification

- `0x47b690` dropdown AddItem: `__thiscall(list, const char *text, int value)`, `ret 8` (verified).
- `0x64d25b..0x64d33c` game setup screen population list: loop 25..200 (`cmp esi,0xc8` @0x64d2b8), then 250/300/400/500 manually; call adding "500" `0x64d337` (`e8`, 5 bytes).
- `0x6da131` lobby browser filter: same structure, "500" call.
- `0x5961fe` `mov ecx,0x1f4; cmp eax,ecx; cmova` in FUN_005960a0 population 500 clamp.
- `0x748068..0x748098` player resource 32 (bonus population limit, `[eax+0x80]`) clamped to 25..500 range: `comiss xmm1,[0x9b50e0]` @0x748079, `mov [eax+0x80],500.0f` @0x748082.
  `0x9b50e0` (500.0f) shared with frame duration clamp (`0x6c1f31`) — to change, redirect comiss operand.
- `0x750fd1` FUN_00750f70 (resource setter): on player with `[this+8]==1`, resource 4 (population headroom) set to 500.0 every time. Hun bonus (resource 4 = 1000) was being cut to 500 here (504/504 seen in-game) → changed to 1000.0.
- `0x52c640` AI unit gathering: 500-element stack arrays (`cmp esi,0x1f4` @0x52c820, @0x52ca92) — NEVER enlarge.
- `0x637680` `/LIMIT` command line default 200 — not touched.
Implementation: `wololoader/src/popcap.c`.

## Multiplayer data check + unique unit (2026-11-14, agy; summary, detail in re/research/)
- Lobby compares CRC32 of game data: `0x584a40` host handler compares client's `packet+0x18` value, if mismatch `0x583f50(player, reason=3)` → "GAMEDATA_CRC_CHECK" (verified, decompiled). Client side `GAMEDATA_CRC_CHECK_HOST` (around `0x6566dd`, GUESS). Result: same Wololoader mods = same dat = same CRC → should be playable together (not tested in-game).
- Steam lobby data "Dataset" / "DatasetWorkshopId" (SetLobbyData in `0x5b5310`), strings present in exe (verified).
- Empty slots in dat for new units: units 1221 and 1224..1400 named "RESERVED" (verified with datfile.py, civ 1). Some game arrays limited to 1400 (`0x578`) → place new units in these slots.
- Castle unique unit: `train_location_id=82`, `button_id=1`, enabled by civ-specific tech (civ field) with effect type 2; tech tree screen gets castle units from data (agy, partially verified).

## Text encoding (2026-11-14, found with freeze watchdog)
- Game's text system is UTF-8. `0x444e40` UTF-8 decoder: returns 0 without advancing on invalid byte; caller `0x4936e0` (`SetText` 0x497040 → 0x4973a0 → 0x4936e0) enters infinite loop → game freezes (single 0xB7 byte in tech tree description).
- Old "Â·" bug was json.c's double encoding; Windows-1252 conversion removed, civs.c now turns invalid UTF-8 bytes to '?'.

## Yes/No dialog close (2026-11-14)
- Dialog opened with `0x490da0` doesn't close by itself. Parent closes it by name with `0x485e00` `__thiscall(*(void**)0xada3f0, const char *name)` `ret 4` after receiving answer in event slot (slot 49) (main menu "WorkshopTOS" at `0x6e4cde`). code 0 = Yes.

## Text ids, UI textures, Workshop (2026-11-14, verified in-game)
- Unit button rich tooltip: game wants `creation id + 20000` (Teutonic Knight 6112 -> 26112). Our unit 28501 -> 48501 seen in log.
- Tech tree tooltip: `0x708d50` inside `mov eax,[unit+0x270]; add eax,0x5208` (0x708e02) -> `name id + 21000`. 49500 seen in log.
- Tech tree wants `X` and `X+10000` pairs for researches (e.g. 7410 / 17410).
- UI images (main menu buttons etc.) loaded with `d3dx9_43!D3DXCreateTextureFromFileExA` (exe import), doesn't go through CreateFile hooks.
- `0x7ce430` = `NOMODS` command line flag reader (`a0 18 59 af 00 c3`, `mov al,[0xaf5918]; ret`). Callers 0x5c34a8, 0x7cd48b (`test al,al; je`). Changing to `mov al,1; ret` skips ModManager/Workshop sync ("Commandline NOMODS detected").
- Startup freeze: main thread was waiting in `0x454dae` `call [ecx+0x44]` (IDirect3DDevice9::Present) while Workshop dialog open; not seen again with NOMODS.

## Taunt list UI (2026-11-17, verified in disassembly)
- Function `0x686210`: `__thiscall`, prologue `55 8b ec 6a ff 68 14 35 95 00`, `ret 4` at `0x686695`. Builds the in-game taunt list (F11 menu).
- Loop variable: `esi` register holds taunt number (starts at 1). Loop at `0x6862e3`–`0x6865b8` iterates over list entries (56-byte stride, `0x38`), jump back at `0x6865b8` (`jb 0x6862e3`).
- String lookup: taunts 1-38 use string id `taunt + 0x1bc5` (`0x6863ab`), 39-41 use `taunt + 0x1edc` (`0x6863cf`), 42 uses `0x1bec` (`0x6863f0`).
- **Filename extraction for taunts > 42**: code at `0x6863fc`–`0x686446` reads `[ebp-0x138]` (filename buffer), skips "NN " prefix (`lea eax,[ecx-0x3]` at `0x686417`), uses the rest as display text. This is built-in vanilla game code, no hook needed.
- **Filter blocking custom taunts**: two identical checks reject taunts outside specific ranges (3-6, 31-38, 42). Each ends with `cmp esi,0x2a; jne <reject>` which accepts only taunt 42 and rejects 43+.
  - First filter: `0x68635f` (`83 fe 2a`), `0x686364` (`75 04`, jne +4 → `0x68636a` reject)
  - Second filter: `0x68651e` (`83 fe 2a`), `0x686521` (`75 3a`, jne +58 → `0x68655d` reject)
- **Patch**: change both `75` (jne) to `7C` (jl) so `taunt >= 42` accepted. Verified bytes at file offsets `0x285364` and `0x285521`.

## Taunt sound playback (2026-11-17)
- `0x495eb0`: `__thiscall`, prologue `55 8b ec 6a ff 68 90 3c 91 00`, `ret 0x14` (2 dwords + a 12-byte string object by value). Verified in disassembly. It has 38 callers, so it is a generic sound function, not taunt-only: do not hook it globally for a taunt mute; patch the taunt call site instead (not found yet).

## GameSetupScreen constructor (2026-11-17, from decompiled code + lobby.c)
- Function `0x647430`: `__thiscall(void *this, void *parent)`, GameSetupScreen constructor. Signature from Ghidra: `undefined4 * __thiscall FUN_00647430(undefined4 *param_1, int param_2)` — returns first param (this pointer). From lobby.c comments: `ret 4`, prologue `55 8b ec 6a ff`. Vtable at `0x9d0d10`, event handler slot 49 at offset `0x48d430`. **PARTIALLY VERIFIED**: calling convention and return type confirmed from decompiled code; prologue bytes need objdump confirmation.

## History screen (`HistoryScreen`) (2026-11-17, verified in disassembly)
- **HistoryScreen constructor**: `0x6cc830` `__thiscall(void *self)` `ret 0`, returns `this` in `eax`.
  - Prologue: `55 8b ec 6a ff` (5 bytes: `push ebp; mov ebp, esp; push -1`). File offset `0x2cbc30`. Verified in disassembly.
  - Allocated at `0x6e9f2a` via `operator new(0x2bc)`.
- **HistoryScreen vtable**: `0x9d5a94` (59 slots, derived from `ScreenPanel` / `Panel`).
  - Slot 0 (+0x00): `0x6cd300` destructor (`__thiscall(void *self, byte flags)`, `ret 4`).
  - Slot 49 (+0xc4): `0x6cd3b0` event handler `handle_event` (`__thiscall(void *self, void *panel, int code, int a, int b)`, `ret 0x10`).
- **HistoryScreen layout / member offsets**:
  - `[self + 0x27c]`: `Listbox*` (history topics list). Positioned at `(188, 31, 276, 460)`, ending at y=491.
  - `[self + 0x280]`: `Scrollbar*` for topic listbox.
  - `[self + 0x284]`: `TextPanel*` Title label. Positioned at `(438, 46, 552, 34)`.
  - `[self + 0x288]`: `TextPanel*` Body text panel. Positioned at `(438, 349, 552, 340)`.
  - `[self + 0x290]`: `PicturePanel*` 1 (Bottom-left illustration panel, `x=184, y=514, w=280, h=206`).
  - `[self + 0x294]`: `PicturePanel*` 2 (Top-right illustration panel, `x=604, y=96, w=490, h=263`).
  - `[self + 0x298]`: `PicturePanel*` 3 (Bottom-left illustration panel, `x=184, y=514, w=280, h=206`).
  - `[self + 0x29c]`: `PicturePanel*` 4 (Top-right illustration panel, `x=604, y=96, w=490, h=263`).
  - `[self + 0x2a0]`: `Button*` Close / Back button.
  - `[self + 0x2a4]`: `int` Currently selected topic ID (0..51 for vanilla, 0..N for mod civs).
  - `[self + 0x2a8]`: `void*` Active civilization narration sound object (or NULL).
- **HistoryScreen::load_topic**: `0x6cd400` `__thiscall(void *self, int topic_id)` `ret 4`.
  - Prologue: `55 8b ec 6a ff`.
  - Reads vanilla topic title from string `20311 + topic_id`.
  - If `topic_id <= 31`, plays civ narration audio via `0x59c990` and looks up sound string in `0xaae130`.
  - Loads history text and sets body text via `0x4955c0` (which calls `vtable[54]` on `[self + 0x288]`).
- **Sound playback & control**:
  - `0xada234`: `SoundSystem*` global pointer.
  - `0x46ba10`: `SoundSystem::play_sound` `__thiscall(ecx=SoundSystem*, out_handle, SoundRequest_24B, 1, 0)` `ret 0x24`. Prologue `55 8b ec 6a ff` (file offset `0x6ae10`). Prepares sound object in `*out_handle`. Callee cleans 36 bytes and destroys `SoundRequest.filename`.
  - `0x46b010`: `SoundObject::play` `__thiscall(ecx=sound_obj)` `ret 0`. Prologue `56 57 8b f9` (file offset `0x6a410`). Starts playback.
  - `0x46afb0`: `SoundObject::stop` `__thiscall(ecx=sound_obj)` `ret 0`. Prologue `56 8b f1 57` (file offset `0x6a3b0`). Stops playback immediately.
  - `0x433210`: `std::string::assign` `__thiscall(ecx=str, const char *s)` `ret 4`. Prologue `55 8b ec 53 57` (file offset `0x32610`).
  - Sound object refcount is at `[obj + 4]`. When decremented to 0, destructor at `vtable[0]` frees DirectSound buffers and memory.
- **Markup parsing & rich formatted text**:
  - `0x773f70`: `parse_markup` `__cdecl(void *out_struct, const char *raw_text, int 0, int 0)`. Caller cleans 16 bytes. Prologue `55 8b ec 6a ff` (file offset `0x373370`). Parses `<B>`, `<I>` tags, populating 24-byte `out_struct` (12-byte `std::string` stripped plain text + 12-byte `std::vector` of style spans).
  - `0x4955c0`: `TextPanel::set_formatted_text` `__thiscall(ecx=panel, void *out_struct)` `ret 4`. Prologue `55 8b ec 6a ff` (file offset `0x949c0`). Applies parsed styles to `TextPanel` via `vtable[54]`.
  - `0x474a80`: `std::vector::dtor` `__thiscall(ecx=out_struct+12)` `ret 0`. Prologue `55 8b ec 6a ff` (file offset `0x73e80`).
  - `0x4339a0`: `std::string::dtor` `__thiscall(ecx=out_struct+0)` `ret 0`. Prologue `56 8b f1 8b 06` (file offset `0x32da0`).
- **Listbox routines**:
  - `0x495440`: `Listbox::clear_items` `__thiscall(void *listbox, int param)` `ret 4`. Clears all items in the listbox.
  - `0x495eb0`: `Listbox::add_item` `__thiscall(void *listbox, const char *text, int id, 12_byte_struct)` `ret 0x14`. Adds an item with display text and integer user ID.
  - `0x495350`: `Listbox::set_selected` `__thiscall(void *listbox, int index)` `ret 4`. Selects item at index.
  - `0x4944f0`: `Listbox::get_selected_id` `__thiscall(void *listbox)` `ret 0`. Returns integer ID of selected item in `eax`.
- **UI & Panel routines**:
  - `0x48df30`: `ScreenPanel::add_button` `__thiscall` `ret 0x28`.
  - `0x479ce0`: `Button::set_text` `__thiscall(void *btn, int slot, const char *text)` `ret 8`.
  - `0x477450`: `Button::set_checked` `__thiscall(void *btn, char checked)` `ret 4`.
  - `vtable[4]` (+0x10): `Panel::set_visible` `__thiscall(void *panel, int visible)` `ret 4`.
  - `vtable[54]` (+0xd8): `TextPanel::set_text` `__thiscall(void *panel, const char *text, 0, 0, 0)` `ret 0x10`.
  - `0x448370`: `StringLookup` `__thiscall(void *table, const char *key)` `ret 4`, table pointer at `*(void **)0xad13e0`. Used to look up vanilla topic titles (`20310` count, `20311..` titles).
- **Artwork & Illustration Panels for Mod Civilizations**:
  - Main top-right picture area: `x=710, y=90, w=280, h=240` (directly between Title at `y=46..80` and Body text at `y=349..689`). Specified by `"image"` in civ json `"history"` block.
  - Bottom-left illustration area: `x=184, y=514, w=280, h=206` (matches vanilla PicturePanel 1/3 slot below the listbox). Specified by `"side_image"` in civ json `"history"` block. When omitted, all vanilla picture panels are hidden so no stale illustration remains.
  - Loaded via `0x49f1f0` (`LoadPng`), scaled via `0x491190` (`ScaleRect`), instantiated with `0x47a5d0` (`DrawablePanel::ctor`) with parent = HistoryScreen.
  - When Mod civs is active, vanilla `PicturePanel`s (`0x290..0x29c`) are hidden, and the selected mod civ's image panels are shown.
Implementation: `wololoader/src/history.c`.

## Building command pages (`buildpage.c`, verified in disassembly 2026-11-24)

All addresses below were verified against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump`) and `re/out/decompiled.c`.

| Address / Offset | Role | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x6ba900` | `GameScreen` economy build page (`mode = 3`) | `__thiscall(screen)`, `ret` (`0x6bac24`), `void` | Prologue `55 8b ec 6a ff 68 bb b0 95 00`. |
| `0x6ba9d5` | Economy build page `+0x97` filter | Inline JMP patch (9 B) | `80 bb 97 00 00 00 02 74 1a` (`cmpb $2, 0x97(%ebx); je 0x6ba9f8`). Targets: add `0x6ba9f8`, else `0x6ba9de`, skip `0x6bab10`. |
| `0x6bac30` | `GameScreen` military build page (`mode = 4`) | `__thiscall(screen)`, `ret` (`0x6baf2f`), `void` | Prologue `55 8b ec 6a ff 68 bb b0 95 00`. |
| `0x6bad07` | Military build page `+0x97` filter | Inline JMP patch (13 B) | `80 bb 97 00 00 00 0a 0f 85 17 01 00 00` (`cmpb $0xa, 0x97(%ebx); jne 0x6bae2b`). Targets: add `0x6bad14`, skip `0x6bae2b`. |
| `0x6bda60` | Villager build-page toggle (`mode 3 <-> 4`) | `__thiscall(screen)`, `ret` (`0x6bda78`), `void` | 9 stolen bytes `8b 81 88 12 00 00 83 f8 03` (`mov 0x1288(%ecx),%eax; cmp $3,%eax`), no relative jumps. |
| `0x6c020a` | `call 0x6bac30` in `0x6bfc40` (`case 0x73`, Build Military) | 5-byte `CALL` patch | `e8 21 aa ff ff`, `ecx = screen`. |
| `0x6ca51c` | `call 0x6c9200` (villager Repair button in `0x6c9dc0`) | 5-byte `CALL` patch, `ret 0x40` | `e8 df ec ff ff`, followed by `jmp 0x6ca6b9` (return value ignored). |
| `0x741a30` | `Player::get_buildable_units(list*, count*, loc)` | `__thiscall(player, list*, count*, int)`, `ret 0xc` (`0x741e9d`) | Prologue `55 8b ec 6a ff 68 b0 b5 96 00`. Entries are `0x38` bytes with unit id `int16` at `+4`. |
| `0xaf2c58` / `0x540c90` | Global `Game*` / `Game::get_local_player()` | `__thiscall(game)`, `ret` (`0x540ca6`/`0x540cb0`), `Player*` | Prologue `8b 81 c8 00 00 00 8b 88 74 01`. Player fields: `[+0x10]` master count, `[+0x14]` `masters**`, `[+0x1ae4]` `Civilization*` (`+8` = `int civ_id`, verified at `0x6bbe09` and `0x6c5a99..0x6c5aa9`). |
| `0x6c9200` | `GameScreen::setup_command_button` | `__thiscall(screen, 16 dwords)`, `ret 0x40` (`0x6c945f`), `short` slot | Prologue `55 8b ec 6a ff 68 18 be 95 00`. Sets `[btn+0x720] = 1`, calls `btn->vtable[7](btn, !disabled)` (`0x6c92a3`), stores `cmd` at `[btn + *(short*)(btn+0x54a)*0x70 + 0x1a8]` and `sub_id` at `+0x1ac` (`0x6c92a6..0x6c92d0`). |
| `0xad0380` | Shared static empty-string descriptor in `.data` | `void*` (16 zero bytes) | Stored at `+0x8` of the 20-byte help struct in `0x6bb100` (`0x6bbea8`) and `0x6bf840` (`0x6bf8a4`). |
| `0x6bfc40` | `GameScreen` command button click dispatcher | `__thiscall(screen, cmd, a, b)`, `ret 0xc` (`0x6c0aa4`) | 5 stolen bytes `55 8b ec 6a ff`. Jump table covers `cmd 1..0xb7`; `WL_MODS_CMD = 200`, `WL_BLDG_NEXTPAGE_CMD = 201`, `WL_LUA_CMD = 210..337` are free and disjoint. |
| `0x6bb100` | `GameScreen` building command panel builder | `__thiscall(screen)`, `ret` (`0x6bc601`), `void` | 5 stolen bytes `55 8b ec 6a ff` (`55 8b ec 6a ff 68 1a b3 95 00`). Called by `0x6c9dc0` (`0x6ca030`), `0x6c6490` (mode 10), and `0x6bfc40` (`case 0x79`/`0xaa`). Calls `0x6c6040` at entry and `0x6bf840` at `0x6bc5e1`. |
| `0x6bb507` | Train-unit loop filter inside `0x6bb100` | Inline JMP patch (7 B) | `0f b6 b0 a2 01 00 00` (`movzx esi, BYTE PTR [eax+0x1a2]`). At site: `ebx=screen`, `edi=player`, `eax=master`, `ecx=train_unit_id`, `edx=loop_idx` (must be preserved). Continue `0x6bb50e` (`cmp esi, 0xe6`), skip `0x6bb638` (`mov ecx,[ebp-0x414]; inc edx`). |
| `0x6bb703` | Research loop filter inside `0x6bb100` | Inline JMP patch (9 B) | `0f b6 c0 89 85 8c fb ff ff` (`movzx eax, al; mov [ebp-0x474], eax`). At site: `ebx=screen`, `edi=player`, `esi=&screen+0xd64` (ptr to research array), `[ebp-0x414]=byte offset`, `WORD [*(esi)+[ebp-0x414]+4]=tech_id`, `al=button_id`. Continue `0x6bb70c` (`cmp eax, 0xe6`), skip `0x6bb87e` (`mov edx,[ebp-0x428]`). |
| `0x6bf840` | `GameScreen` finalize command button visibility | `__thiscall(screen)`, `ret` (`0x6bf900`), `void` | Prologue `55 8b ec 6a ff 68 b0 b6 95 00`. Loops `screen+0xb14[0..14]`: hides `[btn+0x720]==0` via `vtable[4](0)` and clears state-0 action/tooltip (does NOT clear `[btn+0x140]`/`[btn+0x144]` icon sheet/frame). |
| `0x484f20` | Button `vtable[4]` (`+0x10`): `Panel::set_visible` | `__thiscall(btn, int visible)`, `ret 4` (`0x484f38`/`0x484f43`) | Prologue `55 8b ec 8b 45 08 39 41 1c`. Updates `[btn+0x1c]`. |
| `0x479840` | Button `vtable[7]` (`+0x1c`): `Button::set_enabled` | `__thiscall(btn, int enabled)`, `ret 4` (`0x479862`) | Prologue `55 8b ec 53 8a 5d 08 56 8b f1`. Sets `[btn+0xc9] = enabled` (checked by click/hotkey handlers) and `[btn+0x24] = enabled`; calls `0x4797e0` when disabling. `[btn+0x724]` only triggers visual greying in draw (`0x7120b0`). |
| `0x6b9760` | `dat` `button_id` -> panel slot `0..13` | `__stdcall(byte)` / `__thiscall` ignoring `ecx`, `ret 4`, `short` | Prologue `55 8b ec 8a 4d 08 8d 41 ff 3c 0d`. Maps `1..14 -> 0..13`, `15..28 -> 0..13`, else `0`. |
| Built-in building buttons | Gather Point & Ungarrison ("Unload") in `0x6bb100` | Added via `0x6c9200` | Gather Point: slot `4`, action `0x33` (`0x6bbd99..0x6bbda9`). Ungarrison: slot `9`, action `0x4e` (`0x6bbecc..0x6bbedc`). |
| `0x6b4267..0x6b428d` | Building icon SLP sheet loading in `GameScreen::ctor` | `0x6b88f0` loads `0xc612` (`50706.slp`) | Game loads `resources\_common\drs\gamedata_x2\50706.slp` (55 frames `0..54`; `52`=Aqueduct, `53`=Feitoria, `54`=Barricade; vanilla frames use `properties=0x10`), NOT `interface\50706.slp` (52 frames). |
Implementation: `wololoader/src/buildpage.c`, `wololoader/src/iconmerge.c`.

## Multiplayer & Cheats Enabled settings (`luagame.c`, verified in disassembly 2026-11-24)

| Address / Offset | Role | Evidence (verified bytes & details) |
|---|---|---|
| `0x5408c0` | `TRIBE_Game::get_settings(shared_ptr* out)` | `__thiscall(game, out)`, `ret 4` (`0x540930`), prologue `55 8b ec 6a ff`. Calls `0x583640` (`lea 0xd54(%ecx),%eax; ret`) on `[game+0x98]`, so `settings* = *(*(game + 0x98) + 0xd54)`. |
| `settings + 0x408` | `isMultiPlayer` (`int`, `1` = MP) | Serializer `0x611cab` (`83 b8 08 04 00 00 01`, `cmp dword [eax+0x408], 1`), string `"&isMultiPlayer"` at `0x9ccc6c` (`push 0x9ccc6c` at `0x611cc3`). |
| `settings + 0x40f` | `mCheatsEnabled` (`BYTE`, `!= 0` = cheats on) | Serializer `0x611d16` (`8d 81 0f 04 00 00`, `lea eax, [ecx+0x40f]`), string `"&mCheatsEnabled"` at `0x9ccc7c` (`push 0x9ccc7c` at `0x611d26`). Checked in cheat command executor `0x80a1b0` at `0x80a20b..0x80a22f` (`mov ecx,[0xaf2c58]; call 0x5408c0; mov eax,[eax]; mov al,[eax+0x40f]; test al,al; jne 0x80a244`). |
| `0x5408a0` | `TRIBE_Game::is_developer_mode()` | `0f b6 81 c0 00 00 00 c3` (`movzx eax, byte [ecx+0xc0]; ret`). Checked as fallback at `0x80a231..0x80a242`. |

## Per-civ victory sound (`victory.c`, verified in disassembly 2026-11-24)

All addresses below were verified against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump`) and `re/out/decompiled.c`.

| Address / Offset | Role | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x6a2e00` | `AchievementsScreen::play_endgame_music` | `__thiscall(self)`, `ret` (`0x6a3010`), `void` | Prologue / stolen bytes (5 B): `55 8b ec 6a ff`. Called from `0x6a0581` inside `AchievementsScreen::tick` (`0x6a0530`, vtable `0x9d3ae4` slot 17 `+0x44`) when `[self+0x738]==0` and `[self+0x2c8]!=0`. Reads dataset `+0x74`/`+0x84` (`won1`/`won2`) or `+0x94` (`lost`), creates `SoundObject` via `0x46ba10(..., chan=0, flag=0)`, starts via `0x46b010`, sets `[self+0x728]=ss`, `[self+0x72c]=handle`, `[self+0x738]=1`. |
| `0x6a3020` | `AchievementsScreen::stop_endgame_music` | `__thiscall(self)`, `ret` (`0x6a304c`), `void` | Releases ref-counted `[self+0x72c]` and zeroes `[self+0x72c]` and `[self+0x738]`; called at `0x69f6ae`, `0x6a06e6`, `0x6a2a46`. |
| `Player + 0x35` | Local player victory flag (`BYTE`) | `1` = won | Verified in `0x6a2e00` at `0x6a2ec1`: `cmpb $0x1, 0x35(%eax)` (`eax` from `0x540c90` `Game::get_local_player()`). Also checked at `0x69f800` (crown icon) and `0x62efe0` (aftermath text `0x47e` vs `0x47f`). |
| `0x46ba10` | `SoundSystem::play_sound` | `__thiscall(ss, &out_handle, req_24B, chan, flag)`, `ret 0x24` (`0x46bb92`), `void**` | Prologue `55 8b ec 6a ff`. `chan=0` is Music volume (`0x46ab60` `DAT_00ada218 + chan*8`). Destroys `req.filename` on return (`0x46bb7a`). `SoundRequest+4` = storage ID; `0` passes raw path unaltered (`0x828670` line 755037), and `0x46f1c0` selects MP3 (`0x46eb30`) vs WAV (`0x46ecc0`) by `.mp3` suffix. |
| `0x46b010` | `SoundObject::play` | `__thiscall(obj)`, `ret` (`0x46b059`), `void` | Prologue `56 57 8b f9`. |
| `0x433210` | `std::string::assign` | `__thiscall(str, const char*)`, `ret 4` (`0x43326a`), `void*` | Prologue `55 8b ec 53 57`. |
Implementation: `wololoader/src/victory.c`, `wololoader/src/civs.c`.



## Lobby mod compatibility check (`mpcheck.c`, verified in disassembly 2026-11-24)

All addresses below were verified against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump`) and `re/out/decompiled.c`.

| Address / Offset | Role | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x588030` | `CommHandler::send_lobby_chat` | `__thiscall(comm, const char *text)`, `ret 4` (`0x588089`), `void` | Prologue `55 8b ec 83 ec 10`. Called at `0x657f35` (`mov 0xbd8(%ebx),%ecx; push %edi; call 0x588030`). Sets 9 recipient bytes to `1`, reads local slot via `0x5983c0` (`0x5836e0`), and in lobby (`0x583f10 == 0`) broadcasts packet `0x43` via `0x574920`. Caller must verify `0x5836e0` returns `1..8` first because `0x5983c0` indexes `0xaf1af8 + (pid-1)*0x28` unchecked. |
| `0x5844a0` | `CommHandler::on_chat_packet` (packet `0x43`) | `__thiscall(comm, peer_wrapper, pkt)`, `ret 8` (`0x584643`), `void` | Prologue / stolen bytes (5 B): `55 8b ec 6a ff`. Registered at `0x579830` (`decompiled.c:296427`). Reads `pkt+0x08` (`sender_pid`), `pkt+0x0c+local_pid` (recipient byte), `pkt+0x15` (`host_only`), `pkt+0x18` (`const char *text`), calls `0x8037b0` at `0x58457c`. |
| `0x5836e0` | `CommHandler::get_local_player_id` | `__thiscall(comm, int *out_pid)`, `ret 4` (`0x583700`/`0x583739`/`0x583745`), `int*` | Prologue `55 8b ec 53 56 57`. Matches `0x583750` (64-bit UID) against `settings+0xd0+slot*0x68`; writes `1..8` or `*(int*)0xaad300` (`-1`). |
| `0x8037b0` | `ChatHistory::add_message` | `__thiscall(hist, sender, text, player, type, a5, a6)`, `ret 0x18` (`0x804033`), `int` | Prologue `55 8b ec 6a ff`. Singleton `*(void**)0xaeefb4`. `GameSetupScreen` registers listener on `[0xaeefb4]` (`0x648081..0x6480c4`) forwarding to `0x654ba0`. |
| `0x656c60` | `GameSetupScreen::action` | `__thiscall(screen)`, `ret` (`0x656da7`), `void` | Prologue / stolen bytes (5 B): `55 8b ec 6a ff`. `GameSetupScreen` vtable `0x9d0d10` slot 17 (`+0x44`); calls `0x65fe40` every frame. |
| `0x64a540` | `GameSetupScreen::~GameSetupScreen` | `__thiscall(screen, BYTE flags)`, `ret 4` (`0x64a563`), `void*` (`this`) | Prologue / stolen bytes (6 B): `55 8b ec 56 8b f1`. `GameSetupScreen` vtable `0x9d0d10` slot 0 (`+0x00`). |
| `0x657da0` | `GameSetupScreen::submit_chat` | `__thiscall(screen)`, `ret` (`0x657f5a`), `void` | Prologue / stolen bytes (6 B): `55 8b ec 83 ec 14`. Reads edit box `[screen+0x650]` via `0x4874f0` (`__thiscall`, `ret`, prologue `56 8b f1 e8`) and clears via `0x4879d0` (`__thiscall`, `ret 4` at `0x4879fe`, prologue `55 8b ec 57 8b f9`) using `0x9ae6b0` (`""`). |
| `CommHandler + 0xd0` / `+ 0xd54` | `role` (`5` = lobby active) / `GameSettings*` | `int` / `void*` | Verified in `0x583f10`, `0x584c70` (`0x584e26`), `0x588187`, and `0x583640`. |
| `GameSettings + 0xb0 + slot*0x68` | `mPlayerSlots[0..7]` | struct (`0x68` B stride) | Verified in `0x598310`, `0x656192..0x656267`, `0x597dab`, `0x433210`, `0x58370b`: `+0x0c` 12-byte string `{char *ptr; size_t len; size_t cap}`, `+0x20` `uint64_t` UID, `+0x54` `int` status (`2`/`3` human per `0x598910`, `6` spectator per `0x597bb5`). |

Implementation: `wololoader/src/mpcheck.c`, `wololoader/src/autobuild.c`, `wololoader/src/lobby.c`.

### Host mod list / Match Host (0.7.5): no new game addresses

The host's mod list (`modsync.c`, `modlist.c`) travels through the addresses of the table above only: sent with `0x588030` as lines `[WLS] @mods <part>/<parts>|<chunk>` (settings lines of a pretend mod "@mods": hidden by the same filters, dropped by a 0.7.4 client as settings of a mod it does not have), received in the `0x5844a0` hook before the game sees the packet. The Match Host / Install Pack screen (`ui_sync.c`) uses the ScreenPanel addresses of "Mods screen v2" (ctor `0x489d50`, vtable `0x9b24ac` slots 17/27/28, `0x48a8e0`, `0x48a1c0`, `0x491250`, deferred delete `0x4382e0`). Not verified: which player slot is the host, so a list is accepted from any lobby player (as the `[WLS]` settings are); it is only applied when the player presses Match Host. The lobby destructor hook (`0x64a540`) now also clears the Active Mods return screen, so "Back" never returns to a deleted lobby.

## Autostart / Single-player quick launch (`autostart.c`, verified in disassembly 2026-11-24)

All addresses below were verified against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump`) and `re/out/decompiled.c`.

| Address / Offset | Role | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x9d66a8` + `17*4` (`0x9d66ec`) | `MainMenuScreen` vtable slot 17 (`tick`) | `void __thiscall(screen)`, `ret` (tail `jmp 0x490890`, `ret` at `0x490a2b`) | `.rdata` at `0x9d66ec` = `b0 8b 6e 00` (`0x6e8bb0`). Prologue of `0x6e8bb0`: `56 8b f1 83 be 7c 02 00 00 02`. Replaced in-place via vtable slot patch. |
| `0x43c0d0` | `ScreenManager::get_current` | `void* __thiscall(mgr)`, `ret` (`0x43c0d2`) | Bytes `8b 01 c3` (`mov (%ecx),%eax; ret`). Called by `0x48a8e0` (`0x48a8e7`) on `[0xada4b4]`. |
| `0x6e36b0` | Single Player -> Standard Game handler | `void (void)`, `ret` (`0x6e37b8`) | Prologue `55 8b ec 6a ff 68 82 00 96 00`. Reached from submenu functor `0x9d6fbc` slot 2 (`0x6e45e0: add $4,%ecx; jmp 0x6e36b0`). Fetches profile SP `GameSettings*` via `[0xaf2b24]` -> `0x61f3c0`, calls `0x613810`, `0x57ec60`, allocates `GameSetupScreen` (`0xbe0`), constructs via `0x647430(DAT_00aeefb8)`, activates via `0x48a8e0`. |
| `0xaf2b24` / `0x61f3c0` | Profile manager / `get_sp_GameSettings` | `void* __thiscall(profile)`, `ret` (`0x61f3e6`/`0x61f3eb`) | Prologue `56 8b f1 8b 4e 2c`. Deref chain in `0x6e36d9..0x6e36e9`: `p1=[0xaf2b24]`, `p2=[p1]`, `idx=[p2+0x10]`, `arr=[p2+0x14]`, `profile=arr[idx]`. |
| `0x610c70` | `GameSettings::reset_to_defaults` | `void __thiscall(settings)`, `ret` (`0x610d5e`) | Prologue `56 8b f1 57 6a 0d`. Resets mode=0, map=13, resolved=-3, size=1, diff=`[0xaf28d0][4]`, players=2, res=0, pop=200, vis=0, ages=0, cheats=(isMP==0). |
| `0x6133c0` | `GameSettings::set_game_mode` | `void __thiscall(settings, int mode)`, `ret 4` (`0x613472`) | Prologue `55 8b ec 6a ff 68 59 97 90 00`. Writes `[+0xac]=mode` and releases scenario ptr `[+0x430]` when non-scenario. |
| `0x6134b0` | `GameSettings::set_num_players` | `void __thiscall(settings, int count)`, `ret 4` (`0x6135a0`) | Prologue `55 8b ec 6a ff 68 08 0c 94 00`. Writes `[+0x3f0]=count`, sets non-human slots `< count` to Computer (`+0x54=4`) with default AI script (`0x4a42d0` -> `0x615780`), closes slots `>= count` (`0x615800`). |
| `0x6135b0` / `0x613650` | `set_resolved_map` / `set_chosen_map` | `void __thiscall(settings, int id)`, `ret 4` (`0x6135bd`/`0x61365d`) | Write `[+0x94]` (`mResolvedMapType`, `-3` = resolve at launch) and `[+0x98]` (`mUserChosenMapType`). Map IDs from `0x418de0..0x41a600` (`MAPTYPE_ARABIA=9`, `BLACKFOREST=12`, `COASTAL=13`, `ISLANDS=19`, `ARENA=29`, `NOMAD=33`, etc.). |
| `0x613810` | `GameSettings::init_sp_setup` | `void __thiscall(settings)`, tail `jmp *0xc(%eax)` | Prologue `56 8b f1 6a fd`. Called by `0x6e3702` right before `0x57ec60`. |
| `0x57ec60` | `CommHandler::enter_setup` | `void __thiscall(comm, void **settings, void **lobby, char flag)`, `ret 0xc` (`0x57efa9`) | Prologue `55 8b ec 6a ff 68 96 c0 92 00`. For SP (`[settings+0x408]==0`): sets `[comm+0xd0]=2`, stores refcounted `settings` at `[comm+0xd54]`, assigns local player to slot 0 (`0x615820`). |
| `0x607490` | `CivChoice::setFromInt` | `void __thiscall(CivChoice*, int civ_id)`, `ret 4` (`0x6076a4`) | Prologue `55 8b ec 6a ff 68 d9 e7 93 00`. Called on `slot + 0x58` (verified at `0x6159b3: lea 0x58(%esi),%ecx; call 0x607490`). |
| `0xaf28d0` | Difficulty object pointer array `[0..4]` | `void**` (refcounted objects, rc at `+4`) | Initialized in `0x608270` with string IDs `0x2bd0..0x2bd4`: `0=Hardest`, `1=Hard`, `2=Moderate`, `3=Standard`, `4=Easiest`. Swapped at `settings+0x8c` with refcount inc/dec (`0x6584f0`). |
| `GameSettings` fields | `+0x8c`..`+0x40f` | verified in serializer `0x610d00..0x611e00` & dropdowns `0x64a670` | `+0x8c` `mrefDifficulty` (`Difficulty*`), `+0x90` `mMapSize` (`0=Tiny..6=LudiKRIS`, `0x7d4540`), `+0x94` `mResolvedMapType`, `+0x98` `mUserChosenMapType`, `+0x9c` `mVisibility` (`0=Normal, 1=Explored, 2=All Visible`, `0x64d890`), `+0xa0` `mResourceLevel` (`0=Standard, 1=Low, 2=Medium, 3=High`, `0x64cf40`), `+0xac` `mGameMode` (`0=RM`), `+0x3f0` `mNumPlayersExcludingGaia`, `+0x408` `isMultiPlayer`, `+0x40f` `mCheatsEnabled`. `PlayerSlot` (`+0xb0 + i*0x68`): `+0x00` team, `+0x4c` color, `+0x54` status (`1=Closed, 2=Human, 4=AI`), `+0x58` `CivChoice`. |
| `0x655180` | `GameSetupScreen::start_clicked` | `BYTE __thiscall(screen)`, `ret` (`0x6551b5`/`0x6551f6`), `al=1` ok | Prologue `56 57 8b f9`. Calls `0x6554c0` validation (`0x656040`), plays civ jingle (`0x6599c0`), sets `[screen+0x8a4]=timeGetTime()` and `[screen+0xbd6]=1`. On the next frame `GameSetupScreen::action` (`0x656c60`) -> `0x6600d0` launches the SP match via `0x6571f0`. |

Implementation: `wololoader/src/autostart.c`, `wololoader/scriptorium/api.c`, `wololoader/scriptorium/launcher.c`, `wololoader/scriptorium/ui/basic.js`.

## Hot reload (`hotreload.c`, `civs.c`, `files.c`, verified in disassembly 2026-11-24)

All addresses below were verified against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump`) and `re/out/decompiled.c`.

AoE2 HD 5.8 does not keep `empires2_x2_p1.dat` loaded at the Main Menu: `Game::create_and_init_world` (`0x62e5d0`) creates a fresh `World` (`[game + 0xc8]`) for every match, savegame, editor, campaign, or Tech Tree, and `Game::destroy_world` (`0x62e9f0`) frees it on return. The global `TShape` SLP cache (`0xada0f8`) is weak and evicts unit/icon SLPs once `GameScreen` and `World` are gone.

| Address / Offset | Role | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x5d5890` | `GameDataSet::ctor` (`0xdc` B, vtable `0x9c9854`) | `__thiscall(this, 13 DWORDs)`, `ret 0x34` (`0x5d5a7c`), returns `this` (`0x5d5a6b: mov %esi,%eax`) | Prologue / stolen bytes (5 B): `55 8b ec 6a ff` (`55 8b ec 6a ff 68 67 6e 93 00`). Called twice at startup in `0x5d8ac0` (Original & Expansions); inserts into RB-tree `0xaf266c`. Hook records `GameDataSet*` pointers so hot reload can zero cached CRC32 at `+0x10`. |
| `0x5d5f20` | `GameDataSet::getCrc` | `__thiscall(ds)`, `ret` (`0x5d6084`), `DWORD` | Prologue `55 8b ec 6a ff 68 50 70 93 00`. Verified at `0x5d5f4d`: `mov 0x10(%ebx),%eax; test %eax,%eax; jne 0x5d6069`. Zeroing `*(DWORD*)(ds + 0x10) = 0` forces fresh `.dat` CRC32 computation for MP lobby checks (`0x584a40`, `0x64f0e0`, `0x656040`). |
| `0x5c9640` | `CivRegistry::register_civ` | `__cdecl(pkg, id, mp3, nameStr, bonusBase, t1, t2, playable)`, `ret` (`0x5c97c7`), `void` | Prologue `55 8b ec 6a ff 68 06 50 93 00`. Looks up `id` in `0xaf25ec` (`0x59c990`): if found, skips `Civilization::ctor` (`0x5c96af: jne 0x5c96fc`), else allocates `Civilization(0x3c)` via `0x8d47df` and calls `0x5c9330`. Always allocates `DlcPackageCivilization(0x24)` via `0x8d47df`, sets `+0x08=civ`, `+0x0c=pkg`, `+0x10=desc_sid`, and links to `civ+0x24` (`0x5ca090`) and `pkg+0x98` (`0x475300`). |
| `0x5c9330` | `Civilization::ctor` (`0x3c` B, vtable `0x9c91e8`) | `__thiscall(civ, id, mp3, nameStr, bonusBase, t1, t2, playable)`, `ret 0x1c` (`0x5c9485`), returns `this` | Prologue `55 8b ec 6a ff 68 8b 4f 93 00`. Stores raw `mp3` pointer at `+0x0c`, `nameStr` at `+0x10`, `bonusBase` at `+0x14`, `t1` at `+0x18`, `t2` at `+0x1c`, `playable` byte at `+0x20`; pushes `t1` and `t2` onto `0xaf25e0..0xaf25e8` (`0x5c93f1..0x5c944b`, calling `0x479f30` on realloc) and inserts into `0xaf25ec` (`0x5c9ee0`). |
| `0x5ca1a0` | `DlcPackage::remove_pkg_civ` | `__thiscall(pkg+0x98, DlcPackageCivilization*)`, `ret 4` (`0x5ca1fb`), `void` | Prologue `55 8b ec 53 56 8b 75 08 8b d9`. Uses `0x427930` (`node + 0x14`) to unlink from `pkg+0x98` intrusive list, decrements `node->rc` (`+4`), calls `node->vtable[0]()` at 0. |
| `0x5ca140` | `Civilization::remove_pkg_civ` | `__thiscall(civ+0x24, DlcPackageCivilization*)`, `ret 4` (`0x5ca19b`), `void` | Prologue `55 8b ec 53 56 8b 75 08 8b d9`. Uses `0x56f350` (`node + 0x1c`) to unlink from `civ+0x24` intrusive list, decrements `node->rc` (`+4`), calls `node->vtable[0]()` at 0 (frees via `0x8d480f`). |
| `0x427930` / `0x5d2ef0` | `DlcPackageCivilization` `pkg+0x98` link / next | `__cdecl(node) -> node+0x14` / `__stdcall(node) -> *(void**)(node+0x14)`, `ret 4` (`0x5d2f01`) | `0x427930`: `55 8b ec 8b 45 08 83 c0 14 5d c3`. `0x56f350`: same with `add $0x1c, %eax` (`civ+0x24` link). |
| `0xaf25e0..0xaf25e8` / `0x479f30` | Unique-tech `std::vector<int>` / `insert_at` | `__thiscall(vec, int *pos, const int *val)`, `ret 8` (`0x47a0c0`), `void` | Prologue of `0x479f30`: `55 8b ec 6a ff 68 70 ff 90 00`. Truncating `*(int**)0xaf25e4` back to vanilla count and re-pushing active custom civs' `t1`/`t2` keeps `0x5ca0e0` accurate. |
| `Profile + 0x4c..0x58` | Persistent `GameSettings*` slots (4 pointers) | Original SP (`+0x4c`), Original MP (`+0x50`), Expansions SP (`+0x54`), Expansions MP (`+0x58`) | Verified in `0x61f3c0` (`lea 0x4c(,%eax,8)`) and `0x61fc50` (`decompiled.c:428853..429000`). `ProfileManager` at `**(void***)0xaf2b24` holds `Profile**` vector `[+0x14]..[+0x18]`. Each `GameSettings` holds 8 `PlayerSlot`s at `+0xb0 + i*0x68` with `CivChoice` at `+0x58` (verified `0x6159b3`). |
| `0xada190` | `ResourceManager` inline static object | `std::vector<{ str_obj*, pkg* }>` (8 B stride) at `[0xada190]..[0xada194]` | Verified in `0x62cef6` (`mov $0xada190,%ecx; call 0x462610`), `0x62cf81..0x62cfa8` (`sounds`, `interface`, `graphics`), and `0x62c930` (`decompiled.c:437695..437698` unloads `sounds`, `graphics`, `terrain`, `interface`). |
| `0x432ab0` | `ResourcePackage` name string compare | `__thiscall(str_obj, const char *name)`, `ret 4` (`0x432ad8`), `BYTE` | Prologue `55 8b ec 8b 55 08 56 57`. Called by `0x462610` at `0x462658` with `ecx = *(void**)(begin + i*8)`. |
| `0x462610` | `ResourceManager::unload_package` | `__thiscall(0xada190, const char *name)`, `ret 4` (`0x462681`/`0x462770`), `void` | Prologue `55 8b ec 6a ff 68 18 be 90 00`. Safe no-op if `name` is not loaded; `ResourcePackage::~ResourcePackage` (`0x462340`) nulls `ResourceFile+0x14` back-pointers. |
| `0x4636f0` | `ResourceManager::load_package` | `__thiscall(0xada190, const char *name, int flag)`, `ret 8` (`0x463c6d`), `BYTE` | Prologue `55 8b ec 6a ff 68 ee c1 90 00`. Scans DRS folder via `0x823d60` (`FindFirstFileA` -> `files.c` hooks). Called with `flag=0` for `sounds`/`graphics`/`interface` in `0x62ce60`. |

Implementation: `wololoader/src/hotreload.c`, `wololoader/src/hotreload_core.h`, `wololoader/src/civs.c`, `wololoader/src/files.c`, `wololoader/src/autobuild.c`, `wololoader/src/basemod.c`, `wololoader/src/iconmerge.c`, `wololoader/src/script.c`, `wololoader/src/ui_mods.c`, `wololoader/src/ui_hub.c`, `wololoader/src/menu.c`.

## Move command (2026-11-25, static analysis; used by Unit:MoveTo, gamecmd.c wl_cmd_move)

- Builder `0x8097d0` (`__thiscall`, sends with `0x80ef70`): packet `{u8 3, u8 player, 2 pad, i32 target id
  (-1 = none), u8 unit count, 3 pad, f32 x @0xc, f32 y @0x10, i32 unit ids @0x14}`, size `0x14 + 4 * count`.
  Verified stores: `0x80986a movb $0x3,(%esi)`, `0x80987c` player byte, `0x8098a4` x, `0x8098b1` y, `0x8098ae` count.
  For a computer player's units the builder writes player 0 (`0x80988f call 0x74e020` is_computer, `0x80989b`).
- Executor: `0x813460` default -> `0x809fe0` switch case 3 -> `0x80bdd0`. The unit list reader `0x80dad0`
  takes the ids from the packet when the player byte is 0 (logs "Units defined inside command with
  offset"), so Gaia units can be moved the same way. Unit id = `[unit+8]` (the builder reads it there).
- Not yet verified in game.

## Game mode table relocation & Win/Defeat (`gamemodes.c`, `gamecmd.c`, verified in disassembly 2026-11-25)

All addresses, raw bytes, calling conventions, `ret N` sizes, and return values below were verified directly against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump` + full-binary PE scan) and `re/out/decompiled.c`.

### 1. Static `RefPtr<GameMode>[12]` table (`0xaf28dc..0xaf290b`)
- Relocated in `DllMain` (before `.CRT$XCU` `0x41e400` runs) to `g_mode_table[64]` (`WL_MODE_CAP = 64 = 0x40`, fits both signed `imm8` in `6a XX` <= 127 and `uint8` savegame/replay serialization `0x697800`/`0x68df70` <= 255).
- Adjacent globals `0xaf28d0..0xaf28d8` (`std::vector<RefPtr<Difficulty>>`) and `0xaf290c..0xaf2914` (`std::vector<pair<int,float>>` game speeds, ctor `0x41e4c0` / `0x41e4df`) are unrelated and untouched.
- Exhaustive 48 patched instructions (0 references outside `.text`):
  - **Lifecycle (8)**: `0x41e42c` (`6a 0c`), `0x41e430` (`68 dc 28 af 00`), `0x93ee75` (`6a 0c`), `0x93ee79` (`68 dc 28 af 00`), `0x9a847e` (`6a 0c`), `0x9a8482` (`68 dc 28 af 00`), `0x60a243` (`bf 0c 00 00 00`), `0x60a248` (`be dc 28 af 00`).
  - **Per-slot init read/write pairs in `0x608bf0` (24)**: slots `0..11` (`8b 0d <slot>` / `89 35 <slot>`, `disp32` at `+2`) at `0x608d5c`/`0x608d70`, `0x608f1b`/`0x608f2f`, `0x60910e`/`0x609122`, `0x6092c1`/`0x6092d5`, `0x609470`/`0x609484`, `0x6095f0`/`0x609604`, `0x6097c7`/`0x6097db`, `0x609977`/`0x60998b`, `0x609b22`/`0x609b36`, `0x609d18`/`0x609d2c`, `0x609ee4`/`0x609ef8`, `0x60a0f6`/`0x60a10a`.
  - **Indexed table reads (15, `disp32` at `+3`)**: `0x522757`, `0x567281`, `0x5b6a90`, `0x5df7e2`, `0x60d00d`, `0x60dddd`, `0x60f0aa`, `0x60f3a0`, `0x6133fe`, `0x64b6ab`, `0x65b67d`, `0x70252e`, `0x76a75b`, `0x7d347f`, `0x7d3529`.
  - **Direct slot-5 (Campaign) read (1, `disp32` at `+2`)**: `0x7311b9` (`8b 0d f0 28 af 00`, `mov 0xaf28f0, %ecx` in `0x730600`) -> `&g_mode_table[5]`.

### 2. Hooked & called functions for `GameMode` (`0x5c` bytes, vtable `0x9cc924`)

| Address | Function | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x608bf0` | `GameMode::init` | `__cdecl(void *out)`, `ret` (`0x60a1f2`), returns `out` (`mov %edi,%eax`) | Prologue (5 B): `55 8b ec 6a ff`. Called from `0x81b0a4` (`push %esi; call 0x608bf0; add $4,%esp`). Post-hook constructs custom modes `12..` with `refcount (+4) = 1`. |
| `0x608a30` | `GameMode::ctor` | `__thiscall(this, id, is_scen, f40, is_rm, elo, sp_vic*, mp_vic*, name*, tip*)`, `ret 0x24` (`0x608b33`), returns `this` | Prologue (10 B): `55 8b ec 6a ff 68 da ed 93 00`. Sets `refcount = 0`; caller must set `*(int*)(obj+4) = 1`. Deep-copies victory `std::vector<int>` via `0x608980` and `LocalizedString` via `0x432970`. |
| `0x60f2f0` | `GameSettings::validate` | `__thiscall(settings)`, `ret` (`0x60f845`), `void` | Prologue (5 B): `55 8b ec 6a ff`. Reads `table[settings+0xac]` unchecked at `0x60f3a0`; pre-hook clamps invalid/unloaded mode IDs to `0`. |
| `0x6133c0` | `GameSettings::set_game_mode` | `__thiscall(settings, int mode)`, `ret 4` (`0x613472`), `void` | Prologue (5 B): `55 8b ec 6a ff`. Reads `table[mode]->+0x34` at `0x6133fe`; pre-hook clamps invalid/unloaded mode IDs to `0` (protects savegame/replay load `0x68df70`). |
| `0x64b659` | `call 0x426d40` in `GameSetupScreen::init_controls` (`0x64a670`) | `__cdecl(void *ref_ptr)`, `ret`, returns `Dropdown*` | Original 5 B: `e8 e2 b6 dd ff` (`call 0x426d40`, whose body is `55 8b ec 8b 45 08 5d c3`). Runs right after Sudden Death and right before the dropdown tooltip loop (`0x64b661..0x64b810`), which reads `g_mode_table[id]->tooltip` (`+0x20`). |
| `0x47b690` | `Dropdown::add_item` | `__thiscall(dd, const char *text, int id)`, `ret 8` (`0x47b6fc`), `void` | Prologue (10 B): `55 8b ec 6a ff 68 58 06 91 00`. Appends mode display name and numeric ID to `[screen+0x6f4]`. |

### 3. Lockstep `Player:Win` / `Player:Defeat` (`gamecmd.c`)

| Address | Function | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `0x750580` | `RGE_Player::loss_if_game_on` | `__thiscall(player)`, `ret` (`0x75058d`), `void` | Full body (14 B): `80 79 35 00 75 07 8b 01 6a 02 ff 50 04 c3`. If `[player+0x35] == 0`, calls `player->vtable[1](2)` (`TRIBE_Player::set_game_status`, `0x748a40`). Invoked by marked `0x05` packet `WL_MARK_DEFEAT` (`0x5d`). |
| `0x7558a0` | `RGE_Player::win_game_now` | `__thiscall(player)`, `ret` (`0x7558ad`), `void` | Full body (14 B): `80 79 35 00 75 07 8b 01 6a 01 ff 50 04 c3`. If `[player+0x35] == 0`, calls `player->vtable[1](1)`. On same tick `0x72be70` sets `world+0x78 = 1` and defeats remaining players. Invoked by `WL_MARK_WIN` (`0x5e`, `team=0`). |
| `0x7558b0` | `TRIBE_Player::win_game_now_team` | `__thiscall(player)`, `ret` (`0x755954`), `void` | Prologue (14 B): `55 8b ec 51 53 56 57 8b d9 e8 e2 ff ff ff`. Calls `0x7558a0` on `this` and mutually allied players with `[+0xf8] != 0`, and `0x750580` on all others. Invoked by `WL_MARK_WIN` (`0x5e`, `team=1`). |

Implementation: `wololoader/src/gamemodes.c`, `wololoader/src/civs.c`, `wololoader/src/gamecmd.c`, `wololoader/src/gameapi.c`, `wololoader/src/script.c`, `wololoader/src/ui_mods.c`. Not yet verified in-game.

## Lobby map lock & enemy player (`gamemodes.c`, verified in disassembly and in a hidden game 2026-11-26)

| Address | Name | Notes |
|---|---|---|
| `0x658ab0` | `GameSetupScreen::set_map_style` | `__thiscall(screen, int style)`, `ret 4` (`0x658ca3`). Style 2 = Custom: takes the first entry of the Custom map list (vector of entry pointers at `screen+0x88c/+0x890`, refcount at entry+4), sets map type `0x3b` (`0x613650`), copies entry+0x10 string -> settings+0x24 (file name, e.g. `LastStandArena.rms`), entry+0x24 -> settings+0x38, entry +0xc/+0x1c/+0x20/+0x30 -> settings +0x20/+0x30/+0x34/+0x44, then calls `0x657af0`. |
| `0x657af0` | `GameSetupScreen` settings-changed handler | `__thiscall(screen)`, plain `ret` (`0x657cda`, `0x657d97`), 35 callers. Stolen 10 B: `55 8b ec 6a ff 68 ae eb 94 00`. |
| `0x60e3a0` | `GameSettings::get_map_style` | `__thiscall(settings)`, returns 2 while map type is `0x3b`. |
| `0x6134b0` | `GameSettings::set_player_count` | `__thiscall(settings, n)`, `ret 4` (`0x6135a0`). `+0x3f0 = n`; slots < n with status not in {2,0,4,6} (`0x9c4420`) become Computer (`0x615780`), slots >= n closed (`0x615800`). |
| `0x748a40` | `TRIBE_Player::set_game_status` | `__thiscall(player, int status)`, `ret 4` (`0x748d11`); 2 = lost. Stolen 10 B: `55 8b ec 6a ff 68 e1 bf 96 00`. |
| String type | `{char *data; int len; int cap}` | copy `0x432970` (`__thiscall(dst, src)`, reads `[src+4]` as length); empty data = `0xad0380`. |

## Gatherable custom resources: unit panel & `random_map.def` (`resbar.c`, `files.c`, verified in disassembly 2026-11-26)

All addresses, offsets, and instruction bytes below were verified directly against `AoK HD.exe` 5.8 (`i686-w64-mingw32-objdump`) and `re/out/decompiled.c`.

### 1. Bottom-left unit panel (`TRIBE_Panel_Object`, vtable `0x9d9488`)

| Address / Offset | Role | Convention / `ret N` / Return | Evidence (verified bytes & details) |
|---|---|---|---|
| `GameScreen + 0xb10` | `TRIBE_Panel_Object*` pointer | field | Verified in `GameScreen::ctor` at `0x6b464c..0x6b4657`: `68 f0 54 9d 00` (`push 0x9d54f0` `"Panel_Object"`), `89 87 10 0b 00 00` (`mov [edi+0xb10], eax`). |
| `0x713f00` | `TRIBE_Panel_Object::draw` (vtable slot 15 `+0x3c`) | `__thiscall(panel)`, plain `ret` (`0x715a81`), `void` | Prologue: `55 8b ec 6a ff 68 ca 6b 96 00`. Resets drawn row count at `0x713f90` (`c7 87 d4 0b 00 00 00 00 00 00`, `mov [edi+0xbd4], 0`). Skips normal draw when `[panel+0xc04] == 2` (`0x713fbb`: `80 bf 04 0c 00 00 02`), `[panel+0xbf4] == NULL` (`0x713fd0`: `8b 8f f4 0b 00 00`), or `[*(panel+0xbf0)+0x254] > 1` (`0x713fde..0x713feb`: `8b 97 f0 0b 00 00; 83 ba 54 02 00 00 01; 7e 0c`). |
| `0x714c58..0x71516e` | Deposit (`command_attribute == 1`) resource row | inside `0x713f00` | Reads `master = [obj+0xc]` (`8b 50 0c`), `cmd_attr = [master+0x97]` (`8a 8a 97 00 00 00`), checks `cmd_attr == 1` (`0x714ca0`: `80 f9 01`) and `class != 0x28` (`0x714ca9`: `66 83 7a 16 28`). At `0x7150bc`: reads `int16 rid = [obj+0x50]` (`0f bf 40 50`), bails out on `cmp eax, 0x38; ja 0x715a55` (`83 f8 38 0f 87 87 09 00 00`). Reads `float amt = [obj+0x48]` (`0x715154`: `f3 0f 10 41 48`), rounds via `addss xmm0, [0x9afd68]` (`0.5f`, `f3 0f 58 05 68 fd 9a 00`) + `cvttss2si` (`f3 0f 2c c0`). |
| `0x715783..0x715a53` | Villager/unit (`cmd_attr` in `{3,4,5,6,7,9,12}`) carried row | inside `0x713f00` | Checks `[obj+0x10] == [panel+0xbf0]` (`0x715783`: `8b 41 10 3b 87 f0 0b 00 00`), skips garrison display if `([master+0xa4] & 1) != 0` (`0x715795`: `f6 82 a4 00 00 00 01`), reads `float amt = [obj+0x48]` (`0x71582d`: `f3 0f 10 41 48` and `0x715a2b`: `f3 0f 10 46 48`), checks `(int)(amt + 0.5f) > 0` (`0x715901..0x715913`), reads `int16 rid = [obj+0x50]` (`0x71592e`: `0f bf 46 50`), bails out on `cmp eax, 0x39; ja 0x715a55` (`83 f8 39 0f 87 1a 01 00 00`). |
| `0x7167c0` | `TRIBE_Panel_Object::draw_item` (vtable slot 52 `+0xd0`) | `__thiscall(panel, row, pic, mode, v1, v2, v3, v4, help)`, `ret 0x20` (`0x716c12`), `void` | Prologue: `55 8b ec 6a ff 68 ab 6c 96 00`. Skips `row > 3` (`0x7167f6`: `83 ff 03 0f 8f f8 03 00 00`). Draws icon at `(panel->x + 15, panel->y + 72 + row*20)` (`0x716824..0x71684b`: `[ebx+0xb8]+0xf`, `[ebx+0xbc]+(row*5+0x12)*4`). Draws text at `(panel->x + 57, panel->y + 74 + row*20)` (`0x716b83..0x716ba2`: `[ebx+0xb8]+0x39`, `[ebx+0xbc]+row*20+0x4a`) using font 6 via `[0xada2a8]` -> `0x472020(6)` (`0x716b03..0x716b0b`, `0x472026`: `8b 04 81`) -> `HFONT` at `[fwrap+8]` (`0x716b4b`: `ff 77 08`), `SetBkMode(TRANSPARENT)` (`0x716b15..0x716b1a`), black ink from `0xada500` (`0x716b20..0x716b42`). Increments `[panel+0xbd4]` (`0x716bf1`: `ff 83 d4 0b 00 00`), so `[panel+0xbd4]` equals the exact next free row index `r`. |
| `0x472020` | `FontManager::get_font(int idx)` | `__thiscall(fm, idx)`, `ret 4` (`0x47202a`), `void*` | Full body: `55 8b ec 8b 45 08 8b 04 81 5d c2 04 00`. |

### 2. RMS `random_map.def` loose-file loading

| Address / Offset | Role | Evidence (verified bytes & details) |
|---|---|---|
| `0x9cb7e8` | `"random_map.def"` string in `.rdata` | Referenced at `0x5fe00e`: `68 e8 b7 9c 00` (`push 0x9cb7e8`), `0x5fe018`: `e8 f3 09 00 00` (`call 0x5fea10`). |
| `0x5fea10` -> `0x5e21e0` -> `0x5e24f0` -> `0x5d6df0` | Dataset path resolution | Formats `"%s\\%s"` with dataset dir (`"gamedata_x2"` `0x9c9b10` / `"gamedata_x1"` `0x9c9a78`) and `"random_map.def"` under storage `0x0e` (`resources\_common\drs\`). |
| `0x824b71` / `0x827239` | Win32 file probe & open | `0x5d6df0` checks existence via `0x823720` -> `0x8249f0` -> `0x824b71` (`ff 15 68 c1 9a 00`, `call [FindFirstFileA]`). `0x5fea10` opens via `0x5fe520` -> `0x826d10` -> `0x826e60` -> `0x827239` (`ff 15 e4 c1 9a 00`, `call [CreateFileA]`). AoE2 HD 5.8 ships `gamedata_x1\random_map.def` and `gamedata_x2\random_map.def` as loose files (no `.drs` archives), so `files.c`'s IAT redirect serves `wololoader\cache\random_map_x2.def` / `random_map_x1.def` directly. |

Implementation: `wololoader/src/resources.c`, `wololoader/src/resbar.c`, `wololoader/src/files.c`, `wololoader/src/gameapi.c`, `wololoader/src/script.c`, `wololoader/src/autobuild.c`, `wololoader/src/hotreload.c`, `wololoader/examples/CrystalMines/scripts/main.lua`. Not yet tested in-game.

## Top resource bar art (`resbar.c`, measured 2026-11-29, checked in the hidden game)
- `TRIBE_Panel_Inven` = `[GameScreen+0xb0c]`, rect `+0xb8/+0xbc/+0xc0/+0xc4`; at 1366x768 the log gives x=0 y=0 w=392 (Age badge `[screen+0xc6c]` x=667).
- It draws frame 6 of `game_b<civ>.slp` (392x25, hotspot (-2,-1) from the SLP frame header), so frame x 0 is screen `inv_x+2`.
- Frame layout (decoded frame and screenshots agree): 9 px bevel separators at frame x `77k-3 .. 77k+5` (k = 1..4), 68 px black interiors, the population interior is frame 314..386 (73 px), right end cap frame 387..391. Rows: bevel `inv_y+0..3`, black interior `inv_y+4..20`, bevel `inv_y+21..25`. Numbers end 1 px before the next separator. The 0.7.4 code assumed boxes at `inv_x+77k-3` (frame coords used as screen coords), so its copied boxes were 2 px off and carried slices of the neighbouring digits.
- The game's surface treats byte 3 = 0xff as transparent (same finding as `uikit.c` `blend_image`, 2026-11-28): `AlphaBlend` leaves 0xff on opaque pixels, so resource icons showed only their semi-transparent edges. `resbar.c` now blends by hand and writes byte 3 = 0.
- Cost (hidden game, Giant map, `make CFLAGS+=-DWL_RESBAR_PERF`, average of 256 paints): the boxes are now composed off screen and re-composed only when a value, the layout or the "+N" state changes; otherwise one BitBlt. `wl_resbar_paint` went from 0.28-0.33 ms to 0.08 ms per paint in Clash of Empires (3 boxes, about 0.3% -> 0.09% of a 90 ms frame) and from 0.13 to 0.034 ms in Napoleonic Wars (1 box). The same build times uikit's paint hook: getting the context plus `under_restore` 2.2-4.9 ms (Clash of Empires) / 0.15 ms (Napoleonic Wars), the Lua UI tree 2.2-2.7 / 4.8 ms, `0x49e4b0` 0.04 ms. The overlay cost is there, not in the resource boxes.

## Overlay paint cost (`uikit.c`, measured 2026-11-29, hidden game, `-DWL_RESBAR_PERF`)
- `0x49e7b0` (context HDC) -> `0x49e6c0` -> `0x44eb40`: the draw area's GetDC (surface lock). It costs 0.03..9 ms per paint and varies between runs of the same build and mode (seen 3..5.5 ms and 0.03 ms in Clash of Empires, 0.05 and 6..9 ms in Last Stand), with nothing of ours inside it. `under_restore` itself: 0 ms (no World elements) / 0.11 ms (Napoleonic Wars, 25 minimap labels).
- Element drawing was 2.3..4.8 ms, of it DrawText 1.6..3.7 ms (about 37 us per call). Now each root subtree and each element have a render cache keyed by what they show plus the surface pixels under them before drawing (two entries: the game repaints under a panel only every other paint). A hit is one read-back + memcmp + at most one BitBlt. Tree: Clash of Empires 2.8 -> 0.43..0.55 ms, Napoleonic Wars 4.8 -> 0.87..1.09 ms, Last Stand 2.3 -> 0.39..0.52 ms.
- `-DWL_UI_VERIFY` draws every cache hit the old way too and compares: 29000 (Napoleonic Wars, with camera scrolling and zoom), 8000 (Clash of Empires), 3500 (Last Stand) hits, 0 pixels different.

## Changelog window and self-update (`changelog.c`, `menu.c`, verified in disassembly 2026-11-28, not yet run in game)
- **TextPanel mouse**: vtable `0x9b28a4` slot 27 (+0x6c) = `0x4841a0` Panel::mouse_down `__thiscall(panel, button, x, y, a, b)`. It needs `[+0x1c]` visible, byte `[+0xc9]` enabled (base ctor `0x482d4d`: `WORD [+0xc8] = 0x100`), `[+0x24]` (base ctor `0x482b7b`: 1); for button 1 it calls slot 36 (+0x90) with `(x, y, a, b)`. TextPanel slot 36 = `0x496bc0` (`ret 0x10`): only notifies the parent (`slot 49`, code 1) when a scrollbar is attached (`[+0x1c4]`), else does nothing. menu.c gives the main menu label a vtable copy (60 slots + RTTI) with its own slot 36 (returns 1 = handled) and opens the window from MainMenuScreen::tick (slot 17, chained after autostart.c).
- **TextPanel scrollbar**: `0x495700` `thiscall(panel, scrollbar, char)` `ret 8` stores `[+0x1c4]`/`[+0x1c8]`, sets `[+0x24] = scrollbar != 0`. Screen helper **`0x48d840`** `thiscall(screen, textpanel)` `ret 4`: creates a 20 px scrollbar with `0x48fa90` and attaches it with `0x495700(sb, 1)`, returns the scrollbar. HistoryScreen body: `0x6cd11b` (result at `+0x28c`), topic list `0x6cc979`.
- **TextPanel scroll**: `0x496d00` `thiscall(panel, int mode, int n, int flag)` `ret 0xc`, top line `[+0x1b8]`, visible lines `[+0x1bc]`. Modes: 0 +n, 1 = n, 2 +1, 3 -1, 4 page down, 5 page up, 6 top, 7 last. Wheel: slot 32 `0x496c10` (delta > 0 -> mode 3, < 0 -> mode 2). Scrollbar events: TextPanel slot 49 `0x495c10`.
- **TextPanel fonts**: `0x495560` `thiscall(panel, Font *f[4])` `ret 4` copies 4 fonts to `[+0x200]` (adds refs, releases old). Index = markup style (bit0 bold, bit1 italic). Font table `[0xada2a8]`, `0x472020` `thiscall(table, id)` `ret 4` returns `Font*` (no ref). History body uses `0x1a, 0x21, 0x22, 0x23` (`0x6cd006..0x6cd0b8`). `0x472500` (label factory fonts) fills all 4 with one id, so labels made by `0x48ff40`/`0x48fe60` have no bold until `0x495560`. `0x495120` `thiscall(panel, h)` `ret 4` returns the height rounded to whole lines (history: `0x6cd0df`).
- **Markup**: `0x773f70` knows tags `b` and `i` as **toggles** (`0x9b10c8` "b", `0x9b10d0` "i"; style bits flip), plus tooltip tags (cost, hp, attack, range, armor, piercearmor, garrison); anything else shows "<unknown tag>"/"<invalid tag>". So bold = `<b>text<b>` (history texts do this); `</b>` is an unknown tag. Every `>` ends a tag even outside one: `<`/`>` must not appear in plain text.
- **Panel cursor**: Panel::mouse_move `0x4842d0` (slot 28 +0x70) passes the ref-counted cursor at `[panel+0xec]` to the cursor manager `[0xad20c0]` (`0x456520`, current at `+0xc`) when the point is inside; the screen's mouse move `0x490800` uses cursor 6 while `[screen+0x1d9]`. Cursors: `0x48c340` returns `[0xada4b8]`, `0x48c350(ecx=that, &out, idx)` refs `(*[[0xada4b8]]+8)[idx]`. 19 Cursor objects (+4 refs, +0xc index, +0x18/+0x1c hotspot) = frames of mcursors.slp (interface 51000.slp): 0 arrow, 1 hourglass, 2 crosshair, **3 gauntlet hand**, 4 sword, 5 target, 6 arrow+?, 7 hammer, 8 axe, 9 shield, 10 mace, 11..18 move/rally/garrison arrows and flag. Verified 2026-11-28 (SLP decoded, array dumped, hover logged idx 3). menu.c sets 3 on the main menu label.
- **ScreenPanel mouse slots** (used by ui_mods.c since 0.7.5): vtable slot 27 (+0x6c) mouse down `0x4907c0` `thiscall(btn, x, y, a, b)` `ret 0x14` (calls `0x48d630` then Panel::mouse_down `0x4841a0`), slot 28 (+0x70) mouse move `0x490800` `thiscall(x, y, a, b)` `ret 0x10`, slot 17 tick. x, y are pixels in the same space as ScaleRect `0x491190` output (checked against panel rects, 2026-11-28). A screen that answers 1 from mouse down for its own picture "buttons" keeps the click from the game's panels.
- **Game quit**: main menu Exit handler `0x6e90c0` `__fastcall(MainMenuScreen*)`, plain `ret`, prologue `55 8b ec 6a ff 68 68 80 94 00`. Deletes the screen only if ecx != NULL, queues a functor (vtbl `0x9d70f0`, slot 2 `0x6e4700`) and calls `0x5404e0(ecx=[0xaf2c58])` = `SendMessageW([obj+0x10] HWND, WM_CLOSE)`. changelog.c "Quit and update" calls it with NULL.

## Resign command (`gamecmd.c`, verified in disassembly 2026-11-28)

| Address | What | Notes |
|---|---|---|
| `0x805785` | `RGE_COMMAND_RESIGN` registration | `push 0xb`: command type 0x0b. |
| `0x80a052` | dispatcher 0x809fe0 case 0xb | `jmp 0x80d270` (resign executor). |
| `0x80d270` | resign executor | packet `+1` player id (player table `[world+0x184]` at 0x80d3d1..0x80d3d8), `+2` comm id (`[game+0x750+id] = 1` at 0x80d2b2), `+3` dropped flag (0x80d2ba). |
| `0x808720` | resign packet describe | "Resign(pId=%d, commId=%d, dropped=%d)" from bytes +1, +2, +3. |

## Removing objects without a death (`gamecmd.c` `wl_remove_object_now`, verified in disassembly 2026-11-28)

Object vtable slots (RTTI vftables found with `re/scripts/rtti.py`): RGE_Static_Object `0x9eab30`, RGE_Combat_Object `0x9c44bc`, TRIBE_Combat_Object `0x9eb5d0`, TRIBE_Building_Object `0x9eb090`. Object state byte `[obj+0x4c]`: 2 = ready, 3..6 dying/dead, 7 = flagged for deletion (removed on the next world update).

| Address | What | Notes |
|---|---|---|
| slot 29 `+0x74` | destroy: remove at once | `__thiscall(obj)`, plain ret. Base `0x8b2c90` (prologue `55 8b ec 6a ff 68 70 e9 99 00`; skips if `[obj+0x4c] >= 7` at 0x8b2cbb; logs "Object flagged for deletion"; hp `[obj+0x34]` = 0; `push 7; call [vtable+0x68]` at 0x8b2dd8; `ret` at 0x8b2e05). Action/Combat override `0x4b03a0` (`call 0x4ad280` then `jmp 0x8b2c90`). TRIBE_Building override `0x8bc370` (`0x8c0250` if `[+0x27d]`, `[vtable+0x394]` if state 2, `call 0x4b03a0`, `call 0x88cb80`, `ret` at 0x8bc3b1). No dying sprite, rubble, corpse or sound. The game uses it itself, e.g. the random map generator removing placed objects (`0x839690`). |
| slot 26 `+0x68` | set_object_state `0x8b7570` | `__thiscall(obj, byte state)`, `ret 4`. |
| slot 30 `+0x78` | kill: hp = 0 | base `0x8b2e10`; TRIBE_Combat/Building `0x8c56a0` (skips classes 0x2a and 0x3a, then `jmp 0x8b2e10`). The object then dies normally (death animation, rubble). |
| slot 220 `+0x370` | player delete | TRIBE_Combat `0x8c47b0`: skips classes 0x3a, 1, 0x3c, 0x2a; `[obj+0x1d8] = 1`; `jmp [vtable+0x78]` (kill). Called by the delete command executor `0x8140d0` (command 0x6a), so `Unit:Delete()` kills. |

## Batched Lua commands (`gamecmd.c`, `cmdq.c`, verified in disassembly 2026-11-28; run in a hidden game, single player)

| Address | What | Notes |
|---|---|---|
| `0x80c650` | attack/order executor (command 0) | `__thiscall(proc, pkt)`. `0x80c65c push 0x14` (ids offset), `0x80c65f lea esi,[eax+8]` (count byte), `0x80c665 movzx eax,byte [eax+1]` (player byte), `0x80c66f call 0x80dad0`. Target id `[pkt+4]` (`0x80c6c8`), x/y `[pkt+0xc]`/`[pkt+0x10]`. |
| `0x80bdd0` | move executor (command 3) | same call: `0x80bddc push 0x14`, `0x80bddf lea esi,[eax+8]`, `0x80bdf1 call 0x80dad0`. |
| `0x80dad0` | unit list reader | `__thiscall(proc, player, u8 *count, pkt, ids_offset)`, `ret 0x10` (`0x80df71`); prologue `55 8b ec 6a ff 68 20 10 99 00`. Player 0 or `>= [0xaae07c]` (`0x80db3d test eax,eax; je 0x80dc94`): ids read from the packet ("Units defined inside command"), no cache. Other players: count stored at `[proc+0x120+player]`, ids copied to `[proc+0x12c+player*0xf0]` (`0x80dbea`, `0x80dbfc imul eax,eax,0xf0`, loop `0x80dc10..0x80dc21`, no bound check: 60 ids max); count `0xff` reads that cache back (`0x80db53 cmp cl,0xff`). |
| `0x7d61e0` | order grouping (called by both executors) | prologue `55 8b ec 81 ec 54 02 00 00`. Returns at once when the FIRST id is not an object (`0x7d6225 push [esi]; call 0x733bf0; test eax,eax; je 0x7d6c93`) or has no owner (`0x7d623a mov eax,[eax+0x10]`). Count clamped to 60: `0x7d625e mov [ebp-0x128],0x3c; call 0x451610` (`0x451610` = min of two ints by pointer, `cmovge`). Formation clustering only when the owner's switch `[player+0x1a90]` is not 0 (`0x7d644c cmp dword [eax+0x1a90],0; jne 0x7d6490`). |
| `0x8161d0` | create executor (command 4) | `__thiscall(proc, pkt)`, `ret 4` (`0x81624a`). type `movsx [pkt+2]`, player `movzx [pkt+4]`, master = `[[player+0x14]+type*4]`; `0x8161f5 cmp byte [master+0x70],1` -> z = 9.0 (`0x816203 mov [pkt+0x10],0x41100000`) else `[pkt+0x10]`; `0x816240 call [vtable+0x98]` (type, x, y, z, 1). |
| `0x8ea484` | free | `jmp 0x8f5610` = CRT free (`HeapFree([0xde3028], 0, p)`, import `0x9ac254`). The send `0x80ef70` frees the previous packet with it (`0x80efd9`); partner of calloc `0x8ea479` (`jmp 0x8f6e4c`). |
| `0x80ebfc` | sender cache test in `0x80ebc0` | `movzx eax,word [cmd+0x28]; test ax,ax; jle 0x80ec4d`: with count 0 the next order of the player carries its unit ids again. gamecmd.c zeroes `[cmd+0x28]` after an explicit list for a human player (as overflow.c does after its clones). |

Wololoader packets built on this (layouts in `src/cmdq.h`): an order (command 0 / 3) with 2..60 ids and
`0x4c` ('L') in header byte 2: the executor hook drops ids that no longer resolve, runs the game's
executor with the owner's `[+0x1a90]` at 0 and restores it; a batch create `{u8 5, u8 player,
u8 flags, u8 0x7a, u8 count, 3 pad, count * {i16 type, f32 x, f32 y}}` (at most 25 records, 258 bytes),
executed record by record like `0x8161d0`. No packet is larger than 260 bytes (= the game's own
60-unit order). Hidden-game run (2026-11-28, single player): 160 creates as 7 packets all created;
move and attack batches of 60 + 30 (human owner, player byte 1) and 60 + 10 (computer owner, player
byte 0) executed for every unit. Not run with two machines.

Unit hit points: float `[unit+0x34]` (zeroed by the destroy slot `0x8b2c90`; read by `gameapi.c ga_scan`, in the
hidden game a Town Center showed 2400.0 and dropped under attack).

## Statistics screen (`AchievementsScreen`, `ui_stats.c`, verified in disassembly 2026-11-28)
The end-of-game "Achievements" screen (tabs Score, Military, Economy, Technology, Society, Timeline).
- RTTI `AchievementsScreen`, vtable `0x9d3ae4` (59 slots), size `0x788` (dtor `0x69f570` frees 0x788). Ctor `0x69dae0`
  `thiscall(this, a, b)` `ret 8`, prologue `55 8b ec 6a ff`, returns this (`mov eax,ebx` at `0x69f3da`, ebx = this).
  Callers (both `E8 rel32`, followed by `push eax; call 0x48a8e0`): `0x54394f` (`new 0x788` at `0x543923`) and `0x663979`.
  ui_stats.c patches these two calls (no detour) and swaps the vtable of the new screen.
- Slots: 15 (+0x3c) draw `0x69f800` thiscall(this) `ret` (calls `0x489f80`, then draws tab art and icons with SLP frames;
  the TextPanels are drawn after it, over the art); 27 (+0x6c) mouse down `0x69fcf0` thiscall(btn char, x, y, a, b) `ret 0x14`
  (btn 1: hit-tests the 6 tab labels -> `0x6a08e0(tab)` + `0x6a0710`, then `0x4907c0`); 28 (+0x70) mouse move `0x69fe00`
  thiscall(x, y, a, b) `ret 0x10` (tab hover colours via `0x6a0720`, status line text; clears the status line on every move);
  49 event `0x69f750`; 17 tick `0x6a0530`.
- `0x6a08e0` set tab: thiscall(this, tab) `ret 4`; tab 1..6 (jump table `0x6a2a78`, 7 entries: 7 = close screen).
  Writes `[this+0x27c]=tab`, resets glow flags / per-row data, sets the title label, headers, cells, then (tail `0x6a1518`)
  hides every row/cell/header and shows rows 1..n-1 with cells and headers `col < [this+0x280]` (not for tab 6).
  `[this+0x27c]` is read only by the draw (tab frame selected = `tab == i+1`, row markers when `tab != 6`) and by
  mouse move (`switch` for column help; other values show nothing): an id outside 1..7 is safe (ui_stats.c uses 8).
- Fields: `+0x27c` tab, `+0x280` visible cell columns, `+0x2d0` title TextPanel under "Achievements" (vtbl+0xd4 = string id),
  `+0x298 + (col + row*8)*8` "best value" glow flag (frame 6 drawn over the cell; rows 1..8 = `0x2d8..0x4d7`, reset loop
  `0x6a09a0`), `+0x4d8 + row*0xc` per-row {0x68ca30, 0x68cb20, 0x68cb90}, `+0x558..0x56c` the 6 tab TextPanels,
  `+0x558 + (row*8 + col)*4` cell TextPanels (row = player 1..8; `0x6a2aa0(this, row-1, col, int)` `ret 0xc` writes
  `itoa` via slot 54), `+0x678 + col*4` column hover panels (help text via `0x484d60`), `+0x698/+0x6bc + (row-1)*4` row
  panels, `+0x6e0 + col*4` 8 column header TextPanels, `+0x700` status line TextPanel (bottom left), `+0x714` tab SLP
  (frame 2i selected / 2i+1 normal for tab i), `+0x720` click sound, `+0x73c` row count (players + 1), `+0x740` player array.
- Surface lock: SLP drawing must be between `0x450820` thiscall(surface `[this+0xc]`, tag `0x9d3c90` "scr_ach::draw") `ret 4`
  (returns nonzero when locked) and `0x451530` thiscall(surface, tag) `ret 4`; without it `0x45a560` crashes at `0x458cb9`.
- Tab art: `0x45a560` thiscall(slp, surface `[this+0xc]`, x, y, frame, 0, `0xada164`) `ret 0x18` (frame checked against
  `[slp+0x1c]`). Positions (800x600 layout) x `0x52,0xbe,0x12a,0x196,0x203,0x26e`, y `0x206..0x209`;
  `0x69f600(x)` cdecl = x*1025/800+171, `0x69f630(y)` cdecl = y*768/600 (floats `0x9d3cc4..0x9d3ccc`, `0x9d393c`, `0x9bdee8`).
- Tab labels: `0x48fe60(screen; screen, &out, "", 0x50 + i*0x6c, 0x217, 0x64, 0x3c, font 0xb, 1, 1, 1)` `ret 0x2c`, then
  `0x4955c0` text, `0x484d60` help, `0x4951d0(0,0,0)` `ret 0xc`, `0x4849d0()` `ret`, vtbl[4](1) (`0x69e6a0..0x69e7db`).
  Colours `0x4971c0` thiscall(panel, Color *main, Color *shadow) `ret 8`: normal main `0xada508`, shadow `0xada500`,
  hover main `0xada8b8` (`0x6a0720(tab)` `ret 4`). Sound `0x6a0710` thiscall(this) (tail jmp to `[[this+0x720]]`->vtbl[2]).
- TextPanel slot 3 (+0xc) `0x484870` hit test thiscall(x, y, char) `ret 0xc` (rect `+0xb8 x, +0xbc y, +0xc0 w, +0xc4 h`,
  needs `+0x1c` visible); slot 4 set visible `0x496ec0`; slot 54 SetText `0x497040`.
- ui_stats.c (0.7.5): when `Game.SetModeStats` has data, a 7th tab (Military art frames 2/3 at x `0x2da`, y `0x209`; label
  at `0x50 + 6*0x6c`) selects tab 1 through `0x6a08e0`, sets `[0x27c]=8`, clears the glow flags and writes title, headers,
  cells and the summary (status line) into the game's own TextPanels.

## Unit icons (Game.UnitIcon, 2026-11-29)

Verified in the disassembly (objdump) and against the dat (`tools/datfile.py`, civ 0 and civ 1):

| Address / field | What | How verified |
|---|---|---|
| `int16 [master+0x54]` | unit type's icon frame (dat `icon_id`) | Selection panel `0x7165ef`: `movsx eax, WORD PTR [ecx+0x54]` with `ecx = [edi+0xc]` (the selected unit's master, `0x716590`), pushed as the frame argument of the icon draw `call 0x7197c0` at `0x71660d`. Dat values match: Knight 38 -> 1, Militia 74 -> 8, Castle 82 -> 7, Packed Trebuchet 331 -> 29, Battle Elephant 1132 -> 228, Elite Battle Elephant 1134 -> 246. |
| `[player+0x10]` / `[player+0x14]` | master count / master array (`master = [[player+0x14] + type*4]`) | FINDINGS `0x540c90` row; create executor `0x8161d0`. |
| `0x6b421f..0x6b4232` | `GameScreen::ctor` loads SLP `0xc62a` (50730) into `[screen+0xabc]` | `push 0xc62a; push 0x9d53f4; lea eax,[edi+0xabc]; call 0x6b88f0`. The train buttons use it (`0x6bb5df mov edx,[ebx+0xabc]` -> `0x6c9200`); `0x6c14b0` returns `[ecx+0xabc]`. |
| `0x7165a7` | building-like masters (`[master+0x97]` 2 or 10) take another sheet (`0x6c1470`, `[screen+0xac0+civstyle*4]`) | Not used by Game.UnitIcon (units only). |
| `gamedata_x2\50730.slp` | 249 frames (36x36, 8-bit, properties 0/0x10/0x18), `interface\50730.slp` has only 134 | As for 50706 (building icons): HD 5.8 reads gamedata_x2 first. |
| `interface\50500.bina` | JASC-PAL text palette (256 colours); player colour ramps at `16*player + 0..7` (16 blue, 32 red) | File read. |

Implementation: `wololoader/src/uniticon.c` (decoder tested natively with `tools/test_uniticon.c`: frames 1, 8, 13, 17, 27, 29, 33, 43, 50, 74, 228, 246 render as the expected units).

## Scenarios from mods (`scenarios.c`, `files.c`; verified in disassembly and in a hidden game 2026-11-29)

No new hook: mod scenarios are served through the existing file IAT hooks (listing merge + CreateFileA redirect) as `resources\_common\scenario\<name>`.

| Address / field | What | How verified |
|---|---|---|
| `0x8250b0` | file-system folder table: folder id `0x17` = `"resources\_common\scenario\"` | `FUN_0043dac0("resources\\_common\\scenario\\")` then `FUN_00820060(&s, 0x17, ...)` (decompiled). The scenario descriptor of a hand-picked scenario held `23` in its first field. |
| `0x5ea230` / vtable `0x9ca71c` | scenario file-type catalog (`[0xaf273c]`, built in `0x81c540`): handlers for `.scn` `.scx` `.scx2` `.aoe2scenario` (strings `0x9ca76c/0x9ca790/0x9ca7b4/0x9ca7d8`) | ctor pushes the four strings; slot 2 `0x5ea760` enumerates with `0x823d60(pattern, 0x17, &out, 0x41)` -> FindFirstFileA. In game: `listing ...\resources\_common\scenario\*.scx: +1 mod file(s)`, then `redirect ...` on open. |
| `GameSettings+0xac == 3` | Scenario game mode | `0x657b29 cmp DWORD PTR [edi+0xac],0x3` in `GameSetupScreen::refresh`; `0x65fcf7 cmp [mode+0x8],0x3`. Logged mode=3 in game. |
| `GameSettings+0x0c` | scenario descriptor `{int folder_id; GameString name {char*,len,cap} @+0x10; int key @+0x1c}` | `0x657b45 lea eax,[edi+0xc]` passed to `0x659d30`, which compares `desc+0` with `info+0x8`, `desc+4` with `info+0xc` (`0x432a40` string equal) and `desc+0x10` with `info+0x18`. Logged in game: `{23, 'Frontier Trial.scx', 629114368}`. |
| `0x657af0` | `GameSetupScreen::refresh`, `void __thiscall(screen)`, plain `ret` (`0x657cda`) | Prologue `55 8b ec 6a ff 68 ae eb 94 00`. When mode is 3 it recomputes `desc+0x1c` from the name (`0x657b6c call 0x43a790`, written back at `0x657c0a`) and resolves the descriptor into `+0x430` via `0x659d30` (`__thiscall(screen, desc*)`, `ret 4`). Autostart with `desc+0x1c = 0` came back with the right key and a non-NULL `+0x430`. |
| `GameSettings+0x430` | refcounted resolved scenario info; name string at `info+0xc` | setter `0x6135c0` (`__thiscall(settings, info**)`); cleared by `set_game_mode 0x6133c0` for non-scenario modes. |
| `0x432970` | GameString assign `__thiscall(dst, const GameString *src)`, `ret 4`, returns `dst` | Reads only `src->ptr` / `src->len` (`0x432984`, `0x432998`), allocates via `0x4331e0`. |
| `0x65f730` | multiplayer-only scenario sync (Steam workshop id at `screen+0xbc0/0xbc4`) | Not used; noted because it also calls `0x659d30`. |

Implementation: `wololoader/src/scenarios.c` (capture at game start from `[[[0xaf2c58]+0x98]+0xd54]`, autostart), `files.c` `add_mod_scenarios` (key `_common\scenario\<name>`; a file of that name in the game folder wins). Tested in a hidden game: Standard Game > Scenario list and Map Editor > Edit Scenario list show the mod's `.scx`, the match starts, `Game.Scenario()` = file name, autostart `"scenario"` starts `.scx` and `.aoe2scenario` files. Multiplayer not tested.

## Scenario and campaign files (`scriptorium/ui/scnformat.js`; verified 2026-11-30)

Read/write codec for `.aoe2scenario` / `.scx2` / `.scx` and `.aoe2campaign`. `node wololoader/tools/test_scnformat.js "<game>"`
reads every scenario and campaign under `<game>/resources` and checks that header, body and campaign table write back
byte-identical (98/98: 49 `.scx` in `drs/gamedata_x1|x2`, 8 campaigns, their 41 scenarios; body versions 1.21..1.26).
The layout and the field list are in the comments of `scnformat.js`. Verified in the hidden game:

| What | How verified |
|---|---|
| The game loads a file whose body we re-deflated (our deflate bytes differ from the game's) | rewritten copy of a game-saved 1.26 file and a new file from `ScnFormat.blank()` both start and play (autostart, briefing screen, match) |
| Starting resources the game uses: per-player `f32[7]` after the map = food, wood, gold, stone, orex, goods, pop limit | wrote 1111/2222/3333/4444: the resource bar showed food 1111, wood 2222, gold 3333, stone 4444. The older `i32` table (gold, wood, food, stone, ...) is kept equal |
| Starting age values: 3 = Feudal Age, 4 = Castle Age (2..6 = Dark..Post-Imperial seen in the game's files, 0 = default) | top bar showed "Feudal Age" / "Castle Age" |
| Player colour index: `startRes[p].color` and `players3[p].diplo2[8]` (0 blue .. 7 orange) | colour 5 -> purple units and building |
| Civ id `players[p].civ` (5 = Japanese) | Japanese Town Center art in game |
| Instructions text (s16, NUL at the end, CRLF) and title (`origFilename`, shown on the briefing scroll) | briefing screen showed both |
| Trigger fields: effect location = f[14] x, f[15] y; areas = x1, y1, x2, y2 (effect f[16..19], condition f[9..12]) | Create Object at (34, 58) put the knight 4 tiles straight up the screen from a TC at (30, 62); Objects in Area over (33..38, 65..68) fired for villagers at y 66.5 |
| Display Instructions: text (s32 with NUL), f[12] seconds, f[22] line (0 top, 1 middle) | both messages showed on their lines |
| Objective: trigger isObjective 1, description = text | shown in the Objectives window |
| Map orientation: tile (x, y) on screen at ((x + y) * w/2, (y - x) * h/2) (x towards the top right) | a Town Center at (42, 209) on a 220 map has the map edge to its bottom right, as in the editor |

Campaigns (verified in the hidden game 2026-11-30): the game lists custom campaigns from folder id `0xb` =
`resources\_common\campaign\` (decompiled `FUN_0043dac0("resources\\_common\\campaign\\")` then
`FUN_00820060(&s, 0xb, ...)` next to the scenario folder `0x17`); `files.c add_mod_campaigns` serves `<mod>\campaigns` there
(listing `...\campaign\*.aoe2campaign: +1 mod file(s)`, then redirects of `<name>.aoe2campaign` and `<name>.json`).
A campaign written by `writeCampaign` (deps `[0, 1]`) is listed under Community Campaigns, its chapters play, winning
chapter 1 opens chapter 2. `<name>.json` `ButtonPlacementInfo`: `ScenarioName`, `RolloverDetails` and `x, y` are used
(x, y = top left of the button in 1366 x 768 screen pixels: 200, 560 put the flag foot at about 230, 640). The picture
keys (`BackgroundImageFileName`, `MenuBannerFileName`, `Mouse*BorderImageFileName`) were not opened at all (no
CreateFile/D3DX call seen for them), so the parchment map stays. JSON parser of that file: `0x54ebe0` (decompiled).

Not verified: opening our files in the game's own Scenario Editor, triggers written by us,
players3 `diplo2[0..7]` (left as read). Mod civs in a scenario: civ 35 / 36 played as Monklanians / Woodlanders (names in the game's chat window).

## Trigger effects used by Lua (`gameapi.c` ga_look_at / ga_set_diplomacy; static pass by a Sonnet worker, bytes rechecked, used in a hidden game 2026-11-30)

| Address | What | How verified |
|---|---|---|
| `0x867b60` | trigger effect executor `__thiscall(effect, world)`, `ret 4` (`0x868c64`); `eax = type - 1`, `cmp 0x23`, `jmp [eax*4 + 0x868c68]` (36 cases); field i at `[effect + 0xc + 4*i]`, text/sound pointers `+0x70/+0x74` | disassembly; called from trigger tick `0x8673f0` (`0x867b47`) |
| `[world+8]` | saved (`0x867bb1`), set to 0 (`0x867be9`) and restored (`0x868c44`) around every effect; `0x812bf0` sends no command while `[[cmdproc+4]+8] != 0` | disassembly; without the same save/zero/restore `SetDiplomacy` sent nothing in game |
| `0x74d150` | Change View (case `0x8681d6`): `__thiscall(player, float x, float y)`, `ret 8` (`0x74d25b`), prologue `55 8b ec f3 0f 10 55 08 0f 57 db`; clamps to the map, smooth scroll of that player's own camera (`[player+0x110/0x114]`, animated by `0x74e5f0`) | bytes checked; `p:LookAt(90, 60)` moved the hidden game's view (minimap box) to that spot |
| player vtable slot 5 = `0x748980` | Change Diplomacy (case `0x867c22`): `__thiscall(player, target, stance)`, `ret 8` (`0x7489a3`), prologue `55 8b ec ff 75 0c 8b 81 dc 1a 00 00` (vtable `0x9dbc7c`, `+0x14`); sends command `0x67` via `0x812bf0` (`[[player+4]+0xc0]`), executed by `0x814610`: stance 0 ally / 1 neutral / 3 enemy, one direction | bytes checked; in game the chat said "<player 2> changed diplomatic stance with you to Ally" |
| `0x7558a0` | Declare Victory (case `0x86816e`) `__thiscall(player)` | static only, not used |
| `0x6bf910` | Display Instructions (case `0x86840f`) `__thiscall(screen [0xaf3d90], text, sound, seconds, panel)`, `ret 0x10` | static only, not used |

`zoom.c`, verified in disassembly and in a hidden game 2026-11-29)

No zoom/scale option exists in HD 5.8 (strings: only `IsZoomed`, a user32 import; `setcamaccel` is scroll speed).
How the map is drawn:
- Map view = `TRIBE_Main_View` (`[GameScreen+0xb04]`, ctor `0x86c480`, size `0x4b8`), vftable `0x9e6a74` (RTTI). At 1366x768 its rect is `0,32 1366x561` (between top bar and bottom panel).
- `RGE_View::draw` `0x879700` draws into the view's own buffers `view+0x140/0x144` ("DX9 Game View Color buffer #%d") and `+0x148/0x14c` (attribute). They are created in `0x878ec0` (called only from set_rect `0x87d8b0` at `0x87d8e9`) with the ROOT panel size: `0x483d10` `__thiscall(panel, int out[2])`, `ret 4`, returns `out` (walks `[panel+0x10]` to the root, copies `+0xc0/+0xc4`), called there at `0x879300 0x87930e 0x879333 0x879344` (then `0x450390(ds, w, h, 7, 0)`).
- Terrain is drawn on the GPU: `0x85d480`, `D3DXMatrixOrthoLH(viewport w, viewport h)`, `SetViewport(ts+8)`; viewport and terrain helpers come from the view rect in set_rect (`0x8789d0(0,0,w,h)`). Render targets "Terrain render surface" `[ds+0x1c]` / "Terrain attribute surface" `[ds+0x20]` are made by `0x452eb0` (`__thiscall(ds)`, plain ret, prologue `55 8b ec 6a ff 68 10 af 90 00`) with `[ds+0x50]/[ds+0x54]` (`0x452f16/0x452f19`); called at `0x452749` (device reset `0x452450`) and `0x45619e`. `ds` = TDrawSystem `[0xad20b4]`; `[ds+0x50]/[ds+0x54]` = render size = back buffer size (CreateDevice params `0x453c10`).
- Frame `0x4548b0`: CombineTerrainSprite effect `[ds+0x248]` gets g_TerrainTexture `[ds+0x1c]`, g_SpriteTexture `[ds+0x268]`, g_AttributeTexture `[ds+0x26c]` (set from the view buffers by `0x4551f0`, which also sets g_SpriteBufferSize from the texture's GetLevelDesc), palette; `DrawPrimitive(TRIANGLELIST, 0, 2)` with the quad VB `[ds+0x23c]` built in `0x4554b0` (pre-transformed, UV 0..1, back buffer rect `[ds+0x64..0x70]`). Then the UI composition pass `0x452900` on top.
- Mouse: client -> render coords in `0x455d20` (`[ds+0x64..0x70]` -> `[ds+0x50/0x54]`); window messages `0x483c50`, cursor query `0x540960` `__thiscall(game [0xaf2c58], POINT*)`, `ret 4`.

So the zoom (factor s) needs no shader change: world buffers get the size root/s, the view gets the rect `(x/s, y/s, w/s, h/s)`, the game draws a larger (s < 1) or smaller (s > 1) area and the combine quad (UV 0..1) scales it to the screen. UI untouched. Range since 2026-11-29 (second round): 250% .. the furthest step the GPU allows (see "Wider range" below).

| Patch | What |
|---|---|
| vftable `0x9e6a74` slot 1 (`0x87d8b0`, `__thiscall(view, int r[4])`, `ret 4`) | set_rect: scales the rect of the zoomed view. Calling it again with the game's rect re-creates buffers/viewport at the new size (same path as a resize; `[view+0x1a4/0x1a8] = -9999` forces a full redraw). |
| slot 15 (`0x86d150`, `__thiscall(view)`, plain ret) | draw: tracks the match's view (`== [[0xaf3d90]+0xb04]`); a new view starts at 100%, terrain targets back to full size. |
| slots 9 (`0x8857c0`, `(out, x, y)`, `ret 0xc`), 27 (`0x4841a0`, `(btn, x, y, a, b)`, `ret 0x14`), 28 (`0x4842d0`, `(x, y, a, b)`, `ret 0x10`), 29 (`0x885e50` -> `0x484480`, `ret 0x14`), 30 (`0x4840b0`, `ret 0x14`) | tooltip / mouse down / move / up / dbl: x, y divided by s. The base handlers hit-test inside the slot (`this->slot3 0x484870(x, y, 1)` against `+0xb8..+0xc4`), so the test stays exact. |
| calls `0x452749`, `0x45619e` -> `0x452eb0` | zoom in: terrain targets created with `[ds+0x50/0x54]/s` (values restored after the call). Zoom out: screen size, see below. |
| calls `0x879300 0x87930e 0x879333 0x879344` -> `0x483d10` | view buffer size root/s. |
| calls `0x86d228 0x86d7c9 0x8766cf 0x879ff0 0x87aa86` -> `0x540960` | cursor divided by s: all compare with the view rect and pick (`0x87cbd0` / `0x887660`) with `p - rect.left/top`. |
| NOT `0x885318` | edge scrolling `0x885220` compares the cursor with the root size (`0x483d10` at `0x8852f9`) in screen pixels: must stay unscaled (scaled, the camera ran off to the right). |

Input: game window `[[0xaf2c58]+0x10]` subclassed; Ctrl+wheel (`MK_CONTROL`) and Ctrl+PageDown/PageUp, only while the screen manager's current screen (`[[0xada4b4]]`) is the GameScreen. Ctrl tracked from WM_KEYDOWN/UP (with slow frames `GetKeyState` was already up). uikit.c (Lua map clicks) converts its points with `wl_zoom_view_point`.

Tested (hidden game, WineD3D, 1366x768, single player): 100 -> 90 -> ... -> 50% and back, a second match after Play Again (starts at 100%, terrain correct), click-select, box select (2 villagers), right-click move flag on the clicked spot, house placement ghost under the cursor and foundation built there, tooltips, F10 menu, quit to the statistics screen. Fog edge drawn fully.
Known limits (first round, minimap fixed in the second): the minimap rectangle took the new size only at the next camera move. Not tested: DXVK (the approach only uses the game's own buffers, no D3D calls), multiplayer (no game state is touched), other resolutions, the scenario editor (its view is not zoomed; terrain targets go back to full size when another view draws). Point sampling makes thin lines shimmer at 60-50%.

### Wider range: 250% .. whole map (second round, 2026-11-29, hidden game, WineD3D 1366x768)

What limited zooming out further, found by stepping down to 9% on Normal and Giant maps:

| Limit | Evidence | Fix in `zoom.c` |
|---|---|---|
| Terrain chunk list: static array of **100** pointers at `0xddefe8` (next globals: float vector `0xddf178` (init `0x85e9b5..0x85e9c9`), guard `0xddf184`, object `0xddf188`) | `0x85d9f0` (terrain tile pass) collects the visible 20x20-tile chunks (`[0xab1f20]` = 20 in `.data`) with `mov [ecx*4+0xddefe8],eax` at `0x85dcf8` (bytes `89 04 8d e8 ef dd 00`), no bound check; count = `(x1/20 - x0/20 + 1) * (y1/20 - y0/20 + 1)` of the visible tile rect (`view+0x194..0x1a0`, set by `0x87ddb0`) clamped to the map (`0x456810` max 0, `0x451610` min map size). Read back at `0x85dde0` and `0x85dea8` (`8b 0c bd e8 ef dd 00`). Giant (240) zoomed out: 13 x 13 = 169 -> wrote past the array. The other branch (`[0xddefbd]` != 0) is never taken (bss, no writer). | disp32 of the three instructions (at +3) pointed at a 1024-entry array (LudiKRIS 25 x 25 = 625). |
| Terrain cut by a straight horizontal line below ~20% (sprites still drawn under it) | Ortho camera `D3DXMatrixOrthoLH(out, w*c, h*c, zn, zf)` at `0x85d6df` (thunk `0x8d3081`) with immediates `mov dword [esp+0xc], 0x447a0000` (zf = 1000, `0x85d685`, bytes `c7 44 24 0c 00 00 7a 44`) and `mov dword [esp+8], 0` (zn, `0x85d68d`). The isometric camera turns screen y into depth, so a tall view leaves the far plane. Clear at `0x85d73f`/`0x85d79d` has flags 1 (colour only): no depth buffer involved. | zf = 1000/s, zn = -1000/s while zoomed out (imm32 at `0x85d689` / `0x85d691` rewritten on each step, 1000 / 0 at 100% and zoom in). |
| Terrain surfaces as large as the world buffers (root/s): memory, and the whole extra frame cost | Logged surface sizes (`IDirect3DSurface9::GetDesc`, wrapper `+0x10`): created as requested up to 9107x5120 (format 21 = A8R8G8B8). Profiled (below): the terrain pass was all of the extra time. | Zoomed out the surfaces keep the screen size; the two `SetViewport` calls of `0x85d480` (`call [ecx+0xbc]`, bytes `ff 91 bc 00 00 00`, at `0x85d751` and `0x85d7ac`; pushed device, `&viewport` = `ts+8`) get a viewport scaled by s. The ortho is built before (`0x85d674..0x85d6df`) from the unscaled size, so the same map part lands in a smaller area; the combine pass samples terrain and sprites with the same UV 0..1. Logged: `0,128 5464x2244 -> 0,32 1366x561` at 25%. |
| World buffers: D3D9 texture size | `IDirect3DDevice9::GetDeviceCaps` (vtable 7): MaxTextureWidth/Height (dwords 22/23) = 16384 x 16384 on WineD3D. Buffers are root/s, so s >= 1366/16384 = 8.3%. | The step list ends at the furthest step rounded up to 0.5% (8.5% at 1366x768). |
| Address space (32-bit, LAA) | `GlobalMemoryStatusEx.ullAvailVirtual`: 3628 MB free at 90%, 2905 MB at 8.5% (Giant): about 5.5 bytes per world-buffer pixel under WineD3D. | A step that would leave < 400 MB (estimate 8 bytes/px) is refused and logged. |
| Minimap rectangle stale until the camera moved | `0x8324c0` (minimap view rectangle) recomputes only when `(short)[[map+0x134]+0x110/0x114]` differs from the shorts `[map+0x188]/[map+0x18a]`; size from `[map+0x18c]` = the main view via `0x87bbe0` (`view+0x17c/+0x17e`, tiles). `0x8329a0` / `0x832d70` reset them to `0xffff`. Minimap = `[GameScreen+0xb08]` (stored at `0x6b44dc` after `0x869c40`), vftable `0x9e6900` (set at `0x869c78`). | After each step `[map+0x188] = [map+0x18a] = -1` (checked: vftable and `[map+0x18c]` == view). |

The whole map at the furthest step: Normal (200 tiles, 12800 x 6400 px) fits in 1366x561 at 8.5%. Large (7040 px tall) shows about 95% of its height, Giant (7680 px) about 88% (the camera centre can be moved, everything renders). Showing all of a Giant map would need s = 7.3% = buffers 18700 px wide, over the 16384 limit.

Performance (frame time averaged over 64 frames; Giant map, all visible, 800 extra units; WineD3D software rendering, so absolute numbers are slow, compare them with each other):

| Zoom | before (0.7.5-dev: surfaces root/s, no cache) | after |
|---|---|---|
| 100% | 86-89 ms | 88-90 ms |
| 50% | 107-117 ms | 84-86 ms |
| 25% | 302-308 ms | 83-86 ms |
| 8.5% | terrain missing (surface over the far plane, chunk list overflow) | 161-238 ms (CPU map draw 31 ms) |

How the hot spot was found: a sampling profiler on the main thread (debug build, removed) showed the time in `LockRect` (`0x4547a0` -> vtable `+0x34`) of the screen draw area (`0x450820` from GameScreen paint `0x6c0de0`) and of the minimap (`0x831ec0` "diam_map::draw"): the CPU waits there for the GPU work of the frame. Skipping the map draw (slot 15) took the 25% frame from 364 to 100 ms; skipping only the terrain call at `0x879e83` (`0x85d480`, GPU terrain mode `view+0x134 == 1`) took it to 96 ms. CPU time inside the map draw was 3-7 ms at 100-25% and 31 ms at 8.5% (all objects of the map are drawn).
Terrain cache: while zoomed out, the call at `0x879e83` is skipped when the camera (`[[view+0x15c]+0x110/+0x114]`, the floats `0x87ddb0` compares) did not move and the last terrain pass is younger than 200 ms (s >= 50%), 350 ms (>= 25%) or 500 ms. The terrain surfaces are render targets that only this pass clears/draws; a never-refreshed terrain looked identical in a screenshot. Fog of war and water update at that rate while zoomed out and the camera stands still.

Label: "Zoom N%" bottom-left of the map view (`rect.y + rect.h - 46`, above the game's help line), GameScreen vftable `0x9d5300` slot 20 chained after uikit.c, same context helpers (`0x49e3c0` / `0x49e7b0` / `0x49e4b0`); save-under restored before the next paint; shown 1.2 s, faded 0.6 s with `AlphaBlend` (constant alpha) over a copy of the pixels under it.

Tested (second round): Normal and Giant maps, every step 250% .. 8.5% and back, no crash; box select at 8.5% (27 archers, the minimap shows the selected units in the boxed area), right-click move at 8.5% (units walk to the clicked spot), click-select and right-click flag on the clicked spot at 250%; minimap rectangle right at every step; label visible and gone after ~2 s. Not tested: DXVK and real GPUs, multiplayer, other resolutions, the scenario editor.

### Far zoom performance (third round, 2026-11-29, after the user's report "zooming out very far causes a lot of problems")

User's real setup (their log): 1920x1080, view 1920x873, steps down to 12% (buffers 16000x7275, the same pixel area as 8.5% at 1366x768 in the hidden test). Their step to 12% took 3 s (`20:54:06 -> 20:54:09`).

Profiled again (sampling the main thread, perf build only: `make CFLAGS+=-DWL_ZOOM_PERF` and a file `<root>\zoomprof`) on a Giant map with 1200 extra units at 8.5%:
- **Unit-outline pass, 30-40% of the main thread.** In the object pass `0x87e9b0` (7420 bytes), after an object is drawn (`0x460c30`), an object with `[item+0x40] != 0` (an occluder) walks the WHOLE draw list `[view+0x390]` (count `+0x74`, items `+0x6c`; the lists `view+0x38c/0x390` are swapped at the end of the pass) and redraws the overlapping objects behind it as outlines (`0x460cb0`), calling `0x457e40` and `0x460fd0` on every iteration: occluders x objects. Hot EIPs `0x8803d6..0x880447` (the bounds test, cache misses on `[ecx+0x1c]`). Fix: the 10-byte test `cmp dword [esi+0x40],0; je 0x880594` at `0x880369` (`83 7e 40 00 0f 84 21 02 00 00`) is replaced by `jmp wl_zoom_outline_stub`; the stub jumps to `0x880594` (after the loop: `mov esi,[esi+4]`, next item; no flags read) while zoomed below 50%, else repeats the test and continues at `0x880373`. Outlines are 1-2 px at those scales.
- `tpnl_inv::draw` (`0x712e80`, the top resource panel) takes ~17% at every zoom level: `GetDC` on its surface (`0x4523e0` via `0x44eb40`, then `0x451040` -> `0x450ed0` builds a span list row by row with `0x8444f0`). Not zoom related (same share at 100%); under WineD3D `GetDC` also waits for the GPU. Left alone (resource bar is another agent's work).
- Waits in `LockRect` (`0x4547a0`) of the screen draw area and the minimap: GPU time of the frame.
- Stepping: each step re-created the view buffers (`0x878ec0`) and terrain surfaces. Now the wheel / keys only set the wanted step (the label shows it at once) and the buffers follow once the input has been quiet for 200 ms: 15 quick Ctrl+PageDown from 100% = one re-creation, 163 ms (hidden test, 15%).

Frame time (avg of 64 frames) and CPU time of the map draw (slot 15), Giant, 1200 extra units, all visible, 1366x768, WineD3D:

| Zoom | before (outlines on) | after |
|---|---|---|
| 100% | 93.9 ms (map draw 3.3) | 92.1 ms (3.5) |
| 50% | 89.4 (4.8) | 89.0 (4.8) |
| 25% | 98.3 (10.1) | 99.5 (8.8) / 91.1 (6.8) |
| 20% | - | 101.1 (9.5) |
| 15% | 174.6 (42.8) | 155.6 (19.0) / 131.5 (16.3) |
| 12% | 215.7 (65.0) | 184.8 (27.9) |
| 10% | 269.8 (98.3) | 203.6 (33.5) |
| 8.5% (furthest) | 333.6 (141.3) | 237.8 (40.8) |

The map draw time is CPU time on the user's own machine (the hidden game runs there); the rest of a far frame is mostly the software renderer (uploads / GPU work of the larger buffers), which a real GPU does much faster. A mostly empty view at 8.5% took 134 ms (map draw 17 ms): the remaining cost follows the number of objects in view.
Default furthest step: **"Far (smooth)"** = world buffers of at most 33.5 M pixels (`FAR_MAX_PIXELS`): 18% at 1366x768 (between the 101 ms at 20% and 131 ms at 15%), 25% at 1920x1080. "Whole map (slow)" keeps the GPU limit (8.5% / 12%). A stored old value ("Whole map") is not one of the new choices, so it falls back to the default.

### Screen panels placed from the view rect (fourth round, 2026-11-29: help box moved when zoomed)

User's screenshot at 150% (1920x1080): the rollover help box ("Patrol / Order your unit(s) to patrol an area. / (Hotkey: Q)") sat high in the map instead of just above the bottom panel. Reproduced in the hidden game (box bottom at the scaled view bottom 21 + 374 = 395 instead of 593 at 1366x768). Two causes, both because the zoomed view's rect `+0xb8..+0xc4` is in world-buffer coordinates:

| Address | What | Fix |
|---|---|---|
| `0x4839e0` | TPanel relayout, `__fastcall(panel)`: `0x485840(spec = panel+0x64, int out[4], panel)` (single call at `0x4839fb`, `__thiscall`, `ret 8`, prologue `55 8b ec 83 ec 30 56`), then `slot1(set_rect)` if the rect changed, recursing into children. | |
| `0x485840` | Layout from a spec: `[spec] == 0xff000000` copies the panel's own rect; otherwise edges are anchored to the parent (`[panel+0x10]`, or the root size `0x483d10`) or to other panels looked up with `0x426d40(id)`, reading their LIVE rect (e.g. `0x485975`: `+0xc4 + +0xbc` = bottom). The help box is anchored to the map view's bottom. | Call at `0x4839fb` patched: while the view is zoomed its rect fields show the on-screen rect (`g_rect`) during the call and are put back after; when the panel being laid out is the view itself and the result equals `g_rect`, the current (scaled) rect is returned so no extra `set_rect` happens. |
| vftable `0x9e6a74` slot 3 = `0x484870` | `TPanel::is_inside`, `__thiscall(panel, x, y, char)`, `ret 0xc`: `x in [+0xb8, +0xb8 + +0xc0)`, `y in [+0xbc, +0xbc + +0xc4)`. Parents call it with SCREEN points to find the panel under the mouse (`0x483d95`, generic panel code) and the view's slot 12 `0x87d7e0` (help ids `+0x398/+0x39c` for a point, `ret 0x20`) calls it with the screen point it got (`0x87d7f5`). Zoomed out, the scaled rect "covered" the bottom panel, so hovering its buttons gave the map's help line and no help box (also seen with the earlier build at 90%). | Slot 3 hooked: screen points are divided by s, except while one of our scaled slot handlers (9, 27..30) runs (their base code calls `this->slot3` at `0x48432b`, `0x4841d8` with the divided point) and for the view's own cursor test at `0x86d23c` (return `0x86d23e`; the cursor from `0x540960` at `0x86d228` is already divided). Callers logged in the hidden game: `0x87d7f5`, `0x483d95` (screen points), `0x48432b`, `0x4841d8` (inside our handlers). |

Chat / "Warning" lines are placed once by the GameScreen layout `0x6c4470` (from the view's `+0xc0` / `+0xc4` at match start, 100%), so they never moved. Tested at 250, 150, 100, 50% and the furthest step (18% default): help box in the same place as at 100%; box select at 40% (4 units) and right-click flag at 150% on the clicked spot. A data breakpoint (debug registers set with `SetThreadContext` from another thread) on `view+0xc4` killed the game under Wine; do not use it.

## Background music (`luagame.c` Sound.PlayMusic, verified in disassembly and in a hidden game 2026-11-29)

| Address | Role | Convention / `ret N` | Evidence |
|---|---|---|---|
| `0x46af90` | `SoundObject::is_playing` | `__thiscall(obj)`, plain `ret`, returns `al` | `lea eax,[ecx+8]; push eax; push 0xada200; call 0x46ab30; add esp,8; ret` (lookup in the playing set). Used by the game's music tick `0x62b1c0` at `0x62b1f9..0x62b207` (`mov ecx,[esi+0x10]; call 0x46af90; test al,al; jne` = still playing, else start the next track). In game: a looped 46 s and a 70 s MP3 restarted right after their end. |
| `0x46aff0` | `SoundObject::request_stop` | `__thiscall(obj)`, plain `ret` | `lea esi,[ecx+8]; ... call 0x46ab30` on set `0xada200`; if found `mov dword [esi],1`. |
| `0xaf2c4c` | `GameMusicManager*` singleton (RTTI `.?AVGameMusicManager@@`) | getter `0x62a830` = `mov eax,[0xaf2c4c]; ret` | Created in `0x62a850` (`operator new(0x1db0)`). Fields: `+0x0c` BYTE playing, `+0x10` current track `SoundObject*`, `+0x14` int track list (`1` = the in-game list `xmusic%d.mp3`, built by `0x62ac10`; seen as 1 in a Random Map match), `+0x9d0/+0x9d4` playlist vector. |
| `0x62b0f0` | `GameMusicManager::stop(list)` | `__thiscall(mgr, int list)`, `ret 4` (`0x62b10e`) | Prologue `55 8b ec 8b 41 14`. Only when `[mgr+0x14]==list` and `[mgr+0xc]!=0`: clears `[mgr+0xc]` and calls `0x46aff0` on `[mgr+0x10]`. With the flag clear the tick `0x62b1c0` starts no new track (`cmp byte [esi+0xc],0; je`). |
| `0x62a9f0` | `GameMusicManager::play(list, force)` | `__thiscall(mgr, int list, int force)`, `ret 8` (`0x62ab2e`) | Prologue `55 8b ec 6a ff 68 69 68 94 00`. New list or `force==1`: releases the track, sets `[+0x14]`, rebuilds list 1 (`0x62ac10`); then if `[+0xc]==0` sets it and starts a track via `0x46ba10`. |
| `0x62abe0` | music on/off switch | `__thiscall(&list, char on)`, `ret 4` | `mov esi,[ecx]; call 0x62a830; cmp byte [ebp+8],0; ... push 0; push esi; call 0x62a9f0` (on) / `push esi; call 0x62b0f0` (off): the calling conventions above. |
| `0x62b1c0` | `GameMusicManager::tick` | `__fastcall(mgr)`-like, `ret 8` | See `is_playing`. Not hooked. |

`Sound.PlayMusic` plays through `0x46ba10` with `chan = 0` (Music slider, see "Per-civ victory sound"), stops the game's list with `0x62b0f0(mgr, [mgr+0x14])` (logged "game soundtrack (list 1) stopped"), checks `is_playing` every frame to loop, and `Sound.StopMusic()` during a match calls `0x62a9f0(mgr, list, 0)` to give the game its soundtrack back. Stopped also when a match starts, when the statistics screen starts its end music (`victory.c` hook `0x6a2e00`) and on the main menu tick (`autostart.c`). The game screen tick `0x6c3310` is not called outside a match, so it cannot notice the end by itself.

## Creation sound of new objects (`gamecmd.c` batched creates, verified in disassembly and in a hidden game 2026-11-29)

| Address | Role | Evidence |
|---|---|---|
| `0x604790` | `RGE_Sound::play` (`RGE_Sound` vtable `0x9cc5a0`, RTTI `.?AVRGE_Sound@@`) | `__thiscall(sound, a, b, c, d, e)`, `ret 0x14` (`0x6049ff`), prologue `55 8b ec 6a ff 68 18 dc 93 00`. First test `0x6047be cmp dword [0xaf2740],0; ja 0x6049e4`: returns without a sound while the counter is above 0. Picks an item of the sound by civ / icon set (`[sound+0xc]` items of 0x20 bytes, probability `+0x14`). |
| `0xaf2740` | sound-off counter | Only read in `0x6047be`; the game raises and lowers it around its own bulk work: `inc`/`dec` at `0x67c574`/`0x67c7ce`, `0x72f39f`/`0x72f79d`, `0x732bfa`/`0x733814`, `0x88bae3`/`0x88bb32` (and a `dec` at `0x67b0e0`). |
| `0x8b8740..0x8b876e` | object init `0x8b8580` plays the master's sound | `cmp byte [0xaeefbc],0; jne skip; mov eax,[ebx+0xc]; cmp dword [eax+0x44],0; je skip; mov ecx,[ebx+0x10]; call 0x74f390; test al,al; je skip; ... mov ecx,[ecx+0x44]; push 1; call 0x604790`: every new object of the local player plays `[master+0x44]` at once. A hook on `0x604790` logged 23 calls from `0x8b8773` (same sound object) for a 23-unit corps made in one batch. |

Wololoader's batched creates (`exec_batch`, packet `0x05` + `WL_SPAWN_MARK`) raise `[0xaf2740]` around the create loop: no sound per unit; the mod plays one cue of its own. Sound only (no game state). Not heard in the test (the hidden game is muted); the gate is the first instruction of `RGE_Sound::play`.

## Map tiles (`gameapi.c` Game.TerrainGrid, verified in disassembly 2026-11-29)

- map = `[world+0x84]`; width int `[map+8]`, height int `[map+0xc]` (bounds test `0x5a7cc7..0x5a7ce5`); row pointers `[map+0x5a8c]` indexed by y; tile = row + x * `0x24`.
- terrain id byte `tile+9`: `0x50fcd8..0x50fce1` `mov ecx,[ecx+0x5a8c]; mov ecx,[eax+ecx]; mov cl,[ecx+ebx+9]` (eax = y*4, ebx = x*0x24), compared with the forest terrains `0xa`, `0x13` ... at `0x50fda9`.
- elevation byte `tile+0xa`: `0x5a7ce7..0x5a7cfe` (`movzx eax, byte [eax+ecx*4+0xa]`, ecx = x*9).
- object count byte `tile+0x11`, object pointers `[tile+0x18]` (`0x50fd2a..`, `0x7695..`).
- Terrain ids land units cannot enter (dat terrain restriction 7, Hand Cannoneer, also 20 Bombard Cannon): 1, 15, 22, 23, 47, 57, 58, 95..99.

## Group orders (`orders.c` Game.TagUnits / Game.OnGroupOrder, verified in disassembly and in a hidden game 2026-11-29)

| Address | Role | Evidence |
|---|---|---|
| `0x8097d0` | build + send the move order (type `0x03`) | `__thiscall(cmd, unit **units, short count, unit *target, float x, float y)`, `ret 0x14` (`0x8098f1`). Prologue `55 8b ec 83 ec 0c` (6 bytes, hooked). Returns at once for `units == NULL` or `count < 1` (`0x8097e1..0x8097f0`); ids from `[unit+8]` (`0x80983d`), target id `[target+8]` or -1 (`0x809852..0x809861`), x/y into the packet (`0x80989f..0x8098b1`), sender cache `0x80ebc0` and send `0x80ef70` only inside. Called from the player's order code `0x74daf2`. |
| `0x809900` | build + send the "order" (type `0x00`, right-click on an object) | same arguments, `ret 0x14` (`0x809a20`), prologue `55 8b ec 83 ec 08` (6 bytes, hooked; units `[ebp+8]` in esi, count `[ebp+0xc]` in bx at `0x809907..0x80990d`). Callers `0x74da53`, `0x74db61`, `0x754c91`. |

A ground move (target NULL) of only the local player's marked units is not passed on (no packet, sender cache untouched) and handed to Lua on the next frame; marked units in any other order are reported (cancel) and the order goes on. Tested (single player, hidden game): the starting corps, drawn up with Form Line, marched in line to a right-clicked point and turned to face the march.

## Labels on the map and the minimap (`uikit.c` World / MinimapAt, 2026-11-29)

- Tile -> screen: the map view is isometric, so the transform is affine. Each paint (only while a World element is shown) three screen points of the view are picked with `RGE_View::pick 0x87cbd0` (the call `uikit.c` already uses for Lua map clicks, `rc 0x33` = terrain) at `(sx, sy)`, `(sx+160, sy)`, `(sx, sy+120)`; the 2x2 matrix is solved and inverted. Hills shift a point by a few pixels. No camera fields are read.
- Minimap: `TRIBE_Diamond_Map_View` = `[GameScreen+0xb08]` (stored at `0x6b44dc` right after `push 0x9d54d0` = panel name `"Diamond_Map_View"`; `operator new(0x274)` + ctor `0x869c40`); panel rect `+0xb8/+0xbc/+0xc0/+0xc4` as for the map view. The map's four corners, projected with the same iso directions, are fitted into that rect. Seen in game: A..E sit on their flags on the minimap.

## Start positions, computer players (2026-11-29)

- `gamemodes.c` records the position (`[obj+0x3c]/[obj+0x40]`) of the Town Center (109/71/141/142) that `"player_start"` removes, per player: `Game.StartPosition(p)`.
- `Player::is_computer 0x74e020` = `cmpl $0x3,0x8(%ecx); sete %al`: Lua `p.IsComputer`.

## Round 3 additions (2026-11-29, verified in disassembly and in a hidden game)

### Unit type attributes (`gamecmd.c` WL_MARK_ATTR, Lua `p:ModifyAttribute`)
| Address | Role | Evidence |
|---|---|---|
| `0x9e7b50` | `RGE_Master_Combat_Object` vtable (RTTI via COL `[vtable-4]` -> `.?AVRGE_Master_Combat_Object@@`) | slots +8 `0x890850` (set), +0xc `0x8909b0` (add), +0x10 `0x890bb0` (multiply); the `RGE_Master_Action_Object` vtable `0x9e7a3c` has its own versions in the same slots (+0xc `0x88de10`). |
| `0x8909b0` | master add-attribute | `__thiscall(master, float value, uint attr)`, `ret 8` (`0x890a18`); `switch(attr & 0xff)` jump table `0x890b6c`: 12 -> `[master+0x154]` (max range, float), 6, 10 (`+0x160`), 0x16 (`+0x158`) ...; other ids go to the base (`0x88de10`), which handles line of sight (`[master+0x2c]`, see `re/research/monk_autoconvert.md`). |
Units read range and sight from their master, so existing units change at once. Napoleonic Wars 1.2: Hand Cannoneer (5) +3 range / +3 sight, Janissary (46, 557) +2 / +2, Bombard Cannon (36) +2 / +2 (dat: 7/9, 8/10, 12/14).

Attack (attr 9) and armour (attr 8) on the combat master (read in `0x8909b0` / `0x890bb0` / `0x890850`, 2026-11-29): the value is `class * 256 + amount` (float). **add** uses only the low byte of the amount (0..255, so it cannot subtract) and only changes an entry the unit already has for that class: there is no way to give a unit a new attack class (Hand Cannoneer: attack classes 27, 11, 1, 3 = 17 pierce, 17; no class 8 cavalry bonus). **multiply** takes the low byte as a percent: `amount / 100.0` (`[0x9afd70]` = 100.0), result `+0.5` (`[0x9afd68]`) and truncated, so x1.4 then x0.71 brings 17 back to 17. **set** picks the entry by its index, not by its class (not used). Hit points (attr 0) go to the base `0x898bb0`: signed short add. Napoleonic Wars 1.3 multiplies the pierce attack (class 3) of its muskets while a formed Line (x1.4) or Square (x1.8) has enemy cavalry within 6 tiles, and multiplies back after.

Object state for scans: `[obj+0x4c]` 3..6 = dying or lying dead with hp 0 (a killed Hussar 441 lies as a type 480 object of its owner); `ga_scan` keeps them, the Lua filter `Alive = true` (fastq.c) leaves them out. Found because a Line kept "seeing" dead Hussars next to it and never went back to its places.

### Created units on a free tile (`gameapi.c` wl_spawn_spot)
Every create command (Wololoader batches, `exec_spawn_neutral`, and the game's create command `0x04` before `0x8161d0` runs) moves a unit (master type 70) whose tile is blocked to the nearest free tile (rings up to 16): blocked = map border, water for land units / land for ships (classes 20, 21, 22), trees / mines / cliffs and other non-animal Gaia objects, buildings (2 tiles around their centre, `wl_occ_pad`), and any living unit (no stacking). Terrain from the tile byte `+9`. Runs in the executors on every machine. Tested: 12 Hand Cannoneers asked for one forest tile (15.5, 19.5) stood on 12 different grass tiles around the wood.

### Mods' formations (`buildpage.c` wl_formations_place, Lua `Game.AddFormation`)
- The game's formation buttons: actions `0x53` Horde .. `0x57` Flank (`[btn + state*0x70 + 0x1a8]`), on page 1 (slots 10..13) or on the formations page 5.
- `0x6bcd60` builds page 5: `__thiscall(screen)`, plain `ret` (`0x6bcfcc`), prologue `55 8b ec 6a ff 68 42 b4 95 00`; its only caller is the click dispatcher case `0x0a` (`0x6c01f2 call 0x6bcd60`). Hooked; after it (and after `0x6c9dc0`) the mods' formations go into the free slots after the game's ones (`0x6c9200`, then `0x6bf840`). A click arrives as a runtime command in `0x6bfc40`. Tested: Line, Square, Column next to the five game formations on page 5, tooltip shown, Line formed the selection.

### Building pages 2+ (`buildpage.c` bldg_panel_hook)
`0x6bb100` adds the Gather Point (slot index 4, action `0x33`, `0x6bbd99`), Unload (index 9, `0x4e`/`0x4d`), Back to Work and Town Bell on every page it builds. On the mods' pages (2+) they are now hidden (`set_button_visible 0`), so a mod button in those slots shows: the Castle's 5th War Office button and Last Stand's Mystery Box (Castle page 2, button 5) used to be covered by "Set Gather Point" (seen by hovering in the hidden game). The Market's Sell/Buy text panels stay protected.

### Map labels without trails (`uikit.c` under_save / under_restore)
The Lua UI is drawn into the game screen's draw area `[screen+0xc]` (paint hook `0x6c2e40`), which the game composes over the map every frame but repaints only where its own panels change. A label that moves with the camera left its old pixels there (seen with DXVK; the WineD3D test did not show it). Now the pixels under every World/MinimapAt element are saved before it is drawn and put back (in reverse order) at the start of the next paint. Scrolling test in the hidden game: no leftover letters.

### Sound object lifetime (verified in disassembly and in a hidden game 2026-12-01; the 0.8.0 crash)

| Address | Role | Evidence |
|---|---|---|
| `0x9b0ca4` | vtable of the 0x158-byte SoundObject made by `0x46ba10` (ctor `0x46d9e0` stores it at `0x46da35`; base vtables `0x9b0a78` then `0x9ae7d4` set back by the dtor chain `0x46ac50`) | slots: `[0]` = `0x46afb0`, `[1]` = `0x46dd70` (deleting dtor, `ret 4`, `operator delete(this, 0x158)` at `0x46dd87`) |
| `0x46afb0` | **the refcount-zero handler** (slot 0), not a plain "stop" | `state = [obj+8]`; if `state` is in set `0xada20c` = {3,1,2} (active, built at `0x410a50`) and `[obj+0x30] != 1`: `state = 1` (fade out) and return; else (`0` stopped, `4` finished) `vtbl[1](1)` = **delete this** (`0x46afd8..0x46afe2`). |
| `0x46ba10` | play_sound: our handle has refcount 1 | `+1` temp, `+1` out, `-1` temp (`0x46bb..`): caller owns exactly one reference. |
| `0x46bf70` | SoundSystem tick over the playing list `ss+0x20` | calls slot 8 (`0x46b0e0`); when it returns 0 (sound ended or fade-out done AND `[obj+4] == 0`, `0x46b1d4`/`0x46b20e`) it deletes the object (`push 1; call [eax+4]`, `0x46bfae`). With a reference held, an ended sound stays alive with `state = 4`. The list holds no reference. |
| `0x6a3020`, `0x6cd330` | the game's own release of a sound handle | `add dword [ecx+4],-1; jne; mov eax,[ecx]; call [eax]`: one decrement, no explicit stop. |
| `0x437000` / `0x433080` | base slot 0 / base deleting dtor (vtable `0x9ae7d4`) | what a freed SoundObject still points at: `0x437000` calls `vtbl[1](1)` = `0x433080` = `operator delete` again. |

Rule: a sound handle is dropped with ONE release (`dec [obj+4]`, at 0 `call [vtbl]`): that stops a playing sound (fade, then the tick frees it) and frees a finished one. Never call `0x46afb0` and then release: when the sound has finished, `0x46afb0` frees it and the release frees it again. Code: `wl_sound_release` (`luagame.c`), used by Sound.PlayFile / timed sounds / music and `history.c`; `victory.c` already released once.

The 0.8.0 crash (a player's Windows log, Clash of Empires, 3rd start after Restart): `EXCEPTION c0000374` in ntdll with `version.dll+68d14` (`wl_sound_end_match+0xa4`) -> `0x43700b` -> `0x43309a` -> `0x8d481a` (free) on the stack: exactly the second delete through the freed object's base vtable. Under Wine a double free is silently ignored (no message even with `err+heap`; `warn+heap` turns on free-filling, and then the game itself faults early at `0x5aa975` reading `0xfeeefeee` in CoE, unrelated to sounds, not investigated). Shown instead with a diagnostic build that logged `HeapSize` of the object: 0.8.0 logged `state=4 ... after stop: heapsize=-1 (FREED)` before every release at a match start and `state=0 ... FREED` at every timed-sound stop; with one release: finished sounds freed once by the release, playing ones (`state` 1/3) still allocated and their addresses reused by later sounds (freed by the tick). 5 Clash of Empires matches (3 Lua restarts + the menu's Restart), quit to the statistics screen, 4 Last Stand matches, Napoleonic Wars: no exception.

### Match end sounds (`luagame.c` wl_sound_end_match)
After a victory the mod's `Sound.PlayFile` of `won1.mp3` (SFX channel, handle `g_lua_sfx_handle`) was never stopped and ran on into the main menu. Now the scripts' music and sound file handles are stopped (`0x46afb0` + release) when the end screen starts its music (`victory.c` hook `0x6a2e00`), when the game screen goes away, at the next match start and on the main menu tick. Log in the hidden game: "music: match sounds ended" at the statistics screen.

### Saved games: mod state (`savegame.c`, `savestate.c`, 2026-11-30)
- A saved game (`savegame\*.aoe2spgame`, `savegame\multi\*.aoe2mpgame`) is one **raw deflate stream from byte 0**, nothing before or after it (checked on game-made files with `zlib.decompressobj(-15)`: `eof` at the exact end of the file, `unused_data` empty; inflated data starts `VER 9.4\0`, ends with the chat history strings). Deflate is linked statically into the exe (the zlibwapi imports are only `unz*` ordinals 61..72).
- The game writes a save through its file imports on the **main thread**, in one `CreateFileA`/`CreateFileW` (write access) ... `CloseHandle`, with the final name (no temp file: the `MoveFileA`/`CopyFileA` imports were watched, no call during a save). The save dialog and the load dialog read every listed save (`CreateFile` read) to show its details; the loaded file is read last before `0x62e790` (start game screen).
- Bytes appended after the deflate stream are never read by the game: a 206-byte block after a game-made stream (`probe1.aoe2spgame`, 197275 + 206 bytes) is listed with its details, loads from the in-game Load menu and from Single Player > Saved and Recorded Games, and plays on (hidden game, 2026-11-30).
- World time `[[0xaf2c58]+0xc8]+0x178` (ms) at the save equals the world time at `0x62e790` after loading that save (19180, 88525 and 66832 ms, each equal before and after): used to check that a state block belongs to the loaded game. A new match is at 0 there.
- No game function is hooked: IAT entries `CreateFileA`, `CreateFileW`, `CloseHandle` (chained after files.c) and, for diagnostics only, `MoveFileA`, `CopyFileA`. Block format: savestate.c header.

## Anti-cheat: visibility map, command sender (`anticheat.c`, `gamecmd.c`; verified in disassembly 2026-11-30)

| Address / Offset | Role | Evidence |
|---|---|---|
| `0xde1198` | Visibility map: static array of row pointers indexed by tile y; one DWORD per tile x | `RGE_Combat_Object::update` 0x5aa8a0: `0x5aa9ce mov eax,[0xde1198+edx*4]` (edx = (int)y `[obj+0x40]`), `0x5aa9d5 mov esi,[eax+ecx*4]` (ecx = (int)x `[obj+0x3c]`), `0x5aa9de and esi,0x1ff01ff`. Also read by the map view (`0x83229a`, counting "Map Not Fog Tiles") and 10+ other sites. |
| tile bits 0..8 / 16..24 | bit `pid` = tile in sight of player `pid` now; bit `16+pid` = explored | Gaia capture in 0x5aa8a0: `0x5aaadf mov eax,1; shl eax,cl; test eax,ebx` with cl = each human player id 1..n-1 (`0x5aaad2`), then the unit changes owner (`0x5aab57`): a Gaia unit goes to a human who sees it now. Bounds: map width/height `[[world+0x84]+8]` / `+0xc` (gameapi.c ga_terrain). Checked in the hidden game (rehearsal self test log "fog self test": own objects visible 1, the far enemy 0). |
| `0x74f320` | `Player::is_enemy(id)` `__thiscall`, used for the fog filter | already used by gameapi.c ga_is_enemy. |
| vtable `0x9e3b70` slot 3 (`0x9e3b7c`) = `0x813460` | Command executor (hooked by gamecmd.c) is a virtual of the command object (RTTI at `0x9e3b6c`); it gets only the packet bytes | `0x813460` switch on `pkt[0]`. The sender is known only to the network layer: PLAYERCOMMAND (packet 0x3e, registered next to the chat packet in `0x579830`: `0x57a070(0x3e, "PLAYERCOMMAND", 0x5849a0)`) handler `0x5849a0` passes `[[peer+0x10]+0x18]+1` to the queue `0x5ab180` (entries 0x24 bytes at `[q+0x10c]`); `0x5ab5d0` ("GetNextItemOrdered ... From player") hands entries out. Used since 2026-11-30, see "Anti-cheat: sender of a command" below. |

Wololoader packets added: marked `0x05` with `AC_MARK` (`0x63`) in byte 3 (`src/acheck.h`): content report (kind 1, 16 + 24·n bytes, ≤ 10 mods per packet), state report (kind 2, 16 + 8·n, ≤ 30 mods), round trigger (kind 3, 8 bytes). All ≤ 256 bytes.

## Anti-cheat: sender of a command (`gamecmd.c` next_hook / sender_gate; verified in disassembly 2026-11-30)

Path of a lockstep command, all addresses read with `objdump -d -M intel` on `AoK HD.exe` 5.8:

| Address | Role | Evidence |
|---|---|---|
| `0x5849a0` | PLAYERCOMMAND (0x3e) handler `__thiscall(comm, peer_wrapper, pkt)`, `ret 8` (`0x5849d3`), prologue `55 8b ec 8b 45 08` | `0x5849aa mov eax,[eax+0x10]` (peer_wrapper+0x10), `0x5849b1 mov eax,[eax+0x18]; inc eax`: **sender = peer's slot + 1**, taken from the connection object, not from the packet. Passes `pkt+8`, `pkt+0xc` (turn, sequence), data `[pkt+0x10]`, size `[pkt+0x14]-[pkt+0x10]`, sender+1, 0 to `0x57d4c0`. |
| `0x57d4c0` | `__thiscall(comm, a1, a2, data, size, sender, flag)`, `ret 0x18`, forwards to queue `0x5ab180` with `ecx = comm+0xf0` | `0x57d4d0 add ecx,0xf0`, `0x57d4e2 call 0x5ab180`. Callers: `0x5849cc` (network) and `0x57e3ea` (our own commands, in `0x57e300` send_command `ret 0x14`; the sender there is `0x5836e0`'s local slot 1..8). |
| `0x5ab180` | queue add `__thiscall(q, a1 turn, a2 seq, data, size, sender, 0)`, `ret 0x18` (`0x5ab23c`) | ring buffer, slot `[q+0x8e4]`, entries `0x24` bytes at `[q+0x10c]`: `+0x00 sender*1000` (order key), `+0x04 turn`, `+0x08 seq`, `+0x0c data copy` (`0x5ab790`: malloc size+1, memcpy), `+0x10 sender (1-based)`, `+0x14 size`, `+0x18 flag`, `+0x1c -1` = not consumed. Highest index `[q+4]` (resize `0x5ab260` sets `[q+4]=[q+8]=n`). Reusing a slot frees the old one with `0x5ab080` (zeroes `+0x00..+0x1c`, frees `+0xc`). |
| `0x5ab5d0` | get next ordered `__thiscall(q, turn, int *size_out)`, `ret 8` | picks the lowest sender key, then lowest seq for that turn; returns the data pointer (also in `[0xaf1e3c]`), marks the entry consumed with `0x5ab240` (`+0x1c = 1`). Does **not** return the sender. State-3 variant `0x5ab730(q, int *out)`, `ret 4`. |
| `0x583760` | **CommHandler get-next-command**, `__thiscall(comm)`, plain `ret` (`0x583957`), returns the data pointer or 0 | Prologue `55 8b ec 6a ff 68 d0 c7 92 00` (SEH). Branches on state `[comm+0xd0]`: 8 = recorded game (`0x5a4610`, no queue), 3 = `0x5ab730`, else `0x5ab5d0(turn [comm+0xac0], &size)` on `comm+0xf0`; then writes the data to the recorder `[comm+0x9f4]` (`0x5a54c0`). Only callers: `0x80d9dd`, `0x80d9f4`. |
| `0x80d9d0` | command loop `__thiscall(proc)`, plain ret | `0x80d9dd call 0x583760` with `ecx=[proc+0x28e0]`, then `0x80d9e6..0x80d9eb mov edx,[esi]; push eax; call [edx+0xc]` = the executor `0x813460` (vtable `0x9e3b70` slot 3), the next command at `0x80d9f4`. So the executor runs on the data pointer right after the getter returned it, with nothing in between. |

Design (gamecmd.c): hook `0x583760` (5 stolen bytes `55 8b ec 6a ff`, whole instructions, no relative operands). After the original returns a data pointer the hook scans `comm+0xf0` for the consumed entry (`+0x1c == 1`, `+0x14 != 0`) whose `+0xc` equals it and remembers `{data, entry+0x10 = sender 1..8, entry+0x14 = size}`; `exec_hook` compares its `pkt` with the remembered pointer. No entry (recorded game, overflow clones) = sender unknown = nothing is judged.
- In single player and in the multiplayer rehearsal the same path is used: the sender is `[0xaad530]` = 1 (`0x5836e0` returns it when `0x583cd0` is false, i.e. state `[comm+0xd0]` not 4..6). Seen in the rehearsal log ("sender gate: mark 0x57 for player 1 from player 1").
- Identity: the sender is a **slot**, not a game player id. `mpcheck.c` already treats slot+1 as the player number ("Player N", chat `sender_pid`), and the game numbers players by lobby slot, but nothing in the exe proves it; `acheck.h AcIdent` tallies the first content report of every sender (claimed player byte vs sender) and switches the sender rules off when most reports disagree (fail open).
- Not found: any relay. `0x5849a0` is the only handler of 0x3e and does not forward; a host-relayed topology would show every non-host sender as the host, which the tally above would also notice. Not verifiable without a second machine.
- Determinism: every machine reads the sender from its own connection to that peer, and the verdict (`acheck.c ac_sender_verdict`) is a pure function of (packet, sender, host, diplomacy of the match), all shared lockstep state. A peer that sends different bytes to different machines desyncs with or without the check.
- Status: the hook is opt-in (`wololoader\sender_gate.txt`), because only the single-player/rehearsal path was run (hidden game, 4 modes: sender 1 read from the queue, 4 forged self-test packets refused, no legitimate command refused). Real two-machine behaviour (slot == player id, no relay) is untested.

## Unit sprites (SLP 2.0N) and how HD draws them (Sprite Studio, 2026-11-30)

File facts (all 1768 files of `resources/_common/drs/graphics` decoded by `wololoader/scriptorium/ui/spritecodec.js`,
`tools/test_spritecodec.js` round-trips all 3191 SLPs of graphics/gamedata_x1/gamedata_x2 with identical pixels):
- Header comment "ArtDesk 1.00 SLP Writer"; palette offset field always 0. Properties `0x18` on sprites with an outline
  (units), `0x10` otherwise (some 0).
- Extended commands in unit sprites: `0x4E` one outline-1 pixel, `0x5E n` n outline-1 pixels (3.6M + 1.0M uses);
  `0x6E` / `0x7E` (outline 2) are rare. Outline-1 pixels are the transparent pixels outside the sprite that touch it
  left/right/up/down (exterior flood fill, holes not outlined; shadows count as sprite): exact for every classic unit
  frame tested, some expansion sprites (ids 5900+) clip it at the frame border.
- Player colour command values are shades 0..7 (a few 8/9). Ramps from the dat player colour table (`player_color_base`):
  players 1..8 = 16, 32, 48, 64, 96, 112, 128, 80; outline colours 242, 36, 241, 243, 251, 252, 135, 244.
- Unit shadows are palette index 0 colour pixels inside the unit SLP; `0x0B` shadow runs appear only in building/tree
  shadow SLPs and ships.
- Graphic record: `mirroring_mode != 0` -> the SLP holds `angle_count / 2 + 1` directions (674 graphics with 8 angles /
  mirror 6 have 5), stored south, south-west, west, north-west, north, frames direction by direction.

Seen in the hidden test game (shadow copy, mod with `extend: 1` archer/militia graphics):
- A unit SLP with `0x0B` shadow runs is drawn with a see-through shadow like trees; index 0 pixels (the game's own way
  for units) are drawn solid dark. Sprite Studio writes `0x0B` by default.
- Player colour shades follow each player's ramp (blue / red seen), anchors (frame hotspot) stand on the unit's tile,
  a `{"slp", "frames": 6}` copy (6 frames instead of 11) loads and is drawn.
