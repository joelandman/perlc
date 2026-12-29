# Minimum viable environment

perlc is an AOT compiler that lowers a Perl 5 subset to LLVM IR and links a C
runtime. The correctness gate (`make test-all`) diffs perlc output against **real
perl**, so the gate result depends on the host toolchain and on which perl
modules happen to be installed. This document lists the minimum environment
needed to run the full test sets, how perl and the toolchain are resolved, and
the safety rails that stop a moving machine from silently producing a wrong
result.

See also: `README.md` (user-facing), `CLAUDE.md` (project state + workflow).

---

## 1. Minimum viable environment

Everything below is required for `make` to build `./perlc` and for
`make test-all` to come back **all PASS**.

| Program | Version | Purpose |
|---|---|---|
| Host C++ compiler | **g++ 15** (tested) | compiles the perlc front end (`*.cpp`) |
| C compiler for the runtime | **clang major 22** (pinned) | compiles `src/runtime.c`, `mini-gmp.c`, `native_stdlib.c` |
| LLVM | **major 22** (pinned) — `llvm-config-22`, `clang-22` | LLVM IR emission + link (`-lLLVM-22`, `<llvm/...>` from `llvm-22/include`) |
| Oracle perl | **≥ 5.44.0** (pinned floor) | reference interpreter the gate diffs against |
| Link libraries | `libpcre2-8`, `libsqlite3`, `libcrypto` (OpenSSL), `libz`, `libatomic` | linked into `./perlc`; `pthread`/`dl` come from glibc |
| Perl modules | **core only** for the gate | see §4 — optional modules SKIP, never FAIL |

The C-runtime clang is pinned (major 22, default `clang-22`). The front end
still compiles with g++ regardless. If both `clang-18` and `clang-22` are
installed, the build and `make preflight` use `clang-22` explicitly (via
`CC := $(CLANG)` with `CLANG ?= clang-22`), so clang-18 on `PATH` never leaks
into the runtime compile.

If any of the programs above is missing or the pinned major is wrong, the build
**fails loudly before compiling** (see §3).

---

## 2. How perl and the toolchain are resolved

### Perl — `$PERL`

The oracle perl is `$PERL`, defaulting to `perl` on `PATH`. Every test entry
point (harness, realworld compare, runtime survey, bench, eval-inline check)
calls `tools/envcheck.sh --perl`, which:

1. requires `$PERL` to be runnable,
2. reads its version from `$]`,
3. requires it to be **≥ 5.44.0**, and
4. exits nonzero (loudly) if missing or below the floor.

The floor matches what the runtime hardcodes as `$^V` (`v5.44.0`,
`src/runtime.c`); a lower oracle would give a wrong comparison baseline **and**
wrong `$^V`/`$]` inside compiled programs. Override with:

```bash
PERL=/path/to/perl/5.44/bin/perl make test-all
PERLC_PERL_FLOOR=5.36 make test-all      # relax the floor (not recommended)
```

> On this host `/usr/bin/perl` is 5.40 while the oracle on `PATH` is 5.44.
> Pointing at the 5.40 binary makes the gate fail loudly rather than compare
> against the wrong baseline.

### Toolchain — pinned majors

The Makefile pins and verifies the clang/LLVM majors via
`tools/envcheck.sh --toolchain`, run automatically as an order-only prereq of
the build (`make preflight`). Pins (all overridable):

| Variable | Default | Checked |
|---|---|---|
| `CLANG` | `clang-22` | the C-runtime compiler, present |
| `CLANG_MAJOR` | `22` | reported clang major must equal it |
| `LLVM_CONFIG` | `llvm-config-22` | present; drives `-I$(... --includedir)` |
| `LLVM_EXPECT` | `22` | reported LLVM major must equal it (`-lLLVM-22`, include path) |

The LLVM `-I` include path is now **derived** (`$(shell $(LLVM_CFG) --includedir)`)
instead of being hardcoded to `/usr/lib/llvm-22/include`, so the build follows
whatever `llvm-config-22` reports. A major mismatch fails the build with a
message such as:

```
[ENVFAIL] clang major is 21 (from 'clang-21'), but the runtime build pins 22.
[ENVFAIL] The C runtime is compiled with clang 22; set CLANG_EXPECT=22 ...
```

> The C runtime clang and LLVM are pinned to the *same* major here (clang 22,
> LLVM 22) — the runtime is compiled with clang-22 and linked against
> llvm-22. The gate fails if *either* drifts from its pin.

