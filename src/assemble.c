/*
 * galasm - fuse map generation
 *
 * Copyright (c) 2026 The galasm contributors
 * SPDX-License-Identifier: MIT
 *
 * Fuse convention (JEDEC): 0 = fuse intact (input connected to the
 * product term), 1 = fuse blown. A product term with every fuse blown is
 * always true, a term with every fuse intact is always false.
 * Column 2k is the true input of a signal, column 2k+1 its complement.
 *
 * All layout facts below come from the Lattice data sheets
 * (GAL16V8, GAL20V8, GAL22V10, GAL20RA10 logic diagrams).
 */
#include <stdlib.h>
#include <string.h>

#include "galasm.h"

enum { MODE_SIMPLE = 1, MODE_COMPLEX = 2, MODE_REGISTERED = 3 };

typedef struct {
    const equation_t *data, *oe, *clk, *arst, *aprst;
    role_t role;
    int active_high;    /* polarity bit (XOR / S0) */
    sop_t sum;          /* terms for the OR gate */
} olmc_t;

typedef struct {
    const design_t *d;
    fusemap_t *fm;
    olmc_t o[MAX_PINS + 1];          /* indexed by pin number */
    uint32_t referenced;             /* pins used on a right-hand side */
    int ref_line[MAX_PINS + 1];      /* first line using that pin */
    int fbinv[MAX_PINS + 1];         /* feedback column carries /pin */
    const equation_t *ar, *sp;       /* GAL22V10 */
} ctx_t;

/* ------------------------------------------------------------------ */
/* device geometry                                                     */

static int is_olmc_pin(dev_id dev, int p)
{
    switch (dev) {
    case DEV_GAL16V8:   return p >= 12 && p <= 19;
    case DEV_GAL20V8:   return p >= 15 && p <= 22;
    default:            return p >= 14 && p <= 23;   /* 22V10, 20RA10 */
    }
}

/* Even column number feeding pin p into the AND array, -1 if none. */
static int column(dev_id dev, int mode, int p)
{
    switch (dev) {
    case DEV_GAL16V8: {
#define FB16(q) (2 + (19 - (q)) * 4)
        if (p >= 2 && p <= 9)
            return (p - 2) * 4;
        if (mode == MODE_REGISTERED)
            return (p >= 12 && p <= 19) ? FB16(p) : -1;
        if (p == 1)  return FB16(19);
        if (p == 11) return FB16(12);
        if (mode == MODE_COMPLEX)
            return (p >= 13 && p <= 18) ? FB16(p) : -1;
        /* simple mode: feedback paths are shifted towards the centre */
        if (p >= 17 && p <= 19) return FB16(p - 1);
        if (p >= 12 && p <= 14) return FB16(p + 1);
        return -1;
#undef FB16
    }
    case DEV_GAL20V8: {
#define FB20(q) (6 + (22 - (q)) * 4)
        if (p >= 2 && p <= 11)
            return (p - 2) * 4;
        if (mode == MODE_REGISTERED) {
            if (p == 23) return 2;
            if (p == 14) return 38;
            return (p >= 15 && p <= 22) ? FB20(p) : -1;
        }
        /* simple/complex: pins 23 and 14 move to the feedback paths of
         * OLMC 22 and 15, pins 1 and 13 take their places */
        if (p == 1)  return 2;
        if (p == 23) return FB20(22);
        if (p == 14) return FB20(15);
        if (p == 13) return 38;
        if (mode == MODE_COMPLEX)
            return (p >= 16 && p <= 21) ? FB20(p) : -1;
        if (p >= 20 && p <= 22) return FB20(p - 1);
        if (p >= 15 && p <= 17) return FB20(p + 1);
        return -1;
#undef FB20
    }
    case DEV_GAL22V10:
        if (p == 1)              return 0;
        if (p >= 2 && p <= 11)   return (p - 1) * 4;
        if (p == 13)             return 42;
        if (p >= 14 && p <= 23)  return 2 + (23 - p) * 4;
        return -1;
    case DEV_GAL20RA10:
        if (p >= 2 && p <= 11)   return (p - 2) * 4;
        if (p >= 14 && p <= 23)  return 2 + (23 - p) * 4;
        return -1;
    }
    return -1;
}

