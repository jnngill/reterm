/* The sysop's user database manager. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "ui.h"
#include "script.h"
#include "host.h"

static const char *const level_names[4] = { "Normal", "Privileged", "Co-Sysop", "Supervisor" };

enum { F_NAME, F_PASS, F_SEC, F_PRIV, F_TIME, F_EXPIRE, F_GUEST, F_ORG, F_PHONE, F_COMMENT, F_PATH, F_COUNT };

static const char *const labels[F_COUNT] = {
    "Name", "Password (blank keeps)", "Security 0-3", "Privileged level",
    "Time per day", "Expire DD-MM-YYYY", "Guest 0/1", "Organisation", "Data phone",
    "Comment", "Private path"
};

/* Returns 1 when saved. */
static int edit_user(huser *u, int is_new)
{
    static char v[F_COUNT][41];
    int sizes[F_COUNT] = { 36, 20, 2, 2, 6, 11, 2, 40, 24, 40, 40 };
    int i, cur = 0, n, used;
    unsigned k, expire;

    strcpy(v[F_NAME], u->name);
    v[F_PASS][0] = 0;
    sprintf(v[F_SEC], "%d", u->security);
    sprintf(v[F_PRIV], "%d", u->priv_level);
    sprintf(v[F_TIME], "%u", u->time_per_day);
    dos_date_text(u->expire, v[F_EXPIRE]);
    sprintf(v[F_GUEST], "%d", u->guest);
    strcpy(v[F_ORG], u->org);
    strcpy(v[F_PHONE], u->data_phone);
    strcpy(v[F_COMMENT], u->comment);
    strcpy(v[F_PATH], u->private_path);

    for (;;) {
        vbox(6, 4, 68, F_COUNT + 4, is_new ? "New user" : "Edit user");
        vstr(9, F_COUNT + 6, "Enter/Up/Down move  F10 save  Esc cancel", A_DIM);
        for (i = 0; i < F_COUNT; i++) {
            vstr(8, 5 + i, labels[i], A_BOX);
            vfill(32, 5 + i, 41, 1, ' ', A_FIELD);
            vstr(32, 5 + i, i == F_PASS ? "" : v[i], A_FIELD);
        }
        k = edit_field(32, 5 + cur, 41, v[cur], sizes[cur]);
        if (k == K_ESC)
            return 0;
        if (k == K_F10)
            break;
        cur = k == K_UP ? (cur + F_COUNT - 1) % F_COUNT : (cur + 1) % F_COUNT;
    }
    if (v[F_NAME][0] == 0 || !date_text_to_dos(v[F_EXPIRE], &expire))
        return 0;
    strcpy(u->name, v[F_NAME]);
    if (v[F_PASS][0])
        set_password(u, v[F_PASS]);
    n = atoi(v[F_SEC]);
    u->security = (unsigned char)(n < 0 || n > 3 ? 0 : n);
    used = atoi(v[F_PRIV]);
    u->priv_level = (unsigned char)(used < 0 || used > 9 ? 0 : used);
    u->time_per_day = (unsigned)atoi(v[F_TIME]);
    u->expire = expire;
    u->guest = v[F_GUEST][0] == '1';
    strcpy(u->org, v[F_ORG]);
    strcpy(u->data_phone, v[F_PHONE]);
    strcpy(u->comment, v[F_COMMENT]);
    strcpy(u->private_path, v[F_PATH]);
    return 1;
}

void host_user_editor(void)
{
    long count, cur = 0, top = 0;
    int y;
    unsigned k;
    huser u;
    char s[80];
    int done = 0;

    while (!done) {
        count = user_count();
        if (cur >= count)
            cur = count > 0 ? count - 1 : 0;
        if (cur < top)
            top = cur;
        if (cur >= top + 18)
            top = cur - 17;
        vbox(4, 2, 72, 21, "User database");
        vstr(6, 3, "Name                                 Security    Calls Status", A_HEAD);
        for (y = 0; y < 18 && top + y < count; y++) {
            if (!user_read(top + y, &u))
                break;
            sprintf(s, "%-36.36s %-10s %6lu %s", u.name, level_names[u.security & 3], u.calls,
                    u.deleted ? "Deleted" : (u.has_pw ? "" : "No password"));
            vfill(6, 4 + y, 68, 1, ' ', top + y == cur ? A_BAR : A_BOX);
            vstr(6, 4 + y, s, top + y == cur ? A_BAR : A_BOX);
        }
        vstr(6, 22, " Ins add  Enter edit  Del delete  X export  Esc close ", A_DIM);
        k = getkey();
        switch (k) {
        case K_ESC:
            done = 1;
            break;
        case K_UP:
            if (cur > 0)
                cur--;
            break;
        case K_DOWN:
            if (cur + 1 < count)
                cur++;
            break;
        case K_INS:
            user_defaults(&u, "");
            /* unlike a caller's record, the sysop can set any level here */
            u.security = count == 0 ? SEC_SUPER : u.security;
            if (edit_user(&u, 1))
                user_append(&u);
            break;
        case K_ENTER:
            if (count > 0 && user_read(cur, &u) && edit_user(&u, 0))
                user_write(cur, &u);
            break;
        case K_DEL:
            if (count > 0 && user_read(cur, &u)) {
                u.deleted = !u.deleted;
                user_write(cur, &u);
            }
            break;
        default:
            if (toupper(k & 0xFF) == 'X')
                user_export();
        }
    }
}
