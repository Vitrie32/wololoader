// Native test of src/acheck.c (multiplayer anti-cheat core: packets, validation, verdicts).
//   gcc -O1 -Wall -Wextra -std=c11 -Isrc -o $HOME/.cache/wl-test/test_acheck tools/test_acheck.c src/acheck.c -lm
//   $HOME/.cache/wl-test/test_acheck
#include "acheck.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void make_mods(AcModSum *m, int n, uint32_t salt) {
    for (int i = 0; i < n; i++) {
        char id[32];
        snprintf(id, sizeof id, "Mod%02d", i);
        m[i].id = ac_mod_id(id);
        for (int g = 0; g < AC_GROUPS; g++) m[i].g[g] = (uint32_t)(i * 100 + g) ^ salt;
    }
}

// Sends a report through packets into rep (every machine's executor does this).
static int deliver_content(AcContent *rep, int pid, int flags, uint32_t ver, const AcModSum *m, int n) {
    static uint8_t pk[8][AC_PKT_MAX];
    int sz[8];
    int np = ac_build_content(pid, flags, ver, m, n, pk, sz, 8);
    int done = 0;
    for (int i = np - 1; i >= 0; i--) {          // out of order on purpose
        CHECK(sz[i] <= AC_PKT_MAX);
        CHECK(ac_packet_ok(pk[i]));
        done |= ac_absorb_content(rep, pk[i]);
    }
    return done;
}

