/* The line for Windows, in place of src/uart.c: a COM port, or a telnet, SSH or plain TCP
 * connection. Threads move the bytes, so the program can be busy without losing any.
 *
 * The telnet port is a line with a modem in it that knows AT commands and dials addresses.
 *
 * RETERM_COM1=host:port in the environment (also COM2 and so on) makes that COM port a
 * serial port on a network, with the bytes as they are; the test suites use it too. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define RETERM_WIN 1
#include "../src/uart.h"
#include "win.h"

#define RX_SIZE 65536
#define TX_SIZE 16384

typedef struct line {
    LONG refs;
    int kind, com;              /* com: also when it is a port on a network */
    HANDLE port;
    SOCKET sock;
    HANDLE wake, sock_event, room, idle;
    CRITICAL_SECTION cs;
    unsigned char rx[RX_SIZE], tx[TX_SIZE];
    unsigned rx_head, rx_n, tx_head, tx_n;
    volatile int stop, drain, state, cts_flow, sending;
    /* the call */
    char host[128], user[64], pass[128], term[16];
    int tcp_port, cols, rows, resized;
    char status[128];
    /* a question for the person */
    int asking, answer;
    char ask_title[64], ask_text[600], ask_reply[128];
    HANDLE answered;
    /* telnet */
    int iac_seen, iac, verb, sb_n, will, did, offered, last_cr, tx_cr;
    unsigned got;
    unsigned char sb[64];
    /* the telnet port */
    int modem, no_echo, quiet, digits, plus, timed_out;
    volatile int online, ebb, hang;     /* ebb: the call is over, its last text not yet read */
    unsigned long baud;
    ULONGLONG typed;
    unsigned char s_reg[32];
} line;

static line *cur;
static ULONGLONG dtr_up;
int uart_driver;
static volatile int moved;
static int stuck;
static int text_mode, text_score;
static unsigned long lost;

/* ---- shared by all kinds ---- */

static void unref(line *l)
{
    if (InterlockedDecrement(&l->refs) > 0)
        return;
    CloseHandle(l->wake);
    CloseHandle(l->room);
    CloseHandle(l->idle);
    CloseHandle(l->answered);
    if (l->sock_event)
        WSACloseEvent(l->sock_event);
    DeleteCriticalSection(&l->cs);
    SecureZeroMemory(l, sizeof *l);     /* it held a password */
    free(l);
}

static line *new_line(int kind)
{
    static int started;
    line *l;
    if (!started) {
        WSADATA w;
        WSAStartup(MAKEWORD(2, 2), &w);
        started = 1;
    }
    l = calloc(1, sizeof *l);
    if (l == NULL)
        return NULL;
    l->refs = 1;
    l->kind = kind;
    l->sock = INVALID_SOCKET;
    l->port = INVALID_HANDLE_VALUE;
    l->wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    l->room = CreateEventW(NULL, FALSE, FALSE, NULL);
    l->idle = CreateEventW(NULL, FALSE, FALSE, NULL);
    l->answered = CreateEventW(NULL, FALSE, FALSE, NULL);
    InitializeCriticalSection(&l->cs);
    return l;
}

int ln_stopping(line *l) { return l->stop; }
int ln_draining(line *l) { return l->drain && l->tx_n == 0; }
const char *ln_host(line *l) { return l->host; }
int ln_port(line *l) { return l->tcp_port; }
const char *ln_user(line *l) { return l->user; }
const char *ln_pass(line *l) { return l->pass; }
const char *ln_term(line *l) { return l->term; }

void ln_status(line *l, const char *fmt, ...)
{
    va_list a;
    EnterCriticalSection(&l->cs);
    va_start(a, fmt);
    vsnprintf(l->status, sizeof l->status, fmt, a);
    va_end(a);
    LeaveCriticalSection(&l->cs);
    win_wake();
}

void ln_up(line *l)
{
    l->state = LS_UP;
    win_wake();
}

int ln_rx_room(line *l) { return (int)(RX_SIZE - l->rx_n); }

void ln_rx(line *l, const char *p, int n)
{
    EnterCriticalSection(&l->cs);
    while (n-- > 0 && l->rx_n < RX_SIZE) {
        l->rx[(l->rx_head + l->rx_n) % RX_SIZE] = (unsigned char)*p++;
        l->rx_n++;
    }
    if (n >= 0)
        lost += n + 1;
    LeaveCriticalSection(&l->cs);
    win_wake();
}

int ln_tx(line *l, char *p, int n)
{
    int i;
    EnterCriticalSection(&l->cs);
    for (i = 0; i < n && l->tx_n > 0; i++) {
        p[i] = (char)l->tx[l->tx_head];
        l->tx_head = (l->tx_head + 1) % TX_SIZE;
        l->tx_n--;
    }
    LeaveCriticalSection(&l->cs);
    if (i > 0)
        SetEvent(l->room);
    return i;
}

int ln_resized(line *l, int *cols, int *rows)
{
    int r;
    EnterCriticalSection(&l->cs);
    r = l->resized;
    l->resized = 0;
    *cols = l->cols;
    *rows = l->rows;
    LeaveCriticalSection(&l->cs);
    return r;
}

/* Waits for the socket, something to send, or the end. */
int ln_wait(line *l, int want_write, int ms)
{
    HANDLE h[2];
    WSANETWORKEVENTS ev;
    h[0] = l->wake;
    h[1] = l->sock_event;
    WSAEventSelect(l->sock, l->sock_event, FD_READ | FD_CLOSE | FD_CONNECT | (want_write ? FD_WRITE : 0));
    WaitForMultipleObjects(2, h, FALSE, ms);
    WSAEnumNetworkEvents(l->sock, l->sock_event, &ev);
    return !l->stop;
}

/* The person's answer to a question; called on the line's own thread. */
int ln_ask(line *l, int what, const char *title, const char *text, char *out, int size)
{
    int yes;
    EnterCriticalSection(&l->cs);
    snprintf(l->ask_title, sizeof l->ask_title, "%s", title);
    snprintf(l->ask_text, sizeof l->ask_text, "%s", text);
    l->ask_reply[0] = 0;
    l->asking = what;
    l->state = LS_ASK;
    LeaveCriticalSection(&l->cs);
    win_wake();
    while (!l->stop && WaitForSingleObject(l->answered, 200) == WAIT_TIMEOUT)
        ;
    EnterCriticalSection(&l->cs);
    yes = !l->stop && l->answer;
    if (out != NULL)
        snprintf(out, size, "%s", l->ask_reply);
    SecureZeroMemory(l->ask_reply, sizeof l->ask_reply);
    l->asking = ASK_NONE;
    LeaveCriticalSection(&l->cs);
    return yes;
}

