/*
 * lex.c - source files to tokens.
 *
 * Work happens line by line: preprocessor directives (#INCLUDE, #DEFINE,
 * #IFDEF), two-dimensional ZUSE blocks, then the tokenizer.  A final pass
 * merges multi-word command names into single T_CMD tokens.
 */
#include "kb.h"
#include <ctype.h>

typedef struct {
    TokVec *out;
    LexOpts *o;
    VEC(char *) defs;
    VEC(char *) once;
    int in_comment;
    int depth;
} Lex;

/* ------------------------------------------------------------------ files */

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) { fclose(f); return NULL; }
    buf = xmalloc((size_t)n + 1);
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(buf); return NULL; }
    fclose(f);
    buf[n] = 0;
    *len = (size_t)n;
    return buf;
}

typedef struct { char **v; int n; } Lines;

static Lines split_lines(char *text)
{
    Lines L = {0, 0};
    int cap = 0;
    char *p = text;
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3;
    for (;;) {
        char *e = p;
        while (*e && *e != '\n') e++;
        if (L.n == cap) { cap = cap ? cap * 2 : 128; L.v = xrealloc(L.v, sizeof(char *) * (size_t)cap); }
        {
            size_t len = (size_t)(e - p);
            if (len && p[len - 1] == '\r') len--;
            L.v[L.n++] = xstrndup(p, len);
        }
        if (!*e) break;
        p = e + 1;
    }
    return L;
}

static char *dir_of(const char *path)
{
    const char *s = strrchr(path, '/');
    const char *b = strrchr(path, '\\');
    if (b && (!s || b > s)) s = b;
    if (!s) return xstrdup("");
    return xstrndup(path, (size_t)(s - path + 1));
}

/* ------------------------------------------------------------------ unicode operator aliases */

typedef struct { const char *utf8; int kind; int id; const char *ident; } UAlias;
static const UAlias ualias[] = {
    { "\xE2\x87\x92", T_OP, O_YIELDS, 0 },   /* ⇒ */
    { "\xE2\x86\x92", T_OP, O_GUARD, 0 },    /* → */
    { "\xC3\x97",     T_OP, O_STAR, 0 },     /* × */
    { "\xC2\xB7",     T_OP, O_STAR, 0 },     /* · */
    { "\xE2\x89\xA0", T_OP, O_NE, 0 },       /* ≠ */
    { "\xE2\x89\xA4", T_OP, O_LE, 0 },       /* ≤ */
    { "\xE2\x89\xA5", T_OP, O_GE, 0 },       /* ≥ */
    { "\xC2\xAC",     T_KW, K_NOT, 0 },      /* ¬ */
    { "\xE2\x88\xA7", T_KW, K_AND, 0 },      /* ∧ */
    { "\xE2\x88\xA8", T_KW, K_OR, 0 },       /* ∨ */
    { "\xE2\x88\x88", T_KW, K_IN, 0 },       /* ∈ */
    { "\xE2\x88\x80", T_IDENT, 0, "ALL" },   /* ∀ */
    { "\xE2\x88\x83", T_IDENT, 0, "ANY" },   /* ∃ */
    { "\xC2\xB5",     T_IDENT, 0, "MU" },    /* µ micro sign */
    { "\xCE\xBC",     T_IDENT, 0, "MU" },    /* μ greek mu */
};

static const UAlias *match_alias(const char *p)
{
    size_t i;
    for (i = 0; i < sizeof ualias / sizeof ualias[0]; i++) {
        size_t n = strlen(ualias[i].utf8);
        if (strncmp(p, ualias[i].utf8, n) == 0) return &ualias[i];
    }
    return NULL;
}

static int alias_len(const UAlias *a) { return (int)strlen(a->utf8); }

/* ------------------------------------------------------------------ keywords */

static int keyword(const char *s, size_t n)
{
    int k;
    char buf[32];
    if (n >= sizeof buf) return 0;
    memcpy(buf, s, n);
    buf[n] = 0;
    for (k = 1; k < K__COUNT; k++) if (ieq(buf, kw_name(k))) return k;
    if (ieq(buf, "DOUBLE")) return K_DOUBLE;
    return 0;
}

