/* RETERM.CFG and the Alt-O configuration screens. One table of settings drives
 * loading, saving and editing; a menu is a list of rows that name settings.
 * Rows without a setting are Terminate functions RETERM does not have: they are
 * shown in grey, so that every screen keeps its familiar layout. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <malloc.h>
#include <i86.h>
#include "ui.h"
#include "ticks.h"
#include "uart.h"
#include "host.h"
#include "mail.h"
#include "extra.h"
#include "config.h"
#include "app.h"
#include "more.h"

#define CFG_FILE  "RETERM.CFG"
#define HOST_FILE "RETERM.HST"
#define MAIL_FILE "RETERM.MLR"
#define MENU_BYTES (COLS * 25 * 2)

conf_t cf;
extproto ep[CONF_PROTOS];
int  cfg_port = 1;
long cfg_baud = 19200L;
char cfg_line[4] = "8N1";

/* ---- the table of settings ---- */

enum { T_ONOFF, T_YESNO, T_INT, T_LONG, T_STR, T_PASS, T_PICK };
enum { G_CFG, G_HOST, G_MAIL };

typedef struct {
    const char *key;
    char type, group;
    void *at;
    int  lo;                /* smallest number, or size of a string */
    long hi;                /* largest number, or count of names */
    const char *const *names;
} opt_t;

static const char *const left_names[SL_COUNT] = { "Alt-Z for Help", "Modem lights", "System name", "Current device" };
static const char *const right_names[SR_COUNT] = {
    "Time 11:59:59", "Online time mm:ss", "Costs", "Online time hh:mm", "Costs, 2. currency", "Cursor position"
};
static const char *const public_names[3] = { "No public menu", "Startup in public menu", "Public menu for normal users" };
static const char *const expire_names[4] = {
    "Do nothing", "Change to normal user", "Give the new-user settings", "Delete user"
};

#define ONOFF(key, field) { key, T_ONOFF, G_CFG, &cf.field, 0, 1, NULL }
#define YESNO(key, field) { key, T_YESNO, G_CFG, &cf.field, 0, 1, NULL }
#define INT(key, field, lo, hi) { key, T_INT, G_CFG, &cf.field, lo, hi, NULL }
#define STR(key, field) { key, T_STR, G_CFG, cf.field, sizeof cf.field, 0, NULL }

static const char *const swap_names[4] = { "None", "XMS, else disk", "XMS only", "Disk only" };
static const char *const slice_names[5] = { "None", "HLT", "Int 28h", "Int 15h", "Int 2Fh" };
static const char *const size_names[3] = { "25 lines", "43/50 lines", "Start mode" };
static const char *const crlf_names[4] = { "None", "Strip", "To LF or CR", "To CR+LF" };
static const char *const printer_names[2] = { "HP LaserJet (PCL)", "Epson 9 pin" };
static const char *const shake_names[2] = { "Auto", "EMSI only" };
static const char *const driver_names[4] = { "UART/Serial", "Fossil", "Interrupt 14h", "ISDN fossil (cFos)" };

static const opt_t opts[] = {
    { "PORT", T_INT, G_CFG, &cfg_port, 1, PORT_MAX, NULL },
    { "BAUD", T_LONG, G_CFG, &cfg_baud, 50, BAUD_MAX, NULL },
    { "LINE", T_STR, G_CFG, cfg_line, sizeof cfg_line, 0, NULL },
    ONOFF("SOUND_DEAF", deaf), ONOFF("CONNECT_ALARM", connect_alarm), ONOFF("TRANSFER_BEEP", xfer_beep),
    ONOFF("KEY_CLICK", key_click), ONOFF("START_PHONE", start_phone), ONOFF("JUMP_BACK", jump_back),
    ONOFF("RETURN_ABORTS", return_aborts), ONOFF("NUMLOCK", numlock), ONOFF("AUTO_SAVE", save_cfg),
    ONOFF("SAVE_HISTORY", save_hist), ONOFF("BACKUP", backup), ONOFF("BACKUP2", backup2),
    ONOFF("SAVE_BEFORE", save_before), ONOFF("OPEN_LOG", open_log), ONOFF("AUTO_CAPTURE", auto_cap),
    ONOFF("OVERWRITE_CAPTURE", over_cap), ONOFF("CTRL_CAPTURE", ctrl_cap), ONOFF("KEYS_CAPTURE", keys_cap),
    ONOFF("SPECIAL_CAPTURE", special_cap), ONOFF("HIDE_PASSWORDS", hide_pw), ONOFF("ASK_EXIT", ask_x),
    ONOFF("ASK_HANGUP", ask_h), ONOFF("SHOW_CTRL", show_ctrl), ONOFF("SHOW_ALT", show_alt),
    ONOFF("SHOW_CTRLSHIFT", show_cs),
    { "SOUND", T_ONOFF, G_CFG, &sound_on, 0, 1, NULL },
    { "LEFT_OFFLINE", T_PICK, G_CFG, &cf.left_off, 0, SL_COUNT, left_names },
    { "LEFT_ONLINE", T_PICK, G_CFG, &cf.left_on, 0, SL_COUNT, left_names },
    { "RIGHT_OFFLINE", T_PICK, G_CFG, &cf.right_off, 0, SR_COUNT, right_names },
    { "RIGHT_ONLINE", T_PICK, G_CFG, &cf.right_on, 0, SR_COUNT, right_names },
    INT("BLANK_MINUTES", blank_min, 0, 999), INT("PAUSE_SECONDS", pause_secs, 1, 999),
    INT("PAUSE_CHAR", pause_char, 0, 255), INT("EDIT_BACKGROUND", edit_bg, 32, 254),
    INT("MENU_BACKGROUND", menu_bg, 32, 254),
    STR("INIT", init), STR("PREFIX", prefix), STR("SUFFIX", suffix), STR("EXIT_STRING", exit_str),
    STR("CONNECT", connect), STR("NO_CONNECT", no_connect), STR("HANGUP_STRING", hang_str),
    STR("DIAL_CANCEL", cancel), STR("ANSWER", answer), INT("HANGUP_TIME", hang_time, 10, 999),
    INT("DIAL_TIME", dial_time, 5, 255), INT("REDIAL_DELAY", redial_delay, 0, 999),
    INT("REDIAL_PAUSE", redial_pause, 0, 9999), ONOFF("AUTO_ANSWER", auto_answer),
    STR("UPLOAD_DIR", upload_dir), STR("SCRIPT_DIR", script_dir), STR("XLT_FILE", xlt_file),
    STR("CAPTURE_DIR", capture_dir), STR("CAPTURE_FILE", capture_file), STR("LOG_FILE", log_file),
    STR("EDITOR", editor), STR("AFTER_DOWNLOAD", after_dl), STR("AFTER_UPLOAD", after_ul),
    STR("PATH1", paths[0]), STR("PATH2", paths[1]), STR("PATH3", paths[2]), STR("PATH4", paths[3]),
    STR("PATH5", paths[4]), STR("PATH6", paths[5]), STR("PATH7", paths[6]), STR("PATH8", paths[7]),
    INT("PROTOCOL", protocol, 0, 4), YESNO("CRC32", crc32), YESNO("RECOVERY", recovery),
    YESNO("AUTO_UPLOAD", auto_upload), INT("TERMINAL", terminal, 0, EMU_COUNT - 1),
    { "AUTO_ZMODEM", T_YESNO, G_CFG, &auto_enabled, 0, 1, NULL },
    { "IEMSI", T_ONOFF, G_CFG, &iemsi_enabled, 0, 1, NULL },
    INT("ACTIVE_USER", active_user, 0, CONF_USERS - 1),
    STR("LOCATION", location), STR("PHONE", phone), STR("BIRTHDAY", birthday),
    ONOFF("BLIND", blind), ONOFF("BLIND_XFER", blind_xfer),
    ONOFF("SCROLL_TEXT", scroll_text), ONOFF("OPEN_SCR", open_scr),
    ONOFF("CLOSE_SCR", close_scr), ONOFF("ASK_DEV", ask_dev),
    ONOFF("START_TOP", start_top), ONOFF("ASK_PHONE", ask_phone),
    ONOFF("PHONE_AFTER", phone_after), ONOFF("AUTO_UNTAG", auto_untag),
    ONOFF("QUICK_BAR", quick_bar), ONOFF("BIG_CONNECT", big_connect),
    ONOFF("PRIVATE_DIAL", private_dial), ONOFF("AUTO_BAUD", auto_baud),
    ONOFF("SAVE_SB", save_sb), ONOFF("SAVE_TAGS", save_tags),
    ONOFF("APP_CAP", app_cap), ONOFF("PW_CHECK", pw_check),
    ONOFF("CRYPT", crypt), ONOFF("BAUD_STATUS", baud_status),
    ONOFF("MOUSE", mouse), ONOFF("ENH_KBD", enh_kbd),
    ONOFF("FLUSH_CACHE", flush_cache), ONOFF("IMPORT_DESC", import_desc),
    ONOFF("INFO_BRIGHT", info_bright), ONOFF("SORT_NEW", sort_new),
    ONOFF("SHELL_INFO", shell_info), ONOFF("TAG_ADV", tag_adv),
    ONOFF("XFER_INFO", xfer_info), ONOFF("XFER_SLICE", xfer_slice),
    ONOFF("CHAT_WRAP", chat_wrap), ONOFF("EMSI_DEBUG", emsi_debug),
    ONOFF("ALTK_INFO", altk_info), YESNO("WIN_SOUND", win_sound),
    YESNO("EXPLODE", explode), YESNO("INDIRECT", indirect),
    YESNO("SNOW", snow), YESNO("SNAKES", snakes),
    YESNO("FADE", fade), YESNO("USE_SND", use_snd),
    YESNO("BIG_BOOK", big_book), YESNO("CP850", cp850),
    YESNO("INTENSITY", intensity), YESNO("LOW_ASCII", low_ascii),
    YESNO("SWAP_SHELL", swap_shell), YESNO("TIME12", time12),
    YESNO("RELEASE_BUF", release_buf), YESNO("FORCE_INIT", force_init),
    YESNO("USE_WILD", use_wild), YESNO("HANG_DEFAULT", hang_default),
    YESNO("CHECK_DATE", check_date), YESNO("TOUCH", touch),
    YESNO("INCREASE", increase), YESNO("OVERWRITE", overwrite),
    YESNO("ASC_STRIP", asc_strip), YESNO("ASC_ECHO", asc_echo),
    YESNO("ASC_BLANK", asc_blank), YESNO("AUTO_DOOR", auto_door),
    YESNO("REMOTE_PRINT", remote_print), YESNO("NO_SHELL", no_shell),
    YESNO("CRYPT_LOG", crypt_log), YESNO("LOCK_PORT", lock_port),
    YESNO("COST_CONNECT", cost_connect), YESNO("COST_AFTER", cost_after),
    YESNO("COST_POINT", cost_point), YESNO("COST_FAX", cost_fax),
    YESNO("ASK_DEVICE", ask_device), YESNO("DESC_ASK", desc_ask),
    YESNO("OWN_CALL", own_call), YESNO("FAX_FINE", fax_fine),
    YESNO("FAX_AUTO_PRINT", fax_auto_print), { "FAX_EPSON", T_PICK, G_CFG, &cf.fax_epson, 0, 2, printer_names }, INT("PALETTE", palette, 0, 9),
    INT("START_MODE", start_mode, 0, 255), INT("OTHER_MODE", other_mode, 0, 255),
    INT("EXIT_MODE", exit_mode, 0, 255), INT("WARN_DAYS", warn_days, 1, 999),
    INT("SB_KB", sb_kb, 0, 128), INT("TAG_CHAR", tag_char, 32, 254),
    INT("ONLINE_WARN", online_warn, 0, 999), INT("NOTE_TIME", note_time, 5, 200),
    INT("LOG_KB", log_kb, 0, 9999), INT("IDLE_SECS", idle_secs, 0, 32000),
    INT("AUTO_PW", auto_pw, 0, 20), INT("STRING_DELAY", string_delay, 0, 99),
    INT("CPS_ADJUST", cps_adjust, 0, 50), INT("HANG_AFTER", hang_after, 0, 99),
    INT("ASC_ABORT", asc_abort, 0, 255), INT("ASC_LINE", asc_line, 0, 99),
    INT("ASC_CHAR", asc_char, 0, 99), INT("SCRIPT_DELAY", script_delay, 0, 999),
    INT("LOGIN_TIMEOUT", login_timeout, 5, 999), INT("INFO_TIME", info_time, 1, 999),
    INT("FAX_PORT", fax_port, 1, COM_MAX), STR("COUNTRY", country),
    STR("AUDIO", audio), STR("SEPARATORS", separators),
    STR("DRIVES", drives), STR("RING", ring),
    STR("OK_STR", ok_str), STR("BAUD_BEFORE", baud_before),
    STR("BAUD_AFTER", baud_after), STR("INTL", intl),
    STR("BOOK_FILE", book_file), STR("LINE_CMD", line_cmd),
    STR("VIEWER", viewer), STR("PROTO_DIR", proto_dir),
    STR("SHELL_DIR", shell_dir), STR("SWAP_FILE", swap_file),
    STR("UTIL_DIR", util_dir), STR("MANUAL_DIR", manual_dir),
    STR("QWK", qwk), STR("SEMA_DIR", sema_dir),
    STR("EXIT_FILE", exit_file), STR("LIST_DIR", list_dir),
    STR("ZSIG", zsig), STR("PRINT_FILE", print_file),
    STR("PRG_PW", prg_pw), STR("COST_FILE2", cost_file2),
    STR("COST_FILE3", cost_file3), STR("COST_EDITOR", cost_editor),
    STR("CURRENCY2", currency2), STR("FAX_ID", fax_id),
    STR("FAX_IN", fax_in), STR("FAX_OUT", fax_out),
    STR("FAX_PRINT", fax_print), STR("FAX_INIT", fax_init),
    STR("FAX_COVER", fax_cover), { "SWAP_METHOD", T_PICK, G_CFG, &cf.swap_method, 0, 4, swap_names },
    { "TIMESLICE", T_PICK, G_CFG, &cf.timeslice, 0, 5, slice_names }, { "SCR_SIZE", T_PICK, G_CFG, &cf.scr_size, 0, 3, size_names },
    { "ASC_SCR", T_PICK, G_CFG, &cf.asc_scr, 0, 4, crlf_names }, { "ASC_SLF", T_PICK, G_CFG, &cf.asc_slf, 0, 4, crlf_names },
    { "ASC_RCR", T_PICK, G_CFG, &cf.asc_rcr, 0, 4, crlf_names }, { "ASC_RLF", T_PICK, G_CFG, &cf.asc_rlf, 0, 4, crlf_names },
    { "HAND_SHAKE", T_PICK, G_CFG, &cf.hand_shake, 0, 2, shake_names }, { "DRIVER", T_PICK, G_CFG, &cf.driver, 0, 4, driver_names },
    { "MIN_DISK", T_LONG, G_CFG, &cf.min_disk, 0, 99999999L, NULL }, { "COST_MAX", T_LONG, G_CFG, &cf.cost_max, 0, 9999999L, NULL },
    { "COST_RATE2", T_LONG, G_CFG, &cf.cost_rate2, 0, 99999999L, NULL },
    ONOFF("CALC_COSTS", calc_costs), STR("COST_FILE", cost_file), STR("CURRENCY", currency),

    { "HOSTPATH", T_STR, G_HOST, hc.host_path, sizeof hc.host_path, 0, NULL },
    { "SENDPATH", T_STR, G_HOST, hc.send_path, sizeof hc.send_path, 0, NULL },
    { "RECEIVEPATH", T_STR, G_HOST, hc.receive_path, sizeof hc.receive_path, 0, NULL },
    { "SHUTDOWN", T_PASS, G_HOST, hc.shutdown_pw, sizeof hc.shutdown_pw, 0, NULL },
    { "NEWUSERS", T_YESNO, G_HOST, &hc.new_users, 0, 1, NULL },
    { "PUBLIC", T_PICK, G_HOST, &hc.public_mode, 0, 3, public_names },
    { "EXPIRE", T_PICK, G_HOST, &hc.expire_action, 0, 4, expire_names },
    { "IEMSIHOST", T_YESNO, G_HOST, &hc.iemsi, 0, 1, NULL },
    { "CALLBACKWAIT", T_INT, G_HOST, &hc.callback_wait, 1, 99, NULL },
    { "SOUND", T_YESNO, G_HOST, &hc.sound, 0, 1, NULL },
    { "MAILER", T_YESNO, G_HOST, &hc.mailer, 0, 1, NULL },
    { "FAXRECEIVE", T_YESNO, G_HOST, &hc.fax, 0, 1, NULL },
    { "FAXCOMMAND", T_STR, G_HOST, hc.fax_command, sizeof hc.fax_command, 0, NULL },
    { "INIT", T_STR, G_HOST, hc.init, sizeof hc.init, 0, NULL },
    { "RING", T_STR, G_HOST, hc.ring, sizeof hc.ring, 0, NULL },
    { "ANSWER", T_STR, G_HOST, hc.answer, sizeof hc.answer, 0, NULL },
    { "RINGCOUNT", T_INT, G_HOST, &hc.ring_count, 0, 99, NULL },
    { "ANSWERTIMEOUT", T_INT, G_HOST, &hc.answer_timeout, 5, 255, NULL },
    { "AFTERUSER", T_STR, G_HOST, hc.after_user, sizeof hc.after_user, 0, NULL },

    { "SYSTEM", T_STR, G_MAIL, mc.system, sizeof mc.system, 0, NULL },
    { "REDIAL", T_INT, G_MAIL, &mc.redial, 0, 99, NULL },
    { "PICKUP", T_YESNO, G_MAIL, &mc.pickup, 0, 1, NULL },
    { "SENDAKAS", T_YESNO, G_MAIL, &mc.send_akas, 0, 1, NULL },
    { "ALLOWREQUESTS", T_YESNO, G_MAIL, &mc.allow_requests, 0, 1, NULL },
    { "ZONEMATCH", T_YESNO, G_MAIL, &mc.zone_match, 0, 1, NULL },
    { "ZEDZAP", T_YESNO, G_MAIL, &mc.zedzap, 0, 1, NULL },
    { "SYSOP", T_STR, G_MAIL, mc.sysop, sizeof mc.sysop, 0, NULL },
    { "INBOUND", T_STR, G_MAIL, mc.inbound, sizeof mc.inbound, 0, NULL },
    { "UNSECURE", T_STR, G_MAIL, mc.unsecure, sizeof mc.unsecure, 0, NULL },
    { "OUTBOUND", T_STR, G_MAIL, mc.outbound, sizeof mc.outbound, 0, NULL },
    { "PASSWORDS", T_STR, G_MAIL, mc.password_file, sizeof mc.password_file, 0, NULL },
    { "OKFILE", T_STR, G_MAIL, mc.ok_file, sizeof mc.ok_file, 0, NULL },
    { "NODELIST", T_STR, G_MAIL, mc.nodelist, sizeof mc.nodelist, 0, NULL },
    { "IMPORT", T_STR, G_MAIL, mc.importer, sizeof mc.importer, 0, NULL },
    { "EXPORT", T_STR, G_MAIL, mc.exporter, sizeof mc.exporter, 0, NULL },
    { "EDITOR", T_STR, G_MAIL, mc.editor, sizeof mc.editor, 0, NULL },
    { "AFTERMAIL", T_STR, G_MAIL, mc.after_mail, sizeof mc.after_mail, 0, NULL }
};
#define OPTS ((int)(sizeof opts / sizeof opts[0]))

