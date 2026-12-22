# perlc[¶](#perlc "Permanent link")

Native Perl binaries — **AOT-compiled from Perl, byte-for-byte vs real perl.** No
JIT, no interpreter to ship, no runtime to bundle.

[How it works](#what-it-does) · [Quick start](https://github.com/joelandman/perlc/blob/main/README.md) · [On GitHub](https://github.com/joelandman/perlc)

---

## What it does[¶](#what-it-does "Permanent link")

`perlc` takes a Perl 5 subset and lowers it to LLVM IR that links against a C
runtime (`src/runtime.c`) and a normal `libc`, compiled with `clang-22`. At
compile time it produces a native executable; there is no runtime interpreter.

```
source.pl  →  Lexer  →  Parser  →  AST  →  Codegen  →  LLVM IR  →  clang-22  →  binary
                                                                             ↑
                                                                       runtime.c (linked in)
```

At runtime the compiled binary just runs — it is a static link against
`runtime.c`, with no perl process behind it:

```
perlc prog.pl -o prog
./prog            # runs, matching perl
```

### Self-contained

A single native binary. perlc emits LLVM IR, and `clang-22` compiles that IR
together with the bundled `runtime.c` into one executable. No perl dependency
to ship.

### Perl-correct

Correctness is differential against **real perl** (the oracle is the perl on
`PATH`, pinned to ≥ 5.44.0), never a hardcoded expectation. Completeness is
measured and published, never gamed.

### Measured completeness

The correctness gate (`make test-all`) diffs perlc output against real perl,
workload by workload. It is tracked for regressions, not chased to an
unmeasurable 100% — the residual (real scripts perlc does not yet parse) is
documented as the ceiling, not masked. See [`TESTS.md`](https://github.com/joelandman/perlc/blob/main/TESTS.md)
for the current accounting.

## How correctness is measured[¶](#how-correctness-is-measured "Permanent link")

Progress is reported as a pass rate over the perlc test suite:

- **Differential oracle** — each test is run under perlc and under real perl;
  outputs are diffed. No expected output is stored by the project beyond the
  gate's own fixtures.

- **No regression** — the gate is the gate. A `bench-regress` baseline
  gates performance; a drop must be explained, not absorbed.

- **Honest ceiling** — the divergence between perlc and perl on real-world
  scripts is a standing survey (`make test-realworld`), documented, not hidden.

## How perlc performs[¶](#how-perlc-performs "Permanent link")

Native Perl, matching perl: the question this table answers is *how much faster*.
Every cell is a wall-clock measurement taken on one machine, perlc compiled once
per optimization level against real perl running the same program.

| workload | class | perl (s) | O0 | O2 | O3 |
| --- | --- | ---: | --- | --- | --- |
| **fibn** | recursive | 80.3 | 10.15s · 7.91× | 6.84s · 11.72× | 6.87s · 11.68× |
| **nb** | numeric (N-body) | 791.4 | 35.08s · 22.56× | 8.36s · 94.64× | 8.26s · 95.79× |
| **regex_heavy** | regex (PCRE2) | 50.3 | 14.46s · 3.48× | 13.61s · 3.69× | 12.81s · 3.93× |
| **mbs** | numeric (Mandelbrot) | 57.7 | 0.62s · 93.22× | 0.24s · 236.48× | 0.24s · 241.43× |

\[PERF_TABLE:END\]

The full picture — how every number is measured, the workloads, and the compile
and link options — is at [Performance](performance/).

## Gates[¶](#gates "Permanent link")

Release readiness is six measurable gates, all green:

| Gate | Bar |
| --- | --- |
| `make test-all` | 963/963 byte-for-byte vs perl, 0 FAIL |
| `make test-optN` | the full diff at each optimization level (0–5) |
| `make test-realworld` | compile-only real-script survey, no regression |
| `make bench-regress` | perlc runtime vs `bench/baseline.csv` (< 10% regression) |
| `make preflight` | clang-22 / llvm-22 majors pinned, no drift |
| `make test-tsan` | threads::shared quiet under ThreadSanitizer |

## Get involved[¶](#get-involved "Permanent link")

- **Docs:** [Usage](https://github.com/joelandman/perlc/blob/main/README.md) · [TESTS.md](https://github.com/joelandman/perlc/blob/main/TESTS.md) · [MVP_ROADMAP.md](https://github.com/joelandman/perlc/blob/main/MVP_ROADMAP.md)
- **Code:** [Repository](https://github.com/joelandman/perlc) · [Issues](https://github.com/joelandman/perlc/issues)

Copyright (c) 2026 Joseph Landman. No warranty, express or implied.

**License.** perlc is a derivative of Perl and is licensed under the same
dual-license as Perl itself: you may copy, modify, and distribute it under the
terms of either the GNU General Public License version 2 (or, at your option,
any later version) **or** the Artistic License version 1.0 (or, at your option,
any later version). See [LICENSE.txt](https://github.com/joelandman/perlc/blob/main/LICENSE.txt).

Made with [Material for MkDocs](https://squidfunk.github.io/mkdocs-material/)
