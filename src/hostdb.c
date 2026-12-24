/* Host mode storage: configuration, users, messages, logs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <direct.h>
#include "host.h"

hcfg hc;
hext hx[HOST_EXTS];

#define USERS_FILE "T-USERS.BBS"
#define MSG_FILE   "T-MSG.BBS"
#define LAST_FILE  "T-LAST.BBS"
#define LOG_FILE   "HOST.LOG"
#define CFG_FILE   "RETERM.HST"
#define LAST_LEN   44

void host_path(char *out, const char *file)
{
    sprintf(out, "%s%s", hc.host_path, file);
}

static void set_str(char *dst, const char *src, unsigned size)
{
    strncpy(dst, src, size - 1);
    dst[size - 1] = 0;
}

static void make_dir(const char *path)
{
    char t[48];
    int n;
    strcpy(t, path);
    n = (int)strlen(t);
    if (n > 1 && t[n - 1] == '\\')
        t[n - 1] = 0;
    mkdir(t);
}

/* RETERM.HST is a text file of "key value" lines in the host directory. */
void cfg_load(void)
{
    char line[100], *v, path[60];
    FILE *f;
    int n;

    memset(&hc, 0, sizeof hc);
    memset(hx, 0, sizeof hx);
    strcpy(hc.init, "ATS0=0");
    strcpy(hc.ring, "RING");
    strcpy(hc.answer, "ATA");
    hc.ring_count = 1;
    hc.answer_timeout = 60;
    hc.use_carrier = 1;
    hc.new_users = 1;
    hc.new_security = SEC_NORMAL;
    hc.new_time = 60;
    hc.skip_questions = 1;
    hc.public_mode = 0;
    hc.expire_action = 2;
    hc.door_files = 1;
    hc.idle_seconds = 180;
    strcpy(hc.host_path, "HOST\\");
    strcpy(hc.send_path, "UPLOAD\\");
    strcpy(hc.receive_path, "DOWNLOAD\\");
    hc.iemsi = hc.sound = hc.mailer = 1;
    hc.callback_wait = 5;
    make_dir(hc.host_path);

    host_path(path, CFG_FILE);
    f = fopen(path, "r");
    if (f == NULL)
        return;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '%' || line[0] == 0)
            continue;
        v = strchr(line, ' ');
        if (v == NULL)
            continue;
        *v++ = 0;
        while (*v == ' ')
            v++;
        strupr(line);
#define S(key, field) if (strcmp(line, key) == 0) set_str(hc.field, v, sizeof hc.field)
#define N(key, field) if (strcmp(line, key) == 0) hc.field = atoi(v)
        S("INIT", init); S("RING", ring); S("ANSWER", answer);
        N("RINGCOUNT", ring_count); N("ANSWERTIMEOUT", answer_timeout);
        N("USECARRIER", use_carrier); N("NEWUSERS", new_users);
        N("NEWSECURITY", new_security); N("NEWTIME", new_time);
        N("NEWEXPIRE", new_expire_days); N("SKIPQUESTIONS", skip_questions);
        N("PUBLIC", public_mode); N("EXPIRE", expire_action); N("DOORFILES", door_files);
        N("IDLE", idle_seconds);
        S("HOSTPATH", host_path); S("SENDPATH", send_path); S("RECEIVEPATH", receive_path);
        N("IEMSIHOST", iemsi); N("CALLBACKWAIT", callback_wait); N("SOUND", sound); N("MAILER", mailer);
        N("FAXRECEIVE", fax); S("FAXCOMMAND", fax_command);
        S("SHUTDOWN", shutdown_pw); S("AFTERUSER", after_user);
#undef S
#undef N
        /* EXT n level name command */
        if (strcmp(line, "EXT") == 0 && sscanf(v, "%d", &n) == 1 && n >= 0 && n < HOST_EXTS) {
            char name[11];
            int level, used = 0;
            if (sscanf(v, "%d %d %10s %n", &n, &level, name, &used) >= 3 && used > 0) {
                hx[n].level = level;
                strcpy(hx[n].name, name);
                set_str(hx[n].command, v + used, sizeof hx[n].command);
            }
        }
    }
    fclose(f);
    make_dir(hc.host_path);
    make_dir(hc.send_path);
    make_dir(hc.receive_path);
}

/* ---- passwords: salted, so that the file does not simply disclose them ---- */

unsigned long pw_hash_of(const char *pw, unsigned salt)
{
    unsigned long h = 0xFFFFFFFFUL ^ salt;
    int i, round;
    for (round = 0; round < 8; round++)
        for (i = 0; pw[i]; i++) {
            int b;
            h ^= (unsigned char)toupper((unsigned char)pw[i]);
            for (b = 0; b < 8; b++)
                h = (h & 1) ? (h >> 1) ^ 0xEDB88320UL : h >> 1;
            h += salt + round;
        }
    return h;
}

void set_password(huser *u, const char *pw)
{
    struct dostime_t t;
    _dos_gettime(&t);
    u->pw_salt = ((unsigned)t.second << 8) ^ ((unsigned)t.hsecond << 3) ^ (unsigned)rand();
    u->has_pw = pw[0] != 0;
    u->pw_hash = pw_hash_of(pw, u->pw_salt);
}

