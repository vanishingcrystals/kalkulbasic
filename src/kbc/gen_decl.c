/*
 * gen_decl.c - types, user types and classes, routine signatures, constant
 * folding, and assembly of the final C translation unit.
 */
#include "gen.h"
#include <ctype.h>
#include <math.h>

Program *G_prog;
GenOpts *G_opts;
Buf G_lits, G_protos, G_globals, G_classes, G_funcs, G_types;
Scope *G_scope;
int G_nlits;
int G_mod = -1;

/* -modules: literals and routine bodies are collected per source file */
static Buf *G_mlits, *G_mfuncs;
static int *G_mnlits;
static int G_nmods;

static void mod_grow(int m)
{
    int n = m + 1, i;
    if (n <= G_nmods) return;
    G_mlits = xrealloc(G_mlits, sizeof(Buf) * (size_t)n);
    G_mfuncs = xrealloc(G_mfuncs, sizeof(Buf) * (size_t)n);
    G_mnlits = xrealloc(G_mnlits, sizeof(int) * (size_t)n);
    for (i = G_nmods; i < n; i++) {
        memset(&G_mlits[i], 0, sizeof(Buf));
        memset(&G_mfuncs[i], 0, sizeof(Buf));
        G_mnlits[i] = 0;
    }
    G_nmods = n;
}

Buf *funcs_buf(void)
{
    if (!G_opts->split || G_mod < 0) return &G_funcs;
    mod_grow(G_mod);
    return &G_mfuncs[G_mod];
}

/* "static " in front of everything is right for one translation unit; with
   -modules the routines and class tables are shared between files */
static const char *SC(void) { return G_opts && G_opts->split ? "" : "static "; }

Type *ty_void, *ty_int, *ty_real, *ty_bool, *ty_str, *ty_nothing, *ty_err;
static Type *bits_cache[65];
static Class *cls_cbase, *cls_cactive;

/* ------------------------------------------------------------------ types */

static Type *ty_new(int k)
{
    Type *t = xcalloc(1, sizeof *t);
    t->k = k;
    return t;
}

Type *ty_bitsn(int n)
{
    if (n < 1) n = 1;
    if (n > 64) n = 64;
    if (!bits_cache[n]) { bits_cache[n] = ty_new(TY_BITS); bits_cache[n]->bits = n; }
    return bits_cache[n];
}

Type *ty_tbuf(kint n) { Type *t = ty_new(TY_STR); t->max = n; return t; }
Type *ty_array(Type *elem, int rank) { Type *t = ty_new(TY_ARR); t->elem = elem; t->rank = rank; return t; }

const char *ty_name(Type *t)
{
    if (!t) return "?";
    switch (t->k) {
    case TY_VOID: return "nothing";
    case TY_INT: return t->ename ? t->ename : "INTEGER";
    case TY_REAL: return "REAL";
    case TY_BOOL: return "BOOLEAN";
    case TY_STR: return t->max ? fmt("TBUF(%lld)", (long long)t->max) : "STRING";
    case TY_BITS: return t->bits == 1 ? "BIT" : fmt("BITS(%d)", t->bits);
    case TY_ARR: {
        Buf b = {0, 0, 0};
        int i;
        bput(&b, "array(");
        for (i = 1; i < t->rank; i++) bput(&b, ",");
        bprintf(&b, ") of %s", ty_name(t->elem));
        return b.s;
    }
    case TY_REC: case TY_OBJ: return t->cls->name;
    case TY_TUPLE: return fmt("the results of PLAN %s", t->plan->name);
    case TY_NOTHING: return "NOTHING";
    }
    return "an invalid type";
}

int ty_eq(Type *a, Type *b)
{
    if (a == b) return 1;
    if (!a || !b || a->k != b->k) return 0;
    switch (a->k) {
    case TY_BITS: return a->bits == b->bits;
    case TY_ARR: return a->rank == b->rank && ty_eq(a->elem, b->elem);
    case TY_REC: case TY_OBJ: return a->cls == b->cls;
    case TY_TUPLE: return a->plan == b->plan;
    }
    return 1;
}

int ty_heap(Type *t)
{
    switch (t->k) {
    case TY_STR: case TY_ARR: case TY_OBJ: return 1;
    case TY_REC: return t->cls->has_heap;
    case TY_TUPLE: return 1;
    }
    return 0;
}

int is_num(Type *t) { return t->k == TY_INT || t->k == TY_REAL || t->k == TY_BITS; }
int is_intlike(Type *t) { return t->k == TY_INT || t->k == TY_BITS; }

char *mangle(const char *s)
{
    Buf b = {0, 0, 0};
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (isalnum(c)) bputn(&b, (const char *)&c, 1);
        else if (c == '_') bput(&b, "__");
        else if (c == '$') bput(&b, "_S");
        else if (c == '#') bput(&b, "_R");
        else if (c == '%') bput(&b, "_I");
        else bprintf(&b, "_x%02X", c);
    }
    return b.s ? b.s : xstrdup("_");
}

const char *cty(Type *t)
{
    switch (t->k) {
    case TY_INT: return "kb_int";
    case TY_REAL: return "kb_real";
    case TY_BOOL: return "int";
    case TY_STR: return "kb_str *";
    case TY_BITS: return "kb_bits";
    case TY_ARR: return "kb_arr *";
    case TY_REC: return fmt("struct kbT_%s", mangle(t->cls->name));
    case TY_OBJ: return "kb_obj *";
    case TY_TUPLE: return fmt("struct kbR_%s", mangle(t->plan->name));
    case TY_VOID: return "void";
    case TY_NOTHING: return "kb_obj *";
    }
    return "int";
}

/* C type of a parameter */
const char *cty_param(Type *t, int byref, int plan)
{
    if (t->k == TY_ARR) return plan ? "kb_arr *" : "kb_arr **";
    if (t->k == TY_REC) return fmt("%s *", cty(t));
    if (byref && !plan) return fmt("%s*", cty(t));
    return cty(t);
}

const char *etype_ref(Type *e)
{
    switch (e->k) {
    case TY_INT: return "&kb_et_int";
    case TY_REAL: return "&kb_et_real";
    case TY_BOOL: return "&kb_et_bool";
    case TY_BITS: return e->bits <= 8 ? "&kb_et_bits8" : e->bits <= 16 ? "&kb_et_bits16" : e->bits <= 32 ? "&kb_et_bits32" : "&kb_et_bits";
    case TY_STR: return "&kb_et_str";
    case TY_OBJ: return "&kb_et_obj";
    case TY_REC: return fmt("&kbe_%s", mangle(e->cls->name));
    }
    return "&kb_et_int";
}

/* C type of an array element as stored */
const char *elem_cty(Type *e)
{
    if (e->k == TY_BITS) return e->bits <= 8 ? "uint8_t" : e->bits <= 16 ? "uint16_t" : e->bits <= 32 ? "uint32_t" : "kb_bits";
    return cty(e);
}

const char *default_val(Type *t)
{
    switch (t->k) {
    case TY_STR: return "kb_empty";
    case TY_ARR: case TY_OBJ: case TY_NOTHING: return "NULL";
    case TY_REAL: return "0.0";
    }
    return "0";
}

void emit_init_value(Buf *b, const char *lhs, Type *t, kint *dims, int nd, int ind)
{
    bprintf(b, "%*s", ind * 4, "");
    switch (t->k) {
    case TY_REC: bprintf(b, "kbi_%s((void *)&%s);\n", mangle(t->cls->name), lhs); return;
    case TY_TUPLE: bprintf(b, "kbi_R_%s((void *)&%s);\n", mangle(t->plan->name), lhs); return;
    case TY_ARR:
        if (nd > 0) {
            int i;
            bprintf(b, "%s = kb_arr_new(%s, %d", lhs, etype_ref(t->elem), t->rank);
            for (i = 0; i < 4; i++) bprintf(b, ", %lld", (long long)(i < nd ? dims[i] : 0));
            bput(b, ");\n");
        } else
            bprintf(b, "%s = NULL;\n", lhs);
        return;
    }
    bprintf(b, "%s = %s;\n", lhs, default_val(t));
}

