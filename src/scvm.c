/* PreScription virtual machine and built-in commands. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include "ticks.h"
#include <conio.h>
#include <i86.h>
#include <malloc.h>
#include <math.h>
#include <setjmp.h>
#include <direct.h>
#include "term.h"
#include "uart.h"
#include "script.h"

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define SHIFTS (*(volatile unsigned char far *)MK_FP(0x40, 0x17))

#define STACK_SLOTS 40
#define CALL_DEPTH  64
#define T_NUM 0
#define T_STR 1
#define MAX_WINDOWS 8
#define MAX_BARTXT  26
#define USER_SLOTS  64

extern term_t tt;
extern cell_t far *vid, far *shadow;

typedef struct {
    unsigned char type;
    double n;
    unsigned char far *s;       /* length byte, then text */
} val;

typedef struct {
    int x1, y1, x2, y2;
    int cx, cy;                 /* Print's cursor, inside the frame, from 1 */
    unsigned char attr;
    cell_t far *saved;
} win_t;

/* near copy of a string argument, length in len */
typedef struct {
    int len;
    char s[256];
} sbuf;

static const sc_program *prog;
static val stk[STACK_SLOTS];
static unsigned char far *slot_text;
static val far *vars;
static unsigned nvars;
static unsigned calls[CALL_DEPTH];
static int ncalls, sp;
static jmp_buf vm_bail;
static char *vm_err;
static int stop_requested;

static win_t wins[MAX_WINDOWS];
static int nwins, in_window = 1;
static char far *bar_text[MAX_BARTXT];

static FILE *text_files[5], *bin_files[5];
static int last_text = 1;
static unsigned io_result, device_result;
static unsigned key_val;
static char last_in[256];
static int last_in_len;
static unsigned long timer_start[5], timer_len[5];
static unsigned char far *arrays[33];
static unsigned array_n[33], array_size[33];
static val user_stack[USER_SLOTS], user_queue[USER_SLOTS];
static int ustack_n, uqueue_head, uqueue_n;
static struct find_t find_block;
static const char *script_args = "";
static sbuf a0, a1, a2;

static void rt_error(const char *msg)
{
    strcpy(vm_err, msg);
    longjmp(vm_bail, 1);
}

/* ---- values ---- */

static void num_to_text(double v, char *out)
{
    if (v == floor(v) && fabs(v) < 1e15)
        sprintf(out, "%.0f", v);
    else
        sprintf(out, "%.10g", v);
}

static double text_to_num(const unsigned char far *s)
{
    char b[32];
    int n = s[0] > 31 ? 31 : s[0];
    _fmemcpy(b, s + 1, n);
    b[n] = 0;
    return atof(b);
}

static void set_num(int i, double v)
{
    stk[i].type = T_NUM;
    stk[i].n = v;
}

static void set_str(int i, const char *s, int len)
{
    if (len > 255)
        len = 255;
    stk[i].type = T_STR;
    stk[i].s[0] = (unsigned char)len;
    _fmemcpy(stk[i].s + 1, s, len);
}

static void set_cstr(int i, const char *s) { set_str(i, s, (int)strlen(s)); }

static double vnum(int i)
{
    return stk[i].type == T_NUM ? stk[i].n : text_to_num(stk[i].s);
}

static long vlong(int i)
{
    double d = vnum(i);
    return d >= 2147483647.0 ? (long)(unsigned long)d : (long)d;
}

static int vint(int i) { return (int)vlong(i); }

static void vstr(int i, sbuf *b)
{
    if (stk[i].type == T_NUM) {
        num_to_text(stk[i].n, b->s);
        b->len = (int)strlen(b->s);
    } else {
        b->len = stk[i].s[0];
        _fmemcpy(b->s, stk[i].s + 1, b->len);
        b->s[b->len] = 0;
    }
}

/* a character argument may be given as "X" or as its code */
static unsigned char vchar(int i)
{
    if (stk[i].type == T_STR)
        return stk[i].s[0] ? stk[i].s[1] : ' ';
    return (unsigned char)vint(i);
}

static void var_free(val far *v)
{
    if (v->type == T_STR && v->s != NULL)
        _ffree(v->s);
    v->s = NULL;
    v->type = T_NUM;
    v->n = 0;
}

static void var_store(val far *v, const val *from)
{
    unsigned char far *copy;
    if (from->type == T_NUM) {
        var_free(v);
        v->n = from->n;
        return;
    }
    copy = (unsigned char far *)_fmalloc(from->s[0] + 1U);
    if (copy == NULL)
        rt_error("Out of memory for strings");
    _fmemcpy(copy, from->s, from->s[0] + 1U);
    var_free(v);
    v->type = T_STR;
    v->s = copy;
}

static void var_load(int i, const val far *v)
{
    stk[i].type = v->type;
    if (v->type == T_NUM)
        stk[i].n = v->n;
    else
        _fmemcpy(stk[i].s, v->s, v->s[0] + 1U);
}

/* ---- screen ---- */

/* Row 25 is the status line's row, which scripts own while they run. */
static cell_t far *cellp(int x, int y)
{
    if (x < 1 || x > 80 || y < 1 || y > 25)
        return NULL;
    return (y == 25 ? vid : shadow) + (unsigned)(y - 1) * 80 + (x - 1);
}

static void wxy(int *x, int *y)
{
    if (in_window && nwins > 0) {
        *x += wins[nwins - 1].x1;
        *y += wins[nwins - 1].y1;
    }
}

static void put_cell(int x, int y, unsigned char ch, unsigned char attr)
{
    cell_t far *c = cellp(x, y);
    if (c != NULL)
        *c = MK_CELL(ch, attr);
}

static void put_text(int x, int y, const char *s, int len, unsigned char attr)
{
    int i;
    for (i = 0; i < len; i++)
        put_cell(x + i, y, (unsigned char)s[i], attr);
}

static void fill_block(int x1, int y1, int x2, int y2, int ch, int attr)
{
    int x, y;
    cell_t far *c;
    for (y = y1; y <= y2; y++)
        for (x = x1; x <= x2; x++)
            if ((c = cellp(x, y)) != NULL)
                *c = MK_CELL(ch < 0 ? CELL_CH(*c) : ch, attr < 0 ? CELL_ATTR(*c) : attr);
}

static void draw_box(int x1, int y1, int x2, int y2, int attr, int type)
{
    /* top, side, corners: tl tr bl br */
    static const unsigned char kinds[8][6] = {
        { 32, 32, 32, 32, 32, 32 },
        { 0xC4, 0xB3, 0xDA, 0xBF, 0xC0, 0xD9 },
        { 0xCD, 0xBA, 0xC9, 0xBB, 0xC8, 0xBC },
        { 0xCD, 0xB3, 0xD5, 0xB8, 0xD4, 0xBE },
        { 0xC4, 0xBA, 0xD6, 0xB7, 0xD3, 0xBD },
        { '-', '|', '*', '*', '*', '*' },
        { 0xC4, 32, 0xC4, 0xC4, 0xC4, 0xC4 },
        { 0xCD, 32, 0xCD, 0xCD, 0xCD, 0xCD }
    };
    const unsigned char *k = kinds[type & 7];
    int i;
    fill_block(x1, y1, x2, y2, ' ', attr);
    for (i = x1 + 1; i < x2; i++) {
        put_cell(i, y1, k[0], (unsigned char)attr);
        put_cell(i, y2, k[0], (unsigned char)attr);
    }
    for (i = y1 + 1; i < y2; i++) {
        put_cell(x1, i, k[1], (unsigned char)attr);
        put_cell(x2, i, k[1], (unsigned char)attr);
    }
    put_cell(x1, y1, k[2], (unsigned char)attr);
    put_cell(x2, y1, k[3], (unsigned char)attr);
    put_cell(x1, y2, k[4], (unsigned char)attr);
    put_cell(x2, y2, k[5], (unsigned char)attr);
}

