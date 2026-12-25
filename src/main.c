/* RETERM: a DOS terminal in the style of Terminate 5. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <io.h>
#include <fcntl.h>
#include <conio.h>
#include <i86.h>
#include "ticks.h"
#include <i86.h>
#include <bios.h>
#include <malloc.h>
#include <signal.h>
#include "term.h"
#include "uart.h"
#include "xfer.h"
#include "script.h"
#include "ui.h"
#include "fm.h"
#include "host.h"
#include "mail.h"
#include "extra.h"
#include "sysinfo.h"
#include "config.h"
#include "misc.h"
#include "app.h"
#include "more.h"
#ifdef RETERM_WIN
#include "win.h"
#endif





entry_t book[MAX_ENTRIES];
int book_n;
const char book_file[] = "RETERM.FON";

cell_t far *vid;
int scr_lines = 25;
static cell_t far *hw_vid;      /* the screen itself, when drawing goes through the BIOS */
static cell_t far *hw_seen;     /* what was last sent there */
static char zsig[15];           /* the Zmodem signature, when it is not the usual one */
static int sigs;                /* external protocols that start by themselves */
cell_t far *shadow;
cell_t far *saved_screen;
term_t tt;

int in_modal, dirty = 1, local_echo;
static int show_cursor = 1;
FILE *capture;
char status_note[50];
unsigned long note_until, online_since;
char connected_to[31];
char match_tail[16] = "               ";    /* never holds a zero: strstr would stop there */
int  modem_event;        /* 1 connected, 2 failed */
int  dialing;
int  auto_enabled = 1;
int  pause_on, doorway_on, status_on = 1, chat_on, music_on;
static unsigned long pause_last;
int  iemsi_enabled = 1;
int  ui_hide;
int  iemsi_pending, isi_reading;
int  login_quit;         /* Alt-Q: leave the rest of this login to the user */
int  ring_pending, carrier_seen;
int  left_page, right_page, held_keys;
unsigned long key_at;    /* when a key was last pressed */
static unsigned char last_chars[40];
cell_t far *dialer_cells;
int  dialer_up;          /* the AutoDialer window is on the screen */
int  auto_pending;       /* 1 download, 2 upload */
static int  wait_for_xfer;      /* /KEYS code FFFF: hold until a transfer ends */
static int  xfers_done;
char dl_path[60] = ".";
static unsigned long xfer_began;
void (*ui_idle)(void);
int ui_scripted;
int  script_running;
static int  host_eof_holds;   /* /KEYS running out must not end a call */
static int  auto_saved;
static int  have_peek;
static unsigned peek_key;
entry_t *last_entry;
char script_name[60];
static char script_args[80];

const unsigned char ui_col_default[UI_COLORS] = {
    0x17, 0x1F, 0x07, 0x0B, 0x1E, 0x0E, 0x03, 0x71, 0x0F, 0x08
};
unsigned char ui_col[UI_COLORS] = {
    0x17, 0x1F, 0x07, 0x0B, 0x1E, 0x0E, 0x03, 0x71, 0x0F, 0x08
};

FILE *replay;
FILE *keyscript;
const char *dump_path;

/* ---- video ---- */

void cursor_to(int x, int y)
{
    union REGS r;
    r.h.ah = 2; r.h.bh = 0; r.h.dh = (unsigned char)y; r.h.dl = (unsigned char)x;
    int86(0x10, &r, &r);
}

void cursor_shape(int on)
{
    union REGS r;
    r.h.ah = 1;
    r.h.ch = on ? 6 : 0x20;
    r.h.cl = 7;
    int86(0x10, &r, &r);
}

/* Another character for those that a code page or a printer lacks. */
static unsigned char glyph(unsigned char c)
{
    static const unsigned char mixed[] = "\xB5\xB6\xB7\xB8\xBD\xBE\xC6\xC7\xCF\xD0\xD1\xD2\xD3\xD4\xD5\xD6\xD7\xD8\xDD\xDE";
    static const unsigned char plain[] = "\xB9\xB9\xBB\xBB\xBC\xBC\xCC\xCC\xCA\xCA\xCB\xCB\xC8\xC8\xC9\xC9\xCE\xCE\xDB\xDB";
    const char *p;
    if (!cf.low_ascii) {
        p = strchr((const char *)mixed, c);
        return p != NULL ? plain[p - (const char *)mixed] : c;
    }
    if (c == 0xB3 || c == 0xBA)
        return '|';
    if (c == 0xC4 || c == 0xCD)
        return c == 0xC4 ? '-' : '=';
    if (c > 0xB3 && c < 0xDB)
        return '+';
    if (c >= 0xDB && c <= 0xDF)
        return '#';
    if (c >= 0xB0 && c <= 0xB2)
        return c == 0xB2 ? '#' : ':';
    return c == 0xFE ? '*' : c == 0xFA ? '.' : c == 0x10 ? '>' : '?';
}

void vput(int x, int y, unsigned char ch, unsigned char attr)
{
    if ((cf.low_ascii || cf.cp850) && (ch > 127 || ch == 0x10))
        ch = glyph(ch);
    vid[y * COLS + x] = MK_CELL(ch, attr);
}

static void put_bios(unsigned i, cell_t c)
{
    union REGS r;
    r.h.ah = 2; r.h.bh = 0; r.h.dh = (unsigned char)(i / COLS); r.h.dl = (unsigned char)(i % COLS);
    int86(0x10, &r, &r);
    r.h.ah = 9; r.h.al = CELL_CH(c); r.h.bh = 0; r.h.bl = CELL_ATTR(c); r.x.cx = 1;
    int86(0x10, &r, &r);
}

/* Sends what changed. Only for the BIOS and for CGA cards that make snow. */
void ui_flush(void)
{
    unsigned i, n = COLS * scr_lines, at;
    union REGS r;
    if (hw_vid == NULL)
        return;
    r.h.ah = 3; r.h.bh = 0;
    int86(0x10, &r, &r);
    at = r.x.dx;
    for (i = 0; i < n; i++)
        if (vid[i] != hw_seen[i]) {
            hw_seen[i] = vid[i];
            if (cf.indirect) {
                put_bios(i, vid[i]);
            } else {
                _disable();
                while (inp(0x3DA) & 1)
                    ;
                while (!(inp(0x3DA) & 1))
                    ;
                hw_vid[i] = vid[i];
                _enable();
            }
        }
    r.h.ah = 2; r.h.bh = 0; r.x.dx = at;
    int86(0x10, &r, &r);
}

static void hw_forget(void)
{
    if (hw_seen != NULL)
        _fmemset(hw_seen, 0xFF, SCREEN_BYTES);
}

void vstr(int x, int y, const char *s, unsigned char attr)
{
    while (*s && x < COLS)
        vput(x++, y, (unsigned char)*s++, attr);
}

void vfill(int x, int y, int w, int h, unsigned char ch, unsigned char attr)
{
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            vput(x + i, y + j, ch, attr);
}

void frame_title(int x, int y, const char *s)
{
    int n = (int)strlen(s);
    vput(x, y, 0xB5, A_FRAME);
    vput(x + 1, y, ' ', A_TITLE);
    vstr(x + 2, y, s, A_TITLE);
    vput(x + 2 + n, y, ' ', A_TITLE);
    vput(x + 3 + n, y, 0xC6, A_FRAME);
}

/* The window Terminate uses for menus: double top and bottom, single sides. */
void vframe(int x, int y, int w, int h, const char *left, const char *right)
{
    int i;
    if (ui_opening) {           /* the first drawing of a new window */
        ui_opening = 0;
        if ((cf.win_sound || cf.blind) && sound_ok()) {
            sound(900);
            delay(8);
            nosound();
        }
        for (i = 1; cf.explode && !ui_scripted && i < 4; i++) {
            int w1 = w * i / 4, h1 = h * i / 4;
            vfill(x + (w - w1) / 2, y + (h - h1) / 2, w1, h1, 0xB0, A_FRAME);
            ui_flush();
            delay(18);
        }
    }
    vfill(x, y, w, h, ' ', A_BOX);
    for (i = 1; i < w - 1; i++) {
        vput(x + i, y, 0xCD, A_FRAME);
        vput(x + i, y + h - 1, 0xCD, A_FRAME);
    }
    for (i = 1; i < h - 1; i++) {
        vput(x, y + i, 0xB3, A_FRAME);
        vput(x + w - 1, y + i, 0xB3, A_FRAME);
    }
    vput(x, y, 0xD5, A_FRAME);
    vput(x + w - 1, y, 0xB8, A_FRAME);
    vput(x, y + h - 1, 0xD4, A_FRAME);
    vput(x + w - 1, y + h - 1, 0xBE, A_FRAME);
    if (left != NULL)
        frame_title(x + 1, y, left);
    if (right != NULL)
        frame_title(x + w - 5 - (int)strlen(right), y, right);
}

/* Dims what lies to the right of and below a window, keeping its characters. */
void vshadow(int x, int y, int w, int h)
{
    int i;
    cell_t far *c;
    for (i = y + 1; i <= y + h && i < 25 && x + w < COLS; i++) {
        c = &vid[i * COLS + x + w];
        *c = MK_CELL(CELL_CH(*c), A_SHADOW);
    }
    for (i = x + 2; i <= x + w && i < COLS && y + h < 25; i++) {
        c = &vid[(y + h) * COLS + i];
        *c = MK_CELL(CELL_CH(*c), A_SHADOW);
    }
}

void vbox(int x, int y, int w, int h, const char *title)
{
    int i;
    if (title != NULL) {
        vframe(x, y, w, h, NULL, title);
    } else {        /* a plain message has Terminate's all-double frame */
        vfill(x, y, w, h, ' ', A_BOX);
        for (i = 1; i < w - 1; i++) {
            vput(x + i, y, 0xCD, A_FRAME);
            vput(x + i, y + h - 1, 0xCD, A_FRAME);
        }
        for (i = 1; i < h - 1; i++) {
            vput(x, y + i, 0xBA, A_FRAME);
            vput(x + w - 1, y + i, 0xBA, A_FRAME);
        }
        vput(x, y, 0xC9, A_FRAME);
        vput(x + w - 1, y, 0xBB, A_FRAME);
        vput(x, y + h - 1, 0xC8, A_FRAME);
        vput(x + w - 1, y + h - 1, 0xBC, A_FRAME);
    }
    vshadow(x, y, w, h);
}

/* Text with '~' switching between the plain and highlighted colours. */
void vhot(int x, int y, const char *s, unsigned char attr, unsigned char hot)
{
    int on = 0;
    for (; *s; s++) {
        if (*s == '~')
            on = !on;
        else
            vput(x++, y, (unsigned char)*s, on ? hot : attr);
    }
}

void note(const char *s)
{
    strncpy(status_note, s, sizeof status_note - 1);
    status_note[sizeof status_note - 1] = 0;
    note_until = TICKS + cf.note_time * 182UL / 100;
    dirty = 1;
}

/* The keys within reach while Ctrl, Alt, or Ctrl and Shift are held down. */
static int draw_held_keys(void)
{
    char s[16];
    const char *t;
    int i;

    if (held_keys == 8 && cf.show_alt) {
        vhot(1, ROWS, "~F1~\xFA< ~F2~\xFA> ~F3~\xFAPause ~F4~\xFAIEMSI ~F5~\xFATag ~F6~\xFATagMenu ~F7~\xFAPoint "
             "~F8~\xFAHost ~F9~\xFAHisto ~F10~\xFA" "CD", A_STATUS, A_STAT_HI);
        return 1;
    }
    if (!(held_keys == 4 && cf.show_ctrl) && !(held_keys == 6 && cf.show_cs))
        return 0;
    for (i = 0; i < 10; i++) {
        if (held_keys == 6)
            t = cf.ext_name[i];
        else if ((t = kbd_lookup((0x5E + i) << 8)) == NULL)
            t = "";
        sprintf(s, "F%d", (i + 1) % 10);
        vstr(1 + i * 8, ROWS, s, A_STAT_HI);
        sprintf(s, "\xFA%.4s", t);
        for (t = s; *t; t++)
            vput(3 + i * 8 + (int)(t - s), ROWS, (unsigned char)(*t < 32 && *t > 0 ? 0xFA : *t), A_STATUS);
    }
    return 1;
}

