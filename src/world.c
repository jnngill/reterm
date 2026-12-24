/* The tools of Alt-M that look things up, file lists and the download manager.
 * An overlay. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dos.h>
#include <i86.h>
#include <malloc.h>
#include <conio.h>
#include <bios.h>
#include "ticks.h"
#include "uart.h"
#include "ui.h"
#include "extra.h"
#include "host.h"
#include "mail.h"
#include "config.h"
#include "more.h"


typedef struct {
    char name[24], code[5];
    int zone;                   /* minutes from GMT, winter time */
} country_t;

static const country_t world[] = {
    { "Afghanistan", "93", 270 },
    { "Albania", "355", 60 },
    { "Algeria", "213", 60 },
    { "Andorra", "376", 60 },
    { "Angola", "244", 60 },
    { "Argentina", "54", -180 },
    { "Armenia", "374", 240 },
    { "Aruba", "297", -240 },
    { "Australia (east)", "61", 600 },
    { "Australia (west)", "61", 480 },
    { "Austria", "43", 60 },
    { "Azerbaijan", "994", 240 },
    { "Bahrain", "973", 180 },
    { "Bangladesh", "880", 360 },
    { "Belarus", "375", 180 },
    { "Belgium", "32", 60 },
    { "Belize", "501", -360 },
    { "Benin", "229", 60 },
    { "Bhutan", "975", 360 },
    { "Bolivia", "591", -240 },
    { "Bosnia and Herzegovina", "387", 60 },
    { "Botswana", "267", 120 },
    { "Brazil", "55", -180 },
    { "Brunei", "673", 480 },
    { "Bulgaria", "359", 120 },
    { "Burkina Faso", "226", 0 },
    { "Burundi", "257", 120 },
    { "Cambodia", "855", 420 },
    { "Cameroon", "237", 60 },
    { "Canada (Atlantic)", "1", -240 },
    { "Canada (east)", "1", -300 },
    { "Canada (Pacific)", "1", -480 },
    { "Cape Verde", "238", -60 },
    { "Chad", "235", 60 },
    { "Chile", "56", -240 },
    { "China", "86", 480 },
    { "Colombia", "57", -300 },
    { "Congo", "242", 60 },
    { "Costa Rica", "506", -360 },
    { "Croatia", "385", 60 },
    { "Cuba", "53", -300 },
    { "Cyprus", "357", 120 },
    { "Czechia", "420", 60 },
    { "Denmark", "45", 60 },
    { "Djibouti", "253", 180 },
    { "Ecuador", "593", -300 },
    { "Egypt", "20", 120 },
    { "El Salvador", "503", -360 },
    { "Estonia", "372", 120 },
    { "Ethiopia", "251", 180 },
    { "Faroe Islands", "298", 0 },
    { "Fiji", "679", 720 },
    { "Finland", "358", 120 },
    { "France", "33", 60 },
    { "French Polynesia", "689", -600 },
    { "Gabon", "241", 60 },
    { "Gambia", "220", 0 },
    { "Georgia", "995", 240 },
    { "Germany", "49", 60 },
    { "Ghana", "233", 0 },
    { "Gibraltar", "350", 60 },
    { "Greece", "30", 120 },
    { "Greenland", "299", -120 },
    { "Guatemala", "502", -360 },
    { "Guinea", "224", 0 },
    { "Guyana", "592", -240 },
    { "Haiti", "509", -300 },
    { "Honduras", "504", -360 },
    { "Hong Kong", "852", 480 },
    { "Hungary", "36", 60 },
    { "Iceland", "354", 0 },
    { "India", "91", 330 },
    { "Indonesia (west)", "62", 420 },
    { "Iran", "98", 210 },
    { "Iraq", "964", 180 },
    { "Ireland", "353", 0 },
    { "Israel", "972", 120 },
    { "Italy", "39", 60 },
    { "Ivory Coast", "225", 0 },
    { "Jamaica", "1876", -300 },
    { "Japan", "81", 540 },
    { "Jordan", "962", 180 },
    { "Kazakhstan", "7", 300 },
    { "Kenya", "254", 180 },
    { "Korea (north)", "850", 540 },
    { "Korea (south)", "82", 540 },
    { "Kuwait", "965", 180 },
    { "Laos", "856", 420 },
    { "Latvia", "371", 120 },
    { "Lebanon", "961", 120 },
    { "Lesotho", "266", 120 },
    { "Liberia", "231", 0 },
    { "Libya", "218", 120 },
    { "Liechtenstein", "423", 60 },
    { "Lithuania", "370", 120 },
    { "Luxembourg", "352", 60 },
    { "Macau", "853", 480 },
    { "Madagascar", "261", 180 },
    { "Malawi", "265", 120 },
    { "Malaysia", "60", 480 },
    { "Maldives", "960", 300 },
    { "Mali", "223", 0 },
    { "Malta", "356", 60 },
    { "Mauritania", "222", 0 },
    { "Mauritius", "230", 240 },
    { "Mexico (centre)", "52", -360 },
    { "Moldova", "373", 120 },
    { "Monaco", "377", 60 },
    { "Mongolia", "976", 480 },
    { "Montenegro", "382", 60 },
    { "Morocco", "212", 60 },
    { "Mozambique", "258", 120 },
    { "Myanmar", "95", 390 },
    { "Namibia", "264", 120 },
    { "Nepal", "977", 345 },
    { "Netherlands", "31", 60 },
    { "New Caledonia", "687", 660 },
    { "New Zealand", "64", 720 },
    { "Nicaragua", "505", -360 },
    { "Niger", "227", 60 },
    { "Nigeria", "234", 60 },
    { "North Macedonia", "389", 60 },
    { "Norway", "47", 60 },
    { "Oman", "968", 240 },
    { "Pakistan", "92", 300 },
    { "Panama", "507", -300 },
    { "Papua New Guinea", "675", 600 },
    { "Paraguay", "595", -180 },
    { "Peru", "51", -300 },
    { "Philippines", "63", 480 },
    { "Poland", "48", 60 },
    { "Portugal", "351", 0 },
    { "Puerto Rico", "1787", -240 },
    { "Qatar", "974", 180 },
    { "Romania", "40", 120 },
    { "Russia (Moscow)", "7", 180 },
    { "Rwanda", "250", 120 },
    { "San Marino", "378", 60 },
    { "Saudi Arabia", "966", 180 },
    { "Senegal", "221", 0 },
    { "Serbia", "381", 60 },
    { "Seychelles", "248", 240 },
    { "Sierra Leone", "232", 0 },
    { "Singapore", "65", 480 },
    { "Slovakia", "421", 60 },
    { "Slovenia", "386", 60 },
    { "Somalia", "252", 180 },
    { "South Africa", "27", 120 },
    { "Spain", "34", 60 },
    { "Sri Lanka", "94", 330 },
    { "Sudan", "249", 120 },
    { "Suriname", "597", -180 },
    { "Sweden", "46", 60 },
    { "Switzerland", "41", 60 },
    { "Syria", "963", 180 },
    { "Taiwan", "886", 480 },
    { "Tanzania", "255", 180 },
    { "Thailand", "66", 420 },
    { "Togo", "228", 0 },
    { "Tunisia", "216", 60 },
    { "Turkey", "90", 180 },
    { "Uganda", "256", 180 },
    { "Ukraine", "380", 120 },
    { "United Arab Emirates", "971", 240 },
    { "United Kingdom", "44", 0 },
    { "Uruguay", "598", -180 },
    { "USA (central)", "1", -360 },
    { "USA (east)", "1", -300 },
    { "USA (mountain)", "1", -420 },
    { "USA (Pacific)", "1", -480 },
    { "Uzbekistan", "998", 300 },
    { "Venezuela", "58", -240 },
    { "Vietnam", "84", 420 },
    { "Yemen", "967", 180 },
    { "Zambia", "260", 120 },
    { "Zimbabwe", "263", 120 }
};
#define COUNTRIES ((int)(sizeof world / sizeof world[0]))

