/* What the Windows files offer to RETERM and to each other. No types from
 * windows.h here, because its names clash with RETERM's. */
#ifndef WIN_H
#define WIN_H

/* machine.c: the window, keyboard, clock and sound */
void win_idle(int ms);                  /* returns at once when a key or data comes in */
void win_wake(void);                    /* ends win_idle early */
extern int win_run_waits;               /* the next program's window waits for a key */
int  win_headless(void);

/* files.c */
int  win_truename(const char *path, char *out, int size);
void win_drive_dir(int drive, char *out, int size);     /* 0 is A: */

/* line.c: calls over a network */
enum { LS_CLOSED, LS_CALLING, LS_ASK, LS_UP, LS_ENDED, LS_FAILED };
enum { ASK_NONE, ASK_NEW_HOST, ASK_CHANGED_HOST, ASK_USER, ASK_SECRET, ASK_TEXT };
int  line_call(int kind, const char *host, int port, const char *user, const char *pass,
               const char *term, int cols, int rows, int text);
int  line_state(char *text, int size);  /* what it does now, asks, or why it failed */
int  line_asks(char *title, int size);
void line_answer(int yes, const char *text);
enum { TEXT_AUTO, TEXT_UTF8, TEXT_CP437 };

/* netdial.c */
int  net_address(const char *number);   /* 1 for an address, 0 for a phone number */
int  net_begin(const char *number, const char *user, const char *pass, int emu);
void net_terminal(void);                /* tells the telnet port about the terminal */
int  net_step(void);                    /* 1 connected, 0 not yet, -1 failed, -2 given up */
const char *net_problem(void);
extern int net_asked;

/* between line.c and ssh.c */
struct line;
int  ln_stopping(struct line *l);
void ln_status(struct line *l, const char *fmt, ...);
int  ln_ask(struct line *l, int what, const char *title, const char *text, char *out, int size); /* 1 yes */
void ln_up(struct line *l);
int  ln_rx_room(struct line *l);
void ln_rx(struct line *l, const char *p, int n);
int  ln_tx(struct line *l, char *p, int n);             /* takes what is to be sent */
int  ln_wait(struct line *l, int want_write, int ms);
int  ln_resized(struct line *l, int *cols, int *rows);
int  ln_draining(struct line *l);                       /* closing: send the rest and end */
const char *ln_host(struct line *l);
int  ln_port(struct line *l);
const char *ln_user(struct line *l);
const char *ln_pass(struct line *l);
const char *ln_term(struct line *l);
void ssh_run(struct line *l, uintptr_t sock);           /* returns when the call is over */
#endif