void draw_status(void)
{
    char buf[COLS + 100], left[60], right[40], dev[30];
    int online = uart_is_open() && connected_to[0];
    unsigned long secs = online ? SINCE(online_since) * 10 / 182 : 0;
    long cost;
    struct dostime_t now;

    vfill(0, ROWS, COLS, 1, ' ', A_STATUS);
    if (status_note[0] && note_until - TICKS <= 364UL) {
        vput(1, ROWS, 0x10, A_TITLE);
        vstr(3, ROWS, status_note, A_TITLE);
        return;
    }
    status_note[0] = 0;
    if (held_keys && draw_held_keys())
        return;

#ifdef RETERM_WIN
    if (uart_net())
        sprintf(dev, "%s", uart_net_name());
    else
#endif
    sprintf(dev, "%s %s", port_device(cfg_port), cfg_line);
    switch (left_page) {
    case SL_LIGHTS: {
        unsigned l = uart_lights();
        sprintf(left, "%s%s %s %s%s %s%s%s", l & UL_DSR ? "DSR" : "dsr", l & UL_DTR ? "DTR" : "dtr",
                l & UL_CD ? "CD" : "cd", l & UL_SD ? "SD" : "sd", l & UL_RD ? "RD" : "rd",
                l & UL_CTS ? "CTS" : "cts", l & UL_RTS ? "RTS" : "rts", l & UL_RI ? "RI" : "ri");
        break;
    }
    case SL_NAME:
        sprintf(left, " %-22.22s", connected_to[0] ? connected_to : dev);
        break;
    case SL_DEVICE:
        sprintf(left, " %-22.22s", dev);
        break;
    default:
        sprintf(left, " Alt-Z Help \xB3 %-9.9s", replay != NULL ? "Replay" : "RETERM");
    }
    switch (right_page) {
    case SR_ONLINE:
        if (online)
            sprintf(right, "Online %02lu:%02lu", secs / 60, secs % 60);
        else
            strcpy(right, " Offline");
        break;
    case SR_ONLINE_H:
        if (online)
            sprintf(right, "Online %02lu:%02lu", secs / 3600, secs / 60 % 60);
        else
            strcpy(right, " Offline");
        break;
    case SR_COST:
    case SR_COST2:
        cost = cost_now();
        if (right_page == SR_COST2 && cf.cost_rate2 > 0)
            cost = (long)((double)cost * cf.cost_rate2 / 1000);
        sprintf(right, "%-3.3s%6ld%c%02ld0", right_page == SR_COST2 ? cf.currency2 : cf.currency, cost / 100,
                cf.separators[1] ? cf.separators[1] : ',', cost % 100);
        break;
    case SR_CURSOR:
        sprintf(right, " x=%3d  y=%3d", tt.x + 1, tt.y + 1);
        break;
    default:
        _dos_gettime(&now);
        strcpy(right, "Time ");
        time_text(right + 5, now.hour, now.minute, now.second);
    }
    sprintf(buf + COLS + 60, "%s: %ld\xFA%s", port_name(cfg_port),
            cf.baud_status && online && connect_bps > 0 ? connect_bps : cfg_baud, cfg_line);
#ifdef RETERM_WIN
    if (uart_net())
        sprintf(buf + COLS + 60, "%-15s", uart_net_name());
#endif
    sprintf(buf, "%-24.24s\xB3 %.25s \xB3 %-11.11s \xB3%c%c%c%c\xB3%s", left,
            buf + COLS + 60, term_emu_names[tt.emu],
            usage_on ? 'L' : ' ', capture != NULL ? 'C' : ' ', local_echo ? 'E' : ' ',
            tt.add_lf ? 'F' : ' ', right);
    vstr(0, ROWS, buf, A_STATUS);
}

void present(void)
{
    static unsigned long clock_at;
    int held = *(volatile unsigned char far *)MK_FP(0x40, 0x17) & 15;
    if (held & 3)               /* either shift key will do */
        held = (held & ~3) | 2;
    if (held != held_keys) {
        held_keys = held;
        dirty = 1;
    }
    if (SINCE(clock_at) >= 18) {    /* the status line carries a clock */
        clock_at = TICKS;
        dirty = 1;
    }
    if (!dirty) {
        ui_flush();
        return;
    }
    if (dialer_up) {        /* drawn out of sight first, so that it does not flicker */
        cell_t far *screen = vid;
        if (dialer_cells != NULL)
            vid = dialer_cells;
        dialer_draw();
        draw_status();
        vid = screen;
        if (dialer_cells != NULL)
            _fmemcpy(vid, dialer_cells, SCREEN_BYTES);
        ui_flush();
        dirty = 0;
        return;
    }
    _fmemcpy(vid, shadow, TERM_BYTES);
    if (!script_running && status_on)
        draw_status();
    else if (!script_running)
        vfill(0, ROWS, COLS, 1, ' ', 7);
    ui_flush();
    cursor_to(tt.x, tt.y);
    cursor_shape(tt.cursor_on && show_cursor);
    dirty = 0;
}

void open_modal(void)
{
    ui_opening = 1;
    if (in_modal++ == 0) {
        _fmemcpy(saved_screen, vid, SCREEN_BYTES);
        cursor_shape(0);
    }
}

void close_modal(void)
{
    if (--in_modal == 0) {
        _fmemcpy(vid, saved_screen, SCREEN_BYTES);
        dirty = 1;
    }
}

/* ---- data flow ---- */

/* 1 when the tail of what came in holds one of the words in a comma list. */
int tail_has(const char *list)
{
    char word[16];
    int n = 0;
    for (;; list++) {
        if (*list == ',' || *list == 0) {
            word[n] = 0;
            if (n > 0 && strstr(match_tail, word) != NULL)
                return 1;
            n = 0;
            if (*list == 0)
                return 0;
        } else if (n < 14) {
            word[n++] = *list;
        }
    }
}

static int conn_at = -1;        /* where the CONNECT line is being kept */

static int conn_ended;          /* that line is complete, but the call not noted yet */
int modem_ok;                   /* the modem has said OK */

/* The modem has said at what speed it connected. */
static void connect_line(void)
{
    const char *p = connect_text;
    char s[60];
    int i;
    while (*p && !isdigit((unsigned char)*p))
        p++;
    connect_bps = *p ? atol(p) : cfg_baud;
    if (last_entry != NULL && cf.auto_baud)
        for (i = 0; i < book_n; i++)
            if (strcmp(book[i].name, last_entry->name) == 0)
                book[i].bps = connect_bps;
    if (cf.baud_before[0] && connect_bps > 0 && connect_bps <= 2400 && connect_bps != cfg_baud) {
        sprintf(s, "Change to %ld bps?", connect_bps);
        if (!in_modal && ask_yes_no(s)) {
            send_modem(cf.baud_before);
            uart_rate(connect_bps);
            send_modem(cf.baud_after);
        }
    }
    dirty = 1;
}

/* The dialer has noted the call, so the speed can be put to its entry. */
void connect_noted(void)
{
    if (conn_ended) {
        conn_ended = 0;
        connect_line();
    }
}

/* 1 when the modem says that a call is through. CONNECT and CONNECTE wait for the next
 * character: a modem on Wi-Fi says CONNECTED TO and its network when it starts. */
static int connect_seen(void)
{
    const char *end = match_tail + sizeof match_tail - 1;
    if (!tail_has(cf.connect))
        return 0;
    if (strstr(cf.connect, "CONNECTED") != NULL)
        return 1;
    return strstr(match_tail, "CONNECTED") == NULL && strcmp(end - 7, "CONNECT") != 0
        && strcmp(end - 8, "CONNECTE") != 0;
}

static void modem_track(int c)
{
    memmove(match_tail, match_tail + 1, sizeof match_tail - 2);
    match_tail[sizeof match_tail - 2] = (char)(c ? c : ' ');
    match_tail[sizeof match_tail - 1] = 0;
    if (conn_at >= 0) {         /* the rest of the CONNECT line */
        if (c == '\r' || conn_at >= (int)sizeof connect_text - 1) {
            conn_at = -1;
            connect_line();
        } else if (c >= 32) {
            connect_text[conn_at++] = (char)c;
            connect_text[conn_at] = 0;
        }
    }
    if (zsig[0] && auto_enabled && uart_is_open() && strstr(match_tail, zsig) != NULL)
        auto_pending = 1;
    if (sigs && uart_is_open() && auto_enabled && !auto_pending) {
        int i;
        for (i = 0; i < CONF_PROTOS; i++)
            if (ep[i].autodl && ep[i].sig[0] && strstr(match_tail, ep[i].sig) != NULL)
                auto_pending = 3 + i;
    }
    /* checked per byte: a batch of text after CONNECT would push it out */
    if (auto_enabled && uart_is_open()) {
        if (strstr(match_tail, "**\x18" "B00") != NULL)
            auto_pending = 1;       /* a sender's ZRQINIT */
        else if (strstr(match_tail, "**\x18" "B01") != NULL)
            auto_pending = 2;       /* a receiver's ZRINIT */
    }
    if (iemsi_enabled && uart_is_open() && strstr(match_tail, "**EMSI_IRQ8E08") != NULL)
        iemsi_pending = 1;
    if (strstr(match_tail, "**EMSI_CHTF5D4") != NULL && !chat_on) {
        chat_on = local_echo = 1;
        note("Chat started at the other end");
        match_tail[sizeof match_tail - 2] = ' ';
    } else if (strstr(match_tail, "**EMSI_TCH3C60") != NULL && chat_on) {
        chat_on = local_echo = 0;
        note("Chat ended");
        match_tail[sizeof match_tail - 2] = ' ';
    }
    if (c == '\r' && strstr(match_tail, "OK\r") != NULL)
        modem_ok = 1;
    if (connect_seen()) {
        if (dialing && !modem_event) {
            conn_at = 0;
            connect_text[0] = 0;
            connect_bps = 0;
            conn_ended = c == '\r';
            if (conn_ended) {
                conn_at = -1;
            } else if (c >= 32) {
                connect_text[conn_at++] = (char)c;
                connect_text[conn_at] = 0;
            }
        }
        modem_event = 1;
    }
    else if (tail_has(cf.no_connect) || (dialing && strstr(match_tail, "NO ANSWER") != NULL))
        modem_event = 2;
    if (cf.auto_answer && c == '\r' && !dialing && !connected_to[0] && cf.ring[0] && strstr(match_tail, cf.ring) != NULL) {
        ring_pending = 1;
        match_tail[sizeof match_tail - 2] = ' ';
    }
    if (isi_reading) {
        if (isi_feed(c)) {
            isi_reading = 0;
            uart_puts("**EMSI_ACKA490\r");
            note("IEMSI login accepted, Alt-F4 shows the system");
        }
    } else if (iemsi_enabled && strstr(match_tail, "**EMSI_ISI") != NULL) {
        isi_reading = 1;
        isi_begin();
        match_tail[sizeof match_tail - 2] = ' ';
    }
}

void receive(int c)
{
    c = xlat_in[c];
    if (cf.emu_opt[tt.emu] & EO_STRIP)
        c &= 0x7F;
    login_feed(c);
    term_putc(&tt, (unsigned char)c);
    memmove(last_chars, last_chars + 1, sizeof last_chars - 1);
    last_chars[sizeof last_chars - 1] = (unsigned char)c;
    if (capture != NULL && (cf.ctrl_cap || c >= 32 || c == '\r' || c == '\n' || c == '\t'))
        capture_put(c);
    modem_track(c);
    dirty = 1;
}

static int replay_step(void)
{
    int i, c;
    if (replay == NULL)
        return 0;
    for (i = 0; i < 256; i++) {
        c = fgetc(replay);
        if (c == EOF || c == 0x1A) {    /* 0x1A starts the SAUCE record */
            fclose(replay);
            replay = NULL;
            dirty = 1;
            break;
        }
        receive(c);
    }
    return 1;
}

#ifdef RETERM_WIN
#define PUMP_MOST 8192          /* a network brings more at a time than a modem */
#else
#define PUMP_MOST 512
#endif

void pump(void)
{
    int c, n = 0;
    music_tick();
    login_tick();
    if (pause_on && uart_is_open() && SINCE(pause_last) > cf.pause_secs * 18UL) {
        pause_last = TICKS;
        uart_putc((unsigned char)cf.pause_char);
    }
    if (uart_is_open())
        /* while dialing, stop at the modem's answer: whatever follows CONNECT
         * may be a login prompt that a script is about to wait for */
        while (n++ < PUMP_MOST && !(dialing && modem_event) && (c = uart_getc()) >= 0)
#ifdef RETERM_WIN
        {
            const char *p;
            for (p = uart_text(c); *p; p++)
                receive((unsigned char)*p);
        }
#else
            receive(c);
#endif
    replay_step();
}

