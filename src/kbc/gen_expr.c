/*
 * gen_expr.c - type checking and C generation for expressions.
 *
 * gen_expr returns the C text of an expression plus its type.  Work that
 * cannot be written as a C expression (quantifier loops, calls returning
 * records, short-circuit operands that need their own loops) goes into
 * the statement's prelude, f->pre, which the statement emits first.
 */
#include "gen.h"
#include <ctype.h>
#include <math.h>

void emit(Fn *f, const char *fmtstr, ...)
{
    va_list ap;
    char buf[2048];
    int n;
    va_start(ap, fmtstr);
    n = vsnprintf(buf, sizeof buf, fmtstr, ap);
    va_end(ap);
    bprintf(f->out, "%*s", f->ind * 4, "");
    if (n < (int)sizeof buf) bput(f->out, buf);
    else {
        char *big = xmalloc((size_t)n + 1);
        va_start(ap, fmtstr);
        vsnprintf(big, (size_t)n + 1, fmtstr, ap);
        va_end(ap);
        bput(f->out, big);
        free(big);
    }
}

static void pre(Fn *f, const char *fmtstr, ...)
{
    va_list ap;
    char *s;
    int n;
    va_start(ap, fmtstr);
    n = vsnprintf(NULL, 0, fmtstr, ap);
    va_end(ap);
    s = xmalloc((size_t)n + 1);
    va_start(ap, fmtstr);
    vsnprintf(s, (size_t)n + 1, fmtstr, ap);
    va_end(ap);
    bprintf(f->pre, "%*s%s", f->ind * 4, "", s);
    free(s);
}

void flush_pre(Fn *f, Buf *p)
{
    if (p->s) bput(f->out, p->s);
    bfree(p);
}

static X mkx(char *c, Type *t) { X x; x.c = c; x.ty = t; x.lv = 0; x.root = NULL; return x; }
static int is_ao_builtin(const char *name);
static X errx(void) { return mkx(xstrdup("0"), ty_err); }

int is_zslot(const char *name)
{
    const char *p = name + 1;
    if (name[0] != 'Z' || !isdigit((unsigned char)*p)) return 0;
    while (isdigit((unsigned char)*p)) p++;
    return *p == 0;
}

char *newtmp(Fn *f, Type *t)
{
    char *nm = fmt("kbt%d", ++f->tmpn);
    /* a record is released later on, also after a leave has come back to a TRAP here */
    bprintf(&f->decl, "    %s%s %s;\n", cty(t), f->volat && (t->k == TY_REC || t->k == TY_TUPLE) ? " volatile" : "", nm);
    if (t->k == TY_REC || t->k == TY_TUPLE) {
        emit_init_value(&f->init, nm, t, NULL, 0, 1);
        emit_release(&f->epi, nm, t, 1);
    } else
        bprintf(&f->init, "    %s = %s;\n", nm, default_val(t));
    return nm;
}

char *addr_of(X x)
{
    return fmt("(%s *)&(%s)", cty(x.ty), x.c);
}

void note_leave(Fn *f, Node *at, const char *what)
{
    int i;
    for (i = 0; i < f->ctl.n; i++) if (f->ctl.v[i]->kind == 'L') f->ctl.v[i]->has_exit = 1;
    if (f->trap_depth > 0 || !f->r) return;
    if (!f->r->may_leave) {
        f->r->may_leave = 1;
        f->r->leave_line = at->line;
        f->r->leave_what = what;
    }
}

void note_impure(Fn *f, Node *at, const char *what)
{
    if (f->kind == R_PLAN)
        error_at(at->file, at->line, "PLAN %s must be free of side effects: %s is not allowed in a plan", f->r->name, what);
}

Ctl *innermost_w(Fn *f)
{
    int i;
    for (i = f->ctl.n - 1; i >= 0; i--) if (f->ctl.v[i]->kind == 'L' && f->ctl.v[i]->lkind == 'W') return f->ctl.v[i];
    return NULL;
}

/* traps entered inside the construct at ctl index `upto` must be dropped when jumping out of it */
void emit_trap_drops(Fn *f, int upto)
{
    int i;
    for (i = f->ctl.n - 1; i >= upto; i--)
        if (f->ctl.v[i]->kind == 'T') emit(f, "kb_trap_drop(&kbtr%d);\n", f->ctl.v[i]->id);
}

/* ------------------------------------------------------------------ annotations */

Type *annot_type(const char *spec, int file, int line)
{
    const char *p = spec;
    int rank = 0;
    Type *t = NULL;
    while (*p == ' ') p++;
    /* m x ... prefixes */
    for (;;) {
        const char *q = p;
        while (isdigit((unsigned char)*q)) q++;
        if (q > p && (*q == 'x' || *q == 'X' || *q == '*')) { rank++; p = q + 1; continue; }
        if (q > p && (unsigned char)q[0] == 0xC3 && (unsigned char)q[1] == 0x97) { rank++; p = q + 2; continue; }
        break;
    }
    if (strcmp(p, "0") == 0) t = ty_bitsn(1);
    else if (isdigit((unsigned char)*p)) {
        int n = atoi(p);
        const char *dot = strchr(p, '.');
        if (!dot || strcmp(dot, ".0") != 0) error_at(file, line, "annotation [:%s]: write n.0 for an n-bit value", spec);
        if (n < 1 || n > 64) { error_at(file, line, "annotation [:%s]: width must be 1 to 64", spec); n = 64; }
        t = ty_bitsn(n);
    } else if (strcmp(p, "i") == 0) t = ty_int;
    else if (strcmp(p, "r") == 0) t = ty_real;
    else if (strcmp(p, "b") == 0) t = ty_bool;
    else if (strcmp(p, "s") == 0) t = ty_str;
    else { error_at(file, line, "annotation [:%s] is not understood (use n.0, 0, i, r, b or s)", spec); t = ty_int; }
    return rank ? ty_array(t, rank) : t;
}

/* ------------------------------------------------------------------ names */

Sym *declare_local(Fn *f, const char *name, Type *t, Node *at)
{
    Sym *y;
    if (scope_find_local(f->rscope, name)) {
        error_at(at->file, at->line, "%s is already declared in this routine", name);
        return scope_find_local(f->rscope, name);
    }
    y = sym_new(SY_LOCAL, name, t, fmt("v_%s", mangle(name)));
    y->file = at->file;
    y->line = at->line;
    scope_add(f->rscope, y);
    bprintf(&f->decl, "    %s%s %s;\n", cty(t), f->volat ? " volatile" : "", y->cname);
    if (t->k == TY_REC || t->k == TY_TUPLE) emit_init_value(&f->init, y->cname, t, NULL, 0, 1);
    else bprintf(&f->init, "    %s = %s;\n", y->cname, default_val(t));
    emit_release(&f->epi, y->cname, t, 1);
    return y;
}

static Sym *field_sym(Fn *f, Field *fl)
{
    Sym *y = sym_new(SY_FIELD, fl->name, fl->ty, NULL);
    y->fld = fl;
    if (f->cls->kind == 'T') y->cname = fmt("this_->f_%s", mangle(fl->name));
    else if (fl->owner->kind == 'A') y->cname = xstrdup("((kb_active *)this_)->iStatus");
    else y->cname = fmt("((struct kbC_%s *)this_)->f_%s", mangle(fl->owner->name), mangle(fl->name));
    return y;
}

Sym *lookup(Fn *f, const char *name, Node *at)
{
    Sym *y = scope_find(f->scope, name);
    if (y) return y;
    if (f->cls && f->cls->kind != 'M') {
        Field *fl = find_field(f->cls, name);
        if (fl) return field_sym(f, fl);
    }
    y = scope_find(G_scope, name);
    if (y && y->k == SY_GLOBAL && f->kind == R_PLAN && at)
        error_at(at->file, at->line, "PLAN %s cannot use the shared variable %s; plans only see their own V, Z and R values",
                 f->r->name, name);
    return y;
}

static X const_x(Value *v, Type *ty)
{
    switch (v->ty->k) {
    case TY_INT:
        if (v->i == INT64_MIN) return mkx(xstrdup("INT64_MIN"), ty ? ty : ty_int);
        return mkx(fmt("INT64_C(%lld)", (long long)v->i), ty ? ty : ty_int);
    case TY_REAL: {
        char *s = fmt("%.17g", v->r);
        if (!strpbrk(s, ".eEn")) s = fmt("%s.0", s);
        return mkx(s, ty_real);
    }
    case TY_BOOL: return mkx(xstrdup(v->i ? "1" : "0"), ty_bool);
    case TY_STR: return mkx(str_lit(v->s, v->slen), ty_str);
    }
    return errx();
}

/* ------------------------------------------------------------------ conversions */