/* The zone this computer keeps: from the country code in Alt-O, else GMT. */
static int home_zone(void)
{
    static int zone, known;
    char n[5];
    int i;
    if (known)
        return zone;
    for (i = 0; i < COUNTRIES; i++) {
        _fstrcpy(n, world[i].code);
        if (cf.country[0] && strcmp(n, cf.country) == 0) {
            zone = world[i].zone;
            known = 1;
            return zone;
        }
    }
    if (ask_yes_no("Is this computer's clock in GMT?")) {
        known = 1;
        return 0;
    }
    i = 0;
    if (number_ask("Hours from GMT, such as 1 or -5", &i, -12, 14)) {
        zone = i * 60;
        known = 1;
    }
    return zone;
}

static void time_there(char *s, int zone, int home)
{
    static const char *const when[3] = { "yesterday", "", "tomorrow" };
    struct dostime_t t;
    char c[12];
    int m, day = 1;
    _dos_gettime(&t);
    m = t.hour * 60 + t.minute - home + zone;
    while (m < 0) { m += 1440; day--; }
    while (m >= 1440) { m -= 1440; day++; }
    time_text(c, m / 60, m % 60, -1);
    sprintf(s, "%s %s", c, when[day < 0 ? 0 : day > 2 ? 2 : day]);
}

