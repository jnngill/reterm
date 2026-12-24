#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include "ticks.h"
#include <direct.h>
#include "uart.h"
#include "xfer.h"

const char *const xfer_names[P_COUNT] = { "Zmodem", "Ymodem", "Xmodem", "Xmodem-1K", "ASCII" };

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define SEC(n) ((unsigned)((n) * 18))

#define RX_TIMEOUT (-1)
#define RX_ABORT   (-2)
#define RX_CANCEL  (-3)     /* the remote cancelled */

#define SOH 1
#define STX 2
#define EOT 4
#define ACK 6
#define NAK 21
#define CAN 24
#define SUB 26

#define RETRIES 10
#define RESUME_FILE "RETERM.RES"

int xfer_crc32 = 1, xfer_recovery = 1;
int xfer_touch, xfer_increase = 1, xfer_overwrite, xfer_check_date = 1;
const char *(*xfer_dir_for)(const char *name);

static xfer_stat st;
static xfer_poll_fn poll_fn;
static int aborted;
static unsigned long last_poll;
static unsigned crc16_tab[256];
static unsigned long crc32_tab[256];
static int tabs_ready;
static unsigned char buf[8192 + 8];
int xfer_zap;
static char dest_dir[64];

/* ---- shared helpers ---- */

static void make_tables(void)
{
    unsigned i, j, c;
    unsigned long l;
    if (tabs_ready)
        return;
    for (i = 0; i < 256; i++) {
        c = i << 8;
        for (j = 0; j < 8; j++)
            c = (c & 0x8000U) ? (c << 1) ^ 0x1021 : c << 1;
        crc16_tab[i] = c & 0xFFFFU;
        l = i;
        for (j = 0; j < 8; j++)
            l = (l & 1) ? (l >> 1) ^ 0xEDB88320UL : l >> 1;
        crc32_tab[i] = l;
    }
    tabs_ready = 1;
}

#define CRC16(crc, b) ((((crc) << 8) ^ crc16_tab[(((crc) >> 8) ^ (b)) & 0xFF]) & 0xFFFFU)
#define CRC32(crc, b) (crc32_tab[((unsigned)(crc) ^ (b)) & 0xFF] ^ ((crc) >> 8))

static int check_abort(void)
{
    if (TICKS != last_poll) {
        last_poll = TICKS;
        if (poll_fn != NULL && poll_fn(&st))
            aborted = 1;
    }
    return aborted;
}

static int rx(unsigned ticks)
{
    unsigned long start = TICKS;
    int c;
    for (;;) {
        c = uart_getc();
        if (c >= 0)
            return c;
        if (check_abort())
            return RX_ABORT;
        if (SINCE(start) >= ticks)
            return RX_TIMEOUT;
    }
}

static void purge(unsigned ticks)
{
    while (rx(ticks) >= 0)
        ;
}

static void send_cancel(void)
{
    int i;
    for (i = 0; i < 8; i++)
        uart_putc(CAN);
    for (i = 0; i < 8; i++)
        uart_putc(8);
}

static int fail(int rc)
{
    return aborted ? XF_ABORTED : rc;
}

void xfer_safe_name(const char *remote, char *out)
{
    static const char *const reserved[] = {
        "CON", "AUX", "PRN", "NUL", "COM1", "COM2", "COM3", "COM4",
        "LPT1", "LPT2", "LPT3", "CLOCK$", NULL
    };
    const char *p, *base = remote, *dot;
    char *o = out;
    int i, n;

    for (p = remote; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    dot = strrchr(base, '.');
    n = 0;
    for (p = base; *p && p != dot && n < 8; p++, n++) {
        unsigned char c = (unsigned char)toupper((unsigned char)*p);
        *o++ = (char)((isalnum(c) || c == '_' || c == '-') ? c : '_');
    }
    if (n == 0) {
        strcpy(out, "NONAME");
        o = out + 6;
    }
    *o = 0;
    for (i = 0; reserved[i] != NULL; i++)
        if (strcmp(out, reserved[i]) == 0) {
            out[0] = '_';
            break;
        }
    if (dot != NULL && dot[1]) {
        *o++ = '.';
        n = 0;
        for (p = dot + 1; *p && n < 3; p++, n++) {
            unsigned char c = (unsigned char)toupper((unsigned char)*p);
            *o++ = (char)((isalnum(c) || c == '_' || c == '-') ? c : '_');
        }
        *o = 0;
    }
}

static void full_path(char *out, const char *name)
{
    int n;
    const char *d = xfer_dir_for != NULL ? xfer_dir_for(name) : NULL;
    strcpy(out, d != NULL ? d : dest_dir);
    n = (int)strlen(out);
    if (n > 0 && out[n - 1] != '\\' && out[n - 1] != ':')
        strcat(out, "\\");
    strcat(out, name);
}

static int exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL)
        return 0;
    fclose(f);
    return 1;
}

/* DANBBS.ARJ, then .AR1 to .AR9, then .ARA to .ARZ, as the original did */
static int unique_name(char *name)
{
    static const char suffix[] = "123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    char path[80], *dot, *last;
    int i;

    full_path(path, name);
    if (!exists(path) || xfer_overwrite)
        return 1;
    if (!xfer_increase)
        return 0;
    dot = strchr(name, '.');
    if (dot == NULL) {
        strcat(name, ".1");
        dot = strchr(name, '.');
    } else if (strlen(dot) < 4) {
        strcat(name, "_");
    }
    last = name + strlen(name) - 1;
    for (i = 0; suffix[i]; i++) {
        *last = suffix[i];
        full_path(path, name);
        if (!exists(path))
            return 1;
    }
    return 0;
}

