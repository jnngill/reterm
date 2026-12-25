/* The dialing directory: its file, its form and its screen. */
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
#include "host.h"
#include "config.h"
#include "app.h"
#include "more.h"

#define FORM_FIELDS 17
#define BOOK_PARTS  18

#define BOOK_FILE (cf.book_file[0] ? cf.book_file : "RETERM.FON")

char book_comment[41] = "Private phonebook";
unsigned long book_lock;        /* check value of the phonebook's password */

void book_defaults(entry_t *e)
{
    memset(e, 0, sizeof *e);
    PORT_PUT(e->port, cfg_port);
    sprintf(e->baud, "%ld", cfg_baud);
    strcpy(e->line, cfg_line);
    strcpy(e->emu, "ANSI");
}

static int book_cut;             /* the file held more systems than fit */

void book_load(void)
{
    char line[500], *p[BOOK_PARTS];
    int i;
    FILE *f = sec_open(BOOK_FILE);
    book_n = book_cut = 0;
    book_lock = 0;
    strcpy(book_comment, "Private phonebook");
    if (f == NULL)
        return;
    while (book_n < MAX_ENTRIES && sec_gets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (strncmp(line, "%COMMENT ", 9) == 0)
            copy_field(book_comment, line + 9, sizeof book_comment);
        if (strncmp(line, "%PASSWORD ", 10) == 0)
            book_lock = strtoul(line + 10, NULL, 16);
        if (line[0] == '%')
            continue;
        p[0] = line;
        for (i = 1; i < BOOK_PARTS; i++) {
            p[i] = p[i - 1] != NULL ? strchr(p[i - 1], '|') : NULL;
            if (p[i] != NULL)
                *p[i]++ = 0;
        }
        if (p[5] == NULL)
            continue;
        memset(&book[book_n], 0, sizeof book[0]);
        copy_field(book[book_n].name, p[0], sizeof book[0].name);
        copy_field(book[book_n].number, p[1], sizeof book[0].number);
        copy_field(book[book_n].port, p[2], sizeof book[0].port);
        copy_field(book[book_n].baud, p[3], sizeof book[0].baud);
        copy_field(book[book_n].line, p[4], sizeof book[0].line);
        copy_field(book[book_n].emu, p[5], sizeof book[0].emu);
        /* files from before autologin have only six fields */
        copy_field(book[book_n].user, p[6] != NULL ? p[6] : "", sizeof book[0].user);
        copy_field(book[book_n].pass, p[7] != NULL ? p[7] : "", sizeof book[0].pass);
        copy_field(book[book_n].script, p[8] != NULL ? p[8] : "", sizeof book[0].script);
        copy_field(book[book_n].capture, p[9] != NULL ? p[9] : "", sizeof book[0].capture);
        if (p[10] != NULL)
            sscanf(p[10], "%u,%ld,%ld", &book[book_n].connects, &book[book_n].secs, &book[book_n].cost);
        if (p[11] != NULL) {
            int color = 0;
            sscanf(p[11], "%lu,%ld,%lu,%lu,%d", &book[book_n].last, &book[book_n].bps, &book[book_n].up,
                   &book[book_n].down, &color);
            book[book_n].color = (unsigned char)color;
        }
        if (p[12] != NULL) copy_field(book[book_n].comment[0], p[12], sizeof book[0].comment[0]);
        if (p[13] != NULL) copy_field(book[book_n].comment[1], p[13], sizeof book[0].comment[0]);
        if (p[14] != NULL) copy_field(book[book_n].dlpath, p[14], sizeof book[0].dlpath);
        if (p[15] != NULL) copy_field(book[book_n].hours, p[15], sizeof book[0].hours);
        if (p[16] != NULL) copy_field(book[book_n].kbd, p[16], sizeof book[0].kbd);
        if (p[17] != NULL) copy_field(book[book_n].xlt, p[17], sizeof book[0].xlt);
        book_n++;
    }
    while (book_n == MAX_ENTRIES && sec_gets(line, sizeof line, f) != NULL)
        if (strchr(line, '|') != NULL)
            book_cut = 1;
    fclose(f);
}

