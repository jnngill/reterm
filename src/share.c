/* What the overlays share, kept in memory: scrambled files, DOS programs, idle
 * checks, the mouse and the login engine that works while the terminal runs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <direct.h>
#include <bios.h>
#include <malloc.h>
#include <process.h>
#include "ticks.h"
#include "uart.h"
#include "extra.h"
#include "config.h"
#include "more.h"
#ifdef RETERM_WIN
#include "win.h"
#endif

int ui_opening, go_phone;
long connect_bps;
char connect_text[41];

/* ---- scrambled files ----
 * This keeps passwords from being read with TYPE or a file viewer. The key is
 * in this program, so it is no protection against somebody determined. */

#define MAGIC "RTC1\n"

static int scrambled;
static unsigned stream;

static int next_key(void)
{
    stream = (stream * 25173U + 13849U) & 0xFFFFU;
    return stream >> 8;
}

FILE *sec_open(const char *name)
{
    char head[6];
    FILE *f = fopen(name, "rb");
    scrambled = 0;
    if (f == NULL)
        return NULL;
    memset(head, 0, sizeof head);
    fread(head, 1, 5, f);
    if (strcmp(head, MAGIC) == 0) {
        scrambled = 1;
        stream = 0x5A17;
        return f;
    }
    fclose(f);
    return fopen(name, "r");
}

char *sec_gets(char *s, int size, FILE *f)
{
    int n = 0, c;
    if (!scrambled)
        return fgets(s, size, f);
    while (n < size - 1 && (c = fgetc(f)) != EOF) {
        c = (c ^ next_key()) & 0xFF;
        s[n++] = (char)c;
        if (c == '\n')
            break;
    }
    s[n] = 0;
    return n > 0 ? s : NULL;
}

FILE *sec_create(const char *name)
{
    FILE *f = fopen(name, cf.crypt ? "wb" : "w");
    scrambled = cf.crypt;
    stream = 0x5A17;
    if (f != NULL && scrambled)
        fputs(MAGIC, f);
    return f;
}

void sec_printf(FILE *f, const char *fmt, ...)
{
    static char line[420];
    char *p;
    va_list a;
    va_start(a, fmt);
    vsprintf(line, fmt, a);
    va_end(a);
    if (!scrambled) {
        fputs(line, f);
        return;
    }
    for (p = line; *p; p++)
        fputc((*p ^ next_key()) & 0xFF, f);
}

void disk_flush(void)
{
    union REGS r;
    if (!cf.flush_cache)
        return;
    r.h.ah = 0x0D;
    int86(0x21, &r, &r);
    if (_osmajor < 3)
        return;
    r.x.ax = 0x4A10;            /* is SMARTDRV there? then have it write */
    r.x.bx = 0;
    r.x.cx = 0xEBAB;
    int86(0x2F, &r, &r);
    if (r.x.ax != 0xBABE)
        return;
    r.x.ax = 0x4A10;
    r.x.bx = 1;
    int86(0x2F, &r, &r);
}

const char *util_path(const char *name)
{
    static char path[70];
    FILE *f;
    if (!cf.util_dir[0] || strpbrk(name, "\\:") != NULL)
        return name;
    join_path(path, cf.util_dir, name);
    f = fopen(path, "rb");
    if (f == NULL)
        return name;
    fclose(f);
    return path;
}

/* ---- text ---- */

void time_text(char *out, int h, int m, int s)
{
    char sep = cf.separators[3] ? cf.separators[3] : ':';
    const char *half = cf.time12 ? (h < 12 ? "a" : "p") : "";
    if (cf.time12)
        h = h % 12 ? h % 12 : 12;
    if (s < 0)
        sprintf(out, "%02d%c%02d%s", h, sep, m, half);
    else
        sprintf(out, "%02d%c%02d%c%02d%s", h, sep, m, sep, s, half);
}

void date_out(char *out, int d, int m, int y)
{
    char sep = cf.separators[2] ? cf.separators[2] : '-';
    sprintf(out, "%02d%c%02d%c%04d", d, sep, m, sep, y);
}

void cost_text(char *out, long cost)
{
    char sep = cf.separators[1] ? cf.separators[1] : ',';
    sprintf(out, "%ld%c%02ld", cost / 100, sep, cost % 100);
}

/* ---- sound and blind support ---- */

int in_span(const char *span, int now)
{
    int a, b, c, d;
    if (sscanf(span, "%d:%d-%d:%d", &a, &b, &c, &d) != 4 || (a == c && b == d))
        return 1;
    a = a * 60 + b;
    c = c * 60 + d;
    return a < c ? now >= a && now < c : now >= a || now < c;
}