static void on_doorway(int on)
{
    if (!cf.auto_door || doorway_on == on)
        return;
    doorway_on = on;
    note(on ? "Doorway mode on" : "Doorway mode off");
}

/* What the other end prints. The file is closed after each piece, so that a
 * printer on a network gets it. */
static void on_print(int c)
{
    static FILE *f;
    if (c < 0) {
        if (f != NULL)
            fclose(f);
        f = NULL;
        return;
    }
    if (f == NULL && cf.remote_print && cf.print_file[0])
        f = fopen(cf.print_file, "ab");
    if (f != NULL)
        fputc(c, f);
}

/* The settings of the terminal in use, from Alt-O Emulation. */
void emu_setup(void)
{
    int o = cf.emu_opt[tt.emu];
    tt.autowrap = (o & EO_WRAP) != 0;
    tt.scroll_off = (o & EO_SCROLL) == 0;
    tt.bs_erase = (o & EO_BS) != 0;
    tt.add_lf = (o & EO_LF) != 0;
    local_echo = (o & EO_ECHO) != 0;
    status_on = (o & EO_STATUS) != 0;
    if (tt.home_attr != cf.emu_color[tt.emu]) {
        tt.home_attr = cf.emu_color[tt.emu];
        tt.fg = tt.home_attr & 7;
        tt.bg = tt.home_attr >> 4 & 7;
        tt.bold = (tt.home_attr & 8) != 0;
    }
    if (o & EO_MUSIC && !music_on) {
        music_on = 1;
        tt.music = music_feed;
    }
    if (cf.emu_kbd[tt.emu][0])
        kbd_load(cf.emu_kbd[tt.emu]);
    dirty = 1;
}

/* Works out what starts a transfer, after the settings changed. */
static void sig_setup(void)
{
    const char *p = cf.zsig;
    int i, o = 0;
    zsig[0] = 0;
    if (strcmp(p, "**^X") != 0) {
        while (*p && o < 14)
            if (*p == '^' && p[1] >= '@') {
                zsig[o++] = (char)(toupper(p[1]) & 31);
                p += 2;
            } else {
                zsig[o++] = *p++;
            }
        zsig[o] = 0;
    }
    for (i = sigs = 0; i < CONF_PROTOS; i++)
        sigs += ep[i].autodl && ep[i].sig[0];
    xfer_touch = cf.touch;
    xfer_increase = cf.increase;
    xfer_overwrite = cf.overwrite;
    xfer_check_date = cf.check_date;
}

static void on_reply(const char *s)
{
    uart_puts(s);
}

/* A flash instead of, or as well as, a sound. */
void flash(void)
{
    unsigned i;
    unsigned long t = TICKS;
    for (i = 0; i < COLS * 25; i++)
        vid[i] ^= 0x7700;
    while (SINCE(t) < 2)
        ;
    for (i = 0; i < COLS * 25; i++)
        vid[i] ^= 0x7700;
}

void on_bell(void)
{
    union REGS r;
    if (cf.deaf)
        flash();
    if (!sound_on || (!ui_scripted && !sound_ok()))
        return;
    r.h.ah = 0x0E; r.h.al = 7; r.h.bh = 0;
    int86(0x10, &r, &r);
}

static void shutdown_all(void)
{
    if (capture != NULL)
        fclose(capture);
    capture = NULL;
    uart_close();
    cursor_shape(1);
}


void leave(int code)
{
    if (uart_is_open() && cf.exit_str[0])
        send_modem(cf.exit_str);
    if (cf.save_hist)
        hist_save();
    if (cf.save_tags)
        tags_keep(1);
    if (cf.save_sb && !ui_scripted)
        sb_save();
    shutdown_all();
    if (!dump_path) {
        pal_fade(1);
        vfill(0, 0, COLS, scr_lines, ' ', 7);
        ui_flush();
        cursor_to(0, 0);
        if (cf.exit_mode || scr_lines != 25 || cf.palette || cf.fade)
            screen_mode(cf.exit_mode ? cf.exit_mode : 3);
        if (cf.close_scr && !ui_scripted)
            closing_screen();
    }
    exit(code);
}

void dump_screen(void)
{
    FILE *f = fopen(dump_path, "wb");
    char attrs[64];
    int x, y;
    if (f == NULL)
        return;
    for (y = 0; y < 25; y++) {
        for (x = 0; x < COLS; x++)
            fputc(CELL_CH(vid[y * COLS + x]), f);
        fputs("\r\n", f);
    }
    fclose(f);
    /* attributes alongside, same name with extension .ATT */
    strncpy(attrs, dump_path, sizeof attrs - 5);
    attrs[sizeof attrs - 5] = 0;
    if (strchr(attrs, '.') != NULL)
        *strchr(attrs, '.') = 0;
    strcat(attrs, ".ATT");
    f = fopen(attrs, "wb");
    if (f == NULL)
        return;
    for (y = 0; y < 25; y++)
        for (x = 0; x < COLS; x++)
            fprintf(f, "%02X%s", CELL_ATTR(vid[y * COLS + x]), x == COLS - 1 ? "\r\n" : " ");
    fclose(f);
}


/* The calls that know F11 and F12, where the BIOS has them. */
static int enhanced(void)
{
    return cf.enh_kbd && (*(unsigned char far *)MK_FP(0x40, 0x96) & 0x10) != 0;
}

/* The grey keys look like their older twins to the rest of the program. */
static unsigned old_key(unsigned k)
{
    if ((k & 0xFF) == 0xE0 && (k >> 8) != 0)
        return k & 0xFF00;
    if ((k >> 8) == 0xE0)
        return (k & 0xFF) == '/' ? 0x352F : 0x1C00 | (k & 0xFF);
    return k;
}

unsigned key_ready(void)
{
    return enhanced() ? old_key(_bios_keybrd(_NKEYBRD_READY)) : _bios_keybrd(_KEYBRD_READY);
}

static unsigned key_read(void)
{
    return enhanced() ? old_key(_bios_keybrd(_NKEYBRD_READ)) : _bios_keybrd(_KEYBRD_READ);
}

unsigned read_key_bios(int *got)
{
    ui_flush();
    if (!key_ready()) {
        unsigned k = in_modal ? mouse_key() : 0;
        *got = k != 0;
        return k;
    }
    *got = 1;
    return key_read();
}

/* Waits for a key, keeping the line serviced. With /KEYS, keys come from the
 * script once any replay is finished, and the end of the script ends the run. */
/* Sets BIOS scroll lock state aside: it switches doorway mode. */
static void scroll_lock_check(void)
{
    static int last;
    int now = (*(volatile unsigned char far *)MK_FP(0x40, 0x17) & 0x10) != 0;
    if (now != last) {
        last = now;
        doorway_on = now;
        note(now ? "Doorway mode on" : "Doorway mode off");
    }
}

void online_text(char *s)
{
    unsigned long secs = SINCE(online_since) * 10 / 182;
    if (uart_is_open() && connected_to[0])
        sprintf(s, "%02lu:%02lu:%02lu", secs / 3600, (secs / 60) % 60, secs % 60);
    else
        strcpy(s, "Offline");
}

/* Help from inside a dialog, which must find its own screen again. */
static void help_over(const char *topic)
{
    cell_t far *under = (cell_t far *)_fmalloc(SCREEN_BYTES);
    if (under != NULL)
        _fmemcpy(under, vid, SCREEN_BYTES);
    help_show(topic);
    if (under != NULL) {
        _fmemcpy(vid, under, SCREEN_BYTES);
        _ffree(under);
    }
}

void num_lock(int on)
{
    unsigned char far *flags = (unsigned char far *)MK_FP(0x40, 0x17);
    if (cf.numlock)
        *flags = (unsigned char)(on ? *flags | 0x20 : *flags & ~0x20);
}

/* 1 once when a call that had carrier has been without it for a second. */
int carrier_lost(void)
{
    static unsigned long gone;
    if (!connected_to[0] || !uart_is_open()) {
        carrier_seen = 0;
        return 0;
    }
    if (uart_carrier()) {
        carrier_seen = 1;
        gone = TICKS;
        return 0;
    }
    return carrier_seen && SINCE(gone) > 18;
}

unsigned getkey(void)
{
    static unsigned long wait_start;
    static int blank, in_info;
    unsigned k;
    int got;
    for (;;) {
        pump();
        if (!in_modal)
            present();
        if (auto_pending && !in_modal)
            return K_AUTO;
        if (iemsi_pending && !in_modal && !script_running)
            return K_LINE;
        if (keyscript != NULL) {
            if (replay != NULL)
                continue;
            if (wait_for_xfer) {
                if (xfers_done == 0 && !in_modal && SINCE(wait_start) < 60UL * 18)
                    continue;
                wait_for_xfer = 0;
                xfers_done = 0;
            }
            if (fscanf(keyscript, "%x", &k) == 1) {
                if (k == 0x3B00 && in_modal && ui_topic != NULL) {
                    help_over(ui_topic);
                    continue;
                }
                if (k != 0xFFFFU)
                    return k;
                wait_for_xfer = 1;
                wait_start = TICKS;
                continue;
            }
            if (!in_modal) {
                dirty = 1;
                present();
            }
            if (dump_path != NULL)
                dump_screen();
            leave(0);
        }
        if (ui_idle != NULL)
            ui_idle();
        idle_checks();
        scroll_lock_check();
        if (!in_modal && (ring_pending || carrier_lost()))
            return K_LINE;
        if (cf.blank_min > 0 && !blank && SINCE(key_at) > cf.blank_min * 1092UL) {
            blank = 1;
            blank_screen();
            while (!lock_ok(LOCK_BLANK))
                ;
            blank = 0;
        }
        k = read_key_bios(&got);
        if (got) {
            key_at = TICKS;
            if (cf.key_click && sound_ok()) {
                sound(1500);
                delay(2);
                nosound();
            }
            if (k == K_ESC && !in_info && (*(unsigned char far *)MK_FP(0x40, 0x17) & 3)) {
                char online[12];
                online_text(online);
                in_info = 1;
                in_modal++;
                runtime_info(last_chars, sizeof last_chars, online);
                in_info = 0;
                in_modal--;
                dirty = 1;
                continue;
            }
            /* F1 opens the manual wherever a dialog has a chapter */
            if (k == 0x3B00 && in_modal && ui_topic != NULL) {
                help_over(ui_topic);
                continue;
            }
            return k;
        }
    }
}

/* ---- phonebook storage ---- */

void join_path(char *out, const char *dir, const char *name)
{
    int n;
    strcpy(out, dir);
    n = (int)strlen(out);
    if (n > 0 && out[n - 1] != '\\' && out[n - 1] != ':')
        strcat(out, "\\");
    strcat(out, name);
}

