/* A small FOSSIL driver for COM1, resident, to test RETERM's use of one. */
#include <stdio.h>
#include <string.h>
#include <dos.h>
#include <i86.h>
#include <conio.h>
#include <stdlib.h>

#define B 0x3F8
#define SIZE 2048
static unsigned char ring[SIZE];
static volatile unsigned head, tail;
static void (__interrupt __far *old14)();
static char id[] = "Test FOSSIL";

static void __interrupt __far irq(void)
{
    while (inp(B + 5) & 1) {
        ring[head] = (unsigned char)inp(B);
        head = (head + 1) % SIZE;
    }
    outp(0x20, 0x20);
}

static unsigned state(void)
{
    return (head != tail ? 0x0100 : 0) | (inp(B + 5) & 0x20 ? 0x6000 : 0) | (inp(B + 6) & 0x80) | 8;
}

static void __interrupt __far fossil(union INTPACK r)
{
    unsigned c;
    unsigned char far *p;
    if (r.w.dx != 0)
        _chain_intr(old14);
    _enable();
    switch (r.h.ah) {
    case 0: r.w.ax = state(); break;
    case 1:
    case 0x0B:
        while (!(inp(B + 5) & 0x20))
            ;
        c = r.h.ah;
        outp(B, r.h.al);
        r.w.ax = c == 1 ? state() : 1;
        break;
    case 2:
        while (head == tail)
            ;
        r.w.ax = ring[tail];
        tail = (tail + 1) % SIZE;
        break;
    case 3: r.w.ax = state(); break;
    case 4: r.w.ax = 0x1954; r.w.bx = 0x051B; break;
    case 6: outp(B + 4, (inp(B + 4) & ~1) | (r.h.al & 1)); break;
    case 0x0A: tail = head; break;
    case 0x1B:
        p = (unsigned char far *)MK_FP(r.w.es, r.w.di);
        *(unsigned far *)p = 19;
        p[2] = 5;
        p[3] = 0x10;
        *(char far * far *)(p + 4) = id;
        *(unsigned far *)(p + 8) = *(unsigned far *)(p + 10) = SIZE;
        *(unsigned far *)(p + 12) = *(unsigned far *)(p + 14) = 1;
        r.w.ax = 19;
        break;
    }
}

int main(void)
{
    old14 = _dos_getvect(0x14);
    _dos_setvect(0x0C, irq);
    _dos_setvect(0x14, fossil);
    outp(B + 3, 0x83);
    outp(B, 6);
    outp(B + 1, 0);
    outp(B + 3, 3);
    outp(B + 4, 0x0B);
    outp(B + 1, 1);
    outp(0x21, inp(0x21) & ~0x10);
    puts("FOSSIL for COM1 ready");
    _dos_keep(0, *(unsigned far *)MK_FP(_psp - 1, 3));
    return 0;
}
