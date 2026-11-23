/*
 * galasm - output files (.jed, .fus, .pin, .chp)
 *
 * Copyright (c) 2026 The galasm contributors
 * SPDX-License-Identifier: MIT
 */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "galasm.h"

/* ------------------------------------------------------------------ */
/* growable text buffer, needed for the JEDEC transmission checksum    */

typedef struct { char *s; size_t n, cap; } buf_t;

static void bprintf(buf_t *b, const char *fmt, ...)
{
    va_list ap;
    for (;;) {
        size_t room = b->cap - b->n;
        va_start(ap, fmt);
        int k = vsnprintf(b->s ? b->s + b->n : NULL, room, fmt, ap);
        va_end(ap);
        if (k < 0)
            fatal("output formatting failed");
        if ((size_t)k < room) {
            b->n += (size_t)k;
            return;
        }
        b->cap = (b->cap + (size_t)k + 1) * 2;
        b->s = xrealloc(b->s, b->cap);
    }
}

static void bits(buf_t *b, const fusemap_t *fm, int start, int n)
{
    bprintf(b, "*L%04d ", start);
    for (int i = 0; i < n; i++)
        bprintf(b, "%c", fm->fuse[start + i] ? '1' : '0');
    bprintf(b, "\n");
}

void write_jedec(FILE *f, const design_t *d, const fusemap_t *fm)
{
    buf_t b = { 0 };
    bprintf(&b, "\002\n");
    bprintf(&b, "Created by galasm %s (free GAL assembler)\n", GALASM_VERSION);
    bprintf(&b, "Device:    %s\n", dev_name(d->dev));
    bprintf(&b, "Source:    %s\n\n", d->filename);
    bprintf(&b, "*QP%d\n", d->npins);
    bprintf(&b, "*QF%d\n", fm->nfuses);
    bprintf(&b, "*G%d\n", fm->security ? 1 : 0);
    bprintf(&b, "*F0\n");

    int array = fm->rows * fm->cols;
    for (int r = 0; r < fm->rows; r++)
        bits(&b, fm, r * fm->cols, fm->cols);

    switch (d->dev) {
    case DEV_GAL16V8:
    case DEV_GAL20V8:
        bits(&b, fm, array, 8);                   /* XOR */
        bits(&b, fm, array + 8, 64);              /* signature */
        bits(&b, fm, array + 72, 8);              /* AC1 */
        bits(&b, fm, array + 80, 64);             /* PTD */
        bits(&b, fm, array + 144, 2);             /* SYN, AC0 */
        break;
    case DEV_GAL22V10:
        bits(&b, fm, array, 20);                  /* S0/S1 */
        bits(&b, fm, array + 20, 64);             /* signature */
        break;
    case DEV_GAL20RA10:
        bits(&b, fm, array, 10);                  /* XOR */
        bits(&b, fm, array + 10, 64);             /* signature */
        break;
    }

    unsigned sum = 0;
    for (int i = 0; i < fm->nfuses; i += 8) {
        unsigned byte = 0;
        for (int k = 0; k < 8 && i + k < fm->nfuses; k++)
            byte |= (unsigned)fm->fuse[i + k] << k;
        sum += byte;
    }
    bprintf(&b, "*C%04X\n*", sum & 0xffffu);
    bprintf(&b, "\003");
    unsigned tsum = 0;
    for (size_t i = 0; i < b.n; i++)
        tsum += (unsigned char)b.s[i];
    bprintf(&b, "%04X\n", tsum & 0xffffu);

    fwrite(b.s, 1, b.n, f);
    free(b.s);
}

/* ------------------------------------------------------------------ */

static const char *role_name(role_t r)
{
    switch (r) {
    case ROLE_NC:       return "NC";
    case ROLE_GND:      return "GND";
    case ROLE_VCC:      return "VCC";
    case ROLE_INPUT:    return "Input";
    case ROLE_CLOCK:    return "Clock";
    case ROLE_OE:       return "/OE";
    case ROLE_PRELOAD:  return "/PL";
    case ROLE_COM:      return "Output (combinatorial)";
    case ROLE_TRI:      return "Output (tristate)";
    case ROLE_REG:      return "Output (registered)";
    case ROLE_IO_INPUT: return "Input";
    }
    return "?";
}

static void fullname(char *buf, size_t sz, const design_t *d, int p)
{
    snprintf(buf, sz, "%s%s", d->pinneg[p] ? "/" : "", d->pinname[p]);
}

