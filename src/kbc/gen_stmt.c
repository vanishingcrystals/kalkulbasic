/*
 * gen_stmt.c - statements, routines and the main program.
 */
#include "gen.h"
#include <ctype.h>

static X mkx(char *c, Type *t) { X x; x.c = c; x.ty = t; x.lv = 0; x.root = NULL; return x; }

static void line_info(Fn *f, Node *s)
{
    if (G_opts->no_line_info) return;
    emit(f, "KB_AT(%d, %d);\n", s->file, s->line);
}

static void begin(Fn *f, Node *s, Buf *p)
{
    memset(p, 0, sizeof *p);
    f->pre = p;
    f->pooled = 0;
    line_info(f, s);
}

static void finish(Fn *f)
{
    if (f->pooled) emit(f, "kb_pool_flush(kb_pm);\n");
    f->pooled = 0;
}

static Ctl *ctl_push(Fn *f, int kind, int lkind)
{
    Ctl *c = xcalloc(1, sizeof *c);
    c->kind = kind;
    c->lkind = lkind;
    c->id = ++f->tmpn;
    VPUSH(f->ctl, c);
    return c;
}

static void ctl_pop(Fn *f) { f->ctl.n--; }

static int contains_trap(Node *n)
{
    int i;
    if (!n) return 0;
    if (n->k == S_TRAP) return 1;
    if (contains_trap(n->a) || contains_trap(n->b) || contains_trap(n->c) || contains_trap(n->d)) return 1;
    for (i = 0; i < n->list.n; i++) if (contains_trap(n->list.v[i])) return 1;
    for (i = 0; i < n->list2.n; i++) if (contains_trap(n->list2.v[i])) return 1;
    return 0;
}

static Type *suffix_type(const char *name)
{
    size_t L = strlen(name);
    char c = L ? name[L - 1] : 0;
    if (c == '$') return ty_str;
    if (c == '#') return ty_real;
    if (c == '%') return ty_int;
    return NULL;
}

/* ------------------------------------------------------------------ assignment targets */

/* An assignment target, declaring Z slots on first use. */
static X target(Fn *f, Node *t, Type *rhs_type)
{
    Node *base = t;
    Type *annot = NULL;
    if (t->k == E_ANNOT) { annot = annot_type(t->s, t->file, t->line); base = t->a; }
    if (base->k == E_NAME && !lookup(f, base->name, NULL) && is_zslot(base->name)) {
        Type *zt = annot ? annot : rhs_type;
        if (zt->k == TY_VOID || zt->k == TY_NOTHING || zt->k == TY_TUPLE) {
            error_at(t->file, t->line, "%s cannot take its type from this value; annotate it, e.g. %s[:i]", base->name, base->name);
            zt = ty_int;
        }
        if (zt->k == TY_STR && zt->max) zt = ty_str;
        declare_local(f, base->name, zt, t);
    }
    if (annot) {
        X x = gen_lvalue(f, base, 0);
        if (x.ty->k != TY_ERR && !ty_eq(x.ty, annot) && !(x.ty->k == TY_STR && annot->k == TY_STR))
            error_at(t->file, t->line, "annotation [:%s] says %s, but %s", t->s, ty_name(annot), ty_name(x.ty));
        return x;
    }
    return gen_lvalue(f, base, 0);
}

static void assign_bitsel(Fn *f, Node *t, X rhs)
{
    X b = gen_lvalue(f, has_effects(f, t->a) ? hold_indices(f, t->a) : t->a, 1);
    int w;
    char *v;
    Value hv, lv;
    if (b.ty->k == TY_ERR) return;
    if (!is_intlike(b.ty)) { error_at(t->file, t->line, "bits can be set in INTEGER and BITS variables, not %s", ty_name(b.ty)); return; }
    w = b.ty->k == TY_BITS ? b.ty->bits : 64;
    v = conv(f, rhs, ty_bitsn(64), t, "a bit assignment");
    if (!t->c) {
        X kx = gen_expr(f, t->b);
        char *k;
        if (has_effects(f, t->b)) kx = hold(f, kx);
        k = conv(f, kx, ty_int, t->b, "a bit number");
        flush_pre(f, f->pre);
        emit(f, "%s = (%s)kb_bitput((kb_bits)(%s), %s, %s, (kb_bits)(%s), %d);\n", b.c, cty(b.ty), b.c, k, k, v, w);
        return;
    }
    if (!const_eval(t->b, &hv, f->scope) || !const_eval(t->c, &lv, f->scope) || hv.ty->k != TY_INT || lv.ty->k != TY_INT) {
        error_at(t->file, t->line, "a bit range {hi..lo} needs constant bounds");
        return;
    }
    flush_pre(f, f->pre);
    emit(f, "%s = (%s)kb_bitput((kb_bits)(%s), %lld, %lld, (kb_bits)(%s), %d);\n", b.c, cty(b.ty), b.c,
         (long long)hv.i, (long long)lv.i, v, w);
}

static void assign_to(Fn *f, Node *t, X rhs)
{
    X lv;
    if (t->k == E_BITSEL) { assign_bitsel(f, t, rhs); return; }
    lv = target(f, t, rhs.ty);
    if (lv.ty->k == TY_ERR || rhs.ty->k == TY_ERR) return;
    if (rhs.ty->k == TY_VOID) { error_at(t->file, t->line, "a SUB has no value to assign"); return; }
    flush_pre(f, f->pre);           /* the loops and calls the place itself needs */
    emit_assign(f, lv, rhs, t);
}

/* the value is worked out before the place it goes to: what the value does
   may move the place (a call that resizes the array) */
static X value_first(Fn *f, Node *value, Node *place, X r)
{
    while (place->k == E_ANNOT) place = place->a;
    if (place->k == E_NAME || r.ty->k == TY_ERR || r.ty->k == TY_VOID) return r;
    return has_effects(f, value) || has_effects(f, place) ? hold(f, r) : r;
}

static int compound_op(int op)
{
    switch (op) {
    case O_PLUSEQ: return O_PLUS;
    case O_MINUSEQ: return O_MINUS;
    case O_STAREQ: return O_STAR;
    case O_SLASHEQ: return O_SLASH;
    case O_BSLASHEQ: return O_BSLASH;
    case O_AMPEQ: return O_AMP;
    }
    return 0;
}

/* ------------------------------------------------------------------ comparisons for SELECT CASE */

