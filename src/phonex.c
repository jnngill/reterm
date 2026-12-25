/* The menus of the phonebook. An overlay. */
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


/* ---- small things ---- */

unsigned long day_number(int y, int m, int d)
{
    static const int before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    unsigned long n = (y - 1980) * 365UL + (y - 1977) / 4 + before[(m + 11) % 12] + d;
    return n + (m > 2 && y % 4 == 0);
}

int number_ask(const char *what, int *v, int lo, int hi)
{
    char s[8];
    int n;
    sprintf(s, "%d", *v);
    if (!ask_text(what, s, sizeof s))
        return 0;
    n = atoi(s);
    if (n < lo || n > hi)
        return 0;
    *v = n;
    return 1;
}

/* A plain menu. Rows that start with ! are grey and cannot be chosen. */
int plain_menu(const char *title, const char *const *rows, int n, int cur)
{
    int i, w = (int)strlen(title) + 8, x, y = (23 - n) / 2;
    unsigned k;
    for (i = 0; i < n; i++)
        if ((int)strlen(rows[i]) + 4 > w)
            w = (int)strlen(rows[i]) + 4;
    x = (COLS - w) / 2;
    open_modal();
    for (;;) {
        vframe(x, y, w, n + 2, NULL, title);
        vshadow(x, y, w, n + 2);
        for (i = 0; i < n; i++) {
            int off = rows[i][0] == '!';
            unsigned char a = i == cur ? A_BAR : off ? (unsigned char)((A_BOX & 0xF0) | 8) : A_BOX;
            vfill(x + 1, y + 1 + i, w - 2, 1, ' ', a);
            vstr(x + 2, y + 1 + i, rows[i] + off, a);
        }
        ui_row(x + 1, y + 1 + cur);
        k = getkey();
        if (k == K_UP)
            cur = (cur + n - 1) % n;
        else if (k == K_DOWN)
            cur = (cur + 1) % n;
        else if (k == K_ESC)
            break;
        else if (k == K_ENTER && rows[cur][0] != '!')
            break;
        else if (k == K_ENTER)
            note("RETERM cannot do that one");
    }
    close_modal();
    return k == K_ENTER ? cur : -1;
}

static int range_a = 1, range_b = MAX_ENTRIES, only_tagged;

static void range_text(char *s)
{
    if (range_a > book_n)
        range_a = 1;
    if (range_b > book_n)
        range_b = book_n;
    sprintf(s, "Set Range  ( %d-%d )", range_a, range_b);
}

static void range_ask(void)
{
    char s[12];
    int a, b;
    sprintf(s, "%d-%d", range_a, range_b);
    if (ask_text("From-to", s, sizeof s) && sscanf(s, "%d-%d", &a, &b) == 2 && a >= 1 && b >= a) {
        range_a = a;
        range_b = b > book_n ? book_n : b;
    }
}

static int chosen(int i)
{
    return i + 1 >= range_a && i + 1 <= range_b && (!only_tagged || book[i].tagged);
}

/* ---- S: sort ---- */

static int by;

static int compare(const entry_t *a, const entry_t *b)
{
    switch (by) {
    case 1: return stricmp(a->name, b->name);
    case 2: return stricmp(b->name, a->name);
    case 3: return strcmp(a->number, b->number);
    case 4: return strcmp(b->number, a->number);
    case 5: return b->connects > a->connects ? 1 : b->connects < a->connects ? -1 : 0;
    case 6: return b->last > a->last ? 1 : b->last < a->last ? -1 : 0;
    case 7: return stricmp(a->comment[0], b->comment[0]);
    case 8: return stricmp(a->comment[1], b->comment[1]);
    case 9: return strcmp(a->pass, b->pass);
    case 10: return a->color - b->color;
    case 11: return stricmp(a->user, b->user);
    }
    return atol(b->baud) > atol(a->baud) ? 1 : atol(b->baud) < atol(a->baud) ? -1 : 0;
}

void phone_sort(void)
{
    static char range[30];
    static entry_t e;
    const char *rows[13] = {
        range, "Names ascending", "Names descending", "Numbers ascending", "Numbers descending", "Most connects",
        "Last called", "Comment 1", "Comment 2", "Password", "Color", "Name to use", "Baudrate"
    };
    int n = 1, i, j;
    for (;;) {
        range_text(range);
        n = plain_menu("Sort menu", rows, 13, n);
        if (n < 0)
            return;
        if (n > 0)
            break;
        range_ask();
    }
    by = n;
    for (i = range_a; i < range_b; i++)
        for (j = i; j >= range_a && compare(&book[j - 1], &book[j]) > 0; j--) {
            e = book[j];
            book[j] = book[j - 1];
            book[j - 1] = e;
        }
}