static unsigned long file_len(FILE *f)
{
    unsigned long n;
    fseek(f, 0L, SEEK_END);
    n = (unsigned long)ftell(f);
    fseek(f, 0L, SEEK_SET);
    return n;
}

static const char *base_name(const char *path)
{
    const char *p, *b = path;
    for (p = path; *p; p++)
        if (*p == '\\' || *p == ':' || *p == '/')
            b = p + 1;
    return b;
}

/* Interrupted downloads are noted here so that only the very same file,
 * by name, size and date, is ever resumed. */
static void resume_note(const char *name, unsigned long size, unsigned long mtime)
{
    FILE *f = fopen(RESUME_FILE, "w");
    if (f != NULL) {
        fprintf(f, "%s %lu %lu\n", name, size, mtime);
        fclose(f);
    }
}

static int resume_match(const char *name, unsigned long size, unsigned long mtime)
{
    char n[16];
    unsigned long s, m;
    int ok = 0;
    FILE *f = fopen(RESUME_FILE, "r");
    if (f == NULL)
        return 0;
    if (fscanf(f, "%12s %lu %lu", n, &s, &m) == 3)
        ok = strcmp(n, name) == 0 && s == size && (m == mtime || !xfer_check_date);
    fclose(f);
    return ok;
}

/* ---- Xmodem and Ymodem ---- */

/* Returns the data length, 0 for EOT, or a negative code. */
static int xy_read_block(int seq, int *is_dup, int *use_crc)
{
    int c, b1, b2, i, len, chk;
    unsigned crc, sum;

    for (;;) {
        c = rx(SEC(10));
        if (c < 0)
            return c;
        if (c == SOH || c == STX)
            break;
        if (c == EOT)
            return 0;
        if (c == CAN) {
            if (rx(SEC(1)) == CAN)
                return RX_CANCEL;
        }
    }
    len = c == SOH ? 128 : 1024;
    b1 = rx(SEC(1));
    b2 = rx(SEC(1));
    if (b1 < 0 || b2 < 0)
        return RX_TIMEOUT;
    crc = 0;
    sum = 0;
    for (i = 0; i < len; i++) {
        c = rx(SEC(1));
        if (c < 0)
            return c == RX_ABORT ? c : RX_TIMEOUT;
        buf[i] = (unsigned char)c;
        sum += c;
        crc = CRC16(crc, c);
    }
    if (*use_crc) {
        c = rx(SEC(1));
        chk = rx(SEC(1));
        if (c < 0 || chk < 0 || (((unsigned)c << 8) | chk) != crc)
            return RX_TIMEOUT;
    } else {
        c = rx(SEC(1));
        if (c < 0 || c != (int)(sum & 0xFF))
            return RX_TIMEOUT;
    }
    if ((b1 ^ b2) != 0xFF)
        return RX_TIMEOUT;
    *is_dup = b1 == ((seq - 1) & 0xFF);
    if (!*is_dup && b1 != (seq & 0xFF))
        return RX_TIMEOUT;
    return len;
}

/* Sends 'C' a few times, then falls back to checksum NAKs. */
static int xy_start(int seq, int *dup, int *use_crc, int ymodem)
{
    int tries, n;
    for (tries = 0; tries < RETRIES; tries++) {
        *use_crc = ymodem || tries < 4;
        uart_putc((unsigned char)(*use_crc ? 'C' : NAK));
        n = xy_read_block(seq, dup, use_crc);
        if (n != RX_TIMEOUT)
            return n;
    }
    return RX_TIMEOUT;
}

static int xy_body(FILE *f, unsigned long size, int have_size, int use_crc, int first, int ymodem)
{
    int seq = 1, n = first, dup = 0, errs = 0, eots = 0;
    unsigned w;

    for (;;) {
        if (n == 0) {
            if (ymodem && eots++ == 0) {    /* NAK the first EOT, per Forsberg */
                uart_putc(NAK);
            } else {
                uart_putc(ACK);
                return XF_OK;
            }
        } else if (n > 0) {
            eots = 0;
            errs = 0;
            if (!dup) {
                w = (unsigned)n;
                if (have_size && st.done + w > size)
                    w = (unsigned)(size - st.done);
                if (w > 0 && fwrite(buf, 1, w, f) != w) {
                    send_cancel();
                    return XF_FILE;
                }
                st.done += w;
                seq++;
            }
            uart_putc(ACK);
        } else if (n == RX_ABORT) {
            send_cancel();
            return XF_ABORTED;
        } else if (n == RX_CANCEL) {
            return XF_REMOTE;
        } else {
            st.errors++;
            if (++errs > RETRIES) {
                send_cancel();
                return XF_ERRORS;
            }
            purge(SEC(1) / 2);
            uart_putc(NAK);
        }
        dup = 0;
        n = xy_read_block(seq, &dup, &use_crc);
    }
}

static int xmodem_recv(const char *name, char *outname)
{
    char path[80];
    FILE *f;
    int n, dup = 0, use_crc, rc;

    strcpy(outname, name);
    if (!unique_name(outname))
        return XF_FILE;
    strcpy(st.name, outname);
    full_path(path, outname);
    f = fopen(path, "wb");
    if (f == NULL)
        return XF_FILE;
    n = xy_start(1, &dup, &use_crc, 0);
    if (n < 0) {
        fclose(f);
        remove(path);
        return n == RX_ABORT ? XF_ABORTED : (n == RX_CANCEL ? XF_REMOTE : XF_TIMEOUT);
    }
    rc = xy_body(f, 0, 0, use_crc, n, 0);
    fclose(f);
    if (rc == XF_OK)
        st.files++;
    return rc;
}

