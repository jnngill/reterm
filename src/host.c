/* Host mode. Everything a caller types is hostile until proven otherwise:
 * input is length-limited and filtered, file names are confined to areas the
 * caller may use, and every wait ends on carrier loss, idleness or time. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <direct.h>
#include <malloc.h>
#include <setjmp.h>
#include "ui.h"
#include "config.h"
#include "uart.h"
#include "xfer.h"
#include "script.h"
#include "host.h"
#include "more.h"
#include "mail.h"

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define TICKS_PER_DAY 1573040UL
#define TICK_RATE 18

#define PAGE_LINES 23
#define MAX_LIST   32
#define MSG_MAX    8000U
#define TEXT_IDS   100
#define HOT_IDS    70

enum { END_CARRIER = 1, END_IDLE, END_TIME, END_SYSOP, END_LOGOFF, END_REFUSED, END_SHUTDOWN };

extern term_t tt;

static int remote, in_session, ansi, shutdown_asked, goodbye_after, ici_login;
static huser me;
static long me_rec;
static jmp_buf session_end;
static int event_level;
static unsigned long start_ticks, limit_ticks, last_input;
static long cur_area;
static char cur_path[80];
static FILE *sess_file;
static int lines_shown, nonstop;
static char far *text_store;
static char far *texts[TEXT_IDS];
static char hot[HOT_IDS][8];
static char dl_list[MAX_LIST][80];
static const char *dl_ptrs[MAX_LIST];

/* ---- built-in text, overridden by T-TEXT.BBS when present ---- */

static const struct { int id; const char *s; } default_text[] = {
    { 1, "Name    : " }, { 3, "Is that name spelled correctly? (Y/n) " }, { 4, "Password: " },
    { 5, "More (Y/n/=)" }, { 6, "For today your time is up. You are welcome again tomorrow." },
    { 7, "ENTER goes on." }, { 8, "Choose protocol" }, { 9, "Total size : " },
    { 10, "RETURN to start, G to log off afterwards, A to cancel" },
    { 11, "Start receiving in your program now. Several Ctrl-X cancel it." },
    { 12, "There is no such file" }, { 13, "Waiting file: " },
    { 14, "A file is waiting for you. Fetch it now? (Y/n) " },
    { 15, "Did the file arrive in good order? (Y/N) " },
    { 17, "Bulletin number, or RETURN to leave: " },
    { 18, "Fetch this one as a file? (y/N, A for all) " }, { 19, "Say goodbye (y/N): " },
    { 20, "Enter command, or RETURN to leave: " }, { 21, "Select area : " },
    { 22, "Password        : " }, { 23, "Retype password : " },
    { 24, "A password needs at least 4 characters. Choose another one." },
    { 26, "Those two are not the same. Type them again." }, { 27, "Organisation ...: " },
    { 28, "Address 1/3 ....: " }, { 29, "Address 2/3 ....: " }, { 30, "Address 3/3 ....: " },
    { 31, "Data phone .....: " }, { 32, "Voice phone ....: " },
    { 33, "Is all of this right? (Y/N) " }, { 34, "Written : " }, { 35, "From    : " },
    { 36, "To      : " }, { 37, "Subject : " },
    { 39, "Up to 200 lines. Finish with Ctrl-Z or a line with /SAVE." },
    { 40, "(S)ave, (A)bort: " }, { 43, "Show the ones you wrote as well? (y/N) " },
    { 44, "(C)ontinue, (D)elete or (R)eply: " }, { 45, "There are no messages for you." },
    { 46, "Disconnecting" },
    { 47, "This board is for members only. You need a name and password from the sysop." },
    { 48, "This account is closed. Ask the sysop about it. Goodbye." },
    { 49, "There is no time left for you today. Please try again tomorrow." },
    { 50, "Welcome. Your access level: " }, { 51, "Operator paged" }, { 53, "Change password" },
    { 54, "Change userdata" }, { 55, "Type old password : " },
    { 56, "That is not the password. Try again." }, { 58, "Check mailbox" },
    { 59, "Write message" }, { 60, "Which files? RETURN shows all: " }, { 61, "No files in area" },
    { 62, "File to view : " },
    { 64, "Start sending from your program now. Several Ctrl-X cancel it." },
    { 65, "Name the files to fetch from this directory; * and ? may be used" },
    { 66, "Not enough access" },
    { 71, "The board is busy with its own work just now. Please call later." },
    { 73, "Left out a file: it would take longer than you have" }, { 0, NULL }
};

static const char main_keys[] = "AFTDUHINLECMRPBSOKG0123456";

/* What each main menu command needs; indexes follow main_keys. */
static const unsigned char command_level[26] = {
    SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_COSYSOP, SEC_COSYSOP,
    SEC_COSYSOP, SEC_COSYSOP, SEC_COSYSOP, SEC_NORMAL, SEC_NORMAL, SEC_COSYSOP, SEC_NORMAL,
    SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_SUPER, SEC_NORMAL,
    SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_NORMAL, SEC_NORMAL
};

static void load_texts(void)
{
    char path[60], line[140], *q, *e;
    FILE *f;
    unsigned used = 0;
    int i, id;

    if (text_store == NULL)
        text_store = (char far *)_fmalloc(6000);
    for (i = 0; i < TEXT_IDS; i++)
        texts[i] = NULL;
    for (i = 0; i < HOT_IDS; i++)
        hot[i][0] = 0;
    for (i = 0; i < 26; i++) {
        hot[i + 1][0] = main_keys[i];
        hot[i + 1][1] = 0;
    }
    strcpy(hot[50], "YN=");
    strcpy(hot[56], "YN");
    if (text_store == NULL)
        return;
    host_path(path, "T-TEXT.BBS");
    f = fopen(path, "r");
    if (f != NULL) {
        while (fgets(line, sizeof line, f) != NULL) {
            id = atoi(line);
            q = strchr(line, '"');
            e = strrchr(line, '"');
            if (id <= 0 || id >= TEXT_IDS || q == NULL || e == q)
                continue;
            *e = 0;
            q++;
            if (used + strlen(q) + 1 >= 6000)
                break;
            texts[id] = text_store + used;
            _fstrcpy(texts[id], q);
            used += (unsigned)strlen(q) + 1;
        }
        fclose(f);
    }
    host_path(path, "T-HOTKEY.BBS");
    f = fopen(path, "r");
    if (f != NULL) {
        while (fgets(line, sizeof line, f) != NULL) {
            char k[8];
            if (sscanf(line, "%d %7s", &id, k) == 2 && id > 0 && id < HOT_IDS && isdigit((unsigned char)line[0])) {
                strupr(k);
                strcpy(hot[id], k);
            }
        }
        fclose(f);
    }
}

static const char far *text_of(int id)
{
    int i;
    if (id > 0 && id < TEXT_IDS && texts[id] != NULL)
        return texts[id];
    for (i = 0; default_text[i].s != NULL; i++)
        if (default_text[i].id == id)
            return default_text[i].s;
    return "";
}

/* ---- time ---- */

