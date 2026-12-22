/*
 * kbrt.c - kalkuelBASIC runtime library.
 *
 * Sections, in order: platform layer, panics, strings, temporaries,
 * arithmetic helpers, arrays, objects, leaves and the cleanup stack,
 * heap marks, active objects, PRINT/INPUT, builtin functions, the console
 * command set (with the SYNC frame buffer), files and memblocks.
 */
/* -std=c99 hides POSIX on glibc and macOS; ask for it back. The BSDs show
   everything by default, and defining _POSIX_C_SOURCE there would hide
   TIOCGWINSZ, so they are left alone. */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#  define _GNU_SOURCE
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#  define _DARWIN_C_SOURCE
#endif
#include "kbrt.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <ctype.h>
#include <errno.h>
#include <time.h>

#ifdef _WIN32
#  include <windows.h>
#  include <conio.h>
#  include <io.h>
#  ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#    define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#  endif
#else
#  include <unistd.h>
#  include <termios.h>
#  include <sys/ioctl.h>
#  include <sys/select.h>
#  include <sys/time.h>
#endif

/* System-wide error codes: 0 is no error, the rest are negative. */
static const char *const kb_errnames[] = {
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
#define KB_NERRNAMES ((int)(sizeof kb_errnames / sizeof kb_errnames[0]))

const char *kb_errname(kb_int code)
{
    if (code <= 0 && -code < KB_NERRNAMES) return kb_errnames[-code];
    if (code == KB_REQUEST_PENDING) return "KRequestPending";
    return NULL;
}

/* ================================================================ platform */

int kb_fl, kb_ln;
const char *const *kb_files;
static int kb_argc;
static char **kb_argv;
static double kb_t0;              /* program start, for TIMER() */

static double kb_now_ms(void)
{
#ifdef _WIN32
    static LARGE_INTEGER freq;
    LARGE_INTEGER c;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
#endif
}

static void kb_sleep_ms(double ms)
{
    if (ms <= 0) return;
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000.0);
    ts.tv_nsec = (long)((ms - ts.tv_sec * 1000.0) * 1e6);
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
#endif
}

#ifndef _WIN32
static struct termios kb_tio_saved;
static int kb_raw_on;
static void kb_raw_restore(void)
{
    if (kb_raw_on) { tcsetattr(0, TCSANOW, &kb_tio_saved); kb_raw_on = 0; }
}
static void kb_raw_enable(void)
{
    struct termios t;
    if (kb_raw_on || !isatty(0)) return;
    if (tcgetattr(0, &kb_tio_saved) != 0) return;
    t = kb_tio_saved;
    t.c_lflag &= ~(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(0, TCSANOW, &t);
    kb_raw_on = 1;
}
#endif

/* Returns the next key code, or -1 when no key is waiting. */
static int kb_key_poll(void)
{
#ifdef _WIN32
    if (_kbhit()) return _getch();
    return -1;
#else
    fd_set fs;
    struct timeval tv = {0, 0};
    unsigned char c;
    kb_raw_enable();
    FD_ZERO(&fs);
    FD_SET(0, &fs);
    if (select(1, &fs, NULL, NULL, &tv) > 0 && read(0, &c, 1) == 1) return c;
    return -1;
#endif
}

static int kb_key_wait(void)
{
    int k;
    fflush(stdout);
    while ((k = kb_key_poll()) < 0) kb_sleep_ms(5);
    return k;
}

static void kb_term_size(int *w, int *h)
{
    *w = 80; *h = 25;
#ifdef _WIN32
    {
        CONSOLE_SCREEN_BUFFER_INFO ci;
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &ci)) {
            *w = ci.srWindow.Right - ci.srWindow.Left + 1;
            *h = ci.srWindow.Bottom - ci.srWindow.Top + 1;
        }
    }
#else
    {
        struct winsize ws;
        if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0) { *w = ws.ws_col; *h = ws.ws_row; }
    }
#endif
}

/* ================================================================ output plumbing */

static int  kb_used_ansi;            /* reset colours / cursor on exit */
static int  kb_cursor_hidden;
static void kb_fb_put(const char *s, size_t n);
static int  kb_sync_mode;
static int  kb_col;                  /* column for PRINT's comma zones */

static void kb_raw_out(const char *s, size_t n) { fwrite(s, 1, n, stdout); }

static void kb_out(const char *s, size_t n)
{
    size_t i;
    if (kb_sync_mode) { kb_fb_put(s, n); return; }
    kb_raw_out(s, n);
    for (i = 0; i < n; i++) {
        if (s[i] == '\n' || s[i] == '\r') kb_col = 0;
        else if (((unsigned char)s[i] & 0xC0) != 0x80) kb_col++;
    }
}

static void kb_restore_terminal(void)
{
    if (kb_used_ansi) {
        if (kb_cursor_hidden) fputs("\x1b[?25h", stdout);
        fputs("\x1b[0m", stdout);
    }
    fflush(stdout);
#ifndef _WIN32
    kb_raw_restore();
#endif
}

/* ================================================================ panics */

static void kb_where(void)
{
    if (kb_files && kb_ln > 0) fprintf(stderr, "  at %s line %d\n", kb_files[kb_fl], kb_ln);
}

/* When the environment variable KB_REPORT names a file, a panic or an
   untrapped leave is also appended to it as one line in the form of a
   compiler message, file.kb(12) panic: ..., so that an IDE can show it
   next to the source. */
static void kb_report(int fl, int ln, const char *kind, const char *text)
{
    const char *path = getenv("KB_REPORT");
    FILE *f;
    if (!path || !*path) return;
    f = fopen(path, "a");
    if (!f) return;
    if (kb_files && ln > 0) fprintf(f, "%s(%d) %s: %s\n", kb_files[fl], ln, kind, text);
    else fprintf(f, "%s: %s\n", kind, text);
    fclose(f);
}

void kb_panic(const char *cat, kb_int reason, const char *fmt, ...)
{
    va_list ap;
    char msg[600];
    int n;
    kb_restore_terminal();
    n = snprintf(msg, sizeof msg, "Panic %s %lld", cat, (long long)reason);
    if (fmt && *fmt && n > 0 && n < (int)sizeof msg - 3) {
        strcpy(msg + n, ": ");
        va_start(ap, fmt);
        vsnprintf(msg + n + 2, sizeof msg - (size_t)n - 2, fmt, ap);
        va_end(ap);
    }
    fprintf(stderr, "\n%s\n", msg);
    kb_where();
    fflush(stderr);
    kb_report(kb_fl, kb_ln, "panic", msg);
    exit(3);
}

void kb_end(kb_int code)
{
    kb_restore_terminal();
    exit((int)code);
}

void kb_overflow(void) { kb_panic("KB-ARITH", 1, "integer overflow"); }
void kb_divzero(void)  { kb_panic("KB-ARITH", 2, "division by zero"); }

/* ================================================================ strings */

static struct { int32_t rc; int32_t len; char d[1]; } kb_empty_lit = { -1, 0, "" };
kb_str *const kb_empty = (kb_str *)(void *)&kb_empty_lit;

/* Running out of memory for strings and arrays is a panic, so that only
   operations named as leaving (NEWL, MAKE MEMBLOCK, ...) can leave. */
static void *kb_alloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) kb_panic("KB-MEM", 9, "out of memory");
    return p;
}

kb_str *kb_str_new(const char *s, kb_int len)
{
    kb_str *r;
    if (len <= 0) return kb_empty;
    if (len > INT32_MAX - 16) kb_panic("KB-MEM", 9, "string of %lld bytes is too long", (long long)len);
    r = (kb_str *)kb_alloc(sizeof(kb_str) + (size_t)len);
    r->rc = 1;
    r->len = (int32_t)len;
    if (s) memcpy(r->d, s, (size_t)len);
    r->d[len] = 0;
    return r;
}

kb_str *kb_str_retain(kb_str *s) { if (s && s->rc > 0) s->rc++; return s; }
void kb_str_release(kb_str *s) { if (s && s->rc > 0 && --s->rc == 0) free(s); }

void kb_str_set(kb_str **dst, kb_str *v)
{
    if (!v) v = kb_empty;
    kb_str_retain(v);
    kb_str_release(*dst);
    *dst = v;
}

void kb_str_setmax(kb_str **dst, kb_str *v, kb_int max)
{
    if (!v) v = kb_empty;
    if (v->len > max)
        kb_panic("KB-DESC", 1, "max length (%lld) exceeded (%d)", (long long)max, (int)v->len);
    kb_str_set(dst, v);
}