void countries(void)
{
    int cur = 0, top = 0, i, home = home_zone();
    unsigned k;
    char s[80], t[30];
    open_modal();
    for (;;) {
        if (cur < top) top = cur;
        if (cur > top + 16) top = cur - 16;
        vframe(12, 2, 56, 21, "List of countries", NULL);
        vshadow(12, 2, 56, 21);
        vstr(14, 3, "Country                  Code   GMT      Time there", A_HEAD);
        for (i = 0; i < 17 && top + i < COUNTRIES; i++) {
            const country_t *c = &world[top + i];
            unsigned char a = top + i == cur ? A_BAR : A_BOX;
            int z = abs(c->zone);
            time_there(t, c->zone, home);
            sprintf(s, "%-24s %-6s %c%02d:%02d   %s", c->name, c->code, c->zone < 0 ? '-' : '+', z / 60, z % 60, t);
            vfill(13, 4 + i, 54, 1, ' ', a);
            vstr(14, 4 + i, s, a);
        }
        vstr(14, 21, "Type a first letter, or a code with C.  Winter time", A_DIM);
        ui_row(13, 4 + cur - top);
        k = getkey();
        if (k == K_ESC) break;
        if (k == K_UP && cur > 0) cur--;
        else if (k == K_DOWN && cur + 1 < COUNTRIES) cur++;
        else if (k == K_PGUP) cur = cur > 17 ? cur - 17 : 0;
        else if (k == K_PGDN) cur = cur + 17 < COUNTRIES ? cur + 17 : COUNTRIES - 1;
        else if (k == K_HOME) cur = 0;
        else if (k == K_END) cur = COUNTRIES - 1;
        else if (k == ALT_C << 8) {
            s[0] = 0;
            if (ask_text("Country code", s, 5))
                for (i = 0; i < COUNTRIES; i++)
                    if (strcmp(world[i].code, s) == 0) {
                        cur = i;
                        break;
                    }
        } else if (isalpha(k & 0xFF)) {
            for (i = 1; i <= COUNTRIES; i++)
                if (world[(cur + i) % COUNTRIES].name[0] == toupper(k & 0xFF)) {
                    cur = (cur + i) % COUNTRIES;
                    break;
                }
        }
    }
    close_modal();
}

