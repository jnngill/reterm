/* The Alt-F file manager, in the style of the Terminate Commander. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <bios.h>
#include <direct.h>
#include <fcntl.h>
#include <malloc.h>
#include "ui.h"
#include "config.h"
#include "uart.h"
#include "fm.h"
#include "more.h"
#include "script.h"
#include "extra.h"

#define MAX_FILES 1000
#define LIST_ROWS 18
#define LIST_TOP  5
#define PATH_LEN  FM_PATH_LEN
#define COPY_BUF  16384U
#define LIST_SPARE 8192U
#define MAX_EXT   32
#define HISTORY   10

#define SHIFTS (*(volatile unsigned char far *)MK_FP(0x40, 0x17))

enum { SORT_NAME, SORT_EXT, SORT_DATE, SORT_SIZE, SORT_NONE, SORT_COUNT };

typedef struct {
    char name[13];
    unsigned char attr, tag;
    unsigned date, time;
    unsigned long size;
} fent;

typedef struct {
    char path[PATH_LEN];
    char mask[13];
    fent far *list;
    int n, top, cur, sort;
    int cut;            /* there were more files than fit */
} panel;

typedef struct {
    char ext[4];
    char cmd[60];
} extrule;

#ifdef RETERM_WIN
#include "win.h"
#endif

static panel panels[2];
static int active, two_windows, quiet, picking, drive_ok[26];
static unsigned long cps;
static char history[HISTORY][PATH_LEN];
static int nhistory;
static extrule rules[MAX_EXT];
static int nrules;
static int showing_history;
static unsigned char far *copy_buf;
static int overwrite_all;

static const char *const sort_names[SORT_COUNT] = { "Name", "Ext", "Date", "Size", "None" };
static const char *const month_names = "JanFebMarAprMayJunJulAugSepOctNovDec";

#define P  (&panels[active])
#define O  (&panels[!active])

/* ---- paths ---- */

static void join(char *out, const char *dir, const char *name)
{
    int n;
    strcpy(out, dir);
    n = (int)strlen(out);
    if (n > 0 && out[n - 1] != '\\')
        strcat(out, "\\");
    strcat(out, name);
}

/* DOS's own idea of a path: resolves "..", case, 8.3 truncation and SUBST. */
static void true_name(const char *in, char *out)
{
#ifdef RETERM_WIN
    static char src[PATH_LEN], dst[128];
#else
    union REGS r;
    struct SREGS s;
    static char src[PATH_LEN], dst[128];
#endif

    strncpy(src, in, sizeof src - 1);
    src[sizeof src - 1] = 0;
#ifdef RETERM_WIN
    if (!win_truename(src, dst, sizeof dst))
        strcpy(dst, in);
#else
    segread(&s);
    r.h.ah = 0x60;
    s.ds = FP_SEG((char far *)src);
    r.x.si = FP_OFF((char far *)src);
    s.es = FP_SEG((char far *)dst);
    r.x.di = FP_OFF((char far *)dst);
    intdosx(&r, &r, &s);
    if (r.x.cflag)
        strcpy(dst, in);
#endif
    strncpy(out, dst, PATH_LEN - 1);
    out[PATH_LEN - 1] = 0;
    strupr(out);
}

static int is_dir(const char *path)
{
    struct find_t f;
    struct diskfree_t d;
    int n = (int)strlen(path);
    if (n == 3 && path[1] == ':' && path[2] == '\\')
        return _dos_getdiskfree(toupper((unsigned char)path[0]) - 'A' + 1, &d) == 0;
    return _dos_findfirst(path, _A_SUBDIR | _A_HIDDEN | _A_SYSTEM, &f) == 0 && (f.attrib & _A_SUBDIR);
}

static int file_exists(const char *path)
{
    struct find_t f;
    return _dos_findfirst(path, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM, &f) == 0;
}

static void current_dir(int drive, char *out)
{
#ifdef RETERM_WIN
    win_drive_dir(drive, out, PATH_LEN);
#else
    union REGS r;
    struct SREGS s;
    static char sub[66];

    segread(&s);
    r.h.ah = 0x47;
    r.h.dl = (unsigned char)(drive + 1);
    s.ds = FP_SEG((char far *)sub);
    r.x.si = FP_OFF((char far *)sub);
    sub[0] = 0;
    intdosx(&r, &r, &s);
    sprintf(out, "%c:\\%s", 'A' + drive, r.x.cflag ? "" : sub);
#endif
}

/* Uses IOCTL, so it never touches the drive or wakes a floppy. */
static void scan_drives(void)
{
    union REGS r;
    int d;
    for (d = 0; d < 26; d++) {
        r.x.ax = 0x4408;
        r.h.bl = (unsigned char)(d + 1);
        intdos(&r, &r);
        drive_ok[d] = !(r.x.cflag && r.x.ax == 15) && strchr(cf.drives, 'A' + d) == NULL;
    }
}

/* ---- reading a directory ---- */

static int max_files;           /* room in each list */

/* Both lists, as long as memory allows with some left for the dialogs. */
static void make_lists(void)
{
    void far *spare;
    for (max_files = MAX_FILES; max_files >= 100; max_files -= 100) {
        panels[0].list = (fent far *)_fmalloc(max_files * sizeof(fent));
        panels[1].list = (fent far *)_fmalloc(max_files * sizeof(fent));
        spare = _fmalloc(LIST_SPARE);
        if (spare != NULL)
            _ffree(spare);
        if (panels[0].list != NULL && panels[1].list != NULL && spare != NULL)
            return;
        if (panels[0].list != NULL)
            _ffree(panels[0].list);
        if (panels[1].list != NULL)
            _ffree(panels[1].list);
        panels[0].list = panels[1].list = NULL;
    }
}

static void add_found(panel *p, const struct find_t *f)
{
    fent far *e;
    if (p->n >= max_files) {
        p->cut = 1;
        return;
    }
    e = &p->list[p->n++];
    _fstrcpy(e->name, f->name);
    e->attr = f->attrib;
    e->tag = 0;
    e->date = f->wr_date;
    e->time = f->wr_time;
    e->size = f->size;
}

