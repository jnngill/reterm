/* Settings kept in RETERM.CFG, and the Alt-O screens that edit them. */
#ifndef CONFIG_H
#define CONFIG_H

#define RETERM_VERSION "1.0"

#define CONF_USERS 12
#define CONF_EXT   12
#define CONF_PATHS 8
#define CONF_WILDS 8
#define CONF_NAMES 10           /* login questions of each kind */
#define CONF_MINIS 16
#define CONF_LOCKS 9
#define CONF_PROTOS 12

enum { LOCK_CONFIG, LOCK_PHONE, LOCK_POINT, LOCK_FILES, LOCK_BLANK, LOCK_COMM, LOCK_MENU, LOCK_FAX, LOCK_HOST };

/* a transfer protocol run as a separate program */
typedef struct {
    char name[21], info[31], file[41], up[61], down[61], key[2];
    int ask, to_up, to_down, batch, autodl;
    char sig[13];
} extproto;

/* what the two ends of the status line can show */
enum { SL_HELP, SL_LIGHTS, SL_NAME, SL_DEVICE, SL_COUNT };
enum { SR_TIME, SR_ONLINE, SR_COST, SR_ONLINE_H, SR_COST2, SR_CURSOR, SR_COUNT };

typedef struct {
    /* toggles */
    int deaf, connect_alarm, xfer_beep, key_click, start_phone, jump_back, return_aborts, numlock;
    int save_cfg, save_hist, backup, backup2, save_before, open_log;
    int auto_cap, over_cap, ctrl_cap, keys_cap, special_cap, hide_pw, ask_x, ask_h;
    int show_ctrl, show_alt, show_cs;
    int blind, blind_xfer, scroll_text, open_scr, close_scr, ask_dev, start_top, ask_phone, phone_after;
    int auto_untag, quick_bar, big_connect, private_dial, auto_baud, save_sb, save_tags, app_cap, pw_check;
    int crypt, baud_status, mouse, enh_kbd, flush_cache, import_desc, info_bright, sort_new, shell_info;
    int tag_adv, xfer_info, xfer_slice, chat_wrap, emsi_debug, altk_info;
    /* screen */
    int palette, win_sound, explode, indirect, snow, snakes, fade, use_snd, scr_size, start_mode, other_mode;
    int exit_mode, big_book, cp850, intensity, low_ascii;
    /* status line */
    int left_off, left_on, right_off, right_on;
    /* general */
    int blank_min, pause_secs, pause_char, edit_bg, menu_bg;
    int swap_method, swap_shell, warn_days, sb_kb, time12, tag_char, online_warn, note_time, log_kb, idle_secs;
    int auto_pw, release_buf, timeslice;
    long min_disk;
    char country[5], audio[12], separators[6], drives[27];
    /* modem */
    char init[41], prefix[21], suffix[21], exit_str[41], connect[15], no_connect[61];
    char hang_str[41], cancel[21], answer[21];
    char ring[15], ok_str[15], baud_before[21], baud_after[21], intl[7];
    int string_delay, force_init;
    int hang_time, dial_time, redial_delay, redial_pause, auto_answer;
    /* files */
    char upload_dir[41], script_dir[41], xlt_file[13], capture_dir[41], capture_file[13];
    char log_file[41], editor[41], after_dl[41], after_ul[41];
    char paths[CONF_PATHS][60];
    int use_wild;
    char wild[CONF_WILDS][31], wild_dir[CONF_WILDS][41];
    char book_file[41], line_cmd[15], viewer[41], proto_dir[41], shell_dir[41], swap_file[41], util_dir[41];
    char manual_dir[41], qwk[41], sema_dir[41], exit_file[41], list_dir[41];
    /* protocols */
    int protocol, crc32, recovery, auto_upload;
    int proto_off[5], cps_adjust, hang_after, hang_default, check_date, touch, increase, overwrite;
    char zsig[15];
    int asc_strip, asc_abort, asc_echo, asc_blank, asc_line, asc_char, asc_scr, asc_slf, asc_rcr, asc_rlf;
    int terminal;
    int emu_opt[5], emu_color[5];       /* EO_ bits */
    char emu_kbd[5][13];
    int auto_door, remote_print;
    char print_file[41];
    /* logins */
    int script_delay, login_timeout;
    char ask_name[CONF_NAMES][33], ask_pass[CONF_NAMES][21], mini[CONF_MINIS][31];
    /* security */
    char lock[CONF_LOCKS][16], prg_pw[16];
    int info_time, no_shell, crypt_log;
    /* devices */
    int driver, lock_port;              /* DRV_ in uart.h */
    char com_addr[4][5];
    int com_irq[4], fax_port;
    /* users */
    char user[CONF_USERS][31], pass[CONF_USERS][21];
    int active_user;
    char location[41], phone[25], birthday[13];
    /* costs */
    int calc_costs;
    char cost_file[13], currency[4];
    char cost_file2[13], cost_file3[13], cost_editor[41], currency2[4];
    int cost_connect, cost_after, cost_point, cost_fax;
    long cost_max, cost_rate2;
    char cost_keys[9][11];
    /* mail and fax */
    char convert[8][25];
    int hand_shake, ask_device, desc_ask, own_call;
    char fax_id[21], fax_in[41], fax_out[41], fax_print[41], fax_init[31], fax_cover[41];
    int fax_fine, fax_auto_print, fax_epson;
    /* Ctrl-Shift-F1 to F12 */
    char ext_name[CONF_EXT][5], ext_cmd[CONF_EXT][51];
} conf_t;

/* what a terminal slot does; the first three are on by default */
enum { EO_WRAP = 1, EO_SCROLL = 2, EO_STATUS = 4, EO_ECHO = 8, EO_LF = 16, EO_STRIP = 32, EO_BS = 64,
       EO_MUSIC = 128, EO_COUNT = 8, EO_DEFAULT = 7 };

extern conf_t cf;
extern extproto ep[CONF_PROTOS];
extern int cfg_port;
extern long cfg_baud;
extern char cfg_line[4];

void conf_defaults(void);
int  conf_load(void);           /* 1 when the file was there */
int  conf_save(void);           /* 0 when written */
void conf_changed(void);        /* saves if Auto save config is on */
void conf_menu(void);
void conf_backup(const char *file, const char *ext1, const char *ext2);
int  dl_path_menu(void);        /* the path chosen, or -1 */
const char *conf_editor(void);
void conf_edit_file(const char *file, int line);

/* services in main.c */
void comm_params(void);
int  open_port(void);           /* 1 when it opened, else it says why not */
void emulation_menu(int *slot);
int  protocol_menu(const char *title, int cur);

#endif
