// Native test for src/modlist.c (mod packs, share codes, lobby chunks, host/pack comparison).
//   gcc -O2 -Wall -Wextra -Wno-format-truncation -std=c11 -Isrc -o /tmp/t tools/test_modlist.c src/modlist.c src/hubcore.c src/json.c -lz -lm && /tmp/t
#include "../src/modlist.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
#define CHECK_STR(a, b) do { checks++; if (strcmp((a), (b)) != 0) { printf("FAIL %s:%d: got [%s] want [%s]\n", __FILE__, __LINE__, (a), (b)); fails++; } } while (0)

static void add(MlList *l, const char *id, const char *ver, int off, int hub) {
    MlMod *m = &l->mods[l->count++];
    memset(m, 0, sizeof *m);
    snprintf(m->id, sizeof m->id, "%s", id);
    snprintf(m->version, sizeof m->version, "%s", ver);
    m->off = off;
    m->hub = hub;
}

// A pretend Mod Hub: LastStand 2.5, Clash 1.2 (needs Wololoader 9.0), Old Mod 0.9.
static int fake_hub(const char *id, char *ver, size_t vcap, char *req, size_t rcap, void *user) {
    if (user) return -1;   // "list not known yet"
    req[0] = 0;
    if (!strcmp(id, "LastStand")) { snprintf(ver, vcap, "2.5"); return 1; }
    if (!strcmp(id, "Clash")) { snprintf(ver, vcap, "1.2"); snprintf(req, rcap, "9.0"); return 1; }
    if (!strcmp(id, "Old Mod")) { snprintf(ver, vcap, "0.9"); return 1; }
    return 0;
}

static const MlDiffItem *item(const MlDiff *d, const char *id) {
    for (int i = 0; i < d->count; i++) if (!strcmp(d->items[i].id, id)) return &d->items[i];
    return NULL;
}