int book_save(void)
{
    int i;
    FILE *f;
    if (book_cut) {
        return -2;
    }
    conf_backup(BOOK_FILE, "PBK", "2BK");
    f = sec_create(BOOK_FILE);
    if (f == NULL)
        return -1;
    if (strcmp(book_comment, "Private phonebook") != 0)
        sec_printf(f, "%%COMMENT %s\n", book_comment);
    if (book_lock)
        sec_printf(f, "%%PASSWORD %08lX\n", book_lock);
    for (i = 0; i < book_n; i++) {
        sec_printf(f, "%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%u,%ld,%ld", book[i].name, book[i].number, book[i].port,
                book[i].baud, book[i].line, book[i].emu, book[i].user, book[i].pass,
                book[i].script, book[i].capture, book[i].connects, book[i].secs, book[i].cost);
        sec_printf(f, "|%lu,%ld,%lu,%lu,%d|%s|%s|%s|%s|%s|%s\n", book[i].last, book[i].bps, book[i].up, book[i].down,
                   book[i].color, book[i].comment[0], book[i].comment[1], book[i].dlpath, book[i].hours,
                   book[i].kbd, book[i].xlt);
    }
    i = ferror(f);
    i |= fclose(f);
    disk_flush();
    return i ? -1 : 0;
}

/* Saves and says so when that fails; 1 when it worked. */
int book_store(void)
{
    int rc = book_save();
    if (rc != 0)
        note(rc == -2 ? "Over 100 systems: the phonebook is not changed" : "Could not write the phonebook");
    return rc == 0;
}

/* ---- dialogs ---- */

#define FORM_X 4                 /* labels, and what they stand for */
#define FORM_AT 19

int entry_form(entry_t *e, const char *title)
{
    static const char *const labels[FORM_FIELDS] = {
        "System name", "Phone number", "COM port", "Baud", "Line (8N1)", "Emulation",
        "User name", "Password", "Login script", "Capture file", "Comment 1", "Comment 2",
        "Download path", "Opening hours", "Keyboard file", "Translation", "Color"
    };
    entry_t w = *e;
    char *fields[FORM_FIELDS];
    int sizes[FORM_FIELDS];
    int i, cur = 0;
    unsigned k;
    char color[4];

    sprintf(color, "%d", w.color);
    fields[0] = w.name;   sizes[0] = sizeof w.name;
    fields[1] = w.number; sizes[1] = sizeof w.number;
    fields[2] = w.port;   sizes[2] = sizeof w.port;
    fields[3] = w.baud;   sizes[3] = sizeof w.baud;
    fields[4] = w.line;   sizes[4] = sizeof w.line;
    fields[5] = w.emu;    sizes[5] = sizeof w.emu;
    fields[6] = w.user;   sizes[6] = sizeof w.user;
    fields[7] = w.pass;   sizes[7] = sizeof w.pass;
    fields[8] = w.script; sizes[8] = sizeof w.script;
    fields[9] = w.capture; sizes[9] = sizeof w.capture;
    fields[10] = w.comment[0]; sizes[10] = sizeof w.comment[0];
    fields[11] = w.comment[1]; sizes[11] = sizeof w.comment[1];
    fields[12] = w.dlpath; sizes[12] = sizeof w.dlpath;
    fields[13] = w.hours;  sizes[13] = sizeof w.hours;
    fields[14] = w.kbd;    sizes[14] = sizeof w.kbd;
    fields[15] = w.xlt;    sizes[15] = sizeof w.xlt;
    fields[16] = color;    sizes[16] = sizeof color;

    open_modal();
    vbox(2, 1, 76, 22, title);
    vstr(FORM_X, 21, "Enter/Up/Down move  F10 save  Esc cancel", A_DIM);
    for (;;) {
        /* what a field takes, for those that are not plain */
        static const char *const hints[FORM_FIELDS] = {
#ifdef RETERM_WIN
            "", "", "A number, or Telnet",
#else
            "", "", "",
#endif
            "", "", "", "", "", "File, or number of a mini script", "", "", "", "",
            "Such as 08:00-23:00, empty is always", "A .KBD file", "An .XLT file", "0 to 15, 0 is the usual one"
        };
        vfill(FORM_X, 20, 46, 1, ' ', A_BOX);
        vstr(FORM_X, 20, hints[cur], A_BOX);
        for (i = 0; i < FORM_FIELDS; i++) {
            vstr(FORM_X, 2 + i, labels[i], A_BOX);
            vfill(FORM_AT, 2 + i, i == 1 ? NUMBER_SIZE + 1 : 32, 1, (unsigned char)cf.edit_bg, A_BOX);
            if (i == 7 && cf.hide_pw)
                vfill(FORM_AT, 2 + i, (int)strlen(fields[i]), 1, '.', A_FIELD);
            else
                vstr(FORM_AT, 2 + i, fields[i], A_FIELD);
        }
        ui_hide = cur == 7 && cf.hide_pw;
        k = edit_field(FORM_AT, 2 + cur, cur == 1 ? NUMBER_SIZE + 1 : 32, fields[cur], sizes[cur]);
        ui_hide = 0;
        if (k == K_ESC) {
            close_modal();
            return 0;
        }
        if (k == K_F10)
            break;
        if (k == K_UP)
            cur = (cur + FORM_FIELDS - 1) % FORM_FIELDS;
        else
            cur = (cur + 1) % FORM_FIELDS;
    }
    w.color = (unsigned char)(atoi(color) & 15);
    if (!w.pass[0] && e->pass[0] == 0 && cf.auto_pw > 0 && w.name[0])
        pw_random(w.pass, cf.auto_pw);
    if (cf.pw_check && w.pass[0] && strcmp(w.pass, e->pass) != 0 && pw_easy(w.pass, w.user))
        note("That password is easy to guess");
    *e = w;
    close_modal();
    return 1;
}

