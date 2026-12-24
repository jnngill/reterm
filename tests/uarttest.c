/* Exercises uart.c over a real (emulated) COM1. tests/uart_peer.py sends 2000
 * bytes of a known pattern, then expects them back. Writes UART.LOG. */
#include <stdio.h>
#include <dos.h>
#include "uart.h"

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define TOTAL 2000

static unsigned char got[TOTAL];

int main(void)
{
    FILE *lg = fopen("UART.LOG", "w");
    unsigned long start;
    int n = 0, bad = 0, c, i, rc;

    rc = uart_open(1, 9600UL, 8, 'N', 1);
    fprintf(lg, "open %d fifo %d\n", rc, uart_has_fifo());
    if (rc == 0) {
        unsigned long said = 0;
        start = TICKS;
        while (n < TOTAL && TICKS - start < 500) {
            if (n == 0 && TICKS - said > 18) {
                uart_puts("READY\r");
                said = TICKS;
            }
            c = uart_getc();
            if (c >= 0)
                got[n++] = (unsigned char)c;
        }
        for (i = 0; i < n; i++) {
            if (got[i] != (unsigned char)(i * 7))
                bad++;
            uart_putc(got[i]);
        }
        /* the emulator's link needs time to flush before it exits */
        start = TICKS;
        while (TICKS - start < 36)
            ;
        fprintf(lg, "received %d bad %d overruns %lu\n", n, bad, uart_overruns());
        uart_close();
    }
    fclose(lg);
    return 0;
}
