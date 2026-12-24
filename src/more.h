/* Services shared by the later parts of RETERM: share.c stays in memory, the
 * others are overlays that are read from disk when one of them is called. */
#ifndef MORE_H
#define MORE_H

#include <stdio.h>
#include <dos.h>
#include "app.h"

/* share.c */
FILE *sec_open(const char *name);       /* reads plain and scrambled files alike */
char *sec_gets(char *s, int size, FILE *f);
FILE *sec_create(const char *name);
void sec_printf(FILE *f, const char *fmt, ...);
enum { RUN_SWAP = 1, RUN_NOSHELL = 2, RUN_WAIT = 4, RUN_CD = 8, RUN_LINE = 16 };   /* and 256 times the lines of the screen */
int  dos_run(const char *cmd, int flags);       /* NULL: an interactive shell */
void disk_flush(void);
int  sound_ok(void);
const char *util_path(const char *name);        /* in the utility directory if it is there */
cell_t far *push_screen(void);
void pop_screen(cell_t far *p);
void help_line(const char *s);
void time_text(char *out, int h, int m, int s);         /* s below 0: leave it out */
void date_out(char *out, int d, int m, int y);
void cost_text(char *out, long cost);
void ui_row(int x, int y);              /* where a menu's bar is */
extern int ui_opening;                  /* the next window is a new one */
unsigned mouse_key(void);               /* 0 when it has nothing to say */
int  in_span(const char *span, int now);        /* 08:00-17:00, now in minutes; empty is always */
void idle_checks(void);                 /* called while waiting for keys */
void slice(void);
int  lock_ok(int which);                /* 1 when the password was given or none is set */
void login_start(const char *mini);
void login_feed(int c);
void login_tick(void);
int  login_busy(void);
extern long connect_bps;
extern char connect_text[41];
extern int go_phone;

/* swap.asm */
typedef struct {
    char path[80], tail[130], file[80];
    unsigned method;                    /* 1 disk, 2 XMS */
    unsigned psp, result;
} swap_block;
swap_block far *swap_data(void);
int  swap_run(void);                    /* 0 when the program ran */

/* tools.c */
extern const char *const pal_names[10];
void pal_apply(int n);
void pal_fade(int out);
int  snd_play(const char *name);        /* 1 when the file was there */
void big_connect(void);
void opening_screen(void);
void closing_screen(void);
void snakes(void);
int  pw_easy(const char *pw, const char *name);
void pw_random(char *out, int n);
void blind_window(int first, const char *name, unsigned long size, unsigned long done, unsigned long cps,
                  unsigned errors, int hang);
void wrap_chat(void);
void capture_put(int c);
unsigned key_ready(void);      /* unlike the old BIOS call, this does not eat F11 and F12 */
void descriptions(const char *path);
void sb_save(void);
void sb_load(void);
void tags_keep(int save);
void screen_lines(int lines);           /* 25, 30 or 43 (50 on VGA) */
void screen_mode(int mode);
int  ascii_transfer(const char *path);
void color_pick(int *at);

/* editors.c: the pages behind Alt-O that are more than a list of settings */
void login_defaults(void);
void ed_names(void);
void ed_minis(void);
void ed_locks(void);
void ed_modem(void);
void ed_palette(void);
void ed_separators(void);
void ed_drives(void);
void ed_wilds(void);
void ed_protocols(void);
void ed_terminal(void);
void ed_host_ext(void);
void ed_address(void);
void ed_boss(void);
void ed_costs(void);
void ed_cost_keys(void);
void ed_calculator(void);
void ed_convert(void);
void ed_comports(void);
void check_irq(void);
int  find_modem(void);

/* proto.c */
extern char proto_list[80];
void proto_load(void);
void proto_save(void);
void proto_menu(void);
void proto_run(int slot, int up);

/* phonex.c */
int  plain_menu(const char *title, const char *const *rows, int n, int cur);      /* the row, or -1 */
void phone_import(void);
void phone_books(void);
void phone_other(void);
void phone_global(int cur);
void phone_sort(void);
void phone_voice(entry_t *e);
void phone_capture(entry_t *e);
void phone_note(entry_t *e);
entry_t *phone_manual(void);            /* whom to call, or NULL */
unsigned long day_number(int y, int m, int d);
void cost_book(long cost, int manual);  /* adds to the monthly and daily costs */
void phone_number(char *out, const char *in);   /* dialer.c: as it is dialed */
int  number_ask(const char *what, int *v, int lo, int hi);
extern char book_comment[41];
extern unsigned long book_lock;

/* world.c */
void countries(void);
void time_zones(void);
void privacy(void);
void birth_date(void);
void fossil_menu(void);
void file_lists(void);
void download_manager(void);
const char *wild_dir(const char *name);

/* fax.c */
void fax_menu(void);
void fax_config(void);          /* config.c */
int  fax_answer(void);          /* the line is a fax call: 1 when a fax came in */

#endif