int line_asks(char *title, int size)
{
    int a = 0;
    if (cur == NULL)
        return ASK_NONE;
    EnterCriticalSection(&cur->cs);
    if (cur->state == LS_ASK) {
        a = cur->asking;
        snprintf(title, size, "%s", cur->ask_title);
    }
    LeaveCriticalSection(&cur->cs);
    return a;
}

void line_answer(int yes, const char *text)
{
    if (cur == NULL)
        return;
    EnterCriticalSection(&cur->cs);
    cur->answer = yes;
    snprintf(cur->ask_reply, sizeof cur->ask_reply, "%s", text);
    cur->state = LS_CALLING;
    LeaveCriticalSection(&cur->cs);
    SetEvent(cur->answered);
}

int line_state(char *text, int size)
{
    int s;
    if (cur == NULL) {
        text[0] = 0;
        return LS_CLOSED;
    }
    EnterCriticalSection(&cur->cs);
    s = cur->state;
    snprintf(text, size, "%s", s == LS_ASK ? cur->ask_text : cur->status);
    LeaveCriticalSection(&cur->cs);
    return s;
}

/* ---- telnet ----
 * Nothing is taken for telnet until the other end speaks it, so a plain TCP service at
 * the same address works as well. */

enum { T_SE = 240, T_BRK = 243, T_SB = 250, T_WILL, T_WONT, T_DO, T_DONT, T_IAC };
enum { O_BINARY_ = 0, O_ECHO = 1, O_SGA = 3, O_TTYPE = 24, O_NAWS = 31 };
#define BIT(o) ((o) < 32 ? 1u << (o) : 0u)

typedef struct { char p[TX_SIZE * 2 + 256]; int n, at; } outbuf;

static void out_bytes(outbuf *o, const unsigned char *p, int n)
{
    if (o->n + n <= (int)sizeof o->p) {
        memcpy(o->p + o->n, p, n);
        o->n += n;
    }
}

static void say(outbuf *o, int verb, int opt)
{
    unsigned char b[3];
    b[0] = T_IAC;
    b[1] = (unsigned char)verb;
    b[2] = (unsigned char)opt;
    out_bytes(o, b, 3);
}

static void say_size(line *l, outbuf *o)
{
    unsigned char b[16];
    int n = 0, i, v[4];
    v[0] = l->cols >> 8; v[1] = l->cols & 255; v[2] = l->rows >> 8; v[3] = l->rows & 255;
    b[n++] = T_IAC; b[n++] = T_SB; b[n++] = O_NAWS;
    for (i = 0; i < 4; i++) {
        b[n++] = (unsigned char)v[i];
        if (v[i] == T_IAC)
            b[n++] = T_IAC;
    }
    b[n++] = T_IAC; b[n++] = T_SE;
    out_bytes(o, b, n);
}

static void option(line *l, outbuf *o, int verb, int opt)
{
    unsigned bit = BIT(opt);
    if (verb == T_DO) {
        if (opt == O_BINARY_ || opt == O_SGA || opt == O_TTYPE || opt == O_NAWS) {
            if (!(l->will & bit)) {
                l->will |= bit;
                say(o, T_WILL, opt);
            }
            if (opt == O_NAWS)
                say_size(l, o);
        } else {
            say(o, T_WONT, opt);
        }
    } else if (verb == T_DONT) {
        if (l->will & bit)
            say(o, T_WONT, opt);
        l->will &= ~bit;
    } else if (verb == T_WILL) {
        if (opt == O_BINARY_ || opt == O_SGA || opt == O_ECHO) {
            if (!(l->did & bit)) {
                l->did |= bit;
                say(o, T_DO, opt);
            }
        } else {
            say(o, T_DONT, opt);
        }
    } else {
        if (l->did & bit)
            say(o, T_DONT, opt);
        l->did &= ~bit;
    }
}

/* Files need all eight bits both ways. A yes to these comes back without a reply. */
static void offer_binary(line *l, outbuf *o)
{
    l->offered = 1;
    if (!(l->will & BIT(O_BINARY_)))
        say(o, T_WILL, O_BINARY_);
    if (!(l->did & BIT(O_BINARY_)))
        say(o, T_DO, O_BINARY_);
}

/* What is confirmed after our offer counts as agreed. */
static int binary_in, binary_out;

static void telnet_in(line *l, outbuf *o, const unsigned char *p, int n)
{
    static char out[8192 + 8];
    int k = 0, c;
    while (n-- > 0) {
        c = *p++;
        l->got++;
        switch (l->iac) {
        case 0:
            if (c == T_IAC && l->kind == NET_TELNET && (l->iac_seen || l->got < 8192)) {
                l->iac = 1;
            } else if (c == 0 && l->last_cr && l->iac_seen && !binary_in) {
                l->last_cr = 0;         /* CR NUL is a plain CR */
            } else {
                l->last_cr = c == '\r';
                out[k++] = (char)c;
            }
            break;
        case 1:
            l->iac = 0;
            if (c >= T_WILL && c <= T_DONT) {
                l->iac_seen = 1;
                l->verb = c;
                l->iac = 2;
            } else if (c == T_SB) {
                l->iac_seen = 1;
                l->sb_n = 0;
                l->iac = 3;
            } else if (c == T_IAC) {
                out[k++] = (char)T_IAC;
                if (!l->iac_seen)       /* two real bytes from a plain service */
                    out[k++] = (char)T_IAC;
            } else if (!l->iac_seen) {
                out[k++] = (char)T_IAC;
                out[k++] = (char)c;
            }
            break;
        case 2:
            l->iac = 0;
            if (c == O_BINARY_ && l->verb == T_WILL)
                binary_in = 1;
            if (c == O_BINARY_ && l->verb == T_WONT)
                binary_in = 0;
            if (c == O_BINARY_ && l->verb == T_DO)
                binary_out = 1;
            if (c == O_BINARY_ && l->verb == T_DONT)
                binary_out = 0;
            if (c == O_BINARY_ && l->offered) {
                if (l->verb == T_DO)
                    l->will |= BIT(c);
                if (l->verb == T_WILL)
                    l->did |= BIT(c);
            }
            option(l, o, l->verb, c);
            if (!l->offered)
                offer_binary(l, o);
            break;
        case 3:
            if (c == T_IAC)
                l->iac = 4;
            else if (l->sb_n < (int)sizeof l->sb)
                l->sb[l->sb_n++] = (unsigned char)c;
            break;
        case 4:
            l->iac = 3;
            if (c == T_SE) {
                l->iac = 0;
                if (l->sb_n >= 2 && l->sb[0] == O_TTYPE && l->sb[1] == 1) {
                    unsigned char b[40];
                    int m = snprintf((char *)b, sizeof b, "\xFF\xFA\x18%c%s\xFF\xF0", 0, l->term);
                    out_bytes(o, b, m);
                }
            } else if (l->sb_n < (int)sizeof l->sb) {
                l->sb[l->sb_n++] = (unsigned char)c;
            }
            break;
        }
        if (k >= 8192) {
            ln_rx(l, out, k);
            k = 0;
        }
    }
    if (k > 0)
        ln_rx(l, out, k);
}