void emit_release(Buf *b, const char *lhs, Type *t, int ind)
{
    switch (t->k) {
    case TY_STR: bprintf(b, "%*skb_str_release(%s);\n", ind * 4, "", lhs); break;
    case TY_ARR: bprintf(b, "%*skb_arr_release(%s);\n", ind * 4, "", lhs); break;
    case TY_OBJ: bprintf(b, "%*skb_obj_release(%s);\n", ind * 4, "", lhs); break;
    case TY_REC: if (t->cls->has_heap) bprintf(b, "%*skbrl_%s((void *)&%s);\n", ind * 4, "", mangle(t->cls->name), lhs); break;
    case TY_TUPLE: bprintf(b, "%*skbrl_R_%s((void *)&%s);\n", ind * 4, "", mangle(t->plan->name), lhs); break;
    }
}

/* releases a field and leaves it empty: a record that has been released may be
   released again, when the call that was to fill it leaves instead */
static void emit_drop(Buf *b, const char *lhs, Type *t)
{
    emit_release(b, lhs, t, 1);
    if (t->k == TY_STR || t->k == TY_ARR || t->k == TY_OBJ) bprintf(b, "    %s = %s;\n", lhs, default_val(t));
}

/* ------------------------------------------------------------------ symbols */

Sym *sym_new(int k, const char *name, Type *ty, const char *cname)
{
    Sym *s = xcalloc(1, sizeof *s);
    s->k = k;
    s->name = xstrdup(name);
    s->ty = ty;
    s->cname = cname ? xstrdup(cname) : NULL;
    return s;
}

Scope *scope_push(Scope *up)
{
    Scope *s = xcalloc(1, sizeof *s);
    s->up = up;
    return s;
}

void scope_add(Scope *s, Sym *y) { VPUSH(s->syms, y); }

Sym *scope_find_local(Scope *s, const char *name)
{
    int i;
    for (i = s->syms.n - 1; i >= 0; i--) if (strcmp(s->syms.v[i]->name, name) == 0) return s->syms.v[i];
    return NULL;
}

Sym *scope_find(Scope *s, const char *name)
{
    for (; s; s = s->up) {
        Sym *y = scope_find_local(s, name);
        if (y) return y;
    }
    return NULL;
}

char *str_lit(const char *s, int len)
{
    Buf b = {0, 0, 0};
    int i, id, per_mod = G_opts && G_opts->split && G_mod >= 0;
    char *nm;
    if (per_mod) {
        mod_grow(G_mod);
        id = G_mnlits[G_mod]++;
        nm = fmt("kbl%d_%d", G_mod, id);
    } else {
        id = G_nlits++;
        nm = fmt("kbl_%d", id);
    }
    bprintf(&b, "KB_LIT(%s, \"", nm);
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"' || c == '\\') bprintf(&b, "\\%c", c);
        else if (c == '?') bput(&b, "\\?");
        else if (c >= 32 && c < 127) bputn(&b, (const char *)&c, 1);
        else bprintf(&b, "\\%03o", c);
    }
    bput(&b, "\");\n");
    bput(per_mod ? &G_mlits[G_mod] : &G_lits, b.s);
    bfree(&b);
    return fmt("KB_S(%s)", nm);
}

int name_leaves(const char *n)
{
    size_t L = strlen(n);
    if (L > 1 && n[L - 1] == 'L') return 1;
    if (L > 2 && n[L - 2] == 'L' && n[L - 1] == 'C') return 1;
    return 0;
}

int name_lc(const char *n)
{
    size_t L = strlen(n);
    return L > 2 && n[L - 2] == 'L' && n[L - 1] == 'C';
}

/* ------------------------------------------------------------------ lookup tables */

Class *find_class(const char *name)
{
    int i;
    if (strcmp(name, "CBase") == 0) return cls_cbase;
    if (strcmp(name, "CActive") == 0) return cls_cactive;
    for (i = 0; i < G_prog->classes.n; i++) if (strcmp(G_prog->classes.v[i]->name, name) == 0) return G_prog->classes.v[i];
    return NULL;
}

Routine *find_routine(const char *name)
{
    int i;
    for (i = 0; i < G_prog->routines.n; i++) if (strcmp(G_prog->routines.v[i]->name, name) == 0) return G_prog->routines.v[i];
    return NULL;
}

Routine *find_method(Class *c, const char *name)
{
    int i;
    for (; c; c = c->parent) {
        for (i = 0; i < c->methods.n; i++) if (strcmp(c->methods.v[i]->name, name) == 0) return c->methods.v[i];
        if (c->kind == 'M') break;
    }
    return NULL;
}

int class_is_a(Class *c, Class *anc)
{
    for (; c; c = c->parent) if (c == anc) return 1;
    return 0;
}

int class_implements(Class *c, Class *iface)
{
    int i;
    for (; c; c = c->parent)
        for (i = 0; i < c->ifaces.n; i++) if (c->ifaces.v[i] == iface) return 1;
    return 0;
}

Field *find_field(Class *c, const char *name)
{
    int i;
    for (; c; c = c->parent)
        for (i = 0; i < c->fields.n; i++) if (strcmp(c->fields.v[i]->name, name) == 0) return c->fields.v[i];
    return NULL;
}

/* ------------------------------------------------------------------ constants */

static int cv_num(Value *v, double *d) { if (v->ty->k == TY_INT || v->ty->k == TY_BOOL) { *d = (double)v->i; return 1; } if (v->ty->k == TY_REAL) { *d = v->r; return 1; } return 0; }

