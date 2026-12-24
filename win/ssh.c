/* An SSH call, with libssh2 and the encryption that is part of Windows. All of it runs on
 * the line's own thread; questions to the person go through ln_ask. */
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libssh2.h"
#include "win.h"

#define KNOWN "RETERM.KNW"      /* host keys, in the format of OpenSSH's known_hosts */
#define TRIES 3

typedef struct {
    struct line *l;
    LIBSSH2_SESSION *s;
    char pass[128];
    int pass_used, stopped;
} call;

/* Waits as libssh2 asks for it. 0 when the call is being given up. */
static int again(call *c)
{
    ln_wait(c->l, (libssh2_session_block_directions(c->s) & LIBSSH2_SESSION_BLOCK_OUTBOUND) != 0, 500);
    return !ln_stopping(c->l);
}

#define RETRY(rc, what) \
    do { \
        rc = what; \
    } while (rc == LIBSSH2_ERROR_EAGAIN && again(c))

static void failed(call *c, const char *what)
{
    char *msg = NULL;
    libssh2_session_last_error(c->s, &msg, NULL, 0);
    ln_status(c->l, "%s%s%.70s", what, msg != NULL && *msg ? ": " : "", msg != NULL ? msg : "");
}

/* ---- is it the right host? ---- */

static void fingerprint(call *c, char *out)
{
    static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char *h = (const unsigned char *)libssh2_hostkey_hash(c->s, LIBSSH2_HOSTKEY_HASH_SHA256);
    unsigned bits = 0;
    int i, n = 0;
    strcpy(out, "SHA256:");
    out += 7;
    for (i = 0; h != NULL && i < 32; i++) {
        bits = bits << 8 | h[i];
        n += 8;
        while (n >= 6) {
            n -= 6;
            *out++ = set[bits >> n & 63];
        }
    }
    if (n > 0)
        *out++ = set[bits << (6 - n) & 63];
    *out = 0;
}

static int type_bit(int type)
{
    switch (type) {
    case LIBSSH2_HOSTKEY_TYPE_RSA: return LIBSSH2_KNOWNHOST_KEY_SSHRSA;
    case LIBSSH2_HOSTKEY_TYPE_DSS: return LIBSSH2_KNOWNHOST_KEY_SSHDSS;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_256: return LIBSSH2_KNOWNHOST_KEY_ECDSA_256;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_384: return LIBSSH2_KNOWNHOST_KEY_ECDSA_384;
    case LIBSSH2_HOSTKEY_TYPE_ECDSA_521: return LIBSSH2_KNOWNHOST_KEY_ECDSA_521;
    case LIBSSH2_HOSTKEY_TYPE_ED25519: return LIBSSH2_KNOWNHOST_KEY_ED25519;
    }
    return LIBSSH2_KNOWNHOST_KEY_UNKNOWN;
}