/* GAL22V10: first row (the output enable row) and number of sum terms */
static const int v10_first_row[24] = {
    [23] = 1, [22] = 10, [21] = 21, [20] = 34, [19] = 49,
    [18] = 66, [17] = 83, [16] = 98, [15] = 111, [14] = 122,
};
static const int v10_terms[24] = {
    [23] = 8, [22] = 10, [21] = 12, [20] = 14, [19] = 16,
    [18] = 16, [17] = 14, [16] = 12, [15] = 10, [14] = 8,
};

static const char *pname(const design_t *d, int p)
{
    return d->pinname[p] ? d->pinname[p] : "?";
}

/* ------------------------------------------------------------------ */
/* fuse writing                                                        */

static void set_row(ctx_t *c, int row, uint8_t v)
{
    memset(&c->fm->fuse[row * c->fm->cols], v, (size_t)c->fm->cols);
}

static void write_term(ctx_t *c, int row, term_t t, int line)
{
    const design_t *d = c->d;
    fusemap_t *fm = c->fm;
    set_row(c, row, 1);
    for (int p = 1; p <= d->npins; p++) {
        uint32_t bit = 1u << (p - 1);
        if (!((t.pos | t.neg) & bit))
            continue;
        int col = column(d->dev, fm->mode, p);
        if (col < 0)
            error_at(d, line, "pin %d (%s) can not be used as an input here",
                     p, pname(d, p));
        /* the column value 'col' equals pin ^ fbinv; the literal is the
         * logical signal, which equals pin ^ declared polarity */
        int inv = (t.neg & bit) ? 1 : 0;
        inv ^= d->pinneg[p] ^ c->fbinv[p];
        fm->fuse[row * fm->cols + col + inv] = 0;
    }
}

static void write_sop(ctx_t *c, int row, int maxrows, const sop_t *s,
                      int line, const char *what)
{
    if (s->n > maxrows)
        error_at(c->d, line, "%s needs %d product terms, only %d available",
                 what, s->n, maxrows);
    for (int i = 0; i < s->n; i++)
        write_term(c, row + i, s->t[i], line);
}

/* A control term (OE, clock, reset, preset): exactly one product term. */
static void write_ctrl(ctx_t *c, int row, const equation_t *e, int dflt,
                       const char *what)
{
    if (!e) {
        set_row(c, row, (uint8_t)dflt);
        return;
    }
    /* the '/' in front of the pin name of a control equation only
     * repeats the declared name; it does not invert the control term */
    sop_t s = sop_from_ast(e->rhs, 0, c->d, e->line);
    write_sop(c, row, 1, &s, e->line, what);
    sop_free(&s);
}

/* ------------------------------------------------------------------ */
/* analysis                                                            */

