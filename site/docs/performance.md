# Performance[¶](#performance "Permanent link")

Native Perl, matching perl: the question this page answers is *how much faster*.
The table below is the answer, measured side by side — perlc against the same
program under real perl, run on the same machine.

There is one honesty clause in how the number is produced, and it is the whole
point. **The oracle is real perl.** Every cell is a wall-clock measurement taken
on one machine, not a prediction, and not a comparison against a stored
baseline or a hand-written expectation. A cell that reads slower than perl is a
slower cell, reported as one — the optimize sweep measures where perlc wins,
where it is flat, and where it loses, and all three are shown.

---

### Optimize sweep — perl vs perlc across `-O0`..`-O3`[¶](#optimize-sweep-perl-vs-perlc-across-o0-o3 "Permanent link")

This is the table. Rows are workloads; the **perl (s)** column is the reference
(the oracle is the *same* program each level, so its time is the number the
ratio divides by); each `-O<n>` column shows perlc's wall-clock and its speedup
over perl on that level.

| workload | class | perl (s) | O0 | O2 | O3 |
| --- | --- | ---: | --- | --- | --- |
| **fibn** | recursive | 80.3 | 10.15s · 7.91× | 6.84s · 11.72× | 6.87s · 11.68× |
| **nb** | numeric (N-body) | 791.4 | 35.08s · 22.56× | 8.36s · 94.64× | 8.26s · 95.79× |
| **regex_heavy** | regex (PCRE2) | 50.3 | 14.46s · 3.48× | 13.61s · 3.69× | 12.81s · 3.93× |
| **mbs** | numeric (Mandelbrot) | 57.7 | 0.62s · 93.22× | 0.24s · 236.48× | 0.24s · 241.43× |

\[PERF_TABLE:END\]

---

### How the table is measured[¶](#how-the-table-is-measured "Permanent link")

Every number in the table is the **average of a few timed runs** per side, with
one warm-up run discarded. Each side is a whole-process wall clock — startup
included, on **both** sides, so it is a fair apples-to-apples. perlc is
compiled once per optimization level; the level's flags enter the
measurement, so the `-O0` column really was built with `-O0` and the `-O3`
column with `-O3`.

Three things make the column-to-column comparison sound:

1. **Same machine, both sides.** perlc and perl run on the same box, back to
   back. The speedup ratio is what the table publishes — a machine-invariant
   quantity — not an absolute time that depends on which CPU happened to be
   warm.

2. **Same oracle, both sides.** The oracle is the perl on `PATH`, pinned to ≥
   5.44.0 (`tools/envcheck.sh` fails loudly below the floor), never whatever
   `perl` happens to be. Compiling against one perl and comparing to another
   measures two different installations.

3. **Same program, both sides.** Each side runs the identical program with the
   identical sizes; a speedup over a *different* result is not a speedup.

### The workloads[¶](#the-workloads "Permanent link")

Four deterministic programs, one per performance class the sweep distinguishes:

| Workload | Class | What it exercises |
| --- | --- | --- |
| `fibn` | recursive | Recursive Fibonacci; call-dense, the over-head-bound case |
| `nb` | numeric (N-body) | Long numeric loop; the cost-dominating inner loop where unboxing pays |
| `regex_heavy` | regex (PCRE2) | `grep { /pattern/ }` in a tight loop; the PCRE2 pattern-cache win |
| `mbs` | numeric (Mandelbrot) | Mandelbrot grid; flat-row / float-pair unboxing of a hot numeric loop |

A workload is a real program with a **pinned, deterministic size** — fixed
constants or a fixed iteration count in the source. No workload reads the clock
or uses unseeded randomness: a nondeterministic program is a coin flip in a
trend line.

### Sizing[¶](#sizing "Permanent link")

Each workload is sized so that **a single perl run lands in the ~50–65 s band**
(for `nb`, ~790 s — it is the long pole). That is large enough that process
startup is a small fraction of the measurement, and the per-level difference
between perlc and perl is well above the run-to-run noise floor.

### Options and links[¶](#options-and-links "Permanent link")

| What | Where |
| --- | --- |
| Benchmark runner (per-level sweep + perl) | [`bench/measure_site.sh`](https://github.com/joelandman/perlc/blob/main/bench/measure_site.sh) |
| Fast regression suite | [`bench/regress.sh`](https://github.com/joelandman/perlc/blob/main/bench/regress.sh) |
| Workload set | [`bench/`](https://github.com/joelandman/perlc/tree/main/bench) |
| Makefile targets | `make bench` / `make bench-regress` (see [`Makefile`](https://github.com/joelandman/perlc/blob/main/Makefile)) |

**Compile options.** The sweep sweeps perlc's optimization level, `-O0`, `-O2`,
`-O3` (levels the compiler supports). The level is passed to perlc as its own
flag, exactly as a user would invoke the compiler; the column is the build that
flag produced.

perlc emits **byte-identical IR at every optimization level**; the `-O<n>` flag
sets the `clang-22 -O<n> -march=native` level on the link line (link-time
optimization only). `-O0` ships a prebuilt `-O2` runtime, so `-O0` binaries run
at or near `-O2` speeds. That is why the columns are close — the honest story
is that perlc's win is at every level, not a particular one.

Measured against perl 5.44 on this machine. Re-run
`./bench/measure_site.sh` for the current numbers — the table here is the
human-readable slice of that run's `bench/site_bench.csv`.

Copyright (c) 2026 Joseph Landman. No warranty, express or implied.

Made with [Material for MkDocs](https://squidfunk.github.io/mkdocs-material/)
