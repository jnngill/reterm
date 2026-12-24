/* PreScription compiler: one pass over the source, emitting stack bytecode. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <malloc.h>
#include <setjmp.h>
#include "script.h"

#define BI(id, k, a, b) { #id, k, a, b },
const bi_info bi_table[BI_COUNT] = {
#include "scbi.h"
};
#undef BI

#define CODE_MAX  60000U
#define MAX_SYMS  1200
#define MAX_FIX   800
#define MAX_CTRL  32
#define MAX_INC   4
#define NAME_LEN  24

enum { S_VAR, S_FUNC, S_LABEL };
enum { T_EOL, T_NUM, T_STR, T_ID, T_OP };
enum { C_IF, C_ELSE, C_WHILE, C_REPEAT, C_FOR, C_FUNC };
enum { OPC_NE = 256, OPC_LE, OPC_GE };

typedef struct {
    char name[NAME_LEN];
    unsigned char kind, defined, params;
    unsigned value;         /* variable index, or code address */
} sym_t;

typedef struct { unsigned at, sym; } fix_t;
typedef struct { int kind; unsigned a, b, v; } ctrl_t;
typedef struct { FILE *f; char name[20]; int line; } inc_t;

static sym_t far *syms;
static fix_t far *fixes;
static unsigned nsyms, nfix;
static unsigned char far *code;
static unsigned here, nvars;
static ctrl_t ctrl[MAX_CTRL];
static int nctrl;
static inc_t incs[MAX_INC];
static int ninc;
static sc_program *prog;
static int cur_func = -1;
static unsigned func_var;

static char line[512];
static const char *lp;
static int tok;
static double tok_num;
static char tok_str[256];
static int tok_len;
static int tok_op;
static char *err_out;
static jmp_buf bail;

static void fail(const char *msg, const char *detail)
{
    if (ninc > 0)
        sprintf(err_out, "%s(%d): %s%s%.30s", incs[ninc - 1].name, incs[ninc - 1].line,
                msg, detail[0] ? ": " : "", detail);
    else
        sprintf(err_out, "%s", msg);
    longjmp(bail, 1);
}

/* ---- emit ---- */

static void e8(unsigned v)
{
    if (here >= CODE_MAX)
        fail("Script too large", "");
    code[here++] = (unsigned char)v;
}

static void e16(unsigned v)
{
    e8(v & 0xFF);
    e8(v >> 8);
}

static void patch(unsigned at, unsigned v)
{
    code[at] = (unsigned char)v;
    code[at + 1] = (unsigned char)(v >> 8);
}

static unsigned jump(int op)
{
    unsigned at;
    e8(op);
    at = here;
    e16(0);
    return at;
}

static void emit_string(const char *s, int len)
{
    int i;
    e8(OP_PUSHS);
    e8(len);
    for (i = 0; i < len; i++)
        e8((unsigned char)s[i]);
}

static void emit_number(double v)
{
    const unsigned char *p = (const unsigned char *)&v;
    int i;
    if (v == (double)(int)v && v >= -32000.0 && v <= 32000.0) {
        e8(OP_PUSHI);
        e16((unsigned)(int)v);
        return;
    }
    e8(OP_PUSHN);
    for (i = 0; i < 8; i++)
        e8(p[i]);
}

/* ---- symbols ---- */

static int find_sym(const char *name)
{
    unsigned i;
    for (i = 0; i < nsyms; i++)
        if (_fstrcmp(syms[i].name, name) == 0)
            return (int)i;
    return -1;
}

static int add_sym(const char *name, int kind)
{
    sym_t far *s;
    if (nsyms >= MAX_SYMS)
        fail("Too many names", "");
    s = &syms[nsyms];
    _fstrncpy(s->name, name, NAME_LEN - 1);
    s->name[NAME_LEN - 1] = 0;
    s->kind = (unsigned char)kind;
    s->defined = 0;
    s->params = 0;
    s->value = 0;
    if (kind == S_VAR)
        s->value = nvars++;
    return (int)nsyms++;
}

/* Scripts may use a built-in's name for a variable of their own. */
static unsigned var_index(const char *name)
{
    int i = find_sym(name);
    if (i < 0)
        i = add_sym(name, S_VAR);
    if (syms[i].kind != S_VAR)
        fail("Name is not a variable", name);
    return syms[i].value;
}