static void telnet_out(line *l, outbuf *o, const char *p, int n)
{
    static const unsigned char nul = 0, iac = T_IAC;
    while (n-- > 0) {
        unsigned char c = (unsigned char)*p++;
        out_bytes(o, &c, 1);
        if (!l->iac_seen || l->kind != NET_TELNET)
            continue;
        if (c == T_IAC)
            out_bytes(o, &iac, 1);
        else if (c == '\r' && !binary_out)
            out_bytes(o, &nul, 1);
    }
}

/* +++ with a second of silence around it brings the modem of the telnet port back. */
static void watch_plus(line *l, const char *p, int n)
{
    ULONGLONG now = GetTickCount64();
    int i;
    for (i = 0; i < n && p[i] == '+'; i++)
        ;
    if (i == n && l->plus + n <= 3 && (l->plus > 0 || now - l->typed >= 1000))
        l->plus += n;
    else
        l->plus = 0;
    l->typed = now;
}

/* Moves bytes until either side ends it, and then returns 0; 1 for +++. Shared by telnet
 * and plain TCP. */
static int tcp_run(line *l, outbuf *o)
{
    char buf[8192];
    int n, busy, cols, rows;
    ULONGLONG hung = 0;
    ln_up(l);
    while (!l->stop) {
        busy = 0;
        if (l->modem) {
            if (l->plus == 3 && GetTickCount64() - l->typed >= 1000) {
                l->plus = 0;
                return 1;
            }
            if (l->hang) {              /* DTR is down: what was typed goes out if it can */
                if (hung == 0)
                    hung = GetTickCount64();
                if ((l->tx_n == 0 && o->n == 0) || GetTickCount64() - hung > 300)
                    break;
            }
        }
        if (ln_rx_room(l) >= 2 * (int)sizeof buf) {
            n = recv(l->sock, buf, sizeof buf, 0);
            if (n > 0) {
                telnet_in(l, o, (unsigned char *)buf, n);
                busy = 1;
            } else if (n == 0 || WSAGetLastError() != WSAEWOULDBLOCK) {
                break;
            }
        }
        if (l->iac_seen && ln_resized(l, &cols, &rows) && (l->will & BIT(O_NAWS)))
            say_size(l, o);
        l->sending = 1;
        if (o->n - o->at < 512 && (n = ln_tx(l, buf, 4096)) > 0) {
            if (l->modem)
                watch_plus(l, buf, n);
            memmove(o->p, o->p + o->at, o->n - o->at);
            o->n -= o->at;
            o->at = 0;
            telnet_out(l, o, buf, n);
        }
        if (o->at < o->n) {
            n = send(l->sock, o->p + o->at, o->n - o->at, 0);
            if (n > 0) {
                o->at += n;
                busy = 1;
            } else if (WSAGetLastError() != WSAEWOULDBLOCK) {
                break;
            }
        }
        if (o->at == o->n) {
            o->at = o->n = 0;
            l->sending = 0;
            SetEvent(l->idle);
            if (ln_draining(l))
                break;
        }
        if (!busy)
            ln_wait(l, o->n > 0, ln_rx_room(l) < 2 * (int)sizeof buf ? 5 : l->plus == 3 || l->hang ? 50 : 1000);
    }
    l->sending = 0;
    return 0;
}

/* ---- calling ---- */

/* The person has given up: the line is closed, or for the telnet port DTR is down or
 * something was typed, as it stops a modem that dials. */
static int given_up(line *l)
{
    int yes;
    if (l->stop || !l->modem)
        return l->stop;
    EnterCriticalSection(&l->cs);
    while (l->tx_n > 0 && l->tx[l->tx_head] == '\n') {
        l->tx_head = (l->tx_head + 1) % TX_SIZE;
        l->tx_n--;
    }
    yes = l->hang || l->tx_n > 0;
    LeaveCriticalSection(&l->cs);
    return yes;
}

static int tcp_connect(line *l)
{
    struct addrinfo hints, *list, *a;
    char service[12];
    int rc, err = 0;
    u_long on = 1;
    BOOL yes = TRUE;

    memset(&hints, 0, sizeof hints);
    hints.ai_socktype = SOCK_STREAM;
    snprintf(service, sizeof service, "%d", l->tcp_port);
    ln_status(l, "Looking up %s", l->host);
    rc = getaddrinfo(l->host, service, &hints, &list);
    if (given_up(l)) {
        if (rc == 0)
            freeaddrinfo(list);
        return 0;
    }
    if (rc != 0) {
        ln_status(l, "No such address: %s", l->host);
        return 0;
    }
    for (a = list; a != NULL && !given_up(l); a = a->ai_next) {
        fd_set w, e;
        ULONGLONG began = GetTickCount64();
        l->sock = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (l->sock == INVALID_SOCKET)
            continue;
        ioctlsocket(l->sock, FIONBIO, &on);
        ln_status(l, "Calling %s, port %d", l->host, l->tcp_port);
        if (connect(l->sock, a->ai_addr, (int)a->ai_addrlen) == 0)
            break;
        err = WSAGetLastError();
        rc = 0;
        while (err == WSAEWOULDBLOCK && !given_up(l) && rc == 0 && GetTickCount64() - began < 30000) {
            struct timeval t = { 0, 100000 };
            FD_ZERO(&w);
            FD_ZERO(&e);
            FD_SET(l->sock, &w);
            FD_SET(l->sock, &e);
            rc = select(0, NULL, &w, &e, &t);
        }
        if (rc > 0 && FD_ISSET(l->sock, &w))
            break;
        if (rc > 0) {
            int n = sizeof err;
            getsockopt(l->sock, SOL_SOCKET, SO_ERROR, (char *)&err, &n);
        } else {
            err = WSAETIMEDOUT;
        }
        closesocket(l->sock);
        l->sock = INVALID_SOCKET;
    }
    freeaddrinfo(list);
    l->timed_out = err == WSAETIMEDOUT;
    if (l->sock == INVALID_SOCKET || l->stop) {
        ln_status(l, err == WSAECONNREFUSED ? "Nothing answers on port %d there" : err == WSAETIMEDOUT
                  ? "No answer on port %d" : "Port %d cannot be reached", l->tcp_port);
        return 0;
    }
    setsockopt(l->sock, IPPROTO_TCP, TCP_NODELAY, (char *)&yes, sizeof yes);
    setsockopt(l->sock, SOL_SOCKET, SO_KEEPALIVE, (char *)&yes, sizeof yes);
    return 1;
}