static void open_window(int base)
{
    int x1 = vint(base), y1 = vint(base + 1), x2 = vint(base + 2), y2 = vint(base + 3);
    int box = vint(base + 4), shade = vint(base + 5);
    int frame = vint(base + 6), text = vint(base + 7), head = vint(base + 8);
    int w, h, x, y;
    win_t *n;
    cell_t far *c, far *o;

    if (nwins >= MAX_WINDOWS)
        rt_error("Too many windows");
    n = &wins[nwins];
    n->x1 = x1; n->y1 = y1; n->x2 = x2; n->y2 = y2;
    n->cx = n->cy = 1;
    n->attr = term_attr(&tt);
    w = x2 - x1 + 3;
    h = y2 - y1 + 2;
    if (w < 1 || h < 1)
        rt_error("Bad window size");
    n->saved = (cell_t far *)_fmalloc((unsigned)w * h * sizeof(cell_t));
    if (n->saved == NULL)
        rt_error("Out of memory for windows");
    o = n->saved;
    for (y = y1; y < y1 + h; y++)
        for (x = x1; x < x1 + w; x++) {
            c = cellp(x, y);
            *o++ = c != NULL ? *c : 0;
        }
    draw_box(x1, y1, x2, y2, frame, box);
    if (shade) {
        fill_block(x2 + 1, y1 + 1, x2 + 2, y2 + 1, -1, 8);
        fill_block(x1 + 2, y2 + 1, x2 + 2, y2 + 1, -1, 8);
    }
    fill_block(x1 + 1, y1 + 1, x2 - 1, y2 - 1, ' ', text);
    vstr(base + 9, &a0);
    put_text(x1 + 2, y1, a0.s, a0.len, (unsigned char)head);
    nwins++;
    tt.fg = text & 7; tt.bg = (text >> 4) & 7; tt.bold = (text & 8) != 0;
    tt.blink = (text & 0x80) != 0; tt.rev = 0;
}

static void remove_window(void)
{
    win_t *n;
    int x, y, w, h;
    cell_t far *c, far *o;

    if (nwins == 0)
        return;
    n = &wins[--nwins];
    w = n->x2 - n->x1 + 3;
    h = n->y2 - n->y1 + 2;
    o = n->saved;
    for (y = n->y1; y < n->y1 + h; y++)
        for (x = n->x1; x < n->x1 + w; x++) {
            c = cellp(x, y);
            if (c != NULL)
                *c = *o;
            o++;
        }
    _ffree(n->saved);
    tt.fg = n->attr & 7; tt.bg = (n->attr >> 4) & 7; tt.bold = (n->attr & 8) != 0;
    tt.blink = (n->attr & 0x80) != 0; tt.rev = 0;
}

static void do_scroll(int dir, int x1, int y1, int x2, int y2, int n, int attr);

/* Print and GotoXY always work inside the current window; InWindow affects
 * only the commands that take coordinates. */
static void win_print(const char *s, int len)
{
    win_t *w = &wins[nwins - 1];
    int width = w->x2 - w->x1 - 1, height = w->y2 - w->y1 - 1, i;
    unsigned char attr = term_attr(&tt);

    for (i = 0; i < len; i++) {
        if (s[i] == 13) {
            w->cx = 1;
        } else if (s[i] == 10) {
            w->cy++;
        } else if (s[i] == 8) {
            if (w->cx > 1)
                w->cx--;
        } else {
            if (w->cx > width) {
                w->cx = 1;
                w->cy++;
            }
            if (w->cy > height) {
                do_scroll(1, w->x1 + 1, w->y1 + 1, w->x2 - 1, w->y2 - 1, 1, attr);
                w->cy = height;
            }
            put_cell(w->x1 + w->cx, w->y1 + w->cy, (unsigned char)s[i], attr);
            w->cx++;
        }
        if (w->cy > height) {
            do_scroll(1, w->x1 + 1, w->y1 + 1, w->x2 - 1, w->y2 - 1, 1, attr);
            w->cy = height;
        }
    }
}

static void set_term_attr(int a)
{
    tt.fg = a & 7; tt.bg = (a >> 4) & 7; tt.bold = (a & 8) != 0;
    tt.blink = (a & 0x80) != 0; tt.rev = 0;
}

static void write_color(int x, int y, const char *s, int len)
{
    unsigned char attr = term_attr(&tt);
    int i = 0;
    while (i < len) {
        if (s[i] == '^' && i + 3 < len && isdigit((unsigned char)s[i + 1])) {
            attr = (unsigned char)((s[i + 1] - '0') * 100 + (s[i + 2] - '0') * 10 + (s[i + 3] - '0'));
            i += 4;
        } else {
            put_cell(x++, y, (unsigned char)s[i++], attr);
        }
    }
}

static void do_scroll(int dir, int x1, int y1, int x2, int y2, int n, int attr)
{
    int x, y, i;
    cell_t far *c;
    cell_t blank = MK_CELL(' ', attr);
    for (i = 0; i < n; i++) {
        switch (dir) {
        case 1:
            for (y = y1; y < y2; y++)
                for (x = x1; x <= x2; x++)
                    if ((c = cellp(x, y)) != NULL && cellp(x, y + 1) != NULL)
                        *c = *cellp(x, y + 1);
            fill_block(x1, y2, x2, y2, ' ', attr);
            break;
        case 2:
            for (y = y2; y > y1; y--)
                for (x = x1; x <= x2; x++)
                    if ((c = cellp(x, y)) != NULL && cellp(x, y - 1) != NULL)
                        *c = *cellp(x, y - 1);
            fill_block(x1, y1, x2, y1, ' ', attr);
            break;
        case 3:
            for (y = y1; y <= y2; y++) {
                for (x = x1; x < x2; x++)
                    if ((c = cellp(x, y)) != NULL && cellp(x + 1, y) != NULL)
                        *c = *cellp(x + 1, y);
                if ((c = cellp(x2, y)) != NULL)
                    *c = blank;
            }
            break;
        case 4:
            for (y = y1; y <= y2; y++) {
                for (x = x2; x > x1; x--)
                    if ((c = cellp(x, y)) != NULL && cellp(x - 1, y) != NULL)
                        *c = *cellp(x - 1, y);
                if ((c = cellp(x1, y)) != NULL)
                    *c = blank;
            }
            break;
        default:
            fill_block(x1, y1, x2, y2, ' ', attr);
            return;
        }
    }
}

/* ---- keyboard ---- */

static unsigned key_code(unsigned bios)
{
    return (bios & 0xFF) ? (bios & 0xFF) : 256 + (bios >> 8);
}

/* Shift-Esc then K stops a runaway script. */
static void check_kill(void)
{
    if ((SHIFTS & 3) && host_key_ready() == 2) {
        host_read_key();
        host_present();
        if (toupper(host_read_key() & 0xFF) == 'K')
            stop_requested = 1;
    }
}

static unsigned wait_key(void)
{
    unsigned k;
    host_present();
    while (!host_key_ready())
        ;
    k = host_read_key();
    key_val = key_code(k);
    return k;
}

static int select_bar(int y, int len, int cur, int attr, int bx1, int bx2, int texty)
{
    int ox = 0, oy = 0, i, x;
    unsigned k;
    static cell_t row[80];

    if (in_window && nwins > 0) {
        ox = wins[nwins - 1].x1;
        oy = wins[nwins - 1].y1;
    }
    if (cur < 1 || cur > len)
        cur = 1;
    for (;;) {
        int ry = oy + y + cur - 1;
        for (x = bx1; x <= bx2 && x <= 80; x++) {
            cell_t far *c = cellp(ox + x, ry);
            row[x - 1 < 79 ? x - 1 : 79] = c != NULL ? *c : 0;
        }
        fill_block(ox + bx1, ry, ox + bx2, ry, -1, attr);
        if (texty > 0 && cur < MAX_BARTXT && bar_text[cur] != NULL) {
            fill_block(1, texty, 80, texty, ' ', 7);
            for (i = 0; bar_text[cur][i] && i < 79; i++)
                put_cell(2 + i, texty, (unsigned char)bar_text[cur][i], 7);
        }
        k = wait_key();
        for (x = bx1; x <= bx2 && x <= 80; x++) {
            cell_t far *c = cellp(ox + x, ry);
            if (c != NULL)
                *c = row[x - 1 < 79 ? x - 1 : 79];
        }
        switch (k) {
        case 0x4800: cur = cur > 1 ? cur - 1 : len; break;
        case 0x5000: cur = cur < len ? cur + 1 : 1; break;
        case 0x4700: cur = 1; break;
        case 0x4F00: cur = len; break;
        case 0x1C0D: return cur;
        case 0x011B: return 0;
        }
    }
}