void copy_field(char *dst, const char *src, unsigned size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

/* Returns the key that ended editing: Enter, Esc, Up, Down, Tab or F10. */
unsigned edit_field(int x, int y, int w, char *s, int size)
{
    int len = (int)strlen(s), at = len, i, fresh = 1;
    unsigned k;
    cursor_shape(1);
    for (;;) {
        vfill(x, y, w, 1, (unsigned char)cf.edit_bg, A_BOX);
        if (ui_hide)
            vfill(x, y, len, 1, '.', A_FIELD);
        else
            vstr(x, y, s, A_FIELD);
        cursor_to(x + (at < w ? at : w - 1), y);
        k = getkey();
        if (k == K_ENTER || k == K_ESC || k == K_UP || k == K_DOWN || k == K_TAB || k == K_F10)
            break;
        if (fresh && (k & 0xFF) >= 32) {    /* typing at once replaces the old text */
            at = len = 0;
            s[0] = 0;
        }
        fresh = 0;
        if (k == K_LEFT) {
            if (at > 0)
                at--;
        } else if (k == K_RIGHT) {
            if (at < len)
                at++;
        } else if (k == K_HOME) {
            at = 0;
        } else if (k == K_END) {
            at = len;
        } else if (k == K_BS || k == K_DEL) {
            if (k == K_BS && at == 0)
                continue;
            if (k == K_BS)
                at--;
            if (at < len) {
                memmove(s + at, s + at + 1, len - at);
                len--;
            }
        } else if ((k & 0xFF) >= 32 && len < size - 1 && len < w - 1 && (k & 0xFF) != '|') {
            memmove(s + at + 1, s + at, len - at + 1);
            s[at++] = (char)(k & 0xFF);
            len++;
        }
    }
    for (i = len; i < size; i++)
        s[i] = 0;
    cursor_shape(0);
    return k;
}

int ask_yes_no(const char *q)
{
    unsigned k;
    int w = (int)strlen(q) + 12, ans;
    open_modal();
    vbox((COLS - w) / 2, 10, w, 3, NULL);
    vstr((COLS - w) / 2 + 2, 11, q, A_BOX);
    vstr((COLS - w) / 2 + w - 8, 11, "(Y/n)", A_HEAD);
    k = getkey();
    ans = (k & 0xFF) != 'n' && (k & 0xFF) != 'N' && k != K_ESC;
    close_modal();
    return ans;
}

static void show_scrollback(void)
{
    unsigned total = tt.sb_count + ROWS;
    unsigned pos = total > 24 ? total - 24 : 0;
    unsigned k, row;
    int y;
    char hdr[64];
    open_modal();
    for (;;) {
        for (y = 0; y < 24; y++) {
            row = pos + y;
            if (row < tt.sb_count)
                _fmemcpy(vid + y * COLS, term_sb_row(&tt, row), COLS * 2);
            else if (row < total)
                _fmemcpy(vid + y * COLS, shadow + (row - tt.sb_count) * COLS, COLS * 2);
        }
        sprintf(hdr, " Scrollback  line %u of %u   Up/Dn/PgUp/PgDn/Home/End   Esc exit", pos + 1, total);
        vfill(0, 24, COLS, 1, ' ', A_BAR);
        vstr(0, 24, hdr, A_BAR);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && pos > 0)
            pos--;
        else if (k == K_DOWN && pos + 24 < total)
            pos++;
        else if (k == K_PGUP)
            pos = pos > 24 ? pos - 24 : 0;
        else if (k == K_PGDN)
            pos = pos + 48 < total ? pos + 24 : total - 24;
        else if (k == K_HOME)
            pos = 0;
        else if (k == K_END)
            pos = total - 24;
    }
    close_modal();
}

#define HELP_KEY  0x3B
#define HELP_TEXT 0x30
#define HELP_OFF  0x38      /* keys of Terminate's that RETERM does not have */

/* key and text; a leading ~ marks a key that is not built */
static void help_entry(int x, int w, int y, const char *key, const char *text)
{
    int off = key[0] == '~';
    if (off)
        key++;
    vstr(x, y, key, off ? HELP_OFF : HELP_KEY);
    vstr(x + w, y, text, off ? HELP_OFF : HELP_TEXT);
}

static void help_toggle(int y, int on)
{
    vstr(72, y, "on", on ? HELP_KEY : HELP_TEXT);
    vstr(74, y, "/", HELP_TEXT);
    vstr(75, y, "off", on ? HELP_TEXT : HELP_KEY);
}

/* Terminate's own help page: the whole screen, three columns. */
static void show_help(void)
{
    static const char *const a[23][2] = {
        { "Alt-A", "SmartNote" }, { "Alt-B", "Scrollback buffer" }, { "Alt-C", "Clear screen" },
        { "Alt-D", "Dialing directory" }, { "Alt-E", "Local echo" }, { "Alt-F", "File manager" },
        { "Alt-G", "Run script" }, { "Alt-H", "Hang-up phone" }, { "Alt-I", "Screen Image" },
        { "Alt-J", "Jump to DOS shell" }, { "Alt-K", "String grabber" }, { "Alt-L", "Capture on/off" },
        { "Alt-M", "Init/Screen/Host" }, { "Alt-N", "Send username" }, { "Alt-Q", "Quit autologin" },
        { "Alt-R", "Download path" }, { "Alt-S", "Send password" }, { "Alt-T", "Terminal emulation" },
        { "Alt-U", "System information" }, { "Alt-V", "Fast menu" }, { "Alt-W", "Translate editor" },
        { "Alt-Y", "Chat Mode" }, { "Alt-Z", "Help menu" }
    };
    static const struct { int y; const char *k, *t; } b[] = {
        { 1, "Alt-=", "Edit/load keybd" }, { 2, "Ct-End", "Send BREAK" }, { 3, "ScrLck", "Doorway mode" },
        { 4, "Pg-Dn", "Download" }, { 5, "Pg-Up", "Upload" }, { 7, "Alt-O", "Configuration" },
        { 8, "Alt-P", "Comm Parameters" }, { 10, "Alt-X", "Terminate" }, { 23, "Sh-Esc", "Runtime info" }
    };
    static const char *const c[23][2] = {
        { "Alt-1", "Sound" }, { "Alt-2", "ANSI music" }, { "Alt-3", "Statusline" },
        { "Alt-4", "Usage log" }, { "Alt-5", "Add linefeed" }, { "Alt-6", "IEMSI" },
        { "Alt-7", "Change Ctrl" }, { "Alt-8", "Change Alt" }, { "Alt-9", "Change Sh+Ct" },
        { "Alt-0", "Auto capture" }, { NULL, NULL }, { "Alt-F1", "Statusline left" },
        { "Alt-F2", "Statusline right" }, { "Alt-F3", "Pause" }, { "Alt-F4", "IEMSI server" },
        { "Alt-F5", "File tagger" }, { "Alt-F6", "Tag menu" }, { "Alt-F7", "Point system" },
        { "Alt-F8", "Hostmode" }, { "Alt-F9", "History strings" }, { "AltF10", "CD audio player" },
        { "AltF11", "Mail editor" }, { "AltF12", "Fax manager" }
    };
    int i;

    ui_topic = "TERMINAT";
    open_modal();
    vfill(0, 0, COLS, 25, ' ', HELP_TEXT);
    for (i = 1; i < COLS - 1; i++) {
        vput(i, 0, 0xCD, HELP_KEY);
        vput(i, 24, 0xCD, HELP_KEY);
    }
    for (i = 1; i < 24; i++) {
        vput(0, i, 0xB3, HELP_KEY);
        vput(25, i, 0xB3, HELP_KEY);
        vput(50, i, 0xB3, HELP_KEY);
        vput(79, i, 0xB3, HELP_KEY);
    }
    vput(0, 0, 0xD5, HELP_KEY);
    vput(25, 0, 0xD1, HELP_KEY);
    vput(50, 0, 0xD1, HELP_KEY);
    vput(79, 0, 0xB8, HELP_KEY);
    vput(0, 24, 0xD4, HELP_KEY);
    vput(25, 24, 0xCF, HELP_KEY);
    vput(50, 24, 0xCF, HELP_KEY);
    vput(79, 24, 0xBE, HELP_KEY);
    for (i = 0; i < 23; i++) {
        help_entry(1, 6, 1 + i, a[i][0], a[i][1]);
        if (c[i][0] != NULL)
            help_entry(52, 7, 1 + i, c[i][0], c[i][1]);
    }
    for (i = 0; i < (int)(sizeof b / sizeof b[0]); i++)
        help_entry(27, 7, b[i].y, b[i].k, b[i].t);
    help_toggle(1, sound_on);
    help_toggle(2, music_on);
    help_toggle(3, status_on);
    help_toggle(4, usage_on);
    help_toggle(5, tt.add_lf);
    help_toggle(6, iemsi_enabled);
    help_toggle(7, cf.show_ctrl);
    help_toggle(8, cf.show_alt);
    help_toggle(9, cf.show_cs);
    help_toggle(10, cf.auto_cap);
    vstr(29, 12, "\xDA\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xBF", HELP_TEXT);
    vstr(29, 13, "\xB3  Shift-F1  \xB3", HELP_TEXT);
    vstr(29, 14, "\xB3   Online   \xB3", HELP_TEXT);
    vstr(29, 15, "\xB3   manual   \xB3", HELP_TEXT);
    vstr(29, 16, "\xC0\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xC4\xD9", HELP_TEXT);
    vstr(29, 18, "Press F1 in a", HELP_TEXT);
    vstr(28, 19, "menu to get help", HELP_TEXT);
    vput(35, 18, 'F', HELP_KEY);
    vput(36, 18, '1', HELP_KEY);
    getkey();
    close_modal();
}

static void show_info(void)
{
    char online[12];
    online_text(online);
    sysinfo_show(online, !uart_is_open() ? "closed" : (uart_has_fifo() ? "16550 FIFO" : "8250/16450"),
                 tt.sb_count, tt.sb_cap, uart_overruns(), FP_SEG(vid));
}


/* ---- connection ---- */

int parse_line(const char *s, int *bits, char *parity, int *stop)
{
    if (strlen(s) != 3 || s[0] < '5' || s[0] > '8' || (s[2] != '1' && s[2] != '2'))
        return 0;
    if (strchr("NEOMSneoms", s[1]) == NULL)
        return 0;
    *bits = s[0] - '0';
    *parity = s[1];
    *stop = s[2] - '0';
    return 1;
}

const char *port_name(int port)
{
    static char s[12];
#ifdef RETERM_WIN
    if (port == TELNET_PORT)
        return "Telnet";
#endif
    sprintf(s, "COM%d", port);
    return s;
}

const char *port_device(int port)
{
    static char s[30];
#ifdef RETERM_WIN
    if (port == TELNET_PORT)
        return "Telnet modem";
#endif
    sprintf(s, "Async Modem COM%d", port);
    return s;
}

#ifdef RETERM_WIN
int port_number(const char *s)
{
    return toupper((unsigned char)*s) == 'T' ? TELNET_PORT : atoi(s);
}

void port_put(char *out, int port)
{
    if (port == TELNET_PORT)
        strcpy(out, "Telnet");
    else
        sprintf(out, "%d", port);
}
#endif

int open_port(void)
{
    int bits, stop, rc;
    char parity;
    if (uart_is_open())
        uart_close();
    if (!parse_line(cfg_line, &bits, &parity, &stop)) {
        note("Line settings must look like 8N1");
        return 0;
    }
    uart_driver = cf.driver;
    uart_table(cf.com_addr[0], sizeof cf.com_addr[0], cf.com_irq, NULL);
    rc = uart_open(cfg_port, (unsigned long)cfg_baud, bits, parity, stop);
    if (rc != 0) {
        note(rc == -3 ? "Another program is using that COM port" : rc != -2 ? "Bad port or baud rate" : cf.driver == DRV_UART ? "No UART found on that COM port"
             : "No FOSSIL driver is loaded");
        return 0;
    }
#ifdef RETERM_WIN
    net_terminal();
#endif
    return 1;
}

int wait_ticks(unsigned ticks)
{
    unsigned long start = TICKS;
    int got;
    unsigned k;
    while (SINCE(start) < ticks) {
        pump();
        present();
        k = read_key_bios(&got);
        if (got && k == K_ESC)
            return 0;
    }
    return 1;
}

/* Modem strings: ^M is Return, ~ half a second, << and >> drop and raise DTR. */
void send_modem(const char *s)
{
    for (; *s; s++) {
        if (cf.string_delay)
            wait_ticks((unsigned)(cf.string_delay * 18L / 100 + 1));
        if (*s == '^' && s[1] == '~') {
            uart_putc('~');
            s++;
        } else if (*s == '^' && s[1] >= '@') {
            uart_putc((unsigned char)(toupper(*++s) & 31));
        } else if (*s == '~') {
            wait_ticks(9);
        } else if (s[0] == '<' && s[1] == '<') {
            uart_dtr(0);
            s++;
        } else if (s[0] == '>' && s[1] == '>') {
            uart_dtr(1);
            s++;
        } else {
            uart_putc((unsigned char)*s);
        }
    }
}

/* Adds to what the phonebook knows about the system called last. */
void call_stats(int connects, long secs, long cost)
{
    int i;
    if (last_entry == NULL)
        return;
    for (i = 0; i < book_n; i++)
        if (strcmp(book[i].name, last_entry->name) == 0 && strcmp(book[i].number, last_entry->number) == 0) {
            book[i].connects += connects;
            if (connects) {
                struct dosdate_t d;
                _dos_getdate(&d);
                book[i].last = d.year * 10000UL + d.month * 100 + d.day;
            }
            book[i].secs += secs;
            book[i].cost += cost;
            if (!connects)
                book_save();
            return;
        }
}