int assignable(Type *to, Type *from)
{
    if (to->k == TY_ERR || from->k == TY_ERR) return 1;
    switch (to->k) {
    case TY_INT: return from->k == TY_INT || from->k == TY_BITS;
    case TY_REAL: return from->k == TY_REAL || from->k == TY_INT || from->k == TY_BITS;
    case TY_BOOL: return from->k == TY_BOOL || (from->k == TY_BITS && from->bits == 1);
    case TY_BITS: return from->k == TY_BITS || from->k == TY_INT || (to->bits == 1 && from->k == TY_BOOL);
    case TY_STR: return from->k == TY_STR;
    case TY_ARR: return from->k == TY_ARR && ty_eq(to, from);
    case TY_REC: return from->k == TY_REC && to->cls == from->cls;
    case TY_OBJ:
        if (from->k == TY_NOTHING) return 1;
        if (from->k != TY_OBJ) return 0;
        if (to->cls->kind == 'M') return class_implements(from->cls, to->cls) || from->cls == to->cls;
        return class_is_a(from->cls, to->cls);
    case TY_TUPLE: return ty_eq(to, from);
    }
    return 0;
}

char *conv(Fn *f, X x, Type *to, Node *at, const char *what)
{
    Type *fr = x.ty;
    (void)f;
    if (to->k == TY_ERR || fr->k == TY_ERR) return x.c;
    if (!assignable(to, fr)) {
        if (to->k == TY_INT && fr->k == TY_REAL)
            error_at(at->file, at->line, "%s: a REAL does not convert to INTEGER silently; use INT(), FIX() or CINT()", what);
        else
            error_at(at->file, at->line, "%s: expected %s, found %s", what, ty_name(to), ty_name(fr));
        return x.c;
    }
    switch (to->k) {
    case TY_INT: return fr->k == TY_BITS ? fmt("((kb_int)(%s))", x.c) : x.c;
    case TY_REAL: return fr->k == TY_REAL ? x.c : fr->k == TY_BITS ? fmt("((kb_real)(kb_int)(%s))", x.c) : fmt("((kb_real)(%s))", x.c);
    case TY_BOOL: return fr->k == TY_BITS ? fmt("((%s) != 0)", x.c) : x.c;
    case TY_BITS:
        if (fr->k == TY_BOOL) return fmt("((kb_bits)((%s) != 0))", x.c);
        if (fr->k == TY_BITS && fr->bits <= to->bits) return x.c;
        if (to->bits == 64) return fmt("((kb_bits)(%s))", x.c);
        return fmt("((kb_bits)(%s) & KB_MASK(%d))", x.c, to->bits);
    case TY_OBJ: return fr->k == TY_NOTHING ? xstrdup("((kb_obj *)0)") : x.c;
    }
    return x.c;
}

/* ------------------------------------------------------------------ order of evaluation */
/*
 * Operands, arguments and indices are worked out from left to right.  C
 * leaves the order open, so an operand is put into a temporary first when
 * a neighbour could change it, or be changed by it.  Expressions without
 * effects, and everything in a plan, stay one C expression.
 */

static int routine_effects(const char *name)
{
    Routine *r = find_routine(name);
    int ci;
    if (r) return r->kind != R_PLAN;
    ci = cmd_find_func(name, -1);
    if (ci < -1) ci = -2 - ci;           /* any number of arguments */
    return ci >= 0 && (kb_cmds[ci].flags & F_IMPURE) != 0;
}

/* whether any type has a method of this name */
static int method_name(const char *name)
{
    int i;
    for (i = 0; i < G_prog->classes.n; i++) if (find_method(G_prog->classes.v[i], name)) return 1;
    return is_ao_builtin(name);
}

/* whether working out n can change anything */
int has_effects(Fn *f, Node *n)
{
    int i;
    if (!n || f->kind == R_PLAN) return 0;
    switch (n->k) {
    case E_INT: case E_REAL: case E_STR: case E_BOOL: case E_NOTHING: case E_THIS: case E_HELD: return 0;
    case E_NEWL: return 1;
    case E_NAME: case E_CALL: {
        Node *c = n->k == E_CALL ? n->a : n;
        if (c->k == E_NAME) {
            Sym *y = lookup(f, c->name, NULL);
            if (y && y->k == SY_LOCAL && y->rslot == -1 && n->k == E_CALL) return 1;
            if (!y && ((f->cls && f->cls->kind != 'M' && find_method(f->cls, c->name)) || routine_effects(c->name))) return 1;
        } else if (c->k == E_BASE) return 1;
        else if (c->k == E_FIELD ? method_name(c->name) || has_effects(f, c->a) : has_effects(f, c)) return 1;
        break;
    }
    case E_FIELD: if (method_name(n->name)) return 1; break;
    case E_CMDFN: if (kb_cmds[n->cmd].flags & F_IMPURE) return 1; break;
    case E_QUANT: if (n->op == Q_MU || n->op == Q_UM) return 1; break;
    }
    if (n->k != E_CALL && has_effects(f, n->a)) return 1;
    if (has_effects(f, n->b) || has_effects(f, n->c) || has_effects(f, n->d)) return 1;
    for (i = 0; i < n->list.n; i++) if (has_effects(f, n->list.v[i])) return 1;
    return 0;
}

/* a value nothing can change */
static int is_fixed(Fn *f, Node *n)
{
    Sym *y;
    switch (n->k) {
    case E_INT: case E_REAL: case E_STR: case E_BOOL: case E_NOTHING: case E_HELD: return 1;
    case E_NAME: y = lookup(f, n->name, NULL); return y && y->k == SY_CONST;
    }
    return 0;
}

/* whether a, worked out before b, has to be put away first */
static int must_hold(Fn *f, Node *a, Node *b)
{
    return !is_fixed(f, a) && !is_fixed(f, b) && (has_effects(f, b) || has_effects(f, a));
}

static int must_hold_any(Fn *f, NodeVec *v, int i)
{
    int j;
    for (j = i + 1; j < v->n; j++) if (must_hold(f, v->v[i], v->v[j])) return 1;
    return 0;
}

/* works x out now, in the prelude, and gives the temporary that has it */
X hold(Fn *f, X x)
{
    X t;
    const char *c = x.c;
    if (strncmp(c, "kbt", 3) == 0) {
        for (c += 3; isdigit((unsigned char)*c); c++) ;
        if (!*c) return x;
    }
    switch (x.ty->k) {
    case TY_INT: case TY_REAL: case TY_BOOL: case TY_BITS: case TY_OBJ: case TY_ARR:
        t = mkx(newtmp(f, x.ty), x.ty);
        pre(f, "%s = %s;\n", t.c, x.c);
        return t;
    case TY_STR:
        /* kept alive by the pool: the variable it came from may be given another */
        t = mkx(newtmp(f, ty_str), x.ty->max ? ty_str : x.ty);
        pre(f, "%s = kb_ts(kb_str_retain(%s));\n", t.c, x.c);
        f->pooled = 1;
        return t;
    case TY_REC:
        t = mkx(newtmp(f, x.ty), x.ty);
        pre(f, "kbcp_%s((void *)&%s, (const void *)&(%s));\n", mangle(x.ty->cls->name), t.c, x.c);
        t.lv = 1;
        return t;
    }
    return x;
}

static Node *held_node(Node *at, X x)
{
    Node *n = xcalloc(1, sizeof *n);
    X *px = xmalloc(sizeof *px);
    *px = x;
    n->k = E_HELD;
    n->file = at->file;
    n->line = at->line;
    n->sym = px;
    return n;
}

/* a place such as a(F(1)).b(i): the same place with every index worked out
   already, so that it can be named again without running F again */
Node *hold_indices(Fn *f, Node *n)
{
    Node *c;
    int i;
    if (n->k != E_CALL && n->k != E_FIELD && n->k != E_COMP) return n;
    if (n->k == E_CALL && n->a->k == E_NAME) {
        Sym *y = lookup(f, n->a->name, NULL);
        if (!y || y->k == SY_CONST || (y->k == SY_LOCAL && y->rslot == -1)) return n;
    } else if (n->k == E_CALL && !(n->a->k == E_FIELD && !method_name(n->a->name))) return n;
    c = xcalloc(1, sizeof *c);
    *c = *n;
    if (c->a) c->a = hold_indices(f, n->a);
    if (n->k == E_CALL) {
        c->list.v = xcalloc((size_t)n->list.n + 1, sizeof *c->list.v);
        for (i = 0; i < n->list.n; i++)
            c->list.v[i] = is_fixed(f, n->list.v[i]) ? n->list.v[i] : held_node(n->list.v[i], hold(f, gen_expr(f, n->list.v[i])));
    }
    return c;
}

/* ------------------------------------------------------------------ assignment */

static void check_writable(Fn *f, X lv, Node *at)
{
    (void)f;
    if (!lv.lv) { error_at(at->file, at->line, "this is not something that can be assigned to"); return; }
    if (lv.root && lv.root->readonly) {
        if (lv.root->is_v)
            error_at(at->file, at->line, "%s is an input value (V) of the plan and cannot be changed; copy it into a Z value first", lv.root->name);
        else if (lv.root->k == SY_CONST)
            error_at(at->file, at->line, "%s is a constant", lv.root->name);
        else
            error_at(at->file, at->line, "%s cannot be assigned here (it is a loop counter or a quantifier variable)", lv.root->name);
    }
}

