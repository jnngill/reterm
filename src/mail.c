/* EMSI (FSC-0056) sessions, BinkleyTerm-style outbound, file requests, netmail
 * packets and the raw nodelist. A caller's claimed address proves nothing, so
 * waiting mail goes only to systems that gave the agreed password. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include "ticks.h"
#include <i86.h>
#include <bios.h>
#include <direct.h>
#include <malloc.h>
#include "uart.h"
#include "xfer.h"
#include "script.h"
#include "mail.h"
#include "more.h"
#include "config.h"

#define TICKS (*(volatile unsigned long far *)MK_FP(0x40, 0x6C))
#define TICKS_PER_DAY 1573040UL
#define SEC 18UL
#define DAT_MAX 4096U
#define MAX_SEND 32
#define MAX_OUT 40

enum { T_NONE, T_INQ, T_REQ, T_ACK, T_NAK, T_DAT, T_HBT, T_ICI, T_ESC, T_CR, T_OTHER };

typedef struct {
    char path[80];
    char original[80];      /* a netmail to name back if the session fails */
    int  after;             /* 0 keep, 1 delete, 2 truncate */
} sendfile;

mcfg mc;
iemsi_login mail_ici;
int event_answer = 1, event_users = 1, event_requests = 1;

static char far *dat;
static unsigned dat_len;
static sendfile send_list[MAX_SEND];
static int send_n;
static char flows[8][80];
static int flow_n;
static const char *list_ptrs[MAX_SEND];
static faddr remote[MAIL_ADDRS];
static int remote_n;
static char remote_pw[20];
static int remote_no_pickup, remote_hold, remote_no_req;

/* ---- time that survives midnight ---- */

static unsigned long now_ticks(void)
{
    static unsigned long last, days;
    unsigned long t = TICKS;
    if (t < last)
        days++;
    last = t;
    return t + days * TICKS_PER_DAY;
}

/* ---- configuration ---- */

static void set_str(char *d, const char *s, unsigned n)
{
    strncpy(d, s, n - 1);
    d[n - 1] = 0;
}

int faddr_parse(const char *s, faddr *a)
{
    int n;
    a->zone = a->net = a->node = a->point = 0;
    n = sscanf(s, "%d:%d/%d.%d", &a->zone, &a->net, &a->node, &a->point);
    if (n >= 3)
        return 1;
    a->zone = mc.naddr > 0 ? mc.addr[0].zone : 1;
    return sscanf(s, "%d/%d.%d", &a->net, &a->node, &a->point) >= 2;
}

void faddr_text(const faddr *a, char *out)
{
    if (a->point)
        sprintf(out, "%d:%d/%d.%d", a->zone, a->net, a->node, a->point);
    else
        sprintf(out, "%d:%d/%d", a->zone, a->net, a->node);
}

void mail_load(void)
{
    FILE *f = fopen("RETERM.MLR", "r");
    char line[120], *v;

    memset(&mc, 0, sizeof mc);
    strcpy(mc.inbound, "INBOUND\\");
    strcpy(mc.unsecure, "UNSECURE\\");
    strcpy(mc.outbound, "OUTBOUND");
    strcpy(mc.password_file, "PASSWORD.TXT");
    strcpy(mc.ok_file, "OKFILE.TXT");
    strcpy(mc.system, "RETERM Mail System");
    strcpy(mc.location, "-Unpublished-");
    strcpy(mc.phone, "-Unpublished-");
    mc.pickup = 1;
    mc.redial = 3;
    mc.send_akas = 1;
    mc.allow_requests = 1;
    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '%' || (v = strchr(line, ' ')) == NULL)
            continue;
        *v++ = 0;
        while (*v == ' ')
            v++;
        strupr(line);
#define S(key, field) if (strcmp(line, key) == 0) set_str(mc.field, v, sizeof mc.field)
#define N(key, field) if (strcmp(line, key) == 0) mc.field = atoi(v)
        S("SYSTEM", system); S("SYSOP", sysop); S("LOCATION", location); S("PHONE", phone);
        S("FLAGS", flags); S("INBOUND", inbound); S("UNSECURE", unsecure); S("OUTBOUND", outbound);
        S("PASSWORDS", password_file); S("OKFILE", ok_file); S("NODELIST", nodelist);
        S("IMPORT", importer); S("EXPORT", exporter); S("EDITOR", editor); S("AFTERMAIL", after_mail);
        N("PICKUP", pickup); N("REDIAL", redial); N("SENDAKAS", send_akas);
        N("ALLOWREQUESTS", allow_requests); N("ZONEMATCH", zone_match); N("ZEDZAP", zedzap);