/* The BIOS counter restarts at midnight, and a host runs for days. */
static unsigned long ticks(void)
{
    static unsigned long last, days;
    unsigned long now = TICKS;
    if (now < last)
        days++;
    last = now;
    return now + days * TICKS_PER_DAY;
}

static long seconds_left(void)
{
    unsigned long used = (ticks() - start_ticks) / TICK_RATE;
    if (me.guest || limit_ticks == 0)
        return 86400L;
    return (long)(limit_ticks / TICK_RATE) - (long)used;
}

/* ---- output ---- */

static void end_now(int reason)
{
    if (sess_file != NULL) {
        fclose(sess_file);
        sess_file = NULL;
    }
    longjmp(session_end, reason);
}

static void out_c(int c)
{
    if (remote)
        uart_putc((unsigned char)c);
    term_putc(&tt, (unsigned char)c);
}

static void out_s(const char far *s)
{
    while (*s)
        out_c(*s++);
}

static void nl(void)
{
    out_c('\r');
    out_c('\n');
}

static void say(int id)
{
    out_s(text_of(id));
}

static void sayln(int id)
{
    say(id);
    nl();
}

static void show_status(void)
{
    char s[110];
    long left = seconds_left();
    host_present();
    if (in_session > 1 && me.name[0]) {
        sprintf(s, " %-30.30s %s Time left %ld:%02ld  Alt-H Hangup  Alt-Y Chat", me.name,
                remote ? "Remote" : "Local ", left / 60, left % 60);
        vfill(0, 24, COLS, 1, ' ', A_STATUS);
        vstr(0, 24, s, A_STATUS);
    }
}

/* ---- input ---- */

static void chat(void);

static void session_checks(void)
{
    static unsigned long last_shown;
    unsigned long now = ticks();

    if (remote && hc.use_carrier && !uart_carrier())
        end_now(END_CARRIER);
    if (hc.idle_seconds > 0 && (now - last_input) / TICK_RATE > (unsigned long)hc.idle_seconds) {
        nl();
        sayln(46);
        end_now(END_IDLE);
    }
    if (in_session > 1 && seconds_left() <= 0) {
        nl();
        sayln(6);
        end_now(END_TIME);
    }
    if (now != last_shown) {
        last_shown = now;
        show_status();
    }
}

/* Returns a key from the caller. Sysop keys are handled here. */
static int hget(void)
{
    int c;
    unsigned k;

    for (;;) {
        session_checks();
        if (host_key_ready()) {
            k = host_read_key();
            if (k == 0x2300)        /* Alt-H */
                end_now(END_SYSOP);
            if (k == 0x1500) {      /* Alt-Y */
                chat();
                continue;
            }
            if (!remote && (k & 0xFF)) {
                last_input = ticks();
                return k & 0xFF;
            }
        }
        if (remote && (c = uart_getc()) >= 0) {
            last_input = ticks();
            return c;
        }
    }
}

/* Reads a line. Control characters and escape sequences never get in. */
static void hline(char *buf, int size, int hide)
{
    int len = 0, c;

    buf[0] = 0;
    for (;;) {
        c = hget();
        if (c == 13)
            break;
        if (c == 27) {              /* swallow a terminal's cursor keys */
            unsigned long t = ticks();
            while (ticks() - t < 3)
                if (remote && (c = uart_getc()) >= 0 && (isalpha(c) || c == '~'))
                    break;
            continue;
        }
        if (c == 8 || c == 127) {
            if (len > 0) {
                len--;
                out_s("\b \b");
            }
        } else if (c >= 32 && len < size - 1) {
            buf[len++] = (char)c;
            out_c(hide ? '*' : c);
        }
    }
    buf[len] = 0;
    nl();
}

/* A key from the list, upper-cased. Return gives the first choice. */
static int hkey(const char *keys)
{
    int c;
    for (;;) {
        c = toupper(hget());
        if (c == 13)
            c = keys[0];
        if (strchr(keys, c) != NULL && c != 0) {
            out_c(c);
            nl();
            return c;
        }
    }
}

static int yes_no(int id, int default_yes)
{
    say(id);
    return hkey(default_yes ? "YN" : "NY") == 'Y';
}

static int page_full(void)
{
    int c;
    if (nonstop || ++lines_shown < PAGE_LINES)
        return 0;
    lines_shown = 0;
    say(5);
    c = hkey(hot[50][0] ? hot[50] : "YN=");
    if (c == 'N')
        return 1;
    if (c == '=')
        nonstop = 1;
    return 0;
}

static void outln_paged_start(void)
{
    lines_shown = 0;
    nonstop = 0;
}

/* ---- files shown to callers ---- */

static void put_field(const char *value, int width)
{
    int i;
    for (i = 0; i < width; i++)
        out_c(*value ? *value++ : ' ');
}

/* Sends a text or ANSI file; menus may carry $T, $P and $Xn fields, whose
 * width is shown by the dots that follow them. */
static int send_text(const char *path, int macros, int paged)
{
    FILE *f;
    int c, next, last = 0, n;
    char v[12];

    f = fopen(path, "rb");
    if (f == NULL)
        return 0;
    sess_file = f;
    while ((c = fgetc(f)) != EOF && c != 0x1A) {
        if (macros && c == '$') {
            next = fgetc(f);
            if (next == 'T' || next == 'P' || next == 'X') {
                int digit = next == 'X' ? fgetc(f) : 0, width = next == 'X' ? 3 : 2;
                while ((c = fgetc(f)) == '.')
                    width++;
                if (c != EOF)
                    ungetc(c, f);
                if (next == 'T') {
                    sprintf(v, "%ld", seconds_left() / 60);
                    put_field(v, width);
                } else if (next == 'P') {
                    put_field(cur_path, width);
                } else {
                    n = digit - '0';
                    put_field(n >= 0 && n < HOST_EXTS ? hx[n].name : "", width);
                }
                last = 0;
                continue;
            }
            out_c('$');
            if (next != EOF)
                ungetc(next, f);
            continue;
        }
        if (c == '\n' && last != '\r')
            out_c('\r');
        out_c(c);
        last = c;
        if (c == '\n') {
            session_checks();
            if (paged && page_full())
                break;
        }
    }
    fclose(f);
    sess_file = NULL;
    return 1;
}

static int show_screen(const char *name)
{
    char file[20], path[80];
    if (ansi) {
        sprintf(file, "%s.ANS", name);
        host_path(path, file);
        if (send_text(path, 1, 0))
            return 1;
    }
    sprintf(file, "%s.ASC", name);
    host_path(path, file);
    return send_text(path, 1, 0);
}

/* ---- what a caller may touch ---- */

static int rank_of(const huser *u)
{
    switch (u->security) {
    case SEC_SUPER:   return 12;
    case SEC_COSYSOP: return 11;
    case SEC_PRIV:    return 1 + u->priv_level;
    }
    return 0;
}

static int rank_needed(char level)
{
    level = (char)toupper((unsigned char)level);
    if (level >= '1' && level <= '9')
        return 1 + (level - '0');
    switch (level) {
    case 'P': return 1;
    case 'C': return 11;
    case 'S': return 12;
    }
    return 0;
}

