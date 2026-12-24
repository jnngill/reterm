/* The machine RETERM runs on: a window that shows text memory as a VGA would, the
 * keyboard as INT 16h reports it, the clock, the mouse, the speaker, and as much of the
 * BIOS as the program calls. RETERM itself runs on a thread of its own. */
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <bcrypt.h>
#include <process.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compat/i86.h"
#include "win.h"

int reterm_main(int argc, char **argv);
void leave(int code);
extern int in_modal;
extern char connected_to[31];

#define COLS 80
#define BIOS_ROWS 0x84

static unsigned char bios[65536 + 8], text[65536 + 8], gfx[65536 + 8], nothing[65536 + 8];
static unsigned char font8x16[4096 + 8];
static HWND window;
static HANDLE wake;
static int headless, gfx_mode, bright_bg, cur_x, cur_y, cur_on = 1, cur_top = 6, cur_bottom = 7;
static unsigned char dac[64][3];
static volatile int closing;
int win_osmajor = 5;
int win_run_waits;

int win_headless(void) { return headless; }

/* ---- memory and clock ---- */

static unsigned long ticks_now(void)
{
    static LARGE_INTEGER hz, began;
    static double first;
    LARGE_INTEGER now;
    double t;
    if (hz.QuadPart == 0) {
        SYSTEMTIME s;
        QueryPerformanceFrequency(&hz);
        QueryPerformanceCounter(&began);
        GetLocalTime(&s);
        first = (s.wHour * 3600.0 + s.wMinute * 60.0 + s.wSecond + s.wMilliseconds / 1000.0) * 18.2065;
    }
    QueryPerformanceCounter(&now);
    t = first + (double)(now.QuadPart - began.QuadPart) / hz.QuadPart * 18.2065;
    return (unsigned long)((unsigned long long)t % 1573040ULL);
}

void *win_mem(unsigned seg, unsigned off)
{
    off &= 0xFFFF;
    switch (seg) {
    case 0x40:
        if (off >= 0x69 && off <= 0x6F)
            *(volatile unsigned long *)(bios + 0x6C) = ticks_now();
        return bios + off;
    case 0xB800: return text + off;
    case 0xA000: return gfx + off;
    case 0xF100: return font8x16 + off % 4096;
    }
    return nothing + off;
}

void win_wake(void) { SetEvent(wake); }
void win_idle(int ms) { WaitForSingleObject(wake, ms); }

unsigned win_inp(unsigned port)
{
    unsigned char b = 0xFF;
    if (port == 0x40)                   /* the timer chip, read for something random */
        BCryptGenRandom(NULL, &b, 1, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return b;
}

/* ---- keyboard ---- */

#define KEYS 4096
static unsigned short keys[KEYS];
static unsigned key_head, key_n;
static CRITICAL_SECTION key_cs;

static void key_put(unsigned k)
{
    EnterCriticalSection(&key_cs);
    if (key_n < KEYS)
        keys[(key_head + key_n++) % KEYS] = (unsigned short)k;
    LeaveCriticalSection(&key_cs);
    win_wake();
}

unsigned _bios_keybrd(unsigned what)
{
    static int empty;
    unsigned k = 0;
    if (closing == 1) {
        closing = 2;
        leave(0);
    }
    if ((what & 15) == 2)
        return bios[0x17];
    for (;;) {
        EnterCriticalSection(&key_cs);
        if (key_n > 0) {
            k = keys[key_head];
            if ((what & 15) == 0) {
                key_head = (key_head + 1) % KEYS;
                key_n--;
            }
        }
        LeaveCriticalSection(&key_cs);
        if (k != 0) {
            empty = 0;
            return k;
        }
        if ((what & 15) == 1) {
            if (++empty > 8)
                win_idle(1);
            return 0;
        }
        win_idle(50);
        if (closing == 1) {
            closing = 2;
            leave(0);
        }
    }
}

/* Letters and digits by what is printed on the key, whatever the layout. */
static int scan_of(WPARAM vk)
{
    static const char rows[] = "QWERTYUIOP\0\0\0\0ASDFGHJKL\0\0\0\0\0ZXCVBNM";
    int i;
    for (i = 0; i < (int)sizeof rows; i++)
        if (rows[i] && rows[i] == (char)vk)
            return 0x10 + i;
    return 0;
}

static void shift_state(void)
{
    bios[0x17] = (unsigned char)((GetKeyState(VK_RSHIFT) < 0 ? 1 : 0) | (GetKeyState(VK_LSHIFT) < 0 ? 2 : 0)
        | (GetKeyState(VK_CONTROL) < 0 ? 4 : 0) | (GetKeyState(VK_LMENU) < 0 ? 8 : 0)
        | (GetKeyState(VK_SCROLL) & 1 ? 0x10 : 0) | (GetKeyState(VK_NUMLOCK) & 1 ? 0x20 : 0)
        | (GetKeyState(VK_CAPITAL) & 1 ? 0x40 : 0));
}

/* The BIOS code of a key that makes no character; 0 leaves it to WM_CHAR. */
static unsigned special(WPARAM vk, int ext)
{
    int shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_LMENU) < 0;
    static const struct { int vk; unsigned char plain, ctrl, alt; } pad[] = {
        { VK_UP, 0x48, 0x8D, 0x98 }, { VK_DOWN, 0x50, 0x91, 0xA0 }, { VK_LEFT, 0x4B, 0x73, 0x9B },
        { VK_RIGHT, 0x4D, 0x74, 0x9D }, { VK_HOME, 0x47, 0x77, 0x97 }, { VK_END, 0x4F, 0x75, 0x9F },
        { VK_PRIOR, 0x49, 0x84, 0x99 }, { VK_NEXT, 0x51, 0x76, 0xA1 }, { VK_INSERT, 0x52, 0x92, 0xA2 },
        { VK_DELETE, 0x53, 0x93, 0xA3 }, { VK_CLEAR, 0x4C, 0x8F, 0 }
    };
    int i;
    (void)ext;
    if (GetKeyState(VK_RMENU) < 0 && ctrl)      /* AltGr */
        return 0;
    if (GetKeyState(VK_RMENU) < 0)
        alt = 1;
    if (vk >= VK_F1 && vk <= VK_F10)
        return (unsigned)(vk - VK_F1 + (alt ? 0x68 : ctrl ? 0x5E : shift ? 0x54 : 0x3B)) << 8;
    if (vk == VK_F11 || vk == VK_F12)
        return (unsigned)(vk - VK_F11 + (alt ? 0x8B : ctrl ? 0x89 : shift ? 0x87 : 0x85)) << 8;
    for (i = 0; i < (int)(sizeof pad / sizeof pad[0]); i++)
        if (pad[i].vk == (int)vk)
            return (unsigned)(alt ? pad[i].alt : ctrl ? pad[i].ctrl : pad[i].plain) << 8;
    if (vk == VK_TAB)
        return alt ? 0 : ctrl ? 0x9400 : shift ? 0x0F00 : 0x0F09;
    if (vk == VK_ESCAPE)
        return alt ? 0x0100 : 0x011B;
    if (vk == VK_BACK)
        return alt ? 0x0E00 : ctrl ? 0x0E7F : 0x0E08;
    if (vk == VK_RETURN)
        return alt ? 0x1C00 : ctrl ? 0x1C0A : 0x1C0D;
    if (alt) {
        if (vk >= '1' && vk <= '9')
            return (unsigned)(vk - '1' + 0x78) << 8;
        if (vk == '0')
            return 0x8100;
        if (vk == VK_OEM_MINUS)
            return 0x8200;
        if (vk == VK_OEM_PLUS)
            return 0x8300;
        return (unsigned)scan_of(vk) << 8;
    }
    if (ctrl && vk == '2')
        return 0x0300;
    if (ctrl && vk == '6')
        return 0x071E;
    if (ctrl && vk == VK_OEM_MINUS)
        return 0x0C1F;
    return 0;
}