static unsigned __stdcall net_thread(void *arg)
{
    line *l = arg;
    outbuf *o;
    int was_up;
    l->sock_event = WSACreateEvent();
    if (tcp_connect(l)) {
        if (l->kind == NET_SSH)
            ssh_run(l, l->sock);
        else if ((o = calloc(1, sizeof *o)) != NULL) {
            binary_in = binary_out = 0;
            tcp_run(l, o);
            free(o);
        }
    }
    was_up = l->state == LS_UP;
    if (l->sock != INVALID_SOCKET) {
        WSAEventSelect(l->sock, l->sock_event, 0);
        shutdown(l->sock, SD_SEND);
        closesocket(l->sock);
        l->sock = INVALID_SOCKET;
    }
    EnterCriticalSection(&l->cs);
    l->state = was_up ? LS_ENDED : LS_FAILED;
    LeaveCriticalSection(&l->cs);
    SetEvent(l->room);
    SetEvent(l->idle);
    win_wake();
    unref(l);
    return 0;
}

int line_call(int kind, const char *host, int port, const char *user, const char *pass,
              const char *term, int cols, int rows, int text)
{
    line *l;
    HANDLE t;
    uart_close();
    l = new_line(kind);
    if (l == NULL)
        return 0;
    snprintf(l->host, sizeof l->host, "%s", host);
    snprintf(l->user, sizeof l->user, "%s", user);
    snprintf(l->pass, sizeof l->pass, "%s", pass);
    snprintf(l->term, sizeof l->term, "%s", term);
    l->tcp_port = port;
    l->cols = cols;
    l->rows = rows;
    l->state = LS_CALLING;
    text_mode = text;
    text_score = 0;
    stuck = 0;
    lost = 0;
    l->refs++;
    cur = l;
    t = (HANDLE)_beginthreadex(NULL, 0, net_thread, l, 0, NULL);
    if (t == NULL) {
        unref(l);
        unref(l);
        cur = NULL;
        return 0;
    }
    CloseHandle(t);
    return 1;
}

/* ---- the telnet port ----
 * To the program it is a serial port with a modem: AT commands, CONNECT, NO CARRIER, +++,
 * carrier and DTR. The modem dials addresses. It does not answer calls. */

enum { M_OK, M_CONNECT, M_RING, M_NO_CARRIER, M_ERROR, M_NO_ANSWER = 8 };

static void modem_text(line *l, const char *s)
{
    char b[300];
    int n = snprintf(b, sizeof b, "\r\n%s\r\n", s);
    ln_rx(l, b, n < (int)sizeof b ? n : (int)sizeof b - 1);
}

static void modem_says(line *l, int code)
{
    static const char *const words[] = { "OK", "CONNECT", "RING", "NO CARRIER", "ERROR", "", "", "", "NO ANSWER" };
    char s[40];
    if (l->quiet)
        return;
    if (l->digits) {
        ln_rx(l, s, snprintf(s, sizeof s, "%d\r", code));
    } else if (code == M_CONNECT) {
        snprintf(s, sizeof s, "CONNECT %lu", l->baud);
        modem_text(l, s);
    } else {
        modem_text(l, words[code]);
    }
}

static void modem_defaults(line *l)
{
    l->no_echo = l->quiet = l->digits = 0;
    memset(l->s_reg, 0, sizeof l->s_reg);
}

static void modem_drop(line *l)
{
    if (l->sock != INVALID_SOCKET) {
        WSAEventSelect(l->sock, l->sock_event, 0);
        shutdown(l->sock, SD_SEND);
        closesocket(l->sock);
        l->sock = INVALID_SOCKET;
    }
    l->online = 0;
}

/* Takes the call until it ends or +++ comes. */
static void modem_online(line *l, outbuf *o)
{
    l->plus = 0;
    l->typed = GetTickCount64();
    l->online = 1;
    modem_says(l, M_CONNECT);
    if (tcp_run(l, o)) {
        modem_says(l, M_OK);
        return;
    }
    l->ebb = !l->hang;
    modem_drop(l);
    l->hang = 0;
    if (!l->stop)
        modem_says(l, M_NO_CARRIER);
}

/* What follows ATD: 1 when it is an address, else 0. */
static int modem_address(line *l, const char *s)
{
    char all[200], *p = all, *end;
    int n = 0, dots = 0, alpha = 0;
    while (*s == ' ')
        s++;
    if (toupper((unsigned char)*s) == 'T' || toupper((unsigned char)*s) == 'P')
        s++;                            /* tone or pulse */
    for (; *s && *s != ';' && n < (int)sizeof all - 1; s++)
        if (*s != ' ' && *s != '"')
            all[n++] = *s;
    all[n] = 0;
    if (_strnicmp(p, "telnet:", 7) == 0)
        p += 7;
    while (*p == '/')
        p++;
    l->tcp_port = 23;
    if ((end = strchr(p, '/')) != NULL)
        *end = 0;
    if (*p == '[' && (end = strchr(p, ']')) != NULL) {
        *end++ = 0;
        p++;
        alpha = 1;
    } else {
        end = strchr(p, ':');
        for (n = 0; p[n] && p + n != end; n++) {
            alpha |= isalpha((unsigned char)p[n]) != 0;
            dots += p[n] == '.';
        }
    }
    if (end != NULL && *end == ':') {
        l->tcp_port = atoi(end + 1);
        *end = 0;
    }
    snprintf(l->host, sizeof l->host, "%s", p);
    return *p && (alpha || dots == 3) && l->tcp_port > 0 && l->tcp_port < 65536;
}

static void modem_dial(line *l, outbuf *o, const char *s)
{
    char why[128];
    if (l->online) {
        modem_says(l, M_ERROR);
        return;
    }
    if (!modem_address(l, s)) {
        if (!l->quiet && !l->digits)
            modem_text(l, "This port calls addresses, such as ATDT bbs.example.com:23");
        modem_says(l, M_NO_CARRIER);
        return;
    }
    l->iac_seen = l->iac = l->sb_n = l->will = l->did = l->offered = l->last_cr = 0;
    l->got = 0;
    l->timed_out = 0;
    binary_in = binary_out = 0;
    memset(o, 0, sizeof *o);
    if (tcp_connect(l)) {
        modem_online(l, o);
        return;
    }
    modem_drop(l);
    if (l->stop)
        return;
    EnterCriticalSection(&l->cs);
    memcpy(why, l->status, sizeof why);
    LeaveCriticalSection(&l->cs);
    if (!given_up(l) && !l->quiet && !l->digits)
        modem_text(l, why);
    modem_says(l, l->timed_out && !given_up(l) ? M_NO_ANSWER : M_NO_CARRIER);
}