/* ---- I: import and export ---- */

static int import_count;

static int import_add(const entry_t *e)
{
    if (book_n >= MAX_ENTRIES)
        return 0;
    if (e->name[0]) {
        book[book_n++] = *e;
        import_count++;
    }
    return 1;
}

/* A | would end a field in the phonebook file. */
static void clean(char *s)
{
    int n;
    for (n = 0; s[n]; n++)
        if (s[n] == '|' || (unsigned char)s[n] < 32)
            s[n] = ' ';
    while (n > 0 && s[n - 1] == ' ')
        s[--n] = 0;
}

static void import_baud(entry_t *e, const char *s)
{
    static const char *const known[6][2] = {
        { "12", "1200" }, { "24", "2400" }, { "48", "4800" }, { "96", "9600" }, { "14", "19200" }, { "16", "19200" }
    };
    int i;
    for (i = 0; i < 6; i++)
        if (strncmp(s, known[i][0], 2) == 0)
            strcpy(e->baud, known[i][1]);
}

static void column(char *out, unsigned size, const char *line, int a, int b)
{
    int n = (int)strlen(line), o = 0;
    out[0] = 0;
    if (a < 1 || b < a)
        return;
    for (; a <= b && a <= n && o < (int)size - 1; a++)
        out[o++] = line[a - 1];
    out[o] = 0;
    clean(out);
}

static void import_list(void)
{
    static const char *const names[6] = {
        "Name columns", "Number columns", "Baud columns", "Comment 1 columns", "Comment 2 columns", "Password columns"
    };
    static char file[60] = "BBSLIST.TXT", span[6][10] = { "1-24", "26-37", "39-44", "0-0", "0-0", "0-0" };
    static char text[8][60];
    static entry_t e;
    const char *rows[8];
    char line[260], s[12];
    int a[6], b[6], n = 0, i;
    FILE *f;
    for (;;) {
        strcpy(text[0], "Start converting");
        sprintf(text[1], "%-20s%.36s", "Filename", file);
        for (i = 0; i < 6; i++)
            sprintf(text[2 + i], "%-20s%s", names[i], span[i]);
        for (i = 0; i < 8; i++)
            rows[i] = text[i];
        n = plain_menu("Definable BBSlist", rows, 8, n);
        if (n < 0)
            return;
        if (n == 0)
            break;
        if (n == 1)
            ask_text("Text file", file, sizeof file);
        else
            ask_text("First-last column, 0-0 for none", span[n - 2], sizeof span[0]);
    }
    if ((f = fopen(file, "r")) == NULL) {
        note("Cannot open that file");
        return;
    }
    for (i = 0; i < 6; i++)
        if (sscanf(span[i], "%d-%d", &a[i], &b[i]) != 2)
            a[i] = b[i] = 0;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        book_defaults(&e);
        column(e.name, sizeof e.name, line, a[0], b[0]);
        column(e.number, sizeof e.number, line, a[1], b[1]);
        column(s, sizeof s, line, a[2], b[2]);
        import_baud(&e, s);
        column(e.comment[0], sizeof e.comment[0], line, a[3], b[3]);
        column(e.comment[1], sizeof e.comment[1], line, a[4], b[4]);
        column(e.pass, sizeof e.pass, line, a[5], b[5]);
        /* headings and rulers have no digits where the number is, nor the dot of an address */
        if (strpbrk(e.number, ".0123456789") != NULL && !import_add(&e))
            break;
    }
    fclose(f);
}

/* One field of a comma file, with or without quotes. */
static char *comma_field(char *p, char *out, unsigned size)
{
    unsigned o = 0;
    int quoted = *p == '"';
    if (quoted)
        p++;
    while (*p && (quoted ? *p != '"' || p[1] == '"' : *p != ',')) {
        if (quoted && *p == '"')
            p++;
        if (o < size - 1)
            out[o++] = *p;
        p++;
    }
    out[o] = 0;
    clean(out);
    if (quoted && *p == '"')
        p++;
    return *p == ',' ? p + 1 : p;
}