static unsigned char to_cp437(WCHAR w)
{
    char c = 0;
    BOOL bad = FALSE;
    if (w < 128)
        return (unsigned char)w;
    return WideCharToMultiByte(437, 0, &w, 1, &c, 1, NULL, &bad) == 1 && !bad ? (unsigned char)c : 0;
}

/* ---- sound: one voice, as from the speaker of a PC ---- */

static HWAVEOUT wave;
static WAVEHDR tone;
static short samples[44100 / 4];

void nosound(void)
{
    if (wave != NULL)
        waveOutReset(wave);
}

void sound(unsigned hz)
{
    WAVEFORMATEX f = { WAVE_FORMAT_PCM, 1, 44100, 88200, 2, 16, 0 };
    int i, n, waves;
    if (headless || hz < 20 || hz > 15000)
        return;
    if (wave == NULL && waveOutOpen(&wave, WAVE_MAPPER, &f, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        wave = NULL;
        return;
    }
    waveOutReset(wave);
    if (tone.dwFlags & WHDR_PREPARED)
        waveOutUnprepareHeader(wave, &tone, sizeof tone);
    waves = hz / 10 + 1;                /* whole waves, so that the loop has no click */
    n = (int)((long long)waves * 44100 / hz);
    if (n > (int)(sizeof samples / 2))
        n = (int)(sizeof samples / 2);
    for (i = 0; i < n; i++)
        samples[i] = (long long)i * waves * 2 / n & 1 ? -2500 : 2500;
    memset(&tone, 0, sizeof tone);
    tone.lpData = (char *)samples;
    tone.dwBufferLength = n * 2;
    waveOutPrepareHeader(wave, &tone, sizeof tone);
    tone.dwFlags |= WHDR_BEGINLOOP | WHDR_ENDLOOP;
    tone.dwLoops = 0xFFFFFFFF;
    waveOutWrite(wave, &tone, sizeof tone);
}

void delay(unsigned ms) { Sleep(ms); }

/* ---- the mouse, for INT 33h ---- */

static volatile int mouse_x, mouse_y, mouse_down, press[2], moved_y, moved_x;

static void nobody(void) { }
win_vector _dos_getvect(int n) { return n == 0x33 ? nobody : NULL; }

static void int33(union REGS *r)
{
    int b;
    switch (r->x.ax) {
    case 0: r->x.ax = 0xFFFF; r->x.bx = 2; press[0] = press[1] = 0; moved_x = moved_y = 0; break;
    case 3: r->x.bx = (unsigned short)mouse_down; r->x.cx = (unsigned short)(mouse_x * 8); r->x.dx = (unsigned short)(mouse_y * 8); break;
    case 5:
        b = r->x.bx & 1;
        r->x.ax = (unsigned short)mouse_down;
        r->x.bx = (unsigned short)press[b];
        r->x.cx = (unsigned short)(mouse_x * 8);
        r->x.dx = (unsigned short)(mouse_y * 8);
        press[b] = 0;
        break;
    case 0x0B: r->x.cx = (unsigned short)moved_x; r->x.dx = (unsigned short)moved_y; moved_x = moved_y = 0; break;
    }
}

/* ---- the BIOS ---- */

static void colours(void)
{
    int i, c;
    for (i = 0; i < 64; i++)
        for (c = 0; c < 3; c++)
            dac[i][c] = (unsigned char)(((i >> (2 - c)) & 1 ? 42 : 0) + ((i >> (5 - c)) & 1 ? 21 : 0));
}

static int reg_of(int i) { return i == 6 ? 0x14 : i < 8 ? i : 0x30 + i; }

static void clear_text(void)
{
    int i;
    for (i = 0; i < COLS * 60; i++)
        ((unsigned short *)text)[i] = 0x0720;
}

static void int10(union REGS *r)
{
    int i;
    unsigned short *cells = (unsigned short *)text;
    switch (r->h.ah) {
    case 0:
        gfx_mode = r->h.al == 0x12;
        memset(gfx, 0, 65536);
        clear_text();
        colours();
        bright_bg = 0;
        bios[0x49] = r->h.al;
        bios[BIOS_ROWS] = 24;
        cur_x = cur_y = 0;
        break;
    case 1: cur_on = !(r->h.ch & 0x20) && (r->h.ch & 31) <= (r->h.cl & 31); cur_top = r->h.ch & 31; cur_bottom = r->h.cl & 31; break;
    case 2: cur_x = r->h.dl; cur_y = r->h.dh; break;
    case 3: r->h.dl = (unsigned char)cur_x; r->h.dh = (unsigned char)cur_y; r->x.cx = (unsigned short)(cur_top << 8 | cur_bottom); break;
    case 8: i = cur_y * COLS + cur_x; r->x.ax = i < COLS * 60 ? cells[i] : 0; break;
    case 9:
        for (i = 0; i < r->x.cx && cur_y * COLS + cur_x + i < COLS * 60; i++)
            cells[cur_y * COLS + cur_x + i] = (unsigned short)(r->h.bl << 8 | r->h.al);
        break;
    case 0x0E:
        if (r->h.al == 7 && !headless)
            MessageBeep(MB_OK);
        break;
    case 0x0F: r->h.al = 3; r->h.ah = COLS; r->h.bh = 0; break;
    case 0x10:
        if (r->h.al == 0x10) {
            i = r->x.bx & 63;
            dac[i][0] = r->h.dh & 63; dac[i][1] = r->h.ch & 63; dac[i][2] = r->h.cl & 63;
        } else if (r->h.al == 0x15) {
            i = r->x.bx & 63;
            r->h.dh = dac[i][0]; r->h.ch = dac[i][1]; r->h.cl = dac[i][2];
        } else if (r->h.al == 3) {
            bright_bg = r->h.bl == 0;
        }
        break;
    case 0x11:
        if (r->h.al == 0x12)
            bios[BIOS_ROWS] = 49;
        break;
    case 0x12:
        if (r->h.bl == 0x10)
            r->h.bl = 3;
        break;
    case 0x1A: r->h.al = 0x1A; r->h.bl = 8; break;
    }
}

int int86x(int n, union REGS *in, union REGS *out, struct SREGS *s)
{
    union REGS r = *in;
    (void)s;
    r.x.cflag = 1;
    if (n == 0x10) {
        int10(&r);
        r.x.cflag = 0;
    } else if (n == 0x33) {
        int33(&r);
        r.x.cflag = 0;
    } else if (n == 0x21 && r.x.ax == 0x4408) {
        r.x.cflag = 0;
        if (r.h.bl > 0 && !(GetLogicalDrives() & 1u << (r.h.bl - 1))) {
            r.x.cflag = 1;
            r.x.ax = 15;
        }
    }
    *out = r;
    return out->x.ax;
}

int int86(int n, union REGS *in, union REGS *out) { return int86x(n, in, out, NULL); }
int intdos(union REGS *in, union REGS *out) { return int86x(0x21, in, out, NULL); }
int intdosx(union REGS *in, union REGS *out, struct SREGS *s) { return int86x(0x21, in, out, s); }

void intr(int n, union REGPACK *r)
{
    union REGS q;
    if (n != 0x10)
        return;
    if (r->w.ax == 0x1130) {
        r->w.es = 0xF100;
        r->w.bp = 0;
        r->w.cx = 16;
        return;
    }
    memset(&q, 0, sizeof q);
    q.x.ax = r->w.ax; q.x.bx = r->w.bx; q.x.cx = r->w.cx; q.x.dx = r->w.dx;
    int10(&q);
    r->w.ax = q.x.ax; r->w.bx = q.x.bx; r->w.cx = q.x.cx; r->w.dx = q.x.dx;
}

/* ---- other programs ---- */

int win_system(const char *command)
{
    char line[600], shell[MAX_PATH];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    DWORD code = 1, n = GetEnvironmentVariableA("COMSPEC", shell, sizeof shell);
    int wait = win_run_waits;
    win_run_waits = 0;
    if (n == 0 || n >= sizeof shell)
        strcpy(shell, "cmd.exe");
    if (command == NULL)
        snprintf(line, sizeof line, "\"%s\"", shell);
    else
        snprintf(line, sizeof line, "\"%s\" /S /C \"%s%s\"", shell, command, wait ? " & pause" : "");
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, headless ? CREATE_NO_WINDOW | CREATE_SUSPENDED : CREATE_NEW_CONSOLE,
                        NULL, NULL, &si, &pi))
        return -1;
    if (headless) {                     /* the drives of the test go along */
        typedef LONG (WINAPI *set_fn)(HANDLE, int, void *, ULONG);
        const char *s = getenv("RETERM_DRIVES");
        set_fn set = (set_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSetInformationProcess");
        HANDLE map = (HANDLE)(uintptr_t)(s != NULL ? _strtoui64(s, NULL, 10) : 0);
        if (map != NULL && set != NULL)
            set(pi.hProcess, 23, &map, sizeof map);
        ResumeThread(pi.hThread);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

/* ---- drawing ---- */

static HDC mem_dc;
static HBITMAP mem_bmp;
static HFONT font;
static int cell_w = 9, cell_h = 18, left, top, seen_rows, seen_gfx;
static unsigned seen[COLS * 60];
static WCHAR wide[256];
static int sel_on, sel_a, sel_b;

/* Which arms a line character has: left, right, up, down; 1 single, 2 double. */
static const char arms[][5] = {
    "0011", "1011", "2011", "1022", "1002", "2001", "2022", "0022", "2002", "2020", "1020", "2010", "1001",
    "0110", "1110", "1101", "0111", "1100", "1111", "0211", "0122", "0220", "0202", "2220", "2202", "0222",
    "2200", "2222", "2210", "1120", "2201", "1102", "0120", "0210", "0201", "0102", "1122", "2211", "1010", "0101"
};

static void bar(HDC dc, int x0, int y0, int x1, int y1, COLORREF c)
{
    RECT r;
    r.left = x0; r.top = y0; r.right = x1; r.bottom = y1;
    SetBkColor(dc, c);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, NULL, 0, NULL);
}

/* Where one of two parallel lines ends at the crossing. near is the arm on its own
 * side, away the one on the other side, on whether the line goes on beyond. */
static int meet(int near_, int away, int on, int c, int d)
{
    if (near_ == 2)
        return c - d;
    if (near_ == 1 || on)
        return c;
    return away == 2 ? c + d : c;
}

static void lines(HDC dc, int x, int y, const char *a, COLORREF c)
{
    int l = a[0] - '0', r = a[1] - '0', u = a[2] - '0', b = a[3] - '0';
    int t = cell_h / 16 > 0 ? cell_h / 16 : 1, d = cell_w / 6 > t ? cell_w / 6 : t + 1;
    int cx = (cell_w - t) / 2, cy = (cell_h - t) / 2, e;
#define H(x0, x1, yy) bar(dc, x + (x0), y + (yy), x + (x1), y + (yy) + t, c)
#define V(y0, y1, xx) bar(dc, x + (xx), y + (y0), x + (xx) + t, y + (y1), c)
    int vd = u == 2 || b == 2, hd = l == 2 || r == 2;
    if (l == 1) {
        e = !vd || r ? cx : u && b ? cx - d : cx + d;
        H(0, e + t, cy);
    } else if (l == 2) {
        H(0, meet(u, b, r, cx, d) + t, cy - d);
        H(0, meet(b, u, r, cx, d) + t, cy + d);
    }
    if (r == 1) {
        e = !vd || l ? cx : u && b ? cx + d : cx - d;
        H(e, cell_w, cy);
    } else if (r == 2) {
        H(2 * cx - meet(u, b, l, cx, d), cell_w, cy - d);
        H(2 * cx - meet(b, u, l, cx, d), cell_w, cy + d);
    }
    if (u == 1) {
        e = !hd || b ? cy : l && r ? cy - d : cy + d;
        V(0, e + t, cx);
    } else if (u == 2) {
        V(0, meet(l, r, b, cy, d) + t, cx - d);
        V(0, meet(r, l, b, cy, d) + t, cx + d);
    }
    if (b == 1) {
        e = !hd || u ? cy : l && r ? cy + d : cy - d;
        V(e, cell_h, cx);
    } else if (b == 2) {
        V(2 * cy - meet(l, r, u, cy, d), cell_h, cx - d);
        V(2 * cy - meet(r, l, u, cy, d), cell_h, cx + d);
    }
}

static COLORREF colour(int i)
{
    const unsigned char *p = dac[reg_of(i)];
    return RGB(p[0] * 255 / 63, p[1] * 255 / 63, p[2] * 255 / 63);
}

static COLORREF mix(COLORREF a, COLORREF b, int n)      /* n quarters of a */
{
    return RGB((GetRValue(a) * n + GetRValue(b) * (4 - n)) / 4, (GetGValue(a) * n + GetGValue(b) * (4 - n)) / 4,
               (GetBValue(a) * n + GetBValue(b) * (4 - n)) / 4);
}

static void draw_cell(HDC dc, int cx, int cy, unsigned v)
{
    int ch = v & 255, x = left + cx * cell_w, y = top + cy * cell_h;
    COLORREF fg = v >> 20 & 0xF ? 0 : 0, bg;
    RECT r;
    fg = colour(v >> 8 & 15);
    bg = colour(v >> 12 & 15);
    if (v & 1u << 17) {                 /* selected */
        COLORREF t = fg;
        fg = bg;
        bg = t;
    }
    r.left = x; r.top = y; r.right = x + cell_w; r.bottom = y + cell_h;
    if (v & 1u << 16)                   /* the dark half of blinking */
        fg = bg;
    if (ch >= 0xB0 && ch <= 0xB2) {
        bar(dc, r.left, r.top, r.right, r.bottom, mix(fg, bg, ch - 0xB0 + 1));
    } else if (ch >= 0xB3 && ch <= 0xDA) {
        bar(dc, r.left, r.top, r.right, r.bottom, bg);
        lines(dc, x, y, arms[ch - 0xB3], fg);
    } else if (ch >= 0xDB && ch <= 0xDF) {
        bar(dc, r.left, r.top, r.right, r.bottom, bg);
        if (ch == 0xDB)
            bar(dc, x, y, x + cell_w, y + cell_h, fg);
        else if (ch == 0xDC)
            bar(dc, x, y + cell_h / 2, x + cell_w, y + cell_h, fg);
        else if (ch == 0xDD)
            bar(dc, x, y, x + cell_w / 2, y + cell_h, fg);
        else if (ch == 0xDE)
            bar(dc, x + cell_w / 2, y, x + cell_w, y + cell_h, fg);
        else
            bar(dc, x, y, x + cell_w, y + cell_h / 2, fg);
    } else if (ch == 0xFE) {
        bar(dc, r.left, r.top, r.right, r.bottom, bg);
        bar(dc, x + cell_w / 6, y + cell_h * 5 / 16, x + cell_w - cell_w / 6, y + cell_h * 11 / 16, fg);
    } else {
        SetBkColor(dc, bg);
        SetTextColor(dc, fg);
        ExtTextOutW(dc, x + cell_w / 2, y, ETO_OPAQUE | ETO_CLIPPED, &r, ch ? &wide[ch] : L" ", 1, NULL);
    }
    if (v & 1u << 18)
        bar(dc, x, y + cell_h * 7 / 8, x + cell_w, y + cell_h, colour((v >> 8 & 15) == (v >> 12 & 15) ? 15 : v >> 8 & 15));
}

static int rows_now(void)
{
    int r = bios[BIOS_ROWS] + 1;
    return r < 25 || r > 50 ? 25 : r;
}

static void make_sizes(HWND w)
{
    RECT r;
    HDC dc;
    int rows = rows_now();
    LOGFONTW lf;
    GetClientRect(w, &r);
    if (r.right < 80 || r.bottom < 60)
        return;
    cell_h = r.bottom / rows;
    cell_w = r.right / COLS;
    if (cell_w > cell_h * 5 / 8 && rows <= 30)
        cell_w = cell_h * 5 / 8;
    if (cell_h > cell_w * 5 / 2)
        cell_h = cell_w * 5 / 2;
    if (cell_w < 3) cell_w = 3;
    if (cell_h < 6) cell_h = 6;
    left = (r.right - cell_w * COLS) / 2;
    top = (r.bottom - cell_h * rows) / 2;
    dc = GetDC(w);
    if (mem_dc == NULL)
        mem_dc = CreateCompatibleDC(dc);
    {
        HBITMAP b = CreateCompatibleBitmap(dc, r.right, r.bottom);
        SelectObject(mem_dc, b);
        if (mem_bmp != NULL)
            DeleteObject(mem_bmp);
        mem_bmp = b;
    }
    ReleaseDC(w, dc);
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = cell_h;
    lf.lfWidth = cell_w;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    wcscpy(lf.lfFaceName, L"Consolas");
    {
        HFONT f = CreateFontIndirectW(&lf);
        SelectObject(mem_dc, f);
        if (font != NULL)
            DeleteObject(font);
        font = f;
    }
    SetTextAlign(mem_dc, TA_CENTER | TA_TOP);
    bar(mem_dc, 0, 0, r.right, r.bottom, RGB(0, 0, 0));
    memset(seen, 0xFF, sizeof seen);
    seen_rows = rows;
    InvalidateRect(w, NULL, FALSE);
}

static void draw_fax(HWND w)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } bi;
    RECT r;
    GetClientRect(w, &r);
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 640;
    bi.h.biHeight = -480;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 1;
    bi.c[1].rgbRed = bi.c[1].rgbGreen = bi.c[1].rgbBlue = 255;
    SetStretchBltMode(mem_dc, HALFTONE);
    StretchDIBits(mem_dc, 0, 0, r.right, r.bottom, 0, 0, 640, 480, gfx, (BITMAPINFO *)&bi, DIB_RGB_COLORS, SRCCOPY);
    InvalidateRect(w, NULL, FALSE);
}