kb_str *kb_str_cat(kb_str *a, kb_str *b)
{
    kb_str *r;
    if (!a) a = kb_empty;
    if (!b) b = kb_empty;
    if (b->len == 0) return kb_str_retain(a);
    if (a->len == 0) return kb_str_retain(b);
    r = kb_str_new(NULL, (kb_int)a->len + b->len);
    memcpy(r->d, a->d, (size_t)a->len);
    memcpy(r->d + a->len, b->d, (size_t)b->len);
    r->d[r->len] = 0;
    return r;
}

int kb_str_cmp(kb_str *a, kb_str *b)
{
    int n, c;
    if (!a) a = kb_empty;
    if (!b) b = kb_empty;
    n = a->len < b->len ? a->len : b->len;
    c = memcmp(a->d, b->d, (size_t)n);
    if (c) return c < 0 ? -1 : 1;
    return a->len < b->len ? -1 : a->len > b->len;
}

int kb_eq_str(kb_str *a, kb_str *b) { return kb_str_cmp(a, b) == 0; }

kb_str *kb_str_i(kb_int v)
{
    char buf[32];
    int n = snprintf(buf, sizeof buf, "%lld", (long long)v);
    return kb_str_new(buf, n);
}

static int kb_fmt_real(char *buf, size_t sz, kb_real v)
{
    int n, p;
    if (isnan(v)) return snprintf(buf, sz, "nan");
    if (isinf(v)) return snprintf(buf, sz, v < 0 ? "-inf" : "inf");
    /* shortest form that reads back exactly, capped at 15 significant digits
       (PRINT shows a REAL this way) */
    p = 1;
    if (fabs(v) >= 1) {
        /* start with enough digits for the integer part, so 10 prints as 10, not 1e+01 */
        p = (int)floor(log10(fabs(v))) + 1;
        if (p > 15) p = 15;
    }
    for (; p <= 15; p++) {
        n = snprintf(buf, sz, "%.*g", p, v);
        if (strtod(buf, NULL) == v) break;
    }
    return n;
}

kb_str *kb_str_r(kb_real v)
{
    char buf[64];
    int n = kb_fmt_real(buf, sizeof buf, v);
    return kb_str_new(buf, n);
}

kb_str *kb_str_b(int v) { return v ? kb_str_new("true", 4) : kb_str_new("false", 5); }

/* ================================================================ temporaries */

typedef struct { void *p; int kind; } kb_tmp;   /* kind: 1 string, 2 array, 3 object */
static kb_tmp *kb_pool;
static size_t kb_pool_n, kb_pool_cap;

static void kb_pool_push(void *p, int kind)
{
    if (kb_pool_n == kb_pool_cap) {
        size_t nc = kb_pool_cap ? kb_pool_cap * 2 : 256;
        kb_tmp *np = (kb_tmp *)realloc(kb_pool, nc * sizeof *np);
        if (!np) kb_panic("KB-MEM", 9, "temporary pool exhausted");
        kb_pool = np;
        kb_pool_cap = nc;
    }
    kb_pool[kb_pool_n].p = p;
    kb_pool[kb_pool_n].kind = kind;
    kb_pool_n++;
}

size_t kb_pool_mark(void) { return kb_pool_n; }

void kb_pool_flush(size_t mark)
{
    while (kb_pool_n > mark) {
        kb_tmp *t = &kb_pool[--kb_pool_n];
        if (t->kind == 1) kb_str_release((kb_str *)t->p);
        else if (t->kind == 2) kb_arr_release((kb_arr *)t->p);
        else kb_obj_release((kb_obj *)t->p);
    }
}

kb_str *kb_ts(kb_str *s) { if (s && s->rc > 0) kb_pool_push(s, 1); return s ? s : kb_empty; }
kb_arr *kb_ta(kb_arr *a) { if (a) kb_pool_push(a, 2); return a; }
kb_obj *kb_to(kb_obj *o) { if (o) kb_pool_push(o, 3); return o; }

/* ================================================================ numeric helpers */

kb_bits kb_bitget(kb_bits v, kb_int hi, kb_int lo, int width)
{
    if (lo < 0 || hi < lo || hi >= width)
        kb_panic("KB-BITS", 1, "bit range {%lld..%lld} outside a %d-bit value", (long long)hi, (long long)lo, width);
    return (v >> lo) & KB_MASK(hi - lo + 1);
}

kb_bits kb_bitput(kb_bits v, kb_int hi, kb_int lo, kb_bits x, int width)
{
    kb_bits m;
    if (lo < 0 || hi < lo || hi >= width)
        kb_panic("KB-BITS", 1, "bit range {%lld..%lld} outside a %d-bit value", (long long)hi, (long long)lo, width);
    m = KB_MASK(hi - lo + 1) << lo;
    return (v & ~m) | ((x << lo) & m);
}

static void kb_chk_real(kb_real r)
{
    if (!(r >= -9223372036854775808.0 && r < 9223372036854775808.0))
        kb_panic("KB-ARITH", 3, "real value %g does not fit an INTEGER", r);
}
/* halves away from zero; adding 0.5 would round once more above 2^52 */
kb_int kb_cint(kb_real r)
{
    kb_real t;
    kb_chk_real(r);
    t = r < 0 ? ceil(r) : floor(r);
    if (r - t >= 0.5) t += 1;
    else if (t - r >= 0.5) t -= 1;
    return (kb_int)t;
}
kb_int kb_floor(kb_real r) { kb_chk_real(floor(r)); return (kb_int)floor(r); }
kb_int kb_fix(kb_real r)   { kb_chk_real(r); return (kb_int)r; }

/* ================================================================ arrays */

static void kb_cp_str(void *d, const void *s) { *(kb_str **)d = kb_str_retain(*(kb_str *const *)s); }
static void kb_rl_str(void *p) { kb_str_release(*(kb_str **)p); }
static void kb_cp_obj(void *d, const void *s) { *(kb_obj **)d = kb_obj_retain(*(kb_obj *const *)s); }
static void kb_rl_obj(void *p) { kb_obj_release(*(kb_obj **)p); }

const kb_etype kb_et_int  = { sizeof(kb_int),  0, NULL, NULL, "INTEGER", NULL };
const kb_etype kb_et_real = { sizeof(kb_real), 0, NULL, NULL, "REAL", NULL };
const kb_etype kb_et_bool = { sizeof(int),     0, NULL, NULL, "BOOLEAN", NULL };
const kb_etype kb_et_bits = { sizeof(kb_bits), 0, NULL, NULL, "BITS", NULL };
const kb_etype kb_et_bits8  = { sizeof(uint8_t),  0, NULL, NULL, "BITS", NULL };
const kb_etype kb_et_bits16 = { sizeof(uint16_t), 0, NULL, NULL, "BITS", NULL };
const kb_etype kb_et_bits32 = { sizeof(uint32_t), 0, NULL, NULL, "BITS", NULL };
const kb_etype kb_et_str  = { sizeof(kb_str *), 1, kb_cp_str, kb_rl_str, "STRING", NULL };
const kb_etype kb_et_obj  = { sizeof(kb_obj *), 2, kb_cp_obj, kb_rl_obj, "object", NULL };

static void kb_elems_init(const kb_etype *et, char *p, kb_int n)
{
    kb_int i;
    memset(p, 0, (size_t)n * et->size);
    if (et->kind == 1)
        for (i = 0; i < n; i++) ((kb_str **)p)[i] = kb_empty;
    else if (et->init)
        for (i = 0; i < n; i++) et->init(p + i * et->size);
}

kb_arr *kb_arr_new(const kb_etype *et, int rank, kb_int d0, kb_int d1, kb_int d2, kb_int d3)
{
    kb_arr *a;
    kb_int dims[4], n = 1;
    int i;
    dims[0] = d0; dims[1] = d1; dims[2] = d2; dims[3] = d3;
    for (i = 0; i < rank; i++) {
        if (dims[i] < 0) kb_panic("KB-ARRAY", 2, "negative array size %lld", (long long)dims[i]);
        if (dims[i] && n > INT64_MAX / 64 / dims[i]) kb_panic("KB-MEM", 9, "array is too large");
        n *= dims[i];
    }
    a = (kb_arr *)kb_alloc(sizeof *a);
    a->rc = 1;
    a->rank = rank;
    for (i = 0; i < 4; i++) a->dim[i] = i < rank ? dims[i] : 1;
    a->count = n;
    a->et = et;
    a->data = (char *)kb_alloc((size_t)(n ? n : 1) * et->size);
    kb_elems_init(et, a->data, n);
    return a;
}