#define BOOK_ROWS (big_up ? 19 + scr_lines - 25 : 19)
#define BOOK_BASE (BOOK_ROWS + 3)

#define NUM_X 37                 /* where numbers start in the directory */

static int big_up;              /* the phonebook uses all lines of a tall screen */
static int page, warn;          /* columns shown, and marking of systems not called lately */

/* A band of the phonebook's blue frame. */
static void book_edge(int y, int ch)
{
    int i;
    for (i = 1; i < COLS - 1; i++)
        vput(i, y, (unsigned char)ch, A_STATUS);
    vput(0, y, 0xDB, A_STATUS);
    vput(COLS - 1, y, 0xDB, A_STATUS);
}

static void book_side(int y)
{
    vfill(0, y, COLS, 1, ' ', A_STATUS);
    vput(0, y, 0xDD, A_STATUS);
    vput(COLS - 1, y, 0xDE, A_STATUS);
}

/* Terminate's dialing directory: the whole screen, a red bar on the choice. */
static void book_draw(int cur, int top)
{
    int i;
    char s[COLS + 40], comm[6], c[16];
    static const char *const heads[4] = {
        "#  Name                           Phone Number              Baud Comm.",
        "#  Name                           Comment 1",
        "#  Name                           Comment 2",
        "#  Name                           Last call   Calls     Time       Cost"
    };
    struct dosdate_t d;
    unsigned long today;
    _dos_getdate(&d);
    today = day_number(d.year, d.month, d.day);

    vfill(0, 3, COLS, BOOK_ROWS, ' ', A_BOX);
    book_side(0);
    book_side(1);
    sprintf(s, "RETERM ( %s )", book_comment);
    vstr((COLS - (int)strlen(s)) / 2, 0, s, A_STATUS);
    vstr(3, 1, heads[page], A_STATUS);
    book_edge(2, 0xDC);
    book_edge(BOOK_BASE, 0xDF);
    book_side(BOOK_BASE + 1);
    book_side(BOOK_BASE + 2);
    vhot(4, BOOK_BASE + 1, "~Ins~/~Del~  ~A~dd  ~E~dit/View  ~D~ial  ~M~anual  ~F~ind    Tagging: ~Space~, ~+-*~ All",
         A_STATUS, A_STAT_HI);
    vhot(2, BOOK_BASE + 2, "~S~ort ~I~mport ~P~honebook ~O~ther ~G~lobal Sa~v~e Voiceca~l~l ~C~opy Cap~t~ure ~N~ote ~W~arndays",
         A_STATUS, A_STAT_HI);
    for (i = 0; i < BOOK_ROWS; i++) {
        unsigned char a = top + i == cur ? 0x4F : A_BOX;
        if (top + i != cur && top + i < book_n) {
            entry_t *e = &book[top + i];
            if (e->color)
                a = (unsigned char)((a & 0xF0) | e->color);
            if (warn && e->number[0]
                && (!e->last || today - day_number((int)(e->last / 10000), (int)(e->last / 100 % 100), (int)(e->last % 100))
                                > (unsigned long)cf.warn_days))
                a |= 0x80;
        }
        vfill(0, 3 + i, COLS, 1, ' ', a);
        s[0] = 0;
        if (top + i < book_n) {
            entry_t *p = &book[top + i];
            if (strlen(p->line) == 3)
                sprintf(comm, "%c-%c-%c", p->line[0], p->line[1], p->line[2]);
            else
                strcpy(comm, p->line);
            sprintf(s, "%4d %c%-30.30s ", top + i + 1, p->tagged ? cf.tag_char : ' ', p->name);
            if (page == 0) {
                const char *num = cf.private_dial ? "(private)" : p->number;
                /* a long address takes the room of the speed as well */
                if (strlen(num) > COLS - NUM_X)
                    sprintf(s + strlen(s), "%.*s...", COLS - NUM_X - 3, num);
                else if (strlen(num) > 24)
                    strcat(s, num);
                else
                    sprintf(s + strlen(s), "%-24s %6.6s %s", num, p->baud, comm);
            } else if (page < 3) {
                strcat(s, p->comment[page - 1]);
            } else {
                c[0] = 0;
                if (p->last)
                    date_out(c, (int)(p->last % 100), (int)(p->last / 100 % 100), (int)(p->last / 10000));
                sprintf(s + strlen(s), "%-11s %5u %5ld:%02ld ", c, p->connects, p->secs / 3600, p->secs / 60 % 60);
                cost_text(c, p->cost);
                sprintf(s + strlen(s), "%10s", c);
            }
        } else if (top + i < MAX_ENTRIES) {
            sprintf(s, "%4d", top + i + 1);
        }
        vstr(0, 3 + i, s, a);
    }
}