/* Draws what differs from what the window shows. */
static void refresh(HWND w)
{
    static unsigned char seen_dac[64][3];
    const unsigned short *cells = (const unsigned short *)text;
    int rows = rows_now(), x, y, i, a = sel_a < sel_b ? sel_a : sel_b, b = sel_a < sel_b ? sel_b : sel_a;
    DWORD t = GetTickCount();
    int dark = t / 267 & 1, blink = !(t / 530 & 1) || GetFocus() != w;
    RECT r;
    if (gfx_mode) {
        static DWORD at;
        if (t - at > 60) {
            at = t;
            draw_fax(w);
        }
        seen_gfx = 1;
        return;
    }
    if (rows != seen_rows || seen_gfx) {
        seen_gfx = 0;
        make_sizes(w);
    }
    if (memcmp(seen_dac, dac, sizeof dac) != 0) {
        memcpy(seen_dac, dac, sizeof dac);
        memset(seen, 0xFF, sizeof seen);
    }
    for (y = 0; y < rows; y++)
        for (x = 0; x < COLS; x++) {
            unsigned v;
            i = y * COLS + x;
            v = cells[i];
            if (v & 0x8000 && !bright_bg)
                v = (v & 0x7FFF) | (dark ? 1u << 16 : 0);
            if (sel_on && i >= a && i <= b)
                v |= 1u << 17;
            if (cur_on && blink && x == cur_x && y == cur_y)
                v |= 1u << 18;
            if (v == seen[i])
                continue;
            seen[i] = v;
            draw_cell(mem_dc, x, y, v);
            r.left = left + x * cell_w; r.top = top + y * cell_h;
            r.right = r.left + cell_w; r.bottom = r.top + cell_h;
            InvalidateRect(w, &r, FALSE);
        }
}

