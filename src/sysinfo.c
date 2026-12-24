/* Alt-U: Terminate's system information table. A line is bright when RETERM
 * found that item on this machine. Everything is probed in order from the
 * 8086 up, so no instruction runs on a processor that lacks it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <i86.h>
#include "ui.h"
#include "config.h"
#include "sysinfo.h"

#define ON  0x3B
#define OFF 0x30

enum { CPU_8086, CPU_186, CPU_286, CPU_386, CPU_486, CPU_PENTIUM };

/* 0 on an 8086 or 186, which push the new SP */
extern unsigned sp_moved(void);
#pragma aux sp_moved = "push sp" "pop ax" "sub ax,sp" value [ax];

/* non-zero on a 186: it masks the shift count, the 8086 does not */
extern unsigned shift_masked(void);
#pragma aux shift_masked = "mov ax,1" "mov cl,32" "shl ax,cl" value [ax] modify [cx];

/* non-zero on a 386 or later: the top flags bits can be set */
extern unsigned flags_high(void);
#pragma aux flags_high = "pushf" "pushf" "pop ax" "or ax,7000h" "push ax" "popf" \
    "pushf" "pop ax" "popf" "and ax,7000h" value [ax];

/* whether a bit of the 32-bit flags can be changed: AC on a 486, ID with CPUID */
extern unsigned eflag_moves(unsigned high_bit);
#pragma aux eflag_moves = ".386" "movzx ecx,cx" "mov eax,1" "shl eax,cl" "mov edx,eax" \
    "pushfd" "pop ebx" "mov eax,ebx" "xor eax,edx" "push eax" "popfd" "pushfd" "pop eax" \
    "push ebx" "popfd" "xor eax,ebx" "and eax,edx" "setnz al" "xor ah,ah" \
    parm [cx] value [ax] modify [bx dx];

/* the family from CPUID */
extern unsigned cpu_family(void);
#pragma aux cpu_family = ".386" "push ebx" "mov eax,1" "db 0Fh,0A2h" "pop ebx" \
    "shr ax,8" "and ax,15" value [ax] modify [cx dx];

extern unsigned read_msw(void);
#pragma aux read_msw = ".286p" "smsw ax" value [ax];

/* the BIOS equipment word */
static int has_fpu(void)
{
    return (*(unsigned far *)MK_FP(0x40, 0x10) & 2) != 0;
}

static int cpu_kind(void)
{
    if (sp_moved() != 0)
        return shift_masked() != 0 ? CPU_186 : CPU_8086;
    if (flags_high() == 0)
        return CPU_286;
    if (!eflag_moves(18))
        return CPU_386;
    if (eflag_moves(21) && cpu_family() >= 5)
        return CPU_PENTIUM;
    return CPU_486;
}

static int int_there(int n)
{
    return _dos_getvect(n) != NULL;
}

static int mpx(unsigned ax, union REGS *r)
{
    r->w.ax = ax;
    r->w.bx = 0;
    int86(0x2F, r, r);
    return r->w.ax;
}

static int video_kind(void)
{
    union REGS r;
    r.w.ax = 0x1A00;
    int86(0x10, &r, &r);
    if (r.h.al == 0x1A) {
        if (r.h.bl == 7 || r.h.bl == 8)
            return 4;
        if (r.h.bl >= 0x0A && r.h.bl <= 0x0C)
            return 3;
    }
    r.h.ah = 0x12;
    r.h.bl = 0x10;
    int86(0x10, &r, &r);
    if (r.h.bl != 0x10)
        return 2;
    r.h.ah = 0x0F;
    int86(0x10, &r, &r);
    return r.h.al == 7 ? 0 : 1;
}

static unsigned vesa_version(void)
{
    static unsigned char buf[512];
    unsigned char far *p = (unsigned char far *)buf;
    union REGS r;
    struct SREGS s;
    segread(&s);
    s.es = FP_SEG(p);
    r.w.di = FP_OFF(p);
    r.w.ax = 0x4F00;
    int86x(0x10, &r, &r, &s);
    if (r.w.ax != 0x004F || buf[0] != 'V' || buf[1] != 'E')
        return 0;
    return buf[4] | ((unsigned)buf[5] << 8);
}

