/* Faxes with a Class 2 modem. An overlay. Faxes are kept as TIFF files of the
 * kind other fax programs read: Group 3, one strip a page. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include <conio.h>
#include <direct.h>
#include <bios.h>
#include "ticks.h"
#include "uart.h"
#include "ui.h"
#include "fm.h"
#include "extra.h"
#include "host.h"
#include "mail.h"
#include "config.h"
#include "more.h"


#define WIDE  1728              /* dots across, always */
#define WBYTES 216
#define PAGE_LINES 66

typedef struct { unsigned code; unsigned char len; } mhcode;
static const mhcode white_code[91] = {
    { 0x35, 8 }, { 0x7, 6 }, { 0x7, 4 }, { 0x8, 4 }, { 0xB, 4 }, { 0xC, 4 }, { 0xE, 4 },
    { 0xF, 4 }, { 0x13, 5 }, { 0x14, 5 }, { 0x7, 5 }, { 0x8, 5 }, { 0x8, 6 }, { 0x3, 6 },
    { 0x34, 6 }, { 0x35, 6 }, { 0x2A, 6 }, { 0x2B, 6 }, { 0x27, 7 }, { 0xC, 7 }, { 0x8, 7 },
    { 0x17, 7 }, { 0x3, 7 }, { 0x4, 7 }, { 0x28, 7 }, { 0x2B, 7 }, { 0x13, 7 }, { 0x24, 7 },
    { 0x18, 7 }, { 0x2, 8 }, { 0x3, 8 }, { 0x1A, 8 }, { 0x1B, 8 }, { 0x12, 8 }, { 0x13, 8 },
    { 0x14, 8 }, { 0x15, 8 }, { 0x16, 8 }, { 0x17, 8 }, { 0x28, 8 }, { 0x29, 8 }, { 0x2A, 8 },
    { 0x2B, 8 }, { 0x2C, 8 }, { 0x2D, 8 }, { 0x4, 8 }, { 0x5, 8 }, { 0xA, 8 }, { 0xB, 8 },
    { 0x52, 8 }, { 0x53, 8 }, { 0x54, 8 }, { 0x55, 8 }, { 0x24, 8 }, { 0x25, 8 }, { 0x58, 8 },
    { 0x59, 8 }, { 0x5A, 8 }, { 0x5B, 8 }, { 0x4A, 8 }, { 0x4B, 8 }, { 0x32, 8 }, { 0x33, 8 },
    { 0x34, 8 }, { 0x1B, 5 }, { 0x12, 5 }, { 0x17, 6 }, { 0x37, 7 }, { 0x36, 8 }, { 0x37, 8 },
    { 0x64, 8 }, { 0x65, 8 }, { 0x68, 8 }, { 0x67, 8 }, { 0xCC, 9 }, { 0xCD, 9 }, { 0xD2, 9 },
    { 0xD3, 9 }, { 0xD4, 9 }, { 0xD5, 9 }, { 0xD6, 9 }, { 0xD7, 9 }, { 0xD8, 9 }, { 0xD9, 9 },
    { 0xDA, 9 }, { 0xDB, 9 }, { 0x98, 9 }, { 0x99, 9 }, { 0x9A, 9 }, { 0x18, 6 }, { 0x9B, 9 }
};
static const mhcode black_code[91] = {
    { 0x37, 10 }, { 0x2, 3 }, { 0x3, 2 }, { 0x2, 2 }, { 0x3, 3 }, { 0x3, 4 }, { 0x2, 4 },
    { 0x3, 5 }, { 0x5, 6 }, { 0x4, 6 }, { 0x4, 7 }, { 0x5, 7 }, { 0x7, 7 }, { 0x4, 8 },
    { 0x7, 8 }, { 0x18, 9 }, { 0x17, 10 }, { 0x18, 10 }, { 0x8, 10 }, { 0x67, 11 }, { 0x68, 11 },
    { 0x6C, 11 }, { 0x37, 11 }, { 0x28, 11 }, { 0x17, 11 }, { 0x18, 11 }, { 0xCA, 12 }, { 0xCB, 12 },
    { 0xCC, 12 }, { 0xCD, 12 }, { 0x68, 12 }, { 0x69, 12 }, { 0x6A, 12 }, { 0x6B, 12 }, { 0xD2, 12 },
    { 0xD3, 12 }, { 0xD4, 12 }, { 0xD5, 12 }, { 0xD6, 12 }, { 0xD7, 12 }, { 0x6C, 12 }, { 0x6D, 12 },
    { 0xDA, 12 }, { 0xDB, 12 }, { 0x54, 12 }, { 0x55, 12 }, { 0x56, 12 }, { 0x57, 12 }, { 0x64, 12 },
    { 0x65, 12 }, { 0x52, 12 }, { 0x53, 12 }, { 0x24, 12 }, { 0x37, 12 }, { 0x38, 12 }, { 0x27, 12 },
    { 0x28, 12 }, { 0x58, 12 }, { 0x59, 12 }, { 0x2B, 12 }, { 0x2C, 12 }, { 0x5A, 12 }, { 0x66, 12 },
    { 0x67, 12 }, { 0xF, 10 }, { 0xC8, 12 }, { 0xC9, 12 }, { 0x5B, 12 }, { 0x33, 12 }, { 0x34, 12 },
    { 0x35, 12 }, { 0x6C, 13 }, { 0x6D, 13 }, { 0x4A, 13 }, { 0x4B, 13 }, { 0x4C, 13 }, { 0x4D, 13 },
    { 0x72, 13 }, { 0x73, 13 }, { 0x74, 13 }, { 0x75, 13 }, { 0x76, 13 }, { 0x77, 13 }, { 0x52, 13 },
    { 0x53, 13 }, { 0x54, 13 }, { 0x55, 13 }, { 0x5A, 13 }, { 0x5B, 13 }, { 0x64, 13 }, { 0x65, 13 }
};

static unsigned char row[WBYTES];       /* one line of dots, black is 1, leftmost first */
static const char fax_log_file[] = "FAX.LOG";

static void fax_log(const char *fmt, const char *a, const char *b)
{
    struct dosdate_t d;
    struct dostime_t t;
    FILE *f = fopen(fax_log_file, "a");
    if (f == NULL)
        return;
    _dos_getdate(&d);
    _dos_gettime(&t);
    fprintf(f, "%02d-%02d-%04d %02d:%02d ", d.day, d.month, d.year, t.hour, t.minute);
    fprintf(f, fmt, a, b);
    fputc('\n', f);
    fclose(f);
}

/* ---- writing ---- */

static FILE *out;
static unsigned bits, nbits;
static unsigned long strip_at, link_at;
static unsigned lines;
static int page_no;

static void put_code(unsigned code, int len)
{
    while (len-- > 0) {         /* the first bit sent is the lowest of a byte */
        if (code >> len & 1)
            bits |= 1 << nbits;
        if (++nbits == 8) {
            fputc(bits, out);
            bits = nbits = 0;
        }
    }
}

