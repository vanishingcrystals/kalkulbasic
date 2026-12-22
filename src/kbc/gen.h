/* gen.h - internal interface shared by gen_decl.c, gen_expr.c and gen_stmt.c */
#ifndef GEN_H
#define GEN_H
#include "kb.h"

#define KWOP(k) (100 + (k))

enum { SY_LOCAL, SY_PARAM, SY_GLOBAL, SY_CONST, SY_FIELD, SY_LOOP, SY_BINDER, SY_RESULT };

typedef struct Value {
    Type *ty;
    kint  i;
    double r;
    char *s; int slen;
} Value;

typedef struct Sym {
    int   k;
    char *name;
    Type *ty;
    char *cname;
    int   readonly;          /* V slots, loop counters, binders */
    int   ptr;               /* cname is a pointer: use (*cname) */
    int   rslot;             /* SY_RESULT: index + 1 */
    Value cval;              /* SY_CONST */
    Field *fld;              /* SY_FIELD */
    int   is_v;
    int   file, line;
} Sym;

typedef struct Scope {
    VEC(Sym *) syms;
    struct Scope *up;
} Scope;

typedef struct Ctl {
    int  kind;               /* 'L' loop, 'T' trap */
    int  id;
    int  lkind;              /* K_FOR, K_DO, K_WHILE, K_REPEAT, 'W' */
    int  has_guard, has_exit;
    int  used_brk, used_cont;
    int  wkind;              /* -1 for a plain W, 0..5 for W0..W5 */
    Buf  resets;             /* MU cursor resets, emitted on W entry */
} Ctl;

typedef struct Fn {
    Routine *r;
    Class   *cls;            /* owner of a method */
    int      kind;           /* R_SUB, R_FUNC, R_PLAN, R_MAIN, R_DTOR */
    Buf      decl;           /* hoisted declarations */
    Buf      init;           /* initialisation after declarations */
    Buf     *out;            /* where statements go */
    Buf      epi;            /* releases before returning */
    Buf     *pre;            /* prelude of the statement being generated */
    Scope   *scope;
    Scope   *rscope;          /* routine-level scope: DIM and Z slots */
    int      ind;
    int      tmpn;
    int      pooled;
    VEC(Ctl *) ctl;
    int      trap_depth;
    int      volat;          /* routine contains TRAP: locals are volatile */
    VEC(Sym *) results;      /* plan R slots */
    const char *where;       /* routine name for runtime messages */
    int      used_exit;
    Sym     *res;            /* FUNCTION result variable */
    int      line_file, line_no;
} Fn;

typedef struct X {
    char *c;
    Type *ty;
    int   lv;                /* assignable C lvalue */
    Sym  *root;              /* variable the lvalue is rooted in */
} X;

/* gen_decl.c */
extern Program *G_prog;
extern GenOpts *G_opts;
extern Buf G_lits, G_protos, G_globals, G_classes, G_funcs, G_types;
extern Scope *G_scope;
extern int G_nlits;
extern int G_mod;                 /* module being generated (file index), -1 for declarations */
Buf *funcs_buf(void);

Class   *find_class(const char *name);
Routine *find_routine(const char *name);
Routine *find_method(Class *c, const char *name);
int      class_is_a(Class *c, Class *anc);
int      class_implements(Class *c, Class *iface);
Field   *find_field(Class *c, const char *name);
Type    *resolve_ts(TypeSpec *ts, int allow_dims, kint *dims, int *ndims);
int      const_eval(Node *n, Value *v, Scope *s);
char    *mangle(const char *s);
const char *cty(Type *t);
const char *cty_param(Type *t, int byref, int plan);
const char *etype_ref(Type *elem);
const char *elem_cty(Type *elem);
const char *default_val(Type *t);
int      ty_eq(Type *a, Type *b);
int      ty_heap(Type *t);
int      is_num(Type *t);
int      is_intlike(Type *t);
Sym     *sym_new(int k, const char *name, Type *ty, const char *cname);
Sym     *scope_find(Scope *s, const char *name);
Sym     *scope_find_local(Scope *s, const char *name);
void     scope_add(Scope *s, Sym *y);
Scope   *scope_push(Scope *up);
char    *str_lit(const char *s, int len);
char    *routine_cname(Routine *r);
char    *fnptr_type(Routine *r, int as_obj_method);
int      name_leaves(const char *name);
int      name_lc(const char *name);
void     emit_init_value(Buf *b, const char *lhs, Type *t, kint *dims, int ndims, int ind);
void     emit_release(Buf *b, const char *lhs, Type *t, int ind);

/* gen_expr.c */
X     gen_expr(Fn *f, Node *n);
X     gen_lvalue(Fn *f, Node *n, int for_write);
char *gen_cond(Fn *f, Node *n);
char *conv(Fn *f, X x, Type *to, Node *at, const char *what);
int   assignable(Type *to, Type *from);
char *newtmp(Fn *f, Type *t);
int   has_effects(Fn *f, Node *n);
X     hold(Fn *f, X x);
Node *hold_indices(Fn *f, Node *n);
char *addr_of(X x);
void  note_leave(Fn *f, Node *at, const char *what);
void  note_impure(Fn *f, Node *at, const char *what);
Sym  *lookup(Fn *f, const char *name, Node *at);
void  emit(Fn *f, const char *fmtstr, ...);
char *gen_call_args(Fn *f, Routine *r, NodeVec *args, Node *at, int first_comma);
X     gen_routine_call(Fn *f, Routine *r, NodeVec *args, Node *at, const char *self);
void  emit_assign(Fn *f, X lv, X rhs, Node *at);
Ctl  *innermost_w(Fn *f);
void  emit_trap_drops(Fn *f, int upto);
void  gen_routine(Routine *r, Class *owner);
void  gen_main(NodeVec *top);
void  gen_block(Fn *f, Node *b);
void  gen_stmt(Fn *f, Node *s);
char *routine_proto(Routine *r);
Type *annot_type(const char *spec, int file, int line);
Sym  *declare_local(Fn *f, const char *name, Type *t, Node *at);
void  flush_pre(Fn *f, Buf *pre);
int   is_zslot(const char *name);
X     gen_cmd_public(Fn *f, int ci, NodeVec *args, Node *at);

#endif