void call_over(const char *why)
{
    int i, n;
    if (connected_to[0]) {
        go_phone = cf.phone_after;
        i = 1;
        for (n = 0; last_entry != NULL && n < book_n; n++)
            if (strcmp(book[n].name, last_entry->name) == 0)
                i = 0;
        cost_book(cost_now(), i);
        call_stats(0, (long)(SINCE(online_since) * 10 / 182), cost_now());
    }
    note(why);
    cost_end(connected_to);
    connected_to[0] = 0;
#ifdef RETERM_WIN
    if (uart_net()) {           /* nothing stays behind, as a modem would */
        uart_close();
        if (cfg_port == TELNET_PORT)
            open_port();        /* but the port that was chosen is there again */
    }
#endif
    carrier_seen = isi_reading = login_quit = 0;
    left_page = cf.left_off;
    right_page = cf.right_off;
    num_lock(0);
}

void hang_up(void)
{
    if (!uart_is_open()) {
        note("Not connected");
        return;
    }
    uart_dtr(0);
    wait_ticks((unsigned)(cf.hang_time * 18L / 100));
    uart_dtr(1);
#ifdef RETERM_WIN
    if (uart_net())
        ;
    else
#endif
    if (carrier_seen && uart_carrier())     /* the modem ignores DTR */
        send_modem(cf.hang_str);
    call_over("Line dropped");
}

void dos_shell(void)
{
    dos_run(NULL, 0);
}

/* ---- the AutoDialer ---- */

/* A plain script name is looked for in the script directory first. */
const char *script_path(const char *name)
{
    static char path[80];
    FILE *f;
    if (cf.script_dir[0] == 0 || strpbrk(name, "\\:") != NULL)
        return name;
    join_path(path, cf.script_dir, name);
    if (strchr(name, '.') == NULL)
        strcat(path, ".TSL");
    f = fopen(path, "r");
    if (f == NULL)
        return name;
    fclose(f);
    return path;
}

void run_script(const char *name, const char *args)
{
    char err[120];
    if (sc_run_file(script_path(name), args, err) != 0) {
        note(err);
        if (dump_path != NULL) {
            FILE *f = fopen("SCRIPT.ERR", "w");
            if (f != NULL) {
                fprintf(f, "%s\n", err);
                fclose(f);
            }
        }
    }
}

int xfer_was_upload;

static int xfer_hang;           /* hang up when it is over */
static unsigned long xfer_total, xfer_last;

static int xfer_poll(const xfer_stat *st)
{
    static const char bar_on = (char)0xDB, bar_off = (char)0xB0;
    char s[60];
    int i, fill;
    unsigned k;
    int got;
    unsigned long secs, cps;

    if (st->done < xfer_last)
        xfer_total += xfer_last;
    xfer_last = st->done;
    if (cf.xfer_slice)
        slice();
    k = read_key_bios(&got);
    if (got && toupper(k & 0xFF) == 'H')
        xfer_hang = !xfer_hang;
    if (!cf.xfer_info && !cf.blind_xfer && st->name[0] && (st->size == 0 || st->done < st->size)) {
        vstr(30, 9, st->name, A_HEAD);
        return got && k == K_ESC;
    }
    secs = (SINCE(xfer_began)) * 10 / 182;
    cps = secs > 0 ? (st->done - st->start) / secs : 0;
    cps += cps * cf.cps_adjust / 100;
    if (cf.blind_xfer) {
        blind_window(0, st->name, st->size, st->done, cps, st->errors, xfer_hang);
        return got && k == K_ESC;
    }
    vstr(32, 14, xfer_hang ? "H Hangup Yes" : "H Hangup No ", A_DIM);
    sprintf(s, "%-9s %s", xfer_names[st->proto], st->sending ? "upload" : "download");
    vstr(19, 8, s, A_BOX);
    sprintf(s, "%-12s", st->name);
    vstr(30, 9, s, A_HEAD);
    if (st->size > 0)
        sprintf(s, "%lu of %lu bytes     ", st->done, st->size);
    else
        sprintf(s, "%lu bytes     ", st->done);
    vstr(30, 10, s, A_BOX);
    sprintf(s, "%lu CPS, %u errors   ", cps, st->errors);
    vstr(30, 11, s, A_BOX);
    fill = st->size > 0 ? (int)(st->done / (st->size / 40 + 1)) : 0;
    for (i = 0; i < 40; i++)
        vput(19 + i, 13, (unsigned char)(i < fill ? bar_on : bar_off), A_BOX);
    return got && k == K_ESC;
}

static void xfer_window(const char *title)
{
    xfer_was_upload = title[0] == 'U';
    xfer_crc32 = cf.crc32;
    xfer_recovery = cf.recovery;
    xfer_hang = cf.hang_default;
    xfer_total = xfer_last = 0;
    xfer_dir_for = cf.use_wild ? wild_dir : NULL;
    open_modal();
    if (cf.blind_xfer) {
        blind_window(1, "", 0, 0, 0, 0, xfer_hang);
        xfer_began = TICKS;
        return;
    }
    vbox(16, 6, 48, 10, title);
    vstr(19, 9, "File", A_BOX);
    vstr(19, 10, "Progress", A_BOX);
    vstr(19, 11, "Speed", A_BOX);
    vstr(19, 14, "Esc aborts", A_DIM);
    xfer_began = TICKS;
}

void run_after(const char *command)
{
    if (command[0] == 0)
        return;
    dos_run(command, 0);
}

/* Adds a transfer to the phonebook's idea of a system. */
static void count_bytes(void)
{
    int i;
    unsigned long kb = (xfer_total + xfer_last + 512) / 1024;
    for (i = 0; last_entry != NULL && i < book_n; i++)
        if (strcmp(book[i].name, last_entry->name) == 0) {
            if (xfer_was_upload)
                book[i].up += kb;
            else
                book[i].down += kb;
            return;
        }
}

/* The wish to hang up after a transfer can still be taken back. */
static void hang_after(void)
{
    char s[60];
    int i, got;
    if (!xfer_hang || !connected_to[0])
        return;
    open_modal();
    for (i = cf.hang_after; i > 0; i--) {
        vbox(18, 10, 44, 3, NULL);
        sprintf(s, "Hanging up in %d seconds, any key stops it", i);
        vstr(20, 11, s, A_BOX);
        wait_ticks(18);
        read_key_bios(&got);
        if (got)
            break;
    }
    close_modal();
    if (i == 0)
        hang_up();
}

static void xfer_finish(int rc)
{
    unsigned long t = TICKS;
    int got = ui_scripted;
    close_modal();
    note(xfer_message(rc));
    count_bytes();
    if (!cf.use_snd || !sound_ok() || !snd_play(rc == XF_OK ? "TRANSFER.SND" : "ABORT.SND"))
        on_bell();
    while (cf.xfer_beep && !got && SINCE(t) < 60UL * 18) {
        on_bell();
        delay(400);
        read_key_bios(&got);
    }
    if (rc == XF_OK)
        run_after(xfer_was_upload ? cf.after_ul : cf.after_dl);
    while (uart_getc() >= 0)
        ;
    auto_pending = 0;
    memset(match_tail, ' ', sizeof match_tail - 1);
    xfers_done++;
    if (rc == XF_OK)
        hang_after();
}

/* Terminate's two-column menu: a name, then what it is. Returns the row chosen
 * or -1. Each name starts with its hot key and a space; a row's mark is put
 * in front of the current choice when mark is set. */
int pick_list(int x, int y, int split, const char *left, const char *right,
                     const char *const *names, const char *const *notes, int n, int cur, int mark)
{
    int w = split + 41, i, c;
    unsigned k;

    open_modal();
    for (;;) {
        vframe(x, y, w, n + 2, left, right);
        vshadow(x, y, w, n + 2);
        vput(x + split, y, 0xD1, A_FRAME);
        vput(x + split, y + n + 1, 0xCF, A_FRAME);
        for (i = 0; i < n; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            vfill(x + 1, y + 1 + i, split - 1, 1, ' ', a);
            vput(x + split, y + 1 + i, 0xB3, A_FRAME);
            vstr(x + 2, y + 1 + i, names[i], a);
            if (mark == i)
                vput(x + 1, y + 1 + i, 0xFE, a);
            else if (i != cur)
                vput(x + 2, y + 1 + i, (unsigned char)names[i][0], A_HOT);
            vstr(x + split + 2, y + 1 + i, notes[i], A_BOX);
        }
        k = getkey();
        if (k == K_ESC || k == K_AUTO) {
            close_modal();
            return -1;
        }
        if (k == K_ENTER) {
            close_modal();
            return cur;
        }
        if (k == K_UP)
            cur = (cur + n - 1) % n;
        else if (k == K_DOWN)
            cur = (cur + 1) % n;
        c = toupper(k & 0xFF);
        for (i = 0; i < n && c; i++)
            if (c == names[i][0]) {
                close_modal();
                return i;
            }
    }
}

/* The protocols that are enabled, then the external ones: 100 and up. */
static int pick_protocol_from(const char *title, int start, int external)
{
    static const int proto[P_COUNT] = { P_ZMODEM, P_ASCII, P_XMODEM, P_XMODEM1K, P_YMODEM };
    static const char *const names[P_COUNT] = {
        "Z Zmodem", "A Ascii", "X Xmodem", "1 Xmodem 1k", "Y Ymodem Batch"
    };
    static const char *const notes[P_COUNT] = {
        "The standard protocol today", "Text files", "Outdated protocol",
        "Rarely used anymore", "Batches, but no resuming"
    };
    static char ext[CONF_PROTOS][24];
    const char *row[P_COUNT + CONF_PROTOS], *about[P_COUNT + CONF_PROTOS];
    int id[P_COUNT + CONF_PROTOS], i, n = 0, cur = 0;
    for (i = 0; i < P_COUNT; i++) {
        if (cf.proto_off[proto[i]])
            continue;
        if (proto[i] == start)
            cur = n;
        row[n] = names[i];
        about[n] = notes[i];
        id[n++] = proto[i];
    }
    for (i = 0; external && i < CONF_PROTOS; i++)
        if (ep[i].name[0] && ep[i].file[0]) {
            sprintf(ext[i], "%c %.17s", ep[i].key[0] ? toupper(ep[i].key[0]) : ' ', ep[i].name);
            row[n] = ext[i];
            about[n] = ep[i].info;
            id[n++] = 100 + i;
        }
    i = pick_list(14, 0, 22, title, NULL, row, about, n, cur, -1);
    return i < 0 ? -1 : id[i];
}

static int pick_protocol(const char *title) { return pick_protocol_from(title, cf.protocol, 1); }
int protocol_menu(const char *title, int cur) { return pick_protocol_from(title, cur, 0); }

void emulation_menu(int *slot)
{
    static const char *const names[EMU_COUNT] = { "ANSI", "VT-100", "VT-220", "VT-52", "Avatar" };
    static const char *const notes[EMU_COUNT] = {
        "ANSI for Bulletin Boards", "DEC VT100 and VT102",
        "DEC VT220", "DEC VT52", "Avatar/0+ with ANSI fallback"
    };
    int i = pick_list(13, 1, 14, NULL, "Select Terminal", names, notes, EMU_COUNT, *slot, *slot);
    if (i >= 0) {
        *slot = i;
        if (slot == &tt.emu)
            emu_setup();
        dirty = 1;
    }
}

static int ask_in(const char *title, char *s, int size, int w)
{
    unsigned k;
    int at = -1;
    const char *h;
    open_modal();
    vbox((COLS - w) / 2 - 2, 10, w + 4, 3, title);
    for (;;) {
        k = edit_field((COLS - w) / 2, 11, w, s, size);
        if (k != K_UP && k != K_DOWN)
            break;
        if (ui_hide)
            continue;
        /* cursor up and down recall the history strings */
        at += k == K_UP ? 1 : -1;
        if (at < 0)
            at = 0;
        h = hist_get(at);
        if (h == NULL) {
            at--;
            continue;
        }
        copy_field(s, h, size);
    }
    close_modal();
    if (k == K_ENTER && !ui_hide)       /* codes and passwords are not remembered */
        hist_add(s);
    return k == K_ENTER;
}

int ask_text(const char *title, char *s, int size)
{
    return ask_in(title, s, size, 48);
}

int ask_number(const char *title, char *s)
{
    return ask_in(title, s, NUMBER_SIZE, NUMBER_SIZE + 2);
}

int need_line(void)
{
    if (uart_is_open())
        return 1;
    note("Port is closed: Alt-D dials, Alt-P opens it");
    return 0;
}