static void put_run(const mhcode *t, int n)
{
    if (n >= 64) {
        put_code(t[63 + n / 64].code, t[63 + n / 64].len);
        n &= 63;
    }
    put_code(t[n].code, t[n].len);
}

static void put32(unsigned long v) { fwrite(&v, 4, 1, out); }
static void put16(unsigned short v) { fwrite(&v, 2, 1, out); }

static int fax_create(const char *path)
{
    out = fopen(path, "wb+");
    if (out == NULL) {
        note("Cannot make the fax file");
        return 0;
    }
    setvbuf(out, NULL, _IOFBF, 2048);
    put16(0x4949);
    put16(42);
    link_at = 4;
    put32(0);
    page_no = 0;
    return 1;
}

static void page_begin(void)
{
    strip_at = ftell(out);
    bits = nbits = 0;
    lines = 0;
}

static void put_line(void)
{
    int x = 0, n, black = 0, y;
    put_code(1, 12);
    while (x < WIDE) {
        n = x;
        while (n < WIDE) {
            y = row[n >> 3];
            if ((n & 7) == 0 && y == (black ? 0xFF : 0)) {
                n += 8;
                continue;
            }
            if ((y >> (7 - (n & 7)) & 1) != black)
                break;
            n++;
        }
        put_run(black ? black_code : white_code, n - x);
        black = !black;
        x = n;
    }
    lines++;
}

static void tag(unsigned id, unsigned type, unsigned long v)
{
    put16(id);
    put16(type);
    put32(1);
    put32(v);
}

/* The page's strip has been written: now its directory. */
static void page_end(int fine, int raw, int msb)
{
    unsigned long size, here;
    int i;
    if (!raw) {
        for (i = 0; i < 6; i++)
            put_code(1, 12);
        while (nbits)
            put_code(0, 1);
    }
    size = ftell(out) - strip_at;
    if (size & 1)
        fputc(0, out);
    here = ftell(out);
    fseek(out, link_at, SEEK_SET);
    put32(here);
    fseek(out, here, SEEK_SET);
    put16(16);
    tag(254, 4, 2);
    tag(256, 3, WIDE);
    tag(257, 4, lines);
    tag(258, 3, 1);
    tag(259, 3, 3);
    tag(262, 3, 0);
    tag(266, 3, msb ? 1 : 2);
    tag(273, 4, strip_at);
    tag(277, 3, 1);
    tag(278, 4, lines);
    tag(279, 4, size);
    tag(282, 5, here + 2 + 16 * 12 + 4);
    tag(283, 5, here + 2 + 16 * 12 + 12);
    tag(292, 4, 0);
    tag(296, 3, 2);
    tag(297, 3, page_no++);
    link_at = ftell(out);
    put32(0);
    put32(204);
    put32(1);
    put32(fine ? 196 : 98);
    put32(1);
}

/* ---- reading ---- */

typedef struct {
    unsigned long strip, size, left;
    unsigned lines;
    int msb, fine;
} faxpage;

static FILE *in;
static faxpage pg;
static unsigned in_bits, in_n;

/* Finds page n, from 0. */
static int page_open(int n)
{
    unsigned long at, v;
    unsigned short head[2], count, id, type;
    unsigned i;
    pg.strip = 0;
    fseek(in, 0, SEEK_SET);
    if (fread(head, 2, 2, in) != 2 || head[0] != 0x4949 || head[1] != 42 || fread(&at, 4, 1, in) != 1)
        return 0;
    for (;; n--) {
        if (at == 0 || fseek(in, at, SEEK_SET) != 0 || fread(&count, 2, 1, in) != 1 || count > 60)
            return 0;
        if (n == 0)
            break;
        fseek(in, at + 2 + count * 12UL, SEEK_SET);
        if (fread(&at, 4, 1, in) != 1)
            return 0;
    }
    memset(&pg, 0, sizeof pg);
    for (i = 0; i < count; i++) {
        fread(&id, 2, 1, in);
        fread(&type, 2, 1, in);
        fread(&v, 4, 1, in);
        if (v != 1 && id != 282 && id != 283)
            return 0;           /* a file with many strips came from elsewhere */
        fread(&v, 4, 1, in);
        if (type == 3)
            v &= 0xFFFFUL;
        switch (id) {
        case 256: if (v != WIDE) return 0; break;
        case 257: pg.lines = (unsigned)v; break;
        case 259: if (v != 3) return 0; break;
        case 266: pg.msb = v == 1; break;
        case 273: pg.strip = v; break;
        case 279: pg.size = v; break;
        case 292: if (v & 1) return 0; break;
        case 283: {
            long back = ftell(in);
            unsigned long res = 0;
            fseek(in, v, SEEK_SET);
            fread(&res, 4, 1, in);
            pg.fine = res > 150;
            fseek(in, back, SEEK_SET);
            break;
        }
        }
    }
    if (pg.strip == 0)
        return 0;
    pg.left = pg.size;
    in_n = 0;
    return fseek(in, pg.strip, SEEK_SET) == 0;
}

static int get_bit(void)
{
    int b;
    if (in_n == 0) {
        if (pg.left == 0)
            return -1;
        pg.left--;
        in_bits = fgetc(in);
        in_n = 8;
    }
    in_n--;
    b = pg.msb ? in_bits >> 7 & 1 : in_bits & 1;
    in_bits = pg.msb ? in_bits << 1 : in_bits >> 1;
    return b;
}

/* The length of a run, -1 at the end of a line, -2 at the end of the page. */
static int get_run(const mhcode *t)
{
    static unsigned char order[2][91], first[2][15], ready;
    int total = 0, i, l, b, c = t == black_code, hit;
    unsigned code;
    if (!ready) {               /* the codes in order of length */
        int k, o;
        for (k = 0; k < 2; k++) {
            const mhcode *q = k ? black_code : white_code;
            for (o = 0, l = 0; l < 15; l++) {
                first[k][l] = (unsigned char)o;
                for (i = 0; i < 91; i++)
                    if (q[i].len == l)
                        order[k][o++] = (unsigned char)i;
            }
        }
        ready = 1;
    }
    for (;;) {
        code = 0;
        hit = -1;
        for (l = 1; l < 14 && hit < 0; l++) {
            if ((b = get_bit()) < 0)
                return -2;
            code = code << 1 | b;
            for (i = first[c][l]; i < first[c][l + 1]; i++)
                if (t[order[c][i]].code == code) {
                    hit = order[c][i];
                    break;
                }
            if (l >= 11 && code == 0) {         /* fill, then the end of the line */
                while ((b = get_bit()) == 0)
                    ;
                return b < 0 ? -2 : -1;
            }
            if (l == 12 && code == 1)
                return -1;
        }
        if (hit < 0) {          /* noise on the line: look for the next end */
            for (l = 0; (b = get_bit()) >= 0; ) {
                if (b == 0) {
                    l++;
                    continue;
                }
                if (l >= 11)
                    return -1;
                l = 0;
            }
            return -2;
        }
        if (hit < 64)
            return total + hit;
        total += (hit - 63) * 64;
        if (total > WIDE)
            return -1;
    }
}

