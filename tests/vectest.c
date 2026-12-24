/* Runs RETERM as a child and reports any interrupt vector it left changed, and
 * any damage to a guard block held above it. Results go to VEC.LOG. A vector
 * left pointing into the freed program crashes only after exit, and only on a
 * machine where that memory is reused. Also records any invalid opcode. */
#include <stdio.h>
#include <stdlib.h>
#include <process.h>
#include <dos.h>
#include <i86.h>

#define GUARD_PARAS 0x400

static unsigned long before[256];

/* What the CPU was running at an invalid opcode. KILLER, if loaded, still acts. */
static void (__interrupt __far *old_ud)();
static volatile unsigned ud_hits, ud_cs, ud_ip, ud_sp;
static unsigned char ud_code[16];

static void __interrupt __far on_ud(union INTPACK r)
{
    if (ud_hits++ == 0) {
        unsigned char far *p = (unsigned char far *)MK_FP(r.w.cs, r.w.ip);
        int i;
        ud_cs = r.w.cs; ud_ip = r.w.ip; ud_sp = r.w.sp;
        for (i = 0; i < 16; i++)
            ud_code[i] = p[i];
    }
    if (old_ud != NULL)
        _chain_intr(old_ud);
    r.w.ip += 2;
}

int main(int argc, char **argv)
{
    unsigned long far *ivt = (unsigned long far *)MK_FP(0, 0);
    unsigned seg = 0, i, bad = 0;
    FILE *lg;
    union REGS r;
    int rc;

    if (argc < 2)
        return 2;
    r.w.ax = 0x5801; r.w.bx = 2;    /* allocate from the top of memory */
    intdos(&r, &r);
    _dos_allocmem(GUARD_PARAS, &seg);
    r.w.ax = 0x5801; r.w.bx = 0;
    intdos(&r, &r);
    if (seg)
        for (i = 0; i < GUARD_PARAS * 16U && i < 0xFFFFU; i++)
            *(unsigned char far *)MK_FP(seg + (i >> 4), i & 15) = (unsigned char)(i * 7);
    for (i = 0; i < 256; i++)
        before[i] = ivt[i];

    old_ud = _dos_getvect(6);
    _dos_setvect(6, on_ud);
    rc = spawnv(P_WAIT, argv[1], (const char * const *)(argv + 1));

    _dos_setvect(6, old_ud);

    /* the current drive may not take writes: the log matters most there */
    lg = fopen("VEC.LOG", "w");
    if (lg == NULL) {
        puts("Cannot write VEC.LOG here, using C:\\VECTEST.LOG");
        lg = fopen("C:\\VECTEST.LOG", "w");
    }
    if (lg == NULL) {
        printf("Cannot write any log. rc %d invalid opcodes %u\n", rc, ud_hits);
        return 2;
    }
    fprintf(lg, "rc %d guard %04X psp %04X\n", rc, seg, _psp);
    fprintf(lg, "invalid opcodes %u", ud_hits);
    if (ud_hits) {
        fprintf(lg, " first at %04X:%04X sp %04X code", ud_cs, ud_ip, ud_sp);
        for (i = 0; i < 16; i++)
            fprintf(lg, " %02X", ud_code[i]);
    }
    fputc('\n', lg);
    for (i = 0; i < 256; i++)
        if (ivt[i] != before[i])
            fprintf(lg, "INT %02X was %08lX now %08lX\n", i, before[i], ivt[i]);
    if (seg)
        for (i = 0; i < GUARD_PARAS * 16U && i < 0xFFFFU; i++)
            if (*(unsigned char far *)MK_FP(seg + (i >> 4), i & 15) != (unsigned char)(i * 7))
                bad++;
    fprintf(lg, "guard bytes changed %u\n", bad);
    fclose(lg);
    printf("rc %d, invalid opcodes %u, log written\n", rc, ud_hits);
    return 0;
}
