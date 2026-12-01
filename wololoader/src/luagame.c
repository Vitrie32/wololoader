// Game side of the Lua scripts (src/script.c): fires events and shows
// script messages in the game. Addresses from re/research/lua_hooks.md,
// re-checked in the disassembly (2026-11-15):
//
// - 0x62e790 TRIBE_Game "start game screen", __thiscall, ret 0; runs once when
//   a game has loaded and the game screen exists. Prologue
//   55 / 8b ec / 6a ff = push ebp; mov ebp,esp; push -1 (5 bytes, no rel jumps).
// - 0x6cbed0 GameScreen::display_message(type, text, color, flag), __thiscall,
//   ret 0x10. The game itself calls it (0x631e30..0x631e48) as:
//     ecx = [0xaf3d90] (current game screen), type 1, text,
//     color = byte [0xab4cc3], flag = byte [0xde042a]
//   which shows the yellow notification line. We call it the same way.
// - 0x6c3310 GameScreen per-frame update, __thiscall, plain ret; it is slot 17
//   of the GameScreen vtable (dword at 0x9d5344 = 0x6c3310, checked).
//   Prologue 55 / 8b ec / 6a ff (5 bytes).
//
// - 0x490a60 OK dialog helper, __thiscall(parent, text, name, std::function cb
//   by value: 40 bytes), ret 0x30. The game calls it at 0x51c532..0x51c566 with
//   an empty std::function (dword +0x24 = 0); we pass 40 zero bytes.
// - GameScreen vtable 0x9d5300, slot 49 (event: self, panel, code, a, b;
//   ret 0x10) = 0x6b8f60 (checked). A dialog reports its button there; like
//   the main menu (re/FINDINGS.md, YesNo dialog) we catch our own dialog and close it by name with 0x485e00
//   (__thiscall(*(void**)0xada3f0, name), ret 4).
// - wl.chat: 0x8037b0 chat history add, __thiscall(history, sender, text,
//   player, type, a5, a6), ret 0x18 (checked); history = [0xaeefb4]. The game
//   adds system lines like '--Sheep Found--' exactly so at 0x689a44..0x689a6d:
//   sender NULL, player = [0xaad300] (-1, nobody), 0, 0, 0. The chat panel
//   redraws itself from the history. (Research: re/research/chat_list.md.)
// - Not used any more: 0x6bf910 GameScreen chat line, __thiscall(text, p2, seconds,
//   mode 0..2), ret 0x10 (checked: cmp ebx,2; manager [screen+0xd34+mode*4];
//   adds a type-3 line with seconds*1000 ms to 0x664840). Its only game caller
//   is 0x86844c. p2 is passed through to the manager; we use 0.
//   (display_message type 0 showed nothing in game.)
//
// - wl.ask: YesNo dialog 0x490da0 (re/FINDINGS.md: __thiscall(parent, text, name),
//   ret 8; the answer arrives in GameScreen slot 49 with panel == dialog, code 0
//   = Yes; closed by name with 0x485e00). It shares the one-modal-at-a-time queue
//   with wl.dialog. In multiplayer no dialog is opened (it would pause nobody but
//   block the player): the text is shown as a notification and the Lua callback
//   gets nil on the next frame.
//
// - wl.sound: 0x62bce0 sound manager play, __thiscall(id, 0, 0), ret 0xc,
//   manager = [0xaf2c50]; ids 0..0x32 (51 entries). The game plays the chat
//   sound so at 0x6342c1..0x6342cd: ecx=[0xaf2c50], push 0, push 0, push 2.
//
// - wl.counter: src/counter.c (countdown-clock panel 9, evidence in its header).
//
// A message shown during game_start was lost (game_start runs before the
// message area works, seen in game 2026-11-15), so messages are queued and
// shown from the per-frame update, starting 2 s after the game started.
#include <stdio.h>
#include "wololoader.h"
#include "anticheat.h"
#include "modestats.h"
#include <string.h>

typedef void (__thiscall *StartGame_t)(void *game);
typedef void (__thiscall *DisplayMessage_t)(void *screen, int type, const char *text, int color, int flag);

static StartGame_t g_orig_start_game;
static const DisplayMessage_t DisplayMessage = (DisplayMessage_t)0x6cbed0;