void emit_assign(Fn *f, X lv, X rhs, Node *at)
{
    Type *t = lv.ty;
    char *r;
    check_writable(f, lv, at);
    if (lv.root && lv.root->k == SY_RESULT) emit(f, "kbrs%d = 1;\n", lv.root->rslot - 1);
    if (t->k == TY_TUPLE) { error_at(at->file, at->line, "assign the results of a plan with => (a, b)"); return; }
    r = conv(f, rhs, t, at, "assignment");
    switch (t->k) {
    case TY_STR:
        if (t->max) emit(f, "kb_str_setmax((kb_str **)&(%s), %s, %lld);\n", lv.c, r, (long long)t->max);
        else emit(f, "kb_str_set((kb_str **)&(%s), %s);\n", lv.c, r);
        break;
    case TY_ARR: emit(f, "kb_arr_assign((kb_arr **)&(%s), %s);\n", lv.c, r); break;
    case TY_OBJ: emit(f, "kb_obj_set((kb_obj **)&(%s), %s);\n", lv.c, r); break;
    case TY_REC: emit(f, "kbcp_%s((void *)&(%s), (const void *)&(%s));\n", mangle(t->cls->name), lv.c, r); break;
    default: emit(f, "%s = %s;\n", lv.c, r);
    }
}

/* ------------------------------------------------------------------ calls */

static X call_result(Fn *f, char *call, Type *rt)
{
    char *tmp;
    switch (rt->k) {
    case TY_VOID: return mkx(call, ty_void);
    case TY_STR: f->pooled = 1; return mkx(fmt("kb_ts(%s)", call), rt->max ? ty_str : rt);
    case TY_ARR: f->pooled = 1; return mkx(fmt("kb_ta(%s)", call), rt);
    case TY_OBJ: f->pooled = 1; return mkx(fmt("kb_to(%s)", call), rt);
    case TY_REC: case TY_TUPLE: {
        X x;
        tmp = newtmp(f, rt);
        if (rt->k == TY_TUPLE || rt->cls->has_heap) {
            /* the value of the last round goes only when the new one is there:
               the call may leave */
            pre(f, "{ %s kb_new = %s;\n", cty(rt), call);
            emit_release(f->pre, tmp, rt, f->ind + 1);
            pre(f, "  %s = kb_new; }\n", tmp);
        } else
            pre(f, "%s = %s;\n", tmp, call);
        x = mkx(tmp, rt);
        x.lv = 1;
        return x;
    }
    }
    return mkx(call, rt);
}

char *gen_call_args(Fn *f, Routine *r, NodeVec *args, Node *at, int first_comma)
{
    Buf b = {0, 0, 0};
    int i;
    if (args->n != r->params.n) {
        error_at(at->file, at->line, "%s expects %d argument(s), given %d", r->name, r->params.n, args->n);
        return xstrdup("");
    }
    for (i = 0; i < args->n; i++) {
        Decl *d = r->params.v[i];
        Type *pt = r->ptypes[i];
        X a;
        char *what = fmt("argument %d of %s", i + 1, r->name);
        int early = must_hold_any(f, args, i);
        if (i > 0 || first_comma) bput(&b, ", ");
        if (pt->k == TY_ARR || pt->k == TY_REC || (d->byref && r->kind != R_PLAN)) {
            a = gen_expr(f, early ? hold_indices(f, args->v[i]) : args->v[i]);
            if (early && pt->k == TY_REC && !d->byref) a = hold(f, a);
            if (pt->k == TY_REC && !a.lv) {
                char *tmp = newtmp(f, a.ty);
                X tx = mkx(tmp, a.ty);
                tx.lv = 1;
                pre(f, "kbcp_%s((void *)&%s, (const void *)&(%s));\n", mangle(a.ty->cls->name), tmp, a.c);
                a = tx;
            }
            if (!ty_eq(pt, a.ty) && !(pt->k == TY_STR && a.ty->k == TY_STR) && a.ty->k != TY_ERR)
                error_at(args->v[i]->file, args->v[i]->line, "%s: expected %s, found %s", what, ty_name(pt), ty_name(a.ty));
            if (pt->k == TY_ARR) {
                if (!a.lv) error_at(args->v[i]->file, args->v[i]->line, "%s: pass an array variable", what);
                if (r->kind == R_PLAN) bput(&b, a.c);
                else {
                    if (a.root && a.root->readonly && a.root->is_v)
                        error_at(args->v[i]->file, args->v[i]->line, "%s: V value %s cannot be passed BYREF", what, a.root->name);
                    bprintf(&b, "(kb_arr **)&(%s)", a.c);
                }
            } else if (pt->k == TY_REC) {
                bprintf(&b, "(%s *)&(%s)", cty(pt), a.c);
            } else {
                if (!a.lv) error_at(args->v[i]->file, args->v[i]->line, "%s is BYREF and needs a variable", what);
                else if (a.root && a.root->readonly)
                    error_at(args->v[i]->file, args->v[i]->line, "%s: %s cannot be passed BYREF", what, a.root->name);
                if (pt->k == TY_STR && ((pt->max != 0) != (a.ty->max != 0)))
                    error_at(args->v[i]->file, args->v[i]->line, "%s: BYREF needs exactly %s", what, ty_name(pt));
                bput(&b, addr_of(a));
            }
        } else {
            a = gen_expr(f, args->v[i]);
            if (early) a = hold(f, a);
            bput(&b, conv(f, a, pt, args->v[i], what));
        }
    }
    return b.s ? b.s : xstrdup("");
}

X gen_routine_call(Fn *f, Routine *r, NodeVec *args, Node *at, const char *self)
{
    char *as;
    if (f->kind == R_PLAN) {
        if (r->kind != R_PLAN || r->owner)
            error_at(at->file, at->line, "PLAN %s can only call other plans, not %s %s", f->r->name,
                     r->kind == R_SUB ? "SUB" : "FUNCTION", r->name);
        else
            VPUSH(f->r->plan_calls, r);
    }
    if (name_leaves(r->name)) note_leave(f, at, fmt("the call to %s", r->name));
    as = gen_call_args(f, r, args, at, self != NULL);
    return call_result(f, fmt("%s(%s%s)", routine_cname(r), self ? self : "", as), r->ret ? r->ret : ty_void);
}

/* evaluate an object expression once */
static char *obj_once(Fn *f, X o)
{
    const char *c = o.c;
    int simple = 1;
    for (; *c; c++) if (!(isalnum((unsigned char)*c) || *c == '_')) simple = 0;
    if (simple) return o.c;
    {
        char *t = newtmp(f, ty_nothing);
        pre(f, "%s = %s;\n", t, o.c);
        return t;
    }
}

static int is_ao_builtin(const char *name)
{
    return strcmp(name, "SetActive") == 0 || strcmp(name, "Cancel") == 0 || strcmp(name, "IsActive") == 0 ||
           strcmp(name, "After") == 0 || strcmp(name, "RequestKey") == 0 || strcmp(name, "Complete") == 0;
}

static X gen_ao_builtin(Fn *f, const char *o, const char *name, NodeVec *args, Node *at)
{
    int need = (strcmp(name, "After") == 0 || strcmp(name, "Complete") == 0) ? 1 : 0;
    char *a = NULL;
    if (args->n != need) { error_at(at->file, at->line, "%s expects %d argument(s)", name, need); return errx(); }
    if (need) a = conv(f, gen_expr(f, args->v[0]), ty_int, args->v[0], fmt("argument of %s", name));
    if (strcmp(name, "SetActive") == 0) return mkx(fmt("kb_ao_setactive(%s)", o), ty_void);
    if (strcmp(name, "Cancel") == 0) return mkx(fmt("kb_ao_cancel(%s)", o), ty_void);
    if (strcmp(name, "IsActive") == 0) return mkx(fmt("kb_ao_isactive(%s)", o), ty_bool);
    if (strcmp(name, "After") == 0) return mkx(fmt("kb_ao_after(%s, %s)", o, a), ty_void);
    if (strcmp(name, "RequestKey") == 0) return mkx(fmt("kb_ao_reqkey(%s)", o), ty_void);
    return mkx(fmt("kb_ao_complete(%s, %s)", o, a), ty_void);
}

static X gen_method_call(Fn *f, X obj, Routine *m, NodeVec *args, Node *at)
{
    Class *c = obj.ty->cls;
    char *as;
    if (f->kind == R_PLAN) { error_at(at->file, at->line, "plans cannot call methods (%s)", m->name); return errx(); }
    if (name_leaves(m->name)) note_leave(f, at, fmt("the call to %s", m->name));
    if (obj.ty->k == TY_REC) {
        X o = obj;
        if (!o.lv) {
            char *tmp = newtmp(f, o.ty);
            pre(f, "kbcp_%s((void *)&%s, (const void *)&(%s));\n", mangle(c->name), tmp, o.c);
            o = mkx(tmp, o.ty);
        }
        as = gen_call_args(f, m, args, at, 1);
        return call_result(f, fmt("%s((%s *)&(%s)%s)", routine_cname(m), cty(obj.ty), o.c, as), m->ret ? m->ret : ty_void);
    }
    {
        char *o = obj_once(f, obj);
        as = gen_call_args(f, m, args, at, 1);
        if (c->kind == 'M')
            return call_result(f, fmt("((%s)kb_byname(%s, \"%s\"))(%s%s)", fnptr_type(m, 1), o, m->name, o, as),
                               m->ret ? m->ret : ty_void);
        return call_result(f, fmt("((%s)kb_vt(%s, %d))(%s%s)", fnptr_type(m, 1), o, m->slot, o, as), m->ret ? m->ret : ty_void);
    }
}

