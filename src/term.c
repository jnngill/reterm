#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <malloc.h>
#include <dos.h>
#include "term.h"

const char *const term_emu_names[EMU_COUNT] = { "ANSI", "VT-100", "VT-220", "VT-52", "Avatar" };

enum {
    ST_GROUND, ST_ESC, ST_CSI, ST_STRING, ST_STRING_ESC, ST_CHARSET, ST_HASH,
    ST_VT52_Y1, ST_VT52_Y2, ST_AVT_CH, ST_AVT_N, ST_AVT_CMD, ST_AVT_ATTR,
    ST_AVT_ROW, ST_AVT_COL, ST_MUSIC_CHECK, ST_MUSIC
};

/* ANSI colour numbers to CGA, whose red and blue bits are swapped */
static const unsigned char ansi_to_cga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

/* CP437 equivalents of DEC special graphics 0x5f-0x7e */
static const unsigned char dec_graphics[32] = {
    0x20, 0x04, 0xB1, 0x09, 0x0C, 0x0D, 0x0A, 0xF8,
    0xF1, 0x0A, 0x0B, 0xD9, 0xBF, 0xDA, 0xC0, 0xC5,
    0xC4, 0xC4, 0xC4, 0xC4, 0xC4, 0xC3, 0xB4, 0xC1,
    0xC2, 0xB3, 0xF3, 0xF2, 0xE3, 0xD8, 0x9C, 0xFA
};

unsigned char term_attr(term_t *t)
{
    int fg = t->rev ? t->bg : t->fg;
    int bg = t->rev ? t->fg : t->bg;
    unsigned char a = (unsigned char)(fg | (bg << 4));
    if (t->bold)
        a |= 8;
    if (t->blink)
        a |= 0x80;
    return a;
}

static void set_attr(term_t *t, unsigned char a)
{
    t->fg = a & 7;
    t->bg = (a >> 4) & 7;
    t->bold = (a & 8) != 0;
    t->blink = (a & 0x80) != 0;
    t->rev = 0;
}

static void fill(term_t *t, unsigned from, unsigned to)
{
    cell_t blank = MK_CELL(' ', term_attr(t));
    cell_t far *p = t->cells + from;
    while (from++ < to)
        *p++ = blank;
}

static void rowcopy(term_t *t, int dst, int src, int rows)
{
    _fmemmove(t->cells + (unsigned)dst * t->w, t->cells + (unsigned)src * t->w,
              (unsigned)rows * t->w * sizeof(cell_t));
}

void term_clear(term_t *t)
{
    fill(t, 0, (unsigned)t->w * t->h);
    t->x = t->y = 0;
    t->wrap_pending = 0;
}

void term_reset(term_t *t)
{
    t->fg = t->home_attr & 7; t->bg = t->home_attr >> 4 & 7; t->bold = (t->home_attr & 8) != 0;
    t->blink = t->rev = 0;
    t->top = 0; t->bot = t->h - 1;
    t->autowrap = 1; t->origin = t->insert = 0;
    t->g0 = t->g1 = t->gl = 0;
    t->cursor_on = 1; t->app_cursor = 0;
    t->state = ST_GROUND;
    t->alt_active = 0;
    memset(&t->save, 0, sizeof t->save);
    t->save.fg = 7;
    term_clear(t);
}

void term_init(term_t *t, cell_t far *cells, int w, int h)
{
    memset(t, 0, sizeof *t);
    t->home_attr = 7;
    t->cells = cells;
    t->w = w;
    t->h = h;
    term_scrollback(t, 64);
    term_reset(t);
}

/* Takes what scrollback the machine can spare, up to kb. The windows and tools
 * need memory of their own, so SB_LEAVE bytes stay free. */