#undef S
#undef N
        if (strcmp(line, "ADDRESS") == 0 && mc.naddr < MAIL_ADDRS && faddr_parse(v, &mc.addr[mc.naddr]))
            mc.naddr++;
        /* BOSS comment|phone|password|autodial */
        if (strcmp(line, "BOSS") == 0 && mc.nboss < MAIL_BOSSES) {
            mboss *b = &mc.boss[mc.nboss++];
            char *p = strchr(v, '|'), *q = p != NULL ? strchr(p + 1, '|') : NULL;
            char *r = q != NULL ? strchr(q + 1, '|') : NULL;
            if (p != NULL) *p++ = 0;
            if (q != NULL) *q++ = 0;
            if (r != NULL) *r++ = 0;
            set_str(b->comment, v, sizeof b->comment);
            if (p != NULL) set_str(b->phone, p, sizeof b->phone);
            if (q != NULL) set_str(b->password, q, sizeof b->password);
            b->autodial = r != NULL ? atoi(r) : 1;
        }
    }
    fclose(f);
    mc.configured = mc.naddr > 0;
    if (mc.configured) {
        char t[44];
        strcpy(t, mc.inbound);
        if (t[strlen(t) - 1] == '\\')
            t[strlen(t) - 1] = 0;
        mkdir(t);
        strcpy(t, mc.unsecure);
        if (t[strlen(t) - 1] == '\\')
            t[strlen(t) - 1] = 0;
        mkdir(t);
        mkdir(mc.outbound);
    }
    if (dat == NULL)
        dat = (char far *)_fmalloc(DAT_MAX + 64);
}

void mail_log(const char *fmt, const char *a, const char *b)
{
    FILE *f = fopen("MAIL.LOG", "a");
    char line[200];
    struct dosdate_t d;
    struct dostime_t t;

    if (f == NULL)
        return;
    _dos_getdate(&d);
    _dos_gettime(&t);
    sprintf(line, fmt, a, b);
    fprintf(f, "%02d-%02d-%04d %02d:%02d:%02d %s\n", d.day, d.month, d.year, t.hour, t.minute, t.second, line);
    fclose(f);
}

/* ---- passwords ---- */

const char *password_for(const faddr *a)
{
    static char pw[20];
    char line[90], text[30], addr[30], word[20];
    FILE *f = fopen(mc.password_file, "r");
    faddr t;

    pw[0] = 0;
    if (f == NULL)
        return pw;
    faddr_text(a, text);
    while (fgets(line, sizeof line, f) != NULL) {
        if (line[0] == '%' || sscanf(line, "%29s %19s", addr, word) != 2 || !faddr_parse(addr, &t))
            continue;
        if (t.zone == a->zone && t.net == a->net && t.node == a->node && t.point == a->point) {
            strcpy(pw, word);
            break;
        }
    }
    fclose(f);
    return pw;
}

/* ---- EMSI framing ---- */

static unsigned crc16_add(unsigned crc, unsigned char b)
{
    int i;
    crc ^= (unsigned)b << 8;
    for (i = 0; i < 8; i++)
        crc = (crc & 0x8000U) ? (crc << 1) ^ 0x1021 : crc << 1;
    return crc & 0xFFFFU;
}

static void send_far(const char far *s, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++)
        uart_putc((unsigned char)s[i]);
}

static unsigned add_str(unsigned at, const char *s)
{
    _fstrcpy(dat + at, s);
    return at + (unsigned)strlen(s);
}

/* Escapes a value: the closing marks are doubled, control bytes go as \hh. */
static unsigned add_field(unsigned at, const char *s, char close)
{
    char hex[4];
    for (; *s && at < DAT_MAX - 8; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == (unsigned char)close || c == '}' || c == ']') {
            dat[at++] = (char)c;
            dat[at++] = (char)c;
        } else if (c == '\\') {
            dat[at++] = '\\';
            dat[at++] = '\\';
        } else if (c < 32 || c > 126) {
            sprintf(hex, "\\%02X", c);
            at = add_str(at, hex);
        } else {
            dat[at++] = (char)c;
        }
    }
    return at;
}

int mail_zone;                  /* of the other system, 0 when unknown */

static void send_emsi_dat(const char *password)
{
    char t[30], s[20];
    unsigned at = 0, i, crc = 0;
    int shown = 0;
    int k, n = mc.send_akas ? mc.naddr : 1;

    at = add_str(at, "{EMSI}{");
    for (k = 0; k < n; k++) {
        faddr_text(&mc.addr[k], t);
        if (mc.zone_match && mail_zone && mc.addr[k].zone != mail_zone && (shown || k + 1 < n))
            continue;           /* but one address at least */
        if (shown++)
            at = add_str(at, " ");
        at = add_str(at, t);
    }
    at = add_str(at, "}{");
    at = add_field(at, password, '}');
    at = add_str(at, mc.pickup ? "}{8N1,PUA}{" : "}{8N1,NPU}{");
    at = add_str(at, mc.zedzap ? "ZAP,ZMO,ARC,XMA,FNC}{FE}{RETERM}{" RETERM_VERSION "}{1}{IDENT}{["
                               : "ZMO,ARC,XMA,FNC}{FE}{RETERM}{" RETERM_VERSION "}{1}{IDENT}{[");
    at = add_field(at, mc.system, ']');
    at = add_str(at, "][");
    at = add_field(at, mc.location, ']');
    at = add_str(at, "][");
    at = add_field(at, mc.sysop, ']');
    at = add_str(at, "][");
    at = add_field(at, mc.phone, ']');
    sprintf(s, "][%ld][", host_baud());
    at = add_str(at, s);
    at = add_field(at, mc.flags, ']');
    at = add_str(at, "]}");
    dat_len = at;
    sprintf(s, "EMSI_DAT%04X", at);
    for (i = 0; s[i]; i++)
        crc = crc16_add(crc, (unsigned char)s[i]);
    for (i = 0; i < at; i++)
        crc = crc16_add(crc, (unsigned char)dat[i]);
    uart_puts("**");
    uart_puts(s);
    send_far(dat, at);
    sprintf(s, "%04X\r", crc);
    uart_puts(s);
}

