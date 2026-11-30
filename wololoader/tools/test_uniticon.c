// Native test of the portable part of src/uniticon.c (SLP 8-bit frame decoder, JASC palette).
// Build and run from wololoader/:
//   gcc -O2 -Wall -Wextra -std=c11 -Isrc -o /tmp/test_uniticon tools/test_uniticon.c src/uniticon.c
//   /tmp/test_uniticon "<game>" <frame> [out.ppm]
// Exit code 0 = the frame decoded and has opaque pixels; writes a PPM (alpha over white) if asked.
#include "uniticon.h"
#include <stdio.h>
#include <stdlib.h>

static unsigned char *slurp(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    *len = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *b = malloc((size_t)*len + 1);
    if (b && fread(b, 1, (size_t)*len, f) != (size_t)*len) { free(b); b = NULL; }
    fclose(f);
    return b;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <game dir> <frame> [out.ppm]\n", argv[0]); return 2; }
    char path[4096];
    long slen = 0, plen = 0;
    snprintf(path, sizeof path, "%s/resources/_common/drs/gamedata_x2/50730.slp", argv[1]);
    unsigned char *slp = slurp(path, &slen);
    snprintf(path, sizeof path, "%s/resources/_common/drs/interface/50500.bina", argv[1]);
    unsigned char *pal = slurp(path, &plen);
    uint8_t rgb[768];
    if (!slp || !pal || !wl_pal_parse((const char *)pal, (size_t)plen, rgb)) { fprintf(stderr, "FAIL: inputs\n"); return 1; }
    int w = 0, h = 0;
    uint32_t *px = wl_slp_decode_frame(slp, (size_t)slen, atoi(argv[2]), rgb, 2, &w, &h);
    if (!px) { fprintf(stderr, "FAIL: decode\n"); return 1; }
    int opaque = 0;
    for (int i = 0; i < w * h; i++) opaque += (px[i] >> 24) != 0;
    printf("frame %s: %dx%d, %d opaque pixels\n", argv[2], w, h, opaque);
    if (argc > 3) {
        FILE *o = fopen(argv[3], "wb");
        fprintf(o, "P6 %d %d 255\n", w, h);
        for (int i = 0; i < w * h; i++) {
            uint32_t c = px[i];
            int a = c >> 24;
            unsigned char t[3] = { (unsigned char)(a ? c >> 16 : 255), (unsigned char)(a ? c >> 8 : 255), (unsigned char)(a ? c : 255) };
            fwrite(t, 1, 3, o);
        }
        fclose(o);
    }
    free(px);
    return opaque > w * h / 4 ? 0 : 1;
}
