/* File transfer protocols: Xmodem, Xmodem-1K, Ymodem batch, Zmodem, ASCII. */
#ifndef XFER_H
#define XFER_H

enum { P_ZMODEM, P_YMODEM, P_XMODEM, P_XMODEM1K, P_ASCII, P_COUNT };

enum {
    XF_OK = 0, XF_ABORTED = -1, XF_TIMEOUT = -2, XF_FILE = -3, XF_REMOTE = -4, XF_ERRORS = -5
};

typedef struct {
    int  proto;
    int  sending;
    char name[13];
    unsigned long size;         /* 0 when the protocol does not say */
    unsigned long done;
    unsigned long start;        /* offset a resumed transfer began at */
    unsigned errors;
    int  files;
} xfer_stat;

/* Called about every tick; return non-zero to abort. */
typedef int (*xfer_poll_fn)(const xfer_stat *st);

/* Receive into dir. name is required for Xmodem, which carries no filename. */
int  xfer_recv(int proto, const char *dir, const char *name, xfer_poll_fn poll);
int  xfer_send(int proto, const char *path, unsigned pace_ticks, xfer_poll_fn poll);
int  xfer_send_list(int proto, const char *const *paths, int count, unsigned pace_ticks, xfer_poll_fn poll);
const char *xfer_message(int rc);
extern int xfer_zap;            /* Zmodem blocks of up to 8 KB, as mailers use */
extern int xfer_crc32, xfer_recovery;       /* both on unless configured off */
/* Dates and names of received files; xfer_dir_for picks a directory by name. */
extern int xfer_touch, xfer_increase, xfer_overwrite, xfer_check_date;
extern const char *(*xfer_dir_for)(const char *name);

/* Makes a remote-supplied name a safe 8.3 name. Exposed for testing. */
void xfer_safe_name(const char *remote, char *out);

extern const char *const xfer_names[P_COUNT];

#endif