kb_arr *kb_arr_retain(kb_arr *a) { if (a) a->rc++; return a; }

void kb_arr_release(kb_arr *a)
{
    kb_int i;
    if (!a || --a->rc > 0) return;
    if (a->et->release)
        for (i = 0; i < a->count; i++) a->et->release(a->data + i * a->et->size);
    free(a->data);
    free(a);
}

/* puts src over an element that is already there */
static void kb_elem_over(const kb_etype *et, char *dst, const char *src)
{
    if (!et->copy) { memcpy(dst, src, et->size); return; }
    if (et->release) et->release(dst);
    memset(dst, 0, et->size);        /* or a record would let go of its arrays again */
    et->copy(dst, src);
}

kb_arr *kb_arr_copy(kb_arr *a)
{
    kb_arr *r;
    kb_int i;
    if (!a) return NULL;
    r = kb_arr_new(a->et, a->rank, a->dim[0], a->dim[1], a->dim[2], a->dim[3]);
    if (a->et->copy)
        for (i = 0; i < a->count; i++)
            kb_elem_over(a->et, r->data + i * a->et->size, a->data + i * a->et->size);
    else
        memcpy(r->data, a->data, (size_t)a->count * a->et->size);
    return r;
}

void kb_arr_assign(kb_arr **dst, kb_arr *src)
{
    kb_arr *c;
    if (*dst == src) return;
    c = kb_arr_copy(src);
    kb_arr_release(*dst);
    *dst = c;
}

void kb_arr_move(kb_arr **dst, kb_arr *owned)
{
    if (*dst == owned) { kb_arr_release(owned); return; }
    kb_arr_release(*dst);
    *dst = owned;
}

void kb_arr_redim(kb_arr **pa, const kb_etype *et, int rank, kb_int d0, kb_int d1, kb_int d2, kb_int d3, int preserve)
{
    kb_arr *old = *pa, *n = kb_arr_new(et, rank, d0, d1, d2, d3);
    kb_int i, m;
    if (preserve && old) {
        if (old->rank != 1 || rank != 1)
            kb_panic("KB-ARRAY", 3, "REDIM PRESERVE works on one-dimensional arrays only");
        m = old->count < n->count ? old->count : n->count;
        for (i = 0; i < m; i++) kb_elem_over(et, n->data + i * et->size, old->data + i * et->size);
    }
    kb_arr_release(old);
    *pa = n;
}

static kb_arr *kb_arr_chk(kb_arr *a, int rank)
{
    if (!a) kb_panic("KB-ARRAY", 4, "array has no elements yet (use REDIM)");
    if (a->rank != rank) kb_panic("KB-ARRAY", 5, "array has %d dimension(s), indexed with %d", a->rank, rank);
    return a;
}

static kb_int kb_ix(kb_arr *a, int d, kb_int i)
{
    if (i < 0 || i >= a->dim[d])
        kb_panic("KB-ARRAY", 1, "index %lld outside 0..%lld", (long long)i, (long long)(a->dim[d] - 1));
    return i;
}

void *kb_at1(kb_arr *a, kb_int i)
{
    kb_arr_chk(a, 1);
    return a->data + kb_ix(a, 0, i) * a->et->size;
}
void *kb_at2(kb_arr *a, kb_int i, kb_int j)
{
    kb_arr_chk(a, 2);
    return a->data + (kb_ix(a, 0, i) * a->dim[1] + kb_ix(a, 1, j)) * a->et->size;
}
void *kb_at3(kb_arr *a, kb_int i, kb_int j, kb_int k)
{
    kb_arr_chk(a, 3);
    return a->data + ((kb_ix(a, 0, i) * a->dim[1] + kb_ix(a, 1, j)) * a->dim[2] + kb_ix(a, 2, k)) * a->et->size;
}
void *kb_at4(kb_arr *a, kb_int i, kb_int j, kb_int k, kb_int l)
{
    kb_arr_chk(a, 4);
    return a->data + (((kb_ix(a, 0, i) * a->dim[1] + kb_ix(a, 1, j)) * a->dim[2] + kb_ix(a, 2, k)) * a->dim[3]
                      + kb_ix(a, 3, l)) * a->et->size;
}

kb_int kb_ubound(kb_arr *a, kb_int dim)
{
    if (!a) return -1;
    if (dim < 1 || dim > a->rank) kb_panic("KB-ARRAY", 6, "UBOUND dimension %lld of a %d-dimensional array", (long long)dim, a->rank);
    return a->dim[dim - 1] - 1;
}

kb_int kb_ncomp(kb_arr *a) { return a ? a->dim[0] : 0; }

kb_arr *kb_arr_push(kb_arr *a, const void *elem)
{
    char *nd;
    char *slot;
    if (!a) a = kb_arr_new(&kb_et_int, 1, 0, 0, 0, 0);   /* caller passes a typed empty array */
    nd = (char *)realloc(a->data, (size_t)(a->count + 1) * a->et->size);
    if (!nd) kb_panic("KB-MEM", 9, "out of memory");
    a->data = nd;
    slot = a->data + a->count * a->et->size;
    if (a->et->copy) { memset(slot, 0, a->et->size); a->et->copy(slot, elem); }
    else memcpy(slot, elem, a->et->size);
    a->count++;
    a->dim[0]++;
    return a;
}

/* ================================================================ objects */

static kb_int kb_live;               /* C objects created and not yet deleted */
static kb_active *kb_ao_list;
static long kb_ao_seq;

static int kb_is_active_class(const kb_class *c)
{
    for (; c; c = c->parent) if (c == &kb_cls_CActive) return 1;
    return 0;
}

static void kb_sched_unlink(kb_active *a)
{
    kb_active **pp;
    for (pp = &kb_ao_list; *pp; pp = &(*pp)->next)
        if (*pp == a) { *pp = a->next; return; }
}

kb_obj *kb_obj_new(const kb_class *cls)
{
    kb_obj *o = (kb_obj *)calloc(1, cls->size);
    if (!o) kb_panic("KB-MEM", 9, "out of memory");
    o->cls = cls;
    o->rc = 1;
    if (cls->kind != 'R') { o->tracked = 1; kb_live++; }
    if (kb_is_active_class(cls)) {
        kb_active *a = (kb_active *)o, **pp;
        a->seq = ++kb_ao_seq;
        for (pp = &kb_ao_list; *pp; pp = &(*pp)->next) {}
        *pp = a;                     /* added to the scheduler here, not by the program */
    }
    return o;
}

kb_obj *kb_obj_retain(kb_obj *o) { if (o) o->rc++; return o; }

void kb_obj_release(kb_obj *o)
{
    if (!o || --o->rc > 0) return;
    if (!o->dead) {
        /* unreachable and never deleted: a leak, which HEAP MARKEND and the
           end-of-program check will report; reclaim what we can */
        if (kb_is_active_class(o->cls)) kb_sched_unlink((kb_active *)o);
        if (o->cls->fields) o->cls->fields(o);
    }
    free(o);
}

void kb_obj_set(kb_obj **dst, kb_obj *v)
{
    kb_obj_retain(v);
    kb_obj_release(*dst);
    *dst = v;
}

kb_obj *kb_chk(kb_obj *o)
{
    if (!o) kb_panic("KB-CBASE", 4, "object reference is NOTHING");
    if (o->dead) kb_panic("KB-CBASE", 3, "%s object used after DELETE", o->cls->name);
    return o;
}

void kb_obj_delete(kb_obj *o)
{
    if (!o) return;                  /* like C++, deleting nothing is allowed */
    if (o->dead) kb_panic("KB-CBASE", 5, "%s object deleted twice", o->cls->name);
    o->rc++;                         /* keep it alive while the destructor runs */
    ((void (*)(kb_obj *))o->cls->vt[0])(o);
    if (o->cls->fields) o->cls->fields(o);
    o->dead = 1;
    if (o->tracked) kb_live--;
    kb_obj_release(o);
}

kb_fn kb_vt(kb_obj *o, int slot)
{
    kb_fn f;
    kb_chk(o);
    f = slot < o->cls->nslots ? o->cls->vt[slot] : NULL;
    if (!f) kb_panic("KB-CBASE", 7, "%s has no implementation for method slot %d", o->cls->name, slot);
    return f;
}