static int read_byte(unsigned long until)
{
    int c;
    while (now_ticks() < until) {
        if ((c = uart_getc()) >= 0)
            return c;
        host_present();
    }
    return -1;
}

static int hex_digit(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int read_hex(unsigned long until, int digits, unsigned *out)
{
    unsigned v = 0;
    int i, c, d;
    for (i = 0; i < digits; i++) {
        c = read_byte(until);
        if (c < 0 || (d = hex_digit(c)) < 0)
            return 0;
        v = (v << 4) | d;
    }
    *out = v;
    return 1;
}

/* EMSI.LOG, when Alt-O asks for it: what each side said. */
static void emsi_note(const char *who, const char *what)
{
    FILE *f;
    if (!cf.emsi_debug || (f = fopen("EMSI.LOG", "a")) == NULL)
        return;
    fprintf(f, "%8lu %s %s\n", BIOS_TICK_NOW, who, what);
    fclose(f);
}

/* Waits for the next EMSI sequence; a DAT or ICI body lands in dat. */
static int read_token(unsigned secs, int human_keys)
{
    static const char mark[] = "**EMSI_";
    unsigned long until = now_ticks() + secs * SEC;
    char name[4];
    int m = 0, c, i;

    while ((c = read_byte(until)) >= 0) {
        if (m == 0 && human_keys && c == 27)
            return T_ESC;
        if (m == 0 && human_keys && c == 13)
            return T_CR;
        if ((char)c == mark[m]) {
            if (++m < 7)
                continue;
            for (i = 0; i < 3; i++) {
                if ((c = read_byte(until)) < 0)
                    return T_NONE;
                name[i] = (char)c;
            }
            name[3] = 0;
            m = 0;
            emsi_note("received", name);
            if (strcmp(name, "DAT") == 0 || strcmp(name, "ICI") == 0) {
                unsigned len, crc = 0, want, k;
                unsigned char far *p = (unsigned char far *)dat;
                char s[16];
                if (!read_hex(until, 4, &len) || len > DAT_MAX)
                    return T_NAK;
                for (k = 0; k < len; k++) {
                    if ((c = read_byte(until + 5 * SEC)) < 0)
                        return T_NAK;
                    p[k] = (unsigned char)c;
                }
                p[len] = 0;
                dat_len = len;
                if (name[0] == 'I') {
                    /* ICI carries a 32-bit check, which is read but not needed
                     * to decide anything here: the password is the real test */
                    unsigned a, b;
                    return read_hex(until, 4, &a) && read_hex(until, 4, &b) ? T_ICI : T_NAK;
                }
                sprintf(s, "EMSI_DAT%04X", len);
                for (k = 0; s[k]; k++)
                    crc = crc16_add(crc, (unsigned char)s[k]);
                for (k = 0; k < len; k++)
                    crc = crc16_add(crc, p[k]);
                if (!read_hex(until, 4, &want) || want != crc)
                    return T_NAK;
                return T_DAT;
            }
            for (i = 0; i < 4; i++)         /* the check on short sequences */
                if ((c = read_byte(until)) < 0)
                    return T_NONE;
            if (strcmp(name, "INQ") == 0) return T_INQ;
            if (strcmp(name, "REQ") == 0) return T_REQ;
            if (strcmp(name, "ACK") == 0) return T_ACK;
            if (strcmp(name, "NAK") == 0) return T_NAK;
            if (strcmp(name, "HBT") == 0) return T_HBT;
            return T_OTHER;
        }
        m = (char)c == mark[0] ? 1 : 0;
    }
    return T_NONE;
}

/* Copies out one {field}, undoing the escapes. */
static const char far *get_field(const char far *p, char *out, int size)
{
    int n = 0;
    if (*p != '{') {
        out[0] = 0;
        return NULL;
    }
    p++;
    while (*p) {
        if (*p == '}') {
            if (p[1] == '}')
                p++;
            else
                break;
        } else if (*p == '\\' && p[1] == '\\') {
            p++;
        } else if (*p == '\\' && hex_digit(p[1]) >= 0 && hex_digit(p[2]) >= 0) {
            if (n < size - 1)
                out[n++] = (char)(hex_digit(p[1]) * 16 + hex_digit(p[2]));
            p += 3;
            continue;
        }
        if (n < size - 1)
            out[n++] = *p;
        p++;
    }
    out[n] = 0;
    return *p == '}' ? p + 1 : NULL;
}

static int remote_zap;

static int parse_remote(void)
{
    const char far *p = dat;
    char f[120], *tok;
    faddr a;

    p = get_field(p, f, sizeof f);
    if (p == NULL || strcmp(f, "EMSI") != 0)
        return 0;
    p = get_field(p, f, sizeof f);
    if (p == NULL)
        return 0;
    remote_n = 0;
    for (tok = strtok(f, " "); tok != NULL && remote_n < MAIL_ADDRS; tok = strtok(NULL, " "))
        if (faddr_parse(tok, &a))
            remote[remote_n++] = a;
    if (remote_n == 0)
        return 0;
    p = get_field(p, remote_pw, sizeof remote_pw);
    if (p == NULL)
        return 0;
    p = get_field(p, f, sizeof f);
    if (p == NULL)
        return 0;
    strupr(f);
    remote_no_pickup = strstr(f, "NPU") != NULL;
    remote_hold = strstr(f, "HAT") != NULL;
    remote_no_req = strstr(f, "HRQ") != NULL;
    p = get_field(p, f, sizeof f);
    if (p == NULL)
        return 0;
    strupr(f);
    remote_zap = strstr(f, "ZAP") != NULL;
    return strstr(f, "ZMO") != NULL || remote_zap;
}

static void send_token(const char *t)
{
    emsi_note("sent", t);
    uart_puts(t);
    uart_putc('\r');
}

/* Caller: INQ until the other side asks for our data. */
static int handshake_call(const char *password)
{
    unsigned long until = now_ticks() + 40 * SEC;
    int t, tries;

    for (;;) {
        if (now_ticks() > until)
            return 0;
        send_token("**EMSI_INQC816");
        t = read_token(3, 0);
        if (t == T_REQ)
            break;
    }
    for (tries = 0; tries < 6; tries++) {
        send_emsi_dat(password);
        do {
            t = read_token(8, 0);
        } while (t == T_REQ || t == T_HBT);
        if (t == T_ACK)
            break;
    }
    if (t != T_ACK)
        return 0;
    for (tries = 0; tries < 6; tries++) {
        t = read_token(10, 0);
        if (t == T_DAT) {
            send_token("**EMSI_ACKA490");
            send_token("**EMSI_ACKA490");
            return parse_remote();
        }
        if (t == T_NONE || t == T_NAK)
            send_token("**EMSI_NAKEEC3");
    }
    return 0;
}

/* Answerer, once the caller's INQ has been seen. */
static int handshake_answer(void)
{
    int t, tries;

    for (tries = 0; tries < 6; tries++) {
        send_token("**EMSI_REQA77E");
        t = read_token(8, 0);
        if (t == T_DAT)
            break;
        if (t == T_NAK)
            send_token("**EMSI_NAKEEC3");
    }
    if (t != T_DAT || !parse_remote())
        return 0;
    send_token("**EMSI_ACKA490");
    send_token("**EMSI_ACKA490");
    return 1;
}

static int handshake_answer_tail(const char *password)
{
    int t, tries;
    for (tries = 0; tries < 6; tries++) {
        send_emsi_dat(password);
        do {
            t = read_token(8, 0);
        } while (t == T_HBT || t == T_REQ || t == T_INQ);
        if (t == T_ACK)
            return 1;
    }
    return 0;
}

/* ---- outbound ---- */

static void base_path(const faddr *a, char *out)
{
    char dir[60];
    int main_zone = mc.naddr > 0 ? mc.addr[0].zone : a->zone;

    if (a->zone == main_zone)
        strcpy(dir, mc.outbound);
    else
        sprintf(dir, "%s.%03X", mc.outbound, a->zone);
    if (a->point)
        sprintf(out, "%s\\%04X%04X.PNT\\0000%04X", dir, a->net, a->node, a->point);
    else
        sprintf(out, "%s\\%04X%04X", dir, a->net, a->node);
}

static void make_dirs_for(const faddr *a)
{
    char p[80], *s;
    base_path(a, p);
    s = strrchr(p, '\\');
    if (s != NULL) {
        *s = 0;
        mkdir(p);
        s = strrchr(p, '\\');
        if (s != NULL) {
            *s = 0;
            mkdir(p);
        }
    }
}

static int exists(const char *p)
{
    struct find_t f;
    return _dos_findfirst(p, _A_NORMAL | _A_RDONLY | _A_ARCH, &f) == 0;
}

static void add_send(const char *path, const char *original, int after)
{
    if (send_n >= MAX_SEND || !exists(path))
        return;
    strcpy(send_list[send_n].path, path);
    strcpy(send_list[send_n].original, original);
    send_list[send_n].after = after;
    send_n++;
}

static void collect_flow(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[90];

    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        char *p = line;
        int after = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (*p == '^') { after = 1; p++; }
        else if (*p == '#') { after = 2; p++; }
        else if (*p == '~' || *p == ';') continue;
        if (*p)
            add_send(p, "", after);
    }
    fclose(f);
    if (flow_n < 8)
        strcpy(flows[flow_n++], path);
}