void time_zones(void)
{
    static const char *const places[25] = {
        "Baker Island", "Samoa (American)", "Hawaii", "Alaska", "Los Angeles", "Denver", "Chicago, Mexico City",
        "New York, Lima", "Halifax, La Paz", "Rio de Janeiro, Buenos Aires", "South Georgia", "Azores",
        "London, Lisbon", "Paris, Berlin, Copenhagen", "Athens, Cairo, Helsinki", "Moscow, Nairobi", "Dubai",
        "Karachi", "Dhaka", "Bangkok, Jakarta", "Beijing, Perth", "Tokyo, Seoul", "Sydney", "Noumea", "Auckland"
    };
    int i, home = home_zone();
    char s[70], t[30];
    open_modal();
    for (;;) {
        vframe(8, 0, 64, 24, "GMT & time zones", NULL);
        for (i = 0; i < 25 - 3; i++) {
            int z = i - 11 + 1;
            if (z > 12) break;
            time_there(t, z * 60, home);
            sprintf(s, "GMT%+3d   %-32s %s", z, places[z + 12], t);
            vfill(9, 1 + i, 62, 1, ' ', A_BOX);
            vstr(10, 1 + i, s, z * 60 == home ? A_HEAD : A_BOX);
        }
        if (getkey() != 0)
            break;
    }
    close_modal();
}

/* ---- privacy: calls that nobody hears you make ----
 * Picks up after one to five rings and hangs up again, for callers who ring to
 * learn whether a modem lives at your number. */

void privacy(void)
{
    char s[60], seen[8];
    int c, rings = 0, want, got, taken = 0;
    unsigned k;
    unsigned long last = 0;

    srand((unsigned)TICKS);
    want = rand() % 5 + 1;
    memset(seen, ' ', 7);
    seen[7] = 0;
    send_modem(cf.init);
    open_modal();
    for (;;) {
        vframe(15, 7, 50, 8, "Privacy Insurance", NULL);
        vshadow(15, 7, 50, 8);
        vstr(17, 8, "Every call is picked up after a few rings and", A_BOX);
        vstr(17, 9, "dropped at once, so nobody learns who is here.", A_BOX);
        sprintf(s, "Rings %d   Calls dropped %d", rings, taken);
        vstr(17, 11, s, A_HOT);
        vstr(17, 13, "Esc ends it", A_DIM);
        ui_flush();
        k = read_key_bios(&got);
        if (got && k == K_ESC)
            break;
        if (rings && SINCE(last) > 182)         /* they gave up */
            rings = 0;
        while ((c = uart_getc()) >= 0) {
            memmove(seen, seen + 1, 6);
            seen[6] = (char)c;
            if (c != 'G' || strstr(seen, "RING") == NULL)
                continue;
            last = TICKS;
            if (++rings < want)
                continue;
            uart_puts("ATH1\r");
            delay(1500);
            uart_puts("ATH0\r");
            delay(500);
            uart_flush();
            usage_note("Privacy Insurance dropped a call after %s rings", itoa(rings, s, 10), "");
            taken++;
            rings = 0;
            want = rand() % 5 + 1;
        }
    }
    close_modal();
}

void birth_date(void)
{
    char s[16];
    strcpy(s, cf.birthday);
    if (!ask_text("Send date of birth", s, sizeof cf.birthday) || !s[0])
        return;
    if (!cf.birthday[0]) {
        strcpy(cf.birthday, s);
        conf_changed();
    }
    if (need_line()) {
        send_bytes(s);
        uart_putc(13);
    }
}

/* ---- the FOSSIL driver ---- */