static void import_commas(const char *file)
{
    static entry_t e;
    char line[400], *p;
    FILE *f = fopen(file, "r");
    int first = 1;
    if (f == NULL) {
        note("Cannot open that file");
        return;
    }
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (first && strnicmp(line, "Name,", 5) == 0) {
            first = 0;
            continue;
        }
        first = 0;
        book_defaults(&e);
        p = comma_field(line, e.name, sizeof e.name);
        p = comma_field(p, e.number, sizeof e.number);
        p = comma_field(p, e.baud, sizeof e.baud);
        if (atol(e.baud) < 50)
            sprintf(e.baud, "%ld", cfg_baud);
        p = comma_field(p, e.user, sizeof e.user);
        p = comma_field(p, e.pass, sizeof e.pass);
        p = comma_field(p, e.comment[0], sizeof e.comment[0]);
        comma_field(p, e.comment[1], sizeof e.comment[1]);
        if (!import_add(&e))
            break;
    }
    fclose(f);
}

/* net 0 takes every node, want a word to look for */
static void import_nodes(const char *file, int zone, int net, const char *want)
{
    static entry_t e;
    char line[200], *p[7], *s, up[40], have[70];
    int z = zone, at = 0, i;
    FILE *f = fopen(file, "r");
    if (f == NULL) {
        note("Cannot open the nodelist");
        return;
    }
    copy_field(up, want, sizeof up);
    strupr(up);
    while (fgets(line, sizeof line, f) != NULL) {
        if (line[0] == ';')
            continue;
        line[strcspn(line, "\r\n")] = 0;
        for (i = 0, s = line; i < 7; i++) {
            p[i] = s;
            if (s != NULL && (s = strchr(s, ',')) != NULL)
                *s++ = 0;
        }
        if (p[6] == NULL)
            continue;
        if (stricmp(p[0], "Zone") == 0)
            z = at = atoi(p[1]);
        else if (stricmp(p[0], "Region") == 0 || stricmp(p[0], "Host") == 0)
            at = atoi(p[1]);
        if ((net && at != net) || stricmp(p[0], "Down") == 0 || !isdigit((unsigned char)p[5][0]))
            continue;
        for (i = 1; i < 6; i++)
            for (s = p[i]; *s; s++)
                if (*s == '_')
                    *s = ' ';
        sprintf(have, "%.30s %.30s", p[2], p[4]);
        if (up[0] && strstr(strupr(have), up) == NULL)
            continue;
        book_defaults(&e);
        copy_field(e.name, p[2], sizeof e.name);
        copy_field(e.number, p[5], sizeof e.number);
        copy_field(e.comment[0], p[4], sizeof e.comment[0]);
        sprintf(e.comment[1], "%d:%d/%s %.10s", z, at, p[0][0] && stricmp(p[0], "Hub") && stricmp(p[0], "Pvt") && stricmp(p[0], "Hold") ? "0" : p[1], p[3]);
        clean(e.name);
        clean(e.comment[0]);
        clean(e.comment[1]);
        if (atol(p[6]) >= 1200)
            sprintf(e.baud, "%ld", atol(p[6]) > 9600 ? 19200L : atol(p[6]));
        if (!import_add(&e))
            break;
    }
    fclose(f);
}

static void quoted(FILE *f, const char *s, int last)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"')
            fputc('"', f);
        fputc(*s, f);
    }
    fputs(last ? "\"\n" : "\",", f);
}

/* The longest number, for lists: at least min. */
static int number_width(int min)
{
    int i, n;
    for (i = 0; i < book_n; i++)
        if ((n = (int)strlen(book[i].number)) > min)
            min = n;
    return min;
}

/* what 0: comma file, 1: text, 2: the names of the users in Alt-O */
static void export_book(const char *file, int what)
{
    int i, n = 0, wide = number_width(24);
    FILE *f = fopen(file, "w");
    if (f == NULL) {
        note("Cannot write that file");
        return;
    }
    if (what == 0)
        fputs("Name,Number,Baud,User,Password,Comment1,Comment2\n", f);
    for (i = 0; what < 2 && i < book_n; i++) {
        entry_t *e = &book[i];
        if (only_tagged && !e->tagged)
            continue;
        n++;
        if (what == 0) {
            quoted(f, e->name, 0);
            quoted(f, e->number, 0);
            quoted(f, e->baud, 0);
            quoted(f, e->user, 0);
            quoted(f, e->pass, 0);
            quoted(f, e->comment[0], 0);
            quoted(f, e->comment[1], 1);
        } else {
            fprintf(f, "%3d %-30s %-*s %6s %s\n", i + 1, e->name, wide, e->number, e->baud, e->line);
        }
    }
    for (i = 0; what == 2 && i < CONF_USERS; i++)
        if (cf.user[i][0]) {
            fprintf(f, "%2d %s\n", i + 1, cf.user[i]);
            n++;
        }
    if (what == 1)
        fputc(12, f);
    fclose(f);
    {
        char s[50];
        sprintf(s, "%d written", n);
        note(s);
    }
}