static void do_input(int slot)
{
    int x = vint(slot), y = vint(slot + 1), w = vint(slot + 2);
    int ta = vint(slot + 3), ea = vint(slot + 4), first = 1, i;
    unsigned k;

    vstr(slot + 5, &a0);
    wxy(&x, &y);
    if (w > 255)
        w = 255;
    for (;;) {
        for (i = 0; i < w; i++)
            put_cell(x + i, y, (unsigned char)(i < a0.len ? a0.s[i] : ' '),
                     (unsigned char)(first ? ta : ea));
        tt.x = x + (a0.len < w ? a0.len : w - 1) - 1;
        tt.y = y - 1;
        if (tt.x > 79) tt.x = 79;
        if (tt.y > 23) tt.y = 23;
        k = wait_key();
        if ((k & 0xFF) == 13 || (k & 0xFF) == 27)
            break;
        if ((k & 0xFF) == 8) {
            first = 0;
            if (a0.len > 0)
                a0.len--;
        } else if ((k & 0xFF) >= 32) {
            if (first)
                a0.len = 0;
            first = 0;
            if (a0.len < w)
                a0.s[a0.len++] = (char)(k & 0xFF);
        } else if (k == 0x4B00 || k == 0x4D00) {
            first = 0;
        }
    }
    for (i = 0; i < w; i++)
        put_cell(x + i, y, (unsigned char)(i < a0.len ? a0.s[i] : ' '), (unsigned char)ta);
    set_str(slot, a0.s, a0.len);
}

/* ---- serial ---- */

static int record_in(int c)
{
    if (last_in_len == 255) {
        memmove(last_in, last_in + 1, 254);
        last_in_len = 254;
    }
    last_in[last_in_len++] = (char)c;
    return c;
}

static void send_text(const char *s, int len, int translate)
{
    int i;
    for (i = 0; i < len; i++) {
        if (translate && s[i] == '^' && i + 1 < len && isalpha((unsigned char)s[i + 1]))
            uart_putc((unsigned char)(toupper((unsigned char)s[++i]) - 64));
        else
            uart_putc((unsigned char)s[i]);
    }
}

static void wait_ticks(unsigned long n)
{
    unsigned long start = TICKS;
    while (SINCE(start) < n && !stop_requested) {
        host_present();
        check_kill();
    }
}

static void wait_for(const char *want, int len, double secs)
{
    unsigned long start = TICKS, limit = (unsigned long)(secs * 18.2);
    int c, m = 0;

    host_present();
    io_result = 2;
    if (len == 0) {
        io_result = 0;
        return;
    }
    while (SINCE(start) < limit && !stop_requested) {
        c = uart_getc();
        if (c < 0) {
            host_present();
            check_kill();
            continue;
        }
        record_in(c);
        term_putc(&tt, (unsigned char)c);
        if (c == (unsigned char)want[m]) {
            if (++m == len) {
                io_result = 0;
                host_present();
                return;
            }
        } else {
            /* fall back on the tail of what has been seen */
            int k, j;
            for (k = m; k > 0; k--) {
                if (want[k - 1] != (char)c)
                    continue;
                for (j = 0; j < k - 1; j++)
                    if (want[j] != last_in[last_in_len - k + j])
                        break;
                if (j == k - 1)
                    break;
            }
            m = k;
        }
    }
}

/* ---- arrays, stacks, misc ---- */

static void array_put(int a, unsigned e, const sbuf *b)
{
    unsigned char far *p;
    int n = b->len;
    if (a < 1 || a > 32 || arrays[a] == NULL || e < 1 || e > array_n[a])
        rt_error("Bad array or element number");
    if ((unsigned)n > array_size[a])
        n = (int)array_size[a];
    if (n > 255)
        n = 255;
    p = arrays[a] + (e - 1) * (array_size[a] + 1);
    p[0] = (unsigned char)n;
    _fmemcpy(p + 1, b->s, n);
}

static void hex_text(unsigned long v, int digits, char *out)
{
    static const char d[] = "0123456789ABCDEF";
    int i;
    for (i = digits - 1; i >= 0; i--) {
        out[i] = d[(unsigned)v & 15];
        v >>= 4;
    }
    out[digits] = 0;
}

static unsigned crc16_step(unsigned crc, unsigned char b)
{
    int i;
    crc ^= (unsigned)b << 8;
    for (i = 0; i < 8; i++)
        crc = (crc & 0x8000U) ? (crc << 1) ^ 0x1021 : crc << 1;
    return crc & 0xFFFFU;
}

static unsigned long crc32_step(unsigned long crc, unsigned char b)
{
    int i;
    crc ^= b;
    for (i = 0; i < 8; i++)
        crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320UL : crc >> 1;
    return crc;
}

static FILE **file_slot(FILE **table, int h)
{
    if (h < 1 || h > 4)
        rt_error("File handle must be 1 to 4");
    return &table[h];
}

static long file_length(FILE *f)
{
    long at = ftell(f), n;
    fseek(f, 0L, SEEK_END);
    n = ftell(f);
    fseek(f, at, SEEK_SET);
    return n;
}

static int at_eof(FILE *f)
{
    int c;
    if (f == NULL)
        return 1;
    c = fgetc(f);
    if (c == EOF)
        return 1;
    ungetc(c, f);
    return 0;
}

static void find_result(int slot, unsigned rc)
{
    io_result = rc;
    set_cstr(slot, rc == 0 ? find_block.name : "");
}

static void do_interrupt(int slot)
{
    union REGS r;
    struct SREGS s;
    char out[80];
    int intno = vint(slot);

    r.w.ax = (unsigned)vlong(slot + 1);
    r.w.bx = (unsigned)vlong(slot + 2);
    r.w.cx = (unsigned)vlong(slot + 3);
    r.w.dx = (unsigned)vlong(slot + 4);
    r.w.si = (unsigned)vlong(slot + 5);
    r.w.di = (unsigned)vlong(slot + 6);
    s.ds = (unsigned)vlong(slot + 7);
    s.es = (unsigned)vlong(slot + 8);
    int86x(intno, &r, &r, &s);
    sprintf(out, "%u %u %u %u %u %u %u %u %u %u %u %u %u",
            r.h.ah, r.h.al, r.h.bh, r.h.bl, r.h.ch, r.h.cl, r.h.dh, r.h.dl,
            r.w.si, r.w.di, s.ds, s.es, r.w.cflag);
    set_cstr(slot, out);
}

static int mouse_call(int ax, int bx, int cx, int dx, int *rcx, int *rdx)
{
    union REGS r;
    /* a null vector means no driver: INT 33h would jump to nowhere */
    if (_dos_getvect(0x33) == NULL) {
        if (rcx != NULL) *rcx = 0;
        if (rdx != NULL) *rdx = 0;
        return 0;
    }
    r.w.ax = ax; r.w.bx = bx; r.w.cx = cx; r.w.dx = dx;
    int86(0x33, &r, &r);
    if (rcx != NULL) *rcx = r.w.cx;
    if (rdx != NULL) *rdx = r.w.dx;
    return ax == 0 ? r.w.ax : r.w.bx;
}

static void strip_bang_options(char *s)
{
    char *p;
    while ((p = strrchr(s, '!')) != NULL && (p == s || p[-1] == ' ') && strlen(p) <= 2) {
        *p = 0;
        while (p > s && p[-1] == ' ')
            *--p = 0;
    }
}

static int proto_of(int n)
{
    switch (n) {
    case 1: case 2: return 0;   /* Zmodem, ZedZap */
    case 3: return 4;           /* ASCII */
    case 4: return 2;           /* Xmodem */
    case 5: return 3;           /* Xmodem-1K */
    case 7: return 1;           /* Ymodem */
    }
    return -1;
}