static int protected_name(const char *name)
{
    static const char *const names[] = {
        "T-USERS.BBS", "T-USERS.TXT", "T-MSG.BBS", "T-LAST.BBS", "T-HOLD.BBS",
        "RETERM.HST", "HOST.LOG", "RETERM.FON", "RETERM.CFG", "DOOR.SYS",
        "DORINFO1.DEF", NULL
    };
    int i;
    for (i = 0; names[i] != NULL; i++)
        if (stricmp(names[i], name) == 0)
            return 1;
    return 0;
}

/* Supervisors may name anything. Others get a plain 8.3 name or wildcard in
 * the current area: no paths, no "..", no devices, no system files. */
static int name_allowed(const char *name)
{
    char safe[16], upper[16];
    const char *p;

    if (me.security == SEC_SUPER)
        return name[0] != 0;
    if (name[0] == 0 || strlen(name) > 12)
        return 0;
    for (p = name; *p; p++)
        if (!isalnum((unsigned char)*p) && strchr("._-*?", *p) == NULL)
            return 0;
    if (strstr(name, "..") != NULL || name[0] == '.')
        return 0;
    if (strchr(name, '*') == NULL && strchr(name, '?') == NULL) {
        strcpy(upper, name);
        strupr(upper);
        xfer_safe_name(upper, safe);
        if (strcmp(safe, upper) != 0 || protected_name(upper))
            return 0;
    }
    return 1;
}

static void host_join(char *out, const char *dir, const char *name)
{
    int n = (int)strlen(dir);
    if (me.security == SEC_SUPER && (strchr(name, ':') != NULL || name[0] == '\\')) {
        strcpy(out, name);
        return;
    }
    if (n > 0 && dir[n - 1] != '\\')
        sprintf(out, "%s\\%s", dir, name);
    else
        sprintf(out, "%s%s", dir, name);
}

/* Expands a name or wildcard into dl_list. Returns the count. */
static int expand_files(const char *spec)
{
    struct find_t f;
    char pat[80], *slash;
    int n = 0;

    host_join(pat, cur_path, spec);
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_ARCH, &f) != 0)
        return 0;
    slash = strrchr(pat, '\\');
    do {
        if (protected_name(f.name) && me.security != SEC_SUPER)
            continue;
        if (slash != NULL)
            sprintf(dl_list[n], "%.*s\\%s", (int)(slash - pat), pat, f.name);
        else
            strcpy(dl_list[n], f.name);
        dl_ptrs[n] = dl_list[n];
        n++;
    } while (n < MAX_LIST && _dos_findnext(&f) == 0);
    return n;
}

/* ---- areas ---- */

typedef struct {
    char level;
    long number;
    char path[80];
    char text[71];
} harea;

static int dir_there(const char *path)
{
    struct find_t f;
    char t[80];
    int n;
    strcpy(t, path);
    n = (int)strlen(t);
    if (n > 3 && t[n - 1] == '\\')
        t[n - 1] = 0;
    if (strlen(t) <= 3 && t[1] == ':')
        return 1;
    return _dos_findfirst(t, _A_SUBDIR, &f) == 0 && (f.attrib & _A_SUBDIR);
}

static int area_parse(const char *line, harea *a)
{
    int used = 0;
    if (line[0] == '%' || line[0] == '\r' || line[0] == '\n' || line[0] == 0)
        return 0;
    if (sscanf(line, " %c %ld %79s %n", &a->level, &a->number, a->path, &used) < 3)
        return 0;
    a->text[0] = 0;
    if (used > 0) {
        strncpy(a->text, line + used, 70);
        a->text[70] = 0;
        a->text[strcspn(a->text, "\r\n")] = 0;
    }
    return 1;
}

/* Calls fn for each area the caller may enter and that exists. */
static int area_each(long wanted, harea *found, int print)
{
    char path[60], line[180];
    harea a;
    FILE *f;
    char s[100];

    if (wanted == 0 && me.private_path[0]) {
        strcpy(found->path, me.private_path);
        found->number = 0;
        return 1;
    }
    host_path(path, "T-FILES.BBS");
    f = fopen(path, "r");
    if (f == NULL) {
        if (print) {
            sprintf(s, "%5d  %s", 1, hc.send_path);
            out_s(s);
            nl();
        }
        if (wanted == 1 || wanted < 0) {
            strcpy(found->path, hc.send_path);
            found->number = 1;
            return 1;
        }
        return 0;
    }
    sess_file = f;
    while (fgets(line, sizeof line, f) != NULL) {
        if (!area_parse(line, &a) || rank_needed(a.level) > rank_of(&me) || !dir_there(a.path))
            continue;
        if (print) {
            sprintf(s, "%5ld  %s", a.number, a.text);
            out_s(s);
            nl();
            if (page_full())
                break;
        } else if (wanted < 0 || wanted == a.number) {
            *found = a;
            fclose(f);
            sess_file = NULL;
            return 1;
        }
    }
    fclose(f);
    sess_file = NULL;
    return 0;
}

static void enter_first_area(void)
{
    harea a;
    if (area_each(0, &a, 0) || area_each(-1, &a, 0)) {
        cur_area = a.number;
        strcpy(cur_path, a.path);
    } else {
        cur_area = -1;
        strcpy(cur_path, hc.send_path);
    }
}

static void cmd_areas(void)
{
    char s[10];
    harea a;
    outln_paged_start();
    area_each(-2, &a, 1);
    say(21);
    hline(s, sizeof s, 0);
    if (s[0] == 0)
        return;
    if (area_each(atol(s), &a, 0)) {
        cur_area = a.number;
        strcpy(cur_path, a.path);
    } else {
        sayln(66);
    }
}

/* ---- commands ---- */

static void cmd_files(void)
{
    char spec[14], pat[80], s[80];
    struct find_t f;
    int any = 0;

    host_join(pat, cur_path, "FILES.BBS");
    outln_paged_start();
    if (me.security != SEC_SUPER && send_text(pat, 0, 1))
        return;
    say(60);
    hline(spec, sizeof spec, 0);
    if (spec[0] == 0)
        strcpy(spec, "*.*");
    if (!name_allowed(spec)) {
        sayln(66);
        return;
    }
    host_join(pat, cur_path, spec);
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_ARCH, &f) == 0)
        do {
            if (protected_name(f.name) && me.security != SEC_SUPER)
                continue;
            any = 1;
            sprintf(s, "%-13s %9lu  %02u-%02u-%02u", f.name, f.size, f.wr_date & 31,
                    (f.wr_date >> 5) & 15, ((f.wr_date >> 9) + 80) % 100);
            out_s(s);
            nl();
            if (page_full())
                return;
        } while (_dos_findnext(&f) == 0);
    if (!any)
        sayln(61);
}

static void cmd_type(void)
{
    char name[40], path[80];

    say(62);
    hline(name, me.security == SEC_SUPER ? sizeof name : 14, 0);
    if (name[0] == 0)
        return;
    if (!name_allowed(name) || strchr(name, '*') != NULL || strchr(name, '?') != NULL) {
        sayln(66);
        return;
    }
    if (expand_files(name) != 1) {
        sayln(12);
        return;
    }
    strcpy(path, dl_list[0]);
    outln_paged_start();
    send_text(path, 0, 1);
    nl();
}