int const_eval(Node *n, Value *v, Scope *s)
{
    Value a, b;
    memset(v, 0, sizeof *v);
    switch (n->k) {
    case E_INT: v->ty = ty_int; v->i = n->ival; return 1;
    case E_REAL: v->ty = ty_real; v->r = n->rval; return 1;
    case E_BOOL: v->ty = ty_bool; v->i = n->ival; return 1;
    case E_STR: v->ty = ty_str; v->s = n->s; v->slen = n->slen; return 1;
    case E_NAME: {
        Sym *y = scope_find(s ? s : G_scope, n->name);
        if (!y && s) y = scope_find(G_scope, n->name);
        if (y && y->k == SY_CONST) { *v = y->cval; return 1; }
        return 0;
    }
    case E_UN:
        if (!const_eval(n->a, &a, s)) return 0;
        if (n->op == O_MINUS) {
            if (a.ty->k == TY_INT) { if (a.i == INT64_MIN) return 0; v->ty = ty_int; v->i = -a.i; return 1; }
            if (a.ty->k == TY_REAL) { v->ty = ty_real; v->r = -a.r; return 1; }
            return 0;
        }
        if (n->op == O_PLUS) { *v = a; return a.ty->k == TY_INT || a.ty->k == TY_REAL; }
        if (n->op == KWOP(K_NOT)) {
            if (a.ty->k == TY_BOOL) { v->ty = ty_bool; v->i = !a.i; return 1; }
            if (a.ty->k == TY_INT) { v->ty = ty_int; v->i = ~a.i; return 1; }
        }
        return 0;
    case E_BIN: {
        double x, y;
        if (!const_eval(n->a, &a, s) || !const_eval(n->b, &b, s)) return 0;
        if (n->op == O_AMP || (n->op == O_PLUS && a.ty->k == TY_STR && b.ty->k == TY_STR)) {
            char *ss;
            if (a.ty->k != TY_STR || b.ty->k != TY_STR) return 0;
            ss = xmalloc((size_t)(a.slen + b.slen) + 1);
            memcpy(ss, a.s, (size_t)a.slen);
            memcpy(ss + a.slen, b.s, (size_t)b.slen);
            v->ty = ty_str; v->s = ss; v->slen = a.slen + b.slen;
            return 1;
        }
        if (a.ty->k == TY_INT && b.ty->k == TY_INT) {
            kint p = a.i, q = b.i, r;
            v->ty = ty_int;
            switch (n->op) {
            case O_PLUS: if ((q > 0 && p > INT64_MAX - q) || (q < 0 && p < INT64_MIN - q)) return 0; r = p + q; break;
            case O_MINUS: if ((q < 0 && p > INT64_MAX + q) || (q > 0 && p < INT64_MIN + q)) return 0; r = p - q; break;
            case O_STAR: if (p && q && (p > INT64_MAX / (q < 0 ? -q : q) || p < -(INT64_MAX / (q < 0 ? -q : q)))) return 0; r = p * q; break;
            case O_BSLASH: if (!q) return 0; r = p / q; break;
            case KWOP(K_MOD): if (!q) return 0; r = p % q; break;
            case KWOP(K_AND): r = p & q; break;
            case KWOP(K_OR): r = p | q; break;
            case KWOP(K_XOR): r = p ^ q; break;
            case KWOP(K_SHL): r = (q < 0 || q > 63) ? 0 : (kint)((uint64_t)p << q); break;
            case KWOP(K_SHR): r = (q < 0 || q > 63) ? 0 : p >> q; break;
            case O_SLASH: if (!q) return 0; v->ty = ty_real; v->r = (double)p / (double)q; return 1;
            case O_EQ: v->ty = ty_bool; v->i = p == q; return 1;
            case O_NE: v->ty = ty_bool; v->i = p != q; return 1;
            case O_LT: v->ty = ty_bool; v->i = p < q; return 1;
            case O_GT: v->ty = ty_bool; v->i = p > q; return 1;
            case O_LE: v->ty = ty_bool; v->i = p <= q; return 1;
            case O_GE: v->ty = ty_bool; v->i = p >= q; return 1;
            default: return 0;
            }
            v->i = r;
            return 1;
        }
        if (a.ty->k == TY_BOOL && b.ty->k == TY_BOOL) {
            v->ty = ty_bool;
            switch (n->op) {
            case KWOP(K_AND): case KWOP(K_ANDALSO): v->i = a.i && b.i; return 1;
            case KWOP(K_OR): case KWOP(K_ORELSE): v->i = a.i || b.i; return 1;
            case KWOP(K_XOR): v->i = a.i != b.i; return 1;
            case O_EQ: v->i = a.i == b.i; return 1;
            case O_NE: v->i = a.i != b.i; return 1;
            }
            return 0;
        }
        if (cv_num(&a, &x) && cv_num(&b, &y) && a.ty->k != TY_BOOL && b.ty->k != TY_BOOL) {
            v->ty = ty_real;
            switch (n->op) {
            case O_PLUS: v->r = x + y; return 1;
            case O_MINUS: v->r = x - y; return 1;
            case O_STAR: v->r = x * y; return 1;
            case O_SLASH: v->r = x / y; return 1;
            case O_CARET: v->r = pow(x, y); return 1;
            case O_EQ: v->ty = ty_bool; v->i = x == y; return 1;
            case O_NE: v->ty = ty_bool; v->i = x != y; return 1;
            case O_LT: v->ty = ty_bool; v->i = x < y; return 1;
            case O_GT: v->ty = ty_bool; v->i = x > y; return 1;
            case O_LE: v->ty = ty_bool; v->i = x <= y; return 1;
            case O_GE: v->ty = ty_bool; v->i = x >= y; return 1;
            }
        }
        return 0;
    }
    }
    return 0;
}

static kint const_int(Node *n, Scope *s, const char *what)
{
    Value v;
    if (!const_eval(n, &v, s) || v.ty->k != TY_INT) {
        error_at(n->file, n->line, "%s must be an INTEGER constant", what);
        return 1;
    }
    return v.i;
}

/* ------------------------------------------------------------------ type specs */

Type *resolve_ts(TypeSpec *ts, int allow_dims, kint *dims, int *ndims)
{
    Type *t = ty_err;
    int i;
    if (!ts) return ty_err;
    switch (ts->base) {
    case K_INTEGER: t = ty_int; break;
    case K_REAL: t = ty_real; break;
    case K_BOOLEAN: t = ty_bool; break;
    case K_STRING: t = ty_str; break;
    case K_BIT: t = ty_bitsn(1); break;
    case K_BITS: {
        kint w = ts->swidth ? ts->swidth : const_int(ts->arg, NULL, "the width in BITS(n)");
        if (w < 1 || w > 64) { error_at(ts->file, ts->line, "BITS(%lld): the width must be 1 to 64", (long long)w); w = 64; }
        t = ty_bitsn((int)w);
        break;
    }
    case K_TBUF: {
        kint m = const_int(ts->arg, NULL, "the length in TBUF(n)");
        if (m < 1) { error_at(ts->file, ts->line, "TBUF(%lld): the maximum length must be at least 1", (long long)m); m = 1; }
        t = ty_tbuf(m);
        break;
    }
    case 0: {
        Class *c = find_class(ts->name);
        if (!c) { error_at(ts->file, ts->line, "unknown type %s", ts->name); return ty_err; }
        t = c->ty ? c->ty : ty_err;
        break;
    }
    }
    if (ts->ndims) {
        if (!allow_dims) error_at(ts->file, ts->line, "a size (m x T) is not allowed here");
        for (i = 0; i < ts->ndims; i++) {
            kint d = const_int(ts->dims[i], NULL, "an array size");
            if (d < 0) { error_at(ts->file, ts->line, "array size %lld is negative", (long long)d); d = 0; }
            if (dims) dims[i] = d;
        }
        if (ndims) *ndims = ts->ndims;
        return ty_array(t, ts->ndims);
    }
    if (ts->rank) return ty_array(t, ts->rank);
    return t;
}

/* ------------------------------------------------------------------ classes */

static int check_prefix(const char *name, const char *allowed)
{
    return name[0] && strchr(allowed, name[0]) && isupper((unsigned char)name[1]);
}

static Routine *builtin_slot(const char *name, int kind, Type **ptypes, int np, Type *ret)
{
    Routine *r = xcalloc(1, sizeof *r);
    r->name = xstrdup(name);
    r->kind = kind;
    r->ptypes = ptypes;
    r->params.n = np;
    r->ret = ret;
    r->is_decl = 2;           /* builtin placeholder */
    r->slot = -1;
    return r;
}

static void setup_builtin_classes(void)
{
    Routine *r;
    Type **pt;
    cls_cbase = xcalloc(1, sizeof *cls_cbase);
    cls_cbase->name = xstrdup("CBase");
    cls_cbase->kind = 'B';
    cls_cbase->state = 2;
    cls_cbase->ty = ty_new(TY_OBJ);
    cls_cbase->ty->cls = cls_cbase;
    VPUSH(cls_cbase->slots, (Routine *)NULL);

    cls_cactive = xcalloc(1, sizeof *cls_cactive);
    cls_cactive->name = xstrdup("CActive");
    cls_cactive->kind = 'A';
    cls_cactive->state = 2;
    cls_cactive->parent = cls_cbase;
    cls_cactive->is_active = 1;
    cls_cactive->ty = ty_new(TY_OBJ);
    cls_cactive->ty->cls = cls_cactive;
    VPUSH(cls_cactive->slots, (Routine *)NULL);
    VPUSH(cls_cactive->slots, builtin_slot("RunL", R_SUB, NULL, 0, ty_void));
    VPUSH(cls_cactive->slots, builtin_slot("DoCancel", R_SUB, NULL, 0, ty_void));
    pt = xcalloc(1, sizeof *pt);
    pt[0] = ty_int;
    r = builtin_slot("RunError", R_FUNC, pt, 1, ty_int);
    VPUSH(cls_cactive->slots, r);
    {
        Field *f = xcalloc(1, sizeof *f);
        f->name = xstrdup("iStatus");
        f->ty = ty_int;
        f->owner = cls_cactive;
        VPUSH(cls_cactive->fields, f);
    }
}

static void resolve_sig(Routine *r);

static int sig_same(Routine *a, Routine *b)
{
    int i;
    if (a->params.n != b->params.n) return 0;
    if (!ty_eq(a->ret ? a->ret : ty_void, b->ret ? b->ret : ty_void)) return 0;
    for (i = 0; i < a->params.n; i++) if (!ty_eq(a->ptypes[i], b->ptypes[i])) return 0;
    return 1;
}