static unsigned hidden_var(void)
{
    return nvars++;
}

static int find_bi(const char *name)
{
    int i;
    for (i = 0; i < BI_COUNT; i++)
        if (strcmp(bi_table[i].name, name) == 0)
            return i;
    return -1;
}

/* ---- lexer ---- */

static void next(void)
{
    char *o;
    while (*lp == ' ' || *lp == '\t')
        lp++;
    if (*lp == 0 || *lp == '%' || *lp == '\r' || *lp == '\n') {
        tok = T_EOL;
        return;
    }
    if (isdigit((unsigned char)*lp) || (*lp == '.' && isdigit((unsigned char)lp[1]))) {
        char *end;
        tok_num = strtod(lp, &end);
        lp = end;
        tok = T_NUM;
        return;
    }
    if (*lp == '"') {
        lp++;
        tok_len = 0;
        while (*lp && *lp != '"') {
            if (tok_len < 255)
                tok_str[tok_len++] = *lp;
            lp++;
        }
        if (*lp != '"')
            fail("Unterminated string", "");
        lp++;
        tok_str[tok_len] = 0;
        tok = T_STR;
        return;
    }
    if (isalpha((unsigned char)*lp)) {
        o = tok_str;
        while (isalnum((unsigned char)*lp) || *lp == '_') {
            if (o - tok_str < NAME_LEN - 1)
                *o++ = (char)toupper((unsigned char)*lp);
            lp++;
        }
        *o = 0;
        tok = T_ID;
        return;
    }
    tok = T_OP;
    tok_op = (unsigned char)*lp++;
    if (tok_op == '<' && *lp == '>') {
        tok_op = OPC_NE;
        lp++;
    } else if (tok_op == '<' && *lp == '=') {
        tok_op = OPC_LE;
        lp++;
    } else if (tok_op == '>' && *lp == '=') {
        tok_op = OPC_GE;
        lp++;
    }
}

static int is_op(int c) { return tok == T_OP && tok_op == c; }

static void expect(int c)
{
    char s[2];
    if (!is_op(c)) {
        s[0] = (char)c;
        s[1] = 0;
        fail("Expected", s);
    }
    next();
}

static void expect_eol(void)
{
    if (tok != T_EOL)
        fail("Unexpected text at end of line", tok == T_ID ? tok_str : "");
}

/* ---- expressions ---- */

static void expr(void);
static unsigned func_result_var(void);

/* Reads comma-separated arguments up to end of list. Returns the count. A
 * trailing comma is accepted, since the original scripts contain them. */
static int arg_list(int closer)
{
    int n = 0;
    for (;;) {
        if ((closer && is_op(closer)) || tok == T_EOL)
            break;
        expr();
        n++;
        if (!is_op(','))
            break;
        next();
    }
    return n;
}

static void var_ref_arg(void)
{
    int paren = is_op('(');
    if (paren)
        next();
    if (tok != T_ID)
        fail("Variable name expected", "");
    emit_number((double)var_index(tok_str));
    next();
    if (paren)
        expect(')');
}

static void call_bi(int id, int as_expr)
{
    const bi_info *b = &bi_table[id];
    int n = 0;

    if (b->kind == 'R' || b->kind == 'Q') {
        var_ref_arg();
        n = 1;
    } else if (b->max == 0) {
        if (is_op('(')) {
            next();
            expect(')');
        }
    } else if (is_op('(') && as_expr) {
        next();
        n = arg_list(')');
        expect(')');
    } else if (as_expr && b->min == 0) {
        n = 0;
    } else {
        n = arg_list(0);
    }
    if (n < b->min || n > b->max)
        fail("Wrong number of arguments for", b->name);
    e8(OP_BI);
    e8(id);
    e8(n);
}

/* True when the parenthesis at lp closes at the very end of the line, so
 * that PrintLn(x) is an argument list rather than an expression. */