/* Settings that come in numbered rows: KEY1, KEY2 and so on. */
typedef struct {
    const char *key;
    char *at;
    int size, count;
} list_t;

#define LIST(key, field) { key, (char *)cf.field, sizeof cf.field[0], sizeof cf.field / sizeof cf.field[0] }

static const list_t lists[] = {
    LIST("WILD", wild), LIST("WILDDIR", wild_dir), LIST("EMUKBD", emu_kbd), LIST("ASKNAME", ask_name),
    LIST("ASKPASS", ask_pass), LIST("MINI", mini), LIST("LOCK", lock), LIST("COMADDR", com_addr),
    LIST("COSTKEY", cost_keys), LIST("CONVERT", convert)
};
#define LISTS ((int)(sizeof lists / sizeof lists[0]))

typedef struct {
    const char *key;
    int *at, count;
} nums_t;

static const nums_t nums[] = {
    { "PROTOOFF", cf.proto_off, 5 }, { "EMUOPT", cf.emu_opt, 5 }, { "EMUCOLOR", cf.emu_color, 5 },
    { "COMIRQ", cf.com_irq, 4 }
};
#define NUMS ((int)(sizeof nums / sizeof nums[0]))

/* KEYn: 1 when it was one of the numbered settings. */
static int list_set(const char *line, const char *v)
{
    int i, n, len = (int)strcspn(line, "0123456789");
    n = atoi(line + len);
    if (n < 1)
        return 0;
    for (i = 0; i < LISTS; i++)
        if ((int)strlen(lists[i].key) == len && strnicmp(line, lists[i].key, len) == 0) {
            if (n <= lists[i].count)
                copy_field(lists[i].at + (n - 1) * lists[i].size, v, lists[i].size);
            return 1;
        }
    for (i = 0; i < NUMS; i++)
        if ((int)strlen(nums[i].key) == len && strnicmp(line, nums[i].key, len) == 0) {
            if (n <= nums[i].count)
                nums[i].at[n - 1] = atoi(v);
            return 1;
        }
    return 0;
}

static const opt_t *opt_find(const char *key, int group)
{
    int i;
    for (i = 0; i < OPTS; i++)
        if (opts[i].group == group && stricmp(opts[i].key, key) == 0)
            return &opts[i];
    return NULL;
}

static const opt_t *opt_named(const char *key)
{
    int i;
    if (key[1] == ':')          /* h: and m: are settings of the host and of the mailer */
        return opt_find(key + 2, key[0] == 'h' ? G_HOST : G_MAIL);
    for (i = 0; i < OPTS; i++)
        if (strcmp(opts[i].key, key) == 0)
            return &opts[i];
    return NULL;
}

/* A value that makes no sense leaves the setting alone. */
static void opt_set(const opt_t *o, const char *v)
{
    long n;
    if (o->at == cfg_line) {
        if (strlen(v) == 3 && v[0] >= '5' && v[0] <= '8' && strchr("NEOMSneoms", v[1]) != NULL
            && (v[2] == '1' || v[2] == '2'))
            strcpy(cfg_line, v);
        return;
    }
    if (o->type == T_STR || o->type == T_PASS) {
        strncpy((char *)o->at, v, o->lo - 1);
        ((char *)o->at)[o->lo - 1] = 0;
        return;
    }
    if (!isdigit((unsigned char)v[0]))
        return;
    n = atol(v);
    if (n < o->lo || n > (o->type == T_PICK ? o->hi - 1 : o->hi))
        return;
    if (o->type == T_LONG)
        *(long *)o->at = n;
    else
        *(int *)o->at = (int)n;
}

static void opt_raw(const opt_t *o, char *s)
{
    if (o->type == T_STR || o->type == T_PASS)
        strcpy(s, (char *)o->at);
    else if (o->type == T_LONG)
        sprintf(s, "%ld", *(long *)o->at);
    else
        sprintf(s, "%d", *(int *)o->at);
}

/* What a menu shows for a setting. */
static void opt_show(const opt_t *o, char *s)
{
    int n;
    opt_raw(o, s);
    switch (o->type) {
    case T_ONOFF: strcpy(s, *(int *)o->at ? "On" : "Off"); break;
    case T_YESNO: strcpy(s, *(int *)o->at ? "Yes" : "No"); break;
    case T_PICK:  strcpy(s, o->names[*(int *)o->at]); break;
    case T_PASS:
        if (cf.hide_pw) {
            n = (int)strlen(s);
            memset(s, '.', n);
        }
        break;
    }
}

/* ---- the file ---- */