static void collect(ctx_t *c)
{
    const design_t *d = c->d;
    for (int i = 0; i < d->neq; i++) {
        const equation_t *e = &d->eq[i];
        uint32_t used = ast_pins(e->rhs);
        for (int p = 1; p <= d->npins; p++)
            if ((used & (1u << (p - 1))) && !c->ref_line[p])
                c->ref_line[p] = e->line;
        c->referenced |= used;

        if (e->target == TGT_AR || e->target == TGT_SP) {
            if (e->lhs_neg)
                error_at(d, e->line, "AR and SP can not be negated");
            const equation_t **slot = e->target == TGT_AR ? &c->ar : &c->sp;
            if (*slot)
                error_at(d, e->line, "%s defined twice",
                         e->target == TGT_AR ? "AR" : "SP");
            *slot = e;
            continue;
        }
        int p = e->pin;
        if (e->suffix >= SUF_E && e->lhs_neg != d->pinneg[p])
            warn_at(d, e->line, "'/' in front of %s is ignored for control "
                    "equations", pname(d, p));
        if (!is_olmc_pin(d->dev, p))
            error_at(d, e->line, "pin %d (%s) is not an output pin", p,
                     pname(d, p));
        olmc_t *o = &c->o[p];
        const equation_t **slot = NULL;
        const char *sfx = "";
        switch (e->suffix) {
        case SUF_NONE: case SUF_T: case SUF_R:
            slot = &o->data;
            break;
        case SUF_E:     slot = &o->oe;    sfx = ".E";     break;
        case SUF_CLK:   slot = &o->clk;   sfx = ".CLK";   break;
        case SUF_ARST:  slot = &o->arst;  sfx = ".ARST";  break;
        case SUF_APRST: slot = &o->aprst; sfx = ".APRST"; break;
        }
        if (d->dev != DEV_GAL20RA10 &&
            (e->suffix == SUF_CLK || e->suffix == SUF_ARST ||
             e->suffix == SUF_APRST))
            error_at(d, e->line, "%s is only available on the GAL20RA10%s",
                     sfx, d->dev == DEV_GAL22V10 ?
                     " (use AR and SP on the GAL22V10)" : "");
        if (*slot)
            error_at(d, e->line, "%s%s defined twice", pname(d, p), sfx);
        *slot = e;
    }

    for (int p = 1; p <= d->npins; p++) {
        if (!is_olmc_pin(d->dev, p))
            continue;
        olmc_t *o = &c->o[p];
        const equation_t *ctl = o->oe ? o->oe : o->clk ? o->clk :
                                o->arst ? o->arst : o->aprst;
        if (!o->data) {
            if (ctl)
                error_at(d, ctl->line, "%s has no output equation",
                         pname(d, p));
            o->role = strcmp(d->pinname[p], "NC") ? ROLE_IO_INPUT : ROLE_NC;
            continue;
        }
        if (o->data->suffix == SUF_R)
            o->role = ROLE_REG;
        else if (o->data->suffix == SUF_T || o->oe)
            o->role = ROLE_TRI;
        else
            o->role = ROLE_COM;
        if (o->role != ROLE_REG && (o->clk || o->arst || o->aprst))
            error_at(d, ctl->line, ".CLK, .ARST and .APRST need a registered "
                     "output (%s.R)", pname(d, p));
        if (d->dev == DEV_GAL20RA10 && o->role == ROLE_REG && !o->clk)
            error_at(d, o->data->line, "registered output %s needs a clock "
                     "equation (%s.CLK)", pname(d, p), pname(d, p));
        if ((d->dev == DEV_GAL16V8 || d->dev == DEV_GAL20V8) &&
            o->role == ROLE_REG && o->oe)
            error_at(d, o->oe->line, "registered outputs of the %s use the "
                     "/OE pin, .E is not possible", dev_name(d->dev));
    }
}

/* GAL16V8/GAL20V8: can the design be fitted into the given mode? */
static int mode_ok(ctx_t *c, int mode, int strict, char *why, size_t whysz)
{
    const design_t *d = c->d;
    static const char *mname[] = { "", "simple", "complex", "registered" };
    for (int p = 1; p <= d->npins; p++) {
        role_t r = is_olmc_pin(d->dev, p) ? c->o[p].role : ROLE_NC;
        if (r == ROLE_REG && mode != MODE_REGISTERED) {
            snprintf(why, whysz, "%s mode: %s is registered", mname[mode],
                     pname(d, p));
            return 0;
        }
        if (r == ROLE_TRI && mode == MODE_SIMPLE) {
            snprintf(why, whysz, "simple mode: %s needs an output enable",
                     pname(d, p));
            return 0;
        }
        /* Simple mode allows feedback from outputs (except pins 15/16
         * resp. 18/19). Like the original GALasm we prefer the complex
         * mode for that (strict), and use simple mode only as a last
         * resort. */
        if (strict && r == ROLE_COM && mode == MODE_SIMPLE &&
            (c->referenced & (1u << (p - 1)))) {
            snprintf(why, whysz, "simple mode: output %s is fed back",
                     pname(d, p));
            return 0;
        }
        if ((c->referenced & (1u << (p - 1))) &&
            column(d->dev, mode, p) < 0) {
            snprintf(why, whysz, "%s mode: pin %d (%s) has no input path "
                     "(line %d)", mname[mode], p, pname(d, p),
                     c->ref_line[p]);
            return 0;
        }
    }
    return 1;
}