/* ------------------------------------------------------------------ tokenizer */

static void emit(Lex *L, Tok t) { VPUSH(*L->out, t); }

static Tok mk(int kind, int file, int line, int spaced)
{
    Tok t;
    memset(&t, 0, sizeof t);
    t.kind = kind;
    t.file = file;
    t.line = line;
    t.spaced = spaced;
    return t;
}

static int is_id_start(unsigned char c) { return isalpha(c) || c == '_' || c >= 0x80; }
static int is_id_char(unsigned char c)  { return isalnum(c) || c == '_' || c >= 0x80; }

static int prev_ends_operand(Lex *L)
{
    Tok *t;
    if (!L->out->n) return 0;
    t = &L->out->v[L->out->n - 1];
    if (t->kind == T_IDENT || t->kind == T_ANNOT || t->kind == T_INT) return 1;
    if (t->kind == T_OP && (t->id == O_RP || t->id == O_RBRACE)) return 1;
    if (t->kind == T_KW && t->id == K_THIS) return 1;
    return 0;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = toupper(c);
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Tokenizes one line. Returns 1 when the line ends with a continuation '_'. */
static int lex_line(Lex *L, const char *p, int file, int line)
{
    int spaced = 1;
    while (*p) {
        const char *s = p;
        unsigned char c = (unsigned char)*p;
        const UAlias *ua;
        Tok t;

        if (L->in_comment) {
            const char *e = strstr(p, "'/");
            if (!e) return 0;
            p = e + 2;
            L->in_comment = 0;
            spaced = 1;
            continue;
        }
        if (c == ' ' || c == '\t') { p++; spaced = 1; continue; }
        if (c == '\'') return 0;
        if (c == '/' && p[1] == '\'') { L->in_comment = 1; p += 2; continue; }
        if (c == '_' && !is_id_char((unsigned char)p[1])) {
            const char *q = p + 1;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == 0 || *q == '\'') return 1;          /* line continuation */
        }

        if ((ua = match_alias(p)) != NULL) {
            t = mk(ua->kind, file, line, spaced);
            t.id = ua->id;
            t.text = xstrdup(ua->ident ? ua->ident : ua->utf8);
            emit(L, t);
            p += alias_len(ua);
            spaced = 0;
            continue;
        }

        /* identifiers and keywords */
        if (is_id_start(c)) {
            size_t n;
            int kw;
            while (*p && is_id_char((unsigned char)*p) && !match_alias(p)) p++;
            n = (size_t)(p - s);
            /* S1.n - Zuse's n-bit structure, a reserved spelling */
            if (n == 2 && s[0] == 'S' && s[1] == '1' && p[0] == '.' && isdigit((unsigned char)p[1])) {
                kint w = 0;
                p++;
                while (isdigit((unsigned char)*p)) w = w * 10 + (*p++ - '0');
                t = mk(T_SWORD, file, line, spaced);
                t.ival = w;
                t.text = fmt("S1.%lld", (long long)w);
                emit(L, t);
                spaced = 0;
                continue;
            }
            if (*p == '$' || *p == '#' || *p == '%') p++;
            n = (size_t)(p - s);
            /* iCount, aName, iN, aS: a lower-case letter followed by a capital is
               a member or argument prefix, never a keyword */
            if (n >= 2 && islower((unsigned char)s[0]) && isupper((unsigned char)s[1])) kw = 0;
            else kw = (s[n - 1] == '$' || s[n - 1] == '#' || s[n - 1] == '%') ? 0 : keyword(s, n);
            if (kw == 0 && n == 3 && ieq(xstrndup(s, n), "REM")) return 0;
            t = mk(kw ? T_KW : T_IDENT, file, line, spaced);
            t.id = kw;
            t.text = xstrndup(s, n);
            emit(L, t);
            spaced = 0;
            continue;
        }

        /* numbers */
        if (isdigit(c) || (c == '.' && isdigit((unsigned char)p[1]) && !prev_ends_operand(L))) {
            int isreal = 0;
            /* after a '.', digits are a component number: p.0.1 */
            int comp = L->out->n && L->out->v[L->out->n - 1].kind == T_OP && L->out->v[L->out->n - 1].id == O_DOT;
            while (isdigit((unsigned char)*p)) p++;
            if (comp) ;
            else if (*p == '.' && isdigit((unsigned char)p[1])) { isreal = 1; p++; while (isdigit((unsigned char)*p)) p++; }
            else if (*p == '.' && !isalpha((unsigned char)p[1]) && p[1] != '.') { isreal = 1; p++; }
            if (!comp && (*p == 'e' || *p == 'E') && (isdigit((unsigned char)p[1]) ||
                ((p[1] == '+' || p[1] == '-') && isdigit((unsigned char)p[2])))) {
                isreal = 1;
                p += 2;
                while (isdigit((unsigned char)*p)) p++;
            }
            if (isreal) {
                t = mk(T_REAL, file, line, spaced);
                t.rval = strtod(xstrndup(s, (size_t)(p - s)), NULL);
            } else {
                unsigned long long v = 0;
                const char *q;
                int over = 0;
                for (q = s; q < p; q++) {
                    if (v > (UINT64_MAX - 9) / 10) over = 1;
                    v = v * 10 + (unsigned)(*q - '0');
                }
                if (over || v > (unsigned long long)INT64_MAX + 1)
                    error_at(file, line, "integer literal %.*s is too large", (int)(p - s), s);
                t = mk(T_INT, file, line, spaced);
                t.ival = (kint)v;
            }
            t.text = xstrndup(s, (size_t)(p - s));
            emit(L, t);
            spaced = 0;
            continue;
        }

        /* &H &O &B and Zuse's &Z with L for one and 0 for zero */
        if (c == '&' && strchr("HhOoBbZz", p[1]) && p[1]) {
            int base = 0, digits = 0;
            unsigned long long v = 0;
            char kch = (char)toupper((unsigned char)p[1]);
            int ok = 1;
            p += 2;
            for (;;) {
                int d = -1;
                if (kch == 'H') d = hexval((unsigned char)*p);
                else if (kch == 'O') d = (*p >= '0' && *p <= '7') ? *p - '0' : -1;
                else if (kch == 'B') d = (*p == '0' || *p == '1') ? *p - '0' : -1;
                else d = *p == '0' ? 0 : (*p == 'L' ? 1 : -1);
                if (d < 0) break;
                base = kch == 'H' ? 16 : kch == 'O' ? 8 : 2;
                if (v > (UINT64_MAX >> (base == 16 ? 4 : base == 8 ? 3 : 1))) ok = 0;
                v = v * (unsigned)base + (unsigned)d;
                digits++;
                p++;
            }
            if (!digits) {
                p = s + 1;                                  /* just '&' */
                t = mk(T_OP, file, line, spaced);
                t.id = O_AMP;
                t.text = xstrdup("&");
                emit(L, t);
                spaced = 0;
                continue;
            }
            if (!ok) error_at(file, line, "literal %.*s does not fit in 64 bits", (int)(p - s), s);
            t = mk(T_INT, file, line, spaced);
            t.ival = (kint)v;
            t.text = xstrndup(s, (size_t)(p - s));
            emit(L, t);
            spaced = 0;
            continue;
        }

        /* strings: "plain", !"escaped", $"plain" */
        if (c == '"' || ((c == '!' || c == '$') && p[1] == '"')) {
            int esc = c == '!';
            Buf b = {0, 0, 0};
            if (c != '"') p++;
            p++;
            for (;;) {
                if (!*p) { error_at(file, line, "string literal is not closed"); break; }
                if (*p == '"') {
                    if (p[1] == '"') { bputn(&b, "\"", 1); p += 2; continue; }
                    p++;
                    break;
                }
                if (esc && *p == '\\' && p[1]) {
                    char ch = 0;
                    p++;
                    switch (*p) {
                    case 'n': ch = '\n'; break;  case 'r': ch = '\r'; break;
                    case 't': ch = '\t'; break;  case 'a': ch = '\a'; break;
                    case 'b': ch = '\b'; break;  case 'f': ch = '\f'; break;
                    case 'v': ch = '\v'; break;  case 'e': ch = 27; break;
                    case '0': ch = 0; break;
                    case '\\': ch = '\\'; break; case '"': ch = '"'; break;
                    case '\'': ch = '\''; break;
                    case 'x': {
                        int h1 = hexval((unsigned char)p[1]), h2 = h1 >= 0 ? hexval((unsigned char)p[2]) : -1;
                        if (h1 < 0 || h2 < 0) error_at(file, line, "\\x needs two hex digits");
                        else { ch = (char)(h1 * 16 + h2); p += 2; }
                        break;
                    }
                    default: error_at(file, line, "unknown escape \\%c", *p); break;
                    }
                    bputn(&b, &ch, 1);
                    p++;
                    continue;
                }
                bputn(&b, p, 1);
                p++;
            }
            t = mk(T_STR, file, line, spaced);
            t.s = b.s ? b.s : xstrdup("");
            t.slen = (int)b.n;
            t.text = xstrdup("\"...\"");
            emit(L, t);
            spaced = 0;
            continue;
        }

        /* Rojas-style linear type annotation  name[:8.0] */
        if (c == '[' && p[1] == ':') {
            const char *e = strchr(p, ']');
            if (!e) { error_at(file, line, "annotation [: is not closed with ]"); return 0; }
            t = mk(T_ANNOT, file, line, spaced);
            t.text = xstrndup(p + 2, (size_t)(e - p - 2));
            emit(L, t);
            p = e + 1;
            spaced = 0;
            continue;
        }

        /* operators */
        t = mk(T_OP, file, line, spaced);
        p++;
        switch (c) {
        case '(': t.id = O_LP; break;
        case ')': t.id = O_RP; break;
        case ',': t.id = O_COMMA; break;
        case ':': t.id = O_COLON; break;
        case ';': t.id = O_SEMI; break;
        case '{': t.id = O_LBRACE; break;
        case '}': t.id = O_RBRACE; break;
        case '^': t.id = O_CARET; break;
        case '?': t.id = O_QUEST; break;
        case '@': t.id = O_AT; break;
        case '=': if (*p == '>') { p++; t.id = O_YIELDS; } else t.id = O_EQ; break;
        case '<': if (*p == '>') { p++; t.id = O_NE; } else if (*p == '=') { p++; t.id = O_LE; } else t.id = O_LT; break;
        case '>': if (*p == '=') { p++; t.id = O_GE; } else t.id = O_GT; break;
        case '+': if (*p == '=') { p++; t.id = O_PLUSEQ; } else t.id = O_PLUS; break;
        case '-': if (*p == '>') { p++; t.id = O_GUARD; } else if (*p == '=') { p++; t.id = O_MINUSEQ; } else t.id = O_MINUS; break;
        case '*': if (*p == '=') { p++; t.id = O_STAREQ; } else t.id = O_STAR; break;
        case '/': if (*p == '=') { p++; t.id = O_SLASHEQ; } else t.id = O_SLASH; break;
        case '\\': if (*p == '=') { p++; t.id = O_BSLASHEQ; } else t.id = O_BSLASH; break;
        case '&': if (*p == '=') { p++; t.id = O_AMPEQ; } else t.id = O_AMP; break;
        case '.': if (*p == '.') { p++; t.id = O_DOTDOT; } else t.id = O_DOT; break;
        default:
            error_at(file, line, "unexpected character '%c'", c);
            continue;
        }
        t.text = xstrndup(s, (size_t)(p - s));
        emit(L, t);
        spaced = 0;
    }
    return 0;
}

