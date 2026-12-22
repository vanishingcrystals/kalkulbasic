/*
 * parse.c - tokens to AST.  Recursive descent, one token of lookahead
 * plus rewinding where BASIC's '=' makes assignment and comparison look
 * alike.
 */
#include "kb.h"
#include <ctype.h>

#define KWOP(k) (100 + (k))   /* operator code for keyword operators: AND, OR, MOD... */

static TokVec *T;
static int P;
static Program *prog;
static int in_type;

static Tok *tk(void) { return &T->v[P]; }
static Tok *tk_at(int i) { return &T->v[P + i < T->n ? P + i : T->n - 1]; }
static Tok *adv(void) { Tok *t = &T->v[P]; if (P < T->n - 1) P++; return t; }

static int is_kw(int k) { return tk()->kind == T_KW && tk()->id == k; }
static int is_op(int o) { return tk()->kind == T_OP && tk()->id == o; }
static int is_op_at(int i, int o) { Tok *t = tk_at(i); return t->kind == T_OP && t->id == o; }
static int is_ident(const char *s) { return tk()->kind == T_IDENT && strcmp(tk()->text, s) == 0; }
static int is_ident_ci(const char *s) { return tk()->kind == T_IDENT && ieq(tk()->text, s); }
static int at_eos(void)
{
    Tok *t = tk();
    return t->kind == T_NL || t->kind == T_EOF || (t->kind == T_OP && t->id == O_COLON);
}

static const char *tokdesc(Tok *t)
{
    switch (t->kind) {
    case T_NL: return "end of line";
    case T_EOF: return "end of file";
    case T_STR: return "a string";
    default: return fmt("'%s'", t->text ? t->text : "?");
    }
}

static void perr(const char *f, ...)
{
    va_list ap;
    char buf[512];
    va_start(ap, f);
    vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    error_at(tk()->file, tk()->line, "%s", buf);
}

static void skip_line(void) { while (tk()->kind != T_NL && tk()->kind != T_EOF) adv(); }

static int accept_kw(int k) { if (is_kw(k)) { adv(); return 1; } return 0; }
static int accept_op(int o) { if (is_op(o)) { adv(); return 1; } return 0; }
static int expect_op(int o, const char *what)
{
    if (accept_op(o)) return 1;
    perr("expected %s, found %s", what, tokdesc(tk()));
    return 0;
}
static int expect_kw(int k)
{
    if (accept_kw(k)) return 1;
    perr("expected %s, found %s", kw_name(k), tokdesc(tk()));
    return 0;
}

static char *expect_ident(const char *what)
{
    if (tk()->kind == T_IDENT) return adv()->text;
    perr("expected %s, found %s", what, tokdesc(tk()));
    return xstrdup("?");
}

static Node *node(int k)
{
    Node *n = xcalloc(1, sizeof *n);
    n->k = k;
    n->file = tk()->file;
    n->line = tk()->line;
    return n;
}

static void end_stmt(void)
{
    if (at_eos()) { if (tk()->kind != T_EOF) adv(); return; }
    if (is_kw(K_ELSE) || is_kw(K_ELSEIF)) return;
    perr("unexpected %s after statement", tokdesc(tk()));
    skip_line();
    if (tk()->kind == T_NL) adv();
}

static void skip_nls(void) { while (tk()->kind == T_NL || is_op(O_COLON)) adv(); }

/* END <word> or the one-word spellings ENDIF, ENDWHILE, ... */
static int is_end_of(int kw, const char *word)
{
    if (is_kw(K_END)) {
        Tok *n = tk_at(1);
        if (kw && n->kind == T_KW && n->id == kw) return 1;
        if (word && n->kind == T_IDENT && ieq(n->text, word)) return 1;
        return 0;
    }
    if (kw == K_IF && is_kw(K_ENDIF)) return 1;
    if (kw == K_WHILE && is_kw(K_ENDWHILE)) return 1;
    if (kw == K_FUNCTION && is_kw(K_ENDFUNCTION)) return 1;
    if (kw == K_SUB && is_kw(K_ENDSUB)) return 1;
    if (kw == K_TYPE && is_kw(K_ENDTYPE)) return 1;
    return 0;
}

static void eat_end(int kw, const char *word)
{
    if (!is_end_of(kw, word)) {
        perr("expected END %s, found %s", kw ? kw_name(kw) : word, tokdesc(tk()));
        return;
    }
    if (is_kw(K_END)) { adv(); adv(); } else adv();
    end_stmt();
}

/* ------------------------------------------------------------------ expressions */

static Node *expr(void);
static Node *expr_prec(int prec);
static TypeSpec *typespec(void);

static void arglist(NodeVec *v)
{
    if (accept_op(O_RP)) return;
    for (;;) {
        VPUSH(*v, expr());
        if (accept_op(O_COMMA)) continue;
        expect_op(O_RP, "')' or ','");
        return;
    }
}