int main(void) {
    char text[ML_TEXT_MAX], code[ML_CODE_MAX], json[16384], err[200];
    MlList a, b;

    // ---- text round trip, sorted and without repeats ----
    memset(&a, 0, sizeof a);
    snprintf(a.name, sizeof a.name, "Friday | night");      // '|' is taken out
    add(&a, "lastStand", "2.5", 0, 1);
    add(&a, "Clash of Empires", "v1.0-beta", 0, 0);
    add(&a, "Zeta", "", 1, 0);
    add(&a, "LASTSTAND", "9", 0, 0);                         // same folder on Windows
    add(&a, "Alpha", "", 0, 0);
    ml_normalize(&a);
    CHECK(a.count == 4);
    CHECK(ml_to_text(&a, text, sizeof text) > 0);
    CHECK_STR(text, "1|Friday  night|Alpha|Clash of Empires:v1.0-beta|LASTSTAND:9|Zeta::x");
    CHECK(ml_from_text(text, &b, err, sizeof err) == 0);
    CHECK(b.count == 4 && !strcmp(b.name, "Friday  night") && b.mods[3].off == 1 && !strcmp(b.mods[1].version, "v1.0-beta"));
    CHECK(ml_from_text("1||LastStand:2.5:h", &b, err, sizeof err) == 0 && b.count == 1 && b.mods[0].hub == 1 && !b.name[0]);
    CHECK(ml_from_text("1|", &b, err, sizeof err) == 0 && b.count == 0);
    CHECK(ml_from_text("2|x|A", &b, err, sizeof err) != 0);              // a newer format
    CHECK(ml_from_text("1|x|..", &b, err, sizeof err) != 0);             // never a path
    CHECK(ml_from_text("1|x|a/b", &b, err, sizeof err) != 0);
    CHECK(ml_from_text("1|x|a\\b", &b, err, sizeof err) != 0);
    CHECK(ml_from_text("1|x||A", &b, err, sizeof err) != 0);             // empty entry

    // ---- share code ----
    CHECK(ml_to_code(&a, code, sizeof code) > 0);
    CHECK(strncmp(code, "WLP1.", 5) == 0);
    CHECK(ml_from_code(code, &b, err, sizeof err) == 0);
    CHECK(ml_to_text(&b, json, sizeof json) > 0);
    CHECK_STR(json, text);
    // inside other text, wrapped by a messenger
    char wrapped[ML_CODE_MAX + 64];
    size_t half = strlen(code) / 2;
    snprintf(wrapped, sizeof wrapped, "join us: %.*s\r\n  %s have fun", (int)half, code, code + half);
    CHECK(ml_from_code(wrapped, &b, err, sizeof err) == 0 && b.count == 4);
    CHECK(ml_parse_any(wrapped, &b, err, sizeof err) == 0 && b.count == 4);
    // one changed character or a cut code is refused
    char bad[ML_CODE_MAX];
    snprintf(bad, sizeof bad, "%s", code);
    bad[8] = bad[8] == 'A' ? 'B' : 'A';
    CHECK(ml_from_code(bad, &b, err, sizeof err) != 0);
    snprintf(bad, sizeof bad, "%s", code);
    bad[strlen(bad) - 3] = 0;
    CHECK(ml_from_code(bad, &b, err, sizeof err) != 0);
    CHECK(ml_from_code("hello", &b, err, sizeof err) != 0);
    CHECK(ml_from_code("WLP1.!!!.0000", &b, err, sizeof err) != 0);
    // the same list always gives the same code
    char code2[ML_CODE_MAX];
    CHECK(ml_to_code(&b, code2, sizeof code2) < 0 || 1);
    ml_from_code(code, &b, err, sizeof err);
    ml_to_code(&b, code2, sizeof code2);
    CHECK_STR(code2, code);

    // ---- .wlpack JSON ----
    CHECK(ml_to_json(&a, json, sizeof json) > 0);
    CHECK(ml_from_json(json, &b, err, sizeof err) == 0);
    CHECK(ml_to_text(&b, code2, sizeof code2) > 0);
    CHECK_STR(code2, text);
    CHECK(ml_parse_any("\xef\xbb\xbf  {\"wlpack\":1,\"name\":\"P \\\"q\\\"\",\"mods\":[\"B\",{\"id\":\"A\",\"version\":\"1.0\",\"x\":1}]}", &b, err, sizeof err) == 0);
    CHECK(b.count == 2 && !strcmp(b.mods[0].id, "A") && !strcmp(b.mods[0].version, "1.0") && !strcmp(b.name, "P \"q\""));
    CHECK(ml_to_json(&b, json, sizeof json) > 0 && ml_from_json(json, &a, err, sizeof err) == 0 && !strcmp(a.name, "P \"q\""));
    CHECK(ml_from_json("{\"mods\":[]}", &b, err, sizeof err) != 0);                     // not a pack
    CHECK(ml_from_json("{\"wlpack\":2,\"mods\":[]}", &b, err, sizeof err) != 0);        // newer
    CHECK(ml_from_json("{\"wlpack\":1,\"mods\":[{\"id\":\"..\\\\x\"}]}", &b, err, sizeof err) != 0);
    CHECK(ml_from_json("{\"wlpack\":1,\"mods\":[{\"version\":\"1\"}]}", &b, err, sizeof err) != 0);
    CHECK(ml_from_json("[1,2", &b, err, sizeof err) != 0);
    // more than 64 mods are refused, not cut
    {
        char big[8192] = "{\"wlpack\":1,\"mods\":[";
        for (int i = 0; i < 65; i++) { char e[32]; snprintf(e, sizeof e, "%s\"m%d\"", i ? "," : "", i); strcat(big, e); }
        strcat(big, "]}");
        CHECK(ml_from_json(big, &b, err, sizeof err) != 0);
    }

    // ---- lobby chunks: 64 mods with long names survive the trip ----
    memset(&a, 0, sizeof a);
    for (int i = 0; i < ML_MAX_MODS; i++) {
        char id[64];
        snprintf(id, sizeof id, "Some Long Mod Folder Name Number %02d", i);
        add(&a, id, "12.34.56", 0, i & 1);
    }
    int len = ml_to_text(&a, text, sizeof text);
    CHECK(len > 0 && len < ML_TEXT_MAX);
    int parts = ml_chunk_count((size_t)len);
    CHECK(parts == (len + ML_CHUNK - 1) / ML_CHUNK);
    MlRx rx;
    memset(&rx, 0, sizeof rx);
    int done = 0;
    for (int p = 1; p <= parts; p++) {
        char line[256];
        int n = ml_chunk_line(text, p, parts, line, sizeof line);
        CHECK(n > 0 && n < 200 && strncmp(line, "[WLS] @mods ", 12) == 0);
        done = ml_rx_feed(&rx, line);
        CHECK(done == (p == parts));
    }
    CHECK(done == 1);
    CHECK_STR(rx.text, text);
    CHECK(ml_from_text(rx.text, &b, err, sizeof err) == 0 && b.count == ML_MAX_MODS);
    // other lines, lost parts and nonsense
    CHECK(ml_rx_feed(&rx, "[WLS] SomeMod 1/1|{}") == -1);
    CHECK(ml_rx_feed(&rx, "hello") == -1);
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 1/3|aaa") == 0);
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 3/3|ccc") == 0);      // part 2 lost: start over
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 2/3|bbb") == 0);
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 1/2|1||A") == 0);
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 2/2|:1.0") == 1);
    CHECK_STR(rx.text, "1||A:1.0");
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 0/0|x") == 0);
    CHECK(ml_rx_feed(&rx, "[WLS] @mods 1/9999|x") == 0);
    CHECK(ml_rx_feed(&rx, "[WLS] @mods garbage") == 0);
    CHECK(ml_chunk_line("abc", 2, 1, code, sizeof code) == -1);

    // ---- lobby comparison (strict) ----
    MlList host, me;
    MlDiff d;
    memset(&host, 0, sizeof host);
    memset(&me, 0, sizeof me);
    add(&host, "WololoaderBase", "1.0", 0, 0);
    add(&host, "LastStand", "2.5", 0, 1);        // I do not have it
    add(&host, "Clash", "1.2", 0, 1);            // I have 1.0
    add(&host, "Old Mod", "0.9", 0, 1);          // I have it, switched off
    add(&host, "HostOnly", "0.1", 0, 0);         // not on the Mod Hub
    add(&host, "Dev", "3.0", 0, 0);              // I have 2.0, the Hub has none
    add(&host, "Same", "1.0", 0, 0);
    add(&host, "HostOff", "1.0", 1, 0);          // off at the host, on here
    add(&me, "wololoaderbase", "0.5", 0, 0);     // other version of the base mod: not compared
    add(&me, "Clash", "1.0", 0, 0);
    add(&me, "old mod", "0.9", 1, 0);
    add(&me, "Dev", "2.0", 0, 0);
    add(&me, "Same", "v1.0", 0, 0);              // "v1.0" is 1.0
    add(&me, "HostOff", "1.0", 0, 0);
    add(&me, "Mine", "1.0", 0, 0);               // on here, unknown to the host
    add(&me, "MineOff", "1.0", 1, 0);            // off here: nobody cares
    ml_diff(&host, &me, 1, &d);
    CHECK(d.count == 7 && d.n_missing == 2 && d.n_version == 2 && d.n_off == 1 && d.n_extra == 2);
    CHECK(item(&d, "LastStand") && item(&d, "LastStand")->kind == ML_MISSING);
    CHECK(item(&d, "Clash") && item(&d, "Clash")->kind == ML_VERSION && !strcmp(item(&d, "Clash")->have, "1.0"));
    CHECK(item(&d, "old mod") && item(&d, "old mod")->kind == ML_OFF);     // the local folder's spelling
    CHECK(item(&d, "HostOff") && item(&d, "HostOff")->kind == ML_EXTRA);
    CHECK(item(&d, "Mine") && item(&d, "Mine")->kind == ML_EXTRA);
    CHECK(!item(&d, "Same") && !item(&d, "MineOff") && !item(&d, "wololoaderbase"));
    ml_diff_summary(&d, text, sizeof text);
    CHECK_STR(text, "2 missing, 2 other versions, 1 to switch on, 2 to switch off");

    ml_plan(&d, fake_hub, NULL, "0.7.5", 1);
    CHECK(item(&d, "LastStand")->action == ML_ACT_INSTALL && !strcmp(item(&d, "LastStand")->hub, "2.5"));
    CHECK(item(&d, "Clash")->action == ML_ACT_NEEDS_WL);
    CHECK(item(&d, "old mod")->action == ML_ACT_ENABLE);
    CHECK(item(&d, "HostOnly")->action == ML_ACT_ASK);
    CHECK(item(&d, "Dev")->action == ML_ACT_ASK);
    CHECK(item(&d, "Mine")->action == ML_ACT_DISABLE);
    CHECK(ml_plan_unsolved(&d) == 3);
    ml_plan(&d, fake_hub, NULL, "9.1", 1);
    CHECK(item(&d, "Clash")->action == ML_ACT_UPDATE);
    ml_item_text(item(&d, "Clash"), 1, text, sizeof text);
    CHECK_STR(text, "You have 1.0, the host has 1.2: version 1.2 comes from the Mod Hub");
    ml_item_text(item(&d, "HostOnly"), 1, text, sizeof text);
    CHECK_STR(text, "Missing, not on the Mod Hub: ask the host for this mod");
    ml_item_text(item(&d, "Mine"), 1, text, sizeof text);
    CHECK_STR(text, "On, but the host does not use it: will be switched off");
    // Mod Hub list not known yet: a preview only
    ml_plan(&d, fake_hub, &d, "9.1", 1);
    CHECK(item(&d, "LastStand")->action == ML_ACT_UNKNOWN && item(&d, "Mine")->action == ML_ACT_DISABLE);
    ml_item_text(item(&d, "LastStand"), 1, text, sizeof text);
    CHECK_STR(text, "Missing: version 2.5: will be looked up in the Mod Hub");

    // the host has an older version than the Mod Hub: nothing to download, the host must update
    memset(&host, 0, sizeof host);
    memset(&me, 0, sizeof me);
    add(&host, "LastStand", "2.4", 0, 0);
    add(&me, "LastStand", "2.5", 0, 0);
    ml_diff(&host, &me, 1, &d);
    ml_plan(&d, fake_hub, NULL, "0.7.5", 1);
    CHECK(d.count == 1 && d.items[0].kind == ML_VERSION && d.items[0].action == ML_ACT_HUB_OTHER);
    ml_item_text(&d.items[0], 1, text, sizeof text);
    CHECK_STR(text, "You have 2.5, the host has 2.4: the Mod Hub has 2.5, the host must update to it");
    // same lists: nothing
    ml_diff(&me, &me, 1, &d);
    CHECK(d.count == 0);
    ml_diff_summary(&d, text, sizeof text);
    CHECK_STR(text, "");

    // ---- pack comparison (not strict): versions are a minimum, other mods stay ----
    MlList pack;
    memset(&pack, 0, sizeof pack);
    memset(&me, 0, sizeof me);
    add(&pack, "LastStand", "2.0", 0, 0);        // I have 2.5: fine
    add(&pack, "Old Mod", "", 0, 0);             // any version; mine is off
    add(&pack, "Clash", "1.1", 0, 0);            // I have 1.0: too old
    add(&pack, "New", "", 0, 0);                 // missing, not on the Hub
    add(&pack, "Future", "5.0", 0, 0);
    add(&me, "LastStand", "2.5", 0, 0);
    add(&me, "Old Mod", "0.1", 1, 0);
    add(&me, "Clash", "1.0", 0, 0);
    add(&me, "Mine", "1.0", 0, 0);
    ml_diff(&pack, &me, 0, &d);
    CHECK(d.count == 4 && d.n_extra == 0 && d.n_off == 1 && d.n_version == 1 && d.n_missing == 2);
    ml_plan(&d, fake_hub, NULL, "9.1", 0);
    CHECK(item(&d, "Clash")->action == ML_ACT_UPDATE);          // Hub 1.2 >= 1.1
    CHECK(item(&d, "Old Mod")->action == ML_ACT_ENABLE);
    CHECK(item(&d, "New")->action == ML_ACT_ASK);
    ml_item_text(item(&d, "New"), 0, text, sizeof text);
    CHECK_STR(text, "Missing, not on the Mod Hub: ask who made the pack for this mod");
    // a pack that wants a newer version than the Hub has
    memset(&pack, 0, sizeof pack);
    add(&pack, "LastStand", "3.0", 0, 0);
    ml_diff(&pack, &me, 0, &d);
    ml_plan(&d, fake_hub, NULL, "9.1", 0);
    CHECK(d.count == 1 && d.items[0].action == ML_ACT_HUB_OTHER);

    printf("%s: %d checks, %d failed\n", fails ? "FAILED" : "ok", checks, fails);
    return fails ? 1 : 0;
}