static char *case_cmp(Fn *f, X sel, Node *item, int op)
{
    X v = gen_expr(f, item);
    const char *c = op == O_EQ ? "==" : op == O_NE ? "!=" : op == O_LT ? "<" : op == O_GT ? ">" : op == O_LE ? "<=" : ">=";
    if (sel.ty->k == TY_STR) {
        if (v.ty->k != TY_STR) { error_at(item->file, item->line, "CASE %s against a STRING selector", ty_name(v.ty)); return xstrdup("0"); }
        return fmt("(kb_str_cmp(%s, %s) %s 0)", sel.c, v.c, c);
    }
    if (sel.ty->k == TY_REAL || v.ty->k == TY_REAL)
        return fmt("(%s %s %s)", conv(f, sel, ty_real, item, "CASE"), c, conv(f, v, ty_real, item, "CASE"));
    if (sel.ty->k == TY_BOOL) return fmt("(%s %s %s)", sel.c, c, conv(f, v, ty_bool, item, "CASE"));
    return fmt("(%s %s %s)", conv(f, sel, ty_int, item, "CASE"), c, conv(f, v, ty_int, item, "CASE"));
}

/* ------------------------------------------------------------------ loops */

static void emit_body(Fn *f, Node *body)
{
    f->ind++;
    gen_block(f, body);
    f->ind--;
}

static void loop_tail(Fn *f, Ctl *c)
{
    if (c->used_brk) emit(f, "kb_brk_%d:;\n", c->id);
}

static void gen_w(Fn *f, Node *s)
{
    Ctl *c;
    Buf body = {0, 0, 0}, *save;
    int k = s->op, nargs = s->list.n, need = k < 0 ? 0 : k <= 2 ? 1 : 2;
    char *a0 = NULL, *a1 = NULL, *ctr = NULL;
    Scope *sc = NULL;
    Buf p;
    begin(f, s, &p);
    if (nargs != need) {
        error_at(s->file, s->line, "W%s takes %d argument(s)", k < 0 ? "" : fmt("%d", k), need);
        return;
    }
    if (need >= 1) a0 = conv(f, gen_expr(f, s->list.v[0]), ty_int, s->list.v[0], "a W loop bound");
    if (need >= 2) a1 = conv(f, gen_expr(f, s->list.v[1]), ty_int, s->list.v[1], "a W loop bound");
    flush_pre(f, &p);
    c = ctl_push(f, 'L', 'W');
    c->wkind = k;
    if (s->name && k <= 0) error_at(s->file, s->line, "only W1 to W5 have a counter to name");
    if (k >= 1) {
        Sym *y;
        ctr = fmt("kbw%d", c->id);
        bprintf(&f->decl, "    kb_int %s;\n", ctr);
        sc = scope_push(f->scope);
        y = sym_new(SY_LOOP, s->name ? s->name : "i", ty_int, ctr);
        y->readonly = 1;
        scope_add(sc, y);
        f->scope = sc;
    }
    if (k < 0) bprintf(&f->decl, "    int kbf%d;\n", c->id);
    if (k >= 0) bprintf(&f->decl, "    kb_int kbn%d;\n", c->id);
    if (k == 5) bprintf(&f->decl, "    kb_int kbd%d;\n", c->id);

    save = f->out;
    f->out = &body;
    emit_body(f, s->b);
    f->out = save;
    if (sc) f->scope = sc->up;

    if (c->resets.s) {
        char *line = strtok(c->resets.s, "\n");
        while (line) { emit(f, "%s\n", line); line = strtok(NULL, "\n"); }
    }
    switch (k) {
    case -1: emit(f, "for (;;) {\n"); emit(f, "    kbf%d = 0;\n", c->id); break;
    case 0: emit(f, "kbn%d = %s;\n", c->id, a0); emit(f, "for (; kbn%d > 0; kbn%d--) {\n", c->id, c->id); break;
    case 1: emit(f, "kbn%d = %s;\n", c->id, a0); emit(f, "for (%s = 0; %s < kbn%d; %s++) {\n", ctr, ctr, c->id, ctr); break;
    case 2: emit(f, "for (%s = kb_sub(%s, 1); %s >= 0; %s--) {\n", ctr, a0, ctr, ctr); break;
    case 3: emit(f, "kbn%d = %s;\n", c->id, a1); emit(f, "for (%s = %s; %s <= kbn%d; %s++) {\n", ctr, a0, ctr, c->id, ctr); break;
    case 4: emit(f, "kbn%d = %s;\n", c->id, a1); emit(f, "for (%s = %s; %s >= kbn%d; %s--) {\n", ctr, a0, ctr, c->id, ctr); break;
    case 5:
        emit(f, "%s = %s;\n", ctr, a0);
        emit(f, "kbn%d = %s;\n", c->id, a1);
        emit(f, "kbd%d = %s <= kbn%d ? 1 : -1;\n", c->id, ctr, c->id);
        emit(f, "for (; %s != kbn%d; %s += kbd%d) {\n", ctr, c->id, ctr, c->id);
        break;
    }
    if (body.s) bput(f->out, body.s);
    if (c->used_cont) emit(f, "kb_cont_%d:;\n", c->id);
    /* Zuse's W ends after a pass in which no guard fired; a W without
       guards runs until FIN (or until a MU in it runs out) */
    if (k < 0 && c->has_guard) emit(f, "    if (!kbf%d) break;\n", c->id);
    emit(f, "}\n");
    loop_tail(f, c);
    if (k < 0 && !c->has_guard && !c->has_exit)
        error_at(s->file, s->line, "this W loop has no guarded statement (cond -> ...) and no FIN, so it can never end");
    ctl_pop(f);
}

static Ctl *find_loop(Fn *f, int kind, int *index)
{
    int i;
    for (i = f->ctl.n - 1; i >= 0; i--) {
        Ctl *c = f->ctl.v[i];
        if (c->kind != 'L') continue;
        if (kind && c->lkind != kind) continue;
        *index = i;
        return c;
    }
    return NULL;
}

static const char *loop_word(int k)
{
    switch (k) { case K_FOR: return "FOR"; case K_DO: return "DO"; case K_WHILE: return "WHILE"; case K_REPEAT: return "REPEAT"; case 'W': return "W"; }
    return "loop";
}

static void gen_return_jump(Fn *f)
{
    emit_trap_drops(f, 0);
    emit(f, "goto kb_exit;\n");
    f->used_exit = 1;
}

/* ------------------------------------------------------------------ statements */

void gen_block(Fn *f, Node *b)
{
    int i;
    if (!b) return;
    if (b->k != S_BLOCK) { gen_stmt(f, b); return; }
    for (i = 0; i < b->list.n; i++) gen_stmt(f, b->list.v[i]);
}