static int quant_kind(const char *s)
{
    if (ieq(s, "ALL")) return Q_ALL;
    if (ieq(s, "ANY")) return Q_ANY;
    if (ieq(s, "COUNT")) return Q_COUNT;
    if (ieq(s, "THE")) return Q_THE;
    if (ieq(s, "HAT")) return Q_HAT;
    if (ieq(s, "HATHAT")) return Q_HATHAT;
    if (ieq(s, "MU")) return Q_MU;
    if (ieq(s, "UM")) return Q_UM;
    return -1;
}

static Node *postfix(Node *e)
{
    for (;;) {
        if (is_op(O_LP)) {
            Node *c = node(E_CALL);
            adv();
            c->a = e;
            arglist(&c->list);
            e = c;
        } else if (is_op(O_DOT)) {
            adv();
            if (tk()->kind == T_INT) {
                Node *c = node(E_COMP);
                c->a = e;
                c->ival = adv()->ival;
                e = c;
            } else if (tk()->kind == T_IDENT || tk()->kind == T_KW) {
                Node *f = node(E_FIELD);
                f->a = e;
                f->name = adv()->text;
                e = f;
            } else {
                perr("expected a field name after '.'");
                return e;
            }
        } else if (is_op(O_LBRACE)) {
            Node *b = node(E_BITSEL);
            adv();
            b->a = e;
            b->b = expr();
            if (accept_op(O_DOTDOT)) b->c = expr();
            expect_op(O_RBRACE, "'}'");
            e = b;
        } else if (tk()->kind == T_ANNOT) {
            Node *a = node(E_ANNOT);
            a->a = e;
            a->s = adv()->text;
            e = a;
        } else
            return e;
    }
}

static Node *primary(void)
{
    Tok *t = tk();
    Node *n;
    switch (t->kind) {
    case T_INT:  n = node(E_INT);  n->ival = adv()->ival; return postfix(n);
    case T_REAL: n = node(E_REAL); n->rval = adv()->rval; return postfix(n);
    case T_STR:  n = node(E_STR);  n->s = t->s; n->slen = t->slen; adv(); return postfix(n);
    case T_CMD: {
        const Cmd *c = &kb_cmds[t->id];
        n = node(E_CMDFN);
        n->cmd = t->id;
        n->name = t->text;
        adv();
        if (c->kind != C_FUNC) { perr("%s is a statement, not a function", c->name); return n; }
        if (expect_op(O_LP, "'(' after function name")) arglist(&n->list);
        return postfix(n);
    }
    case T_IDENT: {
        int q = quant_kind(t->text);
        if (q >= 0 && is_op_at(1, O_LP) && tk_at(2)->kind == T_IDENT &&
            tk_at(3)->kind == T_KW && tk_at(3)->id == K_IN) {
            n = node(E_QUANT);
            n->op = q;
            adv(); adv();
            n->name = adv()->text;
            adv();                                   /* IN */
            n->a = expr();
            expect_op(O_COLON, "':' between the list and the condition");
            n->b = expr();
            expect_op(O_RP, "')'");
            return postfix(n);
        }
        n = node(E_NAME);
        n->name = adv()->text;
        return postfix(n);
    }
    case T_KW:
        switch (t->id) {
        case K_TRUE:  n = node(E_BOOL); n->ival = 1; adv(); return n;
        case K_FALSE: n = node(E_BOOL); n->ival = 0; adv(); return n;
        case K_NOTHING: n = node(E_NOTHING); adv(); return n;
        case K_THIS: n = node(E_THIS); adv(); return postfix(n);
        case K_BASE:
            n = node(E_BASE);
            adv();
            expect_op(O_DOT, "'.' after BASE");
            n->name = expect_ident("a method name");
            return postfix(n);
        case K_NEWL: case K_NEWLC:
            n = node(E_NEWL);
            n->flag = t->id == K_NEWLC;
            adv();
            n->name = expect_ident("a class name after NEWL");
            if (accept_op(O_LP)) arglist(&n->list);
            return postfix(n);
        }
        break;
    case T_OP:
        if (t->id == O_LP) {
            adv();
            n = expr();
            expect_op(O_RP, "')'");
            return postfix(n);
        }
        break;
    }
    perr("expected an expression, found %s", tokdesc(t));
    adv();
    return node(E_INT);
}

/* binary operator precedence; 0 = not a binary operator */
static int binprec(Tok *t, int *op)
{
    if (t->kind == T_KW) {
        switch (t->id) {
        case K_ORELSE: *op = KWOP(K_ORELSE); return 1;
        case K_ANDALSO: *op = KWOP(K_ANDALSO); return 2;
        case K_OR: *op = KWOP(K_OR); return 3;
        case K_XOR: *op = KWOP(K_XOR); return 3;
        case K_AND: *op = KWOP(K_AND); return 4;
        case K_IN: *op = KWOP(K_IN); return 6;
        case K_SHL: *op = KWOP(K_SHL); return 7;
        case K_SHR: *op = KWOP(K_SHR); return 7;
        case K_MOD: *op = KWOP(K_MOD); return 10;
        }
        return 0;
    }
    if (t->kind != T_OP) return 0;
    *op = t->id;
    switch (t->id) {
    case O_EQ: case O_NE: case O_LT: case O_GT: case O_LE: case O_GE: return 6;
    case O_AMP: return 8;
    case O_PLUS: case O_MINUS: return 9;
    case O_BSLASH: return 11;
    case O_STAR: case O_SLASH: return 12;
    case O_CARET: return 14;
    }
    return 0;
}

