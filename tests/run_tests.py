#!/usr/bin/env python3
"""
galasm test suite.

1. Randomised equivalence tests: random designs are assembled, the
   resulting JEDEC file is parsed and simulated with an independent model
   of each device (tables typed in from the data sheet logic diagrams) and
   compared with a direct evaluation of the source equations.
2. Error tests: sources that must be rejected.
3. JEDEC checksum tests.

usage: run_tests.py path/to/galasm [iterations]
"""
import os
import random
import re
import subprocess
import sys

GALASM = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./galasm")
ITER = int(sys.argv[2]) if len(sys.argv) > 2 else 300
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out")
os.makedirs(OUT, exist_ok=True)

# --------------------------------------------------------------------------
# device models (independent of the C implementation)

V16 = {
    3: {2: 0, 3: 4, 4: 8, 5: 12, 6: 16, 7: 20, 8: 24, 9: 28,
        19: 2, 18: 6, 17: 10, 16: 14, 15: 18, 14: 22, 13: 26, 12: 30},
    2: {2: 0, 3: 4, 4: 8, 5: 12, 6: 16, 7: 20, 8: 24, 9: 28,
        1: 2, 18: 6, 17: 10, 16: 14, 15: 18, 14: 22, 13: 26, 11: 30},
    1: {2: 0, 3: 4, 4: 8, 5: 12, 6: 16, 7: 20, 8: 24, 9: 28,
        1: 2, 19: 6, 18: 10, 17: 14, 14: 18, 13: 22, 12: 26, 11: 30},
}
V20 = {
    3: {2: 0, 23: 2, 3: 4, 22: 6, 4: 8, 21: 10, 5: 12, 20: 14, 6: 16,
        19: 18, 7: 20, 18: 22, 8: 24, 17: 26, 9: 28, 16: 30, 10: 32,
        15: 34, 11: 36, 14: 38},
    2: {2: 0, 1: 2, 3: 4, 23: 6, 4: 8, 21: 10, 5: 12, 20: 14, 6: 16,
        19: 18, 7: 20, 18: 22, 8: 24, 17: 26, 9: 28, 16: 30, 10: 32,
        14: 34, 11: 36, 13: 38},
    1: {2: 0, 1: 2, 3: 4, 23: 6, 4: 8, 22: 10, 5: 12, 21: 14, 6: 16,
        20: 18, 7: 20, 17: 22, 8: 24, 16: 26, 9: 28, 15: 30, 10: 32,
        14: 34, 11: 36, 13: 38},
}
V10 = {1: 0, 23: 2, 2: 4, 22: 6, 3: 8, 21: 10, 4: 12, 20: 14, 5: 16, 19: 18,
       6: 20, 18: 22, 7: 24, 17: 26, 8: 28, 16: 30, 9: 32, 15: 34, 10: 36,
       14: 38, 11: 40, 13: 42}
RA10 = {2: 0, 23: 2, 3: 4, 22: 6, 4: 8, 21: 10, 5: 12, 20: 14, 6: 16, 19: 18,
        7: 20, 18: 22, 8: 24, 17: 26, 9: 28, 16: 30, 10: 32, 15: 34, 11: 36,
        14: 38}
# GAL22V10: (first row incl. output enable row, number of sum terms)
V10_ROWS = {23: (1, 8), 22: (10, 10), 21: (21, 12), 20: (34, 14),
            19: (49, 16), 18: (66, 16), 17: (83, 14), 16: (98, 12),
            15: (111, 10), 14: (122, 8)}

DEVS = {
    "GAL16V8": dict(pins=20, cols=32, nfuses=2194, olmc=list(range(19, 11, -1))),
    "GAL20V8": dict(pins=24, cols=40, nfuses=2706, olmc=list(range(22, 14, -1))),
    "GAL22V10": dict(pins=24, cols=44, nfuses=5892, olmc=list(range(23, 13, -1))),
    "GAL20RA10": dict(pins=24, cols=40, nfuses=3274, olmc=list(range(23, 13, -1))),
}