/* ------------------------------------------------------------------ builtin functions */

static X gen_cmdfn(Fn *f, int ci, NodeVec *args, Node *at)
{
    const Cmd *c = &kb_cmds[ci];
    Buf b = {0, 0, 0};
    const char *p = c->params;
    int i = 0, any_real = 0, optional = 0;
    char suffix[4] = "";
    Type *rt;
    X xs[8];
    if (c->flags & F_IMPURE) note_impure(f, at, c->name);
    if (c->flags & F_LEAVE) note_leave(f, at, c->name);
    {
        const char *q = c->params;
        for (i = 0; i < args->n && i < 8; i++) {
            int early = must_hold_any(f, args, i);
            while (*q == '?') q++;
            xs[i] = gen_expr(f, early && *q == 'S' ? hold_indices(f, args->v[i]) : args->v[i]);
            if (early && *q != 'S') xs[i] = hold(f, xs[i]);
            if (*q) q++;
        }
    }
    i = 0;
    for (; *p; p++) {
        char k = *p;
        char *a;
        if (k == '?') { optional = 1; continue; }
        if (i >= args->n) {
            if (!optional) { error_at(at->file, at->line, "%s needs more arguments", c->name); break; }
            if (b.n) bput(&b, ", ");
            bput(&b, "KB_ABSENT");
            continue;
        }
        if (b.n) bput(&b, ", ");
        switch (k) {
        case 'i': a = conv(f, xs[i], ty_int, args->v[i], fmt("argument %d of %s", i + 1, c->name)); break;
        case 'r': a = conv(f, xs[i], ty_real, args->v[i], fmt("argument %d of %s", i + 1, c->name)); break;
        case 's': a = conv(f, xs[i], ty_str, args->v[i], fmt("argument %d of %s", i + 1, c->name)); break;
        case 'b': a = conv(f, xs[i], ty_bool, args->v[i], fmt("argument %d of %s", i + 1, c->name)); break;
        case 'n':
            if (xs[i].ty->k == TY_REAL) any_real = 1;
            else if (!is_intlike(xs[i].ty) && xs[i].ty->k != TY_ERR)
                error_at(args->v[i]->file, args->v[i]->line, "%s needs a number, found %s", c->name, ty_name(xs[i].ty));
            a = xs[i].ty->k == TY_BITS ? fmt("((kb_int)(%s))", xs[i].c) : xs[i].c;
            break;
        case 'p':
            switch (xs[i].ty->k) {
            case TY_INT: strcpy(suffix, "_i"); a = xs[i].c; break;
            case TY_BITS: strcpy(suffix, "_i"); a = fmt("((kb_int)(%s))", xs[i].c); break;
            case TY_REAL: strcpy(suffix, "_r"); a = xs[i].c; break;
            case TY_BOOL: strcpy(suffix, "_b"); a = xs[i].c; break;
            case TY_STR: return mkx(xs[i].c, ty_str);
            default:
                error_at(args->v[i]->file, args->v[i]->line, "%s cannot convert %s", c->name, ty_name(xs[i].ty));
                a = xs[i].c;
            }
            break;
        case 'S':
            if (!xs[i].lv || xs[i].ty->k != TY_STR) error_at(args->v[i]->file, args->v[i]->line, "%s needs a STRING variable", c->name);
            else if (xs[i].root && xs[i].root->readonly) error_at(args->v[i]->file, args->v[i]->line, "%s cannot be changed here", xs[i].root->name);
            a = fmt("(kb_str **)&(%s)", xs[i].c);
            break;
        default: a = xs[i].c;
        }
        bput(&b, a);
        i++;
    }
    if (i < args->n) error_at(at->file, at->line, "%s takes %d argument(s), given %d", c->name, i, args->n);
    if (strchr(c->params, 'n')) {
        strcpy(suffix, any_real ? "_r" : "_i");
        if (any_real) {
            /* promote the integer arguments of a mixed call */
            Buf r = {0, 0, 0};
            int j;
            for (j = 0; j < args->n; j++) {
                if (j) bput(&r, ", ");
                bput(&r, xs[j].ty->k == TY_REAL ? xs[j].c : fmt("((kb_real)(%s))", xs[j].ty->k == TY_BITS ? fmt("(kb_int)(%s)", xs[j].c) : xs[j].c));
            }
            bfree(&b);
            b = r;
        }
    }
    switch (c->ret) {
    case 'i': rt = ty_int; break;
    case 'r': rt = ty_real; break;
    case 's': rt = ty_str; break;
    case 'b': rt = ty_bool; break;
    case 'N': rt = any_real ? ty_real : ty_int; break;
    default: rt = ty_void;
    }
    if (strcmp(c->cfunc, "(kb_real)") == 0) return mkx(fmt("((kb_real)(%s))", b.s ? b.s : "0"), ty_real);
    if (c->kind == C_STMT) return mkx(fmt("%s(%s)", c->cfunc, b.s ? b.s : ""), ty_void);
    return call_result(f, fmt("%s%s(%s)", c->cfunc, suffix, b.s ? b.s : ""), rt);
}