static int transfer_poll(const xfer_stat *st)
{
    static unsigned long last;
    unsigned long now = ticks();
    (void)st;
    if (remote && hc.use_carrier && !uart_carrier())
        return 1;
    if (seconds_left() <= 0)
        return 1;
    if (now != last) {
        last = now;
        show_status();
    }
    last_input = now;
    return host_key_ready() == 2 && (host_read_key(), 1);
}

static int choose_protocol(void)
{
    static const char keys[] = "ZYX1";
    int c, i;
    char s[24];

    sayln(8);
    for (i = 0; i < 4; i++) {
        sprintf(s, " (%c) %s", keys[i], xfer_names[i]);
        out_s(s);
        nl();
    }
    say(20);
    c = toupper(hget());
    nl();
    for (i = 0; i < 4; i++)
        if (c == keys[i])
            return i;
    return -1;
}

static void send_files(int n)
{
    int i, proto, rc, c;
    long size;
    unsigned long total = 0;
    char s[60];
    struct find_t f;

    for (i = 0; i < n; i++)
        if (_dos_findfirst(dl_list[i], _A_NORMAL | _A_RDONLY | _A_ARCH, &f) == 0)
            total += f.size;
    say(9);
    sprintf(s, "%lu", total);
    out_s(s);
    nl();
    /* at 8N1 a caller gets about a tenth of the line speed */
    size = (long)(total / (host_baud() / 10UL + 1));
    if (!me.guest && size > seconds_left()) {
        sayln(73);
        return;
    }
    proto = choose_protocol();
    if (proto < 0)
        return;
    sayln(10);
    c = hkey("\rGA");
    if (c == 'A')
        return;
    goodbye_after = c == 'G';
    sayln(64);
    host_log("Download %s by %s", dl_list[0], me.name);
    rc = xfer_send_list(proto, dl_ptrs, n, 0, transfer_poll);
    nl();
    out_s(xfer_message(rc));
    nl();
}

static void cmd_download(void)
{
    char spec[60];
    int n;

    sayln(65);
    say(60);
    hline(spec, me.security == SEC_SUPER ? sizeof spec : 14, 0);
    if (spec[0] == 0)
        strcpy(spec, "*.*");
    if (!name_allowed(spec)) {
        sayln(66);
        return;
    }
    n = expand_files(spec);
    if (n == 0) {
        sayln(12);
        return;
    }
    send_files(n);
}

static void cmd_upload(void)
{
    const char *dir;
    char name[14];
    int proto, rc;

    dir = me.private_path[0] ? me.private_path : hc.receive_path;
    proto = choose_protocol();
    if (proto < 0)
        return;
    name[0] = 0;
    if (proto >= P_XMODEM) {
        say(62);
        hline(name, sizeof name, 0);
        if (name[0] == 0)
            return;
    }
    sayln(11);
    host_log("Upload by %s into %s", me.name, dir);
    rc = xfer_recv(proto, dir, name, transfer_poll);
    nl();
    out_s(xfer_message(rc));
    nl();
}

static void cmd_free(void)
{
    struct diskfree_t d;
    char s[60];
    int drive = cur_path[1] == ':' ? toupper((unsigned char)cur_path[0]) - 'A' + 1 : 0;

    if (_dos_getdiskfree(drive, &d) == 0) {
        sprintf(s, "Free: %lu bytes of %lu",
                (unsigned long)d.avail_clusters * d.sectors_per_cluster * d.bytes_per_sector,
                (unsigned long)d.total_clusters * d.sectors_per_cluster * d.bytes_per_sector);
        out_s(s);
        nl();
    }
}

static void cmd_info(void)
{
    struct diskfree_t d;
    char s[60];
    int i;

    for (i = 3; i <= 26; i++)
        if (_dos_getdiskfree(i, &d) == 0) {
            sprintf(s, "%c: free %lu of %lu", 'A' + i - 1,
                    (unsigned long)d.avail_clusters * d.sectors_per_cluster * d.bytes_per_sector,
                    (unsigned long)d.total_clusters * d.sectors_per_cluster * d.bytes_per_sector);
            out_s(s);
            nl();
        }
}

static void cmd_new_dir(void)
{
    char path[70];
    out_s("New directory: ");
    hline(path, sizeof path, 0);
    if (path[0] == 0)
        return;
    if (me.security != SEC_SUPER)
        sayln(66);
    else if (dir_there(path)) {
        strcpy(cur_path, path);
        cur_area = -1;
    } else {
        sayln(12);
    }
}

static int locate_walk(const char *path, const char *mask)
{
    struct find_t f;
    char pat[90], sub[90];
    int hits = 0;

    if (strlen(path) > 60)
        return 0;
    sprintf(pat, "%s\\%s", path, mask);
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_ARCH, &f) == 0)
        do {
            if (protected_name(f.name) && me.security != SEC_SUPER)
                continue;
            sprintf(sub, "%s\\%s", path, f.name);
            out_s(sub);
            nl();
            hits++;
            if (page_full())
                return hits;
        } while (_dos_findnext(&f) == 0);
    sprintf(pat, "%s\\*.*", path);
    if (_dos_findfirst(pat, _A_SUBDIR, &f) == 0)
        do {
            if ((f.attrib & _A_SUBDIR) && f.name[0] != '.') {
                sprintf(sub, "%s\\%s", path, f.name);
                hits += locate_walk(sub, mask);
            }
        } while (_dos_findnext(&f) == 0);
    return hits;
}

static void cmd_locate(void)
{
    char mask[14], root[3];
    say(60);
    hline(mask, sizeof mask, 0);
    if (mask[0] == 0 || !name_allowed(mask)) {
        sayln(66);
        return;
    }
    getcwd(dl_list[0], 80);
    sprintf(root, "%c:", dl_list[0][0]);
    outln_paged_start();
    if (locate_walk(root, mask) == 0)
        sayln(12);
}

static void cmd_erase(void)
{
    char name[14], path[80];
    say(62);
    hline(name, sizeof name, 0);
    if (name[0] == 0)
        return;
    if (!name_allowed(name) || strchr(name, '*') != NULL || strchr(name, '?') != NULL) {
        sayln(66);
        return;
    }
    if (expand_files(name) != 1) {
        sayln(12);
        return;
    }
    strcpy(path, dl_list[0]);
    host_log("Erase %s by %s", path, me.name);
    if (remove(path) != 0)
        sayln(12);
}

static void chat(void)
{
    int c, was_remote = remote;
    unsigned k;

    out_s("\r\n-- Chat with the sysop, Esc at the host ends it --\r\n");
    for (;;) {
        session_checks();
        last_input = ticks();
        if (host_key_ready()) {
            k = host_read_key();
            if (k == K_ESC)
                break;
            if ((k & 0xFF) == 13)
                nl();
            else if (k & 0xFF)
                out_c(k & 0xFF);
        }
        if (was_remote && (c = uart_getc()) >= 0) {
            if (c == 13)
                nl();
            else if (c >= 32 || c == 8)
                out_c(c);
        }
    }
    out_s("\r\n-- End of chat --\r\n");
}