void phone_import(void)
{
    static const char *const rows[14] = {
        "!Import: Telix, Qmodem and TeleMate phonebooks", "!Import: FrontDoor phonebook and user profiles",
        "!Import: Procomm and PCPLUS phonebooks", "!Import: Communique and RenCom Pro",
        "Import: Definable BBSlist", "Import: Nodelist segment", "Import: Find/import nodes from nodelist",
        "Import: Commafile", "Export: Commafile", "Export: Phonebook to printer/textfile",
        "Export: Userprofiles to textfile", "Export only tagged entries: No", "", ""
    };
    static char file[60], word[31];
    const char *r[12];
    char s[60];
    static int zone = 2, net;
    int n = 4, i;
    for (i = 0; i < 12; i++)
        r[i] = rows[i];
    for (;;) {
        r[11] = only_tagged ? "Export only tagged entries: Yes" : rows[11];
        n = plain_menu("Import/Export menu", r, 12, n);
        if (n < 0)
            return;
        if (n != 11)
            break;
        only_tagged = !only_tagged;
    }
    import_count = 0;
    switch (n) {
    case 4: import_list(); break;
    case 5:
    case 6:
        strcpy(file, mc.nodelist[0] ? mc.nodelist : "NODELIST.001");
        if (!ask_text("Nodelist file", file, sizeof file))
            return;
        if (n == 5) {
            if (!number_ask("Net number", &net, 1, 32000))
                return;
            import_nodes(file, zone, net, "");
        } else {
            if (!ask_text("Name of a system or sysop", word, sizeof word) || !word[0])
                return;
            import_nodes(file, zone, 0, word);
        }
        break;
    case 7:
    case 8:
    case 9:
    case 10:
        strcpy(file, n == 7 || n == 8 ? "PHONE.CSV" : n == 9 ? "PRN" : "USERS.TXT");
        if (!ask_text(n == 7 ? "Comma file to read" : "File or printer to write", file, sizeof file) || !file[0])
            return;
        if (n == 7)
            import_commas(file);
        else {
            export_book(file, n - 8);
            return;
        }
        break;
    }
    if (import_count) {
        sprintf(s, "%d systems added%s", import_count, book_n == MAX_ENTRIES ? ", the phonebook is full" : "");
        note(s);
        book_store();
    } else if (n != 8) {
        note("Nothing was added");
    }
}

/* ---- P: another phonebook ---- */

void phone_books(void)
{
    static char name[16][13];
    const char *rows[17];
    char pat[50], *slash;
    struct find_t ff;
    int n = 0, i;
    copy_field(pat, cf.book_file, sizeof pat - 6);
    slash = strrchr(pat, '\\');
    strcpy(slash != NULL ? slash + 1 : pat, "*.FON");
    if (_dos_findfirst(pat, _A_NORMAL | _A_ARCH, &ff) == 0)
        do {
            strcpy(name[n], ff.name);
            rows[n] = name[n];
        } while (++n < 16 && _dos_findnext(&ff) == 0);
    rows[n] = "New phonebook...";
    i = plain_menu("Phonebooks", rows, n + 1, 0);
    if (i < 0)
        return;
    book_save();
    *(slash != NULL ? slash + 1 : pat) = 0;
    if (i == n) {
        char s[13];
        s[0] = 0;
        if (!ask_text("Name of the new phonebook", s, 9) || !s[0])
            return;
        strcat(s, ".FON");
        strcat(pat, s);
    } else {
        strcat(pat, name[i]);
    }
    copy_field(cf.book_file, pat, sizeof cf.book_file);
    book_load();
    if (cf.ask_phone && !ui_scripted && ask_yes_no("Use this phonebook from now on?"))
        conf_changed();
}

/* ---- costs by month ---- */

#define MONTHS 13
static const char month_file[] = "RETERM.MON";

typedef struct {
    int ym;                     /* months since year 0 */
    long book, manual;
} month_t;

static month_t months[MONTHS];
static unsigned long day_was;
static long day_cost;

