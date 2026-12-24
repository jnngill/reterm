/* DOS file calls on Windows. RETERM keeps names in 13 bytes, so a longer name appears
 * under its short name, or where the drive has none, under one made from a checksum of
 * the long name, such as LONG~A3F.TXT. The calls below
 * understand these again. */
#include <windows.h>
#include <ctype.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <direct.h>
#include "compat/dos.h"
#include "win.h"

#define FINDS 64
#define LONGEST 1024

static struct { HANDLE h; unsigned attr, id; } finds[FINDS];
static unsigned find_no;

/* ---- names ---- */

static int is_short(const char *s)
{
    const char *dot = strchr(s, '.');
    int n = (int)strlen(s), base = dot != NULL ? (int)(dot - s) : n;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0)
        return 1;
    return n <= 12 && base >= 1 && base <= 8 && n - base <= 4 && (dot == NULL || strchr(dot + 1, '.') == NULL)
        && strpbrk(s, " +,;=[]") == NULL;
}

static void alias_of(const char *name, char *out)
{
    unsigned h = 2166136261u;
    const char *p, *dot = strrchr(name, '.');
    int n = 0, k;
    for (p = name; *p; p++)
        h = (h ^ (unsigned char)toupper((unsigned char)*p)) * 16777619u;
    h ^= h >> 15;
    for (p = name; *p && p != dot && n < 4; p++)
        if (isalnum((unsigned char)*p))
            out[n++] = (char)toupper((unsigned char)*p);
    n += sprintf(out + n, "~%03X", h & 0xFFF);
    if (dot != NULL && dot[1]) {
        out[n++] = '.';
        for (p = dot + 1, k = 0; *p && k < 3; p++)
            if (isalnum((unsigned char)*p)) {
                out[n++] = (char)toupper((unsigned char)*p);
                k++;
            }
    }
    out[n] = 0;
}

static void dos_name(const WIN32_FIND_DATAA *d, char *out)
{
    if (is_short(d->cFileName))
        strcpy(out, d->cFileName);
    else if (d->cAlternateFileName[0] && strlen(d->cAlternateFileName) <= 12)
        strcpy(out, d->cAlternateFileName);
    else
        alias_of(d->cFileName, out);
    CharUpperA(out);
}

/* Puts the long names back where a part of the path is one of our aliases. */
static const char *real(const char *path)
{
    static __thread char ring[4][LONGEST];
    static __thread int at;
    char *out, part[LONGEST], *slash;
    const char *p, *e;
    if (strchr(path, '~') == NULL || strlen(path) >= 260 || GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
        return path;
    out = ring[at++ & 3];
    out[0] = 0;
    for (p = path; ; p = e + 1) {
        int n = (int)strcspn(p, "\\/");
        e = p + n;
        slash = out + strlen(out);
        if (strlen(out) + n + 2 >= LONGEST)
            return path;
        sprintf(slash, "%.*s", n, p);
        if (n > 4 && memchr(p, '~', n) != NULL && GetFileAttributesA(out) == INVALID_FILE_ATTRIBUTES) {
            WIN32_FIND_DATAA d;
            HANDLE h;
            char a[16];
            snprintf(part, sizeof part, "%.*s*", (int)(slash - out), out);
            h = FindFirstFileA(part, &d);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    alias_of(d.cFileName, a);
                    if (!is_short(d.cFileName) && (int)strlen(a) == n && _strnicmp(a, p, n) == 0
                        && (slash - out) + strlen(d.cFileName) + 2 < LONGEST) {
                        strcpy(slash, d.cFileName);
                        break;
                    }
                } while (FindNextFileA(h, &d));
                FindClose(h);
            }
        }
        if (*e == 0)
            return out;
        strcat(out, "\\");
    }
}

/* ---- the C library's calls ---- */

FILE *win_fopen(const char *name, const char *mode) { return fopen(real(name), mode); }
int win_remove(const char *name) { return remove(real(name)); }
int win_rename(const char *from, const char *to) { return rename(real(from), to); }
int win_mkdir(const char *name) { return _mkdir(name); }
int win_rmdir(const char *name) { return _rmdir(real(name)); }
int win_chdir(const char *name) { return _chdir(real(name)); }
int win_access(const char *name, int mode) { return _access(real(name), mode); }