static Node *unary(int prec)
{
    if (prec <= 5 && is_kw(K_NOT)) {
        Node *n = node(E_UN);
        adv();
        n->op = KWOP(K_NOT);
        n->a = expr_prec(6);
        return n;
    }
    if (prec <= 13 && (is_op(O_MINUS) || is_op(O_PLUS))) {
        Node *n = node(E_UN);
        n->op = adv()->id;
        n->a = expr_prec(14);
        if (n->op == O_MINUS && n->a->k == E_INT) { n->a->ival = -n->a->ival; return n->a; }
        if (n->op == O_MINUS && n->a->k == E_REAL) { n->a->rval = -n->a->rval; return n->a; }
        return n;
    }
    return primary();
}

static Node *expr_prec(int prec)
{
    Node *l = unary(prec);
    for (;;) {
        int op, p = binprec(tk(), &op);
        Node *n;
        if (!p || p < prec) return l;
        n = node(op == KWOP(K_IN) ? E_IN : E_BIN);
        adv();
        n->op = op;
        n->a = l;
        n->b = expr_prec(op == O_CARET ? p : p + 1);
        l = n;
    }
}

static Node *expr(void) { return expr_prec(1); }

/* ------------------------------------------------------------------ types */

static int is_times(Tok *t)
{
    return (t->kind == T_OP && t->id == O_STAR) || (t->kind == T_IDENT && (strcmp(t->text, "x") == 0 || strcmp(t->text, "X") == 0));
}

static TypeSpec *typespec(void)
{
    TypeSpec *ts = xcalloc(1, sizeof *ts);
    ts->file = tk()->file;
    ts->line = tk()->line;
    /* Zuse's  m × n × T  */
    while ((tk()->kind == T_INT || tk()->kind == T_IDENT) && is_times(tk_at(1))) {
        Node *d;
        if (ts->ndims == 4) { perr("at most four dimensions"); break; }
        if (tk()->kind == T_INT) { d = node(E_INT); d->ival = tk()->ival; }
        else { d = node(E_NAME); d->name = tk()->text; }
        adv(); adv();
        ts->dims[ts->ndims++] = d;
    }
    if (tk()->kind == T_KW) {
        switch (tk()->id) {
        case K_INTEGER: case K_REAL: case K_DOUBLE: case K_BOOLEAN: case K_STRING: case K_BIT:
            ts->base = tk()->id == K_DOUBLE ? K_REAL : tk()->id;
            adv();
            return ts;
        case K_BITS: case K_TBUF:
            ts->base = tk()->id;
            adv();
            if (expect_op(O_LP, "'('")) { ts->arg = expr(); expect_op(O_RP, "')'"); }
            return ts;
        }
    }
    if (tk()->kind == T_SWORD) { ts->base = K_BITS; ts->swidth = (int)adv()->ival; return ts; }
    if (tk()->kind == T_IDENT) {
        if (strcmp(tk()->text, "S0") == 0) { adv(); ts->base = K_BIT; return ts; }
        ts->name = adv()->text;
        return ts;
    }
    perr("expected a type, found %s", tokdesc(tk()));
    ts->base = K_INTEGER;
    return ts;
}

/* ------------------------------------------------------------------ declarations */

static Decl *new_decl(char *name)
{
    Decl *d = xcalloc(1, sizeof *d);
    d->name = name;
    d->file = tk()->file;
    d->line = tk()->line;
    return d;
}

/* name [(bounds) | ()] [AS type] [= init] */
static Decl *dim_item(TypeSpec *shared_ts)
{
    Decl *d = new_decl(expect_ident("a variable name"));
    if (accept_op(O_LP)) {
        if (accept_op(O_RP)) d->dyn = 1;
        else {
            for (;;) {
                VPUSH(d->bounds, expr());
                if (accept_op(O_COMMA)) continue;
                expect_op(O_RP, "')'");
                break;
            }
        }
    }
    if (shared_ts) d->ts = shared_ts;
    else if (accept_kw(K_AS)) d->ts = typespec();
    if (accept_op(O_EQ)) d->init = expr();
    return d;
}

static Node *parse_dim(void)
{
    Node *n = node(S_DIM);
    TypeSpec *ts = NULL;
    adv();
    if (accept_kw(K_SHARED)) n->flag = 1;
    if (accept_kw(K_AS)) ts = typespec();           /* DIM AS INTEGER a, b */
    for (;;) {
        VPUSH(n->decls, dim_item(ts));
        if (!accept_op(O_COMMA)) break;
    }
    return n;
}

