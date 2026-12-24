/* Terminal emulation engine: ANSI, VT-100, VT-220, VT-52 and Avatar.
 * Cells are CP437 character + CGA attribute, in video memory layout. */
#ifndef TERM_H
#define TERM_H

typedef unsigned short cell_t;

#define MK_CELL(ch, attr) ((cell_t)(((unsigned)(attr) << 8) | (unsigned char)(ch)))
#define CELL_CH(c)        ((unsigned char)((c) & 0xFF))
#define CELL_ATTR(c)      ((unsigned char)((c) >> 8))

enum { EMU_ANSI, EMU_VT100, EMU_VT220, EMU_VT52, EMU_AVATAR, EMU_COUNT };

#define TERM_MAXPARAM 16
#define SB_CHUNKS     16
#define SB_CHUNK_ROWS 50
#define SB_LEAVE      92160UL

typedef struct {
    int x, y, fg, bg, bold, blink, rev, g0, g1, gl;
} term_saved;

typedef struct term {
    cell_t far *cells;
    cell_t far *alt;        /* saved main screen while the alternate is up */
    int alt_active;
    int w, h, x, y;
    int emu;
    int add_lf;
    int scroll_off, bs_erase, home_attr;    /* set by the terminal setup */
    int cursor_on, app_cursor;
    int fg, bg, bold, blink, rev;
    int top, bot;
    int wrap_pending, autowrap, origin, insert;
    int g0, g1, gl;         /* non-zero selects DEC line drawing */
    term_saved save;

    int state, np, cur, have_cur, priv, charset_g, avt_ch, avt_row, y1;
    int params[TERM_MAXPARAM];
    unsigned char last_ch;  /* for ESC [ n b, which repeats it */

    void (*reply)(const char *s);
    void (*bell)(void);
    void (*doorway)(int on);        /* ESC [ = 255 h and l */
    void (*print)(int c);           /* between ESC [ 5 i and ESC [ 4 i; -1 ends it */
    int printing;
    void (*music)(int c);   /* set to enable ANSI music; -1 ends a tune */

    /* scrollback: a ring of rows held in far chunks */
    cell_t far *sb[SB_CHUNKS];
    unsigned sb_cap, sb_head, sb_count;
    unsigned long sb_total;
} term_t;

void term_init(term_t *t, cell_t far *cells, int w, int h);
void term_scrollback(term_t *t, int kb);        /* 0 gives the memory back */
void term_resize(term_t *t, cell_t far *cells, int h);  /* the caller has moved the text */
void term_free(term_t *t);
void term_reset(term_t *t);
void term_clear(term_t *t);
void term_putc(term_t *t, unsigned char b);
void term_write(term_t *t, const char far *p, unsigned n);
unsigned char term_attr(term_t *t);
void term_row_text(term_t *t, int y, char *out);

/* row 0 is the oldest retained line */
cell_t far *term_sb_row(term_t *t, unsigned row);

extern const char *const term_emu_names[EMU_COUNT];

#endif