static void resolve_class(Class *c)
{
    int i, j;
    if (c->state == 2) return;
    if (c->state == 1) { error_at(c->file, c->line, "TYPE %s depends on itself", c->name); return; }
    c->state = 1;

    if (c->kind == 'E') {
        kint next = 0;
        if (!check_prefix(c->name, "T"))
            error_at(c->file, c->line, "ENUM %s: an enumeration is a T type, so its name must start with T and a capital (T%s)", c->name, c->name);
        c->ty = ty_new(TY_INT);
        c->ty->ename = c->name;
        for (i = 0; i < c->enum_items.n; i++) {
            Node *it = c->enum_items.v[i];
            Sym *y;
            if (!check_prefix(it->name, "E"))
                error_at(it->file, it->line, "enumerator %s must start with E and a capital letter", it->name);
            if (it->a) next = const_int(it->a, NULL, "an enumerator value");
            y = sym_new(SY_CONST, it->name, c->ty, NULL);
            y->cval.ty = ty_int;
            y->cval.i = next++;
            if (scope_find_local(G_scope, it->name)) error_at(it->file, it->line, "%s is already defined", it->name);
            scope_add(G_scope, y);
        }
        c->state = 2;
        return;
    }

    if (!check_prefix(c->name, "TCRM")) {
        error_at(c->file, c->line, "TYPE %s: the name must say what kind of type it is: T (value), C (heap class), "
                 "R (resource handle) or M (mixin interface), followed by a capital letter", c->name);
        c->kind = 'T';
    } else
        c->kind = c->name[0];

    c->ty = ty_new(c->kind == 'T' ? TY_REC : TY_OBJ);
    c->ty->cls = c;

    /* parent */
    if (c->parent_name) {
        Class *p = find_class(c->parent_name);
        if (c->kind != 'C') error_at(c->file, c->line, "only C classes can use EXTENDS (%s is a %c type)", c->name, c->kind);
        else if (!p) error_at(c->file, c->line, "unknown base class %s", c->parent_name);
        else if (p->kind != 'C' && p->kind != 'B' && p->kind != 'A')
            error_at(c->file, c->line, "%s can only extend a C class, CBase or CActive", c->name);
        else { resolve_class(p); c->parent = p; }
    } else if (c->kind == 'C')
        c->parent = cls_cbase;
    if (c->parent) c->is_active = c->parent->is_active;
    if (c->prio) {
        if (!c->is_active) error_at(c->file, c->line, "a priority in EXTENDS is only meaningful for active objects");
        c->priority = const_int(c->prio, NULL, "an active object priority");
    } else if (c->parent && c->parent->kind == 'C')
        c->priority = c->parent->priority;

    /* interfaces */
    for (i = 0; i < c->iface_names.n; i++) {
        Class *m = find_class(c->iface_names.v[i]);
        if (!m) { error_at(c->file, c->line, "unknown interface %s", c->iface_names.v[i]); continue; }
        resolve_class(m);
        if (m->kind != 'M') { error_at(c->file, c->line, "%s is not an M interface", m->name); continue; }
        if (c->kind != 'C' && c->kind != 'R') { error_at(c->file, c->line, "only C and R types can implement interfaces"); continue; }
        VPUSH(c->ifaces, m);
    }

    /* fields */
    for (i = 0; i < c->field_decls.n; i++) {
        Decl *d = c->field_decls.v[i];
        Field *f = xcalloc(1, sizeof *f);
        f->name = d->name;
        f->owner = c;
        f->file = d->file;
        f->line = d->line;
        f->ty = resolve_ts(d->ts, 1, f->dims, &f->ndims);
        if (d->bounds.n) {
            if (f->ndims) error_at(d->file, d->line, "give the size either as %s(n) or as n x T, not both", d->name);
            for (j = 0; j < d->bounds.n && j < 4; j++) f->dims[j] = const_int(d->bounds.v[j], NULL, "a field array bound") + 1;
            f->ndims = d->bounds.n;
            f->ty = ty_array(f->ty, d->bounds.n);
        }
        if (c->kind == 'M') { error_at(d->file, d->line, "M interfaces declare methods only, no fields"); continue; }
        if ((c->kind == 'C' || c->kind == 'R') && !check_prefix(f->name, "i"))
            error_at(d->file, d->line, "field %s of %s must start with i and a capital letter (i%c%s)",
                     f->name, c->name, toupper((unsigned char)f->name[0]), f->name + 1);
        if (c->kind == 'T' && (f->ty->k == TY_OBJ || (f->ty->k == TY_ARR && f->ty->elem->k == TY_OBJ)))
            error_at(d->file, d->line, "T types are plain values and cannot hold object references (%s)", f->name);
        if (f->ty->k == TY_REC) resolve_class(f->ty->cls);
        if (f->ty->k == TY_ARR && f->ty->elem->k == TY_REC) resolve_class(f->ty->elem->cls);
        if (find_field(c, f->name)) error_at(d->file, d->line, "%s already has a field %s", c->name, f->name);
        VPUSH(c->fields, f);
        if (ty_heap(f->ty)) c->has_heap = 1;
    }

    /* kind rules */
    if (c->kind == 'T' && c->dtor)
        error_at(c->dtor->file, c->dtor->line, "T types must not have a DESTRUCTOR (use a C class if %s owns resources)", c->name);
    if (c->kind == 'R' && c->dtor)
        error_at(c->dtor->file, c->dtor->line, "R handles are released with Close(), not a DESTRUCTOR");
    if (c->kind == 'M' && c->dtor)
        error_at(c->dtor->file, c->dtor->line, "an M interface cannot have a DESTRUCTOR");
    for (i = 0; i < c->methods.n; i++) {
        Routine *m = c->methods.v[i];
        if (c->kind == 'M' && !m->is_decl)
            error_at(m->file, m->line, "M interface %s may only DECLARE methods; put the body in a class that IMPLEMENTS it", c->name);
        if (c->kind != 'M' && m->is_decl)
            error_at(m->file, m->line, "DECLARE belongs in M interfaces; define %s here with a body", m->name);
        for (j = 0; j < i; j++)
            if (strcmp(c->methods.v[j]->name, m->name) == 0) error_at(m->file, m->line, "%s already has a method %s", c->name, m->name);
    }
    c->state = 2;
}

static void resolve_slots(Class *c)
{
    int i, j;
    if (c->kind != 'C' && c->kind != 'R') return;
    if (c->slots.n) return;
    if (c->parent) {
        if (c->parent->kind == 'C') resolve_slots(c->parent);
        for (i = 0; i < c->parent->slots.n; i++) VPUSH(c->slots, c->parent->slots.v[i]);
    } else
        VPUSH(c->slots, (Routine *)NULL);
    for (i = 0; i < c->methods.n; i++) {
        Routine *m = c->methods.v[i];
        int found = -1;
        for (j = 1; j < c->slots.n; j++) if (c->slots.v[j] && strcmp(c->slots.v[j]->name, m->name) == 0) found = j;
        if (found >= 0) {
            Routine *old = c->slots.v[found];
            if (!sig_same(old, m))
                error_at(m->file, m->line, "%s.%s overrides %s.%s but its parameters or result type differ",
                         c->name, m->name, old->owner ? old->owner->name : "CActive", old->name);
            c->slots.v[found] = m;
            m->slot = found;
        } else {
            m->slot = c->slots.n;
            VPUSH(c->slots, m);
        }
    }
    if (c->is_active) {
        if (c->slots.v[1]->is_decl == 2) error_at(c->file, c->line, "active object %s must define SUB RunL()", c->name);
        if (c->slots.v[2]->is_decl == 2) error_at(c->file, c->line, "active object %s must define SUB DoCancel()", c->name);
    }
    if (c->kind == 'R') {
        Routine *cl = find_method(c, "Close");
        if (!cl || cl->kind != R_SUB || cl->params.n)
            error_at(c->file, c->line, "R handle %s must define SUB Close() with no parameters", c->name);
    }
    for (i = 0; i < c->ifaces.n; i++) {
        Class *m = c->ifaces.v[i];
        for (j = 0; j < m->methods.n; j++) {
            Routine *want = m->methods.v[j], *have = find_method(c, want->name);
            if (!have) error_at(c->file, c->line, "%s implements %s but has no %s", c->name, m->name, want->name);
            else if (!sig_same(want, have))
                error_at(have->file, have->line, "%s.%s does not match the declaration in %s", c->name, have->name, m->name);
        }
    }
}