void fossil_menu(void)
{
    static unsigned char far info[32];
    union REGS r;
    struct SREGS sr;
    char s[80];
    char far *id;
    int i, there;

    open_modal();
    vframe(10, 6, 60, 12, "ISDN Fossil Menu", NULL);
    vshadow(10, 6, 60, 12);
    r.x.ax = 0x0400;
    r.x.bx = 0;
    r.x.dx = cfg_port - 1;
    int86(0x14, &r, &r);
    there = r.x.ax == 0x1954;
    if (there) {
        segread(&sr);
        memset(s, 0, sizeof s);
        r.x.ax = 0x1B00;
        r.x.cx = sizeof info;
        r.x.dx = cfg_port - 1;
        sr.es = FP_SEG(info);
        r.x.di = FP_OFF(info);
        int86x(0x14, &r, &r, &sr);
        id = *(char far * far *)(info + 4);
        for (i = 0; i < 54 && id[i]; i++)
            s[i] = id[i] < 32 ? ' ' : id[i];
        vstr(12, 8, s, A_HOT);
        sprintf(s, "FOSSIL level %u   driver %u.%u", info[2], info[3] >> 4, info[3] & 15);
        vstr(12, 10, s, A_BOX);
        sprintf(s, "Input buffer %u, free %u   Output buffer %u, free %u", *(unsigned far *)(info + 8),
                *(unsigned far *)(info + 10), *(unsigned far *)(info + 12), *(unsigned far *)(info + 14));
        vstr(12, 11, s, A_BOX);
        if (uart_driver == DRV_UART || !uart_is_open()) {
            r.x.ax = 0x0500;
            r.x.dx = cfg_port - 1;
            int86(0x14, &r, &r);
        }
    } else {
        sprintf(s, "No FOSSIL driver answers for port %d.", cfg_port);
        vstr(12, 8, s, A_BOX);
        vstr(12, 10, "Load cFos, X00 or BNU before RETERM, then choose", A_BOX);
        vstr(12, 11, "Fossil under Alt-O, Modem / device settings.", A_BOX);
    }
    vstr(12, 15, "Press a key", A_DIM);
    getkey();
    close_modal();
}

/* ---- kinds of files ---- */

static int fits(const char *m, const char *n)
{
    for (; *m; m++, n++) {
        if (*m == '*') {
            while (*m == '*')
                m++;
            for (; *n; n++)
                if (fits(m, n))
                    return 1;
            return *m == 0;
        }
        if (*n == 0)
            return 0;
        if (*m != '?' && toupper(*m) != toupper(*n))
            return 0;
    }
    return *n == 0;
}

static int in_group(const char *w, const char *name)
{
    static const char *const groups[4][2] = {
        { "*PICTURES", " GIF JPG PCX BMP TIF TGA LBM PNG " }, { "*SOUND", " MOD S3M XM IT STM MTM WAV VOC MID MP3 AU " },
        { "*MAIL", " QWK REP PKT " }, { "*ARCHIVE", " ZIP ARJ LZH RAR ARC ZOO HA UC2 SQZ PAK 7Z " }
    };
    char ext[8];
    const char *dot = strrchr(name, '.');
    int i;
    if (dot == NULL || strlen(dot) > 4)
        return 0;
    sprintf(ext, " %s ", dot + 1);
    strupr(ext);
    for (i = 0; i < 4; i++)
        if (stricmp(w, groups[i][0]) == 0)
            return strstr(groups[i][1], ext) != NULL;
    return 0;
}

/* Where a file of this name goes, or NULL for the usual place. */
const char *wild_dir(const char *name)
{
    char s[31], *w;
    int i;
    for (i = 0; i < CONF_WILDS; i++) {
        if (!cf.wild_dir[i][0])
            continue;
        strcpy(s, cf.wild[i]);
        for (w = strtok(s, " ,"); w != NULL; w = strtok(NULL, " ,"))
            if (in_group(w, name) || fits(w, name))
                return cf.wild_dir[i];
    }
    return NULL;
}

/* Moves what is in the download path to the directories of Alt-O. */
void download_manager(void)
{
    static char names[60][13];
    char from[80], to[80], s[60];
    const char *d;
    struct find_t ff;
    int n = 0, i, moved = 0, stuck = 0, some = 0;

    for (i = 0; i < CONF_WILDS; i++)
        some |= cf.wild[i][0] && cf.wild_dir[i][0];
    if (!some) {
        note("Name kinds of files first: Alt-O, File and path, Download, W");
        return;
    }
    sprintf(s, "Sort the files in %.30s?", dl_path);
    if (!ask_yes_no(s))
        return;
    join_path(from, dl_path, "*.*");
    if (_dos_findfirst(from, _A_NORMAL | _A_ARCH, &ff) == 0)
        do {                    /* names first: moving would upset the search */
            if (wild_dir(ff.name) != NULL)
                strcpy(names[n++], ff.name);
        } while (n < 60 && _dos_findnext(&ff) == 0);
    for (i = 0; i < n; i++) {
        d = wild_dir(names[i]);
        join_path(from, dl_path, names[i]);
        join_path(to, d, names[i]);
        /* rename fails when the file exists there or on another drive */
        if (rename(from, to) == 0)
            moved++;
        else
            stuck++;
    }
    sprintf(s, stuck ? "%d files moved, %d could not be" : "%d files moved", moved, stuck);
    note(s);
}