static void black_run(int x, int n)
{
    for (; n > 0 && x < WIDE; ) {
        if ((x & 7) == 0 && n >= 8) {
            row[x >> 3] = 0xFF;
            x += 8;
            n -= 8;
        } else {
            row[x >> 3] |= 0x80 >> (x & 7);
            x++;
            n--;
        }
    }
}

/* The next line into row. 0 at the end of the page. */
static int get_line(void)
{
    int x, n, black, empty = 0;
    for (;;) {
        memset(row, 0, WBYTES);
        x = black = 0;
        for (;;) {
            n = get_run(black ? black_code : white_code);
            if (n < 0)
                break;
            if (black)
                black_run(x, n);
            x += n;
            black = !black;
            if (x >= WIDE)
                return 1;
        }
        if (n == -2)
            return x > 0;
        if (x > 0)
            return 1;           /* a damaged line is shown as far as it goes */
        if (++empty >= 4)       /* line ends in a row end the page */
            return 0;
    }
}

/* ---- text into a fax ---- */

static unsigned char far *font;
static int font_rows;

static void font_find(void)
{
    union REGPACK r;
    memset(&r, 0, sizeof r);
    r.w.ax = 0x1A00;
    intr(0x10, &r);
    if (r.h.al == 0x1A) {
        r.w.ax = 0x1130;
        r.h.bh = 6;
        intr(0x10, &r);
        font = (unsigned char far *)MK_FP(r.w.es, r.w.bp);
        font_rows = 16;
    } else {                    /* the first 128 characters are in every BIOS */
        font = (unsigned char far *)MK_FP(0xF000, 0xFA6E);
        font_rows = 8;
    }
}

/* Eighty characters, each sixteen dots wide. */
static void text_row(const char *s, int fine)
{
    int y, i, x, n = (int)strlen(s);
    unsigned g;
    for (y = 0; y < (fine ? 32 : 16); y++) {
        memset(row, 0, WBYTES);
        for (i = 0; i < 80 && i < n; i++) {
            unsigned char c = (unsigned char)s[i];
            if (font_rows == 8 && c > 127)
                c = '?';
            g = font[c * font_rows + y * font_rows / (fine ? 32 : 16)];
            for (x = 0; x < 8; x++)
                if (g & 0x80 >> x)
                    row[26 + i * 2 + (x >> 2)] |= 0xC0 >> (x & 3) * 2;
        }
        put_line();
    }
}

static char f_to[40], f_from[40], f_subject[60];

static int is_fax(const char *path)
{
    unsigned head[2] = { 0, 0 };
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return 0;
    fread(head, 2, 2, f);
    fclose(f);
    return head[0] == 0x4949 && head[1] == 42;
}

/* Fills in @TO and the others. */
static void cover_words(char *s, int size)
{
    static const char *const words[4] = { "@TO", "@FROM", "@SUBJECT", "@DATE" };
    char date[12], all[200], *p;
    const char *v;
    struct dosdate_t d;
    int i;
    _dos_getdate(&d);
    date_out(date, d.day, d.month, d.year);
    for (i = 0; i < 4; i++)
        while ((p = strstr(s, words[i])) != NULL) {
            v = i == 0 ? f_to : i == 1 ? f_from : i == 2 ? f_subject : date;
            *p = 0;
            sprintf(all, "%.80s%s%.80s", s, v, p + strlen(words[i]));
            copy_field(s, all, size);
            if (strstr(v, words[i]) != NULL)
                break;
        }
}

static int text_pages(const char *path, int cover)
{
    static char line[200], part[82];
    char head[90], when[12], date[12];
    struct dosdate_t d;
    struct dostime_t t;
    int y = 0, n, o, c, open = 0;
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return 0;
    _dos_getdate(&d);
    _dos_gettime(&t);
    date_out(date, d.day, d.month, d.year);
    time_text(when, t.hour, t.minute, -1);
    while (fgets(line, sizeof line, f) != NULL) {
        char *p = line;
        line[strcspn(line, "\r\n")] = 0;
        if (cover)
            cover_words(line, sizeof line);
        do {
            for (n = o = 0; (c = (unsigned char)*p) != 0 && o < 80 && c != 12; p++)
                if (c == 9)
                    do part[o++] = ' '; while (o % 8 && o < 80);
                else
                    part[o++] = (char)c;
            part[o] = 0;
            if (y == 0) {       /* every page says who sent it */
                page_begin();
                open = 1;
                sprintf(head, "%s %s  %s  Page %d", date, when, cf.fax_id, page_no + 1);
                text_row(head, cf.fax_fine);
                text_row("", cf.fax_fine);
                y = 2;
            }
            text_row(part, cf.fax_fine);
            if (++y >= PAGE_LINES || *p == 12) {
                page_end(cf.fax_fine, 0, 0);
                open = y = 0;
            }
            if (*p == 12)
                p++;
        } while (*p);
    }
    fclose(f);
    if (open)
        page_end(cf.fax_fine, 0, 0);
    return 1;
}

/* A black and white .PCX picture as one page. */
static int pcx_page(const char *path)
{
    static unsigned char h[128];
    unsigned w, high, y, per;
    int x, c, n;
    FILE *f = fopen(path, "rb");
    if (f == NULL || fread(h, 1, 128, f) != 128 || h[0] != 10 || h[3] != 1 || h[65] != 1) {
        if (f != NULL)
            fclose(f);
        note("Only .PCX pictures in black and white can be converted");
        return 0;
    }
    w = *(unsigned *)(h + 8) - *(unsigned *)(h + 4) + 1;
    high = *(unsigned *)(h + 10) - *(unsigned *)(h + 6) + 1;
    per = *(unsigned *)(h + 66);
    page_begin();
    for (y = 0; y < high; y++) {
        memset(row, 0, WBYTES);
        for (x = 0; x < (int)per; ) {
            if ((c = fgetc(f)) == EOF)
                break;
            n = 1;
            if ((c & 0xC0) == 0xC0) {
                n = c & 0x3F;
                c = fgetc(f);
            }
            for (; n > 0; n--, x++)
                if (x < WBYTES && x < (int)((w + 7) / 8))
                    row[x] = (unsigned char)~c;         /* 1 is white in a picture */
        }
        if (w < WIDE && (w & 7))
            row[w >> 3] &= 0xFF00 >> (w & 7);
        put_line();
    }
    page_end(high > 1300, 0, 0);
    fclose(f);
    return 1;
}

