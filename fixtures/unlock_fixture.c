#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    if (strcmp(argv[1], "prepare") == 0) {
        FILE *in = fopen(argv[2], "rb");
        if (!in) return 1;
        FILE *out = fopen(argv[3], "wb");
        if (!out) {
            fclose(in);
            return 1;
        }
        char buf[4096];
        size_t got;
        while ((got = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, got, out) != got) {
                fclose(in);
                fclose(out);
                return 1;
            }
        }
        fclose(in);
        fclose(out);
        return 0;
    }
    if (strcmp(argv[1], "unlock") == 0) {
        if (argc < 5) return 2;
        if (strcmp(argv[3], "locked") != 0) return 1;
        printf("open/%s\nquick-%s\n", argv[3], argv[4]);
        return 0;
    }
    return 2;
}