def parse_jed(path):
    data = open(path, "rb").read()
    assert data[0] == 2, "missing STX"
    etx = data.index(3)
    tsum = sum(data[: etx + 1]) & 0xFFFF
    assert int(data[etx + 1: etx + 5], 16) == tsum, "transmission checksum"
    text = data[1:etx].decode()
    fields = [f.strip() for f in text.split("*")[1:]]
    qf, dflt, fuses, csum = None, 0, None, None
    for f in fields:
        if f.startswith("QF"):
            qf = int(f[2:])
            fuses = [dflt] * qf
        elif f.startswith("F"):
            dflt = int(f[1:])
            fuses = [dflt] * qf
        elif f.startswith("L"):
            addr, bits = f[1:].split(None, 1)
            bits = re.sub(r"\s", "", bits)
            for i, b in enumerate(bits):
                fuses[int(addr) + i] = int(b)
        elif f.startswith("C"):
            csum = int(f[1:], 16)
    s = 0
    for i in range(0, qf, 8):
        s += sum(fuses[i + k] << k for k in range(8) if i + k < qf)
    assert csum == s & 0xFFFF, "fuse checksum"
    return fuses


class Sim:
    """Evaluates a fuse map for a given state of all pins."""

    def __init__(self, dev, fuses):
        self.dev, self.f = dev, fuses
        self.cols = DEVS[dev]["cols"]
        if dev == "GAL16V8":
            syn, ac0 = fuses[2192], fuses[2193]
        elif dev == "GAL20V8":
            syn, ac0 = fuses[2704], fuses[2705]
        if dev in ("GAL16V8", "GAL20V8"):
            self.mode = {(0, 1): 3, (1, 1): 2, (1, 0): 1}[(syn, ac0)]
            self.colmap = (V16 if dev == "GAL16V8" else V20)[self.mode]
        else:
            self.mode = 0
            self.colmap = V10 if dev == "GAL22V10" else RA10

    def colval(self, col, pins):
        """value of column 'col' (true/complement) for a pin state"""
        for p, c in self.colmap.items():
            if c == col & ~1:
                v = pins[p]
                if self.dev == "GAL22V10" and p >= 14:
                    s0, s1 = self.s(p)
                    if s1 == 0 and s0 == 1:     # registered active high:
                        v ^= 1                  # feedback is /Q = /pin
                return v ^ (col & 1)
        raise KeyError(col)

    def s(self, p):
        i = 23 - p
        return self.f[5808 + 2 * i], self.f[5809 + 2 * i]

    def row(self, r, pins):
        base = r * self.cols
        if self.dev == "GAL16V8" and not self.f[2128 + r]:
            return 0
        if self.dev == "GAL20V8" and not self.f[2640 + r]:
            return 0
        for c in range(self.cols):
            if self.f[base + c] == 0:
                try:
                    if not self.colval(c, pins):
                        return 0
                except KeyError:
                    # a connected column without a source: floating input
                    raise AssertionError("row %d uses unconnected column %d"
                                         % (r, c))
        return 1

    def olmc(self, p, pins):
        """returns dict: kind ('in','com','reg'), oe, value, extra rows"""
        d = {}
        if self.dev in ("GAL16V8", "GAL20V8"):
            top = 19 if self.dev == "GAL16V8" else 22
            arr = 2048 if self.dev == "GAL16V8" else 2560
            i = top - p
            xor, ac1 = self.f[arr + i], self.f[arr + 72 + i]
            rows = list(range(8 * i, 8 * i + 8))
            if self.mode == 1:
                if ac1:
                    return dict(kind="in", oe=0)
                d = dict(kind="com", oe=1)
            elif self.mode == 3 and ac1 == 0:
                d = dict(kind="reg", oe=None)
            else:
                d = dict(kind="com", oe=self.row(rows[0], pins))
                rows = rows[1:]
            s = max(self.row(r, pins) for r in rows)
            d["value"] = s if xor else 1 - s
            return d
        if self.dev == "GAL22V10":
            first, n = V10_ROWS[p]
            s0, s1 = self.s(p)
            s = max(self.row(r, pins) for r in range(first + 1, first + 1 + n))
            return dict(kind="reg" if s1 == 0 else "com",
                        oe=self.row(first, pins), value=s if s0 else 1 - s)
        # GAL20RA10
        i = 23 - p
        base = 8 * i
        xor = self.f[3200 + i]
        ar_true = all(self.f[(base + 2) * 40 + c] for c in range(40))
        ap_true = all(self.f[(base + 3) * 40 + c] for c in range(40))
        s = max(self.row(r, pins) for r in range(base + 4, base + 8))
        return dict(kind="com" if ar_true and ap_true else "reg",
                    oe=self.row(base, pins), value=s if xor else 1 - s,
                    clk=self.row(base + 1, pins), arst=self.row(base + 2, pins),
                    aprst=self.row(base + 3, pins))


