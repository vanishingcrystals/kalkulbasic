/* util.c - allocation, strings, buffers and diagnostics */
#if defined(__linux__) && !defined(_GNU_SOURCE)
#  define _GNU_SOURCE
#endif
#include "kb.h"
#include <ctype.h>
#include <limits.h>

int kb_errors, kb_warnings;
int kb_nofiles;
char **kb_filenames;

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("kbc: out of memory\n", stderr); exit(1); }
    return p;
}

void *xcalloc(size_t n, size_t m)
{
    void *p = calloc(n ? n : 1, m ? m : 1);
    if (!p) { fputs("kbc: out of memory\n", stderr); exit(1); }
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p) { fputs("kbc: out of memory\n", stderr); exit(1); }
    return p;
}

char *xstrndup(const char *s, size_t n)
{
    char *r = xmalloc(n + 1);
    memcpy(r, s, n);
    r[n] = 0;
    return r;
}

char *xstrdup(const char *s) { return xstrndup(s, strlen(s)); }

char *fmt(const char *f, ...)
{
    va_list ap;
    int n;
    char *r;
    va_start(ap, f);
    n = vsnprintf(NULL, 0, f, ap);
    va_end(ap);
    r = xmalloc((size_t)n + 1);
    va_start(ap, f);
    vsnprintf(r, (size_t)n + 1, f, ap);
    va_end(ap);
    return r;
}

int ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return 0;
        a++; b++;
    }
    return *a == *b;
}

char *upper(const char *s)
{
    char *r = xstrdup(s), *p;
    for (p = r; *p; p++) *p = (char)toupper((unsigned char)*p);
    return r;
}

void bputn(Buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 256;
        while (nc < b->n + n + 1) nc *= 2;
        b->s = xrealloc(b->s, nc);
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

void bput(Buf *b, const char *s) { bputn(b, s, strlen(s)); }

void bprintf(Buf *b, const char *f, ...)
{
    va_list ap;
    int n;
    char small[512];
    va_start(ap, f);
    n = vsnprintf(small, sizeof small, f, ap);
    va_end(ap);
    if (n < (int)sizeof small) { bputn(b, small, (size_t)n); return; }
    {
        char *big = xmalloc((size_t)n + 1);
        va_start(ap, f);
        vsnprintf(big, (size_t)n + 1, f, ap);
        va_end(ap);
        bputn(b, big, (size_t)n);
        free(big);
    }
}

void bfree(Buf *b) { free(b->s); b->s = NULL; b->n = b->cap = 0; }

int add_file(const char *name)
{
    kb_filenames = xrealloc(kb_filenames, sizeof(char *) * (size_t)(kb_nofiles + 1));
    kb_filenames[kb_nofiles] = xstrdup(name);
    return kb_nofiles++;
}

static void diag(const char *kind, int file, int line, const char *f, va_list ap)
{
    if (file >= 0 && file < kb_nofiles) fprintf(stderr, "%s(%d) %s: ", kb_filenames[file], line, kind);
    else fprintf(stderr, "kbc: %s: ", kind);
    vfprintf(stderr, f, ap);
    fputc('\n', stderr);
}

void error_at(int file, int line, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    diag("error", file, line, f, ap);
    va_end(ap);
    if (++kb_errors >= 50) { fputs("kbc: too many errors, giving up\n", stderr); exit(1); }
}

void warn_at(int file, int line, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    diag("warning", file, line, f, ap);
    va_end(ap);
    kb_warnings++;
}

/* the absolute form of a path, for #line directives that a debugger can
   find again whatever its working directory */
char *abs_path(const char *p)
{
#ifdef _WIN32
    char buf[4096];
    if (_fullpath(buf, p, sizeof buf)) return xstrdup(buf);
    return xstrdup(p);
#else
    char *r = realpath(p, NULL);
    if (r) {
        char *x = xstrdup(r);
        free(r);
        return x;
    }
    return xstrdup(p);
#endif
}

/* FNV-1a, 64 bit: enough to tell whether a module's C text has changed */
uint64_t hash_text(uint64_t h, const char *s, size_t n)
{
    size_t i;
    if (!h) h = 1469598103934665603ULL;
    for (i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 1099511628211ULL;
    }
    return h;
}
