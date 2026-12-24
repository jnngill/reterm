/* The smaller Terminate screens: Alt-M, S-registers, the character table, the
 * keyboard lock and blanker, Shift-Esc, the IEMSI server and VISIBLE FAST. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include <direct.h>
#include <bios.h>
#include "ui.h"
#include "uart.h"
#include "extra.h"
#include "config.h"
#include "ticks.h"
#include "misc.h"
#include "more.h"


/* ---- Alt-M ---- */

#define MISC_ROWS 23

/* Rows with id 0 exist only in Terminate and are shown in grey. */
int misc_menu(void)
{
    static const struct { const char *text; int id; } rows[MISC_ROWS] = {
        { "Modem reset/Init device", MISC_RESET }, { "Answer call at once", MISC_ANSWER },
        { "Hostmode (Alt-F8)", MISC_HOST }, { "Fax Manager (Alt-F12)", MISC_FAX }, { "Run Download Manager...", MISC_DOWNLOADS },
        { "Keyboard lock", MISC_LOCK }, { "Blanker (screen)", MISC_BLANK }, { "Choose char to send", MISC_CHAR },
        { "S-registers (read/write)", MISC_SREG }, { "Terminal mode simulation", MISC_SIMULATE }, { "List of countries", MISC_COUNTRIES },
        { "GMT & time zones", MISC_ZONES }, { "Privacy Insurance", MISC_PRIVACY }, { "Date of birth", MISC_BIRTH }, { "ISDN Fossil Menu", MISC_FOSSIL },
        { "", 0 }, { "25 lines", MISC_25 }, { "30 lines", MISC_30 }, { "43/50 lines", MISC_43 }, { "V Tseng 4000    100x40", 0 },
        { "O XGA           132x25", 0 }, { "E Reset          80x25", MISC_25 }, { "X 132 columns   132x25", 0 }
    };
    int cur = 0, i, x, picked = 0;
    unsigned k;

    open_modal();
    for (;;) {
        vframe(1, 0, 29, 25, NULL, "Miscellaneous functions");
        for (i = 0; i < MISC_ROWS; i++) {
            unsigned char a = i == cur ? A_BAR : (unsigned char)(rows[i].id ? A_BOX : 0x08);
            vfill(2, 1 + i, 27, 1, ' ', a);
            vstr(3, 1 + i, rows[i].text, a);
            if (i != cur && rows[i].id)
                vput(3, 1 + i, (unsigned char)rows[i].text[0], A_HEAD);
        }
        for (x = 2; x < 29; x++)
            vput(x, 16, 0xC4, A_FRAME);
        vput(1, 16, 0xC3, A_FRAME);
        vput(29, 16, 0xB4, A_FRAME);
        k = getkey();
        if (k == K_ESC || k == K_AUTO)
            break;
        if (k == K_UP)
            cur = (cur + MISC_ROWS - 1) % MISC_ROWS;
        else if (k == K_DOWN)
            cur = (cur + 1) % MISC_ROWS;
        else if (k == K_ENTER)
            picked = rows[cur].id ? rows[cur].id : -1;
        else
            for (i = 0; i < MISC_ROWS; i++)
                if (rows[i].id && toupper(k & 0xFF) == rows[i].text[0]) {
                    picked = rows[i].id;
                    break;
                }
        if (rows[cur].text[0] == 0)
            cur += k == K_UP ? -1 : 1;
        if (picked)
            break;
    }
    close_modal();
    if (picked < 0) {
        note("RETERM does not have this function");
        picked = 0;
    }
    return picked;
}

/* ---- character table: returns the character, or -1 ---- */

int char_picker(void)
{
    int cur = 65, i;
    unsigned k;
    char s[40];

    open_modal();
    for (;;) {
        vframe(14, 2, 52, 20, NULL, "Choose char to send");
        vshadow(14, 2, 52, 20);
        for (i = 0; i < 256; i++)
            vput(17 + (i % 16) * 3, 4 + i / 16, (unsigned char)i, i == cur ? A_BAR : A_BOX);
        sprintf(s, "ASCII %3d  Hex %02X   Return sends it", cur, cur);
        vstr(17, 20, s, A_HOT);
        k = getkey();
        if (k == K_ESC || k == K_ENTER)
            break;
        if (k == K_LEFT)
            cur = (cur + 255) % 256;
        else if (k == K_RIGHT)
            cur = (cur + 1) % 256;
        else if (k == K_UP)
            cur = (cur + 240) % 256;
        else if (k == K_DOWN)
            cur = (cur + 16) % 256;
        else if ((k & 0xFF) >= 32)
            cur = k & 0xFF;
    }
    close_modal();
    return k == K_ENTER ? cur : -1;
}

