/* Alt-O pages that are more than a list of settings. An overlay. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include <conio.h>
#include <bios.h>
#include "ticks.h"
#include "uart.h"
#include "ui.h"
#include "extra.h"
#include "host.h"
#include "mail.h"
#include "config.h"
#include "more.h"


/* ---- lists of texts ---- */

/* Edits count texts of size bytes that lie step bytes apart. */
static void text_list(const char *title, const char *label, char *at, int step, int size, int count,
                      const char *help, const char *const *names)
{
    int cur = 0, i, x = names != NULL ? 34 : 24, wide = size + 1 < 70 - x + 8 ? size + 1 : 78 - x;
    int y = (23 - count) / 2, w = x + wide - 6;
    unsigned k;
    char s[80];
    cell_t far *under = push_screen();
    if (y < 0)
        y = 0;
    if (w < 44)
        w = 44;
    for (;;) {
        vframe(6, y, w, count + 2, NULL, title);
        vshadow(6, y, w, count + 2);
        for (i = 0; i < count; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            vfill(7, y + 1 + i, x - 8, 1, ' ', a);
            if (names != NULL)
                strcpy(s, names[i]);
            else
                sprintf(s, "%s %d", label, i + 1);
            vstr(8, y + 1 + i, s, a);
            copy_field(s, at + i * step, wide < (int)sizeof s ? wide : sizeof s);
            vstr(x, y + 1 + i, s, A_HOT);
        }
        help_line(help);
        ui_row(7, y + 1 + cur);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = (cur + count - 1) % count;
        else if (k == K_DOWN)
            cur = (cur + 1) % count;
        else if (k == K_ENTER) {
            copy_field(s, at + cur * step, sizeof s);
            if (edit_field(x, y + 1 + cur, wide - 1, s, size) == K_ENTER)
                strcpy(at + cur * step, s);
        } else if (k == K_DEL) {
            at[cur * step] = 0;
        }
    }
    pop_screen(under);
}

