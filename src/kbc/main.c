/*
 * main.c - the kbc driver.
 * Copyright (c) 2026 vanishingcrystals
 *
 * kbc reads a .kb program, writes C, and hands that C plus the runtime to
 * a C compiler.  The runtime sources are embedded in kbc itself, so the
 * only outside requirement is a C99 compiler: gcc, clang, MinGW-w64 or
 * TinyCC.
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
#include "kb.h"
#include <errno.h>
#include <time.h>

#ifdef _WIN32
#  include <windows.h>
#  include <direct.h>
#  include <process.h>
#  define KB_HOST_WIN 1
#else
#  include <unistd.h>
#  include <sys/stat.h>
#  include <sys/wait.h>
#  define KB_HOST_WIN 0
#endif

extern const char kb_embedded_rt_h[];
extern const char kb_embedded_rt_c[];

static void usage(void)
{
    printf("kalkulBASIC compiler %s\n\n"
           "usage: kbc [options] file.kb [-- program arguments]\n\n"
           "  -x <file>       name of the executable (default: the source name)\n"
           "  -run            build into a temporary directory, run, then clean up\n"
           "  -check          check the program only; no C compiler needed\n"
           "  -emit-c <file>  write the generated C and stop\n"
           "  -keep           keep the generated C next to the executable\n"
           "  -target <t>     linux, win64, win32, macos or bsd (default: this machine)\n"
           "  -cc <command>   C compiler to use (default: $KB_CC, then cc, gcc, clang, tcc)\n"
           "  -Wc <flags>     extra flags for the C compiler\n"
           "  -O <n>          optimisation level for the C compiler (default 2)\n"
           "  -g              build with debug information; #line directives map the\n"
           "                  generated C back to .kb lines for GDB\n"
           "  -modules <dir>  build module by module in <dir>: one object per source\n"
           "                  file, recompiled only when its code changes\n"
           "  -d <NAME>       #DEFINE NAME for #IFDEF\n"
           "  -i <dir>        add an #INCLUDE search directory\n"
           "  -nolines        no line tracking (panics then report no line)\n"
           "  -zeilen         print the source with ZUSE blocks expanded to linear form\n"
           "  -keywords       print the keyword list for editors (NAME=help=params)\n"
           "  -runtime <dir>  use kbrt.c and kbrt.h from <dir> instead of the built-in copy\n"
           "  -v              show the C compiler command\n"
           "  -version        print the version\n", KBC_VERSION);
}

static int write_file(const char *path, const char *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    if (fwrite(data, 1, n, f) != n) { fclose(f); return 0; }
    return fclose(f) == 0;
}

static char *make_tmpdir(void)
{
#ifdef _WIN32
    char base[MAX_PATH];
    int i;
    DWORD n = GetTempPathA(MAX_PATH, base);
    if (!n) strcpy(base, ".\\");
    for (i = 0; i < 1000; i++) {
        char *d = fmt("%skbc_%lu_%d", base, (unsigned long)GetCurrentProcessId(), i);
        if (_mkdir(d) == 0) return d;
    }
    return NULL;
#else
    const char *t = getenv("TMPDIR");
    char *tmpl = fmt("%s/kbc_XXXXXX", t && *t ? t : "/tmp");
    return mkdtemp(tmpl) ? tmpl : NULL;
#endif
}

static void remove_dir(const char *d)
{
#ifdef _WIN32
    _rmdir(d);
#else
    rmdir(d);
#endif
}

static int shell_ok(const char *cmd)
{
    int rc = system(cmd);
#ifndef _WIN32
    if (rc != -1 && WIFEXITED(rc)) rc = WEXITSTATUS(rc);
#endif
    return rc;
}

static int file_exists(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

static char *quote(const char *s);

/* -cc may name a program on the PATH, a command with options, or the full
   path of a compiler; only the last is quoted, so that a compiler installed
   under "Program Files" works */
static const char *cc_word(const char *cc)
{
    if (cc[0] != '"' && strchr(cc, ' ') && file_exists(cc)) return quote(cc);
    return cc;
}

