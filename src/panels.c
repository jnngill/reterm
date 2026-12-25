/* The Communication panel and the Script Manager. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include "ticks.h"
#include "uart.h"
#include "ui.h"
#include "extra.h"
#include "config.h"
#include "app.h"
#include "more.h"

#define CP_X 44
#define CP_Y 1
#define CP_W 34
#define CP_BAUD 1           /* the row the cursor starts on */
#define CP_SAVE 5
#define CP_ROWS (6 + PORT_MENU) /* Port to Save, then COM1 to COM4 */

static const char cp_presets[12][10] = {
    "57600,8N1", "38400,8N1", "19200,8N1", " 9600,8N1", " 2400,8N1", " 1200,8N1",
    "57600,7E1", "38400,7E1", "19200,7E1", " 9600,7E1", " 2400,7E1", " 1200,7E1"
};

static int cp_row_y(int row)
{
    return row < 6 ? CP_Y + 5 + row : CP_Y + 6 + row;
}

/* Terminate's Communication panel. Keys take effect at once; Esc leaves
 * everything as it was. */
static void cp_draw(int port, long baud, const char *line, int cur)
{
    static const char *const left[6] = {
        " Port", " Baud", " Databit", " Parity", " Stopbit", " Sa~v~e"
    };
    char s[40];
    int i;
    unsigned char a;

    vframe(CP_X, CP_Y, CP_W, 21, NULL, "Communication");
    vshadow(CP_X, CP_Y, CP_W, 21);
    vput(CP_X + 10, CP_Y, 0xD1, A_FRAME);
    vput(CP_X + 10, CP_Y + 1, 0xB3, A_FRAME);
    vput(CP_X + 10, CP_Y + 2, 0xB3, A_FRAME);
    for (i = 1; i < CP_W - 1; i++)
        vput(CP_X + i, CP_Y + 3, 0xC4, A_FRAME);
    vput(CP_X, CP_Y + 3, 0xC3, A_FRAME);
    vput(CP_X + 10, CP_Y + 3, 0xC1, A_FRAME);
    vput(CP_X + 16, CP_Y + 3, 0xC2, A_FRAME);
    vput(CP_X + CP_W - 1, CP_Y + 3, 0xB4, A_FRAME);
    for (i = 4; i < 20; i++)
        vput(CP_X + 16, CP_Y + i, 0xB3, A_FRAME);
    vput(CP_X + 16, CP_Y + 20, 0xCF, A_FRAME);
    for (i = 1; i < 16; i++)
        vput(CP_X + i, CP_Y + 11, 0xC4, A_FRAME);
    vput(CP_X, CP_Y + 11, 0xC3, A_FRAME);
    vput(CP_X + 16, CP_Y + 11, 0xB4, A_FRAME);

    vstr(CP_X + 2, CP_Y + 1, "Current", A_BOX);
    vstr(CP_X + 2, CP_Y + 2, "Device", A_BOX);
    sprintf(s, "%s, %ld,%s", port_name(port), baud, line);
    vstr(CP_X + 12, CP_Y + 1, s, A_HOT);
    sprintf(s, "%s %s", port_device(port), line);
    vstr(CP_X + 12, CP_Y + 2, s, A_HOT);
    vstr(CP_X + 2, CP_Y + 4, "Device", A_SHADOW);

    for (i = 0; i < CP_ROWS; i++) {
        a = i == cur ? A_BAR : A_BOX;
        vfill(CP_X + 1, cp_row_y(i), 15, 1, ' ', a);
        if (i < 6) {
            vhot(CP_X + 1, cp_row_y(i), left[i], a, i == cur ? a : (unsigned char)A_HEAD);
        } else {
            if (i < 10)
                sprintf(s, " COM~%d~", COM_SLOT(i - 6));
            else
                strcpy(s, " ~T~elnet");
            vhot(CP_X + 1, cp_row_y(i), s, a, i == cur ? a : (unsigned char)A_HEAD);
        }
    }
    for (i = PORT_MENU; i < 8; i++) {
        sprintf(s, "COM%d", i + 1);
        vstr(CP_X + 2, CP_Y + 16 + i - 4 + 0, s, A_SHADOW);
    }
    for (i = 0; i < 12; i++) {
        int y = CP_Y + (i < 6 ? 5 : 6) + i;
        vput(CP_X + 19, y, (unsigned char)('A' + i), A_HEAD);
        vstr(CP_X + 22, y, cp_presets[i], A_BOX);
    }
}