static int host_ok(call *c)
{
    char name[160], print[80], text[600];
    const char *key, *host = ln_host(c->l);
    size_t len;
    int type, check, port = ln_port(c->l), ok = 0;
    struct libssh2_knownhost *kh = NULL;
    LIBSSH2_KNOWNHOSTS *all = libssh2_knownhost_init(c->s);
    FILE *f;

    key = libssh2_session_hostkey(c->s, &len, &type);
    if (all == NULL || key == NULL) {
        ln_status(c->l, "The host sent no usable key");
        return 0;
    }
    if (port == 22)
        snprintf(name, sizeof name, "%s", host);
    else
        snprintf(name, sizeof name, "[%s]:%d", host, port);
    if ((f = fopen(KNOWN, "r")) != NULL) {
        fclose(f);
        /* a file that cannot be read must not look like one without entries */
        if (libssh2_knownhost_readfile(all, KNOWN, LIBSSH2_KNOWNHOST_FILE_OPENSSH) < 0) {
            ln_status(c->l, KNOWN " is damaged; correct or delete it");
            libssh2_knownhost_free(all);
            return 0;
        }
    }
    check = libssh2_knownhost_checkp(all, host, port, key, len,
                                     LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW | type_bit(type), &kh);
    if (check == LIBSSH2_KNOWNHOST_CHECK_NOTFOUND) {
        /* another kind of key for a host we know is a change as well */
        struct libssh2_knownhost *at = NULL;
        while (libssh2_knownhost_get(all, &at, at) == 0)
            if (at->name != NULL && _stricmp(at->name, name) == 0)
                check = LIBSSH2_KNOWNHOST_CHECK_MISMATCH;
    }
    fingerprint(c, print);
    if (check == LIBSSH2_KNOWNHOST_CHECK_MATCH) {
        ok = 1;
    } else if (check == LIBSSH2_KNOWNHOST_CHECK_MISMATCH) {
        snprintf(text, sizeof text,
                 "THE KEY OF THIS HOST HAS CHANGED\n\n%s\n%s\n\nEither the host was set up anew, or somebody is "
                 "between you and it. Nothing was sent.\n\nIf you know the reason, remove the line of this "
                 "host from\n" KNOWN " and call again.", name, print);
        ln_ask(c->l, ASK_CHANGED_HOST, "SSH", text, NULL, 0);
        ln_status(c->l, "Not connected: the host key has changed");
    } else if (check == LIBSSH2_KNOWNHOST_CHECK_NOTFOUND) {
        snprintf(text, sizeof text,
                 "You have not called this host before\n\n%s\n%s\n\nIf you can, compare this fingerprint with "
                 "one from the\nowner of the system. It is remembered in " KNOWN ",\nand a change is reported.",
                 name, print);
        ok = ln_ask(c->l, ASK_NEW_HOST, "SSH", text, NULL, 0);
        if (!ok) {
            ln_status(c->l, "Not connected");
        } else if (libssh2_knownhost_addc(all, name, NULL, key, len, NULL, 0, LIBSSH2_KNOWNHOST_TYPE_PLAIN
                                          | LIBSSH2_KNOWNHOST_KEYENC_RAW | type_bit(type), NULL) == 0) {
            libssh2_knownhost_writefile(all, KNOWN, LIBSSH2_KNOWNHOST_FILE_OPENSSH);
        }
    } else {
        ln_status(c->l, "The host key could not be checked");
    }
    libssh2_knownhost_free(all);
    return ok;
}

/* ---- logging in ---- */

static void ask_keyboard(const char *name, int name_len, const char *text, int text_len, int n,
                         const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts, LIBSSH2_USERAUTH_KBDINT_RESPONSE *replies,
                         void **abstract)
{
    call *c = *abstract;
    char title[64], reply[128];
    int i;
    (void)name; (void)name_len; (void)text; (void)text_len;
    for (i = 0; i < n; i++) {
        snprintf(title, 44, "%.*s", (int)prompts[i].length, (const char *)prompts[i].text);
        reply[0] = 0;
        if (n == 1 && !prompts[i].echo && c->pass[0] && !c->pass_used) {
            snprintf(reply, sizeof reply, "%s", c->pass);
            c->pass_used = 1;
        } else if (!c->stopped && !ln_ask(c->l, prompts[i].echo ? ASK_TEXT : ASK_SECRET, "SSH", title, reply, sizeof reply)) {
            c->stopped = 1;
        }
        replies[i].text = _strdup(reply);
        replies[i].length = (unsigned)strlen(reply);
        SecureZeroMemory(reply, sizeof reply);
    }
}

/* Not in the tests, which must leave the keys of whoever runs them alone. */
static int by_agent(call *c, const char *user)
{
    LIBSSH2_AGENT *a = libssh2_agent_init(c->s);
    struct libssh2_agent_publickey *id = NULL, *prev = NULL;
    int rc = -1, n = 0;
    if (a == NULL)
        return 0;
    if (libssh2_agent_connect(a) == 0 && libssh2_agent_list_identities(a) == 0)
        while (rc != 0 && n++ < 4 && !ln_stopping(c->l) && libssh2_agent_get_identity(a, &id, prev) == 0) {
            RETRY(rc, libssh2_agent_userauth(a, user, id));
            prev = id;
        }
    libssh2_agent_disconnect(a);
    libssh2_agent_free(a);
    return rc == 0;
}