/* Returns the row chosen, or -1. */
static int choose(const char *title, const char *const *names, int n, int cur)
{
    int i, w = (int)strlen(title) + 8, x, y = (22 - n) / 2;
    unsigned k;
    cell_t far *under = push_screen();
    for (i = 0; i < n; i++)
        if ((int)strlen(names[i]) + 4 > w)
            w = (int)strlen(names[i]) + 4;
    x = (COLS - w) / 2;
    for (;;) {
        vframe(x, y, w, n + 2, NULL, title);
        vshadow(x, y, w, n + 2);
        for (i = 0; i < n; i++) {
            vfill(x + 1, y + 1 + i, w - 2, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(x + 2, y + 1 + i, names[i], i == cur ? A_BAR : A_BOX);
        }
        ui_row(x + 1, y + 1 + cur);
        k = getkey();
        if (k == K_UP)
            cur = (cur + n - 1) % n;
        else if (k == K_DOWN)
            cur = (cur + 1) % n;
        else if (k == K_ESC || k == K_ENTER)
            break;
    }
    pop_screen(under);
    return k == K_ENTER ? cur : -1;
}

/* ---- logins ---- */

void login_defaults(void)
{
    static const char *const names[CONF_NAMES] = {
        "YOUR FULL NAME", "YOUR NAME", "FIRST AND LAST NAME", "FIRST NAME", "ENTER NAME", "USERNAME",
        "USER NAME", "USER ID", "LOGIN:", "HANDLE"
    };
    static const char *const passes[3] = { "PASSWORD", "PASSPHRASE", "KODEORD" };
    static const char *const minis[8] = {
        "!E!W!N!P", "!E!W!NY!13!P", "!E!W!F!L!P", "!E", "!W!N!P", "!W!NY!13!P", "!W!F!L!P", "!I"
    };
    int i;
    for (i = 0; i < CONF_NAMES; i++)
        strcpy(cf.ask_name[i], names[i]);
    for (i = 0; i < 3; i++)
        strcpy(cf.ask_pass[i], passes[i]);
    for (i = 0; i < 8; i++)
        strcpy(cf.mini[i], minis[i]);
}

void ed_names(void)
{
    static const char *const which[2] = { "Questions for a name", "Questions for a password" };
    int n = choose("Strings", which, 2, 0);
    if (n == 0)
        text_list("Login strings", "Name", cf.ask_name[0], sizeof cf.ask_name[0], sizeof cf.ask_name[0], CONF_NAMES,
                  "Any of these in what the other system sends means: my name, please", NULL);
    else if (n == 1)
        text_list("Login strings", "Password", cf.ask_pass[0], sizeof cf.ask_pass[0], sizeof cf.ask_pass[0], CONF_NAMES,
                  "Any of these in what the other system sends means: my password, please", NULL);
}

void ed_minis(void)
{
    text_list("Mini Scripts", "Script", cf.mini[0], sizeof cf.mini[0], sizeof cf.mini[0], CONF_MINIS,
              "!E escapes !W wait for name !N !F !L name !P password !D2 wait !I no IEMSI !13 code", NULL);
}

void ed_locks(void)
{
    static const char *const names[CONF_LOCKS] = {
        "Configuration", "Phonebook", "Point system", "File manager", "Screen blanker", "Comm Parameters",
        "Security menu", "Fax manager", "Host mode"
    };
    text_list("Passwords", "", cf.lock[0], sizeof cf.lock[0], sizeof cf.lock[0], CONF_LOCKS,
              "Asked before the function runs; empty is no password. Forgetting one locks you out", names);
}

void ed_convert(void)
{
    text_list("Phone convert", "Rule", cf.convert[0], sizeof cf.convert[0], sizeof cf.convert[0], 8,
              "START=OTHER: numbers beginning with START get OTHER instead, such as 45-=0", NULL);
}

/* ---- modem ---- */

void ed_modem(void)
{
    static const char *const names[12] = {
        "Any Hayes compatible", "Network modem or emulator", "USRobotics Courier", "USRobotics Sportster",
        "Rockwell chip, 14400 and up", "Lucent chip", "Conexant or Diamond", "ZyXEL", "Supra",
        "Zoom", "Telebit", "2400 baud, no error correction"
    };
    static const char *const init[12] = {
        "ATZ^M", "ATZ^M", "AT&F1&C1&D2S0=0^M", "AT&F1&C1&D2S0=0^M", "AT&F&C1&D2&K3W2S0=0^M",
        "AT&F&C1&D2&K3S0=0^M", "AT&F&C1&D2&K3S0=0^M", "AT&F&C1&D2&H3S0=0^M", "AT&F2&C1&D2S0=0^M",
        "AT&F&C1&D2&K3S0=0^M", "AT&F&C1&D2S0=0^M", "AT&F&C1&D2S0=0^M"
    };
    int n = choose("Modem Quick install", names, 12, 0);
    if (n >= 0) {
        strcpy(cf.init, init[n]);
        help_line("The init string is set. Check it against the manual of your modem");
        getkey();
    }
}

/* ---- screen and general ---- */

void ed_palette(void)
{
    int n = choose("Auto palette", pal_names, 10, cf.palette);
    if (n >= 0) {
        cf.palette = n;
        pal_apply(n);
    }
}

void ed_separators(void)
{
    static const char *const names[4] = { "Thousands", "Decimals", "Dates", "Times" };
    char s[4][2];
    int i;
    memset(s, 0, sizeof s);
    for (i = 0; i < 4; i++)
        s[i][0] = cf.separators[i];
    text_list("Separators", "", s[0], 2, 2, 4, "The character between the parts", names);
    for (i = 0; i < 4; i++)
        cf.separators[i] = s[i][0] ? s[i][0] : ' ';
    cf.separators[4] = 0;
}

void ed_drives(void)
{
    char s[27];
    int i, o = 0;
    copy_field(s, cf.drives, sizeof s);
    if (!ask_text("Drives to leave alone, such as DEG", s, sizeof s))
        return;
    for (i = 0; s[i]; i++)
        if (isalpha((unsigned char)s[i]))
            cf.drives[o++] = (char)toupper(s[i]);
    cf.drives[o] = 0;
}

void ed_wilds(void)
{
    static const char *const menu[3] = { "Use wildcards: Yes or No", "Kinds of files", "Their directories" };
    int n = 0;
    while ((n = choose("Wildcards", menu, 3, n)) >= 0) {
        if (n == 0) {
            cf.use_wild = !cf.use_wild;
            help_line(cf.use_wild ? "Files are sorted into directories by kind"
                                  : "All files go to the download path");
            getkey();
        } else if (n == 1) {
            text_list("Kinds of files", "Kind", cf.wild[0], sizeof cf.wild[0], sizeof cf.wild[0], CONF_WILDS,
                      "*.ZIP *.ARJ, or *PICTURES *SOUND *MAIL *ARCHIVE", NULL);
        } else {
            text_list("Their directories", "Directory", cf.wild_dir[0], sizeof cf.wild_dir[0], sizeof cf.wild_dir[0],
                      CONF_WILDS, "Where files of the kind with the same number go", NULL);
        }
    }
}

void ed_protocols(void)
{
    static const char *const names[5] = { "Z Zmodem", "Y Ymodem Batch", "X Xmodem", "1 Xmodem 1k", "A Ascii" };
    static char text[5][32];
    const char *rows[5];
    int i, n = 0;
    for (;;) {
        for (i = 0; i < 5; i++) {
            sprintf(text[i], "%c %-18s", cf.proto_off[i] ? ' ' : 0xFE, names[i]);
            rows[i] = text[i];
        }
        n = choose("Enable/disable protocols", rows, 5, n);
        if (n < 0)
            break;
        cf.proto_off[n] = !cf.proto_off[n];
    }
    for (i = 0; i < 5 && cf.proto_off[i]; i++)
        ;
    if (i == 5)                 /* nothing left would be of no use */
        cf.proto_off[0] = 0;
}

/* ---- terminals ---- */

void color_pick(int *at)
{
    char s[24];
    int c = *at;
    unsigned k;
    cell_t far *under = push_screen();
    for (;;) {
        vbox(28, 10, 24, 4, "Color");
        sprintf(s, "  Sample text %02X  ", c);
        vstr(31, 11, s, (unsigned char)c);
        vstr(30, 12, "Arrows change it", A_DIM);
        k = getkey();
        if (k == K_ESC || k == K_ENTER)
            break;
        if (k == K_LEFT || k == K_RIGHT)
            c = (c & 0xF0) | ((c + (k == K_LEFT ? 15 : 1)) & 15);
        else if (k == K_UP || k == K_DOWN)
            c = (c & 15) | ((c + (k == K_UP ? 0x70 : 0x10)) & 0x70);
    }
    pop_screen(under);
    if (k == K_ENTER)
        *at = c;
}

void ed_terminal(void)
{
    static const char *const options[EO_COUNT] = {
        "Wrap line", "Scroll screen", "Statusline", "Local echo", "Add linefeed", "Strip high", "Erase backspace",
        "ANSI music"
    };
    static char text[EO_COUNT + 2][40];
    const char *rows[EO_COUNT + 2];
    int e = choose("Setup terminal", term_emu_names, EMU_COUNT, cf.terminal), n = 0, i;
    if (e < 0)
        return;
    for (;;) {
        for (i = 0; i < EO_COUNT; i++)
            sprintf(text[i], "%-18s%s", options[i], cf.emu_opt[e] >> i & 1 ? "Yes" : "No");
        sprintf(text[i], "%-18s%s", "Keyboard file", cf.emu_kbd[e]);
        sprintf(text[i + 1], "%-18s%02X", "Default color", cf.emu_color[e]);
        for (i = 0; i < EO_COUNT + 2; i++)
            rows[i] = text[i];
        n = choose(term_emu_names[e], rows, EO_COUNT + 2, n);
        if (n < 0)
            break;
        if (n < EO_COUNT)
            cf.emu_opt[e] ^= 1 << n;
        else if (n == EO_COUNT)
            ask_text("Keyboard file (.KBD) for this terminal", cf.emu_kbd[e], sizeof cf.emu_kbd[0]);
        else
            color_pick(&cf.emu_color[e]);
    }
    emu_setup();
}

/* ---- numbered lines in the host and mail files ---- */

/* Writes the file again without its KEY lines, then the new ones. */
static void replace_lines(const char *file, const char *key, void (*write)(FILE *))
{
    char line[160], word[16];
    FILE *in = fopen(file, "r"), *out = fopen("RETERM.$$$", "w");
    if (out == NULL) {
        if (in != NULL)
            fclose(in);
        note("Could not save the settings");
        return;
    }
    while (in != NULL && fgets(line, sizeof line, in) != NULL) {
        word[0] = 0;
        sscanf(line, "%15s", word);
        if (stricmp(word, key) != 0)
            fputs(line, out);
    }
    write(out);
    if (in != NULL)
        fclose(in);
    if (fclose(out) != 0) {
        remove("RETERM.$$$");
        note("Could not save the settings");
        return;
    }
    remove(file);
    rename("RETERM.$$$", file);
}

static void write_ext(FILE *f)
{
    int i;
    for (i = 0; i < HOST_EXTS; i++)
        if (hx[i].name[0] && hx[i].command[0])
            fprintf(f, "EXT %d %d %s %s\n", i, hx[i].level, hx[i].name, hx[i].command);
}

void ed_host_ext(void)
{
    static const char *const levels[4] = { "Everybody", "Privileged users", "Co-sysops", "Supervisors" };
    static char text[HOST_EXTS][70];
    const char *rows[HOST_EXTS];
    char path[60], s[60];
    int n = 0, i;
    for (;;) {
        for (i = 0; i < HOST_EXTS; i++) {
            sprintf(text[i], "%d %-10s %-17s %-34.34s", i, hx[i].name, hx[i].name[0] ? levels[hx[i].level & 3] : "", hx[i].command);
            rows[i] = text[i];
        }
        n = choose("User external", rows, HOST_EXTS, n);
        if (n < 0)
            break;
        copy_field(s, hx[n].name, sizeof hx[n].name);
        if (!ask_text("Name, one word; blank removes it", s, sizeof hx[n].name))
            continue;
        s[strcspn(s, " ")] = 0;
        strcpy(hx[n].name, s);
        if (s[0] == 0)
            continue;
        copy_field(s, hx[n].command, sizeof s);
        if (ask_text("Command", s, sizeof hx[n].command))
            strcpy(hx[n].command, s);
        i = choose("Who may run it", levels, 4, hx[n].level & 3);
        if (i >= 0)
            hx[n].level = i;
    }
    host_path(path, "RETERM.HST");
    replace_lines(path, "EXT", write_ext);
}

static void write_addresses(FILE *f)
{
    int i;
    char s[40];
    for (i = 0; i < mc.naddr; i++) {
        faddr_text(&mc.addr[i], s);
        fprintf(f, "ADDRESS %s\n", s);
    }
}

void ed_address(void)
{
    static char text[MAIL_ADDRS][30];
    int i, n = 0;
    faddr a;
    memset(text, 0, sizeof text);
    for (i = 0; i < mc.naddr; i++)
        faddr_text(&mc.addr[i], text[i]);
    text_list("Main address", "Address", text[0], sizeof text[0], 24, MAIL_ADDRS,
              "Zone:Net/Node.Point; the first one is your main address", NULL);
    for (i = 0; i < MAIL_ADDRS; i++)
        if (text[i][0] && faddr_parse(text[i], &a))
            mc.addr[n++] = a;
    mc.naddr = n;
    mc.configured = n > 0;
    replace_lines("RETERM.MLR", "ADDRESS", write_addresses);
}

static void write_bosses(FILE *f)
{
    int i;
    for (i = 0; i < MAIL_BOSSES; i++)
        if (mc.boss[i].phone[0])
            fprintf(f, "BOSS %s|%s|%s|%d\n", mc.boss[i].comment, mc.boss[i].phone, mc.boss[i].password,
                    mc.boss[i].autodial);
}

void ed_boss(void)
{
    static char text[MAIL_BOSSES][70];
    const char *rows[MAIL_BOSSES];
    int i, n = 0;
    for (;;) {
        mboss *b;
        for (i = 0; i < MAIL_BOSSES; i++) {
            sprintf(text[i], "Boss %d  %-24.24s %-22.22s %s", i + 1, mc.boss[i].comment, mc.boss[i].phone,
                    mc.boss[i].phone[0] ? mc.boss[i].autodial ? "auto" : "    " : "");
            rows[i] = text[i];
        }
        n = choose("Boss setup", rows, MAIL_BOSSES, n);
        if (n < 0)
            break;
        b = &mc.boss[n];
        if (!ask_text("Boss comment", b->comment, sizeof b->comment)
            || !ask_number("Boss phone, blank removes it", b->phone) || !b->phone[0])
            continue;
        ui_hide = cf.hide_pw;
        ask_text("Boss password", b->password, sizeof b->password);
        ui_hide = 0;
        b->autodial = ask_yes_no("Call it with all the others?");
    }
    replace_lines("RETERM.MLR", "BOSS", write_bosses);
    mail_load();
}

/* ---- costs ---- */

void ed_cost_keys(void)
{
    static const char *const names[9] = {
        "Start costs   @START", "Connect costs @CONNECT", "Minimum       @MINIMUM", "Maximum       @MAXIMUM",
        "Seconds     @CONNECTSEC", "Charge   @CHARGESECOND", "At once  @STARTATONCE", "Period   @PAYBYPERIOD",
        "Discount %   @DISCOUNT"
    };
    text_list("Default keywords", "", cf.cost_keys[0], sizeof cf.cost_keys[0], sizeof cf.cost_keys[0], 9,
              "Costs are in hundredths. A cost table that names a keyword overrules this", names);
}

void ed_calculator(void)
{
    char s[12];
    double v;
    s[0] = 0;
    if (!ask_text("What 1000 of the second currency costs you", s, sizeof s))
        return;
    v = atof(s);
    if (v > 0)
        cf.cost_rate2 = (long)(1000.0 * 1000.0 / v + 0.5);
}

#define COST_LINES 300
#define COST_WIDE  64

void ed_costs(void)
{
    static const char *const words[9] = {
        "@START 0", "@CONNECT 0", "@MINIMUM 0", "@MAXIMUM 0", "@CONNECTSEC 0", "@CHARGESECOND 60",
        "@STARTATONCE 0", "@PAYBYPERIOD 0", "@DISCOUNT 0"
    };
    char far *t;
    char line[COST_WIDE], key[32], days[16], span[16], units[16], cmd[70];
    const char *file = util_path(cf.cost_file);
    int n = 0, cur = 0, top = 0, i, changed = 0, c;
    unsigned k;
    FILE *f;
    cell_t far *under;

    if (cf.cost_editor[0]) {
        sprintf(cmd, "%s %s", cf.cost_editor, file);
        under = push_screen();
        dos_run(cmd, 0);
        pop_screen(under);
        return;
    }
    t = (char far *)_fmalloc(COST_LINES * COST_WIDE);
    if (t == NULL)
        return;
    under = push_screen();
reload:
    n = 0;
    if ((f = fopen(file, "r")) != NULL) {
        while (n < COST_LINES && fgets(line, sizeof line, f) != NULL) {
            line[strcspn(line, "\r\n")] = 0;
            _fmemcpy(t + n++ * COST_WIDE, line, COST_WIDE);
        }
        c = fgetc(f);
        fclose(f);
        if (c != EOF) {         /* saving would lose the rest of it */
            help_line("The table is too long for this editor: set an external editor");
            getkey();
            goto out;
        }
    }
    for (;;) {
        if (cur >= n)
            cur = n > 0 ? n - 1 : 0;
        if (cur < top)
            top = cur;
        if (cur > top + 17)
            top = cur - 17;
        vframe(5, 1, 70, 21, NULL, "Cost editor");
        vshadow(5, 1, 70, 21);
        vstr(7, 2, "Number or keyword   Days MTWTFSS  Start-Stop  Units a minute", A_HEAD);
        for (i = 0; i < 18 && top + i < n; i++) {
            _fmemcpy(line, t + (top + i) * COST_WIDE, COST_WIDE);
            vfill(6, 3 + i, 68, 1, ' ', top + i == cur ? A_BAR : A_BOX);
            if (line[0] != '%' && line[0] != '@' && sscanf(line, "%31s %15s %15s %15s", key, days, span, units) == 4)
                sprintf(cmd, "%-20.20s %-12s %-12s%7.7s", key, days, span, units);
            else
                strcpy(cmd, line);
            vstr(7, 3 + i, cmd, top + i == cur ? A_BAR : A_BOX);
        }
        help_line("Enter edit  1-7 days  D date  Ins/A add  K keyword  C comment  Del  L reload  S save");
        ui_row(6, 3 + cur - top);
        k = getkey();
        c = toupper(k & 0xFF);
        _fmemcpy(line, t + cur * COST_WIDE, COST_WIDE);
        if (n == 0)
            line[0] = 0;
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur + 1 < n)
            cur++;
        else if (k == K_PGUP)
            cur = cur > 18 ? cur - 18 : 0;
        else if (k == K_PGDN)
            cur = cur + 18 < n ? cur + 18 : n > 0 ? n - 1 : 0;
        else if (c == 'L') {
            changed = 0;
            goto reload;
        } else if (k == K_DEL && n > 0) {
            _fmemmove(t + cur * COST_WIDE, t + (cur + 1) * COST_WIDE, (n - cur - 1) * COST_WIDE);
            n--;
            changed = 1;
        } else if ((k == K_INS || c == 'A' || c == 'K' || c == 'C') && n < COST_LINES) {
            if (c == 'K') {
                i = choose("Keyword", words, 9, 0);
                if (i < 0)
                    continue;
                strcpy(line, words[i]);
            } else {
                strcpy(line, c == 'C' ? "% " : "ALL xxxxxxx 00:00-24:00 0");
            }
            if (!ask_text("New line", line, sizeof line - 1))
                continue;
            if (c == 'A')
                cur = n;
            _fmemmove(t + (cur + 1) * COST_WIDE, t + cur * COST_WIDE, (n - cur) * COST_WIDE);
            n++;
            _fmemcpy(t + cur * COST_WIDE, line, COST_WIDE);
            changed = 1;
        } else if (k == K_ENTER && n > 0) {
            if (ask_text("Number  days  start-stop  units", line, sizeof line - 1)) {
                _fmemcpy(t + cur * COST_WIDE, line, COST_WIDE);
                changed = 1;
            }
        } else if (((c >= '1' && c <= '7') || c == 'D') && line[0] != '@' && line[0] != '%'
                   && sscanf(line, "%31s %15s %15s %15s", key, days, span, units) == 4) {
            if (c == 'D') {
                strcpy(days, "3112");
                if (!ask_text("Day and month, DDMM", days, 5))
                    continue;
                sprintf(line, "%s DT:%.4s %s %s", key, days, span, units);
            } else {
                if (strlen(days) != 7 || strncmp(days, "DT:", 3) == 0)
                    strcpy(days, "-------");
                days[c - '1'] = toupper(days[c - '1']) == 'X' ? '-' : 'x';
                sprintf(line, "%s %s %s %s", key, days, span, units);
            }
            _fmemcpy(t + cur * COST_WIDE, line, COST_WIDE);
            changed = 1;
        } else if (c == 'S') {
            if ((f = fopen(file, "w")) == NULL) {
                help_line("Could not write the cost table");
                getkey();
                continue;
            }
            for (i = 0; i < n; i++) {
                _fmemcpy(line, t + i * COST_WIDE, COST_WIDE);
                fprintf(f, "%s\n", line);
            }
            fclose(f);
            changed = 0;
        }
    }
    if (changed && ask_yes_no("Save the cost table?") && (f = fopen(file, "w")) != NULL) {
        for (i = 0; i < n; i++) {
            _fmemcpy(line, t + i * COST_WIDE, COST_WIDE);
            fprintf(f, "%s\n", line);
        }
        fclose(f);
    }
out:
    pop_screen(under);
    _ffree(t);
}