static void modem_command(line *l, outbuf *o, const char *p)
{
    char s[20], *end;
    int c, n, had;
    while (*p == ' ')
        p++;
    if (toupper((unsigned char)p[0]) != 'A' || toupper((unsigned char)p[1]) != 'T')
        return;
    p += 2;
    while (*p) {
        c = toupper((unsigned char)*p++);
        if (c == ' ')
            continue;
        if (c == 'D') {
            modem_dial(l, o, p);
            return;
        }
        if (c == 'A') {
            modem_says(l, M_NO_CARRIER);
            return;
        }
        if (c == '+') {                 /* these belong to other kinds of modem */
            modem_says(l, M_ERROR);
            return;
        }
        if (strchr("&%\\*-#", c) != NULL) {
            if (!isalpha((unsigned char)*p)) {
                modem_says(l, M_ERROR);
                return;
            }
            c = c << 8 | toupper((unsigned char)*p++);
        } else if (!isalpha(c)) {
            modem_says(l, M_ERROR);
            return;
        }
        n = (int)strtol(p, &end, 10);
        had = end != p && isdigit((unsigned char)*p);
        if (had)
            p = end;
        else
            n = 0;
        switch (c) {
        case 'E': l->no_echo = n == 0; break;
        case 'Q': l->quiet = n != 0; break;
        case 'V': l->digits = n == 0; break;
        case 'H': modem_drop(l); break;
        case 'Z':
            modem_drop(l);
            modem_defaults(l);
            break;
        case '&' << 8 | 'F': modem_defaults(l); break;
        case 'I': modem_text(l, "RETERM telnet modem"); break;
        case 'O':
            if (l->online)
                modem_online(l, o);
            else
                modem_says(l, M_NO_CARRIER);
            return;
        case 'S':
            while (*p == ' ')
                p++;
            if (*p == '?') {
                p++;
                snprintf(s, sizeof s, "%03d", n >= 0 && n < (int)sizeof l->s_reg ? l->s_reg[n] : 0);
                modem_text(l, s);
            } else if (*p == '=') {
                c = (int)strtol(p + 1, &end, 10);
                p = end;
                if (n >= 0 && n < (int)sizeof l->s_reg)
                    l->s_reg[n] = (unsigned char)c;
            }
            break;
        }                               /* the others change nothing here */
    }
    modem_says(l, M_OK);
}

static unsigned __stdcall modem_thread(void *arg)
{
    line *l = arg;
    outbuf *o = calloc(1, sizeof *o);
    char cmd[200], c;
    int n = 0;
    l->sock_event = WSACreateEvent();
    while (!l->stop && o != NULL) {
        if (l->hang) {
            n = 0;
            if (l->online) {
                modem_drop(l);
                modem_says(l, M_NO_CARRIER);
            }
            l->hang = 0;
        }
        if (ln_tx(l, &c, 1) == 0) {
            SetEvent(l->idle);
            WaitForSingleObject(l->wake, 200);
            continue;
        }
        if (c == '\r') {
            if (!l->no_echo)
                ln_rx(l, &c, 1);
            cmd[n] = 0;
            n = 0;
            modem_command(l, o, cmd);
        } else if (c == 8 || c == 127) {
            if (n > 0) {
                n--;
                if (!l->no_echo)
                    ln_rx(l, "\b \b", 3);
            }
        } else if ((unsigned char)c >= ' ' && n < (int)sizeof cmd - 1) {
            cmd[n++] = c;
            if (!l->no_echo)
                ln_rx(l, &c, 1);
        }
    }
    modem_drop(l);
    free(o);
    l->state = LS_ENDED;
    SetEvent(l->room);
    SetEvent(l->idle);
    win_wake();
    unref(l);
    return 0;
}

static int modem_open(unsigned long baud)
{
    HANDLE t;
    line *l = new_line(NET_TELNET);
    if (l == NULL)
        return -2;
    l->modem = 1;
    l->com = TELNET_PORT;
    l->baud = baud;
    l->cols = 80;
    l->rows = 24;
    strcpy(l->term, "ansi");
    l->state = LS_UP;
    l->refs++;
    t = (HANDLE)_beginthreadex(NULL, 0, modem_thread, l, 0, NULL);
    if (t == NULL) {
        unref(l);
        unref(l);
        return -2;
    }
    CloseHandle(t);
    text_mode = TEXT_CP437;
    stuck = 0;
    lost = 0;
    cur = l;
    return 0;
}

void line_terminal(const char *term, int cols, int rows)
{
    if (cur == NULL || !cur->modem)
        return;
    EnterCriticalSection(&cur->cs);
    snprintf(cur->term, sizeof cur->term, "%s", term);
    cur->cols = cols;
    cur->rows = rows;
    LeaveCriticalSection(&cur->cs);
}

/* ---- COM ports ---- */

static void com_name(int port, WCHAR *out) { wsprintfW(out, L"\\\\.\\COM%d", port); }

static int com_mapped(int port, char *host, int size)
{
    char var[24];
    DWORD n;
    snprintf(var, sizeof var, "RETERM_COM%d", port);
    n = GetEnvironmentVariableA(var, host, size);
    return n > 0 && n < (DWORD)size && strrchr(host, ':') != NULL;
}

/* The tests never touch a real port of the computer they run on. */
static line *plugged;                   /* and there the cable stays in when the port is closed */

static int com_there(int port)
{
    WCHAR name[16], target[600];
    if (win_headless())
        return port <= 2;
    wsprintfW(name, L"COM%d", port);
    return QueryDosDeviceW(name, target, 600) != 0;
}

int uart_probe(int port)
{
    char host[128];
    return port == TELNET_PORT || com_mapped(port, host, sizeof host) || com_there(port);
}

/* The ports there are, lowest first, made up to four with those that are not there. */
static int port_list(int *out, int max)
{
    static int seen[256], n;
    static ULONGLONG at;
    int i, k, m;
    if (at == 0 || GetTickCount64() - at > 1000) {
        n = 0;
        for (i = 1; i < 256; i++)
            if (uart_probe(i))
                seen[n++] = i;
        at = GetTickCount64();
    }
    for (m = 0; m < n && m < max; m++)
        out[m] = seen[m];
    for (i = 1; m < 4; i++) {
        for (k = 0; k < m && out[k] != i; k++)
            ;
        if (k == m)
            out[m++] = i;
    }
    return m;
}

int uart_slot(int i)
{
    int p[256];
    int n = port_list(p, 256);
    return p[i < n ? i : n - 1];
}

/* After the last one comes the telnet port. */
int uart_next(int port)
{
    int p[256], i, n = port_list(p, 256);
    for (i = 0; i < n; i++)
        if (p[i] == port)
            return i + 1 < n ? p[i + 1] : TELNET_PORT;
    return p[0];
}

