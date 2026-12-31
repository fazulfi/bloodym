#include "jsc_unlock.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int usage(void) {
    fputs("usage: bloodym-unlock prepare PLAYER OUT | unlock SCRIPT SIGNATURE PACE\n", stderr);
    return 2;
}

static int pump(FILE *in, FILE *out) {
    char buf[65536];
    size_t got = 0;
    while ((got = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, got, out) != got) return 1;
    }
    return ferror(in) != 0;
}

static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) {
        fprintf(stderr, "bloodym-unlock: cannot read %s\n", from);
        return 1;
    }
    FILE *out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        fprintf(stderr, "bloodym-unlock: cannot write %s\n", to);
        return 1;
    }
    int failed = pump(in, out);
    fclose(in);
    if (fclose(out) != 0) failed = 1;
    if (failed) {
        fprintf(stderr, "bloodym-unlock: copy failed\n");
        return 1;
    }
    return 0;
}

static int unlock(const char *script, const char *sig, const char *pace) {
    uint8_t buf[4096];
    int32_t n = bym_jsc_unlock(script, sig, pace, buf, (int32_t)sizeof(buf));
    if (n <= 0) {
        fputs("bloodym-unlock: the player script gave no answer\n", stderr);
        return 1;
    }
    if (fwrite(buf, 1, (size_t)n, stdout) != (size_t)n) return 1;
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && strcmp(argv[1], "prepare") == 0) return copy_file(argv[2], argv[3]);
    if (argc == 5 && strcmp(argv[1], "unlock") == 0) return unlock(argv[2], argv[3], argv[4]);
    return usage();
}
