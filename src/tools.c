/* Screen shades, sounds, opening and closing, password checks and the smaller
 * things that happen now and then. An overlay. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include <conio.h>
#include <bios.h>
#include "ticks.h"
#include "uart.h"
#include "ui.h"
#include "extra.h"
#include "host.h"
#include "mail.h"
#include "config.h"
#include "more.h"


/* ---- shades of the sixteen colours ---- */

const char *const pal_names[10] = {
    "As it is", "Soft", "Vivid", "Warm", "Cool", "Night", "Grey", "Mono white", "Mono green", "Mono amber"
};

static unsigned char dac[16][3];

static int has_vga(void)
{
    union REGS r;
    r.x.ax = 0x1A00;
    int86(0x10, &r, &r);
    return r.h.al == 0x1A && r.h.bl >= 7;
}

/* The colour register behind text colour i. */
static int reg_of(int i) { return i == 6 ? 0x14 : i < 8 ? i : 0x30 + i; }

static void set_reg(int i, int r1, int g, int b)
{
    union REGS r;
    r.x.ax = 0x1010;
    r.x.bx = reg_of(i);
    r.h.dh = (unsigned char)(r1 > 63 ? 63 : r1);
    r.h.ch = (unsigned char)(g > 63 ? 63 : g);
    r.h.cl = (unsigned char)(b > 63 ? 63 : b);
    int86(0x10, &r, &r);
}

static void standard(int i, int *rgb)
{
    int c, hi = i & 8 ? 21 : 0;
    for (c = 0; c < 3; c++)
        rgb[c] = ((i >> (2 - c)) & 1 ? 42 : 0) + hi;
    if (i == 6)
        rgb[1] = 21;
}

void pal_apply(int n)
{
    int i, v[3], y;
    if (!has_vga())
        return;
    for (i = 0; i < 16; i++) {
        standard(i, v);
        y = (v[0] * 3 + v[1] * 6 + v[2]) / 10;
        switch (n) {
        case 1: v[0] = (v[0] * 3 + y) / 5 + 6; v[1] = (v[1] * 3 + y) / 5 + 6; v[2] = (v[2] * 3 + y) / 5 + 6; break;
        case 2: v[0] = v[0] * 3 / 2; v[1] = v[1] * 3 / 2; v[2] = v[2] * 3 / 2; break;
        case 3: v[0] = v[0] * 5 / 4; v[2] = v[2] * 3 / 4; break;
        case 4: v[0] = v[0] * 3 / 4; v[2] = v[2] * 5 / 4; break;
        case 5: v[0] = v[0] * 3 / 5; v[1] = v[1] * 3 / 5; v[2] = v[2] * 3 / 5; break;
        case 6: case 7: v[0] = v[1] = v[2] = n == 7 && i ? y + 10 : y; break;
        case 8: v[0] = 0; v[1] = i ? y + 10 : 0; v[2] = 0; break;
        case 9: v[0] = i ? y + 10 : 0; v[1] = v[0] * 2 / 3; v[2] = 0; break;
        }
        set_reg(i, v[0], v[1], v[2]);
    }
}

/* Out to black, or back in. */
void pal_fade(int out)
{
    int i, step;
    union REGS r;
    unsigned long t;
    if (!cf.fade || ui_scripted || !has_vga())
        return;
    if (out)
        for (i = 0; i < 16; i++) {
            r.x.ax = 0x1015;
            r.x.bx = reg_of(i);
            int86(0x10, &r, &r);
            dac[i][0] = r.h.dh;
            dac[i][1] = r.h.ch;
            dac[i][2] = r.h.cl;
        }
    for (step = 1; step <= 8; step++) {
        int k = out ? 8 - step : step;
        for (i = 0; i < 16; i++)
            set_reg(i, dac[i][0] * k / 8, dac[i][1] * k / 8, dac[i][2] * k / 8);
        t = TICKS;
        while (TICKS == t)
            ;
    }
}

/* ---- .SND files: TONE hertz hundredths, WAIT hundredths ---- */

int snd_play(const char *name)
{
    char line[80];
    unsigned hz, n;
    int got = 0;
    FILE *f = fopen(util_path(name), "r");
    if (f == NULL)
        return 0;
    while (!got && sound_ok() && fgets(line, sizeof line, f) != NULL) {
        if (sscanf(line, " TONE %u %u", &hz, &n) == 2) {
            sound(hz);
            delay(n * 10);
        } else if (sscanf(line, " WAIT %u", &n) == 1) {
            nosound();
            delay(n * 10);
        }
        read_key_bios(&got);
    }
    nosound();
    fclose(f);
    return 1;
}

/* ---- pictures ---- */