/* Everything for one address except what is on hold. */
static void collect_for(const faddr *a)
{
    static const char kinds[] = "ICDF";
    char base[80], p[84], q[84];
    int i;
    static unsigned long stamp;

    base_path(a, base);
    for (i = 0; kinds[i]; i++) {
        sprintf(p, "%s.%cUT", base, kinds[i]);
        if (exists(p)) {
            char dir[80], *s;
            strcpy(dir, base);
            s = strrchr(dir, '\\');
            if (s != NULL)
                s[1] = 0;
            else
                dir[0] = 0;
            /* a netmail goes as a packet with a unique name */
            sprintf(q, "%s%08lX.PKT", dir, (unsigned long)TICKS + ++stamp);
            if (rename(p, q) == 0)
                add_send(q, p, 1);
        }
        sprintf(p, "%s.%cLO", base, kinds[i]);
        if (exists(p))
            collect_flow(p);
    }
    sprintf(p, "%s.REQ", base);
    add_send(p, "", 1);
}

static void finish_sending(int ok)
{
    int i;
    for (i = 0; i < send_n; i++) {
        sendfile *s = &send_list[i];
        if (!ok) {
            if (s->original[0])
                rename(s->path, s->original);
            continue;
        }
        if (s->after == 1)
            remove(s->path);
        else if (s->after == 2) {
            FILE *f = fopen(s->path, "wb");
            if (f != NULL)
                fclose(f);
        }
    }
    if (ok)
        for (i = 0; i < flow_n; i++)
            remove(flows[i]);
    send_n = 0;
    flow_n = 0;
}