/* ------------------------------------------------------------------ routine signatures */

static void resolve_sig(Routine *r)
{
    int i;
    if (r->ptypes) return;
    r->ptypes = xcalloc((size_t)r->params.n + 1, sizeof(Type *));
    r->slot = -1;
    for (i = 0; i < r->params.n; i++) {
        Decl *d = r->params.v[i];
        Type *t;
        if (d->ts) t = resolve_ts(d->ts, 1, NULL, NULL);
        else t = ty_err;               /* plan slot typed by annotation; set in gen */
        if (d->init && d->init->k == E_ANNOT) t = NULL;
        r->ptypes[i] = t;
        if (r->kind == R_PLAN) {
            if (d->byref) error_at(d->file, d->line, "PLAN inputs are values; BYREF is not allowed");
            if (strcmp(d->name, fmt("V%d", i)) != 0)
                error_at(d->file, d->line, "input %d of PLAN %s must be named V%d (an alias may follow: V%d %s)", i, r->name, i, i, d->name);
        } else {
            if (t && t->k == TY_ARR && d->byval) error_at(d->file, d->line, "arrays are always passed BYREF");
        }
    }
    if (r->kind == R_FUNC) r->ret = r->rets ? resolve_ts(r->rets, 1, NULL, NULL) : ty_int;
    else if (r->kind == R_PLAN) {
        r->rtypes = xcalloc((size_t)r->results.n + 1, sizeof(Type *));
        for (i = 0; i < r->results.n; i++) {
            Decl *d = r->results.v[i];
            r->rtypes[i] = d->ts ? resolve_ts(d->ts, 1, NULL, NULL) : NULL;
            if (strcmp(d->name, fmt("R%d", i)) != 0)
                error_at(d->file, d->line, "result %d of PLAN %s must be named R%d (an alias may follow: R%d %s)", i, r->name, i, i, d->name);
        }
        r->ret = NULL;                 /* set once annotations are resolved */
    } else
        r->ret = ty_void;
    r->is_lc = name_lc(r->name);
    if (r->is_lc && !(r->kind == R_FUNC && r->ret && r->ret->k == TY_OBJ))
        error_at(r->file, r->line, "%s ends in LC, so it must be a FUNCTION returning an object it leaves on the cleanup stack", r->name);
}

/* types from Rojas-style annotations on plan slots, e.g. V0[:8.0] */
Type *annot_type(const char *spec, int file, int line);

static void finish_plan_sig(Routine *r)
{
    int i;
    for (i = 0; i < r->params.n; i++) {
        Decl *d = r->params.v[i];
        if (!r->ptypes[i]) r->ptypes[i] = annot_type(d->init->s, d->file, d->line);
        if (r->ptypes[i]->k == TY_OBJ)
            error_at(d->file, d->line, "PLAN inputs must be values; %s is an object", ty_name(r->ptypes[i]));
    }
    for (i = 0; i < r->results.n; i++) {
        Decl *d = r->results.v[i];
        if (!r->rtypes[i]) r->rtypes[i] = d->init ? annot_type(d->init->s, d->file, d->line) : ty_err;
        if (r->rtypes[i]->k == TY_OBJ)
            error_at(d->file, d->line, "PLAN results must be values; %s is an object", ty_name(r->rtypes[i]));
    }
    if (r->results.n == 1) r->ret = r->rtypes[0];
    else if (r->results.n > 1) { r->ret = ty_new(TY_TUPLE); r->ret->plan = r; }
    else { error_at(r->file, r->line, "PLAN %s has no results", r->name); r->ret = ty_void; }
}

char *routine_cname(Routine *r)
{
    if (!r->cname) {
        if (r->kind == R_DTOR) r->cname = fmt("kbdb_%s", mangle(r->owner->name));
        else if (r->owner) r->cname = fmt("kbm_%s_%s", mangle(r->owner->name), mangle(r->name));
        else r->cname = fmt("kbf_%s", mangle(r->name));
    }
    return r->cname;
}

static char *param_list(Routine *r, int with_names)
{
    Buf b = {0, 0, 0};
    int i, first = 1;
    if (r->owner) {
        if (r->owner->kind == 'T') bprintf(&b, "struct kbT_%s *%s", mangle(r->owner->name), with_names ? "this_" : "");
        else bprintf(&b, "kb_obj *%s", with_names ? "this_" : "");
        first = 0;
    }
    for (i = 0; i < r->params.n; i++) {
        Decl *d = r->params.v[i];
        Type *t = r->ptypes[i];
        if (!first) bput(&b, ", ");
        first = 0;
        bprintf(&b, "%s", cty_param(t ? t : ty_int, d->byref, r->kind == R_PLAN));
        if (with_names) bprintf(&b, " kbarg_%s", mangle(d->name));
    }
    if (first) bput(&b, "void");
    return b.s;
}

char *fnptr_type(Routine *r, int as_obj)
{
    (void)as_obj;
    return fmt("%s (*)(%s)", cty(r->ret ? r->ret : ty_void), param_list(r, 0));
}

char *routine_proto(Routine *r)
{
    return fmt("%s%s %s(%s)", SC(), cty(r->ret ? r->ret : ty_void), routine_cname(r), param_list(r, 1));
}

/* ------------------------------------------------------------------ emitting records and classes */

static void emit_tuple(Routine *r)
{
    int i;
    char *m = mangle(r->name);
    bprintf(&G_types, "struct kbR_%s {", m);
    for (i = 0; i < r->results.n; i++) bprintf(&G_types, " %s r%d;", cty(r->rtypes[i]), i);
    bput(&G_types, " };\n");
    bprintf(&G_classes, "static void kbi_R_%s(void *vp)\n{\n    struct kbR_%s *p = (struct kbR_%s *)vp;\n", m, m, m);
    for (i = 0; i < r->results.n; i++) emit_init_value(&G_classes, fmt("p->r%d", i), r->rtypes[i], NULL, 0, 1);
    bput(&G_classes, "}\n");
    bprintf(&G_classes, "static void kbrl_R_%s(void *vp)\n{\n    struct kbR_%s *p = (struct kbR_%s *)vp;\n    (void)p;\n", m, m, m);
    for (i = 0; i < r->results.n; i++) emit_drop(&G_classes, fmt("p->r%d", i), r->rtypes[i]);
    bput(&G_classes, "}\n");
    bprintf(&G_protos, "static void kbi_R_%s(void *vp);\nstatic void kbrl_R_%s(void *vp);\n", m, m);
}

static void emit_assign_field(Buf *b, const char *d, const char *s, Type *t)
{
    switch (t->k) {
    case TY_STR: bprintf(b, "    kb_str_set(&%s, %s);\n", d, s); break;
    case TY_ARR: bprintf(b, "    kb_arr_assign(&%s, %s);\n", d, s); break;
    case TY_OBJ: bprintf(b, "    kb_obj_set(&%s, %s);\n", d, s); break;
    case TY_REC: bprintf(b, "    kbcp_%s(&%s, &%s);\n", mangle(t->cls->name), d, s); break;
    default: bprintf(b, "    %s = %s;\n", d, s);
    }
}

static int struct_state(Class *c, int set)
{
    static VEC(Class *) done;
    static VEC(Class *) busy;
    int i;
    if (set == 1) { VPUSH(busy, c); return 0; }
    if (set == 2) { VPUSH(done, c); return 0; }
    for (i = 0; i < done.n; i++) if (done.v[i] == c) return 2;
    for (i = 0; i < busy.n; i++) if (busy.v[i] == c) return 1;
    return 0;
}

static void emit_struct(Class *c);

static void need_struct(Type *t)
{
    if (t->k == TY_REC) emit_struct(t->cls);
    if (t->k == TY_ARR && t->elem->k == TY_REC) emit_struct(t->elem->cls);
}