void comm_params(void)
{
    static const long bauds[] = { 300, 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200L
#ifdef RETERM_WIN
        , 230400L, 460800L, 921600L
#endif
    };
    enum { NBAUDS = sizeof bauds / sizeof bauds[0] };
    static const char parities[] = "NEOMS";
    int port = cfg_port, cur = CP_BAUD, go = 0, i, c;
    long baud = cfg_baud;
    char line[4];
    const char *p;
    unsigned k;

    copy_field(line, cfg_line, sizeof line);
    open_modal();
    for (;;) {
        cp_draw(port, baud, line, cur);
        k = getkey();
        c = toupper(k & 0xFF);
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = (cur + CP_ROWS - 1) % CP_ROWS;
        else if (k == K_DOWN)
            cur = (cur + 1) % CP_ROWS;
        else if (c == 'V' || (k == K_ENTER && cur == CP_SAVE))
            go = 1;
        else if (c >= '1' && c <= '4') {
            port = COM_SLOT(c - '1');
            go = 1;
        } else if (c == 'T' && PORT_MENU > 4) {
            port = PORT_AT(4);
            go = 1;
        } else if (c >= 'A' && c <= 'L') {
            const char *q = cp_presets[c - 'A'];
            baud = atol(q);
            copy_field(line, strchr(q, ',') + 1, sizeof line);
            go = 1;
        } else if (k == K_ENTER) {
            switch (cur) {
            case 0:
                port = COM_NEXT(port);
                break;
            case 1:
                for (i = 0; i < NBAUDS - 1 && bauds[i] != baud; i++)
                    ;
                baud = bauds[i < NBAUDS - 1 ? i + 1 : 0];
                break;
            case 2:
                line[0] = line[0] == '8' ? '5' : (char)(line[0] + 1);
                break;
            case 3:
                p = strchr(parities, toupper((unsigned char)line[1]));
                line[1] = p != NULL && p[1] ? p[1] : parities[0];
                break;
            case 4:
                line[2] = line[2] == '1' ? '2' : '1';
                break;
            default:
                port = PORT_AT(cur - CP_SAVE - 1);
                go = 1;
            }
        }
        if (go)
            break;
    }
    close_modal();
    if (go) {
        cfg_port = port;
        cfg_baud = baud;
        copy_field(cfg_line, line, sizeof cfg_line);
        dirty = 1;
        i = open_port();
        if (i)
            note(cfg_port > COM_MAX ? "Telnet port open: type ATDT and an address" : "Port opened");
        conf_changed();
    }
}

/* ---- Script Manager ---- */

#define MAX_SCRIPTS 60
#define SM_ROWS 20

typedef struct {
    char name[9];
    char note[62];
    char hot;
} script_t;

static script_t scripts[MAX_SCRIPTS];
static int nscripts;

/* A script's first comment that says something is its description. */
static void script_note(script_t *t)
{
    char path[80], line[100], name[14], *p;
    FILE *f;
    int i;

    t->note[0] = 0;
    sprintf(name, "%s.TSL", t->name);
    join_path(path, cf.script_dir, name);
    f = fopen(path, "r");
    if (f == NULL)
        return;
    for (i = 0; i < 12 && fgets(line, sizeof line, f) != NULL; i++) {
        if (line[0] != '%')
            continue;
        line[strcspn(line, "\r\n")] = 0;
        for (p = line; *p == '%' || *p == '-' || *p == ' ' || *p == '='; p++)
            ;
        /* a banner line naming the file says nothing */
        if (*p == 0 || strnicmp(p, t->name, strlen(t->name)) == 0)
            continue;
        copy_field(t->note, p, sizeof t->note);
        p = strstr(t->note, "   ");     /* a tag may sit far off to the right */
        if (p != NULL)
            *p = 0;
        for (p = t->note + strlen(t->note); p > t->note && (p[-1] == ' ' || p[-1] == '-'
             || p[-1] == '%'); p--)
            p[-1] = 0;
        break;
    }
    fclose(f);
}

/* R and E belong to the commands below the list. */
static void scripts_load(void)
{
    struct find_t ff;
    int i, j, used[128];
    script_t t;
    char *p, path[80];

    nscripts = 0;
    join_path(path, cf.script_dir, "*.TSL");
    for (i = _dos_findfirst(path, _A_NORMAL, &ff); i == 0 && nscripts < MAX_SCRIPTS;
         i = _dos_findnext(&ff)) {
        copy_field(scripts[nscripts].name, ff.name, sizeof scripts[0].name);
        p = strchr(scripts[nscripts].name, '.');
        if (p != NULL)
            *p = 0;
        nscripts++;
    }
    for (i = 1; i < nscripts; i++) {
        t = scripts[i];
        for (j = i; j > 0 && strcmp(scripts[j - 1].name, t.name) > 0; j--)
            scripts[j] = scripts[j - 1];
        scripts[j] = t;
    }
    memset(used, 0, sizeof used);
    used['R'] = used['E'] = 1;
    for (i = 0; i < nscripts; i++) {
        script_note(&scripts[i]);
        scripts[i].hot = ' ';
        for (p = scripts[i].name; *p; p++) {
            int c = toupper((unsigned char)*p);
            if (c < 128 && !used[c]) {
                used[c] = 1;
                scripts[i].hot = (char)c;
                break;
            }
        }
    }
}