/* ------------------------------------------------------------------ ZUSE blocks */

typedef struct { int start, end; char *text; } Cell;   /* columns in code points */
typedef VEC(Cell) Cells;

static int cp_len(unsigned char c) { return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }

/* Splits a row into cells of non-space runs, with code point columns. */
static Cells row_cells(const char *s, int base_col, int words)
{
    Cells cs = {0, 0, 0};
    int col = base_col;
    const char *p = s;
    while (*p) {
        if (*p == ' ') { p++; col++; continue; }
        {
            const char *st = p;
            int c0 = col;
            Cell c;
            if (words && (isalnum((unsigned char)*p) || *p == '_')) {
                while (*p && (isalnum((unsigned char)*p) || *p == '_' || *p == '$' || *p == '#' || *p == '%')) { p++; col++; }
            } else if (words) {
                p += cp_len((unsigned char)*p);
                col++;
            } else {
                while (*p && *p != ' ') { p += cp_len((unsigned char)*p); col++; }
            }
            c.start = c0;
            c.end = col;
            c.text = xstrndup(st, (size_t)(p - st));
            VPUSH(cs, c);
        }
    }
    return cs;
}

static Cell *cell_at(Cells *cs, int col)
{
    int i;
    for (i = 0; i < cs->n; i++) if (cs->v[i].start <= col && col < cs->v[i].end) return &cs->v[i];
    return NULL;
}