static int paren_wraps_line(void)
{
    const char *p = lp;
    int depth = 1, instr = 0;
    for (; *p; p++) {
        if (*p == '"')
            instr = !instr;
        else if (instr)
            continue;
        else if (*p == '%')
            return 0;
        else if (*p == '(')
            depth++;
        else if (*p == ')' && --depth == 0) {
            for (p++; *p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'; p++)
                ;
            return *p == 0 || *p == '%';
        }
    }
    return 0;
}

static void call_user(int s)
{
    int n = 0, want = syms[s].params;
    unsigned addr = syms[s].value;
    if (is_op('(')) {
        next();
        n = arg_list(')');
        expect(')');
    }
    /* surplus arguments are dropped, and missing ones read as zero */
    while (n > want) {
        e8(OP_POP);
        n--;
    }
    while (n < want) {
        e8(OP_PUSHI);
        e16(0);
        n++;
    }
    e8(OP_CALL);
    e16(addr);
}

static void primary(void)
{
    int s, id;
    char name[NAME_LEN];

    if (tok == T_NUM) {
        emit_number(tok_num);
        next();
    } else if (tok == T_STR) {
        emit_string(tok_str, tok_len);
        next();
    } else if (is_op('(')) {
        next();
        expr();
        expect(')');
    } else if (tok == T_ID) {
        strcpy(name, tok_str);
        next();
        s = find_sym(name);
        if (s >= 0 && s == cur_func && !is_op('(')) {
            e8(OP_LOAD);
            e16(func_result_var());
        } else if (s >= 0 && syms[s].kind == S_FUNC) {
            call_user(s);
        } else if (s >= 0 && syms[s].kind == S_VAR) {
            e8(OP_LOAD);
            e16(syms[s].value);
        } else if ((id = find_bi(name)) >= 0 && bi_table[id].kind != 'C' && bi_table[id].kind != 'R') {
            call_bi(id, 1);
        } else {
            e8(OP_LOAD);
            e16(var_index(name));
        }
    } else {
        fail("Expression expected", "");
    }
}

static void unary(void)
{
    if (is_op('!')) {
        next();
        unary();
        e8(OP_NOT);
    } else if (is_op('-')) {
        next();
        unary();
        e8(OP_NEG);
    } else if (is_op('+')) {
        next();
        unary();
    } else {
        primary();
    }
}

static void term_expr(void)
{
    int op;
    unary();
    for (;;) {
        if (tok != T_OP)
            return;
        switch (tok_op) {
        case '*': op = OP_MUL; break;
        case '/': op = OP_DIV; break;
        case '\\': op = OP_MOD; break;
        case '&': op = OP_AND; break;
        case '^': op = OP_POW; break;
        default: return;
        }
        next();
        unary();
        e8(op);
    }
}

static void add_expr(void)
{
    int op;
    term_expr();
    for (;;) {
        if (tok != T_OP)
            return;
        switch (tok_op) {
        case '+': op = OP_ADD; break;
        case '-': op = OP_SUB; break;
        case '|': op = OP_OR; break;
        default: return;
        }
        next();
        term_expr();
        e8(op);
    }
}

static void expr(void)
{
    int op;
    add_expr();
    for (;;) {
        if (tok != T_OP)
            return;
        switch (tok_op) {
        case '=': op = OP_EQ; break;
        case OPC_NE: op = OP_NE; break;
        case '<': op = OP_LT; break;
        case '>': op = OP_GT; break;
        case OPC_LE: op = OP_LE; break;
        case OPC_GE: op = OP_GE; break;
        default: return;
        }
        next();
        add_expr();
        e8(op);
    }
}

/* ---- statements ---- */

static ctrl_t *push_ctrl(int kind)
{
    if (nctrl >= MAX_CTRL)
        fail("Blocks nested too deeply", "");
    ctrl[nctrl].kind = kind;
    return &ctrl[nctrl++];
}

static ctrl_t *top_ctrl(int kind, int kind2, const char *what)
{
    if (nctrl == 0 || (ctrl[nctrl - 1].kind != kind && ctrl[nctrl - 1].kind != kind2))
        fail("Unmatched", what);
    return &ctrl[nctrl - 1];
}

static void label_ref(const char *name, int op)
{
    int s = find_sym(name);
    unsigned at;
    if (s < 0)
        s = add_sym(name, S_LABEL);
    if (syms[s].kind != S_LABEL)
        fail("Not a label", name);
    at = jump(op);
    if (syms[s].defined) {
        patch(at, syms[s].value);
    } else {
        if (nfix >= MAX_FIX)
            fail("Too many forward jumps", "");
        fixes[nfix].at = at;
        fixes[nfix].sym = (unsigned)s;
        nfix++;
    }
}

/* A function may assign to its own name, Pascal style. */
static unsigned func_result_var(void)
{
    if (!syms[cur_func].defined) {
        syms[cur_func].defined = 1;
        func_var = hidden_var();
    }
    return func_var;
}

static void st_set(void)
{
    char name[NAME_LEN];
    int s, id;

    next();
    if (tok != T_ID)
        fail("Variable name expected", "");
    strcpy(name, tok_str);
    next();
    expect('=');
    expr();
    expect_eol();
    s = find_sym(name);
    id = find_bi(name);
    if (s >= 0 && s == cur_func) {
        e8(OP_STORE);
        e16(func_result_var());
    } else if (s < 0 && id >= 0 && bi_table[id].kind == 'S') {
        e8(OP_BISET);
        e8(id);
    } else {
        e8(OP_STORE);
        e16(var_index(name));
    }
}

static void st_function(void)
{
    char name[NAME_LEN], params[12][NAME_LEN];
    ctrl_t *c;
    int s, n = 0, i;

    next();
    if (tok != T_ID)
        fail("Function name expected", "");
    strcpy(name, tok_str);
    if (find_sym(name) >= 0)
        fail("Name already in use", name);
    next();
    expect('(');
    while (tok == T_ID) {
        if (n >= 12)
            fail("Too many parameters", "");
        strcpy(params[n++], tok_str);
        next();
        if (is_op(','))
            next();
    }
    expect(')');
    expect_eol();
    c = push_ctrl(C_FUNC);
    c->a = jump(OP_JMP);
    s = add_sym(name, S_FUNC);
    syms[s].value = here;
    syms[s].params = (unsigned char)n;
    cur_func = s;
    /* all variables are global, so parameters are too */
    for (i = n - 1; i >= 0; i--) {
        e8(OP_STORE);
        e16(var_index(params[i]));
    }
}

static void st_for(void)
{
    ctrl_t *c;
    unsigned v, lim, inc;

    next();
    if (tok != T_ID)
        fail("Variable name expected", "");
    v = var_index(tok_str);
    next();
    expect(',');
    expr();
    e8(OP_STORE);
    e16(v);
    expect(',');
    lim = hidden_var();
    inc = hidden_var();
    expr();
    e8(OP_STORE);
    e16(lim);
    if (is_op(',')) {
        next();
        expr();
    } else {
        e8(OP_PUSHI);
        e16(1);
    }
    e8(OP_STORE);
    e16(inc);
    expect_eol();
    c = push_ctrl(C_FOR);
    c->a = here;
    e8(OP_FORCHK);
    e16(v);
    e16(lim);
    e16(inc);
    c->b = here;
    e16(0);
    c->v = v;
}

static void st_next(void)
{
    ctrl_t *c = top_ctrl(C_FOR, C_FOR, "Next");
    unsigned inc;
    next();
    expect_eol();
    inc = code[c->a + 5] | ((unsigned)code[c->a + 6] << 8);
    e8(OP_LOAD);
    e16(c->v);
    e8(OP_LOAD);
    e16(inc);
    e8(OP_ADD);
    e8(OP_STORE);
    e16(c->v);
    e8(OP_JMP);
    e16(c->a);
    patch(c->b, here);
    nctrl--;
}

static void include_file(void);

static int statement_keyword(const char *w)
{
    ctrl_t *c;

    if (strcmp(w, "SET") == 0) {
        st_set();
    } else if (strcmp(w, "IF") == 0) {
        next();
        expr();
        expect_eol();
        c = push_ctrl(C_IF);
        c->a = jump(OP_JZ);
    } else if (strcmp(w, "ELSE") == 0) {
        unsigned at;
        c = top_ctrl(C_IF, C_IF, "Else");
        at = jump(OP_JMP);
        patch(c->a, here);
        c->a = at;
        c->kind = C_ELSE;
    } else if (strcmp(w, "ENDIF") == 0) {
        c = top_ctrl(C_IF, C_ELSE, "Endif");
        patch(c->a, here);
        nctrl--;
    } else if (strcmp(w, "WHILE") == 0) {
        unsigned top = here;
        next();
        expr();
        expect_eol();
        c = push_ctrl(C_WHILE);
        c->a = top;
        c->b = jump(OP_JZ);
    } else if (strcmp(w, "ENDWHILE") == 0) {
        c = top_ctrl(C_WHILE, C_WHILE, "EndWhile");
        e8(OP_JMP);
        e16(c->a);
        patch(c->b, here);
        nctrl--;
    } else if (strcmp(w, "REPEAT") == 0) {
        c = push_ctrl(C_REPEAT);
        c->a = here;
    } else if (strcmp(w, "UNTIL") == 0) {
        c = top_ctrl(C_REPEAT, C_REPEAT, "Until");
        next();
        expr();
        expect_eol();
        e8(OP_JZ);
        e16(c->a);
        nctrl--;
    } else if (strcmp(w, "FOR") == 0) {
        st_for();
    } else if (strcmp(w, "NEXT") == 0) {
        st_next();
    } else if (strcmp(w, "GOTO") == 0 || strcmp(w, "GOSUB") == 0) {
        int op = w[2] == 'T' ? OP_JMP : OP_GOSUB;
        next();
        if (tok != T_ID)
            fail("Label name expected", "");
        label_ref(tok_str, op);
    } else if (strcmp(w, "RETURN") == 0) {
        e8(OP_RETURN);
    } else if (strcmp(w, "FUNCTION") == 0) {
        st_function();
    } else if (strcmp(w, "ENDFUNC") == 0) {
        c = top_ctrl(C_FUNC, C_FUNC, "EndFunc");
        next();
        if (tok == T_EOL) {
            e8(OP_PUSHI);
            e16(0);
        } else {
            expr();
            expect_eol();
        }
        e8(OP_RET);
        patch(c->a, here);
        nctrl--;
        cur_func = -1;
    } else if (strcmp(w, "TERMINATE") == 0) {
        e8(OP_END);
    } else if (strcmp(w, "INCLUDE") == 0) {
        include_file();
    } else if (strcmp(w, "COMMENT") == 0) {
        next();
        if (tok != T_STR)
            fail("Comment text expected", "");
        if (prog->ncomments < SC_MAX_COMMENTS) {
            strncpy(prog->comments[prog->ncomments], tok_str, SC_COMMENT_LEN - 1);
            prog->comments[prog->ncomments][SC_COMMENT_LEN - 1] = 0;
            prog->ncomments++;
        }
    } else {
        return 0;
    }
    return 1;
}

static void statement(void)
{
    char word[NAME_LEN];
    const char *start;
    int s, id;

    lp = line;
    next();
    if (tok == T_EOL)
        return;
    if (is_op(':')) {
        next();
        if (tok != T_ID)
            fail("Label name expected", "");
        s = find_sym(tok_str);
        if (s < 0)
            s = add_sym(tok_str, S_LABEL);
        if (syms[s].kind != S_LABEL || syms[s].defined)
            fail("Label defined twice", tok_str);
        syms[s].defined = 1;
        syms[s].value = here;
        return;
    }
    if (tok != T_ID)
        fail("Statement expected", "");
    strcpy(word, tok_str);
    start = lp;
    s = find_sym(word);
    if (s >= 0 && syms[s].kind == S_FUNC) {
        next();
        call_user(s);
        expect_eol();
        e8(OP_POP);
        return;
    }
    if (statement_keyword(word))
        return;
    lp = start;
    id = find_bi(word);
    if (id < 0)
        fail("Unknown command", word);
    next();
    if (bi_table[id].kind == 'S' || bi_table[id].kind == 'V')
        fail("Use Set with", word);
    /* the original accepted "WriteAStr, 1,2,3,x" and "SetAttr = x" */
    if (is_op(',') || is_op('='))
        next();
    if (is_op('(') && paren_wraps_line()) {
        int n = 0;
        if (bi_table[id].kind == 'R' || bi_table[id].kind == 'Q') {
            call_bi(id, 1);
        } else {
            next();
            n = arg_list(')');
            expect(')');
            if (n < bi_table[id].min || n > bi_table[id].max)
                fail("Wrong number of arguments for", word);
            e8(OP_BI);
            e8(id);
            e8(n);
        }
    } else {
        call_bi(id, bi_table[id].kind == 'F');
    }
    if (tok != T_EOL)
        fail("Unexpected text at end of line", tok == T_ID ? tok_str : "");
    if (bi_table[id].kind == 'F' || bi_table[id].kind == 'Q')
        e8(OP_POP);
}

static void open_source(const char *name)
{
    if (ninc >= MAX_INC)
        fail("Includes nested too deeply", "");
    incs[ninc].f = fopen(name, "r");
    if (incs[ninc].f == NULL)
        fail("Cannot open", name);
    strncpy(incs[ninc].name, name, sizeof incs[0].name - 1);
    incs[ninc].name[sizeof incs[0].name - 1] = 0;
    incs[ninc].line = 0;
    ninc++;
}

static void include_file(void)
{
    char name[20], *o = name;
    while (*lp == ' ' || *lp == '\t')
        lp++;
    while (*lp && !isspace((unsigned char)*lp) && *lp != '%' && o - name < 19) {
        if (*lp != '"')
            *o++ = *lp;
        lp++;
    }
    *o = 0;
    open_source(name);
}

int sc_compile(const char *src, sc_program *p, char *err)
{
    unsigned i;
    int ok = 0;

    memset(p, 0, sizeof *p);
    prog = p;
    err_out = err;
    nsyms = nfix = here = nvars = 0;
    nctrl = ninc = 0;
    cur_func = -1;
    syms = (sym_t far *)_fmalloc(MAX_SYMS * sizeof(sym_t));
    fixes = (fix_t far *)_fmalloc(MAX_FIX * sizeof(fix_t));
    code = (unsigned char far *)_fmalloc(CODE_MAX + 16);
    if (syms == NULL || fixes == NULL || code == NULL) {
        strcpy(err, "Not enough memory to compile");
        goto done;
    }
    if (setjmp(bail) != 0)
        goto done;
    open_source(src);
    while (ninc > 0) {
        if (fgets(line, sizeof line, incs[ninc - 1].f) == NULL) {
            fclose(incs[ninc - 1].f);
            ninc--;
            continue;
        }
        incs[ninc - 1].line++;
        statement();
    }
    ninc = 0;
    if (nctrl > 0)
        fail("A block was never closed", "");
    e8(OP_END);
    for (i = 0; i < nfix; i++) {
        sym_t far *s = &syms[fixes[i].sym];
        if (!s->defined) {
            char n[NAME_LEN];
            _fstrcpy(n, s->name);
            fail("Label not defined", n);
        }
        patch(fixes[i].at, s->value);
    }
    p->code = code;
    p->code_len = here;
    p->nvars = nvars;
    code = NULL;
    ok = 1;
done:
    while (ninc > 0)
        fclose(incs[--ninc].f);
    if (syms != NULL) _ffree(syms);
    if (fixes != NULL) _ffree(fixes);
    if (code != NULL) _ffree(code);
    syms = NULL;
    fixes = NULL;
    code = NULL;
    return ok ? 0 : -1;
}

void sc_free(sc_program *p)
{
    if (p->code != NULL)
        _ffree(p->code);
    p->code = NULL;
}

static const char tsc_magic[4] = { 'R', 'T', 'S', '1' };

int sc_save(const char *path, const sc_program *p)
{
    FILE *f = fopen(path, "wb");
    unsigned i;
    if (f == NULL)
        return -1;
    fwrite(tsc_magic, 1, 4, f);
    fwrite(&p->code_len, 2, 1, f);
    fwrite(&p->nvars, 2, 1, f);
    fwrite(&p->ncomments, 2, 1, f);
    fwrite(p->comments, SC_COMMENT_LEN, SC_MAX_COMMENTS, f);
    for (i = 0; i < p->code_len; i++)
        fputc(p->code[i], f);
    return fclose(f);
}

int sc_load(const char *path, sc_program *p)
{
    FILE *f = fopen(path, "rb");
    char magic[4];
    unsigned i;
    int c;

    memset(p, 0, sizeof *p);
    if (f == NULL)
        return -1;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, tsc_magic, 4) != 0
        || fread(&p->code_len, 2, 1, f) != 1 || fread(&p->nvars, 2, 1, f) != 1
        || fread(&p->ncomments, 2, 1, f) != 1
        || fread(p->comments, SC_COMMENT_LEN, SC_MAX_COMMENTS, f) != SC_MAX_COMMENTS) {
        fclose(f);
        return -1;
    }
    p->code = (unsigned char far *)_fmalloc(p->code_len + 16);
    if (p->code == NULL) {
        fclose(f);
        return -1;
    }
    for (i = 0; i < p->code_len; i++) {
        if ((c = fgetc(f)) == EOF) {
            fclose(f);
            sc_free(p);
            return -1;
        }
        p->code[i] = (unsigned char)c;
    }
    fclose(f);
    return 0;
}