typedef void (__thiscall *ScreenTick_t)(void *screen);
typedef void (__thiscall *ChatAdd_t)(void *history, const char *sender, const char *text, int player, int type, int a5, int a6);
static ScreenTick_t g_orig_tick;

static void *game_screen(void) { return *(void **)0xaf3d90; }

typedef void (__thiscall *PlaySound_t)(void *mgr, int id, int a, int b);
static void lua_sound(int id) {
    void *mgr = *(void **)0xaf2c50;
    if (!mgr || id < 0 || id > 0x32) return;
    ((PlaySound_t)0x62bce0)(mgr, id, 0, 0);
}

// Queue of script messages (main thread only, like the scripts).
#define MSG_MAX 16
static char g_msgs[MSG_MAX][256];
static int g_msg_color[MSG_MAX];
extern int wl_script_msg_color;   // script.c
static int g_msg_count;
static DWORD g_game_start_tick, g_last_second;
// Script clock (Time.Wait / After / Every, OnSecond): GAME time, so it stops while the game is
// paused (F3, the F10 menu, a dialog in single player) and follows the game speed. Game time =
// [world+0x178] in ms (verified: 0x69e373..0x69e391 reads [[0xaf2c58]+0xc8]+0x178, divides by
// 1000 (0x10624dd3, shr 6) and splits it into h:mm:ss for display). Only forward steps of up to
// 5 s count, so loading a saved game or a time reset never makes timers jump.
static DWORD g_clock, g_last_wt;
static int g_have_wt;
static DWORD game_clock(void) {
    DWORD game = *(DWORD *)0xaf2c58;
    void *world = game ? *(void **)((char *)game + 0xc8) : NULL;
    if (!world) return g_clock;
    DWORD wt = *(DWORD *)((char *)world + 0x178);
    if (g_have_wt && wt - g_last_wt <= 5000) g_clock += wt - g_last_wt;
    g_last_wt = wt; g_have_wt = 1;
    return g_clock;
}
typedef struct { char text[256]; char sender[64]; int has_sender; int player; } ChatItem;
static ChatItem g_chats[MSG_MAX];
static int g_chat_count;
static void show_next_dialog(void *gs);
static void reset_dialog_state(void);
static void deliver_nil_answers(void);

static int g_msg_dropped;   // logged once per frame (a script may send hundreds at once)
static void lua_message(const char *text) {
    if (g_msg_count < MSG_MAX) {
        g_msg_color[g_msg_count] = wl_script_msg_color;
        lstrcpynA(g_msgs[g_msg_count++], text, sizeof g_msgs[0]);
    } else if (g_msg_dropped++ == 0) wl_log("[lua] message queue full, dropped: %s (and more this frame)", text);
}

extern void wl_script_hotreload_frame(DWORD now_ms);

static void timed_sfx_frame(void);
static void music_frame(void);
static int g_mode_music_tries;        // retries left for the mode's mod.json music (hook_start_game)
static DWORD g_mode_music_next;
static void music_stop(int resume_game);
static void __fastcall hook_tick(void *screen, void *edx) {
    (void)edx;
    g_orig_tick(screen);
    timed_sfx_frame();
    music_frame();                                        // Sound.PlayMusic loop (below)
    if (g_mode_music_tries > 0 && (LONG)(GetTickCount() - g_mode_music_next) >= 0 && game_screen()) {
        g_mode_music_tries--;
        g_mode_music_next = GetTickCount() + 1000;
        int r = wl_gamemode_music_start();
        if (r != 0) g_mode_music_tries = 0;
        else if (!g_mode_music_tries) wl_log("music: the mode's music did not start (gave up after 10 tries)");
    }
    if (!g_game_start_tick) return;                       // not in a game yet
    DWORD now = GetTickCount();
    if (now - g_game_start_tick < 2000) return;
    void *gs = game_screen();
    if (!gs) {                                            // game screen went away: drop timers etc.
        g_game_start_tick = 0;
        wl_sound_end_match();                             // the match is over: the mod's music and sounds too
        reset_dialog_state();
        wl_counter_reset();
        wl_script_game_reset(g_clock);
        return;
    }
    deliver_nil_answers();                                // MP asks from the previous frame
    DWORD gnow = game_clock();
    wl_script_frame(gnow);                                 // wl.after / wl.every / wl.wait
    wl_script_hotreload_frame(now);                        // hot-reload changed mod scripts (~1/s, debounced)
    wl_ac_frame();                                         // multiplayer checks, their chat lines (anticheat.c)
    wl_gamecmd_frame();                                    // Lua game commands over 100/s
    wl_counter_frame(gs);                                 // wl.counter line (src/counter.c)
    wl_ui_frame();                                        // UI button clicks (src/uikit.c)
    wl_orders_frame();                                    // caught group orders -> Lua (src/orders.c)
    if (gs && g_msg_count) {
        for (int i = 0; i < g_msg_count; i++)
            DisplayMessage(gs, 1, g_msgs[i], g_msg_color[i] >= 0 ? g_msg_color[i] : *(unsigned char *)0xab4cc3, *(unsigned char *)0xde042a);
        wl_log("lua: showed %d message(s)", g_msg_count);
        g_msg_count = 0;
        g_msg_dropped = 0;
    }
    if (gs && g_chat_count) {
        for (int i = 0; i < g_chat_count; i++)
            if (*(void **)0xaeefb4)
                ((ChatAdd_t)0x8037b0)(*(void **)0xaeefb4, g_chats[i].has_sender ? g_chats[i].sender : NULL,
                                      g_chats[i].text, g_chats[i].player > 0 ? g_chats[i].player : *(int *)0xaad300,
                                      0, 0, 0);
        g_chat_count = 0;
    }
    if (gs) show_next_dialog(gs);
    // Game time (game_clock above): stops while paused; still per machine, not for changing game
    // state in multiplayer (documented in MODDING.md).
    if (gnow - g_last_second >= 1000) {
        g_last_second = gnow;
        wl_script_event("every_second");
        wl_monk_tick();
    }
}

