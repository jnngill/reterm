/* Translation tables, keyboard maps, costs, ANSI music, SmartNote, history,
 * grabbing and tagging, CD audio, and the online manual. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include "ui.h"
#include "uart.h"
#include "script.h"
#include "extra.h"
#include "more.h"
#include "ticks.h"
#include "config.h"

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define TICKS_PER_DAY 1573040UL

extern term_t tt;
extern cell_t far *shadow;

const char *ui_topic;
int usage_on = 1, sound_on = 1;
unsigned fast_menu_key;

/* ---- translation tables ---- */

#define XLT_IN  55
#define XLT_OUT 311
#define XLT_SIZE 600

unsigned char xlat_in[256], xlat_out[256];
static char xlat_name[14];

void xlat_reset(void)
{
    int i;
    for (i = 0; i < 256; i++)
        xlat_in[i] = xlat_out[i] = (unsigned char)i;
    xlat_name[0] = 0;
}

int xlat_load(const char *name)
{
    static unsigned char raw[XLT_SIZE];
    FILE *f = fopen(name, "rb");
    int ok;
    if (f == NULL)
        return 0;
    ok = fread(raw, 1, XLT_SIZE, f) == XLT_SIZE;
    fclose(f);
    if (!ok)
        return 0;
    memcpy(xlat_in, raw + XLT_IN, 256);
    memcpy(xlat_out, raw + XLT_OUT, 256);
    strncpy(xlat_name, name, sizeof xlat_name - 1);
    return 1;
}

static int xlat_save(const char *name)
{
    static unsigned char raw[XLT_SIZE];
    FILE *f = fopen(name, "rb");
    if (f != NULL) {
        fread(raw, 1, XLT_SIZE, f);
        fclose(f);
    } else {
        memset(raw, 0, sizeof raw);
    }
    memcpy(raw + XLT_IN, xlat_in, 256);
    memcpy(raw + XLT_OUT, xlat_out, 256);
    f = fopen(name, "wb");
    if (f == NULL)
        return 0;
    fwrite(raw, 1, XLT_SIZE, f);
    return fclose(f) == 0;
}

void xlat_editor(void)
{
    char name[14], s[60];
    int c, y, n;
    unsigned k;
    unsigned char *table = xlat_in;

    strcpy(name, xlat_name);
    if (!ask_text("Translation file (.XLT), blank for none", name, sizeof name))
        return;
    if (name[0] == 0) {
        xlat_reset();
        return;
    }
    if (strchr(name, '.') == NULL)
        strcat(name, ".XLT");
    strupr(name);
    if (!xlat_load(name)) {
        xlat_reset();
        strcpy(xlat_name, name);
    }
    ui_topic = "TERMINAT";
    open_modal();
    for (;;) {
        vbox(10, 3, 60, 19, "Translation editor");
        sprintf(s, "%s  table: %s", name, table == xlat_in ? "Incoming" : "Outgoing");
        vstr(12, 4, s, A_HEAD);
        n = 0;
        for (c = 0, y = 0; c < 256 && y < 14; c++)
            if (table[c] != c) {
                sprintf(s, "%3d %c -> %3d %c", c, c < 32 ? '.' : c, table[c], table[c] < 32 ? '.' : table[c]);
                vstr(12 + (y % 7) * 0 + (n % 2) * 26, 6 + y / 2, s, A_BOX);
                y++;
                n++;
            }
        vstr(12, 20, "E edit a code  T other table  S save  Esc close", A_DIM);
        k = getkey();
        if (k == K_ESC)
            break;
        switch (toupper(k & 0xFF)) {
        case 'T':
            table = table == xlat_in ? xlat_out : xlat_in;
            break;
        case 'S':
            if (!xlat_save(name))
                note("Could not save the table");
            break;
        case 'E':
            s[0] = 0;
            if (ask_text("Code and replacement, as: 145 123", s, 12)) {
                int a, b;
                if (sscanf(s, "%d %d", &a, &b) == 2 && a >= 0 && a < 256 && b >= 0 && b < 256)
                    table[a] = (unsigned char)b;
            }
            break;
        }
    }
    close_modal();
}

/* ---- keyboard maps ----
 * A .KBD file holds Pascal strings: 67 of 20 characters, then twelve of 40 for
 * Ctrl-F1 to Ctrl-F12. A blank Pg-Up or Pg-Dn keeps its upload/download job. */

#define KBD_SIZE 2000
#define KBD_SHORT 21U
#define KBD_CTRL 1407U
#define KBD_LONG 41U

static unsigned char far *kbd;
static char kbd_name[14];

static unsigned key_offset(unsigned key)
{
    unsigned scan = key >> 8;
    if (scan >= 0x3B && scan <= 0x44 && (key & 0xFF) == 0)
        return (16 + scan - 0x3B) * KBD_SHORT;
    if (scan >= 0x5E && scan <= 0x67)
        return KBD_CTRL + (scan - 0x5E) * KBD_LONG;
    if (key & 0xFF)
        return key == K_BS ? 10 * KBD_SHORT : 0xFFFFU;
    switch (key) {
    case K_UP:    return 50 * KBD_SHORT;
    case K_DOWN:  return 51 * KBD_SHORT;
    case K_LEFT:  return 52 * KBD_SHORT;
    case K_RIGHT: return 53 * KBD_SHORT;
    case K_DEL:   return 55 * KBD_SHORT;
    case K_HOME:  return 56 * KBD_SHORT;
    case K_END:   return 57 * KBD_SHORT;
    case K_INS:   return 11 * KBD_SHORT;
    case K_PGUP:  return 58 * KBD_SHORT;
    case K_PGDN:  return 59 * KBD_SHORT;
    }
    return 0xFFFFU;
}