# --------------------------------------------------------------------------
# random design generator

def rand_expr(rng, sigs, depth=0):
    r = rng.random()
    if depth > 2 or r < 0.35:
        if rng.random() < 0.03:
            return ("const", rng.choice([0, 1]))
        e = ("lit", rng.choice(sigs))
        return ("not", e) if rng.random() < 0.4 else e
    if r < 0.45:
        return ("not", rand_expr(rng, sigs, depth + 1))
    op = "and" if rng.random() < 0.55 else "or"
    n = rng.randint(2, 3)
    return (op, [rand_expr(rng, sigs, depth + 1) for _ in range(n)])


def render(e, rng, top=True):
    k = e[0]
    if k == "const":
        return "VCC" if e[1] else "GND"
    if k == "lit":
        return e[1]
    if k == "not":
        inner = render(e[1], rng, False)
        if e[1][0] in ("and", "or"):
            inner = "(" + inner + ")"
        return rng.choice(["/", "!"]) + inner
    sep = rng.choice([" * ", " & "]) if k == "and" else rng.choice([" + ", " # "])
    parts = []
    for x in e[1]:
        s = render(x, rng, False)
        if x[0] in ("and", "or"):
            s = "(" + s + ")"
        parts.append(s)
    return sep.join(parts)


def evaluate(e, val):
    k = e[0]
    if k == "const":
        return e[1]
    if k == "lit":
        return val[e[1]]
    if k == "not":
        return 1 - evaluate(e[1], val)
    vals = [evaluate(x, val) for x in e[1]]
    return int(all(vals)) if k == "and" else int(any(vals))