int sound_ok(void)
{
    struct dostime_t t;
    if (!sound_on || ui_scripted)
        return 0;
    _dos_gettime(&t);
    return in_span(cf.audio, t.hour * 60 + t.minute);
}

/* A screen reader follows the hardware cursor. */
void ui_row(int x, int y)
{
    if (!cf.blind)
        return;
    cursor_to(x, y);
    cursor_shape(1);
}

/* ---- the mouse, as a set of keys ---- */

unsigned mouse_key(void)
{
    static int there = -1, down;
    union REGS r;
    if (!cf.mouse)
        return 0;
    if (there < 0) {
        there = 0;
        if (_dos_getvect(0x33) != NULL) {
            r.x.ax = 0;
            int86(0x33, &r, &r);
            there = r.x.ax == 0xFFFF;
        }
    }
    if (!there)
        return 0;
    r.x.ax = 5;
    r.x.bx = 0;
    int86(0x33, &r, &r);
    if (r.x.bx != 0)
        return K_ENTER;
    r.x.ax = 5;
    r.x.bx = 1;
    int86(0x33, &r, &r);
    if (r.x.bx != 0)
        return K_ESC;
    r.x.ax = 0x0B;
    int86(0x33, &r, &r);
    down += (int)r.x.dx;
    if (down > 16 || down < -16) {
        r.x.ax = down > 0 ? K_DOWN : K_UP;
        down = 0;
        return r.x.ax;
    }
    return 0;
}

/* ---- while nothing happens ---- */

void slice(void)
{
#ifdef RETERM_WIN
    win_idle(uart_waiting() ? 1 : 10);
#else
    union REGS r;
    switch (cf.timeslice) {
    case 1:
        _asm { sti
               hlt }
        break;
    case 2: int86(0x28, &r, &r); break;
    case 3: r.x.ax = 0x1000; int86(0x15, &r, &r); break;
    case 4: r.x.ax = 0x1680; int86(0x2F, &r, &r); break;
    }
#endif
}

static unsigned long file_stamp(const char *path)
{
    struct find_t ff;
    if (_dos_findfirst(path, _A_NORMAL | _A_ARCH | _A_RDONLY, &ff) != 0)
        return 0;
    return (unsigned long)ff.wr_date << 16 | ff.wr_time;
}

/* The exit file: made or touched after the start, it ends RETERM. */
static void exit_file(void)
{
    static unsigned long first;
    static int known;
    unsigned long now;
    char path[90];
    int code = 0;
    FILE *f;

    if (!cf.exit_file[0])
        return;
    join_path(path, cf.sema_dir, cf.exit_file);
    now = file_stamp(path);
    if (!known) {
        known = 1;
        first = now;
        return;
    }
    if (now == first)
        return;
    if (now == 0) {
        first = 0;
        return;
    }
    if ((f = fopen(path, "r")) != NULL) {
        fscanf(f, "%d", &code);
        fclose(f);
    }
    leave(code & 255);
}

void idle_checks(void)
{
    static unsigned long at, disk_at, warned_for;
    static int n;
    struct diskfree_t d;

    slice();
    if (SINCE(at) < 18)
        return;
    at = TICKS;
    if (n++ % 3 == 0)        /* the first time only looks */
        exit_file();
    if (cf.min_disk > 0 && (disk_at == 0 || SINCE(disk_at) > 1092)) {
        disk_at = TICKS;
        if (_dos_getdiskfree(0, &d) == 0
            && (unsigned long)d.avail_clusters * d.sectors_per_cluster * d.bytes_per_sector < (unsigned long)cf.min_disk) {
            usage_note("Ended: too little disk space", "", "");
            leave(1);
        }
    }
    if (cf.online_warn > 0 && connected_to[0] && warned_for != online_since
        && SINCE(online_since) > cf.online_warn * 1092UL) {
        warned_for = online_since;
        note("You have been online for a long time");
        on_bell();
    }
    {
        static unsigned long asked_for;
        if (connected_to[0] && !in_modal && !ui_scripted && cost_limit() > 0 && asked_for != online_since
            && cost_now() > cost_limit()) {
            asked_for = online_since;
            if (ask_yes_no("This call costs more than the limit. Hang up?"))
                hang_up();
        }
    }
    if (cf.idle_secs > 0 && !connected_to[0] && !in_modal && SINCE(key_at) > cf.idle_secs * 182UL / 10) {
        usage_note("Ended: nothing happened for a long time", "", "");
        leave(0);
    }
}

/* ---- passwords ---- */

int lock_ok(int which)
{
    static const char *const what[CONF_LOCKS] = {
        "Configuration password", "Phonebook password", "Point system password", "File manager password",
        "Password to go on", "Communications password", "Security password", "Fax password", "Host mode password"
    };
    char s[16];
    int rc;
    if (!cf.lock[which][0])
        return 1;
    s[0] = 0;
    ui_hide = 1;
    rc = ask_text(what[which], s, sizeof s) && stricmp(s, cf.lock[which]) == 0;
    ui_hide = 0;
    if (!rc)
        note("Wrong password");
    return rc;
}