int kbd_load(const char *name)
{
    FILE *f;
    unsigned i;
    int c;

    if (kbd == NULL)
        kbd = (unsigned char far *)_fmalloc(KBD_SIZE);
    if (kbd == NULL)
        return 0;
    f = fopen(name, "rb");
    if (f == NULL)
        return 0;
    for (i = 0; i < KBD_SIZE; i++)
        kbd[i] = (unsigned char)((c = fgetc(f)) == EOF ? 0 : c);
    fclose(f);
    strncpy(kbd_name, name, sizeof kbd_name - 1);
    return 1;
}

/* Returns the text with ^M style codes expanded, or NULL for no mapping. */
const char *kbd_lookup(unsigned key)
{
    static char out[44];
    unsigned at = kbd != NULL ? key_offset(key) : 0xFFFFU;
    unsigned n, i;
    int o = 0;

    if (at == 0xFFFFU)
        return NULL;
    n = kbd[at];
    if (n == 0 || n > 40)
        return NULL;
    for (i = 0; i < n; i++) {
        char c = (char)kbd[at + 1 + i];
        if (c == '^' && i + 1 < n && kbd[at + 2 + i] >= '@' && kbd[at + 2 + i] <= '_') {
            i++;
            out[o++] = (char)(kbd[at + 1 + i] - 64);
        } else {
            out[o++] = c;
        }
    }
    out[o] = 0;
    return out;
}

void kbd_editor(void)
{
    char s[60], v[42], name[14];
    int cur = 0, i;
    unsigned k, at, n;

    strcpy(name, kbd_name[0] ? kbd_name : "ANSI.KBD");
    if (!ask_text("Keyboard file", name, sizeof name) || name[0] == 0)
        return;
    strupr(name);
    if (!kbd_load(name)) {
        if (kbd == NULL)
            return;
        _fmemset(kbd, 0, KBD_SIZE);
        strcpy(kbd_name, name);
    }
    ui_topic = "EMULATIO";
    open_modal();
    for (;;) {
        vbox(6, 1, 68, 23, "Keyboard editor");
        vstr(8, 2, name, A_HEAD);
        for (i = 0; i < 20; i++) {
            at = i < 10 ? (16U + i) * KBD_SHORT : KBD_CTRL + (i - 10) * KBD_LONG;
            n = kbd[at];
            if (n > 40)
                n = 40;
            _fmemcpy(v, kbd + at + 1, n);
            v[n] = 0;
            { int j; for (j = 0; j < (int)n; j++) if ((unsigned char)v[j] < 32) v[j] = '.'; }
            sprintf(s, "%s%-2d  %-.48s", i < 10 ? "  F" : "C-F", i < 10 ? i + 1 : i - 9, v);
            vfill(8, 3 + i, 64, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(8, 3 + i, s, i == cur ? A_BAR : A_BOX);
        }
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur < 19)
            cur++;
        else if (k == K_ENTER) {
            int max = cur < 10 ? 20 : 40;
            at = cur < 10 ? (16U + cur) * KBD_SHORT : KBD_CTRL + (cur - 10) * KBD_LONG;
            n = kbd[at];
            if (n > (unsigned)max)
                n = max;
            _fmemcpy(v, kbd + at + 1, n);
            v[n] = 0;
            if (ask_text("Key text, ^M for Return", v, max + 1)) {
                n = (unsigned)strlen(v);
                kbd[at] = (unsigned char)n;
                _fmemcpy(kbd + at + 1, v, n);
            }
        } else if (toupper(k & 0xFF) == 'S') {
            FILE *f = fopen(name, "wb");
            unsigned u;
            if (f != NULL) {
                for (u = 0; u < KBD_SIZE; u++)
                    fputc(kbd[u], f);
                fclose(f);
            }
        }
    }
    close_modal();
}

/* ---- usage log ---- */

/* The older half of a log that has grown too large goes. */
static void log_trim(void)
{
    FILE *f, *o;
    long size;
    int c;
    if (cf.log_kb <= 0 || (f = fopen(cf.log_file, "rb")) == NULL)
        return;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    if (size > cf.log_kb * 1024L && (o = fopen("RETERM.$$$", "wb")) != NULL) {
        fseek(f, size / 2, SEEK_SET);
        while ((c = fgetc(f)) != EOF && c != '\n')
            ;
        while ((c = fgetc(f)) != EOF)
            fputc(c, o);
        fclose(f);
        if (fclose(o) == 0) {
            remove(cf.log_file);
            rename("RETERM.$$$", cf.log_file);
        } else {
            remove("RETERM.$$$");
        }
        return;
    }
    fclose(f);
}

/* A scrambled line starts with ~ and stays one line of plain characters. */
void log_scramble(char *s, int back)
{
    unsigned k = 0x35;
    for (; *s; s++) {
        if (*s < 32 || *s > 125)
            continue;
        k = k * 5 + 17 & 0xFF;
        *s = (char)(32 + (*s - 32 + (back ? 94 * 3 - k : k)) % 94);
    }
}