typedef struct { DWORD d[10]; } GameFunction;   // MSVC std::function, empty = zeros
typedef void *(__thiscall *OkDialog_t)(void *parent, const char *text, const char *name, GameFunction cb);
typedef int (__thiscall *Event_t)(void *self, void *panel, int code, int a, int b);
typedef void (__thiscall *CloseDialog_t)(void *owner, const char *name);
typedef void *(__thiscall *YesNo_t)(void *parent, const char *text, const char *name);
#define LUA_DIALOG_NAME "WololoaderLuaDialog"
#define LUA_ASK_NAME    "WololoaderLuaAsk"
static Event_t g_orig_gs_event;
static void *g_dialog;                       // our open modal (OK dialog or ask), or NULL
static int g_dialog_is_ask, g_dialog_token;  // what g_dialog is
// One queue for wl.dialog (token 0) and wl.ask (token > 0): one modal at a time.
typedef struct { char text[512]; int token; } DialogItem;
static DialogItem g_dialogs[MSG_MAX];
static int g_dialog_count;
static int g_nil_tokens[MSG_MAX];            // asks to answer with nil on the next frame
static int g_nil_count;

static void lua_dialog(const char *text) {
    if (g_dialog_count < MSG_MAX) {
        lstrcpynA(g_dialogs[g_dialog_count].text, text, sizeof g_dialogs[0].text);
        g_dialogs[g_dialog_count++].token = 0;
    } else wl_log("[lua] dialog queue full, dropped: %s", text);
}

static void lua_ask(const char *text, int token) {
    if (g_dialog_count < MSG_MAX) {
        lstrcpynA(g_dialogs[g_dialog_count].text, text, sizeof g_dialogs[0].text);
        g_dialogs[g_dialog_count++].token = token;
    } else {
        wl_log("[lua] dialog queue full, ask answered with nil: %s", text);
        if (g_nil_count < MSG_MAX) g_nil_tokens[g_nil_count++] = token;
    }
}

static void deliver_nil_answers(void) {
    int tokens[MSG_MAX], n = g_nil_count;
    memcpy(tokens, g_nil_tokens, sizeof tokens);
    g_nil_count = 0;
    for (int i = 0; i < n; i++) wl_script_ask_answer(tokens[i], -1);
}

static void reset_dialog_state(void) {
    g_dialog = NULL;
    g_dialog_count = 0;
    g_nil_count = 0;
}

static void lua_chat(const char *text, const char *sender, int player) {
    if (g_chat_count >= MSG_MAX) return;
    ChatItem *c = &g_chats[g_chat_count++];
    lstrcpynA(c->text, text, sizeof c->text);
    c->has_sender = sender != NULL;
    if (sender) lstrcpynA(c->sender, sender, sizeof c->sender);
    c->player = player;
}