static void cmd_chat(void)
{
    unsigned long t = ticks();
    sayln(51);
    host_log("Sysop paged by %s", me.name, "");
    if (hc.sound && sound_ok()) {
        int i;
        for (i = 0; i < 4; i++) {
            sound(i & 1 ? 660 : 880);
            delay(120);
        }
        nosound();
    }
    while (ticks() - t < 5 * TICK_RATE) {
        session_checks();
        if (host_key_ready() && host_read_key() == 0x1500) {
            chat();
            return;
        }
    }
}

static void write_message(const char *to_default, const char *subject_default)
{
    char to[36], subject[60], line[80];
    char far *body;
    huser other;
    unsigned used = 0;
    int lines = 0, n;

    say(36);
    if (to_default != NULL) {
        strcpy(to, to_default);
        out_s(to);
        nl();
    } else {
        hline(to, sizeof to, 0);
        if (to[0] == 0)
            strcpy(to, "SYSOP");
        if (stricmp(to, "SYSOP") != 0 && user_find(to, &other) < 0) {
            sayln(12);
            return;
        }
    }
    say(37);
    if (subject_default != NULL) {
        sprintf(subject, "Re: %.54s", subject_default);
        out_s(subject);
        nl();
    } else {
        hline(subject, sizeof subject, 0);
    }
    body = (char far *)_fmalloc(MSG_MAX);
    if (body == NULL)
        return;
    sayln(39);
    while (lines < 200 && used + 90 < MSG_MAX) {
        hline(line, 78, 0);
        if (stricmp(line, "/SAVE") == 0 || line[0] == 26)
            break;
        n = (int)strlen(line);
        _fmemcpy(body + used, line, n);
        used += n;
        body[used++] = '\n';
        lines++;
    }
    say(40);
    if (hkey("SA") == 'S')
        msg_append(me.name, to, subject, body, used);
    _ffree(body);
}

static void read_messages(int everything)
{
    long pos = 0, body;
    hmsg m;
    int mine, found = 0, also = 0, c;
    char line[100];
    long end = msg_end();       /* replies written below are not for this pass */

    if (!everything)
        also = yes_no(43, 0);
    while (msg_next(&pos, &m) && m.at < end) {
        mine = stricmp(m.to, me.name) == 0
            || (me.security >= SEC_COSYSOP && stricmp(m.to, "SYSOP") == 0)
            || (also && stricmp(m.from, me.name) == 0);
        if (!mine && !(everything && me.security >= SEC_COSYSOP))
            continue;
        found = 1;
        nl();
        say(35); out_s(m.from); nl();
        say(36); out_s(m.to); nl();
        say(37); out_s(m.subject); nl();
        say(34); out_s(m.written); nl();
        nl();
        body = pos;
        outln_paged_start();
        while (msg_body_line(&body, line, sizeof line)) {
            out_s(line);
            nl();
            if (page_full())
                break;
        }
        say(44);
        c = hkey("CDR");
        if (c == 'D' && (stricmp(m.to, me.name) == 0 || me.security >= SEC_COSYSOP))
            msg_delete(m.at);
        else if (c == 'R')
            write_message(m.from, m.subject);
    }
    if (!found)
        sayln(45);
}

static void cmd_message(void)
{
    char s[60];
    sprintf(s, "(C) %s  (W) %s : ", "Check mailbox", "Write message");
    out_s(s);
    if (hkey("CW") == 'C')
        read_messages(0);
    else
        write_message(NULL, NULL);
}

static void cmd_bulletins(void)
{
    char s[8], name[16], path[80];
    int n, c, count;

    for (;;) {
        show_screen("BULLETIN");
        say(17);
        hline(s, sizeof s, 0);
        if (s[0] == 0)
            return;
        n = atoi(s);
        if (!isdigit((unsigned char)s[0]) || n < 0 || n > 999)
            continue;
        sprintf(name, "BULLE%03d.TXT", n);
        host_path(path, name);
        outln_paged_start();
        if (!send_text(path, 0, 1)) {
            sayln(12);
            continue;
        }
        say(18);
        c = hkey("NYA");
        if (c == 'Y') {
            strcpy(dl_list[0], path);
            dl_ptrs[0] = dl_list[0];
            send_files(1);
        } else if (c == 'A') {
            struct find_t f;
            char pat[80];
            host_path(pat, "BULLE*.TXT");
            count = 0;
            if (_dos_findfirst(pat, _A_NORMAL | _A_ARCH, &f) == 0)
                do {
                    host_path(dl_list[count], f.name);
                    dl_ptrs[count] = dl_list[count];
                    count++;
                } while (count < MAX_LIST && _dos_findnext(&f) == 0);
            if (count > 0)
                send_files(count);
        }
    }
}

static void public_menu(const char *base, int depth)
{
    char control[20], path[80], line[120], keys[8], target[60];
    FILE *f;
    int c, n, got;

    for (;;) {
        sprintf(control, "%s.BBS", base);
        host_path(path, control);
        f = fopen(path, "r");
        if (f == NULL)
            return;
        fclose(f);
        show_screen(base);
        say(20);
        c = toupper(hget());
        nl();
        if (c == 13 || c == 27)
            return;
        if (c == 'G' && depth == 0)
            end_now(END_LOGOFF);
        got = 0;
        f = fopen(path, "r");
        if (f == NULL)
            return;
        sess_file = f;
        while (!got && fgets(line, sizeof line, f) != NULL) {
            if (line[0] == '%' || sscanf(line, " %7s %59s", keys, target) != 2)
                continue;
            if (toupper((unsigned char)keys[0]) == c && keys[1] == 0)
                got = 1;
        }
        fclose(f);
        sess_file = NULL;
        if (!got)
            continue;
        if (strnicmp(target, "SUBMENU:", 8) == 0) {
            /* a menu name is one plain word, and nesting stops at five */
            if (depth < 5 && strpbrk(target + 8, "\\/:.") == NULL)
                public_menu(target + 8, depth + 1);
            continue;
        }
        n = 0;
        {
            struct find_t ff;
            char *slash = strrchr(target, '\\');
            if (_dos_findfirst(target, _A_NORMAL | _A_RDONLY | _A_ARCH, &ff) == 0)
                do {
                    if (protected_name(ff.name))
                        continue;
                    if (slash != NULL)
                        sprintf(dl_list[n], "%.*s\\%s", (int)(slash - target), target, ff.name);
                    else
                        strcpy(dl_list[n], ff.name);
                    dl_ptrs[n] = dl_list[n];
                    n++;
                } while (n < MAX_LIST && _dos_findnext(&ff) == 0);
        }
        if (n > 0)
            send_files(n);
        else
            sayln(12);
    }
}

