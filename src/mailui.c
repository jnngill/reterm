/* Calling out, and the Alt-F7 point system window. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <malloc.h>
#include "ui.h"
#include "config.h"
#include "uart.h"
#include "script.h"
#include "fm.h"
#include "mail.h"
#include "extra.h"
#include "more.h"

/* ---- calling ---- */

int mail_call_number(const char *number, const char *password)
{
    int tries, rc = -1, i;
    static char port_text[PORT_MENU][8];
    const char *ports[PORT_MENU];

    if (cf.ask_device && !ui_scripted) {
        int cur = 0;
        for (i = 0; i < PORT_MENU; i++) {
            strcpy(port_text[i], port_name(PORT_AT(i)));
            ports[i] = port_text[i];
            if (PORT_AT(i) == cfg_port)
                cur = i;
        }
        i = plain_menu("Device", ports, PORT_MENU, cur);
        if (i < 0)
            return -1;
        cfg_port = PORT_AT(i);
    }
    for (tries = 0; tries < (mc.redial > 0 ? mc.redial : 1) && rc != 0; tries++) {
        if (!host_dial_number("Mail call", number))
            continue;
        rc = mail_session(1, password);
        if (cf.cost_point && cost_now() > 0) {
            cost_book(cost_now(), 1);
            cost_end("mail");
        }
        host_hangup_line();
    }
    return rc;
}

int mail_call_boss(int n)
{
    int i, rc = -1;
    if (n > 0)
        return n <= mc.nboss ? mail_call_number(mc.boss[n - 1].phone, mc.boss[n - 1].password) : -1;
    for (i = 0; i < mc.nboss; i++)
        if (mc.boss[i].autodial)
            rc = mail_call_number(mc.boss[i].phone, mc.boss[i].password);
    return rc;
}

int mail_call_addr(const faddr *a)
{
    char phone[32], name[32];
    faddr boss = *a;
    int i, n;

    for (i = 0; i < mc.naddr && !cf.own_call; i++)
        if (memcmp(&mc.addr[i], a, sizeof *a) == 0) {
            note("That is your own address");
            return -1;
        }

    if (!nodelist_find(a, phone, name)) {
        /* a point is reached through its boss */
        boss.point = 0;
        if (a->point == 0 || !nodelist_find(&boss, phone, name)) {
            mail_log("No number for this address", "", "");
            return -1;
        }
    }
    for (i = 0; i < 8; i++) {   /* START=OTHER, from Alt-O */
        char *eq = strchr(cf.convert[i], '=');
        n = eq != NULL ? (int)(eq - cf.convert[i]) : 0;
        if (n > 0 && strncmp(phone, cf.convert[i], n) == 0) {
            char s[60];
            sprintf(s, "%s%s", eq + 1, phone + n);
            copy_field(phone, s, sizeof phone);
            break;
        }
    }
    mail_zone = a->zone;
    i = mail_call_number(phone, password_for(a));
    mail_zone = 0;
    return i;
}

int mail_call_all(void)
{
    int i, n, rc = 0;
    faddr list[MAIL_ADDRS];
    int count = 0, j, seen;

    n = outbound_scan();
    for (i = 0; i < n && count < MAIL_ADDRS; i++) {
        const faddr *a = outbound_addr(i);
        const char *line = outbound_line(i);
        seen = line[strlen(line) - 3] == 'H';       /* never dial for held mail */
        for (j = 0; j < count && !seen; j++)
            seen = memcmp(&list[j], a, sizeof *a) == 0;
        if (!seen)
            list[count++] = *a;
    }
    for (i = 0; i < count; i++)
        if (mail_call_addr(&list[i]) != 0)
            rc = -1;
    return rc;
}

/* ---- Alt-F7 ---- */

static int ask_addr(const char *title, faddr *a)
{
    char s[30];
    s[0] = 0;
    return ask_text(title, s, sizeof s) && s[0] && faddr_parse(s, a);
}

static void run_tool(const char *command)
{
    if (command[0] == 0)
        return;
    dos_run(command, 0);
}

static void send_message(void)
{
    faddr to;
    char name[36], subject[60], line[72];
    char far *body;
    unsigned used = 0;
    int n;

    if (!ask_addr("Send message to address", &to))
        return;
    strcpy(name, "Sysop");
    if (!ask_text("To name", name, sizeof name))
        return;
    subject[0] = 0;
    if (!ask_text("Subject", subject, sizeof subject))
        return;
    body = (char far *)_fmalloc(4000);
    if (body == NULL)
        return;
    for (;;) {
        line[0] = 0;
        if (!ask_text("Message line (blank ends)", line, sizeof line) || line[0] == 0)
            break;
        n = (int)strlen(line);
        if (used + n + 2 >= 4000)
            break;
        _fmemcpy(body + used, line, n);
        used += n;
        body[used++] = '\n';
    }
    if (!netmail_write(&to, name, subject, body, used))
        note("Could not write the message");
    _ffree(body);
}

