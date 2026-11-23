/*
 * galasm - lexer and parser for the .pld source language
 *
 * Copyright (c) 2026 The galasm contributors
 * SPDX-License-Identifier: MIT
 */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "galasm.h"

typedef enum {
    T_EOF, T_IDENT, T_NOT, T_AND, T_OR, T_EQ, T_DOT, T_LP, T_RP, T_BAD
} tok_t;

typedef struct {
    const design_t *d;
    const char *p;
    int line;
    /* current token */
    tok_t tok;
    char text[64];
    int tline;
} lexer_t;

static const struct { dev_id id; const char *name; int npins; } devices[] = {
    { DEV_GAL16V8,   "GAL16V8",   20 },
    { DEV_GAL20V8,   "GAL20V8",   24 },
    { DEV_GAL22V10,  "GAL22V10",  24 },
    { DEV_GAL20RA10, "GAL20RA10", 24 },
};

const char *dev_name(dev_id dev)
{
    for (size_t i = 0; i < sizeof devices / sizeof devices[0]; i++)
        if (devices[i].id == dev)
            return devices[i].name;
    return "?";
}

static int is_ident_char(int c)
{
    return isalnum(c) || c == '_';
}

static void next(lexer_t *lx)
{
    for (;;) {
        while (*lx->p && *lx->p != '\n' && isspace((unsigned char)*lx->p))
            lx->p++;
        if (*lx->p == '\n') {
            lx->line++;
            lx->p++;
            continue;
        }
        if (*lx->p == ';') {           /* comment until end of line */
            while (*lx->p && *lx->p != '\n')
                lx->p++;
            continue;
        }
        break;
    }
    lx->tline = lx->line;
    lx->text[0] = 0;
    char c = *lx->p;
    if (!c) {
        lx->tok = T_EOF;
        return;
    }
    if (is_ident_char((unsigned char)c)) {
        size_t n = 0;
        while (is_ident_char((unsigned char)*lx->p)) {
            if (n + 1 >= sizeof lx->text)
                error_at(lx->d, lx->line, "identifier too long");
            lx->text[n++] = *lx->p++;
        }
        lx->text[n] = 0;
        lx->tok = T_IDENT;
        return;
    }
    lx->p++;
    lx->text[0] = c;
    lx->text[1] = 0;
    switch (c) {
    case '/': case '!': lx->tok = T_NOT; break;
    case '*': case '&': lx->tok = T_AND; break;
    case '+': case '#': lx->tok = T_OR;  break;
    case '=': lx->tok = T_EQ;  break;
    case '.': lx->tok = T_DOT; break;
    case '(': lx->tok = T_LP;  break;
    case ')': lx->tok = T_RP;  break;
    default:  lx->tok = T_BAD; break;
    }
}

static const char *tokdesc(const lexer_t *lx)
{
    static char buf[96];
    if (lx->tok == T_EOF)
        return "end of file";
    snprintf(buf, sizeof buf, "'%s'", lx->text);
    return buf;
}

static ast_t *new_ast(akind_t k)
{
    ast_t *a = xmalloc(sizeof *a);
    memset(a, 0, sizeof *a);
    a->k = k;
    return a;
}

static int is_reserved(const char *s)
{
    return !strcmp(s, "VCC") || !strcmp(s, "GND") || !strcmp(s, "NC") ||
           !strcmp(s, "DESCRIPTION");
}

/* Look up a signal; NC, GND and VCC are not addressable signals. */
static int find_pin(const design_t *d, const char *name)
{
    if (is_reserved(name))
        return 0;
    for (int p = 1; p <= d->npins; p++)
        if (d->pinname[p] && strcmp(d->pinname[p], name) == 0)
            return p;
    return 0;
}

static ast_t *parse_or(lexer_t *lx);