/* A tall screen for the phonebook, and back. */
static void big_book(int on)
{
    static int before = 25;
    if (on && cf.big_book && !ui_scripted && scr_lines == 25) {
        before = 25;
        screen_lines(43);
        if (scr_lines == 25)
            return;
        big_up = 1;
    } else if (on) {
        before = scr_lines;
        big_up = scr_lines > 25;
    } else {
        if (big_up && scr_lines != before)
            screen_lines(before);
        big_up = 0;
    }
}

/* Asked once for each phonebook. */
static int book_open(void)
{
    static unsigned long given;
    char s[21];
    int ok;
    if (!book_lock || book_lock == given)
        return 1;
    s[0] = 0;
    ui_hide = 1;
    ok = ask_text("Password of this phonebook", s, sizeof s) && pw_hash_of(s, 0x5243) == book_lock;
    ui_hide = 0;
    if (!ok) {
        note("Wrong password");
        return 0;
    }
    given = book_lock;
    return 1;
}

static void dial_one(entry_t *e)
{
    big_book(0);
    close_modal();
    dial_list(e);
}

/* 12 15-20, or 0 and a word: tags those systems. 0 when there were none. */
static int quick_dial(int first)
{
    static char s[50];
    char have[31 + NUMBER_SIZE + 1], want[50], *p;
    int i, a, b, n = 0;
    s[0] = (char)first;
    s[1] = 0;
    if (!ask_text("Quickdial: 5 7 10-12, or 0 and a word", s, sizeof s))
        return 0;
    for (i = 0; i < book_n; i++)
        book[i].tagged = 0;
    if (s[0] == '0') {
        for (p = s + 1; *p == ' '; p++)
            ;
        strcpy(want, p);
        strupr(want);
        for (i = 0; want[0] && i < book_n; i++) {
            sprintf(have, "%s %s", book[i].name, book[i].number);
            if (strstr(strupr(have), want) != NULL) {
                book[i].tagged = 1;
                n++;
            }
        }
        return n;
    }
    for (p = strtok(s, " ,"); p != NULL; p = strtok(NULL, " ,")) {
        a = b = atoi(p);
        if (strchr(p, '-') != NULL)
            b = atoi(strchr(p, '-') + 1);
        for (i = a; i <= b && i <= book_n; i++)
            if (i > 0 && !book[i - 1].tagged) {
                book[i - 1].tagged = 1;
                n++;
            }
    }
    return n;
}

/* The place a new system goes to: the end, or in order of names. */
static int book_insert(const entry_t *e)
{
    int at = book_n;
    if (cf.sort_new)
        for (at = 0; at < book_n && stricmp(book[at].name, e->name) <= 0; at++)
            ;
    memmove(&book[at + 1], &book[at], (book_n - at) * sizeof(entry_t));
    book[at] = *e;
    book_n++;
    return at;
}