/* "1.n" -> BITS(n), "0" -> BIT, "m×1.n" or "mx1.n" -> array, letters i r b s pass through */
static char *srow_to_annot(const char *s)
{
    const char *x = strstr(s, "\xC3\x97");
    char pre[32] = "";
    if (x || strchr(s, 'x')) {
        const char *sep = x ? x : strchr(s, 'x');
        size_t n = (size_t)(sep - s);
        if (n >= sizeof pre - 2) n = sizeof pre - 3;
        memcpy(pre, s, n);
        pre[n] = 0;
        strcat(pre, "x");
        s = sep + (x ? 2 : 1);
    }
    if (strncmp(s, "1.", 2) == 0) return fmt("[:%s%s.0]", pre, s + 2);
    return fmt("[:%s%s]", pre, s);
}

typedef struct { char *label; char *body; int col; int line; } Row;

static char *zuse_convert(Row *expr, Row *vr, Row *kr, Row *sr, int file)
{
    Cells ew = row_cells(expr->body, expr->col, 1);
    Cells vc = {0}, kc = {0}, sc = {0};
    Buf out = {0, 0, 0};
    int i, col = expr->col;
    if (vr) vc = row_cells(vr->body, vr->col, 0);
    if (kr) kc = row_cells(kr->body, kr->col, 0);
    if (sr) sc = row_cells(sr->body, sr->col, 0);
    for (i = 0; i < ew.n; i++) {
        Cell *w = &ew.v[i];
        while (col < w->start) { bput(&out, " "); col++; }
        if (strlen(w->text) == 1 && strchr("VZR", w->text[0])) {
            Cell *v = vr ? cell_at(&vc, w->start) : NULL, *k, *s;
            if (!v) {
                error_at(file, expr->line, "ZUSE block: no index in the V row under '%s' at column %d", w->text, w->start + 1);
                bput(&out, w->text);
            } else {
                bprintf(&out, "%s%s", w->text, v->text);
                k = kr ? cell_at(&kc, w->start) : NULL;
                if (k) {
                    char *part = xstrdup(k->text), *tok = strtok(part, ".");
                    while (tok) {
                        if (isdigit((unsigned char)tok[0])) bprintf(&out, ".%s", tok);
                        else bprintf(&out, "(%s)", tok);
                        tok = strtok(NULL, ".");
                    }
                }
                s = sr ? cell_at(&sc, w->start) : NULL;
                if (s) bput(&out, srow_to_annot(s->text));
            }
        } else
            bput(&out, w->text);
        col = w->end;
    }
    return out.s ? out.s : xstrdup("");
}