static int ymodem_recv(void)
{
    char path[80], name[16];
    FILE *f;
    int n, dup, use_crc, rc, tries;
    unsigned long size;
    const char *p;

    for (;;) {
        dup = 0;
        n = xy_start(0, &dup, &use_crc, 1);
        if (n == RX_ABORT) {
            send_cancel();
            return XF_ABORTED;
        }
        if (n == RX_CANCEL)
            return XF_REMOTE;
        if (n < 0)
            return st.files > 0 ? XF_OK : XF_TIMEOUT;
        if (n == 0) {
            uart_putc(ACK);
            continue;
        }
        if (buf[0] == 0) {          /* empty block 0 ends the batch */
            uart_putc(ACK);
            return XF_OK;
        }
        buf[n] = 0;
        xfer_safe_name((char *)buf, name);
        p = (char *)buf + strlen((char *)buf) + 1;
        size = strtoul(p, NULL, 10);
        if (!unique_name(name)) {
            send_cancel();
            return XF_FILE;
        }
        strcpy(st.name, name);
        st.size = size;
        st.done = 0;
        full_path(path, name);
        f = fopen(path, "wb");
        if (f == NULL) {
            send_cancel();
            return XF_FILE;
        }
        uart_putc(ACK);
        n = RX_TIMEOUT;
        for (tries = 0; tries < RETRIES && n == RX_TIMEOUT; tries++) {
            uart_putc('C');
            dup = 0;
            use_crc = 1;
            n = xy_read_block(1, &dup, &use_crc);
            if (n > 0 && dup) {
                n = RX_TIMEOUT;     /* block 0 again: our ACK was lost */
                uart_putc(ACK);
            }
        }
        rc = xy_body(f, size, *p != 0, 1, n, 1);
        fclose(f);
        if (rc != XF_OK)
            return rc;
        st.files++;
    }
}

static int xy_put_block(int seq, const unsigned char *data, int len, int use_crc)
{
    int i, tries, c;
    unsigned crc;
    unsigned char sum;

    for (tries = 0; tries < RETRIES; tries++) {
        uart_putc(len == 128 ? SOH : STX);
        uart_putc((unsigned char)seq);
        uart_putc((unsigned char)~seq);
        crc = 0;
        sum = 0;
        for (i = 0; i < len; i++) {
            uart_putc(data[i]);
            crc = CRC16(crc, data[i]);
            sum = (unsigned char)(sum + data[i]);
            if ((i & 63) == 0 && check_abort())
                return XF_ABORTED;
        }
        if (use_crc) {
            uart_putc((unsigned char)(crc >> 8));
            uart_putc((unsigned char)crc);
        } else {
            uart_putc(sum);
        }
        for (;;) {
            c = rx(SEC(10));
            if (c == ACK)
                return XF_OK;
            if (c == NAK || c == RX_TIMEOUT)
                break;
            if (c == RX_ABORT)
                return XF_ABORTED;
            if (c == CAN && rx(SEC(1)) == CAN)
                return XF_REMOTE;
        }
        st.errors++;
    }
    return XF_ERRORS;
}

static int xy_wait_start(int *use_crc)
{
    unsigned long start = TICKS;
    int c;
    while (SINCE(start) < SEC(60)) {
        c = rx(SEC(1));
        if (c == 'C') {
            *use_crc = 1;
            return XF_OK;
        }
        if (c == NAK) {
            *use_crc = 0;
            return XF_OK;
        }
        if (c == RX_ABORT)
            return XF_ABORTED;
        if (c == CAN && rx(SEC(1)) == CAN)
            return XF_REMOTE;
    }
    return XF_TIMEOUT;
}

static int xy_send_data(FILE *f, int block1k, int use_crc)
{
    int seq = 1, rc, n, len, want;

    for (;;) {
        want = (block1k && st.size - st.done >= 128 && st.size - st.done > 128) ? 1024 : 128;
        n = (int)fread(buf, 1, want, f);
        if (n <= 0)
            break;
        len = want;
        if (n < len)
            memset(buf + n, SUB, len - n);
        rc = xy_put_block(seq, buf, len, use_crc);
        if (rc != XF_OK)
            return rc;
        seq++;
        st.done += n;
    }
    return XF_OK;
}

static int eot_handshake(void)
{
    int tries, c;
    for (tries = 0; tries < RETRIES; tries++) {
        uart_putc(EOT);
        c = rx(SEC(5));
        if (c == ACK)
            return XF_OK;
        if (c == RX_ABORT)
            return XF_ABORTED;
    }
    return XF_TIMEOUT;
}

static int xmodem_send(FILE *f, int block1k)
{
    int use_crc = 1, rc = xy_wait_start(&use_crc);
    if (rc == XF_OK)
        rc = xy_send_data(f, block1k, use_crc);
    if (rc == XF_OK)
        rc = eot_handshake();
    if (rc == XF_OK)
        st.files++;
    else if (rc != XF_REMOTE)
        send_cancel();
    return rc;
}