static void print_row(FILE *f, const fusemap_t *fm, int row)
{
    fprintf(f, "%4d ", row);
    for (int c = 0; c < fm->cols; c++) {
        if (c && c % 4 == 0)
            fputc(' ', f);
        fputc(fm->fuse[row * fm->cols + c] ? '-' : 'x', f);
    }
    fputc('\n', f);
}

void write_fus(FILE *f, const design_t *d, const fusemap_t *fm)
{
    char nm[80];
    static const char *mname[] = { "", "simple", "complex", "registered" };
    fprintf(f, "galasm %s fuse listing - %s\n", GALASM_VERSION,
            dev_name(d->dev));
    if (fm->mode)
        fprintf(f, "Mode: %s (SYN=%d AC0=%d)\n", mname[fm->mode],
                fm->fuse[fm->rows * fm->cols + 144],
                fm->fuse[fm->rows * fm->cols + 145]);
    fprintf(f, "x = fuse intact (connected), - = fuse blown\n\n");

    int array = fm->rows * fm->cols;
    switch (d->dev) {
    case DEV_GAL16V8:
    case DEV_GAL20V8: {
        int top = d->dev == DEV_GAL16V8 ? 19 : 22;
        for (int i = 0; i < 8; i++) {
            int p = top - i;
            fullname(nm, sizeof nm, d, p);
            fprintf(f, "Pin %2d = %-16s XOR = %d   AC1 = %d\n", p, nm,
                    fm->fuse[array + i], fm->fuse[array + 72 + i]);
            for (int r = i * 8; r < i * 8 + 8; r++)
                print_row(f, fm, r);
            fputc('\n', f);
        }
        break;
    }
    case DEV_GAL22V10: {
        static const int first[24] = {
            [23] = 1, [22] = 10, [21] = 21, [20] = 34, [19] = 49,
            [18] = 66, [17] = 83, [16] = 98, [15] = 111, [14] = 122,
            [13] = 131,
        };
        fprintf(f, "AR\n");
        print_row(f, fm, 0);
        fputc('\n', f);
        for (int p = 23; p >= 14; p--) {
            int s = array + 2 * (23 - p);
            fullname(nm, sizeof nm, d, p);
            fprintf(f, "Pin %2d = %-16s S0 = %d   S1 = %d\n", p, nm,
                    fm->fuse[s], fm->fuse[s + 1]);
            for (int r = first[p]; r < first[p - 1]; r++)
                print_row(f, fm, r);
            fputc('\n', f);
        }
        fprintf(f, "SP\n");
        print_row(f, fm, 131);
        break;
    }
    case DEV_GAL20RA10:
        for (int i = 0; i < 10; i++) {
            int p = 23 - i;
            fullname(nm, sizeof nm, d, p);
            fprintf(f, "Pin %2d = %-16s XOR = %d\n", p, nm,
                    fm->fuse[array + i]);
            for (int r = i * 8; r < i * 8 + 8; r++)
                print_row(f, fm, r);
            fputc('\n', f);
        }
        break;
    }
}

void write_pin(FILE *f, const design_t *d, const fusemap_t *fm)
{
    char nm[80];
    fprintf(f, "galasm %s pin list - %s\n\n", GALASM_VERSION,
            dev_name(d->dev));
    fprintf(f, " Pin | Name             | Type\n");
    fprintf(f, "-----+------------------+------------------------\n");
    for (int p = 1; p <= d->npins; p++) {
        fullname(nm, sizeof nm, d, p);
        fprintf(f, " %3d | %-16s | %s\n", p, nm, role_name(fm->role[p]));
    }
}

void write_chp(FILE *f, const design_t *d, const fusemap_t *fm)
{
    (void)fm;
    char l[80], r[80];
    int n = d->npins;
    fprintf(f, "\n%31s%s\n\n", "", dev_name(d->dev));
    fprintf(f, "%26s-------\\___/-------\n", "");
    for (int p = 1; p <= n / 2; p++) {
        fullname(l, sizeof l, d, p);
        fullname(r, sizeof r, d, n + 1 - p);
        fprintf(f, "%25s | %2d           %2d | %s\n", l, p, n + 1 - p, r);
        if (p < n / 2)
            fprintf(f, "%26s|                 |\n", "");
    }
    fprintf(f, "%26s-------------------\n", "");
}