static void gen_dim(Fn *f, Node *s)
{
    int i, j;
    if (s->flag && f->kind != R_MAIN) { error_at(s->file, s->line, "DIM SHARED belongs at the top level of the program"); return; }
    for (i = 0; i < s->decls.n; i++) {
        Decl *d = s->decls.v[i];
        Type *t;
        kint dims[4] = {0, 0, 0, 0};
        int nd = 0;
        Sym *y;
        X lv;
        Buf p;
        if (d->ts) t = resolve_ts(d->ts, 1, dims, &nd);
        else if (!(t = suffix_type(d->name))) {
            error_at(d->file, d->line, "%s needs a type: DIM %s AS INTEGER (or a $ # %% suffix)", d->name, d->name);
            t = ty_int;
        }
        if (d->bounds.n && nd) { error_at(d->file, d->line, "give the size of %s either in brackets or as n x T, not both", d->name); nd = 0; }
        if (d->bounds.n || d->dyn) t = ty_array(t, d->dyn ? 1 : d->bounds.n);
        if (d->bounds.n > 4) error_at(d->file, d->line, "at most four dimensions");
        if (t->k == TY_ARR && t->elem->k == TY_ARR) error_at(d->file, d->line, "arrays of arrays are not supported; use more dimensions");
        if (t->k == TY_OBJ && f->kind == R_PLAN) error_at(d->file, d->line, "plans work on values; %s is an object", ty_name(t));
        if (s->flag) y = scope_find_local(G_scope, d->name);
        else y = declare_local(f, d->name, t, (Node *)s);
        if (!y) continue;
        begin(f, s, &p);
        lv = mkx(y->ptr ? fmt("(*%s)", y->cname) : y->cname, y->ty);
        lv.lv = 1;
        lv.root = y;
        if (t->k == TY_ARR && (d->bounds.n || nd)) {
            Buf b = {0, 0, 0};
            for (j = 0; j < 4; j++) {
                if (j < d->bounds.n) {
                    X bx = gen_expr(f, d->bounds.v[j]);
                    bprintf(&b, ", kb_add(%s, 1)", conv(f, bx, ty_int, d->bounds.v[j], "an array bound"));
                } else if (j < nd) bprintf(&b, ", INT64_C(%lld)", (long long)dims[j]);
                else bput(&b, ", 0");
            }
            flush_pre(f, &p);
            emit(f, "kb_arr_redim((kb_arr **)&%s, %s, %d%s, 0);\n", y->cname, etype_ref(t->elem), t->rank, b.s);
        } else if (d->init) {
            X r = gen_expr(f, d->init);
            flush_pre(f, &p);
            if (r.ty->k != TY_ERR) emit_assign(f, lv, r, d->init);
        } else {
            flush_pre(f, &p);
            if (t->k == TY_OBJ && t->cls->kind == 'R') {
                emit(f, "kb_obj_set((kb_obj **)&%s, kb_to(kbn_%s()));\n", y->cname, mangle(t->cls->name));
                f->pooled = 1;
            } else if (t->k == TY_REC) {
                emit_release(f->out, y->cname, t, f->ind);
                emit_init_value(f->out, y->cname, t, NULL, 0, f->ind);
            } else if (t->k == TY_STR) emit(f, "kb_str_set((kb_str **)&%s, kb_empty);\n", y->cname);
            else if (t->k == TY_ARR) emit(f, "kb_arr_release(%s); %s = NULL;\n", y->cname, y->cname);
            else if (t->k == TY_OBJ) emit(f, "kb_obj_set((kb_obj **)&%s, NULL);\n", y->cname);
            else emit(f, "%s = %s;\n", y->cname, default_val(t));
        }
        if (d->init && t->k == TY_ARR) error_at(d->file, d->line, "an array cannot have an initial value");
        finish(f);
    }
}

static void gen_if(Fn *f, Node *s)
{
    int i, opened = 0;
    Buf p;
    for (i = 0; i < s->list.n; i++) {
        char *c;
        begin(f, s->list.v[i], &p);
        c = gen_cond(f, s->list.v[i]);
        flush_pre(f, &p);
        emit(f, "if (%s) {\n", c);
        emit_body(f, s->list2.v[i]);
        if (i + 1 < s->list.n) {
            emit(f, "} else {\n");
            f->ind++;
            opened++;
        }
    }
    if (s->c) {
        emit(f, "} else {\n");
        emit_body(f, s->c);
    }
    emit(f, "}\n");
    while (opened--) { f->ind--; emit(f, "}\n"); }
}

static void gen_select(Fn *f, Node *s)
{
    Buf p;
    X sel;
    char *tmp;
    int i, j, opened = 0, any = 0, closed = 0;
    begin(f, s, &p);
    sel = gen_expr(f, s->a);
    if (sel.ty->k != TY_ERR && !is_num(sel.ty) && sel.ty->k != TY_STR && sel.ty->k != TY_BOOL)
        error_at(s->file, s->line, "SELECT CASE works on numbers, strings and booleans, not %s", ty_name(sel.ty));
    if (sel.ty->k == TY_STR && sel.ty->max) sel.ty = ty_str;
    tmp = newtmp(f, sel.ty->k == TY_ERR ? ty_int : sel.ty);
    flush_pre(f, &p);
    emit(f, "%s = %s;\n", tmp, sel.c);
    sel = mkx(tmp, sel.ty);
    for (i = 0; i < s->list.n; i++) {
        Node *c = s->list.v[i];
        Buf cond = {0, 0, 0};
        if (c->flag) {
            if (i != s->list.n - 1) error_at(c->file, c->line, "CASE ELSE must be the last case");
            emit(f, any ? "} else {\n" : "{\n");
            emit_body(f, c->a);
            emit(f, "}\n");
            closed = 1;
            break;
        }
        begin(f, c, &p);
        for (j = 0; j < c->list2.n; j++) {
            Node *it = c->list2.v[j];
            if (j) bput(&cond, " || ");
            if (it->k == E_BIN && it->op == KWOP(K_TO))
                bprintf(&cond, "(%s && %s)", case_cmp(f, sel, it->a, O_GE), case_cmp(f, sel, it->b, O_LE));
            else if (it->k == E_UN && it->flag)
                bput(&cond, case_cmp(f, sel, it->a, it->op));
            else
                bput(&cond, case_cmp(f, sel, it, O_EQ));
        }
        if (any) { emit(f, "} else {\n"); f->ind++; opened++; }
        flush_pre(f, &p);
        emit(f, "if (%s) {\n", cond.s ? cond.s : "0");
        emit_body(f, c->a);
        any = 1;
    }
    if (any && !closed) emit(f, "}\n");
    while (opened-- > 0) { f->ind--; emit(f, "}\n"); }
}