static int compare(const fent far *a, const fent far *b, int sort)
{
    const char far *ea, far *eb;
    int ad = (a->attr & _A_SUBDIR) != 0, bd = (b->attr & _A_SUBDIR) != 0, c;

    if (ad != bd)
        return bd - ad;
    switch (sort) {
    case SORT_EXT:
        ea = _fstrchr(a->name, '.');
        eb = _fstrchr(b->name, '.');
        c = _fstrcmp(ea != NULL ? ea : "", eb != NULL ? eb : "");
        if (c != 0)
            return c;
        break;
    case SORT_DATE:
        if (a->date != b->date)
            return a->date > b->date ? -1 : 1;
        if (a->time != b->time)
            return a->time > b->time ? -1 : 1;
        break;
    case SORT_SIZE:
        if (a->size != b->size)
            return a->size > b->size ? -1 : 1;
        break;
    }
    return _fstrcmp(a->name, b->name);
}

static void sort_panel(panel *p)
{
    int gap, i, j;
    fent t;

    if (p->sort == SORT_NONE)
        return;
    for (gap = p->n / 2; gap > 0; gap /= 2)
        for (i = gap; i < p->n; i++) {
            _fmemcpy(&t, &p->list[i], sizeof t);
            for (j = i; j >= gap && compare(&p->list[j - gap], &t, p->sort) > 0; j -= gap)
                _fmemcpy(&p->list[j], &p->list[j - gap], sizeof t);
            _fmemcpy(&p->list[j], &t, sizeof t);
        }
}

static void read_panel(panel *p)
{
    struct find_t f;
    char pat[PATH_LEN];
    const unsigned all = _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH;

    p->n = p->cut = 0;
    join(pat, p->path, "*.*");
    if (_dos_findfirst(pat, all | _A_SUBDIR, &f) == 0)
        do {
            if ((f.attrib & _A_SUBDIR) && f.name[0] != '.')
                add_found(p, &f);
        } while (_dos_findnext(&f) == 0);
    join(pat, p->path, p->mask);
    if (_dos_findfirst(pat, all, &f) == 0)
        do {
            if (!(f.attrib & _A_SUBDIR))
                add_found(p, &f);
        } while (_dos_findnext(&f) == 0);
    sort_panel(p);
    if (p->cur >= p->n)
        p->cur = p->n > 0 ? p->n - 1 : 0;
    if (p->top > p->cur)
        p->top = p->cur;
}

static void remember_path(const char *path)
{
    int i;
    for (i = 0; i < nhistory; i++)
        if (strcmp(history[i], path) == 0)
            return;
    if (nhistory == HISTORY)
        nhistory--;
    memmove(history[1], history[0], nhistory * sizeof history[0]);
    strcpy(history[0], path);
    nhistory++;
}

static void change_dir(panel *p, const char *path)
{
    strncpy(p->path, path, PATH_LEN - 1);
    p->path[PATH_LEN - 1] = 0;
    p->cur = p->top = 0;
    remember_path(p->path);
    read_panel(p);
}

static void select_name(panel *p, const char *name)
{
    int i;
    for (i = 0; i < p->n; i++)
        if (_fstrcmp(p->list[i].name, name) == 0)
            p->cur = i;
}

static void refresh(void)
{
    char keep[13], other[13];
    keep[0] = other[0] = 0;
    if (P->n > 0)
        _fstrcpy(keep, P->list[P->cur].name);
    if (O->n > 0)
        _fstrcpy(other, O->list[O->cur].name);
    read_panel(P);
    read_panel(O);
    select_name(P, keep);
    select_name(O, other);
}

/* ---- drawing ---- */

static void date_text(unsigned d, char *out)
{
    int m = (d >> 5) & 15;
    if (m < 1 || m > 12)
        m = 1;
    sprintf(out, "%2u-%.3s-%02u", d & 31, month_names + (m - 1) * 3, ((d >> 9) + 80) % 100);
}

static void grouped(unsigned long v, char *out)
{
    char t[16];
    int n, i, o = 0;
    sprintf(t, "%lu", v);
    n = (int)strlen(t);
    for (i = 0; i < n; i++) {
        out[o++] = t[i];
        if ((n - i - 1) % 3 == 0 && i != n - 1)
            out[o++] = '.';
    }
    out[o] = 0;
}

static void entry_size(const fent far *e, char *out)
{
    if (e->attr & _A_SUBDIR)
        strcpy(out, " <DIR>");
    else
        sprintf(out, "%6lu", e->size);
}

static const extrule *rule_for(const char far *name)
{
    const char far *dot = _fstrchr(name, '.');
    int i;
    char ext[4];
    if (dot == NULL)
        return NULL;
    _fstrncpy(ext, dot + 1, 3);
    ext[3] = 0;
    strupr(ext);
    for (i = 0; i < nrules; i++) {
        int k, same = 1;
        for (k = 0; k < 3 && same; k++) {
            char a = (char)toupper((unsigned char)rules[i].ext[k]);
            /* ? stands for any character, and a short extension ends early */
            if (a != '?' && a != ext[k])
                same = 0;
            if (a == 0)
                break;
        }
        if (same)
            return &rules[i];
    }
    return NULL;
}

static void draw_entry(panel *p, int i, int x, int y, int w, int is_active)
{
    const fent far *e = &p->list[i];
    char line[60], date[12], size[12], name[13], attrs[5];
    unsigned long secs;
    unsigned char a;
    int dir = (e->attr & _A_SUBDIR) != 0;

    _fstrcpy(name, e->name);
    entry_size(e, size);
    date_text(e->date, date);
    if (w >= 46) {
        attrs[0] = (e->attr & _A_RDONLY) ? 'R' : '-';
        attrs[1] = (e->attr & _A_HIDDEN) ? 'H' : '-';
        attrs[2] = (e->attr & _A_SYSTEM) ? 'S' : '-';
        attrs[3] = (e->attr & _A_ARCH) ? 'A' : '-';
        attrs[4] = 0;
        secs = (dir || cps == 0) ? 0 : e->size / cps;
        sprintf(line, "%-12s %s %02u:%02u %s %s %2lu:%02lu%c", name, date, e->time >> 11,
                (e->time >> 5) & 63, size, attrs, secs / 60, secs % 60,
                !dir && rule_for(e->name) != NULL ? 0xFA : ' ');
    } else {
        sprintf(line, "%-12s %s %s", name, size, date);
    }
    a = e->tag ? 0x0E : (dir ? 0x0B : A_BOX);
    if (i == p->cur)
        a = is_active ? (e->tag ? 0x7E : A_BAR) : (unsigned char)A_HOT;
    vfill(x, y, w, 1, ' ', a);
    vstr(x, y, line, a);
}