void conf_defaults(void)
{
    static const char *const ext[CONF_EXT][2] = {
        { "Help", "@HELP" }, { "", "" }, { "FmtA", "FORMAT A:" }, { "", "" }, { "", "" }, { "", "" },
        { "", "" }, { "", "" }, { "", "" }, { "", "" }, { "", "DEFRAG" }, { "", "SCANDISK" }
    };
    int i;

    memset(&cf, 0, sizeof cf);
    cf.connect_alarm = cf.save_cfg = cf.save_hist = cf.backup = cf.backup2 = cf.open_log = 1;
    cf.auto_cap = cf.hide_pw = cf.show_ctrl = cf.show_alt = cf.show_cs = 1;
    cf.ctrl_cap = 1;
    cf.left_on = SL_NAME;
    cf.right_on = SR_COST;
    cf.pause_secs = 30;
    cf.pause_char = 13;
    cf.edit_bg = 0xB0;
    cf.menu_bg = 0xB1;
    strcpy(cf.init, "ATZ^M");
    strcpy(cf.prefix, "ATDT");
    strcpy(cf.suffix, "^M");
    strcpy(cf.connect, "CONNECT");
    strcpy(cf.no_connect, "BUSY,NO CARRIER,NO DIAL");
    strcpy(cf.hang_str, "^M~~~+++~~~ATH0^M");
    strcpy(cf.cancel, "^M~^M~");
    strcpy(cf.answer, "~ATA^M");
    cf.hang_time = 100;
    cf.dial_time = 45;
    cf.redial_delay = 2;
    cf.redial_pause = 60;
    strcpy(cf.capture_file, "CAPTURE.TXT");
    strcpy(cf.log_file, "USAGE.LOG");
    strcpy(cf.paths[0], ".");
    cf.crc32 = cf.recovery = cf.auto_upload = 1;
    strcpy(cf.user[1], "Guest");
    cf.calc_costs = 1;
    strcpy(cf.cost_file, "TERMINAT.CST");
    strcpy(cf.currency, "$");
    cf.scroll_text = cf.open_scr = cf.close_scr = cf.ask_phone = cf.auto_untag = cf.save_sb = cf.save_tags = 1;
    cf.enh_kbd = cf.flush_cache = cf.import_desc = cf.info_bright = cf.shell_info = cf.tag_adv = 1;
    cf.xfer_info = cf.xfer_slice = cf.chat_wrap = cf.altk_info = 1;
    cf.swap_method = 1;
    cf.release_buf = 1;
    cf.warn_days = 30;
    cf.sb_kb = 64;
    cf.tag_char = 0xFE;
    cf.online_warn = 15;
    cf.note_time = 30;
    cf.log_kb = 64;
    strcpy(cf.audio, "00:00-00:00");
    strcpy(cf.separators, ".,-:");
    strcpy(cf.ring, "RING");
    strcpy(cf.ok_str, "OK");
    strcpy(cf.intl, "00");
    strcpy(cf.book_file, "RETERM.FON");
    strcpy(cf.line_cmd, "");
    strcpy(cf.viewer, "@LIST");
    strcpy(cf.swap_file, "RETERM.SWP");
    strcpy(cf.list_dir, "FILELIST");
    cf.increase = 1;
    cf.hang_after = 10;
    strcpy(cf.zsig, "**^X");
    cf.asc_abort = 24;
    cf.asc_echo = cf.asc_blank = 1;
    for (i = 0; i < 5; i++) {
        cf.emu_opt[i] = EO_DEFAULT;
        cf.emu_color[i] = 7;
    }
    cf.auto_door = 1;
    strcpy(cf.print_file, "PRN");
    cf.script_delay = 50;
    cf.login_timeout = 90;
    login_defaults();
    cf.info_time = 10;
    cf.lock_port = cf.check_date = 1;
    for (i = 0; i < 4; i++) {
        static const char *const addr[4] = { "3F8", "2F8", "3E8", "2E8" };
        strcpy(cf.com_addr[i], addr[i]);
        cf.com_irq[i] = i & 1 ? 3 : 4;
    }
    cf.fax_port = 1;
    cf.cost_rate2 = 1000;
    strcpy(cf.currency2, "$");
    cf.cost_connect = cf.cost_after = cf.cost_point = cf.cost_fax = 1;
    strcpy(cf.fax_id, "RETERM");
    strcpy(cf.fax_in, "FAX\\IN");
    strcpy(cf.fax_out, "FAX\\OUT");
    strcpy(cf.fax_print, "PRN");
    for (i = 0; i < CONF_EXT; i++) {
        strcpy(cf.ext_name[i], ext[i][0]);
        strcpy(cf.ext_cmd[i], ext[i][1]);
    }
}

static void set_str(char *d, const char *s, unsigned n)
{
    strncpy(d, s, n - 1);
    d[n - 1] = 0;
}

int conf_load(void)
{
    char line[120], *v;
    const opt_t *o;
    int n;
    FILE *f = sec_open(CFG_FILE);

    if (f == NULL)
        return 0;
    while (sec_gets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '%' || (v = strchr(line, '=')) == NULL)
            continue;
        *v++ = 0;
        if (sscanf(line, "USER%d", &n) == 1 && n >= 1 && n <= CONF_USERS)
            set_str(cf.user[n - 1], v, sizeof cf.user[0]);
        else if (sscanf(line, "PASS%d", &n) == 1 && n >= 1 && n <= CONF_USERS)
            set_str(cf.pass[n - 1], v, sizeof cf.pass[0]);
        else if (sscanf(line, "KEYNAME%d", &n) == 1 && n >= 1 && n <= CONF_EXT)
            set_str(cf.ext_name[n - 1], v, sizeof cf.ext_name[0]);
        else if (sscanf(line, "KEYRUN%d", &n) == 1 && n >= 1 && n <= CONF_EXT)
            set_str(cf.ext_cmd[n - 1], v, sizeof cf.ext_cmd[0]);
        else if (sscanf(line, "COLOR%d", &n) == 1 && n >= 1 && n <= UI_COLORS)
            ui_col[n - 1] = (unsigned char)atoi(v);
        else if ((o = opt_find(line, G_CFG)) != NULL)
            opt_set(o, v);
        else
            list_set(line, v);
    }
    fclose(f);
    proto_load();
    return 1;
}

/* NAME.CFG becomes NAME.ext1, and the previous ext1 becomes ext2. */
void conf_backup(const char *file, const char *ext1, const char *ext2)
{
    char one[14], two[14];
    int n = (int)(strchr(file, '.') - file);
    if (!cf.backup)
        return;
    sprintf(one, "%.*s.%s", n, file, ext1);
    sprintf(two, "%.*s.%s", n, file, ext2);
    if (cf.backup2) {
        remove(two);
        rename(one, two);
    } else {
        remove(one);
    }
    rename(file, one);
}

int conf_save(void)
{
    char v[100];
    int i, j;
    FILE *f;

    conf_backup(CFG_FILE, "CBK", "2CB");
    f = sec_create(CFG_FILE);
    if (f == NULL)
        return -1;
    for (i = 0; i < OPTS; i++)
        if (opts[i].group == G_CFG) {
            opt_raw(&opts[i], v);
            sec_printf(f, "%s=%s\n", opts[i].key, v);
        }
    for (i = 0; i < CONF_USERS; i++)
        if (cf.user[i][0] || cf.pass[i][0])
            sec_printf(f, "USER%d=%s\nPASS%d=%s\n", i + 1, cf.user[i], i + 1, cf.pass[i]);
    for (i = 0; i < CONF_EXT; i++)
        sec_printf(f, "KEYNAME%d=%s\nKEYRUN%d=%s\n", i + 1, cf.ext_name[i], i + 1, cf.ext_cmd[i]);
    for (i = 0; i < UI_COLORS; i++)
        sec_printf(f, "COLOR%d=%d\n", i + 1, ui_col[i]);
    for (i = 0; i < LISTS; i++)
        for (j = 0; j < lists[i].count; j++)
            sec_printf(f, "%s%d=%s\n", lists[i].key, j + 1, lists[i].at + j * lists[i].size);
    for (i = 0; i < NUMS; i++)
        for (j = 0; j < nums[i].count; j++)
            sec_printf(f, "%s%d=%d\n", nums[i].key, j + 1, nums[i].at[j]);
    if (fclose(f) != 0)
        return -1;
    disk_flush();
    return 0;
}

void conf_changed(void)
{
    if (cf.save_cfg && conf_save() != 0)
        note("Could not write RETERM.CFG");
}

/* The host and mail files are hand-edited text: only the lines that hold a
 * setting shown in a menu are replaced, and everything else stays as it was. */
static void save_group(const char *file, int group)
{
    static unsigned char done[OPTS];
    char line[120], word[20], v[100];
    int i;
    FILE *in = fopen(file, "r"), *out = fopen("RETERM.$$$", "w");

    if (out == NULL) {
        if (in != NULL)
            fclose(in);
        note("Could not save the settings");
        return;
    }
    memset(done, 0, sizeof done);
    while (in != NULL && fgets(line, sizeof line, in) != NULL) {
        word[0] = 0;
        sscanf(line, "%19s", word);
        for (i = 0; i < OPTS; i++)
            if (opts[i].group == group && stricmp(opts[i].key, word) == 0)
                break;
        if (i == OPTS) {
            fputs(line, out);
        } else if (!done[i]) {
            done[i] = 1;
            opt_raw(&opts[i], v);
            fprintf(out, "%s %s\n", opts[i].key, v);
        }
    }
    for (i = 0; i < OPTS; i++)
        if (opts[i].group == group && !done[i]) {
            opt_raw(&opts[i], v);
            if (v[0])
                fprintf(out, "%s %s\n", opts[i].key, v);
        }
    if (in != NULL)
        fclose(in);
    if (fclose(out) != 0) {
        remove("RETERM.$$$");
        note("Could not save the settings");
        return;
    }
    remove(file);
    rename("RETERM.$$$", file);
}

/* Opens a text file in the editor, at a line when the editor can do that. */
void conf_edit_file(const char *file, int line)
{
    char cmd[128], at[20], n[8];
    const char *p = cf.line_cmd;
    int o = 0;

    if (line > 0)
        while (*p && o < 10)
            if (strnicmp(p, "@LINE", 5) == 0) {
                sprintf(n, "%d", line);
                strcpy(at + o, n);
                o += (int)strlen(n);
                p += 5;
            } else {
                at[o++] = *p++;
            }
    at[o] = 0;
    sprintf(cmd, "%.40s %.60s %s", conf_editor(), file, at);
    dos_run(cmd, 0);
}

const char *conf_editor(void)
{
    const char *e = getenv("EDITOR");
    if (cf.editor[0])
        return cf.editor;
    return e != NULL ? e : "EDIT";
}

/* ---- menus ---- */

typedef struct {
    const char *label;          /* '~' stands before a chosen hot key */
    const char *key;            /* the setting, or NULL */
    const char *key2;           /* a second setting on the same row */
    const char *format;         /* how to show them; NULL for the value alone */
    void (*run)(void);          /* what Return does instead of editing */
    const char *help;           /* bottom line */
} row_t;

typedef struct {
    int x, y, w, split;         /* split 0: a plain list */
    const char *title;
    const row_t *rows;
    int n;
} menu_t;

#define OFF 0x08                /* functions RETERM does not have */

void help_line(const char *s)
{
    vfill(0, 24, COLS, 1, ' ', 7);
    vstr(0, 24, s, 7);
}

cell_t far *push_screen(void)
{
    cell_t far *p = (cell_t far *)_fmalloc(MENU_BYTES);
    ui_opening = 1;
    if (p != NULL)
        _fmemcpy(p, vid, MENU_BYTES);
    return p;
}

void pop_screen(cell_t far *p)
{
    if (p != NULL) {
        _fmemcpy(vid, p, MENU_BYTES);
        _ffree(p);
    }
}

/* Gives each row its key: the marked letter, or the first letter still free. */
static void hot_keys(const row_t *rows, int n, char *keys, char *places)
{
    int i, at, c;
    const char *p;
    char used[128];
    memset(used, 0, sizeof used);
    for (i = 0; i < n; i++) {
        keys[i] = places[i] = 0;
        if ((p = strchr(rows[i].label, '~')) != NULL) {
            keys[i] = (char)toupper(p[1]);
            places[i] = (char)(p - rows[i].label);
            used[keys[i]] = 1;
        }
    }
    for (i = 0; i < n; i++) {
        if (keys[i])
            continue;
        for (at = 0; rows[i].label[at]; at++) {
            c = toupper((unsigned char)rows[i].label[at]);
            if (c < 128 && isalnum(c) && !used[c]) {
                used[c] = 1;
                keys[i] = (char)c;
                places[i] = (char)at;
                break;
            }
        }
    }
}

static int row_built(const row_t *r)
{
    return r->key != NULL || r->run != NULL;
}