void usage_note(const char *fmt, const char *a, const char *b)
{
    static int trimmed;
    FILE *f;
    struct dosdate_t d;
    struct dostime_t t;
    char line[160], all[190];

    if (!usage_on)
        return;
    if (!trimmed++)
        log_trim();
    if ((f = fopen(cf.log_file, "a")) == NULL)
        return;
    _dos_getdate(&d);
    _dos_gettime(&t);
    sprintf(line, fmt, a, b);
    sprintf(all, "%02d-%02d-%04d %02d:%02d %s", d.day, d.month, d.year, t.hour, t.minute, line);
    if (cf.crypt_log) {
        log_scramble(all, 0);
        fputc('~', f);
    }
    fprintf(f, "%s\n", all);
    fclose(f);
}

/* ---- costs ----
 * TERMINAT.CST: "number days start-stop units", with x for each valid day
 * Monday first, or DT:DDMM. The first line that fits wins; ALL fits anything.
 * Lines with a keyword set how the units are counted. */

enum { CK_START, CK_CONNECT, CK_MIN, CK_MAX, CK_CONNSEC, CK_CHARGE, CK_ATONCE, CK_PERIOD, CK_DISCOUNT, CK_COUNT };
static const char *const cost_words[CK_COUNT] = {
    "@START", "@CONNECT", "@MINIMUM", "@MAXIMUM", "@CONNECTSEC", "@CHARGESECOND", "@STARTATONCE", "@PAYBYPERIOD",
    "@DISCOUNT"
};

static long rate_units, cost_key[CK_COUNT];
static int rate_found;
static char rate_info[50];
static unsigned long cost_began;

static int day_fits(const char *days, const struct dosdate_t *d)
{
    int monday_first = (d->dayofweek + 6) % 7;
    if (strncmp(days, "DT:", 3) == 0) {
        int dd = 0, mm = 0;
        sscanf(days + 3, "%2d%2d", &dd, &mm);
        return dd == d->day && mm == d->month;
    }
    return strlen(days) >= 7 && (days[monday_first] == 'x' || days[monday_first] == 'X');
}

static int time_fits(const char *span, const struct dostime_t *t)
{
    int h1, m1, h2, m2, now = t->hour * 60 + t->minute, a, b;
    if (sscanf(span, "%d:%d-%d:%d", &h1, &m1, &h2, &m2) != 4)
        return 0;
    a = h1 * 60 + m1;
    b = h2 * 60 + m2;
    return a <= b ? now >= a && now < b : now >= a || now < b;
}

static int rate_from(const char *file, const char *num)
{
    FILE *f = file[0] ? fopen(util_path(file), "r") : NULL;
    char line[120], key[32], days[16], span[16];
    int n, i, o;
    long units;
    struct dosdate_t d;
    struct dostime_t t;

    if (f == NULL)
        return 0;
    for (i = 0; i < CK_COUNT; i++)
        cost_key[i] = atol(cf.cost_keys[i]);
    _dos_getdate(&d);
    _dos_gettime(&t);
    while (!rate_found && fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '%' || line[0] == 0)
            continue;
        if (line[0] == '@') {
            key[0] = 0;
            units = 0;
            sscanf(line, "%31s %ld", key, &units);
            for (i = 0; i < CK_COUNT; i++)
                if (stricmp(key, cost_words[i]) == 0)
                    cost_key[i] = units;
            if (stricmp(key, "@INFO") == 0) {
                char pre[32];
                if (sscanf(line + 5, "%31s %n", pre, &n) >= 1 && strncmp(num, pre, strlen(pre)) == 0) {
                    strncpy(rate_info, line + 5 + n, sizeof rate_info - 1);
                    rate_info[sizeof rate_info - 1] = 0;
                }
            }
            continue;
        }
        if (sscanf(line, "%31s %15s %15s %ld", key, days, span, &units) != 4)
            continue;
        for (i = o = 0; key[i]; i++)    /* blanks, written _, count as nothing */
            if (key[i] != '_')
                key[o++] = key[i];
        key[o] = 0;
        if ((stricmp(key, "ALL") == 0 || strncmp(num, key, strlen(key)) == 0)
            && day_fits(days, &d) && time_fits(span, &t)) {
            rate_units = units;
            rate_found = 1;
        }
    }
    fclose(f);
    return rate_found;
}

int cost_rate(const char *number, char *info)
{
    char num[32];
    const char *p;
    int n = 0;

    rate_found = 0;
    rate_units = 0;
    rate_info[0] = 0;
    for (p = number; *p && n < 31; p++)
        if (*p != ' ' && *p != '-')
            num[n++] = *p;
    num[n] = 0;
    if (cf.calc_costs && !rate_from(cf.cost_file, num) && !rate_from(cf.cost_file2, num))
        rate_from(cf.cost_file3, num);
    if (info != NULL)
        strcpy(info, rate_info);
    return rate_found;
}

long cost_units(void) { return rate_found ? rate_units : 0; }
long cost_limit(void) { return rate_found ? cost_key[CK_MAX] : 0; }

