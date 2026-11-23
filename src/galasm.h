/*
 * galasm - a free assembler for GAL devices
 *
 * Copyright (c) 2026 The galasm contributors
 * SPDX-License-Identifier: MIT
 *
 * This is an independent, clean-room implementation written from the
 * device data sheets. It accepts the GALasm source language (.pld) and
 * produces JEDEC fuse maps.
 */
#ifndef GALASM_H
#define GALASM_H

#include <stdint.h>
#include <stdio.h>

#define GALASM_VERSION "1.0.0"
#define MAX_PINS 24

typedef enum { DEV_GAL16V8, DEV_GAL20V8, DEV_GAL22V10, DEV_GAL20RA10 } dev_id;

/* A product term: bit (p-1) set in pos/neg means "pin p" / "not pin p".
 * The literals are *logical* signals (see the pin declaration polarity). */
typedef struct { uint32_t pos, neg; } term_t;
typedef struct { term_t *t; int n, cap; } sop_t;

typedef enum { A_LIT, A_CONST, A_NOT, A_AND, A_OR } akind_t;
typedef struct ast {
    akind_t k;
    int pin;            /* A_LIT */
    int val;            /* A_CONST */
    struct ast *l, *r;  /* A_NOT uses l */
} ast_t;

typedef enum {
    SUF_NONE, SUF_T, SUF_R, SUF_E, SUF_CLK, SUF_ARST, SUF_APRST
} suffix_t;

enum { TGT_PIN, TGT_AR, TGT_SP };

typedef struct {
    int target;         /* TGT_* */
    int pin;            /* TGT_PIN */
    int lhs_neg;
    suffix_t suffix;
    ast_t *rhs;
    int line;
} equation_t;

typedef struct {
    const char *filename;
    dev_id dev;
    int npins;
    char sig[9];
    int siglen;
    char *pinname[MAX_PINS + 1];
    int pinneg[MAX_PINS + 1];
    int pinline;
    equation_t *eq;
    int neq, eqcap;
} design_t;

/* Pin roles reported in the .pin / .chp files */
typedef enum {
    ROLE_NC, ROLE_GND, ROLE_VCC, ROLE_INPUT, ROLE_CLOCK, ROLE_OE,
    ROLE_PRELOAD, ROLE_COM, ROLE_TRI, ROLE_REG, ROLE_IO_INPUT
} role_t;

typedef struct {
    dev_id dev;
    int nfuses;
    int cols, rows;
    uint8_t *fuse;
    int sig_start;
    int mode;           /* 16V8/20V8: 1 simple, 2 complex, 3 registered */
    role_t role[MAX_PINS + 1];
    int security;
} fusemap_t;

/* util */
void fatal(const char *fmt, ...);
void error_at(const design_t *d, int line, const char *fmt, ...);
void warn_at(const design_t *d, int line, const char *fmt, ...);
void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);

/* parse.c */
void parse_design(design_t *d, const char *src);
const char *dev_name(dev_id dev);

/* sop.c */
sop_t sop_from_ast(const ast_t *a, int negate, const design_t *d, int line);
void sop_free(sop_t *s);
uint32_t ast_pins(const ast_t *a);
int term_is_true(term_t t);

/* assemble.c */
void assemble(const design_t *d, fusemap_t *fm);

/* output.c */
void write_jedec(FILE *f, const design_t *d, const fusemap_t *fm);
void write_fus(FILE *f, const design_t *d, const fusemap_t *fm);
void write_pin(FILE *f, const design_t *d, const fusemap_t *fm);
void write_chp(FILE *f, const design_t *d, const fusemap_t *fm);

#endif