static int ask_new_password(void)
{
    char a[20], b[20];
    for (;;) {
        say(22);
        hline(a, sizeof a, 1);
        if (strlen(a) < 4) {
            sayln(24);
            continue;
        }
        say(23);
        hline(b, sizeof b, 1);
        if (stricmp(a, b) != 0) {
            sayln(26);
            continue;
        }
        set_password(&me, a);
        return 1;
    }
}

static void ask_user_data(void)
{
    say(27); hline(me.org, sizeof me.org, 0);
    say(28); hline(me.addr[0], sizeof me.addr[0], 0);
    say(29); hline(me.addr[1], sizeof me.addr[1], 0);
    say(30); hline(me.addr[2], sizeof me.addr[2], 0);
    say(31); hline(me.data_phone, sizeof me.data_phone, 0);
    say(32); hline(me.voice_phone, sizeof me.voice_phone, 0);
}

static void cmd_setup(void)
{
    char old[20], s[60];
    if (me.guest) {
        sayln(66);
        return;
    }
    sprintf(s, "(1) %s  (2) %s : ", "Change password", "Change userdata");
    out_s(s);
    if (hkey("12") == '1') {
        if (me.has_pw) {
            say(55);
            hline(old, sizeof old, 1);
            if (!pw_matches(&me, old)) {
                sayln(56);
                return;
            }
        }
        ask_new_password();
    } else {
        ask_user_data();
    }
    user_write(me_rec, &me);
}

/* Replaces !P !B !H !I !C and !0 in a door's command line. */
static void door_command(const char *in, char *out, int size)
{
    static const unsigned bases[4] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
    static const int irqs[4] = { 4, 3, 4, 3 };
    int o = 0, port = host_port();

    for (; *in && o < size - 12; in++) {
        if (*in != '!') {
            out[o++] = *in;
            continue;
        }
        in++;
        switch (*in) {
        case 'P': o += sprintf(out + o, "%d", port); break;
        case 'C': o += sprintf(out + o, "%d", port - 1); break;
        case 'B': o += sprintf(out + o, "%ld", host_baud()); break;
        case 'H': o += sprintf(out + o, "%04X", bases[(port - 1) & 3]); break;
        case 'I': o += sprintf(out + o, "%d", irqs[(port - 1) & 3]); break;
        case '0': o += sprintf(out + o, "%s", cur_path); break;
        case 'U': o += sprintf(out + o, "%s", cur_path); break;
        case 'G': o += sprintf(out + o, "%d", ansi); break;
        case 0: in--; break;
        default: break;     /* !M and !W have no meaning here */
        }
    }
    out[o] = 0;
}

static void write_door_files(void)
{
    FILE *f;
    int level = me.security == SEC_SUPER ? 100 : me.security == SEC_COSYSOP ? 50
              : me.security == SEC_PRIV ? 10 + me.priv_level : 1;
    long left = seconds_left();
    char first[36], *sp;

    f = fopen("DOOR.SYS", "w");
    if (f != NULL) {
        fprintf(f, "COM%d:\n%ld\n8\n1\n%ld\nY\nN\nY\nY\n%s\n%s\n%s\n%s\n\n%d\n%lu\n01-01-80\n%ld\n%ld\n%s\n24\nN\n1\n1\n01-01-99\n%ld\nZ\n0\n0\n0\n0\n",
                remote ? host_port() : 0, remote ? host_baud() : 0L, remote ? host_baud() : 0L,
                me.name, me.addr[2], me.voice_phone, me.data_phone, level, me.calls,
                left, left / 60, ansi ? "GR" : "NG", me_rec + 1);
        fclose(f);
    }
    f = fopen("DORINFO1.DEF", "w");
    if (f != NULL) {
        strcpy(first, me.name);
        sp = strchr(first, ' ');
        if (sp != NULL)
            *sp++ = 0;
        fprintf(f, "RETERM\nSYSOP\n\nCOM%d\n%ld BAUD,N,8,1\n0\n%s\n%s\n%s\n%d\n%d\n%ld\n-1\n",
                remote ? host_port() : 0, remote ? host_baud() : 0L, first, sp != NULL ? sp : "",
                me.addr[2], ansi, level, left / 60);
        fclose(f);
    }
}

static void host_external(int n)
{
    char cmd[100], err[100];
    int port_was_open = uart_is_open();

    if (n < 0 || n >= HOST_EXTS || hx[n].name[0] == 0)
        return;
    if (me.security < hx[n].level) {
        sayln(66);
        return;
    }
    if (hc.door_files)
        write_door_files();
    host_log("External %s by %s", hx[n].name, me.name);
    if (strnicmp(hx[n].command, "@SCRIPT", 7) == 0) {
        const char *name = hx[n].command + 7;
        while (*name == ' ' || *name == ':')
            name++;
        if (sc_run_file(name, "", err) != 0) {
            out_s(err);
            nl();
        }
        host_script_begin();
        return;
    }
    door_command(hx[n].command, cmd, sizeof cmd);
    if (port_was_open)
        uart_detach();      /* the door drives the port itself; the line stays up */
    dos_run(cmd, 0);
    if (port_was_open)
        host_reopen();
    last_input = ticks();
}

static void show_news(void)
{
    char path[80], line[100];
    FILE *f;
    int state = 0;

    host_path(path, "NEWS.TXT");
    f = fopen(path, "r");
    if (f == NULL)
        return;
    sess_file = f;
    outln_paged_start();
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (strcmp(line, "/***/") == 0) {
            state = 0;
            continue;
        }
        if (state == 0) {
            out_s(line);
            out_s("  ");
            state = 1;
            continue;
        }
        out_s(line);
        nl();
        state = 2;
        if (page_full())
            break;
    }
    fclose(f);
    sess_file = NULL;
}

/* Offers files the sysop put on hold. T-HOLD.BBS: user|path|delete */
static void offer_held_files(void)
{
    char path[80], tmp[80], line[140], *file, *del;
    FILE *in, *out;

    host_path(path, "T-HOLD.BBS");
    host_path(tmp, "T-HOLD.TMP");
    in = fopen(path, "r");
    if (in == NULL)
        return;
    out = fopen(tmp, "w");
    if (out == NULL) {
        fclose(in);
        return;
    }
    while (fgets(line, sizeof line, in) != NULL) {
        char copy[140];
        int done = 0;
        strcpy(copy, line);
        line[strcspn(line, "\r\n")] = 0;
        file = strchr(line, '|');
        del = file != NULL ? strchr(file + 1, '|') : NULL;
        if (del != NULL) {
            *file++ = 0;
            *del++ = 0;
            if (stricmp(line, me.name) == 0) {
                say(13); out_s(file); nl();
                if (yes_no(14, 1)) {
                    strcpy(dl_list[0], file);
                    dl_ptrs[0] = dl_list[0];
                    send_files(1);
                    if (yes_no(15, 1)) {
                        done = 1;
                        if (*del == '1')
                            remove(file);
                    }
                }
            }
        }
        if (!done)
            fputs(copy, out);
    }
    fclose(in);
    fclose(out);
    remove(path);
    rename(tmp, path);
}

