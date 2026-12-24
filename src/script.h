/* PreScription: compiler (.TSL to .TSC bytecode) and virtual machine. */
#ifndef SCRIPT_H
#define SCRIPT_H

enum {
    OP_END, OP_PUSHN, OP_PUSHI, OP_PUSHS, OP_LOAD, OP_STORE, OP_ADD, OP_SUB,
    OP_MUL, OP_DIV, OP_MOD, OP_POW, OP_AND, OP_OR, OP_NOT, OP_NEG, OP_EQ, OP_NE,
    OP_LT, OP_GT, OP_LE, OP_GE, OP_JMP, OP_JZ, OP_CALL, OP_RET, OP_GOSUB,
    OP_RETURN, OP_POP, OP_BI, OP_BISET, OP_FORCHK
};

#define BI(id, k, a, b) BI_##id,
enum {
#include "scbi.h"
    BI_COUNT
};
#undef BI

typedef struct {
    const char *name;
    char kind;
    unsigned char min, max;
} bi_info;

extern const bi_info bi_table[BI_COUNT];

#define SC_MAX_COMMENTS 5
#define SC_COMMENT_LEN  51

typedef struct {
    unsigned char far *code;
    unsigned code_len;
    unsigned nvars;
    int ncomments;
    char comments[SC_MAX_COMMENTS][SC_COMMENT_LEN];
} sc_program;

/* Compiles src. Returns 0, or -1 with a message in err. */
int  sc_compile(const char *src, sc_program *p, char *err);
int  sc_save(const char *path, const sc_program *p);
int  sc_load(const char *path, sc_program *p);
void sc_free(sc_program *p);

/* Loads NAME (.TSL compiled when needed, else .TSC) and runs it. Parameters
 * for the Parameter function come from args. Returns 0, or -1 with err set. */
int  sc_run_file(const char *name, const char *args, char *err);

/* Services the terminal program provides to scripts. */
void host_script_begin(void);
void host_script_end(void);
void host_present(void);
int  host_key_ready(void);
unsigned host_read_key(void);
void host_hangup(void);
int  host_dial(int entry);              /* 1 connected */
const char *host_user(int password);
int  host_port(void);
long host_baud(void);
const char *host_line(void);
int  host_open(int port, long baud, const char *line);
void host_exit(int level);
void host_cursor(int on);
void host_main_loop(unsigned times);
int  host_transfer(int upload, int proto, const char *file);
void host_set_terminal(int slot);
void host_hangup_line(void);
int  host_dial_number(const char *name, const char *number);
void host_reopen(void);

#endif