int main(void) {
    // ---- ids and hashes ----
    CHECK(ac_mod_id("LastStand") == ac_mod_id("laststand"));
    CHECK(ac_mod_id("LastStand") != ac_mod_id("LastStand2"));
    CHECK(ac_mod_id("") != 0);

    // ---- content packets: round trip of 25 mods (3 packets) ----
    AcModSum a[25], b[25];
    make_mods(a, 25, 0);
    AcContent rep[AC_MAX_PLAYERS];
    int have[AC_MAX_PLAYERS] = {0};
    memset(rep, 0, sizeof rep);
    CHECK(deliver_content(&rep[1], 1, AC_F_STRICT, 0x1234, a, 25) == 1);
    CHECK(rep[1].got && rep[1].n == 25 && rep[1].flags == AC_F_STRICT && rep[1].version == 0x1234);
    CHECK(memcmp(rep[1].mods, a, sizeof a) == 0);
    // zero mods: one packet
    AcContent z; memset(&z, 0, sizeof z);
    CHECK(deliver_content(&z, 2, 0, 7, a, 0) == 1 && z.got && z.n == 0);

    // ---- forged / damaged packets ----
    uint8_t pk[8][AC_PKT_MAX]; int sz[8];
    int np = ac_build_content(3, 0, 1, a, 25, pk, sz, 8);
    CHECK(np == 3);
    uint8_t bad[AC_PKT_MAX];
    memcpy(bad, pk[0], AC_PKT_MAX); bad[1] = 0;  CHECK(!ac_packet_ok(bad));   // Gaia never reports
    memcpy(bad, pk[0], AC_PKT_MAX); bad[1] = 9;  CHECK(!ac_packet_ok(bad));
    memcpy(bad, pk[0], AC_PKT_MAX); bad[5] = 200; CHECK(!ac_packet_ok(bad));  // too many mods
    memcpy(bad, pk[0], AC_PKT_MAX); bad[7] = 2;  CHECK(!ac_packet_ok(bad));   // parts do not fit n
    memcpy(bad, pk[0], AC_PKT_MAX); bad[6] = 5;  CHECK(!ac_packet_ok(bad));   // part beyond parts
    memcpy(bad, pk[0], AC_PKT_MAX); bad[2] = 9;  CHECK(!ac_packet_ok(bad));   // unknown kind
    // a record changed in flight: the total no longer matches, the report is dropped
    AcContent t; memset(&t, 0, sizeof t);
    memcpy(bad, pk[1], AC_PKT_MAX); bad[20] ^= 1;
    ac_absorb_content(&t, pk[0]); ac_absorb_content(&t, bad);
    CHECK(ac_absorb_content(&t, pk[2]) == 0 && !t.got);

    // ---- verdict: three players agree, a fourth edited a script of mod 3 ----
    memset(rep, 0, sizeof rep);
    for (int p = 1; p <= 3; p++) { deliver_content(&rep[p], p, AC_F_STRICT, 5, a, 25); have[p] = 1; }
    memcpy(b, a, sizeof b);
    b[3].g[AC_G_SCRIPTS] ^= 0x55;
    b[3].g[AC_G_LOADED] ^= 0x66;
    deliver_content(&rep[4], 4, AC_F_STRICT, 5, b, 25); have[4] = 1;
    AcVerdict v;
    CHECK(ac_judge_content(rep, have, &v) == 1);
    CHECK(v.ref_pid == 1 && v.majority == 1 && v.differ[4] && !v.differ[2]);
    CHECK(v.nfind == 1 && v.find[0].pid == 4 && v.find[0].mod == a[3].id);
    CHECK(v.find[0].what == ((1 << AC_G_SCRIPTS) | (1 << AC_G_LOADED)));
    char gt[64];
    ac_groups_text(v.find[0].what, gt, sizeof gt);
    CHECK(strcmp(gt, "scripts, loaded scripts") == 0);

    // the cheater is player 1 (the reference by id): the majority still decides
    memset(rep, 0, sizeof rep); memset(have, 0, sizeof have);
    deliver_content(&rep[1], 1, 0, 5, b, 25); have[1] = 1;
    for (int p = 2; p <= 3; p++) { deliver_content(&rep[p], p, 0, 5, a, 25); have[p] = 1; }
    CHECK(ac_judge_content(rep, have, &v) == 1 && v.ref_pid == 2 && v.majority && v.differ[1]);

    // two players, different: a tie, no majority (nobody may be removed), reference = lowest id
    memset(rep, 0, sizeof rep); memset(have, 0, sizeof have);
    deliver_content(&rep[2], 2, 0, 5, a, 25); have[2] = 1;
    deliver_content(&rep[5], 5, 0, 5, b, 25); have[5] = 1;
    CHECK(ac_judge_content(rep, have, &v) == 1 && v.ref_pid == 2 && !v.majority && v.differ[5]);

    // missing / extra mod and another Wololoader version
    memset(rep, 0, sizeof rep); memset(have, 0, sizeof have);
    deliver_content(&rep[1], 1, 0, 5, a, 25); have[1] = 1;
    deliver_content(&rep[2], 2, 0, 5, a, 25); have[2] = 1;
    deliver_content(&rep[3], 3, 0, 6, a, 24); have[3] = 1;   // mod 24 off, another version
    CHECK(ac_judge_content(rep, have, &v) == 1);
    int saw_ver = 0, saw_missing = 0;
    for (int i = 0; i < v.nfind; i++) {
        if (v.find[i].what == AC_D_VERSION) saw_ver = 1;
        if (v.find[i].what == AC_D_MISSING && v.find[i].mod == a[24].id) saw_missing = 1;
    }
    CHECK(saw_ver && saw_missing);
    memset(rep, 0, sizeof rep); memset(have, 0, sizeof have);
    deliver_content(&rep[1], 1, 0, 5, a, 24); have[1] = 1;
    deliver_content(&rep[2], 2, 0, 5, a, 24); have[2] = 1;
    deliver_content(&rep[3], 3, 0, 5, a, 25); have[3] = 1;   // one more mod on
    CHECK(ac_judge_content(rep, have, &v) == 1 && v.nfind == 1 && v.find[0].what == AC_D_EXTRA);
    // all agree
    memset(rep, 0, sizeof rep); memset(have, 0, sizeof have);
    for (int p = 1; p <= 8; p++) { deliver_content(&rep[p], p, 0, 5, a, 25); have[p] = 1; }
    CHECK(ac_judge_content(rep, have, &v) == 0 && v.nfind == 0);

    // ---- state packets and verdicts ----
    AcModState s[40], s2[40];
    for (int i = 0; i < 40; i++) { s[i].id = ac_mod_id("x") + (uint32_t)i; s[i].h = (uint32_t)i * 7; }
    memcpy(s2, s, sizeof s2);
    s2[33].h ^= 1;
    AcState st[AC_MAX_PLAYERS];
    memset(st, 0, sizeof st); memset(have, 0, sizeof have);
    for (int p = 1; p <= 3; p++) {
        np = ac_build_state(p, 4, 0xabc, p == 3 ? s2 : s, 40, pk, sz, 8);
        CHECK(np == 2);
        int done = 0;
        for (int i = 0; i < np; i++) { CHECK(ac_packet_ok(pk[i])); done |= ac_absorb_state(&st[p], pk[i]); }
        CHECK(done && st[p].round == 4 && st[p].n == 40);
        have[p] = 1;
    }
    CHECK(ac_judge_state(st, have, &v) == 1 && v.differ[3] && v.majority);
    CHECK(v.nfind == 1 && v.find[0].mod == s[33].id && v.find[0].what == 1);
    // game state differs too
    st[3].game = 0xabd;
    CHECK(ac_judge_state(st, have, &v) == 1 && v.nfind == 2 && v.find[0].what == AC_D_GAME);
    // a state packet whose count does not fit its part is refused
    np = ac_build_state(1, 1, 1, s, 40, pk, sz, 8);
    memcpy(bad, pk[0], AC_PKT_MAX); bad[13] = 31; CHECK(!ac_packet_ok(bad));
    memcpy(bad, pk[1], AC_PKT_MAX); bad[13] = 30; CHECK(!ac_packet_ok(bad));
    CHECK(ac_build_round(2, 300, bad) == 8 && ac_packet_ok(bad) && (bad[4] | (bad[5] << 8)) == 300);

    // ---- value checks used by gamecmd.c ----
    CHECK(ac_float_ok(100.0f, 1e6f));
    CHECK(!ac_float_ok(NAN, 1e6f));
    CHECK(!ac_float_ok(INFINITY, 1e6f));
    CHECK(!ac_float_ok(-2e6f, 1e6f));
    uint8_t name[32] = "points";
    CHECK(ac_console_name_ok(name));
    uint8_t empty[32] = {0};
    CHECK(!ac_console_name_ok(empty));
    uint8_t ctl[32] = "a\x01";
    CHECK(!ac_console_name_ok(ctl));
    uint8_t full[32];
    memset(full, 'a', 32);
    CHECK(ac_console_name_ok(full));

    // ---- lobby lines ----
    char txt[AC_MAX_MODS * AC_SUMS_REC + 1];
    int len = ac_sums_text(a, 25, txt, sizeof txt);
    CHECK(len == 25 * AC_SUMS_REC);
    AcModSum back[AC_MAX_MODS];
    CHECK(ac_sums_parse(txt, back, AC_MAX_MODS) == 25 && back[7].id == a[7].id && back[7].g[4] == (a[7].g[4] & 0xffff));
    CHECK(ac_sums_parse("zz", back, AC_MAX_MODS) < 0);
    CHECK(ac_sums_parse("", back, AC_MAX_MODS) == 0);
    char small[40];
    CHECK(ac_sums_text(a, 25, small, sizeof small) < 0);
    AcFinding fd[8];
    memcpy(b, a, sizeof b);
    b[2].g[AC_G_FILES] ^= 1;
    CHECK(ac_sums_diff(a, 25, b, 24, fd, 8) == 2);         // mod 2 files differ, mod 24 off for them
    CHECK(fd[0].mod == a[2].id && fd[0].what == (1 << AC_G_FILES) && fd[1].what == AC_D_MISSING);
    CHECK(ac_sums_diff(a, 24, a, 25, fd, 8) == 1 && fd[0].what == AC_D_EXTRA);
    CHECK(ac_sums_diff(a, 25, back, 25, fd, 8) == 0);      // 16-bit compare

    // ---- who sent a packet: forged senders (acheck.h ac_cmd_info / ac_sender_verdict / AcIdent) ----
    {
        // A match: humans 1 (script host), 2, 3; computer 4 (an enemy of everyone); Gaia 0. Players 1 and 2
        // are allies, 3 is the enemy of both. round_host = 1.
        #define SQ(c, snd, clm, hum, enm) ((AcSenderQ){ (c), (snd), (clm), 1, 1, 1, (hum), (enm) })
        uint8_t pk[AC_PKT_MAX];
        AcCmdInfo ci;
        memset(pk, 0, sizeof pk);

        // classification and minimum sizes
        pk[0] = 5; pk[1] = 2; pk[3] = AC_M_RES;
        ci = ac_cmd_info(pk, 8);  CHECK(ci.cls == AC_CL_CHANGE && ci.claimed == 2 && ci.min_size == 8);
        pk[3] = AC_M_RES16; ci = ac_cmd_info(pk, 12); CHECK(ci.cls == AC_CL_CHANGE && ci.min_size == 12);
        pk[3] = AC_M_DEFEAT; ci = ac_cmd_info(pk, 8); CHECK(ci.cls == AC_CL_OWNER);
        pk[3] = AC_M_WIN;    ci = ac_cmd_info(pk, 8); CHECK(ci.cls == AC_CL_OWNER);
        pk[3] = AC_M_CONSOLE; ci = ac_cmd_info(pk, 40); CHECK(ci.cls == AC_CL_HOST && ci.min_size == 40);
        pk[3] = AC_M_VANISH; ci = ac_cmd_info(pk, 8); CHECK(ci.cls == AC_CL_OPEN);
        pk[3] = AC_M_REMOVE; ci = ac_cmd_info(pk, 12); CHECK(ci.cls == AC_CL_OPEN);
        pk[3] = AC_M_SPAWN; pk[4] = 3; ci = ac_cmd_info(pk, 38); CHECK(ci.cls == AC_CL_CHANGE && ci.min_size == 38);
        pk[3] = AC_MARK; pk[2] = AC_K_ROUND; ci = ac_cmd_info(pk, 8); CHECK(ci.cls == AC_CL_ROUND);
        pk[2] = AC_K_CONTENT; ci = ac_cmd_info(pk, 16); CHECK(ci.cls == AC_CL_REPORT && ci.min_size == 16);
        pk[2] = AC_K_STATE; ci = ac_cmd_info(pk, 16); CHECK(ci.cls == AC_CL_REPORT);
        pk[3] = 0; ci = ac_cmd_info(pk, 8); CHECK(ci.cls == AC_CL_NONE);          // unmarked 0x05 (game's own cheat)
        pk[0] = 0x03; ci = ac_cmd_info(pk, 20); CHECK(ci.cls == AC_CL_NONE);      // orders are the game's own
        pk[0] = 0x04; pk[4] = 3; ci = ac_cmd_info(pk, 20); CHECK(ci.cls == AC_CL_CHANGE && ci.claimed == 3);
        pk[0] = 5; pk[3] = AC_M_RES; ci = ac_cmd_info(pk, 3); CHECK(ci.cls == AC_CL_OPEN && ci.min_size > 3);   // cannot name its mark
        pk[0] = 5; pk[3] = AC_M_SPAWN; pk[4] = 255; ci = ac_cmd_info(pk, 8); CHECK(ci.min_size == 8 + 2550);    // a forged count
        pk[3] = AC_M_RES; ci = ac_cmd_info(NULL, 8); CHECK(ci.cls == AC_CL_NONE);

        // reports are always the sender's own
        CHECK(ac_sender_verdict(&SQ(AC_CL_REPORT, 2, 2, 1, 0)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_REPORT, 2, 3, 1, 0)) != NULL);          // forged: 2 reports as 3
        CHECK(ac_sender_verdict(&SQ(AC_CL_REPORT, 3, 1, 1, 0)) != NULL);          // 3 reports as the host
        // round trigger: the round host, for itself
        CHECK(ac_sender_verdict(&SQ(AC_CL_ROUND, 1, 1, 1, 0)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_ROUND, 2, 2, 1, 0)) != NULL);           // not the round host
        CHECK(ac_sender_verdict(&SQ(AC_CL_ROUND, 2, 1, 1, 0)) != NULL);           // claims to be the host
        { AcSenderQ q = SQ(AC_CL_ROUND, 2, 2, 1, 0); q.round_host = 2; CHECK(ac_sender_verdict(&q) == NULL); }   // host 1 is out: 2 leads rounds
        // console: the script host, for itself
        CHECK(ac_sender_verdict(&SQ(AC_CL_HOST, 1, 1, 1, 0)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_HOST, 2, 2, 1, 0)) != NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_HOST, 2, 1, 1, 0)) != NULL);
        // changes (resources, techs, ages, stats, creates): yourself, Gaia, allies; the host for computers
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 2, 2, 1, 0)) == NULL);          // own
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 2, 0, 0, 0)) == NULL);          // Gaia, from a button
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 2, 1, 1, 0)) == NULL);          // ally (Scout Network style)
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 2, 3, 1, 1)) != NULL);          // forged: gold for the enemy human
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 1, 4, 0, 1)) == NULL);          // the host's event for the enemy computer
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 2, 4, 0, 1)) != NULL);          // a non-host for the enemy computer
        CHECK(ac_sender_verdict(&SQ(AC_CL_CHANGE, 2, 4, 0, 0)) == NULL);          // ... an allied computer is a button handler's reach
        { AcSenderQ q = SQ(AC_CL_CHANGE, 2, 6, 0, 0); q.claimed_exists = 0; CHECK(ac_sender_verdict(&q) != NULL); }   // no such player
        // defeat / win: yourself, or the host for a computer; never an ally or enemy human
        CHECK(ac_sender_verdict(&SQ(AC_CL_OWNER, 2, 2, 1, 0)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_OWNER, 2, 1, 1, 0)) != NULL);           // defeat the host (an ally!)
        CHECK(ac_sender_verdict(&SQ(AC_CL_OWNER, 2, 3, 1, 1)) != NULL);           // win for the enemy
        CHECK(ac_sender_verdict(&SQ(AC_CL_OWNER, 1, 4, 0, 1)) == NULL);           // host: the computer enemy loses
        CHECK(ac_sender_verdict(&SQ(AC_CL_OWNER, 2, 4, 0, 1)) != NULL);           // a non-host cannot
        CHECK(ac_sender_verdict(&SQ(AC_CL_OWNER, 2, 0, 0, 0)) != NULL);           // Gaia never wins or loses
        // open commands (unit removal), unmarked packets, unknown sender: never judged
        CHECK(ac_sender_verdict(&SQ(AC_CL_OPEN, 2, 3, 1, 1)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_NONE, 2, 3, 1, 1)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_REPORT, -1, 3, 1, 0)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_REPORT, 0, 3, 1, 0)) == NULL);
        CHECK(ac_sender_verdict(&SQ(AC_CL_REPORT, 9, 3, 1, 0)) == NULL);
        // every machine decides alike: the verdict depends on nothing but the query
        { AcSenderQ q = SQ(AC_CL_CHANGE, 2, 3, 1, 1); const char *a = ac_sender_verdict(&q), *b = ac_sender_verdict(&q); CHECK(a == b && a); }

        // identity tally: slot numbers equal player ids -> rules on; mostly different -> rules off
        AcIdent id;
        ac_ident_reset(&id);
        CHECK(ac_ident_ok(&id));                                                  // nothing seen yet: on
        ac_ident_note(&id, 1, 1); ac_ident_note(&id, 2, 2); ac_ident_note(&id, 3, 1);   // 3 forges one report
        CHECK(id.match == 2 && id.mismatch == 1 && ac_ident_ok(&id));            // a lone forger does not switch it off
        ac_ident_note(&id, 3, 3);                                                  // later packets of a sender are ignored
        CHECK(id.match == 2 && id.mismatch == 1);
        ac_ident_reset(&id);
        ac_ident_note(&id, 2, 1); ac_ident_note(&id, 3, 2);                        // shifted numbering: all differ
        CHECK(!ac_ident_ok(&id));
        ac_ident_reset(&id);
        ac_ident_note(&id, 1, 1); ac_ident_note(&id, 2, 1);                        // 1 against 1 (two players): stays on
        CHECK(ac_ident_ok(&id));
        ac_ident_note(&id, 0, 5); ac_ident_note(&id, 9, 5);                        // out-of-range senders are not counted
        CHECK(id.match + id.mismatch == 2);
    }

    printf("test_acheck: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
