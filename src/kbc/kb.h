/*
 * kb.h - shared definitions for kbc, the kalkuelBASIC compiler.
 *
 * Pipeline:  lex.c (preprocessor, ZUSE blocks, tokens, command merging)
 *         -> parse.c (AST)
 *         -> gen_decl.c, gen_expr.c, gen_stmt.c (types, checking, C output)
 *         -> main.c (drives the C compiler)
 */
#ifndef KB_H
#define KB_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>

#define KBC_VERSION "0.1.4"

typedef int64_t kint;

/* ------------------------------------------------------------------ util.c */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t m);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
char *fmt(const char *f, ...);
int   ieq(const char *a, const char *b);              /* ASCII case-insensitive */
char *upper(const char *s);

typedef struct { char *s; size_t n, cap; } Buf;
void bput(Buf *b, const char *s);
void bputn(Buf *b, const char *s, size_t n);
void bprintf(Buf *b, const char *f, ...);
void bfree(Buf *b);

#define VEC(T) struct { T *v; int n, cap; }
#define VPUSH(vec, x) do { if ((vec).n == (vec).cap) { (vec).cap = (vec).cap ? (vec).cap * 2 : 8; \
        (vec).v = xrealloc((vec).v, sizeof(*(vec).v) * (size_t)(vec).cap); } (vec).v[(vec).n++] = (x); } while (0)

extern int   kb_errors, kb_warnings;
extern int   kb_nofiles;
extern char **kb_filenames;
int  add_file(const char *name);
char *abs_path(const char *p);
uint64_t hash_text(uint64_t h, const char *s, size_t n);
void error_at(int file, int line, const char *f, ...);
void warn_at(int file, int line, const char *f, ...);

/* ------------------------------------------------------------------ tokens */
enum {
    T_EOF, T_NL, T_IDENT, T_INT, T_REAL, T_STR, T_KW, T_OP, T_CMD, T_SWORD, T_ANNOT
};

enum {   /* operators */
    O_LP = 1, O_RP, O_COMMA, O_COLON, O_SEMI, O_EQ, O_NE, O_LT, O_GT, O_LE, O_GE,
    O_PLUS, O_MINUS, O_STAR, O_SLASH, O_BSLASH, O_CARET, O_AMP, O_DOT, O_YIELDS, O_GUARD,
    O_LBRACE, O_RBRACE, O_DOTDOT, O_QUEST, O_PLUSEQ, O_MINUSEQ, O_STAREQ, O_SLASHEQ,
    O_BSLASHEQ, O_AMPEQ, O_AT
};

enum {   /* keywords */
    K_NONE, K_AND, K_ANDALSO, K_AS, K_ASSERT, K_BASE, K_BIT, K_BITS, K_BOOLEAN, K_BYREF, K_BYVAL,
    K_CASE, K_CONST, K_CONTINUE, K_DECLARE, K_DELETE, K_DESTRUCTOR, K_DIM, K_DO, K_DOUBLE,
    K_ELSE, K_ELSEIF, K_END, K_ENDIF, K_ENUM, K_EXIT, K_EXTENDS, K_FALSE, K_FIN, K_FOR,
    K_FUNCTION, K_IF, K_IMPLEMENTS, K_IN, K_INPUT, K_INTEGER, K_IS, K_LEAVE, K_LEAVEIFERROR,
    K_LET, K_LIT, K_LOOP, K_MOD, K_NEWL, K_NEWLC, K_NEXT, K_NOT, K_NOTHING, K_OR, K_ORELSE,
    K_PANIC, K_PLAN, K_POP, K_POPANDDESTROY, K_PRESERVE, K_PRINT, K_PUSHL, K_REAL, K_REDIM,
    K_REPEAT, K_RETURN, K_SELECT, K_SHARED, K_SHL, K_SHR, K_STEP, K_STRING, K_SUB, K_TBUF,
    K_THEN, K_THIS, K_TO, K_TRAP, K_TRAPD, K_TRUE, K_TYPE, K_UNTIL, K_WEND, K_WHILE, K_XOR,
    K_ENDWHILE, K_ENDFUNCTION, K_ENDSUB, K_ENDTYPE,
    K__COUNT
};