void term_scrollback(term_t *t, int kb)
{
    int i;
    for (i = 0; i < SB_CHUNKS; i++) {
        if (t->sb[i] != NULL)
            _ffree(t->sb[i]);
        t->sb[i] = NULL;
    }
    t->sb_cap = t->sb_head = t->sb_count = 0;
    _heapmin();             /* what is free goes back to DOS, which is asked below */
    for (i = 0; i < SB_CHUNKS && (i + 1) * 8 <= kb; i++) {
        unsigned paras = 0;
        _dos_allocmem(0xFFFF, &paras);          /* fails, giving the largest free block */
        if (paras < (SB_LEAVE + 8192UL) / 16)
            break;
        t->sb[i] = (cell_t far *)_fmalloc(SB_CHUNK_ROWS * (unsigned)t->w * sizeof(cell_t));
        if (t->sb[i] == NULL)
            break;
        t->sb_cap += SB_CHUNK_ROWS;
    }
}

void term_resize(term_t *t, cell_t far *cells, int h)
{
    if (t->alt != NULL)
        _ffree(t->alt);
    t->alt = NULL;
    t->alt_active = 0;
    t->cells = cells;
    t->h = h;
    t->top = 0;
    t->bot = h - 1;
    if (t->y >= h)
        t->y = h - 1;
}

void term_free(term_t *t)
{
    int i;
    for (i = 0; i < SB_CHUNKS; i++) {
        if (t->sb[i] != NULL)
            _ffree(t->sb[i]);
        t->sb[i] = NULL;
    }
    if (t->alt != NULL)
        _ffree(t->alt);
    t->alt = NULL;
    t->sb_cap = 0;
}

static cell_t far *sb_slot(term_t *t, unsigned i)
{
    return t->sb[i / SB_CHUNK_ROWS] + (i % SB_CHUNK_ROWS) * (unsigned)t->w;
}

cell_t far *term_sb_row(term_t *t, unsigned row)
{
    return sb_slot(t, (t->sb_head + t->sb_cap - t->sb_count + row) % t->sb_cap);
}

static void sb_push(term_t *t, int row)
{
    if (t->sb_cap == 0)
        return;
    _fmemcpy(sb_slot(t, t->sb_head), t->cells + (unsigned)row * t->w,
             (unsigned)t->w * sizeof(cell_t));
    t->sb_head = (t->sb_head + 1) % t->sb_cap;
    if (t->sb_count < t->sb_cap)
        t->sb_count++;
    t->sb_total++;
}

static void scroll_up(term_t *t, int top, int n, int keep)
{
    int i, rows = t->bot - top + 1;
    if (n > rows)
        n = rows;
    if (keep && top == 0 && !t->alt_active)
        for (i = 0; i < n; i++)
            sb_push(t, i);
    if (rows > n)
        rowcopy(t, top, top + n, rows - n);
    fill(t, (unsigned)(t->bot + 1 - n) * t->w, (unsigned)(t->bot + 1) * t->w);
}

static void scroll_down(term_t *t, int top, int n)
{
    int rows = t->bot - top + 1;
    if (n > rows)
        n = rows;
    if (rows > n)
        rowcopy(t, top + n, top, rows - n);
    fill(t, (unsigned)top * t->w, (unsigned)(top + n) * t->w);
}

static void line_feed(term_t *t)
{
    t->wrap_pending = 0;
    if (t->y == t->bot && t->scroll_off)
        t->y = t->top;
    else if (t->y == t->bot)
        scroll_up(t, t->top, 1, 1);
    else if (t->y < t->h - 1)
        t->y++;
}

static void reverse_index(term_t *t)
{
    t->wrap_pending = 0;
    if (t->y == t->top)
        scroll_down(t, t->top, 1);
    else if (t->y > 0)
        t->y--;
}

static void move_to(term_t *t, int x, int y)
{
    t->wrap_pending = 0;
    t->x = x < 0 ? 0 : (x > t->w - 1 ? t->w - 1 : x);
    t->y = y < 0 ? 0 : (y > t->h - 1 ? t->h - 1 : y);
}