/* ---- file requests ---- */

static int request_allowed(const char *name, char *found)
{
    FILE *f = fopen(mc.ok_file, "r");
    char line[100], *sp;
    char safe[16], upper[16];
    struct find_t ff;
    int ok = 0;

    /* a request is one plain name; a path or device never reaches the disk */
    if (f == NULL || strlen(name) > 12) {
        if (f != NULL)
            fclose(f);
        return 0;
    }
    strcpy(upper, name);
    strupr(upper);
    xfer_safe_name(upper, safe);
    if (strcmp(safe, upper) != 0) {
        fclose(f);
        return 0;
    }
    while (!ok && fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '%' || line[0] == 0)
            continue;
        if (line[0] == '@') {       /* @MAGIC path */
            sp = strchr(line, ' ');
            if (sp != NULL) {
                *sp = 0;
                if (stricmp(line + 1, upper) == 0 && exists(sp + 1)) {
                    strcpy(found, sp + 1);
                    ok = 1;
                }
            }
        } else {                    /* a directory whose files may be requested */
            char pat[90];
            int n = (int)strlen(line);
            sprintf(pat, "%s%s%s", line, n > 0 && line[n - 1] == '\\' ? "" : "\\", upper);
            if (_dos_findfirst(pat, _A_NORMAL | _A_RDONLY | _A_ARCH, &ff) == 0) {
                strcpy(found, pat);
                ok = 1;
            }
        }
    }
    fclose(f);
    return ok;
}

static void process_requests(const char *dir)
{
    char pat[60], path[70], line[60], found[90], word[16];
    struct find_t ff;
    FILE *f;
    int served = 0;

    sprintf(pat, "%s*.REQ", dir);
    if (_dos_findfirst(pat, _A_NORMAL | _A_ARCH, &ff) != 0)
        return;
    do {
        sprintf(path, "%s%s", dir, ff.name);
        f = fopen(path, "r");
        if (f == NULL)
            continue;
        while (served < 16 && fgets(line, sizeof line, f) != NULL) {
            word[0] = 0;
            sscanf(line, "%15s", word);
            if (word[0] && request_allowed(word, found)) {
                add_send(found, "", 0);
                mail_log("Request %s served", word, "");
                served++;
            } else if (word[0]) {
                mail_log("Request %s refused", word, "");
            }
        }
        fclose(f);
        remove(path);
    } while (_dos_findnext(&ff) == 0);
}

/* ---- a session ---- */

static int send_batch(void)
{
    int i, rc;
    for (i = 0; i < send_n; i++)
        list_ptrs[i] = send_list[i].path;
    rc = xfer_send_list(P_ZMODEM, list_ptrs, send_n, 0, NULL);
    finish_sending(rc == XF_OK);
    return rc;
}

int mail_session(int we_called, const char *password)
{
    const char *inbound = mc.inbound;
    int i, protected_call = 0, rc = 0;
    char t[30], expected[20];

    if (!mc.configured)
        return -1;
    if (we_called) {
        mail_log("Handshake with %s", "called system", "");
        if (!handshake_call(password)) {
            mail_log("EMSI handshake failed", "", "");
            return -2;
        }
        protected_call = 1;
    } else {
        if (!handshake_answer()) {
            mail_log("EMSI handshake failed", "", "");
            return -2;
        }
        /* a claimed address proves nothing until its password matches */
        strcpy(expected, "");
        for (i = 0; i < remote_n && expected[0] == 0; i++)
            strcpy(expected, password_for(&remote[i]));
        if (expected[0] && stricmp(expected, remote_pw) == 0) {
            protected_call = 1;
        } else if (expected[0]) {
            send_emsi_dat("BAD_PASS");
            faddr_text(&remote[0], t);
            mail_log("Bad password from %s", t, "");
            return -3;
        }
        if (!protected_call)
            inbound = mc.unsecure;
        mail_zone = remote[0].zone;
        if (!handshake_answer_tail(expected))
            return -2;
    }
    xfer_zap = mc.zedzap && remote_zap;
    faddr_text(&remote[0], t);
    mail_log("Session with %s %s", t, protected_call ? "(password protected)" : "(unprotected)");

    send_n = 0;
    flow_n = 0;
    if (protected_call && !remote_no_pickup && !remote_hold)
        for (i = 0; i < remote_n; i++)
            collect_for(&remote[i]);

    if (we_called) {
        rc = send_batch();
        if (rc == XF_OK)
            rc = xfer_recv(P_ZMODEM, inbound, "", NULL);
        process_requests(inbound);
        send_n = 0;
    } else {
        /* the caller sends first; our batch may then include what it requested */
        rc = xfer_recv(P_ZMODEM, inbound, "", NULL);
        if (rc == XF_OK) {
            if (mc.allow_requests && event_requests && !remote_no_req)
                process_requests(inbound);
            rc = send_batch();
        } else {
            finish_sending(0);
        }
    }
    xfer_zap = 0;
    mail_zone = 0;
    mail_log("Session ended: %s", xfer_message(rc), "");
    if (mc.after_mail[0])
        dos_run(mc.after_mail, 0);
    return rc == XF_OK ? 0 : -4;
}