static char upload_left;        /* the question was answered with Esc ... */
static unsigned long left_at;   /* ... at this time */

void upload(int proto)
{
    static char path[60];
    int i;
    upload_left = 0;
    if (!need_line() || (proto < 0 && (proto = pick_protocol("Upload")) < 0))
        return;
    if (proto >= 100) {
        proto_run(proto - 100, 1);
        return;
    }
    if (path[0] == 0 && cf.upload_dir[0])
        join_path(path, cf.upload_dir, "");
    if (!ask_text("File to upload (blank picks from a list)", path, sizeof path)) {
        upload_left = 1;
        left_at = BIOS_TICK_NOW;
        return;
    }
    if (path[0] == 0) {
        static char picks[FM_MAX_PICKS][FM_PATH_LEN];
        static const char *list[FM_MAX_PICKS];
        int n = fm_pick(picks);
        upload_left = n <= 0;
        left_at = BIOS_TICK_NOW;
        for (i = 0; i < n; i++)
            list[i] = picks[i];
        if (n > 0 && proto == P_ASCII) {
            for (i = 0; i < n && ascii_transfer(list[i]) == 0; i++)
                ;
            note(i == n ? "Text sent" : "Sending stopped");
        } else if (n > 0) {
            for (i = 0; cf.import_desc && i < n && i < 16; i++)
                descriptions(list[i]);
            xfer_window("Upload");
            xfer_finish(xfer_send_list(proto, list, n, proto == P_ASCII ? 1 : 0, xfer_poll));
        }
        return;
    }
    if (proto == P_ASCII) {
        note(ascii_transfer(path) == 0 ? "Text sent" : "Sending stopped");
        return;
    }
    if (cf.import_desc)
        descriptions(path);
    xfer_window("Upload");
    i = xfer_send(proto, path, 0, xfer_poll);
    xfer_finish(i);
    if (i == XF_OK && cf.qwk[0] && stricmp(cf.qwk, path) == 0)      /* a reply packet goes once */
        remove(path);
}

void download(int proto)
{
    char name[14];
    if (!need_line() || (proto < 0 && (proto = pick_protocol("Download")) < 0))
        return;
    if (proto >= 100) {
        proto_run(proto - 100, 0);
        return;
    }
    if (proto == P_ASCII) {
        toggle_capture();
        return;
    }
    name[0] = 0;
    if ((proto == P_XMODEM || proto == P_XMODEM1K)
        && (!ask_text("Save as", name, sizeof name) || name[0] == 0))
        return;
    xfer_window("Download");
    xfer_finish(xfer_recv(proto, dl_path, name, xfer_poll));
}

void send_bytes(const char *s)
{
    if (chat_on && cf.chat_wrap && tt.x >= COLS - 2 && s[0] > ' ' && s[1] == 0)
        wrap_chat();
    {
        const char *p;
        for (p = s; *p; p++)
#ifdef RETERM_WIN
            uart_putkey(xlat_out[(unsigned char)*p]);
#else
            uart_putc(xlat_out[(unsigned char)*p]);
#endif
    }
    if (local_echo)
        term_write(&tt, s, strlen(s));
    if (capture != NULL && cf.keys_cap) {
        if (cf.special_cap)
            for (; *s; s++)
                fprintf(capture, "[%c,%d]", *s >= 32 ? *s : '.', (unsigned char)*s);
        else
            fputs(s, capture);
    }
    dirty = 1;
}

static void send_arrow(char code)
{
    char s[4];
    if (tt.emu == EMU_VT52)
        sprintf(s, "\x1b%c", code);
    else
        sprintf(s, "\x1b%c%c", tt.app_cursor ? 'O' : '[', code);
    uart_puts(s);
}

static void send_mapped(const char *text)
{
    if (strnicmp(text, "@DIAL", 5) == 0) {
        const char *p = text + 5;
        int n, used;
        while (sscanf(p, "%d%n", &n, &used) == 1) {
            p += used;
            if (host_dial(n))
                break;
        }
        return;
    }
    send_bytes(text);
}

/* name NULL uses the configured capture file */
void capture_open(const char *name)
{
    char path[80], msg[50];
    join_path(path, cf.capture_dir, name != NULL ? name : cf.capture_file);
    capture = fopen(path, cf.over_cap && !(name != NULL && cf.app_cap) ? "wb" : "ab");
    sprintf(msg, capture != NULL ? "Capturing to %.34s" : "Could not open %.34s", path);
    note(msg);
    dirty = 1;
}

void toggle_capture(void)
{
    if (capture != NULL) {
        fclose(capture);
        capture = NULL;
        note("Capture closed");
        dirty = 1;
    } else {
        capture_open(NULL);
    }
}

static int simulate, sim_codes; /* Alt-M: what is typed goes to the screen */

static void terminal_key(unsigned k)
{
    char s[2];
    int c;
    const char *mapped = kbd_lookup(k);

    if (simulate && (k & 0xFF) != 0) {
        static int caret;
        c = k & 0xFF;
        if (sim_codes && c == '^' && !caret) {
            caret = 1;
        } else {
            receive(caret && c >= '@' ? toupper(c) & 31 : c);
            caret = 0;
        }
        return;
    }
    if (doorway_on && (k & 0xFF) == 0) {    /* DOORWAY programs read scan codes */
        uart_putc(0);
        uart_putc((unsigned char)(k >> 8));
        return;
    }
    if (mapped != NULL) {
        send_mapped(mapped);
        return;
    }
    switch (k) {
    case K_UP:    send_arrow('A'); return;
    case K_DOWN:  send_arrow('B'); return;
    case K_RIGHT: send_arrow('C'); return;
    case K_LEFT:  send_arrow('D'); return;
    case K_PGUP:  upload(-1); return;
    case K_PGDN:  download(-1); return;
    case K_BS:
        uart_putc(tt.emu == EMU_VT100 || tt.emu == EMU_VT220 ? 0x7F : 8);
        return;
    }
    if (k & 0xFF) {
        s[0] = (char)(k & 0xFF);
        s[1] = 0;
        send_bytes(s);
    }
}

static void run_host(int once)
{
    int level;
    if (!uart_is_open())
        open_port();
    host_eof_holds = keyscript != NULL;
    level = host_mode(once);
    host_eof_holds = 0;
    if (level != 0 || once) {
        if (dump_path != NULL)
            dump_screen();
        leave(level);
    }
}

/* Puts values in the place of !P and the other codes. 0 when Esc stopped it. */
int expand_macros(const char *p, char *cmd, int size, int *flags, const char *files)
{
    char add[80];
    int o = 0, i;
    while (*p && o < size - 1) {
        if (*p != '!' || p[1] == 0) {
            cmd[o++] = *p++;
            continue;
        }
        add[0] = 0;
        if (strnicmp(p + 1, "CD", 2) == 0) {
            *flags |= RUN_CD;
            p += 3;
            continue;
        }
        i = atoi(p + 1);
        if (i == 25 || i == 30 || i == 43 || i == 50) {
            *flags = *flags & 255 | i << 8;
            p += 3;
            continue;
        }
        switch (toupper(p[1])) {
        case 'P': sprintf(add, "%d", cfg_port); *flags |= RUN_LINE; break;
        case 'C': sprintf(add, "%d", cfg_port - 1); break;
        case '0': strcpy(add, dl_path); break;
        case 'B': sprintf(add, "%ld", cfg_baud); break;
        case 'L': sprintf(add, "%ld", connect_bps > 0 ? connect_bps : cfg_baud); break;
        case 'I': sprintf(add, "%d", uart_irq(cfg_port)); break;
        case 'A': sprintf(add, "%u", uart_base(cfg_port)); break;
        case 'H': sprintf(add, "%X", uart_base(cfg_port)); break;
        case 'F': strcpy(add, files); break;
        case '@': strcpy(add, proto_list); break;
        case 'W': *flags |= RUN_WAIT; break;
        case 'E': *flags |= RUN_NOSHELL; break;
        case 'M': *flags |= RUN_SWAP; break;
        case 'Q':
            if (!ask_text("Parameters", add, sizeof add))
                return 0;
            break;
        }
        p += 2;
        if (o + (int)strlen(add) < size - 1) {
            strcpy(cmd + o, add);
            o += (int)strlen(add);
        }
    }
    cmd[o] = 0;
    return 1;
}

/* The program set up for Ctrl-Shift and a function key. */
void run_external(int n)
{
    char cmd[128];
    const char *p = cf.ext_cmd[n];
    int flags = 0;

    if (p[0] == 0) {
        note("No program is set up for that key (Alt-O, General options)");
        return;
    }
    if (stricmp(p, "@HELP") == 0) {
        help_index();
        return;
    }
    if (strnicmp(p, "@SCRIPT ", 8) == 0) {
        char name[60], *args;
        copy_field(name, p + 8, sizeof name);
        args = strchr(name, ' ');
        if (args != NULL)
            *args++ = 0;
        run_script(name, args != NULL ? args : "");
        return;
    }
    if (cf.no_shell) {
        note("DOS is switched off in the security menu");
        return;
    }
    if (expand_macros(p, cmd, sizeof cmd, &flags, ""))
        dos_run(cmd, flags);
}

void answer_call(void)
{
    ring_pending = 0;
    if (!uart_is_open() && !open_port())
        return;
    note("Answering");
    send_modem(cf.answer);
}

static void misc_command(void)
{
    static const char *const sims[2] = { "Keys", "Codes" };
    static const char *const sim_notes[2] = { "What you type", "The same, with ^[ for Escape" };
    int c, i;
    char s[2];
    switch (misc_menu()) {
    case MISC_RESET:
        if (uart_is_open() || open_port())
            send_modem(cf.init);
        break;
    case MISC_ANSWER: answer_call(); break;
    case MISC_HOST: run_host(0); break;
    case MISC_LOCK: keyboard_lock(); break;
    case MISC_BLANK: blank_screen(); break;
    case MISC_FAX: command_key(0x8C00); break;
    case MISC_DOWNLOADS: download_manager(); break;
    case MISC_SIMULATE:
        i = pick_list(28, 8, 14, NULL, "Simulation", sims, sim_notes, 2, 0, -1);
        if (i >= 0) {           /* characters go to the screen as if they had come in */
            simulate = !simulate;
            sim_codes = i;
            note(simulate ? "Simulation on: what you type is shown as if received" : "Simulation off");
        }
        break;
    case MISC_COUNTRIES: countries(); break;
    case MISC_ZONES: time_zones(); break;
    case MISC_PRIVACY:
        if (uart_is_open() || open_port())
            privacy();
        break;
    case MISC_BIRTH: birth_date(); break;
    case MISC_FOSSIL: fossil_menu(); break;
    case MISC_25: screen_lines(25); break;
    case MISC_30: screen_lines(30); break;
    case MISC_43: screen_lines(43); break;
    case MISC_CHAR:
        c = char_picker();
        if (c == 0) {
            uart_putc(0);
        } else if (c > 0) {
            s[0] = (char)c;
            s[1] = 0;
            send_bytes(s);
        }
        break;
    case MISC_SREG:
        if (uart_is_open() || open_port())
            s_registers();
        break;
    }
    dirty = 1;
}

void flip(int *setting, const char *what)
{
    char s[40];
    *setting = !*setting;
    sprintf(s, "%s %s", what, *setting ? "on" : "off");
    note(s);
    conf_changed();
}

static void send_login(const char *text, const char *what)
{
    char msg[40];
    if (text[0]) {
        uart_puts(text);
        uart_putc('\r');
    } else {
        sprintf(msg, "No %s for this system", what);
        note(msg);
    }
}

/* The phonebook entry's own login, else the active user's. */
const char *login_name(int password)
{
    const char *s = last_entry == NULL ? "" : password ? last_entry->pass : last_entry->user;
    if (s[0])
        return s;
    return password ? cf.pass[cf.active_user] : cf.user[cf.active_user];
}