/* Splits "label | body" keeping the code point column where body starts. */
static int split_row(const char *line, Row *r)
{
    const char *bar = strchr(line, '|');
    const char *p;
    int col = 0;
    if (!bar) return 0;
    for (p = line; p < bar + 1; p += cp_len((unsigned char)*p)) col++;
    {
        const char *a = line, *b = bar;
        while (a < b && *a == ' ') a++;
        while (b > a && b[-1] == ' ') b--;
        r->label = xstrndup(a, (size_t)(b - a));
    }
    r->body = xstrdup(bar + 1);
    r->col = col;
    return 1;
}

/* Converts lines [first, last) of a ZUSE block into linear statements. */
static void zuse_block(Lines *Ls, int first, int last, int file, char **outlines)
{
    int i = first;
    while (i < last) {
        Row e, r, *vr = NULL, *kr = NULL, *sr = NULL;
        Row rows[3];
        int nr = 0, j;
        const char *t = Ls->v[i];
        while (*t == ' ') t++;
        if (!*t || *t == '\'') { i++; continue; }
        if (strchr(Ls->v[i], '\t')) error_at(file, i + 1, "ZUSE block: use spaces, not tabs, so the columns line up");
        if (!split_row(Ls->v[i], &e)) { error_at(file, i + 1, "ZUSE block: row has no '|' separator"); i++; continue; }
        if (e.label[0]) { error_at(file, i + 1, "ZUSE block: expected an expression row (empty label), found row '%s'", e.label); i++; continue; }
        e.line = i + 1;
        for (j = i + 1; j < last && nr < 3; j++) {
            if (!split_row(Ls->v[j], &r)) break;
            if (!r.label[0]) break;
            r.line = j + 1;
            rows[nr++] = r;
        }
        for (j = 0; j < nr; j++) {
            if (ieq(rows[j].label, "V")) vr = &rows[j];
            else if (ieq(rows[j].label, "K")) kr = &rows[j];
            else if (ieq(rows[j].label, "S") || ieq(rows[j].label, "A")) sr = &rows[j];
            else error_at(file, rows[j].line, "ZUSE block: unknown row label '%s' (rows are V, K and S)", rows[j].label);
        }
        outlines[i] = zuse_convert(&e, vr, kr, sr, file);
        i += 1 + nr;
    }
}