/* libssh2 with the encryption of Windows reads RSA keys in the old format only, and ECDSA
 * keys only beside their public half. ssh-keygen writes one file for both, so this takes
 * it apart: the public half as a line of text, and an RSA key turned into the old format. */
typedef struct { const unsigned char *p, *end; } bytes;

static unsigned take32(bytes *b)
{
    unsigned n;
    if (b->end - b->p < 4) {
        b->p = b->end;
        return 0;
    }
    n = (unsigned)b->p[0] << 24 | b->p[1] << 16 | b->p[2] << 8 | b->p[3];
    b->p += 4;
    return n;
}

static bytes take(bytes *b)
{
    bytes r;
    unsigned n = take32(b);
    if (n > (size_t)(b->end - b->p))
        n = 0;
    r.p = b->p;
    r.end = b->p += n;
    return r;
}

static int is(bytes b, const char *s)
{
    return (size_t)(b.end - b.p) == strlen(s) && memcmp(b.p, s, strlen(s)) == 0;
}

static bytes number(bytes b)            /* without the zeros in front */
{
    while (b.p < b.end && *b.p == 0)
        b.p++;
    return b;
}

static unsigned char *der(unsigned char *o, const unsigned char *p, int n)
{
    int k;
    while (n > 1 && *p == 0) {
        p++;
        n--;
    }
    k = n + (*p >> 7);
    *o++ = 2;
    if (k > 255) {
        *o++ = 0x82;
        *o++ = (unsigned char)(k >> 8);
    } else if (k > 127) {
        *o++ = 0x81;
    }
    *o++ = (unsigned char)k;
    if (k > n)
        *o++ = 0;
    memcpy(o, p, n);
    return o + n;
}

/* Windows works out the parts that the new format leaves away. */
static int old_rsa(bytes n, bytes e, bytes p, bytes q, char *out, int size)
{
    enum { MOST = 1024 };               /* 8192 bits */
    unsigned char in[sizeof(BCRYPT_RSAKEY_BLOB) + 8 + 2 * MOST], full[sizeof(BCRYPT_RSAKEY_BLOB) + 8 + 5 * MOST];
    unsigned char raw[5 * MOST + 80], *o = raw + 4, *at;
    static const unsigned char zero[1];
    BCRYPT_RSAKEY_BLOB *h = (BCRYPT_RSAKEY_BLOB *)in;
    BCRYPT_KEY_HANDLE key = NULL;
    ULONG got = 0;
    DWORD chars = size - 80;
    int nn, ne, np, nq, len, ok = 0;

    n = number(n); e = number(e); p = number(p); q = number(q);
    nn = (int)(n.end - n.p); ne = (int)(e.end - e.p); np = (int)(p.end - p.p); nq = (int)(q.end - q.p);
    if (nn < 128 || nn > MOST || ne < 1 || ne > 8 || np < 1 || np > nn || nq < 1 || nq > nn || np + nq > nn + 1)
        return 0;
    h->Magic = BCRYPT_RSAPRIVATE_MAGIC;
    h->BitLength = nn * 8;
    h->cbPublicExp = ne;
    h->cbModulus = nn;
    h->cbPrime1 = np;
    h->cbPrime2 = nq;
    at = in + sizeof *h;
    memcpy(at, e.p, ne); at += ne;
    memcpy(at, n.p, nn); at += nn;
    memcpy(at, p.p, np); at += np;
    memcpy(at, q.p, nq); at += nq;
    if (BCryptImportKeyPair(BCRYPT_RSA_ALG_HANDLE, NULL, BCRYPT_RSAPRIVATE_BLOB, &key, in, (ULONG)(at - in), 0) == 0
        && BCryptExportKey(key, NULL, BCRYPT_RSAFULLPRIVATE_BLOB, full, sizeof full, &got, 0) == 0) {
        h = (BCRYPT_RSAKEY_BLOB *)full;
        at = full + sizeof *h;
        o = der(o, zero, 1);
        o = der(o, at + ne, nn);
        o = der(o, at, ne);
        at += ne + nn;                  /* then p, q, dp, dq, 1/q and d */
        o = der(o, at + 2 * np + 2 * nq + np, nn);
        o = der(o, at, np);
        o = der(o, at + np, nq);
        o = der(o, at + np + nq, np);
        o = der(o, at + 2 * np + nq, nq);
        o = der(o, at + 2 * np + 2 * nq, np);
        len = (int)(o - raw - 4);
        raw[0] = 0x30; raw[1] = 0x82; raw[2] = (unsigned char)(len >> 8); raw[3] = (unsigned char)len;
        strcpy(out, "-----BEGIN RSA PRIVATE KEY-----\n");
        if (CryptBinaryToStringA(raw, len + 4, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCR, out + strlen(out), &chars)) {
            strcat(out, "-----END RSA PRIVATE KEY-----\n");
            ok = 1;
        }
    }
    if (key != NULL)
        BCryptDestroyKey(key);
    SecureZeroMemory(in, sizeof in);
    SecureZeroMemory(full, sizeof full);
    SecureZeroMemory(raw, sizeof raw);
    return ok;
}