/* A path in at most size - 1 characters, with short names where that helps. */
static int fit(const char *full, char *out, int size)
{
    char s[LONGEST];
    DWORD n;
    if ((int)strlen(full) < size) {
        strcpy(out, full);
        return 1;
    }
    n = GetShortPathNameA(full, s, sizeof s);
    if (n == 0 || n >= sizeof s || (int)n >= size)
        return 0;
    strcpy(out, s);
    return 1;
}

char *win_getcwd(char *out, int size)
{
    char s[LONGEST];
    DWORD n = GetCurrentDirectoryA(sizeof s, s);
    return n > 0 && n < sizeof s && fit(s, out, size) ? out : NULL;
}

int win_truename(const char *path, char *out, int size)
{
    char s[LONGEST];
    DWORD n = GetFullPathNameA(real(path), sizeof s, s, NULL);
    if (n > 3 && n < sizeof s && s[n - 1] == '\\')
        s[n - 1] = 0;
    return n > 0 && n < sizeof s && fit(s, out, size);
}

void win_drive_dir(int drive, char *out, int size)
{
    char s[LONGEST], d[4] = "A:";
    DWORD n;
    d[0] = (char)('A' + drive);
    n = GetFullPathNameA(d, sizeof s, s, NULL);
    if (n == 0 || n >= sizeof s || !fit(s, out, size))
        sprintf(out, "%c:\\", 'A' + drive);
}

/* ---- the DOS calls ---- */

static void dos_time(const FILETIME *t, unsigned short *date, unsigned short *time)
{
    FILETIME here;
    WORD d = 0x21, m = 0;
    if (FileTimeToLocalFileTime(t, &here))
        FileTimeToDosDateTime(&here, &d, &m);
    *date = d;
    *time = m;
}

static unsigned found(struct find_t *f, WIN32_FIND_DATAA *d, unsigned slot)
{
    for (;;) {
        unsigned a = d->dwFileAttributes & 0x37;
        /* as DOS does it: these kinds only when they are asked for */
        if (!(a & ~finds[slot].attr & (_A_SUBDIR | _A_HIDDEN | _A_SYSTEM))) {
            f->attrib = (char)a;
            dos_time(&d->ftLastWriteTime, &f->wr_date, &f->wr_time);
            f->size = d->nFileSizeHigh ? 0xFFFFFFFFUL : d->nFileSizeLow;
            dos_name(d, f->name);
            return 0;
        }
        if (!FindNextFileA(finds[slot].h, d)) {
            FindClose(finds[slot].h);
            finds[slot].h = NULL;
            return 18;                  /* no more files */
        }
    }
}

unsigned _dos_findfirst(const char *pattern, unsigned attr, struct find_t *f)
{
    WIN32_FIND_DATAA d;
    unsigned slot = find_no++ % FINDS;
    HANDLE h;
    if (attr & _A_VOLID && !(attr & _A_SUBDIR))
        return 18;
    h = FindFirstFileA(real(pattern), &d);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_PATH_NOT_FOUND ? 3 : 18;
    if (finds[slot].h != NULL)          /* searches that nobody finished */
        FindClose(finds[slot].h);
    finds[slot].h = h;
    finds[slot].attr = attr;
    finds[slot].id = find_no;
    memcpy(f->reserved, &slot, sizeof slot);
    memcpy(f->reserved + 4, &find_no, sizeof find_no);
    return found(f, &d, slot);
}

unsigned _dos_findnext(struct find_t *f)
{
    WIN32_FIND_DATAA d;
    unsigned slot, id;
    memcpy(&slot, f->reserved, sizeof slot);
    memcpy(&id, f->reserved + 4, sizeof id);
    if (slot >= FINDS || finds[slot].id != id || finds[slot].h == NULL)
        return 18;
    if (!FindNextFileA(finds[slot].h, &d)) {
        FindClose(finds[slot].h);
        finds[slot].h = NULL;
        return 18;
    }
    return found(f, &d, slot);
}

void _dos_getdate(struct dosdate_t *d)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    d->day = (unsigned char)t.wDay;
    d->month = (unsigned char)t.wMonth;
    d->year = t.wYear;
    d->dayofweek = (unsigned char)t.wDayOfWeek;
}