/* ---- serial ports ---- */

void ed_comports(void)
{
    static const char *const names[8] = {
        "COM1 address", "COM2 address", "COM3 address", "COM4 address", "COM1 IRQ", "COM2 IRQ", "COM3 IRQ", "COM4 IRQ"
    };
    char s[8][5];
    int i, n;
    for (i = 0; i < 4; i++) {
        strcpy(s[i], cf.com_addr[i]);
        sprintf(s[4 + i], "%d", cf.com_irq[i]);
    }
    text_list("Configure comports", "", s[0], 5, 5, 8, "Address in hexadecimal, interrupt 2 to 7", names);
    uart_close();
    for (i = 0; i < 4; i++) {
        if (strtoul(s[i], NULL, 16) >= 0x100)
            strcpy(cf.com_addr[i], strupr(s[i]));
        n = atoi(s[4 + i]);
        if (n >= 2 && n <= 7)
            cf.com_irq[i] = n;
    }
}

void check_irq(void)
{
    char s[60];
    int n;
    uart_close();
    n = uart_find_irq(cfg_port);
    if (n == 0)
        sprintf(s, "COM%d does not answer with an interrupt", cfg_port);
    else if (n == cf.com_irq[cfg_port - 1])
        sprintf(s, "COM%d uses interrupt %d, as it is set up", cfg_port, n);
    else {
        sprintf(s, "COM%d uses interrupt %d: it is set to that now", cfg_port, n);
        cf.com_irq[cfg_port - 1] = n;
    }
    help_line(s);
    getkey();
}