/* ---- S-registers ---- */

#define SREGS 13

/* Asks the modem for one register; -1 when it does not answer with a number. */
static int sreg_read(int n)
{
    unsigned long t;
    int c, value = 0, digits = 0;
    char s[12];
    uart_flush();
    sprintf(s, "ATS%d?\r", n);
    uart_puts(s);
    /* skip the echo of the command, which ends with a carriage return */
    t = TICKS;
    while (SINCE(t) < 9) {
        c = uart_getc();
        if (c < 0)
            continue;
        if (c == '?') {
            value = digits = 0;
        } else if (isdigit(c)) {
            value = value * 10 + c - '0';
            digits++;
        } else if (digits == 3) {
            uart_flush();
            return value;
        } else {
            value = digits = 0;
        }
    }
    return -1;
}

void s_registers(void)
{
    static const char *const names[SREGS] = {
        "Rings before answer (0 is never)", "Rings counted", "Escape character", "Return character",
        "Line feed character", "Backspace character", "Wait for dial tone, seconds", "Wait for carrier, seconds",
        "Pause for a comma, seconds", "Carrier detect time, 1/10 s", "Carrier loss time, 1/10 s",
        "Tone length, 1/1000 s", "Escape guard time, 1/50 s"
    };
    int value[SREGS], cur = 0, i;
    unsigned k;
    char s[20];

    open_modal();
    vframe(14, 4, 52, SREGS + 4, NULL, "S-registers");
    vstr(17, 6, "Reading the modem...", A_BOX);
    for (i = 0; i < SREGS; i++)
        value[i] = sreg_read(i);
    for (;;) {
        vframe(14, 4, 52, SREGS + 4, NULL, "S-registers");
        vshadow(14, 4, 52, SREGS + 4);
        for (i = 0; i < SREGS; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            vfill(15, 5 + i, 42, 1, ' ', a);
            sprintf(s, "S%-3d", i);
            vstr(16, 5 + i, s, a);
            vstr(21, 5 + i, names[i], a);
            if (value[i] >= 0)
                sprintf(s, "%3d", value[i]);
            vstr(59, 5 + i, value[i] >= 0 ? s : " ? ", A_HOT);
        }
        vstr(16, 5 + SREGS + 1, "Return changes a register  Esc exit", A_DIM);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = (cur + SREGS - 1) % SREGS;
        else if (k == K_DOWN)
            cur = (cur + 1) % SREGS;
        else if (k == K_ENTER) {
            sprintf(s, "%d", value[cur] < 0 ? 0 : value[cur]);
            if (edit_field(59, 5 + cur, 5, s, 4) == K_ENTER && isdigit((unsigned char)s[0]) && atoi(s) < 256) {
                char cmd[16];
                sprintf(cmd, "ATS%d=%d\r", cur, atoi(s));
                uart_puts(cmd);
                delay(300);
                value[cur] = sreg_read(cur);
            }
        }
    }
    close_modal();
}

/* ---- keyboard lock and blanker ---- */

void keyboard_lock(void)
{
    char code[21], again[21];
    code[0] = 0;
    ui_hide = 1;
    if (ask_text("Code to unlock the keyboard", code, sizeof code) && code[0]) {
        do {
            again[0] = 0;
            open_modal();
            vfill(0, 0, COLS, 25, ' ', 7);
            ask_text("Keyboard locked. Enter the code", again, sizeof again);
            close_modal();
        } while (strcmp(code, again) != 0);
        note("Keyboard unlocked");
    }
    ui_hide = 0;
}

void blank_screen(void)
{
    void (*idle)(void) = ui_idle;
    /* may come up over a dialog, whose screen open_modal would not keep */
    cell_t far *under = (cell_t far *)_fmalloc(COLS * 25 * 2);
    if (under == NULL)
        return;
    _fmemcpy(under, vid, COLS * 25 * 2);
    open_modal();
    pal_fade(1);
    vfill(0, 0, COLS, scr_lines, ' ', 0);
    pal_fade(0);
    if (cf.snakes && !ui_scripted)
        ui_idle = snakes;
    getkey();
    ui_idle = idle;
    _fmemcpy(vid, under, COLS * 25 * 2);
    _ffree(under);
    close_modal();
}

