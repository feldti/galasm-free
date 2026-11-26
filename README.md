# galasm-free – a free GAL assembler

`galasm-free` provides the command `galasm`, which turns logic
equations into JEDEC fuse maps for the classic Lattice GAL devices and
their Atmel/Microchip compatibles. You can program the resulting `.jed`
file with any standard programmer, for example minipro/TL866 or XGecu.

| Device    | Compatible parts          | Status |
|-----------|---------------------------|--------|
| GAL16V8   | ATF16V8B/C, GAL16V8B/D/Z  | checked against reference JEDs |
| GAL20V8   | ATF20V8B                  | checked against reference JEDs |
| GAL22V10  | ATF22V10B/C, GAL22V10B/D  | checked against reference JEDs |
| GAL20RA10 |                           | written from the data sheet, no reference JED available |

This program is an **independent clean-room implementation** under the
MIT license. It reads the same source language as GALasm 2.1. The fuse
layouts come from the Lattice data sheets, and no GALasm code was used or
looked at. Unlike GALasm (which forbids commercial use), you can use,
change and redistribute it freely, also commercially.

## Building

```sh
git clone https://github.com/feldti/galasm-free.git
cd galasm-free
make            # needs only a C99 compiler
make test       # randomised equivalence tests (needs python3)
make install    # PREFIX=/usr/local by default
```

## Usage

```sh
galasm [-s] [-c] [-f] [-p] file.pld ...
```

| Option | Meaning |
|--------|---------|
| `-s`   | set the security fuse (`G1`) |
| `-c`   | don't write the chip diagram `file.chp` |
| `-f`   | don't write the fuse listing `file.fus` |
| `-p`   | don't write the pin list `file.pin` |

`file.jed` is always written. The tool stops on the first error, prints
`file:line: error: …` and exits with status 1.

## Source format

```
GAL16V8                 ; line 1: device type
COUNTER                 ; line 2: signature (up to 8 characters)

Clock En NC NC NC NC NC NC NC GND       ; pin names, pin 1 ... N
/OE   Q0 Q1 Q2 Q3 NC NC NC Carry VCC

Q0.R  = /Q0 * En + Q0 * /En              ; equations
Carry = Q0 * Q1 * Q2 * Q3 * En

DESCRIPTION
free text, ignored
```

* **Pins:** you list all pins in order, on as many lines as you like.
  Pin N/2 must be named `GND` and pin N must be named `VCC`. Use `NC`
  for unused pins.
* **Operators:** `*` or `&` (AND), `+` or `#` (OR), `/` or `!` (NOT).
  `;` starts a comment.
* **Constants:** `VCC` (true) and `GND` (false).
* **Parentheses** *(extension over GALasm)*: you can nest any
  expression, for example `Y = /(A * (B + /C))`. galasm expands it into a
  sum of products, then drops contradictory, duplicate and absorbed terms
  and merges terms like `a*x + a*/x`. These steps never add a hazard.
  galasm keeps terms you write in plain sum-of-products form in their
  original order. It does not remove redundant consensus terms, so
  hazard covers you add on purpose stay in.
* **Equations** can span several lines. An equation continues as long as
  a line ends with, or the next line starts with, an operator.

### Suffixes

| Suffix   | Meaning | Devices |
|----------|---------|---------|
| *(none)* | combinatorial output | all |
| `.T`     | tristate output (combinatorial) | all |
| `.R`     | registered output | all |
| `.E`     | output enable, one product term | all (not on 16V8/20V8 registered outputs, which use the /OE pin) |
| `.CLK`   | clock product term | GAL20RA10 |
| `.ARST`  | asynchronous reset product term | GAL20RA10 |
| `.APRST` | asynchronous preset product term | GAL20RA10 |

On the GAL22V10, `AR = …` (asynchronous reset) and `SP = …` (synchronous
preset) apply to all registers, with one product term each.

### Polarity

A `/` in front of a name in the pin list makes the pin **active low**.
Equations then use that name in positive logic:

```
/CS  ...            ; pin declaration
CS = A15 * /A14     ; pin goes LOW when A15 * /A14
```

Generally, the pin level is the right-hand side, inverted once for every
`/` in the pin declaration and once for every `/` on the left-hand side.
On the right-hand side a name means the same logical signal. For control
equations (`.E`, `.CLK`, …) a `/` in front of the name only repeats the
declared spelling and does not invert anything. This is the same as in
GALasm.

When an output needs more product terms than are available, galasm tries
the complement of the expression with inverted output polarity *(extension
over GALasm)*. It only does this for combinatorial outputs, because for
registers it would change the reset and preset states.

### GAL16V8 / GAL20V8 modes

galasm picks the mode automatically:

* **registered** if there is any `.R` output (pins 1/11 or 1/13 become
  Clock and /OE);
* **simple** if no output needs an output enable and no output is fed
  back;
* **complex** otherwise (the outermost macrocells then have no feedback);
* if neither fits, registered mode or simple mode with feedback as a
  fallback.

If no mode fits, the error message explains why for each mode.

## Compatibility with GALasm

`tests/compare_external.sh` assembles `.pld` files from several public
projects and compares the result fuse by fuse with the `.jed` files those
projects publish (made with GALasm 2.1 or Galette). The array, polarity,
mode and signature fuses match in every case, with these deliberate
differences:

* **Unused macrocells** stay safely disabled: AC1=1 with the output enable
  off (16V8/20V8), and S1=1, i.e. combinatorial with pin feedback
  (22V10). GALasm sometimes leaves AC1=0, which is an undocumented
  configuration in complex mode.
* A `GND` sum term can be encoded differently. It is "always false" in
  both encodings.

There are also small differences in behaviour:

* The signature ends at a `;` comment, and trailing whitespace is
  dropped.
* `VCC` in an equation does not turn on the GAL22V10 AR term (see
  GALasm issue #26).
* The `.chp`, `.fus` and `.pin` files are similar in content, but their
  layout is not identical.

## Examples

[`examples/`](examples/) contains a short tutorial: eight commented
designs, one per feature, for all four devices. The examples are public
domain (CC0), so you can use them as a starting point for your own designs.

## Tests

* `make test` assembles thousands of random designs on all four devices
  and all 16V8/20V8 modes. It simulates the resulting JEDEC files with a
  separate Python model of the devices and compares the outputs, output
  enables and control terms with a direct evaluation of the equations. It
  also checks error cases and both JEDEC checksums, and it simulates the
  examples to check that they do what their comments say.
* `tests/compare_external.sh` runs the reference comparison described
  above (needs network access).

## License

MIT, see [LICENSE](LICENSE). The files in `examples/` are CC0 1.0
(public domain).