def gen_design(rng, dev):
    info = DEVS[dev]
    npins = info["pins"]
    olmc = info["olmc"]
    if dev in ("GAL16V8", "GAL20V8"):
        target = rng.choice([1, 2, 3])
        cmap = (V16 if dev == "GAL16V8" else V20)[target]
        inputs_ok = set(cmap)
    elif dev == "GAL22V10":
        target = 0
        inputs_ok = set(V10)
    else:
        target = 0
        inputs_ok = set(RA10)

    names, neg = {}, {}
    for p in range(1, npins + 1):
        if p == npins // 2:
            names[p] = "GND"
        elif p == npins:
            names[p] = "VCC"
        elif rng.random() < 0.08 and p not in olmc:
            names[p] = "NC"
        else:
            names[p] = "S%d" % p
            neg[p] = rng.random() < 0.25
    roles = {}
    for p in olmc:
        if names[p] != "S%d" % p:
            continue
        r = rng.random()
        if r < 0.25:
            continue                     # input / unused
        if dev in ("GAL16V8", "GAL20V8"):
            choices = {1: ["com"], 2: ["com", "tri"], 3: ["com", "tri", "reg"]}
            if target != 3 and p not in inputs_ok and rng.random() < 0.5:
                pass
            roles[p] = rng.choice(choices[target])
        else:
            roles[p] = rng.choice(["com", "tri", "reg"])
    sigs = [names[p] for p in inputs_ok if names.get(p, "").startswith("S")]
    if not sigs:
        return None

    eqs, lines = [], []
    for p, role in roles.items():
        lhs_neg = rng.random() < 0.3
        e = rand_expr(rng, sigs)
        sfx = {"com": "", "tri": ".T", "reg": ".R"}[role]
        if role == "tri" and rng.random() < 0.5:
            sfx = ""                     # plain = with .E also means tristate
        eqs.append(dict(pin=p, kind="data", neg=lhs_neg, expr=e, role=role))
        lines.append("%s%s%s = %s" % ("/" if lhs_neg else "", names[p], sfx,
                                       render(e, rng)))
        ctrl = []
        if role == "tri" or (role in ("com", "reg") and dev in
                             ("GAL22V10", "GAL20RA10") and rng.random() < 0.3):
            if role == "tri" or rng.random() < 0.5:
                ctrl.append("E")
        if dev == "GAL20RA10" and role == "reg":
            ctrl += ["CLK"] + [x for x in ("ARST", "APRST") if rng.random() < 0.5]
        for c in ctrl:
            ce = rand_and(rng, sigs)
            cneg = False
            eqs.append(dict(pin=p, kind=c, neg=cneg, expr=ce))
            lines.append("%s.%s = %s" % (names[p], c, render(ce, rng)))
    if dev == "GAL22V10":
        for g in ("AR", "SP"):
            if rng.random() < 0.4:
                ce = rand_and(rng, sigs)
                gneg = rng.random() < 0.2
                if gneg:
                    ce = ("not", ("or", [("not", x) for x in ce[1]])) \
                        if ce[0] == "and" else ce
                    gneg = False
                eqs.append(dict(pin=None, kind=g, neg=gneg, expr=ce))
                lines.append("%s = %s" % (g, render(ce, rng)))
    rng.shuffle(lines)

    decl = []
    for p in range(1, npins + 1):
        decl.append(("/" if neg.get(p) else "") + names[p])
    half = npins // 2
    src = "%s\nSig%03d\n\n%s\n%s\n\n%s\n\nDESCRIPTION\nrandom test\n" % (
        dev, rng.randint(0, 999), " ".join(decl[:half]), " ".join(decl[half:]),
        "\n".join(lines))
    return dict(dev=dev, src=src, names=names, neg=neg, eqs=eqs, roles=roles)


def rand_and(rng, sigs):
    n = rng.randint(1, 3)
    lits = []
    for _ in range(n):
        lit = ("lit", rng.choice(sigs))
        lits.append(("not", lit) if rng.random() < 0.4 else lit)
    return ("and", lits) if n > 1 else lits[0]


def check_design(design, path, rng, vectors=64):
    fuses = parse_jed(path)
    dev = design["dev"]
    sim = Sim(dev, fuses)
    npins = DEVS[dev]["pins"]
    names, neg = design["names"], design["neg"]
    sig_pin = {v: k for k, v in names.items()}
    data = {e["pin"]: e for e in design["eqs"] if e["kind"] == "data"}
    ctrl = {(e["pin"], e["kind"]): e for e in design["eqs"]
            if e["kind"] != "data"}

    for _ in range(vectors):
        pins = {p: rng.randint(0, 1) for p in range(1, npins + 1)}
        logical = {names[p]: pins[p] ^ int(neg.get(p, False))
                   for p in pins if names[p].startswith("S")}
        for p in DEVS[dev]["olmc"]:
            st = sim.olmc(p, pins)
            if p not in data:
                assert st["kind"] == "in" or st["oe"] == 0, \
                    "pin %d should be an input" % p
                continue
            e = data[p]
            want = evaluate(e["expr"], logical) ^ int(e["neg"]) ^ \
                int(neg.get(p, False))
            exp_kind = "reg" if e["role"] == "reg" else "com"
            assert st["kind"] == exp_kind, "pin %d kind %s" % (p, st["kind"])
            assert st["value"] == want, "pin %d value" % p
            if ("E" in [k for (q, k) in ctrl if q == p]):
                c = ctrl[(p, "E")]
                assert st["oe"] == evaluate(c["expr"], logical), "pin %d OE" % p
            elif st["oe"] is not None:
                assert st["oe"] == 1, "pin %d OE should be on" % p
            for k in ("CLK", "ARST", "APRST"):
                if (p, k) in ctrl:
                    assert st[k.lower()] == evaluate(ctrl[(p, k)]["expr"],
                                                     logical), "pin %d %s" % (p, k)
        if dev == "GAL22V10":
            for g, row in (("AR", 0), ("SP", 131)):
                c = ctrl.get((None, g))
                want = evaluate(c["expr"], logical) if c else 0
                assert sim.row(row, pins) == want, g
    return sim.mode