/* The lines of one column inside the file manager's frame. */
static void rule(int x, int w)
{
    int i;
    for (i = 4; i < 23; i++) {
        vput(x, i, 0xB3, A_FRAME);
        vput(x + w - 1, i, 0xB3, A_FRAME);
    }
    for (i = x + 1; i < x + w - 1; i++)
        vput(i, 3, 0xC4, A_FRAME);
    vput(x, 3, x == 0 ? 0xC3 : 0xC2, A_FRAME);
    vput(x + w - 1, 3, x + w == COLS ? 0xB4 : 0xC2, A_FRAME);
    vput(x, 23, x == 0 ? 0xD4 : 0xCF, A_FRAME);
    vput(x + w - 1, 23, x + w == COLS ? 0xBE : 0xCF, A_FRAME);
}

static void draw_panel(panel *p, int x, int w, int is_active)
{
    int i, inner = w - 2;

    rule(x, w);
    vput(x + w - 5, 3, 0xB4, A_FRAME);
    vput(x + w - 4, 3, (unsigned char)p->path[0], is_active ? A_HEAD : A_HOT);
    vput(x + w - 3, 3, 0xC3, A_FRAME);
    if (inner >= 46)
        vstr(x + 1, 4, "Name          Date      Time     Size Attr   -=>", A_BOX);
    else
        vstr(x + 1, 4, "Name            Size Date", A_BOX);
    if (p->cur < p->top)
        p->top = p->cur;
    if (p->cur >= p->top + LIST_ROWS)
        p->top = p->cur - LIST_ROWS + 1;
    for (i = 0; i < LIST_ROWS && p->top + i < p->n; i++)
        draw_entry(p, p->top + i, x + 1, LIST_TOP + i, inner, is_active);
    if (p->n == 0)
        vstr(x + 2, LIST_TOP, "No files", A_DIM);
}

static void draw_drives(void)
{
    int d, cur = toupper((unsigned char)P->path[0]) - 'A';
    int oth = toupper((unsigned char)O->path[0]) - 'A';
    vhot(2, 1, "~Ctrl+drive~ to change:", A_BOX, A_HEAD);
    for (d = 0; d < 26; d++) {
        unsigned char a = d == cur ? A_HEAD : ((drive_ok[d] || d < 2) ? A_HOT : A_BOX);
        if (d == oth && d != cur) {
            vput(25 + d * 2 - 1, 1, 0xFA, A_HEAD);
            vput(25 + d * 2 + 1, 1, 0xFA, A_HEAD);
        }
        vput(25 + d * 2, 1, (unsigned char)('A' + d), a);
    }
}

static void selection(panel *p, unsigned *count, unsigned long *bytes)
{
    int i;
    *count = 0;
    *bytes = 0;
    for (i = 0; i < p->n; i++)
        if (p->list[i].tag) {
            (*count)++;
            *bytes += p->list[i].size;
        }
}

static void draw_info(void)
{
    struct diskfree_t d;
    char v[20], s[32];
    unsigned count;
    unsigned long bytes, secs, unit;
    static const char *const help[] = {
        "<>.\\  Directory commands", "+-*   All   Space (Un)Tag", "TAB   Change window",
        "S Sort       Z Dir size", "C Copy       V View", "M Move       E Edit",
        "R Rename     D Delete", "A Attributes F File find", "J DOS shell  W Windows",
        "U Compare    I Disk info", "P Path/make  O DOS command", NULL
    };
    int i;

    rule(0, 28);
    if (_dos_getdiskfree(toupper((unsigned char)P->path[0]) - 'A' + 1, &d) == 0) {
        unit = (unsigned long)d.sectors_per_cluster * d.bytes_per_sector;
        grouped(unit * d.total_clusters, v);
        sprintf(s, "Disk size %15s", v);
        vstr(2, 4, s, A_BOX);
        grouped(unit * d.avail_clusters, v);
        sprintf(s, "Disk free %15s", v);
        vstr(2, 5, s, A_BOX);
    } else {
        vstr(2, 4, "Drive not ready", A_DIM);
    }
    selection(P, &count, &bytes);
    sprintf(s, "Selected  %15u", count);
    vstr(2, 6, s, A_BOX);
    grouped(bytes, v);
    sprintf(s, "Bytes     %15s", v);
    vstr(2, 7, s, A_BOX);
    secs = cps > 0 ? bytes / cps : 0;
    sprintf(s, "Time => %11lu.%02lu.%02lu", secs / 3600, (secs / 60) % 60, secs % 60);
    vstr(2, 8, s, A_BOX);
    sprintf(s, "T CPS estimate %10lu", cps);
    vstr(2, 10, s, A_BOX);
    sprintf(s, "S Sort %18s", sort_names[P->sort]);
    vstr(2, 11, s, A_BOX);
    for (i = 0; help[i] != NULL; i++)
        vstr(1, 12 + i, help[i], A_DIM);
}

static void redraw(void)
{
    char s[100];

    vfill(0, 0, COLS, 25, ' ', A_BOX);
    vframe(0, 0, COLS, 24, "RETERM Commander", picking ? "Pick files: Space tags, Return uploads" : "File manager");
    draw_drives();
    /* a path may hold a ~ of its own, so it stays out of vhot */
    vhot(2, 2, "Mas~k~:", A_BOX, A_HEAD);
    vstr(8, 2, P->mask, A_HOT);
    vhot(21, 2, "~P~ath:", A_BOX, A_HEAD);
    sprintf(s, "%.50s", P->path);
    vstr(27, 2, s, A_HOT);
    if (P->cut) {               /* there are more than the list can hold */
        sprintf(s, " First %d shown", P->n);
        vstr(61, 2, s, A_HEAD);
    }
    if (two_windows) {
        draw_panel(&panels[0], 0, 40, active == 0);
        draw_panel(&panels[1], 40, 40, active == 1);
    } else {
        if (!quiet)
            draw_info();
        draw_panel(P, 28, 52, 1);
    }
    vfill(0, 24, COLS, 1, ' ', A_STATUS);
    vhot(1, 24, "~Esc~\xFA" "Exit ~Right~\xFA" "Enter dir ~Left~\xFAParent ~Tab~\xFAOther window ~K~\xFAMask ~B~\xFA" "Both paths",
         A_STATUS, A_STAT_HI);
    cursor_shape(0);
}

static void show_history(void)
{
    int i;
    char s[70];
    vbox(10, 6, 60, HISTORY + 2, "Last paths: press 0-9");
    for (i = 0; i < nhistory; i++) {
        sprintf(s, "%d  %.54s", i, history[i]);
        vstr(12, 7 + i, s, A_BOX);
    }
}

/* Holding Shift shows the recent paths, as the manual describes. */
static void idle_shift(void)
{
    int down = (SHIFTS & 3) != 0;
    if (down && !showing_history) {
        showing_history = 1;
        show_history();
    } else if (!down && showing_history) {
        showing_history = 0;
        redraw();
    }
}