static void put(term_t *t, unsigned char ch)
{
    unsigned i;
    if (t->wrap_pending) {
        t->x = 0;
        line_feed(t);
    }
    i = (unsigned)t->y * t->w + t->x;
    if (t->insert)
        _fmemmove(t->cells + i + 1, t->cells + i, (t->w - t->x - 1) * sizeof(cell_t));
    t->cells[i] = MK_CELL(ch, term_attr(t));
    if (t->x < t->w - 1) {
        t->x++;
    } else if (t->autowrap) {
        /* ANSI.SYS wraps at once; real VTs wait for the next character */
        if (t->emu == EMU_ANSI || t->emu == EMU_AVATAR) {
            t->x = 0;
            line_feed(t);
        } else {
            t->wrap_pending = 1;
        }
    }
}

static void print_byte(term_t *t, unsigned char b)
{
    if ((t->gl ? t->g1 : t->g0) && b >= 0x5F && b <= 0x7E)
        put(t, dec_graphics[b - 0x5F]);
    else
        put(t, b);
}

static void control(term_t *t, unsigned char b)
{
    switch (b) {
    case 7:
        if (t->bell != NULL)
            t->bell();
        break;
    case 8:
        t->wrap_pending = 0;
        if (t->x > 0) {
            t->x--;
            if (t->bs_erase)
                t->cells[(unsigned)t->y * t->w + t->x] = MK_CELL(' ', term_attr(t));
        }
        break;
    case 9:
        t->wrap_pending = 0;
        t->x = (t->x / 8 + 1) * 8;
        if (t->x >= t->w)
            t->x = t->w - 1;
        break;
    case 10:
    case 11:
        line_feed(t);
        break;
    case 12:
        if (t->emu == EMU_ANSI || t->emu == EMU_AVATAR) {
            if (t->emu == EMU_AVATAR)
                set_attr(t, 3);
            term_clear(t);
        } else {
            line_feed(t);
        }
        break;
    case 13:
        t->x = 0;
        t->wrap_pending = 0;
        if (t->add_lf)
            line_feed(t);
        break;
    case 14:
        t->gl = 1;
        break;
    case 15:
        t->gl = 0;
        break;
    }
}

static void save_cursor(term_t *t)
{
    term_saved *s = &t->save;
    s->x = t->x; s->y = t->y; s->fg = t->fg; s->bg = t->bg; s->bold = t->bold;
    s->blink = t->blink; s->rev = t->rev; s->g0 = t->g0; s->g1 = t->g1; s->gl = t->gl;
}

static void restore_cursor(term_t *t)
{
    term_saved *s = &t->save;
    t->x = s->x; t->y = s->y; t->fg = s->fg; t->bg = s->bg; t->bold = s->bold;
    t->blink = s->blink; t->rev = s->rev; t->g0 = s->g0; t->g1 = s->g1; t->gl = s->gl;
    t->wrap_pending = 0;
}

static void reply(term_t *t, const char *s)
{
    if (t->reply != NULL)
        t->reply(s);
}

static int arg(term_t *t, int i, int def)
{
    return (i < t->np && t->params[i] != 0) ? t->params[i] : def;
}

static void alt_screen(term_t *t, int on, int with_cursor)
{
    unsigned bytes = (unsigned)t->w * t->h * sizeof(cell_t);
    if (on && !t->alt_active) {
        if (t->alt == NULL)
            t->alt = (cell_t far *)_fmalloc(bytes);
        if (t->alt == NULL)
            return;
        if (with_cursor)
            save_cursor(t);
        _fmemcpy(t->alt, t->cells, bytes);
        fill(t, 0, (unsigned)t->w * t->h);
        t->alt_active = 1;
    } else if (!on && t->alt_active) {
        _fmemcpy(t->cells, t->alt, bytes);
        t->alt_active = 0;
        if (with_cursor)
            restore_cursor(t);
    }
}