static void do_transfer(int upload, int proto, const char *files)
{
    char list[256], *tok;
    struct find_t f;
    char path[100], *dir;
    int p = proto_of(proto);
    int rc = 1;

    if (p < 0) {
        io_result = 1;
        return;
    }
    if (!upload) {
        io_result = host_transfer(0, p, files);
        return;
    }
    strncpy(list, files, 255);
    list[255] = 0;
    for (tok = strtok(list, " "); tok != NULL; tok = strtok(NULL, " ")) {
        strcpy(path, tok);
        dir = strrchr(path, '\\');
        dir = dir != NULL ? dir + 1 : path;
        if (_dos_findfirst(tok, _A_NORMAL, &f) != 0) {
            rc = 2;
            continue;
        }
        do {
            strcpy(dir, f.name);
            rc = host_transfer(1, p, path);
        } while (rc == 0 && _dos_findnext(&f) == 0);
    }
    io_result = rc;
}

/* Seconds since 1970 from a DOS file date and time, as local time. */
static double unix_time(unsigned date, unsigned tod)
{
    static const unsigned before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    int year = (date >> 9) + 1980, month = (date >> 5) & 15, day = date & 31;
    long days;

    if (month < 1)
        month = 1;
    days = (year - 1970) * 365L + (year - 1969) / 4 + before[(month - 1) % 12] + day - 1;
    if (year % 4 == 0 && month > 2)
        days++;
    return days * 86400.0 + (tod >> 11) * 3600.0 + ((tod >> 5) & 63) * 60.0 + (tod & 31) * 2.0;
}

/* ---- built-in dispatch ---- */