/* ---- running DOS programs ---- */

static int swapped_run(const char *program, const char *tail)
{
#ifdef RETERM_WIN
    return -1;                  /* nothing has to make room here */
#else
    swap_block far *b = swap_data();
    char t[130];
    int rc = -1, m, n = (int)strlen(tail);

    if (n > 126)
        n = 126;
    t[0] = (char)n;
    memcpy(t + 1, tail, n);
    t[n + 1] = 13;
    _fmemcpy(b->path, program, strlen(program) + 1);
    _fmemcpy(b->tail, t, n + 2);
    _fmemcpy(b->file, cf.swap_file, strlen(cf.swap_file) + 1);
    b->psp = _psp;
    uart_suspend(1);
    for (m = 2; m >= 1 && rc != 0; m--) {
        if (cf.swap_method != 1 && cf.swap_method != (m == 2 ? 2 : 3))
            continue;
        b->method = m;
        rc = swap_run();
    }
    uart_suspend(0);
    return rc;
#endif
}

/* Finds a program the way DOS would, for a start without COMMAND.COM. */
static int find_program(const char *name, char *path)
{
    char s[80];
    copy_field(s, name, sizeof s - 5);
    if (strchr(s, '.') == NULL)
        strcat(s, ".EXE");
    _searchenv(s, "PATH", path);
    return path[0] != 0;
}

int dos_run(const char *cmd, int flags)
{
    static char path[_MAX_PATH], tail[130];
    const char *shell = getenv("COMSPEC") != NULL ? getenv("COMSPEC") : "COMMAND.COM";
    char here[70];
    int rc = -1, away = 0, n, lines = flags >> 8, old = scr_lines;

    if (cmd != NULL && (flags & RUN_CD) && getcwd(here, sizeof here) != NULL) {
        copy_field(path, cmd, sizeof path);
        path[strcspn(path, " ")] = 0;
        if (strrchr(path, '\\') != NULL) {     /* go to where the program is */
            *strrchr(path, '\\') = 0;
            away = chdir(path[0] ? path : "\\") == 0;
        }
    }
    if (lines && lines != old)
        scr_change(lines);
    if (cmd == NULL) {
        if (cf.no_shell) {
            note("DOS is switched off in the security menu");
            return -1;
        }
        if (cf.shell_dir[0] && getcwd(here, sizeof here) != NULL) {
            char dir[41];
            strcpy(dir, cf.shell_dir);
            n = (int)strlen(dir);
            if (n > 3 && dir[n - 1] == '\\')
                dir[n - 1] = 0;
            away = chdir(dir) == 0;
        }
    }
    ui_outside(1);
#ifdef RETERM_WIN
    win_run_waits = (flags & RUN_WAIT) != 0;
    if (flags & RUN_LINE)       /* there one program at a time has the port */
        uart_suspend(1);
#endif
    if (cmd == NULL && cf.shell_info)
        puts("RETERM is waiting. Type EXIT to go back to it.");
    if (cf.swap_method != 0 && (cf.swap_shell || (flags & RUN_SWAP))) {
        strcpy(path, shell);
        tail[0] = 0;
        if (cmd != NULL && (flags & RUN_NOSHELL)) {
            n = (int)strcspn(cmd, " ");
            sprintf(tail, "%.*s", n, cmd);
            if (find_program(tail, path))
                sprintf(tail, "%.120s", cmd + n);
            else
                strcpy(path, shell);
        }
        if (cmd != NULL && strcmp(path, shell) == 0)
            sprintf(tail, "/C %.120s", cmd);
        rc = swapped_run(path, tail);
    }
    if (rc != 0) {
        if (cf.release_buf && cmd == NULL)
            term_scrollback(&tt, 0);
        _heapmin();             /* DOS can only use what the C library gives back */
        #ifdef RETERM_WIN
        rc = system(cmd);
#else
        rc = cmd != NULL ? system(cmd) : spawnl(P_WAIT, shell, shell, NULL);
#endif
        if (rc == -1 && cf.swap_method != 0 && !(cf.swap_shell || (flags & RUN_SWAP))) {
            strcpy(path, shell);        /* no room: move out of the way after all */
            tail[0] = 0;
            if (cmd != NULL)
                sprintf(tail, "/C %.120s", cmd);
            rc = swapped_run(path, tail);
        }
        if (rc == -1)
            note("DOS could not start it; is there enough memory?");
        if (tt.sb_cap == 0)
            term_scrollback(&tt, cf.sb_kb);
    }
#ifdef RETERM_WIN
    if (flags & RUN_LINE)
        uart_suspend(0);
#endif
#ifndef RETERM_WIN              /* there win_system keeps its window open */
    if (flags & RUN_WAIT) {
        puts("Press any key");
        _bios_keybrd(_KEYBRD_READ);
    }
#endif
    ui_outside(0);
    if (lines && lines != old)
        scr_change(old);
    if (away)
        chdir(here);
    dirty = 1;
    return rc;
}