static void sm_draw(int cur, int top)
{
    int i;
    char s[20];

    vframe(0, 0, COLS, 25, NULL, "Script Manager");
    for (i = 1; i < 24; i++) {
        vput(4, i, 0xB3, A_FRAME);
        vput(15, i, 0xB3, A_FRAME);
    }
    vput(4, 0, 0xD1, A_FRAME);
    vput(15, 0, 0xD1, A_FRAME);
    vput(4, 24, 0xCF, A_FRAME);
    vput(15, 24, 0xCF, A_FRAME);
    for (i = 1; i < COLS - 1; i++)
        vput(i, 21, 0xC4, A_FRAME);
    vput(0, 21, 0xC3, A_FRAME);
    vput(4, 21, 0xC5, A_FRAME);
    vput(15, 21, 0xC5, A_FRAME);
    vput(COLS - 1, 21, 0xB4, A_FRAME);
    frame_title(17, 24, "Alt: E=Edit R=Run J=DOS F=Filemanager");
    for (i = 0; i < SM_ROWS && top + i < nscripts; i++) {
        script_t *t = &scripts[top + i];
        unsigned char a = top + i == cur ? A_BAR : A_BOX;
        vput(2, 1 + i, (unsigned char)t->hot, A_HEAD);
        sprintf(s, " %-8s ", t->name);
        vstr(5, 1 + i, s, a);
        vstr(17, 1 + i, t->note, A_BOX);
    }
    vput(2, 22, 'R', A_FRAME);
    vstr(6, 22, "Run", A_HOT);
    vstr(17, 22, "Type a script name and execute it", A_BOX);
    vput(2, 23, 'E', A_FRAME);
    vstr(6, 23, "Edit", A_HOT);
    vstr(17, 23, "Edit the chosen script", A_BOX);
}

static void script_edit(const char *name)
{
    char cmd[130], file[14], path[80];
    sprintf(file, "%.8s.TSL", name);
    join_path(path, cf.script_dir, file);
    sprintf(cmd, "%s %s", conf_editor(), path);
    dos_run(cmd, 0);
    dirty = 1;
}

void script_manager(void)
{
    int cur = 0, top = 0, i, c, run = -1, typed = 0;
    unsigned k;

    scripts_load();
    open_modal();
    for (;;) {
        if (cur >= top + SM_ROWS)
            top = cur - SM_ROWS + 1;
        if (cur < top)
            top = cur;
        sm_draw(cur, top);
        k = getkey();
        c = toupper(k & 0xFF);
        if (k == K_ESC || k == K_AUTO)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur < nscripts - 1)
            cur++;
        else if (k == K_PGUP)
            cur = cur > SM_ROWS ? cur - SM_ROWS : 0;
        else if (k == K_PGDN)
            cur = cur + SM_ROWS < nscripts ? cur + SM_ROWS : (nscripts > 0 ? nscripts - 1 : 0);
        else if (k == K_ENTER && nscripts > 0) {
            run = cur;
            break;
        } else if (c == 'R' || SC(k) == ALT_R && c == 0) {
            typed = 1;
            break;
        } else if ((c == 'E' || (SC(k) == ALT_E && c == 0)) && nscripts > 0) {
            script_edit(scripts[cur].name);
            scripts_load();
        } else if (SC(k) == ALT_J && c == 0) {
            close_modal();
            command_key(k);
            return;
        } else if (SC(k) == ALT_F && c == 0) {
            close_modal();
            command_key(k);
            return;
        } else if (c > ' ') {
            for (i = 0; i < nscripts; i++)
                if (scripts[i].hot == c)
                    run = i;
            if (run >= 0)
                break;
        }
    }
    close_modal();
    if (typed) {
        if (ask_text("Script to run", script_name, sizeof script_name) && script_name[0])
            run_script(script_name, "");
    } else if (run >= 0) {
        strcpy(script_name, scripts[run].name);
        run_script(script_name, "");
    }
}

/* ---- file transfer ---- */