static void row_value(const row_t *r, char *out)
{
    char a[100], b[100];
    out[0] = 0;
    if (r->key == NULL)
        return;
    opt_show(opt_named(r->key), a);
    b[0] = 0;
    if (r->key2 != NULL)
        opt_show(opt_named(r->key2), b);
    sprintf(out, r->format != NULL ? r->format : "%s", a, b);
}

static void menu_draw(const menu_t *m, int cur, const char *places)
{
    int i, y, bar = m->split ? m->split - 1 : m->w - 2, room = m->w - m->split - 3;
    char s[210];
    const char *p;

    vframe(m->x, m->y, m->w, m->n + 2, NULL, m->title);
    vshadow(m->x, m->y, m->w, m->n + 2);
    if (m->split) {
        if (m->split < m->w - (int)strlen(m->title) - 5)    /* else the title is there */
            vput(m->x + m->split, m->y, 0xD1, A_FRAME);
        vput(m->x + m->split, m->y + m->n + 1, 0xCF, A_FRAME);
    }
    for (i = 0; i < m->n; i++) {
        int x = m->x + 2, at = 0;
        unsigned char a = i == cur ? A_BAR : (unsigned char)(row_built(&m->rows[i]) ? A_BOX : OFF);
        y = m->y + 1 + i;
        vfill(m->x + 1, y, bar, 1, ' ', a);
        for (p = m->rows[i].label; *p; p++) {
            if (*p == '~')
                continue;
            vput(x++, y, (unsigned char)*p, at == places[i] && i != cur && a != OFF ? A_HEAD : a);
            at++;
        }
        if (m->split) {
            vput(m->x + m->split, y, 0xB3, A_FRAME);
            row_value(&m->rows[i], s);
            s[room] = 0;
            vstr(m->x + m->split + 2, y, s, A_HOT);
        }
    }
}

static void edit_opt(const char *key, int x, int y, int w)
{
    const opt_t *o = opt_named(key);
    char s[100];
    int size;

    if (o->type == T_ONOFF || o->type == T_YESNO) {
        *(int *)o->at = !*(int *)o->at;
        return;
    }
    if (o->type == T_PICK) {
        *(int *)o->at = (int)((*(int *)o->at + 1) % o->hi);
        return;
    }
    opt_raw(o, s);
    size = o->type == T_STR || o->type == T_PASS ? o->lo : 8;
    ui_hide = o->type == T_PASS && cf.hide_pw;
    if (edit_field(x, y, size + 1 < w ? size + 1 : w, s, size) == K_ENTER)
        opt_set(o, s);
    ui_hide = 0;
}

/* Runs a menu until Esc. */
static void menu_run(const menu_t *m)
{
    static int depth;
    char keys[25], places[25];
    int cur = 0, i, c;
    unsigned k;
    cell_t far *under = push_screen();

    depth++;
    hot_keys(m->rows, m->n, keys, places);
    for (;;) {
        const row_t *r;
        menu_draw(m, cur, places);
        help_line(m->rows[cur].help);
        ui_row(m->x + 1, m->y + 1 + cur);
        k = getkey();
        c = toupper(k & 0xFF);
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = (cur + m->n - 1) % m->n;
        else if (k == K_DOWN)
            cur = (cur + 1) % m->n;
        else if (k == K_HOME || k == K_PGUP)
            cur = 0;
        else if (k == K_END || k == K_PGDN)
            cur = m->n - 1;
        else if (k != K_ENTER) {
            for (i = 0; i < m->n && c; i++)
                if (keys[i] == c)
                    break;
            if (!c || i == m->n)
                continue;
            cur = i;
            k = K_ENTER;
            menu_draw(m, cur, places);
        }
        if (k != K_ENTER)
            continue;
        r = &m->rows[cur];
        if (!row_built(r)) {
            help_line("RETERM does not have this function");
            getkey();
        } else if (r->run != NULL) {
            cell_t far *under = push_screen();      /* a panel may leave its shape behind */
            { void (*idle)(void) = ui_idle; ui_idle = NULL; r->run(); ui_idle = idle; }
            pop_screen(under);
        } else {
            int x = m->x + m->split + 2, y = m->y + 1 + cur, w = m->w - m->split - 3;
            edit_opt(r->key, x, y, w);
            if (r->key2 != NULL) {
                vfill(x, y, w, 1, ' ', A_BOX);
                edit_opt(r->key2, x, y, w);
            }
        }
    }
    depth--;
    pop_screen(under);
}

#define MENU(name, x, y, w, split, title, rows) \
    static const menu_t name = { x, y, w, split, title, rows, sizeof rows / sizeof rows[0] }
#define GREY(label, help) { label, NULL, NULL, NULL, NULL, help }
#define ROW(label, key, help) { label, key, NULL, NULL, NULL, help }
#define RUN(label, fn, help) { label, NULL, NULL, NULL, fn, help }

/* ---- colours ---- */

static void colours(void)
{
    static const char *const names[UI_COLORS] = {
        "Status line", "Status line, keys", "Window text", "Window frame", "Window title", "Hot keys, headings",
        "Values", "Menu bar", "Input fields", "Shadows"
    };
    unsigned char old[UI_COLORS];
    int cur = 0, i;
    unsigned k;
    char s[30];
    cell_t far *under = push_screen();

    memcpy(old, ui_col, sizeof old);
    help_line("Left/Right text colour  PgUp/PgDn background  R Reset  Return keeps  Esc cancels");
    for (;;) {
        vframe(20, 5, 42, UI_COLORS + 2, NULL, "Colors");
        vshadow(20, 5, 42, UI_COLORS + 2);
        for (i = 0; i < UI_COLORS; i++) {
            vfill(21, 6 + i, 24, 1, ' ', i == cur ? A_BAR : A_BOX);
            vstr(22, 6 + i, names[i], i == cur ? A_BAR : A_BOX);
            sprintf(s, " Sample %02X ", ui_col[i]);
            vstr(47, 6 + i, s, ui_col[i]);
        }
        k = getkey();
        if (k == K_ESC) {
            memcpy(ui_col, old, sizeof old);
            break;
        }
        if (k == K_ENTER)
            break;
        i = ui_col[cur];
        if (k == K_UP)
            cur = (cur + UI_COLORS - 1) % UI_COLORS;
        else if (k == K_DOWN)
            cur = (cur + 1) % UI_COLORS;
        else if (k == K_RIGHT)
            ui_col[cur] = (unsigned char)((i & 0xF0) | ((i + 1) & 0x0F));
        else if (k == K_LEFT)
            ui_col[cur] = (unsigned char)((i & 0xF0) | ((i - 1) & 0x0F));
        else if (k == K_PGUP)
            ui_col[cur] = (unsigned char)((i & 0x0F) | ((i + 0x10) & 0x70));
        else if (k == K_PGDN)
            ui_col[cur] = (unsigned char)((i & 0x0F) | ((i - 0x10) & 0x70));
        else if (toupper(k & 0xFF) == 'R')
            memcpy(ui_col, ui_col_default, sizeof old);
    }
    pop_screen(under);
}

/* ---- Toggles: three columns of names and values ---- */

typedef struct {
    const char *label, *key, *help;
} toggle_t;

#define TOG_ROWS 22

static const toggle_t toggles[3][TOG_ROWS] = {
    { { "Blind support", "BLIND", "Keep the cursor on the menu bar and beep at each window" },
      { "Deaf support", "SOUND_DEAF", "Flash the screen when a sound is due" },
      { "Blind transfer", "BLIND_XFER", "A small transfer window in the top left corner" },
      { "Sound", "SOUND", "All beeps and alarms" },
      { "Connect alarm", "CONNECT_ALARM", "Sound an alarm when the modem connects" },
      { "Transfer then beep", "TRANSFER_BEEP", "Beep after a transfer until a key is pressed, for one minute at most" },
      { "Key click", "KEY_CLICK", "Click at every key" },
      { "Show ScrollText", "SCROLL_TEXT", "A moving line of text on the configuration screen" }, { "Opening screen", "OPEN_SCR", "Show the title for a moment at startup" }, { "Closing screen", "CLOSE_SCR", "Say goodbye when RETERM ends" }, { "Ask start device", "ASK_DEV", "Choose the COM port at startup" },
      { "Start in phone", "START_PHONE", "Open the phonebook at startup" },
      { "Start in top", "START_TOP", "Open the phonebook on its first entry" }, { "Ask phone", "ASK_PHONE", "Ask whether a phonebook you change to becomes the default" }, { "Phonebook after", "PHONE_AFTER", "Open the phonebook when a call ends" },
      { "Jump back to phone", "JUMP_BACK", "Return to the phonebook instead of redialing a busy system" },
      { "Dialer auto untag", "AUTO_UNTAG", "When connected, untag systems whose names start the same" }, { "Quick dialing bar", "QUICK_BAR", "Dial with a small bar instead of the full window" },
      { "Return aborts", "RETURN_ABORTS", "While dialing, Return drops the line instead of Esc" },
      { "Show big CONNECT", "BIG_CONNECT", "Fill the screen for a moment when connected" },
      { "Numlock carrier", "NUMLOCK", "Num Lock follows the connection" },
      { "Private dialing", "PRIVATE_DIAL", "Hide the number that is dialed" } },
    { { "Auto save config", "AUTO_SAVE", "Write RETERM.CFG whenever a setting changes" },
      { "Auto save history", "SAVE_HISTORY", "Keep the Alt-F9 history strings between sessions" },
      { "Auto update baud", "AUTO_BAUD", "Remember the speed of the last connection in the phonebook" },
      { "Backup cfg/phone", "BACKUP", "Keep the previous configuration and phonebook" },
      { "Second backup", "BACKUP2", "Keep the one before that as well" },
      { "Save before dial", "SAVE_BEFORE", "Write the phonebook before each call" },
      { "Save scrollback", "SAVE_SB", "Keep the scrollback buffer for the next session" }, { "Save tagfile", "SAVE_TAGS", "Keep tagged files and phonebook tags for the next session" },
      { "Open logfile", "OPEN_LOG", "Start with the usage log on" },
      { "", NULL, "" },
      { "Auto-open capture", "AUTO_CAPTURE", "Open the capture file named in the phonebook entry when connected" },
      { "Overwrite capture", "OVERWRITE_CAPTURE", "Start each capture file afresh instead of adding to it" },
      { "Append capture", "APP_CAP", "Add to a capture file that opens by itself, even with Overwrite on" },
      { "Ctrl in capture", "CTRL_CAPTURE", "Keep control codes in capture files" },
      { "Capture keystroke", "KEYS_CAPTURE", "Record the keys pressed as well" },
      { "Special capture", "SPECIAL_CAPTURE", "Record keys as [A,65]" },
      { "", NULL, "" },
      { "Hide passwords", "HIDE_PASSWORDS", "Show passwords as dots" },
      { "Password checking", "PW_CHECK", "Warn about passwords that are easy to guess" }, { "Crypt cfg/fon", "CRYPT", "Scramble the configuration and the phonebooks" },
      { "Ask at Alt-X", "ASK_EXIT", "Ask before leaving RETERM" },
      { "Ask at Alt-H", "ASK_HANGUP", "Ask before hanging up" } },
    { { "Show when Ctrl", "SHOW_CTRL", "Show the Ctrl function keys while Ctrl is held" },
      { "Show when Alt", "SHOW_ALT", "Show the Alt function keys while Alt is held" },
      { "Show when Ctrl+Sh", "SHOW_CTRLSHIFT", "Show the external programs while Ctrl and Shift are held" },
      { "Baud in status", "BAUD_STATUS", "Show the connection speed on the status line" }, { "", NULL, "" }, { "Mouse", "MOUSE", "Use the mouse in menus: left is Return, right is Esc" }, { "Enhanced keyboard", "ENH_KBD", "Read F11 and F12" },
      { "", NULL, "" }, { "", NULL, "" }, { "Flush Cache", "FLUSH_CACHE", "Write disk caches out after saving settings" }, { "Import descript.", "IMPORT_DESC", "Put descriptions of uploaded files into the Alt-F9 strings" }, { "RegInfo bright", "INFO_BRIGHT", "Bright panels on the configuration screen" },
      { "Select Sort", "SORT_NEW", "List the newest files first instead of by name" }, { "Shell information", "SHELL_INFO", "Say how to come back when leaving for DOS" }, { "Tag advance", "TAG_ADV", "Move down after tagging" }, { "Transfer info", "XFER_INFO", "Show the bar and the numbers during a transfer" }, { "Transfer slice", "XFER_SLICE", "Give time to other programs during a transfer" },
      { "Wrap word in chat", "CHAT_WRAP", "Move a word that does not fit to the next line in chat" }, { "EMSI debug info", "EMSI_DEBUG", "Record mail handshakes in EMSI.TXT" }, { "Alt-K infoscreen", "ALTK_INFO", "Explain Alt-K the first time it is used" }, { "", NULL, "" },
      { "Reset toggles", "", "Set every toggle on this screen back to its default" } }
};