static void emit_struct(Class *c)
{
    int i, st = struct_state(c, 0);
    char *m;
    if (st == 2 || c->kind == 'M' || c->kind == 'E' || c->kind == 'B' || c->kind == 'A') return;
    if (st == 1) { error_at(c->file, c->line, "TYPE %s contains itself", c->name); return; }
    struct_state(c, 1);
    m = mangle(c->name);
    for (i = 0; i < c->fields.n; i++) if (c->fields.v[i]->ty->k == TY_REC) need_struct(c->fields.v[i]->ty);
    if (c->kind == 'T') {
        bprintf(&G_types, "struct kbT_%s {\n", m);
        if (!c->fields.n) bput(&G_types, "    int kb_empty_record;\n");
    } else {
        if (c->parent && c->parent->kind == 'C') emit_struct(c->parent);
        bprintf(&G_types, "struct kbC_%s {\n", m);
        if (c->parent && c->parent->kind == 'C') bprintf(&G_types, "    struct kbC_%s base;\n", mangle(c->parent->name));
        else if (c->is_active) bput(&G_types, "    kb_active base;\n");
        else bput(&G_types, "    kb_obj base;\n");
    }
    for (i = 0; i < c->fields.n; i++)
        bprintf(&G_types, "    %s f_%s;\n", cty(c->fields.v[i]->ty), mangle(c->fields.v[i]->name));
    bput(&G_types, "};\n");
    struct_state(c, 2);

    if (c->kind == 'T') {
        bprintf(&G_protos, "static void kbi_%s(void *p);\nstatic void kbcp_%s(void *d, const void *s);\nstatic void kbrl_%s(void *p);\n", m, m, m);
        bprintf(&G_protos, "static const kb_etype kbe_%s;\n", m);
        bprintf(&G_classes, "static void kbi_%s(void *vp)\n{\n    struct kbT_%s *p = (struct kbT_%s *)vp;\n    (void)p;\n", m, m, m);
        for (i = 0; i < c->fields.n; i++) {
            Field *f = c->fields.v[i];
            emit_init_value(&G_classes, fmt("p->f_%s", mangle(f->name)), f->ty, f->dims, f->ndims, 1);
        }
        bput(&G_classes, "}\n");
        bprintf(&G_classes, "static void kbcp_%s(void *vd, const void *vs)\n{\n    struct kbT_%s *d = (struct kbT_%s *)vd;\n"
                            "    const struct kbT_%s *s = (const struct kbT_%s *)vs;\n    if (d == s) return;\n", m, m, m, m, m);
        for (i = 0; i < c->fields.n; i++) {
            Field *f = c->fields.v[i];
            char *fn = mangle(f->name);
            emit_assign_field(&G_classes, fmt("d->f_%s", fn), fmt("s->f_%s", fn), f->ty);
        }
        bput(&G_classes, "}\n");
        bprintf(&G_classes, "static void kbrl_%s(void *vp)\n{\n    struct kbT_%s *p = (struct kbT_%s *)vp;\n    (void)p;\n", m, m, m);
        for (i = 0; i < c->fields.n; i++) {
            Field *f = c->fields.v[i];
            emit_drop(&G_classes, fmt("p->f_%s", mangle(f->name)), f->ty);
        }
        bput(&G_classes, "}\n");
        bprintf(&G_classes, "static const kb_etype kbe_%s = { sizeof(struct kbT_%s), 3, kbcp_%s, kbrl_%s, \"%s\", kbi_%s };\n",
                m, m, m, m, c->name, m);
    }
}

static const char *class_desc(Class *c)
{
    if (c->kind == 'B') return "&kb_cls_CBase";
    if (c->kind == 'A') return "&kb_cls_CActive";
    return fmt("&kbc_%s", mangle(c->name));
}

static void emit_class_tables(Class *c)
{
    int i;
    char *m = mangle(c->name);
    Routine *ctor;
    if (c->kind != 'C' && c->kind != 'R') return;
    /* field init and release chains */
    bprintf(&G_classes, "static void kbin_%s(kb_obj *o)\n{\n    struct kbC_%s *p = (struct kbC_%s *)o;\n    (void)p;\n", m, m, m);
    if (c->parent && c->parent->kind == 'C') bprintf(&G_classes, "    kbin_%s(o);\n", mangle(c->parent->name));
    for (i = 0; i < c->fields.n; i++) {
        Field *f = c->fields.v[i];
        emit_init_value(&G_classes, fmt("p->f_%s", mangle(f->name)), f->ty, f->dims, f->ndims, 1);
    }
    bput(&G_classes, "}\n");
    bprintf(&G_classes, "static void kbx_%s(kb_obj *o)\n{\n    struct kbC_%s *p = (struct kbC_%s *)o;\n    (void)p;\n", m, m, m);
    for (i = 0; i < c->fields.n; i++) {
        Field *f = c->fields.v[i];
        char *lhs = fmt("p->f_%s", mangle(f->name));
        emit_release(&G_classes, lhs, f->ty, 1);
        if (ty_heap(f->ty) && f->ty->k != TY_REC) bprintf(&G_classes, "    %s = %s;\n", lhs, default_val(f->ty));
    }
    if (c->parent && c->parent->kind == 'C') bprintf(&G_classes, "    kbx_%s(o);\n", mangle(c->parent->name));
    bput(&G_classes, "}\n");
    /* destroy chain: own destructor body, then the parent's */
    bprintf(&G_classes, "static void kbd_%s(kb_obj *o)\n{\n", m);
    if (c->dtor) bprintf(&G_classes, "    %s(o);\n", routine_cname(c->dtor));
    if (c->parent && c->parent->kind == 'C') bprintf(&G_classes, "    kbd_%s(o);\n", mangle(c->parent->name));
    else if (c->is_active) bput(&G_classes, "    kbd_CActive(o);\n");
    else bput(&G_classes, "    (void)o;\n");
    bput(&G_classes, "}\n");
    bprintf(&G_protos, "static void kbd_%s(kb_obj *o);\nstatic void kbin_%s(kb_obj *o);\nstatic void kbx_%s(kb_obj *o);\n", m, m, m);
    /* vtable */
    bprintf(&G_classes, "static const kb_fn kbv_%s[] = { (kb_fn)kbd_%s", m, m);
    for (i = 1; i < c->slots.n; i++) {
        Routine *s = c->slots.v[i];
        if (!s || s->is_decl == 2) bput(&G_classes, ", NULL");
        else bprintf(&G_classes, ", (kb_fn)%s", routine_cname(s));
    }
    bput(&G_classes, " };\n");
    bprintf(&G_classes, "static const char *const kbvn_%s[] = { \"Destructor\"", m);
    for (i = 1; i < c->slots.n; i++) bprintf(&G_classes, ", \"%s\"", c->slots.v[i] ? c->slots.v[i]->name : "");
    bput(&G_classes, " };\n");
    bprintf(&G_classes, "static const char *const kbif_%s[] = { ", m);
    for (i = 0; i < c->ifaces.n; i++) bprintf(&G_classes, "\"%s\", ", c->ifaces.v[i]->name);
    bput(&G_classes, "NULL };\n");
    bprintf(&G_classes, "static const kb_class kbc_%s = { \"%s\", %s, sizeof(struct kbC_%s), %d, kbv_%s, kbvn_%s, '%c', %lld, kbif_%s, kbx_%s };\n",
            m, c->name, c->parent ? class_desc(c->parent) : "NULL", m, c->slots.n, m, m,
            c->is_active ? 'A' : c->kind, (long long)c->priority, m, m);
    bprintf(&G_protos, "static const kb_class kbc_%s;\n", m);

    if (c->kind == 'R') {
        bprintf(&G_classes, "static kb_obj *kbn_%s(void)\n{\n    kb_obj *o = kb_obj_new(&kbc_%s);\n    kbin_%s(o);\n    return o;\n}\n", m, m, m);
        bprintf(&G_protos, "static kb_obj *kbn_%s(void);\n", m);
        return;
    }
    /* two-phase construction: allocate, push, ConstructL, pop unless NEWLC */
    ctor = find_method(c, "ConstructL");
    {
        Buf ps = {0, 0, 0}, as = {0, 0, 0};
        if (ctor) {
            resolve_sig(ctor);
            for (i = 0; i < ctor->params.n; i++) {
                bprintf(&ps, ", %s a%d", cty_param(ctor->ptypes[i], ctor->params.v[i]->byref, 0), i);
                bprintf(&as, ", a%d", i);
            }
        }
        bprintf(&G_protos, "static kb_obj *kbn_%s(int lc%s);\n", m, ps.s ? ps.s : "");
        /* the cleanup stack owns the new object while ConstructL runs, so a
           leave from ConstructL frees it completely */
        bprintf(&G_classes, "static kb_obj *kbn_%s(int lc%s)\n{\n    kb_obj *o = kb_obj_new(&kbc_%s);\n    kbin_%s(o);\n"
                            "    kb_cs_push_obj(o);\n    kb_obj_release(o);\n", m, ps.s ? ps.s : "", m, m);
        if (ctor) bprintf(&G_classes, "    %s(o%s);\n", routine_cname(ctor), as.s ? as.s : "");
        bput(&G_classes, "    kb_obj_retain(o);\n    if (!lc) kb_cs_pop(1);\n    return o;\n}\n");
    }
}

