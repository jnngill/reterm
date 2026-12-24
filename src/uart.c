#include <conio.h>
#include <dos.h>
#include <i86.h>
#include <stddef.h>
#include <stdlib.h>
#include "ticks.h"
#include "uart.h"

#define RX_SIZE 4096
#define RX_MASK (RX_SIZE - 1)
#define RX_HIGH (RX_SIZE - 512)     /* drop RTS above this */
#define RX_LOW  (RX_SIZE / 4)       /* raise it again below this */

#define R_DATA 0
#define R_IER  1
#define R_IIR  2
#define R_FCR  2
#define R_LCR  3
#define R_MCR  4
#define R_LSR  5
#define R_MSR  6

#define MCR_DTR  0x01
#define MCR_RTS  0x02
#define MCR_OUT2 0x08

#define BIOS_TICKS ((volatile unsigned long far *)MK_FP(0x40, 0x6C))

static unsigned port_base[4] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
static int port_irq[4] = { 4, 3, 4, 3 };
int uart_driver;

static unsigned base;
static int irq, opened, fifo;
static unsigned char saved_ier, saved_lcr, saved_mcr, saved_pic, saved_dll, saved_dlm;
static void (__interrupt __far *old_vect)();

static unsigned char rx[RX_SIZE];
static volatile unsigned rx_head, rx_tail;
static volatile unsigned long overruns;
static volatile int rts_low;

static void __interrupt __far uart_isr(void)
{
    unsigned char iir;
    unsigned next;

    while (!((iir = (unsigned char)inp(base + R_IIR)) & 1)) {
        switch (iir & 6) {
        case 4:
            while (inp(base + R_LSR) & 1) {
                unsigned char c = (unsigned char)inp(base + R_DATA);
                next = (rx_head + 1) & RX_MASK;
                if (next == rx_tail) {
                    overruns++;
                } else {
                    rx[rx_head] = c;
                    rx_head = next;
                }
            }
            if (!rts_low && ((rx_head - rx_tail) & RX_MASK) > RX_HIGH) {
                rts_low = 1;
                outp(base + R_MCR, inp(base + R_MCR) & ~MCR_RTS);
            }
            break;
        case 6:
            inp(base + R_LSR);
            break;
        case 0:
            inp(base + R_MSR);
            break;
        default:
            break;      /* transmit is polled; the IER keeps this source off */
        }
    }
    outp(0x20, 0x20);
}

static unsigned moved;         /* UL_SD and UL_RD since the lights were last read */

/* ---- FOSSIL and BIOS drivers: interrupt 14h ---- */

static int drv_port, drv_dtr;
static unsigned drv_line;       /* the BIOS code for speed and data format */

static unsigned int14(unsigned ax, unsigned bx)
{
    union REGS r;
    r.x.ax = ax;
    r.x.bx = bx;
    r.x.dx = drv_port;
    int86(0x14, &r, &r);
    return r.x.ax;
}

static unsigned bios_code(unsigned long baud, int databits, char parity, int stopbits)
{
    static const unsigned long speeds[8] = { 19200UL, 38400UL, 300, 600, 1200, 2400, 4800, 9600 };
    unsigned c = 0;
    int i, found = 0;
    for (i = 0; i < 8; i++)
        if (speeds[i] == baud && (i > 1 || uart_driver != DRV_INT14)) {
            c = i << 5;
            found = 1;
        }
    if (!found)                 /* a FOSSIL is locked at the speed set on its command line */
        c = uart_driver == DRV_INT14 ? 7 << 5 : 1 << 5;
    if (parity == 'O' || parity == 'o')
        c |= 8;
    else if (parity == 'E' || parity == 'e')
        c |= 0x18;
    return c | (stopbits == 2 ? 4 : 0) | (databits == 7 ? 2 : 3);
}

static int drv_open(int port, unsigned long baud, int databits, char parity, int stopbits)
{
    drv_port = port - 1;
    if (uart_driver != DRV_INT14 && int14(0x0400, 0) != 0x1954)
        return -2;
    if (uart_driver == DRV_INT14 && _dos_getvect(0x14) == NULL)
        return -2;
    drv_line = bios_code(baud, databits, parity, stopbits);
    int14(drv_line, 0);
    if (uart_driver != DRV_INT14) {
        int14(0x0F02, 0);       /* RTS and CTS flow control */
        int14(0x0601, 0);
    }
    drv_dtr = 1;
    rx_head = rx_tail = 0;
    overruns = 0;
    fifo = 0;
    opened = 1;
    return 0;
}