static void message(const char *s)
{
    vfill(0, 24, COLS, 1, ' ', 0x4F);
    vstr(1, 24, s, 0x4F);
    getkey();
}

/* Anything but Y means no, because these guard destructive actions. */
static int confirm(const char *q)
{
    int w = (int)strlen(q) + 12;
    unsigned k;
    if (w > 78)
        w = 78;
    vbox((COLS - w) / 2, 10, w, 3, NULL);
    vstr((COLS - w) / 2 + 2, 11, q, A_BOX);
    vstr((COLS - w) / 2 + w - 8, 11, "(y/N)", A_HEAD);
    k = getkey();
    return toupper(k & 0xFF) == 'Y';
}

/* ---- file operations ---- */

static int key_escape(void)
{
    if (ui_scripted || !_bios_keybrd(_KEYBRD_READY))
        return 0;
    if (_bios_keybrd(_KEYBRD_READY) == K_ESC) {
        _bios_keybrd(_KEYBRD_READ);
        return 1;
    }
    return 0;
}

static int copy_file(const char *src, const char *dst)
{
    int in, out, failed = 0;
    unsigned got, put;
    unsigned date, time, attr;

    if (_dos_open(src, O_RDONLY, &in) != 0)
        return -1;
    if (_dos_creat(dst, _A_NORMAL, &out) != 0) {
        _dos_close(in);
        return -1;
    }
    for (;;) {
        if (_dos_read(in, copy_buf, COPY_BUF, &got) != 0) {
            failed = 1;
            break;
        }
        if (got == 0)
            break;
        if (_dos_write(out, copy_buf, got, &put) != 0 || put != got || key_escape()) {
            failed = 1;     /* a short write means the disk is full */
            break;
        }
    }
    if (!failed && _dos_getftime(in, &date, &time) == 0)
        _dos_setftime(out, date, time);
    _dos_close(in);
    if (_dos_close(out) != 0)
        failed = 1;
    if (failed) {
        remove(dst);
        return -1;
    }
    if (_dos_getfileattr(src, &attr) == 0)
        _dos_setfileattr(dst, attr & (_A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH));
    return 0;
}

/* 1 go ahead, 0 skip this file, -1 stop everything */
static int may_overwrite(const char *dst)
{
    char q[100];
    unsigned k;

    if (!file_exists(dst) || overwrite_all)
        return 1;
    sprintf(q, "%.40s exists. Overwrite? Y/N/A(ll), Esc stops", dst);
    vbox(8, 10, 64, 3, NULL);
    vstr(10, 11, q, A_BOX);
    k = getkey();
    switch (toupper(k & 0xFF)) {
    case 'Y':
        return 1;
    case 'A':
        overwrite_all = 1;
        return 1;
    }
    return k == K_ESC ? -1 : 0;
}

/* Works out where one source file goes. */
static void destination(const char *target, const char far *name, char *out)
{
    char n[13], t[PATH_LEN];
    int len = (int)strlen(target);

    _fstrcpy(n, name);
    if (target[0] == '\\' || (len > 1 && target[1] == ':'))
        strcpy(t, target);
    else
        join(t, P->path, target);
    if (is_dir(t))
        join(out, t, n);
    else
        strcpy(out, t);
}

static void run_copy(int move)
{
    char target[PATH_LEN], src[PATH_LEN], dst[PATH_LEN], ts[PATH_LEN], td[PATH_LEN], q[90];
    unsigned count;
    unsigned long bytes;
    int i, go, done = 0, failed = 0, skipped_dirs = 0, stop = 0;

    if (P->n == 0)
        return;
    selection(P, &count, &bytes);
    strcpy(target, O->path);
    if (!ask_text(move ? "Move to" : "Copy to", target, sizeof target) || target[0] == 0) {
        redraw();
        return;
    }
    overwrite_all = 0;
    for (i = 0; i < P->n && !stop; i++) {
        fent far *e = &P->list[i];
        if (count > 0 ? !e->tag : i != P->cur)
            continue;
        if (e->attr & _A_SUBDIR) {
            skipped_dirs++;
            continue;
        }
        { char n[13]; _fstrcpy(n, e->name); join(src, P->path, n); }
        destination(target, e->name, dst);
        true_name(src, ts);
        true_name(dst, td);
        if (strcmp(ts, td) == 0) {
            /* opening it for writing would destroy the file */
            sprintf(q, "%.40s cannot be copied onto itself", src);
            redraw();
            message(q);
            failed++;
            continue;
        }
        sprintf(q, "%s %.60s", move ? "Moving" : "Copying", src);
        vfill(0, 24, COLS, 1, ' ', A_BAR);
        vstr(1, 24, q, A_BAR);
        go = may_overwrite(dst);
        if (go < 0)
            stop = 1;
        if (go <= 0)
            continue;
        if (move && toupper((unsigned char)ts[0]) == toupper((unsigned char)td[0])) {
            if (file_exists(dst) && remove(dst) != 0) {
                failed++;
                continue;
            }
            if (rename(src, dst) != 0) {
                failed++;
                continue;
            }
        } else {
            if (copy_file(src, dst) != 0) {
                failed++;
                continue;
            }
            /* the source goes only after a complete copy exists */
            if (move && remove(src) != 0) {
                failed++;
                continue;
            }
        }
        e->tag = 0;
        done++;
    }
    refresh();
    redraw();
    if (failed || skipped_dirs) {
        sprintf(q, "%d done, %d failed, %d directories skipped", done, failed, skipped_dirs);
        message(q);
    }
}

static void run_rename(void)
{
    char name[13], newname[PATH_LEN], src[PATH_LEN], dst[PATH_LEN];

    if (P->n == 0)
        return;
    _fstrcpy(name, P->list[P->cur].name);
    strcpy(newname, name);
    if (ask_text("Rename to", newname, 13) && newname[0] && strcmp(newname, name) != 0) {
        join(src, P->path, name);
        join(dst, P->path, newname);
        if (file_exists(dst) || is_dir(dst)) {
            redraw();
            message("That name already exists");
        } else if (rename(src, dst) != 0) {
            redraw();
            message("Rename failed");
        } else {
            strupr(newname);
            refresh();
            select_name(P, newname);
        }
    }
    redraw();
}