static void dec_mode(term_t *t, int p, int on)
{
    switch (p) {
    case 1:
        t->app_cursor = on;
        break;
    case 6:
        t->origin = on;
        move_to(t, 0, on ? t->top : 0);
        break;
    case 7:
        t->autowrap = on;
        break;
    case 25:
        t->cursor_on = on;
        break;
    case 47:
    case 1047:
        alt_screen(t, on, 0);
        break;
    case 1049:
        alt_screen(t, on, 1);
        break;
    }
}

static int extended_colour(term_t *t, int fg, int i)
{
    int c;
    if (i + 1 >= t->np)
        return i;
    if (t->params[i + 1] == 5) {
        if (i + 2 < t->np && t->params[i + 2] < 16) {
            c = t->params[i + 2];
            if (fg) {
                t->fg = ansi_to_cga[c & 7];
                t->bold = c >= 8;
            } else {
                t->bg = ansi_to_cga[c & 7];
            }
        }
        return i + 2;
    }
    if (t->params[i + 1] == 2)
        return i + 4;
    return i;
}

static void sgr(term_t *t)
{
    int i, p;
    if (t->np == 0) {
        t->params[0] = 0;
        t->np = 1;
    }
    for (i = 0; i < t->np; i++) {
        p = t->params[i];
        if (p == 0) {
            t->fg = t->home_attr & 7; t->bg = t->home_attr >> 4 & 7; t->bold = (t->home_attr & 8) != 0;
            t->blink = t->rev = 0;
        } else if (p == 1) {
            t->bold = 1;
        } else if (p == 2 || p == 22) {
            t->bold = 0;
        } else if (p == 5 || p == 6) {
            t->blink = 1;
        } else if (p == 25) {
            t->blink = 0;
        } else if (p == 7) {
            t->rev = 1;
        } else if (p == 27) {
            t->rev = 0;
        } else if (p >= 30 && p <= 37) {
            t->fg = ansi_to_cga[p - 30];
        } else if (p == 39) {
            t->fg = 7;
        } else if (p >= 40 && p <= 47) {
            t->bg = ansi_to_cga[p - 40];
        } else if (p == 49) {
            t->bg = 0;
        } else if (p >= 90 && p <= 97) {
            t->fg = ansi_to_cga[p - 90];
            t->bold = 1;
        } else if (p >= 100 && p <= 107) {
            t->bg = ansi_to_cga[p - 100];
        } else if (p == 38 || p == 48) {
            i = extended_colour(t, p == 38, i);
        }
    }
}

static void erase_display(term_t *t)
{
    unsigned i = (unsigned)t->y * t->w + t->x, all = (unsigned)t->w * t->h;
    switch (arg(t, 0, 0)) {
    case 0:
        fill(t, i, all);
        break;
    case 1:
        fill(t, 0, i + 1);
        break;
    case 2:
    case 3:
        fill(t, 0, all);
        if (t->emu == EMU_ANSI || t->emu == EMU_AVATAR)
            t->x = t->y = 0;    /* ANSI.SYS homes the cursor here */
        break;
    }
    t->wrap_pending = 0;
}

static void erase_line(term_t *t)
{
    unsigned row = (unsigned)t->y * t->w, i = row + t->x;
    switch (arg(t, 0, 0)) {
    case 0:
        fill(t, i, row + t->w);
        break;
    case 1:
        fill(t, row, i + 1);
        break;
    case 2:
        fill(t, row, row + t->w);
        break;
    }
    t->wrap_pending = 0;
}