/* The first port with something that answers OK to AT, else 0. */
static int tail_is(const char *s, const char *end)
{
    unsigned n = (unsigned)strlen(s), m = (unsigned)strlen(end);
    return m <= n && strcmp(s + n - m, end) == 0;
}

int find_modem(void)
{
    static const unsigned long rates[3] = { 19200UL, 57600UL, 2400UL };
    char s[60], last[20];
    int p, r, c, found = 0;
    unsigned long t;
    uart_close();
    uart_driver = DRV_UART;
    for (p = 1; p <= COM_MAX && !found; p++) {
        if (!uart_probe(p))
            continue;
        for (r = 0; r < 3 && !found; r++) {
            sprintf(s, "Trying COM%d at %lu...", p, rates[r]);
            help_line(s);
            ui_flush();
            if (uart_open(p, rates[r], 8, 'N', 1) != 0)
                break;
            delay(100);
            uart_flush();
            uart_puts("AT\r");
            memset(last, ' ', sizeof last - 1);
            last[sizeof last - 1] = 0;
            t = TICKS;
            while (SINCE(t) < 14 && !found)
                if ((c = uart_getc()) >= 0) {
                    memmove(last, last + 1, sizeof last - 2);
                    last[sizeof last - 2] = (char)c;
                    if (tail_is(last, cf.ok_str[0] ? cf.ok_str : "OK")) {
                        found = p;
                        cfg_baud = rates[r];
                    }
                }
            uart_close();
        }
    }
    if (found)
        sprintf(s, "A modem answers on COM%d at %ld", found, cfg_baud);
    else
        strcpy(s, "No modem answered");
    help_line(s);
    getkey();
    return found;
}