/* Copies the pages of another fax. */
static void pages_of(const char *path)
{
    int n;
    in = fopen(path, "rb");
    if (in == NULL)
        return;
    for (n = 0; page_open(n); n++) {
        int fine = pg.fine;
        page_begin();
        while (get_line())
            put_line();
        page_end(fine, 0, 0);
    }
    fclose(in);
}

static int file_pages(const char *path)
{
    const char *dot = strrchr(path, '.');
    char ext[8];
    ext[0] = 0;
    if (is_fax(path)) {
        pages_of(path);
        return page_no > 0;
    }
    if (dot != NULL && stricmp(dot, ".PCX") == 0)
        return pcx_page(path);
    if (dot != NULL) {
        copy_field(ext, dot, sizeof ext);
        strupr(ext);
    }
    if (strlen(ext) == 4 && strstr(".EXE.COM.ZIP.ARJ.GIF.JPG.BMP.DCX.TIF.APF", ext) != NULL) {
        note("That kind of file cannot be made into a fax");
        return 0;
    }
    return text_pages(path, 0);
}

/* path becomes a fax in to, with a cover page when cover is a file. */
static int fax_make(const char *path, const char *cover, const char *to)
{
    int ok;
    note("Making the fax...");
    font_find();
    if (!fax_create(to))
        return 0;
    if (cover != NULL && cover[0] && !text_pages(cover, 1))
        note("The cover page is missing");
    ok = file_pages(path) && page_no > 0;
    if (fclose(out) != 0)
        ok = 0;
    if (!ok)
        remove(to);
    return ok;
}

/* ---- the modem ---- */

#undef R_OK              /* a Windows header has one too */
enum { R_OK, R_ERROR, R_CONNECT, R_GONE, R_RING, R_TIMEOUT, R_STOP };

static int hung, page_ok, more_pages, connected, dcs_fine;
static char remote_id[24];
static char status[60];

static void show(const char *title, const char *what, int page, unsigned long sent, unsigned long size)
{
    char s[60];
    vframe(8, 5, 64, 13, NULL, title);
    vshadow(8, 5, 64, 13);
    sprintf(s, "COM%d, Class 2", cf.fax_port);
    vstr(10, 6, "Device", A_BOX);
    vstr(28, 6, s, A_HOT);
    vstr(10, 7, "Station ID", A_BOX);
    vstr(28, 7, cf.fax_id, A_HOT);
    vstr(10, 8, "Remote ID", A_BOX);
    vstr(28, 8, remote_id, A_HOT);
    vstr(10, 10, "Page", A_BOX);
    sprintf(s, "%d", page);
    vstr(28, 10, s, A_HOT);
    vstr(10, 11, "Bytes", A_BOX);
    sprintf(s, size ? "%lu of %lu" : "%lu", sent, size);
    vstr(28, 11, s, A_HOT);
    vstr(10, 13, "Status", A_BOX);
    if (what != NULL)
        copy_field(status, what, sizeof status);
    vstr(28, 13, status, A_HEAD);
    vstr(10, 16, "Esc stops", A_DIM);
    ui_flush();
}

static void take_line(char *s)
{
    char *p;
    if (strncmp(s, "+FHNG", 5) == 0) {
        hung = atoi(s + 6);
        connected = 0;
        if (hung == 0)
            hung = -1;          /* the end that both agreed on */
    } else if (strncmp(s, "+FPTS", 5) == 0) {
        page_ok = atoi(s + 6);
    } else if (strncmp(s, "+FET", 4) == 0) {
        more_pages = atoi(s + 5) != 2;
    } else if (strncmp(s, "+FCO", 4) == 0) {
        connected = 1;
    } else if (strncmp(s, "+FDCS", 5) == 0) {
        dcs_fine = atoi(s + 6) > 0;
    } else if (strncmp(s, "+FTSI", 5) == 0 || strncmp(s, "+FCSI", 5) == 0) {
        for (p = s + 6; *p == ' ' || *p == '"'; p++)
            ;
        copy_field(remote_id, p, sizeof remote_id);
        remote_id[strcspn(remote_id, "\"")] = 0;
        for (p = remote_id + strlen(remote_id); p > remote_id && p[-1] == ' '; )
            *--p = 0;
    }
}

/* Reads lines until one of them ends a command. */
static int reply(int seconds)
{
    static char s[80];
    int n = 0, c, got;
    unsigned long t = TICKS;
    while (SINCE(t) < seconds * 182UL / 10) {
        unsigned k = read_key_bios(&got);
        if (got && k == K_ESC)
            return R_STOP;
        if ((c = uart_getc()) < 0)
            continue;
        if (c != 13 && c != 10) {
            if (n < 79 && c >= 32)
                s[n++] = (char)c;
            continue;
        }
        if (n == 0)
            continue;
        s[n] = 0;
        n = 0;
        if (strcmp(s, "OK") == 0) return R_OK;
        if (strcmp(s, "ERROR") == 0) return R_ERROR;
        if (strncmp(s, "CONNECT", 7) == 0) return R_CONNECT;
        if (strncmp(s, "RING", 4) == 0) return R_RING;
        if (strstr(s, "NO CARRIER") != NULL || strstr(s, "BUSY") != NULL || strstr(s, "NO DIAL") != NULL
            || strstr(s, "NO ANSWER") != NULL)
            return R_GONE;
        take_line(s);
        if (hung > 0)
            return R_GONE;
    }
    return R_TIMEOUT;
}

static int command(const char *s, int seconds)
{
    uart_puts(s);
    uart_putc(13);
    return reply(seconds);
}

static int old_port;
static long old_baud;
static char old_line[4];

static int fax_open(int receive)
{
    char s[60];
    old_port = cfg_port;
    old_baud = cfg_baud;
    strcpy(old_line, cfg_line);
    if (connected_to[0]) {
        note("Hang up first");
        return 0;
    }
    cfg_port = cf.fax_port;
    cfg_baud = 19200L;
    strcpy(cfg_line, "8N1");
    if (!open_port())
        return 0;
    hung = connected = more_pages = 0;
    remote_id[0] = 0;
    if (cf.fax_init[0])
        send_modem(cf.fax_init);
    else
        uart_puts("ATZ");
    uart_putc(13);
    reply(4);
    command("ATE0V1", 3);
    if (command("AT+FCLASS=2", 4) != R_OK) {
        note("No answer from a Class 2 fax modem");
        return 0;
    }
    sprintf(s, "AT+FLID=\"%s\"", cf.fax_id);
    command(s, 3);
    sprintf(s, "AT+FDCC=%d,5,0,2,0,0,0,0", cf.fax_fine || receive ? 1 : 0);
    command(s, 3);
    command("AT+FBOR=0", 3);    /* not every modem knows it; the others do this anyway */
    if (receive)
        command("AT+FCR=1", 3);
    return 1;
}