static void builtin(int id, int argc)
{
    int b = sp - argc;      /* first argument's slot; results land here */
    int i, x, y;
    char t[80];
    FILE **fp;
    unsigned u;
    long l;

    if (b + 1 >= STACK_SLOTS)
        rt_error("Expression too complex");

    switch (id) {
    /* ---- screen ---- */
    case BI_ATTR: set_num(b, term_attr(&tt)); break;
    case BI_SETATTR: set_term_attr(vint(b)); break;
    case BI_ATTRBLOCK:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        { int x2 = vint(b + 2), y2 = vint(b + 3); wxy(&x2, &y2);
          fill_block(x, y, x2, y2, -1, vint(b + 4)); }
        break;
    case BI_BOX:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        { int x2 = vint(b + 2), y2 = vint(b + 3); wxy(&x2, &y2);
          draw_box(x, y, x2, y2, vint(b + 4), vint(b + 5)); }
        break;
    case BI_CHARBLOCK:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        { int x2 = vint(b + 2), y2 = vint(b + 3); wxy(&x2, &y2);
          fill_block(x, y, x2, y2, vchar(b + 4), term_attr(&tt)); }
        break;
    case BI_FILLBLOCK:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        { int x2 = vint(b + 2), y2 = vint(b + 3); wxy(&x2, &y2);
          fill_block(x, y, x2, y2, vchar(b + 5), vint(b + 4)); }
        break;
    case BI_CLEARSCREEN:
        term_clear(&tt);
        fill_block(1, 25, 80, 25, ' ', term_attr(&tt));
        break;
    case BI_CURSOR: host_cursor(vint(b)); break;
    case BI_GETATTRXY:
    case BI_GETCHARXY:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        { cell_t far *c = cellp(x, y);
          set_num(b, c == NULL ? 0 : (id == BI_GETATTRXY ? CELL_ATTR(*c) : CELL_CH(*c))); }
        break;
    case BI_GOTOXY:
        x = vint(b); y = vint(b + 1);
        if (nwins > 0) {
            wins[nwins - 1].cx = x;
            wins[nwins - 1].cy = y;
            break;
        }
        tt.x = x < 1 ? 0 : (x > 80 ? 79 : x - 1);
        tt.y = y < 1 ? 0 : (y > 24 ? 23 : y - 1);
        tt.wrap_pending = 0;
        break;
    case BI_INWINDOW: set_num(b, in_window); break;
    case BI_PRINT:
    case BI_PRINTLN:
        for (i = 0; i < argc; i++) {
            vstr(b + i, &a0);
            if (nwins > 0)
                win_print(a0.s, a0.len);
            else
                term_write(&tt, a0.s, a0.len);
        }
        if (id == BI_PRINTLN) {
            if (nwins > 0)
                win_print("\r\n", 2);
            else
                term_write(&tt, "\r\n", 2);
        }
        break;
    case BI_REMOVEWINDOW: remove_window(); break;
    case BI_SCRCOL: set_num(b, 80); break;
    case BI_SCRLEN: set_num(b, 25); break;
    case BI_SCROLL:
        x = vint(b + 1); y = vint(b + 2); wxy(&x, &y);
        { int x2 = vint(b + 3), y2 = vint(b + 4); wxy(&x2, &y2);
          do_scroll(vint(b), x, y, x2, y2, vint(b + 5), vint(b + 6)); }
        break;
    case BI_SELECTBAR:
        set_num(b, select_bar(vint(b), vint(b + 1), vint(b + 2), vint(b + 3),
                              vint(b + 4), vint(b + 5), vint(b + 6)));
        break;
    case BI_SETBARTXT:
        i = vint(b);
        if (i >= 1 && i < MAX_BARTXT) {
            vstr(b + 1, &a0);
            if (bar_text[i] != NULL)
                _ffree(bar_text[i]);
            bar_text[i] = (char far *)_fmalloc(a0.len + 1);
            if (bar_text[i] != NULL)
                _fmemcpy(bar_text[i], a0.s, a0.len + 1);
        }
        break;
    case BI_NOSOUND: nosound(); break;
    case BI_SOUND: sound((unsigned)vlong(b)); break;
    case BI_WHEREX: set_num(b, nwins > 0 ? wins[nwins - 1].cx : tt.x + 1); break;
    case BI_WHEREY: set_num(b, nwins > 0 ? wins[nwins - 1].cy : tt.y + 1); break;
    case BI_WINDOW: open_window(b); break;
    case BI_WRITEASTR:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        set_term_attr(vint(b + 2));
        vstr(b + 3, &a0);
        put_text(x, y, a0.s, a0.len, term_attr(&tt));
        break;
    case BI_WRITEATTR:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        fill_block(x, y, x, y, -1, vint(b + 2));
        break;
    case BI_WRITECHAR:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        put_cell(x, y, vchar(b + 2), term_attr(&tt));
        break;
    case BI_WRITECOLORSTR:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        vstr(b + 2, &a0);
        write_color(x, y, a0.s, a0.len);
        break;
    case BI_WRITESTR:
        x = vint(b); y = vint(b + 1); wxy(&x, &y);
        vstr(b + 2, &a0);
        put_text(x, y, a0.s, a0.len, term_attr(&tt));
        break;
    case BI_MOUSE: mouse_call(vint(b) ? 1 : 2, 0, 0, 0, NULL, NULL); break;
    case BI_MOUSEDETECTED: set_num(b, mouse_call(0, 0, 0, 0, NULL, NULL) != 0); break;
    case BI_MOUSEGOTOXY: mouse_call(4, 0, (vint(b) - 1) * 8, (vint(b + 1) - 1) * 8, NULL, NULL); break;
    case BI_MOUSELEFT: set_num(b, (mouse_call(3, 0, 0, 0, NULL, NULL) & 1) != 0); break;
    case BI_MOUSERIGHT: set_num(b, (mouse_call(3, 0, 0, 0, NULL, NULL) & 2) != 0); break;
    case BI_MOUSEWINDOW:
        mouse_call(7, 0, (vint(b) - 1) * 8, (vint(b + 2) - 1) * 8, NULL, NULL);
        mouse_call(8, 0, (vint(b + 1) - 1) * 8, (vint(b + 3) - 1) * 8, NULL, NULL);
        break;
    case BI_MOUSEX:
        mouse_call(3, 0, 0, 0, &x, &y);
        set_num(b, x / 8 + 1);
        break;
    case BI_MOUSEY:
        mouse_call(3, 0, 0, 0, &x, &y);
        set_num(b, y / 8 + 1);
        break;

    /* ---- keyboard ---- */
    case BI_ALTPRESSED: set_num(b, (SHIFTS & 8) != 0); break;
    case BI_CTRLPRESSED: set_num(b, (SHIFTS & 4) != 0); break;
    case BI_SHIFTPRESSED: set_num(b, (SHIFTS & 3) != 0); break;
    case BI_GETKEY:
        wait_key();
        set_num(b, key_val);
        break;
    case BI_INPUT: do_input(b); break;
    case BI_KEY: set_num(b, key_val); break;
    case BI_KEYPRESSED:
        host_present();
        set_num(b, host_key_ready() != 0);
        break;
    case BI_WAITENTER:
        while ((wait_key() & 0xFF) != 13 && !stop_requested)
            ;
        break;

    /* ---- strings and numbers ---- */
    case BI_BLANKAFTER:
    case BI_BLANKBEFORE:
        vstr(b, &a0);
        x = vint(b + 1);
        if (x > 255) x = 255;
        y = x - a0.len;
        if (y > 0) {
            if (id == BI_BLANKBEFORE)
                memmove(a0.s + y, a0.s, a0.len);
            memset(id == BI_BLANKBEFORE ? a0.s : a0.s + a0.len, ' ', y);
            a0.len = x;
        }
        set_str(b, a0.s, a0.len);
        break;
    case BI_CHR:
        t[0] = (char)vint(b);
        set_str(b, t, 1);
        break;
    case BI_COPY:
        vstr(b, &a0);
        x = vint(b + 1); y = vint(b + 2);
        if (x < 1) x = 1;
        if (x > a0.len) y = 0;
        if (y > a0.len - x + 1) y = a0.len - x + 1;
        if (y < 0) y = 0;
        set_str(b, a0.s + x - 1, y);
        break;
    case BI_DELETE:
        vstr(b, &a0);
        x = vint(b + 1); y = vint(b + 2);
        if (x >= 1 && x <= a0.len && y > 0) {
            if (y > a0.len - x + 1) y = a0.len - x + 1;
            memmove(a0.s + x - 1, a0.s + x - 1 + y, a0.len - x - y + 1);
            a0.len -= y;
        }
        set_str(b, a0.s, a0.len);
        break;
    case BI_GRABWORD:
        vstr(b, &a0);
        x = vint(b + 1);
        { int p = 0, w = 0, st = 0, en = 0;
          while (p < a0.len && w < x) {
              while (p < a0.len && a0.s[p] == ' ') p++;
              st = p;
              while (p < a0.len && a0.s[p] != ' ') p++;
              en = p;
              if (en > st) w++;
          }
          set_str(b, a0.s + st, w == x ? en - st : 0); }
        break;
    case BI_INTEGER: set_num(b, vnum(b) < 0 ? ceil(vnum(b)) : floor(vnum(b))); break;
    case BI_LENGTH:
        vstr(b, &a0);
        set_num(b, a0.len);
        break;
    case BI_NUMCHARS:
        x = vint(b + 1);
        if (x > 255) x = 255;
        if (x < 0) x = 0;
        memset(a0.s, vchar(b), x);
        set_str(b, a0.s, x);
        break;
    case BI_ORD:
        vstr(b, &a0);
        set_num(b, a0.len ? (unsigned char)a0.s[0] : 0);
        break;
    case BI_PARAMETER:
        x = vint(b);
        strncpy(a0.s, script_args, 255);
        a0.s[255] = 0;
        { char *w = strtok(a0.s, " ");
          for (i = 1; i < x && w != NULL; i++) w = strtok(NULL, " ");
          set_cstr(b, w != NULL ? w : ""); }
        break;
    case BI_POS:
        vstr(b, &a0);
        vstr(b + 1, &a1);
        y = 0;
        for (x = 0; x + a0.len <= a1.len && a0.len > 0; x++)
            if (memcmp(a1.s + x, a0.s, a0.len) == 0) {
                y = x + 1;
                break;
            }
        set_num(b, y);
        break;
    case BI_ROUND: set_num(b, floor(vnum(b) + 0.5)); break;
    case BI_STLOCASE:
    case BI_STUPCASE:
        vstr(b, &a0);
        for (i = 0; i < a0.len; i++)
            a0.s[i] = (char)(id == BI_STUPCASE ? toupper((unsigned char)a0.s[i])
                                               : tolower((unsigned char)a0.s[i]));
        set_str(b, a0.s, a0.len);
        break;
    case BI_BINARY:
        { unsigned long v = (unsigned long)vlong(b);
          x = vint(b + 1);
          if (x > 32) x = 32;
          if (x < 1) x = 1;
          for (i = 0; i < x; i++)
              t[i] = (char)('0' + ((v >> (x - 1 - i)) & 1));
          set_str(b, t, x); }
        break;
    case BI_BINTOINT:
        vstr(b, &a0);
        { unsigned long v = 0;
          for (i = 0; i < a0.len; i++)
              v = v * 2 + (a0.s[i] == '1');
          set_num(b, (double)v); }
        break;
    case BI_BYTETOHEX: hex_text((unsigned long)vlong(b), 2, t); set_cstr(b, t); break;
    case BI_WORDTOHEX: hex_text((unsigned long)vlong(b), 4, t); set_cstr(b, t); break;
    case BI_LONGTOHEX: hex_text((unsigned long)vlong(b), 8, t); set_cstr(b, t); break;
    case BI_HEXTOINTEGER:
        vstr(b, &a0);
        set_num(b, (double)strtoul(a0.s, NULL, 16));
        break;
    case BI_GETCRC: set_num(b, crc16_step((unsigned)vlong(b + 1), (unsigned char)vint(b))); break;
    case BI_GETCRCLONG:
        set_num(b, (double)crc32_step((unsigned long)vlong(b + 1), (unsigned char)vint(b)));
        break;
    case BI_RANDOM:
        l = vlong(b);
        set_num(b, l > 0 ? (double)(((unsigned long)rand() * 32768UL + rand()) % (unsigned long)l) : 0);
        break;
    case BI_RANDOMIZE: srand((unsigned)TICKS); break;
    case BI_COMMENTNUM: set_num(b, prog->ncomments); break;
    case BI_COMMENTSTR:
        x = vint(b);
        set_cstr(b, x >= 1 && x <= prog->ncomments ? prog->comments[x - 1] : "");
        break;

    /* ---- arrays, stacks ---- */
    case BI_INITARRAY:
        x = vint(b);
        { unsigned n = (unsigned)vlong(b + 1), sz = (unsigned)vlong(b + 2);
          unsigned long total = (unsigned long)n * (sz + 1UL);
          if (x < 1 || x > 32 || total == 0 || total > 65000UL)
              rt_error("Bad array size");
          if (arrays[x] != NULL) _ffree(arrays[x]);
          arrays[x] = (unsigned char far *)_fmalloc((unsigned)total);
          io_result = arrays[x] == NULL;
          if (arrays[x] != NULL) {
              _fmemset(arrays[x], 0, (unsigned)total);
              array_n[x] = n;
              array_size[x] = sz;
          } }
        break;
    case BI_PUTARRAY:
        vstr(b + 2, &a0);
        array_put(vint(b), (unsigned)vlong(b + 1), &a0);
        break;
    case BI_GETARRAY:
        x = vint(b);
        u = (unsigned)vlong(b + 1);
        if (x < 1 || x > 32 || arrays[x] == NULL || u < 1 || u > array_n[x])
            rt_error("Bad array or element number");
        { unsigned char far *p = arrays[x] + (u - 1) * (array_size[x] + 1);
          _fmemcpy(stk[b].s, p, p[0] + 1U);
          stk[b].type = T_STR; }
        break;
    case BI_FREEARRAY:
        x = vint(b);
        if (x >= 1 && x <= 32 && arrays[x] != NULL) {
            _ffree(arrays[x]);
            arrays[x] = NULL;
        }
        break;
    case BI_STACKPUSH:
        if (ustack_n >= USER_SLOTS)
            rt_error("User stack full");
        var_store(&user_stack[ustack_n++], &stk[STACK_SLOTS - 1]);
        break;
    case BI_STACKPOP:
    case BI_STACKLOOK:
        if (ustack_n == 0)
            rt_error("User stack empty");
        var_load(STACK_SLOTS - 1, &user_stack[ustack_n - 1]);
        var_store(&vars[vint(b)], &stk[STACK_SLOTS - 1]);
        if (id == BI_STACKPOP)
            var_free(&user_stack[--ustack_n]);
        break;
    case BI_QUEUEPUSH:
        if (uqueue_n >= USER_SLOTS)
            rt_error("User queue full");
        var_store(&user_queue[(uqueue_head + uqueue_n++) % USER_SLOTS], &stk[STACK_SLOTS - 1]);
        break;
    case BI_QUEUEPOP:
    case BI_QUEUELOOK:
        if (uqueue_n == 0)
            rt_error("User queue empty");
        var_load(STACK_SLOTS - 1, &user_queue[uqueue_head]);
        var_store(&vars[vint(b)], &stk[STACK_SLOTS - 1]);
        if (id == BI_QUEUEPOP) {
            var_free(&user_queue[uqueue_head]);
            uqueue_head = (uqueue_head + 1) % USER_SLOTS;
            uqueue_n--;
        }
        break;

    /* ---- serial ---- */
    case BI_CARRIER: set_num(b, uart_carrier()); break;
    case BI_CHARSWAITING: set_num(b, uart_waiting()); break;
    case BI_CLOSECOM: uart_close(); break;
    case BI_CLRLASTINCOMING: last_in_len = 0; break;
    case BI_DEVICERESULT: set_num(b, device_result); break;
    case BI_IORESULT: set_num(b, io_result); break;
    case BI_DEVICERESULTSTR:
        sprintf(t, vint(b) == 0 ? "Ok" : "Unknown error code %d", vint(b));
        set_cstr(b, t);
        break;
    case BI_FLUSHINBUFFER: uart_flush(); break;
    case BI_GETBAUD: set_num(b, (double)host_baud()); break;
    case BI_GETCHAR:
        i = uart_getc();
        if (i >= 0) {
            t[0] = (char)record_in(i);
            set_str(b, t, 1);
        } else {
            set_str(b, t, 0);
        }
        break;
    case BI_GETCHARTIMEOUT:
        { unsigned long start = TICKS, n = (unsigned long)vlong(b);
          while ((i = uart_getc()) < 0 && SINCE(start) < n && !stop_requested)
              check_kill();
          if (i >= 0) {
              t[0] = (char)record_in(i);
              set_str(b, t, 1);
          } else {
              set_str(b, t, 0);
          } }
        break;
    case BI_GETDATA: set_num(b, host_line()[0] - '0'); break;
    case BI_GETINTERFACE: set_num(b, uart_is_open() ? 1 : 0); break;
    case BI_GETPARITY:
        t[0] = (char)toupper((unsigned char)host_line()[1]);
        set_str(b, t, 1);
        break;
    case BI_GETPORT: set_num(b, host_port()); break;
    case BI_GETSTOP: set_num(b, host_line()[2] - '0'); break;
    case BI_HANGUP: host_hangup(); break;
    case BI_INITDEVICE:
        device_result = host_open(vint(b + 1), vlong(b + 2), host_line()) ? 0 : 1;
        break;
    case BI_INITDIRECT:
        vstr(b + 5, &a0);
        sprintf(t, "%d%c%d", vint(b + 3), a0.len ? a0.s[0] : 'N', vint(b + 4));
        device_result = host_open(vint(b + 1), vlong(b + 2), t) ? 0 : 1;
        break;
    case BI_LASTINCOMING: set_str(b, last_in, last_in_len); break;
    case BI_SEND:
        vstr(b, &a0);
        send_text(a0.s, a0.len, 1);
        break;
    case BI_SENDRAW:
        vstr(b, &a0);
        send_text(a0.s, a0.len, 0);
        break;
    case BI_WAITFOR:
        vstr(b, &a0);
        wait_for(a0.s, a0.len, vnum(b + 1));
        break;

    /* ---- text files ---- */
    case BI_OPENTEXT:
        fp = file_slot(text_files, vint(b));
        vstr(b + 1, &a0);
        if (*fp != NULL) fclose(*fp);
        x = vint(b + 2);
        *fp = fopen(a0.s, x == 0 ? "r" : (x == 1 ? "w" : "a"));
        io_result = *fp == NULL ? 2 : 0;
        last_text = vint(b);
        break;
    case BI_CLOSETEXT:
        fp = file_slot(text_files, vint(b));
        if (*fp != NULL) fclose(*fp);
        *fp = NULL;
        break;
    case BI_ENDOFTEXTFILE:
        fp = file_slot(text_files, vint(b));
        set_num(b, at_eof(*fp));
        break;
    case BI_POSTEXT:
        fp = file_slot(text_files, vint(b));
        set_num(b, *fp != NULL ? (double)ftell(*fp) : 0);
        break;
    case BI_READTEXT:
        fp = file_slot(text_files, vint(b));
        a0.s[0] = 0;
        io_result = *fp == NULL || fgets(a0.s, 255, *fp) == NULL;
        a0.s[strcspn(a0.s, "\r\n")] = 0;
        set_cstr(b, a0.s);
        break;
    case BI_SEEKTEXT:
        fp = file_slot(text_files, vint(b));
        io_result = *fp == NULL || fseek(*fp, vlong(b + 1), SEEK_SET) != 0;
        break;
    case BI_SIZETEXT:
        fp = file_slot(text_files, vint(b));
        set_num(b, *fp != NULL ? (double)file_length(*fp) : 0);
        break;
    case BI_WRITELNTEXT:
    case BI_WRITETEXT:
        /* one argument means the file used last (PRINT.TSL does this) */
        i = argc > 1 ? 1 : 0;
        fp = file_slot(text_files, argc > 1 ? vint(b) : last_text);
        if (argc > 1)
            last_text = vint(b);
        for (; i < argc; i++) {
            vstr(b + i, &a0);
            if (*fp != NULL)
                fwrite(a0.s, 1, a0.len, *fp);
        }
        if (id == BI_WRITELNTEXT && *fp != NULL)
            fputc('\n', *fp);
        io_result = *fp == NULL;
        break;

    /* ---- binary files ---- */
    case BI_OPEN:
        fp = file_slot(bin_files, vint(b));
        vstr(b + 1, &a0);
        if (*fp != NULL) fclose(*fp);
        x = vint(b + 2);
        *fp = fopen(a0.s, x == 0 ? "rb" : (x == 1 ? "wb" : "ab"));
        io_result = *fp == NULL ? 2 : 0;
        break;
    case BI_CLOSE:
        fp = file_slot(bin_files, vint(b));
        if (*fp != NULL) fclose(*fp);
        *fp = NULL;
        break;
    case BI_EOF:
        fp = file_slot(bin_files, vint(b));
        set_num(b, at_eof(*fp));
        break;
    case BI_FILEPOS:
        fp = file_slot(bin_files, vint(b));
        set_num(b, *fp != NULL ? (double)ftell(*fp) : 0);
        break;
    case BI_FILESIZE:
        fp = file_slot(bin_files, vint(b));
        set_num(b, *fp != NULL ? (double)file_length(*fp) : 0);
        break;
    case BI_READ:
        fp = file_slot(bin_files, vint(b));
        x = vint(b + 1);
        if (x > 255) x = 255;
        x = *fp != NULL ? (int)fread(a0.s, 1, x, *fp) : 0;
        set_str(b, a0.s, x);
        break;
    case BI_SEEK:
        fp = file_slot(bin_files, vint(b));
        io_result = *fp == NULL || fseek(*fp, vlong(b + 1), SEEK_SET) != 0;
        break;
    case BI_WRITE:
        fp = file_slot(bin_files, vint(b));
        vstr(b + 1, &a0);
        io_result = *fp == NULL || fwrite(a0.s, 1, a0.len, *fp) != (unsigned)a0.len;
        break;

    /* ---- DOS ---- */
    case BI_DELETEFILE:
        vstr(b, &a0);
        io_result = remove(a0.s) != 0;
        break;
    case BI_EXEC:
        vstr(b, &a0);
        strip_bang_options(a0.s);
        host_present();
        io_result = system(a0.s) != 0;
        break;
    case BI_FINDFIRST:
        vstr(b, &a0);
        find_result(b, _dos_findfirst(a0.s, (unsigned)vint(b + 1), &find_block));
        break;
    case BI_FINDNEXT: find_result(b, _dos_findnext(&find_block)); break;
    case BI_FINDNEXTATTR: set_num(b, find_block.attrib); break;
    case BI_FINDNEXTSIZE: set_num(b, (double)find_block.size); break;
    case BI_FINDNEXTTIME:
        set_num(b, unix_time(find_block.wr_date, find_block.wr_time));
        break;
    case BI_RENAME:
        vstr(b, &a0);
        vstr(b + 1, &a1);
        io_result = rename(a0.s, a1.s) != 0;
        break;

    /* ---- date and time ---- */
    case BI_GETDATE:
    case BI_GETDATERAW:
    case BI_GETTIME:
        { static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
          struct dosdate_t d;
          struct dostime_t h;
          _dos_getdate(&d);
          _dos_gettime(&h);
          if (id == BI_GETDATE)
              sprintf(t, "%d-%.3s-%d", d.day, months + (d.month - 1) * 3, d.year);
          else if (id == BI_GETDATERAW)
              sprintf(t, "%04d %02d %02d %02d", d.year, d.month, d.day, d.dayofweek);
          else
              sprintf(t, "%02d:%02d:%02d", h.hour, h.minute, h.second); }
        set_cstr(b, t);
        break;
    case BI_RESETTIMER:
        x = vint(b);
        if (x < 1 || x > 4)
            rt_error("Timer must be 1 to 4");
        timer_start[x] = TICKS;
        timer_len[x] = (unsigned long)(vnum(b + 1) * 18.2);
        break;
    case BI_SETDATE:
        { struct dosdate_t d;
          d.year = (unsigned short)vint(b);
          d.month = (unsigned char)vint(b + 1);
          d.day = (unsigned char)vint(b + 2);
          io_result = _dos_setdate(&d); }
        break;
    case BI_SETTIME:
        { struct dostime_t d;
          d.hour = (unsigned char)vint(b);
          d.minute = (unsigned char)vint(b + 1);
          d.second = (unsigned char)vint(b + 2);
          d.hsecond = (unsigned char)(argc > 3 ? vint(b + 3) : 0);
          io_result = _dos_settime(&d); }
        break;
    case BI_TIMEELAPSED:
        x = vint(b);
        if (x < 1 || x > 4)
            rt_error("Timer must be 1 to 4");
        set_num(b, (double)(SINCE(timer_start[x])) * 54.925);
        break;
    case BI_TIMEREXPIRED:
        x = vint(b);
        if (x < 1 || x > 4)
            rt_error("Timer must be 1 to 4");
        set_num(b, SINCE(timer_start[x]) >= timer_len[x]);
        host_present();
        break;
    case BI_WAIT: wait_ticks((unsigned long)(vnum(b) * 0.182)); break;

    /* ---- Terminate control ---- */
    case BI_DIAL:
        io_result = 0;
        for (i = 0; i < argc && !io_result; i++)
            io_result = host_dial(vint(b + i));
        break;
    case BI_DOWNLOAD:
        if (argc > 1)
            vstr(b + 1, &a0);
        else
            a0.s[0] = 0;
        do_transfer(0, vint(b), a0.s);
        break;
    case BI_UPLOAD:
        vstr(b + 1, &a0);
        do_transfer(1, vint(b), a0.s);
        break;
    case BI_EXITTERMINATE: host_exit(argc > 0 ? vint(b) : 1); break;
    case BI_GETUSERNAME: set_cstr(b, host_user(0)); break;
    case BI_GETUSERPASSWORD: set_cstr(b, host_user(1)); break;
    case BI_MAINLOOP: host_main_loop((unsigned)vlong(b)); break;
    case BI_SETTERMINAL: host_set_terminal(vint(b)); break;
    case BI_WRITETERMINAL:
        vstr(b, &a0);
        term_write(&tt, a0.s, a0.len);
        break;
    case BI_SENDFAX: io_result = 1; break;      /* RETERM has no fax support */

    /* ---- hardware ---- */
    case BI_FREEMEM:
        u = 0;
        _dos_allocmem(0xFFFF, &u);
        set_num(b, (double)u * 16.0);
        break;
    case BI_STACKFREE: set_num(b, (double)stackavail()); break;
    case BI_INTERRUPT: do_interrupt(b); break;
    case BI_MEM:
        set_num(b, *(unsigned char far *)MK_FP((unsigned)vlong(b), (unsigned)vlong(b + 1)));
        break;
    case BI_PORTIN: set_num(b, inp((unsigned)vlong(b))); break;
    case BI_PORTOUT: outp((unsigned)vlong(b), vint(b + 1)); break;
    case BI_PUTMEM:
        *(unsigned char far *)MK_FP((unsigned)vlong(b + 1), (unsigned)vlong(b + 2)) = (unsigned char)vint(b);
        break;
    case BI_VARFREE:
        if ((unsigned)vint(b) < nvars)
            var_free(&vars[vint(b)]);
        break;
    case BI_VARNUM: break;      /* the reference is already the number */
    case BI_VARSEG:
    case BI_VAROFS:
        { void far *a = &vars[(unsigned)vint(b) % nvars];
          set_num(b, id == BI_VARSEG ? FP_SEG(a) : FP_OFF(a)); }
        break;
    default:
        rt_error("Command not available");
    }
    sp = b + (bi_table[id].kind == 'C' || bi_table[id].kind == 'R' ? 0 : 1);
}

