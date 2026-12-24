/* What RETERM uses of <i86.h>. machine.c plays the part of the BIOS: it knows the
 * screen, keyboard flags, clock and mouse, and answers "no" to everything else. */
#ifndef WIN_I86_H
#define WIN_I86_H

struct REG_W { unsigned short ax, bx, cx, dx, si, di, cflag; };
struct REG_B { unsigned char al, ah, bl, bh, cl, ch, dl, dh; };
union REGS { struct REG_W x, w; struct REG_B h; };
struct SREGS { unsigned short es, cs, ss, ds; };
struct REG_PW { unsigned short ax, bx, cx, dx, bp, si, di, ds, es, flags; };
union REGPACK { struct REG_B h; struct REG_PW w, x; };

int  int86(int n, union REGS *in, union REGS *out);
int  int86x(int n, union REGS *in, union REGS *out, struct SREGS *s);
int  intdos(union REGS *in, union REGS *out);
int  intdosx(union REGS *in, union REGS *out, struct SREGS *s);
void intr(int n, union REGPACK *r);
#define segread(s) memset(s, 0, sizeof *(s))

void *win_mem(unsigned seg, unsigned off);
#define MK_FP(seg, off) win_mem(seg, off)
#define FP_SEG(p) ((unsigned short)((uintptr_t)(p) >> 16))
#define FP_OFF(p) ((unsigned short)(uintptr_t)(p))

void sound(unsigned hz);
void nosound(void);
void delay(unsigned ms);
typedef void (*win_vector)(void);
win_vector _dos_getvect(int n);
#define _harderr(f) ((void)(f))
#define _osmajor win_osmajor
extern int win_osmajor;
#define _enable()  ((void)0)
#define _disable() ((void)0)
#endif