static void fax_close(void)
{
    if (uart_is_open()) {
        if (connected)
            command("AT+FK", 5);
        command("ATH", 3);
        command("AT+FCLASS=0", 3);
    }
    uart_close();
    cfg_port = old_port;
    cfg_baud = old_baud;
    strcpy(cfg_line, old_line);
    dirty = 1;
}

/* One page's strip to the modem. */
static int send_strip(int page)
{
    unsigned long n;
    int c, got, i;
    unsigned long t;
    unsigned k;
    static unsigned char turn[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };

    c = command("AT+FDT", 40);
    if (c != R_CONNECT)
        return c == R_STOP ? c : R_ERROR;
    t = TICKS;                  /* XON says that it is ready for the page */
    while (SINCE(t) < 90 && uart_getc() != 17)
        ;
    for (n = 0; n < pg.size; n++) {
        c = fgetc(in);
        if (pg.msb)
            c = turn[c >> 4 & 15] | turn[c & 15] << 4;
        if (c == 16)
            uart_putc(16);
        uart_putc((unsigned char)c);
        if ((n & 0x3F) == 0) {
            while ((i = uart_getc()) >= 0)
                if (i == 19) {                  /* XOFF: the modem's buffer is full */
                    t = TICKS;
                    while (SINCE(t) < 546 && uart_getc() != 17)
                        ;
                }
        }
        if ((n & 0x1FF) == 0) {
            show("Send fax", "Sending page", page, n, pg.size);
            k = read_key_bios(&got);
            if (got && k == K_ESC)
                return R_STOP;
        }
    }
    uart_putc(16);
    uart_putc(3);
    show("Send fax", "Page sent", page, n, pg.size);
    return reply(60);
}

/* 1 when every page was taken. */
static int fax_send(const char *path, const char *number)
{
    char s[100], c[NUMBER_SIZE + 8];
    int n = 0, rc, last, tries, result = 0;
    unsigned long began;

    in = fopen(path, "rb");
    if (in == NULL)
        return 0;
    if (!page_open(0)) {
        fclose(in);
        note("That is not a fax RETERM can read");
        return 0;
    }
    open_modal();
    show("Send fax", "Starting the modem", 0, 0, 0);
    if (!fax_open(0))
        goto done;
    phone_number(c, number);
    sprintf(s, "Dialing %s", c);
    show("Send fax", s, 0, 0, 0);
    cost_rate(number, NULL);
    began = TICKS;
    sprintf(s, "ATDT%s", c);
    rc = command(s, 90);
    if (rc != R_OK || !connected) {
        show("Send fax", "No fax machine answered", 0, 0, 0);
        fax_log("No answer from %s", number, "");
        goto done;
    }
    cost_begin(began);
    do {
        page_open(n + 1);
        last = pg.strip == 0;
        for (tries = 0; tries < 3; tries++) {
            page_open(n);
            page_ok = 1;
            rc = send_strip(n + 1);
            if (rc != R_OK)
                break;
            rc = command(last ? "AT+FET=2" : "AT+FET=0", 60);
            if (rc != R_OK && !(last && hung < 0))
                break;
            rc = R_OK;
            if (page_ok != 2)   /* 2: the other end could not read it */
                break;
        }
        if (rc != R_OK || page_ok == 2)
            break;
        n++;
    } while (!last);
    result = rc == R_OK && page_ok != 2 && last;
    if (result && hung == 0)
        reply(5);
    show("Send fax", result ? "Done" : rc == R_STOP ? "Stopped" : "The connection failed", n, 0, 0);
    sprintf(s, "%d", n);
    fax_log(result ? "Sent to %s, %s pages" : "Failed: to %s after %s pages", number, s);
    if (cf.cost_fax) {
        cost_book(cost_now(), 1);
        cost_end("fax");
    }
done:
    fclose(in);
    fax_close();
    if (!ui_scripted)
        wait_ticks(27);
    close_modal();
    return result;
}

/* ---- receiving ---- */

static void fax_name(char *path)
{
    char name[14], pat[80];
    struct dosdate_t d;
    int n;
    FILE *f;
    mkdir(strcmp(cf.fax_in, "FAX\\IN") == 0 ? "FAX" : cf.fax_in);
    copy_field(pat, cf.fax_in, sizeof pat);
    n = (int)strlen(pat);
    if (n > 1 && pat[n - 1] == '\\')
        pat[n - 1] = 0;
    mkdir(pat);
    _dos_getdate(&d);
    for (n = 1; n < 10000; n++) {
        sprintf(name, "%02d%02d%04d.TIF", d.month, d.day, n);
        join_path(path, cf.fax_in, name);
        if ((f = fopen(path, "rb")) == NULL)
            return;
        fclose(f);
    }
}

static int fax_print(const char *path);

/* The modem has a fax call on the line. */
static int take_fax(void)
{
    static char path[80];
    char s[12];
    int c, dle = 0, rc, page = 0, ended, got;
    unsigned long n, t;
    unsigned k;

    fax_name(path);
    if (!fax_create(path))
        return 0;
    show("Receive fax", "Connected", 1, 0, 0);
    do {
        more_pages = 0;
        rc = command("AT+FDR", 40);
        if (rc != R_CONNECT)
            break;
        page_begin();
        uart_putc(18);          /* DC2: go ahead */
        show("Receive fax", "Receiving page", page + 1, 0, 0);
        t = TICKS;
        n = 0;
        ended = 0;
        while (!ended && SINCE(t) < 546) {
            if ((c = uart_getc()) < 0) {
                k = read_key_bios(&got);
                if (got && k == K_ESC)
                    break;
                continue;
            }
            t = TICKS;
            if (n == 0 && c == 10 && !dle)
                continue;       /* the end of the CONNECT line */
            if (dle) {
                dle = 0;
                if (c == 3)
                    ended = 1;
                else if (c == 16) {
                    fputc(16, out);
                    n++;
                }
                continue;
            }
            if (c == 16) {
                dle = 1;
                continue;
            }
            fputc(c, out);
            if ((++n & 0x3FF) == 0)
                show("Receive fax", NULL, page + 1, n, 0);
        }
        if (!ended) {
            uart_putc(24);      /* CAN stops the modem */
            break;
        }
        /* count the lines, and see which way round the bits are */
        fflush(out);
        in = out;
        for (rc = 0; rc < 2; rc++) {
            pg.strip = strip_at;
            pg.size = pg.left = n;
            pg.msb = rc;
            in_n = 0;
            fseek(out, strip_at, SEEK_SET);
            for (lines = 0; get_line(); lines++)
                ;
            if (lines > 20)
                break;
        }
        fseek(out, 0, SEEK_END);
        page_end(dcs_fine, 1, rc == 1);
        page++;
        show("Receive fax", "Page received", page, n, 0);
        rc = reply(20);
    } while (rc == R_OK && more_pages);
    if (hung == 0 && page)
        command("AT+FDR", 10);
    fclose(out);
    if (page == 0) {
        remove(path);
        fax_log("Nothing received from %s", remote_id[0] ? remote_id : "a call", "");
        show("Receive fax", "Nothing was received", 0, 0, 0);
        return 0;
    }
    fax_log("Received %s from %s", path, remote_id[0] ? remote_id : "somebody");
    sprintf(s, "%d", page);
    usage_note("Fax of %s pages from %s", s, remote_id[0] ? remote_id : "somebody");
    show("Receive fax", "Done", page, 0, 0);
    if (cf.fax_auto_print)
        fax_print(path);
    return 1;
}