static void toggles_reset(void)
{
    conf_t *keep = (conf_t *)malloc(sizeof cf);
    int c, r, now[3][TOG_ROWS];
    if (keep == NULL)
        return;
    *keep = cf;
    conf_defaults();
    sound_on = 1;
    for (c = 0; c < 3; c++)
        for (r = 0; r < TOG_ROWS; r++)
            if (toggles[c][r].key != NULL && toggles[c][r].key[0])
                now[c][r] = *(int *)opt_named(toggles[c][r].key)->at;
    cf = *keep;
    for (c = 0; c < 3; c++)
        for (r = 0; r < TOG_ROWS; r++)
            if (toggles[c][r].key != NULL && toggles[c][r].key[0])
                *(int *)opt_named(toggles[c][r].key)->at = now[c][r];
    free(keep);
}

static void toggles_menu(void)
{
    static const int left[3] = { 1, 28, 54 }, width[3] = { 20, 19, 19 }, val[3] = { 23, 49, 75 };
    static const int bars[5] = { 21, 27, 47, 53, 73 };
    int c = 0, r = 0, i, j, on;
    unsigned k;
    cell_t far *under = push_screen();

    for (;;) {
        const toggle_t *t;
        vframe(0, 0, COLS, 24, NULL, NULL);
        for (i = 0; i < 5; i++) {
            vput(bars[i], 0, 0xD1, A_FRAME);
            vput(bars[i], 23, 0xCF, A_FRAME);
            for (j = 1; j < 23; j++)
                vput(bars[i], j, 0xB3, A_FRAME);
        }
        vput(61, 0, 0xB5, A_FRAME);
        vstr(62, 0, " Toggles ", A_TITLE);
        vput(71, 0, 0xC6, A_FRAME);
        for (i = 0; i < 3; i++)
            for (j = 0; j < TOG_ROWS; j++) {
                unsigned char a = i == c && j == r ? A_BAR : (unsigned char)(toggles[i][j].key ? A_BOX : OFF);
                t = &toggles[i][j];
                vfill(left[i], 1 + j, width[i], 1, ' ', a);
                vstr(left[i] + 1, 1 + j, t->label, a);
                if (t->key != NULL && t->key[0]) {
                    on = *(int *)opt_named(t->key)->at;
                    vstr(val[i], 1 + j, on ? "On " : "Off", A_HOT);
                }
            }
        t = &toggles[c][r];
        help_line(t->help);
        ui_row(left[c], 1 + r);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP)
            do {
                r = (r + TOG_ROWS - 1) % TOG_ROWS;
            } while (toggles[c][r].label[0] == 0);
        else if (k == K_DOWN)
            do {
                r = (r + 1) % TOG_ROWS;
            } while (toggles[c][r].label[0] == 0);
        else if (k == K_LEFT || k == K_RIGHT) {
            c = (c + (k == K_LEFT ? 2 : 1)) % 3;
            while (toggles[c][r].label[0] == 0)
                r = (r + 1) % TOG_ROWS;
        } else if ((k == K_ENTER || (k & 0xFF) == ' ') && t->key != NULL) {
            if (t->key[0]) {
                int *at = (int *)opt_named(t->key)->at;
                *at = !*at;
            } else {
                toggles_reset();
            }
        }
    }
    pop_screen(under);
}

/* ---- external programs ---- */

static void externals(void)
{
    int cur = 0, i;
    unsigned k;
    char s[60];
    cell_t far *under = push_screen();

    for (;;) {
        vframe(1, 1, 77, 21, NULL, "External support");
        vshadow(1, 1, 77, 21);
        for (i = 0; i < CONF_EXT; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            vfill(2, 3 + i, 75, 1, ' ', a);
            sprintf(s, "F%d", i + 1);
            vstr(4, 3 + i, s, a);
            vstr(10, 3 + i, cf.ext_name[i], i == cur ? a : A_HOT);
            vstr(16, 3 + i, cf.ext_cmd[i], i == cur ? a : A_HOT);
        }
        vhot(4, 16, "~!P~=COM1-4 ~!C~=COM0-3 ~!0~=DownPath ~!B~=Baud ~!L~=Link", A_BOX, A_HEAD);
        vhot(4, 17, "~!I~=Irq ~!A~=Addr ~!W~=Wait ~!Q~=Ask", A_BOX, A_HEAD);
        vhot(4, 18, "~@HELP~ for online help", A_BOX, A_HEAD);
        help_line("Program run by Ctrl-Shift and this key; the first field is for the status line");
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = (cur + CONF_EXT - 1) % CONF_EXT;
        else if (k == K_DOWN)
            cur = (cur + 1) % CONF_EXT;
        else if (k == K_ENTER) {
            vfill(2, 3 + cur, 75, 1, ' ', A_BOX);
            vstr(16, 3 + cur, cf.ext_cmd[cur], A_HOT);
            strcpy(s, cf.ext_name[cur]);
            if (edit_field(10, 3 + cur, 5, s, sizeof cf.ext_name[0]) == K_ESC)
                continue;
            strcpy(cf.ext_name[cur], s);
            strcpy(s, cf.ext_cmd[cur]);
            if (edit_field(16, 3 + cur, 52, s, sizeof cf.ext_cmd[0]) != K_ESC)
                strcpy(cf.ext_cmd[cur], s);
        }
    }
    pop_screen(under);
}

/* ---- download paths, also Alt-R ---- */

int dl_path_menu(void)
{
    int cur = 1, i, c, chosen = -1;
    unsigned k;
    char s[4];
    cell_t far *under = push_screen();

    for (;;) {
        vframe(21, 7, 57, 11, NULL, "Download paths");
        vshadow(21, 7, 57, 11);
        vput(25, 7, 0xD1, A_FRAME);
        vput(25, 17, 0xCF, A_FRAME);
        vput(67, 17, 0xB5, A_FRAME);
        vstr(68, 17, " E Edit ", A_TITLE);
        vput(76, 17, 0xC6, A_FRAME);
        for (i = 0; i <= CONF_PATHS; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            sprintf(s, i ? " %d " : " W ", i);
            vstr(22, 8 + i, s, a);
            vput(25, 8 + i, 0xB3, A_FRAME);
            vstr(27, 8 + i, i ? cf.paths[i - 1] : cf.use_wild ? "Use wildcards: Yes" : "Use wildcards: No", A_HOT);
        }
        help_line("Return or 1-8 uses a path  E edits it  W by the kind of file  Esc leaves it");
        k = getkey();
        c = toupper(k & 0xFF);
        if (k == K_ESC)
            break;
        if (k == K_UP)
            cur = cur > 1 ? cur - 1 : CONF_PATHS;
        else if (k == K_DOWN)
            cur = cur % CONF_PATHS + 1;
        else if (c >= '1' && c <= '8') {
            chosen = c - '1';
            if (cf.paths[chosen][0])
                break;
            cur = chosen + 1;
        } else if (c == 'W') {
            ed_wilds();
        } else if (c == 'E' || (k == K_ENTER && !cf.paths[cur - 1][0])) {
            char t[60];
            strcpy(t, cf.paths[cur - 1]);
            if (edit_field(27, 7 + cur, 50, t, 49) == K_ENTER)
                strcpy(cf.paths[cur - 1], t);
        } else if (k == K_ENTER) {
            chosen = cur - 1;
            break;
        }
    }
    pop_screen(under);
    return chosen >= 0 && cf.paths[chosen][0] ? chosen : -1;
}

static void dl_paths_edit(void)
{
    dl_path_menu();
}

/* ---- users ---- */

#define REST 7

static const row_t security_rows[] = {
    RUN("Passwords", ed_locks, "For Alt-O, the phonebook, the point system and more"),
    ROW("Encrypt logfile", "CRYPT_LOG", "Scramble new lines of the usage log"),
    ROW("Prevent shells", "NO_SHELL", "No DOS shell, and no programs from Ctrl-Shift keys"),
    GREY("Network lock", "RETERM is for one computer")
};
MENU(security_menu, 20, 14, 45, 19, "Security", security_rows);
static void security_page(void)
{
    if (lock_ok(LOCK_MENU))
        menu_run(&security_menu);
}

static void users_menu(void)
{
    static const row_t rest[] = {
        ROW("IEMSI", "IEMSI", "Answer an IEMSI login from the remote system"),
        ROW("Location", "LOCATION", "Your location, sent with an IEMSI login"),
        ROW("Phone #", "PHONE", "Your phone number, sent with an IEMSI login"),
        ROW("Birthday", "BIRTHDAY", "Your date of birth, sent with an IEMSI login"),
        { "Info time", "INFO_TIME", NULL, "%s    1/10 seconds", NULL, "How long the window about an IEMSI system stays; Alt-F4 brings it back" },
        ROW("Prg. Pwd", "PRG_PW", "Password that RETERM asks for at startup"),
        RUN("Security", security_page, "Passwords for parts of RETERM")
    };
    int cur = 0, i, y;
    unsigned k;
    char s[60];
    cell_t far *under = push_screen();

    for (;;) {
        vframe(0, 0, COLS, 23, NULL, "Users/IEMSI");
        vput(12, 0, 0xD1, A_FRAME);
        vput(12, 22, 0xCF, A_FRAME);
        for (i = 1; i < 22; i++)
            vput(12, i, 0xB3, A_FRAME);
        for (i = 0; i < CONF_USERS + REST; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            y = i < CONF_USERS ? 1 + i : 2 + i;
            vfill(1, y, 11, 1, ' ', a);
            if (i < CONF_USERS) {
                sprintf(s, "User %2d", i + 1);
                vstr(2, y, s, a);
                if (i == cf.active_user)
                    vput(13, y, 0xFE, A_HOT);
                vstr(15, y, cf.user[i], A_HOT);
            } else {
                vstr(2, y, rest[i - CONF_USERS].label, a);
                row_value(&rest[i - CONF_USERS], s);
                vstr(15, y, s, A_HOT);
            }
        }
        vstr(15, 21, "\xFE Active user", A_BOX);
        help_line(cur < CONF_USERS ? "Return changes the name and password, Space selects the active user"
                                   : rest[cur - CONF_USERS].help);
        k = getkey();
        if (k == K_ESC)
            break;
        y = cur < CONF_USERS ? 1 + cur : 2 + cur;
        if (k == K_UP)
            cur = (cur + CONF_USERS + REST - 1) % (CONF_USERS + REST);
        else if (k == K_DOWN)
            cur = (cur + 1) % (CONF_USERS + REST);
        else if ((k & 0xFF) == ' ' && cur < CONF_USERS)
            cf.active_user = cur;
        else if (k == K_ENTER && cur >= CONF_USERS && rest[cur - CONF_USERS].run != NULL)
            rest[cur - CONF_USERS].run();
        else if (k == K_ENTER && cur >= CONF_USERS)
            edit_opt(rest[cur - CONF_USERS].key, 15, y, 60);
        else if (k == K_ENTER) {
            strcpy(s, cf.user[cur]);
            if (edit_field(15, y, 32, s, sizeof cf.user[0]) != K_ENTER)
                continue;
            strcpy(cf.user[cur], s);
            strcpy(s, cf.pass[cur]);
            vfill(14, y, 60, 1, ' ', A_BOX);
            vstr(15, y, "Password", A_BOX);
            ui_hide = cf.hide_pw;
            if (edit_field(25, y, 22, s, sizeof cf.pass[0]) == K_ENTER)
                strcpy(cf.pass[cur], s);
            ui_hide = 0;
        }
    }
    pop_screen(under);
}

/* ---- communications ---- */

#define DEV_ROWS 15     /* 4 ports, 5 kinds RETERM lacks, 2 without text, 4 commands */