/* ---- file lists ---- */

#define LIST_LINES 1500

void file_lists(void)
{
    static char names[18][13], want[31];
    const char *rows[18];
    static char path[80], line[160], up[160];
    long far *at;
    struct find_t ff;
    int n = 0, i, cur = 0, top = 0, count = 0, tagged = 0;
    unsigned k;
    long pos;
    FILE *f;

    join_path(path, cf.list_dir, "*.*");
    if (_dos_findfirst(path, _A_NORMAL | _A_ARCH | _A_RDONLY, &ff) == 0)
        do {
            strcpy(names[n], ff.name);
            rows[n] = names[n];
        } while (++n < 18 && _dos_findnext(&ff) == 0);
    if (n == 0) {
        note("No lists: see Filelist manager under Alt-O, File and path");
        return;
    }
    i = plain_menu("Filelist manager", rows, n, 0);
    if (i < 0 || !ask_text("Search for, empty shows all", want, sizeof want))
        return;
    join_path(path, cf.list_dir, names[i]);
    f = fopen(path, "rb");
    at = (long far *)_fmalloc(LIST_LINES * sizeof(long));
    if (f == NULL || at == NULL) {
        if (f != NULL) fclose(f);
        if (at != NULL) _ffree(at);
        note("Cannot open that list");
        return;
    }
    strupr(strcpy(up, want));
    strcpy(want, up);
    for (pos = 0; count < LIST_LINES && fgets(line, sizeof line, f) != NULL; pos = ftell(f)) {
        strupr(strcpy(up, line));
        if (strstr(up, want) != NULL)
            at[count++] = pos;
    }
    open_modal();
    for (;;) {
        if (cur < top) top = cur;
        if (cur > top + 20) top = cur - 20;
        vframe(0, 0, COLS, 24, names[i], NULL);
        for (n = 0; n < 21; n++) {
            unsigned char a = top + n == cur ? A_BAR : A_BOX;
            vfill(1, 1 + n, COLS - 2, 1, ' ', a);
            if (top + n >= count)
                continue;
            fseek(f, at[top + n], SEEK_SET);
            line[0] = 0;
            fgets(line, sizeof line, f);
            line[strcspn(line, "\r\n\x1a")] = 0;
            line[COLS - 3] = 0;
            vstr(1, 1 + n, line, a);
        }
        sprintf(line, "Space tags a file for Alt-F6, %d now.  Esc leaves", tagged);
        vstr(2, 22, count ? line : "Nothing found", A_DIM);
        k = getkey();
        if (k == K_ESC) break;
        if (k == K_UP && cur > 0) cur--;
        else if (k == K_DOWN && cur + 1 < count) cur++;
        else if (k == K_PGUP) cur = cur > 21 ? cur - 21 : 0;
        else if (k == K_PGDN && count) cur = cur + 21 < count ? cur + 21 : count - 1;
        else if (k == K_HOME) cur = 0;
        else if (k == K_END && count) cur = count - 1;
        else if ((k & 0xFF) == ' ' && count) {
            char name[13], *dot;
            fseek(f, at[cur], SEEK_SET);
            fgets(line, sizeof line, f);
            n = (int)strcspn(line, " \t\r\n");
            line[n] = 0;
            dot = strchr(line, '.');
            if (n < 13 && dot != NULL && dot != line && dot - line < 9) {
                strcpy(name, line);
                if (tag_add(name))
                    tagged++;
            }
            if (cur + 1 < count) cur++;
        }
    }
    close_modal();
    fclose(f);
    _ffree(at);
}