#ifdef _WIN32
#  define KB_NULDEV "NUL"
#else
#  define KB_NULDEV "/dev/null"
#endif

static int run_cmd(const char *cmd, int verbose)
{
    if (verbose) fprintf(stderr, "%s\n", cmd);
#ifdef _WIN32
    /* cmd.exe drops the first and last quote of a command line that
       starts with one; wrapping it once more keeps the inner quotes */
    return shell_ok(fmt("\"%s\"", cmd));
#else
    return shell_ok(cmd);
#endif
}

static int have_cc(const char *cc)
{
    return run_cmd(fmt("%s -v >" KB_NULDEV " 2>&1", cc_word(cc)), 0) == 0;
}

static char *read_file_all(const char *path)
{
    FILE *f = fopen(path, "rb");
    Buf b = {0, 0, 0};
    char tmp[4096];
    size_t n;
    if (!f) return NULL;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) bputn(&b, tmp, n);
    fclose(f);
    if (!b.s) bput(&b, "");
    return b.s;
}

/* write a file only when its contents change, so that the time stamps of
   files that are not touched stay as they were */
static int update_file(const char *path, const char *data)
{
    char *old = read_file_all(path);
    int same = old && strcmp(old, data) == 0;
    free(old);
    if (same) return 1;
    return write_file(path, data, strlen(data));
}

/* An object is reused when the signature file next to it records the same
   hash of compiler command, kbc version and C text. */
static int object_current(const char *obj, const char *sig, uint64_t h)
{
    char *s;
    int ok;
    if (!file_exists(obj)) return 0;
    s = read_file_all(sig);
    ok = s && strtoull(s, NULL, 16) == h;
    free(s);
    return ok;
}

static void record_object(const char *sig, uint64_t h)
{
    char *t = fmt("%016llx\n", (unsigned long long)h);
    write_file(sig, t, strlen(t));
}

static int make_dirs(const char *d)
{
    char *p = xstrdup(d), *q;
    for (q = p + 1; *q; q++) {
        if (*q == '/' || *q == '\\') {
            char c = *q;
            *q = 0;
#ifdef _WIN32
            _mkdir(p);
#else
            mkdir(p, 0777);
#endif
            *q = c;
        }
    }
#ifdef _WIN32
    _mkdir(p);
#else
    mkdir(p, 0777);
#endif
    free(p);
    return 1;
}

static char *quote(const char *s)
{
    Buf b = {0, 0, 0};
    bput(&b, "\"");
    for (; *s; s++) {
        if (*s == '"') bput(&b, "\\\"");
        else bputn(&b, s, 1);
    }
    bput(&b, "\"");
    return b.s;
}

