/* What the parts of the terminal share: its state and its services. */
#ifndef APP_H
#define APP_H

#include <stdio.h>
#include "ui.h"

extern int scr_lines;           /* 25, 30, 43 or 50; windows use the first 25 */
#define ROWS (scr_lines - 1)    /* terminal rows; the status line is below them */
#define SCREEN_BYTES (COLS * scr_lines * 2)
#define TERM_BYTES   (COLS * ROWS * 2)

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define K_LINE 0xFFFDU       /* not a key: the line rang, or lost its carrier */

/* keys are (scan << 8) | ascii, as INT 16h reports them */
#define SC(k)    ((unsigned)(k) >> 8)

#define ALT_B 0x30
#define ALT_C 0x2E
#define ALT_D 0x20
#define ALT_E 0x12
#define ALT_F 0x21
#define ALT_A 0x1E
#define ALT_I 0x17
#define ALT_K 0x25
#define ALT_V 0x2F
#define ALT_W 0x11
#define ALT_Y 0x15
#define ALT_1 0x78
#define ALT_2 0x79
#define ALT_3 0x7A
#define ALT_4 0x7B
#define ALT_EQ 0x83
#define ALT_F3 0x6A
#define ALT_F5 0x6C
#define ALT_F6 0x6D
#define ALT_F9 0x70
#define ALT_F10 0x71
#define CTRL_END 0x7500
#define SHIFT_F1_HELP 0x5400
#define ALT_F7 0x6E
#define ALT_F8 0x6F
#define ALT_6 0x7D
#define ALT_G 0x22
#define ALT_H 0x23
#define ALT_J 0x24
#define ALT_N 0x31
#define ALT_S 0x1F
#define ALT_L 0x26
#define ALT_P 0x19
#define ALT_R 0x13
#define ALT_T 0x14
#define ALT_U 0x16
#define ALT_X 0x2D
#define ALT_Z 0x2C
#define ALT_M 0x32
#define ALT_O 0x18
#define ALT_Q 0x10
#define ALT_7 0x7E
#define ALT_8 0x7F
#define ALT_9 0x80
#define ALT_0 0x81
#define ALT_F1 0x68
#define ALT_F2 0x69
#define ALT_F4 0x6B
#define ALT_5 0x7C

#define MAX_ENTRIES 100

/* COM ports: Windows has many, and numbers them as it likes. COM_SLOT is the port behind
 * line i of a menu that has room for four. */
#ifdef RETERM_WIN
#define COM_MAX 255
#define PORT_MAX TELNET_PORT
#define PORT_MENU 5             /* and below them the telnet port */
#define PORT_AT(i) ((i) < 4 ? COM_SLOT(i) : TELNET_PORT)
#define PORT_PUT(s, p) port_put(s, p)
#define PORT_SIZE 7
#define BAUD_MAX 4000000L
#define COM_SLOT(i) uart_slot(i)
#define COM_NEXT(p) uart_next(p)
int uart_slot(int i);
int uart_next(int port);
int port_number(const char *s);          /* a number, or Telnet */
void port_put(char *out, int port);
#else
#define COM_MAX 4
#define PORT_MAX 4
#define PORT_MENU 4
#define PORT_AT(i) COM_SLOT(i)
#define PORT_PUT(s, p) sprintf(s, "%d", p)
#define PORT_SIZE 2
#define port_number atoi
#define BAUD_MAX 115200L
#define COM_SLOT(i) ((i) + 1)
#define COM_NEXT(p) ((p) % 4 + 1)
#endif
const char *port_name(int port);        /* COM1 and so on */
const char *port_device(int port);

typedef struct {
    char name[31];
    char number[NUMBER_SIZE];
    char port[PORT_SIZE];
    char baud[7];
    char line[4];       /* e.g. 8N1 */
    char emu[8];
    char user[31];
    char pass[21];
    char script[13];
    char capture[13];
    unsigned connects;
    long secs, cost;    /* online so far, and what it cost in hundredths */
    unsigned long last; /* yyyymmdd of the last call, 0 never */
    long bps;           /* speed of the last connection */
    unsigned long up, down;     /* kilobytes */
    unsigned char color;        /* 0: the usual one */
    char comment[2][31], dlpath[31], hours[12], kbd[13], xlt[13];
    char tagged;        /* saved in RETERM.TBK */
} entry_t;

extern entry_t book[MAX_ENTRIES];
extern int book_n;
extern entry_t *last_entry;
extern term_t tt;
extern cell_t far *shadow;
extern cell_t far *dialer_cells;
extern int modem_ok;
void connect_noted(void);
extern int in_modal, dirty, local_echo, modem_event, dialing, login_quit, ring_pending, carrier_seen;
extern int left_page, right_page, dialer_up, auto_pending, script_running, iemsi_pending, isi_reading;
extern int doorway_on, chat_on, music_on, xfer_was_upload;
extern FILE *capture, *replay, *keyscript;
extern const char *dump_path;
extern unsigned long online_since, key_at;
extern char connected_to[31], match_tail[16], dl_path[60], script_name[60];

/* main.c */
void frame_title(int x, int y, const char *s);
void draw_status(void);
void ui_flush(void);            /* to the screen, when drawing goes through the BIOS */
void scr_change(int lines);     /* the display has this many lines now */
void screen_setup(void);        /* shades and blinking, after a mode change */
void emu_setup(void);           /* the settings of the terminal in use */
void present(void);
void receive(int c);
void pump(void);
void flash(void);
void on_bell(void);
void leave(int code);
void dump_screen(void);
unsigned read_key_bios(int *got);
void online_text(char *s);
void num_lock(int on);
int  carrier_lost(void);
void join_path(char *out, const char *dir, const char *name);
void copy_field(char *dst, const char *src, unsigned size);
int  ask_yes_no(const char *q);
int  parse_line(const char *s, int *bits, char *parity, int *stop);
int  wait_ticks(unsigned ticks);        /* 0 when Esc cut it short */
void send_modem(const char *s);
void call_stats(int connects, long secs, long cost);
void call_over(const char *why);
void hang_up(void);
void dos_shell(void);
void capture_open(const char *name);
void toggle_capture(void);
void run_script(const char *name, const char *args);
const char *script_path(const char *name);
int  pick_list(int x, int y, int split, const char *left, const char *right,
               const char *const *names, const char *const *notes, int n, int cur, int mark);
void upload(int proto);
void download(int proto);
void send_bytes(const char *s);
int  need_line(void);
void run_external(int n);
int  expand_macros(const char *p, char *cmd, int size, int *flags, const char *files);
void answer_call(void);
void flip(int *setting, const char *what);
const char *login_name(int password);
void run_after(const char *command);
void command_key(unsigned k);

/* phone.c */
void book_defaults(entry_t *e);
void book_load(void);
int  book_save(void);
int  book_store(void);
int  entry_form(entry_t *e, const char *title);
void phonebook(void);

/* dialer.c */
int  dial(entry_t *e);
void dial_list(entry_t *only);
void dialer_draw(void);

/* panels.c */
void script_manager(void);

#endif