/* Host mode: the modem answered and says it is a fax. The port is open. */
int fax_answer(void)
{
    int rc;
    hung = 0;
    connected = 1;
    remote_id[0] = 0;
    open_modal();
    reply(30);
    rc = take_fax();
    close_modal();
    return rc;
}

static void receive_faxes(int now)
{
    int rc, count = 0;
    char s[40];
    open_modal();
    show("Receive fax", "Starting the modem", 0, 0, 0);
    if (fax_open(1))
        for (;;) {
            if (!now) {
                sprintf(s, "Waiting for calls, %d faxes so far", count);
                show("Receive fax", s, 0, 0, 0);
                rc = reply(3600);
                if (rc == R_STOP)
                    break;
                if (rc != R_RING)
                    continue;
            }
            show("Receive fax", "Answering", 0, 0, 0);
            hung = connected = 0;
            rc = command("ATA", 60);
            if (rc == R_STOP)
                break;
            if (rc == R_OK && connected)
                count += take_fax();
            else
                fax_log("A call was not a fax", "", "");
            if (now || ui_scripted)
                break;
            command("AT+FCLASS=2", 4);
        }
    fax_close();
    if (!ui_scripted)
        wait_ticks(27);
    close_modal();
}

/* ---- looking and printing ---- */

/* Rows of n lines each become one; a dot is black when any of them is. */
static int squeeze(int n, unsigned char *to)
{
    int i, any = 0;
    memset(to, 0, WBYTES);
    while (n-- > 0 && get_line()) {
        any = 1;
        for (i = 0; i < WBYTES; i++)
            to[i] |= row[i];
    }
    return any;
}

static int fax_print(const char *path)
{
    static unsigned char sum[WBYTES], half[108], bands[8][108];
    int n, i, x, b, y, more, bytes;
    FILE *p;
    in = fopen(path, "rb");
    if (in == NULL)
        return 0;
    if (!page_open(0) || (p = fopen(cf.fax_print, "ab")) == NULL) {
        fclose(in);
        note("Cannot print that fax");
        return 0;
    }
    note("Printing the fax...");
    for (n = 0; page_open(n); n++) {
        fputs(cf.fax_epson ? "\x1b@" : "\x1b" "E\x1b*t100R\x1b*r0A", p);
        for (more = 1, y = 0; more; ) {
            more = squeeze(pg.fine ? 2 : 1, sum);
            for (i = 0; i < 108; i++)           /* two dots become one */
                for (half[i] = 0, x = 0; x < 8; x++) {
                    b = sum[i * 2 + (x >> 2)] >> (6 - (x & 3) * 2) & 3;
                    if (b)
                        half[i] |= 0x80 >> x;
                }
            if (!cf.fax_epson) {
                if (!more)
                    break;
                for (bytes = 108; bytes > 1 && half[bytes - 1] == 0; bytes--)
                    ;
                fprintf(p, "\x1b*b%dW", bytes);
                fwrite(half, 1, bytes, p);
                continue;
            }
            if (more)
                memcpy(bands[y], half, 108);
            else
                memset(bands[y], 0, 108);
            if (++y < 8 && (more || y > 1)) {
                if (more)
                    continue;
                while (y < 8)
                    memset(bands[y++], 0, 108);
            }
            y = 0;
            fputs("\x1bL", p);                  /* 120 dots an inch, 8 pins */
            fputc(864 & 255, p);
            fputc(864 >> 8, p);
            for (x = 0; x < 864; x++) {
                for (b = i = 0; i < 8; i++)
                    if (bands[i][x >> 3] & 0x80 >> (x & 7))
                        b |= 0x80 >> i;
                fputc(b, p);
            }
            fputs("\r\x1bJ\x18", p);            /* 24/216 inch down */
        }
        fputs(cf.fax_epson ? "\f" : "\x1b*rB\f", p);
    }
    fclose(p);
    fclose(in);
    note("Printed");
    return 1;
}

static void fax_view(const char *path)
{
    static unsigned char sum[WBYTES], dots[80];
    union REGS r;
    int vga, high, page = 0, y, x, done = 0, step, n;
    unsigned top = 0;
    unsigned k;
    unsigned char far *v;

    in = fopen(path, "rb");
    if (in == NULL || !page_open(0)) {
        if (in != NULL)
            fclose(in);
        note("That is not a fax RETERM can read");
        return;
    }
    r.x.ax = 0x1A00;
    int86(0x10, &r, &r);
    vga = r.h.al == 0x1A;
    high = vga ? 480 : 200;
    ui_outside(1);
    while (!done) {
        screen_mode(vga ? 0x12 : 6);
        if (!page_open(page))
            break;
        step = (vga ? 1 : 2) * (pg.fine ? 2 : 1);
        for (n = 0; n < (int)top && get_line(); n++)
            ;
        for (y = 0; y < high; y++) {
            /* 98 lines an inch on 75 dots: one line in four goes in with its neighbour */
            if (!squeeze(step + (y % 3 == 2 ? step : 0), sum))
                break;
            memset(dots, 0, sizeof dots);
            for (x = 0; x < 640; x++) {         /* 1728 dots into 640: 27 into 10 */
                n = (int)(x * 27L / 10);
                if ((sum[n >> 3] >> (7 - (n & 7)) | sum[(n + 1) >> 3] >> (7 - ((n + 1) & 7))) & 1)
                    dots[x >> 3] |= 0x80 >> (x & 7);
            }
            v = vga ? (unsigned char far *)MK_FP(0xA000, y * 80)
                    : (unsigned char far *)MK_FP(0xB800, (y >> 1) * 80 + (y & 1) * 0x2000);
            for (x = 0; x < 80; x++)
                v[x] = (unsigned char)~dots[x];
        }
        k = getkey();
        if (k == K_ESC)
            done = 1;
        else if (k == K_DOWN)
            top += 200;
        else if (k == K_UP)
            top = top > 200 ? top - 200 : 0;
        else if (k == K_PGDN || k == K_ENTER) {
            if (page_open(page + 1))
                page++;
            top = 0;
        } else if (k == K_PGUP) {
            page = page > 0 ? page - 1 : 0;
            top = 0;
        }
    }
    fclose(in);
    screen_mode(3);
    if (scr_lines != 25)
        scr_change(25);
    ui_outside(0);
}

