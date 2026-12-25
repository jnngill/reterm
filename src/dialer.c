/* The AutoDialer. */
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
#ifdef RETERM_WIN
#include "win.h"
#endif

enum { DIAL_FAILED, DIAL_CONNECTED, DIAL_STOPPED, DIAL_NEXT, DIAL_UNTAG };

static struct {
    entry_t *e;
    const char *next;
    struct dosdate_t day, try_day;
    struct dostime_t time, try_time;
    int tagged, tries;
    unsigned long until;        /* ticks this wait lasts in all */
    unsigned long began;
    int waiting;                /* between calls */
    char last[50];
} dl;


static void dialer_date(int y, const struct dosdate_t *d, const struct dostime_t *t)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char s[30];
    sprintf(s, "%2d.%.3s.%04d %02d:%02d:%02d", d->day, months + (d->month - 1) % 12 * 3, d->year,
            t->hour, t->minute, t->second);
    vstr(17, y, s, A_HOT);
}

void dialer_draw(void)
{
    static const char *const labels[14] = {
        "Dial start", "Attempt", NULL, "System", "Username", "Phone", "Comment 1", "Comment 2", "Password",
        "", "", "", "Last attempt", "Next system"
    };
    char s[90];
    int i, row;
    long left = ((long)dl.until - (long)SINCE(dl.began)) * 10 / 182;

    if (cf.quick_bar) {         /* the terminal stays in sight */
        vfill(0, 0, COLS, 1, ' ', A_BAR);
        sprintf(s, " %s %.30s   try %d   %ld seconds", dl.waiting ? "Waiting to dial" : "Dialing", dl.e->name,
                dl.tries, left > 0 ? left : 0L);
        vstr(0, 0, s, A_BAR);
        vstr(COLS - 24, 0, "Space next   Esc cancel", A_BAR);
        return;
    }

    vframe(0, 1, COLS, 23, NULL, "AutoDialer");
    vput(15, 1, 0xD1, A_FRAME);
    for (i = 0; i < 14; i++) {
        vput(15, 2 + i, 0xB3, A_FRAME);
        if (labels[i] != NULL)
            vstr(2, 2 + i, labels[i], A_BOX);
    }
    for (i = 1; i < COLS - 1; i++) {
        vput(i, 4, 0xC4, A_FRAME);
        vput(i, 16, 0xC4, A_FRAME);
        vput(i, 18, 0xC4, A_FRAME);
    }
    for (i = 4; i <= 18; i += i == 4 ? 12 : 2) {
        vput(0, i, 0xC3, A_FRAME);
        vput(COLS - 1, i, 0xB4, A_FRAME);
    }
    vput(15, 4, 0xC5, A_FRAME);
    vput(15, 16, 0xC1, A_FRAME);
    frame_title(1, 23, "Alt-J DOS");
    frame_title(70, 23, "Modem");

    dialer_date(2, &dl.day, &dl.time);
    dialer_date(3, &dl.try_day, &dl.try_time);
    vstr(42, 2, "Entries tagged", A_BOX);
    sprintf(s, "%d", dl.tagged);
    vstr(59, 2, s, A_HOT);
    vstr(42, 3, "Try #", A_BOX);
    sprintf(s, "%d", dl.tries);
    vstr(47, 3, s, A_HOT);
    vstr(53, 3, dl.waiting ? "Waiting" : "Aborting in", A_BOX);
    sprintf(s, "%4ld", left > 0 ? left : 0L);
    vstr(65, 3, s, A_HEAD);
    vstr(70, 3, "seconds", A_BOX);
    vstr(17, 5, dl.e->name, A_HOT);
    vstr(17, 6, dl.e->user[0] ? dl.e->user : cf.user[cf.active_user], A_HOT);
    vstr(17, 7, cf.private_dial ? "(private)" : dl.e->number, A_HOT);
    vstr(17, 8, dl.e->comment[0], A_HOT);
    vstr(17, 9, dl.e->comment[1], A_HOT);
    if (dl.e->pass[0]) {
        if (cf.hide_pw)
            vfill(17, 10, (int)strlen(dl.e->pass), 1, '.', A_HOT);
        else
            vstr(17, 10, dl.e->pass, A_HOT);
    } else {
        vstr(17, 10, "Default user password", A_HOT);
        if (cf.pass[cf.active_user][0])
            vstr(39, 10, cf.hide_pw ? "(......)" : cf.pass[cf.active_user], A_HOT);
    }
    vstr(17, 11, "Connects                  Minimum/Last Baud", A_BOX);
    sprintf(s, "%5u", dl.e->connects);
    vstr(33, 11, s, A_HOT);
    sprintf(s, "%s %ld", dl.e->baud, dl.e->bps);
    vstr(64, 11, s, A_HOT);
    vstr(17, 12, "Download kb               Upload kb", A_BOX);
    sprintf(s, "%lu", dl.e->down);
    vstr(33, 12, s, A_HOT);
    sprintf(s, "%lu", dl.e->up);
    vstr(54, 12, s, A_HOT);
    vstr(17, 13, "Time used                 Costs", A_BOX);
    sprintf(s, "%3ld:%02ld:%02ld", dl.e->secs / 3600, dl.e->secs / 60 % 60, dl.e->secs % 60);
    vstr(29, 13, s, A_HOT);
    sprintf(s, "%-3.3s%8ld,%02ld0", cf.currency, dl.e->cost / 100, dl.e->cost % 100);
    vstr(54, 13, s, A_HOT);
    vstr(17, 14, dl.last, A_HOT);
    vstr(17, 15, dl.next, A_HOT);
    vhot(2, 17, "~A~dd 15  ~U~ntag  ~E~dit  ~R~etry  ~Space~=cycle  ~Return~=abort  ~ESC~=hangup/abort", A_BOX, A_HEAD);

    /* the last lines of the terminal show what the modem says */
    row = tt.y > 3 ? tt.y - 3 : 0;
    for (i = 0; i < 4; i++, row++) {
        int x;
        for (x = 0; x < 77 && row < ROWS; x++)
            vput(2 + x, 19 + i, CELL_CH(shadow[row * COLS + x]), A_HOT);
    }
}

