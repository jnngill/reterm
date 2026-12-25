/* Interrupt-driven 8250/16450/16550 serial driver. */
#ifndef UART_H
#define UART_H

/* What moves the bytes: RETERM's own driver, a resident FOSSIL (X00, BNU, or
 * cFos for ISDN), or the BIOS. */
enum { DRV_UART, DRV_FOSSIL, DRV_INT14, DRV_CFOS };
extern int uart_driver;

/* Addresses as hex text, one every stride characters, and interrupts. */
void uart_table(const char *addr, int stride, const int *irqs, unsigned *out);
unsigned uart_base(int port);
int  uart_irq(int port);
int  uart_probe(int port);              /* 1 when there is a serial chip */
int  uart_find_irq(int port);           /* 0 when none answers */
void uart_suspend(int on);              /* around a program that takes our memory */
void uart_rate(unsigned long baud);     /* another speed on the open port */
void uart_rts(int on);
int  uart_open(int port, unsigned long baud, int databits, char parity, int stopbits);
void uart_close(void);
void uart_detach(void);               /* close, leaving DTR and RTS up */
int  uart_is_open(void);
unsigned uart_waiting(void);
void uart_flush(void);
int  uart_getc(void);               /* -1 when nothing is waiting */
void uart_putc(unsigned char c);
void uart_puts(const char *s);
int  uart_carrier(void);
/* Line states for the modem lights; the last two say whether bytes went out or
 * came in since the previous call. */
enum { UL_CTS = 1, UL_DSR = 2, UL_RI = 4, UL_CD = 8, UL_DTR = 16, UL_RTS = 32, UL_SD = 64, UL_RD = 128 };
unsigned uart_lights(void);
void uart_dtr(int on);
void uart_break(void);
int  uart_has_fifo(void);
unsigned long uart_overruns(void);

#ifdef RETERM_WIN
/* Windows only: a line can also be a telnet or SSH connection. See win/line.c. */
enum { NET_NONE, NET_TELNET, NET_SSH, NET_TCP };
#define TELNET_PORT 256                 /* a port with a modem in it that dials addresses */
void line_terminal(const char *term, int cols, int rows);       /* what such a call says of us */
int  uart_keep(int port, unsigned long baud, int databits, char parity, int stopbits);
                                        /* 1 when that port is open, now with these settings */
unsigned long uart_dtr_age(void);       /* milliseconds since DTR of a COM port went up */
int  uart_net(void);                    /* the kind of line that is open */
const char *uart_net_name(void);
const char *uart_text(int c);           /* a byte for the terminal: UTF-8 becomes CP437 */
void uart_putkey(unsigned char c);      /* and a typed character the other way */
void uart_screen(int cols, int rows);   /* tells the other end about the window */
#endif

#endif