/* [BYREF|BYVAL] name [() | (,)] AS type   (also V0 alias AS type in plans) */
static Decl *param(int plan)
{
    Decl *d;
    int byref = 0, byval = 0;
    if (accept_kw(K_BYREF)) byref = 1;
    else if (accept_kw(K_BYVAL)) byval = 1;
    d = new_decl(expect_ident("a parameter name"));
    d->byref = byref;
    d->byval = byval;
    if (plan && tk()->kind == T_IDENT) d->alias = adv()->text;
    if (accept_op(O_LP)) {
        int rank = 1;
        while (accept_op(O_COMMA)) rank++;
        expect_op(O_RP, "')'");
        d->dyn = rank;
    }
    if (tk()->kind == T_ANNOT) {
        /* Rojas linear form  V0[:8.0] */
        Node *a = node(E_ANNOT);
        a->s = adv()->text;
        d->init = a;
        return d;
    }
    if (expect_kw(K_AS)) d->ts = typespec();
    if (d->dyn && d->ts) d->ts->rank = d->dyn;
    return d;
}

static Node *block_until(int (*stop)(void));
static Node *statement(void);

static int stop_end_routine(void)
{
    return is_end_of(K_SUB, NULL) || is_end_of(K_FUNCTION, NULL) || is_end_of(K_PLAN, NULL) ||
           is_end_of(K_DESTRUCTOR, NULL);
}

static Routine *routine_header(int kind)
{
    Routine *r = xcalloc(1, sizeof *r);
    r->kind = kind;
    r->file = tk()->file;
    r->line = tk()->line;
    adv();
    /* methods may reuse keyword spellings (PushL, Pop, Delete): they are
       always reached through a '.', where no keyword can appear */
    if (in_type && tk()->kind == T_KW) r->name = adv()->text;
    else r->name = expect_ident("a routine name");
    if (accept_op(O_LP) && !accept_op(O_RP)) {
        for (;;) {
            VPUSH(r->params, param(kind == R_PLAN));
            if (accept_op(O_COMMA)) continue;
            expect_op(O_RP, "')'");
            break;
        }
    }
    if (kind == R_FUNC) {
        if (expect_kw(K_AS)) r->rets = typespec();
    } else if (kind == R_PLAN) {
        if (!accept_op(O_YIELDS)) perr("a PLAN needs its results after '=>' (for example => R0 AS INTEGER)");
        else if (accept_op(O_LP)) {
            for (;;) {
                VPUSH(r->results, param(1));
                if (accept_op(O_COMMA)) continue;
                expect_op(O_RP, "')'");
                break;
            }
        } else
            VPUSH(r->results, param(1));
    }
    return r;
}

static Routine *parse_routine(int kind)
{
    Routine *r = routine_header(kind);
    end_stmt();
    r->body = block_until(stop_end_routine);
    eat_end(kind == R_SUB ? K_SUB : kind == R_FUNC ? K_FUNCTION : K_PLAN, NULL);
    return r;
}

static int stop_end_type(void) { return is_end_of(K_TYPE, NULL); }

static void parse_type(void)
{
    Class *c = xcalloc(1, sizeof *c);
    c->file = tk()->file;
    c->line = tk()->line;
    adv();
    c->name = expect_ident("a type name");
    if (accept_kw(K_EXTENDS)) {
        c->parent_name = expect_ident("a base class");
        if (accept_op(O_LP)) { c->prio = expr(); expect_op(O_RP, "')'"); }
    }
    if (accept_kw(K_IMPLEMENTS)) {
        for (;;) {
            VPUSH(c->iface_names, expect_ident("an interface name"));
            if (!accept_op(O_COMMA)) break;
        }
    }
    end_stmt();
    in_type = 1;
    for (;;) {
        skip_nls();
        if (tk()->kind == T_EOF) { perr("TYPE %s is not closed with END TYPE", c->name); break; }
        if (stop_end_type()) { eat_end(K_TYPE, NULL); break; }
        if (is_kw(K_SUB) || is_kw(K_FUNCTION)) {
            Routine *r = parse_routine(is_kw(K_SUB) ? R_SUB : R_FUNC);
            r->owner = c;
            VPUSH(c->methods, r);
            continue;
        }
        if (is_kw(K_DECLARE)) {
            Routine *r;
            adv();
            if (!is_kw(K_SUB) && !is_kw(K_FUNCTION)) { perr("DECLARE needs SUB or FUNCTION"); skip_line(); continue; }
            r = routine_header(is_kw(K_SUB) ? R_SUB : R_FUNC);
            r->is_decl = 1;
            r->owner = c;
            VPUSH(c->methods, r);
            end_stmt();
            continue;
        }
        if (is_kw(K_DESTRUCTOR)) {
            Routine *r = xcalloc(1, sizeof *r);
            r->kind = R_DTOR;
            r->name = xstrdup("Destructor");
            r->file = tk()->file;
            r->line = tk()->line;
            r->owner = c;
            adv();
            end_stmt();
            r->body = block_until(stop_end_routine);
            eat_end(K_DESTRUCTOR, NULL);
            if (c->dtor) error_at(r->file, r->line, "TYPE %s already has a DESTRUCTOR", c->name);
            c->dtor = r;
            continue;
        }
        if (is_kw(K_DIM)) adv();                  /* allow DIM in front of a field */
        {
            /* field list:  iX, iY AS INTEGER   or   AS INTEGER iX, iY */
            TypeSpec *ts = NULL;
            DeclVec ds = {0, 0, 0};
            int i;
            if (accept_kw(K_AS)) ts = typespec();
            for (;;) {
                Decl *d = new_decl(expect_ident("a field name"));
                if (accept_op(O_LP)) {
                    for (;;) {
                        VPUSH(d->bounds, expr());
                        if (accept_op(O_COMMA)) continue;
                        expect_op(O_RP, "')'");
                        break;
                    }
                }
                VPUSH(ds, d);
                if (!accept_op(O_COMMA)) break;
            }
            if (!ts) { if (expect_kw(K_AS)) ts = typespec(); }
            for (i = 0; i < ds.n; i++) { ds.v[i]->ts = ts; VPUSH(c->field_decls, ds.v[i]); }
            end_stmt();
        }
    }
    in_type = 0;
    c->kind = 0;
    VPUSH(prog->classes, c);
}