static void csi(term_t *t, unsigned char b)
{
    int n, i, room;
    unsigned at, end;
    char buf[24];

    if (t->priv == '?') {
        if (b == 'h' || b == 'l')
            for (i = 0; i < t->np; i++)
                dec_mode(t, t->params[i], b == 'h');
        return;
    }
    if (t->priv == '>') {
        if (b == 'c')
            reply(t, "\x1b[>1;10;0c");
        return;
    }
    if (t->priv == '=' && t->np > 0 && t->params[0] == 255 && (b == 'h' || b == 'l')) {
        if (t->doorway != NULL)
            t->doorway(b == 'h');
        return;
    }
    if (t->priv != 0)
        return;
    if (b == 'i') {
        if (arg(t, 0, 0) == 5 && t->print != NULL)
            t->printing = 1;
        return;
    }

    n = arg(t, 0, 1);
    at = (unsigned)t->y * t->w + t->x;
    end = (unsigned)(t->y + 1) * t->w;
    room = t->w - t->x;
    switch (b) {
    case 'A':
        move_to(t, t->x, t->y - n);
        break;
    case 'B':
    case 'e':
        move_to(t, t->x, t->y + n);
        break;
    case 'C':
    case 'a':
        move_to(t, t->x + n, t->y);
        break;
    case 'D':
        move_to(t, t->x - n, t->y);
        break;
    case 'E':
        move_to(t, 0, t->y + n);
        break;
    case 'F':
        move_to(t, 0, t->y - n);
        break;
    case 'G':
    case '`':
        move_to(t, n - 1, t->y);
        break;
    case 'd':
        move_to(t, t->x, n - 1);
        break;
    case 'H':
    case 'f':
        move_to(t, arg(t, 1, 1) - 1, n - 1 + (t->origin ? t->top : 0));
        break;
    case 'J':
        erase_display(t);
        break;
    case 'K':
        erase_line(t);
        break;
    case 'L':
        if (t->y >= t->top && t->y <= t->bot)
            scroll_down(t, t->y, n);
        break;
    case 'M':
        if (t->music != NULL && t->np == 0 && t->emu == EMU_ANSI) {
            t->state = ST_MUSIC_CHECK;      /* ESC[M may open a tune */
            break;
        }
        if (t->y >= t->top && t->y <= t->bot)
            scroll_up(t, t->y, n, 0);
        break;
    case 'P':
        if (n > room)
            n = room;
        _fmemmove(t->cells + at, t->cells + at + n, (room - n) * sizeof(cell_t));
        fill(t, end - n, end);
        break;
    case '@':
        if (n > room)
            n = room;
        _fmemmove(t->cells + at + n, t->cells + at, (room - n) * sizeof(cell_t));
        fill(t, at, at + n);
        break;
    case 'X':
        if (n > room)
            n = room;
        fill(t, at, at + n);
        break;
    case 'b':
        for (n = n > t->w ? t->w : n; n > 0 && t->last_ch; n--)
            print_byte(t, t->last_ch);
        break;
    case 'S':
        scroll_up(t, t->top, n, 1);
        break;
    case 'T':
        scroll_down(t, t->top, n);
        break;
    case 'm':
        sgr(t);
        break;
    case 'r':
        if (arg(t, 0, 1) - 1 < arg(t, 1, t->h) - 1 && arg(t, 1, t->h) <= t->h) {
            t->top = arg(t, 0, 1) - 1;
            t->bot = arg(t, 1, t->h) - 1;
            move_to(t, 0, t->origin ? t->top : 0);
        }
        break;
    case 's':
        save_cursor(t);
        break;
    case 'u':
        restore_cursor(t);
        break;
    case 'h':
    case 'l':
        if (t->np > 0 && t->params[0] == 4)
            t->insert = b == 'h';
        break;
    case 'n':
        if (arg(t, 0, 0) == 5) {
            reply(t, "\x1b[0n");
        } else if (arg(t, 0, 0) == 6) {
            sprintf(buf, "\x1b[%d;%dR", t->y + 1, t->x + 1);
            reply(t, buf);
        }
        break;
    case 'c':
        reply(t, t->emu == EMU_VT220 ? "\x1b[?62;1;2;6c" : "\x1b[?1;2c");
        break;
    }
}