static const unsigned char big[7][7] = {        /* C O N N E C T, rows of eight dots */
    { 0x7E, 0x7E, 0xC6, 0xC6, 0xFE, 0x7E, 0xFF },
    { 0xC3, 0xC3, 0xE6, 0xE6, 0xC0, 0xC3, 0x18 },
    { 0xC0, 0xC3, 0xF6, 0xF6, 0xC0, 0xC0, 0x18 },
    { 0xC0, 0xC3, 0xDE, 0xDE, 0xF8, 0xC0, 0x18 },
    { 0xC0, 0xC3, 0xCE, 0xCE, 0xC0, 0xC0, 0x18 },
    { 0xC3, 0xC3, 0xC6, 0xC6, 0xC0, 0xC3, 0x18 },
    { 0x7E, 0x7E, 0xC6, 0xC6, 0xFE, 0x7E, 0x18 }
};

void big_connect(void)
{
    int l, y, x;
    open_modal();
    vfill(0, 0, COLS, 25, ' ', 0x1F);
    for (l = 0; l < 7; l++)
        for (y = 0; y < 7; y++)
            for (x = 0; x < 8; x++)
                if (big[y][l] & (0x80 >> x))
                    vput(7 + l * 10 + x, 8 + y, 0xDB, 0x1F);
    ui_flush();
    wait_ticks(27);
    close_modal();
}

void opening_screen(void)
{
    static const char *const text[] = {
        "R E T E R M", "", "A DOS terminal in the style of Terminate 5",
        "", "Version " RETERM_VERSION, "Free software under the MIT licence"
    };
    int i;
    unsigned long t = TICKS;
    vfill(0, 0, COLS, 25, 0xB1, 0x01);
    vbox(15, 7, 50, 10, "Welcome");
    for (i = 0; i < 6; i++)
        vstr((COLS - (int)strlen(text[i])) / 2, 9 + i, text[i], i ? A_BOX : A_HEAD);
    ui_flush();
    while (SINCE(t) < 27 && !key_ready())   /* the key is not lost */
        ;
    vfill(0, 0, COLS, 25, ' ', 7);
}

void closing_screen(void)
{
    puts("Thank you for using RETERM " RETERM_VERSION ", free software under the MIT licence.");
}

void snakes(void)
{
    static int x[4][12], y[4][12];
    static unsigned long at;
    static const unsigned char color[4] = { 0x0A, 0x0B, 0x0D, 0x0E };
    int s, i, d;
    if (SINCE(at) < 2)
        return;
    at = TICKS;
    for (s = 0; s < 4; s++) {
        if (x[s][0] == 0 && y[s][0] == 0)
            for (i = 0; i < 12; i++) {
                x[s][i] = 15 + s * 15;
                y[s][i] = 5 + s * 4;
            }
        vput(x[s][11], y[s][11], ' ', 0);
        for (i = 11; i > 0; i--) {
            x[s][i] = x[s][i - 1];
            y[s][i] = y[s][i - 1];
        }
        d = rand() >> 6 & 3;
        if (d == 0 && x[s][0] < COLS - 1) x[s][0]++;
        else if (d == 1 && x[s][0] > 1) x[s][0]--;
        else if (d == 2 && y[s][0] < 24) y[s][0]++;
        else if (y[s][0] > 1) y[s][0]--;
        for (i = 11; i >= 0; i--)
            vput(x[s][i], y[s][i], i ? 0xFE : 0x02, color[s]);
    }
}

/* ---- passwords ---- */

/* Short, all one kind, part of the name, or in PASSWORD.BAD. */
int pw_easy(const char *pw, const char *name)
{
    static const char *const known[] = { "PASSWORD", "SECRET", "QWERTY", "LETMEIN", "SYSOP", "MODEM", "TERMINATE", "GUEST" };
    char p[24], n[36], line[40];
    int i, digits = 0, len;
    FILE *f;
    copy_field(p, pw, sizeof p);
    copy_field(n, name, sizeof n);
    strupr(p);
    strupr(n);
    len = (int)strlen(p);
    if (len == 0)
        return 0;
    for (i = 0; p[i]; i++)
        digits += isdigit((unsigned char)p[i]) != 0;
    if (len < 5 || digits == len || strstr(n, p) != NULL)
        return 1;
    for (i = 0; i < 8; i++)
        if (strcmp(known[i], p) == 0)
            return 1;
    if ((f = fopen(util_path("PASSWORD.BAD"), "r")) != NULL) {
        while (fgets(line, sizeof line, f) != NULL) {
            line[strcspn(line, " \r\n")] = 0;
            if (line[0] && stricmp(line, p) == 0) {
                fclose(f);
                return 1;
            }
        }
        fclose(f);
    }
    return 0;
}