int pw_matches(const huser *u, const char *pw)
{
    return !u->has_pw || pw_hash_of(pw, u->pw_salt) == u->pw_hash;
}

/* ---- users ---- */

static void users_path(char *out)
{
    host_path(out, USERS_FILE);
}

long user_count(void)
{
    char p[60];
    FILE *f;
    long n;
    users_path(p);
    f = fopen(p, "rb");
    if (f == NULL)
        return 0;
    fseek(f, 0L, SEEK_END);
    n = ftell(f) / (long)sizeof(huser);
    fclose(f);
    return n;
}

int user_read(long rec, huser *u)
{
    char p[60];
    FILE *f;
    int ok;
    users_path(p);
    f = fopen(p, "rb");
    if (f == NULL)
        return 0;
    fseek(f, rec * (long)sizeof(huser), SEEK_SET);
    ok = fread(u, sizeof *u, 1, f) == 1;
    fclose(f);
    return ok;
}

int user_write(long rec, const huser *u)
{
    char p[60];
    FILE *f;
    int ok;
    users_path(p);
    f = fopen(p, "r+b");
    if (f == NULL)
        return 0;
    fseek(f, rec * (long)sizeof(huser), SEEK_SET);
    ok = fwrite(u, sizeof *u, 1, f) == 1;
    return fclose(f) == 0 && ok;
}

long user_append(const huser *u)
{
    char p[60];
    FILE *f;
    long rec = user_count();
    users_path(p);
    f = fopen(p, "ab");
    if (f == NULL)
        return -1;
    fwrite(u, sizeof *u, 1, f);
    return fclose(f) == 0 ? rec : -1;
}

long user_find(const char *name, huser *u)
{
    char p[60];
    FILE *f;
    long rec = 0;
    users_path(p);
    f = fopen(p, "rb");
    if (f == NULL)
        return -1;
    while (fread(u, sizeof *u, 1, f) == 1) {
        if (!u->deleted && stricmp(u->name, name) == 0) {
            fclose(f);
            return rec;
        }
        rec++;
    }
    fclose(f);
    return -1;
}

int users_any_supervisor(void)
{
    huser u;
    long i, n = user_count();
    for (i = 0; i < n; i++)
        if (user_read(i, &u) && !u.deleted && u.security == SEC_SUPER)
            return 1;
    return 0;
}

void user_defaults(huser *u, const char *name)
{
    memset(u, 0, sizeof *u);
    set_str(u->name, name, sizeof u->name);
    u->security = (unsigned char)hc.new_security;
    /* new_security comes from the sysop's file, but never grants sysop rights */
    if (u->security > SEC_PRIV)
        u->security = SEC_NORMAL;
    u->time_per_day = hc.new_time;
    u->first_call = dos_today();
    if (hc.new_expire_days > 0) {
        unsigned d = u->first_call + 0;
        int days = hc.new_expire_days;
        int y = (d >> 9) + 1980, m = (d >> 5) & 15, dd = d & 31;
        /* whole months are close enough for an expiry date */
        m += days / 30;
        dd += days % 30;
        if (dd > 28) { dd -= 28; m++; }
        while (m > 12) { m -= 12; y++; }
        u->expire = ((y - 1980) << 9) | (m << 5) | dd;
    }
}

void user_export(void)
{
    char p[60];
    FILE *f;
    huser u;
    long i, n = user_count();

    host_path(p, "T-USERS.TXT");
    f = fopen(p, "w");
    if (f == NULL)
        return;
    for (i = 0; i < n; i++)
        if (user_read(i, &u) && !u.deleted)
            fprintf(f, "%s;%d;%d;%s;%s;%s;%s;%s;%lu\n", u.name, u.security, u.priv_level, u.org,
                    u.addr[0], u.data_phone, u.voice_phone, u.comment, u.calls);
    fclose(f);
}

/* ---- dates ---- */

unsigned dos_today(void)
{
    struct dosdate_t d;
    _dos_getdate(&d);
    return ((d.year - 1980) << 9) | (d.month << 5) | d.day;
}

int date_text_to_dos(const char *s, unsigned *d)
{
    int dd, mm, yy;
    if (s[0] == 0) {
        *d = 0;
        return 1;
    }
    if (sscanf(s, "%d-%d-%d", &dd, &mm, &yy) != 3 || yy < 1980 || mm < 1 || mm > 12 || dd < 1 || dd > 31)
        return 0;
    *d = ((yy - 1980) << 9) | (mm << 5) | dd;
    return 1;
}

void dos_date_text(unsigned d, char *out)
{
    if (d == 0)
        out[0] = 0;
    else
        sprintf(out, "%02u-%02u-%04u", d & 31, (d >> 5) & 15, (d >> 9) + 1980);
}

/* ---- logs ---- */