/* A number as the modem gets it: without your own country code, and with the
 * prefix for calls abroad in place of a plus. */
void phone_number(char *out, const char *in)
{
    int n = (int)strlen(cf.country);
#ifdef RETERM_WIN
    if (strnicmp(in, "modem:", 6) == 0)     /* a modem that takes addresses */
        in += 6;
#endif
    if (n > 0 && strncmp(in, cf.country, n) == 0 && in[n] == '-')
        in += n + 1;
    out[0] = 0;
    if (*in == '+') {
        strcpy(out, cf.intl);
        in++;
    }
    strcat(out, in);
}

/* Waits out dl.until while showing the window. Returns -1 when time is up. */
static int dialer_key(int *got)
{
    unsigned k = read_key_bios(got);
    if (!*got)
        return DIAL_FAILED;
    if (k == ALT_J << 8) {
        dos_shell();
        *got = 0;
        return DIAL_FAILED;
    }
    switch (toupper(k & 0xFF)) {
    case 'A': case '+': dl.until += 15 * 18; break;
    case 'U': return DIAL_UNTAG;
    case 'E': {
        int i;
        entry_t old = *dl.e;
        if (entry_form(dl.e, "Edit system"))
            for (i = 0; i < book_n; i++)
                if (strcmp(book[i].name, old.name) == 0 && strcmp(book[i].number, old.number) == 0) {
                    dl.e->tagged = book[i].tagged;
                    book[i] = *dl.e;
                    book_store();
                    break;
                }
        dirty = 1;
        break;
    }
    case 'R': return DIAL_FAILED;
    case ' ': return DIAL_NEXT;
    case 13:
    case 27:
        if (!dl.waiting && (toupper(k & 0xFF) == 13) == cf.return_aborts) {
            uart_dtr(0);
            wait_ticks(9);
            uart_dtr(1);
        }
        return DIAL_STOPPED;
    }
    *got = 0;
    return DIAL_FAILED;
}

static unsigned long dial_began;

static void dial_connected(entry_t *e)
{
    int i;
    char s[60], c[20];
    copy_field(connected_to, e->name, sizeof connected_to);
    online_since = TICKS;
    last_entry = e;
    carrier_seen = login_quit = 0;
    left_page = cf.left_on;
    right_page = cf.right_on;
    num_lock(1);
    call_stats(1, 0, 0);
    if (e->kbd[0])
        kbd_load(e->kbd);
    if (e->xlt[0])
        xlat_load(e->xlt);
    if (e->dlpath[0])
        copy_field(dl_path, e->dlpath, sizeof dl_path);
    usage_note("Connected to %s (%s)", e->name, e->number);
    cost_rate(e->number, NULL);
    cost_begin(dial_began);
    strcpy(s, "Connected");
    if (cf.cost_connect && cost_units() > 0) {
        cost_text(c, cost_units());
        sprintf(s, "Connected, %s %s a minute", cf.currency, c);
    }
    note(s);
    if (cf.auto_cap && e->capture[0] && capture == NULL)
        capture_open(e->capture);
    if (cf.use_snd && sound_ok() && snd_play("CONNECT.SND"))
        ;
    else if (cf.connect_alarm && sound_ok())
        for (i = 0; i < 3; i++) {
            sound(880);
            delay(60);
            sound(1320);
            delay(60);
            nosound();
        }
    if (cf.connect_alarm && cf.deaf)
        flash();
    if (cf.big_connect && !ui_scripted)
        big_connect();
}

