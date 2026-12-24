#ifndef WIN_CONIO_H
#define WIN_CONIO_H
unsigned win_inp(unsigned port);
#define inp(p)     win_inp(p)
#define outp(p, v) ((void)(p), (void)(v))
#endif