/* dial_ticks: when dialing began, for companies that charge from there on */
void cost_begin(unsigned long dial_ticks)
{
    cost_began = rate_found && cost_key[CK_ATONCE] && dial_ticks != 0 ? dial_ticks : TICKS;
    if (cost_began == 0)
        cost_began = 1;
}

long cost_after(unsigned long secs)
{
    unsigned long charge = cost_key[CK_CHARGE] > 0 ? cost_key[CK_CHARGE] : 1;
    long total;
    if (!rate_found)
        return 0;
    secs += cost_key[CK_CONNSEC];
    total = cost_key[CK_START] + cost_key[CK_CONNECT];
    if (cost_key[CK_PERIOD] > 0) {      /* the table then gives the length of a period */
        if (rate_units > 0)
            total += cost_key[CK_PERIOD] * (long)((secs + rate_units - 1) / rate_units);
    } else {
        secs = (secs + charge - 1) / charge * charge;
        total += (long)((secs * (unsigned long)rate_units + 59) / 60);
    }
    if (total < cost_key[CK_MIN])
        total = cost_key[CK_MIN];
    if (cost_key[CK_DISCOUNT] > 0 && cost_key[CK_DISCOUNT] <= 100)
        total -= total * cost_key[CK_DISCOUNT] / 100;
    return total;
}

long cost_now(void)
{
    static long last;
    if (cost_began != 0)
        last = cost_after(SINCE(cost_began) * 10 / 182);
    return last;
}

void cost_end(const char *name)
{
    unsigned long secs;
    long total;
    char s[40], t[20];

    if (cost_began == 0)
        return;
    secs = SINCE(cost_began) * 10 / 182;
    cost_began = 0;
    sprintf(t, "%lu sec", secs);
    if (rate_found) {
        total = cost_after(secs);
        sprintf(s, "%s, %ld.%02ld", t, total / 100, total % 100);
    } else {
        strcpy(s, t);
    }
    usage_note("Call to %s ended: %s", name, s);
    note(cf.cost_after ? s : t);
}

/* ---- ANSI music: MML, played from the main loop one note at a time ---- */

#define TUNE_SIZE 512

static char tune[TUNE_SIZE];
static int tune_head, tune_tail;
static int m_tempo = 120, m_len = 4, m_oct = 4, m_style = 8;    /* style: eighths of note sounded */
static unsigned long note_ends, gap_ends, last_seen;

void music_reset(void)
{
    tune_head = tune_tail = 0;
    note_ends = gap_ends = 0;
    m_tempo = 120;
    m_len = 4;
    m_oct = 4;
    m_style = 8;
    nosound();
}

void music_feed(int c)
{
    int next = (tune_head + 1) % TUNE_SIZE;
    if (c < 0 || next == tune_tail)
        return;
    tune[tune_head] = (char)toupper(c);
    tune_head = next;
}

static int tune_peek(void)
{
    return tune_tail == tune_head ? -1 : (unsigned char)tune[tune_tail];
}

static int tune_get(void)
{
    int c = tune_peek();
    if (c >= 0)
        tune_tail = (tune_tail + 1) % TUNE_SIZE;
    return c;
}

static int tune_number(int def)
{
    int v = 0, any = 0, c;
    while ((c = tune_peek()) >= '0' && c <= '9') {
        v = v * 10 + tune_get() - '0';
        any = 1;
    }
    return any ? v : def;
}

/* Note names C to B against the A of 440 Hz in octave 4 of MML. */
static unsigned note_hz(int semitone)
{
    static const unsigned base[12] = { 262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494 };
    unsigned f;
    int o = m_oct + semitone / 12 - 3;
    semitone %= 12;
    f = base[semitone];
    while (o > 1) { f *= 2; o--; }
    while (o < 1) { f /= 2; o++; }
    return f;
}

static void start_note(int hz, int len, int dots)
{
    unsigned long ticks = 4UL * 60UL * 182UL / (unsigned long)(m_tempo * len * 10L);
    if (dots)
        ticks += ticks / 2;
    if (ticks == 0)
        ticks = 1;
    if (hz > 0 && sound_ok())
        sound(hz);
    else
        nosound();
    note_ends = TICKS + ticks * m_style / 8;
    gap_ends = TICKS + ticks;
}

/* Called often. The tune plays in the background; data keeps flowing. */
void music_tick(void)
{
    static const char names[] = "C D EF G A B";
    int c, semis, len, dots;
    unsigned long now = TICKS;

    if (now < last_seen)            /* midnight: finish the note in hand */
        note_ends = gap_ends = now;
    last_seen = now;
    if (note_ends != 0 && now >= note_ends) {
        nosound();
        note_ends = 0;
    }
    if (now < gap_ends)
        return;
    gap_ends = 0;
    while ((c = tune_get()) >= 0) {
        switch (c) {
        case 'T': m_tempo = tune_number(120); if (m_tempo < 32) m_tempo = 32; break;
        case 'L': m_len = tune_number(4); if (m_len < 1) m_len = 1; break;
        case 'O': m_oct = tune_number(4) % 7; break;
        case '>': if (m_oct < 6) m_oct++; break;
        case '<': if (m_oct > 0) m_oct--; break;
        case 'M':
            c = tune_get();
            if (c == 'N') m_style = 7;
            else if (c == 'L') m_style = 8;
            else if (c == 'S') m_style = 6;
            break;
        case 'P':
            len = tune_number(m_len);
            start_note(0, len < 1 ? 1 : len, 0);
            return;
        case 'N':
            len = tune_number(0);
            if (len > 0) {
                start_note(note_hz(len - 1), m_len, 0);
                return;
            }
            start_note(0, m_len, 0);
            return;
        default:
            if (c >= 'A' && c <= 'G') {
                semis = (int)(strchr(names, c) - names);
                if (tune_peek() == '#' || tune_peek() == '+') {
                    tune_get();
                    semis++;
                } else if (tune_peek() == '-') {
                    tune_get();
                    semis = semis > 0 ? semis - 1 : 11;
                }
                len = tune_number(m_len);
                dots = tune_peek() == '.';
                if (dots)
                    tune_get();
                start_note(note_hz(semis), len < 1 ? 1 : len, dots);
                return;
            }
        }
    }
}