/* ---- the menus ---- */

static int pick_file(char *path)
{
    static char picks[FM_MAX_PICKS][FM_PATH_LEN];
    if (fm_pick(picks) < 1)
        return 0;
    strcpy(path, picks[0]);
    return 1;
}

/* The faxes that came in, newest last. */
static int pick_fax(char *path)
{
    static char names[18][13];
    const char *rows[18];
    struct find_t ff;
    int n = 0, i;
    join_path(path, cf.fax_in, "*.TIF");
    if (_dos_findfirst(path, _A_NORMAL | _A_ARCH | _A_RDONLY, &ff) == 0)
        do {
            strcpy(names[n], ff.name);
            rows[n] = names[n];
        } while (++n < 17 && _dos_findnext(&ff) == 0);
    rows[n] = "Another file...";
    i = plain_menu("Faxes", rows, n + 1, 0);
    if (i < 0)
        return 0;
    if (i == n)
        return pick_file(path);
    join_path(path, cf.fax_in, names[i]);
    return 1;
}

/* A system from the phonebook, or a number typed in. */
static int pick_number(char *name, char *number)
{
    static char s[16][60];
    const char *rows[17];
    int top = 0, n, i;
    for (;;) {
        for (n = 0; n < 14 && top + n < book_n; n++) {
            sprintf(s[n], "%3d %-30s %.20s", top + n + 1, book[top + n].name, book[top + n].number);
            rows[n] = s[n];
        }
        rows[n] = "Manual number...";
        rows[n + 1] = "More...";
        i = plain_menu("Pick phone entry", rows, n + (book_n > 14 ? 2 : 1), 0);
        if (i < 0)
            return 0;
        if (i == n)
            return ask_text("Name", name, 31) && ask_number("Fax number", number) && number[0];
        if (i > n) {
            top = top + 14 < book_n ? top + 14 : 0;
            continue;
        }
        strcpy(name, book[top + i].name);
        strcpy(number, book[top + i].number);
        return 1;
    }
}

static void out_name(char *path, const char *name)
{
    char dir[60];
    copy_field(dir, cf.fax_out, sizeof dir);
    if (strcmp(dir, "FAX\\OUT") == 0)
        mkdir("FAX");
    if (dir[0] && dir[strlen(dir) - 1] == '\\')
        dir[strlen(dir) - 1] = 0;
    mkdir(dir);
    join_path(path, dir, name);
}

static void send_menu(void)
{
    static const char *const how[2] = { "Quick note", "File selector" };
    static const char *const cover[2] = { "Send without cover page", "Send with cover page" };
    static char path[80], fax[80], name[31], number[NUMBER_SIZE];
    int n = plain_menu("Send fax menu", how, 2, 0), c = 0;
    if (n < 0)
        return;
    if (n == 0) {
        strcpy(path, "QUICK.TXT");
        if (ask_yes_no("Start with an empty note?"))
            remove(path);
        conf_edit_file(path, 0);
    } else if (!pick_file(path)) {
        return;
    }
    if (!pick_number(name, number))
        return;
    if (cf.fax_cover[0] && (c = plain_menu("Accept fax info", cover, 2, 1)) < 0)
        return;
    strcpy(f_to, name);
    if (!f_from[0])
        copy_field(f_from, cf.user[cf.active_user], sizeof f_from);
    if (c && (!ask_text("To", f_to, sizeof f_to) || !ask_text("From", f_from, sizeof f_from)
              || !ask_text("Subject", f_subject, 50)))
        return;
    out_name(fax, "SEND.TIF");
    if (fax_make(path, c ? cf.fax_cover : NULL, fax))
        note(fax_send(fax, number) ? "The fax was sent" : "The fax was not sent");
}

/* MULTI.LST: a number, then a name, on each line. Those done get a + before. */
static void multi_fax(void)
{
    static char list[60] = "MULTI.LST", file[60] = "MULTIFAX.TXT", text[4][60];
    static char fax[80], line[90], again[90];
    const char *rows[4];
    int n = 0, i, sent, failed, at;
    FILE *f, *o;
    for (;;) {
        strcpy(text[0], "Start multifax");
        sprintf(text[1], "%-18s%.38s", "Phonelist", list);
        sprintf(text[2], "%-18s%.38s", "File to fax", file);
        strcpy(text[3], "Reset phonelist");
        for (i = 0; i < 4; i++)
            rows[i] = text[i];
        n = plain_menu("Multi fax", rows, 4, n);
        if (n < 0)
            return;
        if (n == 1)
            ask_text("Phonelist", list, sizeof list);
        else if (n == 2)
            ask_text("File to fax", file, sizeof file);
        else {
            out_name(fax, "MULTI.TIF");
            if (n == 0 && !fax_make(file, NULL, fax))
                continue;
            sent = failed = 0;
            for (at = 0;; at++) {       /* the list is written again after every call */
                if ((f = fopen(list, "r")) == NULL) {
                    note("Cannot open the phonelist");
                    break;
                }
                line[0] = 0;
                for (i = 0; i <= at && fgets(line, sizeof line, f) != NULL; i++)
                    ;
                fclose(f);
                if (i <= at)
                    break;
                line[strcspn(line, "\r\n")] = 0;
                if (n == 3) {
                    if (line[0] != '+')
                        continue;
                    strcpy(again, line + 1);
                } else {
                    char number[NUMBER_SIZE];
                    if (line[0] == '+' || line[0] == ';' || line[0] == 0)
                        continue;
                    copy_field(number, line, sizeof number);
                    number[strcspn(number, " ")] = 0;
                    if (!fax_send(fax, number)) {
                        failed++;
                        continue;
                    }
                    sent++;
                    sprintf(again, "+%s", line);
                }
                f = fopen(list, "r");
                o = fopen("RETERM.$$$", "w");
                if (f != NULL && o != NULL) {
                    for (i = 0; fgets(line, sizeof line, f) != NULL; i++)
                        if (i == at)
                            fprintf(o, "%s\n", again);
                        else
                            fputs(line, o);
                    fclose(f);
                    fclose(o);
                    remove(list);
                    rename("RETERM.$$$", list);
                }
            }
            if (n == 0) {
                sprintf(again, "%d sent, %d not", sent, failed);
                note(again);
            }
        }
    }
}