/* ------------------------------------------------------------------ builtin constants */

static void add_const_int(const char *name, kint v)
{
    Sym *y = sym_new(SY_CONST, name, ty_int, NULL);
    y->cval.ty = ty_int;
    y->cval.i = v;
    scope_add(G_scope, y);
}

static void setup_constants(void)
{
    static const char *const errs[] = {
        "KErrNone", "KErrNotFound", "KErrGeneral", "KErrCancel", "KErrNoMemory",
        "KErrNotSupported", "KErrArgument", "KErrTotalLossOfPrecision", "KErrBadHandle",
        "KErrOverflow", "KErrUnderflow", "KErrAlreadyExists", "KErrPathNotFound",
        "KErrDied", "KErrInUse", "KErrServerTerminated", "KErrServerBusy",
        "KErrCompletion", "KErrNotReady", "KErrUnknown", "KErrCorrupt",
        "KErrAccessDenied", "KErrLocked", "KErrWrite", "KErrDisMounted", "KErrEof",
        "KErrDiskFull", "KErrBadDriver", "KErrBadName", "KErrCommsLineFail",
        "KErrCommsFrame", "KErrCommsOverrun", "KErrCommsParity", "KErrTimedOut",
        "KErrCouldNotConnect", "KErrCouldNotDisconnect", "KErrDisconnected",
        "KErrBadLibraryEntryPoint", "KErrBadDescriptor", "KErrAbort", "KErrTooBig",
        "KErrDivideByZero", "KErrBadPower", "KErrDirFull", "KErrHardwareNotAvailable",
        "KErrSessionClosed", "KErrPermissionDenied", "KErrExtensionNotSupported",
        "KErrCommsBreak"
    };
    int i;
    Sym *y;
    for (i = 0; i < (int)(sizeof errs / sizeof errs[0]); i++) add_const_int(errs[i], -i);
    add_const_int("KRequestPending", -2147483647LL);
    add_const_int("KPriorityIdle", -100);
    add_const_int("KPriorityLow", -20);
    add_const_int("KPriorityStandard", 0);
    add_const_int("KPriorityUserInput", 10);
    add_const_int("KPriorityHigh", 20);
    add_const_int("KMaxInteger", INT64_MAX);
    add_const_int("KMinInteger", INT64_MIN);
    y = sym_new(SY_CONST, "KPi", ty_real, NULL);
    y->cval.ty = ty_real;
    y->cval.r = 3.14159265358979323846;
    scope_add(G_scope, y);
}

/* ------------------------------------------------------------------ plan recursion */

typedef VEC(Routine *) RoutineVec;

static void plan_dfs(Routine *r, RoutineVec *stack)
{
    int i;
    if (r->mark == 2) return;
    if (r->mark == 1) {
        Buf b = {0, 0, 0};
        int j, start = 0;
        for (j = 0; j < stack->n; j++) if (stack->v[j] == r) start = j;
        for (j = start; j < stack->n; j++) bprintf(&b, "%s -> ", stack->v[j]->name);
        bput(&b, r->name);
        error_at(r->file, r->line, "plans may not be recursive (Zuse's plans have no recursion): %s", b.s);
        return;
    }
    r->mark = 1;
    VPUSH(*stack, r);
    for (i = 0; i < r->plan_calls.n; i++) plan_dfs(r->plan_calls.v[i], stack);
    stack->n--;
    r->mark = 2;
}

/* ------------------------------------------------------------------ -modules */

/* Each line of src that starts with `from` is copied with `from` replaced
   by `to`; other lines are copied unchanged. */
static void put_relabelled(Buf *out, const char *src, const char *from, const char *to)
{
    size_t fl = strlen(from);
    while (src && *src) {
        const char *nl = strchr(src, '\n');
        size_t n = nl ? (size_t)(nl - src) + 1 : strlen(src);
        if (strncmp(src, from, fl) == 0) { bput(out, to); bputn(out, src + fl, n - fl); }
        else bputn(out, src, n);
        src += n;
    }
}

static char *module_name(int file)
{
    const char *p = kb_filenames[file], *b = p, *q;
    Buf r = {0, 0, 0};
    for (q = p; *q; q++) if (*q == '/' || *q == '\\') b = q + 1;
    bprintf(&r, "m%d_", file);
    for (q = b; *q && *q != '.'; q++) {
        unsigned char c = (unsigned char)*q;
        bputn(&r, (c < 128 && (isalnum(c) || c == '_')) ? (const char *)q : "_", 1);
    }
    return r.s;
}

int gen_modules(Buf *h, Module **mods, int *nmods)
{
    int i, n = 0;
    Module *m = xcalloc((size_t)G_nmods + 2, sizeof(Module));
    bprintf(h, "/* Generated by kbc %s (kalkulBASIC), shared by every module. */\n", KBC_VERSION);
    bput(h, "#ifndef KB_PROG_H\n#define KB_PROG_H\n#include \"kbrt.h\"\n#include <stdio.h>\n\n/* types */\n");
    if (G_types.s) bput(h, G_types.s);
    bput(h, "\n/* string literals used by declarations */\n");
    if (G_lits.s) bput(h, G_lits.s);
    bput(h, "\n/* prototypes */\n");
    if (G_protos.s) {
        Buf t = {0, 0, 0}, u = {0, 0, 0};
        put_relabelled(&t, G_protos.s, "static const kb_class ", "extern const kb_class ");
        put_relabelled(&u, t.s, "static const kb_etype ", "extern const kb_etype ");
        put_relabelled(h, u.s, "static ", "");
        bfree(&t);
        bfree(&u);
    }
    bput(h, "\n/* shared variables */\n");
    if (G_globals.s) put_relabelled(h, G_globals.s, "static ", "extern ");
    bput(h, "\n#endif\n");

    /* class tables and record support do not depend on any routine body */
    m[n].name = xstrdup("m_types");
    bput(&m[n].text, "/* Generated by kbc: shared variables, records and class tables. */\n#include \"kb_prog.h\"\n\n");
    if (G_globals.s) put_relabelled(&m[n].text, G_globals.s, "static ", "");
    if (G_classes.s) put_relabelled(&m[n].text, G_classes.s, "static ", "");
    n++;

    for (i = 0; i < G_nmods; i++) {
        if (!G_mfuncs[i].s && i != 0) continue;
        m[n].name = module_name(i);
        bprintf(&m[n].text, "/* Generated by kbc from %s. Edit the .kb source, not this file. */\n#include \"kb_prog.h\"\n\n", kb_filenames[i]);
        if (i == 0) {
            int k;
            bput(&m[n].text, "static const char *const kb_fnames[] = {\n");
            for (k = 0; k < kb_nofiles; k++) {
                const char *s = kb_filenames[k];
                bput(&m[n].text, "    \"");
                for (; *s; s++) {
                    if (*s == '\\' || *s == '"') bputn(&m[n].text, "\\", 1);
                    bputn(&m[n].text, s, 1);
                }
                bput(&m[n].text, "\",\n");
            }
            bput(&m[n].text, "    NULL\n};\n\n");
        }
        if (G_mlits[i].s) bput(&m[n].text, G_mlits[i].s);
        bput(&m[n].text, "\n");
        if (G_mfuncs[i].s) bput(&m[n].text, G_mfuncs[i].s);
        n++;
    }
    *mods = m;
    *nmods = n;
    return 0;
}

/* ------------------------------------------------------------------ the program */