static void detect_ansi(void)
{
    unsigned long t;
    int c, state = 0;

    ansi = 0;
    if (!remote) {
        ansi = 1;
        return;
    }
    uart_flush();
    uart_puts("\x1b[6n");
    t = ticks();
    while (ticks() - t < 2 * TICK_RATE) {
        session_checks();
        if ((c = uart_getc()) < 0)
            continue;
        if (state == 0 && c == 27) {
            state = 1;
        } else if (state == 1 && c == '[') {
            state = 2;
        } else if (state == 2 && c == 'R') {
            ansi = 1;
            break;
        } else if (state == 2 && !isdigit(c) && c != ';') {
            state = 0;
        }
    }
    uart_puts("\r      \r");
}

static int reserved_name(const char *name)
{
    return stricmp(name, "SYSOP") == 0 || stricmp(name, "ALL") == 0 || strlen(name) < 3;
}

static void new_user(const char *name)
{
    show_screen("NEWUSER");
    user_defaults(&me, name);
    ask_new_password();
    if (!hc.skip_questions)
        ask_user_data();
    me.ansi = (unsigned char)ansi;
    me_rec = user_append(&me);
    host_log("New user %s", name, "");
}

static void log_in(void)
{
    char name[36], pw[20];
    int tries, just_registered = 0;
    unsigned today = dos_today();

    for (tries = 0;; tries++) {
        if (tries >= 3)
            end_now(END_REFUSED);
        if (ici_login && tries == 0) {
            /* the caller's terminal has already said who this is */
            strcpy(name, mail_ici.name);
        } else {
            say(1);
            hline(name, sizeof name, 0);
        }
        { char *e = name + strlen(name);
          while (e > name && e[-1] == ' ') *--e = 0; }
        if (name[0] == 0)
            continue;
        me_rec = user_find(name, &me);
        if (me_rec >= 0)
            break;
        if (!hc.new_users) {
            show_screen("CLOSED");
            nl();
            sayln(47);
            end_now(END_REFUSED);
        }
        if (reserved_name(name))
            continue;
        say(3);
        if (hkey("YN") == 'Y') {
            new_user(name);
            just_registered = 1;
            break;
        }
    }
    if (me.deleted) {
        sayln(48);
        end_now(END_REFUSED);
    }
    if (me.has_pw && !me.guest && !just_registered) {
        for (tries = 0;; tries++) {
            if (tries >= 3) {
                host_log("Three bad passwords for %s", me.name, "");
                sayln(46);
                end_now(END_REFUSED);
            }
            if (ici_login && tries == 0) {
                strcpy(pw, mail_ici.password);
            } else {
                say(4);
                hline(pw, sizeof pw, 1);
            }
            if (pw_matches(&me, pw))
                break;
            sayln(56);
        }
    }
    if (me.expire != 0 && me.expire < today) {
        show_screen("EXPIRE");
        nl();
        switch (hc.expire_action) {
        case 1:
            me.security = SEC_NORMAL;
            break;
        case 2:
            me.security = SEC_NORMAL;
            me.time_per_day = hc.new_time;
            me.expire = 0;
            break;
        case 3:
            me.deleted = 1;
            user_write(me_rec, &me);
            sayln(48);
            end_now(END_REFUSED);
        }
    }
    if (me.today != today) {
        me.today = today;
        me.time_today = 0;
    }
    if (!me.guest && me.time_today >= me.time_per_day) {
        sayln(49);
        end_now(END_REFUSED);
    }
    me.calls++;
    if (me.first_call == 0)
        me.first_call = today;
    me.last_call = today;
    user_write(me_rec, &me);
    limit_ticks = me.guest ? 0 : (unsigned long)(me.time_per_day - me.time_today) * 60UL * TICK_RATE;
    start_ticks = ticks();
    in_session = 2;
    last_add(me.name);
    host_log("Login %s", me.name, "");
}

static void main_menu(void)
{
    static const char *const menu_for[4] = { "NORMAL", "PRIV", "COSYSOP", "SUPERVIS" };
    int i, c, found;
    char pw[20];

    for (;;) {
        show_screen(menu_for[me.security & 3]);
        say(20);
        /* An unknown key does nothing. Redrawing for each one would let a few
         * bytes of noise fill the line with menus and defeat the idle timer. */
        do {
            c = toupper(hget());
            found = -1;
            for (i = 0; i < 26; i++)
                if (hot[i + 1][0] == c && c != '|')
                    found = i;
        } while (found < 0 && c != 13);
        nl();
        if (found < 0)
            continue;
        if (me.security < command_level[found]) {
            sayln(66);
            continue;
        }
        switch (main_keys[found]) {
        case 'A': cmd_areas(); break;
        case 'F': cmd_files(); break;
        case 'T': cmd_type(); break;
        case 'D':
            cmd_download();
            if (goodbye_after)
                end_now(END_LOGOFF);
            break;
        case 'U': cmd_upload(); break;
        case 'H': cmd_free(); break;
        case 'I': cmd_info(); break;
        case 'N': cmd_new_dir(); break;
        case 'L': cmd_locate(); break;
        case 'E': cmd_erase(); break;
        case 'C': cmd_chat(); break;
        case 'M': cmd_message(); break;
        case 'R': read_messages(1); break;
        case 'P': public_menu("T-PUBLIC", 0); break;
        case 'B': cmd_bulletins(); break;
        case 'S': cmd_setup(); break;
        case 'O':
            ansi = !ansi;
            me.ansi = (unsigned char)ansi;
            break;
        case 'K':
            out_s("Shutdown password: ");
            hline(pw, sizeof pw, 1);
            if (hc.shutdown_pw[0] && stricmp(pw, hc.shutdown_pw) == 0) {
                shutdown_asked = 1;
                end_now(END_SHUTDOWN);
            }
            sayln(56);
            break;
        case 'G':
            say(19);
            if (hkey("NY") == 'Y')
                end_now(END_LOGOFF);
            break;
        default:
            host_external(main_keys[found] - '0');
        }
    }
}

/* Runs one call from answer to goodbye. */
static void session(int is_remote)
{
    static volatile int reason;     /* must survive the longjmp */
    unsigned long used;

    remote = is_remote;
    in_session = 1;
    goodbye_after = 0;
    memset(&me, 0, sizeof me);
    me_rec = -1;
    limit_ticks = 0;
    start_ticks = last_input = ticks();
    term_reset(&tt);
    reason = setjmp(session_end);
    if (reason == 0) {
        int kind = is_remote ? mail_detect() : 0;
        if ((kind == 1 && !hc.mailer) || (kind == 3 && !hc.iemsi))
            kind = 0;
        if (kind == 1) {
            in_session = 0;
            mail_session(0, "");
            return;
        }
        ici_login = kind == 3;
        if (ici_login) {
            ansi = 1;
            iemsi_accept();
        } else {
            detect_ansi();
        }
        show_screen("WELCOME");
        nl();
        last_input = ticks();   /* detection above is not the caller being idle */
        if (!event_users) {
            sayln(71);
            end_now(END_REFUSED);
        }
        log_in();
        ansi = ansi || me.ansi;
        enter_first_area();
        say(50);
        out_s(me.security == SEC_SUPER ? "Supervisor" : me.security == SEC_COSYSOP ? "Co-Sysop"
              : me.security == SEC_PRIV ? "Privileged" : "Normal");
        nl();
        offer_held_files();
        show_news();
        if (hc.public_mode >= 1)
            public_menu("T-PUBLIC", 0);
        if (hc.public_mode == 2 && me.security == SEC_NORMAL)
            end_now(END_LOGOFF);
        main_menu();
    }
    /* the caller may vanish during the farewell too */
    if (reason == END_LOGOFF && setjmp(session_end) == 0)
        show_screen("GOODBYE");
    if (me_rec >= 0 && in_session > 1) {
        used = (ticks() - start_ticks) / TICK_RATE / 60;
        me.time_today += (unsigned)used;
        user_write(me_rec, &me);
        host_log("Logoff %s", me.name, "");
    }
    in_session = 0;
}

