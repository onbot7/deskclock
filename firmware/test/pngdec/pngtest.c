/* Host test for main/pngdec.c against gen_corpus.py output; run via run.sh. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pngdec.h"

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s corpus_dir\n", argv[0]);
        return 2;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/manifest.txt", argv[1]);
    FILE *m = fopen(path, "r");
    if (!m) {
        perror(path);
        return 2;
    }
    char name[256];
    int max_dim, exp_err, exp_w, exp_h;
    unsigned long max_raw;
    int total = 0, fails = 0;
    static uint16_t out[256 * 256];
    while (fscanf(m, "%255s %d %lu %d %d %d", name, &max_dim, &max_raw, &exp_err, &exp_w, &exp_h) == 6) {
        total++;
        snprintf(path, sizeof(path), "%s/%s.png", argv[1], name);
        FILE *f = fopen(path, "rb");
        memset(out, 0xA5, sizeof(out));
        pngdec_info_t info;
        pngdec_err_t err = pngdec_decode(f, out, max_dim, max_raw, &info);
        fclose(f);
        if ((int)err != exp_err) {
            printf("FAIL %s: err %s (%d), want %d\n", name, pngdec_strerror(err), err, exp_err);
            fails++;
            continue;
        }
        if (err != PNGDEC_OK) {
            continue;
        }
        if (info.out_w != exp_w || info.out_h != exp_h) {
            printf("FAIL %s: %dx%d, want %dx%d\n", name, info.out_w, info.out_h, exp_w, exp_h);
            fails++;
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s.565", argv[1], name);
        FILE *e = fopen(path, "rb");
        size_t n = (size_t)exp_w * exp_h;
        uint16_t *want = malloc(n * 2);
        if (!e || fread(want, 2, n, e) != n) {
            printf("FAIL %s: cannot read expected\n", name);
            fails++;
        } else {
            for (size_t i = 0; i < n; i++) {
                if (out[i] != want[i]) {
                    printf("FAIL %s: pixel %zu (%zu,%zu) got %04x want %04x\n", name, i,
                           i % exp_w, i / exp_w, out[i], want[i]);
                    fails++;
                    break;
                }
            }
            if (out[n] != 0xA5A5) {
                printf("FAIL %s: wrote past %zu pixels\n", name, n);
                fails++;
            }
        }
        if (e) {
            fclose(e);
        }
        free(want);
    }
    fclose(m);
    printf("%d/%d passed\n", total - fails, total);
    return fails ? 1 : 0;
}
