/*
 * galasm - conversion of expressions to sum-of-products form
 *
 * Copyright (c) 2026 The galasm contributors
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include <string.h>

#include "galasm.h"

#define SOP_LIMIT 4096   /* guard against exponential blow-up */

int term_is_true(term_t t)
{
    return t.pos == 0 && t.neg == 0;
}

void sop_free(sop_t *s)
{
    free(s->t);
    s->t = NULL;
    s->n = s->cap = 0;
}

static void sop_push(sop_t *s, term_t t)
{
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 8;
        s->t = xrealloc(s->t, sizeof *s->t * (size_t)s->cap);
    }
    s->t[s->n++] = t;
}

/* a absorbs b when every literal of a is also in b (a + a*x = a) */
static int absorbs(term_t a, term_t b)
{
    return (a.pos & ~b.pos) == 0 && (a.neg & ~b.neg) == 0;
}

static int popcount32(uint32_t x)
{
    int n = 0;
    while (x) {
        x &= x - 1;
        n++;
    }
    return n;
}

/*
 * Simplify while keeping the order in which terms were written:
 *  - drop contradictory terms (x & !x)
 *  - drop duplicates and absorbed terms (a + a&b = a)
 *  - merge adjacent terms   (a&x + a&!x = a)
 * None of these steps can introduce a logic hazard.
 */
static void sop_simplify(sop_t *s)
{
    int changed = 1;
    while (changed) {
        changed = 0;
        int n = 0;
        for (int i = 0; i < s->n; i++)
            if (!(s->t[i].pos & s->t[i].neg))
                s->t[n++] = s->t[i];
        s->n = n;
        for (int i = 0; i < s->n; i++) {
            for (int j = 0; j < s->n; j++) {
                if (i == j)
                    continue;
                term_t a = s->t[i], b = s->t[j];
                int remove_j = 0;
                if (absorbs(a, b)) {
                    remove_j = 1;
                } else if ((a.pos | a.neg) == (b.pos | b.neg)) {
                    uint32_t diff = a.pos ^ b.pos;
                    if (diff == (a.neg ^ b.neg) && popcount32(diff) == 1) {
                        s->t[i].pos &= ~diff;
                        s->t[i].neg &= ~diff;
                        remove_j = 1;
                    }
                }
                if (remove_j) {
                    memmove(&s->t[j], &s->t[j + 1],
                            sizeof *s->t * (size_t)(s->n - j - 1));
                    s->n--;
                    changed = 1;
                    if (j < i)
                        i--;
                    j--;
                }
            }
        }
    }
}

static void sop_check(const sop_t *s, const design_t *d, int line)
{
    if (s->n > SOP_LIMIT)
        error_at(d, line, "expression expands to more than %d product terms",
                 SOP_LIMIT);
}

static sop_t sop_or(sop_t a, sop_t b, const design_t *d, int line)
{
    for (int i = 0; i < b.n; i++)
        sop_push(&a, b.t[i]);
    sop_free(&b);
    sop_check(&a, d, line);
    sop_simplify(&a);
    return a;
}

static sop_t sop_and(sop_t a, sop_t b, const design_t *d, int line)
{
    sop_t r = { 0 };
    for (int i = 0; i < a.n; i++)
        for (int j = 0; j < b.n; j++) {
            term_t t = { a.t[i].pos | b.t[j].pos, a.t[i].neg | b.t[j].neg };
            if (t.pos & t.neg)
                continue;
            sop_push(&r, t);
            sop_check(&r, d, line);
        }
    sop_free(&a);
    sop_free(&b);
    sop_simplify(&r);
    return r;
}

/* Sum of products of (negate ? NOT a : a). */
sop_t sop_from_ast(const ast_t *a, int negate, const design_t *d, int line)
{
    sop_t r = { 0 };
    switch (a->k) {
    case A_CONST:
        if (a->val ^ negate)
            sop_push(&r, (term_t){ 0, 0 });
        return r;
    case A_LIT: {
        uint32_t bit = 1u << (a->pin - 1);
        sop_push(&r, negate ? (term_t){ 0, bit } : (term_t){ bit, 0 });
        return r;
    }
    case A_NOT:
        return sop_from_ast(a->l, !negate, d, line);
    case A_AND:
        if (!negate)
            return sop_and(sop_from_ast(a->l, 0, d, line),
                           sop_from_ast(a->r, 0, d, line), d, line);
        return sop_or(sop_from_ast(a->l, 1, d, line),
                      sop_from_ast(a->r, 1, d, line), d, line);
    case A_OR:
        if (!negate)
            return sop_or(sop_from_ast(a->l, 0, d, line),
                          sop_from_ast(a->r, 0, d, line), d, line);
        return sop_and(sop_from_ast(a->l, 1, d, line),
                       sop_from_ast(a->r, 1, d, line), d, line);
    }
    return r;
}

uint32_t ast_pins(const ast_t *a)
{
    switch (a->k) {
    case A_LIT:   return 1u << (a->pin - 1);
    case A_CONST: return 0;
    case A_NOT:   return ast_pins(a->l);
    default:      return ast_pins(a->l) | ast_pins(a->r);
    }
}
