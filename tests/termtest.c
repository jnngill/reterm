/* Emulator tests, run under DOS. Results go to TEST.LOG; the last line is
 * "PASS n" or "FAIL n of m". Mirrors reterm/internal/term/term_test.go. */
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <dos.h>
#include <i86.h>
#include "term.h"
#include "ticks.h"

static cell_t far *buf;
static term_t tt;
static FILE *lg;
static int checks, fails;
static char row[81];
static char replies[80];

static void on_reply(const char *s) { strcat(replies, s); }

static term_t *fresh(int emu, int w, int h)
{
    term_free(&tt);
    term_init(&tt, buf, w, h);
    tt.emu = emu;
    tt.reply = on_reply;
    replies[0] = 0;
    return &tt;
}

static void feed(term_t *t, const char *s) { term_write(t, s, strlen(s)); }

static const char *text(term_t *t, int y)
{
    term_row_text(t, y, row);
    return row;
}

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        fails++;
        fprintf(lg, "FAILED: %s\n", what);
    }
}

#define CELL(t, x, y) ((t)->cells[(unsigned)(y) * (t)->w + (x)])
#define IS(t, y, s) (strcmp(text(t, y), s) == 0)

static void t_sgr(void)
{
    term_t *t = fresh(EMU_ANSI, 80, 24);
    feed(t, "\x1b[1;31;44mX");
    check(CELL(t, 0, 0) == MK_CELL('X', 0x1C), "bold red on blue");
    feed(t, "\x1b[0;5;36mY");
    check(CELL_ATTR(CELL(t, 1, 0)) == 0x83, "blink cyan");
    feed(t, "\x1b[0;7mZ");
    check(CELL_ATTR(CELL(t, 2, 0)) == 0x70, "reverse");
}

static void t_cp437(void)
{
    term_t *t = fresh(EMU_ANSI, 80, 24);
    feed(t, "\xC9\xCD\xBB");
    check(IS(t, 0, "\xC9\xCD\xBB"), "box characters pass through");
}

static void t_wrap(void)
{
    term_t *t = fresh(EMU_ANSI, 4, 3);
    feed(t, "abcd");
    check(t->x == 0 && t->y == 1, "ANSI wraps at once");
    t = fresh(EMU_VT100, 4, 3);
    feed(t, "abcd");
    check(t->x == 3 && t->y == 0, "VT defers wrap");
    feed(t, "e");
    check(IS(t, 1, "e"), "VT wraps on next char");
}

static void t_ed2(void)
{
    term_t *t = fresh(EMU_ANSI, 10, 5);
    feed(t, "\x1b[3;3H\x1b[2J");
    check(t->x == 0 && t->y == 0, "ANSI ED2 homes");
    t = fresh(EMU_VT100, 10, 5);
    feed(t, "\x1b[3;3H\x1b[2J");
    check(t->x == 2 && t->y == 2, "VT ED2 keeps cursor");
}

static void t_scroll(void)
{
    term_t *t = fresh(EMU_VT100, 10, 4);
    feed(t, "one\r\ntwo\r\nthree\r\nfour\r\nfive");
    check(t->sb_count == 1 && IS(t, 3, "five"), "scrollback gets one line");
    check(CELL_CH(term_sb_row(t, 0)[0]) == 'o', "scrollback content");
    feed(t, "\x1b[2J\x1b[2;3r\x1b[2;1Hb\r\nc\r\nd");
    check(IS(t, 0, "") && IS(t, 1, "c") && IS(t, 2, "d"), "scroll region");
    check(t->sb_count == 1, "region below top skips scrollback");
}

static void t_dl(void)
{
    term_t *t = fresh(EMU_ANSI, 10, 4);
    feed(t, "a\r\nb\x1b[1;1H\x1b[M");
    check(IS(t, 0, "b") && t->sb_count == 0, "DL skips scrollback");
}

static void t_lineedit(void)
{
    term_t *t = fresh(EMU_ANSI, 10, 2);
    feed(t, "abcdef\x1b[1;2H\x1b[2P");
    check(IS(t, 0, "adef"), "DCH");
    feed(t, "\x1b[2@");
    check(IS(t, 0, "a  def"), "ICH");
    feed(t, "\x1b[K");
    check(IS(t, 0, "a"), "EL");
}

static void t_reports(void)
{
    term_t *t = fresh(EMU_ANSI, 80, 24);
    feed(t, "\x1b[5;9H\x1b[6n\x1b[c");
    check(strcmp(replies, "\x1b[5;9R\x1b[?1;2c") == 0, "DSR and DA");
}

static void t_decgfx(void)
{
    term_t *t = fresh(EMU_VT100, 10, 2);
    feed(t, "\x1b(0lqk\x1b(Bq");
    check(IS(t, 0, "\xDA\xC4\xBFq"), "DEC line drawing");
}

static void t_altscreen(void)
{
    term_t *t = fresh(EMU_VT220, 10, 3);
    feed(t, "main\x1b[?1049hother\x1b[?1049l");
    check(IS(t, 0, "main") && t->x == 4, "alternate screen restores");
    feed(t, "\x1b[s\x1b[3;3H\x1b[u!");
    check(IS(t, 0, "main!"), "save and restore cursor");
}

