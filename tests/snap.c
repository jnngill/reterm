/* Runs a program and photographs the text screen while it runs, for looking at
 * programs that give no other view of themselves. SNAP secs count prog [args]
 * saves SNAPn.SCR every secs seconds, then presses Alt-X, Esc and Y for it.
 * SNAP.KEY, if present, holds hex key codes; 0000 means wait for the next shot. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <i86.h>
#include <process.h>
#include <malloc.h>
#include <errno.h>

#define MAX_SHOTS 40
#define SCREEN 4000U
#define KEY_HEAD (*(unsigned short far *)MK_FP(0x40, 0x1A))
#define KEY_TAIL (*(unsigned short far *)MK_FP(0x40, 0x1C))

static void (__interrupt __far *old_timer)();
static unsigned char far *shots[MAX_SHOTS];
static volatile int taken, wanted;
static unsigned interval;
static unsigned script[600];
static int script_n, script_at;
static int saved, no_exit_keys, at_end;
static unsigned char far *indos;

/* 0 when the keyboard buffer is full. */
static int stuff(unsigned key)
{
    unsigned t = KEY_TAIL, n = t + 2;
    if (key >> 8 == 0xFF) {     /* FFxx holds shift keys down: the BIOS flags become xx */
        *(unsigned char far *)MK_FP(0x40, 0x17) = (unsigned char)key;
        return 1;
    }
    if (n >= 0x3E)
        n = 0x1E;
    if (n == KEY_HEAD)
        return 0;
    *(unsigned short far *)MK_FP(0x40, t) = key;
    KEY_TAIL = n;
    return 1;
}

/* Called from the timer, so only when DOS itself is idle. */
static void save_shot(int i)
{
    static char name[14];
    union REGS r;
    struct SREGS sr;
    unsigned h;

    sprintf(name, "SNAP%d.SCR", i);
    segread(&sr);
    r.h.ah = 0x3C;
    r.x.cx = 0;
    sr.ds = FP_SEG((char far *)name);
    r.x.dx = FP_OFF((char far *)name);
    intdosx(&r, &r, &sr);
    if (r.x.cflag)
        return;
    h = r.x.ax;
    r.h.ah = 0x40;
    r.x.bx = h;
    r.x.cx = SCREEN;
    sr.ds = FP_SEG(shots[i]);
    r.x.dx = FP_OFF(shots[i]);
    intdosx(&r, &r, &sr);
    r.h.ah = 0x3E;
    r.x.bx = h;
    intdos(&r, &r);
}

static void __interrupt __far timer(void)
{
    static unsigned t;
    static int busy, typing;
    if (!busy && !at_end && saved < taken && *indos == 0) {
        busy = 1;
        save_shot(saved++);
        busy = 0;
    }
    if (++t >= interval) {
        t = 0;
        if (taken < wanted) {
            _fmemcpy(shots[taken], MK_FP(0xB800, 0), SCREEN);
            taken++;
            typing = 1;
        } else if (!no_exit_keys) {
            /* ask the program to leave, in the ways programs usually listen */
            stuff(0x2D00);
            stuff(0x011B);
            stuff(0x1579);
        }
    }
    while (typing && (script_at >= script_n || script[script_at] == 0 || stuff(script[script_at])))
        if (script_at >= script_n || script[script_at++] == 0)
            typing = 0;         /* the group is in; a long one takes several ticks */
    _chain_intr(old_timer);
}

int main(int argc, char **argv)
{
    int i;
    unsigned u;
    FILE *f;

    if (argc < 4)
        return 2;
    f = fopen("SNAP.KEY", "r");
    if (f != NULL) {
        while (script_n < 600 && fscanf(f, "%x", &u) == 1)
            script[script_n++] = u;
        fclose(f);
    }
    f = fopen("SNAP.NOX", "r");     /* present: let the program finish by itself */
    if (f != NULL) {
        no_exit_keys = 1;
        fclose(f);
    }
    /* Writing from the timer can hang a program that the tested one starts (4 of 30
     * runs with MEM), so tests that start programs ask for the files at the end. */
    f = fopen("SNAP.END", "r");
    if (f != NULL) {
        at_end = 1;
        fclose(f);
    }
    interval = (unsigned)(atoi(argv[1]) * 18);
    wanted = atoi(argv[2]);
    if (wanted > MAX_SHOTS)
        wanted = MAX_SHOTS;
    for (i = 0; i < wanted; i++)
        shots[i] = (unsigned char far *)_fmalloc(SCREEN);
    {
        union REGS r;
        struct SREGS sr;
        r.h.ah = 0x34;
        intdosx(&r, &r, &sr);
        indos = (unsigned char far *)MK_FP(sr.es, r.x.bx);
    }
    old_timer = _dos_getvect(8);
    _dos_setvect(8, timer);
    i = spawnv(P_WAIT, argv[3], (char const * const *)(argv + 3));
    f = fopen("LAST.RC", "w");
    if (f != NULL) {
        fprintf(f, "spawn %d errno %d keyboard %02X", i, errno, *(unsigned char far *)MK_FP(0x40, 0x96));
        fclose(f);
    }
    _dos_setvect(8, old_timer);
    while (saved < taken)
        save_shot(saved++);
    /* whatever the program left on the screen as it ended */
    f = fopen("LAST.SCR", "wb");
    if (f != NULL) {
        for (u = 0; u < SCREEN; u++)
            fputc(*((unsigned char far *)MK_FP(0xB800, 0) + u), f);
        fclose(f);
    }
    return 0;
}