/* N, UBOUND, LBOUND, IIF */
static int gen_special(Fn *f, const char *name, NodeVec *args, Node *at, X *out)
{
    if (ieq(name, "N") || ieq(name, "UBOUND") || ieq(name, "LBOUND")) {
        X a;
        char *d = xstrdup("1");
        if (args->n < 1 || args->n > 2 || (ieq(name, "N") && args->n != 1)) {
            error_at(at->file, at->line, "%s takes an array%s", name, ieq(name, "N") ? "" : " and an optional dimension");
            *out = errx();
            return 1;
        }
        a = gen_expr(f, args->v[0]);
        if (a.ty->k != TY_ARR && a.ty->k != TY_ERR) error_at(at->file, at->line, "%s needs an array, found %s", name, ty_name(a.ty));
        if (args->n == 2) {
            X dx = gen_expr(f, args->v[1]);
            if (has_effects(f, args->v[1])) dx = hold(f, dx);
            d = conv(f, dx, ty_int, args->v[1], "the dimension");
        }
        if (ieq(name, "N")) *out = mkx(fmt("kb_ncomp(%s)", a.c), ty_int);
        else if (ieq(name, "UBOUND")) *out = mkx(fmt("kb_ubound(%s, %s)", a.c, d), ty_int);
        else *out = mkx(xstrdup("INT64_C(0)"), ty_int);
        return 1;
    }
    if (ieq(name, "IIF")) {
        X c, a, b;
        Buf pa = {0, 0, 0}, pb = {0, 0, 0}, *save = f->pre;
        Type *t;
        if (args->n != 3) { error_at(at->file, at->line, "IIF takes a condition and two values"); *out = errx(); return 1; }
        c = mkx(gen_cond(f, args->v[0]), ty_bool);
        f->pre = &pa; a = gen_expr(f, args->v[1]);
        f->pre = &pb; b = gen_expr(f, args->v[2]);
        f->pre = save;
        if (ty_eq(a.ty, b.ty) || (a.ty->k == TY_STR && b.ty->k == TY_STR)) t = a.ty;
        else if (is_num(a.ty) && is_num(b.ty)) t = (a.ty->k == TY_REAL || b.ty->k == TY_REAL) ? ty_real : ty_int;
        else if (a.ty->k == TY_OBJ && b.ty->k == TY_NOTHING) t = a.ty;
        else if (b.ty->k == TY_OBJ && a.ty->k == TY_NOTHING) t = b.ty;
        else { error_at(at->file, at->line, "IIF: %s and %s do not mix", ty_name(a.ty), ty_name(b.ty)); t = a.ty; }
        if (t->k == TY_STR && t->max) t = ty_str;
        if (!pa.s && !pb.s && t->k != TY_REC) {
            *out = mkx(fmt("((%s) ? %s : %s)", c.c, conv(f, a, t, args->v[1], "IIF"), conv(f, b, t, args->v[2], "IIF")), t);
            return 1;
        }
        {
            char *tmp = newtmp(f, t);
            int ind = f->ind;
            pre(f, "if (%s) {\n", c.c);
            if (pa.s) bput(f->pre, pa.s);
            f->ind = ind + 1;
            if (t->k == TY_REC) pre(f, "kbcp_%s((void *)&%s, (const void *)&(%s));\n", mangle(t->cls->name), tmp, a.c);
            else pre(f, "%s = %s;\n", tmp, conv(f, a, t, args->v[1], "IIF"));
            f->ind = ind;
            pre(f, "} else {\n");
            if (pb.s) bput(f->pre, pb.s);
            f->ind = ind + 1;
            if (t->k == TY_REC) pre(f, "kbcp_%s((void *)&%s, (const void *)&(%s));\n", mangle(t->cls->name), tmp, b.c);
            else pre(f, "%s = %s;\n", tmp, conv(f, b, t, args->v[2], "IIF"));
            f->ind = ind;
            pre(f, "}\n");
            *out = mkx(tmp, t);
            out->lv = t->k == TY_REC;
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ arrays and components */

static X index_array(Fn *f, X a, NodeVec *idx, Node *at)
{
    Buf b = {0, 0, 0};
    int i;
    X r;
    if (a.ty->k != TY_ARR) { error_at(at->file, at->line, "%s cannot be indexed", ty_name(a.ty)); return errx(); }
    if (idx->n != a.ty->rank) {
        error_at(at->file, at->line, "this array has %d dimension(s) but %d index(es) were given", a.ty->rank, idx->n);
        return errx();
    }
    for (i = 0; i < idx->n; i++) {
        X ix = gen_expr(f, idx->v[i]);
        /* an index that changes things may resize this very array */
        if (has_effects(f, idx->v[i]) || must_hold_any(f, idx, i)) ix = hold(f, ix);
        bprintf(&b, ", %s", conv(f, ix, ty_int, idx->v[i], "an array index"));
    }
    r = mkx(fmt("(*(%s *)kb_at%d(%s%s))", elem_cty(a.ty->elem), idx->n, a.c, b.s), a.ty->elem);
    r.lv = 1;
    r.root = a.root;
    return r;
}

static X field_of(Fn *f, X o, Field *fl, Node *at)
{
    X r;
    (void)f; (void)at;
    if (o.ty->k == TY_REC) {
        r = mkx(fmt("(%s).f_%s", o.c, mangle(fl->name)), fl->ty);
        r.lv = o.lv;
        r.root = o.root;
        return r;
    }
    if (fl->owner->kind == 'A') r = mkx(fmt("((kb_active *)kb_chk(%s))->iStatus", o.c), ty_int);
    else r = mkx(fmt("((struct kbC_%s *)kb_chk(%s))->f_%s", mangle(fl->owner->name), o.c, mangle(fl->name)), fl->ty);
    r.lv = 1;
    return r;
}

static X gen_comp(Fn *f, X o, kint n, Node *at)
{
    if (o.ty->k == TY_REC) {
        Class *c = o.ty->cls;
        if (n < 0 || n >= c->fields.n) { error_at(at->file, at->line, "%s has no component %lld", c->name, (long long)n); return errx(); }
        return field_of(f, o, c->fields.v[n], at);
    }
    if (o.ty->k == TY_TUPLE) {
        Routine *p = o.ty->plan;
        X r;
        if (n < 0 || n >= p->results.n) { error_at(at->file, at->line, "PLAN %s has no result %lld", p->name, (long long)n); return errx(); }
        r = mkx(fmt("(%s).r%lld", o.c, (long long)n), p->rtypes[n]);
        r.lv = o.lv;
        return r;
    }
    if (o.ty->k == TY_ARR) {
        X r;
        if (o.ty->rank != 1) { error_at(at->file, at->line, "component .%lld needs a one-dimensional array", (long long)n); return errx(); }
        r = mkx(fmt("(*(%s *)kb_at1(%s, INT64_C(%lld)))", elem_cty(o.ty->elem), o.c, (long long)n), o.ty->elem);
        r.lv = 1;
        r.root = o.root;
        return r;
    }
    if (o.ty->k != TY_ERR) error_at(at->file, at->line, "%s has no numbered components", ty_name(o.ty));
    return errx();
}

/* ------------------------------------------------------------------ operators */

static int cmp_op(int op) { return op == O_EQ || op == O_NE || op == O_LT || op == O_GT || op == O_LE || op == O_GE; }
static const char *c_cmp(int op)
{
    switch (op) { case O_EQ: return "=="; case O_NE: return "!="; case O_LT: return "<"; case O_GT: return ">"; case O_LE: return "<="; }
    return ">=";
}

static X to_str(Fn *f, X x)
{
    switch (x.ty->k) {
    case TY_STR: return x;
    case TY_INT: f->pooled = 1; return mkx(fmt("kb_ts(kb_str_i(%s))", x.c), ty_str);
    case TY_BITS: f->pooled = 1; return mkx(fmt("kb_ts(kb_str_i((kb_int)(%s)))", x.c), ty_str);
    case TY_REAL: f->pooled = 1; return mkx(fmt("kb_ts(kb_str_r(%s))", x.c), ty_str);
    case TY_BOOL: f->pooled = 1; return mkx(fmt("kb_ts(kb_str_b(%s))", x.c), ty_str);
    }
    return mkx(xstrdup("kb_empty"), ty_err);
}

static const char *opname(int op)
{
    switch (op) {
    case O_PLUS: return "+"; case O_MINUS: return "-"; case O_STAR: return "*"; case O_SLASH: return "/";
    case O_BSLASH: return "\\"; case O_CARET: return "^"; case O_AMP: return "&";
    case KWOP(K_MOD): return "MOD"; case KWOP(K_AND): return "AND"; case KWOP(K_OR): return "OR";
    case KWOP(K_XOR): return "XOR"; case KWOP(K_SHL): return "SHL"; case KWOP(K_SHR): return "SHR";
    case KWOP(K_ANDALSO): return "ANDALSO"; case KWOP(K_ORELSE): return "ORELSE";
    }
    return c_cmp(op);
}

static X gen_short_circuit(Fn *f, Node *n)
{
    char *l = gen_cond(f, n->a);
    Buf rp = {0, 0, 0}, *save = f->pre;
    char *r;
    int ind = f->ind;
    f->pre = &rp;
    f->ind = ind + 1;
    r = gen_cond(f, n->b);
    f->pre = save;
    f->ind = ind;
    if (!rp.s) return mkx(fmt("(%s %s %s)", l, n->op == KWOP(K_ANDALSO) ? "&&" : "||", r), ty_bool);
    {
        char *t = newtmp(f, ty_bool);
        pre(f, "%s = %s;\n", t, l);
        pre(f, "if (%s%s) {\n", n->op == KWOP(K_ANDALSO) ? "" : "!", t);
        bput(f->pre, rp.s);
        f->ind = ind + 1;
        pre(f, "%s = %s;\n", t, r);
        f->ind = ind;
        pre(f, "}\n");
        return mkx(t, ty_bool);
    }
}

static X gen_bin(Fn *f, Node *n)
{
    X a, b;
    Type *ta, *tb;
    int op = n->op;
    if (op == KWOP(K_ANDALSO) || op == KWOP(K_ORELSE)) return gen_short_circuit(f, n);
    a = gen_expr(f, n->a);
    if (must_hold(f, n->a, n->b)) a = hold(f, a);
    b = gen_expr(f, n->b);
    ta = a.ty; tb = b.ty;
    if (ta->k == TY_ERR || tb->k == TY_ERR) return errx();
    if (ta->k == TY_VOID || tb->k == TY_VOID) { error_at(n->file, n->line, "a SUB has no value to use in an expression"); return errx(); }

    if (op == O_AMP) {
        X sa = to_str(f, a), sb = to_str(f, b);
        if (sa.ty->k == TY_ERR || sb.ty->k == TY_ERR) { error_at(n->file, n->line, "& joins strings, numbers and booleans, not %s", ty_name(sa.ty->k == TY_ERR ? ta : tb)); return errx(); }
        f->pooled = 1;
        return mkx(fmt("kb_ts(kb_str_cat(%s, %s))", sa.c, sb.c), ty_str);
    }
    if (ta->k == TY_STR && tb->k == TY_STR) {
        if (op == O_PLUS) { f->pooled = 1; return mkx(fmt("kb_ts(kb_str_cat(%s, %s))", a.c, b.c), ty_str); }
        if (cmp_op(op)) return mkx(fmt("(kb_str_cmp(%s, %s) %s 0)", a.c, b.c, c_cmp(op)), ty_bool);
        error_at(n->file, n->line, "%s does not work on strings", opname(op));
        return errx();
    }
    if (cmp_op(op)) {
        if (ta->k == TY_BOOL && tb->k == TY_BOOL && (op == O_EQ || op == O_NE))
            return mkx(fmt("((%s) %s (%s))", a.c, c_cmp(op), b.c), ty_bool);
        if ((ta->k == TY_OBJ || ta->k == TY_NOTHING) && (tb->k == TY_OBJ || tb->k == TY_NOTHING) && (op == O_EQ || op == O_NE))
            return mkx(fmt("((%s) %s (%s))", ta->k == TY_NOTHING ? "(kb_obj *)0" : a.c, c_cmp(op), tb->k == TY_NOTHING ? "(kb_obj *)0" : b.c), ty_bool);
        if (is_num(ta) && is_num(tb)) {
            if (ta->k == TY_REAL || tb->k == TY_REAL)
                return mkx(fmt("(%s %s %s)", conv(f, a, ty_real, n, "comparison"), c_cmp(op), conv(f, b, ty_real, n, "comparison")), ty_bool);
            if (ta->k == TY_BITS && tb->k == TY_BITS) return mkx(fmt("((%s) %s (%s))", a.c, c_cmp(op), b.c), ty_bool);
            /* a 64-bit word may lie above every INTEGER: compare by value, not as a signed number */
            if (ta->k == TY_BITS && ta->bits == 64)
                return mkx(fmt("(kb_bwcmp(%s, %s) %s 0)", a.c, conv(f, b, ty_int, n, "comparison"), c_cmp(op)), ty_bool);
            if (tb->k == TY_BITS && tb->bits == 64)
                return mkx(fmt("(0 %s kb_bwcmp(%s, %s))", c_cmp(op), b.c, conv(f, a, ty_int, n, "comparison")), ty_bool);
            return mkx(fmt("(%s %s %s)", conv(f, a, ty_int, n, "comparison"), c_cmp(op), conv(f, b, ty_int, n, "comparison")), ty_bool);
        }
        if ((ta->k == TY_BOOL && tb->k == TY_BITS && tb->bits == 1) || (tb->k == TY_BOOL && ta->k == TY_BITS && ta->bits == 1))
            return mkx(fmt("((%s != 0) %s (%s != 0))", a.c, c_cmp(op), b.c), ty_bool);
        error_at(n->file, n->line, "cannot compare %s with %s", ty_name(ta), ty_name(tb));
        return errx();
    }
    if (op == KWOP(K_AND) || op == KWOP(K_OR) || op == KWOP(K_XOR)) {
        const char *co = op == KWOP(K_AND) ? "&" : op == KWOP(K_OR) ? "|" : "^";
        if (ta->k == TY_BOOL && tb->k == TY_BOOL) return mkx(fmt("((%s) %s (%s))", a.c, co, b.c), ty_bool);
        if (ta->k == TY_INT && tb->k == TY_INT) return mkx(fmt("((%s) %s (%s))", a.c, co, b.c), ty_int);
        if (is_intlike(ta) && is_intlike(tb)) {
            int w = ta->k == TY_BITS ? ta->bits : tb->bits;
            if (ta->k == TY_BITS && tb->k == TY_BITS && tb->bits > w) w = tb->bits;
            return mkx(fmt("(((kb_bits)(%s) %s (kb_bits)(%s)) & KB_MASK(%d))", a.c, co, b.c, w), ty_bitsn(w));
        }
        if ((ta->k == TY_BOOL && tb->k == TY_BITS && tb->bits == 1) || (tb->k == TY_BOOL && ta->k == TY_BITS && ta->bits == 1))
            return mkx(fmt("((%s != 0) %s (%s != 0))", a.c, co, b.c), ty_bool);
        error_at(n->file, n->line, "%s needs two BOOLEANs or two integers, found %s and %s", opname(op), ty_name(ta), ty_name(tb));
        return errx();
    }
    if (!is_num(ta) || !is_num(tb)) {
        error_at(n->file, n->line, "%s needs numbers, found %s and %s", opname(op), ty_name(ta), ty_name(tb));
        return errx();
    }
    if (op == O_SLASH) return mkx(fmt("(%s / %s)", conv(f, a, ty_real, n, "/"), conv(f, b, ty_real, n, "/")), ty_real);
    if (op == O_CARET) return mkx(fmt("pow(%s, %s)", conv(f, a, ty_real, n, "^"), conv(f, b, ty_real, n, "^")), ty_real);
    if (ta->k == TY_REAL || tb->k == TY_REAL) {
        char *x = conv(f, a, ty_real, n, opname(op)), *y = conv(f, b, ty_real, n, opname(op));
        switch (op) {
        case O_PLUS: return mkx(fmt("(%s + %s)", x, y), ty_real);
        case O_MINUS: return mkx(fmt("(%s - %s)", x, y), ty_real);
        case O_STAR: return mkx(fmt("(%s * %s)", x, y), ty_real);
        }
        error_at(n->file, n->line, "%s needs integers; use INT(), FIX() or CINT() on the REAL operand", opname(op));
        return errx();
    }
    if (ta->k == TY_BITS || tb->k == TY_BITS) {
        int w = ta->k == TY_BITS ? ta->bits : 0;
        const char *x, *y;
        if (tb->k == TY_BITS && tb->bits > w) w = tb->bits;
        x = fmt("(kb_bits)(%s)", a.c);
        y = fmt("(kb_bits)(%s)", b.c);
        switch (op) {
        case O_PLUS: return mkx(fmt("((%s + %s) & KB_MASK(%d))", x, y, w), ty_bitsn(w));
        case O_MINUS: return mkx(fmt("((%s - %s) & KB_MASK(%d))", x, y, w), ty_bitsn(w));
        case O_STAR: return mkx(fmt("((%s * %s) & KB_MASK(%d))", x, y, w), ty_bitsn(w));
        case O_BSLASH: return mkx(fmt("(kb_bdiv(%s, %s) & KB_MASK(%d))", x, y, w), ty_bitsn(w));
        case KWOP(K_MOD): return mkx(fmt("(kb_bmod(%s, %s) & KB_MASK(%d))", x, y, w), ty_bitsn(w));
        case KWOP(K_SHL): return mkx(fmt("(kb_bshl(%s, (kb_int)(%s)) & KB_MASK(%d))", x, b.c, w), ty_bitsn(w));
        case KWOP(K_SHR): return mkx(fmt("(kb_bshr(%s, (kb_int)(%s)) & KB_MASK(%d))", x, b.c, w), ty_bitsn(w));
        }
    }
    switch (op) {
    case O_PLUS: return mkx(fmt("kb_add(%s, %s)", a.c, b.c), ty_int);
    case O_MINUS: return mkx(fmt("kb_sub(%s, %s)", a.c, b.c), ty_int);
    case O_STAR: return mkx(fmt("kb_mul(%s, %s)", a.c, b.c), ty_int);
    case O_BSLASH: return mkx(fmt("kb_idiv(%s, %s)", a.c, b.c), ty_int);
    case KWOP(K_MOD): return mkx(fmt("kb_imod(%s, %s)", a.c, b.c), ty_int);
    case KWOP(K_SHL): return mkx(fmt("kb_shl(%s, %s)", a.c, b.c), ty_int);
    case KWOP(K_SHR): return mkx(fmt("kb_shr(%s, %s)", a.c, b.c), ty_int);
    }
    error_at(n->file, n->line, "operator %s is not supported here", opname(op));
    return errx();
}

static X gen_un(Fn *f, Node *n)
{
    X a = gen_expr(f, n->a);
    if (a.ty->k == TY_ERR) return a;
    if (n->op == KWOP(K_NOT)) {
        if (a.ty->k == TY_BOOL) return mkx(fmt("(!(%s))", a.c), ty_bool);
        if (a.ty->k == TY_INT) return mkx(fmt("(~(%s))", a.c), ty_int);
        if (a.ty->k == TY_BITS) return mkx(fmt("((~(%s)) & KB_MASK(%d))", a.c, a.ty->bits), a.ty);
        error_at(n->file, n->line, "NOT needs a BOOLEAN or an integer, found %s", ty_name(a.ty));
        return errx();
    }
    if (n->op == O_PLUS) { if (!is_num(a.ty)) error_at(n->file, n->line, "unary + needs a number"); return a; }
    if (a.ty->k == TY_INT) return mkx(fmt("kb_neg(%s)", a.c), ty_int);
    if (a.ty->k == TY_REAL) return mkx(fmt("(-(%s))", a.c), ty_real);
    if (a.ty->k == TY_BITS) return mkx(fmt("((0 - (kb_bits)(%s)) & KB_MASK(%d))", a.c, a.ty->bits), a.ty);
    error_at(n->file, n->line, "unary - needs a number, found %s", ty_name(a.ty));
    return errx();
}

/* ------------------------------------------------------------------ quantifiers */

static char *elem_eq(Type *t, const char *a, const char *b)
{
    if (t->k == TY_STR) return fmt("kb_eq_str(%s, %s)", a, b);
    return fmt("((%s) == (%s))", a, b);
}

static X gen_in(Fn *f, Node *n)
{
    X x = gen_expr(f, n->a), a;
    char *t, *xv;
    int id = ++f->tmpn;
    if (must_hold(f, n->a, n->b)) x = hold(f, x);
    a = gen_expr(f, n->b);
    if (a.ty->k != TY_ARR || a.ty->rank != 1) { if (a.ty->k != TY_ERR) error_at(n->file, n->line, "IN needs a one-dimensional array"); return errx(); }
    if (a.ty->elem->k == TY_REC) { error_at(n->file, n->line, "IN cannot compare records"); return errx(); }
    xv = conv(f, x, a.ty->elem, n->a, "IN");
    t = newtmp(f, ty_bool);
    pre(f, "{\n");
    pre(f, "    kb_arr *qa%d = %s;\n    kb_int qi%d, qn%d = kb_ncomp(qa%d);\n    %s qv%d = %s;\n", id, a.c, id, id, id, elem_cty(a.ty->elem), id, xv);
    pre(f, "    %s = 0;\n", t);
    pre(f, "    for (qi%d = 0; qi%d < qn%d; qi%d++)\n", id, id, id, id);
    pre(f, "        if (%s) { %s = 1; break; }\n", elem_eq(a.ty->elem, fmt("*(%s *)kb_at1(qa%d, qi%d)", elem_cty(a.ty->elem), id, id), fmt("qv%d", id)), t);
    pre(f, "}\n");
    return mkx(t, ty_bool);
}

static X gen_quant(Fn *f, Node *n)
{
    X a = gen_expr(f, n->a);
    Type *et;
    Scope *sc;
    Sym *b;
    Buf cp = {0, 0, 0}, *save = f->pre;
    char *cond, *res = NULL;
    int id = ++f->tmpn, ind = f->ind;
    if (a.ty->k == TY_ERR) return a;
    if (a.ty->k != TY_ARR || a.ty->rank != 1) {
        error_at(n->file, n->line, "a quantifier ranges over a one-dimensional array, found %s", ty_name(a.ty));
        return errx();
    }
    et = a.ty->elem;
    sc = scope_push(f->scope);
    b = sym_new(SY_BINDER, n->name, et, fmt("qx%d", id));
    b->ptr = 1;
    b->readonly = 1;
    scope_add(sc, b);
    f->scope = sc;
    f->pre = &cp;
    f->ind = ind + 2;
    cond = gen_cond(f, n->b);
    f->pre = save;
    f->ind = ind;
    f->scope = sc->up;

    if (n->op == Q_MU || n->op == Q_UM) {
        Ctl *w = innermost_w(f);
        int wi;
        if (!w) { error_at(n->file, n->line, "%s yields successive elements and belongs inside a W loop", n->op == Q_MU ? "MU" : "UM"); return errx(); }
        if (!a.lv || !a.root) error_at(n->file, n->line, "%s needs an array variable so it can remember its position", n->op == Q_MU ? "MU" : "UM");
        if (et->k == TY_REC) { error_at(n->file, n->line, "MU and UM work on arrays of scalars and strings"); return errx(); }
        w->has_exit = 1;
        w->used_brk = 1;
        for (wi = 0; wi < f->ctl.n; wi++) if (f->ctl.v[wi] == w) break;
        bprintf(&f->decl, "    kb_int kbmu%d;\n", id);
        bprintf(&w->resets, "kbmu%d = %s;\n", id, n->op == Q_MU ? "0" : "KB_ABSENT");
        res = newtmp(f, et);
        pre(f, "{\n");
        pre(f, "    kb_arr *qa%d = %s;\n    kb_int qn%d = kb_ncomp(qa%d);\n    %s *qx%d;\n", id, a.c, id, id, elem_cty(et), id);
        pre(f, "    for (;;) {\n");
        if (n->op == Q_MU) pre(f, "        if (kbmu%d >= qn%d) {\n", id, id);
        else {
            pre(f, "        if (kbmu%d == KB_ABSENT) kbmu%d = qn%d - 1;\n", id, id, id);
            pre(f, "        if (kbmu%d < 0) {\n", id);
        }
        {
            int k;
            for (k = f->ctl.n - 1; k > wi; k--)
                if (f->ctl.v[k]->kind == 'T') pre(f, "            kb_trap_drop(&kbtr%d);\n", f->ctl.v[k]->id);
        }
        pre(f, "            goto kb_brk_%d;\n        }\n", w->id);
        pre(f, "        qx%d = (%s *)kb_at1(qa%d, kbmu%d%s);\n", id, elem_cty(et), id, id, n->op == Q_MU ? "++" : "--");
        if (cp.s) bput(f->pre, cp.s);
        pre(f, "        if (%s) break;\n    }\n", cond);
        pre(f, "    %s = *qx%d;\n}\n", res, id);
        return mkx(res, et);
    }

    switch (n->op) {
    case Q_ALL: case Q_ANY: res = newtmp(f, ty_bool); break;
    case Q_COUNT: res = newtmp(f, ty_int); break;
    case Q_THE: res = newtmp(f, et); break;
    case Q_HAT: case Q_HATHAT: res = newtmp(f, ty_array(et, 1)); break;
    }
    pre(f, "{\n");
    pre(f, "    kb_arr *qa%d = %s;\n    kb_int qi%d, qn%d = kb_ncomp(qa%d), qc%d = 0;\n    %s *qx%d;\n",
        id, a.c, id, id, id, id, elem_cty(et), id);
    switch (n->op) {
    case Q_ALL: pre(f, "    %s = 1;\n", res); break;
    case Q_ANY: pre(f, "    %s = 0;\n", res); break;
    case Q_HAT: case Q_HATHAT: pre(f, "    %s = kb_ta(kb_arr_new(%s, 1, 0, 0, 0, 0));\n", res, etype_ref(et)); f->pooled = 1; break;
    }
    pre(f, "    for (qi%d = 0; qi%d < qn%d; qi%d++) {\n", id, id, id, id);
    pre(f, "        qx%d = (%s *)kb_at1(qa%d, qi%d);\n", id, elem_cty(et), id, id);
    if (cp.s) bput(f->pre, cp.s);
    switch (n->op) {
    case Q_ALL: pre(f, "        if (!(%s)) { %s = 0; break; }\n", cond, res); break;
    case Q_ANY: pre(f, "        if (%s) { %s = 1; break; }\n", cond, res); break;
    case Q_COUNT: pre(f, "        if (%s) qc%d++;\n", cond, id); break;
    case Q_THE:
        pre(f, "        if (%s) {\n", cond);
        pre(f, "            if (++qc%d > 1) kb_panic(\"KB-PLAN\", 3, \"THE found more than one element matching the condition\");\n", id);
        if (et->k == TY_REC) pre(f, "            kbcp_%s((void *)&%s, (const void *)qx%d);\n", mangle(et->cls->name), res, id);
        else pre(f, "            %s = *qx%d;\n", res, id);
        pre(f, "        }\n");
        break;
    case Q_HAT:
        if (et->k == TY_REC) { error_at(n->file, n->line, "HAT removes duplicates and cannot compare records; use HATHAT"); break; }
        pre(f, "        if (%s) {\n            kb_int qj%d, qd%d = 0;\n", cond, id, id);
        pre(f, "            for (qj%d = 0; qj%d < %s->count; qj%d++) if (%s) { qd%d = 1; break; }\n", id, id, res, id,
            elem_eq(et, fmt("*(%s *)kb_at1(%s, qj%d)", elem_cty(et), res, id), fmt("*qx%d", id)), id);
        pre(f, "            if (!qd%d) kb_arr_push(%s, qx%d);\n        }\n", id, res, id);
        break;
    case Q_HATHAT: pre(f, "        if (%s) kb_arr_push(%s, qx%d);\n", cond, res, id); break;
    }
    pre(f, "    }\n");
    if (n->op == Q_COUNT) pre(f, "    %s = qc%d;\n", res, id);
    if (n->op == Q_THE) pre(f, "    if (qc%d == 0) kb_panic(\"KB-PLAN\", 2, \"THE found no element matching the condition\");\n", id);
    pre(f, "}\n");
    {
        X r = mkx(res, n->op == Q_ALL || n->op == Q_ANY ? ty_bool : n->op == Q_COUNT ? ty_int :
                       n->op == Q_THE ? et : ty_array(et, 1));
        r.lv = et->k == TY_REC && n->op == Q_THE;
        return r;
    }
}

/* ------------------------------------------------------------------ calls in general */

static X gen_call(Fn *f, Node *n)
{
    Node *cal = n->a;
    if (cal->k == E_NAME) {
        const char *name = cal->name;
        Sym *y = lookup(f, name, cal);
        Routine *r;
        X sp;
        if (y && y->k == SY_LOCAL && y->rslot == -1) y = NULL;     /* FUNCTION result name: a recursive call */
        if (y && y->k != SY_CONST) {
            X v = gen_expr(f, cal);
            if (v.ty->k == TY_ARR) return index_array(f, v, &n->list, n);
            error_at(n->file, n->line, "%s is a %s, not an array or a routine", name, ty_name(v.ty));
            return errx();
        }
        if (f->cls && f->cls->kind != 'M' && (r = find_method(f->cls, name)) != NULL) {
            X self = mkx(xstrdup("this_"), f->cls->ty);
            if (f->cls->kind == 'T') { self = mkx(xstrdup("(*this_)"), f->cls->ty); self.lv = 1; }
            return gen_method_call(f, self, r, &n->list, n);
        }
        if (f->cls && f->cls->is_active && is_ao_builtin(name)) return gen_ao_builtin(f, "this_", name, &n->list, n);
        if ((r = find_routine(name)) != NULL) return gen_routine_call(f, r, &n->list, n, NULL);
        if (gen_special(f, name, &n->list, n, &sp)) return sp;
        {
            int ci = cmd_find_func(name, n->list.n);
            if (ci >= 0) return gen_cmdfn(f, ci, &n->list, n);
            if (ci < -1) { error_at(n->file, n->line, "%s does not take %d argument(s)", name, n->list.n); return errx(); }
        }
        if (find_class(name)) error_at(n->file, n->line, "%s is a type; create objects with NEWL %s(...)", name, name);
        else if (is_zslot(name)) error_at(n->file, n->line, "%s is used before anything is assigned to it", name);
        else error_at(n->file, n->line, "unknown routine or array %s", name);
        return errx();
    }
    if (cal->k == E_FIELD) {
        X o;
        int i, busy = 0;
        for (i = 0; i < n->list.n; i++) busy |= has_effects(f, n->list.v[i]);
        o = gen_expr(f, busy ? hold_indices(f, cal->a) : cal->a);
        if (o.ty->k == TY_ERR) return o;
        if (o.ty->k == TY_OBJ || o.ty->k == TY_REC) {
            Class *c = o.ty->cls;
            Field *fl = c->kind != 'M' ? find_field(c, cal->name) : NULL;
            Routine *m;
            if (fl && fl->ty->k == TY_ARR) return index_array(f, field_of(f, o, fl, cal), &n->list, n);
            m = find_method(c, cal->name);
            if (m) return gen_method_call(f, o, m, &n->list, n);
            if (c->is_active && is_ao_builtin(cal->name)) {
                if (f->kind == R_PLAN) error_at(n->file, n->line, "plans cannot use active objects");
                return gen_ao_builtin(f, obj_once(f, o), cal->name, &n->list, n);
            }
            error_at(n->file, n->line, "%s has no method %s", c->name, cal->name);
            return errx();
        }
        error_at(n->file, n->line, "%s has no methods", ty_name(o.ty));
        return errx();
    }
    if (cal->k == E_BASE) {
        Routine *m;
        Class *pc;
        if (!f->cls || f->cls->kind != 'C') { error_at(n->file, n->line, "BASE is only meaningful inside a method of a C class"); return errx(); }
        pc = f->cls->parent;
        m = pc && pc->kind == 'C' ? find_method(pc, cal->name) : NULL;
        if (!m) { error_at(n->file, n->line, "the base class of %s has no method %s", f->cls->name, cal->name); return errx(); }
        if (name_leaves(m->name)) note_leave(f, n, fmt("the call to %s", m->name));
        return call_result(f, fmt("%s(this_%s)", routine_cname(m), gen_call_args(f, m, &n->list, n, 1)), m->ret ? m->ret : ty_void);
    }
    {
        X v = gen_expr(f, cal);
        if (v.ty->k == TY_ARR) return index_array(f, v, &n->list, n);
        if (v.ty->k != TY_ERR) error_at(n->file, n->line, "this is not an array or a routine");
        return errx();
    }
}

/* ------------------------------------------------------------------ expressions */

X gen_expr(Fn *f, Node *n)
{
    X x;
    switch (n->k) {
    case E_INT: { Value v; v.ty = ty_int; v.i = n->ival; return const_x(&v, NULL); }
    case E_REAL: { Value v; v.ty = ty_real; v.r = n->rval; return const_x(&v, NULL); }
    case E_STR: return mkx(str_lit(n->s, n->slen), ty_str);
    case E_BOOL: return mkx(xstrdup(n->ival ? "1" : "0"), ty_bool);
    case E_NOTHING: return mkx(xstrdup("((kb_obj *)0)"), ty_nothing);
    case E_THIS:
        if (!f->cls) { error_at(n->file, n->line, "THIS is only meaningful inside a method"); return errx(); }
        if (f->cls->kind == 'T') { x = mkx(xstrdup("(*this_)"), f->cls->ty); x.lv = 1; return x; }
        return mkx(xstrdup("this_"), f->cls->ty);
    case E_NAME: {
        Sym *y = lookup(f, n->name, n);
        if (!y) {
            Routine *r;
            int ci;
            if (is_zslot(n->name)) { error_at(n->file, n->line, "%s is used before anything is assigned to it", n->name); return errx(); }
            if (f->cls && f->cls->kind != 'M' && find_method(f->cls, n->name)) {
                Node c = *n;
                c.k = E_CALL; c.a = n; c.list.n = 0; c.list.v = NULL;
                return gen_call(f, &c);
            }
            if ((r = find_routine(n->name)) != NULL) {
                NodeVec none = {0, 0, 0};
                return gen_routine_call(f, r, &none, n, NULL);
            }
            ci = cmd_find_func(n->name, 0);
            if (ci >= 0) { NodeVec none = {0, 0, 0}; return gen_cmdfn(f, ci, &none, n); }
            error_at(n->file, n->line, "%s is not declared", n->name);
            /* declare it to avoid a cascade of errors */
            scope_add(f->rscope, sym_new(SY_LOCAL, n->name, ty_err, "0"));
            return errx();
        }
        if (y->k == SY_CONST) { x = const_x(&y->cval, y->ty->ename ? y->ty : NULL); x.root = y; return x; }
        x = mkx(y->ptr ? fmt("(*%s)", y->cname) : y->cname, y->ty);
        x.lv = 1;
        x.root = y;
        return x;
    }
    case E_FIELD: {
        X o = gen_expr(f, n->a);
        Field *fl;
        if (o.ty->k == TY_ERR) return o;
        if (o.ty->k != TY_REC && o.ty->k != TY_OBJ) { error_at(n->file, n->line, "%s has no fields", ty_name(o.ty)); return errx(); }
        if (f->kind == R_PLAN && o.ty->k == TY_OBJ) error_at(n->file, n->line, "plans cannot use objects");
        fl = o.ty->cls->kind != 'M' ? find_field(o.ty->cls, n->name) : NULL;
        if (!fl) {
            if (find_method(o.ty->cls, n->name) || (o.ty->cls->is_active && is_ao_builtin(n->name))) {
                Node c = *n;
                c.k = E_CALL; c.a = n; c.list.n = 0; c.list.v = NULL;
                return gen_call(f, &c);
            }
            error_at(n->file, n->line, "%s has no field %s", o.ty->cls->name, n->name);
            return errx();
        }
        return field_of(f, o, fl, n);
    }
    case E_COMP: return gen_comp(f, gen_expr(f, n->a), n->ival, n);
    case E_HELD: return *(X *)n->sym;
    case E_CALL: return gen_call(f, n);
    case E_CMDFN: return gen_cmdfn(f, n->cmd, &n->list, n);
    case E_BITSEL: {
        X a = gen_expr(f, n->a);
        int w;
        Value hv, lv;
        if (a.ty->k == TY_ERR) return a;
        if (!is_intlike(a.ty)) { error_at(n->file, n->line, "bits can be selected from INTEGER and BITS values, not %s", ty_name(a.ty)); return errx(); }
        w = a.ty->k == TY_BITS ? a.ty->bits : 64;
        if (!n->c) {
            X kx;
            char *k;
            if (must_hold(f, n->a, n->b)) a = hold(f, a);
            kx = gen_expr(f, n->b);
            if (has_effects(f, n->b)) kx = hold(f, kx);
            k = conv(f, kx, ty_int, n->b, "a bit number");
            return mkx(fmt("kb_bitget((kb_bits)(%s), %s, %s, %d)", a.c, k, k, w), ty_bitsn(1));
        }
        if (!const_eval(n->b, &hv, f->scope) || !const_eval(n->c, &lv, f->scope) || hv.ty->k != TY_INT || lv.ty->k != TY_INT) {
            error_at(n->file, n->line, "a bit range {hi..lo} needs constant bounds");
            return errx();
        }
        if (lv.i < 0 || hv.i < lv.i || hv.i >= w) { error_at(n->file, n->line, "bit range {%lld..%lld} does not fit a %d-bit value", (long long)hv.i, (long long)lv.i, w); return errx(); }
        return mkx(fmt("kb_bitget((kb_bits)(%s), %lld, %lld, %d)", a.c, (long long)hv.i, (long long)lv.i, w), ty_bitsn((int)(hv.i - lv.i + 1)));
    }
    case E_UN: return gen_un(f, n);
    case E_BIN: return gen_bin(f, n);
    case E_IN: return gen_in(f, n);
    case E_QUANT: return gen_quant(f, n);
    case E_NEWL: {
        Class *c = find_class(n->name);
        Routine *ctor;
        char *as = xstrdup("");
        if (!c) { error_at(n->file, n->line, "unknown class %s", n->name); return errx(); }
        if (c->kind != 'C') {
            error_at(n->file, n->line, "NEWL creates C classes; %s is %s", c->name,
                     c->kind == 'T' ? "a T value (just DIM it)" : c->kind == 'R' ? "an R handle (DIM it, then open it)" : "not a concrete class");
            return errx();
        }
        note_impure(f, n, "NEWL");
        note_leave(f, n, n->flag ? "NEWLC" : "NEWL");
        ctor = find_method(c, "ConstructL");
        if (ctor) as = gen_call_args(f, ctor, &n->list, n, 1);
        else if (n->list.n) error_at(n->file, n->line, "%s has no ConstructL, so NEWL %s takes no arguments", c->name, c->name);
        f->pooled = 1;
        return mkx(fmt("kb_to(kbn_%s(%d%s))", mangle(c->name), n->flag, as), c->ty);
    }
    case E_ANNOT: {
        X a = gen_expr(f, n->a);
        Type *t = annot_type(n->s, n->file, n->line);
        if (a.ty->k != TY_ERR && !ty_eq(a.ty, t) && !(a.ty->k == TY_STR && t->k == TY_STR))
            error_at(n->file, n->line, "annotation [:%s] says %s, but this is %s", n->s, ty_name(t), ty_name(a.ty));
        return a;
    }
    case E_BASE:
        error_at(n->file, n->line, "BASE.%s must be called", n->name);
        return errx();
    }
    error_at(n->file, n->line, "this cannot be used as a value");
    return errx();
}

X gen_lvalue(Fn *f, Node *n, int for_write)
{
    X x = gen_expr(f, n);
    if (for_write) check_writable(f, x, n);
    return x;
}

char *gen_cond(Fn *f, Node *n)
{
    X x = gen_expr(f, n);
    switch (x.ty->k) {
    case TY_BOOL: return x.c;
    case TY_INT: case TY_BITS: return fmt("((%s) != 0)", x.c);
    case TY_ERR: return x.c;
    }
    error_at(n->file, n->line, "a condition must be BOOLEAN (or a number tested against zero), found %s", ty_name(x.ty));
    return xstrdup("0");
}

X gen_cmd_public(Fn *f, int ci, NodeVec *args, Node *at) { return gen_cmdfn(f, ci, args, at); }
