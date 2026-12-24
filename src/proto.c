/* Transfer protocols that are separate programs. An overlay. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include <conio.h>
#include <direct.h>
#include <bios.h>
#include "ticks.h"
#include "uart.h"
#include "ui.h"
#include "fm.h"
#include "extra.h"
#include "host.h"
#include "mail.h"
#include "config.h"
#include "more.h"


static const char pro_file[] = "RETERM.PRO";
char proto_list[80];            /* what !@ becomes: a file with the names to send */

enum { F_NAME, F_INFO, F_FILE, F_UP, F_DOWN, F_KEY, F_SIG, F_ASK, F_TOUP, F_TODOWN, F_BATCH, F_AUTO, F_COUNT };
static const char *const keys[F_COUNT] = {
    "NAME", "INFO", "FILE", "UPLOAD", "DOWNLOAD", "KEY", "SIGNATURE", "ASK", "TOUPDIR", "TODOWNDIR", "BATCH",
    "AUTODOWNLOAD"
};
static const char *const labels[F_COUNT] = {
    "Protocol name", "Information", "Program", "Upload parameters", "Download parameters", "Key in the menus",
    "Signature", "Ask for parameters", "Go to upload dir", "Go to download dir", "Several files at once",
    "Start by signature"
};

static char *text_of(extproto *p, int f, int *size)
{
    switch (f) {
    case F_NAME: *size = sizeof p->name; return p->name;
    case F_INFO: *size = sizeof p->info; return p->info;
    case F_FILE: *size = sizeof p->file; return p->file;
    case F_UP:   *size = sizeof p->up; return p->up;
    case F_DOWN: *size = sizeof p->down; return p->down;
    case F_KEY:  *size = sizeof p->key; return p->key;
    case F_SIG:  *size = sizeof p->sig; return p->sig;
    }
    return NULL;
}

static int *flag_of(extproto *p, int f)
{
    return f == F_ASK ? &p->ask : f == F_TOUP ? &p->to_up : f == F_TODOWN ? &p->to_down
         : f == F_BATCH ? &p->batch : &p->autodl;
}

void proto_load(void)
{
    char line[120], *v, *s;
    int slot = -1, i, size;
    FILE *f = fopen(pro_file, "r");
    memset(ep, 0, sizeof ep);
    if (f == NULL) {            /* two that many people have */
        strcpy(ep[0].name, "Zmodem external");
        strcpy(ep[0].info, "DSZ or GSZ by Omen Technology");
        strcpy(ep[0].file, "DSZ.COM");
        strcpy(ep[0].up, "port !P speed !B sz !F");
        strcpy(ep[0].down, "port !P speed !B rz");
        strcpy(ep[1].name, "HS/Link");
        strcpy(ep[1].info, "Both ways at the same time");
        strcpy(ep[1].file, "HSLINK.EXE");
        strcpy(ep[1].up, "-P!P -B!B !F");
        strcpy(ep[1].down, "-P!P -B!B");
        strcpy(ep[1].key, "H");
        ep[0].batch = ep[1].batch = ep[0].to_down = ep[1].to_down = 1;
        return;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if ((v = strchr(line, ' ')) == NULL)
            continue;
        *v++ = 0;
        if (stricmp(line, "PROTO") == 0) {
            slot = atoi(v) - 1;
            continue;
        }
        if (slot < 0 || slot >= CONF_PROTOS)
            continue;
        for (i = 0; i < F_COUNT; i++)
            if (stricmp(line, keys[i]) == 0) {
                if ((s = text_of(&ep[slot], i, &size)) != NULL)
                    copy_field(s, v, size);
                else
                    *flag_of(&ep[slot], i) = atoi(v) != 0;
            }
    }
    fclose(f);
}

void proto_save(void)
{
    int i, k, size;
    char *s;
    FILE *f = fopen(pro_file, "w");
    if (f == NULL) {
        note("Could not write RETERM.PRO");
        return;
    }
    for (i = 0; i < CONF_PROTOS; i++) {
        if (!ep[i].name[0])
            continue;
        fprintf(f, "PROTO %d\n", i + 1);
        for (k = 0; k < F_COUNT; k++)
            if ((s = text_of(&ep[i], k, &size)) == NULL)
                fprintf(f, "%s %d\n", keys[k], *flag_of(&ep[i], k));
            else if (s[0])
                fprintf(f, "%s %s\n", keys[k], s);
    }
    fclose(f);
}

