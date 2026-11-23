/*
 * galasm - a free assembler for GAL devices
 *
 * Copyright (c) 2026 The galasm contributors
 * SPDX-License-Identifier: MIT
 */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "galasm.h"

static const char *current_file = "galasm";

void fatal(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s: error: ", current_file);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

void error_at(const design_t *d, int line, const char *fmt, ...)
{
    va_list ap;
    if (line > 0)
        fprintf(stderr, "%s:%d: error: ", d->filename, line);
    else
        fprintf(stderr, "%s: error: ", d->filename);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

void warn_at(const design_t *d, int line, const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s:%d: warning: ", d->filename, line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p)
        fatal("out of memory");
    return p;
}

void *xrealloc(void *p, size_t n)
{
    p = realloc(p, n ? n : 1);
    if (!p)
        fatal("out of memory");
    return p;
}

char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    return memcpy(xmalloc(n), s, n);
}

static char *read_file(const char *name)
{
    FILE *f = fopen(name, "rb");
    if (!f)
        fatal("can not open '%s'", name);
    size_t cap = 4096, n = 0;
    char *buf = xmalloc(cap);
    for (;;) {
        if (n + 1 >= cap)
            buf = xrealloc(buf, cap *= 2);
        size_t k = fread(buf + n, 1, cap - n - 1, f);
        if (!k)
            break;
        n += k;
    }
    if (ferror(f))
        fatal("error reading '%s'", name);
    fclose(f);
    buf[n] = 0;
    if (strlen(buf) != n)
        fatal("'%s' contains NUL bytes", name);
    return buf;
}

static char *with_ext(const char *name, const char *ext)
{
    const char *slash = strrchr(name, '/');
    const char *dot = strrchr(name, '.');
    size_t base = (dot && (!slash || dot > slash)) ? (size_t)(dot - name)
                                                    : strlen(name);
    char *s = xmalloc(base + strlen(ext) + 1);
    memcpy(s, name, base);
    strcpy(s + base, ext);
    return s;
}

typedef void (*writer_t)(FILE *, const design_t *, const fusemap_t *);

static void emit(const char *src, const char *ext, writer_t w,
                 const design_t *d, const fusemap_t *fm)
{
    char *name = with_ext(src, ext);
    FILE *f = fopen(name, "wb");
    if (!f)
        fatal("can not create '%s'", name);
    w(f, d, fm);
    if (fclose(f) != 0)
        fatal("error writing '%s'", name);
    free(name);
}

static void usage(FILE *f)
{
    fprintf(f,
        "usage: galasm [options] file.pld ...\n"
        "\n"
        "Assembles GAL16V8, GAL20V8, GAL22V10 and GAL20RA10 designs into\n"
        "JEDEC fuse maps (file.jed).\n"
        "\n"
        "options:\n"
        "  -s   set the security fuse\n"
        "  -c   do not create the chip diagram (file.chp)\n"
        "  -f   do not create the fuse listing (file.fus)\n"
        "  -p   do not create the pin list (file.pin)\n"
        "  -h   show this help\n"
        "  -V   show the version\n");
}

int main(int argc, char **argv)
{
    int security = 0, chp = 1, fus = 1, pin = 1;
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (!strcmp(argv[i], "--")) {
            i++;
            break;
        }
        if (!strcmp(argv[i], "--help")) {
            usage(stdout);
            return 0;
        }
        if (!strcmp(argv[i], "--version")) {
            printf("galasm %s\n", GALASM_VERSION);
            return 0;
        }
        for (const char *o = argv[i] + 1; *o; o++) {
            switch (*o) {
            case 's': security = 1; break;
            case 'c': chp = 0; break;
            case 'f': fus = 0; break;
            case 'p': pin = 0; break;
            case 'h': usage(stdout); return 0;
            case 'V': printf("galasm %s\n", GALASM_VERSION); return 0;
            default:
                fprintf(stderr, "galasm: unknown option -%c\n", *o);
                usage(stderr);
                return 2;
            }
        }
    }
    if (i >= argc) {
        usage(stderr);
        return 2;
    }
    for (; i < argc; i++) {
        current_file = argv[i];
        char *src = read_file(argv[i]);
        design_t d;
        memset(&d, 0, sizeof d);
        d.filename = argv[i];
        parse_design(&d, src);
        fusemap_t fm;
        assemble(&d, &fm);
        fm.security = security;
        emit(argv[i], ".jed", write_jedec, &d, &fm);
        if (fus) emit(argv[i], ".fus", write_fus, &d, &fm);
        if (pin) emit(argv[i], ".pin", write_pin, &d, &fm);
        if (chp) emit(argv[i], ".chp", write_chp, &d, &fm);
        free(fm.fuse);
        free(src);
    }
    return 0;
}