static void csi_byte(term_t *t, unsigned char b)
{
    if (b >= '0' && b <= '9') {
        if (t->cur < 1000)
            t->cur = t->cur * 10 + (b - '0');
        t->have_cur = 1;
    } else if (b == ';' || b == ':') {
        if (t->np < TERM_MAXPARAM)
            t->params[t->np++] = t->cur;
        t->cur = 0;
        t->have_cur = 0;
    } else if (b >= 0x3C && b <= 0x3F) {
        t->priv = b;
    } else if (b == 27) {
        t->state = ST_ESC;
    } else if (b >= 0x40) {
        if ((t->have_cur || t->np > 0) && t->np < TERM_MAXPARAM)
            t->params[t->np++] = t->cur;
        t->state = ST_GROUND;
        csi(t, b);
    }
}

static void esc(term_t *t, unsigned char b)
{
    switch (b) {
    case '[':
        t->state = ST_CSI;
        t->np = t->cur = t->have_cur = t->priv = 0;
        break;
    case ']':
    case 'P':
    case '_':
    case '^':
    case 'X':
        t->state = ST_STRING;
        break;
    case '(':
        t->state = ST_CHARSET;
        t->charset_g = 0;
        break;
    case ')':
        t->state = ST_CHARSET;
        t->charset_g = 1;
        break;
    case '#':
        t->state = ST_HASH;
        break;
    case '7':
        save_cursor(t);
        break;
    case '8':
        restore_cursor(t);
        break;
    case 'D':
        line_feed(t);
        break;
    case 'E':
        t->x = 0;
        line_feed(t);
        break;
    case 'M':
        reverse_index(t);
        break;
    case 'c':
        term_reset(t);
        break;
    }
}

static void vt52(term_t *t, unsigned char b)
{
    switch (b) {
    case 'A':
        move_to(t, t->x, t->y - 1);
        break;
    case 'B':
        move_to(t, t->x, t->y + 1);
        break;
    case 'C':
        move_to(t, t->x + 1, t->y);
        break;
    case 'D':
        move_to(t, t->x - 1, t->y);
        break;
    case 'F':
        t->g0 = 1;
        break;
    case 'G':
        t->g0 = 0;
        break;
    case 'H':
        move_to(t, 0, 0);
        break;
    case 'I':
        reverse_index(t);
        break;
    case 'J':
        fill(t, (unsigned)t->y * t->w + t->x, (unsigned)t->w * t->h);
        break;
    case 'K':
        fill(t, (unsigned)t->y * t->w + t->x, (unsigned)(t->y + 1) * t->w);
        break;
    case 'Y':
        t->state = ST_VT52_Y1;
        break;
    case 'Z':
        reply(t, "\x1b/Z");
        break;
    }
}

static void avatar_cmd(term_t *t, unsigned char b)
{
    t->state = ST_GROUND;
    switch (b) {
    case 1:
        t->state = ST_AVT_ATTR;
        break;
    case 2:
        t->blink = 1;
        break;
    case 3:
        move_to(t, t->x, t->y - 1);
        break;
    case 4:
        move_to(t, t->x, t->y + 1);
        break;
    case 5:
        move_to(t, t->x - 1, t->y);
        break;
    case 6:
        move_to(t, t->x + 1, t->y);
        break;
    case 7:
        fill(t, (unsigned)t->y * t->w + t->x, (unsigned)(t->y + 1) * t->w);
        break;
    case 8:
        t->state = ST_AVT_ROW;
        break;
    }
}