typedef struct Tok {
    int   kind;
    int   id;           /* keyword or operator id, command index for T_CMD */
    char *text;         /* identifier / keyword text as written, annotation spec */
    char *s; int slen;  /* string literal bytes */
    kint  ival;         /* integer literal; S1.n width for T_SWORD */
    double rval;
    int   file, line;
    int   spaced;       /* whitespace before this token */
} Tok;

typedef VEC(Tok) TokVec;

typedef struct {
    int target_win, target_mac, target_linux, target_bsd;
    const char **defines; int ndefines;
    char **incdirs; int nincdirs;
} LexOpts;

int  lex_program(const char *path, TokVec *out, LexOpts *opts);
char *zuse_expand_file(const char *path);            /* kbc -zeilen */

/* ------------------------------------------------------------------ command table */
enum { C_STMT, C_FUNC };
enum { F_LEAVE = 1, F_IMPURE = 2, F_SPECIAL = 4 };
typedef struct Cmd {
    const char *name;     /* upper case, words separated by one space */
    int kind;
    const char *params;   /* i int, r real, n numeric, s string, b bool, p printable, S string var, ? optional after */
    char ret;             /* v i r s b N(numeric like args) */
    int flags;
    const char *cfunc;
    const char *help;     /* parameter names for the keyword file */
} Cmd;
extern const Cmd kb_cmds[];
extern const int kb_ncmds;
int  cmd_lookup_words(char **words, int nwords);      /* exact, multi word */
int  cmd_find_func(const char *name, int nargs);
int  cmd_is_word(const char *name);
void dump_keywords(FILE *f);
const char *kw_name(int k);

/* ------------------------------------------------------------------ types */
typedef struct Class Class;
typedef struct Routine Routine;
typedef struct Node Node;

enum { TY_VOID, TY_INT, TY_REAL, TY_BOOL, TY_STR, TY_BITS, TY_ARR, TY_REC, TY_OBJ, TY_TUPLE, TY_NOTHING, TY_ERR };

typedef struct Type {
    int   k;
    int   bits;          /* TY_BITS width */
    kint  max;           /* TY_STR: TBUF(n) limit, 0 when unbounded */
    struct Type *elem;   /* TY_ARR element */
    int   rank;          /* TY_ARR rank */
    Class *cls;          /* TY_REC / TY_OBJ */
    Routine *plan;       /* TY_TUPLE: plan with several results */
    const char *ename;   /* enum alias name, for messages */
} Type;

extern Type *ty_void, *ty_int, *ty_real, *ty_bool, *ty_str, *ty_nothing, *ty_err;
Type *ty_bitsn(int n);
Type *ty_tbuf(kint n);
Type *ty_array(Type *elem, int rank);
const char *ty_name(Type *t);

/* ------------------------------------------------------------------ AST */
typedef VEC(Node *) NodeVec;

enum {
    /* expressions */
    E_INT, E_REAL, E_STR, E_BOOL, E_NOTHING, E_NAME, E_CALL, E_FIELD, E_COMP, E_BITSEL,
    E_UN, E_BIN, E_NEWL, E_QUANT, E_THIS, E_BASE, E_ANNOT, E_CMDFN, E_IN,
    E_HELD,              /* made by gen_expr.c: a value already worked out, its X in sym */
    /* statements */
    S_BLOCK, S_DIM, S_REDIM, S_CONST, S_ENUM, S_ASSIGN, S_YIELD, S_GUARD, S_CALL, S_IF,
    S_SELECT, S_FOR, S_WHILE, S_DO, S_REPEAT, S_W, S_FIN, S_EXIT, S_CONTINUE, S_PRINT,
    S_INPUT, S_RETURN, S_LEAVE, S_LEAVEIFERR, S_TRAP, S_PUSHL, S_POP, S_PANIC, S_ASSERT,
    S_DELETE, S_CMD, S_END, S_ROUTINE, S_TYPE, S_NOP
};