void pw_random(char *out, int n)
{
    static const char set[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    int i;
    srand((unsigned)(TICKS ^ key_at << 5 ^ inp(0x40)));
    for (i = 0; i < n; i++)
        out[i] = set[(rand() ^ inp(0x40)) % 36];
    out[n] = 0;
}

/* ---- transfers ---- */

void blind_window(int first, const char *name, unsigned long size, unsigned long done, unsigned long cps,
                  unsigned errors, int hang)
{
    char s[40];
    if (first)
        vframe(0, 0, 32, 7, NULL, "Blind transfer");
    sprintf(s, "Filename   %-12s", name);
    vstr(2, 1, s, A_BOX);
    sprintf(s, "Filesize   %-10lu", size);
    vstr(2, 2, s, A_BOX);
    sprintf(s, "%3lu%%       %-10lu", size > 0 ? done / (size / 100 + 1) : 0, done);
    vstr(2, 3, s, A_BOX);
    sprintf(s, "CPS/Errors %-6lu %u", cps, errors);
    vstr(2, 4, s, A_BOX);
    sprintf(s, "H Hangup %-3s Esc stops", hang ? "Yes" : "No");
    vstr(2, 5, s, A_BOX);
    cursor_to(12, 3);
    cursor_shape(1);
}

/* Descriptions of an uploaded file go into the history strings, ready for the
 * board's question. They come from FILES.BBS or DESCRIPT.ION beside it. */
void descriptions(const char *path)
{
    static const char *const lists[2] = { "FILES.BBS", "DESCRIPT.ION" };
    char dir[80], line[160], *p;
    const char *name;
    int i, n;
    FILE *f;
    copy_field(dir, path, sizeof dir - 14);
    p = strrchr(dir, '\\');
    if (p == NULL)
        p = strrchr(dir, ':');
    p = p != NULL ? p + 1 : dir;
    *p = 0;
    name = path + (p - dir);
    n = (int)strlen(name);
    for (i = 0; i < 2; i++) {
        strcpy(p, lists[i]);
        if ((f = fopen(dir, "r")) == NULL)
            continue;
        while (fgets(line, sizeof line, f) != NULL)
            if (strnicmp(line, name, n) == 0 && (line[n] == ' ' || line[n] == '\t')) {
                char *d = line + n;
                while (*d == ' ' || *d == '\t')
                    d++;
                d[strcspn(d, "\r\n")] = 0;
                hist_add(d);
                fclose(f);
                return;
            }
        fclose(f);
    }
}

static int cr_or_lf(int c, int how, unsigned char *out)
{
    switch (how) {
    case 0: out[0] = (unsigned char)c; return 1;
    case 1: return 0;
    case 2: out[0] = (unsigned char)(c == 13 ? 10 : 13); return 1;
    }
    out[0] = 13;
    out[1] = 10;
    return 2;
}

void capture_put(int c)
{
    unsigned char out[2];
    int i, n = 1;
    out[0] = (unsigned char)c;
    if (c == 13 || c == 10)
        n = cr_or_lf(c, c == 13 ? cf.asc_rcr : cf.asc_rlf, out);
    for (i = 0; i < n; i++)
        fputc(out[i], capture);
}

/* A text file with the settings of the ASCII page. 0 when all of it went. */
int ascii_transfer(const char *path)
{
    int c, n, i, line = 0, got, rc = 0;
    unsigned k;
    unsigned char out[3];
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return -3;
    note("Sending text, Esc stops");
    while (rc == 0 && (c = fgetc(f)) != EOF && c != 26) {
        if (cf.asc_strip)
            c &= 0x7F;
        if (c == 13) {
            if (line == 0 && cf.asc_blank)
                uart_putc(' ');
            n = cr_or_lf(c, cf.asc_scr, out);
        } else if (c == 10) {
            /* LF alone is dropped by default: the other end adds its own */
            n = cf.asc_slf ? cr_or_lf(c, cf.asc_slf, out) : 0;
        } else {
            out[0] = (unsigned char)c;
            n = 1;
        }
        line = c == 13 || c == 10 ? 0 : line + 1;
        for (i = 0; i < n; i++) {
            uart_putc(out[i]);
            if (cf.asc_echo)
                term_putc(&tt, out[i]);
        }
        if (cf.asc_echo && c == 13)
            term_putc(&tt, 10);
        if (cf.asc_char > 0)
            wait_ticks(cf.asc_char * 2);
        if (c == 13 && cf.asc_line > 0)
            wait_ticks(cf.asc_line * 2);
        while ((i = uart_getc()) >= 0) {
            if (cf.asc_abort && i == cf.asc_abort)
                rc = -4;
            receive(i);
        }
        k = read_key_bios(&got);
        if (got && k == K_ESC)
            rc = -1;
        dirty = 1;
        if (line == 0)
            present();
    }
    fclose(f);
    return rc;
}

/* ---- between sessions ---- */

void sb_save(void)
{
    unsigned i, x;
    FILE *f;
    if (tt.sb_count == 0)
        return;
    f = fopen("RETERM.SBK", "wb");
    if (f == NULL)
        return;
    setvbuf(f, NULL, _IOFBF, 4096);
    for (i = 0; i < tt.sb_count; i++) {
        cell_t far *row = term_sb_row(&tt, i);
        for (x = 0; x < COLS; x++) {
            fputc(CELL_CH(row[x]), f);
            fputc(CELL_ATTR(row[x]), f);
        }
    }
    fclose(f);
}

void sb_load(void)
{
    static cell_t row[COLS];
    FILE *f = fopen("RETERM.SBK", "rb");
    if (f == NULL)
        return;
    while (tt.sb_cap > 0 && fread(row, sizeof row, 1, f) == 1) {
        _fmemcpy(tt.sb[tt.sb_head / SB_CHUNK_ROWS] + (tt.sb_head % SB_CHUNK_ROWS) * COLS, row, sizeof row);
        tt.sb_head = (tt.sb_head + 1) % tt.sb_cap;
        if (tt.sb_count < tt.sb_cap)
            tt.sb_count++;
    }
    fclose(f);
}

/* Tagged files, and the names of tagged systems. */
void tags_keep(int save)
{
    char line[60];
    int i, any = 0;
    const char *t;
    FILE *f;
    if (save) {
        for (i = 0; i < book_n; i++)
            any |= book[i].tagged;
        if (!any && tag_name(0) == NULL) {
            remove("RETERM.TBK");
            return;
        }
        if ((f = fopen("RETERM.TBK", "w")) == NULL)
            return;
        for (i = 0; (t = tag_name(i)) != NULL; i++)
            fprintf(f, "F %s\n", t);
        for (i = 0; i < book_n; i++)
            if (book[i].tagged)
                fprintf(f, "S %s\n", book[i].name);
        fclose(f);
        return;
    }
    if ((f = fopen("RETERM.TBK", "r")) == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == 'F')
            tag_add(line + 2);
        for (i = 0; line[0] == 'S' && i < book_n; i++)
            if (strcmp(book[i].name, line + 2) == 0)
                book[i].tagged = 1;
    }
    fclose(f);
}