/* The letters as dots, which faxes are made with. */
static void make_font(void)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } bi;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp;
    HFONT f = CreateFontW(16, 8, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, NONANTIALIASED_QUALITY,
                          FIXED_PITCH | FF_MODERN, L"Consolas");
    unsigned char *bits;
    int c, y;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = 32;
    bi.h.biHeight = -16;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 1;
    bi.c[1].rgbRed = bi.c[1].rgbGreen = bi.c[1].rgbBlue = 255;
    bmp = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
    if (bmp == NULL)
        return;
    SelectObject(dc, bmp);
    SelectObject(dc, f);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkColor(dc, 0);
    for (c = 1; c < 256; c++) {
        RECT r = { 0, 0, 32, 16 };
        ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, &wide[c], 1, NULL);
        GdiFlush();
        for (y = 0; y < 16; y++)
            font8x16[c * 16 + y] = bits[y * 4];
    }
    DeleteDC(dc);
    DeleteObject(bmp);
    DeleteObject(f);
}

/* ---- clipboard ---- */

static void copy_selection(HWND w)
{
    int a = sel_a < sel_b ? sel_a : sel_b, b = sel_a < sel_b ? sel_b : sel_a, i, n = 0, end = 0;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (size_t)(b - a + 1 + 120) * 2 * sizeof(WCHAR));
    WCHAR *p;
    if (h == NULL)
        return;
    p = GlobalLock(h);
    for (i = a; i <= b; i++) {
        p[n++] = text[i * 2] ? wide[text[i * 2]] : L' ';
        if (p[n - 1] != L' ')
            end = n;
        if (i % COLS == COLS - 1 && i != b) {
            n = end;
            p[n++] = L'\r';
            p[n++] = L'\n';
            end = n;
        }
    }
    p[end] = 0;
    GlobalUnlock(h);
    if (OpenClipboard(w)) {
        EmptyClipboard();
        if (SetClipboardData(CF_UNICODETEXT, h) == NULL)
            GlobalFree(h);
        CloseClipboard();
    } else {
        GlobalFree(h);
    }
}