/* ---- Shift-Esc ---- */

void runtime_info(const unsigned char *last, int n, const char *online)
{
    char s[90], dir[70];
    int i;
    unsigned paras = 0;
    cell_t far *under = (cell_t far *)_fmalloc(COLS * 25 * 2);

    if (under != NULL)
        _fmemcpy(under, vid, COLS * 25 * 2);
    vframe(4, 6, 72, 11, NULL, "Runtime information");
    vshadow(4, 6, 72, 11);
    if (getcwd(dir, 55) == NULL)
        strcpy(dir, "?");
    vstr(7, 8, "Current directory", A_BOX);
    vstr(27, 8, dir, A_HOT);
    _dos_allocmem(0xFFFF, &paras);      /* fails, leaving the largest block free */
    sprintf(s, "%lu bytes", (unsigned long)paras * 16);
    vstr(7, 9, "Free memory", A_BOX);
    vstr(27, 9, s, A_HOT);
    vstr(7, 10, "Online", A_BOX);
    vstr(27, 10, online, A_HOT);
    sprintf(s, "%s%ld.%02ld", cf.currency, cost_now() / 100, cost_now() % 100);
    vstr(7, 11, "Cost", A_BOX);
    vstr(27, 11, s, A_HOT);
    vstr(7, 12, "Last characters", A_BOX);
    for (i = 0; i < n; i++)
        vput(27 + i, 12, last[i] ? last[i] : ' ', A_HOT);
    for (i = 0; i < n && i < 15; i++) {
        sprintf(s, "%02X", last[n > 15 ? n - 15 + i : i]);
        vstr(27 + i * 3, 13, s, A_HOT);
    }
    vstr(7, 15, "Press any key", A_DIM);
    getkey();
    if (under != NULL) {
        _fmemcpy(vid, under, COLS * 25 * 2);
        _ffree(under);
    }
}

/* ---- Alt-F4: what an IEMSI host said about itself ---- */

#define ISI_MAX 640

static char far *isi;
int isi_shown;                  /* iemsi_window was opened by a login */
static int isi_at, isi_want;    /* characters stored, and expected in all */

void isi_begin(void)
{
    if (isi == NULL)
        isi = (char far *)_fmalloc(ISI_MAX + 1);
    isi_at = 0;
    isi_want = isi != NULL ? 4 : 0;
}

/* 1 when the packet is complete. The length comes first, as four hex digits. */
int isi_feed(int c)
{
    if (isi_want == 0)
        return 0;
    isi[isi_at++] = (char)c;
    isi[isi_at] = 0;
    if (isi_at == 4) {
        char s[5];
        unsigned n = 0;
        _fmemcpy(s, isi, 5);
        if (sscanf(s, "%4x", &n) != 1 || n == 0 || n > ISI_MAX - 12) {
            isi_want = isi_at = 0;
            return 0;
        }
        isi_want = 4 + n + 8;       /* the data and its check */
    }
    if (isi_at < isi_want || isi_want == 4)
        return 0;
    isi[isi_want - 8] = 0;
    isi_want = 0;
    return 1;
}

/* Field n of {id}{name}{location}{operator}{local time}{notice}... */
static void isi_field(int n, char *out, int size)
{
    int i = 4, o = 0;
    out[0] = 0;
    if (isi == NULL || isi_at < 12 || isi_want != 0)
        return;
    while (n > 0 && isi[i])
        if (isi[i++] == '}')
            n--;
    if (isi[i] == '{')
        i++;
    while (isi[i] && isi[i] != '}' && o < size - 1)
        out[o++] = isi[i++];
    out[o] = 0;
}