/* ---- history strings ---- */

#define HIST 16

static char history[HIST][64];
static int hist_n;

void hist_add(const char *s)
{
    int i;
    if (s[0] == 0)
        return;
    for (i = 0; i < hist_n; i++)
        if (strcmp(history[i], s) == 0) {
            memmove(history[1], history[0], i * sizeof history[0]);
            strcpy(history[0], s);
            return;
        }
    if (hist_n < HIST)
        hist_n++;
    memmove(history[1], history[0], (hist_n - 1) * sizeof history[0]);
    strncpy(history[0], s, sizeof history[0] - 1);
    history[0][sizeof history[0] - 1] = 0;
}

const char *hist_get(int i)
{
    return i >= 0 && i < hist_n ? history[i] : NULL;
}

void hist_save(void)
{
    FILE *f = fopen("RETERM.HIS", "w");
    int i;
    if (f == NULL)
        return;
    for (i = hist_n - 1; i >= 0; i--)
        fprintf(f, "%s\n", history[i]);
    fclose(f);
}

void hist_load(void)
{
    FILE *f = fopen("RETERM.HIS", "r");
    char line[70];
    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        hist_add(line);
    }
    fclose(f);
}

void hist_menu(void)
{
    int cur = 0, i;
    unsigned k;
    char s[64];

    if (hist_n == 0)
        hist_load();
    ui_topic = "TERMINAT";
    open_modal();
    for (;;) {
        vbox(6, 3, 68, 20, "History strings");
        for (i = 0; i < hist_n; i++) {
            vfill(8, 4 + i, 64, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(8, 4 + i, history[i], i == cur ? A_BAR : A_BOX);
        }
        vstr(8, 21, "Space send  Enter edit  S save  L load  Esc close", A_DIM);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur + 1 < hist_n)
            cur++;
        else if (k == K_ENTER && hist_n > 0) {
            strcpy(s, history[cur]);
            if (ask_text("History string", s, sizeof s))
                strcpy(history[cur], s);
        } else if ((k & 0xFF) == ' ' && hist_n > 0) {
            uart_puts(history[cur]);
            break;
        } else if (toupper(k & 0xFF) == 'S') {
            hist_save();
        } else if (toupper(k & 0xFF) == 'L') {
            hist_load();
        }
    }
    close_modal();
}

/* ---- SmartNote ---- */

#define NOTE_LINES 200

void smartnote(void)
{
    static char far *text;
    FILE *f;
    char line[80], header[80];
    int n = 0, cur = 0, top = 0, y;
    unsigned k;

    if (text == NULL)
        text = (char far *)_fmalloc(NOTE_LINES * 78U);
    if (text == NULL)
        return;
    strcpy(header, "SMARTNOTE: 2 2 42 I       <== Do not change this line");
    f = fopen("SMART.NOT", "r");
    if (f != NULL) {
        while (n < NOTE_LINES && fgets(line, sizeof line, f) != NULL) {
            line[strcspn(line, "\r\n")] = 0;
            line[77] = 0;
            if (n == 0 && strncmp(line, "SMARTNOTE:", 10) == 0) {
                strcpy(header, line);
                header[77] = 0;
                continue;
            }
            _fstrcpy(text + n * 78U, line);
            n++;
        }
        fclose(f);
    }
    ui_topic = "TERMINAT";
    open_modal();
    for (;;) {
        vbox(0, 0, 80, 24, "SmartNote");
        if (cur < top)
            top = cur;
        if (cur >= top + 21)
            top = cur - 20;
        for (y = 0; y < 21 && top + y < n; y++) {
            _fstrcpy(line, text + (top + y) * 78U);
            vfill(1, 1 + y, 78, 1, ' ', top + y == cur ? A_BAR : A_BOX);
            vstr(1, 1 + y, line, top + y == cur ? A_BAR : A_BOX);
        }
        vstr(2, 23, " Ins new line  Enter edit  Del delete  G add last grab  Esc save ", A_HEAD);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur + 1 < n)
            cur++;
        else if ((k == K_INS || toupper(k & 0xFF) == 'G') && n < NOTE_LINES) {
            int at = n > 0 ? cur + 1 : 0;
            _fmemmove(text + (at + 1) * 78U, text + at * 78U, (n - at) * 78U);
            n++;
            text[at * 78U] = 0;
            cur = at;
            if (k != K_INS && hist_get(0) != NULL) {
                strncpy(line, hist_get(0), 77);
                line[77] = 0;
                _fstrcpy(text + cur * 78U, line);
            } else {
                line[0] = 0;
                if (ask_text("Note", line, 76))
                    _fstrcpy(text + cur * 78U, line);
            }
        } else if (k == K_ENTER && n > 0) {
            _fstrcpy(line, text + cur * 78U);
            if (ask_text("Note", line, 76))
                _fstrcpy(text + cur * 78U, line);
        } else if (k == K_DEL && n > 0) {
            _fmemmove(text + cur * 78U, text + (cur + 1) * 78U, (n - cur - 1) * 78U);
            n--;
            if (cur >= n && cur > 0)
                cur--;
        }
    }
    close_modal();
    rename("SMART.NOT", "SMART.BAK");
    f = fopen("SMART.NOT", "w");
    if (f != NULL) {
        fprintf(f, "%s\n", header);
        for (y = 0; y < n; y++) {
            _fstrcpy(line, text + y * 78U);
            fprintf(f, "%s\n", line);
        }
        fclose(f);
    }
    remove("SMART.BAK");
}