void phonebook(void)
{
    static int cur;
    int top = 0, i, j;
    unsigned k;
    char s[72];
    entry_t e;

    if (!lock_ok(LOCK_PHONE) || !book_open())
        return;
    if (cur >= book_n || cf.start_top)
        cur = 0;
    big_book(1);
    open_modal();
    for (;;) {
        if (cur >= top + BOOK_ROWS)
            top = cur - BOOK_ROWS + 1;
        if (cur < top)
            top = cur;
        book_draw(cur, top);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur < book_n - 1)
            cur++;
        else if ((k == K_INS || (k & 0xFF) == 'a' || (k & 0xFF) == 'A') && book_n < MAX_ENTRIES) {
            book_defaults(&e);
            if (entry_form(&e, "New system") && e.name[0]) {
                cur = book_insert(&e);
                book_store();
            }
        } else if (((k & 0xFF) == 'e' || (k & 0xFF) == 'E') && book_n > 0) {
            if (entry_form(&book[cur], "Edit system") && book_save() != 0)
                note("Could not write the phonebook");
        } else if (k == K_DEL && book_n > 0) {
            sprintf(s, "Delete %.30s?", book[cur].name);
            if (ask_yes_no(s)) {
                memmove(&book[cur], &book[cur + 1], (book_n - cur - 1) * sizeof(entry_t));
                book_n--;
                if (cur >= book_n && cur > 0)
                    cur--;
                book_store();
            }
        } else if ((k & 0xFF) == ' ' && book_n > 0) {
            book[cur].tagged = !book[cur].tagged;
            if (cur < book_n - 1 && cf.tag_adv)
                cur++;
        } else if ((k & 0xFF) == '+' || (k & 0xFF) == '-' || (k & 0xFF) == '*') {
            for (i = 0; i < book_n; i++)
                book[i].tagged = (k & 0xFF) == '*' ? !book[i].tagged : (k & 0xFF) == '+';
        } else if (k == K_LEFT || k == K_RIGHT) {
            page = (page + (k == K_RIGHT ? 1 : 3)) % 4;
        } else if ((k == K_PGUP || k == K_PGDN) && book_n > 0) {
            cur += k == K_PGDN ? BOOK_ROWS : -BOOK_ROWS;
            cur = cur < 0 ? 0 : cur >= book_n ? book_n - 1 : cur;
        } else if (k == K_HOME) {
            cur = 0;
        } else if (k == K_END && book_n > 0) {
            cur = book_n - 1;
        } else if (k == ALT_J << 8) {
            dos_shell();
        } else if (toupper(k & 0xFF) == 'S' && book_n > 1) {
            phone_sort();
        } else if (toupper(k & 0xFF) == 'I') {
            phone_import();
        } else if (toupper(k & 0xFF) == 'P') {
            phone_books();
            if (!book_open()) {
                strcpy(cf.book_file, "RETERM.FON");
                book_load();
                if (!book_open())
                    break;
            }
            cur = 0;
        } else if (toupper(k & 0xFF) == 'O') {
            phone_other();
        } else if (toupper(k & 0xFF) == 'G' && book_n > 0) {
            phone_global(cur);
        } else if (toupper(k & 0xFF) == 'L' && book_n > 0) {
            phone_voice(&book[cur]);
        } else if (toupper(k & 0xFF) == 'T' && book_n > 0) {
            phone_capture(&book[cur]);
        } else if (toupper(k & 0xFF) == 'N' && book_n > 0) {
            phone_note(&book[cur]);
        } else if (toupper(k & 0xFF) == 'W') {
            warn = !warn;
            note(warn ? "Systems not called lately flash" : "Warning days off");
        } else if ((k & 0xFF) >= '0' && (k & 0xFF) <= '9' && book_n > 0) {
            if (quick_dial(k & 0xFF) > 0) {
                dial_one(NULL);
                return;
            }
        } else if (toupper(k & 0xFF) == 'V') {
            if (book_store())
                note("Phonebook saved");
        } else if (toupper(k & 0xFF) == 'C' && book_n > 0 && book_n < MAX_ENTRIES) {
            memmove(&book[cur + 1], &book[cur], (book_n - cur) * sizeof(entry_t));
            book_n++;
            cur++;
            book_store();
        } else if (toupper(k & 0xFF) == 'F' && book_n > 0) {
            static char want[31];
            if (ask_text("Find", want, sizeof want) && want[0]) {
                for (i = 1; i <= book_n; i++) {
                    char have[31 + NUMBER_SIZE + 1], find[31];
                    j = (cur + i) % book_n;
                    sprintf(have, "%s %s", book[j].name, book[j].number);
                    strupr(have);
                    strupr(strcpy(find, want));
                    if (strstr(have, find) != NULL) {
                        cur = j;
                        break;
                    }
                }
            }
        } else if (toupper(k & 0xFF) == 'M') {
            entry_t *who = phone_manual();
            if (who != NULL) {
                dial_one(who);
                return;
            }
        } else if ((k == K_ENTER || (k & 0xFF) == 'd' || (k & 0xFF) == 'D') && book_n > 0) {
            for (i = 0; i < book_n && !book[i].tagged; i++)
                ;
            if (i == book_n)
                book[cur].tagged = 1;
            if (cf.save_before)
                book_save();
            dial_one(NULL);
            if (i == book_n && cur < book_n)
                book[cur].tagged = 0;
            return;
        }
    }
    big_book(0);
    close_modal();
}