static void gen_for(Fn *f, Node *s)
{
    Buf p;
    X v, a, b, st;
    Ctl *c;
    char *lim, *stp;
    Sym *y;
    begin(f, s, &p);
    y = lookup(f, s->name, (Node *)s);
    if (!y && !is_zslot(s->name)) {
        Type *t = suffix_type(s->name);
        y = declare_local(f, s->name, t ? t : ty_int, (Node *)s);
    }
    {
        Node nm = *s;
        nm.k = E_NAME;
        v = gen_lvalue(f, &nm, 1);
    }
    if (v.ty->k != TY_INT && v.ty->k != TY_REAL && v.ty->k != TY_ERR) {
        error_at(s->file, s->line, "the FOR variable must be INTEGER or REAL, not %s", ty_name(v.ty));
        return;
    }
    a = gen_expr(f, s->a);
    b = gen_expr(f, s->b);
    st = s->c ? gen_expr(f, s->c) : mkx(xstrdup(v.ty->k == TY_REAL ? "1.0" : "INT64_C(1)"), v.ty);
    lim = newtmp(f, v.ty);
    stp = newtmp(f, v.ty);
    flush_pre(f, &p);
    emit(f, "%s = %s;\n", v.c, conv(f, a, v.ty, s->a, "the FOR start"));
    emit(f, "%s = %s;\n", lim, conv(f, b, v.ty, s->b, "the FOR limit"));
    emit(f, "%s = %s;\n", stp, conv(f, st, v.ty, s->c ? s->c : s->a, "the FOR step"));
    finish(f);
    c = ctl_push(f, 'L', K_FOR);
    emit(f, "for (;;) {\n");
    emit(f, "    if (%s >= 0 ? %s > %s : %s < %s) break;\n", stp, v.c, lim, v.c, lim);
    emit_body(f, s->d);
    if (c->used_cont) emit(f, "kb_cont_%d:;\n", c->id);
    if (v.ty->k == TY_INT) emit(f, "    %s = kb_add(%s, %s);\n", v.c, v.c, stp);
    else emit(f, "    %s += %s;\n", v.c, stp);
    emit(f, "}\n");
    loop_tail(f, c);
    ctl_pop(f);
}

static void gen_pretest(Fn *f, Node *s, Node *cond, int until, Node *body, int lkind)
{
    Ctl *c = ctl_push(f, 'L', lkind);
    Buf p;
    char *cc = NULL;
    emit(f, "for (;;) {\n");
    f->ind++;
    if (cond) {
        begin(f, s, &p);
        cc = gen_cond(f, cond);
        if (f->pooled) emit(f, "kb_pool_flush(kb_pm);\n");
        flush_pre(f, &p);
        emit(f, until ? "if (%s) break;\n" : "if (!(%s)) break;\n", cc);
        f->pooled = 0;
    }
    f->ind--;
    emit_body(f, body);
    if (c->used_cont) emit(f, "kb_cont_%d:;\n", c->id);
    emit(f, "}\n");
    loop_tail(f, c);
    ctl_pop(f);
}

static void gen_posttest(Fn *f, Node *s, Node *cond, int until, Node *body, int lkind)
{
    Ctl *c = ctl_push(f, 'L', lkind);
    Buf p;
    char *cc;
    emit(f, "for (;;) {\n");
    emit_body(f, body);
    if (c->used_cont) emit(f, "kb_cont_%d:;\n", c->id);
    f->ind++;
    begin(f, s, &p);
    cc = gen_cond(f, cond);
    flush_pre(f, &p);
    emit(f, until ? "if (%s) break;\n" : "if (!(%s)) break;\n", cc);
    finish(f);
    f->ind--;
    emit(f, "}\n");
    loop_tail(f, c);
    ctl_pop(f);
}

static void gen_print(Fn *f, Node *s)
{
    Buf p;
    int i, newline = 1;
    begin(f, s, &p);
    note_impure(f, s, "PRINT");
    for (i = 0; i < s->list.n; i++) {
        Node *it = s->list.v[i];
        X x;
        if (it->k == S_NOP) {
            newline = 0;
            if (it->op == O_COMMA) { flush_pre(f, &p); emit(f, "kb_pr_tab();\n"); }
            continue;
        }
        newline = 1;
        x = gen_expr(f, it);
        flush_pre(f, &p);
        f->pre = &p;
        switch (x.ty->k) {
        case TY_STR: emit(f, "kb_pr_s(%s);\n", x.c); break;
        case TY_INT: emit(f, "kb_pr_i(%s);\n", x.c); break;
        case TY_BITS: emit(f, "kb_pr_i((kb_int)(%s));\n", x.c); break;
        case TY_REAL: emit(f, "kb_pr_r(%s);\n", x.c); break;
        case TY_BOOL: emit(f, "kb_pr_b(%s);\n", x.c); break;
        case TY_ERR: break;
        default: error_at(it->file, it->line, "PRINT cannot show %s", ty_name(x.ty));
        }
    }
    flush_pre(f, &p);
    if (newline) emit(f, "kb_pr_nl();\n");
    finish(f);
}

static void gen_input(Fn *f, Node *s)
{
    Buf p;
    int i;
    begin(f, s, &p);
    note_impure(f, s, "INPUT");
    if (s->a) emit(f, "kb_in_prompt(%s, %d);\n", str_lit(s->a->s, s->a->slen), s->flag);
    else emit(f, "kb_in_prompt(NULL, 1);\n");
    for (i = 0; i < s->list.n; i++) {
        X v = gen_lvalue(f, s->list.v[i], 1);
        flush_pre(f, &p);
        f->pre = &p;
        switch (v.ty->k) {
        case TY_INT: emit(f, "kb_in_i(%s);\n", addr_of(v)); break;
        case TY_REAL: emit(f, "kb_in_r(%s);\n", addr_of(v)); break;
        case TY_STR:
            if (v.ty->max) {
                char *t = newtmp(f, ty_str);
                emit(f, "kb_in_s(&%s);\n", t);
                emit(f, "kb_str_setmax((kb_str **)&(%s), %s, %lld);\n", v.c, t, (long long)v.ty->max);
                emit(f, "kb_str_set(&%s, kb_empty);\n", t);
            } else emit(f, "kb_in_s((kb_str **)&(%s));\n", v.c);
            break;
        case TY_BITS: {
            char *t = newtmp(f, ty_int);
            emit(f, "kb_in_i(&%s);\n", t);
            emit(f, "%s = (kb_bits)%s & KB_MASK(%d);\n", v.c, t, v.ty->bits);
            break;
        }
        case TY_ERR: break;
        default: error_at(s->file, s->line, "INPUT cannot read %s", ty_name(v.ty));
        }
    }
    flush_pre(f, &p);
    finish(f);
}