static void row(int x, int y, const char *s, int found)
{
    vstr(x, y, s, found ? ON : OFF);
}

static void item(int y, const char *label, const char *value)
{
    vstr(51, y, label, OFF);
    vstr(68, y, value, ON);
}

static void yes_no(int y, const char *label, int yes)
{
    item(y, label, yes ? "Yes" : "No");
}

static void frame(void)
{
    static const int cols[] = { 21, 36, 48 };
    int i, j;
    vfill(0, 0, COLS, 25, ' ', OFF);
    for (i = 1; i < COLS - 1; i++) {
        vput(i, 0, 0xCD, ON);
        vput(i, 24, 0xCD, ON);
    }
    for (i = 1; i < 24; i++) {
        vput(0, i, 0xB3, ON);
        vput(79, i, 0xB3, ON);
    }
    vput(0, 0, 0xD5, ON);
    vput(79, 0, 0xB8, ON);
    vput(0, 24, 0xD4, ON);
    vput(79, 24, 0xBE, ON);
    for (j = 0; j < 3; j++) {
        for (i = 1; i < 24; i++)
            vput(cols[j], i, 0xB3, ON);
        vput(cols[j], 0, 0xD1, ON);
        vput(cols[j], 24, 0xCF, ON);
    }
    vput(1, 0, 0xB5, ON);
    vstr(2, 0, " RETERM ", OFF);
    vput(10, 0, 0xC6, ON);
    vput(57, 0, 0xB5, ON);
    vstr(58, 0, " System information ", OFF);
    vput(78, 0, 0xC6, ON);
}

static void left_column(void)
{
    static const char *const names[5] = {
        " Hercules (720x348)", " CGA      (640x200)", " EGA      (640x350)",
        " MCGA     (640x480)", " VGA      (640x480)"
    };
    int kind = video_kind(), i;
    unsigned v = kind >= 2 ? vesa_version() : 0;
    char s[24];

    row(1, 2, " Video adapter", 0);
    for (i = 0; i < 5; i++)
        row(1, 4 + i, names[i], i == kind);
    if (v != 0) {
        sprintf(s, " VESA     %u.%u", v >> 8, v & 0xFF);
        row(1, 9, s, 1);
    }
    row(1, 11, " Sound", 0);
    row(1, 13, " Soundblaster", getenv("BLASTER") != NULL);
}

static void middle_columns(int cpu)
{
    static const char *const names[6] = {
        " 8086", " 80186", " 80286", " 80386", " 80486", " Pentium"
    };
    union REGS r;
    int i, os2 = _osmajor >= 10, nt = 0, win = 0, dv = 0;

    if (!os2) {
        r.w.ax = 0x3306;
        r.w.bx = 0;
        intdos(&r, &r);
        nt = r.w.bx == 0x3205;
        mpx(0x1600, &r);
        win = (r.h.al & 0x7F) != 0;
        r.w.ax = 0x2B01;
        r.w.cx = 0x4445;
        r.w.dx = 0x5351;
        intdos(&r, &r);
        dv = r.h.al != 0xFF;
    }
    row(22, 2, " Multitasker", 0);
    row(22, 4, " OS/2", os2);
    row(22, 5, " Windows", win);
    row(22, 6, " DESQview", dv);
    row(22, 10, " Virtual", cpu >= CPU_286 && (read_msw() & 1) != 0);
    row(22, 11, " Windows NT", nt);

    row(37, 2, " Processor", 0);
    for (i = 0; i < 6; i++)
        row(37, 5 + i, names[i], i == cpu && !(i == CPU_486 && !has_fpu()));
    row(37, 11, " 80486sx", cpu == CPU_486 && !has_fpu());
}

static unsigned long far *lists(void)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    r.h.ah = 0x52;
    intdosx(&r, &r, &s);
    return (unsigned long far *)MK_FP(s.es, r.w.bx + 4);
}

static unsigned files_setting(void)
{
    unsigned total = 0, guard = 0;
    unsigned long at = *lists();
    while ((unsigned)at != 0xFFFF && guard++ < 16) {
        unsigned char far *t = (unsigned char far *)MK_FP((unsigned)(at >> 16), (unsigned)at);
        total += *(unsigned far *)(t + 4);
        at = *(unsigned long far *)t;
    }
    return total;
}