/* Deletes a directory and everything in it; returns entries that survived. */
static int kill_tree(const char *path)
{
    struct find_t f;
    char pat[PATH_LEN], sub[PATH_LEN];
    int fails = 0;

    join(pat, path, "*.*");
    if (strlen(pat) >= PATH_LEN - 14)
        return 1;
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH | _A_SUBDIR, &f) == 0)
        do {
            if (f.name[0] == '.')
                continue;
            join(sub, path, f.name);
            if (f.attrib & _A_SUBDIR) {
                fails += kill_tree(sub);
            } else {
                _dos_setfileattr(sub, _A_NORMAL);
                if (remove(sub) != 0)
                    fails++;
            }
        } while (_dos_findnext(&f) == 0);
    if (fails == 0) {
        _dos_setfileattr(path, _A_NORMAL);
        if (rmdir(path) != 0)
            fails++;
    }
    return fails;
}

static int dir_empty(const char *path)
{
    struct find_t f;
    char pat[PATH_LEN];
    join(pat, path, "*.*");
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH | _A_SUBDIR, &f) == 0)
        do {
            if (f.name[0] != '.')
                return 0;
        } while (_dos_findnext(&f) == 0);
    return 1;
}

static void run_delete(void)
{
    char src[PATH_LEN], q[80], n[13];
    unsigned count;
    unsigned long bytes;
    int i, failed = 0;

    if (P->n == 0)
        return;
    selection(P, &count, &bytes);
    if (count > 0) {
        sprintf(q, "Delete %u tagged entries?", count);
    } else {
        _fstrcpy(n, P->list[P->cur].name);
        sprintf(q, "Delete %s?", n);
    }
    if (!confirm(q)) {
        redraw();
        return;
    }
    for (i = 0; i < P->n; i++) {
        fent far *e = &P->list[i];
        if (count > 0 ? !e->tag : i != P->cur)
            continue;
        _fstrcpy(n, e->name);
        join(src, P->path, n);
        if (e->attr & _A_SUBDIR) {
            if (dir_empty(src)) {
                if (rmdir(src) != 0)
                    failed++;
            } else {
                redraw();
                sprintf(q, "%s is not empty. Delete ALL of it?", n);
                if (confirm(q))
                    failed += kill_tree(src);
            }
        } else if (e->attr & _A_RDONLY) {
            redraw();
            sprintf(q, "%s is read-only. Delete anyway?", n);
            if (confirm(q)) {
                _dos_setfileattr(src, _A_NORMAL);
                failed += remove(src) != 0;
            }
        } else {
            failed += remove(src) != 0;
        }
    }
    refresh();
    redraw();
    if (failed) {
        sprintf(q, "%d could not be deleted", failed);
        message(q);
    }
}

static void run_attributes(void)
{
    static const struct { char key; unsigned bit; const char *label; } flags[4] = {
        { 'R', _A_RDONLY, "R  Read only" }, { 'H', _A_HIDDEN, "H  Hidden" },
        { 'S', _A_SYSTEM, "S  System" }, { 'A', _A_ARCH, "A  Archive" }
    };
    char path[PATH_LEN], n[13], s[40], when[20];
    fent far *e;
    unsigned attr, k;
    int i, h, day, mon, yr, hh, mm;

    if (P->n == 0)
        return;
    e = &P->list[P->cur];
    _fstrcpy(n, e->name);
    join(path, P->path, n);
    if (_dos_getfileattr(path, &attr) != 0)
        return;
    attr &= _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH;
    for (;;) {
        vbox(24, 8, 32, 10, "Attributes");
        vstr(26, 9, n, A_HEAD);
        for (i = 0; i < 4; i++) {
            sprintf(s, "[%c] %s", (attr & flags[i].bit) ? 'X' : ' ', flags[i].label);
            vstr(26, 10 + i, s, A_BOX);
        }
        vstr(26, 15, "T  Time and date", A_BOX);
        vstr(26, 16, "Return saves, Esc cancels", A_DIM);
        k = getkey();
        if (k == K_ESC) {
            redraw();
            return;
        }
        if (k == K_ENTER)
            break;
        for (i = 0; i < 4; i++)
            if (toupper(k & 0xFF) == flags[i].key)
                attr ^= flags[i].bit;
        if (toupper(k & 0xFF) == 'T' && !(e->attr & _A_SUBDIR)) {
            sprintf(when, "%02u-%02u-%04u %02u:%02u", e->date & 31, (e->date >> 5) & 15,
                    (e->date >> 9) + 1980, e->time >> 11, (e->time >> 5) & 63);
            if (ask_text("DD-MM-YYYY HH:MM", when, sizeof when)
                && sscanf(when, "%d-%d-%d %d:%d", &day, &mon, &yr, &hh, &mm) == 5
                && yr >= 1980 && mon >= 1 && mon <= 12 && day >= 1 && day <= 31
                && _dos_open(path, O_RDWR, &h) == 0) {
                _dos_setftime(h, ((yr - 1980) << 9) | (mon << 5) | day, (hh << 11) | (mm << 5));
                _dos_close(h);
            }
        }
    }
    if (_dos_setfileattr(path, attr) != 0) {
        redraw();
        message("Could not change attributes");
    }
    refresh();
    redraw();
}

static void tree_size(const char *path, unsigned long *bytes, unsigned long *files, unsigned long *dirs)
{
    struct find_t f;
    char pat[PATH_LEN], sub[PATH_LEN];

    join(pat, path, "*.*");
    if (strlen(pat) >= PATH_LEN - 14)
        return;
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH | _A_SUBDIR, &f) == 0)
        do {
            if (f.name[0] == '.')
                continue;
            if (f.attrib & _A_SUBDIR) {
                (*dirs)++;
                join(sub, path, f.name);
                tree_size(sub, bytes, files, dirs);
            } else {
                *bytes += f.size;
                (*files)++;
            }
        } while (_dos_findnext(&f) == 0);
}

static void run_tree_size(void)
{
    unsigned long bytes = 0, files = 0, dirs = 0;
    char v[20], s[70];
    tree_size(P->path, &bytes, &files, &dirs);
    grouped(bytes, v);
    sprintf(s, "%s bytes in %lu files, %lu directories below here", v, files, dirs);
    message(s);
    redraw();
}

/* ---- find ---- */

static char find_mask[13] = "*.*";
static int find_action;     /* 0 keep looking, 1 selected, 2 skip drive, 3 stop */
static char find_dir[PATH_LEN], find_name[13];

/* A DOS wildcard match, for names found while walking the tree. */
static int wild_part(const char *m, const char *n)
{
    for (; *m; m++) {
        if (*m == '*')
            return 1;
        if (*m != '?' && *m != *n)
            return 0;
        if (*n)
            n++;
    }
    return *n == 0;
}