static void gen_trap(Fn *f, Node *s)
{
    Ctl *c;
    X ev;
    Sym *y;
    if (s->flag) y = declare_local(f, s->name, ty_int, s);
    else {
        y = lookup(f, s->name, s);
        if (!y) { error_at(s->file, s->line, "%s is not declared; TRAPD %s declares it", s->name, s->name); return; }
    }
    ev = mkx(y->ptr ? fmt("(*%s)", y->cname) : y->cname, y->ty);
    if (y->ty->k != TY_INT) error_at(s->file, s->line, "the TRAP variable %s must be INTEGER", s->name);
    if (y->readonly) error_at(s->file, s->line, "%s cannot receive the leave code", s->name);
    c = ctl_push(f, 'T', 0);
    bprintf(&f->decl, "    kb_trap kbtr%d;\n", c->id);
    line_info(f, s);
    emit(f, "kb_trap_enter(&kbtr%d);\n", c->id);
    emit(f, "if (setjmp(kbtr%d.jb) == 0) {\n", c->id);
    f->trap_depth++;
    emit_body(f, s->b);
    f->trap_depth--;
    emit(f, "    kb_trap_ok(&kbtr%d);\n", c->id);
    emit(f, "    %s = 0;\n", ev.c);
    emit(f, "} else {\n");
    emit(f, "    %s = kbtr%d.code;\n", ev.c, c->id);
    emit(f, "}\n");
    ctl_pop(f);
}