// Multiplayer game? The game's own check (0x5a70c0..0x5a70e4, via 0x5408c0 and
// 0x583640 = lea eax,[ecx+0xd54]): settings = [[[0xaf2c58]+0x98]+0xd54], and
// settings+0x408 == 1 is 'isMultiPlayer' (serializer string at 0x9ccc6c,
// read at 0x611cab). Verified in the disassembly 2026-11-15.
// Multiplayer rehearsal (testing without a second player): when <root>\mp_rehearsal.txt exists,
// a single-player lobby and match take the multiplayer code paths of Wololoader itself
// (gamemodes.c lobby rules as "host", gamecmd.c command hold/pacing, Lua Game.IsMultiplayer).
// The game itself stays single player: nothing is sent over a network.
int wl_mp_rehearsal(void) {
    static int state = -1;
    if (state < 0) {
        char p[MAX_PATH];
        snprintf(p, sizeof p, "%s\\mp_rehearsal.txt", g_wl.root);
        state = GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
        if (state) wl_log("mp rehearsal: ON (%s): single player runs Wololoader's multiplayer paths", p);
    }
    return state;
}

int wl_is_multiplayer(void) {
    if (wl_mp_rehearsal()) return 1;
    DWORD game = *(DWORD *)0xaf2c58;
    if (!game) return 0;
    DWORD a = *(DWORD *)(game + 0x98);
    if (!a) return 0;
    DWORD settings = *(DWORD *)(a + 0xd54);
    return settings && *(int *)(settings + 0x408) == 1;
}
static int is_multiplayer(void) { return wl_is_multiplayer(); }

// Cheats enabled in game settings? Verified in AoK HD.exe 5.8 disassembly:
// cheat executor 0x80a1b0 checks settings* via 0x5408c0 ([[game+0x98]+0xd54])
// at 0x80a20b..0x80a22f and reads BYTE [settings+0x40f] != 0; matches
// GameSettings serializer 0x611d16..0x611d26 ("&mCheatsEnabled" at 0x9ccc7c).
int wl_cheats_enabled(void) {
    DWORD game = *(DWORD *)0xaf2c58;
    if (!game) return 0;
    DWORD a = *(DWORD *)(game + 0x98);
    if (!a) return 0;
    DWORD settings = *(DWORD *)(a + 0xd54);
    return settings && *(unsigned char *)(settings + 0x40f) != 0;
}

static void show_next_dialog(void *gs) {
    if (g_dialog || !g_dialog_count || !g_orig_gs_event) return;
    // A modal dialog pauses the game: never in multiplayer, show the text as a
    // notification line instead (all players' games keep running).
    if (is_multiplayer()) {
        for (int i = 0; i < g_dialog_count; i++) {
            DisplayMessage(gs, 1, g_dialogs[i].text, *(unsigned char *)0xab4cc3, *(unsigned char *)0xde042a);
            if (g_dialogs[i].token && g_nil_count < MSG_MAX) g_nil_tokens[g_nil_count++] = g_dialogs[i].token;
        }
        wl_log("lua: multiplayer, %d dialog(s) shown as messages", g_dialog_count);
        g_dialog_count = 0;
        return;
    }
    DialogItem item = g_dialogs[0];
    memmove(&g_dialogs[0], &g_dialogs[1], (size_t)(g_dialog_count - 1) * sizeof g_dialogs[0]);
    g_dialog_count--;
    if (item.token) {
        g_dialog = ((YesNo_t)0x490da0)(gs, item.text, LUA_ASK_NAME);
        g_dialog_is_ask = 1;
        g_dialog_token = item.token;
        wl_log("lua: ask dialog %p", g_dialog);
        if (!g_dialog && g_nil_count < MSG_MAX) g_nil_tokens[g_nil_count++] = item.token;  // could not show it
    } else {
        GameFunction none;
        memset(&none, 0, sizeof none);
        g_dialog = ((OkDialog_t)0x490a60)(gs, item.text, LUA_DIALOG_NAME, none);
        g_dialog_is_ask = 0;
        wl_log("lua: dialog %p", g_dialog);
    }
}

