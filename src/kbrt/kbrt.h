/*
 * kbrt.h - kalkuelBASIC runtime library interface.
 *
 * Every program produced by kbc is a C translation unit that includes this
 * header and is linked with kbrt.c.  Nothing in here is meant to be called
 * by hand, but it is kept readable on purpose: when the generated code does
 * something surprising, this is the file to read.
 */
#ifndef KBRT_H
#define KBRT_H

#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>
#include <math.h>

typedef int64_t  kb_int;
typedef double   kb_real;
typedef uint64_t kb_bits;

#if defined(__GNUC__) || defined(__clang__)
#  define KB_NORETURN __attribute__((noreturn))
#else
#  define KB_NORETURN
#endif

#define KB_ABSENT INT64_MIN          /* marker for an omitted optional argument */
#define KB_REQUEST_PENDING (-2147483647LL)

/* ---------------------------------------------------------------- position */
extern int kb_fl, kb_ln;             /* source file index and line */
extern const char *const *kb_files;  /* file names, set by generated main */
#define KB_AT(f, l) (kb_fl = (f), kb_ln = (l))

/* ---------------------------------------------------------------- panics */
KB_NORETURN void kb_panic(const char *cat, kb_int reason, const char *fmt, ...);
KB_NORETURN void kb_end(kb_int code);

/* ---------------------------------------------------------------- strings */
typedef struct kb_str { int32_t rc; int32_t len; char d[1]; } kb_str;
/* A literal: same layout as kb_str, immortal (rc < 0). */
#define KB_LIT(name, text) \
    static struct { int32_t rc; int32_t len; char d[sizeof(text)]; } name = { -1, (int32_t)(sizeof(text) - 1), text }
#define KB_S(lit) ((kb_str *)(void *)&(lit))

extern kb_str *const kb_empty;
kb_str *kb_str_new(const char *s, kb_int len);
kb_str *kb_str_retain(kb_str *s);
void    kb_str_release(kb_str *s);
void    kb_str_set(kb_str **dst, kb_str *v);
void    kb_str_setmax(kb_str **dst, kb_str *v, kb_int max);   /* TBUF(n) */
kb_str *kb_str_cat(kb_str *a, kb_str *b);
int     kb_str_cmp(kb_str *a, kb_str *b);
kb_str *kb_str_i(kb_int v);
kb_str *kb_str_r(kb_real v);
kb_str *kb_str_b(int v);

/* ---------------------------------------------------------------- temporaries */
size_t  kb_pool_mark(void);
void    kb_pool_flush(size_t mark);
kb_str *kb_ts(kb_str *s);            /* hand a +1 string to the pool */
struct kb_arr *kb_ta(struct kb_arr *a);
struct kb_obj *kb_to(struct kb_obj *o);

/* ---------------------------------------------------------------- arithmetic */
KB_NORETURN void kb_overflow(void);
KB_NORETURN void kb_divzero(void);