static int is_word_line(const char *s, const char *w1, const char *w2)
{
    char a[16], b[16];
    int n = 0;
    a[0] = b[0] = 0;
    while (*s == ' ' || *s == '\t') s++;
    n = 0;
    while (*s && *s != ' ' && *s != '\t' && n < 15) a[n++] = *s++;
    a[n] = 0;
    while (*s == ' ' || *s == '\t') s++;
    n = 0;
    while (*s && *s != ' ' && *s != '\t' && *s != '\'' && n < 15) b[n++] = *s++;
    b[n] = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s && *s != '\'') return 0;
    if (!ieq(a, w1)) return 0;
    return w2 ? ieq(b, w2) : b[0] == 0;
}

/* Rewrites every ZUSE block in place; lines inside a block become blank or linear code. */
static void expand_zuse(Lines *Ls, int file)
{
    int i;
    for (i = 0; i < Ls->n; i++) {
        if (is_word_line(Ls->v[i], "ZUSE", NULL)) {
            int j, k;
            char **out;
            for (j = i + 1; j < Ls->n; j++) if (is_word_line(Ls->v[j], "END", "ZUSE")) break;
            if (j == Ls->n) { error_at(file, i + 1, "ZUSE block is not closed with END ZUSE"); return; }
            out = xcalloc((size_t)Ls->n, sizeof(char *));
            zuse_block(Ls, i + 1, j, file, out);
            Ls->v[i] = xstrdup("");
            for (k = i + 1; k <= j; k++) Ls->v[k] = out[k] ? out[k] : xstrdup("");
            free(out);
            i = j;
        }
    }
}

char *zuse_expand_file(const char *path)
{
    size_t len;
    char *text = read_file(path, &len);
    Lines Ls;
    Buf b = {0, 0, 0};
    int i, f;
    if (!text) return NULL;
    f = add_file(path);
    Ls = split_lines(text);
    expand_zuse(&Ls, f);
    for (i = 0; i < Ls.n; i++) { bput(&b, Ls.v[i]); bput(&b, "\n"); }
    return b.s ? b.s : xstrdup("");
}

/* ------------------------------------------------------------------ directives */

static int defined(Lex *L, const char *name)
{
    int i;
    for (i = 0; i < L->defs.n; i++) if (ieq(L->defs.v[i], name)) return 1;
    return 0;
}

