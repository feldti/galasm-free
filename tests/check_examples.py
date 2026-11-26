#!/usr/bin/env python3
# Assembles the files in examples/ and checks, with the independent device
# model of run_tests.py, that each one behaves as its comments say.
#
# usage: check_examples.py [path/to/galasm]
#
# SPDX-License-Identifier: MIT
import os
import random
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run_tests as rt  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
EXAMPLES = os.path.join(HERE, "..", "examples")
VECTORS = 3000


def n(x):
    return 1 - x


# Each check gets the pin levels (dict pin -> 0/1) and returns the expected
# behaviour as {pin: (value, oe)}; value is the pin level (for registered
# outputs: the level after the next clock), oe None means "not checked".

def ex01(p):
    A, B, C = p[1], p[2], p[3]
    return {12: (A & B, 1), 13: (A | B | C, 1), 14: (n(A & B), 1),
            15: (A ^ B, 1), 16: (n(A), 1),
            17: (int(A + B + C >= 2), 1), 18: (1, 1), 19: (0, 1)}


def ex02(p):
    A15, A14, A7, A6 = p[1], p[2], p[3], p[4]
    MREQ, IORQ, RD, WR, RESET = n(p[5]), n(p[6]), n(p[7]), n(p[8]), n(p[9])
    return {12: (n(MREQ & n(A15) & n(A14)), 1),
            13: (n(MREQ & (A15 | A14)), 1),
            14: (n(IORQ & n(A7) & n(A6)), 1),
            15: (n(MREQ & RD), 1),
            16: (n(MREQ & A15 & A14), 1),
            17: (RESET, 1),
            18: (IORQ & WR, 1)}


def ex03(p):
    A, B, C, D = p[1], p[2], p[3], p[4]
    allin = all(p[i] for i in (1, 2, 3, 4, 5, 6, 7, 8, 9, 11))
    return {12: (n(A & (B | n(C))), 1), 13: ((A | B) & (C | D), 1),
            14: (A, 1), 15: ((A & B) | (n(A) & C), 1), 16: (n(int(allin)), 1),
            17: (A ^ B ^ C, 1)}


def ex04(p):
    Dir, En, Req, Mask, Test = p[1], p[2], p[3], p[4], p[5]
    return {13: (p[17], Dir & En), 17: (p[13], n(Dir) & En),
            14: (p[18], Dir & En), 18: (p[14], n(Dir) & En),
            19: (Dir, n(Test)), 12: (0, Req & n(Mask)),
            15: (p[16] & En, 1)}


def ex05(p):
    Din, En, Clr, Up, Sel = p[2], p[3], p[4], p[5], p[6]
    S0, S1, S2, Q0, Q1 = p[13], p[14], p[15], p[16], p[17]
    q = Q1 * 2 + Q0
    if Clr:
        q = 0
    elif En:
        q = (q + (1 if Up else -1)) & 3
    return {13: (Din, None), 14: (S0, None), 15: (S1, None),
            16: (q & 1, None), 17: (q >> 1, None),
            12: (S0 & S1 & S2, Sel), 18: (n(Q1) & n(Q0), 1)}


def ex06(p):
    sel = p[2] * 2 + p[1]
    return {15: (p[3 + sel], n(p[13])),
            22: (p[7] | p[8] | p[9] | p[10], 1)}


GRAY = [0, 1, 3, 2, 6, 7, 5, 4]


def ex07(p):
    A15, A14, A13 = p[2], p[3], p[4]
    MREQ, RD, WR = n(p[5]), n(p[6]), n(p[7])
    D0, D1 = p[10], p[11]
    q = p[15] * 4 + p[16] * 2 + p[17]
    q = GRAY[(GRAY.index(q) + 1) % 8]
    return {22: (n(MREQ & n(A15) & n(A14)), 1),
            21: (n(MREQ & (A15 | A14)), 1),
            20: (n(n(MREQ) & (RD | WR) & A13), 1),
            17: (q & 1, 1), 16: ((q >> 1) & 1, 1), 15: (q >> 2, 1),
            23: (n(D0 & D1), 1),
            14: (p[17] | p[16] | p[15], n(p[8])),
            19: (A15 ^ A14 ^ A13 ^ D0 ^ D1, 1)}


def ex07_ctrl(sim, p):
    assert sim.row(0, p) == p[8], "AR"
    assert sim.row(131, p) == (p[9] & n(p[8])), "SP"
    for q in (15, 16, 17):
        assert sim.olmc(q, p)["kind"] == "reg"
    assert sim.olmc(23, p)["kind"] == "reg"
    assert sim.olmc(19, p)["kind"] == "com"


def ex08(p):
    ClkA, ClkB, Rst, Set, Sel, En = p[2], p[3], p[8], p[9], p[10], p[11]
    return {23: (p[4], 1), 22: (p[5], 1), 21: (p[6], 1),
            20: (p[20] ^ p[7], Sel),
            14: ((p[4] & p[5]) | (p[6] & p[7]), n(Sel))}


def ex08_ctrl(sim, p):
    ClkA, ClkB, Rst, Set, En = p[2], p[3], p[8], p[9], p[11]
    want = {23: (ClkA, Rst, 0), 22: (ClkA, Rst, 0), 21: (ClkB & En, 0, Set),
            20: (ClkB, 0, 0)}
    for q, (clk, ar, ap) in want.items():
        st = sim.olmc(q, p)
        assert st["kind"] == "reg"
        assert (st["clk"], st["arst"], st["aprst"]) == (clk, ar, ap), q
    assert sim.olmc(14, p)["kind"] == "com"


CHECKS = [
    ("01-gates", ex01, None, 1), ("02-polarity", ex02, None, 1),
    ("03-expressions", ex03, None, 1), ("04-tristate", ex04, None, 2),
    ("05-registered", ex05, None, 3), ("06-gal20v8", ex06, None, 2),
    ("07-gal22v10", ex07, ex07_ctrl, 0), ("08-gal20ra10", ex08, ex08_ctrl, 0),
]


def main():
    rng = random.Random(42)
    ok = True
    for name, exp, ctrl, mode in CHECKS:
        pld = os.path.join(rt.OUT, name + ".pld")
        shutil.copy(os.path.join(EXAMPLES, name + ".pld"), pld)
        r = subprocess.run([rt.GALASM, "-c", "-f", "-p", pld],
                           capture_output=True, text=True)
        if r.returncode or r.stderr:
            print("FAIL %s: %s" % (name, r.stderr.strip()))
            ok = False
            continue
        dev = open(pld).readline().split(";")[0].strip().upper()
        sim = rt.Sim(dev, rt.parse_jed(pld[:-4] + ".jed"))
        npins = rt.DEVS[dev]["pins"]
        try:
            assert sim.mode == mode, "mode %d, expected %d" % (sim.mode, mode)
            vecs = (tuple(rng.randint(0, 1) for _ in range(npins))
                    for _ in range(VECTORS))
            for v in vecs:
                p = dict(zip(range(1, npins + 1), v))
                for q, (val, oe) in exp(p).items():
                    st = sim.olmc(q, p)
                    if oe is not None:
                        assert st["oe"] == oe, "pin %d oe, pins %s" % (q, v)
                    if st["oe"] is None or st["oe"]:
                        assert st["value"] == val, "pin %d, pins %s" % (q, v)
                if ctrl:
                    ctrl(sim, p)
            print("ok   %s" % name)
        except AssertionError as e:
            print("FAIL %s: %s" % (name, e))
            ok = False
    print("PASS" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