static unsigned __stdcall com_reader(void *arg)
{
    line *l = arg;
    OVERLAPPED ov;
    char buf[4096];
    DWORD n;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    while (!l->stop) {
        if (ln_rx_room(l) < (int)sizeof buf) {
            Sleep(5);                   /* the driver lowers RTS meanwhile */
            continue;
        }
        n = 0;
        if (!ReadFile(l->port, buf, sizeof buf, &n, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING || !GetOverlappedResult(l->port, &ov, &n, TRUE)) {
                if (l->stop)
                    break;
                ClearCommError(l->port, &n, NULL);
                if (GetLastError() == ERROR_BAD_COMMAND || GetLastError() == ERROR_ACCESS_DENIED
                    || GetLastError() == ERROR_DEVICE_REMOVED || GetLastError() == ERROR_GEN_FAILURE) {
                    l->state = LS_ENDED;        /* a USB port was pulled out */
                    win_wake();
                    break;
                }
                Sleep(20);
                continue;
            }
        }
        if (n > 0)
            ln_rx(l, buf, (int)n);
    }
    CloseHandle(ov.hEvent);
    unref(l);
    return 0;
}

static unsigned __stdcall com_writer(void *arg)
{
    line *l = arg;
    OVERLAPPED ov;
    char buf[256];
    DWORD n, done;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    while (!l->stop) {
        l->sending = 1;
        n = ln_tx(l, buf, sizeof buf);
        if (n == 0) {
            l->sending = 0;
            SetEvent(l->idle);
            WaitForSingleObject(l->wake, 200);
            continue;
        }
        if (!WriteFile(l->port, buf, n, &done, &ov) && GetLastError() == ERROR_IO_PENDING)
            GetOverlappedResult(l->port, &ov, &done, TRUE);
    }
    l->sending = 0;
    CloseHandle(ov.hEvent);
    unref(l);
    return 0;
}

static int com_setup(line *l, unsigned long baud, int bits, char parity, int stop)
{
    DCB d;
    DWORD m = 0;
    memset(&d, 0, sizeof d);
    d.DCBlength = sizeof d;
    if (!GetCommState(l->port, &d))
        return 0;
    if (baud)
        d.BaudRate = baud;
    if (bits) {
        d.ByteSize = (BYTE)bits;
        d.StopBits = stop == 2 ? TWOSTOPBITS : ONESTOPBIT;
        switch (parity) {
        case 'E': case 'e': d.Parity = EVENPARITY; break;
        case 'O': case 'o': d.Parity = ODDPARITY; break;
        case 'M': case 'm': d.Parity = MARKPARITY; break;
        case 'S': case 's': d.Parity = SPACEPARITY; break;
        default: d.Parity = NOPARITY;
        }
        d.fParity = d.Parity != NOPARITY;
    }
    /* a cable without handshaking lines holds CTS low for ever, so look first */
    GetCommModemStatus(l->port, &m);
    d.fBinary = TRUE;
    d.fOutxCtsFlow = l->cts_flow = (m & MS_CTS_ON) != 0;
    d.fOutxDsrFlow = d.fDsrSensitivity = d.fOutX = d.fInX = d.fNull = d.fErrorChar = d.fAbortOnError = 0;
    d.fDtrControl = DTR_CONTROL_ENABLE;
    d.fRtsControl = RTS_CONTROL_HANDSHAKE;
    if (SetCommState(l->port, &d))
        return 1;
    d.fRtsControl = RTS_CONTROL_ENABLE;         /* some drivers have no handshake */
    return SetCommState(l->port, &d);
}

int uart_keep(int port, unsigned long baud, int databits, char parity, int stopbits)
{
    DCB d;
    if (cur != NULL && cur->modem && port == TELNET_PORT) {
        cur->baud = baud;
        return cur->state == LS_UP;
    }
    if (cur == NULL || cur->com != port || cur->state != LS_UP || cur->port == INVALID_HANDLE_VALUE)
        return 0;
    memset(&d, 0, sizeof d);
    d.DCBlength = sizeof d;
    if (!GetCommState(cur->port, &d))
        return 0;
    if (d.BaudRate != baud || d.ByteSize != databits || d.Parity > 4 || "NOEMS"[d.Parity] != toupper(parity)
        || d.StopBits != (stopbits == 2 ? TWOSTOPBITS : ONESTOPBIT))
        return com_setup(cur, baud, databits, parity, stopbits);
    return 1;
}

/* The tests have a modem at the end of a network line, and ask for this with 2. */
unsigned long uart_dtr_age(void)
{
    char s[4] = "";
    int net = GetEnvironmentVariableA("RETERM_HEADLESS", s, sizeof s) && s[0] == '2';
    ULONGLONG n = GetTickCount64() - dtr_up;
    if (cur == NULL || !cur->com || (cur->port == INVALID_HANDLE_VALUE && !net))
        return 0xFFFFFFFFUL;
    return n < 0xFFFFFFFFUL ? (unsigned long)n : 0xFFFFFFFFUL;
}

int uart_open(int port, unsigned long baud, int databits, char parity, int stopbits)
{
    WCHAR name[24];
    char host[128];
    COMMTIMEOUTS t;
    line *l;
    HANDLE a, b;

    if (cur != NULL || port < 1 || port > TELNET_PORT || baud == 0)
        return -1;
    dtr_up = GetTickCount64();
    if (port == TELNET_PORT)
        return modem_open(baud);
    if (com_mapped(port, host, sizeof host)) {
        char why[128];
        int s;
        char *colon = strrchr(host, ':');
        if (plugged != NULL && plugged->com == port) {
            cur = plugged;
            plugged = NULL;
            uart_flush();
            stuck = 0;
            return 0;
        }
        *colon = 0;
        if (!line_call(NET_TCP, host, atoi(colon + 1), "", "", "", 80, 24, TEXT_CP437))
            return -2;
        cur->com = port;
        while ((s = line_state(why, sizeof why)) == LS_CALLING)
            win_idle(20);
        if (s != LS_UP && s != LS_ENDED) {
            uart_close();
            return -2;
        }
        return 0;
    }
    l = new_line(NET_NONE);
    if (l == NULL)
        return -2;
    com_name(port, name);
    if (win_headless()) {               /* a port with nothing at the other end */
        if (port > 2) {
            unref(l);
            return -2;
        }
        l->com = port;
        l->state = LS_UP;
        cur = l;
        return 0;
    }
    l->port = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (l->port == INVALID_HANDLE_VALUE) {
        int busy = GetLastError() == ERROR_ACCESS_DENIED;
        unref(l);
        return busy ? -3 : -2;
    }
    SetupComm(l->port, 16384, 4096);
    if (!com_setup(l, baud, databits, parity, stopbits)) {
        CloseHandle(l->port);
        unref(l);
        return -1;
    }
    memset(&t, 0, sizeof t);
    t.ReadIntervalTimeout = MAXDWORD;           /* whatever is there, or the first byte */
    t.ReadTotalTimeoutMultiplier = MAXDWORD;
    t.ReadTotalTimeoutConstant = 100;
    SetCommTimeouts(l->port, &t);
    PurgeComm(l->port, PURGE_RXCLEAR | PURGE_TXCLEAR);
    EscapeCommFunction(l->port, SETDTR);
    l->com = port;
    l->state = LS_UP;
    text_mode = TEXT_CP437;
    stuck = 0;
    lost = 0;
    l->refs += 2;
    cur = l;
    a = (HANDLE)_beginthreadex(NULL, 0, com_reader, l, 0, NULL);
    b = (HANDLE)_beginthreadex(NULL, 0, com_writer, l, 0, NULL);
    CloseHandle(a);
    CloseHandle(b);
    return 0;
}