static void undefine(Lex *L, const char *name)
{
    int i;
    for (i = 0; i < L->defs.n; i++) if (ieq(L->defs.v[i], name)) { L->defs.v[i] = xstrdup(""); }
}

static int lex_file(Lex *L, const char *path, int incfile, int incline);

static char *dir_word(const char **pp)
{
    const char *p = *pp, *s;
    while (*p == ' ' || *p == '\t') p++;
    s = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '\'') p++;
    *pp = p;
    return xstrndup(s, (size_t)(p - s));
}

static int file_exists(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (f) { fclose(f); return 1; }
    return 0;
}

static void directive(Lex *L, const char *p, int file, int line, const char *dir, int *skip, int *depth, int *taken)
{
    char *w = dir_word(&p);
    if (ieq(w, "#IFDEF") || ieq(w, "#IFNDEF")) {
        char *n = dir_word(&p);
        int d = defined(L, n);
        if (ieq(w, "#IFNDEF")) d = !d;
        depth[0]++;
        if (depth[0] >= 32) { error_at(file, line, "#IF nested too deeply"); return; }
        skip[depth[0]] = skip[depth[0] - 1] || !d;
        taken[depth[0]] = d;
        return;
    }
    if (ieq(w, "#ELSE")) {
        if (!depth[0]) { error_at(file, line, "#ELSE without #IFDEF"); return; }
        skip[depth[0]] = skip[depth[0] - 1] || taken[depth[0]];
        taken[depth[0]] = 1;
        return;
    }
    if (ieq(w, "#ENDIF")) {
        if (!depth[0]) { error_at(file, line, "#ENDIF without #IFDEF"); return; }
        depth[0]--;
        return;
    }
    if (skip[depth[0]]) return;
    if (ieq(w, "#DEFINE")) { VPUSH(L->defs, dir_word(&p)); return; }
    if (ieq(w, "#UNDEF")) { undefine(L, dir_word(&p)); return; }
    if (ieq(w, "#ERROR")) { error_at(file, line, "#ERROR%s", p); return; }
    if (ieq(w, "#INCLUDE")) {
        const char *q = p, *e;
        int once = 0, i;
        char *name, *full = NULL;
        while (*q == ' ' || *q == '\t') q++;
        if (strncmp(q, "ONCE", 4) == 0 || strncmp(q, "once", 4) == 0 || strncmp(q, "Once", 4) == 0) { once = 1; q += 4; }
        while (*q == ' ' || *q == '\t') q++;
        if (*q != '"' || !(e = strchr(q + 1, '"'))) { error_at(file, line, "#INCLUDE expects a quoted file name"); return; }
        name = xstrndup(q + 1, (size_t)(e - q - 1));
        if (file_exists(fmt("%s%s", dir, name))) full = fmt("%s%s", dir, name);
        for (i = 0; !full && i < L->o->nincdirs; i++)
            if (file_exists(fmt("%s/%s", L->o->incdirs[i], name))) full = fmt("%s/%s", L->o->incdirs[i], name);
        if (!full) { error_at(file, line, "cannot find include file \"%s\"", name); return; }
        if (once) {
            for (i = 0; i < L->once.n; i++) if (strcmp(L->once.v[i], full) == 0) return;
            VPUSH(L->once, full);
        }
        if (L->depth > 16) { error_at(file, line, "#INCLUDE nested too deeply"); return; }
        lex_file(L, full, file, line);
        return;
    }
    error_at(file, line, "unknown directive %s", w);
}

static int lex_file(Lex *L, const char *path, int incfile, int incline)
{
    size_t len;
    char *text = read_file(path, &len), *dir;
    Lines Ls;
    int file, i, skip[33], depth = 0, taken[33];
    if (!text) {
        if (incfile >= 0) error_at(incfile, incline, "cannot read \"%s\"", path);
        else fprintf(stderr, "kbc: cannot read \"%s\"\n", path);
        return -1;
    }
    L->depth++;
    file = add_file(path);
    dir = dir_of(path);
    Ls = split_lines(text);
    expand_zuse(&Ls, file);
    skip[0] = 0;
    taken[0] = 1;
    for (i = 0; i < Ls.n; i++) {
        const char *p = Ls.v[i];
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' && !L->in_comment) { directive(L, p, file, i + 1, dir, skip, &depth, taken); continue; }
        if (skip[depth]) continue;
        if (!lex_line(L, Ls.v[i], file, i + 1)) {
            Tok t = mk(T_NL, file, i + 1, 1);
            t.text = "end of line";
            emit(L, t);
        }
    }
    if (depth) error_at(file, Ls.n, "#IFDEF without #ENDIF");
    L->depth--;
    return file;
}