static void choose_mode(ctx_t *c)
{
    const design_t *d = c->d;
    int any_reg = 0;
    for (int p = 1; p <= d->npins; p++)
        if (is_olmc_pin(d->dev, p) && c->o[p].role == ROLE_REG)
            any_reg = 1;
    char why[3][200];
    if (any_reg) {
        if (!mode_ok(c, MODE_REGISTERED, 0, why[0], sizeof why[0]))
            error_at(d, 0, "can not fit design: %s", why[0]);
        c->fm->mode = MODE_REGISTERED;
        return;
    }
    if (mode_ok(c, MODE_SIMPLE, 1, why[0], sizeof why[0]))
        c->fm->mode = MODE_SIMPLE;
    else if (mode_ok(c, MODE_COMPLEX, 0, why[1], sizeof why[1]))
        c->fm->mode = MODE_COMPLEX;
    else if (mode_ok(c, MODE_REGISTERED, 0, why[2], sizeof why[2]))
        c->fm->mode = MODE_REGISTERED;
    else if (mode_ok(c, MODE_SIMPLE, 0, why[0], sizeof why[0]))
        c->fm->mode = MODE_SIMPLE;
    else
        error_at(d, 0, "can not fit design into any %s mode:\n  %s\n  %s\n  %s",
                 dev_name(d->dev), why[0], why[1], why[2]);
}

static int sum_terms(ctx_t *c, int p)
{
    const design_t *d = c->d;
    role_t r = c->o[p].role;
    switch (d->dev) {
    case DEV_GAL16V8:
    case DEV_GAL20V8:
        return (c->fm->mode == MODE_SIMPLE || r == ROLE_REG) ? 8 : 7;
    case DEV_GAL22V10:
        return v10_terms[p];
    case DEV_GAL20RA10:
        return 4;
    }
    return 0;
}

/* Build the sum terms and pick the output polarity of every output. */
static void build_sums(ctx_t *c)
{
    const design_t *d = c->d;
    for (int p = 1; p <= d->npins; p++) {
        olmc_t *o = &c->o[p];
        if (!is_olmc_pin(d->dev, p) || !o->data)
            continue;
        const equation_t *e = o->data;
        /* pin = rhs ^ lhs_neg ^ declared_neg */
        o->active_high = (e->lhs_neg == d->pinneg[p]);
        o->sum = sop_from_ast(e->rhs, 0, d, e->line);
        int max = sum_terms(c, p);
        if (o->sum.n > max && o->role != ROLE_REG) {
            /* try the complement with inverted output polarity; not done
             * for registers since it would change reset/preset states */
            sop_t alt = sop_from_ast(e->rhs, 1, d, e->line);
            if (alt.n <= max) {
                sop_free(&o->sum);
                o->sum = alt;
                o->active_high = !o->active_high;
            } else {
                sop_free(&alt);
            }
        }
        if (o->sum.n > max)
            error_at(d, e->line, "%s needs %d product terms, only %d "
                     "available on pin %d", pname(d, p), o->sum.n, max, p);
    }
}

/* ------------------------------------------------------------------ */
/* per device fuse map assembly                                        */