static int __fastcall hook_gs_event(void *self, void *edx, void *panel, int code, int a, int b) {
    (void)edx;
    if (g_dialog && panel == g_dialog) {
        int is_ask = g_dialog_is_ask, token = g_dialog_token;
        g_dialog = NULL;
        ((CloseDialog_t)0x485e00)(*(void **)0xada3f0, is_ask ? LUA_ASK_NAME : LUA_DIALOG_NAME);  // close first
        wl_log("lua: dialog closed (%d)", code);
        if (is_ask) wl_script_ask_answer(token, code == 0 ? 1 : 0);   // code 0 = Yes
        return 1;
    }
    return g_orig_gs_event(self, panel, code, a, b);
}

extern void wl_script_set_mp_info(int (*is_mp)(void), int (*cheats_on)(void));
extern void wl_script_set_feature(BOOL (*feature_fn)(const char *));
extern void wl_script_set_dev_ctx_fn(void (*set_dev_ctx)(int));
extern void wl_cmd_set_dev_ctx(int on);

static void __fastcall hook_start_game(void *game, void *edx) {
    (void)edx;
    g_orig_start_game(game);
    wl_gamemode_clear_enemy_start();   // before anything is drawn and before the scripts see the units
    wl_mods_readonly_reset();
    wl_log("lua: game_start (mp=%d, cheats=%d)", wl_is_multiplayer(), wl_cheats_enabled());
    g_game_start_tick = GetTickCount();
    wl_sound_end_match();                // a new match starts without the last one's music and sounds
    // the mode's own music (mod.json "music", gamemodes.c); retried from hook_tick if it could not
    // start yet (a player once had a match with no music and no log line at all)
    g_mode_music_tries = wl_gamemode_music_start() == 0 ? 10 : 0;
    g_mode_music_next = GetTickCount() + 1000;
    wl_orders_clear();                   // no group marks from the last match (orders.c)
    g_have_wt = 0;
    g_last_second = g_clock;
    reset_dialog_state();
    wl_counter_reset();
    wl_ui_set_map_capture(0);
    wl_ui_set_unit_control_disabled(0);
    wl_script_game_reset(g_clock);   // new game: no timers / waits / asks from the last one
    wl_gameapi_new_game();           // Game.FreeSpot snapshot of the last game
    wl_modestats_clear();            // Game.SetModeStats is per match (modestats.c)
    wl_scenario_on_game_start();     // Game.Scenario() for this match (scenarios.c)
    wl_savegame_begin_match();       // fresh Game.State, or the saved one of a loaded game (savegame.c)
    wl_script_event("game_start");
    wl_savegame_after_start();       // Game.OnLoad handlers of a loaded game
    wl_ac_match_start();             // multiplayer: mod check report (anticheat.c), queued like the commands
    wl_gamecmd_frame();              // the commands of game_start go out now (they wait in the queue, gamecmd.c)
}

// Drop our reference to a game SoundObject and stop it (re/FINDINGS.md "Sound object lifetime").
// This is the ONLY way to stop or free a sound handle we hold. The game does exactly this
// (0x6a3020 stop_endgame_music, HistoryScreen dtor 0x6cd330): `dec [obj+4]; jnz; call [vtbl+0]`.
// vtable slot 0 of a SoundObject (vtable 0x9b0ca4) IS 0x46afb0 ("stop"): on a playing sound it
// only starts the fade-out (state 1) and the SoundSystem tick 0x46bf70 deletes the object when
// the fade ends; on a finished sound (state 4) it deletes the object at once (vtbl[1](1) = 0x46dd70).
// Never call 0x46afb0 yourself on a handle you still release afterwards: once the sound has
// finished, that call frees the object and the release then frees it a second time
// (STATUS_HEAP_CORRUPTION c0000374 at the next match start, 0.8.0; fixed 0.8.1).
void wl_sound_release(void **h) {
    if (!h || !*h) return;
    void *obj = *h;
    *h = NULL;   // before the call: nothing can see a half-freed handle
    int *ref = (int *)((char *)obj + 4);
    if (--(*ref) == 0) {
        typedef void (__thiscall *SoundRelease_t)(void *obj);
        ((SoundRelease_t)(*(void ***)obj)[0])(obj);
    }
}