#if defined(__GNUC__) && !defined(__TINYC__)
static inline kb_int kb_add(kb_int a, kb_int b) { kb_int r; if (__builtin_add_overflow(a, b, &r)) kb_overflow(); return r; }
static inline kb_int kb_sub(kb_int a, kb_int b) { kb_int r; if (__builtin_sub_overflow(a, b, &r)) kb_overflow(); return r; }
static inline kb_int kb_mul(kb_int a, kb_int b) { kb_int r; if (__builtin_mul_overflow(a, b, &r)) kb_overflow(); return r; }
#else
static inline kb_int kb_add(kb_int a, kb_int b) { if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) kb_overflow(); return a + b; }
static inline kb_int kb_sub(kb_int a, kb_int b) { if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) kb_overflow(); return a - b; }
static inline kb_int kb_mul(kb_int a, kb_int b)
{
    if (a == 0 || b == 0) return 0;
    if ((a == -1 && b == INT64_MIN) || (b == -1 && a == INT64_MIN)) kb_overflow();
    if (a > 0 ? (b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a)
              : (b > 0 ? a < INT64_MIN / b : a < INT64_MAX / b)) kb_overflow();
    return a * b;
}
#endif
static inline kb_int kb_neg(kb_int a) { if (a == INT64_MIN) kb_overflow(); return -a; }
static inline kb_int kb_idiv(kb_int a, kb_int b) { if (b == 0) kb_divzero(); if (a == INT64_MIN && b == -1) kb_overflow(); return a / b; }
static inline kb_int kb_imod(kb_int a, kb_int b) { if (b == 0) kb_divzero(); if (b == -1) return 0; return a % b; }
static inline kb_bits kb_bdiv(kb_bits a, kb_bits b) { if (b == 0) kb_divzero(); return a / b; }
static inline kb_bits kb_bmod(kb_bits a, kb_bits b) { if (b == 0) kb_divzero(); return a % b; }
#define KB_MASK(n) ((n) >= 64 ? ~(kb_bits)0 : (((kb_bits)1 << (n)) - 1))
static inline kb_int  kb_shl(kb_int a, kb_int n) { return (n < 0 || n > 63) ? 0 : (kb_int)((kb_bits)a << n); }
static inline kb_int  kb_shr(kb_int a, kb_int n) { return (n < 0 || n > 63) ? (a < 0 ? -1 : 0) : (a >> n); }
static inline kb_bits kb_bshl(kb_bits a, kb_int n) { return (n < 0 || n > 63) ? 0 : a << n; }
static inline kb_bits kb_bshr(kb_bits a, kb_int n) { return (n < 0 || n > 63) ? 0 : a >> n; }
kb_bits kb_bitget(kb_bits v, kb_int hi, kb_int lo, int width);
kb_bits kb_bitput(kb_bits v, kb_int hi, kb_int lo, kb_bits x, int width);
/* an unsigned 64-bit word against an INTEGER, by value: -1, 0 or 1 */
static inline int kb_bwcmp(kb_bits w, kb_int i) { if (i < 0) return 1; return w < (kb_bits)i ? -1 : w > (kb_bits)i; }
kb_int  kb_cint(kb_real r);
kb_int  kb_floor(kb_real r);
kb_int  kb_fix(kb_real r);

/* ---------------------------------------------------------------- arrays */
typedef struct kb_etype {
    size_t size;
    int    kind;                       /* 0 plain, 1 string, 2 object, 3 record */
    void (*copy)(void *dst, const void *src);
    void (*release)(void *p);
    const char *name;
    void (*init)(void *p);             /* records: set fields to their empty values */
} kb_etype;
typedef struct kb_arr {
    int32_t rc;
    int32_t rank;
    kb_int  dim[4];                    /* element counts per dimension */
    kb_int  count;
    const kb_etype *et;
    char   *data;
} kb_arr;
extern const kb_etype kb_et_int, kb_et_real, kb_et_bool, kb_et_bits, kb_et_str, kb_et_obj;
/* arrays of narrow BITS(n) are packed into the smallest unsigned type that holds n bits */
extern const kb_etype kb_et_bits8, kb_et_bits16, kb_et_bits32;

kb_arr *kb_arr_new(const kb_etype *et, int rank, kb_int d0, kb_int d1, kb_int d2, kb_int d3);
kb_arr *kb_arr_retain(kb_arr *a);
void    kb_arr_release(kb_arr *a);
kb_arr *kb_arr_copy(kb_arr *a);
void    kb_arr_assign(kb_arr **dst, kb_arr *src);        /* value semantics: deep copy */
void    kb_arr_move(kb_arr **dst, kb_arr *owned);        /* takes a +1 array */
void    kb_arr_redim(kb_arr **a, const kb_etype *et, int rank, kb_int d0, kb_int d1, kb_int d2, kb_int d3, int preserve);
void   *kb_at1(kb_arr *a, kb_int i);
void   *kb_at2(kb_arr *a, kb_int i, kb_int j);
void   *kb_at3(kb_arr *a, kb_int i, kb_int j, kb_int k);
void   *kb_at4(kb_arr *a, kb_int i, kb_int j, kb_int k, kb_int l);
kb_int  kb_ubound(kb_arr *a, kb_int dim);
kb_int  kb_ncomp(kb_arr *a);
kb_arr *kb_arr_push(kb_arr *a, const void *elem);        /* used by HAT / HATHAT */