void gen_stmt(Fn *f, Node *s)
{
    Buf p;
    X x, r;
    int i;
    if (!s) return;
    switch (s->k) {
    case S_BLOCK: gen_block(f, s); return;
    case S_NOP: return;
    case S_DIM: gen_dim(f, s); return;
    case S_CONST:
        if (f->kind == R_MAIN) {
            /* top-level constants were declared globally; constants inside blocks are local */
            int top = 0;
            for (i = 0; i < G_prog->top.n; i++) if (G_prog->top.v[i] == s) top = 1;
            if (top) return;
        }
        for (i = 0; i < s->decls.n; i++) {
            Decl *d = s->decls.v[i];
            Value v;
            Sym *y;
            if (!(d->name[0] == 'K' && isupper((unsigned char)d->name[1])))
                error_at(d->file, d->line, "constant %s must start with K and a capital letter", d->name);
            if (!const_eval(d->init, &v, f->scope)) { error_at(d->file, d->line, "the value of %s is not a constant expression", d->name); continue; }
            if (s->flag != (v.ty->k == TY_STR))
                error_at(d->file, d->line, s->flag ? "_LIT declares string literals" : "string constants are declared with _LIT");
            y = sym_new(SY_CONST, d->name, v.ty, NULL);
            y->cval = v;
            y->readonly = 1;
            scope_add(f->scope, y);
        }
        return;
    case S_REDIM: {
        Sym *y = lookup(f, s->name, s);
        Buf b = {0, 0, 0};
        Type *t;
        begin(f, s, &p);
        if (!y) { error_at(s->file, s->line, "%s is not declared (DIM %s() AS ... first)", s->name, s->name); return; }
        t = y->ty;
        if (t->k != TY_ARR) { error_at(s->file, s->line, "%s is not an array", s->name); return; }
        if (y->readonly) { error_at(s->file, s->line, "%s cannot be changed here", s->name); return; }
        if (s->ts) {
            Type *et = resolve_ts(s->ts, 0, NULL, NULL);
            if (!ty_eq(et, t->elem)) error_at(s->file, s->line, "REDIM cannot change the element type of %s", s->name);
        }
        if (s->list.n < 1 || s->list.n > 4) { error_at(s->file, s->line, "REDIM needs one to four bounds"); return; }
        if (s->list.n != t->rank) t = ty_array(t->elem, s->list.n);
        if (s->list.n != y->ty->rank) {
            if (y->ty->rank == 1 && y->k != SY_PARAM) y->ty = t;
            else error_at(s->file, s->line, "REDIM cannot change the number of dimensions of %s", s->name);
        }
        for (i = 0; i < 4; i++) {
            if (i < s->list.n) bprintf(&b, ", kb_add(%s, 1)", conv(f, gen_expr(f, s->list.v[i]), ty_int, s->list.v[i], "a REDIM bound"));
            else bput(&b, ", 0");
        }
        flush_pre(f, &p);
        emit(f, "kb_arr_redim((kb_arr **)&%s, %s, %d%s, %d);\n", y->ptr ? fmt("(*%s)", y->cname) : y->cname,
             etype_ref(t->elem), s->list.n, b.s, s->flag);
        finish(f);
        return;
    }
    case S_ASSIGN: {
        Node *rhs = s->b, *place;
        begin(f, s, &p);
        place = s->a;
        if (s->op != O_EQ) {
            Node *bn = xcalloc(1, sizeof *bn);
            /* a(F()) += 1 names the place twice and runs F once */
            if (has_effects(f, s->a)) place = hold_indices(f, s->a);
            *bn = *s;
            bn->k = E_BIN;
            bn->op = compound_op(s->op);
            bn->a = place;
            bn->b = s->b;
            rhs = bn;
        }
        r = gen_expr(f, rhs);
        r = value_first(f, rhs, place, r);
        flush_pre(f, &p);
        f->pre = &p;
        assign_to(f, place, r);
        flush_pre(f, &p);
        finish(f);
        return;
    }
    case S_YIELD:
        begin(f, s, &p);
        r = gen_expr(f, s->a);
        if (s->list.n == 1) r = value_first(f, s->a, s->list.v[0], r);
        flush_pre(f, &p);
        f->pre = &p;
        if (s->list.n == 1 && !(r.ty->k == TY_TUPLE && s->flag)) {
            if (r.ty->k == TY_TUPLE) error_at(s->file, s->line, "PLAN %s has %d results; write => (a, b, ...)", r.ty->plan->name, r.ty->plan->results.n);
            else assign_to(f, s->list.v[0], r);
        } else {
            if (r.ty->k != TY_TUPLE) error_at(s->file, s->line, "only a PLAN with several results can be spread over several targets");
            else if (r.ty->plan->results.n != s->list.n)
                error_at(s->file, s->line, "PLAN %s has %d results but %d targets are given", r.ty->plan->name, r.ty->plan->results.n, s->list.n);
            else
                for (i = 0; i < s->list.n; i++) {
                    X part = mkx(fmt("(%s).r%d", r.c, i), r.ty->plan->rtypes[i]);
                    part.lv = 1;
                    assign_to(f, s->list.v[i], part);
                }
        }
        flush_pre(f, &p);
        finish(f);
        return;
    case S_GUARD: {
        char *c;
        Ctl *w = innermost_w(f);
        begin(f, s, &p);
        c = gen_cond(f, s->a);
        flush_pre(f, &p);
        emit(f, "if (%s) {\n", c);
        if (w && w->wkind < 0) {
            /* a guard that fires keeps the nearest W loop going; counted W loops ignore it */
            emit(f, "    kbf%d = 1;\n", w->id);
            w->has_guard = 1;
        }
        f->ind++;
        if (s->b) gen_stmt(f, s->b);
        f->ind--;
        emit(f, "}\n");
        finish(f);
        return;
    }
    case S_CALL:
        begin(f, s, &p);
        x = gen_expr(f, s->a);
        flush_pre(f, &p);
        /* a record result is already held in a temporary by the prelude */
        if (x.ty->k != TY_ERR && x.ty->k != TY_REC && x.ty->k != TY_TUPLE) emit(f, "(void)%s;\n", x.c);
        finish(f);
        return;
    case S_IF: gen_if(f, s); return;
    case S_SELECT: gen_select(f, s); return;
    case S_FOR: gen_for(f, s); return;
    case S_WHILE: gen_pretest(f, s, s->a, 0, s->b, K_WHILE); return;
    case S_DO:
        if (s->flag) gen_pretest(f, s, s->a, s->flag == 2, s->c, K_DO);
        else if (s->flag2) gen_posttest(f, s, s->b, s->flag2 == 2, s->c, K_DO);
        else gen_pretest(f, s, NULL, 0, s->c, K_DO);
        return;
    case S_REPEAT: gen_posttest(f, s, s->a, 1, s->b, K_REPEAT); return;
    case S_W: gen_w(f, s); return;
    case S_FIN: {
        int n = (int)s->ival, count = 0, idx = -1;
        line_info(f, s);
        if (n < 1) { error_at(s->file, s->line, "FIN needs a positive loop count"); return; }
        for (i = f->ctl.n - 1; i >= 0; i--)
            if (f->ctl.v[i]->kind == 'L' && ++count == n) { idx = i; break; }
        if (idx < 0) {
            if (count == 0) error_at(s->file, s->line, "FIN is not inside a loop");
            else error_at(s->file, s->line, "FIN %d: only %d loop(s) enclose it", n, count);
            return;
        }
        emit_trap_drops(f, idx + 1);
        emit(f, "goto kb_brk_%d;\n", f->ctl.v[idx]->id);
        f->ctl.v[idx]->used_brk = 1;
        f->ctl.v[idx]->has_exit = 1;
        return;
    }
    case S_EXIT: case S_CONTINUE: {
        int idx = -1;
        Ctl *c;
        line_info(f, s);
        if (s->k == S_EXIT && (s->op == K_SUB || s->op == K_FUNCTION || s->op == K_PLAN)) {
            int want = s->op == K_SUB ? R_SUB : s->op == K_FUNCTION ? R_FUNC : R_PLAN;
            if (f->kind != want && !(f->kind == R_DTOR && want == R_SUB))
                error_at(s->file, s->line, "EXIT %s outside a %s", kw_name(s->op), kw_name(s->op));
            gen_return_jump(f);
            for (i = 0; i < f->ctl.n; i++) f->ctl.v[i]->has_exit = 1;
            return;
        }
        c = find_loop(f, s->op, &idx);
        if (!c) { error_at(s->file, s->line, "%s %s outside a %s loop", s->k == S_EXIT ? "EXIT" : "CONTINUE", loop_word(s->op), loop_word(s->op)); return; }
        emit_trap_drops(f, idx + 1);
        if (s->k == S_EXIT) { emit(f, "goto kb_brk_%d;\n", c->id); c->used_brk = 1; c->has_exit = 1; }
        else { emit(f, "goto kb_cont_%d;\n", c->id); c->used_cont = 1; }
        return;
    }
    case S_PRINT: gen_print(f, s); return;
    case S_INPUT: gen_input(f, s); return;
    case S_RETURN:
        begin(f, s, &p);
        for (i = 0; i < f->ctl.n; i++) f->ctl.v[i]->has_exit = 1;
        if (f->kind == R_FUNC) {
            if (!s->a) { error_at(s->file, s->line, "RETURN in a FUNCTION needs a value"); return; }
            r = gen_expr(f, s->a);
            flush_pre(f, &p);
            {
                X res = mkx(f->res->cname, f->res->ty);
                res.lv = 1;
                if (r.ty->k != TY_ERR) emit_assign(f, res, r, s->a);
            }
        } else if (s->a) {
            error_at(s->file, s->line, f->kind == R_PLAN ? "a PLAN returns its results through its R values; assign them with =>"
                                                         : "RETURN with a value belongs in a FUNCTION");
        } else if (f->kind == R_MAIN) {
            error_at(s->file, s->line, "RETURN outside a routine; use END to stop the program");
        }
        gen_return_jump(f);
        return;
    case S_LEAVE: case S_LEAVEIFERR: {
        char *c;
        begin(f, s, &p);
        c = conv(f, gen_expr(f, s->a), ty_int, s->a, "the leave code");
        flush_pre(f, &p);
        note_leave(f, s, s->k == S_LEAVE ? "LEAVE" : "LEAVEIFERROR");
        emit(f, s->k == S_LEAVE ? "kb_leave(%s);\n" : "kb_leave_if_error(%s);\n", c);
        finish(f);
        return;
    }
    case S_TRAP: gen_trap(f, s); return;
    case S_PUSHL:
        begin(f, s, &p);
        note_impure(f, s, "PUSHL");
        x = gen_expr(f, s->a);
        flush_pre(f, &p);
        if (s->op == 0) {
            if (x.ty->k != TY_OBJ && x.ty->k != TY_ERR) error_at(s->file, s->line, "PUSHL takes a C object or an R handle (or FILE n, MEMBLOCK n)");
            else if (x.ty->k == TY_OBJ) emit(f, "kb_cs_push_obj(%s);\n", x.c);
        } else
            emit(f, "kb_cs_push_%s(%s);\n", s->op == 1 ? "file" : "mem", conv(f, x, ty_int, s->a, "PUSHL"));
        finish(f);
        return;
    case S_POP:
        begin(f, s, &p);
        note_impure(f, s, s->flag ? "POPANDDESTROY" : "POP");
        {
            char *n = s->a ? conv(f, gen_expr(f, s->a), ty_int, s->a, "the POP count") : xstrdup("1");
            flush_pre(f, &p);
            emit(f, "kb_cs_%s(%s);\n", s->flag ? "popdestroy" : "pop", n);
        }
        finish(f);
        return;
    case S_PANIC: {
        char *cat, *rs;
        begin(f, s, &p);
        cat = conv(f, gen_expr(f, s->a), ty_str, s->a, "the panic category");
        rs = conv(f, gen_expr(f, s->b), ty_int, s->b, "the panic reason");
        flush_pre(f, &p);
        emit(f, "kb_panic((%s)->d, %s, \"\");\n", cat, rs);
        finish(f);
        return;
    }
    case S_ASSERT: {
        char *c, *cat = NULL, *rs = NULL;
        begin(f, s, &p);
        c = gen_cond(f, s->a);
        if (s->b) {
            cat = conv(f, gen_expr(f, s->b), ty_str, s->b, "the panic category");
            rs = conv(f, gen_expr(f, s->c), ty_int, s->c, "the panic reason");
        }
        flush_pre(f, &p);
        if (cat) emit(f, "if (!(%s)) kb_panic((%s)->d, %s, \"assertion failed\");\n", c, cat, rs);
        else emit(f, "if (!(%s)) kb_panic(\"KB-ASSERT\", %d, \"assertion failed\");\n", c, s->line);
        finish(f);
        return;
    }
    case S_DELETE:
        begin(f, s, &p);
        note_impure(f, s, "DELETE");
        x = gen_expr(f, s->a);
        flush_pre(f, &p);
        if (x.ty->k == TY_OBJ && x.ty->cls->kind == 'R') error_at(s->file, s->line, "R handles are released with Close(), not DELETE");
        else if (x.ty->k != TY_OBJ && x.ty->k != TY_ERR) error_at(s->file, s->line, "DELETE takes a C object, found %s", ty_name(x.ty));
        else if (x.ty->k == TY_OBJ) emit(f, "kb_obj_delete(%s);\n", x.c);
        finish(f);
        return;
    case S_CMD: {
        begin(f, s, &p);
        x = gen_cmd_public(f, s->cmd, &s->list, s);
        flush_pre(f, &p);
        if (x.ty->k != TY_ERR) emit(f, "%s;\n", x.c);
        finish(f);
        return;
    }
    case S_END: {
        char *c = xstrdup("0");
        begin(f, s, &p);
        if (s->a) c = conv(f, gen_expr(f, s->a), ty_int, s->a, "the exit code");
        flush_pre(f, &p);
        note_impure(f, s, "END");
        emit(f, "kb_end(%s);\n", c);
        for (i = 0; i < f->ctl.n; i++) f->ctl.v[i]->has_exit = 1;
        return;
    }
    }
    error_at(s->file, s->line, "this statement is not supported here");
}