static void send_files(void)
{
    static char picks[FM_MAX_PICKS][FM_PATH_LEN];
    faddr to;
    int i, n;

    if (!ask_addr("Send files to address", &to))
        return;
    n = fm_pick(picks);
    for (i = 0; i < n; i++)
        outbound_add_file(&to, picks[i]);
}

static void request_files(void)
{
    faddr to;
    char name[40];

    if (!ask_addr("Request from address", &to))
        return;
    for (;;) {
        name[0] = 0;
        if (!ask_text("File name, !password after it (blank ends)", name, sizeof name) || name[0] == 0)
            break;
        outbound_add_request(&to, name);
        if (cf.desc_ask) {
            char about[60];
            about[0] = 0;
            if (ask_text("Description, for the mail log", about, sizeof about) && about[0])
                mail_log("Requested %s: %s", name, about);
        }
    }
}

static void view_log(void)
{
    FILE *f = fopen("MAIL.LOG", "r");
    char line[90];
    long n = 0;
    int y = 0;

    vfill(0, 0, COLS, 25, ' ', 7);
    if (f != NULL) {
        while (fgets(line, sizeof line, f) != NULL)
            n++;
        rewind(f);
        while (n > 24 && fgets(line, sizeof line, f) != NULL)
            n--;
        while (y < 24 && fgets(line, sizeof line, f) != NULL) {
            line[strcspn(line, "\r\n")] = 0;
            line[79] = 0;
            vstr(0, y++, line, 7);
        }
        fclose(f);
    }
    getkey();
}

static void draw_point(int cur)
{
    static const char *const menu[] = {
        "B Call boss", "M Call system", "A Call all", "S Send files", "R File requests",
        "K Kill mail", "H Hold on/off", "N Send message", "L Mail editor", "I Import",
        "X Export", "O Configuration", "V View log", "Esc Exit", NULL
    };
    char s[60];
    int i, n = outbound_count();

    vfill(0, 0, COLS, 25, ' ', 0x07);
    faddr_text(&mc.addr[0], s);
    vbox(0, 0, 80, 24, mc.system);
    vstr(60, 0, s, A_HEAD);
    for (i = 0; menu[i] != NULL; i++)
        vstr(2, 2 + i, menu[i], A_BOX);
    vstr(22, 1, "Node                     Size  Type", A_HEAD);
    for (i = 0; i < n && i < 20; i++) {
        vfill(22, 2 + i, 50, 1, ' ', i == cur ? A_BAR : A_BOX);
        vstr(22, 2 + i, outbound_line(i), i == cur ? A_BAR : A_BOX);
    }
    if (n == 0)
        vstr(22, 2, "Nothing waiting", A_DIM);
}

void point_menu(void)
{
    int cur = 0, done = 0, n;
    unsigned k;
    faddr a;
    char s[12];

    mail_load();
    if (!mc.configured) {
        note("No address set: Alt-O, Point system, Main address");
        return;
    }
    open_modal();
    while (!done) {
        n = outbound_scan();
        if (cur >= n)
            cur = n > 0 ? n - 1 : 0;
        draw_point(cur);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP && cur > 0) {
            cur--;
            continue;
        }
        if (k == K_DOWN && cur + 1 < n) {
            cur++;
            continue;
        }
        if (k == K_DEL && n > 0) {
            outbound_kill(cur);
            continue;
        }
        switch (toupper(k & 0xFF)) {
        case 'B':
            strcpy(s, "0");
            if (ask_text("Boss number, 0 for all", s, sizeof s))
                mail_call_boss(atoi(s));
            break;
        case 'M':
            if (ask_addr("Call address", &a))
                mail_call_addr(&a);
            break;
        case 'A': mail_call_all(); break;
        case 'S': send_files(); break;
        case 'R': request_files(); break;
        case 'K':
            if (n > 0)
                outbound_kill(cur);
            break;
        case 'H':
            if (n > 0)
                outbound_toggle_hold(cur);
            break;
        case 'N': send_message(); break;
        case 'L': run_tool(mc.editor); break;
        case 'I': run_tool(mc.importer); break;
        case 'X': run_tool(mc.exporter); break;
        case 'O':
            {
                char cmd[80];
                sprintf(cmd, "%s RETERM.MLR", conf_editor());
                run_tool(cmd);
                mail_load();
            }
            break;
        case 'V': view_log(); break;
        }
    }
    close_modal();
}
