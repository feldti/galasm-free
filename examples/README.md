# Examples

Each file shows one part of the source language and explains it in its
comments. Reading them in order is a short tutorial.

| File | Device | Mode | Shows |
|------|--------|------|-------|
| [01-gates.pld](01-gates.pld) | GAL16V8 | simple | file structure, pin list, comments, operators, line continuation, `VCC`/`GND` |
| [02-polarity.pld](02-polarity.pld) | GAL16V8 | simple | active-low pins, `/` on the left-hand side, the polarity table |
| [03-expressions.pld](03-expressions.pld) | GAL16V8 | simple | parentheses, De Morgan, simplification, kept hazard terms, automatic output inversion |
| [04-tristate.pld](04-tristate.pld) | GAL16V8 | complex | `.E`, `.T`, bidirectional pins, open-drain outputs, I/O pins used as inputs |
| [05-registered.pld](05-registered.pld) | GAL16V8 | registered | `.R`, clock and `/OE` pins, shift register, counter, combinatorial outputs next to registers |
| [06-gal20v8.pld](06-gal20v8.pld) | GAL20V8 | complex | the 24-pin variant, active-low enable input |
| [07-gal22v10.pld](07-gal22v10.pld) | GAL22V10 | – | `AR` and `SP`, per-pin term counts, active-low registers, a 16-term output |
| [08-gal20ra10.pld](08-gal20ra10.pld) | GAL20RA10 | – | `.CLK`, `.ARST`, `.APRST`, gated clocks |

Assemble an example with

```sh
galasm examples/01-gates.pld
```

This writes `01-gates.jed` (the fuse map for the programmer) and three
listings next to it: `.chp` (chip diagram), `.pin` (pin list) and `.fus`
(fuse map in readable form). The `.fus` file shows which product terms
galasm generated for each output.

`make test` also runs `tests/check_examples.py`. That script simulates the
JEDEC file of each example and checks that it behaves as the comments
describe.

## License

The examples are dedicated to the public domain
([CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/)). Copy
them into your own designs, with or without attribution, under any
license.