void _dos_gettime(struct dostime_t *d)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    d->hour = (unsigned char)t.wHour;
    d->minute = (unsigned char)t.wMinute;
    d->second = (unsigned char)t.wSecond;
    d->hsecond = (unsigned char)(t.wMilliseconds / 10);
}

/* A script does not set the clock of a whole computer. */
unsigned _dos_setdate(struct dosdate_t *d) { (void)d; return 5; }
unsigned _dos_settime(struct dostime_t *t) { (void)t; return 5; }

/* Sizes in units of 32 KB up to 2 GB, as DOS would show a larger drive. */
unsigned _dos_getdiskfree(unsigned drive, struct diskfree_t *d)
{
    char root[4] = "A:\\";
    ULARGE_INTEGER avail, total;
    root[0] = (char)('A' + drive - 1);
    if (!GetDiskFreeSpaceExA(drive ? root : NULL, &avail, &total, NULL))
        return 15;
    d->sectors_per_cluster = 64;
    d->bytes_per_sector = 512;
    d->total_clusters = total.QuadPart >> 15 > 0xFFFF ? 0xFFFF : (unsigned)(total.QuadPart >> 15);
    d->avail_clusters = avail.QuadPart >> 15 > 0xFFFF ? 0xFFFF : (unsigned)(avail.QuadPart >> 15);
    return 0;
}

void _dos_getdrive(unsigned *drive) { *drive = (unsigned)_getdrive(); }
void _dos_setdrive(unsigned drive, unsigned *total)
{
    _chdrive((int)drive);
    *total = 26;
}

unsigned _dos_getfileattr(const char *path, unsigned *attr)
{
    DWORD a = GetFileAttributesA(real(path));
    if (a == INVALID_FILE_ATTRIBUTES)
        return 2;
    *attr = a & 0x37;
    return 0;
}

unsigned _dos_setfileattr(const char *path, unsigned attr)
{
    return SetFileAttributesA(real(path), attr & 0x27 ? attr & 0x27 : FILE_ATTRIBUTE_NORMAL) ? 0 : 5;
}

unsigned _dos_getftime(int h, unsigned *date, unsigned *time)
{
    FILETIME t;
    unsigned short d, m;
    if (!GetFileTime((HANDLE)_get_osfhandle(h), NULL, NULL, &t))
        return 6;
    dos_time(&t, &d, &m);
    *date = d;
    *time = m;
    return 0;
}

unsigned _dos_setftime(int h, unsigned date, unsigned time)
{
    FILETIME here, t;
    if (!DosDateTimeToFileTime((WORD)date, (WORD)time, &here) || !LocalFileTimeToFileTime(&here, &t))
        return 13;
    return SetFileTime((HANDLE)_get_osfhandle(h), NULL, NULL, &t) ? 0 : 5;
}

/* "The largest free block": as much as the old formats can say. */
unsigned _dos_allocmem(unsigned paras, unsigned *seg)
{
    (void)paras;
    *seg = 0xA000 - 0x1000;
    return 8;
}

unsigned _dos_open(const char *path, unsigned mode, int *h)
{
    *h = _open(real(path), (int)(mode & 3) | _O_BINARY);
    return *h < 0 ? 2 : 0;
}

unsigned _dos_creat(const char *path, unsigned attr, int *h)
{
    (void)attr;
    *h = _open(real(path), _O_CREAT | _O_TRUNC | _O_RDWR | _O_BINARY, _S_IREAD | _S_IWRITE);
    return *h < 0 ? 5 : 0;
}

unsigned _dos_close(int h) { return _close(h) ? 6 : 0; }

unsigned _dos_read(int h, void *buf, unsigned n, unsigned *got)
{
    int k = _read(h, buf, n);
    *got = k < 0 ? 0 : (unsigned)k;
    return k < 0 ? 5 : 0;
}

unsigned _dos_write(int h, const void *buf, unsigned n, unsigned *put)
{
    int k = _write(h, buf, n);
    *put = k < 0 ? 0 : (unsigned)k;
    return k < 0 ? 5 : 0;
}