/* ------------------------------------------------------------------ command merging */

static int is_word_tok(Tok *t) { return t->kind == T_IDENT || t->kind == T_KW; }

static void merge_commands(TokVec *tv)
{
    TokVec out = {0, 0, 0};
    int i = 0, at_start = 1;
    while (i < tv->n) {
        Tok *t = &tv->v[i];
        int merged = 0;
        if (is_word_tok(t) && cmd_is_word(t->text)) {
            int len;
            for (len = 4; len >= 1 && !merged; len--) {
                char *words[4];
                int j, ok = 1, ci;
                if (i + len > tv->n) continue;
                for (j = 0; j < len; j++) {
                    if (!is_word_tok(&tv->v[i + j]) || (j > 0 && tv->v[i + j].line != t->line)) { ok = 0; break; }
                    words[j] = tv->v[i + j].text;
                }
                if (!ok) continue;
                ci = cmd_lookup_words(words, len);
                if (ci < 0) continue;
                if (len == 1) {
                    /* a one-word command only at the start of a statement, and only
                       when it is not being assigned to */
                    Tok *nx = i + 1 < tv->n ? &tv->v[i + 1] : NULL;
                    if (!at_start || kb_cmds[ci].kind != C_STMT || t->kind != T_IDENT) continue;
                    if (nx && nx->kind == T_OP && (nx->id == O_EQ || nx->id == O_YIELDS || nx->id == O_DOT ||
                              nx->id == O_PLUSEQ || nx->id == O_MINUSEQ || nx->id == O_LP)) continue;
                }
                {
                    Tok c = *t;
                    Buf nm = {0, 0, 0};
                    for (j = 0; j < len; j++) { if (j) bput(&nm, " "); bput(&nm, tv->v[i + j].text); }
                    c.kind = T_CMD;
                    c.id = ci;
                    c.text = nm.s;
                    VPUSH(out, c);
                    i += len;
                    merged = 1;
                }
            }
        }
        if (merged) { at_start = 0; continue; }
        VPUSH(out, *t);
        at_start = t->kind == T_NL || (t->kind == T_OP && t->id == O_COLON) ||
                   (t->kind == T_KW && (t->id == K_THEN || t->id == K_ELSE));
        i++;
    }
    free(tv->v);
    *tv = out;
}

int lex_program(const char *path, TokVec *out, LexOpts *o)
{
    Lex L;
    Tok t;
    int i;
    memset(&L, 0, sizeof L);
    L.out = out;
    L.o = o;
    VPUSH(L.defs, "__KB__");
    VPUSH(L.defs, "__KALKULBASIC__");
    if (o->target_win) VPUSH(L.defs, "__KB_WINDOWS__");
    else VPUSH(L.defs, "__KB_UNIX__");
    if (o->target_mac) VPUSH(L.defs, "__KB_MACOS__");
    if (o->target_linux) VPUSH(L.defs, "__KB_LINUX__");
    if (o->target_bsd) VPUSH(L.defs, "__KB_BSD__");
    for (i = 0; i < o->ndefines; i++) VPUSH(L.defs, (char *)o->defines[i]);
    if (lex_file(&L, path, -1, 0) < 0) return -1;
    if (L.in_comment) error_at(0, 1, "block comment /' is not closed with '/");
    t = mk(T_NL, 0, 0, 1);
    t.text = "end of file";
    emit(&L, t);
    t = mk(T_EOF, 0, 0, 1);
    t.text = "end of file";
    if (out->n) { t.file = out->v[out->n - 1].file; t.line = out->v[out->n - 1].line; }
    emit(&L, t);
    merge_commands(out);
    return 0;
}
