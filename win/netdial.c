/* Calls to an address: what a phonebook number means, and the questions SSH asks.
 *   bbs.example.com[:port]      telnet          ssh://[user@]host[:port]
 *   telnet://  tcp://           as they say     modem:text   left to the modem
 * /utf8 or /cp437 at the end says which characters the system uses. */
#include <ctype.h>
#include "ui.h"
#include "uart.h"
#include "config.h"
#include "app.h"
#include "more.h"
#include "win.h"

int net_asked;
static char problem[128];
static char shown[128];

static int starts(const char **s, const char *word)
{
    int n = (int)strlen(word);
    if (strnicmp(*s, word, n) != 0)
        return 0;
    *s += n;
    return 1;
}

static int parse(const char *s, int *kind, char *user, char *host, int *port, int *text)
{
    char all[NUMBER_SIZE], *p, *at;
    int scheme = 1, i, dots = 0, alpha = 0;

    while (*s == ' ')
        s++;
    if (starts(&s, "modem:"))
        return 0;
    *port = 0;
    *text = TEXT_AUTO;
    if (starts(&s, "ssh:"))
        *kind = NET_SSH;
    else if (starts(&s, "telnet:"))
        *kind = NET_TELNET;
    else if (starts(&s, "tcp:"))
        *kind = NET_TCP;
    else {
        *kind = NET_TELNET;
        scheme = 0;
    }
    if (scheme)
        while (*s == '/')
            s++;
    copy_field(all, s, sizeof all);
    for (i = (int)strlen(all); i > 0 && all[i - 1] == ' '; )
        all[--i] = 0;
    if ((p = strchr(all, '/')) != NULL) {
        if (stricmp(p, "/utf8") == 0)
            *text = TEXT_UTF8;
        else if (stricmp(p, "/cp437") == 0)
            *text = TEXT_CP437;
        *p = 0;
    }
    user[0] = 0;
    p = all;
    if ((at = strrchr(all, '@')) != NULL) {
        *at = 0;
        copy_field(user, all, 64);
        p = at + 1;
    }
    if (*p == '[' && strchr(p, ']') != NULL) {          /* [2001:db8::1]:22 */
        char *end = strchr(p, ']');
        *end = 0;
        copy_field(host, p + 1, 128);
        if (end[1] == ':')
            *port = atoi(end + 2);
        alpha = dots = 1;
    } else {
        char *colon = strchr(p, ':');
        if (colon != NULL && isdigit((unsigned char)colon[1])) {
            *port = atoi(colon + 1);
            *colon = 0;
        }
        copy_field(host, p, 128);
        for (; *p; p++) {
            if (isalpha((unsigned char)*p))
                alpha = 1;
            else if (*p == '.')
                dots++;
            else if (!isdigit((unsigned char)*p) && *p != '-' && *p != '_')
                return 0;
        }
    }
    if (host[0] == 0 || *port < 0 || *port > 65535)
        return scheme ? -1 : 0;
    /* a phone number has no letters with a dot, no port and not three dots */
    if (!scheme && !(alpha && dots) && !(alpha && *port) && dots != 3 && stricmp(host, "localhost") != 0)
        return 0;
    if (*port == 0)
        *port = *kind == NET_SSH ? 22 : 23;
    if (*text == TEXT_AUTO && *kind != NET_SSH)
        *text = TEXT_CP437;
    return 1;
}

int net_address(const char *number)
{
    char user[64], host[128];
    int kind, port, text;
    return parse(number, &kind, user, host, &port, &text) != 0;
}

static const char *const terms[EMU_COUNT] = { "ansi", "vt100", "vt220", "vt52", "avatar" };

void net_terminal(void) { line_terminal(terms[tt.emu], COLS, ROWS); }

int net_begin(const char *number, const char *user, const char *pass, int emu)
{
    char name[64], host[128];
    int kind, port, text;
    if (parse(number, &kind, name, host, &port, &text) != 1)
        return 0;
    if (!name[0])
        copy_field(name, user, sizeof name);
    shown[0] = problem[0] = 0;
    net_asked = 0;
    return line_call(kind, host, port, name, pass, kind == NET_SSH && emu == EMU_ANSI ? "xterm" : terms[emu],
                     COLS, ROWS, text);
}

const char *net_problem(void) { return problem; }

/* A message of several lines, and the answer to it. */
static int ask_box(const char *title, const char *text, const char *keys, int warn)
{
    int y = 6, x = 0, k;
    const char *p;
    open_modal();
    vframe(8, 4, 64, 15, NULL, title);
    vshadow(8, 4, 64, 15);
    for (p = text; *p && y < 16; p++) {
        if (*p == '\n' || x == 60) {
            y++;
            x = 0;
            if (*p == '\n')
                continue;
        }
        vput(10 + x++, y, (unsigned char)*p, warn && y < 8 ? A_TITLE : A_BOX);
    }
    vstr(10, 17, keys, A_HEAD);
    for (;;) {
        k = getkey();
        if (k == K_ESC || toupper(k & 0xFF) == 'N' || (warn && k == K_ENTER)) {
            k = 0;
            break;
        }
        if (!warn && toupper(k & 0xFF) == 'Y') {
            k = 1;
            break;
        }
    }
    close_modal();
    return k;
}

int net_step(void)
{
    char text[600], title[64], reply[100];
    int s = line_state(text, sizeof text), ask;

    net_asked = 0;
    if (s == LS_CALLING && text[0] && strcmp(text, shown) != 0) {
        copy_field(shown, text, sizeof shown);
        term_write(&tt, "\r\n", 2);
        term_write(&tt, text, strlen(text));
        dirty = 1;
    }
    if (s == LS_UP) {
        term_write(&tt, "\r\n", 2);
        return 1;
    }
    if (s == LS_ENDED || s == LS_FAILED || s == LS_CLOSED) {
        copy_field(problem, text[0] ? text : "No connection", sizeof problem);
        term_write(&tt, "\r\n", 2);
        term_write(&tt, problem, strlen(problem));
        return -1;
    }
    if ((ask = line_asks(title, sizeof title)) == ASK_NONE)
        return 0;
    net_asked = 1;
    reply[0] = 0;
    if (ask == ASK_NEW_HOST) {
        s = ask_box(title, text, "Y accept and remember it   N do not connect", 0);
    } else if (ask == ASK_CHANGED_HOST) {
        ask_box(title, text, "Press Esc", 1);
        s = 0;
    } else {
        ui_hide = ask == ASK_SECRET;
        s = ask_text(text, reply, sizeof reply);
        ui_hide = 0;
    }
    line_answer(s, reply);
    memset(reply, 0, sizeof reply);
    dirty = 1;
    if (!s) {
        copy_field(problem, ask == ASK_CHANGED_HOST ? "Not connected: the host key has changed" : "Not connected",
                   sizeof problem);
        return -2;
    }
    return 0;
}