/* ---------------------------------------------------------------- objects */
typedef struct kb_class kb_class;
typedef void (*kb_fn)(void);          /* generic method pointer, cast at the call */
typedef struct kb_obj {
    const kb_class *cls;
    int32_t rc;
    uint8_t dead, tracked;
    uint16_t pad;
} kb_obj;
struct kb_class {
    const char     *name;
    const kb_class *parent;
    size_t          size;
    int             nslots;
    const kb_fn    *vt;                /* slot 0: destroy chain */
    const char *const *vtnames;
    int             kind;              /* 'C' class, 'R' handle, 'A' active */
    int             priority;
    const char *const *ifaces;         /* NULL terminated */
    void          (*fields)(kb_obj *); /* releases fields, own and inherited */
};
kb_obj *kb_obj_new(const kb_class *cls);
kb_obj *kb_obj_retain(kb_obj *o);
void    kb_obj_release(kb_obj *o);
void    kb_obj_set(kb_obj **dst, kb_obj *v);
kb_obj *kb_chk(kb_obj *o);
void    kb_obj_delete(kb_obj *o);
kb_fn   kb_vt(kb_obj *o, int slot);
kb_fn   kb_byname(kb_obj *o, const char *name);
int     kb_implements(kb_obj *o, const char *iface);
kb_obj *kb_cast(kb_obj *o, const kb_class *cls);           /* checked down-cast */
extern const kb_class kb_cls_CBase, kb_cls_CActive;
void    kbd_CBase(kb_obj *o);
void    kbd_CActive(kb_obj *o);

/* ---------------------------------------------------------------- leaves & cleanup */
typedef struct kb_trap {
    jmp_buf jb;
    struct kb_trap *prev;
    int     cs;
    size_t  pool;
    kb_int  code;
    int     fl, ln;
} kb_trap;
void kb_trap_enter(kb_trap *t);
void kb_trap_ok(kb_trap *t);          /* normal end of a TRAP body */
void kb_trap_drop(kb_trap *t);        /* leaving a TRAP body by RETURN/FIN/EXIT */
KB_NORETURN void kb_leave(kb_int code);
void kb_leave_if_error(kb_int code);
KB_NORETURN void kb_uncaught(kb_int code);

void    kb_cs_push_obj(kb_obj *o);
void    kb_cs_push_file(kb_int n);
void    kb_cs_push_mem(kb_int n);
void    kb_cs_pop(kb_int n);
void    kb_cs_popdestroy(kb_int n);
int     kb_cs_depth(void);
void    kb_cs_check(int depth, const char *routine);
void    kb_cs_check_lc(int depth, kb_obj *result, const char *routine);

void kb_heap_mark(void);
void kb_heap_markend(kb_int expected);

/* ---------------------------------------------------------------- active objects */
typedef struct kb_active {
    kb_obj  hdr;
    kb_int  iStatus;
    int     active;
    int     pending;                   /* 0 none, 1 timer, 2 key, 3 completed */
    double  due;
    struct kb_active *next;
    long    seq;
} kb_active;
void kb_ao_setactive(kb_obj *o);
void kb_ao_cancel(kb_obj *o);
int  kb_ao_isactive(kb_obj *o);
void kb_ao_after(kb_obj *o, kb_int ms);
void kb_ao_reqkey(kb_obj *o);
void kb_ao_complete(kb_obj *o, kb_int code);
void kb_sched_start(void);
void kb_sched_stop(void);

/* ---------------------------------------------------------------- program */
void kb_init(int argc, char **argv);
void kb_finish(void);
const char *kb_errname(kb_int code);

/* ---------------------------------------------------------------- PRINT / INPUT */
void kb_pr_i(kb_int v);
void kb_pr_r(kb_real v);
void kb_pr_s(kb_str *s);
void kb_pr_b(int v);
void kb_pr_tab(void);
void kb_pr_nl(void);
void kb_in_prompt(kb_str *prompt, int question);
void kb_in_i(kb_int *v);
void kb_in_r(kb_real *v);
void kb_in_s(kb_str **v);