#ifdef RETERM_WIN
static void net_over(void)
{
    uart_close();
    if (cfg_port == TELNET_PORT)
        open_port();
}

/* An address instead of a phone number: no modem comes into it. */
static int dial_net(entry_t *e)
{
    int got = 0, rc = DIAL_FAILED, s;

    connected_to[0] = 0;
    dl.waiting = 0;
    dl.began = dial_began = TICKS;
    dl.until = cf.dial_time * 18UL;
    connect_bps = 0;
    if (!net_begin(e->number, e->user, e->pass, tt.emu)) {
        note("That address is not complete");
        strcpy(dl.last, "That address is not complete");
        return DIAL_STOPPED;
    }
    for (;;) {
        s = net_step();
        present();
        if (s > 0) {
            dial_connected(e);
            return DIAL_CONNECTED;
        }
        if (s < 0) {
            copy_field(dl.last, net_problem(), sizeof dl.last);
            note(dl.last);
            net_over();
            return s == -2 ? DIAL_STOPPED : DIAL_FAILED;
        }
        if (net_asked)          /* the time somebody takes to answer does not count */
            dl.began = TICKS;
        rc = dialer_key(&got);
        if (got || SINCE(dl.began) >= dl.until)
            break;
        win_idle(20);
    }
    net_over();
    strcpy(dl.last, got ? "Dial aborted" : "No answer");
    note(dl.last);
    return got ? rc : DIAL_FAILED;
}
#endif

#ifdef RETERM_WIN
#define BOOT_TICKS (20 * 18UL)

/* The port as it is, when it is right for this call and no other call is on it: opening
 * it again moves DTR, and many a modem on USB or Wi-Fi restarts at that. */
static int port_kept(void)
{
    int bits, stop;
    char parity;
    return !connected_to[0] && !uart_carrier() && parse_line(cfg_line, &bits, &parity, &stop)
        && uart_keep(cfg_port, (unsigned long)cfg_baud, bits, parity, stop);
}

/* Such a modem hears nothing for some seconds, so ask until it answers. 0 for Esc. */
static int modem_awake(void)
{
    static int silent;          /* one that never says OK is waited for only once */
    unsigned long start = TICKS, asked = TICKS;
    if (silent || modem_ok || uart_dtr_age() > 20000UL)
        return 1;
    note("Waiting for the modem");
    while (!modem_ok) {
        if (SINCE(start) > BOOT_TICKS) {
            silent = 1;
            return 1;
        }
        if (SINCE(asked) > 3 * 18) {
            asked = TICKS;
            send_modem(cf.init);
        }
        if (!wait_ticks(2))
            return 0;
    }
    return wait_ticks(18);      /* the answers to what was asked before */
}
#endif

static int dial_once(entry_t *e)
{
    int i, got, rc = DIAL_FAILED;
    char number[NUMBER_SIZE + 8];

    cfg_port = port_number(e->port);
    cfg_baud = atol(e->baud);
    copy_field(cfg_line, e->line, sizeof cfg_line);
    for (i = 0; i < EMU_COUNT; i++)
        if (stricmp(e->emu, term_emu_names[i]) == 0)
            tt.emu = i;
#ifdef RETERM_WIN
    if (net_address(e->number))
        return dial_net(e);
    if (!port_kept())
#endif
    if (!open_port())
        return DIAL_STOPPED;

    connected_to[0] = 0;
    dl.waiting = 0;
    dl.began = TICKS;
    dl.until = cf.dial_time * 18UL;
    modem_ok = 0;
    send_modem(cf.init);
    if (!wait_ticks(18))
        return DIAL_STOPPED;
#ifdef RETERM_WIN
    if (!modem_awake())
        return DIAL_STOPPED;
    net_terminal();
#endif
    send_modem(cf.prefix);
    dial_began = TICKS;
    phone_number(number, e->number);
    uart_puts(number);
    memset(match_tail, ' ', sizeof match_tail - 1);
    modem_event = 0;
    send_modem(cf.suffix);
    if (!dialer_up)
        note("Dialing, Esc aborts");
    dl.waiting = 0;
    dl.began = TICKS;
    dl.until = cf.dial_time * 18UL;
    dialing = 1;
    while (SINCE(dl.began) < dl.until) {
        pump();
        present();
        if (modem_event == 1) {
            dialing = 0;
            dial_connected(e);
            connect_noted();
            return DIAL_CONNECTED;
        }
        if (modem_event == 2) {
            dialing = 0;
            note("No connection");
            strcpy(dl.last, "No connection");
            return DIAL_FAILED;
        }
        rc = dialer_key(&got);
        if (got)
            break;
    }
    dialing = 0;
    send_modem(cf.cancel);
    strcpy(dl.last, rc == DIAL_FAILED ? "No answer" : "Dial aborted");
    note(dl.last);
    return rc;
}

