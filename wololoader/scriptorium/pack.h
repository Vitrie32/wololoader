// ==========================================================================
// Scriptorium v2 - Mod Packs
//
// Purpose:
//   /api/pack/* routes for the "Mod Packs" page: a pack is a name and a list of
//   Mod Hub mod ids (with optional versions) that friends install in the game
//   with Mods > Install Pack. The format and the share code are made by
//   src/modlist.c, the same code the game reads them with.
// ==========================================================================

#ifndef SC_PACK_H
#define SC_PACK_H

#include "server.h"

void pack_handle_encode(ServerState *s, const HttpRequest *req, HttpResponse *res);
void pack_handle_decode(ServerState *s, const HttpRequest *req, HttpResponse *res);
void pack_handle_save(ServerState *s, const HttpRequest *req, HttpResponse *res);
void pack_handle_open_folder(ServerState *s, const HttpRequest *req, HttpResponse *res);

#endif // SC_PACK_H