#define KEY_MOST 16384

/* NULL when text and pub are ready for libssh2, else why not. */
static const char *read_key(const char *path, char *text, size_t *size, char *pub)
{
    static const char other[] = "is of a kind that RETERM cannot use";
    unsigned char raw[KEY_MOST];
    DWORD n = sizeof raw, chars;
    bytes b, all, blob, type, rn, re, rd, ri, rp, rq;
    const char *why = NULL;
    char kind[32];
    size_t k;
    FILE *f = fopen(path, "rb");

    pub[0] = 0;
    if (f == NULL)
        return "cannot be opened";
    k = fread(text, 1, KEY_MOST - 1, f);
    fclose(f);
    text[*size = k] = 0;
    if (strstr(text, "BEGIN RSA PRIVATE KEY") != NULL)
        return strstr(text, "ENCRYPTED") != NULL ? "has a passphrase; the agent of Windows can use it" : NULL;
    if (strstr(text, "BEGIN OPENSSH PRIVATE KEY") == NULL)
        return other;
    if (!CryptStringToBinaryA(text, 0, CRYPT_STRING_BASE64HEADER, raw, &n, NULL, NULL)
        || n < 15 || memcmp(raw, "openssh-key-v1", 15) != 0)
        return "is damaged";
    b.p = raw + 15;
    b.end = raw + n;
    if (!is(take(&b), "none"))
        why = "has a passphrase; the agent of Windows can use it";
    take(&b);                           /* how the passphrase is used, and its settings */
    take(&b);
    if (why == NULL && take32(&b) != 1)
        why = "is damaged";
    if (why == NULL) {
        blob = all = take(&b);
        type = take(&all);
        b = take(&b);
        if (take32(&b) != take32(&b))
            why = "is damaged";
        else if (is(type, "ssh-rsa")) {
            take(&b);
            rn = take(&b); re = take(&b); rd = take(&b); ri = take(&b); rp = take(&b); rq = take(&b);
            (void)rd; (void)ri;
            if (!old_rsa(rn, re, rp, rq, text, KEY_MOST))
                why = "is damaged";
            *size = strlen(text);
        } else if (type.end - type.p < (int)sizeof kind && type.end - type.p > 11 && memcmp(type.p, "ecdsa-sha2-", 11) == 0) {
            snprintf(kind, sizeof kind, "%.*s", (int)(type.end - type.p), (const char *)type.p);
            sprintf(pub, "%s ", kind);
            chars = 1000;
            if (!CryptBinaryToStringA(blob.p, (DWORD)(blob.end - blob.p), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                      pub + strlen(pub), &chars))
                why = "is damaged";
            strcat(pub, " key\n");
            memcpy(text, raw, *size = n);       /* this one it wants without the base64 */
        } else {
            why = other;
        }
    }
    SecureZeroMemory(raw, sizeof raw);
    return why;
}

