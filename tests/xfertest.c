/* Remote-supplied filenames must never escape the download directory or
 * reach a DOS device. Results go to XFER.LOG. */
#include <stdio.h>
#include <string.h>
#include "xfer.h"

static const char *const cases[][2] = {
    { "../../autoexec.bat",          "AUTOEXEC.BAT" },
    { "C:\\DOS\\COMMAND.COM",        "COMMAND.COM" },
    { "..\\..\\CONFIG.SYS",          "CONFIG.SYS" },
    { "con",                         "_ON" },
    { "CON.txt",                     "_ON.TXT" },
    { "nul",                         "_UL" },
    { "com1",                        "_OM1" },
    { "LPT1.doc",                    "_PT1.DOC" },
    { "averylongfilename.extension", "AVERYLON.EXT" },
    { "a b+c.t t",                   "A_B_C.T_T" },
    { "",                            "NONAME" },
    { "dir/",                        "NONAME" },
    { ".profile",                    "NONAME.PRO" },
    { "file*?.b|n",                  "FILE__.B_N" },
    { NULL, NULL }
};

int main(void)
{
    FILE *lg = fopen("XFER.LOG", "w");
    char out[16];
    int i, fails = 0;

    for (i = 0; cases[i][0] != NULL; i++) {
        xfer_safe_name(cases[i][0], out);
        if (strcmp(out, cases[i][1]) != 0) {
            fails++;
            fprintf(lg, "FAILED: [%s] gave [%s], wanted [%s]\n", cases[i][0], out, cases[i][1]);
        }
    }
    if (fails)
        fprintf(lg, "FAIL %d of %d\n", fails, i);
    else
        fprintf(lg, "PASS %d\n", i);
    fclose(lg);
    return fails != 0;
}