static void assemble_v8(ctx_t *c)
{
    const design_t *d = c->d;
    fusemap_t *fm = c->fm;
    int is16 = d->dev == DEV_GAL16V8;
    int top = is16 ? 19 : 22;
    int xor0 = is16 ? 2048 : 2560;
    int ac10 = is16 ? 2120 : 2632;
    int ptd0 = is16 ? 2128 : 2640;
    int syn = is16 ? 2192 : 2704;
    int ac0 = syn + 1;
    int clkpin = 1, oepin = is16 ? 11 : 13;

    choose_mode(c);
    build_sums(c);

    fm->fuse[syn] = fm->mode == MODE_REGISTERED ? 0 : 1;
    fm->fuse[ac0] = fm->mode == MODE_SIMPLE ? 0 : 1;
    for (int i = 0; i < 64; i++)
        fm->fuse[ptd0 + i] = 1;

    for (int i = 0; i < 8; i++) {
        int p = top - i;
        olmc_t *o = &c->o[p];
        int row = i * 8;
        fm->fuse[xor0 + i] = (uint8_t)(o->data ? o->active_high : 0);
        switch (o->role) {
        case ROLE_REG:
            fm->fuse[ac10 + i] = 0;
            write_sop(c, row, 8, &o->sum, o->data->line, pname(d, p));
            break;
        case ROLE_COM:
        case ROLE_TRI:
            if (fm->mode == MODE_SIMPLE) {
                fm->fuse[ac10 + i] = 0;
                write_sop(c, row, 8, &o->sum, o->data->line, pname(d, p));
            } else {
                fm->fuse[ac10 + i] = 1;
                write_ctrl(c, row, o->oe, 1, "output enable");
                write_sop(c, row + 1, 7, &o->sum, o->data->line, pname(d, p));
            }
            break;
        default:        /* input or unused: output disabled */
            fm->fuse[ac10 + i] = 1;
            break;
        }
    }

    for (int p = 1; p <= d->npins; p++)
        if (!is_olmc_pin(d->dev, p) && fm->role[p] == ROLE_INPUT &&
            fm->mode == MODE_REGISTERED)
            fm->role[p] = p == clkpin ? ROLE_CLOCK :
                          p == oepin ? ROLE_OE : ROLE_INPUT;
}

static void assemble_22v10(ctx_t *c)
{
    const design_t *d = c->d;
    fusemap_t *fm = c->fm;

    build_sums(c);
    for (int p = 14; p <= 23; p++) {
        olmc_t *o = &c->o[p];
        if (o->role == ROLE_REG && o->active_high)
            c->fbinv[p] = 1;        /* feedback comes from /Q */
    }

    write_ctrl(c, 0, c->ar, 0, "AR");
    write_ctrl(c, 131, c->sp, 0, "SP");

    int any_reg = 0;
    for (int p = 23; p >= 14; p--) {
        olmc_t *o = &c->o[p];
        int s = 5808 + 2 * (23 - p);
        int row = v10_first_row[p];
        if (o->role == ROLE_REG || o->role == ROLE_COM || o->role == ROLE_TRI) {
            fm->fuse[s] = (uint8_t)o->active_high;            /* S0 */
            fm->fuse[s + 1] = o->role == ROLE_REG ? 0 : 1;    /* S1 */
            any_reg |= o->role == ROLE_REG;
            write_ctrl(c, row, o->oe, 1, "output enable");
            write_sop(c, row + 1, v10_terms[p], &o->sum, o->data->line,
                      pname(d, p));
        } else {
            fm->fuse[s] = 0;
            fm->fuse[s + 1] = 1;    /* combinatorial: feedback from pin */
        }
    }
    if (any_reg && fm->role[1] == ROLE_INPUT)
        fm->role[1] = ROLE_CLOCK;
}