enum { Q_ALL, Q_ANY, Q_COUNT, Q_THE, Q_HAT, Q_HATHAT, Q_MU, Q_UM };

/* type syntax as parsed, resolved later */
typedef struct TypeSpec {
    int   base;          /* K_INTEGER, K_REAL, K_BOOLEAN, K_STRING, K_BIT, K_BITS, K_TBUF, 0 = named */
    char *name;          /* named type */
    Node *arg;           /* BITS(n) / TBUF(n) */
    int   swidth;        /* S1.n */
    Node *dims[4]; int ndims;    /* m x n x T */
    int   rank;          /* a() / a(,) in parameters */
    int   line, file;
} TypeSpec;

typedef struct Decl {      /* one name in DIM, a parameter, a field, a plan slot */
    char *name;
    char *alias;           /* PLAN V0 alias */
    TypeSpec *ts;
    NodeVec bounds;        /* DIM a(9, 9) */
    int   dyn;             /* DIM a() */
    int   byref, byval;
    Node *init;
    int   line, file;
} Decl;
typedef VEC(Decl *) DeclVec;

struct Node {
    int   k;
    int   file, line;
    Type *ty;
    Node *a, *b, *c, *d;
    NodeVec list, list2;
    char *name;
    kint  ival;
    double rval;
    char *s; int slen;
    int   op;
    int   flag, flag2;
    TypeSpec *ts;
    DeclVec decls;
    Routine *rt;           /* S_ROUTINE */
    Class *cls;            /* S_TYPE */
    int   cmd;
    int   id;
    void *sym;             /* resolved symbol, set by gen.c */
};

/* routines and user types, filled by parse.c, completed by gen.c */
enum { R_SUB, R_FUNC, R_PLAN, R_MAIN, R_DTOR };

struct Routine {
    int   kind;
    char *name;
    Class *owner;
    DeclVec params;
    DeclVec results;      /* PLAN R slots */
    TypeSpec *rets;       /* FUNCTION ... AS T */
    Type *ret;
    Node *body;
    int   is_decl;        /* DECLARE in an M type */
    int   file, line;
    /* filled by gen.c */
    Type **ptypes;
    Type **rtypes;
    int   may_leave, leave_line;
    const char *leave_what;
    int   has_trap;
    int   slot;
    char *cname;
    int   is_lc;
    VEC(Routine *) plan_calls;
    int   mark;
    int   generated;
};

typedef struct Field { char *name; Type *ty; Class *owner; TypeSpec *ts; int line, file; kint dims[4]; int ndims; } Field;

struct Class {
    char *name;
    int   kind;           /* 'T','C','R','M', builtins 'B' (CBase) 'A' (CActive), 'E' enum */
    char *parent_name;
    Node *prio;
    VEC(char *) iface_names;
    DeclVec field_decls;
    VEC(Routine *) methods;
    Routine *dtor;
    int   file, line;
    /* filled by gen.c */
    Class *parent;
    VEC(Class *) ifaces;
    VEC(Field *) fields;
    VEC(Routine *) slots;     /* virtual slots, C/R/A kinds */
    Type *ty;
    int   state;              /* 0 new, 1 resolving, 2 done */
    int   is_active;
    kint  priority;
    int   has_heap;           /* T records needing copy/release */
    NodeVec enum_items;       /* 'E' */
};

typedef struct Program {
    NodeVec top;              /* top-level statements in order */
    VEC(Routine *) routines;
    VEC(Class *) classes;
} Program;

Program *parse_program(TokVec *toks);

/* ------------------------------------------------------------------ gen.c */
typedef struct GenOpts {
    int target_win;
    int no_line_info;
    int debug_lines;      /* -g: #line directives so a debugger shows .kb lines */
    int split;            /* -modules: one C file per source file */
} GenOpts;
int gen_program(Program *p, const char *main_file, Buf *out, GenOpts *o);

/* -modules: the program as a shared header and one C text per module */
typedef struct Module { char *name; Buf text; } Module;
int gen_modules(Buf *header, Module **mods, int *nmods);

#endif
