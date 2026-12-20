/* Host self-test: query dict.bin with the C engine and print candidates.
 * Build: gcc -O2 -o /tmp/sctest test_host.c sc.c
 * Usage: /tmp/sctest <dict.bin> <pinyin>...
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sc.h"

static void put_cp(unsigned c)
{
    if (c < 0x80) putchar((int)c);
    else if (c < 0x800) { putchar((int)(0xC0 | (c >> 6))); putchar((int)(0x80 | (c & 0x3F))); }
    else { putchar((int)(0xE0 | (c >> 12))); putchar((int)(0x80 | ((c >> 6) & 0x3F))); putchar((int)(0x80 | (c & 0x3F))); }
}

int main(int argc, char **argv)
{
    FILE *f;
    unsigned char *buf;
    long sz;
    int i;
    if (argc < 2) { fprintf(stderr, "usage: %s dict.bin [pinyin...]\n", argv[0]); return 2; }
    f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fprintf(stderr, "read failed\n"); return 2; }
    fclose(f);
    if (sc_open(buf, (unsigned)sz) != 0) { fprintf(stderr, "open: %s\n", sc_error()); return 1; }
    for (i = 2; i < argc; ++i) {
        sc_cand out[64];
        int n = sc_query(argv[i], out, 64), k, j;
        printf("%s:", argv[i]);
        for (k = 0; k < n; ++k) {
            printf(" ");
            for (j = 0; out[k].cp[j]; ++j) put_cp(out[k].cp[j]);
            printf("/%d", out[k].consumed);
        }
        printf("\n");
    }
    sc_close();
    free(buf);
    return 0;
}
