#include <stdio.h>
#include <string.h>

static int copy_file(const char *from, const char *to) {
    FILE *in = fopen(from, "rb");
    if (!in) return 1;
    FILE *out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        return 1;
    }
    char buf[4096];
    size_t got;
    int failed = 0;
    while ((got = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, got, out) != got) {
            failed = 1;
            break;
        }
    }
    fclose(in);
    fclose(out);
    return failed;
}

static int unlock(const char *sig, const char *pace) {
    if (strcmp(sig, "locked") != 0) return 1;
    printf("open/%s\nquick-%s\n", sig, pace);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    if (strcmp(argv[1], "prepare") == 0) return copy_file(argv[2], argv[3]);
    if (strcmp(argv[1], "unlock") == 0) {
        if (argc < 5) return 2;
        return unlock(argv[3], argv[4]);
    }
    return 2;
}