static void months_load(void)
{
    char line[60];
    struct dosdate_t d;
    int now, i, ym;
    long a, b;
    unsigned long day;
    FILE *f = fopen(month_file, "r");
    _dos_getdate(&d);
    now = d.year * 12 + d.month - 1;
    for (i = 0; i < MONTHS; i++) {
        months[i].ym = now - MONTHS + 1 + i;
        months[i].book = months[i].manual = 0;
    }
    day_cost = 0;
    day_was = d.year * 10000UL + d.month * 100 + d.day;
    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        if (sscanf(line, "DAY %lu %ld", &day, &a) == 2) {
            if (day == day_was)
                day_cost = a;
        } else if (sscanf(line, "%d %ld %ld", &ym, &a, &b) == 3 && ym > now - MONTHS && ym <= now) {
            months[ym - now + MONTHS - 1].book = a;
            months[ym - now + MONTHS - 1].manual = b;
        }
    }
    fclose(f);
}

void cost_book(long cost, int manual)
{
    FILE *f;
    int i;
    char s[60], c[20];
    if (cost <= 0)
        return;
    months_load();
    if (manual)
        months[MONTHS - 1].manual += cost;
    else
        months[MONTHS - 1].book += cost;
    day_cost += cost;
    if ((f = fopen(month_file, "w")) == NULL)
        return;
    fprintf(f, "DAY %lu %ld\n", day_was, day_cost);
    for (i = 0; i < MONTHS; i++)
        fprintf(f, "%d %ld %ld\n", months[i].ym, months[i].book, months[i].manual);
    fclose(f);
    if (cf.cost_max > 0 && day_cost > cf.cost_max && !ui_scripted) {
        cost_text(c, day_cost);
        sprintf(s, "Calls today have cost %s %s", cf.currency, c);
        open_modal();
        vbox(16, 10, 48, 4, "Limit reached");
        vstr(18, 11, s, A_BOX);
        vstr(18, 12, "Press a key", A_DIM);
        getkey();
        close_modal();
    }
}

/* ---- O: other functions ---- */

static const char *const month_names[12] = {
    "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November",
    "December"
};

static void report(void)
{
    static char file[60] = "REPORT.TXT";
    int i, wide = number_width(20);
    char c[20];
    FILE *f;
    if (!ask_text("File or printer to write", file, sizeof file) || (f = fopen(file, "w")) == NULL)
        return;
    fprintf(f, "%s\n\n%-30s %-*s %5s %9s %8s %8s %10s\n", book_comment, "Name", wide, "Number", "Calls", "Time", "Up kb",
            "Down kb", "Cost");
    for (i = 0; i < book_n; i++) {
        entry_t *e = &book[i];
        cost_text(c, e->cost);
        fprintf(f, "%-30s %-*s %5u %3ld:%02ld:%02ld %8lu %8lu %10s\n", e->name, wide, e->number, e->connects,
                e->secs / 3600, e->secs / 60 % 60, e->secs % 60, e->up, e->down, c);
    }
    fprintf(f, "\n%-20s %12s %12s\n", "Month", "Phonebook", "Other calls");
    for (i = 0; i < MONTHS; i++) {
        cost_text(c, months[i].book);
        fprintf(f, "%-10s %d %17s", month_names[months[i].ym % 12], months[i].ym / 12, c);
        cost_text(c, months[i].manual);
        fprintf(f, " %12s\n", c);
    }
    fclose(f);
    note("Report written");
}