kb_fn kb_byname(kb_obj *o, const char *name)
{
    int i;
    kb_chk(o);
    for (i = o->cls->nslots - 1; i >= 0; i--)
        if (o->cls->vtnames[i] && strcmp(o->cls->vtnames[i], name) == 0 && o->cls->vt[i])
            return o->cls->vt[i];
    kb_panic("KB-CBASE", 7, "%s has no method %s", o->cls->name, name);
    return NULL;
}

int kb_implements(kb_obj *o, const char *iface)
{
    const kb_class *c;
    int i;
    if (!o) return 0;
    for (c = o->cls; c; c = c->parent)
        if (c->ifaces)
            for (i = 0; c->ifaces[i]; i++)
                if (strcmp(c->ifaces[i], iface) == 0) return 1;
    return 0;
}

kb_obj *kb_cast(kb_obj *o, const kb_class *cls)
{
    const kb_class *c;
    if (!o) return o;
    for (c = o->cls; c; c = c->parent) if (c == cls) return o;
    kb_panic("KB-CBASE", 8, "a %s object is not a %s", o->cls->name, cls->name);
    return NULL;
}

void kbd_CBase(kb_obj *o) { (void)o; }

void kbd_CActive(kb_obj *o)
{
    kb_active *a = (kb_active *)o;
    if (a->active)
        kb_panic("KB-SCHED", 4, "%s deleted while active (call Cancel() in its destructor)", o->cls->name);
    kb_sched_unlink(a);
}

static const kb_fn kb_vt_CBase[] = { (kb_fn)kbd_CBase };
static const char *const kb_vn_CBase[] = { "Destructor" };
const kb_class kb_cls_CBase = { "CBase", NULL, sizeof(kb_obj), 1, kb_vt_CBase, kb_vn_CBase, 'C', 0, NULL, NULL };
static const kb_fn kb_vt_CActive[] = { (kb_fn)kbd_CActive, NULL, NULL, NULL };
static const char *const kb_vn_CActive[] = { "Destructor", "RunL", "DoCancel", "RunError" };
const kb_class kb_cls_CActive = { "CActive", &kb_cls_CBase, sizeof(kb_active), 4, kb_vt_CActive, kb_vn_CActive, 'A', 0, NULL, NULL };

/* ================================================================ leaves and the cleanup stack */

typedef struct { int kind; kb_obj *o; kb_int n; } kb_citem;   /* 1 delete, 2 close, 3 file, 4 memblock */
static kb_citem *kb_cs;
static int kb_cs_n, kb_cs_cap;
static kb_trap *kb_traps;
static int kb_leave_fl, kb_leave_ln;

static void kb_cs_add(kb_citem it)
{
    if (kb_cs_n == kb_cs_cap) {
        int nc = kb_cs_cap ? kb_cs_cap * 2 : 32;
        kb_citem *p = (kb_citem *)realloc(kb_cs, (size_t)nc * sizeof *p);
        if (!p) kb_panic("KB-MEM", 9, "out of memory");
        kb_cs = p;
        kb_cs_cap = nc;
    }
    kb_cs[kb_cs_n++] = it;
}

void kb_cs_push_obj(kb_obj *o)
{
    kb_citem it;
    kb_chk(o);
    it.kind = o->cls->kind == 'R' ? 2 : 1;
    it.o = kb_obj_retain(o);
    it.n = 0;
    kb_cs_add(it);
}

void kb_cs_push_file(kb_int n) { kb_citem it; it.kind = 3; it.o = NULL; it.n = n; kb_cs_add(it); }
void kb_cs_push_mem(kb_int n)  { kb_citem it; it.kind = 4; it.o = NULL; it.n = n; kb_cs_add(it); }

static void kb_cs_destroy(kb_citem *it)
{
    switch (it->kind) {
    case 1: if (!it->o->dead) kb_obj_delete(it->o); break;
    case 2: if (!it->o->dead) ((void (*)(kb_obj *))kb_byname(it->o, "Close"))(it->o); break;
    case 3: if (kb_file_open(it->n)) kb_close_file(it->n); break;
    case 4: if (kb_memblock_exist(it->n)) kb_delete_memblock(it->n); break;
    }
    if (it->o) kb_obj_release(it->o);
}

static int kb_cs_floor(void) { return kb_traps ? kb_traps->cs : 0; }

void kb_cs_pop(kb_int n)
{
    while (n-- > 0) {
        if (kb_cs_n <= kb_cs_floor()) kb_panic("KB-CBASE", 1, "POP with nothing on the cleanup stack");
        kb_cs_n--;
        if (kb_cs[kb_cs_n].o) kb_obj_release(kb_cs[kb_cs_n].o);
    }
}

void kb_cs_popdestroy(kb_int n)
{
    while (n-- > 0) {
        kb_citem it;
        if (kb_cs_n <= kb_cs_floor()) kb_panic("KB-CBASE", 1, "POPANDDESTROY with nothing on the cleanup stack");
        it = kb_cs[--kb_cs_n];
        kb_cs_destroy(&it);
    }
}

int kb_cs_depth(void) { return kb_cs_n; }

void kb_cs_check(int depth, const char *routine)
{
    if (kb_cs_n != depth)
        kb_panic("KB-CBASE", 2, "%s returned with the cleanup stack %s by %d item(s)", routine,
                 kb_cs_n > depth ? "grown" : "shrunk", kb_cs_n > depth ? kb_cs_n - depth : depth - kb_cs_n);
}

void kb_cs_check_lc(int depth, kb_obj *result, const char *routine)
{
    if (kb_cs_n != depth + 1 || kb_cs[kb_cs_n - 1].o != result)
        kb_panic("KB-CBASE", 6, "%s must return with its result on top of the cleanup stack", routine);
}

void kb_trap_enter(kb_trap *t)
{
    t->prev = kb_traps;
    t->cs = kb_cs_n;
    t->pool = kb_pool_n;
    t->code = 0;
    t->fl = kb_fl;
    t->ln = kb_ln;
    kb_traps = t;
}

void kb_trap_ok(kb_trap *t)
{
    kb_traps = t->prev;
    if (kb_cs_n != t->cs)
        kb_panic("KB-CBASE", 2, "TRAP body ended with the cleanup stack %s by %d item(s)",
                 kb_cs_n > t->cs ? "grown" : "shrunk", kb_cs_n > t->cs ? kb_cs_n - t->cs : t->cs - kb_cs_n);
}

void kb_trap_drop(kb_trap *t) { kb_trap_ok(t); }

void kb_leave(kb_int code)
{
    kb_trap *t = kb_traps;
    if (!t) kb_uncaught(code);
    kb_leave_fl = kb_fl;
    kb_leave_ln = kb_ln;
    kb_traps = t->prev;
    /* destroy everything pushed since the TRAP, newest first */
    while (kb_cs_n > t->cs) {
        kb_citem it = kb_cs[--kb_cs_n];
        kb_trap *saved = kb_traps;
        kb_cs_destroy(&it);
        kb_traps = saved;
    }
    kb_pool_flush(t->pool);
    t->code = code;
    longjmp(t->jb, 1);
}

void kb_leave_if_error(kb_int code) { if (code < 0) kb_leave(code); }

void kb_uncaught(kb_int code)
{
    const char *nm = kb_errname(code);
    kb_restore_terminal();
    char msg[200];
    if (nm) snprintf(msg, sizeof msg, "Leave %s (%lld) was not trapped", nm, (long long)code);
    else    snprintf(msg, sizeof msg, "Leave %lld was not trapped", (long long)code);
    fprintf(stderr, "\n%s\n", msg);
    if (kb_files && kb_leave_ln > 0) fprintf(stderr, "  at %s line %d\n", kb_files[kb_leave_fl], kb_leave_ln);
    fflush(stderr);
    kb_report(kb_leave_fl, kb_leave_ln, "leave", msg);
    exit(2);
}

/* ================================================================ heap marks */

static kb_int kb_marks[64];
static int kb_nmarks;

void kb_heap_mark(void)
{
    if (kb_nmarks == 64) kb_panic("KB-CBASE", 9, "HEAP MARK nested too deeply");
    kb_marks[kb_nmarks++] = kb_live;
}

void kb_heap_markend(kb_int expected)
{
    kb_int leaked;
    if (expected == KB_ABSENT) expected = 0;
    if (!kb_nmarks) kb_panic("KB-CBASE", 9, "HEAP MARKEND without HEAP MARK");
    leaked = kb_live - kb_marks[--kb_nmarks];
    if (leaked != expected)
        kb_panic("ALLOC", leaked, "%lld object(s) allocated since HEAP MARK were not deleted", (long long)leaked);
}

/* ================================================================ active objects */