static int wild_match(const char *mask, const char *name)
{
    char mb[13], nb[13], *me, *ne;
    strcpy(mb, mask);
    strcpy(nb, name);
    strupr(mb);
    me = strchr(mb, '.');
    ne = strchr(nb, '.');
    if (me != NULL) *me++ = 0;
    if (ne != NULL) *ne++ = 0;
    return wild_part(mb, nb) && wild_part(me != NULL ? me : "", ne != NULL ? ne : "");
}

static void find_walk(const char *path)
{
    struct find_t f;
    char pat[PATH_LEN], sub[PATH_LEN], s[100];
    unsigned k;

    join(pat, path, "*.*");
    if (strlen(pat) >= PATH_LEN - 14 || key_escape()) {
        if (key_escape())
            find_action = 3;
        return;
    }
    if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH | _A_SUBDIR, &f) != 0)
        return;
    do {
        if (f.name[0] == '.')
            continue;
        if (!(f.attrib & _A_SUBDIR) && wild_match(find_mask, f.name)) {
            join(sub, path, f.name);
            vbox(6, 10, 68, 4, "Found");
            sprintf(s, "%.62s", sub);
            vstr(8, 11, s, A_HEAD);
            vstr(8, 12, "Return select  Space skip drive  Esc stop  other key next", A_DIM);
            k = getkey();
            if (k == K_ENTER) {
                strcpy(find_dir, path);
                strcpy(find_name, f.name);
                find_action = 1;
            } else if (k == K_ESC) {
                find_action = 3;
            } else if ((k & 0xFF) == ' ') {
                find_action = 2;
            }
            if (find_action)
                return;
        }
        if (f.attrib & _A_SUBDIR) {
            join(sub, path, f.name);
            find_walk(sub);
            if (find_action)
                return;
        }
    } while (_dos_findnext(&f) == 0);
}

static void run_find(void)
{
    char root[4];
    int start = toupper((unsigned char)P->path[0]) - 'A', d, i;

    if (!ask_text("Find file", find_mask, sizeof find_mask) || find_mask[0] == 0) {
        redraw();
        return;
    }
    find_action = 0;
    /* the current drive first, then the fixed drives; floppies stay quiet */
    for (i = -1; i < 26 && find_action != 1 && find_action != 3; i++) {
        d = i < 0 ? start : i;
        if (i >= 0 && (d == start || d < 2 || !drive_ok[d]))
            continue;
        find_action = 0;
        sprintf(root, "%c:\\", 'A' + d);
        vfill(0, 24, COLS, 1, ' ', A_BAR);
        vstr(1, 24, "Searching ", A_BAR);
        vstr(11, 24, root, A_BAR);
        find_walk(root);
    }
    if (find_action == 1) {
        change_dir(P, find_dir);
        select_name(P, find_name);
        if (P->n > 0)
            P->list[P->cur].tag = 1;
        redraw();
    } else {
        redraw();
        if (find_action == 0 || find_action == 2)
            message("No more matches");
    }
}

/* ---- viewing ---- */

#define VIEW_MAX_LINES 8000

static void view_file(const char *path)
{
    FILE *f;
    long far *starts;
    unsigned lines = 0, top = 0, k;
    int c, y, x;
    long at = 0;
    char head[80], line[190];
    unsigned most = VIEW_MAX_LINES;
    int scrambled = cf.crypt_log && strlen(path) >= strlen(cf.log_file)
        && stricmp(path + strlen(path) - strlen(cf.log_file), cf.log_file) == 0;

    if (cf.viewer[0] && stricmp(cf.viewer, "@LIST") != 0) {
        char cmd[128];
        sprintf(cmd, "%s %s", cf.viewer, path);
        dos_run(cmd, 0);
        return;
    }
    f = fopen(path, "rb");
    if (f == NULL) {
        message("Cannot open the file");
        return;
    }
    while ((starts = (long far *)_fmalloc(most * sizeof(long))) == NULL && most > 250)
        most /= 2;              /* fewer lines on a machine with little memory left */
    if (starts == NULL) {
        fclose(f);
        message("Not enough memory to view");
        return;
    }
    starts[lines++] = 0;
    while ((c = fgetc(f)) != EOF && lines < most) {
        at++;
        if (c == '\n')
            starts[lines++] = at;
    }
    for (;;) {
        vfill(0, 0, COLS, 25, ' ', 0x07);
        for (y = 0; y < 24 && top + y < lines; y++) {
            clearerr(f);
            fseek(f, starts[top + y], SEEK_SET);
            x = 0;
            if (scrambled) {            /* our own log, kept from other eyes */
                line[0] = 0;
                fgets(line, sizeof line, f);
                line[strcspn(line, "\r\n")] = 0;
                if (line[0] == '~')
                    log_scramble(line + 1, 1);
                line[COLS] = 0;
                vstr(0, y, line + (line[0] == '~'), 0x07);
                continue;
            }
            while (x < COLS && (c = fgetc(f)) != EOF && c != '\n') {
                if (c == '\t') {
                    x = (x / 8 + 1) * 8;
                } else if (c != '\r') {
                    vput(x++, y, (unsigned char)c, 0x07);
                }
            }
        }
        sprintf(head, " %.50s  line %u of %u  Esc exit", path, top + 1, lines);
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
    }
    _ffree(starts);
    fclose(f);
}

/* ---- DOS commands ---- */

static void expand_command(const char *in, char *out, int size)
{
    char name[13];
    int o = 0;

    name[0] = 0;
    if (P->n > 0)
        _fstrcpy(name, P->list[P->cur].name);
    for (; *in && o < size - 1; in++) {
        if (*in == '!' && (in[1] == 'F' || in[1] == 'f')) {
            in++;
            o += sprintf(out + o, "%s", name);
        } else if (*in == '!' && (in[1] == 'D' || in[1] == 'd')) {
            in++;
            o += sprintf(out + o, "%s", P->path);
        } else if (*in == '!' && (in[1] == 'M' || in[1] == 'm')) {
            in++;   /* RETERM stays resident: there is no swapping to ask for */
        } else {
            out[o++] = *in;
        }
    }
    out[o] = 0;
}

/* Runs a command in the panel's directory, then comes back to where we were. */
static void run_dos(const char *command)
{
    char here[PATH_LEN];
    unsigned here_drive, n;

    _dos_getdrive(&here_drive);
    getcwd(here, sizeof here);
    _dos_setdrive(toupper((unsigned char)P->path[0]) - 'A' + 1, &n);
    chdir(P->path);
    dos_run(command, ui_scripted ? 0 : RUN_WAIT);
    _dos_setdrive(here_drive, &n);
    chdir(here);
    refresh();
    redraw();
}