static int drv_getc(void)
{
    unsigned s = int14(0x0300, 0);
    if (!(s & 0x0100))
        return -1;
    moved |= UL_RD;
    s = int14(0x0200, 0);
    return s & 0x8000U ? -1 : (int)(s & 0xFF);
}

static void drv_putc(unsigned char c)
{
    unsigned long start = *BIOS_TICKS;
    if (uart_driver != DRV_INT14)       /* AH=0Bh does not wait, so a dead line cannot hang us */
        while (int14(0x0B00 | c, 0) == 0 && SINCE(start) < 36)
            ;
    else
        int14(0x0100 | c, 0);
    moved |= UL_SD;
}

/* ---- the serial chip ---- */

void uart_table(const char *addr, int stride, const int *irqs, unsigned *out)
{
    int i;
    for (i = 0; i < 4; i++) {
        unsigned a = (unsigned)strtoul(addr + i * stride, NULL, 16);
        if (a >= 0x100 && irqs[i] >= 2 && irqs[i] <= 7 && !opened) {
            port_base[i] = a;
            port_irq[i] = irqs[i];
        }
        if (out != NULL)
            out[i] = port_base[i];
    }
}

unsigned uart_base(int port) { return port_base[(port - 1) & 3]; }
int uart_irq(int port) { return port_irq[(port - 1) & 3]; }

int uart_probe(int port)
{
    unsigned b = uart_base(port);
    outp(b + 7, 0x5A);
    return inp(b + 7) == 0x5A;
}

static volatile int irq_seen;
static void __interrupt __far irq_isr(void)
{
    irq_seen = 1;
    outp(0x20, 0x20);
}

/* Lets the chip interrupt because it can send, and sees which line moves. */
int uart_find_irq(int port)
{
    unsigned b = uart_base(port);
    int n, found = 0;
    unsigned char pic, ier, mcr;
    void (__interrupt __far *old)();
    unsigned long t;
    if (opened || !uart_probe(port))
        return 0;
    ier = (unsigned char)inp(b + R_IER);
    mcr = (unsigned char)inp(b + R_MCR);
    for (n = 3; n <= 7 && !found; n++) {
        if (n == 6)             /* the floppy drive's */
            continue;
        irq_seen = 0;
        old = _dos_getvect(8 + n);
        pic = (unsigned char)inp(0x21);
        _disable();
        _dos_setvect(8 + n, irq_isr);
        outp(0x21, pic & ~(1 << n));
        _enable();
        outp(b + R_MCR, mcr | MCR_OUT2);
        outp(b + R_IER, 0);
        outp(b + R_IER, 2);
        t = *BIOS_TICKS;
        while (!irq_seen && SINCE(t) < 4)
            ;
        outp(b + R_IER, 0);
        inp(b + R_IIR);
        if (irq_seen)
            found = n;
        _disable();
        outp(0x21, pic);
        _dos_setvect(8 + n, old);
        _enable();
    }
    outp(b + R_IER, ier);
    outp(b + R_MCR, mcr);
    return found;
}

/* The interrupt routine is about to leave memory, or has come back. */
void uart_suspend(int on)
{
    if (!opened || uart_driver != DRV_UART)
        return;
    _disable();
    if (on) {
        outp(base + R_IER, 0);
        outp(0x21, inp(0x21) | (1 << irq));
        _dos_setvect(8 + irq, old_vect);
    } else {
        _dos_setvect(8 + irq, uart_isr);
        outp(0x21, inp(0x21) & ~(1 << irq));
        inp(base + R_LSR);
        inp(base + R_MSR);
        outp(base + R_MCR, inp(base + R_MCR) | MCR_DTR | MCR_RTS | MCR_OUT2);
        outp(base + R_IER, 0x05);
    }
    _enable();
}