static void set_system(int id)
{
    int v = (int)vlong(sp);
    switch (id) {
    case BI_ATTR: set_term_attr(v); break;
    case BI_INWINDOW: in_window = v; break;
    case BI_KEY: key_val = (unsigned)vlong(sp); break;
    case BI_IORESULT: io_result = (unsigned)v; break;
    case BI_DEVICERESULT: device_result = (unsigned)v; break;
    case BI_LASTINCOMING:
        vstr(sp, &a0);
        memcpy(last_in, a0.s, a0.len);
        last_in_len = a0.len;
        break;
    }
}

/* ---- the interpreter loop ---- */

static int compare(int a)
{
    int n;
    if (stk[a].type == T_NUM && stk[a + 1].type == T_NUM) {
        double d = stk[a].n - stk[a + 1].n;
        return d < 0 ? -1 : (d > 0);
    }
    vstr(a, &a1);
    vstr(a + 1, &a2);
    n = a1.len < a2.len ? a1.len : a2.len;
    n = memcmp(a1.s, a2.s, n);
    return n != 0 ? n : a1.len - a2.len;
}

static void binary_op(int op)
{
    int a = sp - 2;
    double x, y;

    sp--;
    if (op == OP_ADD && (stk[a].type == T_STR || stk[a + 1].type == T_STR)) {
        vstr(a, &a1);
        vstr(a + 1, &a2);
        if (a1.len + a2.len > 255)
            a2.len = 255 - a1.len;
        memcpy(a1.s + a1.len, a2.s, a2.len);
        set_str(a, a1.s, a1.len + a2.len);
        return;
    }
    if (op >= OP_EQ && op <= OP_GE) {
        int c = compare(a);
        int r = 0;
        switch (op) {
        case OP_EQ: r = c == 0; break;
        case OP_NE: r = c != 0; break;
        case OP_LT: r = c < 0; break;
        case OP_GT: r = c > 0; break;
        case OP_LE: r = c <= 0; break;
        case OP_GE: r = c >= 0; break;
        }
        set_num(a, r);
        return;
    }
    x = vnum(a);
    y = vnum(a + 1);
    switch (op) {
    case OP_ADD: x += y; break;
    case OP_SUB: x -= y; break;
    case OP_MUL: x *= y; break;
    case OP_DIV:
        if (y == 0)
            rt_error("Division by zero");
        x /= y;
        break;
    case OP_MOD:
        if (y == 0)
            rt_error("Division by zero");
        x = fmod(x, y);
        break;
    case OP_POW: x = pow(x, y); break;
    case OP_AND: x = (double)(unsigned long)((unsigned long)x & (unsigned long)y); break;
    case OP_OR:  x = (double)(unsigned long)((unsigned long)x | (unsigned long)y); break;
    }
    set_num(a, x);
}

