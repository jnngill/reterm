/* Walks the memory chain of DOS and says whether it is whole. */
#include <stdio.h>
#include <dos.h>
#include <i86.h>

int main(void)
{
    union REGS r;
    struct SREGS s;
    unsigned seg, n = 0;
    unsigned char far *m;
    segread(&s);
    r.h.ah = 0x52;
    intdosx(&r, &r, &s);
    seg = *(unsigned far *)MK_FP(s.es, r.x.bx - 2);
    for (;;) {
        m = (unsigned char far *)MK_FP(seg, 0);
        printf("%04X %02X owner %04X size %04X %.8Fs\n", seg, m[0], *(unsigned far *)(m + 1), *(unsigned far *)(m + 3), m + 8);
        if (m[0] == 'Z' || ++n > 90) break;
        if (m[0] != 'M') { puts("BROKEN"); return 1; }
        seg += *(unsigned far *)(m + 3) + 1;
    }
    puts("WHOLE");
    return 0;
}