/* Sends one file of a batch; the receiver's 'C' has already been read. */
static int ymodem_file(FILE *f, const char *path)
{
    int use_crc, rc, i;
    char line[16], name[16];

    memset(buf, 0, 128);
    strcpy(name, base_name(path));
    for (i = 0; name[i]; i++)
        name[i] = (char)tolower((unsigned char)name[i]);
    sprintf(line, "%lu", st.size);
    strcpy((char *)buf, name);
    strcpy((char *)buf + strlen(name) + 1, line);
    rc = xy_put_block(0, buf, 128, 1);
    if (rc == XF_OK)
        rc = xy_wait_start(&use_crc);
    if (rc == XF_OK)
        rc = xy_send_data(f, 1, use_crc);
    if (rc == XF_OK)
        rc = eot_handshake();
    if (rc == XF_OK) {
        st.files++;
        rc = xy_wait_start(&use_crc);
    }
    return rc;
}

static int ymodem_end(void)
{
    memset(buf, 0, 128);
    return xy_put_block(0, buf, 128, 1);
}

/* ---- Zmodem ---- */

#define ZPAD   '*'
#define ZDLE   24
#define ZBIN   'A'
#define ZHEX   'B'
#define ZBIN32 'C'

enum {
    ZRQINIT, ZRINIT, ZSINIT, ZACK, ZFILE, ZSKIP, ZNAK, ZABORT, ZFIN, ZRPOS,
    ZDATA, ZEOF, ZFERR, ZCRC, ZCHALLENGE, ZCOMPL, ZCAN, ZFREECNT, ZCOMMAND
};

#define ZCRCE 'h'
#define ZCRCG 'i'
#define ZCRCQ 'j'
#define ZCRCW 'k'
#define ZRUB0 'l'
#define ZRUB1 'm'

#define CANFDX  0x01
#define CANOVIO 0x02
#define CANFC32 0x20

#define GOT_FRAME 0x100     /* zdl_read: value is a frame end */

static unsigned char hdr[4];
static int rx_frame_32;     /* the last header announced 32-bit data CRCs */
static int tx_frame_32;
static unsigned zm_rxbuf;

static void set_pos(unsigned long p)
{
    hdr[0] = (unsigned char)p;
    hdr[1] = (unsigned char)(p >> 8);
    hdr[2] = (unsigned char)(p >> 16);
    hdr[3] = (unsigned char)(p >> 24);
}

static unsigned long get_pos(void)
{
    return (unsigned long)hdr[0] | ((unsigned long)hdr[1] << 8)
         | ((unsigned long)hdr[2] << 16) | ((unsigned long)hdr[3] << 24);
}

static void put_hex(unsigned char b)
{
    static const char digits[] = "0123456789abcdef";
    uart_putc(digits[b >> 4]);
    uart_putc(digits[b & 15]);
}

static void put_zdle(unsigned char c)
{
    static unsigned char last;
    switch (c) {
    case ZDLE: case 0x10: case 0x90: case 0x11: case 0x91: case 0x13: case 0x93:
        uart_putc(ZDLE);
        c ^= 0x40;
        break;
    case 0x0D: case 0x8D:
        if ((last & 0x7F) == '@') { /* telnet-style @CR protection */
            uart_putc(ZDLE);
            c ^= 0x40;
        }
        break;
    }
    last = c;
    uart_putc(c);
}

static void send_hex_header(int type)
{
    int i;
    unsigned crc = 0;
    uart_putc(ZPAD);
    uart_putc(ZPAD);
    uart_putc(ZDLE);
    uart_putc(ZHEX);
    put_hex((unsigned char)type);
    crc = CRC16(crc, type);
    for (i = 0; i < 4; i++) {
        put_hex(hdr[i]);
        crc = CRC16(crc, hdr[i]);
    }
    put_hex((unsigned char)(crc >> 8));
    put_hex((unsigned char)crc);
    uart_putc(13);
    uart_putc(0x8A);
    if (type != ZACK && type != ZFIN)
        uart_putc(0x11);
}

static void send_bin_header(int type)
{
    int i;
    uart_putc(ZPAD);
    uart_putc(ZDLE);
    if (tx_frame_32) {
        unsigned long crc = 0xFFFFFFFFUL;
        uart_putc(ZBIN32);
        put_zdle((unsigned char)type);
        crc = CRC32(crc, type);
        for (i = 0; i < 4; i++) {
            put_zdle(hdr[i]);
            crc = CRC32(crc, hdr[i]);
        }
        crc = ~crc;
        for (i = 0; i < 4; i++) {
            put_zdle((unsigned char)crc);
            crc >>= 8;
        }
    } else {
        unsigned crc = 0;
        uart_putc(ZBIN);
        put_zdle((unsigned char)type);
        crc = CRC16(crc, type);
        for (i = 0; i < 4; i++) {
            put_zdle(hdr[i]);
            crc = CRC16(crc, hdr[i]);
        }
        put_zdle((unsigned char)(crc >> 8));
        put_zdle((unsigned char)crc);
    }
}

static void send_subpacket(const unsigned char *p, int len, int end)
{
    int i;
    if (tx_frame_32) {
        unsigned long crc = 0xFFFFFFFFUL;
        for (i = 0; i < len; i++) {
            put_zdle(p[i]);
            crc = CRC32(crc, p[i]);
        }
        uart_putc(ZDLE);
        uart_putc((unsigned char)end);
        crc = CRC32(crc, end);
        crc = ~crc;
        for (i = 0; i < 4; i++) {
            put_zdle((unsigned char)crc);
            crc >>= 8;
        }
    } else {
        unsigned crc = 0;
        for (i = 0; i < len; i++) {
            put_zdle(p[i]);
            crc = CRC16(crc, p[i]);
        }
        uart_putc(ZDLE);
        uart_putc((unsigned char)end);
        crc = CRC16(crc, end);
        put_zdle((unsigned char)(crc >> 8));
        put_zdle((unsigned char)crc);
    }
    if (end == ZCRCW)
        uart_putc(0x11);
}