static void execute(void)
{
    const unsigned char far *c = prog->code;
    unsigned pc = 0, count = 0, v;
    unsigned char op;
    unsigned long last_tick = TICKS;

#define RD16() (pc += 2, c[pc - 2] | ((unsigned)c[pc - 1] << 8))
#define NEED(n) if (sp + (n) >= STACK_SLOTS - 1) rt_error("Expression too complex")

    for (;;) {
        if (++count == 0x100) {
            count = 0;
            if (TICKS != last_tick) {
                last_tick = TICKS;
                host_present();
                check_kill();
            }
        }
        if (stop_requested)
            return;
        op = c[pc++];
        switch (op) {
        case OP_END:
            return;
        case OP_PUSHN:
            NEED(1);
            stk[sp].type = T_NUM;
            _fmemcpy(&stk[sp].n, c + pc, 8);
            pc += 8;
            sp++;
            break;
        case OP_PUSHI:
            NEED(1);
            v = RD16();
            set_num(sp++, (short)v);
            break;
        case OP_PUSHS:
            NEED(1);
            v = c[pc];
            stk[sp].type = T_STR;
            _fmemcpy(stk[sp].s, c + pc, v + 1);
            pc += v + 1;
            sp++;
            break;
        case OP_LOAD:
            NEED(1);
            v = RD16();
            var_load(sp++, &vars[v]);
            break;
        case OP_STORE:
            v = RD16();
            var_store(&vars[v], &stk[--sp]);
            break;
        case OP_NOT:
            set_num(sp - 1, vnum(sp - 1) == 0);
            break;
        case OP_NEG:
            set_num(sp - 1, -vnum(sp - 1));
            break;
        case OP_JMP:
            pc = RD16();
            break;
        case OP_JZ:
            v = RD16();
            if (vnum(--sp) == 0)
                pc = v;
            break;
        case OP_CALL:
        case OP_GOSUB:
            v = RD16();
            if (ncalls >= CALL_DEPTH)
                rt_error("Functions nested too deeply");
            calls[ncalls++] = pc;
            pc = v;
            break;
        case OP_RET:
        case OP_RETURN:
            if (ncalls == 0)
                rt_error("Return without Gosub");
            pc = calls[--ncalls];
            break;
        case OP_POP:
            sp--;
            break;
        case OP_FORCHK:
            {
                unsigned vi = RD16(), li = RD16(), ii = RD16();
                double cur, lim, inc;
                v = RD16();
                var_load(sp, &vars[vi]);
                cur = vnum(sp);
                var_load(sp, &vars[li]);
                lim = vnum(sp);
                var_load(sp, &vars[ii]);
                inc = vnum(sp);
                if (inc >= 0 ? cur > lim : cur < lim)
                    pc = v;
            }
            break;
        case OP_BI:
            {
                int id = c[pc++], argc = c[pc++];
                /* reference arguments: keep the value for the Push family */
                if (id == BI_STACKPUSH || id == BI_QUEUEPUSH)
                    var_load(STACK_SLOTS - 1, &vars[vint(sp - 1)]);
                NEED(2);
                builtin(id, argc);
            }
            break;
        case OP_BISET:
            sp--;
            set_system(c[pc++]);
            break;
        default:
            if (op >= OP_ADD && op <= OP_GE)
                binary_op(op);
            else
                rt_error("Bad script code");
        }
    }
}