def random_tests():
    rng = random.Random(1234)
    stats = {"ok": 0, "skipped (too many terms)": 0}
    modes = {}
    for it in range(ITER):
        dev = list(DEVS)[it % 4]
        design = gen_design(rng, dev)
        if design is None:
            continue
        pld = os.path.join(OUT, "rnd%04d.pld" % it)
        open(pld, "w").write(design["src"])
        r = subprocess.run([GALASM, pld], capture_output=True, text=True)
        if r.returncode != 0:
            if "product terms" in r.stderr:
                stats["skipped (too many terms)"] += 1
                continue
            print("FAIL: galasm rejected", pld, "\n", r.stderr)
            return False
        try:
            m = check_design(design, pld[:-4] + ".jed", rng)
        except AssertionError as ex:
            print("FAIL:", pld, ex)
            return False
        modes[(dev, m)] = modes.get((dev, m), 0) + 1
        stats["ok"] += 1
    print("random tests:", stats)
    print("  device/mode coverage:", dict(sorted(modes.items())))
    return True


# --------------------------------------------------------------------------
# error tests

ERRORS = [
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\nR = A * Z\n",
     "unknown signal"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\nA = B\n",
     "not an output"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\nR = B\nR = C\n",
     "defined twice"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\n"
     "R.R = B\nQ = A\n", "has no input path"),   # pin 1 = clock
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\n"
     "R.R = B\nQ.E = B\nQ = B\nR.E = C\n", ".E is not possible"),
    ("GAL16V8\nX\nA B C D E F G H I VCC J K L M N O P Q R GND\n",
     "must be named GND"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\n"
     "R.R = B*C + B*D + B*E + B*F + B*G + B*H + B*I + C*D + C*E\n",
     "product terms"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\n"
     "R = B*C*D*E + /B*/C*D*E + /B*C*/D*E + /B*C*D*/E + B*/C*/D*E"
     " + B*/C*D*/E + B*C*/D*/E + /B*/C*/D*/E + F*G\n",
     "product terms"),
    ("GAL22V10\nX\nA B C D E F G H I J K GND M N O P Q R S T U V W VCC\n"
     "W.R = A\nW.ARST = B\n", "use AR and SP"),
    ("GAL20RA10\nX\nA B C D E F G H I J K GND M N O P Q R S T U V W VCC\n"
     "W.R = B\n", "needs a clock"),
    ("GAL20RA10\nX\nA B C D E F G H I J K GND M N O P Q R S T U V W VCC\n"
     "W = A\n", "preload"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\n"
     "R.E = A * B + C\nR = A\n", "output enable needs 2 product terms"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\nR = (A * B\n",
     "')' expected"),
    ("GAL16V8\nX\nA B C D E F G H I GND J K L M N O P Q R VCC\n"
     "R.E = A\nR = B\nQ = R\nK = J\nO = N\n", "can not fit design"),
    ("GAL99V9\nX\n", "unknown device"),
]


def error_tests():
    ok = True
    for i, (src, msg) in enumerate(ERRORS):
        pld = os.path.join(OUT, "err%02d.pld" % i)
        open(pld, "w").write(src)
        r = subprocess.run([GALASM, pld], capture_output=True, text=True)
        if r.returncode == 0 or msg not in r.stderr:
            print("FAIL: error test %d expected '%s', got rc=%d: %s"
                  % (i, msg, r.returncode, r.stderr.strip()))
            ok = False
    print("error tests: %d checked" % len(ERRORS))
    return ok


if __name__ == "__main__":
    good = error_tests()
    good = random_tests() and good
    print("PASS" if good else "FAILED")
    sys.exit(0 if good else 1)