/* ---- logins ----
 * A mini script such as !E!W!N!P runs a step at a time from the main loop:
 * !E escapes, !W wait for a name question, !N name, !F first name, !L last name,
 * !P wait and send the password, !Dn wait n seconds, !I no IEMSI, !S"script",
 * !n the character n. Anything else is sent as it stands. */

static char steps[41], heard[64];
static const char *step;
static unsigned long hold_from, hold_for, login_from;
static int escapes;

int login_busy(void) { return step != NULL; }

void login_start(const char *mini)
{
    int n = atoi(mini);
    if (n >= 1 && n <= CONF_MINIS)
        mini = cf.mini[n - 1];
    copy_field(steps, mini, sizeof steps);
    step = steps[0] ? steps : NULL;
    memset(heard, ' ', sizeof heard - 1);
    escapes = 0;
    login_from = hold_from = TICKS;
    hold_for = cf.script_delay * 182UL / 1000;
}

void login_feed(int c)
{
    if (step == NULL)
        return;
    memmove(heard, heard + 1, sizeof heard - 2);
    heard[sizeof heard - 2] = (char)(c < 32 ? ' ' : toupper(c));
}

static int asked(const char *list, int size, int count)
{
    char want[40], *p;
    int i;
    for (i = 0; i < count; i++) {
        copy_field(want, list + i * size, sizeof want);
        for (p = want; *p; p++)
            *p = (char)toupper(*p);
        if (want[0] && strstr(heard, want) != NULL) {
            memset(heard, ' ', sizeof heard - 1);
            return 1;
        }
    }
    return 0;
}

static void say_line(const char *s)
{
    uart_puts(s);
    uart_putc('\r');
}

void login_tick(void)
{
    char name[32], *sp;
    if (step == NULL || script_running)
        return;
    if (login_quit || !uart_is_open() || !connected_to[0] || SINCE(login_from) > cf.login_timeout * 182UL / 10) {
        step = NULL;
        return;
    }
    if (SINCE(hold_from) < hold_for)
        return;
    hold_for = 0;
    if (*step == 0) {
        step = NULL;
        return;
    }
    if (*step != '!') {
        uart_putc((unsigned char)*step++);
        return;
    }
    copy_field(name, login_name(0), sizeof name);
    sp = strrchr(name, ' ');
    switch (toupper(step[1])) {
    case 'D':
        hold_from = TICKS;
        hold_for = atoi(step + 2) * 182UL / 10;
        for (step += 2; isdigit((unsigned char)*step); step++)
            ;
        return;
    case 'E':
        if (escapes == 0)
            uart_puts("\r\r");
        else if (escapes % 2)
            uart_puts("\x1b\x1b");
        hold_from = TICKS;
        hold_for = 14;
        /* go on when the other end asks something, or after eight tries */
        if (++escapes > 8 || strchr(heard, '?') != NULL || strchr(heard, ':') != NULL) {
            step += 2;
            hold_for = 0;
        }
        return;
    case 'W':
        if (asked(cf.ask_name[0], sizeof cf.ask_name[0], CONF_NAMES))
            step += 2;
        return;
    case 'N': say_line(name); break;
    case 'F':
        if (sp != NULL)
            *sp = 0;
        say_line(name);
        break;
    case 'L': say_line(sp != NULL ? sp + 1 : name); break;
    case 'P':
        if (!asked(cf.ask_pass[0], sizeof cf.ask_pass[0], CONF_NAMES))
            return;
        say_line(login_name(1));
        break;
    case 'I': iemsi_enabled = 0; break;
    case 'S': {
        char s[40], *q;
        copy_field(s, step + 2, sizeof s);
        step = NULL;
        sp = s[0] == '"' ? s + 1 : s;
        if ((q = strchr(sp, '"')) != NULL)
            *q = 0;
        if ((q = strchr(sp, ' ')) != NULL)
            *q++ = 0;
        run_script(sp, q != NULL ? q : "");
        return;
    }
    default:
        if (isdigit((unsigned char)step[1])) {
            uart_putc((unsigned char)atoi(step + 1));
            for (step++; isdigit((unsigned char)*step); step++)
                ;
            return;
        }
        uart_putc('!');
        step++;
        return;
    }
    step += 2;
}