/* ---- the rest of uart.h ---- */

void uart_close(void)
{
    line *l = cur;
    ULONGLONG t = GetTickCount64();
    if (l == NULL)
        return;
    /* what was typed last still goes out, if the line takes it */
    if (l->state == LS_UP && (l->kind != NET_NONE || l->port != INVALID_HANDLE_VALUE)) {
        l->drain = l->com == 0;
        SetEvent(l->wake);
        while (l->state == LS_UP && GetTickCount64() - t < 700
               && (l->tx_n > 0 || l->sending || (l->port == INVALID_HANDLE_VALUE && l->com == 0)))
            WaitForSingleObject(l->idle, 20);
    }
    cur = NULL;
    if (win_headless() && l->com && l->kind == NET_TCP && l->state == LS_UP) {
        l->drain = 0;
        plugged = l;
        return;
    }
    l->stop = 1;
    SetEvent(l->wake);
    SetEvent(l->answered);
    if (l->port != INVALID_HANDLE_VALUE) {
        HANDLE p = l->port;
        if (l->state == LS_UP && l->tx_n == 0)
            FlushFileBuffers(p);
        for (t = GetTickCount64(); l->refs > 1 && GetTickCount64() - t < 2000; Sleep(5))
            CancelIoEx(p, NULL);
        CloseHandle(p);
    }
    unref(l);
}

void uart_detach(void) { uart_close(); }
int  uart_is_open(void) { return cur != NULL && (cur->state == LS_UP || cur->state == LS_ENDED); }
int  uart_net(void) { return cur != NULL && cur->com == 0 ? cur->kind : NET_NONE; }
int  uart_has_fifo(void) { return 1; }
unsigned long uart_overruns(void) { return lost; }
unsigned uart_waiting(void) { return cur != NULL ? cur->rx_n : 0; }

const char *uart_net_name(void)
{
    static const char *const names[] = { "", "Telnet", "SSH", "TCP" };
    return names[uart_net()];
}

void uart_flush(void)
{
    while (uart_getc() >= 0)
        ;
}

int uart_getc(void)
{
    static int empty;
    line *l = cur;
    int c = -1;
    if (l == NULL)
        return -1;
    EnterCriticalSection(&l->cs);
    if (l->rx_n > 0) {
        c = l->rx[l->rx_head];
        l->rx_head = (l->rx_head + 1) % RX_SIZE;
        l->rx_n--;
    }
    if (l->rx_n == 0 && !l->online)
        l->ebb = 0;
    LeaveCriticalSection(&l->cs);
    if (c >= 0) {
        moved |= UL_RD;
        empty = 0;
    } else if (++empty > 8) {
        win_idle(1);            /* loops that wait for a byte leave the processor alone */
    }
    return c;
}

void uart_putc(unsigned char c)
{
    line *l = cur;
    ULONGLONG t = GetTickCount64();
    if (l == NULL || l->state != LS_UP)
        return;
    if (l->kind == NET_NONE && l->port == INVALID_HANDLE_VALUE)
        return;                         /* the empty port of the tests */
    while (l->tx_n >= TX_SIZE) {
        if (l->state != LS_UP || stuck || GetTickCount64() - t > 10000) {
            stuck = 1;                  /* nobody takes it: do not wait again for each byte */
            return;
        }
        SetEvent(l->wake);
        WaitForSingleObject(l->room, 50);
    }
    stuck = 0;
    EnterCriticalSection(&l->cs);
    l->tx[(l->tx_head + l->tx_n) % TX_SIZE] = c;
    if (l->tx_n++ == 0)
        SetEvent(l->wake);
    LeaveCriticalSection(&l->cs);
    moved |= UL_SD;
}

void uart_puts(const char *s)
{
    while (*s)
        uart_putc((unsigned char)*s++);
}

int uart_carrier(void)
{
    DWORD m = 0;
    if (cur == NULL)
        return 0;
    if (cur->port != INVALID_HANDLE_VALUE)
        return cur->state == LS_UP && GetCommModemStatus(cur->port, &m) && (m & MS_RLSD_ON);
    if (cur->modem)
        return cur->online || (cur->ebb && cur->rx_n > 0);
    return cur->state == LS_UP || cur->rx_n > 0;        /* first show what it said last */
}

static int dtr = 1, rts = 1;

unsigned uart_lights(void)
{
    unsigned v = moved;
    DWORD m = 0;
    if (cur == NULL)
        return 0;
    moved = 0;
    if (cur->modem)
        return v | UL_CTS | UL_DSR | (cur->online ? UL_CD : 0) | (dtr ? UL_DTR : 0) | (rts ? UL_RTS : 0);
    if (cur->port == INVALID_HANDLE_VALUE)
        return v | (uart_carrier() ? UL_CD | UL_CTS | UL_DSR : 0) | UL_DTR | UL_RTS;
    GetCommModemStatus(cur->port, &m);
    return v | (m & MS_CTS_ON ? UL_CTS : 0) | (m & MS_DSR_ON ? UL_DSR : 0) | (m & MS_RING_ON ? UL_RI : 0)
        | (m & MS_RLSD_ON ? UL_CD : 0) | (dtr ? UL_DTR : 0) | (rts ? UL_RTS : 0);
}

/* Lowering DTR hangs up, whatever the line is. */
void uart_dtr(int on)
{
    dtr = on;
    if (on)
        dtr_up = GetTickCount64();
    if (cur == NULL)
        return;
    if (cur->port != INVALID_HANDLE_VALUE) {
        EscapeCommFunction(cur->port, on ? SETDTR : CLRDTR);
    } else if (!on && cur->modem) {
        cur->hang = 1;
        SetEvent(cur->wake);
    } else if (!on && cur->com == 0) {
        cur->drain = 1;
        SetEvent(cur->wake);
    }
}

void uart_rts(int on)
{
    rts = on;
    if (cur != NULL && cur->port != INVALID_HANDLE_VALUE)
        EscapeCommFunction(cur->port, on ? SETRTS : CLRRTS);
}