static void parse_enum(void)
{
    Class *c = xcalloc(1, sizeof *c);
    c->kind = 'E';
    c->file = tk()->file;
    c->line = tk()->line;
    adv();
    c->name = expect_ident("an enum name");
    end_stmt();
    for (;;) {
        skip_nls();
        if (tk()->kind == T_EOF) { perr("ENUM %s is not closed with END ENUM", c->name); break; }
        if (is_end_of(K_ENUM, NULL)) { eat_end(K_ENUM, NULL); break; }
        for (;;) {
            Node *it = node(E_NAME);
            it->name = expect_ident("an enum member");
            if (accept_op(O_EQ)) it->a = expr();
            VPUSH(c->enum_items, it);
            if (!accept_op(O_COMMA)) break;
        }
        end_stmt();
    }
    VPUSH(prog->classes, c);
}

/* ------------------------------------------------------------------ statements */

static Node *block_until(int (*stop)(void))
{
    Node *b = node(S_BLOCK);
    for (;;) {
        Node *s;
        skip_nls();
        if (tk()->kind == T_EOF) return b;
        if (stop()) return b;
        s = statement();
        if (s) VPUSH(b->list, s);
    }
}

static int stop_if(void) { return is_kw(K_ELSEIF) || is_kw(K_ELSE) || is_end_of(K_IF, NULL); }
static int stop_select(void) { return is_kw(K_CASE) || is_end_of(K_SELECT, NULL); }
static int stop_next(void) { return is_kw(K_NEXT); }
static int stop_wend(void) { return is_kw(K_WEND) || is_end_of(K_WHILE, NULL); }
static int stop_loop(void) { return is_kw(K_LOOP); }
static int stop_until(void) { return is_kw(K_UNTIL); }
static int stop_endw(void) { return is_end_of(0, "W"); }
static int stop_trap(void) { return is_end_of(K_TRAP, NULL) || is_end_of(K_TRAPD, NULL); }

/* statements allowed on the rest of a line: after THEN, ELSE and -> */
static Node *line_stmts(void)
{
    Node *b = node(S_BLOCK);
    for (;;) {
        Node *s;
        if (tk()->kind == T_NL || tk()->kind == T_EOF || is_kw(K_ELSE)) break;
        s = statement();
        if (s) VPUSH(b->list, s);
        if (P > 0 && T->v[P - 1].kind == T_NL) break;     /* the statement ended the line */
    }
    return b;
}

static Node *parse_if(void)
{
    Node *n = node(S_IF);
    adv();
    VPUSH(n->list, expr());
    expect_kw(K_THEN);
    if (!at_eos() || is_op(O_COLON)) {
        /* single-line IF */
        if (is_op(O_COLON)) adv();
        VPUSH(n->list2, line_stmts());
        /* an ELSE on a later line belongs to an IF block around this one */
        if (!(P > 0 && T->v[P - 1].kind == T_NL) && accept_kw(K_ELSE)) n->c = line_stmts();
        if (tk()->kind == T_NL && !(P > 0 && T->v[P - 1].kind == T_NL)) adv();
        return n;
    }
    end_stmt();
    VPUSH(n->list2, block_until(stop_if));
    for (;;) {
        if (accept_kw(K_ELSEIF)) {
            VPUSH(n->list, expr());
            expect_kw(K_THEN);
            end_stmt();
            VPUSH(n->list2, block_until(stop_if));
            continue;
        }
        if (accept_kw(K_ELSE)) {
            if (is_kw(K_IF)) { perr("write ELSEIF, not ELSE IF"); }
            end_stmt();
            n->c = block_until(stop_if);
        }
        break;
    }
    eat_end(K_IF, NULL);
    return n;
}