void phone_other(void)
{
    static const int back[4] = { 2, 3, 6, 9 };
    int cur = 0, i, j;
    long total = 0, sum, manual = 0, secs = 0;
    unsigned long up = 0, down = 0, calls = 0;
    unsigned k;
    char s[80], c[20];

    months_load();
    for (i = 0; i < book_n; i++) {
        calls += book[i].connects;
        secs += book[i].secs;
        up += book[i].up;
        down += book[i].down;
        total += book[i].cost;
    }
    for (i = 0; i < MONTHS; i++)
        manual += months[i].manual;
    open_modal();
    for (;;) {
        vframe(5, 1, 70, 22, NULL, "Other functions");
        vshadow(5, 1, 70, 22);
        for (i = 0; i < 3; i++)
            vfill(6, 2 + (i == 2 ? 4 : i), 68, 1, ' ', i == cur ? A_BAR : A_BOX);
        vstr(7, 2, "Phonebook comment", cur == 0 ? A_BAR : A_BOX);
        vstr(27, 2, book_comment, A_HOT);
        vstr(7, 3, "Phonebook password", cur == 1 ? A_BAR : A_BOX);
        vstr(27, 3, book_lock ? "Set" : "Disabled", A_HOT);
        sprintf(s, "Total connect/time  Connects: %lu   Time used: %ld:%02ld:%02ld", calls, secs / 3600, secs / 60 % 60, secs % 60);
        vstr(7, 4, s, A_BOX);
        sprintf(s, "Total transferred   Upload kb: %lu   Download kb: %lu", up, down);
        vstr(7, 5, s, A_BOX);
        vstr(7, 6, "Generate report", cur == 2 ? A_BAR : A_BOX);
        for (i = 0; i < MONTHS; i++) {
            sprintf(s, "%s %d", month_names[months[i].ym % 12], months[i].ym / 12);
            vstr(7, 8 + i, s, A_BOX);
            cost_text(c, months[i].book + months[i].manual);
            sprintf(s, "%s%10s", cf.currency, c);
            vstr(27, 8 + i, s, A_HOT);
        }
        for (i = 0; i < 4; i++) {
            for (sum = 0, j = MONTHS - back[i]; j < MONTHS; j++)
                sum += months[j].book + months[j].manual;
            cost_text(c, sum);
            sprintf(s, "Last %d months   %s%10s", back[i], cf.currency, c);
            vstr(45, 9 + i, s, A_BOX);
        }
        cost_text(c, total);
        sprintf(s, "Phonebook       %s%10s", cf.currency, c);
        vstr(45, 15, s, A_BOX);
        cost_text(c, manual);
        sprintf(s, "Manual+Points   %s%10s", cf.currency, c);
        vstr(45, 16, s, A_BOX);
        cost_text(c, total + manual);
        sprintf(s, "Total           %s%10s", cf.currency, c);
        vstr(45, 18, s, A_HEAD);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = (cur + 2) % 3;
        else if (k == K_DOWN)
            cur = (cur + 1) % 3;
        else if (k == K_ENTER && cur == 0) {
            if (ask_text("Comment", book_comment, sizeof book_comment)) {
                clean(book_comment);
                book_store();
            }
        } else if (k == K_ENTER && cur == 1) {
            char pw[21], again[21];
            pw[0] = again[0] = 0;
            ui_hide = 1;
            if (ask_text("New password, empty for none", pw, sizeof pw)
                && (!pw[0] || ask_text("Once more", again, sizeof again))) {
                ui_hide = 0;
                if (strcmp(pw, again) != 0) {
                    note("The two were not the same: nothing changed");
                } else {
                    book_lock = pw[0] ? pw_hash_of(pw, 0x5243) : 0;
                    book_store();
                }
            }
            ui_hide = 0;
        } else if (k == K_ENTER) {
            report();
        }
    }
    close_modal();
}

/* ---- G: global changes ---- */

/* An address on the Internet, as modems that dial over it take. */
static int is_address(const char *n)
{
    return strchr(n, '.') != NULL && strchr(n, ' ') == NULL;
}

static void put_dashes(char *n, int insert)
{
    char d[NUMBER_SIZE];
    int i, o = 0, len;
    if (is_address(n))          /* there a dash belongs to the name */
        return;
    for (i = 0; n[i]; i++)
        if (n[i] != '-')
            d[o++] = n[i];
    d[o] = 0;
    len = o;
    o = 0;
    for (i = 0; i < len && o < NUMBER_SIZE - 2; i++) {
        if (insert && i > 0 && (len - i) % 4 == 0 && len - i <= 8)
            n[o++] = '-';
        n[o++] = d[i];
    }
    n[o] = 0;
}