static int kb_sched_depth;
static int kb_sched_stop_at[32];

static kb_active *kb_ao(kb_obj *o)
{
    kb_chk(o);
    if (!kb_is_active_class(o->cls)) kb_panic("KB-SCHED", 6, "%s is not an active object", o->cls->name);
    return (kb_active *)o;
}

void kb_ao_setactive(kb_obj *o)
{
    kb_active *a = kb_ao(o);
    if (a->active) kb_panic("KB-SCHED", 5, "SetActive() on %s, which is already active", o->cls->name);
    a->active = 1;
}

int kb_ao_isactive(kb_obj *o) { return kb_ao(o)->active; }

static void kb_ao_issue(kb_active *a, int kind)
{
    if (a->pending == 1 || a->pending == 2)
        kb_panic("KB-SCHED", 7, "%s already has a request outstanding", a->hdr.cls->name);
    a->iStatus = KB_REQUEST_PENDING;
    a->pending = kind;
}

void kb_ao_after(kb_obj *o, kb_int ms)
{
    kb_active *a = kb_ao(o);
    kb_ao_issue(a, 1);
    a->due = kb_now_ms() + (double)(ms < 0 ? 0 : ms);
}

void kb_ao_reqkey(kb_obj *o) { kb_ao_issue(kb_ao(o), 2); }

void kb_ao_complete(kb_obj *o, kb_int code)
{
    kb_active *a = kb_ao(o);
    a->iStatus = code;
    a->pending = 3;
}

void kb_ao_cancel(kb_obj *o)
{
    kb_active *a = kb_ao(o);
    if (!a->active) return;
    ((void (*)(kb_obj *))kb_vt(o, 2))(o);       /* DoCancel */
    a->pending = 0;
    a->iStatus = -3;                              /* KErrCancel */
    a->active = 0;
}

static void kb_run_one(kb_active *volatile a)
{
    kb_trap t;
    kb_obj *volatile o = &a->hdr;
    kb_obj_retain(o);
    a->active = 0;
    a->pending = 0;
    kb_trap_enter(&t);
    if (setjmp(t.jb) == 0) {
        ((void (*)(kb_obj *))kb_vt(o, 1))(o);   /* RunL */
        kb_trap_ok(&t);
    } else {
        kb_int (*runerr)(kb_obj *, kb_int) = (kb_int (*)(kb_obj *, kb_int))
            (o->cls->nslots > 3 ? o->cls->vt[3] : NULL);
        kb_int r = runerr && !o->dead ? runerr(o, t.code) : t.code;
        if (r != 0) {
            const char *nm = kb_errname(t.code);
            kb_panic("KB-SCHED", 2, "RunL of %s left with %s (%lld) and RunError did not handle it",
                     o->cls->name, nm ? nm : "an error", (long long)t.code);
        }
    }
    kb_obj_release(o);
}

void kb_sched_start(void)
{
    int me;
    if (kb_sched_depth == 31) kb_panic("KB-SCHED", 8, "SCHEDULER START nested too deeply");
    me = ++kb_sched_depth;
    kb_sched_stop_at[me] = 0;
    fflush(stdout);
    while (!kb_sched_stop_at[me]) {
        kb_active *a, *best = NULL;
        double now = kb_now_ms(), next = -1;
        int waiting = 0, key = -2;
        for (a = kb_ao_list; a; a = a->next) {
            if (a->pending == 1 && a->due <= now) { a->iStatus = 0; a->pending = 3; }
            if (a->pending == 2) {
                if (key == -2) key = kb_key_poll();
                if (key >= 0) { a->iStatus = key; a->pending = 3; key = -1; }
            }
        }
        for (a = kb_ao_list; a; a = a->next) {
            if (a->pending == 3) {
                if (!a->active)
                    kb_panic("KB-SCHED", 1, "stray signal: %s completed a request but never called SetActive()",
                             a->hdr.cls->name);
                if (!best || a->hdr.cls->priority > best->hdr.cls->priority) best = a;
            }
        }
        if (best) { kb_run_one(best); continue; }
        for (a = kb_ao_list; a; a = a->next) {
            /* inactive objects count too: their completion is a stray signal */
            if (a->pending == 1) { waiting = 1; if (next < 0 || a->due < next) next = a->due; }
            else if (a->pending == 2) { waiting = 1; if (next < 0 || now + 10 < next) next = now + 10; }
        }
        if (!waiting) {
            for (a = kb_ao_list; a; a = a->next)
                if (a->active)
                    kb_panic("KB-SCHED", 3, "%s is active but has no outstanding request; the scheduler would wait forever",
                             a->hdr.cls->name);
            kb_panic("KB-SCHED", 3, "nothing is active; the scheduler would wait forever (missing SCHEDULER STOP?)");
        }
        fflush(stdout);
        kb_sleep_ms(next - now);
    }
    kb_sched_depth--;
}

void kb_sched_stop(void)
{
    if (!kb_sched_depth) kb_panic("KB-SCHED", 9, "SCHEDULER STOP while the scheduler is not running");
    kb_sched_stop_at[kb_sched_depth] = 1;
}

/* ================================================================ program start and end */