static Node *parse_select(void)
{
    Node *n = node(S_SELECT);
    adv();
    expect_kw(K_CASE);
    n->a = expr();
    end_stmt();
    skip_nls();
    while (accept_kw(K_CASE)) {
        Node *c = node(S_BLOCK);
        if (accept_kw(K_ELSE)) c->flag = 1;
        else {
            for (;;) {
                Node *it;
                if (accept_kw(K_IS)) {
                    int op;
                    it = node(E_UN);
                    if (!binprec(tk(), &op) || binprec(tk(), &op) != 6) perr("CASE IS needs a comparison operator");
                    it->op = adv()->id;
                    it->a = expr();
                    it->flag = 1;
                } else {
                    Node *lo = expr();
                    if (accept_kw(K_TO)) {
                        it = node(E_BIN);
                        it->op = KWOP(K_TO);
                        it->a = lo;
                        it->b = expr();
                    } else it = lo;
                }
                VPUSH(c->list2, it);
                if (!accept_op(O_COMMA)) break;
            }
        }
        end_stmt();
        c->a = block_until(stop_select);
        VPUSH(n->list, c);
    }
    eat_end(K_SELECT, NULL);
    return n;
}

static int w_kind(Tok *t)
{
    if (t->kind != T_IDENT) return -2;
    if (strcmp(t->text, "W") == 0) return -1;
    if (t->text[0] == 'W' && t->text[1] >= '0' && t->text[1] <= '5' && t->text[2] == 0) return t->text[1] - '0';
    return -2;
}

static Node *parse_w(void)
{
    Node *n = node(S_W);
    n->op = w_kind(tk());
    adv();
    if (accept_op(O_LP)) arglist(&n->list);
    if (accept_op(O_YIELDS)) n->name = expect_ident("a counter name");
    end_stmt();
    n->b = block_until(stop_endw);
    if (stop_endw()) { adv(); adv(); end_stmt(); }
    else perr("W loop is not closed with END W");
    return n;
}

static int exit_kind(void)
{
    if (is_kw(K_FOR) || is_kw(K_DO) || is_kw(K_WHILE) || is_kw(K_REPEAT) ||
        is_kw(K_SUB) || is_kw(K_FUNCTION) || is_kw(K_PLAN)) return adv()->id;
    if (is_ident("W")) { adv(); return 'W'; }
    return 0;
}

static Node *simple_or_expr_stmt(void);