void phone_global(int cur)
{
    static char range[30], tagged[30], find[31], with[31];
    static const char *const names[21] = {
        range, tagged, "Find/Replace baud", "Change baud rates", "Change device", "Auto login", "Download path",
        "Username", "Colors", "Terminal", "Tag entries in range", "Strip '-' in numbers", "Insert '-' in numbers",
        "Find/Tag", "Tag bad phonenumbers", "Tag all with password", "Copy password to range", "Clear last call",
        "Clear costs and transfers", "Clear time used", "Clear connects"
    };
    int n = 0, i, v = 0, count, slot = 0;
    char s[60], have[31 * 3 + NUMBER_SIZE], up[31];

    for (;;) {
        range_text(range);
        sprintf(tagged, "Only tagged  %s", only_tagged ? "Yes" : "No");
        n = plain_menu("Global edit", names, 21, n);
        if (n < 0)
            return;
        find[0] = with[0] = 0;
        switch (n) {
        case 0: range_ask(); continue;
        case 1: only_tagged = !only_tagged; continue;
        case 2:
            if (!ask_text("Speed to look for", find, 7))
                continue;
        case 3:
            if (!ask_text("New speed", with, 7) || atol(with) < 50 || atol(with) > 115200L)
                continue;
            break;
        case 4:
#ifdef RETERM_WIN
            if (!ask_text("COM port, a number or Telnet", with, PORT_SIZE))
                continue;
            v = port_number(with);
            if (v < 1 || v > PORT_MAX)
                continue;
#else
            v = 1;
            if (!number_ask("COM port, 1 to 4", &v, 1, 4))
                continue;
#endif
            break;
        case 5:
            if (!ask_text("Script file or mini script number", with, 13))
                continue;
            break;
        case 6:
            if (!ask_text("Download path", with, sizeof book[0].dlpath))
                continue;
            break;
        case 7:
            if (!ask_text("User name", with, sizeof with))
                continue;
            break;
        case 8:
            v = 0;
            if (!number_ask("Color, 0 to 15", &v, 0, 15))
                continue;
            break;
        case 9: emulation_menu(&slot); break;
        case 13:
            if (!ask_text("Word to look for", find, sizeof find) || !find[0])
                continue;
            break;
        case 16: case 17: case 18: case 19: case 20:
            sprintf(s, "%s: are you sure?", names[n]);
            if (!ask_yes_no(s))
                continue;
            break;
        }
        strcpy(up, find);
        strupr(up);
        clean(with);
        for (count = i = 0; i < book_n; i++) {
            entry_t *e = &book[i];
            if (!chosen(i))
                continue;
            switch (n) {
            case 2:
                if (strcmp(e->baud, find) != 0)
                    continue;
            case 3: strcpy(e->baud, with); break;
            case 4: PORT_PUT(e->port, v); break;
            case 5: copy_field(e->script, with, sizeof e->script); break;
            case 6: copy_field(e->dlpath, with, sizeof e->dlpath); break;
            case 7: strcpy(e->user, with); break;
            case 8: e->color = (unsigned char)v; break;
            case 9: strcpy(e->emu, term_emu_names[slot]); break;
            case 10: e->tagged = 1; break;
            case 11: put_dashes(e->number, 0); break;
            case 12: put_dashes(e->number, 1); break;
            case 13:
                sprintf(have, "%s %s %s %s", e->name, e->number, e->comment[0], e->comment[1]);
                if (strstr(strupr(have), up) == NULL)
                    continue;
                e->tagged = 1;
                break;
            case 14:
                if (is_address(e->number) || strlen(e->number) >= 3 && strspn(e->number, "0123456789-+ ,*#()WwTtPp/") == strlen(e->number))
                    continue;
                e->tagged = 1;
                break;
            case 15:
                if (!e->pass[0])
                    continue;
                e->tagged = 1;
                break;
            case 16: strcpy(e->pass, book[cur].pass); break;
            case 17: e->last = 0; break;
            case 18: e->cost = 0; e->up = e->down = 0; break;
            case 19: e->secs = 0; break;
            case 20: e->connects = 0; break;
            }
            count++;
        }
        sprintf(s, "%d entries", count);
        note(s);
        if (count)
            book_store();
    }
}

/* ---- L: voice calls ---- */

void phone_voice(entry_t *e)
{
    char s[40], c[20], number[NUMBER_SIZE + 8];
    unsigned long began, talking = 0, asked;
    unsigned k;
    int got, wait = cf.dial_time;
    struct dostime_t t;
    long secs;

    if (!uart_is_open() && !open_port())
        return;
    if (connected_to[0]) {
        note("The line is in use");
        return;
    }
    phone_number(number, e->number);
    cost_rate(e->number, NULL);
    send_modem(cf.prefix);
    uart_puts(number);
    send_modem(";");            /* stay in command mode: a person will talk */
    send_modem(cf.suffix);
    began = asked = TICKS;
    open_modal();
    for (;;) {
        vframe(2, 5, 76, 13, NULL, "Voice call");
        vshadow(2, 5, 76, 13);
        vstr(4, 6, "Human", A_BOX);
        vstr(18, 6, e->name, A_HOT);
        vstr(4, 7, "Number", A_BOX);
        vstr(18, 7, cf.private_dial ? "(private)" : e->number, A_HOT);
        _dos_gettime(&t);
        time_text(s, t.hour, t.minute, t.second);
        vstr(4, 8, "Time", A_BOX);
        vstr(18, 8, s, A_HOT);
        secs = talking ? (long)(SINCE(talking) * 10 / 182) : 0;
        sprintf(s, "%02ld:%02ld:%02ld", secs / 3600, secs / 60 % 60, secs % 60);
        vstr(4, 9, "Time used", A_BOX);
        vstr(18, 9, s, A_HOT);
        cost_text(c, talking ? cost_now() : 0);
        vstr(4, 10, cf.currency, A_BOX);
        vstr(18, 10, c, A_HOT);
        if (talking) {
            vstr(4, 13, "Esc when the call is over", A_BOX);
        } else {
            vstr(4, 13, "Pick up the phone, then press Space.  Esc aborts", A_BOX);
            sprintf(s, "Waiting %3ld seconds", wait - (long)(SINCE(began) * 10 / 182));
            vstr(4, 14, s, A_BOX);
        }
        ui_flush();
        while (uart_getc() >= 0)
            ;
        k = read_key_bios(&got);
        if (got && k == K_ESC)
            break;
        if (got && !talking && (k & 0xFF) == ' ') {
            uart_puts("ATH\r");         /* the modem lets go, the phone keeps the line */
            talking = TICKS;
            cost_begin(began);
            usage_note("Voice call to %s (%s)", e->name, e->number);
        }
        if (!talking && SINCE(began) > wait * 182UL / 10)
            break;
        asked = TICKS;
        while (TICKS == asked)
            ;
    }
    close_modal();
    if (!talking) {
        uart_puts("\rATH\r");
        note("Voice call stopped");
        return;
    }
    {
        int i;
        long cost = cost_now();
        for (i = 0; i < book_n && &book[i] != e; i++)
            ;
        cost_book(cost, i == book_n);
        if (i < book_n) {
            struct dosdate_t d;
            _dos_getdate(&d);
            e->last = d.year * 10000UL + d.month * 100 + d.day;
            e->connects++;
            e->secs += (long)(SINCE(talking) * 10 / 182);
            e->cost += cost;
            book_save();
        }
        cost_end(e->name);
    }
}