/* ---- host side detection, and IEMSI ---- */

int mail_detect(void)
{
    int t, tries;
    const char far *p;
    char skip[8];

    for (tries = 0; tries < 2; tries++) {
        send_token("**EMSI_IRQ8E08");
        if (mc.configured)
            send_token("**EMSI_REQA77E");
        do {
            t = read_token(2, 1);
        } while (t == T_REQ || t == T_HBT || t == T_OTHER);
        switch (t) {
        case T_INQ:
            return mc.configured && event_answer ? 1 : 0;
        case T_ESC:
        case T_CR:
            return 2;
        case T_ICI:
            p = dat;
            p = get_field(p, mail_ici.name, sizeof mail_ici.name);
            if (p != NULL) p = get_field(p, skip, sizeof skip);     /* alias */
            if (p != NULL) p = get_field(p, skip, sizeof skip);     /* location */
            if (p != NULL) p = get_field(p, skip, sizeof skip);     /* data phone */
            if (p != NULL) p = get_field(p, skip, sizeof skip);     /* voice phone */
            if (p != NULL) p = get_field(p, mail_ici.password, sizeof mail_ici.password);
            return p != NULL && mail_ici.name[0] ? 3 : 0;
        }
    }
    return 0;
}

static unsigned long crc32_of(const char far *p, unsigned n)
{
    unsigned long c = 0xFFFFFFFFUL;
    unsigned i;
    int b;
    for (i = 0; i < n; i++) {
        c ^= (unsigned char)p[i];
        for (b = 0; b < 8; b++)
            c = (c & 1) ? (c >> 1) ^ 0xEDB88320UL : c >> 1;
    }
    return ~c;
}

static void send_iemsi(const char *kind, unsigned len)
{
    char s[24];
    unsigned long crc;

    sprintf(s, "EMSI_%s%04X", kind, len);
    uart_puts("**");
    uart_puts(s);
    send_far(dat, len);
    /* the check covers the name and length as well as the data */
    {
        char far *copy = (char far *)_fmalloc(len + 16);
        if (copy == NULL)
            return;
        _fmemcpy(copy, s, 12);
        _fmemcpy(copy + 12, dat, len);
        crc = crc32_of(copy, len + 12);
        _ffree(copy);
    }
    sprintf(s, "%08lX\r", crc);
    uart_puts(s);
}

void iemsi_accept(void)
{
    unsigned at = 0;
    at = add_str(at, "{RETERM," RETERM_VERSION "}{");
    at = add_field(at, mc.system[0] ? mc.system : "RETERM Host", '}');
    at = add_str(at, "}{");
    at = add_field(at, mc.location, '}');
    at = add_str(at, "}{");
    at = add_field(at, mc.sysop, '}');
    at = add_str(at, "}{}{}{}{ZMO}");
    send_iemsi("ISI", at);
}

void iemsi_client(const char *name, const char *password)
{
    unsigned at = 0;
    if (dat == NULL)
        dat = (char far *)_fmalloc(DAT_MAX + 64);
    if (dat == NULL || name[0] == 0)
        return;
    at = add_str(at, "{");
    at = add_field(at, name, '}');
    at = add_str(at, "}{}{");
    at = add_field(at, cf.location[0] ? cf.location : mc.location, '}');
    at = add_str(at, "}{");
    at = add_field(at, cf.phone, '}');
    at = add_str(at, "}{}{");
    at = add_field(at, password, '}');
    at = add_str(at, "}{}{ANSI,24,80,0}{ZMO}{NEWS,MAIL,FILE,HOT,CLR,HUSH,MORE}{}{RETERM," RETERM_VERSION ",1}{}");
    send_iemsi("ICI", at);
}

/* ---- netmail ---- */

static void put16(FILE *f, unsigned v)
{
    fputc(v & 0xFF, f);
    fputc(v >> 8, f);
}