static ast_t *parse_factor(lexer_t *lx)
{
    if (lx->tok == T_NOT) {
        next(lx);
        ast_t *a = new_ast(A_NOT);
        a->l = parse_factor(lx);
        return a;
    }
    if (lx->tok == T_LP) {
        next(lx);
        ast_t *a = parse_or(lx);
        if (lx->tok != T_RP)
            error_at(lx->d, lx->tline, "')' expected, found %s", tokdesc(lx));
        next(lx);
        return a;
    }
    if (lx->tok != T_IDENT)
        error_at(lx->d, lx->tline, "signal name expected, found %s",
                 tokdesc(lx));
    ast_t *a;
    if (!strcmp(lx->text, "VCC")) {
        a = new_ast(A_CONST);
        a->val = 1;
    } else if (!strcmp(lx->text, "GND")) {
        a = new_ast(A_CONST);
        a->val = 0;
    } else if (!strcmp(lx->text, "NC")) {
        error_at(lx->d, lx->tline, "NC can not be used in an equation");
        return NULL;
    } else {
        int p = find_pin(lx->d, lx->text);
        if (!p)
            error_at(lx->d, lx->tline, "unknown signal '%s'", lx->text);
        a = new_ast(A_LIT);
        a->pin = p;
    }
    next(lx);
    return a;
}

static ast_t *parse_and(lexer_t *lx)
{
    ast_t *a = parse_factor(lx);
    while (lx->tok == T_AND) {
        next(lx);
        ast_t *b = new_ast(A_AND);
        b->l = a;
        b->r = parse_factor(lx);
        a = b;
    }
    return a;
}

static ast_t *parse_or(lexer_t *lx)
{
    ast_t *a = parse_and(lx);
    while (lx->tok == T_OR) {
        next(lx);
        ast_t *b = new_ast(A_OR);
        b->l = a;
        b->r = parse_and(lx);
        a = b;
    }
    return a;
}

static int strieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
            return 0;
        a++, b++;
    }
    return *a == *b;
}

static suffix_t parse_suffix(lexer_t *lx)
{
    static const struct { const char *s; suffix_t v; } tab[] = {
        { "T", SUF_T }, { "R", SUF_R }, { "E", SUF_E }, { "CLK", SUF_CLK },
        { "ARST", SUF_ARST }, { "APRST", SUF_APRST },
    };
    if (lx->tok != T_IDENT)
        error_at(lx->d, lx->tline, "suffix expected after '.'");
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (strieq(lx->text, tab[i].s))
            return tab[i].v;
    error_at(lx->d, lx->tline,
             "unknown suffix '.%s' (allowed: .T .R .E .CLK .ARST .APRST)",
             lx->text);
    return SUF_NONE;
}

/* Copy one physical line (without the newline) into buf. */
static const char *read_line(const char *p, char *buf, size_t bufsz)
{
    size_t n = 0;
    while (*p && *p != '\n') {
        if (*p != '\r' && n + 1 < bufsz)
            buf[n++] = *p;
        p++;
    }
    buf[n] = 0;
    return *p ? p + 1 : p;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s))
        s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = 0;
    return s;
}