static void vm_reset(void)
{
    int i;
    for (i = 1; i <= 4; i++) {
        if (text_files[i] != NULL) fclose(text_files[i]);
        if (bin_files[i] != NULL) fclose(bin_files[i]);
        text_files[i] = bin_files[i] = NULL;
    }
    for (i = 1; i <= 32; i++) {
        if (arrays[i] != NULL) _ffree(arrays[i]);
        arrays[i] = NULL;
    }
    for (i = 0; i < MAX_BARTXT; i++) {
        if (bar_text[i] != NULL) _ffree(bar_text[i]);
        bar_text[i] = NULL;
    }
    while (nwins > 0)
        remove_window();
    for (i = 0; i < USER_SLOTS; i++) {
        var_free(&user_stack[i]);
        var_free(&user_queue[i]);
    }
    ustack_n = uqueue_n = uqueue_head = 0;
    if (vars != NULL) {
        unsigned n;
        for (n = 0; n < nvars; n++)
            var_free(&vars[n]);
        _ffree(vars);
    }
    vars = NULL;
    if (slot_text != NULL)
        _ffree(slot_text);
    slot_text = NULL;
}

static int run_program(const sc_program *p, const char *args, char *err)
{
    unsigned n;
    int i, rc = 0;

    prog = p;
    nvars = p->nvars;
    script_args = args;
    vm_err = err;
    sp = 0;
    ncalls = 0;
    stop_requested = 0;
    in_window = 1;
    key_val = 0;
    io_result = 0;
    device_result = 0;
    slot_text = (unsigned char far *)_fmalloc(STACK_SLOTS * 256U);
    vars = (val far *)_fmalloc((nvars + 1) * (unsigned)sizeof(val));
    if (slot_text == NULL || vars == NULL) {
        strcpy(err, "Not enough memory for script");
        vm_reset();
        return -1;
    }
    for (i = 0; i < STACK_SLOTS; i++)
        stk[i].s = slot_text + (unsigned)i * 256U;
    for (n = 0; n < nvars; n++) {
        vars[n].type = T_NUM;
        vars[n].n = 0;
        vars[n].s = NULL;
    }
    for (i = 0; i < USER_SLOTS; i++) {
        user_stack[i].type = user_queue[i].type = T_NUM;
        user_stack[i].s = user_queue[i].s = NULL;
    }
    if (setjmp(vm_bail) != 0)
        rc = -1;
    else
        execute();
    nosound();
    vm_reset();
    return rc;
}

/* The .TSC is rebuilt when the source is newer, as the original did. */
static int up_to_date(const char *tsl, const char *tsc)
{
    struct find_t a, b;
    if (_dos_findfirst(tsc, _A_NORMAL, &b) != 0)
        return 0;
    if (_dos_findfirst(tsl, _A_NORMAL, &a) != 0)
        return 1;
    if (b.wr_date != a.wr_date)
        return b.wr_date > a.wr_date;
    return b.wr_time >= a.wr_time;
}

int sc_run_file(const char *name, const char *args, char *err)
{
    static sc_program p;
    char tsl[80], tsc[80], *dot;
    FILE *f;
    int rc;

    strncpy(tsl, name, 70);
    tsl[70] = 0;
    dot = strrchr(tsl, '.');
    if (dot != NULL && strchr(dot, '\\') == NULL)
        *dot = 0;
    strcpy(tsc, tsl);
    strcat(tsl, ".TSL");
    strcat(tsc, ".TSC");

    if (up_to_date(tsl, tsc) && sc_load(tsc, &p) == 0) {
        rc = 0;
    } else {
        f = fopen(tsl, "r");
        if (f == NULL) {
            sprintf(err, "Script not found: %.40s", tsl);
            return -1;
        }
        fclose(f);
        if (sc_compile(tsl, &p, err) != 0)
            return -1;
        sc_save(tsc, &p);
    }
    host_script_begin();
    rc = run_program(&p, args, err);
    host_script_end();
    sc_free(&p);
    return rc;
}
