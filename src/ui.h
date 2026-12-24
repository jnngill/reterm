/* Screen and dialog services shared by the parts of RETERM. */
#ifndef UI_H
#define UI_H

#include "term.h"

#define COLS 80

/* Terminate's own default colours, read from its running screens. Alt-O can
 * change them, so they live in a table. */
#define UI_COLORS 10
extern unsigned char ui_col[UI_COLORS];
extern const unsigned char ui_col_default[UI_COLORS];
#define A_STATUS  ui_col[0]
#define A_STAT_HI ui_col[1]
#define A_BOX     ui_col[2]
#define A_FRAME   ui_col[3]
#define A_TITLE   ui_col[4]
#define A_HEAD    ui_col[5]
#define A_HOT     ui_col[6]
#define A_DIM     ui_col[6]
#define A_BAR     ui_col[7]
#define A_FIELD   ui_col[8]
#define A_SHADOW  ui_col[9]

#define K_ESC    0x011B
#define K_ENTER  0x1C0D
#define K_BS     0x0E08
#define K_TAB    0x0F09
#define K_UP     0x4800
#define K_DOWN   0x5000
#define K_LEFT   0x4B00
#define K_RIGHT  0x4D00
#define K_HOME   0x4700
#define K_END    0x4F00
#define K_PGUP   0x4900
#define K_PGDN   0x5100
#define K_INS    0x5200
#define K_DEL    0x5300
#define K_F10    0x4400
#define K_AUTO   0xFFFEU    /* not a key: an automatic transfer is due */

extern cell_t far *vid;

void vput(int x, int y, unsigned char ch, unsigned char attr);
void vstr(int x, int y, const char *s, unsigned char attr);
void vfill(int x, int y, int w, int h, unsigned char ch, unsigned char attr);
void vbox(int x, int y, int w, int h, const char *title);
void vframe(int x, int y, int w, int h, const char *left, const char *right);
void vshadow(int x, int y, int w, int h);
void vhot(int x, int y, const char *s, unsigned char attr, unsigned char hot);
void cursor_shape(int on);
void cursor_to(int x, int y);
void open_modal(void);
void close_modal(void);
void note(const char *s);
unsigned getkey(void);
#define NUMBER_SIZE 56          /* a phone number, or an address such as bbs.example.com:6400 */
int  ask_text(const char *title, char *s, int size);
int  ask_number(const char *title, char *s);    /* s holds NUMBER_SIZE */
unsigned edit_field(int x, int y, int w, char *s, int size);
void ui_outside(int leaving);       /* around a DOS command that takes the screen */

/* called repeatedly while getkey waits */
extern void (*ui_idle)(void);
extern int ui_hide;                 /* edit_field shows dots */
extern int auto_enabled, iemsi_enabled;
extern int ui_scripted;             /* keys come from /KEYS */

#endif