void term_putc(term_t *t, unsigned char b)
{
    int i;
    if (t->printing) {          /* everything goes to the printer until ESC [ 4 i */
        static const char stop[] = "\x1b[4i";
        if (b == (unsigned char)stop[t->printing - 1]) {
            if (++t->printing == 5) {
                t->printing = 0;
                t->print(-1);
            }
            return;
        }
        for (i = 0; i < t->printing - 1; i++)
            t->print(stop[i]);
        t->printing = 1;
        t->print(b);
        return;
    }
    switch (t->state) {
    case ST_GROUND:
        if (b == 27)
            t->state = ST_ESC;
        else if (b == 0)
            ;
        else if (t->emu == EMU_AVATAR && b == 25)
            t->state = ST_AVT_CH;
        else if (t->emu == EMU_AVATAR && b == 22)
            t->state = ST_AVT_CMD;
        else if (b < 32 || (b == 127 && t->emu != EMU_ANSI && t->emu != EMU_AVATAR))
            control(t, b);
        else
            print_byte(t, t->last_ch = b);
        break;
    case ST_ESC:
        t->state = ST_GROUND;
        if (t->emu == EMU_VT52)
            vt52(t, b);
        else
            esc(t, b);
        break;
    case ST_CSI:
        csi_byte(t, b);
        break;
    case ST_STRING:
        if (b == 7 || b == 0x9C)
            t->state = ST_GROUND;
        else if (b == 27)
            t->state = ST_STRING_ESC;
        break;
    case ST_STRING_ESC:
        t->state = b == '\\' ? ST_GROUND : ST_STRING;
        break;
    case ST_CHARSET:
        if (t->charset_g == 0)
            t->g0 = b == '0';
        else
            t->g1 = b == '0';
        t->state = ST_GROUND;
        break;
    case ST_HASH:
        t->state = ST_GROUND;
        if (b == '8') {
            unsigned k, all = (unsigned)t->w * t->h;
            for (k = 0; k < all; k++)
                t->cells[k] = MK_CELL('E', 7);
        }
        break;
    case ST_VT52_Y1:
        t->y1 = (int)b - 32;
        t->state = ST_VT52_Y2;
        break;
    case ST_VT52_Y2:
        move_to(t, (int)b - 32, t->y1);
        t->state = ST_GROUND;
        break;
    case ST_AVT_CH:
        t->avt_ch = b;
        t->state = ST_AVT_N;
        break;
    case ST_AVT_N:
        t->state = ST_GROUND;
        for (i = 0; i < (int)b; i++)
            print_byte(t, (unsigned char)t->avt_ch);
        break;
    case ST_AVT_CMD:
        avatar_cmd(t, b);
        break;
    case ST_AVT_ATTR:
        set_attr(t, b);
        t->state = ST_GROUND;
        break;
    case ST_AVT_ROW:
        t->avt_row = b;
        t->state = ST_AVT_COL;
        break;
    case ST_AVT_COL:
        move_to(t, (int)b - 1, t->avt_row - 1);
        t->state = ST_GROUND;
        break;
    case ST_MUSIC_CHECK:
        if (b != 0 && strchr("FBNLSTOPCDEGA", toupper(b)) != NULL) {
            t->state = ST_MUSIC;
            t->music(b);
        } else {
            /* it was the delete-line it looks like, after all */
            t->state = ST_GROUND;
            if (t->y >= t->top && t->y <= t->bot)
                scroll_up(t, t->y, 1, 0);
            term_putc(t, b);
        }
        break;
    case ST_MUSIC:
        if (b == 14 || b == 27) {
            t->state = ST_GROUND;
            t->music(-1);
            if (b == 27)
                t->state = ST_ESC;
        } else {
            t->music(b);
        }
        break;
    }
}

void term_write(term_t *t, const char far *p, unsigned n)
{
    while (n-- > 0)
        term_putc(t, (unsigned char)*p++);
}

void term_row_text(term_t *t, int y, char *out)
{
    int x, end = 0;
    for (x = 0; x < t->w; x++) {
        out[x] = (char)CELL_CH(t->cells[(unsigned)y * t->w + x]);
        if (out[x] != ' ')
            end = x + 1;
    }
    out[end] = 0;
}