void host_log(const char *fmt, const char *a, const char *b)
{
    char p[60], line[200];
    FILE *f;
    struct dosdate_t d;
    struct dostime_t t;

    host_path(p, LOG_FILE);
    f = fopen(p, "a");
    if (f == NULL)
        return;
    _dos_getdate(&d);
    _dos_gettime(&t);
    sprintf(line, fmt, a, b);
    fprintf(f, "%02d-%02d-%04d %02d:%02d %s\n", d.day, d.month, d.year, t.hour, t.minute, line);
    fclose(f);
}

void last_add(const char *name)
{
    char p[60], rec[LAST_LEN];
    FILE *f;
    struct dosdate_t d;
    struct dostime_t t;

    host_path(p, LAST_FILE);
    f = fopen(p, "ab");
    if (f == NULL)
        return;
    _dos_getdate(&d);
    _dos_gettime(&t);
    memset(rec, 0, sizeof rec);
    sprintf(rec, "%02d %02d.%02d  %.30s", d.day, t.hour, t.minute, name);
    fwrite(rec, sizeof rec, 1, f);
    fclose(f);
}

/* back 0 is the most recent caller */
int last_get(int back, char *out, int size)
{
    char p[60], rec[LAST_LEN];
    FILE *f;
    long n;
    int ok = 0;

    host_path(p, LAST_FILE);
    f = fopen(p, "rb");
    if (f == NULL)
        return 0;
    fseek(f, 0L, SEEK_END);
    n = ftell(f) / LAST_LEN;
    if (back < n) {
        fseek(f, (n - 1 - back) * LAST_LEN, SEEK_SET);
        ok = fread(rec, sizeof rec, 1, f) == 1;
        if (ok) {
            rec[LAST_LEN - 1] = 0;
            set_str(out, rec, size);
        }
    }
    fclose(f);
    return ok;
}

/* ---- messages ----
 * T-MSG.BBS is text. Each record starts with a flag line, "#MSG " or "#DEL ",
 * then from, to, subject and date lines, then the body, then "#END". Body
 * lines are stored with a leading space, so no caller can forge a record. */

int msg_append(const char *from, const char *to, const char *subject,
               const char far *body, unsigned body_len)
{
    char p[60];
    FILE *f;
    unsigned i;
    int at_start = 1;
    struct dosdate_t d;
    struct dostime_t t;

    host_path(p, MSG_FILE);
    f = fopen(p, "ab");
    if (f == NULL)
        return 0;
    _dos_getdate(&d);
    _dos_gettime(&t);
    fprintf(f, "#MSG \n%s\n%s\n%s\n%02d-%02d-%04d %02d:%02d\n", from, to, subject,
            d.day, d.month, d.year, t.hour, t.minute);
    for (i = 0; i < body_len; i++) {
        if (at_start)
            fputc(' ', f);
        fputc(body[i], f);
        at_start = body[i] == '\n';
    }
    if (!at_start)
        fputc('\n', f);
    fputs("#END\n", f);
    return fclose(f) == 0;
}

static int read_line(FILE *f, char *out, int size)
{
    if (fgets(out, size, f) == NULL)
        return 0;
    out[strcspn(out, "\r\n")] = 0;
    return 1;
}

long msg_end(void)
{
    char p[60];
    FILE *f;
    long n = 0;

    host_path(p, MSG_FILE);
    f = fopen(p, "rb");
    if (f != NULL) {
        fseek(f, 0L, SEEK_END);
        n = ftell(f);
        fclose(f);
    }
    return n;
}

int msg_next(long *pos, hmsg *m)
{
    char p[60], line[120];
    FILE *f;
    int deleted;

    host_path(p, MSG_FILE);
    f = fopen(p, "rb");
    if (f == NULL)
        return 0;
    fseek(f, *pos, SEEK_SET);
    for (;;) {
        m->at = ftell(f);
        if (!read_line(f, line, sizeof line)) {
            fclose(f);
            return 0;
        }
        if (strncmp(line, "#MSG", 4) != 0 && strncmp(line, "#DEL", 4) != 0)
            continue;
        deleted = line[1] == 'D';
        read_line(f, m->from, sizeof m->from);
        read_line(f, m->to, sizeof m->to);
        read_line(f, m->subject, sizeof m->subject);
        read_line(f, m->written, sizeof m->written);
        if (!deleted)
            break;
    }
    *pos = ftell(f);
    fclose(f);
    return 1;
}

int msg_body_line(long *pos, char *out, int size)
{
    char p[60], line[120];
    FILE *f;
    int more = 0;

    host_path(p, MSG_FILE);
    f = fopen(p, "rb");
    if (f == NULL)
        return 0;
    fseek(f, *pos, SEEK_SET);
    if (read_line(f, line, sizeof line) && line[0] != '#') {
        set_str(out, line[0] ? line + 1 : line, size);
        more = 1;
    }
    *pos = ftell(f);
    fclose(f);
    return more;
}

void msg_delete(long at)
{
    char p[60];
    FILE *f;
    host_path(p, MSG_FILE);
    f = fopen(p, "r+b");
    if (f == NULL)
        return;
    fseek(f, at, SEEK_SET);
    fputs("#DEL", f);
    fclose(f);
}