static const char *editor(void)
{
    return conf_editor();
}

static void load_rules(void)
{
    FILE *f = fopen("TERMINAT.EXT", "r");
    char line[80], *sp;
    nrules = 0;
    if (f == NULL)
        return;
    while (nrules < MAX_EXT && fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        /* "txt:  edit !F", with the colon in position 4 */
        if (line[0] == '%' || strlen(line) < 5 || line[3] != ':')
            continue;
        line[3] = 0;
        sp = line + 4;
        while (*sp == ' ')
            sp++;
        strncpy(rules[nrules].ext, line, 3);
        rules[nrules].ext[3] = 0;
        strncpy(rules[nrules].cmd, sp, sizeof rules[0].cmd - 1);
        rules[nrules].cmd[sizeof rules[0].cmd - 1] = 0;
        nrules++;
    }
    fclose(f);
}

static void run_tagged_compare(void)
{
    char pat[PATH_LEN], n[13];
    unsigned k;
    int i, in_other, want_in;

    vbox(22, 10, 36, 3, NULL);
    vstr(24, 11, "Tag files I(n) or N(ot in) other", A_BOX);
    k = getkey();
    if (toupper(k & 0xFF) != 'I' && toupper(k & 0xFF) != 'N') {
        redraw();
        return;
    }
    want_in = toupper(k & 0xFF) == 'I';
    for (i = 0; i < P->n; i++) {
        fent far *e = &P->list[i];
        if (e->attr & _A_SUBDIR)
            continue;
        _fstrcpy(n, e->name);
        join(pat, O->path, n);
        in_other = file_exists(pat);
        e->tag = (unsigned char)(in_other == want_in);
    }
    redraw();
}

static void run_disk_info(void)
{
    struct diskfree_t df;
    union REGS r;
    char s[70], a[20], b[20];
    int d, y = 5;
    unsigned long unit;

    vbox(10, 3, 60, 19, "Disk information");
    for (d = 2; d < 26 && y < 20; d++) {
        if (!drive_ok[d])
            continue;
        r.x.ax = 0x4408;
        r.h.bl = (unsigned char)(d + 1);
        intdos(&r, &r);
        if (_dos_getdiskfree(d + 1, &df) != 0)
            continue;
        unit = (unsigned long)df.sectors_per_cluster * df.bytes_per_sector;
        grouped(unit * df.total_clusters, a);
        grouped(unit * df.avail_clusters, b);
        sprintf(s, "%c:  size %15s   free %15s", 'A' + d, a, b);
        vstr(13, y++, s, A_BOX);
    }
    vstr(13, 20, "Press any key", A_DIM);
    getkey();
    redraw();
}

static void go_parent(void)
{
    char path[PATH_LEN], child[13], *slash;

    strcpy(path, P->path);
    slash = strrchr(path, '\\');
    if (slash == NULL || strlen(path) <= 3)
        return;
    strncpy(child, slash + 1, 12);
    child[12] = 0;
    if (slash - path == 2)
        slash[1] = 0;
    else
        *slash = 0;
    change_dir(P, path);
    select_name(P, child);
}

static void quick_find(char letter)
{
    int i, start = P->cur;
    for (i = 1; i <= P->n; i++) {
        int at = (start + i) % P->n;
        if (P->list[at].name[0] == letter) {
            P->cur = at;
            return;
        }
    }
}

static void change_drive(int d)
{
    char path[PATH_LEN];
    struct diskfree_t df;
    if (!drive_ok[d] || _dos_getdiskfree(d + 1, &df) != 0) {
        message("Drive not ready");
        return;
    }
    current_dir(d, path);
    change_dir(P, path);
}

static void enter_or_make_path(void)
{
    char path[PATH_LEN], q[90];

    strcpy(path, P->path);
    if (!ask_text("Path", path, sizeof path) || path[0] == 0) {
        redraw();
        return;
    }
    if (!(path[0] && path[1] == ':')) {
        char rel[PATH_LEN];
        strcpy(rel, path);
        join(path, P->path, rel);
    }
    strupr(path);
    if (strlen(path) > 3 && path[strlen(path) - 1] == '\\')
        path[strlen(path) - 1] = 0;
    if (is_dir(path)) {
        change_dir(P, path);
    } else {
        sprintf(q, "Create %.50s?", path);
        redraw();
        if (confirm(q)) {
            if (mkdir(path) == 0)
                change_dir(P, path);
            else
                message("Could not create it");
        }
    }
    redraw();
}

static void init_panels(void)
{
    int i;
    char cwd[PATH_LEN];

    getcwd(cwd, sizeof cwd);
    strupr(cwd);
    scan_drives();
    if (panels[0].list == NULL)
        make_lists();
    for (i = 0; i < 2; i++) {
        if (panels[i].path[0] == 0) {
            strcpy(panels[i].path, cwd);
            strcpy(panels[i].mask, "*.*");
        }
    }
    if (cps == 0)
        cps = host_baud() / 10;
    if (cps == 0)
        cps = 1920;
    load_rules();
}