/* ---- screen tools ---- */

void screen_image(void)
{
    FILE *f = fopen("CAPTURE.TXT", "ab");
    char row[81];
    int y;

    if (f == NULL) {
        note("Could not open CAPTURE.TXT");
        return;
    }
    for (y = 0; y < 24; y++) {
        term_row_text(&tt, y, row);
        fputs(row, f);
        fputs("\r\n", f);
    }
    fclose(f);
    note("Screen saved in CAPTURE.TXT");
}

void string_grabber(void)
{
    int x = tt.x, y = tt.y, len = 10, i;
    unsigned k;
    char s[81], row[81];
    int done = 0;

    open_modal();
    while (!done) {
        _fmemcpy(vid, shadow, COLS * 24 * 2);
        for (i = 0; i < len && x + i < COLS; i++)
            vid[y * COLS + x + i] = MK_CELL(CELL_CH(vid[y * COLS + x + i]), A_BAR);
        vfill(0, 24, COLS, 1, ' ', A_BAR);
        vstr(1, 24, "Grab: arrows move, + and - size, Return keeps, Esc cancels", A_BAR);
        k = getkey();
        switch (k) {
        case K_UP:    if (y > 0) y--; break;
        case K_DOWN:  if (y < 23) y++; break;
        case K_LEFT:  if (x > 0) x--; break;
        case K_RIGHT: if (x < COLS - 1) x++; break;
        case K_ESC:   done = 1; break;
        case K_ENTER:
            term_row_text(&tt, y, row);
            memset(s, 0, sizeof s);
            if (x < (int)strlen(row))
                strncpy(s, row + x, len);
            hist_add(s);
            done = 1;
            break;
        default:
            if ((k & 0xFF) == '+' && x + len < COLS)
                len++;
            else if ((k & 0xFF) == '-' && len > 1)
                len--;
        }
    }
    close_modal();
}

/* ---- file tagger ---- */

#define MAX_TAGS 16

static char tags[MAX_TAGS][13];
static int ntags;

int tag_add(const char *name)
{
    int i;
    for (i = 0; i < ntags; i++)
        if (stricmp(tags[i], name) == 0)
            return 1;
    if (ntags >= MAX_TAGS)
        return 0;
    strcpy(tags[ntags++], name);
    return 1;
}

const char *tag_name(int i) { return i >= 0 && i < ntags ? tags[i] : NULL; }

static int word_char(int c)
{
    return isalnum(c) || c == '_' || c == '-' || c == '$' || c == '!';
}

/* Finds things shaped like NAME.EXT on the screen. */
void file_tagger(void)
{
    static char found[60][13];
    char row[81], name[13];
    unsigned char mark[60];
    int n = 0, y, x, cur = 0, i;
    unsigned k;

    for (y = 0; y < 24 && n < 60; y++) {
        term_row_text(&tt, y, row);
        for (x = 0; row[x] && n < 60; x++) {
            int a = x, b, c;
            while (word_char((unsigned char)row[x]))
                x++;
            if (row[x] == '.' && x - a >= 1 && x - a <= 8) {
                b = x + 1;
                c = b;
                while (isalnum((unsigned char)row[c]))
                    c++;
                if (c - b >= 1 && c - b <= 3 && !word_char((unsigned char)row[c]) && row[c] != '.') {
                    memcpy(name, row + a, c - a);
                    name[c - a] = 0;
                    strcpy(found[n++], name);
                    x = c;
                }
            }
            if (row[x] == 0)
                break;
        }
    }
    memset(mark, 0, sizeof mark);
    if (n == 0) {
        note("No file names on the screen");
        return;
    }
    ui_topic = "FILETAGG";
    open_modal();
    for (;;) {
        vbox(20, 2, 40, 20, "File tagger");
        for (i = 0; i < n && i < 16; i++) {
            char s[20];
            sprintf(s, "%c %s", mark[i] ? 0xFE : ' ', found[i]);
            vfill(22, 3 + i, 36, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(22, 3 + i, s, i == cur ? A_BAR : A_BOX);
        }
        vstr(22, 20, "Space tag  Return keep  Esc cancel", A_DIM);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur + 1 < n && cur < 15)
            cur++;
        else if ((k & 0xFF) == ' ')
            mark[cur] = (unsigned char)!mark[cur];
        else if (k == K_ENTER) {
            for (i = 0; i < n; i++)
                if (mark[i])
                    tag_add(found[i]);
            break;
        }
    }
    close_modal();
}