static Node *statement(void)
{
    Tok *t = tk();
    Node *n;
    int wk;

    if (t->kind == T_KW) {
        switch (t->id) {
        case K_DIM: n = parse_dim(); end_stmt(); return n;
        case K_REDIM:
            n = node(S_REDIM);
            adv();
            if (accept_kw(K_PRESERVE)) n->flag = 1;
            n->name = expect_ident("an array name");
            if (expect_op(O_LP, "'('")) arglist(&n->list);
            if (accept_kw(K_AS)) n->ts = typespec();
            end_stmt();
            return n;
        case K_CONST: case K_LIT:
            n = node(S_CONST);
            n->flag = t->id == K_LIT;
            adv();
            for (;;) {
                Decl *d = new_decl(expect_ident("a constant name"));
                if (accept_kw(K_AS)) d->ts = typespec();
                if (expect_op(O_EQ, "'='")) d->init = expr();
                VPUSH(n->decls, d);
                if (!accept_op(O_COMMA)) break;
            }
            end_stmt();
            return n;
        case K_LET:
            adv();
            n = simple_or_expr_stmt();
            if (n && n->k != S_ASSIGN) error_at(n->file, n->line, "LET must be followed by an assignment");
            return n;
        case K_IF: return parse_if();
        case K_SELECT: return parse_select();
        case K_FOR:
            n = node(S_FOR);
            adv();
            n->name = expect_ident("a loop variable");
            expect_op(O_EQ, "'='");
            n->a = expr();
            expect_kw(K_TO);
            n->b = expr();
            if (accept_kw(K_STEP)) n->c = expr();
            end_stmt();
            n->d = block_until(stop_next);
            if (expect_kw(K_NEXT)) {
                if (tk()->kind == T_IDENT && n->name && strcmp(tk()->text, n->name) != 0)
                    perr("NEXT %s does not match FOR %s", tk()->text, n->name);
                if (tk()->kind == T_IDENT) adv();
                end_stmt();
            }
            return n;
        case K_WHILE:
            n = node(S_WHILE);
            adv();
            n->a = expr();
            end_stmt();
            n->b = block_until(stop_wend);
            if (accept_kw(K_WEND)) end_stmt();
            else eat_end(K_WHILE, NULL);
            return n;
        case K_DO:
            n = node(S_DO);
            adv();
            if (accept_kw(K_WHILE)) { n->flag = 1; n->a = expr(); }
            else if (accept_kw(K_UNTIL)) { n->flag = 2; n->a = expr(); }
            end_stmt();
            n->c = block_until(stop_loop);
            if (expect_kw(K_LOOP)) {
                if (accept_kw(K_WHILE)) { n->flag2 = 1; n->b = expr(); }
                else if (accept_kw(K_UNTIL)) { n->flag2 = 2; n->b = expr(); }
                end_stmt();
            }
            if (n->flag && n->flag2) error_at(n->file, n->line, "a DO loop can test at the top or at the bottom, not both");
            return n;
        case K_REPEAT:
            n = node(S_REPEAT);
            adv();
            end_stmt();
            n->b = block_until(stop_until);
            if (expect_kw(K_UNTIL)) { n->a = expr(); end_stmt(); }
            return n;
        case K_FIN:
            n = node(S_FIN);
            adv();
            n->ival = 1;
            if (tk()->kind == T_INT) n->ival = adv()->ival;
            end_stmt();
            return n;
        case K_EXIT: case K_CONTINUE:
            n = node(t->id == K_EXIT ? S_EXIT : S_CONTINUE);
            adv();
            n->op = exit_kind();
            if (n->k == S_EXIT && !n->op) perr("EXIT needs FOR, DO, WHILE, REPEAT, W, SUB, FUNCTION or PLAN");
            end_stmt();
            return n;
        case K_PRINT:
            adv();
            goto print;
        case K_INPUT:
            n = node(S_INPUT);
            adv();
            if (tk()->kind == T_STR) {
                Node *s = node(E_STR);
                s->s = tk()->s;
                s->slen = tk()->slen;
                adv();
                n->a = s;
                if (accept_op(O_SEMI)) n->flag = 1;
                else expect_op(O_COMMA, "';' or ',' after the prompt");
            } else n->flag = 1;
            for (;;) {
                VPUSH(n->list, expr());
                if (!accept_op(O_COMMA)) break;
            }
            end_stmt();
            return n;
        case K_RETURN:
            n = node(S_RETURN);
            adv();
            if (!at_eos() && !is_kw(K_ELSE)) n->a = expr();
            end_stmt();
            return n;
        case K_LEAVE: case K_LEAVEIFERROR:
            n = node(t->id == K_LEAVE ? S_LEAVE : S_LEAVEIFERR);
            adv();
            n->a = expr();
            end_stmt();
            return n;
        case K_TRAP: case K_TRAPD:
            n = node(S_TRAP);
            n->flag = t->id == K_TRAPD;
            adv();
            n->name = expect_ident("an error variable");
            end_stmt();
            n->b = block_until(stop_trap);
            if (stop_trap()) { adv(); adv(); end_stmt(); }
            else perr("TRAP is not closed with END TRAP");
            return n;
        case K_PUSHL:
            n = node(S_PUSHL);
            adv();
            if (is_ident_ci("FILE") && !is_op_at(1, O_LP)) { adv(); n->op = 1; }
            else if (is_ident_ci("MEMBLOCK") && !is_op_at(1, O_LP)) { adv(); n->op = 2; }
            n->a = expr();
            end_stmt();
            return n;
        case K_POP: case K_POPANDDESTROY:
            n = node(S_POP);
            n->flag = t->id == K_POPANDDESTROY;
            adv();
            if (!at_eos() && !is_kw(K_ELSE)) n->a = expr();
            end_stmt();
            return n;
        case K_PANIC:
            n = node(S_PANIC);
            adv();
            n->a = expr();
            expect_op(O_COMMA, "',' between category and reason");
            n->b = expr();
            end_stmt();
            return n;
        case K_ASSERT:
            n = node(S_ASSERT);
            adv();
            n->a = expr();
            if (accept_op(O_COMMA)) { n->b = expr(); expect_op(O_COMMA, "','"); n->c = expr(); }
            end_stmt();
            return n;
        case K_DELETE:
            n = node(S_DELETE);
            adv();
            n->a = expr();
            end_stmt();
            return n;
        case K_END:
            {
                Tok *nx = tk_at(1);
                if (nx->kind == T_KW || (nx->kind == T_IDENT && (ieq(nx->text, "W") || ieq(nx->text, "ZUSE")))) {
                    perr("END %s without a matching opening statement", nx->text);
                    adv(); adv();
                    end_stmt();
                    return NULL;
                }
            }
            n = node(S_END);
            adv();
            if (!at_eos() && !is_kw(K_ELSE)) n->a = expr();
            end_stmt();
            return n;
        case K_SUB: case K_FUNCTION: case K_PLAN:
            perr("%s inside another routine or block; routines are declared at the top level", t->text);
            skip_line();
            return NULL;
        case K_TYPE: case K_ENUM:
            perr("%s must be declared at the top level", t->text);
            skip_line();
            return NULL;
        case K_DECLARE:
            /* forward declarations are accepted and ignored: kbc resolves names in any order */
            skip_line();
            return NULL;
        case K_NEXT: case K_WEND: case K_LOOP: case K_UNTIL: case K_ELSE: case K_ELSEIF: case K_CASE:
        case K_ENDIF: case K_ENDWHILE: case K_ENDFUNCTION: case K_ENDSUB: case K_ENDTYPE:
            perr("%s without a matching opening statement", t->text);
            adv();
            skip_line();
            return NULL;
        }
    }
    if (t->kind == T_OP && t->id == O_QUEST) { adv(); goto print; }
    if (t->kind == T_CMD) {
        const Cmd *c = &kb_cmds[t->id];
        if (c->kind == C_STMT) {
            n = node(S_CMD);
            n->cmd = t->id;
            n->name = t->text;
            adv();
            if (!at_eos() && !is_kw(K_ELSE)) {
                for (;;) {
                    VPUSH(n->list, expr());
                    if (!accept_op(O_COMMA)) break;
                }
            }
            end_stmt();
            return n;
        }
    }
    /* W, W0 .. W5 open a loop when they start a statement and are followed
       by '(' or the end of the statement; otherwise they are ordinary names */
    wk = w_kind(t);
    if (wk >= -1 && (is_op_at(1, O_LP) || tk_at(1)->kind == T_NL || tk_at(1)->kind == T_EOF || is_op_at(1, O_COLON)))
        return parse_w();
    return simple_or_expr_stmt();

print:
    n = node(S_PRINT);
    while (!at_eos() && !is_kw(K_ELSE)) {
        if (is_op(O_SEMI) || is_op(O_COMMA)) {
            Node *sep = node(S_NOP);
            sep->op = adv()->id;
            VPUSH(n->list, sep);
            continue;
        }
        VPUSH(n->list, expr());
    }
    end_stmt();
    return n;
}