/* ---- waiting for calls ---- */

static void draw_waiting(const char *state)
{
    int i;
    char s[50];

    vfill(0, 0, COLS, 25, 0xB1, 0x07);
    vfill(0, 0, COLS, 1, ' ', A_BOX);
    vstr(1, 0, "RETERM Host Mode", A_HEAD);
    vbox(1, 2, 31, 8, "Status");
    vstr(3, 3, state, A_BOX);
    sprintf(s, "%s %ld %s", port_name(host_port()), host_baud(), host_line());
    vstr(3, 5, s, A_BOX);
    sprintf(s, "%ld users", user_count());
    vstr(3, 6, s, A_BOX);
    if (!users_any_supervisor())
        vstr(3, 8, "No supervisor: press U", 0x1E);
    vbox(34, 2, 44, 14, "Last callers");
    for (i = 0; i < 12 && last_get(i, s, sizeof s); i++)
        vstr(36, 3 + i, s, A_BOX);
    vfill(0, 24, COLS, 1, ' ', A_BAR);
    vstr(1, 24, "L Logon  U Users  V Log  H Host config  F File areas  J DOS  Esc Exit", A_BAR);
}

static void view_file_in(const char *file)
{
    char p[80];
    FILE *f;
    int y = 0, c;

    host_path(p, file);
    vfill(0, 0, COLS, 25, ' ', 7);
    f = fopen(p, "r");
    if (f != NULL) {
        char line[90];
        long n = 0;
        while (fgets(line, sizeof line, f) != NULL)
            n++;
        rewind(f);
        while (n > 23 && fgets(line, sizeof line, f) != NULL)
            n--;
        while (y < 24 && fgets(line, sizeof line, f) != NULL) {
            line[strcspn(line, "\r\n")] = 0;
            line[79] = 0;
            vstr(0, y++, line, 7);
        }
        fclose(f);
    }
    c = 0;
    while (!host_key_ready())
        ;
    host_read_key();
    (void)c;
}

static void edit_host_file(const char *file)
{
    char cmd[80], p[60];
    host_path(p, file);
    sprintf(cmd, "%s %s", conf_editor(), p);
    dos_run(cmd, 0);
}

static int wait_for_call(void)
{
    static char ringbuf[24];
    int c, rings = 0, n = 0, nr, fax_seen = 0;
    unsigned k;
    unsigned long t;
    char s[40];

    if (uart_is_open()) {
        uart_flush();
        uart_puts(hc.init);
        uart_putc('\r');
    }
    draw_waiting("Waiting for a call");
    nr = (int)strlen(hc.ring);
    for (;;) {
        if ((k = (unsigned)events_due()) != 0) {
            event_level = (int)k;
            return 0;
        }
        if (host_key_ready()) {
            k = host_read_key();
            switch (toupper(k & 0xFF)) {
            case 27: return 0;
            case 'L': return 2;
            case 'U':
                host_user_editor();
                break;
            case 'V':
                view_file_in("HOST.LOG");
                break;
            case 'H':
                edit_host_file("RETERM.HST");
                cfg_load();
                break;
            case 'F':
                edit_host_file("T-FILES.BBS");
                break;
            case 'J':
                dos_run(NULL, 0);
                break;
            }
            draw_waiting("Waiting for a call");
        }
        if (!uart_is_open() || (c = uart_getc()) < 0)
            continue;
        if (n == sizeof ringbuf - 1) {
            memmove(ringbuf, ringbuf + 1, n - 1);
            n--;
        }
        ringbuf[n++] = (char)c;
        ringbuf[n] = 0;
        if (nr > 0 && n >= nr && strcmp(ringbuf + n - nr, hc.ring) == 0) {
            n = 0;
            ringbuf[0] = 0;
            if (hc.ring_count == 0 || !event_answer || ++rings < hc.ring_count)
                continue;
            draw_waiting("Answering");
            uart_flush();
            fax_seen = 0;
            uart_puts(hc.answer);
            uart_putc('\r');
            t = ticks();
            while (ticks() - t < (unsigned long)hc.answer_timeout * TICK_RATE) {
                if ((c = uart_getc()) < 0)
                    continue;
                if (n == sizeof ringbuf - 1) {
                    memmove(ringbuf, ringbuf + 1, n - 1);
                    n--;
                }
                ringbuf[n++] = (char)c;
                ringbuf[n] = 0;
                if (hc.fax && strstr(ringbuf, "+FCO") != NULL) {
                    draw_waiting("Fax");
                    if (hc.fax_command[0]) {
                        uart_detach();
                        dos_run(hc.fax_command, 0);
                        host_reopen();
                    } else {
                        fax_answer();
                    }
                    host_log("A fax call", "", "");
                    uart_puts("ATH");
                    uart_putc(13);
                    uart_flush();
                    uart_puts(hc.init);
                    uart_putc(13);
                    fax_seen = 1;
                    break;
                }
                if (strstr(ringbuf, "CONNECT") != NULL) {
                    /* let the rest of the modem's line go by */
                    unsigned long t2 = ticks();
                    while (ticks() - t2 < TICK_RATE / 2 && (c = uart_getc()) != 10)
                        ;
                    return 1;
                }
                if (strstr(ringbuf, "NO CARRIER") != NULL)
                    break;
            }
            rings = 0;
            n = 0;
            sprintf(s, fax_seen ? "Waiting for a call" : "No connection");
            draw_waiting(s);
        }
    }
}

int host_mode(int once)
{
    int what, level = 0;

    cfg_load();
    load_texts();
    mail_load();
    event_level = 0;
    srand((unsigned)TICKS);
    host_script_begin();
    open_modal();
    for (;;) {
        what = wait_for_call();
        if (what == 0)
            break;
        close_modal();
        session(what == 1);
        if (what == 1)
            host_hangup_line();
        if (hc.after_user[0])
            dos_run(hc.after_user, 0);
        open_modal();
        if (shutdown_asked) {
            level = 248;        /* TE.BAT's HostShutDown */
            shutdown_asked = 0;
            break;
        }
        if (once)
            break;
    }
    close_modal();
    host_script_end();
    return level != 0 ? level : event_level;
}