static char *strip_ext(const char *p)
{
    char *r = xstrdup(p);
    char *dot = strrchr(r, '.');
    char *sl = strrchr(r, '/');
    char *bs = strrchr(r, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (dot && (!sl || dot > sl)) *dot = 0;
    return r;
}

int main(int argc, char **argv)
{
    const char *src = NULL, *exe = NULL, *emit_c = NULL, *cc = NULL, *target = NULL, *rtdir = NULL, *moddir = NULL;
    const char *wc = "";
    int run = 0, check = 0, keep = 0, verbose = 0, opt = 2, debug = 0, zeilen = 0, nolines = 0;
    int i, prog_argc = 0, rc;
    char **prog_argv = NULL;
    const char **defs = NULL;
    char **incs = NULL;
    int ndefs = 0, nincs = 0;
    LexOpts lo;
    GenOpts go;
    TokVec toks = {0, 0, 0};
    Program *prog;
    Buf c = {0, 0, 0};
    int target_win;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
#define NEXT() (i + 1 < argc ? argv[++i] : (fprintf(stderr, "kbc: %s needs a value\n", a), exit(1), ""))
        if (strcmp(a, "--") == 0) { prog_argv = argv + i + 1; prog_argc = argc - i - 1; break; }
        else if (strcmp(a, "-x") == 0) exe = NEXT();
        else if (strcmp(a, "-run") == 0) run = 1;
        else if (strcmp(a, "-check") == 0) check = 1;
        else if (strcmp(a, "-emit-c") == 0) emit_c = NEXT();
        else if (strcmp(a, "-keep") == 0) keep = 1;
        else if (strcmp(a, "-target") == 0) target = NEXT();
        else if (strcmp(a, "-cc") == 0) cc = NEXT();
        else if (strcmp(a, "-Wc") == 0) wc = NEXT();
        else if (strcmp(a, "-O") == 0) opt = atoi(NEXT());
        else if (strncmp(a, "-O", 2) == 0 && a[2]) opt = atoi(a + 2);
        else if (strcmp(a, "-g") == 0) debug = 1;
        else if (strcmp(a, "-d") == 0) { defs = xrealloc(defs, sizeof(char *) * (size_t)(ndefs + 1)); defs[ndefs++] = NEXT(); }
        else if (strcmp(a, "-i") == 0) { incs = xrealloc(incs, sizeof(char *) * (size_t)(nincs + 1)); incs[nincs++] = (char *)NEXT(); }
        else if (strcmp(a, "-nolines") == 0) nolines = 1;
        else if (strcmp(a, "-zeilen") == 0) zeilen = 1;
        else if (strcmp(a, "-keywords") == 0) { dump_keywords(stdout); return 0; }
        else if (strcmp(a, "-runtime") == 0) rtdir = NEXT();
        else if (strcmp(a, "-modules") == 0) moddir = NEXT();
        else if (strcmp(a, "-v") == 0) verbose = 1;
        else if (strcmp(a, "-version") == 0 || strcmp(a, "--version") == 0) { printf("kbc %s (kalkulBASIC)\nCopyright (c) 2026 vanishingcrystals\n", KBC_VERSION); return 0; }
        else if (strcmp(a, "-h") == 0 || strcmp(a, "-help") == 0 || strcmp(a, "--help") == 0) { usage(); return 0; }
        else if (a[0] == '-') { fprintf(stderr, "kbc: unknown option %s (try -help)\n", a); return 1; }
        else if (!src) src = a;
        else { fprintf(stderr, "kbc: only one source file, please (%s)\n", a); return 1; }
#undef NEXT
    }
    if (!src) { usage(); return 1; }

    if (zeilen) {
        char *s = zuse_expand_file(src);
        if (!s) { fprintf(stderr, "kbc: cannot read \"%s\"\n", src); return 1; }
        fputs(s, stdout);
        return kb_errors ? 1 : 0;
    }

    memset(&lo, 0, sizeof lo);
    if (!target) target = KB_HOST_WIN ? "win64" :
#if defined(__APPLE__)
        "macos";
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
        "bsd";
#else
        "linux";
#endif
    target_win = strcmp(target, "win64") == 0 || strcmp(target, "win32") == 0;
    if (!target_win && strcmp(target, "linux") && strcmp(target, "macos") && strcmp(target, "bsd")) {
        fprintf(stderr, "kbc: unknown target %s (linux, win64, win32, macos, bsd)\n", target);
        return 1;
    }
    lo.target_win = target_win;
    lo.target_mac = strcmp(target, "macos") == 0;
    lo.target_linux = strcmp(target, "linux") == 0;
    lo.target_bsd = strcmp(target, "bsd") == 0;
    lo.defines = defs;
    lo.ndefines = ndefs;
    lo.incdirs = incs;
    lo.nincdirs = nincs;

    if (lex_program(src, &toks, &lo) < 0) return 1;
    if (kb_errors) { fprintf(stderr, "kbc: %d error(s)\n", kb_errors); return 1; }
    prog = parse_program(&toks);
    if (kb_errors) { fprintf(stderr, "kbc: %d error(s)\n", kb_errors); return 1; }
    memset(&go, 0, sizeof go);
    go.target_win = target_win;
    go.no_line_info = nolines;
    go.debug_lines = debug && !nolines;
    go.split = moddir != NULL && !emit_c && !check;
    if (gen_program(prog, src, &c, &go) < 0 || kb_errors) { fprintf(stderr, "kbc: %d error(s)\n", kb_errors); return 1; }
    if (check) {
        if (kb_warnings) fprintf(stderr, "kbc: %d warning(s)\n", kb_warnings);
        return 0;
    }
    if (emit_c) {
        if (!write_file(emit_c, c.s, c.n)) { fprintf(stderr, "kbc: cannot write %s\n", emit_c); return 1; }
        return 0;
    }

    /* pick a C compiler */
    if (!cc) cc = getenv("KB_CC");
    if (!cc || !*cc) {
        static const char *native[] = { "cc", "gcc", "clang", "tcc", NULL };
        static const char *w64[] = { "x86_64-w64-mingw32-gcc", "gcc", NULL };
        static const char *w32[] = { "i686-w64-mingw32-gcc", "gcc", NULL };
        const char **list = native;
        if (target_win && !KB_HOST_WIN) list = strcmp(target, "win32") == 0 ? w32 : w64;
        else if (target_win) list = strcmp(target, "win32") == 0 ? w32 : (const char *[]){ "gcc", "clang", "tcc", NULL };
        for (i = 0; list[i]; i++) if (have_cc(list[i])) { cc = list[i]; break; }
        if (!cc) {
            fprintf(stderr, "kbc: no C compiler found. Install gcc, clang, MinGW-w64 or TinyCC, or name one with -cc or KB_CC.\n");
            return 1;
        }
    }

    {
        int is_tcc = strstr(cc, "tcc") != NULL;
        const char *ccq = cc_word(cc);
        const char *dbg = debug ? (is_tcc ? "-gdwarf" : "-g -O0") : fmt("-O%d", opt);
        const char *libm = (is_tcc && target_win) ? "" : "-lm";     /* TinyCC for Windows has no libm; msvcrt has it all */
        const char *cflags = fmt("-std=c99 %s %s -w", dbg, is_tcc ? "" : "-fno-strict-aliasing");
        char *tmp = make_tmpdir();
        char *out;
        if (!tmp) { fprintf(stderr, "kbc: cannot create a temporary directory\n"); return 1; }
        if (run) out = fmt("%s/%s%s", tmp, "program", target_win ? ".exe" : "");
        else if (exe) out = xstrdup(exe);
        else out = fmt("%s%s", strip_ext(src), target_win ? ".exe" : "");

        if (go.split) {
            /* module by module: kb_prog.h, m_types.c, one C file per source
               file, and the runtime, each compiled only when it changed */
            Buf h = {0, 0, 0}, objs = {0, 0, 0};
            Module *mods;
            int nmods, k, built = 0, kept = 0;
            const char *rtc_text = kb_embedded_rt_c, *rth_text = kb_embedded_rt_h;
            char *ext_c = NULL, *ext_h = NULL;
            uint64_t hh;
            make_dirs(moddir);
            gen_modules(&h, &mods, &nmods);
            if (rtdir) {
                ext_c = read_file_all(fmt("%s/kbrt.c", rtdir));
                ext_h = read_file_all(fmt("%s/kbrt.h", rtdir));
                if (!ext_c || !ext_h) { fprintf(stderr, "kbc: cannot read the runtime in %s\n", rtdir); return 1; }
                rtc_text = ext_c;
                rth_text = ext_h;
            }
            if (!update_file(fmt("%s/kbrt.h", moddir), rth_text) || !update_file(fmt("%s/kb_prog.h", moddir), h.s)) {
                fprintf(stderr, "kbc: cannot write into %s\n", moddir);
                return 1;
            }
            hh = hash_text(0, KBC_VERSION, strlen(KBC_VERSION));
            hh = hash_text(hh, cc, strlen(cc));
            hh = hash_text(hh, cflags, strlen(cflags));
            hh = hash_text(hh, wc, strlen(wc));
            hh = hash_text(hh, rth_text, strlen(rth_text));
            /* the runtime does not depend on the program */
            {
                char *o = fmt("%s/kbrt.o", moddir), *sg = fmt("%s/kbrt.sig", moddir);
                uint64_t hr = hash_text(hh, rtc_text, strlen(rtc_text));
                if (!object_current(o, sg, hr)) {
                    char *c = fmt("%s/kbrt.c", moddir);
                    update_file(c, rtc_text);
                    if (run_cmd(fmt("%s %s -I%s %s -c %s -o %s", ccq, cflags, quote(moddir), wc, quote(c), quote(o)), verbose) != 0) {
                        fprintf(stderr, "kbc: the C compiler (%s) failed on the runtime\n", cc);
                        return 1;
                    }
                    record_object(sg, hr);
                    built++;
                } else kept++;
                bprintf(&objs, " %s", quote(o));
            }
            hh = hash_text(hh, h.s, h.n);
            for (k = 0; k < nmods; k++) {
                char *c = fmt("%s/%s.c", moddir, mods[k].name);
                char *o = fmt("%s/%s.o", moddir, mods[k].name);
                char *sg = fmt("%s/%s.sig", moddir, mods[k].name);
                uint64_t hm = hash_text(hh, mods[k].text.s, mods[k].text.n);
                if (!update_file(c, mods[k].text.s)) { fprintf(stderr, "kbc: cannot write %s\n", c); return 1; }
                if (!object_current(o, sg, hm)) {
                    remove(sg);
                    if (run_cmd(fmt("%s %s -I%s %s -c %s -o %s", ccq, cflags, quote(moddir), wc, quote(c), quote(o)), verbose) != 0) {
                        fprintf(stderr, "kbc: the C compiler (%s) failed on %s. This is a kbc bug if the program had no errors.\n", cc, c);
                        return 1;
                    }
                    record_object(sg, hm);
                    built++;
                } else kept++;
                bprintf(&objs, " %s", quote(o));
            }
            fprintf(stderr, "kbc: %d module(s) compiled, %d up to date\n", built, kept);
            rc = run_cmd(fmt("%s %s %s -o %s%s %s", ccq, debug ? dbg : "", wc, quote(out), objs.s, libm), verbose);
            if (rc != 0) {
                fprintf(stderr, "kbc: linking failed (%s)\n", cc);
                remove_dir(tmp);
                return 1;
            }
        } else {
            char *cfile, *rth, *rtc, *cmd;
            if (rtdir) {
                rth = fmt("%s/kbrt.h", rtdir);
                rtc = fmt("%s/kbrt.c", rtdir);
            } else {
                rth = fmt("%s/kbrt.h", tmp);
                rtc = fmt("%s/kbrt.c", tmp);
                if (!write_file(rth, kb_embedded_rt_h, strlen(kb_embedded_rt_h)) ||
                    !write_file(rtc, kb_embedded_rt_c, strlen(kb_embedded_rt_c))) {
                    fprintf(stderr, "kbc: cannot write the runtime into %s\n", tmp);
                    return 1;
                }
            }
            cfile = keep && !run ? fmt("%s.c", strip_ext(out)) : fmt("%s/program.c", tmp);
            if (!write_file(cfile, c.s, c.n)) { fprintf(stderr, "kbc: cannot write %s\n", cfile); return 1; }
            cmd = fmt("%s %s -I%s %s %s %s -o %s %s",
                      ccq, cflags, quote(rtdir ? rtdir : tmp), quote(cfile), quote(rtc), wc, quote(out), libm);
            rc = run_cmd(cmd, verbose);
            if (!rtdir) { remove(rth); remove(rtc); }
            if (!(keep && !run)) remove(cfile);
            if (rc != 0) {
                fprintf(stderr, "kbc: the C compiler (%s) failed. This is a kbc bug if the program had no errors; "
                                "-emit-c shows the generated code.\n", cc);
                remove_dir(tmp);
                return 1;
            }
        }
        if (kb_warnings) fprintf(stderr, "kbc: %d warning(s)\n", kb_warnings);
        if (run) {
            Buf rcmd = {0, 0, 0};
            bput(&rcmd, quote(out));
            for (i = 0; i < prog_argc; i++) { bput(&rcmd, " "); bput(&rcmd, quote(prog_argv[i])); }
            rc = run_cmd(rcmd.s, 0);
            remove(out);
            remove_dir(tmp);
            return rc;
        }
        remove_dir(tmp);
    }
    return 0;
}
