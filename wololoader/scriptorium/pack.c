// ==========================================================================
// Scriptorium v2 - Mod Packs HTTP Adapter
//
// Purpose:
//   POST /api/pack/encode       body: .wlpack JSON            -> { code, text, pack }
//   POST /api/pack/decode       body: { "text": code | JSON } -> { code, text, pack }
//   POST /api/pack/save         body: .wlpack JSON            -> { ok, file, dir }
//        writes <game>/wololoader/packs/<name>.wlpack (the game's Install Pack reads that folder)
//   POST /api/pack/open-folder                                -> { ok }
//   code = share code "WLP1.<...>", text = the .wlpack file's text, pack = the same as an object.
//   Everything goes through src/modlist.c, so the game and Scriptorium cannot disagree.
// ==========================================================================

#include "pack.h"
#include "launcher.h"
#include "../src/hubcore.h"
#include "../src/json.h"
#include "../src/modlist.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// MlList is several KB; the server handles one request at a time (single thread).
static MlList g_list;

static void respond_pack(HttpResponse *res, const MlList *l) {
    static char code[ML_CODE_MAX], text[16384];
    if (ml_to_code(l, code, sizeof code) < 0 || ml_to_json(l, text, sizeof text) < 0) {
        http_response_error(res, 400, "The pack is too big (at most 64 mods and 4000 characters)");
        return;
    }
    HubBuf b;
    hub_buf_init(&b);
    hub_buf_puts(&b, "{\"code\":");
    hub_buf_puts_escaped(&b, code);
    hub_buf_puts(&b, ",\"text\":");
    hub_buf_puts_escaped(&b, text);
    hub_buf_puts(&b, ",\"pack\":");
    hub_buf_puts(&b, text);
    hub_buf_puts(&b, "}");
    http_response_set_json(res, 200, b.data);
    free(b.data);
}

void pack_handle_encode(ServerState *s, const HttpRequest *req, HttpResponse *res) {
    (void)s;
    char err[200] = "";
    if (ml_from_json(req->body ? req->body : "", &g_list, err, sizeof err) != 0) {
        http_response_error(res, 400, err);
        return;
    }
    respond_pack(res, &g_list);
}

void pack_handle_decode(ServerState *s, const HttpRequest *req, HttpResponse *res) {
    (void)s;
    WlJsonVal *body = wl_json_parse(req->body ? req->body : "", NULL, 0);
    const char *text = body ? wl_json_str(wl_json_get(body, "text"), NULL) : NULL;
    char err[200] = "";
    if (!text) {
        wl_json_free(body);
        http_response_error(res, 400, "Missing \"text\"");
        return;
    }
    int rc = ml_parse_any(text, &g_list, err, sizeof err);
    wl_json_free(body);
    if (rc != 0) {
        http_response_error(res, 400, err);
        return;
    }
    respond_pack(res, &g_list);
}

static void packs_dir(const ServerState *s, char *out, size_t cap) {
    snprintf(out, cap, "%s/wololoader/packs", s->game_dir);
}

void pack_handle_save(ServerState *s, const HttpRequest *req, HttpResponse *res) {
    static char text[16384];
    char err[256] = "";
    if (ml_from_json(req->body ? req->body : "", &g_list, err, sizeof err) != 0) {
        http_response_error(res, 400, err);
        return;
    }
    if (g_list.count == 0) {
        http_response_error(res, 400, "The pack has no mods");
        return;
    }
    int len = ml_to_json(&g_list, text, sizeof text);
    if (len < 0) {
        http_response_error(res, 400, "The pack is too big");
        return;
    }
    // File name from the pack name: letters, digits, space, '_' and '-' only.
    char name[64];
    size_t o = 0;
    for (const char *p = g_list.name; *p && o + 1 < sizeof name; p++) {
        unsigned char c = (unsigned char)*p;
        name[o++] = (isalnum(c) || c == '_' || c == '-' || c == ' ') ? (char)c : '_';
    }
    while (o > 0 && name[o - 1] == ' ') o--;
    name[o] = 0;
    const char *base = name;
    while (*base == ' ') base++;
    if (!*base) base = "pack";

    char dir[MAX_PATH], path[MAX_PATH];
    packs_dir(s, dir, sizeof dir);
    if (hub_mkdir_p(dir) != 0) {
        http_response_error(res, 500, "Could not create the wololoader/packs folder");
        return;
    }
    snprintf(path, sizeof path, "%s/%s.wlpack", dir, base);
    if (hub_atomic_write_file(path, text, (size_t)len, err, sizeof err) != 0) {
        http_response_error(res, 500, err[0] ? err : "Could not write the pack file");
        return;
    }
    HubBuf b;
    hub_buf_init(&b);
    hub_buf_puts(&b, "{\"ok\":true,\"file\":");
    char file[96];
    snprintf(file, sizeof file, "%s.wlpack", base);
    hub_buf_puts_escaped(&b, file);
    hub_buf_puts(&b, ",\"dir\":");
    hub_buf_puts_escaped(&b, dir);
    hub_buf_puts(&b, "}");
    http_response_set_json(res, 200, b.data);
    free(b.data);
}

void pack_handle_open_folder(ServerState *s, const HttpRequest *req, HttpResponse *res) {
    (void)req;
    char dir[MAX_PATH];
    packs_dir(s, dir, sizeof dir);
    hub_mkdir_p(dir);
    launcher_open_folder(dir);
    http_response_set_json(res, 200, "{\"ok\":true}");
}