static void assemble_20ra10(ctx_t *c)
{
    const design_t *d = c->d;
    fusemap_t *fm = c->fm;

    if (c->referenced & 1u)
        error_at(d, c->ref_line[1], "pin 1 is the /PL (preload) pin of the "
                 "GAL20RA10 and can not be used in equations");
    if (c->referenced & (1u << 12))
        error_at(d, c->ref_line[13], "pin 13 is the /OE pin of the GAL20RA10 "
                 "and can not be used in equations");
    build_sums(c);

    for (int p = 23; p >= 14; p--) {
        olmc_t *o = &c->o[p];
        int i = 23 - p;
        int row = i * 8;
        fm->fuse[3200 + i] = (uint8_t)(o->data ? o->active_high : 0);
        if (o->role == ROLE_REG) {
            write_ctrl(c, row + 0, o->oe, 1, "output enable");
            write_ctrl(c, row + 1, o->clk, 0, "clock");
            write_ctrl(c, row + 2, o->arst, 0, "asynchronous reset");
            write_ctrl(c, row + 3, o->aprst, 0, "asynchronous preset");
            write_sop(c, row + 4, 4, &o->sum, o->data->line, pname(d, p));
        } else if (o->role == ROLE_COM || o->role == ROLE_TRI) {
            /* reset and preset both active bypass the flip-flop */
            write_ctrl(c, row + 0, o->oe, 1, "output enable");
            set_row(c, row + 2, 1);
            set_row(c, row + 3, 1);
            write_sop(c, row + 4, 4, &o->sum, o->data->line, pname(d, p));
        }
    }
    if (fm->role[1] == ROLE_INPUT)
        fm->role[1] = ROLE_PRELOAD;
    if (fm->role[13] == ROLE_INPUT)
        fm->role[13] = ROLE_OE;
}

void assemble(const design_t *d, fusemap_t *fm)
{
    ctx_t *c = xmalloc(sizeof *c);
    memset(c, 0, sizeof *c);
    c->d = d;
    c->fm = fm;

    memset(fm, 0, sizeof *fm);
    fm->dev = d->dev;
    switch (d->dev) {
    case DEV_GAL16V8:
        fm->nfuses = 2194; fm->cols = 32; fm->rows = 64; fm->sig_start = 2056;
        break;
    case DEV_GAL20V8:
        fm->nfuses = 2706; fm->cols = 40; fm->rows = 64; fm->sig_start = 2568;
        break;
    case DEV_GAL22V10:
        fm->nfuses = 5892; fm->cols = 44; fm->rows = 132; fm->sig_start = 5828;
        break;
    case DEV_GAL20RA10:
        fm->nfuses = 3274; fm->cols = 40; fm->rows = 80; fm->sig_start = 3210;
        break;
    }
    fm->fuse = xmalloc((size_t)fm->nfuses);
    memset(fm->fuse, 0, (size_t)fm->nfuses);

    for (int k = 0; k < d->siglen; k++)
        for (int b = 0; b < 8; b++)
            fm->fuse[fm->sig_start + k * 8 + b] =
                (uint8_t)((((unsigned char)d->sig[k]) >> (7 - b)) & 1);

    collect(c);

    for (int p = 1; p <= d->npins; p++) {
        const char *n = d->pinname[p];
        if (!strcmp(n, "GND"))       fm->role[p] = ROLE_GND;
        else if (!strcmp(n, "VCC"))  fm->role[p] = ROLE_VCC;
        else if (!strcmp(n, "NC"))   fm->role[p] = ROLE_NC;
        else if (is_olmc_pin(d->dev, p)) fm->role[p] = c->o[p].role;
        else                         fm->role[p] = ROLE_INPUT;
    }

    switch (d->dev) {
    case DEV_GAL16V8:
    case DEV_GAL20V8:   assemble_v8(c);     break;
    case DEV_GAL22V10:  assemble_22v10(c);  break;
    case DEV_GAL20RA10: assemble_20ra10(c); break;
    }

    for (int p = 1; p <= d->npins; p++)
        sop_free(&c->o[p].sum);
    free(c);
}
