/* Compiles every script named on the command line; results go to SCCHECK.LOG. */
#include <stdio.h>
#include "script.h"


int main(int argc, char **argv)
{
    FILE *lg = fopen("SCCHECK.LOG", "w");
    static sc_program p;
    char err[120];
    int i, fails = 0;

    for (i = 1; i < argc; i++) {
        if (sc_compile(argv[i], &p, err) != 0) {
            fprintf(lg, "FAIL %s\n", err);
            fails++;
        } else {
            fprintf(lg, "ok   %-14s %u bytes, %u vars\n", argv[i], p.code_len, p.nvars);
            sc_free(&p);
        }
    }
    fprintf(lg, "%d of %d compiled\n", argc - 1 - fails, argc - 1);
    fclose(lg);
    return 0;
}