void kb_init(int argc, char **argv)
{
    kb_argc = argc;
    kb_argv = argv;
#ifdef _WIN32
    {
        HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
        DWORD m;
        if (GetConsoleMode(h, &m)) SetConsoleMode(h, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        SetConsoleOutputCP(65001);
    }
#endif
    kb_t0 = kb_now_ms();
}

void kb_finish(void)
{
    kb_restore_terminal();
    if (kb_live > 0)
        kb_panic("ALLOC", kb_live, "%lld object(s) still alive when the program ended (missing DELETE?)", (long long)kb_live);
}

/* ================================================================ PRINT and INPUT */

void kb_pr_s(kb_str *s) { if (s) kb_out(s->d, (size_t)s->len); }
void kb_pr_i(kb_int v)  { char b[32]; int n = snprintf(b, sizeof b, "%lld", (long long)v); kb_out(b, (size_t)n); }
void kb_pr_r(kb_real v) { char b[64]; int n = kb_fmt_real(b, sizeof b, v); kb_out(b, (size_t)n); }
void kb_pr_b(int v)     { if (v) kb_out("true", 4); else kb_out("false", 5); }
void kb_pr_nl(void)     { kb_out("\n", 1); }
void kb_pr_tab(void)    { int n = 14 - kb_col % 14; while (n-- > 0) kb_out(" ", 1); }

static kb_str *kb_readline(void)
{
    char buf[1024];
    kb_str *acc = kb_empty, *t;
    fflush(stdout);
#ifndef _WIN32
    kb_raw_restore();
#endif
    for (;;) {
        size_t n;
        if (!fgets(buf, sizeof buf, stdin)) break;     /* end of input reads as an empty line */
        n = strlen(buf);
        t = kb_str_cat(acc, kb_str_new(buf, (kb_int)n));
        kb_str_release(acc);
        acc = t;
        if (n && buf[n - 1] == '\n') break;
    }
    while (acc->len && (acc->d[acc->len - 1] == '\n' || acc->d[acc->len - 1] == '\r')) {
        if (acc->rc < 0) break;
        acc->d[--acc->len] = 0;
    }
    kb_col = 0;
    return kb_ts(acc);
}

void kb_in_prompt(kb_str *prompt, int question)
{
    if (prompt) kb_pr_s(prompt);
    if (question) kb_out("? ", 2);
}
void kb_in_s(kb_str **v) { kb_str_set(v, kb_readline()); }
void kb_in_i(kb_int *v)  { *v = kb_fn_valint(kb_readline()); }
void kb_in_r(kb_real *v) { *v = kb_fn_val(kb_readline()); }

/* ================================================================ builtin functions */

kb_int kb_fn_len(kb_str *s) { return s ? s->len : 0; }

kb_int kb_fn_ulen(kb_str *s)
{
    kb_int n = 0;
    int i;
    if (!s) return 0;
    for (i = 0; i < s->len; i++) if (((unsigned char)s->d[i] & 0xC0) != 0x80) n++;
    return n;
}

kb_str *kb_fn_left(kb_str *s, kb_int n)
{
    if (n <= 0) return kb_empty;
    if (n >= s->len) return kb_str_retain(s);
    return kb_str_new(s->d, n);
}

kb_str *kb_fn_right(kb_str *s, kb_int n)
{
    if (n <= 0) return kb_empty;
    if (n >= s->len) return kb_str_retain(s);
    return kb_str_new(s->d + s->len - n, n);
}

kb_str *kb_fn_mid(kb_str *s, kb_int start, kb_int n)
{
    if (start < 1 || start > s->len) return kb_empty;
    if (n == KB_ABSENT || n > s->len - start + 1) n = s->len - start + 1;
    return kb_str_new(s->d + start - 1, n);
}

static kb_str *kb_map(kb_str *s, int up)
{
    kb_str *r = kb_str_new(s->d, s->len);
    int i;
    for (i = 0; i < r->len; i++) r->d[i] = (char)(up ? toupper((unsigned char)r->d[i]) : tolower((unsigned char)r->d[i]));
    return r;
}
kb_str *kb_fn_ucase(kb_str *s) { return kb_map(s, 1); }
kb_str *kb_fn_lcase(kb_str *s) { return kb_map(s, 0); }

kb_str *kb_fn_ltrim(kb_str *s)
{
    int i = 0;
    while (i < s->len && (s->d[i] == ' ' || s->d[i] == '\t')) i++;
    return kb_str_new(s->d + i, s->len - i);
}
kb_str *kb_fn_rtrim(kb_str *s)
{
    int n = s->len;
    while (n > 0 && (s->d[n - 1] == ' ' || s->d[n - 1] == '\t')) n--;
    return kb_str_new(s->d, n);
}
kb_str *kb_fn_trim(kb_str *s)
{
    kb_str *a = kb_fn_ltrim(s), *b = kb_fn_rtrim(a);
    kb_str_release(a);
    return b;
}

kb_int kb_fn_instr(kb_int start, kb_str *s, kb_str *sub)
{
    kb_int i;
    if (start == KB_ABSENT) start = 1;
    if (start < 1) start = 1;
    if (sub->len == 0) return start <= s->len + 1 ? start : 0;
    for (i = start - 1; i + sub->len <= s->len; i++)
        if (memcmp(s->d + i, sub->d, (size_t)sub->len) == 0) return i + 1;
    return 0;
}

kb_str *kb_fn_chr(kb_int c)
{
    char b[4];
    int n;
    if (c < 0 || c > 0x10FFFF) kb_panic("KB-ARG", 1, "CHR(%lld) is not a character", (long long)c);
    if (c < 0x80) { b[0] = (char)c; n = 1; }
    else if (c < 0x800) { b[0] = (char)(0xC0 | (c >> 6)); b[1] = (char)(0x80 | (c & 63)); n = 2; }
    else if (c < 0x10000) { b[0] = (char)(0xE0 | (c >> 12)); b[1] = (char)(0x80 | ((c >> 6) & 63)); b[2] = (char)(0x80 | (c & 63)); n = 3; }
    else { b[0] = (char)(0xF0 | (c >> 18)); b[1] = (char)(0x80 | ((c >> 12) & 63)); b[2] = (char)(0x80 | ((c >> 6) & 63)); b[3] = (char)(0x80 | (c & 63)); n = 4; }
    return kb_str_new(b, n);
}

kb_int kb_fn_asc(kb_str *s, kb_int pos)
{
    if (pos == KB_ABSENT) pos = 1;
    if (pos < 1 || pos > s->len) return 0;
    return (unsigned char)s->d[pos - 1];
}

static kb_str *kb_radix(kb_int v, kb_int w, int bits, const char *digits)
{
    char b[80];
    int n = 0, i;
    kb_bits u = (kb_bits)v;
    do { b[n++] = digits[u & ((1u << bits) - 1)]; u >>= bits; } while (u && n < 70);
    while (w != KB_ABSENT && n < w && n < 70) b[n++] = digits[0];
    for (i = 0; i < n / 2; i++) { char t = b[i]; b[i] = b[n - 1 - i]; b[n - 1 - i] = t; }
    return kb_str_new(b, n);
}
kb_str *kb_fn_hex(kb_int v, kb_int w)  { return kb_radix(v, w, 4, "0123456789ABCDEF"); }
kb_str *kb_fn_bin(kb_int v, kb_int w)  { return kb_radix(v, w, 1, "01"); }
kb_str *kb_fn_zuse(kb_int v, kb_int w) { return kb_radix(v, w, 1, "0L"); }

kb_str *kb_fn_space(kb_int n)
{
    kb_str *r;
    if (n <= 0) return kb_empty;
    r = kb_str_new(NULL, n);
    memset(r->d, ' ', (size_t)n);
    return r;
}

kb_str *kb_fn_errtext(kb_int code)
{
    const char *nm = kb_errname(code);
    char b[32];
    if (nm) return kb_str_new(nm, (kb_int)strlen(nm));
    snprintf(b, sizeof b, "error %lld", (long long)code);
    return kb_str_new(b, (kb_int)strlen(b));
}

kb_str *kb_fn_platform(void)
{
#if defined(_WIN32)
    const char *p = "windows";
#elif defined(__APPLE__)
    const char *p = "macos";
#elif defined(__linux__)
    const char *p = "linux";
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    const char *p = "bsd";
#else
    const char *p = "unknown";
#endif
    return kb_str_new(p, (kb_int)strlen(p));
}

kb_str *kb_fn_command(kb_int n)
{
    if (n < 0 || n >= kb_argc) return kb_empty;
    return kb_str_new(kb_argv[n], (kb_int)strlen(kb_argv[n]));
}
kb_int kb_fn_argc(void) { return kb_argc - 1; }

/* Parse a number; *ok reports whether the whole string was a number. */
static double kb_parse(kb_str *s, int *ok, int want_int, kb_int *iv)
{
    char *end;
    const char *p = s->d;
    double r;
    while (*p == ' ' || *p == '\t') p++;
    errno = 0;
    if (want_int) {
        long long v;
        if (p[0] == '&' && (p[1] == 'H' || p[1] == 'h')) v = strtoll(p + 2, &end, 16);
        else if (p[0] == '&' && (p[1] == 'B' || p[1] == 'b')) v = strtoll(p + 2, &end, 2);
        else v = strtoll(p, &end, 10);
        *iv = (kb_int)v;
        r = (double)v;
    } else
        r = strtod(p, &end);
    while (*end == ' ' || *end == '\t') end++;
    *ok = end != p && *end == 0 && errno == 0;
    return r;
}

kb_real kb_fn_val(kb_str *s)    { int ok; kb_int iv; double r = kb_parse(s, &ok, 0, &iv); (void)ok; return isfinite(r) ? r : 0; }
kb_int  kb_fn_valint(kb_str *s) { int ok; kb_int iv = 0; kb_parse(s, &ok, 1, &iv); return iv; }
kb_int  kb_fn_parseintl(kb_str *s)
{
    int ok; kb_int iv = 0;
    kb_parse(s, &ok, 1, &iv);
    if (!ok) kb_leave(errno == ERANGE ? -9 : -6);   /* KErrOverflow / KErrArgument */
    return iv;
}
kb_real kb_fn_parsereall(kb_str *s)
{
    int ok; kb_int iv;
    double r = kb_parse(s, &ok, 0, &iv);
    if (!ok) kb_leave(-6);
    return r;
}

kb_int kb_fn_popcount(kb_int v)
{
    kb_bits u = (kb_bits)v;
    kb_int n = 0;
    while (u) { u &= u - 1; n++; }
    return n;
}

kb_int  kb_fn_abs_i(kb_int v) { return v < 0 ? kb_neg(v) : v; }
kb_real kb_fn_abs_r(kb_real v) { return fabs(v); }
kb_int  kb_fn_sgn_i(kb_int v) { return (v > 0) - (v < 0); }
kb_int  kb_fn_sgn_r(kb_real v) { return (v > 0) - (v < 0); }
kb_int  kb_fn_min_i(kb_int a, kb_int b) { return a < b ? a : b; }
kb_real kb_fn_min_r(kb_real a, kb_real b) { return a < b ? a : b; }
kb_int  kb_fn_max_i(kb_int a, kb_int b) { return a > b ? a : b; }
kb_real kb_fn_max_r(kb_real a, kb_real b) { return a > b ? a : b; }
kb_real kb_fn_sqr(kb_real v) { if (v < 0) kb_panic("KB-ARITH", 4, "SQR of negative number %g", v); return sqrt(v); }
kb_real kb_fn_log(kb_real v) { if (v <= 0) kb_panic("KB-ARITH", 4, "LOG of %g", v); return log(v); }
kb_int  kb_fn_rgb(kb_int r, kb_int g, kb_int b) { return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255); }

kb_str *kb_fn_date(void)
{
    char b[16];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    strftime(b, sizeof b, "%m-%d-%Y", tm);    /* mm-dd-yyyy */
    return kb_str_new(b, (kb_int)strlen(b));
}