static void paste(HWND w)
{
    HANDLE h;
    const WCHAR *p;
    if (!OpenClipboard(w))
        return;
    h = GetClipboardData(CF_UNICODETEXT);
    if (h != NULL && (p = GlobalLock(h)) != NULL) {
        for (; *p; p++) {
            unsigned char c = to_cp437(*p);
            if (*p == L'\r' || (*p == L'\n' && (p[-1] != L'\r')))
                key_put(0x1C0D);
            else if (c >= 32)           /* no control characters: they could be commands */
                key_put(c);
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
}

static int cell_at(LPARAM lp)
{
    int x = (GET_X_LPARAM(lp) - left) / cell_w, y = (GET_Y_LPARAM(lp) - top) / cell_h, rows = rows_now();
    x = x < 0 ? 0 : x >= COLS ? COLS - 1 : x;
    y = y < 0 ? 0 : y >= rows ? rows - 1 : y;
    mouse_x = x;
    mouse_y = y;
    return y * COLS + x;
}

/* ---- the window ---- */

static void save_screen(int n)
{
    char name[24];
    FILE *f;
    snprintf(name, sizeof name, n < 0 ? "LAST.SCR" : "SNAP%d.SCR", n);
    if ((f = fopen(name, "wb")) != NULL) {
        fwrite(text, 1, 4000, f);
        fclose(f);
    }
}

/* What the window shows, dot by dot. */
static void save_picture(HWND w)
{
    BITMAPFILEHEADER f;
    BITMAPINFOHEADER h;
    RECT r;
    char *bits;
    FILE *out;
    refresh(w);
    GetClientRect(w, &r);
    memset(&f, 0, sizeof f);
    memset(&h, 0, sizeof h);
    h.biSize = sizeof h;
    h.biWidth = r.right;
    h.biHeight = -r.bottom;
    h.biPlanes = 1;
    h.biBitCount = 32;
    f.bfType = 0x4D42;
    f.bfOffBits = sizeof f + sizeof h;
    bits = malloc((size_t)r.right * r.bottom * 4);
    if (bits != NULL && GetDIBits(mem_dc, mem_bmp, 0, r.bottom, bits, (BITMAPINFO *)&h, DIB_RGB_COLORS)
        && (out = fopen("SCREEN.BMP", "wb")) != NULL) {
        fwrite(&f, sizeof f, 1, out);
        fwrite(&h, sizeof h, 1, out);
        fwrite(bits, (size_t)r.right * 4, r.bottom, out);
        fclose(out);
    }
    free(bits);
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    static int from, dragging;
    static LPARAM last;
    static WCHAR high;
    unsigned k;
    switch (m) {
    case WM_TIMER:
        if (wp == 1) {
            if (!headless) {
                if (GetFocus() == w)
                    shift_state();
                refresh(w);
            }
        } else {
            ExitProcess(1);             /* it did not end by itself */
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(w, &ps);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left,
               ps.rcPaint.bottom - ps.rcPaint.top, mem_dc, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
            make_sizes(w);
        return 0;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        SetWindowPos(w, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_KILLFOCUS:
        bios[0x17] = 0;
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        shift_state();
        if (wp == VK_SPACE && m == WM_SYSKEYDOWN)       /* Alt-Space stays the window's menu */
            break;
        if ((wp == VK_INSERT && GetKeyState(VK_SHIFT) < 0 && GetKeyState(VK_CONTROL) >= 0)
            || (wp == 'V' && GetKeyState(VK_SHIFT) < 0 && GetKeyState(VK_CONTROL) < 0)) {
            paste(w);
            return 0;
        }
        if (wp == VK_SHIFT || wp == VK_CONTROL || wp == VK_MENU || wp == VK_CAPITAL || wp == VK_NUMLOCK || wp == VK_SCROLL)
            return 0;
        k = special(wp, (int)(lp >> 24 & 1));
        if (k != 0) {
            key_put(k);
            return 0;
        }
        if (m == WM_KEYDOWN || GetKeyState(VK_CONTROL) < 0) {
            MSG msg;
            memset(&msg, 0, sizeof msg);
            msg.hwnd = w; msg.message = m; msg.wParam = wp; msg.lParam = lp;
            TranslateMessage(&msg);
        }
        return 0;
    case WM_SYSKEYUP:
    case WM_KEYUP:
        shift_state();
        return 0;
    case WM_CHAR:
        if (wp >= 0xD800 && wp < 0xE000) {
            high = (WCHAR)wp;
            (void)high;
            return 0;
        }
        /* Esc, Tab, Enter and Backspace have come as keys already */
        if (GetKeyState(VK_CONTROL) >= 0 && (wp == 8 || wp == 9 || wp == 13 || wp == 27))
            return 0;
        k = to_cp437((WCHAR)wp);
        if (k != 0)
            key_put((unsigned)(lp >> 16 & 255) << 8 | k);
        return 0;
    case WM_SYSCHAR:
        return wp == ' ' ? DefWindowProcW(w, m, wp, lp) : 0;
    case WM_LBUTTONDOWN:
        SetCapture(w);
        from = cell_at(lp);
        dragging = 1;
        sel_on = 0;
        mouse_down |= 1;
        return 0;
    case WM_MOUSEMOVE:
        k = (unsigned)cell_at(lp);
        moved_x += GET_X_LPARAM(lp) - GET_X_LPARAM(last);
        moved_y += GET_Y_LPARAM(lp) - GET_Y_LPARAM(last);
        last = lp;
        if (dragging && (wp & MK_LBUTTON) && ((int)k != from || sel_on)) {
            sel_a = from;
            sel_b = (int)k;
            sel_on = 1;
        }
        return 0;
    case WM_LBUTTONUP:
        ReleaseCapture();
        dragging = 0;
        mouse_down &= ~1;
        if (sel_on) {
            copy_selection(w);
            sel_on = 0;
        } else {
            press[0]++;
            win_wake();
        }
        return 0;
    case WM_RBUTTONDOWN:
        mouse_down |= 2;
        return 0;
    case WM_RBUTTONUP:
        mouse_down &= ~2;
        if (in_modal)
            press[1]++;
        else
            paste(w);
        win_wake();
        return 0;
    case WM_MOUSEWHEEL: {
        int up = GET_WHEEL_DELTA_WPARAM(wp) > 0, i;
        if (in_modal)
            for (i = 0; i < 3; i++)
                key_put(up ? 0x4800 : 0x5000);
        else if (up)
            key_put(0x3000);            /* Alt-B, the scrollback */
        return 0;
    }
    case WM_CLOSE:
        if (connected_to[0] && !headless
            && MessageBoxW(w, L"You are still connected. End the call and close RETERM?", L"RETERM",
                           MB_YESNO | MB_ICONQUESTION) != IDYES)
            return 0;
        if (closing)
            return 0;
        closing = 1;
        win_wake();
        SetTimer(w, 2, 5000, NULL);
        return 0;
    case WM_APP + 1:                    /* the tests: a key, and a picture */
        if (headless)
            key_put((unsigned)wp);
        return 0;
    case WM_APP + 2:
        if (headless)
            save_screen((int)wp);
        return 1;
    case WM_APP + 3:
        if (headless)
            bios[0x17] = (unsigned char)wp;
        return 0;
    case WM_APP + 4:
        if (headless)
            save_picture(w);
        return 1;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static int arg_n;
static char **arg_v;

static unsigned __stdcall program(void *unused)
{
    (void)unused;
    exit(reterm_main(arg_n, arg_v));
}

static void at_end(void)
{
    if (headless)
        save_screen(-1);
}

/* RETERM keeps its files beside itself, unless it is started where such files are. */
static void go_home(void)
{
    WCHAR path[MAX_PATH], *slash;
    DWORD n;
    if (headless || GetFileAttributesW(L"RETERM.CFG") != INVALID_FILE_ATTRIBUTES)
        return;
    n = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH || (slash = wcsrchr(path, L'\\')) == NULL)
        return;
    slash[1] = 0;
    SetCurrentDirectoryW(path);
}

int main(int argc, char **argv)
{
    WNDCLASSW wc;
    MSG msg;
    RECT area;
    HANDLE t;
    int i, w, h;
    char c;
    DWORD style = WS_OVERLAPPEDWINDOW;

    headless = GetEnvironmentVariableA("RETERM_HEADLESS", NULL, 0) != 0;
    /* messages at the start go to the prompt it was typed at */
    if (_get_osfhandle(_fileno(stdout)) < 0 && AttachConsole(ATTACH_PARENT_PROCESS)) {
        freopen("CONOUT$", "w", stdout);
        freopen("CONOUT$", "w", stderr);
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetFileApisToOEM();
    timeBeginPeriod(1);
    wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    InitializeCriticalSection(&key_cs);
    bios[BIOS_ROWS] = 24;
    bios[0x49] = 3;
    bios[0x96] = 0x10;
    colours();
    clear_text();
    for (i = 0; i < 256; i++) {
        static const WCHAR low[33] = L" \x263A\x263B\x2665\x2666\x2663\x2660\x2022\x25D8\x25CB\x25D9\x2642\x2640\x266A\x266B\x263C"
            L"\x25BA\x25C4\x2195\x203C\x00B6\x00A7\x25AC\x21A8\x2191\x2193\x2192\x2190\x221F\x2194\x25B2\x25BC";
        c = (char)i;
        if (i < 32)
            wide[i] = low[i];
        else
            MultiByteToWideChar(437, 0, &c, 1, &wide[i], 1);
    }
    wide[127] = 0x2302;
    make_font();
    go_home();

    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, L"RETERM");
    wc.lpszClassName = L"RETERM";
    RegisterClassW(&wc);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    h = (area.bottom - area.top) * 7 / 10 / 25;
    w = h / 2;
    if (w * COLS > (area.right - area.left) * 9 / 10) {
        w = (area.right - area.left) * 9 / 10 / COLS;
        h = w * 2;
    }
    {
        RECT r = { 0, 0, 0, 0 };
        r.right = w * COLS;
        r.bottom = h * 25;
        AdjustWindowRectExForDpi(&r, style, FALSE, 0, GetDpiForSystem());
        w = r.right - r.left;
        h = r.bottom - r.top;
    }
    window = CreateWindowExW(0, L"RETERM", L"RETERM", style, area.left + (area.right - area.left - w) / 2,
                             area.top + (area.bottom - area.top - h) / 2, w, h, NULL, NULL, wc.hInstance, NULL);
    if (window == NULL)
        return 1;
    make_sizes(window);
    if (!headless)
        ShowWindow(window, SW_SHOWDEFAULT);
    SetTimer(window, 1, 15, NULL);
    arg_n = argc;
    arg_v = argv;
    atexit(at_end);
    t = (HANDLE)_beginthreadex(NULL, 4 << 20, program, NULL, 0, NULL);
    if (t == NULL)
        return 1;
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
        DispatchMessageW(&msg);         /* the keys are translated in proc */
    return 0;
}

/* ---- for the system page ---- */

void win_facts(char *os, char *cpu, char *memory, char *screen, int size)
{
    typedef LONG (WINAPI *version_fn)(OSVERSIONINFOW *);
    version_fn fn = (version_fn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW v;
    MEMORYSTATUSEX m;
    DWORD n = size;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    if (fn != NULL)
        fn(&v);
    snprintf(os, size, "Windows %lu", v.dwBuildNumber >= 22000 ? 11UL : v.dwMajorVersion);
    cpu[0] = 0;
    RegGetValueA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "ProcessorNameString",
                 RRF_RT_REG_SZ, NULL, cpu, &n);
    m.dwLength = sizeof m;
    GlobalMemoryStatusEx(&m);
    snprintf(memory, size, "%llu MB of %llu MB", m.ullAvailPhys >> 20, m.ullTotalPhys >> 20);
    snprintf(screen, size, "80 x %d, %d x %d dots each", rows_now(), cell_w, cell_h);
}