static void t_vt52(void)
{
    term_t *t = fresh(EMU_VT52, 20, 5);
    feed(t, "\x1bY\"$X\x1bH\x1b" "BY");
    check(CELL_CH(CELL(t, 4, 2)) == 'X' && CELL_CH(CELL(t, 0, 1)) == 'Y', "VT52 addressing");
}

static void t_avatar(void)
{
    term_t *t = fresh(EMU_AVATAR, 20, 5);
    feed(t, "\x16\x01\x1e" "A\x19-\x03\x16\x08\x03\x05" "B");
    check(CELL(t, 0, 0) == MK_CELL('A', 0x1E), "AVT attribute");
    check(IS(t, 0, "A---"), "AVT repeat");
    check(CELL_CH(CELL(t, 4, 2)) == 'B', "AVT goto");
    feed(t, "\f");
    check(IS(t, 0, "") && term_attr(t) == 3, "AVT clear");
}

static void t_split(void)
{
    term_t *t = fresh(EMU_ANSI, 20, 5);
    const char *s = "\x1b[2;3Hx";
    while (*s)
        term_putc(t, (unsigned char)*s++);
    check(CELL_CH(CELL(t, 2, 1)) == 'x', "sequence fed bytewise");
}

static void t_malformed(void)
{
    term_t *t = fresh(EMU_ANSI, 5, 3);
    int b, e;
    char s[8];
    feed(t, "\x1b[9999;9999H\x1b[9999@\x1b[9999P\x1b[9999L\x1b[9999M\x1b[9999S"
            "\x1b[9999T\x1b[9999X\x1b[0;0r\x1b[5;1r\x1b[38;5m\x1b[48;2m"
            "\x1b[1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;16;17;18;19;20m");
    for (b = 0; b < 256; b++)
        for (e = 0; e < EMU_COUNT; e++) {
            t->emu = e;
            s[0] = 27; s[1] = (char)b; s[2] = 22; s[3] = (char)b;
            s[4] = (char)b; s[5] = 25; s[6] = 'x'; s[7] = (char)b;
            term_write(t, s, 8);
        }
    check(t->x >= 0 && t->x < 5 && t->y >= 0 && t->y < 3, "cursor stays on screen");
}

static char tune[80];

static void on_music(int c)
{
    int n = (int)strlen(tune);
    if (n < 78) {
        tune[n] = c < 0 ? '$' : (char)c;
        tune[n + 1] = 0;
    }
}

static void t_music(void)
{
    term_t *t = fresh(EMU_ANSI, 40, 5);
    tune[0] = 0;
    t->music = on_music;
    feed(t, "be\x1b[MFT120L8CDE\x0e" "fore");
    check(strcmp(tune, "FT120L8CDE$") == 0, "tune collected");
    check(IS(t, 0, "befor") || IS(t, 0, "before"), "text around a tune survives");

    /* a genuine delete-line followed by text must stay one */
    t = fresh(EMU_ANSI, 40, 5);
    tune[0] = 0;
    t->music = on_music;
    feed(t, "one\r\ntwo\x1b[1;1H\x1b[M1");
    check(tune[0] == 0, "delete-line is not a tune");
    check(IS(t, 0, "1wo"), "delete-line still deletes");

    /* with music off, ESC[M is simply delete-line */
    t = fresh(EMU_ANSI, 40, 5);
    feed(t, "one\r\ntwo\x1b[1;1H\x1b[MFAB");
    check(IS(t, 0, "FAB"), "music off leaves text alone");
}

/* Sets the BIOS clock just before midnight and waits across the rollover. */
static void t_midnight(void)
{
    volatile unsigned long far *clock = (volatile unsigned long far *)MK_FP(0x40, 0x6C);
    unsigned long start, saved = *clock, guard = 0;

    _disable();
    *clock = TICKS_DAY - 9;
    _enable();
    start = *clock;
    while (SINCE(start) < 18 && guard < 4000000UL)
        guard++;
    check(guard < 4000000UL, "wait across midnight finishes");
    check(*clock < 100, "the clock really rolled over");
    check(SINCE(start) < 40, "elapsed time is small, not a day");
    _disable();
    *clock = saved;
    _enable();
}

int main(void)
{
    lg = fopen("TEST.LOG", "w");
    if (lg == NULL)
        return 2;
    buf = (cell_t far *)_fmalloc(80 * 25 * sizeof(cell_t));
    memset(&tt, 0, sizeof tt);
    t_sgr(); t_cp437(); t_wrap(); t_ed2(); t_scroll(); t_dl(); t_lineedit();
    t_reports(); t_decgfx(); t_altscreen(); t_vt52(); t_avatar(); t_split();
    t_malformed();
    t_music();
    t_midnight();
    if (fails)
        fprintf(lg, "FAIL %d of %d\n", fails, checks);
    else
        fprintf(lg, "PASS %d\n", checks);
    fclose(lg);
    return fails != 0;
}