/* ---------------------------------------------------------------- builtin functions */
kb_int  kb_fn_len(kb_str *s);
kb_str *kb_fn_left(kb_str *s, kb_int n);
kb_str *kb_fn_right(kb_str *s, kb_int n);
kb_str *kb_fn_mid(kb_str *s, kb_int start, kb_int n);
kb_str *kb_fn_ucase(kb_str *s);
kb_str *kb_fn_lcase(kb_str *s);
kb_str *kb_fn_ltrim(kb_str *s);
kb_str *kb_fn_rtrim(kb_str *s);
kb_str *kb_fn_trim(kb_str *s);
kb_int  kb_fn_instr(kb_int start, kb_str *s, kb_str *sub);
#define kb_fn_instr2(s, sub) kb_fn_instr(KB_ABSENT, (s), (sub))
kb_str *kb_fn_chr(kb_int c);
kb_int  kb_fn_asc(kb_str *s, kb_int pos);
kb_str *kb_fn_hex(kb_int v, kb_int w);
kb_str *kb_fn_bin(kb_int v, kb_int w);
kb_str *kb_fn_zuse(kb_int v, kb_int w);
kb_str *kb_fn_space(kb_int n);
kb_str *kb_fn_errtext(kb_int code);
kb_str *kb_fn_platform(void);
kb_str *kb_fn_command(kb_int n);
kb_int  kb_fn_argc(void);
kb_real kb_fn_val(kb_str *s);
kb_int  kb_fn_valint(kb_str *s);
kb_int  kb_fn_parseintl(kb_str *s);
kb_real kb_fn_parsereall(kb_str *s);
kb_int  kb_fn_popcount(kb_int v);
kb_int  kb_fn_ulen(kb_str *s);
kb_int  kb_fn_abs_i(kb_int v);
kb_real kb_fn_abs_r(kb_real v);
kb_int  kb_fn_sgn_i(kb_int v);
kb_int  kb_fn_sgn_r(kb_real v);
kb_int  kb_fn_min_i(kb_int a, kb_int b);
kb_real kb_fn_min_r(kb_real a, kb_real b);
kb_int  kb_fn_max_i(kb_int a, kb_int b);
kb_real kb_fn_max_r(kb_real a, kb_real b);
kb_real kb_fn_sqr(kb_real v);
kb_real kb_fn_log(kb_real v);
kb_int  kb_fn_rgb(kb_int r, kb_int g, kb_int b);
kb_str *kb_fn_date(void);
kb_str *kb_fn_time(void);

/* ---------------------------------------------------------------- command set */
void    kb_cls(void);
void    kb_ink(kb_int fg, kb_int bg);
void    kb_set_cursor(kb_int x, kb_int y);
void    kb_text(kb_int x, kb_int y, kb_str *s);
void    kb_sync_on(void);
void    kb_sync_off(void);
void    kb_sync_rate(kb_int fps);
void    kb_sync(void);
void    kb_wait(kb_int ms);
void    kb_wait_key(void);
kb_str *kb_inkey(void);
void    kb_hide_cursor(void);
void    kb_show_cursor(void);
kb_int  kb_screen_width(void);
kb_int  kb_screen_height(void);
void    kb_randomize(kb_int seed);
kb_int  kb_rnd_i(kb_int range);
kb_real kb_rnd_r(void);
kb_int  kb_timer(void);

void    kb_open_read(kb_int n, kb_str *path);
void    kb_open_write(kb_int n, kb_str *path);
void    kb_open_append(kb_int n, kb_str *path);
void    kb_read_string(kb_int n, kb_str **v);
void    kb_write_string(kb_int n, kb_str *s);
void    kb_close_file(kb_int n);
int     kb_file_exist(kb_str *path);
int     kb_file_end(kb_int n);
int     kb_file_open(kb_int n);
void    kb_delete_file(kb_str *path);

void    kb_make_memblock(kb_int n, kb_int size);
void    kb_delete_memblock(kb_int n);
int     kb_memblock_exist(kb_int n);
kb_int  kb_memblock_size(kb_int n);
kb_int  kb_memblock_byte(kb_int n, kb_int pos);
void    kb_write_memblock_byte(kb_int n, kb_int pos, kb_int v);
kb_int  kb_memblock_dword(kb_int n, kb_int pos);
void    kb_write_memblock_dword(kb_int n, kb_int pos, kb_int v);
kb_int  kb_memblock_bits(kb_int n, kb_int bitpos, kb_int width);
void    kb_write_memblock_bits(kb_int n, kb_int bitpos, kb_int width, kb_int v);
void    kb_copy_memblock(kb_int from, kb_int to, kb_int pfrom, kb_int pto, kb_int bytes);

/* ---------------------------------------------------------------- quantifier helpers */
int kb_eq_str(kb_str *a, kb_str *b);

#endif