static void devices(void)
{
    unsigned base[4];
    static const char *const other[DEV_ROWS - 4] = {
#ifdef RETERM_WIN
        "Telnet modem",
#else
        "ISDN CAPI 1.1",
#endif
        "ISDN-device (cFos)", "Fossil", "Interrupt 14h", "Fax device", "", "",
        "Configure comports", "Check IRQ", "Set default values", "Auto installation"
    };
    enum { DEV_CFOS = 5, DEV_FOSSIL, DEV_INT14, DEV_FAX, DEV_CONFIG = 11, DEV_IRQ, DEV_DEFAULTS, DEV_FIND };
    int cur = 0, i, reopen = 0;
    unsigned k;
    char s[80];
    cell_t far *under = push_screen(), *under2;

    for (i = 0; i < PORT_MENU; i++)
        if (PORT_AT(i) == cfg_port)
            cur = i;
    for (;;) {
        uart_table(cf.com_addr[0], sizeof cf.com_addr[0], cf.com_irq, base);
        vframe(1, 3, 77, 19, NULL, "Communications setup");
        vshadow(1, 3, 77, 19);
        for (i = 4; i < 21; i++)
            vput(24, i, 0xB3, A_FRAME);
        vput(24, 3, 0xD1, A_FRAME);
        vput(24, 21, 0xCF, A_FRAME);
        for (i = 5; i <= 16; i += 11) {
            vfill(2, i, 75, 1, 0xC4, A_FRAME);
            vput(1, i, 0xC3, A_FRAME);
            vput(24, i, 0xC5, A_FRAME);
            vput(77, i, 0xB4, A_FRAME);
        }
        vstr(3, 4, "Device name", A_BOX);
        vstr(26, 4, "Device       Port  Baud  Com  Address  IRQ  Vector", A_BOX);
        for (i = 0; i < 4; i++) {
            unsigned char a = i == cur ? A_BAR : A_BOX;
            int port = COM_SLOT(i);
#ifndef RETERM_WIN
            unsigned b = *(unsigned far *)MK_FP(0x40, i * 2);
#endif
            sprintf(s, "%cAsync Modem COM%d %-4s", port == cfg_port && cf.driver == DRV_UART ? 0xFE : ' ', port, cfg_line);
            vstr(2, 6 + i, s, a);
#ifdef RETERM_WIN
            sprintf(s, "%-14s%-3d%6ld  %s  Windows driver", port == cfg_port && uart_is_open() && !uart_net() ? "Open"
                    : uart_probe(port) ? "Serial port" : "Not found", port, cfg_baud, cfg_line);
#else
            if (i + 1 == cfg_port && uart_is_open())
                strcpy(s, uart_has_fifo() ? "16550A FIFO" : "8250/16450");
            else
                strcpy(s, b == base[i] ? "UART" : "No UART");
            sprintf(s + strlen(s), "%*s%d %6ld  %s  $%04X     %d    $%02X", (int)(15 - strlen(s)), "",
                    i + 1, cfg_baud, cfg_line, base[i], cf.com_irq[i], cf.com_irq[i] + 8);
#endif
            vstr(26, 6 + i, s, A_HOT);
        }
        for (i = 4; i < DEV_ROWS; i++) {
            unsigned char a = i == cur ? A_BAR : (unsigned char)(i == 4 && PORT_MENU == 4 ? OFF : A_BOX);
            if (other[i - 4][0] == 0)
                continue;
            vfill(2, 6 + i, 22, 1, ' ', a);
            vstr(3, 6 + i, other[i - 4], a);
            if ((i == DEV_FOSSIL && cf.driver == DRV_FOSSIL) || (i == DEV_INT14 && cf.driver == DRV_INT14)
                || (i == DEV_CFOS && cf.driver == DRV_CFOS))
                vput(2, 6 + i, 0xFE, a);
#ifdef RETERM_WIN
            if (i == 4) {
                if (cfg_port == TELNET_PORT && cf.driver == DRV_UART)
                    vput(2, 6 + i, 0xFE, a);
                vstr(26, 6 + i, "Calls addresses: ATDT bbs.example.com:23", A_HOT);
            }
#endif
            if (i >= DEV_CFOS && i <= DEV_INT14) {
                sprintf(s, "%-15s%d %6ld  %s", i == DEV_INT14 ? "Interrupt 14h" : "Fossil",
                        cfg_port > COM_MAX ? 1 : cfg_port, cfg_baud, cfg_line);
                vstr(26, 6 + i, s, A_HOT);
            } else if (i == DEV_FAX) {
                sprintf(s, "%-15s%d  19200  8N1", "Fax modem", cf.fax_port);
                vstr(26, 6 + i, s, A_HOT);
            }
        }
        vstr(26, 20, "\xFE = Default device", A_BOX);
        help_line(cur < PORT_MENU ? "Return changes speed and data format, Space selects the default device"
                  : cur == DEV_DEFAULTS ? "Go back to COM1 at 19200 8N1" : cur == 4 ? "RETERM does not have this function"
                  : cur == DEV_FAX ? "Return changes the COM port of the fax modem"
                  : cur == DEV_CONFIG ? "Addresses and interrupts of the COM ports"
                  : cur == DEV_IRQ ? "Find out which interrupt the default COM port uses"
                  : cur == DEV_FIND ? "Look for a modem on every COM port"
                  : "Space or Return uses this driver instead of the serial chip");
        ui_row(2, 6 + cur);
        k = getkey();
        if (k == K_ESC)
            break;
        if (k == K_UP || k == K_DOWN) {
            do {
                cur = (cur + (k == K_UP ? DEV_ROWS - 1 : 1)) % DEV_ROWS;
            } while (cur >= 4 && other[cur - 4][0] == 0);
        } else if (cur >= DEV_CFOS && cur <= DEV_INT14 && (k == K_ENTER || (k & 0xFF) == ' ')) {
            cf.driver = cur == DEV_CFOS ? DRV_CFOS : cur == DEV_FOSSIL ? DRV_FOSSIL : DRV_INT14;
            if (cur == DEV_CFOS)
                cfg_baud = 57600L;
            reopen = 1;
        } else if (cur == DEV_FAX && k == K_ENTER) {
            do {
                cf.fax_port = COM_NEXT(cf.fax_port);
            } while (cf.fax_port > COM_MAX);
        } else if (cur == DEV_CONFIG && k == K_ENTER) {
            ed_comports();
            reopen = 1;
        } else if (cur == DEV_IRQ && k == K_ENTER) {
            check_irq();
            reopen = 1;
        } else if (cur == DEV_FIND && k == K_ENTER) {
            i = find_modem();
            if (i > 0) {
                cf.driver = DRV_UART;
                cfg_port = i;
            }
            reopen = 1;
        } else if (cur < PORT_MENU && (k & 0xFF) == ' ') {
            cf.driver = DRV_UART;
            cfg_port = PORT_AT(cur);
            reopen = 1;
        } else if (cur < PORT_MENU && k == K_ENTER) {
            cf.driver = DRV_UART;
            cfg_port = PORT_AT(cur);
            under2 = push_screen();
            comm_params();
            pop_screen(under2);
            reopen = 0;
        } else if (cur == DEV_DEFAULTS && k == K_ENTER) {
            cfg_port = 1;
            cf.driver = DRV_UART;
            cfg_baud = 19200L;
            strcpy(cfg_line, "8N1");
            reopen = 1;
        }
    }
    pop_screen(under);
    if (reopen)
        open_port();
}

/* ---- pages reached from the main list ---- */

static void save_now(void)
{
    help_line(conf_save() == 0 ? "Configuration saved in RETERM.CFG" : "Could not write RETERM.CFG");
    getkey();
}

static void emulation_default(void) { emulation_menu(&cf.terminal); }
static void protocol_default(void)
{
    int p = protocol_menu("Select default protocol", cf.protocol);
    if (p >= 0)
        cf.protocol = p;
}

static const row_t screen_rows[] = {
    RUN("Colors", colours, "Choose the colours"),
    RUN("Auto palette", ed_palette, "Shades for the sixteen colours, on a VGA"),
    ROW("Windows sound", "WIN_SOUND", "A short sound when a window opens"),
    ROW("Exploding windows", "EXPLODE", "Windows grow from their middle"),
    { "Direct writes", "INDIRECT", NULL, "BIOS writes: %s", NULL, "Yes writes to the screen through the BIOS, for speech programs. Works after a restart" },
    ROW("Snow checking", "SNOW", "Avoid snow on the first CGA cards. Works after a restart"),
    { "Screen ~blanker", "BLANK_MINUTES", NULL, "%s    minutes, 0 is never", NULL, "Blank the screen after this many minutes without a key" },
    ROW("Show snakes", "SNAKES", "Snakes on the blanked screen"),
    ROW("VGA Fadeout", "FADE", "Fade to black when blanking and leaving"),
    ROW("Use SND files", "USE_SND", "Play CONNECT.SND, TRANSFER.SND and ABORT.SND"),
    ROW("Screen size", "SCR_SIZE", "Lines at startup, or a mode of your own below"),
    ROW("\xC3\xC4Start  mode", "START_MODE", "Video mode at startup, with Screen size at Start mode"),
    ROW("\xC3\xC4Other  mode", "OTHER_MODE", "Video mode while a DOS program runs; 0 leaves it alone"),
    ROW("\xC3\xC4\x45xit   mode", "EXIT_MODE", "Video mode when RETERM ends; 0 leaves it alone"),
    GREY("\xC0\xC4\x31\x33\x32x25 mode", "RETERM draws 80 columns"),
    ROW("Big phonebook", "BIG_BOOK", "The phonebook in 43 or 50 lines (EGA, VGA)"),
    ROW("Force CP-850", "CP850", "Draw frames with characters that code page 850 has"),
    GREY("Find textmodes", "RETERM draws 80 columns"),
    ROW("Use intensity", "INTENSITY", "Bright backgrounds instead of blinking"),
    ROW("Only low ASCII", "LOW_ASCII", "Draw frames with plain characters")
};
MENU(screen_menu, 0, 0, 79, 21, "Screen and colors", screen_rows);

static const row_t general1_rows[] = {
    ROW("Swap method", "SWAP_METHOD", "Where RETERM goes while a DOS program runs"),
    ROW("Swap when shelling", "SWAP_SHELL", "Swap for every DOS program, not only those marked !M"),
    { "Warning days", "WARN_DAYS", NULL, "%s    days", NULL, "W in the phonebook marks systems not called for this long" },
    { "ScrollBack buffer kb", "SB_KB", NULL, "%s    kb", NULL, "Memory for the scrollback buffer, up to 128 kb. Works after a restart" },
    { "Time format", "TIME12", NULL, "12 hours: %s", NULL, "Yes shows am and pm" },
    ROW("Country code", "COUNTRY", "Numbers that start with this code and '-' are dialed without it"),
    { "Pause time / char", "PAUSE_SECONDS", "PAUSE_CHAR", "%s    character %s", NULL, "What Alt-F3 sends, and how often: seconds, then ASCII code" },
    { "Minimum diskspace", "MIN_DISK", NULL, "%s    bytes, 0 is off", NULL, "RETERM ends when the disk has less than this" },
    ROW("Tag char", "TAG_CHAR", "ASCII code of the character that marks tagged lines"),
    ROW("Edit background", "EDIT_BACKGROUND", "ASCII code of the character behind input fields"),
    ROW("Online warn minutes", "ONLINE_WARN", "Warn after this long online; 0 is never"),
    { "Information time", "NOTE_TIME", NULL, "%s    1/10 seconds", NULL, "How long messages stay on the status line" },
    ROW("Max log size kb", "LOG_KB", "The older half of the log goes when it is larger; 0 is no limit"),
    ROW("Inactivity seconds", "IDLE_SECS", "RETERM ends when nothing happens for this long offline; 0 is never"),
    ROW("Audio control", "AUDIO", "Hours when sound is allowed; 00:00-00:00 is always"),
    { "Auto password", "AUTO_PW", NULL, "%s    characters, 0 is off", NULL, "A blank password in the phonebook becomes a random one this long" },
    RUN("Separators", ed_separators, "Characters between the parts of numbers, dates and times"),
    RUN("Filefinder drives", ed_drives, "Drives the file manager must not look at"),
    RUN("Scan drives", ed_drives, "Drives the file manager must not look at"),
    ROW("Release buffer", "RELEASE_BUF", "Give up the scrollback buffer while in a DOS shell"),
    ROW("Menu background", "MENU_BACKGROUND", "ASCII code of the character behind this menu"),
    ROW("OS/2 timeslices", "TIMESLICE", "How to give time to other programs while waiting")
};
MENU(general1_menu, 0, 0, 80, 23, "General options 1", general1_rows);

