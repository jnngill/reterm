/* Host mode: the built-in mini BBS. */
#ifndef HOST_H
#define HOST_H

/* Security levels. Privileged users also have a level 0-9. */
enum { SEC_NORMAL, SEC_PRIV, SEC_COSYSOP, SEC_SUPER };

#ifdef RETERM_WIN               /* T-USERS.BBS has these as DOS lays them out */
#pragma pack(push, 2)
#endif
typedef struct {
    char name[36];
    unsigned long pw_hash;
    unsigned short pw_salt;
    unsigned char has_pw, security, priv_level, guest, deleted;
    char org[40];
    char addr[3][40];
    char comment[40];
    char data_phone[24];
    char voice_phone[24];
    char private_path[40];
    unsigned short expire;            /* DOS date, 0 none */
    unsigned short first_call, last_call, last_time;
    unsigned short time_per_day, time_today, today;
    unsigned long calls;
    unsigned char ansi, spare[9];
} huser;
#ifdef RETERM_WIN
#pragma pack(pop)
#endif

typedef struct {
    char init[40];
    char ring[16];
    char answer[32];
    int  ring_count;
    int  answer_timeout;
    int  use_carrier;
    int  new_users;
    int  new_security;
    int  new_time;
    int  new_expire_days;
    int  skip_questions;
    int  public_mode;           /* 0 none, 1 at startup, 2 only menu for Normal */
    int  expire_action;         /* 0 nothing, 1 to Normal, 2 new user defaults, 3 delete */
    int  door_files;
    int  idle_seconds;
    char host_path[40];
    char send_path[40];
    char receive_path[40];
    char shutdown_pw[20];
    char after_user[60];
    int  iemsi, callback_wait, sound, mailer, fax;
    char fax_command[60];
} hcfg;

#define HOST_EXTS 7

typedef struct {
    int  level;                 /* 0 all, 1 privileged, 2 co-sysop, 3 supervisor */
    char name[10];
    char command[60];
} hext;

/* hostdb.c */
extern hcfg hc;
extern hext hx[HOST_EXTS];
void cfg_load(void);
void host_path(char *out, const char *file);
unsigned long pw_hash_of(const char *pw, unsigned salt);
void set_password(huser *u, const char *pw);
int  pw_matches(const huser *u, const char *pw);
long user_find(const char *name, huser *u);
int  user_read(long rec, huser *u);
int  user_write(long rec, const huser *u);
long user_append(const huser *u);
long user_count(void);
int  users_any_supervisor(void);
void user_defaults(huser *u, const char *name);
void user_export(void);
void host_log(const char *fmt, const char *a, const char *b);
void last_add(const char *name);
int  last_get(int back, char *out, int size);
unsigned dos_today(void);
int  date_text_to_dos(const char *s, unsigned *d);
void dos_date_text(unsigned d, char *out);

/* hostmsg.c helpers: stored messages */
typedef struct {
    long at;                    /* file position of the record's flag */
    char from[36], to[36], subject[60], written[20];
} hmsg;

int  msg_append(const char *from, const char *to, const char *subject,
                const char far *body, unsigned body_len);
int  msg_next(long *pos, hmsg *m);          /* 0 at end */
long msg_end(void);
int  msg_body_line(long *pos, char *out, int size);     /* 0 after the last line */
void msg_delete(long at);

/* host.c */
int  host_mode(int login_local);    /* returns an errorlevel, 0 to continue */

/* hostui.c */
void host_user_editor(void);

#endif