void command_key(unsigned k)
{
    int i;
    switch (SC(k)) {
    case ALT_B: show_scrollback(); break;
    case ALT_M: misc_command(); break;
    case ALT_O:
        conf_menu();
        sig_setup();
        emu_setup();
        break;
    case ALT_Q:
        login_quit = 1;
        iemsi_pending = 0;
        note("Autologin stopped for this call");
        break;
    case ALT_7: flip(&cf.show_ctrl, "Change Ctrl"); break;
    case ALT_8: flip(&cf.show_alt, "Change Alt"); break;
    case ALT_9: flip(&cf.show_cs, "Change Sh+Ct"); break;
    case ALT_0: flip(&cf.auto_cap, "Auto capture"); break;
    case ALT_F1:
        left_page = (left_page + 1) % SL_COUNT;
        dirty = 1;
        break;
    case ALT_F2:
        right_page = (right_page + 1) % SR_COUNT;
        dirty = 1;
        break;
    case ALT_F4: iemsi_window(); break;
    case ALT_C: term_clear(&tt); dirty = 1; break;
    case ALT_D: phonebook(); break;
    case 0x8B:
        mail_load();
        if (mc.editor[0])
            dos_run(mc.editor, 0);
        else
            note("Set a mail editor first: Alt-O, Point system, Files");
        break;
    case 0x8C:
        if (lock_ok(LOCK_FAX))
            fax_menu();
        break;
    case ALT_E:
        local_echo = !local_echo;
        dirty = 1;
        break;
    case ALT_F:
        if (lock_ok(LOCK_FILES))
            fm_run();
        break;
    case ALT_A: smartnote(); break;
    case ALT_I: screen_image(); break;
    case ALT_K:
        if (cf.altk_info && !ui_scripted) {
            static int told;
            if (!told++) {
                open_modal();
                vbox(10, 8, 60, 7, "Alt-K");
                vstr(13, 10, "Move the bar over a word on the screen, make it longer", A_BOX);
                vstr(13, 11, "with +, and press Return. Alt-F9 gives it back later.", A_BOX);
                vstr(13, 13, "Alt-O, Toggles turns this message off", A_DIM);
                getkey();
                close_modal();
            }
        }
        string_grabber();
        break;
    case ALT_V: fast_menu(); break;
    case ALT_W: xlat_editor(); break;
    case ALT_EQ: kbd_editor(); break;
    case ALT_Y:
        chat_on = !chat_on;
        local_echo = chat_on;
        uart_puts(chat_on ? "**EMSI_CHTF5D4\r" : "**EMSI_TCH3C60\r");
        note(chat_on ? "Chat on" : "Chat off");
        break;
    case ALT_1:
        sound_on = !sound_on;
        note(sound_on ? "Sound on" : "Sound off");
        break;
    case ALT_2:
        music_on = !music_on;
        tt.music = music_on ? music_feed : NULL;
        music_reset();
        note(music_on ? "ANSI music on" : "ANSI music off");
        break;
    case ALT_3:
        status_on = !status_on;
        dirty = 1;
        break;
    case ALT_4:
        usage_on = !usage_on;
        note(usage_on ? "Usage log on" : "Usage log off");
        break;
    case ALT_F3:
        pause_on = !pause_on;
        pause_last = TICKS;
        note(pause_on ? "Pause: Return every 30 seconds" : "Pause off");
        break;
    case ALT_F5: file_tagger(); break;
    case ALT_F6: tag_menu(); break;
    case ALT_F9: hist_menu(); break;
    case ALT_F10: cd_player(); break;
    case ALT_F7:
        if (lock_ok(LOCK_POINT))
            point_menu();
        break;
    case ALT_F8:
        if (lock_ok(LOCK_HOST))
            run_host(0);
        break;
    case ALT_6:
        iemsi_enabled = !iemsi_enabled;
        note(iemsi_enabled ? "IEMSI on" : "IEMSI off");
        break;
    case ALT_J: dos_shell(); break;
    case ALT_G: script_manager(); break;
    case ALT_H:
        if (!cf.ask_h || !connected_to[0] || ask_yes_no("Hang up?"))
            hang_up();
        break;
    case ALT_N: send_login(login_name(0), "user name"); break;
    case ALT_S: send_login(login_name(1), "password"); break;
    case ALT_L: toggle_capture(); break;
    case ALT_P:
        if (lock_ok(LOCK_COMM))
            comm_params();
        break;
    case ALT_R:
        open_modal();
        i = dl_path_menu();
        close_modal();
        if (i >= 0) {
            copy_field(dl_path, cf.paths[i], sizeof dl_path);
            conf_changed();
        }
        break;
    case ALT_T: emulation_menu(&tt.emu); break;
    case ALT_U: show_info(); break;
    case ALT_X:     /* like Terminate, asks only with a call to lose */
        if ((!cf.ask_x && !connected_to[0]) || ask_yes_no("Exit RETERM?"))
            leave(0);
        break;
    case ALT_Z: show_help(); break;
    case ALT_5:
        tt.add_lf = !tt.add_lf;
        dirty = 1;
        break;
    default:
        note("RETERM does not have that key (see Alt-Z)");
    }
}

static int is_command(unsigned k)
{
    unsigned s = SC(k);
    if (k & 0xFF)
        return 0;
    return (s >= 0x10 && s <= 0x19) || (s >= 0x1E && s <= 0x26)
        || (s >= 0x2C && s <= 0x32) || (s >= 0x68 && s <= 0x71)     /* Alt-F1 to F10 */
        || (s >= 0x78 && s <= 0x83) || s == 0x8B || s == 0x8C;
}

static void usage(void)
{
    puts("RETERM [switches]\n"
#ifdef RETERM_WIN
         "  /PORT:n      COM port 1-255, or Telnet   /BAUD:n   line speed\n"
         "  /DIAL:addr   call an address, such as ssh://me@example.com\n"
#else
         "  /PORT:n      COM port 1-4          /BAUD:n   line speed\n"
#endif
         "  /LINE:8N1    data/parity/stop      /EMU:name ANSI VT-100 VT-220 VT-52 Avatar\n"
         "  /OPEN        open the port at start\n"
         "  /SCRIPT:name run a script; words after it are its parameters\n"
         "  /NC          start in the file manager\n"
         "  /HOST        start in host mode; /HOST1 ends after one call\n"
         "  /XLT:file    translation table     /KBD:file keyboard map\n"
         "  /MANUAL:file write the manual as one text file\n"
         "  /XLTFILE:table,file  translate a text file in place\n"
         "  /POINT       start in the mail window\n"
         "  /BOSS[:n]    call a boss and exit; /CALL:addr calls a system\n"
         "  /DL:path     download directory    /NOAUTO   no automatic Zmodem\n"
         "  /REPLAY:f    play a file through the emulator\n"
         "  /KEYS:f      take keys from a file of hex codes\n"
         "  /DUMP:f      with /KEYS, save the final screen to f");
    exit(1);
}

/* ---- services for scripts ---- */

void host_script_begin(void)
{
    script_running = 1;
    auto_saved = auto_enabled;
    auto_enabled = 0;
    dirty = 1;
}

void host_present(void)
{
    dirty = 1;
    present();
}

void host_script_end(void)
{
    script_running = 0;
    auto_enabled = auto_saved;
    auto_pending = 0;
    show_cursor = 1;
    host_present();
}

/* 0 no key, 1 a key, 2 the key waiting is Esc */
int host_key_ready(void)
{
    unsigned k;
    if (keyscript != NULL) {
        if (!have_peek) {
            if (fscanf(keyscript, "%x", &peek_key) != 1) {
                if (host_eof_holds)
                    return 0;
                /* a script still waiting when the keys run out ends the run */
                host_present();
                if (dump_path != NULL)
                    dump_screen();
                leave(0);
            }
            have_peek = 1;
        }
        k = peek_key;
    } else {
        if (!key_ready())
            return 0;
        k = key_ready();
    }
    return k == K_ESC ? 2 : 1;
}

unsigned host_read_key(void)
{
    if (keyscript != NULL) {
        host_key_ready();
        have_peek = 0;
        return peek_key;
    }
    return key_read();
}

void host_hangup(void) { hang_up(); }

int host_dial_number(const char *name, const char *number)
{
    static entry_t e;
    book_defaults(&e);
    copy_field(e.name, name, sizeof e.name);
    copy_field(e.number, number, sizeof e.number);
    PORT_PUT(e.port, cfg_port);
    sprintf(e.baud, "%ld", cfg_baud);
    copy_field(e.line, cfg_line, sizeof e.line);
    strcpy(e.emu, term_emu_names[tt.emu]);
    return dial(&e);
}

void host_hangup_line(void)
{
    unsigned long t;
    uart_dtr(0);
    t = TICKS;
    while (SINCE(t) < 18)
        ;
    uart_dtr(1);
}

void host_reopen(void)
{
    open_port();
}

int host_dial(int n)
{
    static entry_t e;
    if (n < 1 || n > book_n)
        return 0;
    e = book[n - 1];
    return dial(&e);
}

const char *host_user(int password)
{
    if (last_entry == NULL)
        return "";
    return password ? last_entry->pass : last_entry->user;
}

int host_port(void) { return cfg_port; }
long host_baud(void) { return cfg_baud; }
const char *host_line(void) { return cfg_line; }

int host_open(int port, long baud, const char *line)
{
    char copy[4];
    copy_field(copy, line, sizeof copy);
    cfg_port = port;
    cfg_baud = baud;
    strcpy(cfg_line, copy);
    return open_port();
}

void host_exit(int level) { leave(level); }

void host_cursor(int on)
{
    show_cursor = on != 0;
    dirty = 1;
}

void host_main_loop(unsigned times)
{
    while (times-- > 0) {
        pump();
        host_present();
    }
}

int host_transfer(int is_upload, int proto, const char *file)
{
    int rc;
    xfer_window(is_upload ? "Upload" : "Download");
    rc = is_upload ? xfer_send(proto, file, 1, xfer_poll) : xfer_recv(proto, dl_path, file, xfer_poll);
    close_modal();
    return rc == 0 ? 0 : 1;
}

void host_set_terminal(int slot)
{
    if (slot >= 1 && slot <= EMU_COUNT)
        tt.emu = slot - 1;
}

/* A missing floppy or full printer fails the call instead of asking
 * "Abort, Retry, Fail" across the screen. */
#ifndef RETERM_WIN
#pragma disable_message(303)
#endif
static int __far critical_error(unsigned deverr, unsigned errcode, unsigned far *header)
{
    return _HARDERR_FAIL;
}

void ui_outside(int leaving)
{
    if (leaving) {
        vfill(0, 0, COLS, scr_lines, ' ', 7);
        ui_flush();
        cursor_to(0, 0);
        cursor_shape(1);
        if (cf.other_mode)
            screen_mode(cf.other_mode);
    } else {
        unsigned char far *rows = (unsigned char far *)MK_FP(0x40, 0x84);
        if (cf.other_mode || (scr_lines != 25 && *rows + 1 != scr_lines)) {
            int keep = scr_lines;
            screen_lines(scr_lines == 50 ? 43 : scr_lines);
            if (scr_lines != keep)
                scr_change(25);
        } else {
            screen_setup();
        }
        hw_forget();
        cursor_shape(0);
    }
}

/* Shades and bright backgrounds: a mode change loses them. */
void screen_setup(void)
{
    union REGS r;
    if (cf.palette)
        pal_apply(cf.palette);
    if (cf.intensity) {
        r.x.ax = 0x1003;
        r.x.bx = 0;
        int86(0x10, &r, &r);
    }
}

/* The terminal takes the lines the display has now. Not inside a window. */
void scr_change(int lines)
{
    int old = ROWS, keep, i;
    cell_t far *cells, far *saved;
    scr_lines = lines;
    cells = (cell_t far *)_fmalloc(TERM_BYTES);
    saved = (cell_t far *)_fmalloc(SCREEN_BYTES);
    if (cells == NULL || saved == NULL) {
        if (cells != NULL)
            _ffree(cells);
        scr_lines = old + 1;
        note("Not enough memory for that many lines");
        return;
    }
    for (i = 0; i < COLS * ROWS; i++)
        cells[i] = MK_CELL(' ', 7);
    /* the lines above the cursor matter most when there are fewer now */
    i = tt.y >= ROWS ? tt.y - ROWS + 1 : 0;
    keep = old - i < ROWS ? old - i : ROWS;
    _fmemcpy(cells, shadow + i * COLS, keep * COLS * 2);
    tt.y -= i;
    _ffree(shadow);
    _ffree(saved_screen);
    shadow = cells;
    saved_screen = saved;
    if (in_modal)
        _fmemcpy(saved_screen, vid, SCREEN_BYTES);
    term_resize(&tt, shadow, ROWS);
#ifdef RETERM_WIN
    uart_screen(COLS, ROWS);
#endif
    hw_forget();
    dirty = 1;
}