kb_str *kb_fn_time(void)
{
    char b[16];
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    strftime(b, sizeof b, "%H:%M:%S", tm);
    return kb_str_new(b, (kb_int)strlen(b));
}

/* ================================================================ console: immediate mode and SYNC frame buffer */

typedef struct { char ch[4]; uint8_t len; int32_t fg, bg; } kb_cell;
static kb_cell *kb_fb, *kb_fb_prev;
static int kb_fbw, kb_fbh, kb_cx, kb_cy;
static int32_t kb_ink_fg = -1, kb_ink_bg = -1;
static double kb_frame_ms, kb_last_sync;

static void kb_ansi(const char *fmt, ...)
{
    char b[64];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    kb_raw_out(b, (size_t)n);
    kb_used_ansi = 1;
}

static void kb_fb_clear(void)
{
    int i;
    for (i = 0; i < kb_fbw * kb_fbh; i++) {
        kb_fb[i].ch[0] = ' ';
        kb_fb[i].len = 1;
        kb_fb[i].fg = kb_ink_fg;
        kb_fb[i].bg = kb_ink_bg;
    }
    kb_cx = kb_cy = 0;
}

static void kb_fb_scroll(void)
{
    int i;
    memmove(kb_fb, kb_fb + kb_fbw, (size_t)(kb_fbw * (kb_fbh - 1)) * sizeof *kb_fb);
    for (i = 0; i < kb_fbw; i++) {
        kb_cell *c = &kb_fb[(kb_fbh - 1) * kb_fbw + i];
        c->ch[0] = ' '; c->len = 1; c->fg = kb_ink_fg; c->bg = kb_ink_bg;
    }
    kb_cy = kb_fbh - 1;
}

static void kb_fb_put(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (i + len > n) len = n - i;
        if (c == '\n') { kb_cx = 0; if (++kb_cy >= kb_fbh) kb_fb_scroll(); i++; continue; }
        if (c == '\r') { kb_cx = 0; i++; continue; }
        if (kb_cx >= kb_fbw) { kb_cx = 0; if (++kb_cy >= kb_fbh) kb_fb_scroll(); }
        if (kb_cy >= 0 && kb_cy < kb_fbh && kb_cx >= 0) {
            kb_cell *cell = &kb_fb[kb_cy * kb_fbw + kb_cx];
            memcpy(cell->ch, s + i, len);
            cell->len = (uint8_t)len;
            cell->fg = kb_ink_fg;
            cell->bg = kb_ink_bg;
        }
        kb_cx++;
        i += len;
    }
    kb_col = kb_cx;
}

static void kb_sgr(int32_t fg, int32_t bg)
{
    kb_ansi("\x1b[0m");
    if (fg >= 0) kb_ansi("\x1b[38;2;%d;%d;%dm", (fg >> 16) & 255, (fg >> 8) & 255, fg & 255);
    if (bg >= 0) kb_ansi("\x1b[48;2;%d;%d;%dm", (bg >> 16) & 255, (bg >> 8) & 255, bg & 255);
}

void kb_sync_on(void)
{
    if (kb_sync_mode) return;
    kb_term_size(&kb_fbw, &kb_fbh);
    kb_fb = (kb_cell *)calloc((size_t)(kb_fbw * kb_fbh), sizeof *kb_fb);
    kb_fb_prev = (kb_cell *)calloc((size_t)(kb_fbw * kb_fbh), sizeof *kb_fb_prev);
    if (!kb_fb || !kb_fb_prev) kb_panic("KB-MEM", 9, "out of memory");
    kb_sync_mode = 1;
    kb_fb_clear();
    kb_ansi("\x1b[2J");
}

void kb_sync_off(void)
{
    if (!kb_sync_mode) return;
    kb_sync();
    kb_sync_mode = 0;
    free(kb_fb); free(kb_fb_prev);
    kb_fb = kb_fb_prev = NULL;
    kb_ansi("\x1b[%d;1H", kb_fbh);
}

void kb_sync_rate(kb_int fps) { kb_frame_ms = fps > 0 ? 1000.0 / (double)fps : 0; }

void kb_sync(void)
{
    int x, y;
    double now;
    if (kb_sync_mode) {
        int32_t cf = -2, cb = -2;
        for (y = 0; y < kb_fbh; y++) {
            kb_cell *row = kb_fb + y * kb_fbw, *old = kb_fb_prev + y * kb_fbw;
            if (memcmp(row, old, (size_t)kb_fbw * sizeof *row) == 0) continue;
            kb_ansi("\x1b[%d;1H", y + 1);
            for (x = 0; x < kb_fbw; x++) {
                if (row[x].fg != cf || row[x].bg != cb) { kb_sgr(row[x].fg, row[x].bg); cf = row[x].fg; cb = row[x].bg; }
                kb_raw_out(row[x].ch, row[x].len ? row[x].len : 1);
            }
        }
        if (cf != -2) kb_ansi("\x1b[0m");
        memcpy(kb_fb_prev, kb_fb, (size_t)(kb_fbw * kb_fbh) * sizeof *kb_fb);
    }
    fflush(stdout);
    now = kb_now_ms();
    if (kb_frame_ms > 0 && kb_last_sync > 0 && now - kb_last_sync < kb_frame_ms)
        kb_sleep_ms(kb_frame_ms - (now - kb_last_sync));
    kb_last_sync = kb_now_ms();
}

void kb_cls(void)
{
    if (kb_sync_mode) { kb_fb_clear(); return; }
    kb_sgr(kb_ink_fg, kb_ink_bg);
    kb_ansi("\x1b[2J\x1b[H");
    kb_col = 0;
}

void kb_ink(kb_int fg, kb_int bg)
{
    kb_ink_fg = (int32_t)(fg < 0 ? -1 : fg & 0xFFFFFF);
    kb_ink_bg = (int32_t)(bg < 0 ? -1 : bg & 0xFFFFFF);
    if (!kb_sync_mode) kb_sgr(kb_ink_fg, kb_ink_bg);
}

void kb_set_cursor(kb_int x, kb_int y)
{
    if (kb_sync_mode) { kb_cx = (int)x; kb_cy = (int)y; return; }
    kb_ansi("\x1b[%d;%dH", (int)y + 1, (int)x + 1);
    kb_col = (int)x;
}

void kb_text(kb_int x, kb_int y, kb_str *s)
{
    if (kb_sync_mode) {
        int sx = kb_cx, sy = kb_cy;
        if (y < 0 || y >= kb_fbh) return;
        kb_cx = (int)x; kb_cy = (int)y;
        kb_fb_put(s->d, (size_t)s->len);
        kb_cx = sx; kb_cy = sy;
        return;
    }
    kb_ansi("\x1b[s\x1b[%d;%dH", (int)y + 1, (int)x + 1);
    kb_raw_out(s->d, (size_t)s->len);
    kb_ansi("\x1b[u");
}

void kb_wait(kb_int ms) { fflush(stdout); kb_sleep_ms((double)ms); }
void kb_wait_key(void)  { kb_key_wait(); }

kb_str *kb_inkey(void)
{
    int k = kb_key_poll();
    char c;
    if (k < 0) return kb_empty;
    c = (char)k;
    return kb_str_new(&c, 1);
}

void kb_hide_cursor(void) { kb_ansi("\x1b[?25l"); kb_cursor_hidden = 1; }
void kb_show_cursor(void) { kb_ansi("\x1b[?25h"); kb_cursor_hidden = 0; }
kb_int kb_screen_width(void)  { int w, h; kb_term_size(&w, &h); return w; }
kb_int kb_screen_height(void) { int w, h; kb_term_size(&w, &h); return h; }

/* xorshift64*, so RND sequences are the same on every platform */
static kb_bits kb_rng = 0x9E3779B97F4A7C15ULL;
static kb_bits kb_rng_next(void)
{
    kb_rng ^= kb_rng >> 12;
    kb_rng ^= kb_rng << 25;
    kb_rng ^= kb_rng >> 27;
    return kb_rng * 0x2545F4914F6CDD1DULL;
}
void kb_randomize(kb_int seed) { kb_rng = (kb_bits)seed * 0x9E3779B97F4A7C15ULL + 1; if (!kb_rng) kb_rng = 1; }
kb_int kb_rnd_i(kb_int range)
{
    if (range < 0) kb_panic("KB-ARG", 2, "RND(%lld): range must not be negative", (long long)range);
    return (kb_int)(kb_rng_next() % ((kb_bits)range + 1));
}
kb_real kb_rnd_r(void) { return (double)(kb_rng_next() >> 11) / 9007199254740992.0; }