---

## 3. The environment gate — `tools/envcheck.sh`

`tools/envcheck.sh` is the single source of truth for the environment rails.

```
tools/envcheck.sh [--perl | --toolchain | --all]     # --all is the default
```

- **`--perl`** — perl on `PATH` (`$PERL`) present and `≥ $PERLC_PERL_FLOOR`
  (default `5.44.0`).
- **`--toolchain`** — clang and LLVM present at the pinned majors and the
  required link libraries (`libpcre2-8`, `libsqlite3`, `libcrypto`, `libz`,
  `libatomic`) resolvable.
- On **success** it is silent unless `ENVCHECK_VERBOSE=1`.
- On **failure** it prints the problem to stderr and exits `1`.

It is wired into every test entry point so a wrong environment aborts loudly:

| Entry point | Call | Effect on a bad env |
|---|---|---|
| `make` / `make all` | `.env-ok` prereq of the build (`make preflight`) | **build aborts before compiling** |
| `make test-all` | harness (`tests/harness.sh`) | harness aborts |
| `make test-realworld` | `tests/realworld/run_compare.sh` | compare aborts |
| `#11 runtime survey` | `tests/realworld/survey/survey.sh` | survey aborts |
| perf bench | `bench/bench.sh` | bench aborts |
| eval-inline check | `tests/eval_inline_nospawn.sh` | check aborts |

Run it standalone any time:

```bash
make preflight                     # toolchain check only
./tools/envcheck.sh --all          # perl + toolchain
ENVCHECK_VERBOSE=1 ./tools/envcheck.sh --all
```

Overrides (see §2): `PERL`, `PERLC_PERL_FLOOR`, `CLANG`, `CLANG_MAJOR`,
`LLVM_CONFIG`, `LLVM_EXPECT`.

---

## 4. Perl modules — core only; optional modules SKIP, never FAIL

The gate (`tests/*.pl`) uses **only core Perl modules**. `make test-all` needs
no CPAN installs. A few `use lib`-local fixtures under `tests/lib/` back the
`D310::`, `E::`, and `Some::Unresolvable::Module` tests, and are discovered via
the test's own `use lib`.

If a test `use`s a module that is **not installed** for the oracle perl, the
harness reports **SKIP**, not FAIL (harness.sh line ~313): perl could not start
the program, so there is no reference behavior to compare — an environment
limitation, not a perlc bug.

In a clean gate run the SKIPs look like:

```
SKIP cpanel_json_xs_{smoke,deep}.pl   (skipped by default — run explicitly)
SKIP dbi_sqlite.pl                    (skipped by default — needs SQLite)
SKIP xs_ffi.pl                        (skipped by default — needs an FFI .so)
SKIP text_csv_{smoke,deep}.pl         (perl could not start — Text::CSV_PP not installed)
```

Optional modules that trigger SKIP when absent on the oracle perl include
`Text::CSV` / `Text::CSV_PP` (perlc implements them natively; the perlc side
still runs) and `DBI` + `DBD::SQLite` (skip-by-default). Install them to turn
those SKIPs into PASSes if you want, but they are not required for a green
gate.

---

## 5. Reproducing a green gate

```bash
make clean && make        # perlc; aborts loudly on a bad toolchain
make test-all             # 963/963 PASS vs perl, 0 FAIL (plus D271/D276/D259/USE_IF_WARN checks)
```

`make clean && make` after any pull — object files have been left stale
before. The toolchain gate (`.env-ok`) runs on every `make`, so a toolchain
changed between builds is caught immediately.

### Not a gate (reports only, always exit 0)

- `make test-realworld` — compile-only real-system-script corpus;
  `missing-module` / `parse-error` are reports, not failures.
- `tests/realworld/survey/survey.sh` — the **#11 MVP blocker**: compiles AND
  runs 80 real host scripts under perl and perlc, diffs byte-for-byte. Run it
  to get the live pass count.

---

## 6. Environment sensitivity (known flakiness)

A passing gate is not byte-stable run-to-run for one benign reason — do not
treat it as a regression:

- **`each` / hash ordering** is randomized per perl process, so tests that
  print hash keys in `each` order differ in sequence (never in set). The gate
  tolerates this within tolerance; do not chase it.