static void proto_edit(extproto *p)
{
    static char text[F_COUNT][90];
    const char *rows[F_COUNT];
    char s[62], *at;
    int n = 0, i, size;
    for (;;) {
        for (i = 0; i < F_COUNT; i++) {
            at = text_of(p, i, &size);
            sprintf(text[i], "%-21s%-45.45s", labels[i], at != NULL ? at : *flag_of(p, i) ? "Yes" : "No");
            rows[i] = text[i];
        }
        n = plain_menu(p->name[0] ? p->name : "New protocol", rows, F_COUNT, n);
        if (n < 0)
            return;
        if ((at = text_of(p, n, &size)) == NULL) {
            *flag_of(p, n) = !*flag_of(p, n);
            continue;
        }
        strcpy(s, at);
        if (ask_text(n == F_UP || n == F_DOWN ? "!P port !B speed !H address !I irq !F files !@ list !0 dir"
                                              : labels[n], s, size))
            strcpy(at, s);
    }
}

void proto_menu(void)
{
    static char text[CONF_PROTOS][60];
    const char *rows[CONF_PROTOS];
    int n = 0, i;
    for (;;) {
        for (i = 0; i < CONF_PROTOS; i++) {
            sprintf(text[i], "%2d %-21s%-31s", i + 1, ep[i].name[0] ? ep[i].name : "-", ep[i].info);
            rows[i] = text[i];
        }
        n = plain_menu("External protocols", rows, CONF_PROTOS, n);
        if (n < 0)
            break;
        proto_edit(&ep[n]);
        proto_save();
    }
}

static int go_dir(const char *dir)
{
    char d[62];
    unsigned drive, n;
    copy_field(d, dir, sizeof d);
    n = (unsigned)strlen(d);
    if (n > 3 && d[n - 1] == '\\')
        d[n - 1] = 0;
    if (d[0] == 0)
        return 0;
    if (d[1] == ':') {
        _dos_setdrive(toupper(d[0]) - 'A' + 1, &drive);
        if (d[2] == 0)
            return 1;
    }
    return chdir(d) == 0;
}

/* The program drives the port itself, so ours is let go with the line up. */
static void proto_start(extproto *p, int up, const char *files)
{
    static char args[128], cmd[170];
    char extra[60], home[70];
    int flags = 0;
    unsigned drive, n;

    if (!expand_macros(up ? p->up : p->down, args, sizeof args, &flags, files))
        return;
    if (p->ask) {
        extra[0] = 0;
        if (!ask_text("More parameters", extra, sizeof extra))
            return;
        if (strlen(args) + strlen(extra) < sizeof args - 2)
            strcat(strcat(args, " "), extra);
    }
    if (strpbrk(p->file, "\\:") == NULL && cf.proto_dir[0]) {
        join_path(cmd, cf.proto_dir, p->file);
    } else {
        strcpy(cmd, p->file);
    }
    if (strlen(cmd) + strlen(args) > 124) {
        note("Too long for a DOS command: use !@ in place of !F");
        return;
    }
    strcat(strcat(cmd, " "), args);
    _dos_getdrive(&drive);
    getcwd(home, sizeof home);
    if (!up && p->to_down)
        go_dir(dl_path);
    else if (up && p->to_up)
        go_dir(cf.upload_dir);
    uart_detach();
    dos_run(cmd, flags);
    _dos_setdrive(drive, &n);
    chdir(home);
    open_port();
    usage_note("%s: %s", p->name, up ? "upload" : "download");
}

void proto_run(int slot, int up)
{
    static char picks[FM_MAX_PICKS][FM_PATH_LEN], files[200];
    extproto *p = &ep[slot];
    int n, i;
    FILE *f;

    if (!up) {
        proto_start(p, 0, "");
        return;
    }
    n = fm_pick(picks);
    if (n <= 0)
        return;
    getcwd(proto_list, 60);
    join_path(files, proto_list, "RETERM.LST");
    strcpy(proto_list, files);
    for (i = 0; i < n; i++) {
        int last = i == n - 1;
        if (i == 0 || !p->batch) {
            files[0] = 0;
            f = fopen(proto_list, "w");
        }
        if (f != NULL)
            fprintf(f, "%s\n", picks[i]);
        if (strlen(files) + strlen(picks[i]) < sizeof files - 2)
            strcat(strcat(files, files[0] ? " " : ""), picks[i]);
        if (p->batch && !last)
            continue;
        if (f != NULL)
            fclose(f);
        proto_start(p, 1, files);
    }
    remove(proto_list);
}