/* ------------------------------------------------------------------ routines */

static void param_syms(Fn *f, Routine *r, Buf *prologue)
{
    int i;
    for (i = 0; i < r->params.n; i++) {
        Decl *d = r->params.v[i];
        Type *t = r->ptypes[i];
        char *an = fmt("kbarg_%s", mangle(d->name));
        Sym *y;
        if (r->kind == R_PLAN) {
            y = sym_new(SY_PARAM, d->name, t, an);
            y->readonly = 1;
            y->is_v = 1;
            if (t->k == TY_REC) y->ptr = 1;
        } else if (t->k == TY_ARR || (t->k == TY_REC && d->byref) || d->byref) {
            y = sym_new(SY_PARAM, d->name, t, an);
            y->ptr = 1;
        } else if (t->k == TY_REC) {
            y = sym_new(SY_PARAM, d->name, t, fmt("v_%s", mangle(d->name)));
            bprintf(&f->decl, "    %s%s %s;\n", cty(t), f->volat ? " volatile" : "", y->cname);
            emit_init_value(&f->init, y->cname, t, NULL, 0, 1);
            bprintf(prologue, "    kbcp_%s((void *)&%s, (const void *)%s);\n", mangle(t->cls->name), y->cname, an);
            emit_release(&f->epi, y->cname, t, 1);
        } else if (t->k == TY_STR || t->k == TY_OBJ || f->volat) {
            y = sym_new(SY_PARAM, d->name, t, fmt("v_%s", mangle(d->name)));
            bprintf(&f->decl, "    %s%s %s;\n", cty(t), f->volat ? " volatile" : "", y->cname);
            if (t->k == TY_STR) bprintf(prologue, "    %s = kb_str_retain(%s);\n", y->cname, an);
            else if (t->k == TY_OBJ) bprintf(prologue, "    %s = kb_obj_retain(%s);\n", y->cname, an);
            else bprintf(prologue, "    %s = %s;\n", y->cname, an);
            emit_release(&f->epi, y->cname, t, 1);
        } else
            y = sym_new(SY_PARAM, d->name, t, an);
        y->file = d->file;
        y->line = d->line;
        if (scope_find_local(f->rscope, d->name)) error_at(d->file, d->line, "parameter %s is declared twice", d->name);
        scope_add(f->rscope, y);
        if (d->alias) {
            Sym *al = xcalloc(1, sizeof *al);
            *al = *y;
            al->name = d->alias;
            scope_add(f->rscope, al);
        }
    }
}

static int suppress_name_warning(Routine *r)
{
    int i;
    if (strcmp(r->name, "ConstructL") == 0 || strcmp(r->name, "RunL") == 0) return 1;
    if (r->owner) {
        Class *c;
        for (c = r->owner->parent; c; c = c->parent) if (find_method(c, r->name)) return 1;
        for (c = r->owner; c; c = c->parent)
            for (i = 0; i < c->ifaces.n; i++) if (find_method(c->ifaces.v[i], r->name)) return 1;
    }
    return 0;
}

/* -g: put a #line in front of every line of a routine, naming the .kb line
   of the statement it belongs to (the last KB_AT seen), so that a debugger
   steps through kalkuelBASIC lines rather than lines of generated C */
static char *abs_name(int file)
{
    const char *p = kb_filenames[file];
    char *full = abs_path(p);
    Buf b = {0, 0, 0};
    const char *q;
    for (q = full; *q; q++) {
        if (*q == '\\') bputn(&b, "/", 1);
        else if (*q == '"') bput(&b, "\\\"");
        else bputn(&b, q, 1);
    }
    return b.s;
}

static void put_with_lines(Buf *o, const char *text, int file, int line)
{
    static char **names;
    static int nnames;
    int cur_file = -1;
    while (text && *text) {
        const char *nl = strchr(text, '\n');
        size_t n = nl ? (size_t)(nl - text) + 1 : strlen(text);
        const char *at = text;
        int fl, ln;
        while (at < text + n && (*at == ' ' || *at == '\t')) at++;
        if (sscanf(at, "KB_AT(%d, %d);", &fl, &ln) == 2 && fl >= 0 && fl < kb_nofiles) { file = fl; line = ln; }
        if (file >= 0 && file < kb_nofiles && line > 0) {
            if (nnames < kb_nofiles) {
                int k;
                names = xrealloc(names, sizeof(char *) * (size_t)kb_nofiles);
                for (k = nnames; k < kb_nofiles; k++) names[k] = NULL;
                nnames = kb_nofiles;
            }
            if (!names[file]) names[file] = abs_name(file);
            if (file != cur_file) bprintf(o, "#line %d \"%s\"\n", line, names[file]);
            else bprintf(o, "#line %d\n", line);
            cur_file = file;
        }
        bputn(o, text, n);
        text += n;
    }
}