**`binary_trees.pl` used to flake** under the parallel worker pool (NOT float
rounding — the old note here misdiagnosed the mechanism; there are no floats in
the check). RESOLVED 2026-12-28: the gated `tests/binary_trees.pl` is now a
safe (locked) variant — `lock(@tasks)` around the `shift @tasks, shift @tasks`
work-pair grab and `lock(@checks)` around the `$checks[$depth] += $check`
accumulate — so both shared operations are atomic and the output is
deterministic (byte-identical perl vs perlc, standalone and under 24-way load).
The original was racy by design: a compound `+=` on `: shared` data is
non-atomic in real perl too (micro-test: perl loses ~2/3 of the updates, perlc
~half), so its stable output was scheduling luck. The racy original is
preserved in git history; the full analysis, the safe/unsafe notes, and the
still-deferred runtime atomic-RMW proposal are in
`docs/shared_rmw_atomicity_design.md`. Do not re-add the unsafe version as a
second `tests/*.pl` — the harness globs every `tests/*.pl`, so it would be
gated and re-flake.

---

## 7. Toolchain overrides cheat-sheet

```bash
# point at a different oracle perl
PERL=/opt/perl/5.44/bin/perl make test-all

# move the pinned toolchain (set clang and llvm majors together — they track)
CLANG=clang-23 CLANG_MAJOR=23 LLVM_EXPECT=23 make preflight   # clang 23, LLVM 23

# relax the perl floor (only if your oracle genuinely predates 5.44)
PERLC_PERL_FLOOR=5.36 make test-all

# raw perlc args / opt level
PERLC_FLAGS='-O2 -g' OPT_LEVEL=2 make test-all
```

---

## 8. Installing clang-22 / llvm-22 into a local prefix

The gate (and the build) pin clang **22** and LLVM **22**. If your machine does
not already ship those system-wide, or you want an isolated, user-owned copy,
`tools/install_toolchain.sh` downloads the `.debs` and extracts them into a
directory of your choice — **no sudo, no change to your apt configuration**.

```bash
# 1. install into a directory you choose (default: ./llvm-toolchain-22)
tools/install_toolchain.sh ~/llvm-toolchain-22

# 2. put it on PATH + set the perlc pins (idempotent — safe to source repeatedly)
source ~/llvm-toolchain-22/llvm22-env.sh

# 3. build against the local prefix
make clean && make
```

- `llvm22-env.sh` is generated by the installer (not committed — it embeds the
  absolute install path). `source`-ing it prepends `<prefix>/usr/bin` to `PATH`
  (with a guard so repeated sourcing does not grow `PATH`) and sets
  `LD_LIBRARY_PATH` plus the gate pins. Because the Makefile derives both
  `-I` (via `llvm-config-22 --includedir`) and the link line (via
  `--ldflags --libs`) from `llvm-config-22`, once the extracted
  `llvm-config-22` is first on `PATH` the whole build follows the local prefix.
- On a machine that **already** has clang-22 / llvm-22 system-wide, the script
  short-circuits ("valid prefix already present") — nothing to do. Re-run with
  `--force` to rebuild.
- The install is per-machine/per-user; each machine gets its own prefix —
  source the relevant one in each shell.
- The script picks a fetch method automatically (`--method auto`, default):
  - **`apt`** — `apt-get download` when clang-22 is already in your configured
    repos (e.g. Ubuntu universe, or any box where you have already added
    https://apt.llvm.org). This is what runs on a box that ships clang-22.
  - **`pool`** — download the exact `.debs` straight from
    `https://apt.llvm.org/<codename>/pool/main/l/llvm-toolchain-22/` via curl
    when clang-22 is **not** in your repos. This is the path for a stock
    **Ubuntu 24.04** and **Linux Mint** box, where clang-22 is absent from the
    default repos (noble ships clang-18). No sudo, no apt config. The `.debs`
    are ABI-matched to the host's base codename (see below), so the extracted
    tools resolve their base libraries (`libxml2`, `libz3`, `libzstd`,
    `libcurl`, `libffi`, `libstdc++`, `binutils` omitted — clang links against
    the system linker).
- `--method {auto|apt|pool}` selects the method; `--codename <base>` overrides
  the detected base codename (used only by `--method pool`).
- Base-codename detection: Ubuntu uses `VERSION_CODENAME` from
  `/etc/os-release`; **Linux Mint** sets `UBUNTU_BASE` (its Ubuntu base), which
  the installer prefers — so Mint 22 installs the `noble` pool and Mint 21 the
  `jammy` pool. apt.llvm.org keeps a fetchable pool for the base codenames
  `focal`, `jammy`, `noble`.