void uart_rate(unsigned long baud)
{
    unsigned divisor;
    unsigned char lcr;
    if (!opened || uart_driver != DRV_UART || baud == 0 || baud > 115200UL)
        return;
    divisor = (unsigned)(115200UL / baud);
    lcr = (unsigned char)inp(base + R_LCR);
    _disable();
    outp(base + R_LCR, lcr | 0x80);
    outp(base + 0, divisor & 0xFF);
    outp(base + 1, divisor >> 8);
    outp(base + R_LCR, lcr);
    _enable();
}

void uart_rts(int on)
{
    if (!opened || uart_driver != DRV_UART || rts_low)
        return;
    outp(base + R_MCR, on ? inp(base + R_MCR) | MCR_RTS : inp(base + R_MCR) & ~MCR_RTS);
}

int uart_open(int port, unsigned long baud, int databits, char parity, int stopbits)
{
    unsigned divisor;
    unsigned char lcr;

    if (opened || port < 1 || port > 4 || baud == 0 || baud > 115200UL)
        return -1;
    if (uart_driver != DRV_UART)
        return drv_open(port, baud, databits, parity, stopbits);
    base = port_base[port - 1];
    irq = port_irq[port - 1];

    /* scratch register test: is there a UART here at all? */
    outp(base + 7, 0x5A);
    if (inp(base + 7) != 0x5A)
        return -2;

    saved_ier = (unsigned char)inp(base + R_IER);
    saved_lcr = (unsigned char)inp(base + R_LCR);
    saved_mcr = (unsigned char)inp(base + R_MCR);
    outp(base + R_LCR, saved_lcr | 0x80);
    saved_dll = (unsigned char)inp(base + 0);
    saved_dlm = (unsigned char)inp(base + 1);

    divisor = (unsigned)(115200UL / baud);
    outp(base + 0, divisor & 0xFF);
    outp(base + 1, divisor >> 8);

    lcr = (unsigned char)((databits - 5) & 3);
    if (stopbits == 2)
        lcr |= 4;
    switch (parity) {
    case 'E': case 'e': lcr |= 0x18; break;
    case 'O': case 'o': lcr |= 0x08; break;
    case 'M': case 'm': lcr |= 0x28; break;
    case 'S': case 's': lcr |= 0x38; break;
    }
    outp(base + R_LCR, lcr);

    outp(base + R_FCR, 0xC7);       /* enable, clear, trigger at 14 */
    fifo = (inp(base + R_IIR) & 0xC0) == 0xC0;
    if (!fifo)
        outp(base + R_FCR, 0);

    rx_head = rx_tail = 0;
    overruns = 0;
    rts_low = 0;

    _disable();
    old_vect = _dos_getvect(8 + irq);
    _dos_setvect(8 + irq, uart_isr);
    saved_pic = (unsigned char)inp(0x21);
    outp(0x21, saved_pic & ~(1 << irq));
    _enable();

    inp(base + R_LSR);
    inp(base + R_MSR);
    inp(base + R_DATA);
    outp(base + R_MCR, MCR_DTR | MCR_RTS | MCR_OUT2);
    outp(base + R_IER, 0x05);       /* receive data and line status */
    opened = 1;
    return 0;
}

static void shut_down(int keep_line);

void uart_close(void) { shut_down(0); }
void uart_detach(void) { shut_down(1); }

static void shut_down(int keep_line)
{
    unsigned long start;
    if (!opened)
        return;
    if (uart_driver != DRV_UART) {
        if (uart_driver != DRV_INT14) {
            if (!keep_line)
                int14(0x0600, 0);
            int14(0x0500, 0);
        }
        opened = 0;
        return;
    }
    /* clearing the FIFO below would discard anything still going out */
    start = *BIOS_TICKS;
    while ((inp(base + R_LSR) & 0x40) == 0 && SINCE(start) < 9)
        ;
    _disable();
    outp(base + R_IER, saved_ier);
    outp(0x21, (inp(0x21) & ~(1 << irq)) | (saved_pic & (1 << irq)));
    _dos_setvect(8 + irq, old_vect);
    _enable();
    outp(base + R_FCR, 0);
    outp(base + R_LCR, saved_lcr | 0x80);
    outp(base + 0, saved_dll);
    outp(base + 1, saved_dlm);
    outp(base + R_LCR, saved_lcr);
    outp(base + R_MCR, keep_line ? (MCR_DTR | MCR_RTS) : saved_mcr);
    opened = 0;
}