static void finish_routine(Fn *f, Routine *r, Buf *prologue, const char *proto)
{
    Buf R = {0, 0, 0};
    Buf *o = G_opts->debug_lines ? &R : funcs_buf();
    int i;
    bprintf(o, "\n%s\n{\n", proto);
    if (f->decl.s) bput(o, f->decl.s);
    bput(o, "    size_t kb_pm;\n    int kb_cs0;\n");
    if (f->init.s) bput(o, f->init.s);
    bput(o, "    kb_pm = kb_pool_mark();\n    kb_cs0 = kb_cs_depth();\n");
    if (prologue->s) bput(o, prologue->s);
    if (f->out->s) bput(o, f->out->s);
    if (f->used_exit) bput(o, "kb_exit:\n");
    for (i = 0; i < f->results.n; i++)
        bprintf(o, "    if (!kbrs%d) kb_panic(\"KB-PLAN\", 1, \"result R%d of plan %s was never assigned\");\n", i, i, r->name);
    if (r && r->is_lc && f->res) bprintf(o, "    kb_cs_check_lc(kb_cs0, %s, \"%s\");\n", f->res->cname, r->name);
    else bprintf(o, "    kb_cs_check(kb_cs0, \"%s\");\n", f->where);
    bput(o, "    kb_pool_flush(kb_pm);\n");
    if (f->epi.s) bput(o, f->epi.s);
    if (r && r->kind == R_PLAN && f->results.n > 1) {
        bprintf(o, "    {\n        struct kbR_%s kb_ret;\n", mangle(r->name));
        for (i = 0; i < f->results.n; i++) bprintf(o, "        kb_ret.r%d = %s;\n", i, f->results.v[i]->cname);
        bput(o, "        return kb_ret;\n    }\n");
    } else if (r && r->kind == R_PLAN && f->results.n == 1)
        bprintf(o, "    return %s;\n", f->results.v[0]->cname);
    else if (f->res)
        bprintf(o, "    return %s;\n", f->res->cname);
    bput(o, "}\n");
    if (G_opts->debug_lines) {
        put_with_lines(funcs_buf(), R.s, r ? r->file : f->line_file, r ? r->line : f->line_no);
        bfree(&R);
    }
}

void gen_routine(Routine *r, Class *owner)
{
    Fn F, *f = &F;
    Buf body = {0, 0, 0}, prologue = {0, 0, 0};
    int i;
    memset(f, 0, sizeof *f);
    f->r = r;
    f->cls = owner;
    f->kind = r->kind;
    f->volat = contains_trap(r->body);
    r->has_trap = f->volat;
    f->rscope = f->scope = scope_push(NULL);
    f->out = &body;
    f->ind = 1;
    f->where = owner ? fmt("%s.%s", owner->name, r->name) : r->name;

    param_syms(f, r, &prologue);
    if (r->kind == R_FUNC) {
        Sym *y = sym_new(SY_LOCAL, r->name, r->ret, "kb_res");
        y->rslot = -1;
        bprintf(&f->decl, "    %s%s kb_res;\n", cty(r->ret), f->volat ? " volatile" : "");
        if (r->ret->k == TY_REC) emit_init_value(&f->init, "kb_res", r->ret, NULL, 0, 1);
        else bprintf(&f->init, "    kb_res = %s;\n", default_val(r->ret));
        f->res = y;
        scope_add(f->rscope, y);
    }
    if (r->kind == R_PLAN) {
        for (i = 0; i < r->results.n; i++) {
            Decl *d = r->results.v[i];
            Type *t = r->rtypes[i];
            kint dims[4];
            int nd = 0;
            Sym *y = sym_new(SY_RESULT, d->name, t, fmt("v_%s", mangle(d->name)));
            if (d->ts) resolve_ts(d->ts, 1, dims, &nd);
            y->rslot = i + 1;
            bprintf(&f->decl, "    %s%s %s;\n    int kbrs%d;\n", cty(t), f->volat ? " volatile" : "", y->cname, i);
            emit_init_value(&f->init, y->cname, t, dims, nd, 1);
            bprintf(&f->init, "    kbrs%d = 0;\n", i);
            if (nd) bprintf(&f->init, "    kbrs%d = 1;\n", i);     /* a sized array result exists from the start */
            scope_add(f->rscope, y);
            VPUSH(f->results, y);
            if (d->alias) {
                Sym *al = xcalloc(1, sizeof *al);
                *al = *y;
                al->name = d->alias;
                scope_add(f->rscope, al);
            }
        }
    }
    gen_block(f, r->body);

    if (r->kind == R_DTOR && r->may_leave)
        error_at(r->file, r->line, "the DESTRUCTOR of %s can leave (%s at line %d); destructors must not leave",
                 owner->name, r->leave_what, r->leave_line);
    else if (r->may_leave && !name_leaves(r->name))
        error_at(r->file, r->line, "%s can leave (%s at line %d) but its name does not end in L; "
                 "rename it %sL, or catch the leave with TRAP", r->name, r->leave_what, r->leave_line, r->name);
    else if (!r->may_leave && name_leaves(r->name) && !suppress_name_warning(r))
        warn_at(r->file, r->line, "%s is named as a leaving routine but nothing in it can leave", r->name);

    finish_routine(f, r, &prologue, routine_proto(r));
}

void gen_main(NodeVec *top)
{
    Fn F, *f = &F;
    Buf body = {0, 0, 0}, prologue = {0, 0, 0};
    Routine *mr = xcalloc(1, sizeof *mr);
    int i;
    memset(f, 0, sizeof *f);
    mr->name = xstrdup("main program");
    mr->kind = R_MAIN;
    f->r = mr;
    f->kind = R_MAIN;
    {
        Node blk;
        memset(&blk, 0, sizeof blk);
        blk.k = S_BLOCK;
        blk.list = *top;
        f->volat = contains_trap(&blk);
    }
    f->rscope = f->scope = scope_push(NULL);
    f->out = &body;
    f->ind = 1;
    f->where = "the main program";
    f->line_file = 0;
    f->line_no = top->n ? top->v[0]->line : 1;
    for (i = 0; i < top->n; i++) gen_stmt(f, top->v[i]);
    finish_routine(f, NULL, &prologue, "static void kb_main(void)");

    {
    Buf *o = funcs_buf();
    bput(o, "\nint main(int argc, char **argv)\n{\n    kb_trap kb_top;\n    kb_files = kb_fnames;\n    kb_init(argc, argv);\n");
    for (i = 0; i < G_scope->syms.n; i++) {
        Sym *y = G_scope->syms.v[i];
        if (y->k == SY_GLOBAL) emit_init_value(o, y->cname, y->ty, NULL, 0, 1);
    }
    bput(o, "    kb_trap_enter(&kb_top);\n    if (setjmp(kb_top.jb) == 0) {\n        kb_main();\n"
                   "        kb_trap_ok(&kb_top);\n        kb_finish();\n        return 0;\n    }\n"
                   "    kb_uncaught(kb_top.code);\n    return 2;\n}\n");
    }
}
