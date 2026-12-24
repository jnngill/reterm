/* FidoNet mailer: EMSI, outbound, file requests, netmail, events. */
#ifndef MAIL_H
#define MAIL_H

#define MAIL_ADDRS  12
#define MAIL_BOSSES 8

typedef struct {
    int zone, net, node, point;
} faddr;

typedef struct {
    char comment[31];
    char phone[56];     /* NUMBER_SIZE */
    char password[9];
    int  autodial;
} mboss;

typedef struct {
    int   configured;
    char  system[41], sysop[37], location[41], phone[25], flags[25];
    faddr addr[MAIL_ADDRS];
    int   naddr;
    char  inbound[41], unsecure[41], outbound[41];
    char  password_file[41], ok_file[41], nodelist[41];
    char  importer[61], exporter[61], editor[61], after_mail[61];
    mboss boss[MAIL_BOSSES];
    int   nboss;
    int   pickup, redial, send_akas, allow_requests, zone_match, zedzap;
} mcfg;

extern mcfg mc;

void mail_load(void);
int  faddr_parse(const char *s, faddr *a);
void faddr_text(const faddr *a, char *out);
void mail_log(const char *fmt, const char *a, const char *b);

/* Runs a mail session on the open line. Returns 0 when it completed. */
int  mail_session(int we_called, const char *password);

/* Host side, just after connect: 1 a mailer called, 2 a person pressed a key,
 * 3 an IEMSI login arrived (mail_ici holds it), 0 nothing happened. */
int  mail_detect(void);
extern int mail_zone;

typedef struct {
    char name[36], password[20];
} iemsi_login;

extern iemsi_login mail_ici;
void iemsi_accept(void);
void iemsi_client(const char *name, const char *password);

/* Outbound */
int  outbound_scan(void);
int  outbound_count(void);
const char *outbound_line(int i);
const faddr *outbound_addr(int i);
void outbound_kill(int i);
void outbound_toggle_hold(int i);
int  outbound_add_file(const faddr *to, const char *path);
int  outbound_add_request(const faddr *to, const char *name);
int  netmail_write(const faddr *to, const char *to_name, const char *subject, const char far *body, unsigned len);

int  nodelist_find(const faddr *a, char *phone, char *name);
const char *password_for(const faddr *a);

/* Calling */
int  mail_call_number(const char *number, const char *password);
int  mail_call_boss(int n);
int  mail_call_addr(const faddr *a);
int  mail_call_all(void);
void point_menu(void);

/* Events */
int  events_due(void);          /* errorlevel to exit with, or 0 */
extern int event_answer, event_users, event_requests;

#endif