/* ---- T and N: capture and note files ---- */

void phone_capture(entry_t *e)
{
    char path[80];
    if (!e->capture[0]) {
        note("This system has no capture file");
        return;
    }
    join_path(path, cf.capture_dir, e->capture);
    conf_edit_file(path, 0);
}

void phone_note(entry_t *e)
{
    char name[13];
    int i, o = 0;
    for (i = 0; e->name[i] && o < 8; i++)
        if (isalnum((unsigned char)e->name[i]))
            name[o++] = (char)toupper(e->name[i]);
    strcpy(name + o, ".NOT");
    if (o == 0) {
        note("The name has no letters to name a file after");
        return;
    }
    conf_edit_file(name, 0);
}

/* ---- M: manual dial ---- */

entry_t *phone_manual(void)
{
    static entry_t manual;
    static char number[NUMBER_SIZE], voice[NUMBER_SIZE], word[31], text[5][80];
    const char *rows[5];
    int n = 0, i;

    if (!manual.name[0]) {
        book_defaults(&manual);
        strcpy(manual.name, "Manual");
        PORT_PUT(manual.port, cfg_port);
        sprintf(manual.baud, "%ld", cfg_baud);
        copy_field(manual.line, cfg_line, sizeof manual.line);
        strcpy(manual.emu, term_emu_names[tt.emu]);
    }
    for (;;) {
        sprintf(text[0], "%-20s%s", "Dial modem number", number);
        sprintf(text[1], "%-20s%s", "Dial voice number", voice);
        sprintf(text[2], "%-20s%s", "Search nodelist", word);
        strcpy(text[3], "Edit manual record");
        for (i = 0; i < 4; i++)
            rows[i] = text[i];
        n = plain_menu("Manual dial", rows, 4, n);
        if (n < 0)
            return NULL;
        if (n == 3) {
            entry_form(&manual, "Manual record");
        } else if (n == 2) {
            char file[60];
            int before = book_n;
            strcpy(file, mc.nodelist[0] ? mc.nodelist : "NODELIST.001");
            if (!ask_text("Name of a system or sysop", word, sizeof word) || !word[0]
                || !ask_text("Nodelist file", file, sizeof file))
                continue;
            import_nodes(file, 2, 0, word);     /* found systems are only borrowed from the book */
            if (book_n > before) {
                const char *found[15];
                int count = book_n - before > 15 ? 15 : book_n - before;
                for (i = 0; i < count; i++)
                    found[i] = book[before + i].name;
                i = plain_menu("Found", found, count, 0);
                if (i >= 0) {
                    strcpy(number, book[before + i].number);
                    strcpy(voice, number);
                    n = 0;
                }
            } else {
                note("Nobody by that name");
            }
            book_n = before;
        } else if (ask_number("Number to dial", n ? voice : number) && (n ? voice : number)[0]) {
            strcpy(manual.number, n ? voice : number);
            if (n == 0)
                return &manual;
            phone_voice(&manual);
        }
    }
}