/* For scripts and the keyboard map: one try, no window. */
int dial(entry_t *e)
{
    dl.e = e;
    return dial_once(e) == DIAL_CONNECTED;
}

/* Waits between calls. 1 when it may go on. */
static int dialer_pause(int seconds)
{
    int got, rc;
    dl.waiting = 1;
    dl.began = TICKS;
    dl.until = seconds * 18UL;
    while (SINCE(dl.began) < dl.until) {
        pump();
        present();
        rc = dialer_key(&got);
        if (got)
            return rc != DIAL_STOPPED;
    }
    return 1;
}


/* Dials one system, or every tagged one in turn, until a call gets through. */
void dial_list(entry_t *only)
{
    static entry_t chosen;
    int i, j, rc = DIAL_FAILED, back = 0;

    memset(&dl, 0, sizeof dl);
    _dos_getdate(&dl.day);
    _dos_gettime(&dl.time);
    dl.next = "";
    open_modal();
    dialer_cells = (cell_t far *)_fmalloc(SCREEN_BYTES);
    if (dialer_cells != NULL)
        _fmemcpy(dialer_cells, vid, SCREEN_BYTES);
    dialer_up = 1;
    for (;;) {
        for (i = 0; i < (only != NULL ? 1 : book_n); i++) {
            if (only == NULL && !book[i].tagged)
                continue;
            chosen = only != NULL ? *only : book[i];
            dl.e = &chosen;
            if (chosen.hours[0] && !ui_scripted) {
                struct dostime_t t;
                _dos_gettime(&t);
                if (!in_span(chosen.hours, t.hour * 60 + t.minute) && !ask_yes_no("This system is closed now. Call it anyway?")) {
                    book[i].tagged = only == NULL ? 0 : book[i].tagged;
                    rc = DIAL_UNTAG;
                    continue;
                }
            }
            dl.tagged = only != NULL;
            dl.next = "";
            for (j = 0; only == NULL && j < book_n; j++)
                dl.tagged += book[j].tagged;
            for (j = i + 1; only == NULL && j < book_n; j++)
                if (book[j].tagged) {
                    dl.next = book[j].name;
                    break;
                }
            dl.tries++;
            _dos_getdate(&dl.try_day);
            _dos_gettime(&dl.try_time);
            dirty = 1;
            rc = dial_once(&chosen);
            if (rc == DIAL_UNTAG && only == NULL)
                book[i].tagged = 0;
            if (rc == DIAL_CONNECTED || rc == DIAL_STOPPED)
                break;
            if (rc == DIAL_FAILED && dl.next[0] && !dialer_pause(cf.redial_delay)) {
                rc = DIAL_STOPPED;
                break;
            }
        }
        if (rc == DIAL_CONNECTED || rc == DIAL_STOPPED)
            break;
        for (i = 0; only == NULL && i < book_n && !book[i].tagged; i++)
            ;
        if (ui_scripted || (only == NULL && i == book_n))
            break;
        if (cf.jump_back) {
            back = 1;
            break;
        }
        if (!dialer_pause(cf.redial_pause)) {
            note("Dial aborted");
            break;
        }
    }
    dialer_up = 0;
    login_quit = 0;
    if (dialer_cells != NULL)
        _ffree(dialer_cells);
    dialer_cells = NULL;
    close_modal();
    if (rc == DIAL_CONNECTED) {
        if (only == NULL)
            for (i = 0; i < book_n; i++)
                if (cf.auto_untag && strcmp(book[i].name, chosen.name) == 0)
                    book[i].tagged = 0;
        if (chosen.script[0] == '!' || isdigit((unsigned char)chosen.script[0]))
            login_start(chosen.script);
        else if (chosen.script[0])
            run_script(chosen.script, "");
    } else if (back) {
        phonebook();
    }
}