// Play a WAV/MP3 sound file through the game's SFX channel (SoundSystem::play_sound 0x46ba10,
// storage_id=0 raw path, chan=1 SFX, SoundObject::play 0x46b010 — verified in victory.c/history.c).
static void *g_lua_sfx_handle;
// A sound cut after a while (Sound.PlayFile(path, seconds), e.g. the first 6 s of the victory
// music): kept in its own handle so other sounds do not end it, released from the frame tick
// (wl_sound_release: the release stops it). Wall clock: sound only.
static void *g_timed_sfx;
static DWORD g_timed_stop_at;
static void timed_sfx_frame(void) {
    if (!g_timed_sfx || (LONG)(GetTickCount() - g_timed_stop_at) < 0) return;
    wl_sound_release(&g_timed_sfx);   // stops it (fade) or frees it when already finished
}
static int play_on(const char *path, void **slot, int chan);
static int play_sfx(const char *path, void **slot) { return play_on(path, slot, 1); }
int wl_play_sfx_file(const char *path) { return play_sfx(path, &g_lua_sfx_handle); }
int wl_play_sfx_file_for(const char *path, int ms) {
    wl_sound_release(&g_timed_sfx);
    if (!play_sfx(path, &g_timed_sfx)) return 0;
    g_timed_stop_at = GetTickCount() + (DWORD)(ms > 0 ? ms : 0);
    return 1;
}
// chan: 1 = SFX volume, 0 = Music volume (0x46ab60, FINDINGS "Per-civ victory sound"). Pushed from a
// file-static variable (absolute address), so the pushes in the asm below cannot shift it.
static int g_play_chan;
static int g_match_sound;   // a script sound or music was started during a match (wl_sound_end_match)
static int play_on(const char *path, void **slot, int chan) {
    if (!path || !path[0]) return 0;
    if (game_screen()) g_match_sound = 1;
    g_play_chan = chan;
    void *ss = *(void **)0xada234;
    if (!ss) return 0;
    void *out_handle = NULL;
    DWORD str_buf[3] = { 0xad0380, 0, 0 };
    typedef void *(__thiscall *StrAssign_t)(void *str, const char *s);
    typedef void (__thiscall *StartSound_t)(void *obj);
    ((StrAssign_t)0x433210)(str_buf, path);
    __asm__ __volatile__(
        "pushl $0\n\t"
        "pushl %3\n\t"
        "subl $24, %%esp\n\t"
        "movl %%esp, %%edx\n\t"
        "movl $0, 0(%%edx)\n\t"
        "movl $0, 4(%%edx)\n\t"
        "movl 0(%0), %%eax\n\t"
        "movl %%eax, 8(%%edx)\n\t"
        "movl 4(%0), %%eax\n\t"
        "movl %%eax, 12(%%edx)\n\t"
        "movl 8(%0), %%eax\n\t"
        "movl %%eax, 16(%%edx)\n\t"
        "movl $0, 20(%%edx)\n\t"
        "pushl %1\n\t"
        "movl %2, %%ecx\n\t"
        "movl $0x46ba10, %%eax\n\t"
        "call *%%eax\n\t"
        :
        : "r" (str_buf), "r" (&out_handle), "r" (ss), "m" (g_play_chan)
        : "eax", "ecx", "edx", "memory", "cc"
    );
    if (!out_handle) return 0;
    wl_sound_release(slot);
    *slot = out_handle;
    ((StartSound_t)0x46b010)(out_handle);
    return 1;
}