/* Writes a Type 2+ packet holding one message, appending to any waiting. */
int netmail_write(const faddr *to, const char *to_name, const char *subject, const char far *body, unsigned len)
{
    char base[80], p[84], s[44], from_text[30], to_text[30];
    const faddr *me = &mc.addr[0];
    const char *pw = password_for(to);
    struct dosdate_t d;
    struct dostime_t t;
    static const char *const months[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    FILE *f;
    int i, is_new;
    unsigned u;

    make_dirs_for(to);
    base_path(to, base);
    sprintf(p, "%s.CUT", base);
    is_new = !exists(p);
    f = fopen(p, is_new ? "wb" : "r+b");
    if (f == NULL)
        return 0;
    _dos_getdate(&d);
    _dos_gettime(&t);
    if (is_new) {
        put16(f, me->node); put16(f, to->node);
        put16(f, d.year); put16(f, d.month - 1); put16(f, d.day);
        put16(f, t.hour); put16(f, t.minute); put16(f, t.second);
        put16(f, 0); put16(f, 2);
        put16(f, me->net); put16(f, to->net);
        fputc(0xFE, f); fputc(5, f);            /* product code, major version */
        for (i = 0; i < 8; i++)
            fputc(pw[0] && i < (int)strlen(pw) ? toupper((unsigned char)pw[i]) : 0, f);
        put16(f, me->zone); put16(f, to->zone);
        put16(f, 0);                            /* auxnet */
        put16(f, 0x0100);                       /* capability word, byte swapped */
        fputc(0, f); fputc(0, f);               /* product high, minor version */
        put16(f, 0x0001);                       /* capability word: Type 2+ */
        put16(f, me->zone); put16(f, to->zone);
        put16(f, me->point); put16(f, to->point);
        put16(f, 0); put16(f, 0);               /* product data */
    } else {
        fseek(f, -2L, SEEK_END);                /* over the old terminator */
    }
    put16(f, 2);
    put16(f, me->node); put16(f, to->node);
    put16(f, me->net); put16(f, to->net);
    put16(f, 0x0101);                           /* private, crash */
    put16(f, 0);
    sprintf(s, "%02d %s %02d  %02d:%02d:%02d", d.day, months[(d.month - 1) % 12], d.year % 100,
            t.hour, t.minute, t.second);
    fwrite(s, 1, 19, f);
    fputc(0, f);
    fputs(to_name, f); fputc(0, f);
    fputs(mc.sysop, f); fputc(0, f);
    fputs(subject, f); fputc(0, f);
    fprintf(f, "\001INTL %d:%d/%d %d:%d/%d\r", to->zone, to->net, to->node, me->zone, me->net, me->node);
    if (me->point)
        fprintf(f, "\001FMPT %d\r", me->point);
    if (to->point)
        fprintf(f, "\001TOPT %d\r", to->point);
    faddr_text(me, from_text);
    faddr_text(to, to_text);
    fprintf(f, "\001MSGID: %s %08lX\r", from_text, TICKS);
    fprintf(f, "\001PID: RETERM " RETERM_VERSION "\r");
    for (u = 0; u < len; u++)
        fputc(body[u] == '\n' ? '\r' : body[u], f);
    fprintf(f, "\r--- RETERM " RETERM_VERSION "\r");
    fputc(0, f);
    put16(f, 0);
    return fclose(f) == 0;
}

/* ---- adding to the outbound ---- */

int outbound_add_file(const faddr *to, const char *path)
{
    char base[80], p[84];
    FILE *f;
    make_dirs_for(to);
    base_path(to, base);
    sprintf(p, "%s.CLO", base);
    f = fopen(p, "a");
    if (f == NULL)
        return 0;
    fprintf(f, "%s\n", path);
    return fclose(f) == 0;
}

int outbound_add_request(const faddr *to, const char *name)
{
    char base[80], p[84];
    FILE *f;
    make_dirs_for(to);
    base_path(to, base);
    sprintf(p, "%s.REQ", base);
    f = fopen(p, "a");
    if (f == NULL)
        return 0;
    fprintf(f, "%s\n", name);
    return fclose(f) == 0;
}

/* ---- reading the outbound ---- */

typedef struct {
    faddr a;
    char kind[4];
    char path[80];
    char line[60];
} oitem;

static oitem far *items;
static int nitems;

static void scan_dir(const char *dir, int zone, int want_point_of_net, int net, int node)
{
    struct find_t f;
    char pat[70], sub[80], *dot;
    unsigned long a, b;

    sprintf(pat, "%s\\*.*", dir);
    if (_dos_findfirst(pat, _A_NORMAL | _A_ARCH | _A_SUBDIR, &f) != 0)
        return;
    do {
        dot = strchr(f.name, '.');
        if (f.name[0] == '.' || dot == NULL || dot - f.name != 8)
            continue;
        if (sscanf(f.name, "%4lx%4lx", &a, &b) != 2)
            continue;
        if ((f.attrib & _A_SUBDIR) && stricmp(dot, ".PNT") == 0) {
            sprintf(sub, "%s\\%s", dir, f.name);
            scan_dir(sub, zone, 1, (int)a, (int)b);
            continue;
        }
        if (f.attrib & _A_SUBDIR)
            continue;
        strupr(dot);
        if (strcmp(dot + 1, "REQ") == 0 || (dot[2] == 'U' && dot[3] == 'T') || (dot[2] == 'L' && dot[3] == 'O')) {
            oitem it;
            char text[26];
            if (nitems >= MAX_OUT)
                return;
            it.a.zone = zone;
            it.a.net = want_point_of_net ? net : (int)a;
            it.a.node = want_point_of_net ? node : (int)b;
            it.a.point = want_point_of_net ? (int)b : 0;
            strcpy(it.kind, dot + 1);
            sprintf(it.path, "%s\\%s", dir, f.name);
            faddr_text(&it.a, text);
            sprintf(it.line, "%-20s %8lu  %s", text, f.size, it.kind);
            _fmemcpy(&items[nitems++], &it, sizeof it);
        }
    } while (_dos_findnext(&f) == 0);
}

int outbound_scan(void)
{
    struct find_t f;
    char pat[60], dir[60], *dot;
    unsigned z;

    if (items == NULL)
        items = (oitem far *)_fmalloc(MAX_OUT * sizeof(oitem));
    nitems = 0;
    if (items == NULL || mc.naddr == 0)
        return 0;
    scan_dir(mc.outbound, mc.addr[0].zone, 0, 0, 0);
    sprintf(pat, "%s.*", mc.outbound);
    if (_dos_findfirst(pat, _A_SUBDIR, &f) == 0)
        do {
            dot = strchr(f.name, '.');
            if ((f.attrib & _A_SUBDIR) && dot != NULL && sscanf(dot + 1, "%x", &z) == 1) {
                sprintf(dir, "%s.%03X", mc.outbound, z);
                scan_dir(dir, (int)z, 0, 0, 0);
            }
        } while (_dos_findnext(&f) == 0);
    return nitems;
}

int outbound_count(void) { return nitems; }

const char *outbound_line(int i)
{
    static char s[60];
    _fstrcpy(s, items[i].line);
    return s;
}

const faddr *outbound_addr(int i)
{
    static faddr a;
    _fmemcpy(&a, &items[i].a, sizeof a);
    return &a;
}

void outbound_kill(int i)
{
    char p[80];
    _fstrcpy(p, items[i].path);
    remove(p);
}

/* Between Hold and Crash, which is all a point normally needs. */
void outbound_toggle_hold(int i)
{
    char p[80], q[80], *dot;
    _fstrcpy(p, items[i].path);
    strcpy(q, p);
    dot = strrchr(q, '.');
    if (dot != NULL && strcmp(dot + 1, "REQ") != 0) {
        dot[1] = dot[1] == 'H' ? 'C' : 'H';
        if (!exists(q))
            rename(p, q);
    }
}

/* ---- nodelist ---- */

/* Plain text search of the highest numbered NODELIST.nnn. */
int nodelist_find(const faddr *a, char *phone, char *name)
{
    FILE *f;
    struct find_t ff;
    char best[80], dir[60], line[160], *p[8], *s, *slash;
    int zone = 0, net = 0, i, n, top = -1, value;

    if (mc.nodelist[0] == 0)
        return 0;
    strcpy(dir, mc.nodelist);
    slash = strrchr(dir, '\\');
    if (slash != NULL)
        slash[1] = 0;
    else
        dir[0] = 0;
    best[0] = 0;
    if (_dos_findfirst(mc.nodelist, _A_NORMAL | _A_ARCH, &ff) != 0)
        return 0;
    do {
        s = strrchr(ff.name, '.');
        n = s != NULL ? atoi(s + 1) : 0;
        if (n >= top) {
            top = n;
            sprintf(best, "%s%s", dir, ff.name);
        }
    } while (_dos_findnext(&ff) == 0);
    f = fopen(best, "r");
    if (f == NULL)
        return 0;
    while (fgets(line, sizeof line, f) != NULL) {
        if (line[0] == ';')
            continue;
        s = line;
        for (i = 0; i < 8; i++) {
            p[i] = s;
            s = s != NULL ? strchr(s, ',') : NULL;
            if (s != NULL)
                *s++ = 0;
        }
        if (p[1] == NULL)
            continue;
        value = atoi(p[1]);
        if (stricmp(p[0], "Zone") == 0) {
            zone = value;
            net = value;
        } else if (stricmp(p[0], "Host") == 0 || stricmp(p[0], "Region") == 0) {
            net = value;
        }
        if (zone == a->zone && net == a->net && value == a->node && a->point == 0
            && stricmp(p[0], "Point") != 0 && p[5] != NULL) {
            if (stricmp(p[0], "Down") == 0 || stricmp(p[0], "Hold") == 0 || stricmp(p[0], "Pvt") == 0)
                continue;
            fclose(f);
            strncpy(phone, p[5], 30);
            phone[30] = 0;
            strncpy(name, p[2], 30);
            name[30] = 0;
            return strstr(phone, "UNPUBLISHED") == NULL && strstr(phone, "npublished") == NULL;
        }
    }
    fclose(f);
    return 0;
}

/* ---- events ----
 * T-EVENT.BBS lines: SMTWTFS HH:MM TYPE parameters, where days are 1 or 0 and
 * TYPE is RUN, CALL, ERRORLEVEL or SYSTEM (answer users requests, 1 or 0). */

int events_due(void)
{
    static int last_minute = -1;
    static unsigned last_day;
    struct dosdate_t d;
    struct dostime_t t;
    FILE *f;
    char line[120], days[9], type[12], *rest;
    int h, m, used = 0, level = 0, now;
    faddr a;

    _dos_gettime(&t);
    _dos_getdate(&d);
    now = t.hour * 60 + t.minute;
    if (now == last_minute && d.day == last_day)
        return 0;
    last_minute = now;
    last_day = d.day;
    f = fopen("T-EVENT.BBS", "r");
    if (f == NULL)
        return 0;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '%' || sscanf(line, "%8s %d:%d %11s %n", days, &h, &m, type, &used) < 4)
            continue;
        if (strlen(days) != 7 || days[d.dayofweek] != '1' || h * 60 + m != now)
            continue;
        rest = used > 0 ? line + used : line + strlen(line);
        strupr(type);
        mail_log("Event %s %s", type, rest);
        if (strcmp(type, "RUN") == 0) {
            dos_run(rest, 0);
        } else if (strcmp(type, "ERRORLEVEL") == 0) {
            level = atoi(rest);
        } else if (strcmp(type, "SYSTEM") == 0) {
            sscanf(rest, "%d %d %d", &event_answer, &event_users, &event_requests);
        } else if (strcmp(type, "CALL") == 0) {
            if (stricmp(rest, "BOSS") == 0)
                mail_call_boss(0);
            else if (stricmp(rest, "ALL") == 0)
                mail_call_all();
            else if (faddr_parse(rest, &a))
                mail_call_addr(&a);
        }
    }
    fclose(f);
    return level;
}