static int handle_command(unsigned k)
{
    int c = toupper(k & 0xFF), i;
    unsigned scan = k >> 8;
    char path[PATH_LEN], n[13], cmd[120];
    unsigned count;
    unsigned long bytes;

    switch (k) {
    case K_ESC: return 1;
    case K_UP:   if (P->cur > 0) P->cur--; return 0;
    case K_DOWN: if (P->cur + 1 < P->n) P->cur++; return 0;
    case K_PGUP: P->cur = P->cur > LIST_ROWS ? P->cur - LIST_ROWS : 0; return 0;
    case K_PGDN:
        P->cur = P->cur + LIST_ROWS < P->n ? P->cur + LIST_ROWS : (P->n > 0 ? P->n - 1 : 0);
        return 0;
    case K_HOME: P->cur = 0; return 0;
    case K_END:  P->cur = P->n > 0 ? P->n - 1 : 0; return 0;
    case K_LEFT: go_parent(); return 0;
    case K_RIGHT:
        if (P->n > 0 && (P->list[P->cur].attr & _A_SUBDIR)) {
            _fstrcpy(n, P->list[P->cur].name);
            join(path, P->path, n);
            change_dir(P, path);
        }
        return 0;
    case K_TAB:
        active = !active;
        return 0;
    case K_DEL: run_delete(); return 0;
    case K_ENTER:
        if (picking) {
            unsigned tagged;
            unsigned long size;
            selection(P, &tagged, &size);
            if (tagged == 0 && P->n > 0 && (P->list[P->cur].attr & _A_SUBDIR))
                return handle_command(K_RIGHT);     /* nothing to send yet */
            return 2;
        }
        if (P->n > 0 && !(P->list[P->cur].attr & _A_SUBDIR)) {
            const extrule *r = rule_for(P->list[P->cur].name);
            if (r != NULL) {
                expand_command(r->cmd, cmd, sizeof cmd);
                run_dos(cmd);
            }
        }
        return 0;
    }
    /* Alt-letter jumps to the next name starting with that letter */
    if ((k & 0xFF) == 0) {
        static const char row1[] = "QWERTYUIOP", row2[] = "ASDFGHJKL", row3[] = "ZXCVBNM";
        if (scan >= 0x10 && scan <= 0x19)
            quick_find(row1[scan - 0x10]);
        else if (scan >= 0x1E && scan <= 0x26)
            quick_find(row2[scan - 0x1E]);
        else if (scan >= 0x2C && scan <= 0x32)
            quick_find(row3[scan - 0x2C]);
        return 0;
    }
    /* Ctrl-letter changes drive */
    if ((k & 0xFF) >= 1 && (k & 0xFF) <= 26) {
        change_drive((k & 0xFF) - 1);
        return 0;
    }
    if (c >= '0' && c <= '9') {
        i = c - '0';
        if (i < nhistory) {
            strcpy(path, history[i]);
            change_dir(P, path);
        }
        return 0;
    }
    switch (c) {
    case '.': scan_drives(); refresh(); break;
    case '\\':
        sprintf(path, "%c:\\", P->path[0]);
        change_dir(P, path);
        break;
    case '+':
    case '-':
    case '*':
        for (i = 0; i < P->n; i++) {
            fent far *e = &P->list[i];
            if (e->attr & _A_SUBDIR)
                continue;
            e->tag = c == '+' ? 1 : (c == '-' ? 0 : !e->tag);
        }
        break;
    case ' ':
        if (P->n > 0 && !(P->list[P->cur].attr & _A_SUBDIR)) {
            P->list[P->cur].tag = !P->list[P->cur].tag;
            if (P->cur + 1 < P->n)
                P->cur++;
        }
        break;
    case 'A': run_attributes(); break;
    case 'B': change_dir(P, O->path); break;
    case 'C': run_copy(0); break;
    case 'D': run_delete(); break;
    case 'E':
        if (P->n > 0) {
            _fstrcpy(n, P->list[P->cur].name);
            sprintf(cmd, "%s %s", editor(), n);
            run_dos(cmd);
        }
        break;
    case 'F': run_find(); break;
    case 'I': run_disk_info(); break;
    case 'J':
        { const char *shell = getenv("COMSPEC");
          run_dos(shell != NULL ? shell : "COMMAND.COM"); }
        break;
    case 'K':
        if (ask_text("Mask", P->mask, sizeof P->mask)) {
            if (P->mask[0] == 0)
                strcpy(P->mask, "*.*");
            strupr(P->mask);
            P->cur = P->top = 0;
            read_panel(P);
        }
        break;
    case 'M': run_copy(1); break;
    case 'N':
        if (P->n > 0) {
            _fstrcpy(n, P->list[P->cur].name);
            uart_puts(n);
            uart_putc(' ');
        }
        break;
    case 'O':
        path[0] = 0;
        if (ask_text("DOS command", path, sizeof path) && path[0]) {
            expand_command(path, cmd, sizeof cmd);
            run_dos(cmd);
        }
        break;
    case 'P': enter_or_make_path(); break;
    case 'Q': quiet = !quiet; break;
    case 'R': run_rename(); break;
    case 'S':
        P->sort = (P->sort + 1) % SORT_COUNT;
        refresh();
        break;
    case 'T':
        sprintf(path, "%lu", cps);
        if (ask_text("CPS estimate", path, 8) && atol(path) > 0)
            cps = (unsigned long)atol(path);
        break;
    case 'U': run_tagged_compare(); break;
    case 'V':
        if (P->n > 0 && !(P->list[P->cur].attr & _A_SUBDIR)) {
            _fstrcpy(n, P->list[P->cur].name);
            join(path, P->path, n);
            view_file(path);
        }
        break;
    case 'W': two_windows = !two_windows; break;
    case 'X':
        sprintf(cmd, "%s TERMINAT.EXT", editor());
        dos_run(cmd, 0);
        load_rules();
        break;
    case 'Z': run_tree_size(); break;
    }
    selection(P, &count, &bytes);
    return 0;
}

static int main_loop(void)
{
    int rc;
    unsigned k;

    copy_buf = (unsigned char far *)_fmalloc(COPY_BUF);
    if (copy_buf == NULL) {
        note("Not enough memory for the file manager");
        return 1;
    }
    init_panels();
    if (panels[0].list == NULL || panels[1].list == NULL) {
        note("Not enough memory for the file manager");
        _ffree(copy_buf);
        return 1;
    }
    read_panel(&panels[0]);
    read_panel(&panels[1]);
    remember_path(panels[0].path);
    open_modal();
    ui_idle = idle_shift;
    ui_topic = "FILEMANA";
    for (;;) {
        redraw();
        k = getkey();
        rc = handle_command(k);
        if (rc)
            break;
    }
    ui_idle = NULL;
    showing_history = 0;
    close_modal();
    _ffree(copy_buf);
    return rc;
}

/* The memory goes back to DOS: scrollback and the DOS shell need it. */
static void drop_lists(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (panels[i].list != NULL)
            _ffree(panels[i].list);
        panels[i].list = NULL;
        panels[i].n = 0;
    }
    _heapmin();
}

void fm_run(void)
{
    picking = 0;
    main_loop();
    drop_lists();
}

int fm_pick(char picks[][FM_PATH_LEN])
{
    int i, n = 0;
    unsigned count;
    unsigned long bytes;
    char name[13];

    picking = 1;
    i = main_loop();
    picking = 0;
    if (i != 2 || P->n == 0) {
        drop_lists();
        return 0;
    }
    selection(P, &count, &bytes);
    for (i = 0; i < P->n && n < FM_MAX_PICKS; i++) {
        fent far *e = &P->list[i];
        if (e->attr & _A_SUBDIR)
            continue;
        if (count > 0 ? e->tag : i == P->cur) {
            _fstrcpy(name, e->name);
            join(picks[n], P->path, name);
            n++;
        }
    }
    drop_lists();
    return n;
}