int gen_program(Program *p, const char *main_file, Buf *out, GenOpts *o)
{
    int i, j;
    (void)main_file;
    G_prog = p;
    G_opts = o;
    ty_void = ty_new(TY_VOID);
    ty_int = ty_new(TY_INT);
    ty_real = ty_new(TY_REAL);
    ty_bool = ty_new(TY_BOOL);
    ty_str = ty_new(TY_STR);
    ty_nothing = ty_new(TY_NOTHING);
    ty_err = ty_new(TY_ERR);
    G_scope = scope_push(NULL);
    setup_builtin_classes();
    setup_constants();

    for (i = 0; i < p->classes.n; i++)
        for (j = 0; j < i; j++)
            if (strcmp(p->classes.v[i]->name, p->classes.v[j]->name) == 0)
                error_at(p->classes.v[i]->file, p->classes.v[i]->line, "type %s is already defined", p->classes.v[i]->name);
    /* enums first: they may size arrays in other types */
    for (i = 0; i < p->classes.n; i++) if (p->classes.v[i]->kind == 'E') resolve_class(p->classes.v[i]);

    /* top-level constants before the types that use them */
    for (i = 0; i < p->top.n; i++) {
        Node *s = p->top.v[i];
        if (s->k != S_CONST) continue;
        for (j = 0; j < s->decls.n; j++) {
            Decl *d = s->decls.v[j];
            Sym *y;
            Value v;
            if (!check_prefix(d->name, "K"))
                error_at(d->file, d->line, "constant %s must start with K and a capital letter (K%c%s)",
                         d->name, toupper((unsigned char)d->name[0]), d->name + 1);
            if (!const_eval(d->init, &v, NULL)) { error_at(d->file, d->line, "the value of %s is not a constant expression", d->name); continue; }
            if (s->flag && v.ty->k != TY_STR) error_at(d->file, d->line, "_LIT declares string literals; use CONST for %s", d->name);
            if (!s->flag && v.ty->k == TY_STR) error_at(d->file, d->line, "string constants are declared with _LIT (_LIT %s = ...)", d->name);
            if (d->ts) {
                Type *t = resolve_ts(d->ts, 0, NULL, NULL);
                if (t->k == TY_REAL && v.ty->k == TY_INT) { v.ty = ty_real; v.r = (double)v.i; }
                else if (t->k == TY_INT && t->ename && v.ty->k == TY_INT) v.ty = t;
                else if (!ty_eq(t, v.ty)) error_at(d->file, d->line, "%s is declared AS %s but its value is %s", d->name, ty_name(t), ty_name(v.ty));
            }
            if (scope_find_local(G_scope, d->name)) error_at(d->file, d->line, "%s is already defined", d->name);
            y = sym_new(SY_CONST, d->name, v.ty, NULL);
            y->cval = v;
            scope_add(G_scope, y);
        }
    }

    for (i = 0; i < p->classes.n; i++) resolve_class(p->classes.v[i]);
    for (i = 0; i < p->classes.n; i++) {
        Class *c = p->classes.v[i];
        for (j = 0; j < c->methods.n; j++) resolve_sig(c->methods.v[j]);
        if (c->dtor) { resolve_sig(c->dtor); c->dtor->ret = ty_void; }
    }
    for (i = 0; i < p->classes.n; i++) resolve_slots(p->classes.v[i]);

    for (i = 0; i < p->routines.n; i++) {
        Routine *r = p->routines.v[i];
        for (j = 0; j < i; j++)
            if (strcmp(p->routines.v[j]->name, r->name) == 0) error_at(r->file, r->line, "%s is already defined", r->name);
        if (find_class(r->name)) error_at(r->file, r->line, "%s is the name of a type", r->name);
        resolve_sig(r);
        if (r->kind == R_PLAN) finish_plan_sig(r);
    }

    /* shared variables */
    for (i = 0; i < p->top.n; i++) {
        Node *s = p->top.v[i];
        if (s->k != S_DIM || !s->flag) continue;
        for (j = 0; j < s->decls.n; j++) {
            Decl *d = s->decls.v[j];
            Type *t;
            Sym *y;
            kint dims[4];
            int nd = 0;
            if (!d->ts) {
                size_t L = strlen(d->name);
                char suf = L ? d->name[L - 1] : 0;
                t = suf == '$' ? ty_str : suf == '#' ? ty_real : suf == '%' ? ty_int : NULL;
                if (!t) { error_at(d->file, d->line, "%s needs a type: DIM SHARED %s AS ...", d->name, d->name); t = ty_int; }
            } else
                t = resolve_ts(d->ts, 1, dims, &nd);
            if (d->bounds.n || d->dyn) t = ty_array(t, d->dyn ? 1 : d->bounds.n);
            if (scope_find_local(G_scope, d->name)) { error_at(d->file, d->line, "%s is already defined", d->name); continue; }
            y = sym_new(SY_GLOBAL, d->name, t, fmt("g_%s", mangle(d->name)));
            y->file = d->file;
            y->line = d->line;
            scope_add(G_scope, y);
            bprintf(&G_globals, "static %s g_%s;\n", cty(t), mangle(d->name));
        }
    }

    for (i = 0; i < p->classes.n; i++) emit_struct(p->classes.v[i]);
    for (i = 0; i < p->routines.n; i++) if (p->routines.v[i]->kind == R_PLAN && p->routines.v[i]->results.n > 1) emit_tuple(p->routines.v[i]);
    for (i = 0; i < p->classes.n; i++) {
        Class *c = p->classes.v[i];
        for (j = 0; j < c->methods.n; j++) if (!c->methods.v[j]->is_decl) bprintf(&G_protos, "%s;\n", routine_proto(c->methods.v[j]));
        if (c->dtor) bprintf(&G_protos, "%svoid %s(kb_obj *this_);\n", SC(), routine_cname(c->dtor));
    }
    for (i = 0; i < p->routines.n; i++) bprintf(&G_protos, "%s;\n", routine_proto(p->routines.v[i]));
    for (i = 0; i < p->classes.n; i++) emit_class_tables(p->classes.v[i]);

    if (kb_errors) return -1;

    for (i = 0; i < p->routines.n; i++) { G_mod = p->routines.v[i]->file; gen_routine(p->routines.v[i], NULL); }
    for (i = 0; i < p->classes.n; i++) {
        Class *c = p->classes.v[i];
        for (j = 0; j < c->methods.n; j++) if (!c->methods.v[j]->is_decl) { G_mod = c->methods.v[j]->file; gen_routine(c->methods.v[j], c); }
        if (c->dtor) { G_mod = c->dtor->file; gen_routine(c->dtor, c); }
    }
    G_mod = 0;
    gen_main(&p->top);
    G_mod = -1;

    {
        RoutineVec stack = {0, 0, 0};
        for (i = 0; i < p->routines.n; i++) if (p->routines.v[i]->kind == R_PLAN) plan_dfs(p->routines.v[i], &stack);
    }
    if (kb_errors) return -1;

    bprintf(out, "/* Generated by kbc %s (kalkulBASIC). Edit the .kb source, not this file. */\n", KBC_VERSION);
    bput(out, "#include \"kbrt.h\"\n#include <stdio.h>\n\n");
    bput(out, "static const char *const kb_fnames[] = {\n");
    for (i = 0; i < kb_nofiles; i++) {
        const char *s = kb_filenames[i];
        bput(out, "    \"");
        for (; *s; s++) {
            if (*s == '\\' || *s == '"') bputn(out, "\\", 1);
            bputn(out, s, 1);
        }
        bput(out, "\",\n");
    }
    bput(out, "    NULL\n};\n\n");
    bput(out, "/* types */\n");
    if (G_types.s) bput(out, G_types.s);
    bput(out, "\n/* string literals */\n");
    if (G_lits.s) bput(out, G_lits.s);
    bput(out, "\n/* prototypes */\n");
    if (G_protos.s) bput(out, G_protos.s);
    bput(out, "\n/* shared variables */\n");
    if (G_globals.s) bput(out, G_globals.s);
    bput(out, "\n/* type support */\n");
    if (G_classes.s) bput(out, G_classes.s);
    bput(out, "\n/* routines */\n");
    if (G_funcs.s) bput(out, G_funcs.s);
    return 0;
}