static int by_file(call *c, const char *user)
{
    static const char *const names[] = { "id_ecdsa", "id_rsa" };
    char home[MAX_PATH], path[MAX_PATH + 40], pub[1200], *text = malloc(KEY_MOST + 200);
    DWORD n = GetEnvironmentVariableA("USERPROFILE", home, sizeof home);
    const char *why;
    size_t size;
    int i, rc = -1;
    for (i = -1; i < 2 && rc != 0 && text != NULL && !ln_stopping(c->l); i++) {
        if (i < 0)
            strcpy(path, "RETERM.KEY");
        else if (n == 0 || n >= sizeof home)
            break;
        else
            snprintf(path, sizeof path, "%s\\.ssh\\%s", home, names[i]);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            continue;
        why = read_key(path, text, &size, pub);
        if (why != NULL) {
            ln_status(c->l, "%s %s", i < 0 ? path : names[i], why);
            continue;
        }
        RETRY(rc, libssh2_userauth_publickey_frommemory(c->s, user, strlen(user), pub[0] ? pub : NULL, strlen(pub),
                                                       text, size, NULL));
    }
    if (text != NULL) {
        SecureZeroMemory(text, KEY_MOST);
        free(text);
    }
    return rc == 0;
}

static int log_in(call *c)
{
    char user[64], title[80];
    const char *list;
    int rc, i, keyboard, password;

    snprintf(user, sizeof user, "%s", ln_user(c->l));
    if (!user[0] && !ln_ask(c->l, ASK_USER, "SSH", "User name", user, sizeof user)) {
        ln_status(c->l, "Not connected");
        return 0;
    }
    snprintf(c->pass, sizeof c->pass, "%s", ln_pass(c->l));
    ln_status(c->l, "Logging in as %s", user);
    while ((list = libssh2_userauth_list(c->s, user, (unsigned)strlen(user))) == NULL) {
        if (libssh2_userauth_authenticated(c->s))
            return 1;                   /* some boards ask for everything themselves */
        if (libssh2_session_last_errno(c->s) != LIBSSH2_ERROR_EAGAIN) {
            failed(c, "Login refused");
            return 0;
        }
        if (!again(c))
            return 0;
    }
    keyboard = strstr(list, "keyboard-interactive") != NULL;
    password = strstr(list, "password") != NULL;
    if (strstr(list, "publickey") != NULL && !c->pass[0] && ((!win_headless() && by_agent(c, user)) || by_file(c, user)))
        return 1;
    for (i = 0; i < TRIES && (password || keyboard) && !ln_stopping(c->l) && !c->stopped; i++) {
        if (password) {
            if (!c->pass[0]) {
                snprintf(title, 44, "Password for %s", user);
                if (!ln_ask(c->l, ASK_SECRET, "SSH", title, c->pass, sizeof c->pass)) {
                    c->stopped = 1;
                    break;
                }
            }
            RETRY(rc, libssh2_userauth_password_ex(c->s, user, (unsigned)strlen(user), c->pass,
                                                   (unsigned)strlen(c->pass), NULL));
            SecureZeroMemory(c->pass, sizeof c->pass);
        } else {
            RETRY(rc, libssh2_userauth_keyboard_interactive_ex(c->s, user, (unsigned)strlen(user), ask_keyboard));
        }
        if (rc == 0)
            return 1;
        if (rc != LIBSSH2_ERROR_AUTHENTICATION_FAILED && rc != LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED) {
            failed(c, "Login failed");
            return 0;
        }
    }
    ln_status(c->l, c->stopped ? "Not connected" : "The host did not accept this login");
    return 0;
}