static const row_t general2_rows[] = {
    ROW("Status start offline", "LEFT_OFFLINE", "Left part of the status line without a call"),
    ROW("Status start online", "LEFT_ONLINE", "Left part of the status line during a call"),
    ROW("Status end offline", "RIGHT_OFFLINE", "End of the status line when offline"),
    ROW("Status end online", "RIGHT_ONLINE", "End of the status line when online")
};
MENU(general2_menu, 2, 9, 75, 23, "General options 2", general2_rows);

static void general1(void) { menu_run(&general1_menu); }
static void general2(void) { menu_run(&general2_menu); }

static const row_t general_rows[] = {
    RUN("Options 1", general1, "Pause, backgrounds and more"),
    RUN("Options 2", general2, "What the status line shows"),
    RUN("External support", externals, "Programs run by Ctrl-Shift-F1 to F12"),
    RUN("Save configuration", save_now, "Write the configuration now")
};
MENU(general_menu, 39, 9, 23, 0, "General options", general_rows);

static const row_t modem_rows[] = {
    RUN("Install modem", ed_modem, "Fill in the init string for a kind of modem"),
    ROW("Init strings", "INIT", "Sent before dialing and by Alt-M Modem reset"),
    { "~Dial prefix/suffix", "PREFIX", "SUFFIX", "%s number %s", NULL, "Sent before and after the number: prefix, then suffix" },
    ROW("Exit string", "EXIT_STRING", "Sent when RETERM ends"),
    ROW("Connect string", "CONNECT", "What the modem says when connected"),
    ROW("No connect strings", "NO_CONNECT", "What the modem says otherwise, separated by commas"),
    { "Hang-up", "HANGUP_TIME", "HANGUP_STRING", "%s  %s", NULL, "Drop DTR for this many 1/100 seconds; the string follows if carrier stays" },
    { "Ring/Ok string", "RING", "OK_STR", "%s    %s", NULL, "What the modem says for an incoming call, and when all is well" },
    { "Dial time", "DIAL_TIME", NULL, "%s  seconds", NULL, "How long to wait for a connection" },
    ROW("Dial cancel string", "DIAL_CANCEL", "Sent to stop a call that is being dialed"),
    { "Redial timers", "REDIAL_DELAY", "REDIAL_PAUSE", "Delay: %s    Pause: %s    seconds", NULL, "Seconds between two calls, and before starting over with the list" },
    ROW("Auto-answer string", "ANSWER", "Sent to answer an incoming call"),
    ROW("Auto answer", "AUTO_ANSWER", "Answer when the modem reports RING"),
    { "Baud change", "BAUD_BEFORE", "BAUD_AFTER", "Before: %s   After: %s", NULL, "Sent around a change to a slower line speed; both empty: never change" },
    { "Modem string delay", "STRING_DELAY", NULL, "%s    1/100 seconds", NULL, "Pause between the characters of modem strings" },
    ROW("Force initstring", "FORCE_INIT", "Send the init string at startup")
};
MENU(modem_menu, 1, 2, 77, 21, "Modem and dialling", modem_rows);

static const row_t file_rows[] = {
    RUN("Download manager", dl_paths_edit, "Where to save files; W chooses by the kind of file"),
    ROW("Upload directory", "UPLOAD_DIR", "PgUp: where to look for files to send"),
    ROW("Script directory", "SCRIPT_DIR", "Where script files are kept"),
    ROW("Translation file", "XLT_FILE", "Translation table to load at startup"),
    ROW("Phonebook", "BOOK_FILE", "The phonebook at startup, with its directory"),
    ROW("Capture directory", "CAPTURE_DIR", "Where capture files go"),
    ROW("Capture file", "CAPTURE_FILE", "File name for Alt-L"),
    ROW("Log file", "LOG_FILE", "File name of the usage log"),
    ROW("Editor filename", "EDITOR", "Your text editor; empty uses the EDITOR variable, or EDIT"),
    ROW("Line command", "LINE_CMD", "How your editor is told a line number, such as -N@LINE"),
    ROW("Viewer filename", "VIEWER", "Program to look at files; @LIST is the one inside RETERM"),
    ROW("Protocol directory", "PROTO_DIR", "Where external protocols are kept"),
    ROW("Shell directory", "SHELL_DIR", "Directory to go to for a DOS shell"),
    ROW("Swap file", "SWAP_FILE", "File used for swapping to disk"),
    ROW("Utility directory", "UTIL_DIR", "Where sounds and tables are looked for"),
    ROW("Manual directory", "MANUAL_DIR", "Where the chapters of the manual are"),
    ROW("Run after download", "AFTER_DOWNLOAD", "Command to run after a successful download"),
    ROW("Run after upload", "AFTER_UPLOAD", "Command to run after a successful upload"),
    ROW("QWK reply files", "QWK", "A reply packet, such as BBS.REP, to delete once it is uploaded"),
    ROW("Semaphore directory", "SEMA_DIR", "Directory of the exit file"),
    ROW("Exit file", "EXIT_FILE", "RETERM ends when this file is made or changed; it may hold an errorlevel"),
    ROW("Filelist manager", "LIST_DIR", "Directory that holds only file lists; see F in Alt-F6")
};
MENU(file_menu, 0, 0, 80, 26, "Filenames and paths", file_rows);

static const row_t ascii_rows[] = {
    ROW("Strip high bit", "ASC_STRIP", "Drop bit 8 of every character"),
    { "Remote abort char", "ASC_ABORT", NULL, "%s    ASCII, 0 is none", NULL, "The other end stops a transfer with this character" },
    ROW("Local echo", "ASC_ECHO", "Show what is being sent"),
    ROW("Blank line = space", "ASC_BLANK", "Send a space on empty lines, for editors that stop at one"),
    { "Line pacing", "ASC_LINE", NULL, "%s    1/10 seconds", NULL, "Pause after each line" },
    { "Character pacing", "ASC_CHAR", NULL, "%s    1/10 seconds", NULL, "Pause after each character" },
    { "Send CR / LF", "ASC_SCR", "ASC_SLF", "CR: %s   LF: %s", NULL, "What becomes of the ends of lines that are sent" },
    { "Receive CR / LF", "ASC_RCR", "ASC_RLF", "CR: %s   LF: %s", NULL, "What becomes of the ends of lines in a capture file" }
};
MENU(ascii_menu, 10, 7, 60, 22, "ASCII transfer", ascii_rows);
static void ascii_page(void) { menu_run(&ascii_menu); }

static const row_t internal_rows[] = {
    RUN("Enable protocols", ed_protocols, "Which protocols the transfer menus offer"),
    { "CPS adjust", "CPS_ADJUST", NULL, "%s    %%", NULL, "Added to the speeds that are shown" },
    { "Hangup after time", "HANG_AFTER", NULL, "%s    seconds", NULL, "Time to change your mind before hanging up after a transfer" },
    ROW("Hangup default", "HANG_DEFAULT", "Hang up after a transfer; H changes it while files are moving"),
    GREY("", ""), GREY("Zmodem/ZedZap:", "The settings below are for Zmodem"),
    ROW("Allow CRC-32", "CRC32", "Use the stronger check when both ends can"),
    ROW("Allow recovery", "RECOVERY", "Continue a transfer that was broken off"),
    ROW("Check file date", "CHECK_DATE", "Continue only when the date is the same too"),
    ROW("Touch file", "TOUCH", "Give received files today's date instead of their own"),
    ROW("Increase filename", "INCREASE", "Receive a file that exists under a new name; No skips it"),
    ROW("Always overwrite", "OVERWRITE", "Replace files that exist. What was there is lost"),
    ROW("Zmodem signature", "ZSIG", "What starts a download; ^X is Ctrl-X"),
    ROW("Auto upload", "AUTO_UPLOAD", "Start sending when the other end asks for a Zmodem upload"),
    GREY("", ""), RUN("ASCII send/receive", ascii_page, "Text files without a protocol")
};
MENU(internal_menu, 16, 3, 46, 22, "Internal protocols", internal_rows);

static void internals(void) { menu_run(&internal_menu); }

static const row_t protocol_rows[] = {
    RUN("Internal", internals, "The protocols built into RETERM"),
    RUN("External", proto_menu, "Protocols run as separate programs"),
    RUN("Default", protocol_default, "The protocol a transfer menu starts on"),
    ROW("Allow auto", "AUTO_ZMODEM", "Start a download when the other end starts Zmodem")
};
MENU(protocol_opts, 17, 7, 45, 17, "Protocol options", protocol_rows);

static const row_t door_rows[] = {
    ROW("Auto Doorway", "AUTO_DOOR", "Let the other end switch Doorway mode on and off"),
    ROW("Remote printing", "REMOTE_PRINT", "Print what the other end sends to your printer"),
    ROW("Print file", "PRINT_FILE", "Printer or file for remote printing")
};
MENU(door_menu, 14, 12, 52, 19, "Doorway setup", door_rows);
static void door_page(void) { menu_run(&door_menu); }

static void reset_terminals(void)
{
    int i;
    if (!ask_yes_no("Set all terminals back?"))
        return;
    for (i = 0; i < 5; i++) {
        cf.emu_opt[i] = EO_DEFAULT;
        cf.emu_color[i] = 7;
        cf.emu_kbd[i][0] = 0;
    }
    cf.terminal = 0;
}

static const row_t emulation_rows[] = {
    RUN("Default terminal", emulation_default, "The emulation used at startup"),
    RUN("Setup terminal", ed_terminal, "Settings for each kind of terminal"), RUN("Edit keyboard", kbd_editor, "Change what the keys send"),
    RUN("Doorway setup", door_page, "Scroll Lock switches Doorway mode"),
    RUN("Reset all terminals", reset_terminals, "Back to the first settings")
};
MENU(emulation_opts, 32, 11, 25, 0, "Emulation setup", emulation_rows);

static const row_t hdev_rows[] = {
    ROW("Init string", "h:INIT", "Sent when the host starts to wait"),
    ROW("Ring string", "h:RING", "What the modem says for an incoming call"),
    ROW("Ring count", "RINGCOUNT", "Rings before answering; 0 never answers"),
    ROW("Answer string", "h:ANSWER", "Sent to answer"),
    { "Answer timeout", "ANSWERTIMEOUT", NULL, "%s    seconds", NULL, "How long to wait for a connection" },
    GREY("Use device 2", "The host waits on one modem")
};
MENU(hdev_menu, 6, 8, 66, 19, "Device setup", hdev_rows);
static void hdev_page(void) { menu_run(&hdev_menu); }

static const row_t hmail_rows[] = {
    ROW("Mailer enabled", "MAILER", "Take mail when another mailer calls"),
    ROW("Request file", "OKFILE", "Text file that lists what other systems may request"),
    ROW("Password file", "PASSWORDS", "Text file with a password for each address"),
    ROW("Unsecure inbound", "UNSECURE", "Where files go from callers without a password"),
    ROW("After Receive", "AFTERMAIL", "Program to run after mail came in")
};
MENU(hmail_menu, 6, 9, 66, 19, "Mailer setup", hmail_rows);
static void hmail_page(void)
{
    mail_load();
    menu_run(&hmail_menu);
    save_group(MAIL_FILE, G_MAIL);
}

static const row_t hfax_rows[] = {
    ROW("Fax receive", "FAXRECEIVE", "Take faxes too, with a Class 2 modem that can tell them apart"),
    ROW("Fax init", "FAX_INIT", "Extra commands for the modem, such as AT+FAA=1"),
    ROW("Fax command", "FAXCOMMAND", "Another program that receives the fax; empty uses RETERM")
};
MENU(hfax_menu, 6, 9, 66, 19, "Fax settings", hfax_rows);
static void hfax_page(void) { menu_run(&hfax_menu); }