void parse_design(design_t *d, const char *src)
{
    char buf[1024];
    const char *p = src;

    /* line 1: device type */
    p = read_line(p, buf, sizeof buf);
    char *s = trim(buf);
    char *semi = strchr(s, ';');
    if (semi) {
        *semi = 0;
        s = trim(s);
    }
    int found = 0;
    for (size_t i = 0; i < sizeof devices / sizeof devices[0]; i++) {
        if (strieq(s, devices[i].name)) {
            d->dev = devices[i].id;
            d->npins = devices[i].npins;
            found = 1;
        }
    }
    if (!found)
        error_at(d, 1, "unknown device type '%s' (expected GAL16V8, GAL20V8, "
                 "GAL22V10 or GAL20RA10)", s);

    /* line 2: signature, up to 8 characters; a ';' starts a comment */
    p = read_line(p, buf, sizeof buf);
    semi = strchr(buf, ';');
    if (semi)
        *semi = 0;
    s = trim(buf);
    d->siglen = (int)strlen(s);
    if (d->siglen > 8)
        d->siglen = 8;
    memcpy(d->sig, s, (size_t)d->siglen);
    d->sig[d->siglen] = 0;

    lexer_t lx = { .d = d, .p = p, .line = 3 };
    next(&lx);

    /* pin declarations */
    d->pinline = lx.tline;
    for (int pin = 1; pin <= d->npins; pin++) {
        int neg = 0;
        if (lx.tok == T_NOT) {
            neg = 1;
            next(&lx);
        }
        if (lx.tok != T_IDENT)
            error_at(d, lx.tline, "pin name for pin %d expected, found %s",
                     pin, tokdesc(&lx));
        const char *name = lx.text;
        if (!strcmp(name, "DESCRIPTION"))
            error_at(d, lx.tline, "only %d pin names declared, %d expected",
                     pin - 1, d->npins);
        if (pin == d->npins / 2 && strcmp(name, "GND"))
            error_at(d, lx.tline, "pin %d must be named GND", pin);
        if (pin == d->npins && strcmp(name, "VCC"))
            error_at(d, lx.tline, "pin %d must be named VCC", pin);
        if ((!strcmp(name, "GND") && pin != d->npins / 2) ||
            (!strcmp(name, "VCC") && pin != d->npins))
            error_at(d, lx.tline, "pin %d can not be named %s", pin, name);
        if (neg && is_reserved(name))
            error_at(d, lx.tline, "'/' not allowed in front of %s", name);
        if (strcmp(name, "NC") && !is_reserved(name) && find_pin(d, name))
            error_at(d, lx.tline, "pin name '%s' declared twice", name);
        if (isdigit((unsigned char)name[0]))
            error_at(d, lx.tline, "pin name '%s' must not start with a digit",
                     name);
        if (d->dev == DEV_GAL22V10 &&
            (!strcmp(name, "AR") || !strcmp(name, "SP")))
            error_at(d, lx.tline, "'%s' is reserved on the GAL22V10", name);
        d->pinname[pin] = xstrdup(name);
        d->pinneg[pin] = neg;
        next(&lx);
    }
    /* equations */
    while (lx.tok != T_EOF) {
        if (lx.tok == T_IDENT && !strcmp(lx.text, "DESCRIPTION"))
            break;
        equation_t e;
        memset(&e, 0, sizeof e);
        e.line = lx.tline;
        if (lx.tok == T_NOT) {
            e.lhs_neg = 1;
            next(&lx);
        }
        if (lx.tok != T_IDENT)
            error_at(d, lx.tline, "equation expected, found %s", tokdesc(&lx));
        int pin = find_pin(d, lx.text);
        if (pin) {
            e.target = TGT_PIN;
            e.pin = pin;
        } else if (d->dev == DEV_GAL22V10 && !strcmp(lx.text, "AR")) {
            e.target = TGT_AR;
        } else if (d->dev == DEV_GAL22V10 && !strcmp(lx.text, "SP")) {
            e.target = TGT_SP;
        } else if (is_reserved(lx.text)) {
            error_at(d, lx.tline, "%s can not be assigned", lx.text);
        } else {
            error_at(d, lx.tline, "unknown signal '%s'", lx.text);
        }
        next(&lx);
        if (lx.tok == T_DOT) {
            next(&lx);
            e.suffix = parse_suffix(&lx);
            if (e.target != TGT_PIN)
                error_at(d, lx.tline, "AR and SP take no suffix");
            next(&lx);
        }
        if (lx.tok != T_EQ)
            error_at(d, lx.tline, "'=' expected, found %s", tokdesc(&lx));
        next(&lx);
        e.rhs = parse_or(&lx);
        if (lx.tok == T_RP)
            error_at(d, lx.tline, "unbalanced ')'");
        if (lx.tok == T_BAD)
            error_at(d, lx.tline, "unexpected character %s", tokdesc(&lx));
        if (d->neq == d->eqcap) {
            d->eqcap = d->eqcap ? d->eqcap * 2 : 16;
            d->eq = xrealloc(d->eq, sizeof *d->eq * (size_t)d->eqcap);
        }
        d->eq[d->neq++] = e;
    }
}