/* ---- the session ---- */

static void talk(call *c, LIBSSH2_CHANNEL *ch)
{
    static char in[16384];
    char out[4096];
    int at = 0, n = 0, busy, next = 0, cols, rows, more;
    ssize_t k;
    while (!ln_stopping(c->l)) {
        busy = 0;
        if (ln_rx_room(c->l) >= (int)sizeof in) {
            k = libssh2_channel_read(ch, in, sizeof in);
            if (k > 0) {
                ln_rx(c->l, in, (int)k);
                busy = 1;
            } else if (k != LIBSSH2_ERROR_EAGAIN && (k < 0 || libssh2_channel_eof(ch))) {
                break;
            }
        }
        if (ln_resized(c->l, &cols, &rows)) {
            int rc;
            RETRY(rc, libssh2_channel_request_pty_size(ch, cols, rows));
        }
        if (at == n) {
            at = 0;
            n = ln_tx(c->l, out, sizeof out);
        }
        if (at < n) {
            k = libssh2_channel_write(ch, out + at, n - at);
            if (k > 0) {
                at += (int)k;
                busy = 1;
            } else if (k < 0 && k != LIBSSH2_ERROR_EAGAIN) {
                break;
            }
        }
        if (at == n && ln_draining(c->l))
            break;
        more = libssh2_keepalive_send(c->s, &next);
        if (more != 0 && more != LIBSSH2_ERROR_EAGAIN)
            break;
        if (!busy)
            ln_wait(c->l, (libssh2_session_block_directions(c->s) & LIBSSH2_SESSION_BLOCK_OUTBOUND) != 0,
                    ln_rx_room(c->l) < (int)sizeof in ? 5 : 1000);
    }
}

void ssh_run(struct line *l, uintptr_t sock)
{
    static int started;
    call me, *c = &me;
    LIBSSH2_CHANNEL *ch = NULL;
    int rc;

    if (!started && libssh2_init(0) != 0) {
        ln_status(l, "SSH could not be started");
        return;
    }
    started = 1;
    memset(c, 0, sizeof *c);
    c->l = l;
    c->s = libssh2_session_init_ex(NULL, NULL, NULL, c);
    if (c->s == NULL) {
        ln_status(l, "SSH could not be started");
        return;
    }
    libssh2_session_set_blocking(c->s, 0);
    libssh2_session_banner_set(c->s, "SSH-2.0-RETERM");
    ln_status(l, "Agreeing on encryption");
    RETRY(rc, libssh2_session_handshake(c->s, (libssh2_socket_t)sock));
    if (rc != 0)
        failed(c, "No SSH connection");
    else if (!ln_stopping(l) && host_ok(c) && log_in(c)) {
        libssh2_keepalive_config(c->s, 1, 60);
        while ((ch = libssh2_channel_open_session(c->s)) == NULL
               && libssh2_session_last_errno(c->s) == LIBSSH2_ERROR_EAGAIN && again(c))
            ;
        rc = -1;
        if (ch != NULL) {
            int cols, rows;
            const char *term = ln_term(l);
            ln_resized(l, &cols, &rows);
            RETRY(rc, libssh2_channel_request_pty_ex(ch, term, (unsigned)strlen(term), NULL, 0, cols, rows, 0, 0));
            /* a host without terminals may still have something to say */
            RETRY(rc, libssh2_channel_handle_extended_data2(ch, LIBSSH2_CHANNEL_EXTENDED_DATA_MERGE));
            RETRY(rc, libssh2_channel_shell(ch));
        }
        if (rc == 0 && !ln_stopping(l)) {
            ln_up(l);
            talk(c, ch);
        } else {
            failed(c, "The host gave no session");
        }
    }
    SecureZeroMemory(c->pass, sizeof c->pass);
    libssh2_session_disconnect(c->s, "Goodbye");
    if (ch != NULL)
        libssh2_channel_free(ch);
    libssh2_session_free(c->s);
}