/* assignment, rightward assignment, guarded statement or call */
static Node *simple_or_expr_stmt(void)
{
    int save = P;
    Node *n, *e;
    Tok *t = tk();
    if (t->kind == T_IDENT || (t->kind == T_KW && t->id == K_THIS)) {
        Node *lv = primary();
        if (is_op(O_EQ) || is_op(O_PLUSEQ) || is_op(O_MINUSEQ) || is_op(O_STAREQ) ||
            is_op(O_SLASHEQ) || is_op(O_BSLASHEQ) || is_op(O_AMPEQ)) {
            int op = adv()->id;
            Node *rhs = expr();
            if (!is_op(O_GUARD) && !is_op(O_YIELDS)) {
                n = node(S_ASSIGN);
                n->line = lv->line;
                n->a = lv;
                n->b = rhs;
                n->op = op;
                end_stmt();
                return n;
            }
        }
        P = save;
    }
    e = expr();
    if (accept_op(O_GUARD)) {
        n = node(S_GUARD);
        n->line = e->line;
        n->a = e;
        n->b = statement();
        return n;
    }
    if (accept_op(O_YIELDS)) {
        n = node(S_YIELD);
        n->line = e->line;
        n->a = e;
        if (accept_op(O_LP)) {
            for (;;) {
                VPUSH(n->list, expr());
                if (accept_op(O_COMMA)) continue;
                expect_op(O_RP, "')'");
                break;
            }
            n->flag = 1;
        } else
            VPUSH(n->list, expr());
        end_stmt();
        return n;
    }
    if (e->k == E_CALL || e->k == E_NAME || e->k == E_FIELD || e->k == E_BASE) {
        n = node(S_CALL);
        n->line = e->line;
        if (e->k != E_CALL) {
            /* paren-less call:  Foo 1, 2  */
            Node *c = node(E_CALL);
            c->line = e->line;
            c->a = e;
            if (!at_eos() && !is_kw(K_ELSE)) {
                for (;;) {
                    VPUSH(c->list, expr());
                    if (!accept_op(O_COMMA)) break;
                }
            }
            e = c;
        }
        n->a = e;
        end_stmt();
        return n;
    }
    error_at(e->file, e->line, "this expression is not a statement (assign it with = or =>, or test it with ->)");
    skip_line();
    if (tk()->kind == T_NL) adv();
    return NULL;
}

/* ------------------------------------------------------------------ program */

Program *parse_program(TokVec *toks)
{
    T = toks;
    P = 0;
    prog = xcalloc(1, sizeof *prog);
    for (;;) {
        Node *s;
        skip_nls();
        if (tk()->kind == T_EOF) break;
        if (is_kw(K_SUB) || is_kw(K_FUNCTION) || is_kw(K_PLAN)) {
            Routine *r = parse_routine(is_kw(K_SUB) ? R_SUB : is_kw(K_FUNCTION) ? R_FUNC : R_PLAN);
            VPUSH(prog->routines, r);
            continue;
        }
        if (is_kw(K_TYPE)) { parse_type(); continue; }
        if (is_kw(K_ENUM)) { parse_enum(); continue; }
        if (is_kw(K_DECLARE)) { skip_line(); continue; }
        s = statement();
        if (s) VPUSH(prog->top, s);
    }
    return prog;
}