// ---- Background music: Sound.PlayMusic(path, { Loop = true }) / Sound.StopMusic() ----
// Verified in the disassembly 2026-11-29 (re/FINDINGS.md "Background music"):
// - 0x46ba10 SoundSystem::play_sound with chan 0 = the Music volume slider (play_on above).
// - 0x46af90 SoundObject::is_playing: __thiscall(obj), plain ret, returns al (looks obj+8 up in the
//   playing set 0xada200 via 0x46ab30). The game's own music tick 0x62b1c0 uses it the same way
//   (0x62b1f9: mov ecx,[esi+0x10]; call 0x46af90; test al,al) to start the next track.
// - GameMusicManager singleton [0xaf2c4c] (getter 0x62a830 `mov eax,[0xaf2c4c]; ret`):
//   +0x0c BYTE playing, +0x10 SoundObject* current track, +0x14 int track list.
//   0x62b0f0 stop(list): __thiscall, ret 4; only when [+0x14]==list and [+0x0c]!=0: clears [+0x0c]
//   and asks the track to stop (0x46aff0), so the music tick no longer starts tracks.
//   0x62a9f0 play(list, force): __thiscall, ret 8 (0x62ab2e). Both are called that way by 0x62abe0
//   (the game's music on/off switch: `push 0; push esi; call 0x62a9f0` / `push esi; call 0x62b0f0`).
// The mod's music is looped by starting it again once is_playing turns false (checked every frame
// from the screen tick, after a 1.5 s grace for the start). While it plays, the game's soundtrack
// is stopped with 0x62b0f0 (checked again every 250 ms, in case the game starts it); Sound.StopMusic() in a match starts the game's list again with 0x62a9f0(list, 0).
// Music is sound only (local to the machine, no game state): wall clock is fine.
typedef char (__thiscall *IsPlaying_t)(void *obj);
typedef void (__thiscall *MusicStop_t)(void *mgr, int list);
typedef void (__thiscall *MusicPlay_t)(void *mgr, int list, int force);
static void *g_music;
// The playlist (Sound.PlayMusic with a list, a game mode's mod.json "music"): the tracks are played
// one after another; at the end of the list it starts again (loop) or stops. One track = the old
// single piece. Shuffle picks the next track at random (another one than the last); sound only,
// so the random order may differ between players.
#define PL_MAX 16
static char g_pl[PL_MAX][MAX_PATH];
static int g_pl_n, g_pl_i, g_pl_shuffle;
static int g_music_loop, g_music_on;
static DWORD g_music_started, g_music_checked;
static int g_music_muted = -1;   // the game's track list we stopped, -1 = none
static void *music_manager(void) { return *(void **)0xaf2c4c; }
static void music_mute_game(void) {
    BYTE *mgr = (BYTE *)music_manager();
    if (!mgr || !mgr[0x0c]) return;
    int list = *(int *)(mgr + 0x14);
    ((MusicStop_t)0x62b0f0)(mgr, list);
    g_music_muted = list;
    wl_log("music: game soundtrack (list %d) stopped", list);
}
static void music_release(void) {
    wl_sound_release(&g_music);
}
static int music_start_track(int i) {
    if (i < 0 || i >= g_pl_n) return 0;
    if (!play_on(g_pl[i], &g_music, 0)) { wl_log("music: cannot play '%s'", g_pl[i]); return 0; }
    g_pl_i = i;
    g_music_started = g_music_checked = GetTickCount();
    const char *name = strrchr(g_pl[i], '\\');
    wl_log("music: track %d/%d '%s'", i + 1, g_pl_n, name ? name + 1 : g_pl[i]);
    return 1;
}
// paths: absolute or relative to the game folder (the cwd); missing files are left out.
int wl_music_play_list(const char *const *paths, int n, int loop, int shuffle) {
    music_release();
    g_music_on = 0;
    g_pl_n = 0;
    for (int k = 0; k < n && g_pl_n < PL_MAX; k++) {
        const char *p = paths[k];
        if (!p || !p[0] || strlen(p) >= MAX_PATH) continue;
        if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) { wl_log("music: no file '%s'", p); continue; }
        lstrcpynA(g_pl[g_pl_n++], p, MAX_PATH);
    }
    if (!g_pl_n) return 0;
    g_music_loop = loop ? 1 : 0;
    g_pl_shuffle = shuffle && g_pl_n > 1;
    int first = g_pl_shuffle ? (int)(GetTickCount() % (DWORD)g_pl_n) : 0;
    if (!music_start_track(first)) { g_pl_n = 0; return 0; }
    g_music_on = 1;
    music_mute_game();
    wl_log("music: playing %d track(s)%s%s", g_pl_n, loop ? " (loop)" : "", g_pl_shuffle ? " (shuffle)" : "");
    return 1;
}
int wl_music_play(const char *path, int loop) {
    const char *one[1] = { path };
    return wl_music_play_list(one, 1, loop, 0);
}
// resume_game: start the game's own soundtrack again (only while a match is on screen)
static void music_stop(int resume_game) {
    int was = g_music_on || g_music;
    music_release();
    g_music_on = 0;
    if (g_music_muted >= 0 && resume_game && music_manager())
        ((MusicPlay_t)0x62a9f0)(music_manager(), g_music_muted, 0);
    g_music_muted = -1;
    if (was) wl_log("music: stopped");
}
void wl_music_stop(void) { music_stop(game_screen() != NULL); }
// The match is over (new match, end screen, main menu, game screen gone): the scripts' music AND
// their sound files end. Sound.PlayFile plays on the SFX channel in its own handles
// (g_lua_sfx_handle, g_timed_sfx); a long file started at a victory (Napoleonic Wars 1.1 played
// the game's won1.mp3 there) used to run on into the main menu (2026-11-29). The game's own
// soundtrack is not started again here: the end screen and the menu start their own music.
void wl_sound_end_match(void) {
    if (!g_match_sound && !g_music_on && !g_music) return;
    g_match_sound = 0;
    music_stop(0);
    wl_sound_release(&g_lua_sfx_handle);   // one release each: it also stops them (see wl_sound_release)
    wl_sound_release(&g_timed_sfx);
    wl_log("music: match sounds ended");
}
static void music_frame(void) {
    if (!g_music_on) return;
    DWORD now = GetTickCount();
    if (now - g_music_started < 1500) return;
    if (now - g_music_checked >= 250) { g_music_checked = now; music_mute_game(); }
    // every frame (a set lookup): the next track starts within one frame of the last one's end
    if (g_music && ((IsPlaying_t)0x46af90)(g_music)) return;
    int next = g_pl_i + 1;
    if (g_pl_shuffle) {
        next = (int)((now / 7 + (DWORD)g_pl_i * 13u + 1u) % (DWORD)g_pl_n);
        if (next == g_pl_i) next = (next + 1) % g_pl_n;
    } else if (next >= g_pl_n) {
        if (!g_music_loop) { wl_sound_release(&g_music); g_music_on = 0; music_stop(game_screen() != NULL); return; }
        next = 0;
        if (g_pl_n == 1) wl_log("music: loop");
    }
    if (!music_start_track(next)) { g_music_on = 0; }
}