static unsigned xms_free(void)
{
    union REGS r;
    struct SREGS s;
    static void far *entry;
    unsigned kb = 0;

    mpx(0x4300, &r);
    if (r.h.al != 0x80)
        return 0;
    segread(&s);
    r.w.ax = 0x4310;
    int86x(0x2F, &r, &r, &s);
    entry = MK_FP(s.es, r.w.bx);
    _asm {
        mov ah, 8
        call dword ptr entry
        mov kb, dx
    }
    return kb;
}

static unsigned ems_free(void)
{
    union REGS r;
    void (__interrupt __far *v)() = _dos_getvect(0x67);
    if (v == NULL || _fmemcmp(MK_FP(FP_SEG(v), 10), "EMMXXXX0", 8) != 0)
        return 0;
    r.h.ah = 0x42;
    int86(0x67, &r, &r);
    return r.h.ah == 0 ? r.w.bx * 16 : 0;
}

static void right_column(const char *online, unsigned video_seg)
{
    union REGS r;
    struct dosdate_t d;
    struct dostime_t t;
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char s[20], bios[9];
    int mouse = 0;

    _dos_getdate(&d);
    _dos_gettime(&t);
    item(1, "RETERM", RETERM_VERSION);
    item(2, "Online time", online);
    sprintf(s, "%d.%.3s.%d", d.day, months + (d.month - 1) * 3, d.year);
    item(3, "Date", s);
    sprintf(s, "%02d:%02d:%02d", t.hour, t.minute, t.second);
    item(4, "Time", s);
    sprintf(s, "DOS  %d,%02d", _osmajor, _osminor);
    item(5, "Operating system", s);
    sprintf(s, "%u", files_setting());
    item(6, "FILES=", s);
    r.w.ax = 0x1500;
    r.w.bx = 0;
    int86(0x2F, &r, &r);
    item(7, "MSCDEX (CD-ROM)", r.w.bx != 0 ? "Installed" : "No");
    if (int_there(0x33)) {
        r.w.ax = 0;
        int86(0x33, &r, &r);
        mouse = r.w.ax != 0;
    }
    item(8, "Mouse", mouse ? "Installed" : "No");
    _fmemcpy(bios, MK_FP(0xF000, 0xFFF5), 8);
    bios[8] = 0;
    item(9, "Biosdate", bios);
    yes_no(10, "IBM PS/2", *(unsigned char far *)MK_FP(0xF000, 0xFFFE) == 0xFA);
    mpx(0x1000, &r);
    yes_no(11, "SHARE.EXE", r.h.al == 0xFF);
    yes_no(12, "Co-processor", has_fpu());
    r.w.ax = 0x6601;
    r.w.bx = 0;
    intdos(&r, &r);
    sprintf(s, "%u", r.x.cflag ? 0 : r.w.bx);
    item(13, "Code page", s);
    mpx(0x7A00, &r);
    yes_no(14, "IPX", r.h.al == 0xFF);
    sprintf(s, "$%04X", video_seg);
    item(15, "Screen segment", s);
    r.w.ax = 0xD44D;
    r.w.bx = 0;
    int86(0x2F, &r, &r);
    yes_no(16, "4DOS", r.w.ax == 0x44DD);
    sprintf(s, "%ukb", xms_free());
    item(17, "XMS Free", s);
    sprintf(s, "%ukb", ems_free());
    item(18, "EMS Free", s);
}

void sysinfo_show(const char *online, const char *uart, unsigned sb_used, unsigned sb_cap,
                  unsigned long overruns, unsigned video_seg)
{
    char s[24];
    unsigned seg = 0;

    open_modal();
    frame();
    left_column();
    middle_columns(cpu_kind());
    right_column(online, video_seg);
    row(1, 16, " RETERM", 0);
    _dos_allocmem(0xFFFF, &seg);
    sprintf(s, " Free memory %lukb", (unsigned long)seg / 64);
    row(1, 18, s, 1);
    sprintf(s, " Scrollback %u/%u", sb_used, sb_cap);
    row(1, 19, s, 1);
    sprintf(s, " UART %.14s", uart);
    row(1, 20, s, 1);
    sprintf(s, " Overruns %lu", overruns);
    row(1, 21, s, 1);
    getkey();
    close_modal();
}