/* ---- video modes ---- */

void screen_mode(int mode)
{
    union REGS r;
    r.x.ax = mode & 0xFF;
    int86(0x10, &r, &r);
}

/* 640 x 480 timing under the text mode gives thirty lines of sixteen dots. */
static void lines_480(void)
{
    static const unsigned char crtc[][2] = {
        { 0x11, 0x0C }, { 0x06, 0x0B }, { 0x07, 0x3E }, { 0x10, 0xEA }, { 0x11, 0x8C }, { 0x12, 0xDF },
        { 0x15, 0xE7 }, { 0x16, 0x04 }
    };
    int i;
    outp(0x3C2, (inp(0x3CC) & 0x3F) | 0xC0);
    for (i = 0; i < 8; i++) {
        outp(0x3D4, crtc[i][0]);
        outp(0x3D5, crtc[i][1]);
    }
    *(unsigned char far *)MK_FP(0x40, 0x84) = 29;
}

void screen_lines(int lines)
{
    union REGS r;
    int rows;
    unsigned char far *bios_rows = (unsigned char far *)MK_FP(0x40, 0x84);

    r.h.ah = 0x12;              /* an EGA or better? */
    r.h.bl = 0x10;
    int86(0x10, &r, &r);
    if (r.h.bl == 0x10) {
        note("This display has 25 lines only");
        return;
    }
    if (lines == 30 && !has_vga()) {
        note("30 lines need a VGA");
        return;
    }
    screen_mode(3);
    if (lines == 43) {
        r.x.ax = 0x1112;
        r.h.bl = 0;
        int86(0x10, &r, &r);
    } else if (lines == 30) {
        lines_480();
    }
    rows = *bios_rows + 1;
    if (rows != 25 && rows != 30 && rows != 43 && rows != 50)
        rows = 25;
    scr_change(rows);
    screen_setup();
}

/* Chat: the word that does not fit goes to the next line, on both sides. */
void wrap_chat(void)
{
    char word[24];
    int n = 0, i, x = tt.x;
    while (n < 20 && x > 0 && CELL_CH(shadow[tt.y * COLS + x - 1]) > ' ') {
        x--;
        n++;
    }
    if (x == 0 || n == 20)      /* no blank to break at */
        n = 0;
    for (i = 0; i < n; i++)
        word[i] = (char)CELL_CH(shadow[tt.y * COLS + x + i]);
    word[n] = 0;
    for (i = 0; i < n; i++)
        send_bytes("\b \b");
    send_bytes("\r\n");
    if (n)
        send_bytes(word);
}