void uart_rate(unsigned long baud)
{
    if (cur != NULL && cur->port != INVALID_HANDLE_VALUE)
        com_setup(cur, baud, 0, 0, 0);
}

void uart_break(void)
{
    if (cur == NULL)
        return;
    if (cur->port != INVALID_HANDLE_VALUE) {
        SetCommBreak(cur->port);
        Sleep(250);
        ClearCommBreak(cur->port);
    } else if (cur->kind == NET_TELNET && cur->iac_seen) {
        static const char brk[2] = { (char)T_IAC, (char)T_BRK };
        send(cur->sock, brk, 2, 0);
    }
}

/* A program that is to use the port gets it: Windows lets only one have it. */
void uart_suspend(int on)
{
    static DCB d;
    static int port;
    if (on) {
        port = 0;
        if (cur != NULL && cur->port != INVALID_HANDLE_VALUE) {
            d.DCBlength = sizeof d;
            if (GetCommState(cur->port, &d)) {
                port = cur->com;
                uart_close();
            }
        }
    } else if (port) {
        uart_open(port, d.BaudRate, d.ByteSize, "NOEMS"[d.Parity <= 4 ? d.Parity : 0], d.StopBits == TWOSTOPBITS ? 2 : 1);
        port = 0;
    }
}
void uart_table(const char *addr, int stride, const int *irqs, unsigned *out)
{
    int i;
    (void)addr; (void)stride; (void)irqs;
    for (i = 0; out != NULL && i < 4; i++)
        out[i] = 0;
}
unsigned uart_base(int port) { (void)port; return 0; }
int uart_irq(int port) { (void)port; return 0; }
int uart_find_irq(int port) { (void)port; return 0; }

void uart_screen(int cols, int rows)
{
    if (cur == NULL)
        return;
    EnterCriticalSection(&cur->cs);
    cur->cols = cols;
    cur->rows = rows;
    cur->resized = 1;
    LeaveCriticalSection(&cur->cs);
    SetEvent(cur->wake);
}

/* ---- UTF-8 ----
 * Unix systems send UTF-8, boards send CP437, and both can sit behind SSH. In automatic
 * mode, bytes that are not UTF-8 raise a score and good sequences lower it. */

#define IS_CP437 8

static int utf8_on(void)
{
    return text_mode == TEXT_UTF8 || (text_mode == TEXT_AUTO && uart_net() == NET_SSH && text_score < IS_CP437);
}

static const char *cp437_of(unsigned u)
{
    static const struct { unsigned short u; const char *s; } like[] = {
        { 0x2018, "'" }, { 0x2019, "'" }, { 0x201C, "\"" }, { 0x201D, "\"" }, { 0x2010, "-" }, { 0x2011, "-" },
        { 0x2013, "-" }, { 0x2014, "-" }, { 0x2026, "..." }, { 0x2022, "\xF9" }, { 0x20AC, "E" }, { 0x2713, "\xFB" },
        { 0x2714, "\xFB" }, { 0x2717, "x" }, { 0x2718, "x" }, { 0x256D, "\xDA" }, { 0x256E, "\xBF" }, { 0x256F, "\xD9" },
        { 0x2570, "\xC0" }, { 0x2501, "\xC4" }, { 0x2503, "\xB3" }, { 0x23BA, "\xC4" }, { 0x23BB, "\xC4" },
        { 0x23BC, "\xC4" }, { 0x23BD, "_" }, { 0x25CF, "\xFE" }, { 0x25CB, "o" }, { 0x276F, ">" }, { 0x2192, "\x1A" },
        { 0x2190, "\x1B" }, { 0x2191, "\x18" }, { 0x2193, "\x19" }, { 0x25C6, "\x04" }, { 0x00D7, "x" },
        { 0x00A9, "(c)" }, { 0x00AE, "(R)" }, { 0, NULL }
    };
    static char one[2];
    WCHAR w = (WCHAR)u;
    BOOL bad = FALSE;
    int i;
    if ((u >= 0x300 && u < 0x370) || (u >= 0x200B && u <= 0x200F) || (u >= 0xFE00 && u <= 0xFE0F) || u == 0xFEFF)
        return "";                      /* takes no room */
    for (i = 0; like[i].s != NULL; i++)
        if (like[i].u == u)
            return like[i].s[0] == 0x1B ? "<" : like[i].s;
    if (u < 0x10000 && WideCharToMultiByte(437, WC_NO_BEST_FIT_CHARS, &w, 1, one, 1, NULL, &bad) == 1 && !bad
        && (unsigned char)one[0] >= 32)
        return one;
    if (u < 0x10000 && WideCharToMultiByte(437, 0, &w, 1, one, 1, NULL, &bad) == 1 && !bad && (unsigned char)one[0] >= 32)
        return one;
    return (u >= 0x1100 && u < 0x1160) || (u >= 0x2E80 && u < 0xD7B0) || (u >= 0xF900 && u < 0xFB00)
        || (u >= 0xFF00 && u < 0xFF61) || u >= 0x1F000 ? "??" : "?";    /* these are two columns wide */
}

const char *uart_text(int c)
{
    static char raw[8];
    static unsigned u, least;
    static int more, held;
    if (!utf8_on()) {
        more = held = 0;
        raw[0] = (char)c;
        raw[1] = 0;
        if (c == 0)
            return "";                  /* does nothing on a terminal */
        return raw;
    }
    if (more > 0) {
        raw[held++] = (char)c;
        if ((c & 0xC0) == 0x80) {
            u = u << 6 | (c & 63);
            if (--more > 0)
                return "";
            if (u >= least) {
                held = 0;
                if (text_score > 0)
                    text_score--;
                return cp437_of(u);
            }
        }
        raw[held] = 0;                  /* not UTF-8 after all: show it as it came */
        more = held = 0;
        if (text_score < 40)
            text_score += 4;
        return raw;
    }
    raw[0] = (char)c;
    raw[1] = 0;
    if (c < 0x80)
        return raw;
    if (c >= 0xC2 && c < 0xF5) {
        more = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        u = c & (0x3F >> more);
        least = more == 1 ? 0x80 : more == 2 ? 0x800 : 0x10000;
        held = 1;
        return "";
    }
    if (text_score < 40)
        text_score += 4;
    return raw;
}

void uart_putkey(unsigned char c)
{
    char s = (char)c, out[4];
    WCHAR w;
    int i, n;
    if (c < 128 || !utf8_on()) {
        uart_putc(c);
        return;
    }
    MultiByteToWideChar(437, 0, &s, 1, &w, 1);
    n = WideCharToMultiByte(CP_UTF8, 0, &w, 1, out, sizeof out, NULL, NULL);
    for (i = 0; i < n; i++)
        uart_putc((unsigned char)out[i]);
}