void tag_menu(void)
{
    int i, cur = 0;
    unsigned k;
    char s[40];

    ui_topic = "FILETAGG";
    open_modal();
    for (;;) {
        vbox(20, 2, 40, 20, "Tagged files");
        if (ntags == 0)
            vstr(22, 3, "Nothing tagged: use Alt-F5", A_DIM);
        for (i = 0; i < ntags; i++) {
            vfill(22, 3 + i, 36, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(22, 3 + i, tags[i], i == cur ? A_BAR : A_BOX);
        }
        vstr(22, 20, "Return send all  Del  S save  F lists", A_DIM);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur + 1 < ntags)
            cur++;
        else if (k == K_DEL && ntags > 0) {
            memmove(tags[cur], tags[cur + 1], (ntags - cur - 1) * sizeof tags[0]);
            ntags--;
            if (cur >= ntags && cur > 0)
                cur--;
        } else if (k == K_ENTER) {
            for (i = 0; i < ntags; i++) {
                sprintf(s, "%s ", tags[i]);
                uart_puts(s);
            }
            uart_putc('\r');
            ntags = 0;
            break;
        } else if (toupper(k & 0xFF) == 'F') {
            file_lists();
        } else if (toupper(k & 0xFF) == 'S') {
            FILE *f = fopen("RETERM.TAG", "w");
            if (f != NULL) {
                for (i = 0; i < ntags; i++)
                    fprintf(f, "%s\n", tags[i]);
                fclose(f);
            }
        }
    }
    close_modal();
}

/* ---- CD audio, through MSCDEX ---- */

typedef struct {
    unsigned char len, unit, cmd;
    unsigned short status;
    unsigned char reserved[8];
    unsigned char mode;
    unsigned long start, sectors;
} cd_req;

static int cd_drive(void)
{
    union REGS r;
    r.x.ax = 0x1500;
    r.x.bx = 0;
    int86(0x2F, &r, &r);
    return r.x.bx > 0 ? r.x.cx : -1;
}

static void cd_call(int drive, cd_req far *q)
{
    union REGS r;
    struct SREGS s;
    r.x.ax = 0x1510;
    r.x.cx = drive;
    r.x.bx = FP_OFF(q);
    s.es = FP_SEG(q);
    int86x(0x2F, &r, &r, &s);
}

void cd_player(void)
{
    static cd_req q;
    int drive = cd_drive();
    unsigned k;

    if (drive < 0) {
        note("No CD-ROM driver loaded");
        return;
    }
    open_modal();
    vbox(24, 9, 32, 6, "CD audio");
    vstr(26, 11, "P play from the start", A_BOX);
    vstr(26, 12, "S stop   Esc close", A_BOX);
    for (;;) {
        k = getkey();
        if (k == K_ESC)
            break;
        memset(&q, 0, sizeof q);
        if (toupper(k & 0xFF) == 'P') {
            q.len = 22;
            q.cmd = 132;                /* play audio */
            q.start = 150;
            q.sectors = 0xFFFFFFUL;
            cd_call(drive, &q);
        } else if (toupper(k & 0xFF) == 'S') {
            q.len = 13;
            q.cmd = 133;                /* stop audio */
            cd_call(drive, &q);
        }
    }
    close_modal();
}

/* ---- the fast menu: every function on one screen ---- */


/* ---- online manual ----
 * .HLP files are CP437 text; ^h ^b ^t ^m ^r ^f set colours, ^n ends them. */

#define HELP_LINES 2000

static const char *help_dirs[] = { "", "TLAN_001\\", "HELP\\", NULL };

static FILE *help_open(const char *topic, char *path)
{
    FILE *f;
    int i;
    if (cf.manual_dir[0]) {
        char name[14];
        sprintf(name, "%.8s.HLP", topic);
        join_path(path, cf.manual_dir, name);
        if ((f = fopen(path, "rb")) != NULL)
            return f;
    }
    for (i = 0; help_dirs[i] != NULL; i++) {
        sprintf(path, "%s%s.HLP", help_dirs[i], topic);
        if ((f = fopen(path, "rb")) != NULL)
            return f;
    }
    return NULL;
}

static unsigned char help_colour(int code)
{
    switch (code) {
    case 'h': return 0x1B;
    case 'b': return 0x1E;
    case 't': return 0x1F;
    case 'm': return 0x13;
    case 'r': return 0x71;
    case 'f': return 0x9E;
    }
    return 0x17;
}

static void help_draw_line(FILE *f, int y)
{
    int c, x = 0;
    unsigned char a = 0x17;

    while ((c = fgetc(f)) != EOF && c != '\n') {
        if (c == '\r')
            continue;
        if (c == '^') {
            int code = fgetc(f);
            if (code == EOF || code == '\n')
                break;
            if (islower(code)) {
                a = help_colour(code);
                continue;
            }
            if (x < COLS)
                vput(x++, y, '^', a);
            c = code;
        }
        if (x < COLS)
            vput(x++, y, (unsigned char)c, a);
    }
}