static const row_t host_rows[] = {
    RUN("Device setup", hdev_page, "The modem while the host waits for calls"),
    ROW("Host path", "HOSTPATH", "Where the host keeps its files"),
    ROW("Send path", "SENDPATH", "Files callers can download"),
    ROW("Receive path", "RECEIVEPATH", "Where callers' uploads go"),
    RUN("Mailer setup", hmail_page, "Mail from other systems"),
    RUN("Fax settings", hfax_page, "Faxes in host mode"),
    ROW("Enable IEMSI", "IEMSIHOST", "Let callers log in by IEMSI"),
    GREY("Callback wait", "The host does not call users back"),
    ROW("Allow sound", "h:SOUND", "Let callers page you with sound"),
    ROW("Shut down pwd", "SHUTDOWN", "Password a caller gives to stop the host"),
    ROW("New user", "NEWUSERS", "Let new callers register themselves"),
    ROW("Public control", "PUBLIC", "When callers see the public menu"),
    ROW("Expire", "EXPIRE", "What happens when an account expires"),
    RUN("User external", ed_host_ext, "Programs that callers can run"),
    RUN("Host-protocols", ed_protocols, "Which protocols are offered, here and in the terminal"),
    ROW("After user", "AFTERUSER", "Command to run after each caller")
};
MENU(host_menu, 1, 3, 78, 17, "Host settings", host_rows);

static const row_t login_rows[] = {
    { "Script delay", "SCRIPT_DELAY", NULL, "%s    1/100 seconds", NULL, "Wait after connecting before a mini script starts" },
    { "Login timeout", "LOGIN_TIMEOUT", NULL, "%s    seconds", NULL, "Give up a login after this long" },
    RUN("Strings", ed_names, "How other systems ask for a name and a password"),
    RUN("Mini Scripts", ed_minis, "Short logins; put their number in the phonebook entry")
};
MENU(login_menu, 29, 9, 43, 17, "Login strings/scripts", login_rows);

static const row_t pfile_rows[] = {
    ROW("Sysop name", "SYSOP", "Your name, sent to other mailers"),
    ROW("Inbound", "INBOUND", "Where files from known systems go"),
    ROW("Unsecure inbound", "UNSECURE", "Where files go when no password was given"),
    ROW("Outbound", "OUTBOUND", "Where files wait to be sent"),
    ROW("Password file", "PASSWORDS", "Text file with a password for each address"),
    ROW("Request file", "OKFILE", "Text file that lists what other systems may request"),
    ROW("Mail editor", "m:EDITOR", "Program to read and write mail: Alt-F11"),
    ROW("Import mail", "IMPORT", "Program that unpacks new mail"),
    ROW("Export mail", "EXPORT", "Program that packs mail to send"),
    ROW("After mail", "AFTERMAIL", "Program to run after each mail session")
};
MENU(pfile_menu, 5, 5, 68, 19, "Files & paths", pfile_rows);
static void pfile_page(void) { menu_run(&pfile_menu); }

static const row_t point_rows[] = {
    ROW("System name", "SYSTEM", "Name of your system, shown to other mailers"),
    RUN("Main address", ed_address, "Your node numbers"), RUN("Boss setup", ed_boss, "The systems that hold your mail"),
    ROW("Nodelists", "NODELIST", "The nodelist to search, such as NODELIST.*"), RUN("Phone convert", ed_convert, "Change numbers from the nodelist before dialing"),
    GREY("Device control", "All mail calls use the default device"),
    ROW("Redial tries", "REDIAL", "How often to try a boss that does not answer"),
    GREY("Handshake", "RETERM speaks EMSI only"),
    ROW("Allow ZedZap", "ZEDZAP", "Offer the faster Zmodem to other mailers"),
    ROW("Ask device", "ASK_DEVICE", "Choose the COM port before each mail call"),
    ROW("Pick up mail", "PICKUP", "Collect waiting mail when calling"),
    ROW("Zone match", "ZONEMATCH", "Show only your addresses in the zone of the other system"), ROW("Send AKA's", "SENDAKAS", "Present all your addresses"),
    ROW("Descriptions", "DESC_ASK", "Ask for a description when requesting a file"),
    ROW("Call own addr.", "OWN_CALL", "Allow calls to your own node number"), RUN("Files & paths", pfile_page, "Where mail and its programs are")
};
MENU(point_menu_, 1, 2, 78, 17, "Point system", point_rows);

static const row_t cost_rows[] = {
    ROW("Calculate costs", "CALC_COSTS", "Work out what each call costs"),
    ROW("Cost file 1", "COST_FILE", "Table of call prices"),
    ROW("Cost file 2", "COST_FILE2", "Looked at when table 1 has no price"),
    ROW("Cost file 3", "COST_FILE3", "Looked at when table 2 has no price"), ROW("Currency string", "CURRENCY", "Shown before a cost"),
    RUN("Decimalpoint", ed_separators, "Costs have two decimals; this is the character before them"),
    RUN("Cost editor", ed_costs, "Change the table of call prices"),
    ROW("External editor", "COST_EDITOR", "Edit the table with this program instead"),
    ROW("Show at connect", "COST_CONNECT", "Show the price when connected"),
    ROW("Show costs after", "COST_AFTER", "Show what a call cost when it ends"),
    ROW("Show in pointsystem", "COST_POINT", "Show costs of mail calls"),
    ROW("Show when faxing", "COST_FAX", "Show costs of faxes"),
    { "Max costs per day", "COST_MAX", NULL, "%s    1/100, 0 is off", NULL, "Warn when today's calls cost more" },
    ROW("2. currency string", "CURRENCY2", "Shown before a cost in the second currency"),
    ROW("2. currency calc.", "COST_RATE2", "What 1000 of your own currency is in the second one"),
    RUN("2. calculator", ed_calculator, "Work out the line above from an exchange rate"),
    RUN("Keyword defaults", ed_cost_keys, "Used when the cost table does not say")
};
MENU(cost_menu, 9, 2, 61, 22, "Cost management", cost_rows);

static void screen_page(void) { menu_run(&screen_menu); }
static void general_page(void) { menu_run(&general_menu); }
static void modem_page(void) { menu_run(&modem_menu); }
static void file_page(void) { menu_run(&file_menu); }
static void protocol_page(void) { menu_run(&protocol_opts); }
static void emulation_page(void) { menu_run(&emulation_opts); }
static void login_page(void) { menu_run(&login_menu); }
static void cost_page(void) { menu_run(&cost_menu); }

static void host_page(void)
{
    char path[60];
    cfg_load();
    host_path(path, HOST_FILE);
    menu_run(&host_menu);
    save_group(path, G_HOST);
}

static void point_page(void)
{
    mail_load();
    menu_run(&point_menu_);
    save_group(MAIL_FILE, G_MAIL);
}

static void licence(void)
{
    static const char *const text[] = {
        "RETERM is free software under the MIT licence.",
        "",
        "You may use, copy, change and pass it on, and sell",
        "copies, as long as the licence text stays with it.",
        "It comes with no warranty. See the file LICENSE.",
        "",
        "It is a new program that follows the screens and keys",
        "of Terminate 5.00, and holds none of its code. It has",
        "no connection with Terminate's authors or owners."
    };
    int i, n = sizeof text / sizeof text[0];
    cell_t far *under = push_screen();
    vframe(11, 7, 58, n + 4, NULL, "Registration info");
    vshadow(11, 7, 58, n + 4);
    for (i = 0; i < n; i++)
        vstr(13, 9 + i, text[i], A_BOX);
    help_line("No registration needed");
    getkey();
    pop_screen(under);
}

static const row_t fax_rows[] = {
    { "Fax device", "FAX_PORT", NULL, "COM%s", NULL, "The port of the fax modem" },
    GREY("Class", "Class 2 modems only"),
    ROW("Initstring", "FAX_INIT", "Sent before the fax commands; empty is ATZ"),
    ROW("Local ID", "FAX_ID", "What other fax machines show as your number, up to 20 characters"),
    ROW("Fine resolution", "FAX_FINE", "Twice as many lines, in twice the time"),
    GREY("Error correction", "Left to the modem"),
    ROW("Fax receive path", "FAX_IN", "Where faxes that come in are kept"),
    ROW("Fax transmit path", "FAX_OUT", "Where faxes to send are made"),
    ROW("Cover page", "FAX_COVER", "Text file; @TO @FROM @SUBJECT @DATE @PAGES are filled in"),
    ROW("Printer", "FAX_PRINT", "Printer or file for faxes"),
    ROW("Kind of printer", "FAX_EPSON", "How pictures are sent to the printer"),
    ROW("Auto print", "FAX_AUTO_PRINT", "Print faxes as they come in")
};
MENU(fax_conf_menu, 6, 6, 66, 20, "Fax configuration", fax_rows);
void fax_config(void) { menu_run(&fax_conf_menu); }

static const row_t main_rows[] = {
    RUN("~Screen and colors", screen_page, "Video display options and colours"),
    RUN("~Communications setup", devices, "Serial port, speed and data format"),
    RUN("~General options", general_page, "Status line, external programs and more"),
    RUN("~Toggles", toggles_menu, "All kinds of on/off settings"),
    RUN("~Modem and dialling", modem_page, "Modem strings and dialing times"),
    RUN("~Filenames and paths", file_page, "Paths, files and the text editor"),
    RUN("~Protocol options", protocol_page, "File transfers"),
    RUN("~Emulation/keyboard setup", emulation_page, "Terminal emulation and the keyboard"),
    RUN("~Host settings", host_page, "The built-in bulletin board"),
    RUN("~Login strings/scripts", login_page, "Logging in to other systems"),
    RUN("~Users/IEMSI/Security", users_menu, "Your names and passwords"),
    RUN("Poi~nt system", point_page, "FidoNet mail"),
    RUN("Cost m~anagement", cost_page, "What calls cost"),
    RUN("Fa~x configuration", fax_config, "Faxes with a Class 2 modem"),
    RUN("~Registration info", licence, "Licence and origin of this program")
};
MENU(main_menu, 26, 5, 28, 0, "Change configuration", main_rows);

static void centre(int y, const char *s, unsigned char attr)
{
    vstr((COLS - (int)strlen(s)) / 2, y, s, attr);
}

#define PANEL (cf.info_bright && cf.intensity ? 0xF0 : 0x70)

/* A line of text that moves while the configuration menu waits. */
static void scroll_text(void)
{
    static const char text[] = "RETERM brings back a DOS terminal of the nineties as free software...     "
        "F1 opens the manual in most windows...     Alt-Z lists the keys...     ";
    static unsigned long at;
    static int off;
    int i;
    if (!cf.scroll_text || SINCE(at) < 2)
        return;
    at = TICKS;
    off = (off + 1) % (sizeof text - 1);
    for (i = 0; i < 78; i++)
        vput(1 + i, 22, (unsigned char)text[(off + i) % (sizeof text - 1)], 0x07);
}

static void backdrop(void)
{
    static const char *const left[] = {
        "", "Free software", "", "MIT licence", "", "", "", "Inspired by", "", "Terminate 5.00", "", "(1992-97)"
    };
    int i, x;

    vfill(0, 0, COLS, 4, ' ', 0x71);
    for (x = 0; x < COLS; x++) {
        vput(x, 0, 0xC4, 0x71);
        vput(x, 3, 0xC4, 0x71);
        vput(x, 23, 0xC4, 0x01);
    }
    centre(1, "RETERM \xFA A DOS terminal program \xFA version " RETERM_VERSION, 0x71);
    centre(2, "Free software under the MIT licence", 0x71);
    vfill(0, 4, COLS, 19, (unsigned char)cf.menu_bg, 7);
    vfill(1, 5, 24, 17, ' ', PANEL);
    vfill(56, 5, 23, 10, ' ', PANEL);
    for (x = 0; x < 22; x++) {
        vput(2 + x, 5, 0xC4, PANEL);
        vput(2 + x, 11, 0xC4, PANEL);
        if (x < 21) {
            vput(57 + x, 5, 0xC4, PANEL);
            vput(57 + x, 14, 0xC4, PANEL);
        }
    }
    for (i = 0; i < (int)(sizeof left / sizeof left[0]); i++)
        vstr(13 - (int)strlen(left[i]) / 2, 6 + i, left[i], PANEL);
    vstr(58, 9, "Thank you for using", PANEL);
    vstr(65, 11, "RETERM", PANEL);
    vput(0, 23, 0xC4, 0x0B);
    vput(1, 23, 0xC4, 0x03);
    vput(2, 23, 0xC4, 0x09);
    vput(77, 23, 0xC4, 0x09);
    vput(78, 23, 0xC4, 0x03);
    vput(79, 23, 0xC4, 0x0B);
}

void conf_menu(void)
{
    if (!lock_ok(LOCK_CONFIG))
        return;
    ui_topic = "MAINCONF";
    open_modal();
    backdrop();
    if (!ui_scripted)
        ui_idle = scroll_text;
    menu_run(&main_menu);
    ui_idle = NULL;
    close_modal();
    conf_changed();
}