int uart_is_open(void) { return opened; }
int uart_has_fifo(void) { return fifo; }
unsigned long uart_overruns(void) { return overruns; }

unsigned uart_waiting(void)
{
    if (uart_driver != DRV_UART)
        return opened && (int14(0x0300, 0) & 0x0100) ? 1 : 0;
    return (rx_head - rx_tail) & RX_MASK;
}

void uart_flush(void)
{
    while (uart_getc() >= 0)
        ;
}

int uart_getc(void)
{
    int c;
    if (uart_driver != DRV_UART)
        return opened ? drv_getc() : -1;
    if (rx_head == rx_tail)
        return -1;
    c = rx[rx_tail];
    moved |= UL_RD;
    rx_tail = (rx_tail + 1) & RX_MASK;
    if (rts_low && ((rx_head - rx_tail) & RX_MASK) < RX_LOW) {
        rts_low = 0;
        outp(base + R_MCR, inp(base + R_MCR) | MCR_RTS);
    }
    return c;
}

/* Honours CTS, which a modem may hold low for a while when its buffers fill.
 * After one long wait CTS is ignored until it is next seen high, so a cable
 * without handshaking lines costs a second once rather than on every byte. */
void uart_putc(unsigned char c)
{
    static int ignore_cts;
    unsigned long start;

    if (!opened)
        return;
    if (uart_driver != DRV_UART) {
        drv_putc(c);
        return;
    }
    start = *BIOS_TICKS;
    if (inp(base + R_MSR) & 0x10) {
        ignore_cts = 0;
    } else if (!ignore_cts) {
        while ((inp(base + R_MSR) & 0x10) == 0) {
            if (SINCE(start) >= 18) {
                ignore_cts = 1;
                break;
            }
        }
    }
    start = *BIOS_TICKS;
    while ((inp(base + R_LSR) & 0x20) == 0 && SINCE(start) < 4)
        ;
    outp(base + R_DATA, c);
    moved |= UL_SD;
}

void uart_puts(const char *s)
{
    while (*s)
        uart_putc((unsigned char)*s++);
}

unsigned uart_lights(void)
{
    unsigned v = moved;
    if (!opened)
        return 0;
    moved = 0;
    if (uart_driver != DRV_UART)
        return v | (int14(0x0300, 0) & 0x80 ? UL_CD : 0) | UL_CTS | UL_DSR | UL_RTS | (drv_dtr ? UL_DTR : 0);
    v |= (inp(base + R_MSR) >> 4) & 15;
    if (inp(base + R_MCR) & MCR_DTR)
        v |= UL_DTR;
    if (inp(base + R_MCR) & MCR_RTS)
        v |= UL_RTS;
    return v;
}

int uart_carrier(void)
{
    if (opened && uart_driver != DRV_UART)
        return (int14(0x0300, 0) & 0x80) != 0;
    return opened && (inp(base + R_MSR) & 0x80) != 0;
}

/* About a quarter of a second of break, for Ctrl-End. */
void uart_break(void)
{
    unsigned long t = *BIOS_TICKS;
    if (!opened)
        return;
    if (uart_driver != DRV_UART) {
        if (uart_driver != DRV_INT14) {
            int14(0x1A01, 0);
            while (SINCE(t) < 5)
                ;
            int14(0x1A00, 0);
        }
        return;
    }
    outp(base + R_LCR, inp(base + R_LCR) | 0x40);
    while (SINCE(t) < 5)
        ;
    outp(base + R_LCR, inp(base + R_LCR) & ~0x40);
}

void uart_dtr(int on)
{
    unsigned char m;
    if (!opened)
        return;
    if (uart_driver != DRV_UART) {
        drv_dtr = on;
        if (uart_driver != DRV_INT14)
            int14(on ? 0x0601 : 0x0600, 0);
        return;
    }
    m = (unsigned char)inp(base + R_MCR);
    outp(base + R_MCR, on ? (m | MCR_DTR) : (m & ~MCR_DTR));
}