void wl_install_lua_game(void) {
    static const BYTE start_orig[] = { 0x55, 0x8b, 0xec, 0x6a, 0xff };
    static const BYTE msg_orig[] = { 0x55, 0x8b, 0xec, 0x8b, 0x89, 0x28, 0x0c, 0x00, 0x00 };
    wl_script_set_mp_info(wl_is_multiplayer, wl_cheats_enabled);
    wl_script_set_feature(wl_feature);
    wl_script_set_dev_ctx_fn(wl_cmd_set_dev_ctx);
    wl_script_set_reload_mods(wl_hotreload_from_lua);
    wl_script_set_scenario_fn(wl_scenario_info);   // Game.Scenario() (scenarios.c)
    if (memcmp((void *)0x6cbed0, msg_orig, sizeof msg_orig) == 0)
    { wl_script_set_ui(lua_message, lua_dialog); wl_script_set_game(wl_game_api()); wl_script_set_sound(lua_sound); wl_script_set_counter(wl_counter_set); wl_script_set_chat(lua_chat); wl_script_set_ask(lua_ask);
      static const WlUiApi ui = { wl_ui_create, wl_ui_destroy, wl_ui_set, wl_ui_get_text }; wl_script_set_uikit(&ui); }
    else
        wl_log("lua: unexpected bytes at 0x6cbed0, messages go to the log");
    if (memcmp((void *)0x62e790, start_orig, sizeof start_orig) != 0) {
        wl_log("lua: unexpected bytes at 0x62e790, no game_start event");
        return;
    }
    g_orig_start_game = (StartGame_t)wl_hook(0x62e790, hook_start_game, sizeof start_orig);
    if (memcmp((void *)0x6c3310, start_orig, sizeof start_orig) == 0)   // same 5-byte prologue
        g_orig_tick = (ScreenTick_t)wl_hook(0x6c3310, hook_tick, sizeof start_orig);
    else
        wl_log("lua: unexpected bytes at 0x6c3310, messages stay queued");
    void **slot = (void **)0x9d5300 + 49;
    if ((DWORD)*slot == 0x6b8f60) {
        DWORD old;
        g_orig_gs_event = (Event_t)*slot;
        VirtualProtect(slot, 4, PAGE_READWRITE, &old);
        *slot = (void *)hook_gs_event;
        VirtualProtect(slot, 4, old, &old);
    } else {
        wl_log("lua: GameScreen vtable slot 49 unexpected, wl.dialog disabled");
    }
    wl_install_counter();   // wl.counter text hook (src/counter.c)
    wl_log("lua: game hooks %s", g_orig_start_game ? "installed" : "FAILED");
}