void help_show(const char *topic)
{
    long far *starts;
    FILE *f;
    char path[30], want[30], head[80], line[120];
    unsigned lines = 0, top = 0, k, i;
    int c, y;
    long at = 0;

    f = help_open(topic, path);
    if (f == NULL) {
        note("Help files not found: copy the .HLP files here");
        return;
    }
    starts = (long far *)_fmalloc(HELP_LINES * sizeof(long));
    if (starts == NULL) {
        fclose(f);
        return;
    }
    starts[lines++] = 0;
    while ((c = fgetc(f)) != EOF && lines < HELP_LINES) {
        at++;
        if (c == '\n')
            starts[lines++] = at;
    }
    open_modal();
    want[0] = 0;
    for (;;) {
        vfill(0, 0, COLS, 25, ' ', 0x17);
        for (y = 0; y < 24 && top + y < lines; y++) {
            clearerr(f);
            fseek(f, starts[top + y], SEEK_SET);
            help_draw_line(f, y);
        }
        sprintf(head, " %s  line %u of %u   F find  Home top  Esc exit", path, top + 1, lines);
        vfill(0, 24, COLS, 1, ' ', A_BAR);
        vstr(0, 24, head, A_BAR);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && top > 0)
            top--;
        else if (k == K_DOWN && top + 1 < lines)
            top++;
        else if (k == K_PGUP)
            top = top > 24 ? top - 24 : 0;
        else if (k == K_PGDN)
            top = top + 24 < lines ? top + 24 : top;
        else if (k == K_HOME)
            top = 0;
        else if (k == K_END)
            top = lines > 24 ? lines - 24 : 0;
        else if (toupper(k & 0xFF) == 'F' && ask_text("Find", want, sizeof want) && want[0]) {
            /* forwards only, as the manual says: Home first for the whole file */
            for (i = top + 1; i < lines; i++) {
                clearerr(f);
                fseek(f, starts[i], SEEK_SET);
                if (fgets(line, sizeof line, f) != NULL) {
                    strupr(line);
                    { char u[30]; strcpy(u, want); strupr(u);
                      if (strstr(line, u) != NULL) { top = i; break; } }
                }
            }
        }
    }
    close_modal();
    _ffree(starts);
    fclose(f);
}

static const struct { const char *file, *title; } chapters[] = {
    { "TERMINAT", "Introduction and terminal keys" }, { "PHONEBOO", "Phonebook" },
    { "COMMUNIC", "Communication setup" }, { "MODEMDIA", "Modem and dialing" },
    { "EMULATIO", "Emulations and keyboard" }, { "PROTOCOL", "File transfer protocols" },
    { "FILEMANA", "File manager" }, { "FILETAGG", "File tagger" }, { "FILEPATH", "Files and paths" },
    { "HOSTSETT", "Host mode" }, { "POINTSYS", "Point system" }, { "PRSCRIPT", "PreScription language" },
    { "COSTMANA", "Cost management" }, { "TOGGLESM", "Toggles" }, { "USERSSET", "Users and IEMSI" },
    { "SCRCOLOR", "Screen colours" }, { "LOGINSCR", "Login scripts" }, { "INTERNAT", "International" },
    { "GENERALM", "General options" }, { "MAINCONF", "Main configuration" }
};

void help_index(void)
{
    int cur = 0, i, n = sizeof chapters / sizeof chapters[0];
    unsigned k;

    open_modal();
    for (;;) {
        vbox(20, 1, 40, n + 3, "Online manual");
        for (i = 0; i < n; i++) {
            vfill(22, 2 + i, 36, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(22, 2 + i, chapters[i].title, i == cur ? A_BAR : A_BOX);
        }
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0)
            cur--;
        else if (k == K_DOWN && cur + 1 < n)
            cur++;
        else if (k == K_ENTER)
            help_show(chapters[cur].file);
    }
    close_modal();
}

/* The manual as one plain document, without colour codes. */
int manual_compile(const char *out)
{
    FILE *o = fopen(out, "w"), *f;
    char path[30];
    int i, c, n = 0;

    if (o == NULL)
        return 0;
    for (i = 0; i < (int)(sizeof chapters / sizeof chapters[0]); i++) {
        f = help_open(chapters[i].file, path);
        if (f == NULL)
            continue;
        fprintf(o, "\n===== %s =====\n\n", chapters[i].title);
        while ((c = fgetc(f)) != EOF) {
            if (c == '^') {
                int code = fgetc(f);
                if (code != EOF && !islower(code)) {
                    fputc(c, o);
                    fputc(code, o);
                }
                continue;
            }
            if (c != '\r')
                fputc(c, o);
        }
        fclose(f);
        n++;
    }
    fclose(o);
    return n;
}

/* Rewrites a text file through a table's incoming side, like TEXT_XLT. */
int text_translate(const char *table, const char *file)
{
    FILE *in, *out;
    int c;

    if (!xlat_load(table) || (in = fopen(file, "rb")) == NULL)
        return 0;
    out = fopen("TEXT_XLT.$$$", "wb");
    if (out == NULL) {
        fclose(in);
        return 0;
    }
    while ((c = fgetc(in)) != EOF)
        fputc(xlat_in[c], out);
    fclose(in);
    if (fclose(out) != 0) {
        remove("TEXT_XLT.$$$");
        return 0;
    }
    remove(file);
    rename("TEXT_XLT.$$$", file);
    xlat_reset();
    return 1;
}