/* Ctrl-Shift-F1 to F12, which the BIOS reports as Ctrl-F1 to F12. */
static int external_key(unsigned k)
{
    if ((*(unsigned char far *)MK_FP(0x40, 0x17) & 3) == 0)
        return -1;
    if (k >= 0x5E00 && k <= 0x6700 && (k & 0xFF) == 0)
        return (k >> 8) - 0x5E;
    return k == 0x8900 ? 10 : k == 0x8A00 ? 11 : -1;
}

/* With SHARE loaded, the driver of a MiSTer shared folder gives a second open file the
 * identity of the first, so data is read from and written to the wrong one. This
 * program stays open for its overlays, so check before anything else is opened. */
static int files_mixed_up(const char *self)
{
#ifdef RETERM_WIN
    return 0;
#else
    char other[80], *name;
    union REGS r;
    int a, b, bad = 0;

    r.w.ax = 0x1000;                /* SHARE there? */
    int86(0x2F, &r, &r);
    if (r.h.al != 0xFF || self[1] != ':' || strlen(self) > sizeof other - 13)
        return 0;
    r.w.ax = 0x4409;                /* a network drive? */
    r.h.bl = (self[0] & 0x1F);
    intdos(&r, &r);
    if (r.w.cflag || !(r.w.dx & 0x1000))
        return 0;
    strcpy(other, self);
    name = strrchr(other, '\\');
    if (name == NULL)
        return 0;
    strcpy(name + 1, "RTCHECK.$$$");
    if (_dos_creat(other, _A_NORMAL, &b))
        return 0;
    _dos_close(b);
    if (_dos_open(self, O_RDONLY, &a) == 0) {
        if (_dos_open(other, O_RDONLY, &b) == 0) {
            bad = filelength(b) != 0;       /* it is empty */
            _dos_close(b);
        }
        _dos_close(a);
        if (bad)                    /* or DOS refuses to delete; main() stops now */
            while (--a > 4)
                _dos_close(a);      /* the overlay file */
    }
    unlink(other);
    return bad;
#endif
}

int main(int argc, char **argv)
{
    union REGS r;
    const char *start_xlt = NULL, *start_kbd = NULL;
    int i, j, want_open = 0, commander = 0, host_start = 0, mail_start = 0;
    const char *mail_arg = "";
#ifdef RETERM_WIN
    const char *dial_arg = NULL;
#endif
    unsigned k;

    if (files_mixed_up(argv[0])) {
        puts("RETERM cannot run from this drive while SHARE is loaded. On such a drive,\n"
             "SHARE makes DOS mix up open files, so data could end up in the wrong file.\n"
             "Take the SHARE line out of AUTOEXEC.BAT and restart, or run RETERM from C:.");
        return 1;
    }
    conf_defaults();
    want_open = conf_load();    /* before the options, which override it */
    usage_on = cf.open_log;
    tt.emu = cf.terminal;
    copy_field(dl_path, cf.paths[0][0] ? cf.paths[0] : ".", sizeof dl_path);
    left_page = cf.left_off;
    right_page = cf.right_off;
    key_at = TICKS;
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (a[0] != '/' && a[0] != '-')
            usage();
        a++;
        if (strnicmp(a, "PORT:", 5) == 0)
            cfg_port = port_number(a + 5);
        else if (strnicmp(a, "BAUD:", 5) == 0)
            cfg_baud = atol(a + 5);
        else if (strnicmp(a, "LINE:", 5) == 0)
            copy_field(cfg_line, a + 5, sizeof cfg_line);
        else if (stricmp(a, "OPEN") == 0)
            want_open = 1;
        else if (strnicmp(a, "SCRIPT:", 7) == 0) {
            copy_field(script_name, a + 7, sizeof script_name);
            for (j = i + 1; j < argc; j++)
                if (strlen(script_args) + strlen(argv[j]) + 2 < sizeof script_args) {
                    strcat(script_args, argv[j]);
                    strcat(script_args, " ");
                }
            break;
        } else if (strnicmp(a, "MANUAL:", 7) == 0) {
            printf("%d chapters written\n", manual_compile(a + 7));
            return 0;
        } else if (strnicmp(a, "XLTFILE:", 8) == 0) {
            char *comma = strchr(a + 8, ',');
            xlat_reset();
            if (comma == NULL)
                usage();
            *comma = 0;
            return text_translate(a + 8, comma + 1) ? 0 : 1;
        } else if (strnicmp(a, "XLT:", 4) == 0) {
            start_xlt = a + 4;
        } else if (strnicmp(a, "KBD:", 4) == 0) {
            start_kbd = a + 4;
        } else if (stricmp(a, "POINT") == 0) {
            mail_start = 1;
        } else if (strnicmp(a, "BOSS", 4) == 0) {
            mail_start = 2;
            mail_arg = a[4] == ':' ? a + 5 : "0";
        } else if (strnicmp(a, "CALL:", 5) == 0) {
            mail_start = 3;
            mail_arg = a + 5;
#ifdef RETERM_WIN
        } else if (strnicmp(a, "DIAL:", 5) == 0) {
            dial_arg = a + 5;
#endif
        } else if (stricmp(a, "NC") == 0) {
            commander = 1;
        } else if (stricmp(a, "HOST") == 0) {
            host_start = 1;
        } else if (stricmp(a, "HOST1") == 0) {
            host_start = 2;
        } else if (stricmp(a, "NOAUTO") == 0)
            auto_enabled = 0;
        else if (strnicmp(a, "DL:", 3) == 0)
            copy_field(dl_path, a + 3, sizeof dl_path);
        else if (strnicmp(a, "REPLAY:", 7) == 0)
            replay = fopen(a + 7, "rb");
        else if (strnicmp(a, "KEYS:", 5) == 0)
            keyscript = fopen(a + 5, "r");
        else if (strnicmp(a, "DUMP:", 5) == 0)
            dump_path = a + 5;
        else if (strnicmp(a, "EMU:", 4) == 0)
            continue;
        else
            usage();
        if ((strnicmp(a, "REPLAY:", 7) == 0 && replay == NULL)
            || (strnicmp(a, "KEYS:", 5) == 0 && keyscript == NULL)) {
            printf("Cannot open %s\n", strchr(a, ':') + 1);
            return 1;
        }
    }

    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    vid = (cell_t far *)MK_FP(r.h.al == 7 ? 0xB000 : 0xB800, 0);

    if (cf.scr_size == 2 && cf.start_mode)
        screen_mode(cf.start_mode);
    if (cf.indirect || cf.snow) {
        hw_vid = vid;
        vid = (cell_t far *)_fmalloc(COLS * 50 * 2);
        hw_seen = (cell_t far *)_fmalloc(COLS * 50 * 2);
        if (vid == NULL || hw_seen == NULL) {
            vid = hw_vid;
            hw_vid = NULL;
        } else {
            _fmemcpy(vid, hw_vid, SCREEN_BYTES);
            hw_forget();
        }
    }
    shadow = (cell_t far *)_fmalloc(TERM_BYTES);
    saved_screen = (cell_t far *)_fmalloc(SCREEN_BYTES);
    if (shadow == NULL || saved_screen == NULL) {
        puts("Not enough memory");
        return 1;
    }
    _harderr(critical_error);
    ui_scripted = keyscript != NULL;
    signal(SIGINT, SIG_IGN);    /* Ctrl-C belongs to the remote system */
    signal(SIGBREAK, SIG_IGN);
    atexit(shutdown_all);

    xlat_reset();
    if (start_xlt == NULL && cf.xlt_file[0])
        start_xlt = cf.xlt_file;
    if (start_xlt != NULL && !xlat_load(start_xlt))
        puts("Cannot load the translation table");
    if (start_kbd != NULL && !kbd_load(start_kbd))
        puts("Cannot load the keyboard file");
    term_init(&tt, shadow, COLS, ROWS);
    tt.emu = cf.terminal;
    tt.reply = on_reply;
    tt.bell = on_bell;
    for (i = 1; i < argc; i++)
        if (strnicmp(argv[i] + 1, "EMU:", 4) == 0)
            for (j = 0; j < EMU_COUNT; j++)
                if (stricmp(argv[i] + 5, term_emu_names[j]) == 0)
                    tt.emu = j;

    tt.doorway = on_doorway;
    tt.print = on_print;
    if (cf.sb_kb != 64)
        term_scrollback(&tt, cf.sb_kb);
    sig_setup();
    emu_setup();
    if (cf.scr_size == 1)
        screen_lines(43);
    screen_setup();
    if (!ui_scripted && !script_name[0] && !host_start && !mail_start) {
        if (cf.open_scr)
            opening_screen();
        if (cf.prg_pw[0]) {
            char pw[16];
            pw[0] = 0;
            ui_hide = 1;
            i = ask_text("Password", pw, sizeof pw) && stricmp(pw, cf.prg_pw) == 0;
            ui_hide = 0;
            if (!i)
                leave(1);
        }
    }
    if (cf.save_sb && !ui_scripted)
        sb_load();
    book_load();
    if (cf.save_tags)
        tags_keep(0);
    if (cf.ask_dev && !ui_scripted) {
        char text[PORT_MENU][12];
        const char *ports[PORT_MENU], *about[PORT_MENU];
        for (i = j = 0; i < PORT_MENU; i++) {
            sprintf(text[i], "%d %s", i + 1, port_name(PORT_AT(i)));
            ports[i] = text[i];
            about[i] = i > 3 ? "Calls addresses" : uart_probe(COM_SLOT(i)) ? "Serial port" : "Not found";
            if (PORT_AT(i) == cfg_port)
                j = i;
        }
        i = pick_list(16, 8, 10, NULL, "Start device", ports, about, PORT_MENU, j, -1);
        if (i >= 0)
            cfg_port = PORT_AT(i);
        want_open = 1;
    }
    if (want_open)
        open_port();
    if (cf.force_init && uart_is_open())
        send_modem(cf.init);
    if (script_name[0])
        run_script(script_name, script_args);
    if (host_start)
        run_host(host_start == 2);
    if (mail_start) {
        faddr to;
        int rc = 0;
        if (!uart_is_open())
            open_port();
        mail_load();
        if (mail_start == 1)
            point_menu();
        else if (mail_start == 2)
            rc = mail_call_boss(atoi(mail_arg));
        else
            rc = faddr_parse(mail_arg, &to) ? mail_call_addr(&to) : -1;
        if (dump_path != NULL)
            dump_screen();
        leave(rc != 0 ? 1 : 0);
    }
    if (commander) {
        fm_run();
        if (dump_path != NULL)
            dump_screen();
        leave(0);
    }

    if (cf.save_hist)
        hist_load();
#ifdef RETERM_WIN
    if (dial_arg != NULL)
        host_dial_number(dial_arg, dial_arg);
    else
#endif
    if (cf.start_phone)
        phonebook();
    for (;;) {
        if (go_phone && !connected_to[0]) {
            go_phone = 0;
            phonebook();
        }
        k = getkey();
        if (iemsi_pending) {
            iemsi_pending = 0;
            if (!login_quit && login_name(0)[0])
                iemsi_client(login_name(0), login_name(1));
            if (k == K_LINE)
                continue;
        }
        if (k == K_LINE) {
            if (ring_pending)
                answer_call();
            else if (carrier_lost())
                call_over("Carrier lost");
            continue;
        }
        if (k == K_AUTO) {
            int kind = auto_pending;
            auto_pending = 0;
            if (kind >= 3)
                proto_run(kind - 3, 0);
            else if (kind == 1)
                download(P_ZMODEM);
            else if (cf.auto_upload && (!upload_left || SINCE(left_at) > 91)) {
                /* a receiver repeats itself: after Esc tell it to stop, and
                   let what it had already sent go by for five seconds */
                upload(P_ZMODEM);
                if (upload_left)
                    uart_puts("\x18\x18\x18\x18\x18\x18\x18\x18\b\b\b\b\b\b\b\b");
            }
        } else if (doorway_on && (k & 0xFF) == 0) {     /* all of them, Alt-X too */
            terminal_key(k);
        } else if (k == CTRL_END) {
            uart_break();
        } else if (k == SHIFT_F1_HELP) {
            help_index();
        } else if (external_key(k) >= 0) {
            run_external(external_key(k));
        } else if (is_command(k)) {
            command_key(k);
            /* the fast menu picks a command for us */
            if (fast_menu_key != 0) {
                unsigned chosen = fast_menu_key;
                fast_menu_key = 0;
                command_key(chosen);
            }
        }
        else
            terminal_key(k);
    }
}