static void to_pcx(const char *from, const char *to)
{
    static unsigned char h[128];
    unsigned n = 0, x, run;
    unsigned char c;
    FILE *f;
    in = fopen(from, "rb");
    if (in == NULL || !page_open(0) || (f = fopen(to, "wb")) == NULL) {
        if (in != NULL)
            fclose(in);
        note("Cannot convert that fax");
        return;
    }
    memset(h, 0, sizeof h);
    fwrite(h, 1, 128, f);
    while (get_line()) {
        for (x = 0; x < WBYTES; x += run) {
            c = (unsigned char)~row[x];
            for (run = 1; x + run < WBYTES && run < 63 && (unsigned char)~row[x + run] == c; run++)
                ;
            if (run > 1 || c >= 0xC0)
                fputc(0xC0 | run, f);
            fputc(c, f);
        }
        n++;
    }
    h[0] = 10; h[1] = 5; h[2] = 1; h[3] = 1;
    *(unsigned *)(h + 8) = WIDE - 1;
    *(unsigned *)(h + 10) = n - 1;
    *(unsigned *)(h + 12) = 204;
    *(unsigned *)(h + 14) = pg.fine ? 196 : 98;
    h[19] = h[20] = h[21] = 0xFF;
    h[65] = 1;
    *(unsigned *)(h + 66) = WBYTES;
    h[68] = 1;
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 128, f);
    fclose(f);
    fclose(in);
    note("The first page is a picture now");
}

static void convert_menu(void)
{
    static char path[80], to[60];
    if (!pick_file(path))
        return;
    strcpy(to, is_fax(path) ? "FAX.PCX" : "FAX.TIF");
    if (!ask_text("File to make", to, sizeof to) || !to[0] || stricmp(path, to) == 0)
        return;
    if (is_fax(path))
        to_pcx(path, to);
    else if (fax_make(path, NULL, to))
        note("The fax is ready");
}

/* ---- files with a password ----
 * XTEA in counter mode. The key comes from the password, stirred a thousand
 * times; every file has its own starting number. */

static void xtea(unsigned long v[2], const unsigned long key[4])
{
    unsigned long a = v[0], b = v[1], sum = 0;
    int i;
    for (i = 0; i < 32; i++) {
        a += ((b << 4 ^ b >> 5) + b) ^ (sum + key[(int)sum & 3]);
        sum += 0x9E3779B9UL;
        b += ((a << 4 ^ a >> 5) + a) ^ (sum + key[(int)(sum >> 11) & 3]);
    }
    v[0] = a;
    v[1] = b;
}

static void make_key(const char *pw, const unsigned long *salt, unsigned long key[4])
{
    int i, n = (int)strlen(pw);
    unsigned long v[2];
    for (i = 0; i < 4; i++)
        key[i] = salt[i & 1] + i;
    v[0] = salt[0];
    v[1] = salt[1];
    for (i = 0; i < 1000; i++) {
        key[i & 3] ^= (unsigned long)(unsigned char)pw[i % n] << (i / 4 % 4 * 8);
        xtea(v, key);
        key[(i + 1) & 3] += v[0];
        key[(i + 2) & 3] ^= v[1];
    }
}

static void crypt_file(int back)
{
    static char path[80], temp[80], pw[31];
    static unsigned char block[512];
    unsigned long salt[2], key[4], v[2], count = 0, check[2];
    char magic[4], *slash;
    int n, i;
    FILE *f, *o;
    if (!pick_file(path))
        return;
    pw[0] = 0;
    ui_hide = 1;
    i = ask_text("Password", pw, sizeof pw);
    ui_hide = 0;
    if (!i || strlen(pw) < 4) {
        note("Use a password of at least four characters");
        return;
    }
    strcpy(temp, path);
    slash = strrchr(temp, '\\');
    strcpy(slash != NULL ? slash + 1 : temp, "RETERM.$$$");
    f = fopen(path, "rb");
    if (f == NULL)
        return;
    if (back) {
        if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "RTX1", 4) != 0 || fread(salt, 4, 2, f) != 2
            || fread(check, 4, 2, f) != 2) {
            fclose(f);
            note("That file was not encrypted here");
            return;
        }
    } else {
        struct dosdate_t d;
        struct dostime_t t;
        _dos_getdate(&d);
        _dos_gettime(&t);
        salt[0] = TICKS << 11 ^ (unsigned long)d.day << 27 ^ (unsigned long)d.month << 23 ^ d.year ^ inp(0x40);
        salt[1] = key_at << 7 ^ (unsigned long)t.hsecond << 24 ^ (unsigned long)inp(0x40) << 16 ^ t.second;
    }
    make_key(pw, salt, key);
    v[0] = salt[1];
    v[1] = ~salt[0];
    xtea(v, key);
    if (back && (v[0] != check[0] || v[1] != check[1])) {
        fclose(f);
        note("Wrong password");
        return;
    }
    o = fopen(temp, "wb");
    if (o == NULL) {
        fclose(f);
        return;
    }
    if (!back) {
        fwrite("RTX1", 1, 4, o);
        fwrite(salt, 4, 2, o);
        fwrite(v, 4, 2, o);
    }
    while ((n = (int)fread(block, 1, sizeof block, f)) > 0) {
        for (i = 0; i < n; i++) {
            if ((i & 7) == 0) {
                v[0] = salt[0] + ++count;
                v[1] = salt[1];
                xtea(v, key);
            }
            block[i] ^= ((unsigned char *)v)[i & 7];
        }
        fwrite(block, 1, n, o);
    }
    i = ferror(f) | ferror(o);
    fclose(f);
    i |= fclose(o);
    if (i) {
        remove(temp);
        note("Disk error: the file is as it was");
        return;
    }
    remove(path);
    rename(temp, path);
    note(back ? "Decrypted" : "Encrypted. Without the password it is lost");
}

void fax_menu(void)
{
    static const char *const rows[12] = {
        "Receive faxes", "Force receive", "Send fax", "Multi fax", "Convert", "View faxes", "Print files",
        "File manager", "Fax phonebook", "View logfile", "Encryption menu", "Fax configuration"
    };
    static const char *const crypt[2] = { "Encrypt any file", "Decrypt any file" };
    static char path[80];
    int n = 0, i;
    while ((n = plain_menu("Fax manager", rows, 12, n)) >= 0)
        switch (n) {
        case 0: receive_faxes(0); break;
        case 1: receive_faxes(1); break;
        case 2: send_menu(); break;
        case 3: multi_fax(); break;
        case 4: convert_menu(); break;
        case 5:
            if (pick_fax(path))
                fax_view(path);
            break;
        case 6:
            if (pick_fax(path)) {
                if (is_fax(path)) {
                    fax_print(path);
                } else {
                    char temp[80];
                    out_name(temp, "PRINT.TIF");
                    if (fax_make(path, NULL, temp))
                        fax_print(temp);
                }
            }
            break;
        case 7: fm_run(); break;
        case 8: phonebook(); return;
        case 9: conf_edit_file(fax_log_file, 0); break;
        case 10:
            i = plain_menu("Encryption menu", crypt, 2, 0);
            if (i >= 0)
                crypt_file(i);
            break;
        case 11:
            open_modal();
            fax_config();
            close_modal();
            conf_changed();
            break;
        }
}