/* Reads one data byte, resolving ZDLE, ignoring flow control characters. */
static int zdl_read(void)
{
    int c, cans;
    for (;;) {
        c = rx(SEC(10));
        if (c < 0)
            return c;
        if (c == 0x11 || c == 0x13 || c == 0x91 || c == 0x93)
            continue;
        if (c != ZDLE)
            return c;
        break;
    }
    cans = 1;
    for (;;) {
        c = rx(SEC(10));
        if (c < 0)
            return c;
        if (c == 0x11 || c == 0x13 || c == 0x91 || c == 0x93)
            continue;
        if (c == ZDLE) {
            if (++cans >= 5)
                return RX_CANCEL;
            continue;
        }
        break;
    }
    switch (c) {
    case ZCRCE: case ZCRCG: case ZCRCQ: case ZCRCW:
        return c | GOT_FRAME;
    case ZRUB0:
        return 0x7F;
    case ZRUB1:
        return 0xFF;
    }
    if ((c & 0x60) == 0x40)
        return c ^ 0x40;
    return RX_TIMEOUT;
}

static int hex_val(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

static int read_hex_byte(void)
{
    int a = rx(SEC(5)), b = rx(SEC(5));
    if (a < 0 || b < 0)
        return RX_TIMEOUT;
    a = hex_val(a & 0x7F);
    b = hex_val(b & 0x7F);
    if (a < 0 || b < 0)
        return RX_TIMEOUT;
    return (a << 4) | b;
}

static int read_hex_header(void)
{
    int i, c, type;
    unsigned crc = 0, want;

    type = read_hex_byte();
    if (type < 0)
        return type;
    crc = CRC16(crc, type);
    for (i = 0; i < 4; i++) {
        c = read_hex_byte();
        if (c < 0)
            return c;
        hdr[i] = (unsigned char)c;
        crc = CRC16(crc, c);
    }
    c = read_hex_byte();
    i = read_hex_byte();
    if (c < 0 || i < 0)
        return RX_TIMEOUT;
    want = ((unsigned)c << 8) | i;
    if (want != crc)
        return RX_TIMEOUT;
    c = rx(SEC(1) / 2);     /* CR, LF, maybe XON */
    if (c == 13 || c == 0x8D)
        rx(SEC(1) / 2);
    return type;
}

static int read_bin_header(int is32)
{
    int i, c, type;

    type = zdl_read();
    if (type < 0 || type >= GOT_FRAME)
        return type < 0 ? type : RX_TIMEOUT;
    for (i = 0; i < 4; i++) {
        c = zdl_read();
        if (c < 0 || c >= GOT_FRAME)
            return c < 0 ? c : RX_TIMEOUT;
        hdr[i] = (unsigned char)c;
    }
    if (is32) {
        unsigned long crc = 0xFFFFFFFFUL, got = 0;
        crc = CRC32(crc, type);
        for (i = 0; i < 4; i++)
            crc = CRC32(crc, hdr[i]);
        crc = ~crc;
        for (i = 0; i < 4; i++) {
            c = zdl_read();
            if (c < 0 || c >= GOT_FRAME)
                return RX_TIMEOUT;
            got |= (unsigned long)c << (8 * i);
        }
        if (got != crc)
            return RX_TIMEOUT;
    } else {
        unsigned crc = 0;
        int a, b;
        crc = CRC16(crc, type);
        for (i = 0; i < 4; i++)
            crc = CRC16(crc, hdr[i]);
        a = zdl_read();
        b = zdl_read();
        if (a < 0 || b < 0 || (((unsigned)a << 8) | b) != crc)
            return RX_TIMEOUT;
    }
    return type;
}

/* Scans for a header, returning its type or a negative code. */
static int get_header(unsigned ticks)
{
    unsigned long start = TICKS;
    int c, cans = 0;

    for (;;) {
        if (SINCE(start) >= ticks)
            return RX_TIMEOUT;
        c = rx(ticks);
        if (c < 0)
            return c;
        if (c == CAN) {
            if (++cans >= 5)
                return RX_CANCEL;
            continue;
        }
        cans = 0;
        if (c != ZPAD)
            continue;
        do {
            c = rx(SEC(2));
        } while (c == ZPAD);
        if (c != ZDLE)
            continue;
        c = rx(SEC(2));
        switch (c) {
        case ZBIN:
            rx_frame_32 = 0;
            c = read_bin_header(0);
            break;
        case ZBIN32:
            rx_frame_32 = 1;
            c = read_bin_header(1);
            break;
        case ZHEX:
            rx_frame_32 = 0;
            c = read_hex_header();
            break;
        default:
            continue;
        }
        if (c == RX_CANCEL || c == RX_ABORT)
            return c;
        return c < 0 ? RX_TIMEOUT : c;
    }
}

/* Reads a data subpacket into buf. Returns the frame end, or negative. */
static int read_subpacket(int *len)
{
    int c, n = 0, i, a, b, end;

    for (;;) {
        c = zdl_read();
        if (c < 0)
            return c;
        if (c >= GOT_FRAME)
            break;
        if (n >= 8192)
            return RX_TIMEOUT;
        buf[n++] = (unsigned char)c;
    }
    end = c & 0xFF;
    if (rx_frame_32) {
        unsigned long crc = 0xFFFFFFFFUL, got = 0;
        for (i = 0; i < n; i++)
            crc = CRC32(crc, buf[i]);
        crc = CRC32(crc, end);
        crc = ~crc;
        for (i = 0; i < 4; i++) {
            c = zdl_read();
            if (c < 0 || c >= GOT_FRAME)
                return RX_TIMEOUT;
            got |= (unsigned long)c << (8 * i);
        }
        if (got != crc)
            return RX_TIMEOUT;
    } else {
        unsigned crc = 0;
        for (i = 0; i < n; i++)
            crc = CRC16(crc, buf[i]);
        crc = CRC16(crc, end);
        a = zdl_read();
        b = zdl_read();
        if (a < 0 || b < 0 || (((unsigned)a << 8) | b) != crc)
            return RX_TIMEOUT;
    }
    *len = n;
    return end;
}

static void zm_abort(void)
{
    send_cancel();
}

/* Opens the file announced in buf. Sets *skip when it should not be received. */
static FILE *zm_open(unsigned long *pos, char *path, char *name, unsigned long *size, unsigned long *mtime)
{
    const char *info = (char *)buf + strlen((char *)buf) + 1;
    FILE *f;

    *size = 0;
    *mtime = 0;
    sscanf(info, "%lu %lo", size, mtime);
    xfer_safe_name((char *)buf, name);
    *pos = 0;
    full_path(path, name);
    if (xfer_recovery && exists(path) && resume_match(name, *size, *mtime)) {
        f = fopen(path, "r+b");
        if (f != NULL) {
            fseek(f, 0L, SEEK_END);
            *pos = (unsigned long)ftell(f);
            if (*pos > *size) {
                fclose(f);
                f = NULL;
                *pos = 0;
            }
        }
        if (f != NULL)
            return f;
    }
    if (!unique_name(name))
        return NULL;
    full_path(path, name);
    return fopen(path, "wb");
}

/* Gives a file the date it had at the other end: seconds since 1970. */
static void set_date(FILE *f, unsigned long t)
{
    static const int lengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    unsigned long days = t / 86400UL;
    unsigned y = 1970, m = 0, len, secs = 0;
    if (xfer_touch || t < 315532800UL)      /* 1980, where DOS dates begin */
        return;
    t %= 86400UL;
    secs = (unsigned)(t % 60);
    while (days >= (len = y % 4 == 0 ? 366 : 365)) {
        days -= len;
        y++;
    }
    while (days >= (len = lengths[m] + (m == 1 && y % 4 == 0))) {
        days -= len;
        m++;
    }
    fflush(f);
    _dos_setftime(fileno(f), (y - 1980) << 9 | (m + 1) << 5 | (unsigned)days + 1,
                  (unsigned)(t / 3600) << 11 | (unsigned)(t / 60 % 60) << 5 | secs / 2);
}

/* Receives ZDATA frames until ZEOF. pos is updated. */
static int zm_recv_file(FILE *f, unsigned long *pos)
{
    int t, end, n, errs = 0;

    for (;;) {
        set_pos(*pos);
        send_hex_header(ZRPOS);
header:
        t = get_header(SEC(10));
        if (t == RX_ABORT)
            return XF_ABORTED;
        if (t == RX_CANCEL)
            return XF_REMOTE;
        if (t == ZFIN || t == ZSKIP)
            return XF_REMOTE;
        if (t == ZEOF) {
            if (get_pos() == *pos)
                return XF_OK;
            goto header;    /* a stale EOF from before a reposition */
        }
        if (t != ZDATA) {
            st.errors++;
            if (++errs > RETRIES)
                return XF_ERRORS;
            continue;
        }
        if (get_pos() != *pos) {
            st.errors++;
            if (++errs > RETRIES)
                return XF_ERRORS;
            purge(SEC(1) / 2);
            continue;
        }
        for (;;) {
            end = read_subpacket(&n);
            if (end == RX_ABORT)
                return XF_ABORTED;
            if (end == RX_CANCEL)
                return XF_REMOTE;
            if (end < 0) {
                st.errors++;
                if (++errs > RETRIES)
                    return XF_ERRORS;
                purge(SEC(1) / 4);
                break;
            }
            errs = 0;
            if (n > 0 && fwrite(buf, 1, n, f) != (unsigned)n)
                return XF_FILE;
            *pos += n;
            st.done = *pos;
            check_abort();
            if (aborted)
                return XF_ABORTED;
            if (end == ZCRCW || end == ZCRCQ) {
                set_pos(*pos);
                send_hex_header(ZACK);
            }
            if (end == ZCRCW || end == ZCRCE)
                goto header;
        }
    }
}

static int zmodem_recv(void)
{
    FILE *f;
    char path[80], name[16];
    unsigned long pos, size, mtime;
    int t, n, rc, tries = 0;

    for (;;) {
        hdr[0] = 0;
        hdr[1] = 0;
        hdr[2] = 0;
        hdr[3] = CANFDX | CANOVIO | (xfer_crc32 ? CANFC32 : 0);
        send_hex_header(ZRINIT);
        t = get_header(SEC(5));
        switch (t) {
        case ZRQINIT:
        case RX_TIMEOUT:
            if (++tries > RETRIES)
                return st.files > 0 ? XF_OK : XF_TIMEOUT;
            continue;
        case RX_ABORT:
            zm_abort();
            return XF_ABORTED;
        case RX_CANCEL:
            return XF_REMOTE;
        case ZSINIT:
            if (read_subpacket(&n) >= 0) {
                set_pos(1);
                send_hex_header(ZACK);
            }
            continue;
        case ZFREECNT:
            set_pos(0xFFFFFFFFUL);
            send_hex_header(ZACK);
            continue;
        case ZCOMMAND:
            /* never run commands on a remote system's say-so */
            read_subpacket(&n);
            set_pos(1);
            send_hex_header(ZCOMPL);
            continue;
        case ZFIN:
            set_pos(0);
            send_hex_header(ZFIN);
            rx(SEC(1));
            rx(SEC(1) / 2);
            return XF_OK;
        case ZFILE:
            tries = 0;
            if (read_subpacket(&n) < 0) {
                st.errors++;
                continue;
            }
            buf[n] = 0;
            f = zm_open(&pos, path, name, &size, &mtime);
            if (f == NULL) {
                set_pos(0);
                send_hex_header(ZSKIP);
                continue;
            }
            strcpy(st.name, name);
            st.size = size;
            st.done = pos;
            st.start = pos;
            resume_note(name, size, mtime);
            rc = zm_recv_file(f, &pos);
            if (rc == XF_OK)
                set_date(f, mtime);
            fclose(f);
            if (rc == XF_OK) {
                remove(RESUME_FILE);
                st.files++;
                continue;
            }
            if (rc != XF_REMOTE)
                zm_abort();
            return rc;
        default:
            continue;
        }
    }
}

/* Streams from pos to end of file, then ZEOF. Returns 0 or XF_ code; a
 * repositioning request restarts the stream from the new offset. */
static int zm_stream(FILE *f, unsigned long *pos, unsigned rxbuf)
{
    int n, end, t, c;
    unsigned long sent_since;

    for (;;) {
        fseek(f, (long)*pos, SEEK_SET);
        set_pos(*pos);
        send_bin_header(ZDATA);
        sent_since = 0;
        for (;;) {
            n = (int)fread(buf, 1, (xfer_zap ? 8192 : 1024), f);
            sent_since += n;
            if (n < (xfer_zap ? 8192 : 1024))
                end = ZCRCE;
            else if (rxbuf != 0 && sent_since + (unsigned long)(xfer_zap ? 8192 : 1024) > rxbuf)
                end = ZCRCW;
            else
                end = ZCRCG;
            send_subpacket(buf, n, end);
            *pos += n;
            st.done = *pos;
            if (check_abort())
                return XF_ABORTED;
            if (end == ZCRCE)
                break;
            if (end == ZCRCW) {
                /* a receiver may repeat ZRINIT; only these answers count */
                do {
                    t = get_header(SEC(10));
                } while (t == ZRINIT || t == ZNAK);
                sent_since = 0;
                if (t == ZRPOS) {
                    *pos = get_pos();
                    st.errors++;
                    purge(1);
                    goto restart;
                }
                if (t == RX_CANCEL)
                    return XF_REMOTE;
                if (t != ZACK)
                    return fail(XF_TIMEOUT);
                set_pos(*pos);
                send_bin_header(ZDATA);
                continue;
            }
            /* look for a complaint from the receiver without stopping */
            c = uart_getc();
            if (c == ZPAD || c == CAN) {
                t = get_header(SEC(2));
                if (t == ZRPOS) {
                    *pos = get_pos();
                    st.errors++;
                    purge(1);
                    send_subpacket(buf, 0, ZCRCE);
                    goto restart;
                }
                if (t == RX_CANCEL)
                    return XF_REMOTE;
            }
        }
        set_pos(*pos);
        send_hex_header(ZEOF);
        for (;;) {
            t = get_header(SEC(10));
            if (t == ZRINIT)
                return XF_OK;
            if (t == ZRPOS) {
                *pos = get_pos();
                st.errors++;
                goto restart;
            }
            if (t == ZSKIP)
                return XF_OK;
            if (t == RX_CANCEL)
                return XF_REMOTE;
            if (t == RX_ABORT)
                return XF_ABORTED;
            if (t == RX_TIMEOUT)
                return XF_TIMEOUT;
        }
restart:
        ;
    }
}

static int zm_start(void)
{
    int t, tries;

    uart_puts("rz\r");
    for (tries = 0;; tries++) {
        if (tries > RETRIES)
            return XF_TIMEOUT;
        set_pos(0);
        send_hex_header(ZRQINIT);
        t = get_header(SEC(5));
        if (t == ZRINIT)
            break;
        if (t == RX_ABORT || t == RX_CANCEL)
            return t == RX_ABORT ? XF_ABORTED : XF_REMOTE;
    }
    zm_rxbuf = hdr[0] | ((unsigned)hdr[1] << 8);
    tx_frame_32 = xfer_crc32 && (hdr[3] & CANFC32) != 0;
    return XF_OK;
}

static int zm_file(FILE *f, const char *path)
{
    int t, tries, n, i;
    unsigned long pos = 0;
    char name[16];

    strcpy(name, base_name(path));
    for (i = 0; name[i]; i++)
        name[i] = (char)tolower((unsigned char)name[i]);
    for (tries = 0;; tries++) {
        if (tries > RETRIES)
            return XF_TIMEOUT;
        set_pos(0);
        send_bin_header(ZFILE);
        memset(buf, 0, sizeof buf);
        strcpy((char *)buf, name);
        n = (int)strlen(name) + 1;
        n += sprintf((char *)buf + n, "%lu 0 0", st.size) + 1;
        send_subpacket(buf, n, ZCRCW);
        do {
            t = get_header(SEC(10));
        } while (t == ZRINIT);      /* left over from our repeated ZRQINIT */
        if (t == ZRPOS) {
            pos = get_pos();
            break;
        }
        if (t == ZSKIP)
            return XF_OK;
        if (t == RX_CANCEL)
            return XF_REMOTE;
        if (t == RX_ABORT)
            return XF_ABORTED;
    }
    st.start = pos;
    st.done = pos;
    t = zm_stream(f, &pos, zm_rxbuf);
    if (t == XF_OK)
        st.files++;
    return t;
}

static int zm_finish(void)
{
    int t, tries;
    for (tries = 0; tries < RETRIES; tries++) {
        set_pos(0);
        send_hex_header(ZFIN);
        t = get_header(SEC(5));
        if (t == ZFIN) {
            uart_putc('O');
            uart_putc('O');
            return XF_OK;
        }
        if (t == RX_ABORT)
            return XF_ABORTED;
    }
    return XF_OK;   /* the data is safely across; only the farewell was lost */
}

/* ---- ASCII ---- */

static int ascii_send(FILE *f, unsigned pace)
{
    int c;
    unsigned long start;
    while ((c = fgetc(f)) != EOF) {
        if (c == 10)
            continue;
        uart_putc((unsigned char)c);
        st.done++;
        if (check_abort())
            return XF_ABORTED;
        if (c == 13 && pace > 0) {
            start = TICKS;
            while (SINCE(start) < pace) {
                if (uart_getc() < 0 && check_abort())
                    return XF_ABORTED;
            }
        }
    }
    st.files++;
    return XF_OK;
}

/* ---- entry points ---- */

static void begin(int proto, int sending, xfer_poll_fn poll)
{
    make_tables();
    memset(&st, 0, sizeof st);
    st.proto = proto;
    st.sending = sending;
    poll_fn = poll;
    aborted = 0;
    last_poll = 0;
    tx_frame_32 = 0;
}

int xfer_recv(int proto, const char *dir, const char *name, xfer_poll_fn poll)
{
    char out[16], safe[16];
    int rc;

    begin(proto, 0, poll);
    strncpy(dest_dir, dir, sizeof dest_dir - 1);
    dest_dir[sizeof dest_dir - 1] = 0;
    if (!uart_is_open())
        return XF_REMOTE;
    switch (proto) {
    case P_ZMODEM:
        rc = zmodem_recv();
        break;
    case P_YMODEM:
        rc = ymodem_recv();
        break;
    case P_XMODEM:
    case P_XMODEM1K:
        xfer_safe_name(name, safe);
        rc = xmodem_recv(safe, out);
        break;
    default:
        rc = XF_FILE;
    }
    if (poll != NULL)
        poll(&st);
    return rc;
}

/* Zmodem and Ymodem send the whole list in one session. */
int xfer_send_list(int proto, const char *const *paths, int count, unsigned pace_ticks, xfer_poll_fn poll)
{
    FILE *f;
    int rc = XF_OK, i, started = 0;

    begin(proto, 1, poll);
    if (!uart_is_open())
        return XF_REMOTE;
    for (i = 0; i < count && rc == XF_OK; i++) {
        f = fopen(paths[i], "rb");
        if (f == NULL) {
            rc = XF_FILE;
            break;
        }
        st.size = file_len(f);
        st.done = 0;
        st.start = 0;
        strncpy(st.name, base_name(paths[i]), sizeof st.name - 1);
        st.name[sizeof st.name - 1] = 0;
        if (!started) {
            started = 1;
            if (proto == P_ZMODEM)
                rc = zm_start();
            else if (proto == P_YMODEM) {
                int use_crc;
                rc = xy_wait_start(&use_crc);
            }
        }
        if (rc == XF_OK)
            switch (proto) {
            case P_ZMODEM:
                rc = zm_file(f, paths[i]);
                break;
            case P_YMODEM:
                rc = ymodem_file(f, paths[i]);
                break;
            case P_XMODEM:
                rc = xmodem_send(f, 0);
                break;
            case P_XMODEM1K:
                rc = xmodem_send(f, 1);
                break;
            default:
                rc = ascii_send(f, pace_ticks);
            }
        fclose(f);
    }
    /* a mailer still runs a session when it has nothing to send */
    if (count == 0 && proto == P_ZMODEM) {
        started = 1;
        rc = zm_start();
    }
    if (started) {
        if (rc == XF_OK && proto == P_ZMODEM)
            rc = zm_finish();
        else if (rc == XF_OK && proto == P_YMODEM)
            rc = ymodem_end();
        else if (rc == XF_ABORTED && (proto == P_ZMODEM || proto == P_YMODEM))
            zm_abort();
        else if (rc != XF_OK && rc != XF_REMOTE && proto == P_YMODEM)
            send_cancel();
    }
    if (poll != NULL)
        poll(&st);
    return rc;
}

int xfer_send(int proto, const char *path, unsigned pace_ticks, xfer_poll_fn poll)
{
    return xfer_send_list(proto, &path, 1, pace_ticks, poll);
}

const char *xfer_message(int rc)
{
    switch (rc) {
    case XF_OK:      return "Transfer complete";
    case XF_ABORTED: return "Transfer aborted";
    case XF_TIMEOUT: return "Transfer timed out";
    case XF_FILE:    return "File or disk error";
    case XF_REMOTE:  return "Cancelled by remote, or port closed";
    default:         return "Too many errors";
    }
}