kb_int kb_timer(void) { return (kb_int)(kb_now_ms() - kb_t0); }   /* ms since the program started */

/* ================================================================ files */

#define KB_MAXFILES 64
typedef struct { FILE *f; int mode; } kb_file;
static kb_file kb_fil[KB_MAXFILES + 1];

static kb_file *kb_fslot(kb_int n)
{
    if (n < 1 || n > KB_MAXFILES) kb_panic("KB-FILE", 2, "file number %lld outside 1..%d", (long long)n, KB_MAXFILES);
    return &kb_fil[n];
}

static kb_file *kb_fopen_slot(kb_int n)
{
    kb_file *f = kb_fslot(n);
    if (!f->f) kb_panic("KB-FILE", 1, "file %lld is not open", (long long)n);
    return f;
}

static kb_int kb_errno_code(void)
{
    switch (errno) {
    case ENOENT: return -1;            /* KErrNotFound */
    case EACCES: case EPERM: return -21;
    case EEXIST: return -11;
    case ENOSPC: return -26;
    case ENOMEM: return -4;
    default: return -2;
    }
}

static void kb_open(kb_int n, kb_str *path, const char *mode, int m)
{
    kb_file *f = kb_fslot(n);
    if (f->f) kb_leave(-14);           /* KErrInUse */
    f->f = fopen(path->d, mode);
    if (!f->f) kb_leave(kb_errno_code());
    f->mode = m;
}

void kb_open_read(kb_int n, kb_str *path) { kb_open(n, path, "rb", 1); }
void kb_open_write(kb_int n, kb_str *path)
{
    if (kb_file_exist(path)) kb_leave(-11);   /* OPEN TO WRITE never overwrites */
    kb_open(n, path, "wb", 2);
}
void kb_open_append(kb_int n, kb_str *path) { kb_open(n, path, "ab", 2); }

void kb_read_string(kb_int n, kb_str **v)
{
    kb_file *f = kb_fopen_slot(n);
    char buf[512];
    kb_str *acc = kb_empty;
    int got = 0;
    if (f->mode != 1) kb_panic("KB-FILE", 3, "file %lld is not open for reading", (long long)n);
    for (;;) {
        size_t len;
        kb_str *t;
        if (!fgets(buf, sizeof buf, f->f)) break;
        got = 1;
        len = strlen(buf);
        t = kb_str_cat(acc, kb_ts(kb_str_new(buf, (kb_int)len)));
        kb_str_release(acc);
        acc = t;
        if (len && buf[len - 1] == '\n') break;
    }
    if (!got) kb_leave(-25);           /* KErrEof */
    kb_ts(acc);
    {
        kb_int l = acc->len;
        while (l && (acc->d[l - 1] == '\n' || acc->d[l - 1] == '\r')) l--;
        kb_str_set(v, kb_ts(kb_str_new(acc->d, l)));
    }
}

void kb_write_string(kb_int n, kb_str *s)
{
    kb_file *f = kb_fopen_slot(n);
    if (f->mode != 2) kb_panic("KB-FILE", 3, "file %lld is not open for writing", (long long)n);
    if (fwrite(s->d, 1, (size_t)s->len, f->f) != (size_t)s->len || fputc('\n', f->f) == EOF) kb_leave(-23);
}

void kb_close_file(kb_int n)
{
    kb_file *f = kb_fopen_slot(n);
    fclose(f->f);
    f->f = NULL;
    f->mode = 0;
}

int kb_file_open(kb_int n) { return n >= 1 && n <= KB_MAXFILES && kb_fil[n].f != NULL; }

int kb_file_exist(kb_str *path)
{
    FILE *f = fopen(path->d, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int kb_file_end(kb_int n)
{
    kb_file *f = kb_fopen_slot(n);
    int c = fgetc(f->f);
    if (c == EOF) return 1;
    ungetc(c, f->f);
    return 0;
}

void kb_delete_file(kb_str *path) { if (remove(path->d) != 0) kb_leave(kb_errno_code()); }

/* ================================================================ memblocks */

#define KB_MAXMEM 1024
typedef struct { unsigned char *p; kb_int size; } kb_mem;
static kb_mem kb_mb[KB_MAXMEM + 1];

static kb_mem *kb_mslot(kb_int n)
{
    if (n < 1 || n > KB_MAXMEM) kb_panic("KB-MEM", 3, "memblock number %lld outside 1..%d", (long long)n, KB_MAXMEM);
    return &kb_mb[n];
}

static kb_mem *kb_mget(kb_int n, kb_int pos, kb_int len)
{
    kb_mem *m = kb_mslot(n);
    if (!m->p) kb_panic("KB-MEM", 1, "memblock %lld does not exist", (long long)n);
    if (pos < 0 || len < 0 || pos + len > m->size)
        kb_panic("KB-MEM", 2, "position %lld (+%lld) outside memblock %lld of %lld bytes",
                 (long long)pos, (long long)len, (long long)n, (long long)m->size);
    return m;
}

void kb_make_memblock(kb_int n, kb_int size)
{
    kb_mem *m = kb_mslot(n);
    if (m->p) kb_leave(-11);           /* KErrAlreadyExists */
    if (size <= 0) kb_leave(-6);       /* KErrArgument */
    m->p = (unsigned char *)calloc(1, (size_t)size);
    if (!m->p) kb_leave(-4);
    m->size = size;
}

void kb_delete_memblock(kb_int n)
{
    kb_mem *m = kb_mslot(n);
    if (!m->p) kb_panic("KB-MEM", 1, "memblock %lld does not exist", (long long)n);
    free(m->p);
    m->p = NULL;
    m->size = 0;
}

int kb_memblock_exist(kb_int n) { return n >= 1 && n <= KB_MAXMEM && kb_mb[n].p != NULL; }
kb_int kb_memblock_size(kb_int n) { return kb_mget(n, 0, 0)->size; }
kb_int kb_memblock_byte(kb_int n, kb_int pos) { return kb_mget(n, pos, 1)->p[pos]; }
void kb_write_memblock_byte(kb_int n, kb_int pos, kb_int v) { kb_mget(n, pos, 1)->p[pos] = (unsigned char)v; }

kb_int kb_memblock_dword(kb_int n, kb_int pos)
{
    unsigned char *p = kb_mget(n, pos, 4)->p + pos;
    return (kb_int)((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
}

void kb_write_memblock_dword(kb_int n, kb_int pos, kb_int v)
{
    unsigned char *p = kb_mget(n, pos, 4)->p + pos;
    p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24);
}

/* bit addressing: bit k of the block is bit (k mod 8) of byte (k div 8) */
kb_int kb_memblock_bits(kb_int n, kb_int bitpos, kb_int width)
{
    kb_mem *m;
    kb_bits r = 0;
    kb_int i;
    if (width < 1 || width > 64) kb_panic("KB-MEM", 4, "bit width %lld outside 1..64", (long long)width);
    if (bitpos < 0) kb_panic("KB-MEM", 2, "negative bit position");
    m = kb_mget(n, bitpos / 8, (bitpos + width + 7) / 8 - bitpos / 8);
    for (i = 0; i < width; i++) {
        kb_int b = bitpos + i;
        r |= (kb_bits)((m->p[b >> 3] >> (b & 7)) & 1) << i;
    }
    return (kb_int)r;
}

void kb_write_memblock_bits(kb_int n, kb_int bitpos, kb_int width, kb_int v)
{
    kb_mem *m;
    kb_int i;
    if (width < 1 || width > 64) kb_panic("KB-MEM", 4, "bit width %lld outside 1..64", (long long)width);
    if (bitpos < 0) kb_panic("KB-MEM", 2, "negative bit position");
    m = kb_mget(n, bitpos / 8, (bitpos + width + 7) / 8 - bitpos / 8);
    for (i = 0; i < width; i++) {
        kb_int b = bitpos + i;
        if (((kb_bits)v >> i) & 1) m->p[b >> 3] |= (unsigned char)(1u << (b & 7));
        else m->p[b >> 3] &= (unsigned char)~(1u << (b & 7));
    }
}

void kb_copy_memblock(kb_int from, kb_int to, kb_int pfrom, kb_int pto, kb_int bytes)
{
    kb_mem *a = kb_mget(from, pfrom, bytes), *b = kb_mget(to, pto, bytes);
    memmove(b->p + pto, a->p + pfrom, (size_t)bytes);
}