void iemsi_window(void)
{
    static const struct { const char *label; int field; } rows[7] = {
        { "Id", 0 }, { "Name", 1 }, { "Location", 2 }, { "Operator", 3 }, { "Notice", 5 },
        { "Local time", 4 }, { "Capabil.", 7 }
    };
    char s[61];
    int i;

    open_modal();
    vframe(1, 3, 77, 11, NULL, "IEMSI Server");
    vshadow(1, 3, 77, 11);
    for (i = 2; i < 77; i++)
        vput(i, 5, 0xC4, A_FRAME);
    vput(1, 5, 0xC3, A_FRAME);
    vput(14, 5, 0xC2, A_FRAME);
    vput(77, 5, 0xB4, A_FRAME);
    vput(14, 13, 0xCF, A_FRAME);
    isi_field(0, s, sizeof s);
    vstr(3, 4, s[0] ? "The IEMSI host described itself like this"
                    : "No IEMSI host has introduced itself yet", A_BOX);
    for (i = 0; i < 7; i++) {
        vstr(3, 6 + i, rows[i].label, A_BOX);
        vput(14, 6 + i, 0xB3, A_FRAME);
        isi_field(rows[i].field, s, sizeof s);
        if (rows[i].field == 4 && strlen(s) == 8) {     /* seconds since 1970 */
            unsigned long t = strtoul(s, NULL, 16) % 86400UL;
            sprintf(s, "%02lu:%02lu:%02lu", t / 3600, t / 60 % 60, t % 60);
        }
        vstr(16, 6 + i, s, A_HOT);
    }
    {
        unsigned long t = TICKS;        /* a window that came up by itself goes by itself */
        int got = 0;
        while (isi_shown && !got && SINCE(t) < cf.info_time * 182UL / 100) {
            pump();
            if (_bios_keybrd(_KEYBRD_READY))
                got = 1;
        }
        if (!isi_shown)
            getkey();
        isi_shown = 0;
    }
    close_modal();
}

/* ---- VISIBLE FAST: every command key on one page ---- */

void fast_menu(void)
{
    static const char *const left[25] = {
        "Alt-A SmartNt", "Alt-B ScrBack", "Alt-C ClrScr", "Alt-D PhoneBk", "Alt-E Echo", "Alt-F FileMan",
        "Alt-G Script", "Alt-H Hangup", "Alt-I Image", "Alt-J DOS", "Alt-K Grab", "Alt-L Capture", "Alt-M Misc",
        "Alt-N UseName", "Alt-O Config", "Alt-P Comm", "Alt-Q Quit", "Alt-R Downpth", "Alt-S Pssword",
        "Alt-T Emulate", "Alt-U SysInfo", "Alt-V VFAST", "Alt-W Xlate", "Alt-X Exit", "Alt-Y Chat"
    };
    static const char *const mid[20] = {
        "Alt-F1 Status<", "Alt-F2 Status>", "Alt-F3 Pause", "Alt-F4 IEMSI", "Alt-F5 Tagger", "Alt-F6 TagMenu",
        "Alt-F7 Point", "Alt-F8 Host", "Alt-F9 Strings", "AltF10 CDplay", "Alt-1  Sound", "Alt-2  ANSImus",
        "Alt-3  Statlin", "Alt-4  Logfile", "Alt-5  AddLF", "Alt-6  IEMSI", "Alt-7  Ctrl", "Alt-8  Alt",
        "Alt-9  Sh+Ctrl", "Alt-0  AutoCap"
    };
    char s[40];
    int i;
    unsigned k;

    open_modal();
    vfill(0, 0, COLS, 25, ' ', A_BOX);
    for (i = 0; i < 25; i++) {
        vstr(1, i, left[i], A_BOX);
        vput(5, i, (unsigned char)left[i][4], A_HEAD);
    }
    vput(15, 0, 0xB3, A_FRAME);
    vput(15, 1, 0xB3, A_FRAME);
    vput(15, 2, 0xC0, A_FRAME);
    for (i = 16; i < COLS; i++)
        vput(i, 2, 0xC4, A_FRAME);
    vstr(17, 0, "Command keys on one page. Press the one you want, or Esc", A_HEAD);
    for (i = 0; i < 20; i++)
        vstr(15, i < 10 ? 4 + i : 5 + i, mid[i], A_BOX);
    for (i = 0; i < 10; i++) {
        sprintf(s, "C-Sh-F%d %s", (i + 1) % 10, cf.ext_name[i]);
        vstr(30, 4 + i, s, A_BOX);
    }
    k = getkey();
    close_modal();
    if ((k & 0xFF) == 0)
        fast_menu_key = k;
}
