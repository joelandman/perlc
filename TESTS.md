# perlc — Tests

## Gate

`make` with no goal builds `./perlc` only. It does not run tests.
`make help` lists every target. The workflows below are the same ones
in README.md → "Build and test", kept here so a test change can be
checked without leaving this file.

**Policy:** every compiler fix ships a smoke test (`*_smoke.pl`) and a
deep test, verified byte-for-byte against real Perl.

### What each target runs

| Command | Builds | Runs | Compares with `perl`? | Pass looks like |
|---|---|---|---|---|
| `make` / `make all` | `./perlc` | nothing | no | `./perlc` exists. Current tree prints `Nothing to be done for 'all'.` |
| `make clean` | nothing (deletes `./perlc`, `./perlc_tsan`, `src/*.o`) | nothing | no | those files are gone |
| `make test` | `./perlc` | `test_do_filename.pl`, `test_require_simple.pl`, `dbi_sqlite.pl`, `xs_ffi.pl` | no, exit code only | each process exits 0 and prints `name=ok` |
| `make test-all` | `./perlc` | every `tests/*.pl` except the skip list | yes | `FAIL: 0` and exit 0, then `D271_OK`, `D276_OK`, `D259_OK`. 2026-11-30 was `PASS: 831` |
| `make test-full` | same as `make test-all` | same | yes | same |
| `make test-smoke` | `./perlc` | only `tests/*_smoke.pl`, still honoring the skip list | yes | `FAIL: 0` |
| `make test-assertion` | `./perlc` | the same four files as `make test` | yes | `Total compared: 4`, `PASS: 4` |
| `make test-realworld` | `./perlc` | compile each path in `tests/realworld/manifest.txt` | no, and the binaries are not executed | always exit 0. Summary line `total=… ok=…`. Report: `tests/realworld/last-report.txt` |
| `make test-tsan` | `./perlc_tsan` (does not replace `./perlc`) | `threads.pl`, `threads_atomic.pl`, `destroy.pl` under TSan | no | three `=== TSan: ===` sections, exit 0, no sanitizer report |
| `make test-tsan-full` | `./perlc_tsan` | every `tests/*.pl` except `dbi_sqlite.pl`, `xs_dbi_test.pl`, `xs_ffi.pl` | no | exit 0, no sanitizer report |
| `make test-valgrind` | `./perlc` | every `tests/*.pl` except those same three names, under memcheck | no | exit 0. On this host valgrind has died with SIGILL on perlc binaries (D151); a SIGILL fail is that environment, not a new leak result |
| `make test-optN` | `./perlc` | the `make test-all` set, compiled with `-ON` | yes | `FAIL: 0`. N is 0–5. `make test-opt` with no digit exits 2 |
| `make test-opt-matrix` | `./perlc` | the full diff three times, at `-O0`, `-O2`, `-O3` | yes | three `FAIL: 0` summaries |
| `make bench` | `./perlc` | `bench/bench.sh` on `bench/*.pl` | times only, writes `bench/results.csv` | CSV rows `name,perlc_ms,perl_ms,ratio` |
| `make bench-regress` | `./perlc` | `bench/regress.sh` on `fibn`/`nb`/`regex_heavy` | perlc run-time vs committed `bench/baseline.csv` (not vs perl) | exit 0 + `RESULT: PASS`; exit 1 if any benchmark regresses past `BENCH_TOLERANCE` (default 10%). Record a new baseline with `./bench/regress.sh --fix`. |

`tests/harness.sh` is the diff runner behind `test-all`, `test-smoke`,
`test-assertion`, `test-full`, `test-optN`, and `test-opt-matrix`.
Numeric tests (`nb.pl`, `nbody.pl`, `mbs.pl`, `fibn.pl`, `arith.pl`)
allow relative tolerance `TOLERANCE` (default `1e-9`). `mbs.pl` gets
300 seconds; other tests get `TIMEOUT_SEC` (default 60).

**Skipped by the diff gate unless the path is on the command line:**
`dbi_sqlite.pl`, `xs_ffi.pl`, `cpanel_json_xs_smoke.pl`,
`cpanel_json_xs_deep.pl`. `make test-assertion` names the first two,
so they run there. `xs_dbi_test.pl` is not in the harness skip list
(the file is not in this tree). `make test-tsan-full` and
`make test-valgrind` skip `dbi_sqlite.pl`, `xs_dbi_test.pl`, and
`xs_ffi.pl` by name.

### Concrete commands

One or two scripts, after `make`:

```bash
./tests/harness.sh tests/double_heredoc_smoke.pl tests/double_heredoc_deep.pl
```

Smoke set only, or the four assertion programs diffed against perl:

```bash
make test-smoke
make test-assertion
./tests/harness.sh --smoke-only tests/or_print_smoke.pl
```

A file the gate skips, run on purpose:

```bash
./tests/harness.sh tests/dbi_sqlite.pl
./tests/harness.sh tests/xs_ffi.pl
./tests/harness.sh tests/cpanel_json_xs_smoke.pl
```

Optimization gate for the change you are about to commit, then the
full matrix when the numbers matter:

```bash
make test-all
make test-opt0
make test-opt-matrix
```

Thread and leak checks. TSan compiles with
`TSAN_OPTIONS=die_after_fork=0` and runs the program with
`TSAN_OPTIONS=halt_on_error=1`:

```bash
make test-tsan
make test-tsan-full
make test-valgrind
```

System scripts, compile only. Do not run the binaries. Replace the
checked-in host snapshot only when you mean to:

```bash
make test-realworld
REALWORLD_UPDATE_BASELINE=1 make test-realworld
```

`REALWORLD_TIMEOUT` (default 60) is the per-script compile budget.
`PERLC=/path/to/perlc` selects the binary for the harness and for
`make test-realworld`.

Timing:

```bash
make bench
make bench BENCH_ARGS='-n 3 bench/nb.pl'
make bench BENCH_ARGS='--baseline'
make bench BENCH_ARGS='--compare'
```

Harness knobs: `OPT_LEVEL` (adds `-ON` unless `PERLC_FLAGS` already
contains `-O`), `PERLC_FLAGS` (raw extra perlc arguments),
`RUN_IN_PARALLEL=0` (serial), `CORE_DIVISOR` (pool size is
`nproc/CORE_DIVISOR`, default 2), `PERL` (reference interpreter).

**Real-script corpus** (`tests/realworld/`, 2026-10-15): `make test-realworld`
compiles the paths in `manifest.txt` and classifies each as ok,
missing-file, missing-module (`Can't locate`), parse-error, or
other-compile-error. It does not run the binaries and it always exits 0.
`tests/harness.sh` does not recurse, so these files stay out of
`make test-all`. The host snapshot is `baseline.txt` (rewritten only when
missing, or with `REALWORLD_UPDATE_BASELINE=1`). The 2026-10-15 baseline file still records the pre-D193 lines
(30 scripts, 15 ok, 10 missing-module, 5 parse-error, 0 other). After
D193–D195 those five still fail to compile, at later lines:
`splain` (`&$olddie` at line 589), `ucfq` (`<<` from a `format`
picture; `format`/`write` is a non-goal), `perlbug` and `perlthanks`
(`^` at line 1217, a `format` picture), and `zipdetails`
(`return '', '', 0` at line 2576). Missing Debian modules are not
harness failures. Refresh the file with
`REALWORLD_UPDATE_BASELINE=1 make test-realworld` when the error
lines should be the new snapshot.

## Scoreboard

**2026-09-10: 263 compared (pre-D107), 263 PASS, 0 FAIL** — re-verified
after the D107 fix with no regression, plus 2 new D107 tests verified
separately via the harness (265 total once counted together).

**2026-11-08: 635 compared (serial, 0 workers contention), 635 PASS, 0 FAIL.**
`mbs.pl` and `cplx_row_deep.pl` — which broke on 2026-11-07 with
`perl_alloc_float_pair(<null operand!>, <null operand!>)` from the
sub-inlining shadow fix (D211) — now compile clean and run byte-identical.
Corpus `tests/realworld`: 30 ok=28 missing-file=2 missing-module=0
parse-error=0 other-compile-error=0. Serial run is the stable gate; the
parallel runner (`RUN_IN_PARALLEL=1`, default ~32 workers on a 64-core host)
sometimes shows one FAIL on a *perl-side* thread-scheduling race (tree.pl's
non-atomic `@{shared} += $check`, or regression_bugs.pl's racy sub) — perlc
is deterministic and byte-identical to perl in isolation, so those single
contention fails are perl's, not a perlc regression.

**D215 (2026-11-08): block-value `if`/`unless`.** A block whose last
statement is `if`/`elsif`/`else` or `unless` (including a statement
modifier, a sub's implicit return, `grep`/`map`, and a `sort` comparator)
now yields the taken arm. A failed `if` with no `else` yields the
condition (`do { if (0) { "a" } }` is `0`). A failed `unless` yields the
original condition, not the `!` boolean. `return` inside such an arm
still returns; inside a `sort` comparator it stays the comparison result.
Tests: `tests/d215_block_if_value_{smoke,deep}.pl`. `make test-all`:
642 compared, 642 PASS, 0 FAIL.

**D215 1a / 1c (2026-11-30): trailing `return` and trailing print/say/printf
in a `do { BLOCK }`.** Two more of D215's block-value leftovers:

- **1a** — a trailing `return` in a `do { BLOCK }` at the top level of the
  program is a *real* sub-return, never a captured block value. With no
  enclosing subroutine, Perl dies with `Can't return outside a
  subroutine` (exit 255) and nothing after the `return` executes. Before
  the fix perlc either swallowed the return (ran on past it) or, once it
  tried to emit the return's `ret`, produced an invalid mid-basic-block
  terminator (the `ret` landed in the enclosing `my $x = do { ... }`'s
  `entry` block past the terminator). The fix (`emitBlockLast` in
  `src/codegen.cpp`) sets `realReturnInBlockValue_ = true` for a trailing
  `return` so the capture arm is skipped and the return falls through to
   the real sub-return path — gated on the enclosing function being main's
   clean-terminator `perl_die` longjmp. A `return` inside a value position in
   a sub or in an enclosing `eval { }` would have to emit a real LLVM `ret`
   or `br` mid-expression — past the enclosing assignment's own block — an
   invalid terminator — so those keep the old block-value capture behaviour
   and stay out of scope; 1a stays file-scope. A sort comparator
   (`swallowBlockReturn_`) still keeps the "return yields the comparator's
   list value" behavior. Tests:
  `tests/d215_do_return_filescope_{smoke,deep}.pl`.

- **1c** — the value of a `do { BLOCK }` whose trailing statement is
  `print` / `say` / `printf` is that call's return value, `1` on success
  (matching real Perl). Before the fix the trailing print-family verb was
  dropped and the block value was wrong. The fix emits the print-family
  statement's return as the block value in `emitBlockLast`. When the
  trailing statement is a *different* expression, that expression's value
  still wins (the print-family verbs only contribute their `1` when they
  are the last statement). Tests:
  `tests/d215_do_block_printvalue_{smoke,deep}.pl`.

`make test-all`: 818 compared, 818 PASS, 0 FAIL.

**D215 sort comparator (2026-11-30 note).** The non-last `return` inside a
`sort` comparator's `if` (an i64 return against a pointer return, LLVM
verify) was fixed in `e34e139` (`comparatorI64Return_`), with
`tests/d215_sortcmp_nonlast_return{,_smoke}.pl`. The open list below no
longer carries it.

**D277 (2026-11-30): scalar `tie`.** `tie $s, CLASS, LIST` (and
`tie my $s`) now attaches the `TIESCALAR` object to the scalar. The cell
carries `PV_FLAG_TIED` (bit 31, the last free flag bit) and the object
in `_pad_reserved`, the field a tied filehandle already uses.
- A boxed read calls `perl_tied_fetch`, which writes the `FETCH` result
  into the cell and returns the cell (consumers' ownership is unchanged).
  `perl_assign` writes the cell and then calls `STORE`. So after `untie`
  the variable holds the last value it fetched or stored, as in perl.
- `++`/`--`/`op=` on a tied scalar is bracketed by
  `perl_tied_rmw_begin`/`end`: one `FETCH`, the op, one `STORE`.
- `untie` calls `UNTIE` and drops the object (DESTROY fires when that
  was the last reference). `tied VAR` is a named unary routed as
  `Call "tied"` → `perl_tied`.
- Codegen hooks are emitted only when the program contains a scalar tie
  (`hasScalarTie_`); other programs get the same IR. Tie targets are kept
  off the unboxed i64/f64 paths, the AST inliner is off in tie programs
  (it can evaluate an argument twice), and the left operand of a boxed
  binary op is snapshotted so `$t + $t` adds two `FETCH` results.
- Tie method calls go through `tie_call`, which frees its arguments.
  `perl_dispatch_method` keeps its argument array (see the logged item
  below), which would have kept the tie object alive past `untie`.
- Two leaks found on the way: a statement-level `tie` was a bare
  `TieStmt` (its returned object was never freed; it is an `ExprStmt`
  now), and `ref(EXPR)` did not free an owned operand.
Tied arrays and hashes landed later as D284. Tests:
`tests/tie_scalar_{smoke,deep}.pl`.

**D278 (2026-11-30): undeclared package `@name` / `%name`.** Without
`my`/`our` (no strict), `$dd[2] = ...`, `$h{k} = ...`, `$m{"a","b"}`,
`delete`, `exists`, slices, and `local @name` were silently dropped:
`lookupArray`/`lookupHash` returned nullptr and about 80 call sites did
nothing. Only `push`/`unshift` worked, by declaring a scope-local array.
Both lookups now fall back to the package global in the runtime glob
registry (`main` keys the bare name, as D110/D231 already do). The
registry is a linear scan, so codegen caches the address of the glob's
own array/hash slot (`perl_glob_array_slot`/`perl_glob_hash_slot`; the
glob table is static) in a per-module global and loads the container
through it on each access. `local @name` saves and restores that slot,
and glob assignment rewrites it, so neither can leave a stale pointer.
`_`, `ARGV`, `ENV`, `INC`, `SIG`, `Config`, `ISA`, `EXPORT*`, and the
standard handles keep their own handling. Found on the way: a user
`sub fill` (or `sub wrap`) was routed to native `Text::Wrap::fill` even
without `use Text::Wrap`; a bare name now goes native only when the
package defines no sub of that name. Tests:
`tests/dynamic_containers_{smoke,deep}.pl`,
`tests/undeclared_containers_deep.pl`.

**Config snapshot (2026-11-30).** `tests/config_deep.pl` failed on
`$Config{perlpath}`: `src/config_data.h` was generated on another
machine (marvin, gcc 15, prefix `/home/joe/local`), while the host perl
is now built on hermes (gcc 13, prefix `/nvme/home/joe/local`).
`/home` is a symlink to `/nvme/home` and the two perl paths are the same
binary (same `readlink -f` and md5), so this was a stale snapshot, not a
code bug. `tools/gen_config_data.pl` regenerated the header from this
host; `perladmin`/`cf_email` is now `joe@hermes.scalability.org`.

**D300 (2026-12-05): which subs `defined &` / `exists &` see.**
- **Imported names are subs of the importing package.** Exporter aliases
  the glob, so after `package P; use E::IfList qw(alpha);` perl has
  `P::alpha` everywhere. perlc kept imports only in the parser's import
  map, so `defined &P::alpha`, `\&P::alpha`, `P->can('alpha')`,
  `P->alpha` and `\&{"P::alpha"}` failed (the last two returned undef).
  `resolveImport` now maps a qualified `Pkg::name` through Pkg's own
  import bucket, and codegen registers every imported compiled sub under
  `Pkg::name` at startup (`importAliases_`), which the runtime `can`,
  name lookup and method dispatch read.
- **Native modules.** `defined &POSIX::floor`, `defined &max` after
  `use List::Util qw(max)`, `defined &Dumper` after `use Data::Dumper`
  were all false: native functions have no sub body. perl's own answer
  now comes from `src/native_subs.h`, generated from the host perl by
  `tools/gen_native_subs.pl` (per module: the subs in its package after
  `require`, its default `@EXPORT`, its `%EXPORT_TAGS`; POSIX fills
  these in `import`, so the generator calls it). `recordNativeUse`
  (main.cpp) turns each native `use` into names: `M::f` for every sub of
  the module, `Pkg::f` for what the import list (or default `@EXPORT`, or
  a tag) brings in. The parser answers a literal `defined &NAME` from
  that set; a program that looks subs up by runtime name registers it
  with the runtime (`perl_register_native_defined`).
- **POSIX tags.** perlc's own POSIX tag table lacked most of perl's tags
  (`:math_h`, `:stdlib_h`, ...), so `use POSIX qw(:math_h)` was refused
  at compile time. A tag the table lacks now takes perl's list.
- **`defined &{EXPR}` / `defined &$name` / `defined &$code` called the
  sub** (and tested its result). They now test without calling
  (`perl_sub_defined_sv`); `defined &{EXPR}(...)` still calls.
- **`exists &NAME`** was a parse error. It is `defined &NAME` that also
  counts a forward declaration (`sub NAME;`), for literal and runtime
  names (`perl_sub_exists_sv`, `perl_register_declared_subs`). A forward
  declaration no longer counts as defined in the runtime sub table.
- Native functions as code values (`\&POSIX::floor`, `P->can('max')`)
  were left to D301, below.
Tests: `tests/d300_defined_sub_{smoke,deep}.pl`.

**D301 (2026-12-05): native module functions as code values.**
- **`\&POSIX::floor`, `\&max` after `use List::Util qw(max)`,
  `P->can('max')`, `List::Util->can('sum')`** gave undef / false; perl
  gives a code ref. A native function has no sub body, so the parser now
  defines one for each native taken as a code value: a literal `\&NAME`,
  or a name in a literal `->can('NAME')` / `UNIVERSAL::can(X, 'NAME')`.
  The sub is `__PERLC_NATIVE__::M::f`. A native call takes its arguments
  as written (`floor(@_)` would pass the count), so its body spells out
  `$_[0]`.. for zero to three arguments and passes `@_` beyond that.
  Codegen points `\&M::f` and `\&Pkg::f` at it when no compiled sub has
  the name, and registers it in the method table as `M::f` and every
  `Pkg::f` it was imported as (`g_nativeTarget`, main.cpp), so `can` and
  `Pkg->f(...)` find it. `\&POSIX::floor == \&floor` holds.
- **`return NATIVE(...)` in list context** (also as a sub's last
  expression) evaluated the native in scalar context:
  `sub f { return List::Util::uniq(@_) }` returned the count and
  `fileparse` its first field. It now branches on the caller's context
  (`emitNativeReturn`).
- **`strftime($fmt, gmtime($t))`** passed `gmtime`'s scalar string, so the
  result used the current date. `localtime` / `gmtime` arguments of a
  native list function now spread.
- **`UNIVERSAL::can(X, 'name')`** as a function was an undefined-sub
  error.
- Not covered: a native named only at run time (`\&{"POSIX::floor"}`,
  `->can($name)`) gets no wrapper and stays undef. The `Pkg->max(1, 2)`
  form does not print perl's "isn't numeric in subroutine entry" warning
  for the invocant.
Tests: `tests/d301_native_coderef_{smoke,deep}.pl`.

**D306-D310 (2026-12-05), MVP blocker #11: found by the runtime survey
(`tests/realworld/survey/`).**
- **D306: list returns.** `return %h` and a sub ending in `%h` (or
  `%$r`) returned the key count in list context; they now return the
  key/value list (and the count in scalar context). `Module::CoreList`'s
  `_undelta` warned "Odd number of elements". A list-context call to an
  unqualified sub inside `package P` (`sort { } f()` in `M`) missed
  `P::f` (`callSubName`), so it sorted one list wrapper; `corelist`
  aborted with `free(): invalid pointer`. A call result that
  `emitArrayPtr` has no list case for (`File::Spec->splitpath`) was
  pushed into a list as one element and freed twice; the `!av`
  fallbacks now spread a list result, and File::Spec class methods have
  a list case. `pod2html` aborted in `Pod::Html::Util::unixify`.
- **D307: a sub installed in BEGIN** (`BEGIN { *DEBUG = sub () {0} unless
  defined &DEBUG }`, `*X = \&f`) is a known sub for the rest of the file
  (perl runs BEGIN before compiling on). The parser pre-scans BEGIN blocks
  (`beginGlobSubs_`); a bare `DEBUG` is a call, and with an empty
  prototype it takes no arguments (`DEBUG > 4`, `DEBUG + 1`). Every
  Pod::Simple user printed `Argument "DEBUG" isn't numeric`.
- **D308: string escapes and /x comments.** perl drops the backslash of an
  unrecognized non-word escape in a double-quoted string (`"\\\(bu"` is
  `\(bu`); perlc kept it (pod2man's bullets). `\{ \[ \- \:` get the
  D51 escaped-literal marker so `"$x\{a}"` stays unsubscripted; inside a
  `${ }` / `@{ }` block the text is code and keeps its escapes. A `#`
  comment in an `/x` pattern is not interpolated (Pod::Simple's comments
  name `$1`..`$6`, which warned uninitialized).
- **D309: Getopt::Long.** A `qw[...]` spec list after the hash ref lost
  all but its last spec (a LIST builtin's ArrayLit argument now spreads).
  `use Getopt::Long qw(:config ...)` now configures. `:s` / `:i` with no
  value give `""` / `0` instead of eating the next option. Names that
  collide under ignore_case warn `Duplicate specification "V" for option
  "v"` as perl does, and the later spec wins. `--noX` negates like
  `--no-X`.
- **D310:** `BEGIN { unshift @INC, 'DIR' }` / `push` with literal
  directories joins the module search path before the following `use`
  (aclocal, automake). `exec { PROG } LIST` and `system { PROG } LIST`
  parse, run PROG with LIST as its argv, never through the shell
  (Dpkg::IPC).
- Not covered: perl's `Can't exec "PROG": ...` warning when `system` or
  `exec` cannot start the program. `local our @x` does not parse.
Tests: `tests/d306_list_return_{smoke,deep}.pl`,
`tests/d307_begin_glob_sub_{smoke,deep}.pl`,
`tests/d308_escape_xcomment_{smoke,deep}.pl`,
`tests/d309_getopt_long_{smoke,deep}.pl`,
`tests/d310_begin_inc_exec_{smoke,deep}.pl` (+ `tests/lib/D310/`).

**D305 (2026-12-05, found by D301): File::Basename suffixes.**
- **`fileparse` suffixes are patterns.** perl matches each suffix as
  `(SUFFIX)$` under `/s`. perlc compared literal strings and skipped
  `qr//` suffixes, so `fileparse($p, qr/\.[^.]*/)` gave an empty suffix
  and `'\.c'` never matched. `fb_strip_suffixes` now compiles each one
  (a `qr//` as its `(?^...)` string).
- **Every suffix is tried**, in order, each against what the earlier ones
  left, and each match is prepended to the suffix: `fileparse($f, ".gz",
  ".tar")` gives `.tar.gz`. perlc stopped at the first match.
- **Suffixes given as an array** (`fileparse($f, @exts)`, `@$r`, slices)
  passed the element count. They now spread, for `fileparse` in both
  contexts and for `basename`.
- **`basename`** (literal suffixes, as perl's `\Q...\E`): a name that is
  only the suffix keeps it (`basename("/a/.pl", ".pl")` is `.pl`), and
  `basename("/")` is `/`.
- The suffix array is now freed.
- Not covered: a suffix that is not a valid pattern dies in perl; perlc
  skips it.
Tests: `tests/d305_basename_suffix_{smoke,deep}.pl`.

**D311 (2026-12-21): `each %{...}` returned from a sub lost its iterator to
pointer reuse — the `while (my @kv = nx(\%m))` loop reported EMPTY.** Found by
the gate (`make test-all` 960/961, the one failure was `container_misc_deep.pl`).
- A sub whose last statement is `each %{...}` runs fine the *first* time it is
  called: `perl_each_hash()` in `src/runtime.c` keeps a per-hash iterator in a
  static `iters[256]` table keyed by the **hash pointer**. The table is keyed
  by pointer, so a freed anonymous hash whose address is later reclaimed by a
  *new* hash collides with a *stale* iterator entry. The repro: a scalar
  call `my $k = nx({key => 'val'})` iterates the anon `{key}` literal
  (creating iterator slot `h=d20`), the anon hash is freed right after, and a
  later named hash `%many` reuses that freed address. `perl_each_hash` then
  found the stale entry (bucket already advanced past the single anon element)
  and reported EMPTY forever — the while loop ran zero times.
- **Fix:** `perl_each_hash` now also matches on `refcount` when it finds a
  matching pointer: a named hash is `refcount 0`, an anonymous one is `> 0`,
  and a reused address always carries a *different* refcount than the dead
  occupant it replaced. So the same live hash advances its own iterator while a
  reused pointer starts fresh — matching perl, which keeps one iterator per
  live hash and none on a freshly (re)allocated one. See `src/runtime.c`
  `perl_each_hash` (the `iters[256]` lookup and struct now carry an `rc` field).
- Not a crash, a silent empty loop — the classic "right number of iterations
  but no data" shape (cf. D101). Named hashes are scope-managed (stable
  pointer for the program), so this only bit short-lived anonymous hashes.
Tests: `tests/d311_each_reuse_{smoke,deep}.pl` (smoke is the minimal repro —
scalar anon call then a named `while`; deep covers interleaved named hashes,
scalar-context each advancing, exhaust-to-empty, and a second anon-reuse
cycle). All four output shapes are sorted so they are order-independent
(perl randomizes `each` order per process).

**D302-D304 (2026-12-05), found while testing D300.**
- **D302: `\&name->(...)`** parsed as `(\&name)->(...)`. perl reads it as
  `\(&name->(...))`: call `name` with the current `@_`, call what it
  returns, take a reference to the result. The parser now builds that.
  Under it: **`@_` outside a sub** resolved to nothing, and list uses fell
  back to its scalar count, so `f(@_)`, `&f;` and `my @x = @_` at file
  scope passed `(0)`. It is now `@main::_`.
- **D303: the regex cache key** was the first 127 bytes of pattern and
  flags in a 128-byte buffer. A 127-byte pattern wrote one byte past it
  (ASan, `d268_eval_require_deep`, whose pattern holds a pid-length temp
  path, so only some runs), and two longer patterns with a common prefix
  shared one compiled regex: the second matched with the first. The key
  is now the whole pattern, on the heap.
- **D304: `split /$pat/`** passed the raw text (`$pat`) to PCRE2; split
  never interpolated its pattern. It now builds the pattern like
  `=~ /$pat/` (`interpRegexPattern`, `perl_split_regex_pv`). Also: a list
  assignment of `split` with no LIMIT gets perl's implicit LIMIT of the
  number of scalars + 1 (`my ($a, $b, $c) = split /,/, "x,,"` gives `""`,
  not undef; `() = split` yields one field), and an `undef` placeholder in
  `my (...)` keeps its position (`my ($a, undef, $b) = (1, 2, 3)` set `$b`
  to 2).
Tests: `tests/regex_long_key_{smoke,deep}.pl`,
`tests/split_interp_{smoke,deep}.pl`, `tests/d300_defined_sub_deep.pl`
(D302).

**Two harness findings (2026-12-05).**
- `tests/deref_last_index_{smoke,deep}.pl` were never compared: their
  first line had lost its `# $` (it read `D196: indirect array last-index
  — #$ref ...`), perl refused the file ("Unrecognized character \xE2"),
  and the harness reports a program perl cannot start as SKIP. The header
  is a comment again and both match perl.
- `tests/tree.pl` (benchmarks-game binary trees with threads) updated
  `$checks[$depth] += $check` and took `(depth, iterations)` pairs off
  `@tasks` without a lock. perl can lose an update (seen once: depth 6
  check 1905 instead of 2032, one tree of 127 nodes), so the reference
  output was racy; perlc's element RMW is atomic (D299). Both now take
  `lock`.
- The harness reported any program perl could not start as SKIP, which
  is how the broken header went unseen. Only a missing module (`Can't
  locate ... in @INC`) is a SKIP now; a test source perl rejects fails.

**D299i (2026-12-05): `use if` conditions (MVP blocker #4's last item).**
The full semantics and the limits are in `docs/use_if.md`.
- **The old folder worked by accident.** `CondFolder` treated `eq` / `ne`
  / `lt` ... as operators, but the lexer emits them as `IDENT`, so parsing
  stopped at the first one and the condition was the left operand:
  `use if $^O eq 'MSWin32' || $^O eq 'cygwin', M` loaded M on Linux
  (`"linux"` is true), `$^O =~ /MSWin32/` loaded it too, and `?:` was
  ignored. Anything it could not fold (`$^V`, a constant, `$Config{..}`,
  `$ENV{..}`, `-e`, `defined &sub`, `eval { require }`, `not`) silently
  meant "not loaded".
- **The parser skipped every `use if` statement**, so a pragma behind one
  (`no if $] >= 5.022, warnings => 'redundant'`, `use if 1, 'warnings'`)
  had no effect.
- Now `UseIfFolder` (`src/main.cpp`) evaluates the condition with perl's
  operators and precedence, every token must be consumed, and a
  short-circuited operand is parsed but not evaluated. Exact at compile
  time: `$^O`, `$]`, `$^V` (version-object comparison), `$Config{K}` after
  `use Config`, `use constant` values (also ones defined from `$^O`),
  `defined &NAME` for a sub earlier in the file, `eval { require M; 1 }`
  (native module or `M.pm` on the search path, including `use lib`). Read
  on the build machine and frozen: `$ENV{..}` and file tests. Anything
  else (another variable, `-t`, a call, string eval) prints `perlc:
  warning: the condition of `use if` at FILE line N uses X, which perlc
  cannot evaluate at compile time; treating it as false`.
- The statement is then rewritten in the token stream to `use MODULE
  ARGS;` (or `no MODULE ARGS;`) or removed, so the ordinary `use` / `no`
  paths handle imports, pragmas and `use constant`. `use if C, M => ()`
  is M's default import (if.pm passes no arguments), not `use M ()`.
- Pre-existing, found on the way: `use M 'a', 'b'` (an unparenthesised
  list of quoted names) imported only `a`; a module already loaded by one
  package imported nothing into a second package's plain `use M;`; `use
  M ()` imported `@EXPORT`; `deprecate.pm` did not parse (`caller $i++`)
  and is now a no-op pragma; `tests/use_if_cond_smoke.pl` and
  `tests/use_if_noop_smoke.pl` used `use unless`, which perl rejects (no
  `unless.pm`), so the harness had been reporting them SKIP, never
  compared. They use `use if !COND` now. perlc still accepts `use unless`.
Differences that stay (documented in `docs/use_if.md`): `$ENV` / file
tests are the build machine's; a condition that is an empty list in perl
(a failed `eval {}` or a failed match used directly) dies "Too few
arguments" in perl and is false in perlc.
Tests: `tests/use_if_{smoke,deep}.pl`, `tests/use_if_warn.sh` (run by
`make test-all`, prints `USE_IF_WARN_OK`), fixtures `tests/lib/E/IfList.pm`,
`tests/lib/E/IfDebug.pm`, `tests/lib/E/Avail/UseIfAvail.pm`.

**D299h (2026-12-04): format / write, rand, and what real scripts hit.**
- **format / write (MVP blocker #5) rewritten.** The old version rebuilt
  picture lines from tokens (losing their spacing) and emulated fields with
  sprintf: nothing beyond the simplest `@<<<` matched perl. Now the lexer
  hands the raw body to the parser (`FORMAT_BODY`), which compiles
  `format NAME =` to the sub `PKG::__PERLC_FORMAT__NAME` whose body is one
  `formline(PICTURE, ARGS)` per picture line (a `{ }` argument block, `#`
  comments); the runtime implements formline (`@<` `@>` `@|` `@##.##` `@0#`
  `@*` `^<` `^*` `^###`, `~` / `~~`, `...`, `$:` breaking, trailing-space
  trim, perl's numeric overflow rule, "isn't numeric in formline") and
  write (per-handle `$~` `$^` `$%` `$=` `$-`, the top format and `$^L` at
  page breaks, `select`, `write(FH)`, lexical handles, `local $~`,
  "Undefined format"). `$^A` / formline, and the format variables
  interpolate. Checked with 28 programs built from perlform and web
  tutorials, and `/usr/bin/ucfq`'s report.
- **rand / srand:** `rand()` and bare `rand` returned 0 (an omitted or zero
  argument means 1); srand returned nothing (now the seed, "0 but true"
  for 0); the generator is perl's 48-bit drand48, so `srand(N)` sequences,
  `shuffle` and `sample` match perl. Bare `rand` before `,` `)` parses.
- **String ranges** (`"a".."e"`, `"aa".."zz"`, `"08".."11"`, `$s.."z"`)
  were 0; they count with the magic increment now (numeric when either end
  is a number, or the left is a numeric string not starting with 0). The
  magic `++` pattern is perl's `/^[a-zA-Z]*[0-9]*$/` ("007"++ is "008"),
  and `++` on other non-numeric strings warns.
- From `/usr/bin/ucfq` (a real format user), all pre-existing:
  Getopt::Long::Parser (`new`, `configure`, `getoptions`), GetOptions code
  ref handlers (never called; a negated option passes 0), indirect-object
  `new Class [ARGS]`, `%{$h{k}} = LIST` / `@{$h{k}} = LIST` not
  autovivifying, `keys %{{...}}` reading a freed hash, a sub returning
  `keys` / `values` giving the count in list context, piped opens
  (`"cmd |"`, `"| cmd"`, `-|` / `|-`, the list form; close sets `$?`) not
  implemented at all, `($x = EXPR) =~ s///` / `tr///` changing a copy,
  `$main::0`, `"$?"` not interpolating.
Not covered: `select((select($fh), $~ = "X")[0])`-style one-liners are
fine, but formats inside `eval STRING`, `$^` / `$~` on a tied handle, and
`write` to a format named by a glob reference are not tested.
Tests: `tests/format_write_{smoke,deep}.pl`, `tests/rand_range_{smoke,deep}.pl`,
`tests/getopt_parser_{smoke,deep}.pl`, `tests/d299h_misc_{smoke,deep}.pl`.

**D299g (2026-12-04): $_ through called subs, user subs over native
names, the rest of List::Util, and smaller bugs.** Found by finishing the
open list (the `/usr/bin/ptar` compile error) and by the D299f tests:
- **A sub called from a foreach / map / grep did not see `$_`** (`for
  (1, 2) { p() }` with `sub p { print $_ }` printed nothing), and a sub's
  write to `$_` (`s///`, `$_ .= ...`, `trim() for @lines`) never reached
  the element. Perl's foreach localizes `*_` to each element. Now the
  global `$_` is an alias (`perl_get_dollar_under` returns it): a foreach
  over `$_` whose body calls perl code (`callsPerlCode`) points it at the
  current element (an integer range boxes the counter), map/grep blocks
  do the same, and a sub's `$_` is that cell, not a copy. The alias is a
  local-stack entry (`LOCAL_US_ALIAS`), so last/next/return/die restore
  it. Builtins with an implicit `$_` in a sub that has no `$_` of its own
  (`s///`, `pos`, `print;`, `quotemeta`) read the global `$_`.
- **A program's own sub lost to a native function of the same name** that
  was never imported: `sub max { }` / `max(...)` ran List::Util's, `sub
  ok`, `note`, `croak`, `basename`, `dclone`, `first`, ... likewise. The
  parser keeps List::Util keyword tokens (`sum`, `min`, `max`, `first`,
  `any`, `all`, `none`, `uniq`, `reduce`) as identifiers when the package
  defines that sub; `emitCall`/`emitArrayPtr` call a defined sub by its
  qualified name before any native dispatch (`userShadowsNative`).
- **List::Util:** 22 exports died "Undefined subroutine": `maxstr`,
  `minstr`, `sum0`, `product`, `shuffle`, `sample`, `uniqnum`, `uniqint`,
  `uniqstr`, `pairs` (blessed `List::Util::_Pair`), `unpairs`,
  `pairkeys`, `pairvalues`, `pairmap`, `pairgrep`, `pairfirst`, `head`,
  `tail`, `zip`, `mesh` (+ `_longest` / `_shortest`), `reductions`,
  `notall`; now `perl_list_util`, with "Odd number of elements in ..."
  under `use warnings`. `shuffle`/`sample` use perlc's `rand`, so the
  order differs from perl's. `$a`/`$b` outside a sort comparator read
  `main::a`/`main::b` (also fixes List::MoreUtils `pairwise`, which gave
  0s).
- `elsif (open my $fh, ...)` in a nested block of a program that can catch
  die failed LLVM verification ("Instruction does not dominate all
  uses"; `/usr/bin/ptar`).
- `STMT while <FH>` did not assign `$_` (`print while <FH>` printed once,
  empty), and `while (<FH>)` / `while ($x = <FH>)` / `while (my $l =
  <FH>)` (and readdir / glob / each) tested truth instead of definedness
  (a last line `"0"` was dropped).
- Bare `split` (no arguments) and bare `defined` before `?` / `&&` /
  `||` / `and` / `or` / `if` / `unless` were parse errors.
Tests: `tests/foreach_us_alias_{smoke,deep}.pl`,
`tests/user_sub_shadow_{smoke,deep}.pl`,
`tests/list_util_more_{smoke,deep}.pl`, `tests/elsif_open_my_{smoke,deep}.pl`.

**D299f (2026-12-04): compile-time warnings `void` and `redefine`.**
"Useless use of ... in void context" and "Subroutine NAME redefined" are
collected by a pass over the AST (`collectCompileWarnings`) and printed at
the start of `main`, before the program runs, in perl's order: perl voids a
sub body, a loop body, a map/grep/sort block and a value-position do/eval
block when it finishes compiling it, and the rest of the main program at
the end. Constants are folded as perl folds them (`1+2` is "a constant
(3)", `hex "ff"` is 255, `~0` unsigned) and shown as pv_pretty shows them
(quoted, escaped, 32 characters then `...`); numeric 0 and 1 and `undef`
are exempt. A sub's last statement is its value; each inlined module's last
statement is `require`'s value; the main script's last statement is void.
`no warnings 'void'` / `'redefine'`, FATAL (dies before the program runs,
END blocks that perl had compiled still run) and `-w` (now all categories)
apply. A bareword read as a string, and a statement that follows one perlc
ended without its `;` (constructs perlc reads differently from perl), do
not warn. Checked against `perl -c` over the test corpus and the 82 system
scripts perlc compiles: no differences. Found along the way:
- a sub defined twice called its first definition; perl uses the last;
- `END` blocks were registered when execution reached them, so a program
  that exits first (`exit main(); ... END { }`) never ran them; they now
  register at program start, in compile order;
- `$|=1` (no spaces) lexed as `$` `|=` and did not set `$|`;
- `binmode FH => LAYER` dropped the layer;
- uninitialized warnings for `&`, `|`, `^`, `<<`, `>>`, `~` were missing.
Not covered: the other compile-time categories (`once`, `syntax`,
`parenthesis`, `qw`, "Scalar value @h{...} better written", ...), compile
warnings inside `eval STRING` / `do FILE`, run-time redefinition (`*f =
sub {}`, "Constant subroutine redefined"), `END` inside a constant-false
`if`. Tests: `tests/warnings_compile_{smoke,deep}.pl`.

**D299e (2026-12-04): more warning categories, and FATAL.** Under the same
lexical scoping as D299d:
- `use warnings FATAL => ...` dies with the warning's text (the category
  list, `all`, and `NONFATAL => ...` to turn it back off); every warning
  site marks the next warning fatal when its category is.
- `substr`: "substr outside of string" (rvalue substr past the end).
- `io` (`closed`, `unopened`): "OP() on closed filehandle $fh" / "OP() on
  unopened filehandle NAME" for print, printf, say and readline; a closed
  handle keeps a mark (bit 25 on the undef cell) so it is not "unopened".
- `printf` (`missing`, `redundant`): sprintf / printf "Missing argument",
  "Redundant argument" (none with explicit `%N$` indexes or after an
  invalid conversion), "Argument ... isn't numeric" for numeric
  conversions, "Invalid conversion in OP: "%y"". An invalid conversion is
  now printed as is, as perl does, with or without warnings.
- `recursion`: "Deep recursion on subroutine "main::f"" each time a sub's
  depth reaches 100 (a per-thread counter per sub, +1 at entry, -1 before
  each return, undone on die through the cleanup stack).
Found along the way: a bare block starting with a statement keyword (`{
use warnings FATAL => 'all'; ... }`, `{ my %h = (a => 1); ... }`) parsed as
an anonymous hash. Not covered: compile-time warnings (`once`, `void`,
`redefine`, `syntax`, ...), see the open list. Tests:
`tests/warnings_more_{smoke,deep}.pl`.

**D299d (2026-12-03): run-time warnings.** perlc emitted no perl warnings.
Under `use warnings` (also `use v5.36`), with `no warnings` and the
categories `uninitialized`, `numeric`, `misc`, `untie` scoped like perl's
(block-scoped; per source file, so an inlined module's own `use warnings`
covers only that module; a named sub, also when inlined, keeps the state
of its definition), perlc now reports, byte for byte:
- `Use of uninitialized value[ NAME] in OP`: string and numeric binary
  operators, interpolation (`in string` for a lone `"$x"`), print / say /
  printf / sprintf / join, negation, `x`, pattern match and substitution
  subjects, split, lc/uc/lcfirst/ucfirst, abs/int/sqrt/ord/chr/hex/oct,
  index/rindex, substr, chomp/chop. The name follows perl's
  find_uninit_var: a scalar (`$x`, `$Pkg::x` for a package `our`), `$_`,
  `$_[0]`, `$h{"key"}` / `$a[i]` with a constant or scalar key; with two
  non-constant operands an element is named only when it exists.
- `Argument "STR" isn't numeric in OP`, with perl's string display (escapes,
  `^X`, 56 characters then `...`), once per value as perl's cached number
  does (a flag on the string, copied with it; a literal warns once per
  site; the false value `""` is numeric 0).
- `Odd number of elements in hash assignment` / `in anonymous hash`,
  `Reference found where even-sized list expected`.
- `untie attempted while N inner references still exist`.
Warnings go through `$SIG{__WARN__}` like `warn`. Under warnings, a boxed
file-scope scalar in a numeric operation takes the checked boxed path
instead of the unboxed float/int fast path. Found along the way:
`"$r"` / `"$u"` alone did not stringify (a reference stayed a reference,
undef stayed undef); `chomp`/`chop` turned undef into `""`. Not covered,
by decision (2026-12-04: significant work for little value): `sort`. Perl
warns "in sort" once per undef element, then once per comparison that
touches an undef; that count follows perl's own merge sort (pp_sort.c,
McIlroy), whose comparison order perlc's stable merge sort does not
reproduce (matching it needs that algorithm, and perl's code is
GPL/Artistic while perlc is Apache-2.0). So a plain `sort` / `sort { $a
<=> $b }` / `sort { $a cmp $b }` over undef values prints no warnings
(perl: e.g. 7 for `(3, undef, 1, undef)`). A custom comparator's own
operators do warn (`sort { $a->[0] <=> $b->[0] }`: "in numeric comparison
(<=>)"), with perl's text but perlc's comparison count, which differs
either way (measured: 1 vs perl's 2 for 3 elements, 8 vs 7 for 8). The
sorted result is the same in all cases. Also not covered: compile-time
warnings (`once`, void context, ...), other categories, FATAL warnings
(reported, not fatal), `$^W` set at run time, string-eval code. `-w` on
the `#!` line turns warnings on in every file (lexical `no warnings`
still wins). Tests: `tests/warnings_{smoke,deep}.pl`,
`tests/warnings_dashw_smoke.pl`, `tests/warnings_off_smoke.pl` (+
`tests/lib/D299Warn.pm`).

**D299c (2026-12-03): the survey-only divergences.** All of them, by
request: `delete @{$r}{...}` / `delete @$r{...}` (parse error) and the
key/value slices `delete %h{...}` / `delete %a[...]`; an undeclared scalar
(`$x` without `my`/`our`, no strict) is the package global `$Pkg::x`
(it was a fresh local of the scope: `$VERSION = '1.07'` in a package was
not `$Pkg::VERSION`, subs never saw it, `local` missed it); `defined $dh`
after a failed `opendir` (and after `closedir`) is true, as perl's handle
stays defined; Getopt::Long `Configure` (it was a no-op): bundling,
ignore_case (the default: `-A` matches `a`), pass_through, permute /
require_order, gnu_getopt, auto_abbrev, and an `\@` destination collects
without `@` in the spec; a LIST builtin's `@array` argument is spread
(it was its count: `Configure(@$cfg)`); Encode aliases (`utf_8`,
`Latin-1`, `ISO646-US`, `646`, `UTF16-LE`, `UCS-2[BE|LE]`, `UCS-4`,
`UTF-7`, `_` as `-`) and their conversions: UTF-16/UTF-32 encode as a
big-endian BOM + data, UTF-7 ends its shift sequence, an unencodable
character becomes `?` (U+FFFD when decoding) unless CHECK. Already fixed
before this pass: the 3-level `exists` after a nested `delete`, the Stage
36 pair-bind of a string, `\$a[-1]` on an empty array. Tests:
`tests/survey_items_{smoke,deep}.pl`, `tests/pkg_scalar_global_{smoke,deep}.pl`.

**D299b (2026-12-03): hash keys and the UTF-8 flag.** A key with the
UTF-8 flag and the same characters without it were different keys
(`$h{decode_utf8("caf\xc3\xa9")}` missed `$h{"caf\x{e9}"}`). Every key
that comes from a Perl value now goes through `hash_key_dup`: a flagged
key whose characters all fit in Latin-1 is stored as those bytes (perl
downgrades it); one with a wider character keeps its UTF-8 bytes and is a
"wide" key, distinct from the same raw bytes. The entry records the form
of its latest store (`PerlHashEntry.wide`: bytes / wide / downgraded), so
`keys`, `each` and list flattening return the key flagged exactly when
perl does; deep copies (`dclone`, `shared_clone`) keep it. Found along
the way:
- under `use utf8`, `"\x{e9}"` was a flagged string holding the invalid
  byte E9 (not `eq` to `"é"`): a flagged literal is normalized to UTF-8,
  and one whose only high bytes are escapes stays a byte string, as in
  perl;
- a `use utf8` bareword was cut at its first non-ASCII byte (`café`),
  and could not start with one (`é => 1`); literal and bareword keys
  under `use utf8` (also inside interpolated strings) are characters;
- `$h{f(...)}`, `$h{Class->m}` were taken as the string key `f`;
- the default `sort` and `sort { $a cmp $b }` compared bytes across UTF-8
  flags (now by character, as `cmp` since D299).
Tests: `tests/hash_key_utf8_{smoke,deep}.pl`. With D299b: `make test-all`
903/903 (+ markers), `make test-opt2` 903/903, `make bench-regress` PASS,
TSan clean (setarch -R), `tools/asan_sweep.sh` clean.

**D299 (2026-12-03): the remaining open items, and what they exposed.**
- A `die` that unwinds the scope of an eval-only closure name now runs
  the D298 detach / D290 clear too (cleanup kinds 5/6, pushed right after
  the lexical's own cleanup entry, so they run before its free).
- An unlocked `$h{k}++` / `.=` / `||=` on a `: shared` element racing a
  `delete` touched a freed cell. Element read-modify-write now goes
  through `perl_hash_rmw_*` / `perl_array_rmw`: for a shared container the
  element is a copy taken under the lock in a per-thread proxy cell (the
  tie element proxy, reused for the same element) whose store writes back
  under the lock. Like perl, an unlocked update can be lost; it can no
  longer crash. Other containers get the element cell as before.
- `@_` aliasing through forwarding: a sub that passes `@_` (or a slice of
  it) to a sub, method or code ref that writes its arguments, or does
  `&name;` / `goto &name`, aliases too (a fixpoint over the call graph).
  `&name;` without parens passes the current `@_` (it passed nothing).
  `f(%h)` passes the hash's value cells (keys are copies), `f(@a[1,2])`
  the slice's cells; a slice argument creates its elements as in perl,
  even for a sub that does not write `@_`. `map`/`grep` over a slice
  alias `$_` to the elements.
- A named sub nested in another sub's body sees that body's lexicals,
  bound to their FIRST instance as in perl ("will not stay shared"): the
  first execution of the `my` takes a pre-made cell (capture share) or
  container (an extra refcount share for the nested sub); later
  executions are fresh and freed. Nested two levels deep, the inner sub
  sees every enclosing body. Such names are never unboxed.
- `do { ...; return X }` returns from the enclosing sub or `eval` (it
  yielded X as the block's value). A `return` inside `do` blocks now drops
  their wantarray frames first: the value is computed in the sub's own
  context (it used the `do` block's), and the caller's `wantarray` no
  longer reads a stale frame afterwards. `next`/`last` out of a `do` block
  drop its frame too, and code after them (`do { next; 1 }`) no longer
  fails LLVM verification. The file-scope `unless (my $y)` leak is gone.
- Found and fixed along the way (all pre-existing):
  - `print "$x\n"`, `say`, `printf` (array, format, result), `split`,
    `substr`, `index`/`rindex`, `tr`, list-context matches, `select`,
    and scalar-context `map`/`grep` leaked a temporary on every execution
    (`print "$x\n"` in a loop grew 240 MB per 3M iterations). Statement
    temporaries in a 60-shape sweep are now flat (`tests/leak_temps_*`).
  - `say` after `select($fh)` wrote its newline to STDOUT.
  - `open(my $fh, ...)` at file scope was not the lexical a named sub
    reads (`sub h { $fh }` saw undef), and `print <$fh>` printed one line.
  - `**=` yielded undef; `%` / `%=` right after a subscript (`$h{a} % 3`)
    lexed as a hash sigil; `$x++` on undef yielded undef (perl: 0); op=
    through a reference to a named array (`$r->[0] *= 3`) read an int
    element's bits as a double; `$a[-9]++` before the array's start did
    not die.
  - `%h = (%h, k => v)` cleared `%h` before reading it (and spread `@a`
    / calls in the list in scalar context); `return scalar(keys %h)` in
    list context returned the keys; a slice in scalar context returned an
    ARRAY ref (perl: its last element); `@{[ ... ]}[i]` and `shift @{[...]}`
    freed the temporary array before using it.
  - `share` / `shared_clone` / `is_shared` were missing (threads::shared).
  - `Encode::find_mime_encoding` returned an object for any name; it now
    accepts MIME charset names of the supported encodings only (undef for
    `utf8`, `latin1`, unknown names), and `->mime_name` works.
  - `Encode::encode` / `encode_utf8` dropped Latin-1 characters of a
    string without the UTF-8 flag (`encode_utf8("caf\x{e9}")` was 3
    bytes); they are upgraded first. `eq`/`ne`/`lt`/`gt`/`le`/`ge`/`cmp`
    between a UTF-8-flagged string and a flagless one compare by
    character (`decode_utf8($b) eq "caf\x{e9}"` was false).
  - A scope released its lexicals in declaration order; perl unwinds in
    reverse. A closure declared after the containers it captures now
    drops them first, so DESTROY runs in perl's order (the D287 leftover).
- (A hash key with and without the UTF-8 flag: closed by D299b.)
Tests: `tests/eval_closure_die_{smoke,deep}.pl`,
`tests/shared_elem_rmw_{smoke,deep}.pl`, `tests/rmw_ops_{smoke,deep}.pl`,
`tests/arg_forward_{smoke,deep}.pl`, `tests/nested_named_sub_{smoke,deep}.pl`,
`tests/scalar_paren_{smoke,deep}.pl`, `tests/leak_temps_{smoke,deep}.pl`,
`tests/print_temps_{smoke,deep}.pl`, `tests/encode_mime_{smoke,deep}.pl`.
With D299: `make test-all` 901/901 (+ markers), `make test-opt2` 901/901,
`make bench-regress` PASS, TSan clean (setarch -R), `tools/asan_sweep.sh`
clean.

**D298 (2026-12-02): an eval-only name next to a capturing closure.** A
closure that names a lexical only inside an eval string kept seeing the
value after the lexical's scope exited whenever another closure captured
the same lexical by name (D290 only cleared names no closure captured,
since clearing the shared cell would wipe the capturing closure's value).
Perl gives the eval closure the outer slot, which the scope exit replaces
with a fresh undef. Now the declaring scope keeps a list of such closures
(holding a share of each, pruning dead ones as it records), and at exit
gives each one still alive a fresh undef in that capture slot; the
capturing closure keeps the value. Found while testing: a list-context
`eval` used as a call argument (`f(eval '$o')`, `f(eval { $o })`) leaked
its scalar result, keeping an object alive to program exit; the owned
result now moves into the argument list. (A `die` past the scope skipping
the detach: closed by D299.) Tests:
`tests/eval_closure_shared_{smoke,deep}.pl`. With D298: `make test-all`
883/883 (+ markers), `make test-opt2` 883/883, `make bench-regress` PASS,
TSan clean (setarch -R), `tools/asan_sweep.sh` clean.

**D297 (2026-12-02): `: shared` hashes and the rest of shared arrays are
atomic.** Four threads storing, reading, deleting and listing keys in one
`: shared` hash crashed every run (as did slices and whole-array
assignment on a shared array next to push/shift). Every hash operation
(store, fetch, exists, delete, keys/values/size, clear, slices, lvalue)
and the remaining array operations (delete, clear and `@a = ...`, slices,
lvalue, `$#a`, exists, extend, unshift of a list) take the container's
mutex, now recursive so they nest inside `lock(%h)`/`lock(@a)`, which
takes the same mutex. A borrowed read of a shared container
(`perl_hash_get_*_ref`, `perl_array_get_ref_t`) returns a copy taken
under the lock, held in a per-thread ring of 64 cells, so a concurrent
store or delete never frees what a reader is copying. A program that
declares a shared array/hash reads elements through the runtime (the
tied-container route: no inline element loads, no worker-thread stages).
`splice` on a shared array dies "Splice not implemented for shared
arrays", as perl's threads::shared does. This closes the correctness
part of MVP blocker #14 with mutexes; the lock-free CAS design in
`SHARED_ARRAY_HASH_ATOMIC_DESIGN.md` remains a possible optimization.
(An unlocked read-modify-write racing a `delete` of the same key touched
a freed cell: closed by D299.) Tests:
`tests/shared_container_ops_{smoke,deep}.pl`. With D297: `make test-all`
881/881 (+ markers), `make test-opt2` 881/881, `make bench-regress` PASS,
TSan clean (setarch -R), `tools/asan_sweep.sh` clean. One gate run failed
`tests/binary_trees.pl` on perl's side: its unlocked `$checks[$depth] +=
$check` on a shared element lost an update in perl under harness load
(perl printed 1798/2413 instead of 1984/2032; perlc printed the exact
totals, as perl does when unloaded). Three harness reruns passed. (This
is direct evidence the race hits BOTH sides — perl included. Full
diagnosis 2026-12-28: `docs/shared_rmw_atomicity_design.md`; the old
"benign float rounding" mechanism note was wrong — there are no floats.)

**D292-D296 (2026-12-02): the older open items, and what they exposed.**
- D292, `@_` aliases its arguments. Writing `$_[N]` in a sub changed
  nothing in the caller (not even a plain scalar: `@_` held copies). A
  call to a sub that writes its `@_` elements (assignment, `++`/`--`,
  `s///`, `tr`, `chomp`, or a `for (@_)` loop) now passes the caller's
  cells: scalars, array/hash elements, `$r->[i]`/`$r->{k}`, and the
  elements of a flattened `@a`; methods and code refs included. A missing
  element is created only if the sub writes it (perl's deferred
  element). The argument array records the borrowed cells: freeing skips
  them, `shift`/`pop`/`splice` hand out copies, `$_[0] = v` assigns
  through, `@_ = ()` drops the aliases, and a returned `$_[0]` or `@_` is
  copied before the caller owns it. A scalar passed to such a sub is not
  unboxed. Calls to subs that never write `@_` still pass copies (same
  behaviour, no cost).
- Found while measuring D292: `return @array` (and `return @_`, `return
  map ...`, a sub ending in a list) leaked about 100 bytes per call: the
  list and scalar results were both built, a `select` picked one, and
  the picked value was cloned again. `perl_pick_by_ctx` frees the other.
- D293, `foreach` over a slice aliases: `$_ *= 2 for @x[0,1]`,
  `@h{qw(a b)}`, `@$r[...]`, `@{$hr}{...}`, in a multi-item list too;
  missing elements are created, as perl's lvalue slice does.
- D294, container lifetimes. A lexical array/hash was pinned (never
  freed) when a named sub anywhere used the same name; now only when the
  sub is defined inside the container's block. `local $a[i]` / `local
  $h{k}` on a lexical takes a share released at restore instead of
  pinning. `\@`/`\%`/`\$`/`\[@%]` prototypes did not pass a reference at
  all (the sub got the flattened elements); they now pass one.
- D295, `local` inside a loop body leaked past `last`/`next`/`redo`
  (`for (...) { local $x = 1; last }` left `$x` localized). Loops in a
  function with a `local` record the depth at entry and restore it on
  those jumps.
- D296, a named sub defined inside a block of the main program did not
  see that block's lexicals (`{ my %cache; sub lookup { $cache{...} } }`,
  the static-variable idiom): such a declaration lives in a module
  global shared with the sub. Blocks inside subs are not covered. Also:
  a user sub named `which`/`where` was always replaced by File::Which.
Tests: `tests/arg_alias_{smoke,deep}.pl`,
`tests/foreach_slice_alias_{smoke,deep}.pl`,
`tests/ctr_pin_scope_{smoke,deep}.pl`,
`tests/local_loop_exit_{smoke,deep}.pl`,
`tests/block_static_sub_{smoke,deep}.pl`. With D292-D296: `make test-all`
879/879 (+ D271/D276/D259 OK), `make test-opt2` 879/879, `make
bench-regress` PASS, TSan clean (setarch -R), `tools/asan_sweep.sh` clean.

**D291 (2026-12-02): `: shared` array operations are atomic.** Found by
the ASan sweep (`tests/tree.pl`, about 1 run in 20 under load): a shared
array's mutex was taken only by an explicit `lock(@a)`, so two threads
running `shift @queue` both took `elems[0]` and freed it twice (the
committed build segfaults on `tests/shared_array_ops_deep.pl` every run),
and `$a[$i] = ...` freed the element cell another thread was reading.
`push`/`pop`/`shift`/`unshift`, element store and `perl_array_get` now
take the array's mutex (recursive, so they nest inside `lock(@a)`). An
element store into a shared array assigns in place, so a cell another
thread borrowed stays valid, and the element vector grows by retiring the
old vector instead of `realloc` (lock-free borrowed reads never see a
freed vector; retired vectors total at most the final size). Not covered,
still MVP blocker #14: `splice`, slices and whole-array assignment on a
shared array, and shared hashes. Tests: `tests/shared_array_ops_{smoke,deep}.pl`.

**D290 (2026-12-02): global destruction; `exit` unwinds; `$|`; eval
redefinition and eval-only closure names.** Five pre-existing bugs:
- No DESTROY ran for objects still referenced at program end (a lexical
  in the main program, a package variable, a cycle). Perl's order is now
  matched, from one exit handler (`__perlc_destruct`, also run by
  `exit` and an uncaught `die`): the main program's file-scope `my`
  variables are released in reverse declaration order (one a named sub
  or END block names is kept, as perl's CV capture keeps it; one a live
  closure or a ref still holds is left to its owner), then END blocks
  (now a runtime list, last first, instead of separate `atexit`
  entries), then DESTROY on every object still alive, in bless order.
  The runtime keeps a registry of blessed containers whose class has a
  DESTROY; every DESTROY path unregisters. Perl visits the objects of
  that last phase in memory-arena order, so tests keep at most one
  object alive into it.
- `exit` and an uncaught `die` left every sub frame unfreed: perl
  unwinds first (sub lexicals are freed, their DESTROY runs, `local`
  values are restored) before END. Both now restore `local` and unwind
  the cleanup stack; the stack is kept in programs that define DESTROY
  and call `exit`/`die`, as it already was in programs with `eval`.
- `$| = 1` had no effect (a plain variable); merged STDOUT/STDERR came
  out in the wrong order. `$|` is a runtime cell (assign, `$|++`,
  `local $|`, `"$|"`), read as 0/1; a print first syncs the selected
  handle's buffering with it (unbuffered while on, as
  `IO::Handle::autoflush`), and `select` saves it for the old handle
  and loads the new handle's setting.
- A sub redefined by a later string eval that also runs other statements
  (the runtime-compiled path) kept its first definition: the method
  table appended and lookups take the first match. A registration of an
  existing name now replaces it (latest wins).
- A closure that names a lexical only inside an eval string captured it,
  so the eval kept seeing the value after the declaring scope exited.
  Perl does not capture it; the eval sees the outer slot, live while the
  scope runs and cleared after. The declaring scope now clears such a
  cell at exit (before its own frees). Still open: when another closure
  captures the same variable by name, perl's eval closure sees a fresh
  undef while perlc's still sees the value.
Tests: `tests/global_destruct_{smoke,deep}.pl`,
`tests/global_destruct_cycle_smoke.pl`, `tests/global_destruct_exit_deep.pl`,
`tests/autoflush_var_{smoke,deep}.pl`, `tests/eval_redefine_{smoke,deep}.pl`,
`tests/eval_closure_scope_{smoke,deep}.pl`. With D290 and D291: `make
test-all` 869/869 (+ D271/D276/D259 OK), `make test-opt2` 869/869, `make
bench-regress` PASS, TSan clean (setarch -R), `tools/asan_sweep.sh` clean.

**D289 (2026-12-02): anonymous sub statements; eval-defined subs close
over lexicals; forward declarations.** Three pre-existing bugs:
- `sub { ... }` (or `sub (...) { ... }`) at statement start was a parse
  error ("expected { but got ..."): `parseStmt` sent every `sub` to the
  named-sub parser. Only `sub NAME` goes there now; an anonymous sub is
  an expression statement, so a sub whose last statement is `sub { ... }`
  returns the closure, and `sub { ... }->()` runs it.
- A named sub defined by a constant string eval inside a sub
  (`my @keep; eval 'sub show { scalar @keep }'`) did not see that sub's
  lexicals: the "self-contained" test looked at scalars only, so the sub
  was compiled as an ordinary named sub reading package globals, and a
  bareword call to it died "Undefined subroutine". When such an eval only
  defines subs (`use`/`no` pragmas allowed) and a sub uses an enclosing
  lexical, each sub is emitted as a closure installed under its name at
  the eval (`*NAME = sub BODY`), which bareword calls reach through the
  runtime sub table; a later eval redefines it (latest wins).
- A forward declaration `sub NAME;` followed by the definition compiled
  the body-less declaration instead: every call returned nothing. The
  declaration is dropped when a definition exists.
Still open: an eval that defines subs and also runs other statements
uses the runtime-compiled path, where a redefinition keeps the first
definition; perlc runs no DESTROY during global destruction (objects
still referenced at program end). Tests:
`tests/anon_sub_statement_{smoke,deep}.pl`,
`tests/eval_defined_sub_{smoke,deep}.pl`. With D289: `make test-all`
857/857 (+ D271/D276/D259 OK), `make test-opt2` 857/857, `make
bench-regress` PASS, TSan clean (setarch -R), `tools/asan_sweep.sh` clean.

**D288 (2026-12-02): refcounted lexical containers.** Every tracked
lexical `my @a` / `my %h` now carries a reference count: its scope holds
one share (`perl_ctr_share_init`), and scope exit (fall-through, jumps,
die unwinding) releases it (`perl_array_release` / `perl_hash_release`);
the last release frees it. `\@a`, `\%h` and `\my @a` take a share
(`perl_ref_array_counted` / `perl_ref_hash_counted`), so a referenced
lexical is no longer pinned forever: it lives as long as its refs, as in
perl, and `bless \@self` / `bless \%self` objects now run DESTROY.
Glob assignment already took a share (`perl_glob_set_array/hash`), so it
no longer pins either. String evals no longer pin a sub's containers: a
sub defined by an eval gives each container in the eval pad a permanent
share (`perl_eval_pad_pin`), and a closure that evals a string captures
every visible container with counted shares, freed when it dies. A
closure captures in order of first use in its body and releases
last-first, so DESTROY order matches perl. Also fixed: a constant string
eval's result lost its ownership through the setjmp holding slot
(`eval '\@r'` leaked the ref), and four runtime sites pushed a fresh ref
with a cloning push. Still pinned: a name `local`ized, used by a named
sub that does not declare it, or passed to a `\@` prototype. Found, not
fixed: a named sub defined by a string eval inside a sub does not see
that sub's lexicals (and a bareword call to it is "Undefined
subroutine"); an eval string inside a closure sees the closure's
captured lexicals (perl does not capture names that appear only in an
eval string); a statement-level anonymous `sub { ... }` as a sub's last
expression is a parse error (`return sub { ... }` works).
Tests: `tests/refcount_containers_{smoke,deep}.pl`, new cases in
`tests/leak_closures_deep.pl` and `tests/leak_objects_deep.pl`.
With D288: `make test-all` 853/853 (+ D271/D276/D259 OK), `make
test-opt2` 853/853, `make bench-regress` PASS, TSan clean (setarch -R),
`tools/asan_sweep.sh` clean.

**D287 (2026-12-02): cleanup on last/next/redo and die; bare blocks;
closure captures.** The D286 leftovers:
- `last`/`next`/`redo` (labelled or not) free the lexicals of every scope
  they leave (`emitLoopJump` / `emitLoopScopeCleanup`; each loop records
  its `pvScopes_` depth in `loopExitDepth_`).
- `die` into an `eval` frees the lexicals of the scopes it unwinds. In a
  program that can catch a die (`canCatchDie`: eval BLOCK/STRING, try),
  each tracked lexical is registered with a per-thread runtime cleanup
  stack (`perl_cleanup_push`). A scope saves the stack depth at its first
  registration (a marker slot at the front of its `pvScopes_` entry) and
  every normal exit truncates to it; `perl_eval_push` records the depth
  and `perl_die` frees what is above it before the longjmp. A call's
  argument array is registered for the call's duration. Programs without
  an eval emit none of this.
- Found while testing: a bare block was not a loop. `last`/`next` inside
  `{ ... }` left the enclosing loop (or ran on), `redo` did nothing, and
  `LABEL: { ... last LABEL; }` (the SWITCH idiom) fell through. A
  statement-level bare block (parser `sval "bare"`) is now a loop that
  runs once.
- `sort keys %h` sorted the keys twice (an in-place sort, then the sort's
  copy).
- Closures captured every visible block-scoped array/hash, so a sub that
  made any closure freed none of its containers. A closure now captures
  only the containers its body names (all of them only when the body
  evals a string). A captured container (not otherwise escaping) is
  refcounted: its scope holds one share (`perl_ctr_share_init`), a capture
  takes one (`perl_ref_array_share`), scope exit and the closure's death
  drop one (`perl_array_release`), the last drop frees it. Capture refs
  and values boxed only for a capture are born `CAPTURE_RELEASED`, so the
  last capture release frees them; `s///e` releases its captures (they
  leaked); a closure releases its captures last-first.
- More dropped temporaries: list repetition `(LIST) x N`, a custom sort
  comparator's result.
Tests: `tests/scope_cleanup_{smoke,deep}.pl` (DESTROY order vs perl for
jumps, die unwinding, closure captures), `tests/bare_block_loop_{smoke,
deep}.pl`, and new cases in `tests/leak_closures_deep.pl` /
`tests/leak_subs_deep.pl`.
With D287: `make test-all` 851/851 (+ D271/D276/D259 OK), `make
test-opt2` 851/851, `make bench-regress` PASS, TSan clean (setarch -R),
`tools/asan_sweep.sh` clean.
A closure whose body has a string `eval` captures every visible
container, as perl's does. (A container both captured and referenced is
freed since D288; DESTROY order among captured containers follows perl
since D299.)

**D286 (2026-12-01): memory leaks; lexical containers freed at scope
exit.** A probe of 19 common shapes (100000 calls each) showed perl flat
and perlc growing 30 MB to 1.2 GB in every one. Causes and fixes:
- `perl_free`'s no-payload fast path took `tag < PERL_REF_SCALAR`, which
  includes `PERL_STRING`: every freed string leaked its buffer (and any
  `blessed_class` copy). The bound is now `< PERL_STRING`.
- A lexical `my @a` / `my %h` was created on every scope entry and never
  freed (so an object in it never ran DESTROY). It is now freed at scope
  exit (fall-through and `return`) through an entry-block slot registered
  with the scope (`trackLexicalContainer`), unless a whole-program scan
  (`ctrEscapes`) finds it may escape: `\@a`/`\%h`, used by a closure or
  a named sub that does not declare it, `local`, a `\@`-prototype
  argument, a string `eval` in the sub, or ANY anonymous sub in the same
  sub (an AnonSub captures every visible block-scoped array/hash, used or
  not). Escapes are keyed by the enclosing sub, so `@a` captured in one
  sub does not pin `@a` elsewhere.
- Values the codegen treated as borrowed were fresh: `perl_alloc_string_len`
  (every string literal), `perl_call_code_ref`, `perl_make_closure`,
  `perl_make_code_ref`, `perl_hash_size`, `perl_array_to_list_return` and
  friends, `perl_join`/`perl_reverse_str`/`perl_pack`/`perl_unpack`,
  `perl_wantarray`, `perl_isa_check`, `perl_can_check`, `perl_su_reftype`,
  `perl_dispatch_method_super`, `perl_hash_delete_str`, `perl_array_delete`
  are now owned temps; `perl_hash_pairs_array`/`perl_each_hash` are fresh
  arrays.
- Runtime: 117 `perl_array_push(a, perl_alloc_*(...))` /
  `perl_array_push(a, perl_clone(...))` sites cloned a fresh value and
  dropped the original (now `push_nc`); `sort_copy_with` /
  `perl_sort_custom` / `perl_reverse_array` double clones.
- Codegen sites that dropped a temporary: list literals and other
  `push_list_or_scalar` sites (`pushListOrScalar` hands an owned value
  over), the anon-sub placeholder undef, map/grep's `$_` placeholder and
  boxed lengths, eval's placeholder/`$@`/result clone (`perl_eval_take`),
  `die "literal"` (`perl_die_owned`), range endpoints, sprintf/pack
  arguments, join/reverse/sort inputs, `length`'s argument, `local`'s
  right-hand side, a list assignment's fresh RHS (`while (my ($k,$v) =
  each %h)`), the `while (my ...)` cells, an owned code value after
  `$h{f}->()`, `push @{ EXPR }` / `@{ EXPR }` on an owned ref
  (`perl_deref_array_tmp` releases it when the container has another
  owner).
- `isa`/`can` evaluated their argument twice (side effects ran twice) and
  leaked the method argument array.
- `perl_local_save` snapshotted a refcounted value (code ref, ref, qr)
  without a reference: `local $SIG{__WARN__} = sub {}` over an existing
  handler restored a freed closure (it worked only because the closure
  used to leak). Refcounted values are saved as a clone and restored with
  `perl_assign`.
- `perl_assign` restored the target's capture count from before it
  released the old value: `undef $f` where `$f = sub { ... $f ... }` left
  the cell marked captured forever.
- A taking push (`perl_array_push_list_or_scalar_take`,
  `perl_unwrap_list_return_own`) copies an interned boolean instead of
  storing it (`my @a = (1 == 1); $a[0]++` croaked "read-only").
- Found by the ASan sweep (`tools/asan_sweep.sh`, all clean now):
  `thread_wrapper` read its argument block after freeing it (every
  `threads->create`); `perl_abs_path` overflowed a 1-byte buffer with
  `strcpy(…, "/")` and read `dirpart` after freeing it; `CGI->new` kept a
  borrowed pointer to the object in `s_cgi_default`; CGI `param`/
  `multi_param` and IO::Select `handles` returned a list result wrapping
  the object's own array (a list result owns its array); the sub inliner
  freed an owned argument that the inlined body returned (`return $v` of
  a string literal).
Tools: `tools/leakcheck.sh prog.pl` links a program against the runtime
built with ASan/LSan and `-DPERLC_NO_POOL` (no PerlValue/PerlArray pools,
so each leaked value is visible); `tools/leaksummary.py N` lists sites
leaking at least N objects; `tools/asan_sweep.sh` runs the test corpus
under ASan for use-after-free. Tests (RSS-based, 2000 warm-up + 100000
iterations, < 1 MB growth; perl prints "ok" too):
`tests/leak_objects_{smoke,deep}.pl`, `tests/leak_closures_{smoke,deep}.pl`,
`tests/leak_subs_{smoke,deep}.pl`.
With D286: `make test-all` 847/847 (+ D271/D276/D259 OK), `make
test-opt2` 847/847, `make bench-regress` PASS, TSan clean (setarch -R),
`tools/asan_sweep.sh` clean over the corpus.
The three leftovers (closures over-capturing, last/next, die) were
closed by D287.

**D284 (2026-12-01): tied arrays and hashes.** `tie @a`/`tie %h`
(also `tie my @a`, `tie @$r`, `tie %$r`) used to call
`TIEARRAY`/`TIEHASH` and return the object, but nothing recorded it, so
element access never reached the class. Now:
- `PerlArray`/`PerlHash` carry a `PerlTie *tie` as their LAST field
  (codegen loads `elems`/`len` at fixed offsets). The runtime element
  primitives dispatch when it is set: get/set/lvalue/len/push/pop/shift/
  unshift/splice/delete/clear/replace/extend for arrays, and get/set/
  lvalue/exists/delete/keys/values/each/clear/size/flatten for hashes,
  plus the autovivify helpers (`$h{k}{x} = 1` through a tied hash).
- An element cell handed out by reference (a `foreach` alias, an lvalue
  for `++`) is marked `PV_FLAG_TIED`, like a tied scalar, with an element
  proxy (container + index/key) as its tie object. `perl_assign` and
  `perl_inc`/`perl_dec` on it STORE through the container.
  `perl_inc`/`perl_dec` now STORE on any tied cell unless a scalar-tie
  RMW bracket owns the STORE.
- Call sequences match perl for the common operations: `$a[-1]` is
  FETCHSIZE then FETCH; `push @a, LIST` is one PUSH; `unshift` is one
  UNSHIFT; `@a = LIST` is CLEAR, EXTEND n, STORE each; `$#a = n` is
  STORESIZE; `foreach (@a)` is FETCHSIZE + FETCH per iteration; a whole
  read (`join`, `map`, `my @b = @a`) is FETCHSIZE then FETCH each, through
  a snapshot owned by the tie record, so the consumer does not FETCH
  again. Hash `keys`/`scalar(keys %h)` iterate FIRSTKEY/NEXTKEY; `values`
  and `%c = %h` then FETCH each key; `each` keeps its iterator on the tie;
  `scalar(%h)`/`if (%h)` call SCALAR when the class has one.
- `%h = (...)` on a tied hash also clears its own storage, so `untie`
  then shows it empty, as in perl; untouched contents come back.
- Codegen: `hasContainerTie_` (set when the program ties a container)
  remaps `perl_array_get_ref`/`perl_array_len_i64` (declared
  `memory(read)`) to the tie-aware `_t` variants in `callRT`, syncs whole
  array reads in `emitArrayPtr`, and turns off the stages that load
  `elems` inline or run bodies on worker threads (autopar, mappar,
  sortpar, outerpar, cplxrow, st39, st41, packflat, flatdouble, allflat,
  loopvec, fkifconv, rawidx). Programs without a container tie compile to
  the same IR as before (checked against the pre-change build).
- `tied %h` lexed `%` as modulo after the bareword `tied`; the `tie`
  LIST now accepts fat commas (`tie %h, 'C', key => 1`).
Not matched: `reverse @a` FETCHes ascending (perl: descending; same
values); `DESTROY` runs on `untie`, not when a lexical tied container
goes out of scope (perlc never frees a named `my @a`/`my %h` at scope
exit; see the open list). Tests: `tests/tie_array_{smoke,deep}.pl`,
`tests/tie_hash_{smoke,deep}.pl` (the deep tests log every method call).

**D285 (2026-12-01): container fixes found while landing D284.** All
present before this session:
- `$#a = N` / `$#{$r} = N` was a silent no-op (the parser's
  `scalar(@a) - 1` is not an lvalue). It now truncates or extends
  (`perl_array_set_last`; STORESIZE when tied).
- A sub whose last statement (or `return`) is `splice` or `each` returned
  one element in list context: neither marked the sub context-aware nor
  counted as a list producer. Scalar context gives the last removed
  element for `splice` and the key for `each`, as in perl.
- `scalar keys %$r` returned 0 and `scalar keys %{EXPR}` /
  `scalar values %{EXPR}` were parse errors (core `Tie::StdHash`'s
  FIRSTKEY is `my $a = scalar keys %{$_[0]}`).
- `exists $_[0]->{k}`, `exists $a[0]->[i]`, `exists $h{k}->{x}` tested
  the first element itself, not the key (core `Tie::StdHash`'s EXISTS is
  `exists $_[0]->{$_[1]}`).
Tests: `tests/container_misc_{smoke,deep}.pl`. Six existing tests with a
`$#a = N` statement (autopar, packflat, atarg_int_unbox,
ref_base_pair_store) now really resize, as in perl; their output is
unchanged.
With D284: `make test-all` 841 compared, 841 PASS, 0 FAIL, then
`D271_OK`, `D276_OK`, `D259_OK`; `make test-opt2` 841/841; `make
bench-regress` PASS; TSan threads tests clean (under `setarch -R`).

**D282 (2026-12-01): `-O2` loses unboxed locals across a die out of
`eval`.** Present before this session; worse than first logged. An
unboxed `i64`/`f64` local written inside `eval { }` (or a constant or
dynamic `eval STRING`) and read after a `die` out of it kept its
pre-eval value at `-O2`/`-O3`: `sub f { my $s = 0.0; eval { $s += 5.5;
die "x\n" }; $s }` returned 0, and a retry loop `while ($c < 3) { eval
{ $c++; die } }` never ended. `-O0` was fine. `setjmp` was already
declared `returns_twice`, but LLVM still promotes the allocas to
registers, and `longjmp` restores the setjmp-time registers (C needs
`volatile` here). Fix: before the eval's `setjmp`, every unboxed slot
the body names (int, float, and Stage-35 pair slots) is passed to an
empty `asm volatile` with a memory clobber. The alloca escapes, so
mem2reg/SROA keep it in memory, and full LTO cannot see through the asm.
Boxed scalars were never affected. The harness now honours a
`# perlc-flags: -O2` line in a test's first five lines (an explicit
`-O` in `PERLC_FLAGS` still wins), so `make test-all` covers this case.
Tests: `tests/eval_unboxed_o2_{smoke,deep}.pl`;
`tests/div_zero_paren_deep.pl` passes under `make test-opt2` again.

**D283 (2026-12-01): subs named like quote operators; `qq`/`qw` keys;
`Class->can`.** All present before this session:
- `sub m { }`, `sub s`, `sub y`, `sub q`, `sub tr`, `sub qq`/`qw`/`qr`/
  `qx` were parse errors or silently mis-lexed: the lexer took the name
  for a quote operator. A word right after `sub`, `->`, or an adjacent
  `&` (`&y(1)`, `\&q`) is now always a name (`subNameCtx` in
  `src/lexer.cpp`). `m` and `qr` already skipped `->`; the others did not.
- `qq => 1`, `qw => 1`, and `{ qq => 1 }` / `$h->{qq}` were parse
  errors: the `qq`/`qw` branches took the blank or `}` as a delimiter.
  A following fat comma or closer now means a bareword key, as for
  `q`/`qr`/`qx`.
- `qq {...}` / `qq (...)` with a blank before the delimiter used the
  blank as the delimiter and printed `{<a>},` for `qq {<$x>}`. It now
  skips the blanks, as perl does.
- `Class->can('m')` (a class-name string invocant) always returned undef;
  only a blessed invocant worked. `perl_can_check` now uses the string
  as the package, through `@ISA`.
Tests: `tests/quote_op_sub_names_{smoke,deep}.pl`.
With D282: `make test-all` 835 compared, 835 PASS, 0 FAIL, then
`D271_OK`, `D276_OK`, `D259_OK`; `make test-opt2` 835/835; `make
bench-regress` PASS; TSan threads tests clean (under `setarch -R`).

**D281 (2026-11-30): call context and sub lookup by name.** Four
divergences, all present before this session:
- `\&$name` parsed the `$` as the sub name and dropped `name` (the ref
  was undef). It is now the same runtime lookup as `\&{$name}`.
- `&$name(...)` / `&{EXPR}(...)` with a sub NAME (not a code ref) in the
  value returned undef. `perl_call_code_ref` now resolves a string
  through `perl_code_ref_by_name`, as perl does without `strict refs`.
  These call forms mark the node (`sval "amp"`) so `scanDynamicGlobs`
  registers subs by bare name; a plain `$f->()` keeps today's lookup.
- `scalar(f())` / `scalar $o->m` / `scalar $cr->()` inside a list (e.g.
  `(k => scalar(f()))`) still called the sub in list context: the parser
  stamped `sval "scalar_ctx"` on the call node, which list consumers
  ignore (and which overwrote the call's prototype). A call is wrapped in
  `ScalarFunc` with `sval "expr"` instead, evaluated with `callCtx_ = 0`;
  a one-element paren list around the call is unwrapped first. Builtins
  that read the stamp (`reverse`, `localtime`, `gmtime`, `do {}`) keep it.
- `return reverse LIST` (and a last-statement `reverse`) in scalar
  context returned the last element; perl returns the reversed
  concatenation (`listScalarValue`). `return scalar reverse "abc"`
  returned an empty value: the return paths took it for a list reverse.
Tests: `tests/context_calls_{smoke,deep}.pl`. With D279/D280:
`make test-all` 831 compared, 831 PASS, 0 FAIL, then `D271_OK`,
`D276_OK`, `D259_OK`; `make bench-regress` PASS; TSan threads tests clean
(under `setarch -R`); `make test-opt2` 830/831, the one failure being the
pre-existing `div_zero_paren_deep.pl` `-O2` item in the open list.

**D280 (2026-11-30): list result ownership, list-context temporaries.**
Two defects, the first a silent-wrong-data bug present before this
session:
- `return @arr` (also `return @_`, `return @$r`, a last-statement `@arr`)
  wrapped the variable's own array in the list result. In scalar context
  `perl_array_to_list_return` then freed it (`my @g = (1,2,3); sub f {
  return @g } my $x = f();` left `@g` as garbage), and in list context a
  later `push` on the caller's copy wrote into `@g`. `return @_` from a
  plain sub returned freed cells. A list result now owns its array:
  `ownListArray` copies anything not freshly built (`isFreshArrayValue`:
  a call to a known array-building runtime function that is not a
  declared variable). The scalar-context count is read before the list
  wrapper can free the array, and `return @arr` / `return (@arr)` /
  `return @$r` / a last-statement array give the element count in
  scalar context, as in perl (they gave the last element).
- A call result consumed as a list was copied out of a temporary that
  was never freed, so the objects never reached `DESTROY`: `map {
  N->new }`, `push @o, N->new`, `my @o = (N->new)`, list returns,
  `(k => N->new)` hash init, `splice`, `map { ... } @a, @b`. Fixes:
  `perl_unwrap_list_return_own` moves an owned scalar result instead of
  cloning it; all 70 `perl_array_extend` sites go through
  `extendFromList`, which moves and frees a fresh source
  (`perl_array_extend_take`); 87 `perl_array_push(arr, emitExpr(...))`
  sites go through `pushExprValue`, which frees the owned temp; hash
  list-assignment staging arrays, `map`/`grep` built input lists, the
  `map` per-element clone, `grep`'s block value, and `splice`'s
  replacement list are freed; `perl_splice` moves the removed elements
  (it cloned them and leaked the originals).
- Statement-end temporaries: a call whose argument is itself a call
  result (`print f(N->new)`) defers its argument array to a per-thread
  stack (`perl_mortal_defer_args`) and each statement frees back to its
  start mark (`perl_mortal_mark` / `perl_mortal_free_to`), so the
  temporary is destroyed after the statement, as in perl, not when `f`
  returns. The mark call is erased when the statement deferred nothing
  (other statements emit the same IR); labelled statements take no mark.
Tests: `tests/return_array_owned_{smoke,deep}.pl`,
`tests/list_temp_destroy_{smoke,deep}.pl`. With D279: `make test-all`
829 compared, 829 PASS, 0 FAIL, then `D271_OK`, `D276_OK`, `D259_OK`;
`make bench-regress` PASS; the TSan threads tests are clean (run under
`setarch -R`: this kernel's mmap layout makes TSan abort at startup).

**D279 (2026-11-30): method-call argument leak.** `$o->meth; undef $o`
never reached `DESTROY` (perl calls it at once). Three leaks, all fixed:
- `perl_dispatch_method` built the invocant + arguments array
  (`build_dispatch_args`, a clone of the invocant) and never freed it.
  `call_method_fn` / `call_method_code` now free it after the call.
- The caller's own argument array (codegen, every `MethodCall` and
  scalar `CallCodeRef` path) was never freed either. It is freed after
  the call now; the `read`/`sysread` method path, which pushes the
  caller's buffer cell itself, is left alone.
- A chained call's intermediate invocant (`$a->self->id`) was never
  freed; an owned invocant temp is freed after the call.
Each free goes through `perl_array_free_except` /
`perl_free_unless_returned`, which skip a pointer the callee handed back
(the result itself, or a slot of a returned list: `return @_` wraps the
argument cells, which is what the first attempt broke). Compiled subs
already return owned clones; plain sub calls rely on that when they free
their arguments right after the call. Native methods were audited: they
only borrow argument pointers (`threads->create` clones its code ref).
The list-context temporaries leak (see the open list) is separate.
Tests: `tests/method_arg_destroy_{smoke,deep}.pl`.

**D216 (2026-11-08): file-scope `my` across a `do`/`require` function boundary.**
A `--do-lib` compile (what `do FILE` and runtime `require` use) stored the
file-scope scalar slot in an alloca inside `__perlc_do_run` (`%g.NBSP`).
Named subs are separate LLVM functions, so a load of that alloca — including
the `s{$NBSP}{...}` / `s{ \s }{$NBSP}` interpolation Pod::Text and Pod::Man
use — failed LLVM verify with `Referring to an instruction in another
function!`. The PerlValue still comes from the process-wide registry (D58);
the slot is a module-level global again, reused when the same qualified
name is declared twice. An ordinary (non-`do`) compile already used a
global and was unaffected. Tests:
`tests/d216_file_my_capture_{smoke,deep}.pl`. `make test-all`:
644 compared, 644 PASS, 0 FAIL.

**D217 (2026-11-09): symmetric `qw` delimiters.** `qw/.../` (and `qw|...|`,
`qw#...#`) no longer treats the delimiter as a nesting bracket, so
`qw/a b/` is two words. `qw[...]`, `qw(...)`, and `qw<...>` still nest.
`qw/a\/b/` is the word `a/b`. Tests:
`tests/d217_qw_symdelim_{smoke,deep}.pl`.

**D218 (2026-11-09): block versus hash after `{`.** A leading `%` is not
enough to decide. `{ %h = (); ...}` is a block. `{ k => v }` and `{}`
are hashes. `{ %$h }` with no semicolon stays a hash constructor.
Tests: `tests/d218_block_hash_assign_{smoke,deep}.pl`.

**D219 (2026-11-09): `use if` condition with braces.** The use-scan and
the module inliner stop at the depth-0 semicolon, so
`use if do { ... }, 'utf8';` parses. (How conditions are evaluated is
D299i / `docs/use_if.md`.) Tests: `tests/d219_use_if_block_{smoke,deep}.pl`.

**D220 (2026-11-09): `tie` on a typeglob.** `tie *$g, $class, $x` reaches
`perl_tie` and calls `TIESCALAR` / `TIEARRAY` / `TIEHASH` / `TIEHANDLE`.
The tie does not install FETCH/STORE/PRINT magic. Tests:
`tests/d220_tie_glob_{smoke,deep}.pl`.

**D221 (2026-11-09): `=>` in `join`, and a trailing comma before `)`
in an unparenthesized `sprintf` argument list.** The same `=>` break
is in `pack`'s argument loop. Tests:
`tests/d221_join_fatarrow_{smoke,deep}.pl`.

**D222 (2026-11-09): parenthesized `use overload(...)`.** Tests:
`tests/d222_overload_paren_{smoke,deep}.pl`.

**D223 (2026-11-09): `my` skipped by `goto` in the same block.** The
declaration is hoisted to the block entry so LLVM dominance holds.
`our`, shared, arrays, and hashes are not hoisted. Tests:
`tests/d223_goto_my_{smoke,deep}.pl`.

**D224 (2026-11-09): `our`/`my VAR = INIT if COND`.** The declaration is
unconditional and the assignment is the statement modifier. Tests:
`tests/d224_decl_modifier_{smoke,deep}.pl`.

**D225 (2026-11-09): `return printf`.** `printf` is an expression and
returns true (1), matching perl 5.44. Tests:
`tests/d225_return_printf_{smoke,deep}.pl`.

**D226 (2026-11-09): `=>` inside `splice`, and a list-context replacement
list.** Scalar-context `splice` still returns the removed-element count.
Tests: `tests/d226_splice_fatarrow_{smoke,deep}.pl`.

**D227 (2026-11-09): `use Pod::Simple`.** Removed from the pragma skip
list once the use-chain compiled. `tests/d227_pod_simple.sh` (not a
harness `.pl`; it needs the host privlib) constructs a parser and
compares stdout and stderr with perl. `Pod::Text` and `Pod::Man` stay
skipped. `perl_tie` still has no PRINT magic, so a parse that writes
through `Pod::Simple::TiedOutFH` is outside this check.

**D228 (2026-11-09): `defined &NAME` and `NAME and` / `NAME or`.**
`defined &NAME` is an existence check. `defined &NAME()` still calls.
A bareword before `and` or `or` calls the sub when one is installed and
stays a string otherwise. A glob assign of a sub registers the code
ref, captures included. Tests:
`tests/d228_defined_sub_{smoke,deep}.pl`.

**D229 (2026-11-09): explicit `return` of a lexical.** The return value
is cloned before scope cleanup frees the cell, including in a sub with
no `local`. A `qr//` value is true. Tests:
`tests/d229_return_lexical_qr_{smoke,deep}.pl`.

**D230 (2026-11-09): `utf8::encode` / `utf8::decode`.** Encode clears the
UTF-8 flag in place and returns undef. Decode sets the flag and returns
true when every sequence is well-formed, and leaves the octets alone
when one is not. `utf8::unicode_to_native` and `utf8::native_to_unicode`
are the identity on this ASCII host. Tests:
`tests/d230_utf8_encode_{smoke,deep}.pl`.

**D231 (2026-11-09): method dispatch of a dyn closure, and `VERSION`.**
`*{EXPR} = sub` lands in the dyn-sub table. Method lookup calls that
code ref (captures kept) before the static method table, and walks
`@ISA`. No-arg `->VERSION` clones the invocant package's `$VERSION`
glob scalar (exact name; a `--do-lib` cell in the global-scalar
registry is the fallback). A bare name and `main::name` still share one
glob; two other packages no longer do. Tests:
`tests/d231_dyn_method_{smoke,deep}.pl`. `make test-all`:
672 compared, 671 PASS, 1 FAIL. The FAIL is `tree.pl` under the parallel
runner: `$checks[$depth] += $check` on a shared array is not atomic, so
the depth-4 and depth-6 check totals differed (1984 vs perl's 1891,
2032 vs 1905) while the stretch and long-lived lines matched.
`./tests/harness.sh tests/tree.pl` in isolation is PASS.

**D232–D256 (2026-11-09): Pod::Text and Pod::Man samples match perl.**
`Pod::Text` and `Pod::Man` are off the inline skip list. With host
privlib on `-I`, `tests/d247_pod_text.sh` prints a NAME section that
matches perl, and the same shape for Pod::Man (roff page, coding line,
empty stderr besides the constructor trace) matches under
`SOURCE_DATE_EPOCH=0`. The shell compares are outside the `.pl` harness
because they need `-I`.

- **D232** `delete $$ref{key}` / `delete $$ref[idx]` is one deref.
  `tests/d232_delete_deref_{smoke,deep}.pl`.
- **D233** `=>` is a comma in `push` and `unshift` argument lists.
  `tests/d233_push_fatarrow_{smoke,deep}.pl`.
- **D234** `require EXPR` resolves a computed path. A missing file is
  false inside `eval`. `tests/d234_require_expr_{smoke,deep}.pl`.
- **D235** `s///r` returns the copy and leaves the original alone.
  `tests/d235_subst_r_{smoke,deep}.pl`.
- **D237** `can` sees a dyn-sub closure, including through `@ISA`.
  `tests/d237_can_dyn_{smoke,deep}.pl`.
- **D238** a `/g` match that can be zero-width advances one character.
  `tests/d238_gmatch_zerowidth_{smoke,deep}.pl`.
- **D239** `package NAME VERSION` sets the package `$VERSION`.
  `tests/d239_package_version_{smoke,deep}.pl`.
- **D240** `print` / `say` accept a glob reference as the handle.
  `tests/d240_print_globref_{smoke,deep}.pl`.
- **D241** scalar `@$ref` / `%$ref` is the count, including in boolean
  context. `tests/d241_deref_bool_{smoke,deep}.pl`.
- **D242** a second `my $name` initializer sees the new binding, not
  the outer one. `tests/d242_my_init_outer_{smoke,deep}.pl`.
- **D243** an undefined subroutine dies inside `eval` instead of
  exiting the process. `tests/d243_undef_sub_eval_{smoke,deep}.pl`.
- **D244** an interpolated pattern with `/g` advances.
  `tests/d244_interp_gmatch_{smoke,deep}.pl`.
- **D245** method arguments are list context (`$obj->m(@$row)`).
  `tests/d245_method_list_args_{smoke,deep}.pl`.
- **D246** a `use` inside a module file is spliced at that `use`, so
  a `BEGIN` in the used file runs before the caller's next statement.
  `tests/d246_begin_use_{smoke,deep}.pl`.
- **D248** `split` inside `map` / `grep` stops at the block's `}`.
  `tests/d248_split_block_{smoke,deep}.pl`.
- **D249** `(LIST)[i,j]` is a slice evaluated once. `$r->[3,1]` stays
  the comma operator (last index only). `tests/d249_list_slice_{smoke,deep}.pl`.
- **D250** `$obj->$coderef` calls the code ref with the invocant, with
  or without parentheses. `tests/d250_coderef_method_{smoke,deep}.pl`.
- **D251** runtime `require Name` searches compiler `-I`, then
  `PERL5LIB`, then `.` and `lib/`. The file is found and the require
  is true. It is not executed. `tests/d251_require_inc.sh`.
- **D252** `eval { require ... }` yields the require's value.
  `tests/d252_eval_require_{smoke,deep}.pl`.
- **D253** `%$ref = LIST` snapshots the right-hand side, then replaces
  the hash. `tests/d253_hashref_assign_{smoke,deep}.pl`.
- **D254** after `-I` and `PERL5LIB`, `require` searches the host
  default `@INC` (site, vendor, arch, priv). `Encode.pm` lives in
  archlib. `tests/d254_require_default_inc_{smoke,deep}.pl`.
- **D255** a method call passes the caller's wantarray into the
  method. `return()` in list context is empty.
  `tests/d255_method_wantarray_{smoke,deep}.pl`.
- **D256** scalar `splice` returns the last removed element.
  `tests/d256_splice_scalar_{smoke,deep}.pl`.
- **D257** a tied handle's `print` / `say` / `printf` call `PRINT` /
  `PRINTF` once, with the raw arguments (`$,` and `$\` are not extra
  arguments, and `say` does not add a newline argument). `printf`'s
  return value is the method's return. `printf {$fh}` is the brace
  filehandle form. `tie *$gensym` ties that handle. `$$$name` is two
  scalar derefs (expressions and interpolated strings); bare `$$` is
  still the pid. `bless \$lexical` keeps the lexical alive after the
  constructor returns, so `Pod::Simple::TiedOutFH`'s `$$$it .= $x`
  updates the caller's scalar. `untie` calls `UNTIE` when the method
  exists. `close` on a tied handle calls `CLOSE` and leaves the tie
  in place. `tests/d257_tie_print_{smoke,deep}.pl`.
  `tests/d257_pod_text_string.sh` (needs `-I`) matches perl for
  `Pod::Text`'s `output_string` NAME-section sample.
- **D258** (2026-11-10) the rest of that print path. `ref` is a named
  unary: `!ref $a and !ref $b` is two calls, and a bare `ref` before
  `and` / `or` / `?` is `ref $_`. A non-`/r` `s///` writes through an
  lvalue, so `$para->[0] =~ s/^[~=]//` updates the element. An
  expression-level bare `s///` interpolates `$width` in the pattern
  (`Pod::Text::wrap`). A one-element `foreach` of an lvalue aliases
  that cell. `(LIST)[i]` is a list slice for one index as well
  (`(grep { ... } @a)[-1]`, `(10,20,30)[1]`). `(LIST)->[i]` stays a
  scalar subscript of the last element (`(pop @$a)->[1]{'~type'}`).
  `@$ref = LIST` and `$ref->@* = LIST` collect the right-hand side,
  then replace the array (`@$ell = (@$ell[0,1], @$link_text)`).
  `tests/d258_ref_subst_{smoke,deep}.pl`.
  `tests/d258_pod_text_fmt.sh` (needs `-I`) matches perl for a
  Pod::Text page with `L<>` / `C<>` / `B<>` / `I<>`, `=over` /
  `=item` / `=back`, and a verbatim block (width 40, `quotes => '"'`,
  `sentence => 1`).
- **D259** (2026-11-10) the prebuilt runtime asset cache follows the
  sources. The key is a content hash of the `.c` file and every quoted
  header reachable from it, plus the clang flags, `PERLC_SELF_PATH`,
  and `clang-22 --version`. Size and mtime are not part of the key.
  `make` records header dependencies with `-MMD` for the same reason.
  `tests/d259_asset_sync.sh` (part of `make test-all`) copies the
  compiler and its runtime sources aside, restores a same-size edit's
  timestamp, and checks that the linked asset path and the `die`
  location text both follow the edit. A comment appended to
  `runtime.h` alone must select a new asset too.
- **D260** (2026-11-11) `Encode->getEncoding($name)`. Whitespace is
  stripped, the name is matched case-insensitively, and an unknown
  name is undef (`|| die "Unknown encoding"`). Known aliases return
  an object whose `ref` and `->name` match perl (`ascii` →
  `Encode::XS` / `ascii`, `utf8` → `Encode::utf8` / `utf8`, `UTF-8`
  → `Encode::utf8` / `utf-8-strict`, `latin1` → `Encode::XS` /
  `iso-8859-1`, `UTF-16` / `UTF-32` → `Encode::Unicode`). The
  function form `Encode::getEncoding($class, $name)` uses the second
  argument; one argument is undef. `Encode::find_encoding` uses the
  same table. A scalar ref to a glob (`\*STDIN`, `\*IN`) is a
  readable handle for `<>` and `binmode`, which is the path piconv
  takes after `push @ARGV, \*STDIN`. `Encode` stays on the pragma
  skip list: the method is native, and `Encode.pm` is not executed.
  `tests/d260_get_encoding_{smoke,deep}.pl`.
  `tests/d260_piconv.sh` matches perl for `piconv -f ascii -t ascii`
  with stdin `abc`.
- **D261** (2026-11-11) `Getopt::Long::config` is the deprecated alias
  of `Configure` and returns 1, same as `Getopt::Long::Configure`.
  Bundling stays a no-op. Compile-time and runtime module search append
  the host `sitearch`, `sitelib`, `vendorarch`, `vendorlib`, `archlib`,
  and `privlib` after `-I`, `use lib`, and `PERL5LIB`, so
  `use Pod::Escapes` resolves with no `-I`. `PerlIO` is a native pragma.
  `tests/d261_getopt_config_{smoke,deep}.pl`,
  `tests/d261_host_inc_{smoke,deep}.pl`.
- **D262** (2026-11-11) `.5` is a float only when a term is expected.
  After a value, `1 .5` is concatenation. `1..5` stays the range and
  `$.` stays the special variable.
  `tests/d262_leading_dot_{smoke,deep}.pl`.
- **D263** (2026-11-11) `"${name}[:|]"` is the scalar plus the literal
  text after the closing brace. `$name[idx]` and `${name[idx]}` stay
  subscripts. `tests/d262_brace_interp_{smoke,deep}.pl`.
- **D264** (2026-11-11) a string `eval` whose text is only
  `require Name` (optional semicolon) loads that module once. A second
  `require` of the same name, including a self-require from inside the
  module, does not re-enter. `tests/d264_require_reentry_{smoke,deep}.pl`.
- **D265** (2026-11-11) `$obj->Pkg::method` starts the search at `Pkg`
  and keeps `$obj` as the invocant. The split is the last `::`.
  `SUPER::` is unchanged. `tests/d265_qual_method_{smoke,deep}.pl`.
- **D266** (2026-11-11) `opendir my ($dh), $dir` and
  `opendir(my ($dh), $dir)` declare the handle.
  `tests/d266_opendir_my_paren_{smoke,deep}.pl`. `Config` and `locale`
  are compile-time pragmas: real `Config.pm` dies on
  `$^V eq 5.44.0` because `$^V` stringifies as `v5.44.0`, so `use Config`
  stays on the native table. `locale` is native beside `experimental`.
- **D267** (2026-11-11) `delete $_[0]{key}`, `delete $a[i]{k}`,
  `delete $h{k}[i]`, and `delete $a[i]->{k}` parse. The delete removes
  the outermost element. `tests/d267_delete_elem_subscript_{smoke,deep}.pl`.
- **D268** (2026-11-11) a constant-string `eval` whose body contains
  `require`, `use`, or `do` is compiled through `perl_eval_string`, so
  the loaded file's subs are registered in the parent process.
  `eval "require HTML::Entities; 1"` defines `encode_entities` and the
  encoded text matches perl. A constant `eval` with none of those is
  still inlined. `tests/d268_eval_require_{smoke,deep}.pl`.
- **D269** (2026-11-11) `for my $h (@{ $to }, [0])` flattens each
  list-producing item and keeps a trailing anon array as one element.
  A still-negative array store dies with
  `Modification of non-creatable array value attempted, subscript N`,
  quoting the original index, and the die is catchable. A non-float
  element read through the complex-pair fast path is numified, so
  `Pod::Simple::XHTML::build_index` nests a second heading level.
  `tests/d269_foreach_list_{smoke,deep}.pl`.
- **D270** (2026-11-11) `\$h{k}`, `\$a[i]`, `\$obj->{k}`, and
  `\$obj->[i]` alias the element cell. `\$self->{output}` is the scalar
  `Pod::Html` ties for the page body. `tests/d270_elem_ref_{smoke,deep}.pl`.
- **D271** (2026-11-11) at startup, STDOUT is line-buffered on a
  terminal and fully buffered otherwise, and STDERR is unbuffered.
  An explicit buffer is required: glibc ignores `setvbuf` with a null
  buffer once `stdbuf -o0` has made the stream unbuffered. A newline
  on a pipe no longer flushes before a later `warn` or `die`, so a
  merged capture matches perl. `tests/d271_stdio_buffer_{smoke,deep}.pl`.
  `tests/d271_stdio_buffer.sh` (part of `make test-all`) repeats the
  compare under `stdbuf -oL` and `stdbuf -o0`, and on a tty.
- **D272** (2026-11-11) `++`/`--` on `$obj->{n}`, `$h->{a}`, `$row->[0]`,
  and `$$r` load the element cell and mutate it. A numeric string
  (`"3"++` is 4, `"3.5"++` is 4.5) is numified; a magical identifier
  string (`"z"++` is `"aa"`) is unchanged. `tests/d272_arrow_inc_{smoke,deep}.pl`.
- **D273** (2026-11-11) a runtime `require` compiles the file with
  `--do-lib` and runs it in this process. A second require returns 1.
  A missing file dies with `Can't locate ... in @INC`. A false return
  dies with `did not return a true value`. Modules inlined at compile
  time are marked loaded first, so the leftover `require` does not run
  them again. `Encode` stays on the pragma list and is not executed.
  `tests/d273_runtime_require_{smoke,deep}.pl` and `tests/lib/D273*.pm`.
- **D274** (2026-11-11) `$obj->VERSION($need)` compares `$VERSION` as a
  number and dies with perl's `version N required--this is only version`
  text, or `does not define $Pkg::VERSION`. No-arg `->VERSION` is unchanged.
  `tests/d274_version_req_{smoke,deep}.pl`.
- **D275** (2026-11-11) the computed-glob sub table grows. Installing
  300 closures keeps `d1` and `d300`. `tests/d275_dyn_sub_grow_{smoke,deep}.pl`.
- **D276** (2026-11-11) `./perlc -g` gives `__perlc_init_globals` its own
  `DISubprogram`, so verify no longer reports that `main`'s subprogram
  is attached to two functions. `tests/d276_debug_subprogram.sh`
  (part of `make test-all`).
- **Config snapshot** (2026-11-11) `tools/gen_config_data.pl` regenerated
  `src/config_data.h` from this host. `perladmin` is `joe@marvin.(none)`.
  The curated `pod2html` page's mailto matches perl because of that.
  (Regenerated again 2026-11-30 on hermes; see the Config snapshot note
  near the top.)

`make test-all` after D257: 718 compared, 718 PASS, 0 FAIL.
`make test-all` after D258: 720 compared, 720 PASS, 0 FAIL.
`make test-all` after D259: 720 compared, 720 PASS, 0 FAIL, then `D259_OK`.
`make test-all` after D260: 722 compared, 722 PASS, 0 FAIL, then `D259_OK`.
`make test-all` after D271: 746 compared, 746 PASS, 0 FAIL, then `D271_OK` and `D259_OK`.
`make test-all` after D276: 754 compared, 754 PASS, 0 FAIL, then `D271_OK`, `D276_OK`, and `D259_OK`.

**Open after D276 (2026-11-11), HEAD `904ba0b`.** Curated stdin samples
of `pod2text`, `pod2man` (`--name=Foo`, no `SOURCE_DATE_EPOCH`), and
`pod2html` match perl, including `pod2html`'s 3-byte `pod2htmd.tmp`.
`make test-all` is 754/754, then `D271_OK`, `D276_OK`, and `D259_OK`.
Closed in that commit, so they are not open: arrow `++`/`--` (D272),
runtime `require` that runs the file (D273; the D251 note that require
returns true without executing is the pre-D273 behavior),
`$obj->VERSION($need)` (D274), a dyn-sub table past 256 (D275), and
`./perlc -g` (D276).

Still open:

- Scalar `FETCH` / `STORE`: closed by D277 (2026-11-30). Tied arrays
  and hashes: closed by D284 (2026-12-01).
- Found while landing D284, not fixed:
  - Lexical containers are refcounted (D288) and freed with their last
    reference. A named sub defined in a container's block keeps it alive,
    as in perl (D294). (A named sub inside a sub body: closed by D299.)
  - (An eval-only name next to a capturing closure: closed by D298.) (Global
    destruction, `exit` unwinding, `$|`, eval redefinition and eval-only
    closure names: closed by D290; eval-defined subs over lexicals,
    anonymous sub statements and forward declarations: D289.)
  - (`@_` forwarding, `%h` arguments, `map`/`grep` over a slice: closed
    by D299.)
  - (Run-time warnings: D299d.) Not covered, by decision: `sort` over
    undef values prints no "in sort" warnings, and a custom comparator's
    own warnings (`sort { $a->[0] <=> $b->[0] }`) have perl's text but a
    different count (perlc's merge order is not perl's); results are the
    same. Compile-time warnings are not covered either. See D299d.
- Method-call argument leak: closed by D279 (2026-11-30).
- List-context temporaries leak: closed by D280 (2026-11-30).
- Context bugs found while testing D280: closed by D281 (2026-11-30).
- `-O2` eval/longjmp loss of unboxed locals: closed by D282 (2026-12-01).
- `sub m { }` and the other quote-operator names: closed by D283
  (2026-12-01).
- (Small runtime leaks in `perl_reverse_array` / `perl_range`: already
  gone; re-verified flat with D299.)
- `Encode` stays on the pragma skip list in both `src/main.cpp` sets.
  Do not execute `Encode.pm`. `Encode::encode` and `Encode->getEncoding`
  are native (D260). `find_mime_encoding` is MIME-correct for the
  native encodings (D299). Loading Encode's own subs is still open. `parent` stays on that skip
  list too.
- Deliberately left from D215. Do not regress D215's block-value
  ownership or the flat-kernel statement path. A file-scope
  `do { return 5 }` whose `return` is not inside a value-`if` is now a
  real sub-return and dies ("Can't return outside a subroutine") at top
  level — see the 1a/1c write-ups below. `do { print }` now yields its
  return value `1`. When the `do { return }` is instead the RHS of an
  assignment nested in a sub or in `eval { }` (a value position), the
  return now exits that sub/eval (D299; the rest of the expression is
  emitted into an unreachable block), and the file-scope `unless (my $y)`
  leak is gone. (The non-last `return` inside a `sort`
  comparator's `if` was fixed in `e34e139`.)
- (The survey-only list — slice deletes, Getopt::Long bundling,
  unqualified package scalars, `defined $dh`, nested `exists`, the Stage
  36 pair-bind, `\$a[-1]`, Encode aliases: closed by D299c.)
- Perf follow-ups: map/grep auto-parallel, outerpar, range `$a[$i]`,
  concat, die slots, append-only foreach, i64 reductions, the
  row-element alias PV (`PERL_PAIR_ELEM`), closed sort (`sortpar`), and
  boxed closed counted `for` (`cforpar`) have landed (see Stage 46 and
  `docs/opt_strat.md`). Remaining: the regex match engine (pcre2-bound;
  `docs/opt_strat.md` item 20). Aliased pair and empty-row copies stay
  value-copies. Tests: `tests/pairelem_{smoke,deep}.pl`.
- Runtime `do`/`eval`/`require` launching `perlc` + `clang-22` is the
  final design (2026-11-30), not an open item; see
  `docs/mvp_blockers.md`.
  `docs/optimization_findings_2026-11-05_landing.md`.

Do not refresh `tests/realworld/baseline-compare.txt` unless
`COMPARE_BASELINE_UPDATE=1`. Do not stage
`tests/realworld/last-compare-report.txt` (a survey run rewrites only
its timestamp). `tests/lib/` is gitignored; a new fixture `.pm` needs
`git add -f`.

Handoff detail: `docs/realworld_runtime_gap_resumption.md`.

Skipped by default: `dbi_sqlite.pl`, `xs_ffi.pl`.

New (2026-09-09/10): `Getopt::Long`, `Data::Dumper`, `File::Basename` —
see "Real-world module survey" below. Plus the D99/D100/D105/D107 fix
tests.

Previously open compared failures, now closed:

| Test | Resolution |
|------|------------|
| `eval_string.pl` | Passes — `eval { BLOCK }`. String `eval EXPR` is in `eval_expr{,_smoke}.pl`. |
| `syscall_smoke.pl` / `syscall_deep.pl` | Pass — tests no longer print raw PIDs (those differ across processes). |
| `d66_hash_elem_string.pl` | Pass — `$h{s}` is no longer lexed as `s///` (closer delimiters `}` `]` `)` are not s/// openers). |
| `pidigits.pl` | Pass — `undef $s` now clears the accumulator (2026-09-21). |

New IPC tests: `ipc_process{,_smoke}.pl`, `ipc_socket{,_smoke}.pl`.

New sys tests (2026-08-27): `sys_vec_select{,_smoke}.pl`, `sys_fcntl_dup{,_smoke}.pl`,
`sys_sig{,_smoke}.pl` — `vec`, 4-arg/1-arg `select`, `fcntl`, `ioctl`,
`POSIX::dup`/`dup2`, live `%SIG{USR1,USR2,ALRM}` plus existing `$SIG{__WARN__}`.

New language tests (2026-08-27): `regex_x{,_smoke}.pl` (`/x`, `m{}`/`m()`), 
`eval_expr{,_smoke}.pl` (string `eval EXPR`: constants, `$@`, outer `my`,
subs defined in eval, list/wantarray).

New language tests (2026-08-27, later): `proto_{smoke,deep}.pl` (`$$`, `@`, `()`,
`&@` block, `_`, `;$`, `&name` bypass), `goto_{smoke,deep}.pl` (`goto LABEL`,
`goto &NAME`, labeled loops), `glob_{smoke,deep}.pl` (`*alias = \&sub`, stringify),
`glob_slot_{smoke,deep}.pl` (`*a = \$x`/`\@a`/`\%h` cell sharing, `*a = *b`).

MVP follow-ups (2026-08-27): `use_version_smoke.pl` (`use v5.36` / signatures
bundle), `signatures_deep.pl` (`sub f($x, $y=0, @rest)`), `utf8_open_smoke.pl`
(`:utf8` / `:encoding(UTF-8)`), `bare_fh_smoke.pl` (`open LOG`, `print LOG`,
`<IN>`), `pod_skip_smoke.pl` (`=pod`…`=cut`), `closure_int_capture_smoke.pl`
(unboxed-int capture shares the cell), `eval_lex_{smoke,deep}.pl` (dynamic
eval STRING and eval-defined subs see outer `my`).

## Open

| ID | Status | Notes |
|----|--------|-------|
| D376 | **FIXED 2027-01-02** | A `require` nested in a sub body (or any block) was eagerly inlined + hoisted to the front of the module's top-level code (D246: "A require nested in a sub stays hoisted so the module body is not pasted into the sub"), so a lazily-required module's top-level side effects ran at program start — before the code that sets up its dependencies, and before real perl would ever run them (a real perl `require` in a sub is lazy and often conditional). Real-world trigger (MVP #11, via `/usr/bin/cpan`, after D375 cleared HTML::Entities): CPAN's `FirstTime.pm` `sub init { ... unless ($CPAN::VERSION) { require CPAN::Nox; } }` — perlc hoisted `Nox.pm`'s top-level `$CPAN::META->has_inst('Digest::MD5','no'); ...` warmup calls to the FRONT of the whole require chain (CPAN.pm:20 `use CPAN::HandleConfig` → HandleConfig `sub load`'s `require CPAN::FirstTime` → FirstTime `sub init`'s `require CPAN::Nox`), i.e. before CPAN.pm:650 `$META ||= CPAN->new` set `$CPAN::META` — so Nox.pm:14 died `Can't call method "has_inst" on unblessed reference` (undef `$CPAN::META`; perlc's dispatch message for an unblessed/undef invocant), exit 255. Real perl never loads Nox here: the require is conditional (`unless ($CPAN::VERSION)`) and CPAN.pm is loaded, so `$CPAN::VERSION` is truthy. Fix (src/main.cpp, inlineModules' require handler): when the require is nested in a block (`depthAt(i) > 0`), skip the eager inlining and leave the `require X;` statement as-is — the parser compiles it to a runtime `perl_runtime_require`, which do-lib-compiles (subprocess `perlc --do-lib` + clang-22) + dlopens the module on demand, matching perl's lazy/conditional semantics and perlc's documented design for dynamic requires. File-scope requires (depth 0) run at load time like `use` and are still eagerly inlined (spliced in place); a leftover `require X;` for a module inlined/loaded elsewhere is a harmless runtime no-op (`perl_req_lookup` state 2). Verified: `/usr/bin/cpan` (recompiled) clears the `has_inst` die and advances to the next obstacle (`Can't locate object method "__accessor" via package "CPAN::Distroprefs::Result::Success"` / `Can't call method "name" on unblessed reference` — separate follow-up items). Tests: `tests/d376_lazy_require_{smoke,deep}.pl` + `tests/lib/D376/{LazyMod,CondMod}.pm` — a module required in a sub has its top-level print fire when the require runs (AFTER `start`, not at program start — the old eager behavior printed it first); a second require of the same module is a no-op (top-level runs once, `perl_req_set` state 2); a conditional require (`unless ($SKIP) { require ...; }`, CPAN's exact pattern) loads the module only when the condition allows. Known limitations (pre-existing do-lib behavior this fix surfaces; do NOT affect the cpan chain): (a) an `our` package variable declared in a module loaded at runtime via do-lib is not visible to the host program — a qualified (`$Mod::X = 1`) or in-package assignment in the same module IS visible, and the module's own subs see the `our` var, but a host-side read of an `our`-declared `$Mod::X` returns undef; root cause not pinned down, a follow-up candidate. (b) lazy requires now compile via do-lib (subprocess + clang) at run time instead of compile time — a perf trade for correctness. `make test-all` + `make test-opt2` 1089/1089. |
| D375 | **FIXED 2027-01-01** | `HTML::Entities::UNICODE_SUPPORT` (and `decode_entities` / `_decode_entities`) were undefined — "Undefined subroutine &HTML::Entities::UNICODE_SUPPORT" at `HTML/HeadParser.pm:276`'s `BEGIN { *utf8_mode = sub { 1 } unless HTML::Entities::UNICODE_SUPPORT; }` (reached via `/usr/bin/cpan`, MVP #11, after D374 cleared Encode::Alias). Root cause: `HTML/Entities.pm` does NOT define these three subs — its line 159 is `require HTML::Parser; # for fast XS implemented decode_entities`, and HTML::Parser's XS (`Parser.so`, loaded via `XSLoader::load`) provides them; perlc does not run XS. `encode_entities` (which IS in the .pm) inlined fine. Fix: a native `HTML::Entities` dispatch in `perl_stdlib_method` (native_stdlib.c, the Compress::Raw::Zlib precedent — "the .pm is inlined; only the XS layer is implemented natively here"), reached through `try_named_sub`'s qualified-name functional form (so both the qualified `HTML::Entities::decode_entities(...)` and the bare imported `decode_entities(...)` — the import alias resolves to the qualified name — hit it). `UNICODE_SUPPORT` returns 1 (real perl's value). `decode_entities`/`decode` (the `*decode = \&decode_entities` alias at Entities.pm:509, which HeadParser:166 calls — with the result DISCARDED, as in real perl): each argument decoded independently; list context returns the list, scalar context decodes the FIRST argument only (verified). `_decode_entities($str, \%tbl[, $expand])`: decodes its first argument IN PLACE (the XS modifies the string; returns undef), dies "2nd argument must be hash reference" on a non-hash-ref table. Decoding semantics, all verified byte-for-byte against real HTML::Entities 3.86 on perl 5.44: the trailing `;` of a reference is OPTIONAL and consumed on success (`"&lt"` -> `<`, `"&#65"` -> `A`, `"&#65x"` -> `Ax`); numeric refs `&#NNN`/`&#xHH`/`&#XHH` decode codepoints 1..0x10FFFF (surrogates -> U+FFFD; 0, out-of-range and overflowed values stay verbatim); named refs are an exact case-sensitive lookup in the module's OWN 253-entry `%entity2char` (the inlined module's table, read from the glob registry via `perl_glob_get_hash` — HTML5-only names like `&CenterDot;` stay verbatim, unlike Mojo::Util's HTML5 set; the greedy name must be a key exactly — `&ltX` verbatim even though `&lt` is known); with `$expand_prefix` a failed exact match falls back to the LONGEST table key that is a prefix of the name (`&foobar` with `{fo,foo}` -> foo's value + `"bar"`); a failed match emits the `&` and rescans, so the reference text passes through verbatim. The result follows perl's encoding rule (the Mojo::Util `util_html_unesc_pv` model): a flagged input keeps its flag (the XS propagates it), and any output codepoint > 0xFF makes the result UTF-8 encoded + `PV_FLAG_UTF8` (promoting every 0x80-0xFF byte to 2-byte UTF-8); an unflagged input with no wide output stays single-byte Latin-1 (`&#230;` alone -> raw `e6` unflagged; alongside `&#8364;` -> `c3 a6` flagged). Two implementation notes: (a) `perl_hash_get_str_ref` returns the undef SENTINEL (a non-NULL static) for a MISSING key — the lookup checks `perl_hash_exists_sv` first, or every unknown entity would "decode" to nothing; (b) codegen's `callAliasesArgs` now treats `HTML::Entities::_decode_entities` (bare + qualified) as an aliasing call, so its first argument arrives as the caller's own cell (`perl_array_push_borrow`, D292) — without this the in-place effect lands on a copy. Known narrow divergences left as-is: real perl maps `0x10FFFE`/`0x10FFFF` to U+FFFD too (its exact rule there is opaque) while perlc decodes them as valid codepoints — two codepoints at the very top of the Unicode range, unreachable in real HTML; and `defined &HTML::Entities::UNICODE_SUPPORT` is false in perlc (the native-stdlib functional form is not in the `defined &` name set — the same general limitation as D372's `File::Glob::bsd_glob` after a bare require). Tests: `tests/d375_html_entities_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1087/1087. |
| D374 | **FIXED 2027-01-01** | `do FILE`/`require` of a unit that re-inlines a module the host binary ALSO has (statically inlined; the host exports its `perlsub_*` symbols via `-rdynamic`) ran the HOST's copy of the module's subs instead of the `.so`'s own. Root cause: the `--do-lib` `.so`'s internal references to its own subs were `R_X86_64_GLOB_DAT` slots, which the dynamic linker resolves through the global scope, where the executable's same-named symbols win over the `.so`'s. Real-world trigger: `/usr/bin/cpan`'s runtime `do LWP/UserAgent.pm` (re-inlines Encode::Alias via Encode::Locale) segfaulted in Encode::Alias's `init_aliases` against a NULL `%Alias` (MVP #11) — the `.so`'s `init_aliases()` call was interposed to the host's copy — after D373 cleared `Exporter::export_ok_tags`. Fix: `-Wl,-Bsymbolic` on the `--do-lib` link (main.cpp) binds the `.so`'s internal references to its OWN definitions (sets `DF_1_SYMBOLIC`); the flag MUST be `-Wl,-Bsymbolic` — the clang driver does NOT forward a bare `-Bsymbolic` to the linker (verified: interposition persists with a bare flag). Undefined `perl_*` runtime imports are unaffected (still host-resolved by design); dlsym of `__perlc_do_run` and the method registry (fn pointers via `perl_register_method`) are unaffected. A behavioral crash repro is NOT minimally reachable: perlc hoists top-level module global init to program start (a top-level `use`/`require` runs the module's init before the main code), so the host's module container is not NULL by the time a `do` runs — cpan's NULL `%Alias` needed its specific runtime-require-chain init ordering. The regression test therefore verifies the fix's mechanism directly on the emitted `.so` (DF_1_SYMBOLIC set; no interposable GLOB_DAT `perlsub_` relocs — the unfixed `.so` has 767 such relocs). Tests: `tests/d374_do_lib_bsymbolic.sh` (self-verifying; wired into `make test-all`). |
| D373 | **FIXED 2027-01-01** | `Exporter::export_ok_tags(@tags)` was a hard runtime die ("Undefined subroutine &Exporter::export_ok_tags") — perlc's native Exporter has compile-time import handling but no runtime subs. Real-world trigger: `/usr/bin/cpan`'s `IO/Uncompress/RawInflate.pm:25` (`Exporter::export_ok_tags('all');`, MVP #11), reached at runtime after D372 cleared File::Glob. Real semantics (Exporter 5.73+, via `Exporter::Heavy::heavy_export_ok_tags` → `_push_tags((caller)[0], "EXPORT_OK", \@tags)`): for each argument, a key of the CALLER package's `%EXPORT_TAGS` pushes that tag's members onto the caller's `@EXPORT_OK`; a non-key pushes the literal name AND records a non-tag; no arguments processes every `%EXPORT_TAGS` key; non-tags are Carp'd ("a, b are not tags of PKG"). The invocant is irrelevant (only `(caller)[0]` matters). Fix: new runtime `perl_exporter_export_ok_tags(pkg, args)` (runtime.c, next to `perl_runtime_import`) implementing `_push_tags` (tag members cloned onto `@pkg::EXPORT_OK` via `perl_array_push`; non-tags pushed literally + Carp'd via `perl_carp_carp`); codegen intercepts the `Exporter::export_ok_tags` function-call form in the qualified-name runtime-dispatch block, baking in `currentPackage_` (the runtime has no current-package state; perlc's call-stack `.package` is not reliable per-call-site) — placed AFTER compile-time sub resolution so a user-defined `Exporter::export_ok_tags` still wins. Only the function-call form is intercepted (the `Exporter->export_ok_tags` method form and `\&`-taken refs are not). Known narrow divergences left as-is: (a) real perl gates the non-tag carp on `$^W` and Carp adds a location suffix — perlc carps unconditionally without one (the cpan case uses a valid tag, never hits it); (b) the no-arg form's tag-walk order follows each runtime's hash order (tests sort). Also observed while testing (PRE-EXISTING, export_ok_tags-independent — reproducible with plain `our` + package switches, no Exporter involved): real perl resolves a BARE package variable after a file-scope `package T; ... package main;` switch to the PREVIOUS package's variable (`@EXPORT_OK` reads T's list; the explicitly-qualified `@main::EXPORT_OK` is correct) — perlc resolves it correctly; a deep real-perl quirk, not chased. Tests: `tests/d373_exporter_export_ok_tags_{smoke,deep}.pl` (all reads explicitly qualified to avoid the quirk). |
| D372 | **FIXED 2027-01-01** | `require File::Glob` inlined the real XS-dependent `File/Glob.pm` and died at its line 66 (`$DEFAULT_FLAGS = GLOB_CSH();` — an XS call loaded via `XSLoader::load()`, which perlc does not execute): "Undefined subroutine &File::Glob::GLOB_CSH". Real-world trigger: reached at runtime via `/usr/bin/cpan`'s `do LWP/UserAgent.pm` (MVP #11) after D370/D371 cleared Module/Load.pm's `goto`. Root cause: `inlineModules`' require-inlining gate (`src/main.cpp`'s PRAGMAS set) skipped inlining only for PRAGMAS/already-loaded modules — File::Glob was missing from PRAGMAS, so it was the one native File::* module (alongside File::Spec/Path/Find/Temp, all present) that got inlined. Runtime side was already correct: File::Glob is in `perl_native_module`'s list, so `perl_runtime_require` short-circuits it (returns 1, no on-disk read). Fix: added `"File::Glob"` to the inlineModules PRAGMAS set — same treatment as the other native File::* modules. `require File::Glob` (bare + string form) is now a native no-op; `File::Glob::bsd_glob(...)`/`File::Glob::GLOB_CSH()` are callable after it; `use File::Glob ':bsd_glob'` tag imports unaffected; require+use mix in one program. PRE-EXISTING (not a D370/D371 regression — those runs died at Module/Load.pm before reaching File::Glob). Known narrow divergence left as-is: `defined &File::Glob::bsd_glob` after a BARE require is false in perlc (the native stub registers no subs) vs true in real perl — a general native-module-stub limitation shared by all PRAGMAS modules, not File::Glob-specific. Tests: `tests/d372_require_file_glob_{smoke,deep}.pl`. |
| D371 | **FIXED 2026-12-31** | `goto &{ EXPR }` (coderedir) with an OWNED (hash/array-deref) target segfaulted — a use-after-free. Root cause: `emitStmt`'s coderedir case ran `freeIfOwned(ref)` BEFORE `perl_call_code_ref`, so a target `isOwnedTemp` treats as fresh (`perl_hash_get_sv`/`perl_array_get` — hash/array derefs) was freed and then dereferenced by the call. Found via D370 testing (`goto &{ $h->{fn} }`); PRE-EXISTING (D370 does not touch the braced coderedir branch or emitStmt's coderedir case). Fix: free the ref AFTER the call via `perl_free_unless_returned(ref, retVal)` (only when owned), mirroring `NK::CallCodeRef`'s pattern (which also spares the ref when the callee returned it). A lexical (non-owned) target is unaffected (the free never fires). Note: unbraced `goto &$h->{fn}` is invalid perl (real perl parses `&$h` and dies "Not a CODE reference"); perlc parses it as a code ref to `$h->{fn}` — an invalid-input divergence, left as-is. Tests: `tests/d371_goto_coderedir_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1081/1081. |
| D370 | **FIXED 2026-12-31** | `goto &$var` (goto through a scalar code ref) and `goto` in expression context were unsupported. Real-world trigger: `Module/Load.pm:96`'s `goto &$import` — a frame-replacement tail call that is the LAST operand of a comma expression inside an `and`-chain — reached at RUNTIME via `/usr/bin/cpan`'s `do LWP/UserAgent.pm` (MVP #11), after D365–D369 cleared the static `use` chain. Two gaps: (1) the `&$var` target was mis-parsed as a named sub literally named `$` (the scalar sigil read as the sub name), so the target was never called; (2) `goto` in expression context (a comma-expression operand) was a hard parse error ("unexpected token 'goto'"), since `goto` was only recognized at statement level and had no `parsePrimary` case. Fix: extracted the goto-target parse into a new `Parser::parseGotoBody()` helper (now shared by `parseStmtInner` and `parsePrimary`) and extended it so a NON-bareword target after `&` (scalar/array/hash sigil — `&$import`) routes to the existing `coderedir` path (`perl_call_code_ref`, the same `goto &{EXPR}` uses); added a `KW_GOTO` case to `parsePrimary` (mirroring D172's `last`/`next`/`redo` expression-context cases) and an `emitExpr` `NK::Goto` case (mirroring the `NK::Return` emitExpr case: emit the statement, guarantee a valid insert point, return an unusable value — the jump is unreachable past the `return`). `goto &NAME`/`goto LABEL`/`goto &{EXPR}` and `parseExpr` are unchanged. The exact `Module/Load.pm:96` pattern now parses AND runs (`$mod->can('import')` + `goto &$import` tail-calls import). Also noted while testing (PRE-EXISTING, not a D370 regression): `goto &{ $h->{fn} }` — coderedir with a HASH-DEREF target — segfaults (**fixed in D371**); D370 does not touch the braced coderedir branch or `emitStmt`'s coderedir case, so the crash predates D370 (and unbraced `&$h->{fn}` is invalid perl anyway — real perl dies "Not a CODE reference"). Tests: `tests/d370_goto_coderef_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1079/1079. |
| D369 | **FIXED 2026-12-31** | Comma expressions in control-flow conditions (`while`/`if`/`unless`/`elsif`/`until`/`do-while`) were a hard parse error ("expected ) but got ','"): the condition parsers used `parseExpr()` (a single expression), which stops at a top-level comma. Real-world trigger: `LWP/Protocol.pm:167`'s `while ($content = &$collector, length $$content)` — the runtime `do LWP/UserAgent.pm` failure point reached via `/usr/bin/cpan` (MVP #11) after D365–D368 cleared Distribution.pm / B.pm / Safe.pm. perl allows a comma expression as a condition (comma operator: evaluate every element for its side effects, value = the LAST). Fix: a new `Parser::parseCondExpr()` helper parses `parseExpr()` and, if a top-level COMMA follows, collects the comma-separated elements into an `NK::ArrayLit` — perlc's existing comma-expression representation (scalar/boolean context yields the last element with all elements evaluated; the same mechanism `parseOrRhs` uses for an `or` RHS and that makes `my $x=($a,$b)` work) — stopping at the condition's terminator (`)` for the parenthesized forms, `;`/end-of-statement for the unparenthesized `do-while`). Applied to `parseWhile`, `parseIf` (condition + elsif), `until`, and `do-while`. `parseExpr` itself is untouched, so a non-comma condition returns exactly as before (no regression risk to the common case). The exact `LWP/Protocol.pm:167` pattern now parses AND evaluates correctly (verified directly: the `$content=&$collector` side effect runs and the condition is `length $$content`). NOTE: a full `/usr/bin/cpan` compile takes ~414s — past the survey's `timeout 300` — so the `cpan_h` survey case still classifies compile-fail (timeout), a survey limitation not a perlc defect. Tests: `tests/d369_comma_condition_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1077/1077. |
| D368 | **FIXED 2026-12-31** | Symbolic SCALAR and ARRAY references were unsupported: `\${EXPR}` and `\@{EXPR}` were hard parse errors ("unexpected token '}'"), and `\@$scalar` silently parsed to an EMPTY ref (the `\` handler read the sigil/`{` as a bareword name). Real-world trigger: `Safe.pm`'s `share_from` — line 300 `\${$pkg."::$var"}`, line 301 `\@{$pkg."::$var"}` — reached via `/usr/bin/cpan` (MVP #11) after D365–D367 cleared Distribution.pm and B.pm. This completes the symbolic-ref family D367 opened (hash) with scalar + array. Fix: **parser** — the `\` handler routes `\${EXPR}` to `RefScalar(SymbolicDeref(EXPR))` (reuses W22's symbolic deref; `perl_glob_get_scalar` returns a STABLE glob cell, so the ref aliases the global — exactly what Safe.pm's `*slot = \${...}` glob-aliasing needs), and routes `\@$scalar` / `\@{EXPR}` to an `NK::RefArray` carrying the name expression in `left` (symmetric to D367's `\%`); **codegen** — `RefArray` with `left` calls the new runtime `perl_ref_array_symbolic(v, curPkg)` (strips a `*` typeglob marker, qualifies a bare name in the current package, `::`-name absolute, resolves via `perl_glob_get_array` — mirroring D367's `perl_ref_hash_symbolic`); `\${EXPR}` needs no codegen change (RefScalar's general path wraps the SymbolicDeref cell). `use Safe` now COMPILES (`use B` already did via D367). NOTE: `use Safe` still fails at RUNTIME on a separate gap — `Opcode::opset_to_ops` undefined (the Opcode native module is incomplete) — not a parse issue. Tests: `tests/d368_symbolic_scalar_arrayref_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1075/1075. |
| D367 | **FIXED 2026-12-31** | Symbolic hash references (`\%$scalar`, `\%{EXPR}`) were unsupported: the `\%` handler read `cur().text` as a bareword name, so `\%$n` grabbed the `$` sigil as the name and left `n` dangling (a parse error — "unexpected token ')'" — in call-argument position, and a silently-EMPTY ref in assignment), and `\%{EXPR}` was a hard parse error. Real-world trigger: `B.pm:284`'s `walksymtable(\%$fullname, ...)` (`$fullname` = `"*main::Foo"`), reached via `/usr/bin/cpan` (MVP #11) after D365/D366 cleared Distribution.pm. perl's semantics (verified directly): `\%$scalar` is the deprecated `no strict 'refs'` symbolic reference — a leading `*` (typeglob marker) is stripped, a `::`-name is ABSOLUTE, a bare name resolves in the CURRENT package, and symbolic refs never see `my` lexicals. Fix: the parser's `\%` handler routes `\%$scalar` / `\%{EXPR}` to an `NK::RefHash` carrying the name EXPRESSION in `left` (named `\%h` unchanged); codegen emits the name (scalar ctx) and calls a new runtime `perl_ref_hash_symbolic(v, curPkg)` which strips `*`, qualifies a bare name in `curPkg`, resolves through the glob registry (`perl_glob_get_hash`, so bare `Foo` == `main::Foo` per D110) and wraps via `perl_ref_hash` — mirroring `perl_glob_slot`'s HASH and D338's `perl_array_deref_target`; a non-string operand is cloned so the caller always frees the temp. `use B` now compiles AND runs; cpan clears `B.pm:284` (next: `Safe.pm:300`). Tests: `tests/d367_symbolic_hashref_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1073/1073. Limitation: symbolic ARRAY refs (`\@$scalar`, `\@{EXPR}`) have the same latent `\@`-handler gap and remain unsupported (a symmetric follow-up if a real script needs it). |
| D366 | **FIXED 2026-12-30** | A trailing comma before the `)` closing an enclosing call, after a `map`/`grep` block list or a `reverse` list, was a hard parse error (`unexpected token ')'`): the list-parse loop consumed the separator comma, then tried to parse the `)` as the next list element. Real-world trigger: `CPAN/Distribution.pm:2664`'s `join(" ", map {CPAN::HandleConfig->safe_quote($_)} @{$prefs->{$phase}{args}}, )` (found via `/usr/bin/cpan`, MVP #11). Fix (`src/parser.cpp`): in the map/grep list loop and the reverse list loop, after consuming a separator comma/fat-arrow, break if the next token is `)` (a trailing comma) — leaving the `)` to the enclosing caller. Only the post-comma case breaks, so a list-less `map {B} )` still parses as an error exactly like perl (`foo(map {uc $_})` is a syntax error in both). `sort` was already unaffected (its list path differs) and the statement-level `;` form already worked. cpan now clears `Distribution.pm:2664` and compiles much further — the next cpan failure is `B.pm:284` (`\%$fullname`, a hash-ref of a symbolically-dereferenced scalar; a separate parser gap). Tests: `tests/d366_map_trailing_comma_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1071/1071. |
| D365 | **FIXED 2026-12-30** | `$"` (input field separator / list-interpolation separator) was not supported at all: `$"` lexed as `$` + a string start, so `local($") = "/"` (`CPAN/Distribution.pm:1435` — the real-world trigger found via `/usr/bin/cpan`, MVP #11) was a hard parse error, and reads/writes/interpolation of `$"` were all wrong (a read came back empty and `print "x", $", "y"` swallowed the rest of the line). Fix: the lexer fuses `$"` into one SCALAR token (like `$|`, D299f); `parsePrimary` gets a single-token `"` case; the `local`-statement fused set (`strchr`) includes `"`; the runtime gets `s_dollar_quote` + `perl_get_dollar_quote`, lazily seeding perl's default `" "` on first access (a `seen` flag distinguishes "never touched" from an explicit `$" = undef`, which perl joins with "" — the cell must stay UNDEF); codegen resolves `$"` on the read, `local`, and write (`specialGlobals`) paths; and the five array-join sites in string interpolation (`@arr`, `@{expr}`, `@$ref`, `@::arr`, slices) now use a runtime `$"` ScalarVar separator instead of a hardcoded `" "`, so `local $"` / `$" = ...` affect `"@arr"`. `%h` stays non-interpolated (perl leaves `"%h"` literal — matched). cpan now clears `Distribution.pm:1435`; the next cpan failure is `Distribution.pm:2664` — a trailing comma after a `map {BLOCK} LIST` inside a call (`join(" ", map {...} @list, )`), a separate defect (the next item). Tests: `tests/d365_dollar_quote_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1069/1069. |
| D364 | **FIXED 2026-12-30** | `inlineModules`' backward scans indexed `tokens[useEnd]` out of bounds and aborted (a `std::vector::operator[]` assertion in a debug libstdc++, `Assertion '__n < this->size()' failed`). `useEnd` is the index of the terminating SEMI (or EOF_TOK), but the inlined-module token stream (the recursive `inlineModules` call) has its trailing EOF_TOK sentinel stripped ("strip EOF_TOK so it doesn't terminate the combined stream early"), so an unterminated `use` at the very end of a module runs the semicolon scan (D170 stops it at a depth-0 SEMI or EOF_TOK) to `j == tokens.size()`, making `useEnd == tokens.size()` — one past the last valid index. `useEnd` is used as an EXCLUSIVE bound (correct there) but the four backward scans in that function (walk back to the module-name token / the `use` keyword) start INCLUSIVE at `tokens[useEnd]` -> OOB. Found via MVP #11: `/usr/bin/cpan` aborted while inlining CPAN::FirstTime's dependency chain. Fix (`src/main.cpp`): clamp each of the four backward scans' start to `tokens.size()-1` (a no-op in the normal `useEnd < size` case). The bounds-complement of D170 (which stopped the MAIN script's scan at the EOF sentinel; the inlined-module stream has none). Tests: `tests/d364_unterminated_use_in_module_crash.sh` (self-verifying, D170/D128 precedent — a crash isn't expressible as a byte-for-byte stdout diff; also re-runs the D170 cases as a regression). `make test-all` + `make test-opt2` 1067/1067. NOTE: cpan still does not compile — after the crash fix it now fails gracefully with a parse error at `CPAN/Distribution.pm:1435` (a separate defect); perlc also mis-lexes `CPAN::FirstTime.pm` (one giant STRING token swallowing the `sub unrangify`/`display_some` code), a separate lexer defect. The next item. |
| D363 | **FIXED 2026-12-30** | A module's computed `@EXPORT = (@a, @b, ...)` (an array combination, not a plain `qw(...)`) was not imported: `scanExports` collected the array's *name* (`export_vars`) as an export name instead of resolving the array, so `use Autom4te::General` left `shell_quote`/`getopt`/... undefined (`Undefined subroutine &main::shell_quote`, autoscan line 654). The MVP #11 autoscan/ifnames blocker right after D362. Fix (`src/main.cpp`): a `scanExports` pre-pass captures `my/our @arrayname = qw(...)` into `arrDefs`, and `extractQw`'s list arm resolves a `@arrayname` ref to that array's qw contents (a defaulted param leaves the other caller unchanged). autoscan + ifnames survey cases now pass end-to-end. Tests: `tests/d363_computed_export_{smoke,deep}.pl` + `tests/lib/D363/Mod.pm`, `Mod2.pm`. `make test-all` + `make test-opt2` 1067/1067. Limitation: only a direct `qw(...)` RHS array is captured; an `@EXPORT` assembled from other forms stays unresolved (as before). |
| D362 | **FIXED 2026-12-30** | `SUPER::method` from a Perl subclass of a NATIVE class died `Can't locate SUPER method` — the native methods (IO::File/IO::Handle etc.) are dispatched by the direct-call block (`perl_dispatch_method` runs `perl_io_method`/`perl_digest_method`/`perl_wave45_method` first) but are NOT in the method table `perl_dispatch_method_super` searches, so a Perl subclass of a native class (`Autom4te::XFile`, `@ISA = qw(Exporter IO::File)`) died on `SUPER::new` (MVP #11 autoscan/ifnames — the blocker right after D361). Fix (`src/runtime.c`, `perl_dispatch_method_super`): on a method-table miss (after the Mojo::Base case) fall through to the same native blocks. A CLASS method (obj is the invocant class-name string) presents each @ISA parent to `perl_io_method` in turn (non-IO parent -> NULL, the IO parent runs its ctor); an INSTANCE method is handed straight to the native blocks. Real perl blesses `SUPER::new` into the invocant, not the native parent it was built under, so a `new` result is re-blessed into `obj->sval`. autoscan/ifnames now clear `SUPER::new`. Tests: `tests/d362_super_native_io_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1065/1065. NOTE: a subclass's INSTANCE-method overrides are still served by the native dispatch for a PERL_FILEHANDLE object (pre-existing), and autoscan now dies on the next separate gap — `Autom4te::General`'s computed `@EXPORT = (@export_vars, @export_subs, @export_forward_subs)` is not imported (`Undefined subroutine &main::shell_quote`); the next item. |
| D361 | **FIXED 2026-12-30** | A parenless bareword call carrying a hash-deref argument — `NAME %{$ref}, %opts` — is mis-lexed: the `%` of `%{` lexes as a **modulus operator** instead of a hash sigil, so the call is never built and the bareword auto-quotes. (MVP #11 autoscan/ifnames — the concrete divergence found after D358/D359/D360 took those from compile-fail to compile+run; this is the remaining runtime DIFF.) Minimal repro (`sub f (\%) {...}` then `f %{$hr}`): perl flattens and prints the arg count; perlc dies `Argument "f" isn't numeric in modulus (%)` + `Reference found where even-sized list expected` (fatal under `use warnings FATAL`). Also breaks with a space, `f %{ $hr }`. Real shape: `/usr/share/autoconf/Autom4te/Channels.pm:721` `_merge_options %{$channels{$name}}, %opts;` against `sub _merge_options (\%%)` (line 326). **Root cause** (`src/lexer.cpp:1380-1433`, the `%` HASH-vs-PERCENT decision): the D321 rule (1404-1419) — when `%` follows a STANDALONE bareword IDENT — returns HASH only if the char after `%` (spaces skipped) is identifier-start; `{`/`$` (deref starters) fall through to `afterValue=true` → `TK::PERCENT`. Parenthesized `f(%{...})` is unaffected (LPAREN → `default: return false` → HASH), and a real `$x % $y` modulus stays correct (the left SCALAR/ARRAY-sigil check at 1400-1403). `f %$hr` is the same class. **Fix:** in that arm, `%` followed by `{` (spaces skipped) now returns HASH — `{` can never be a modulo operand, so `f %{...}` is unambiguously a hash-deref call argument. Parenthesized `f(%{...})` was already unaffected (LPAREN → `default: return false` → HASH), and a real `$x % $y` modulus stays correct (the left SCALAR/ARRAY-sigil check). `%$` (`f %$hr`) is the same class but deliberately NOT fixed: `$v` is a valid modulo operand, so routing `%$` to HASH would regress `CONST % $v` (verified `PI % $x` still works) — a lexer cannot tell a sub name from a `use constant` bareword. autoscan/ifnames now clear this and die on a separate, deeper bug (`Autom4te::XFile` `SUPER::new` — perlc's native IO::File/IO::Handle methods are handled by the direct-call dispatch block but are not registered in the method table that SUPER resolution searches; the next item). Tests: `tests/d361_percent_deref_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1063/1063. |
| D360 | **FIXED 2026-12-29** | `parseErrPrefix` out-of-bounds abort (MVP #11 autoscan/ifnames chase). `parseErrPrefix` indexed `toks_[pos_]` with no bounds check; a parse error reported at the very end of the token stream (`pos_ == size`) hit `std::vector::operator[]`'s assert and aborted perlc. Reached while compiling the autoconf modules once D358 resolved their `@INC` — and it MASKED the real error behind a crash. Fix: bounds-check exactly like `cur()` (`pos_ < size ? toks_[pos_] : toks_.back()`). Result: the autoscan/ifnames compile went from a hard crash to a real (later, runtime) DIFF. |
| D359 | **FIXED 2026-12-29** | A `%` in a sub **prototype** was swallowed by the D299h `$%` format-variable fusion (MVP #11 autoscan/ifnames). `sub f ($$%)` / `($%)`: the lexer fused `$%` into ONE SCALAR token (the `$%` format variable), so `parsePrototype` saw SCALAR not HASH and the prototype lost its hash param → a false "Too many arguments" at the call (Autom4te/Channels.pm `_format_message ($$%)`). `($$@)` array prototypes were unaffected, which is what pinned it to `%`. Fix: the `$X` (`$~ $^ $% $= $- $:`) special-variable fusion no longer fires when the `$` is a bare sigil in a sigil/prototype list — i.e. the token before it is `(`, another sigil, `,`/`;` (prototype separator), or `\`. `($%)` / `($$%)` now lex as SCALAR/SCALAR/HASH. |
| D358 | **FIXED 2026-12-29** | `BEGIN`-block `@INC` dir given as an env-or-literal expression (MVP #11 autoscan/ifnames). D310 only resolved a LITERAL `BEGIN { unshift @INC, 'dir' }`; autoscan/ifnames compute it — `my $pkgdatadir = $ENV{'autom4te_perllibdir'} \|\| '/usr/share/autoconf'; unshift @INC, $pkgdatadir;` — so the dir was never added and they died "Can't locate Autom4te/...". Fix: the BEGIN scan now tracks `my $var = <dir-expr>` in the block and evaluates `<dir-expr>` = a literal, or `$ENV{'X'} \|\| 'literal'` / `$ENV{'X'} // 'literal'` (read via plain `getenv()` — no runtime primitives, so no runtime-state risk), resolving a later `unshift @INC, $var`. autoscan/ifnames now find Autom4te. |
| D357 | **FIXED 2026-12-29** | `${hash{key}}` / `${array[idx]}` string interpolation was mis-compiled — linux-version's `eval("$sign ${op_map{$op}} 0")` hit "Undefined subroutine &main::op_map" + "Odd number of elements in anonymous hash". Root cause: parseStringInterp's `${...}` arm treats non-bare-name content as a `${EXPR}` to evaluate-and-scalar-deref (D333), so `op_map{$op}` was evaluated as the call `op_map({$op})` (a sub + a 1-element anon hash). Real perl interpolates `${name{key}}` / `${name[idx]}` as the element's VALUE (`$name{key}` / `$name[idx]`). Fix: a `subscriptedElem` check (an identifier, optionally `::`-qualified, immediately followed by `{`/`[`) routes to re-parsing `"$"+t` so the token parser builds the same HashElem/ArrayElem it builds for the code spelling; the `${EXPR}` deref arm (`${$r}`, `${$_[0]}`) and the bare `${name}` arm are untouched. Found via MVP #11 linux-version. NOTE: linux_version_cmp/sort still DIFF after this — a SEPARATE bug: `DebianLinux::version_cmp` (imported fine via `use DebianLinux qw(version_cmp)`) returns undef in perlc vs 1 in perl; it uses `version_split`'s `return $v =~ /.../g` list-context regex plus an infinite `for(my $i=0;;$i++)`. Tests: `tests/d357_strinterp_subscript_{smoke,deep}.pl`. `make test-all` + `make test-opt2` 1057/1057. |
| D356 | **FIXED 2026-12-29** | `POSIX::getcwd` was unimplemented — "Undefined subroutine &POSIX::getcwd called" (MVP #11 realworld survey: helpztags). perlc had POSIX floor/ceil/fmod/strftime/errno/sys_wait_h but not getcwd. Fix: `perl_posix_getcwd` (runtime.c — `getcwd(NULL,0)` growable buffer; returns the cwd string, or undef on failure — it does NOT die, unlike Cwd::getcwd) + runtime.h decl + an emitCall dispatch for the **qualified** `POSIX::getcwd` only (bare `getcwd` stays routed to Cwd's `perl_getcwd`, because POSIX::getcwd returns undef on failure where Cwd dies, so they must not share an arm) + the `RT()` registration. First item of the category-A (native-module-gap) sweep of MVP #11. Verified: helpztags survey case now passes; `make test-all` + `make test-opt2` 1055/1055. Tests: `tests/d356_posix_getcwd_{smoke,deep}.pl`. |
| D355 | **FIXED 2026-12-28** | `socketpair` was unimplemented — `use Socket; socketpair($a,$b,AF_UNIX,SOCK_STREAM,0)` died "Undefined subroutine &main::socketpair". perlc had socket/bind/listen/accept/connect/send/recv/shutdown as emitCall name-dispatch builtins but no socketpair. Fix: new `perl_socketpair_fh` (socketpair(2) + fdopen both ends + unbuffered + `pv_attach_fh` attaches each end in place — the same mechanism socket()/pipe() use, D330 `fhLValue` resolving the handle args) + an `if (n.name == "socketpair")` emitCall case. Works with or without `use Socket`. Verified byte-identical vs perl 5.44: creation+tie, syswrite/sysread round-trip, bidirectional, SOCK_DGRAM, bad-domain→undef, multiple transfers, 1024-byte partial-read accumulation, two independent pairs, handle lifetime across a sub return, bare call. Tests: `tests/d355_socketpair_{smoke,deep}.pl` (pass under the bubblewrap sandbox — anonymous AF_UNIX pairs need no ports/filesystem). NOTE: tests use syswrite/sysread; perl's `print $fh` to a socket BUFFERS and would deadlock a print-then-read test. See `docs/mojolicious_app_handoff.md` §12.13. |
| D349 | **DEFERRED — IMPORTANT** (2026-12-28) | Block-scope match-variable restore. perl saves/restores the match state (captures `$1`..`$n`, `$&`, the `%+` hash, the pre/post-match strings) at EVERY block-scope exit (bare/`if`/`while`/`foreach`/`do`/nested); perlc (D348) only at sub/eval boundaries, so a match inside a block body LEAKS past it where perl restores the outer state. Confirmed real against perl 5.44 (oracle probes, incl. the rule that `last`/`next` in a nested block restore to the innermost enclosing LOOP-BODY depth). Deferred by decision 2026-12-28: invasive (two code paths — `emitStmtInner` + `emitExpr` — ~10 emission sites, special If paths, expression-context `last`/`next`/`redo`) AND a perf-design sub-problem (per-block deep-clone `perl_match_save` would regress loops in match-reading programs; the codebase's own bare-block vectorizer warning applies). Full research, scope map, design sketch, perf mitigations, test plan, and EMBEDDED probes: `docs/d349_block_scope_match_design.md`. |
| binary_trees flake | **RESOLVED 2026-12-28 (safe locked test variant) — not a perlc bug; runtime atomic-RMW still DEFERRED** | RESOLUTION: the gated `tests/binary_trees.pl` is now a safe (locked) variant — `lock(@tasks)` around the `shift @tasks, shift @tasks` work-pair grab and `lock(@checks)` around the `$checks[$depth] += $check` accumulate — so both shared ops are atomic and the output is deterministic (byte-identical perl vs perlc, md5 `df19bae1...`, over 15 standalone + 10 runs under 24-way CPU load); passes `./tests/harness.sh tests/binary_trees.pl`. The two locks are taken in disjoint scopes (never held at once), so no deadlock. The racy original is preserved in git history; do NOT re-add it as a second `tests/*.pl` (the harness globs every `tests/*.pl`, harness.sh `find -maxdepth 1 -name '*.pl'`, so it would be gated and re-flake). A `#pragma atomic`-style auto-lock directive was considered and declined (perlc-only extension + hard "which containers to lock" detection; the safe test variant removes the need). The diagnosis below is retained for the record. — Original diagnosis: `tests/binary_trees.pl` used to flake ~50% of parallel-pool `make test-all`/`test-opt2` runs (passed standalone). NOT float rounding (the old CLAUDE.md/environment.md note was wrong — there are no floats in the check). Root cause: the benchmark accumulates with `$checks[$depth] += $check` and grabs work with `shift @tasks, shift @tasks`, both non-atomic on `: shared` data from ~63 threads. A compound `+=` on a shared array is NOT atomic — **in real perl either** (perl's threads::shared locks individual reads/writes, not the RMW; its own docs say wrap it in an explicit `lock`). Micro-test (8 threads × `$acc[0] += 1` × 3000, expected 24000, pre-initialised element to isolate the pure RMW race): real perl ~8000 (loses ~2/3), perlc ~10000 (loses ~half) — perlc matches perl. The `shift, shift` pair is also two atomic shifts not atomic *as a pair*, which explains check values sometimes HIGHER than perl's (lost updates can only lower). perl's stable output is scheduling luck (coarse tasks make the `+=` rare; perl's scheduler dodges the race) that perlc's different thread timing does not share under harness load. Not a perlc threads::shared regression. The deferred proposal to make perlc's shared RMW + shift-pair atomic (large, risky core-mechanism change: no reusable runtime arithmetic — `+=` is inlined in codegen, would need C reimplementation incl. D103 BigInt overflow promotion, or a recursive mutex held across the RMW) is recorded with full findings in `docs/shared_rmw_atomicity_design.md`. Historical corroboration: a D297 gate run failed binary_trees on PERL's side (perl lost an update, 1798/2413 vs 1984/2032; perlc exact) — see the D297 note above. |
| D306 | **FIXED 2026-12-05** | `return %h` in list context, package-qualified list calls, list results spread in list assignments (the corelist and pod2html aborts). See "D306-D310" above. |
| D307 | **FIXED 2026-12-05** | Subs installed by a glob assignment in BEGIN are known subs; empty prototype takes no arguments. See "D306-D310" above. |
| D308 | **FIXED 2026-12-05** | Unrecognized punctuation escapes drop the backslash; `/x` comments are not interpolated. See "D306-D310" above. |
| D309 | **FIXED 2026-12-05** | Getopt::Long: qw spec lists, `:config` import, optional values, duplicate-spec warning, `--noX`. See "D306-D310" above. |
| D310 | **FIXED 2026-12-05** | `BEGIN { unshift @INC, DIR }`; `exec`/`system { PROG } LIST`. See "D306-D310" above. |
| D305 | **FIXED 2026-12-05** | File::Basename suffixes: `fileparse` matches them as patterns (and `qr//`), every suffix is tried, array arguments spread, `basename` edge cases. See "D305" above. |
| D301 | **FIXED 2026-12-05** | Native module functions as code values (`\&POSIX::floor`, `P->can('max')`), `return NATIVE(...)` in list context, `strftime($f, gmtime($t))`, `UNIVERSAL::can`. See "D301" above. |
| D302 | **FIXED 2026-12-05** | `\&name->(...)` precedence, and file-scope `@_` passing `(0)`. See "D302-D304" above. |
| D303 | **FIXED 2026-12-05** | Regex cache key overflow and long-pattern collisions. See "D302-D304" above. |
| D304 | **FIXED 2026-12-05** | `split /$pat/` not interpolating; split's implicit LIMIT in list assignment; `undef` in `my (...)`. See "D302-D304" above. |
| D300 | **FIXED 2026-12-05** | `defined &Pkg::name` for a name imported into Pkg, native module subs, `exists &NAME`, and `defined &{EXPR}` calling the sub. See "D300" above. |
| D311 | **FIXED 2026-12-21** | `each %{...}` returned from a sub lost its iterator when an earlier scalar-context call freed an anon hash whose address a later named hash reused (`perl_each_hash` keyed the per-hash iterator table by raw pointer). See "D311" above. |
| D211 | **FIXED 2026-11-08** | **Sub-inlining scoping bug: an inlined user-sub param of a name shared with an enclosing scope leaked the CALLER's slot.** The module-inlining feature (D-cs that added real `.pm` inlining) compiles an inlined sub's body inline, binding each param to a boxed ptr slot. The i64/float *fast* read paths (`emitExprI64` `case NK::ScalarVar`, `emitExprF64` `case NK::ScalarVar`, and the boxed `emitExpr` arm) resolve a scalar *by bare name* via `intScopes_`/`floatScopes_` — an inlined param has no alloca in those maps, so a read silently fell through to an ENCLOSING scope's same-named var. Repro `tests/t_composemod_probe.pl`: `use lib 'tests/lib'; use ComposeMod qw(process); use Helper qw(halver)` where `ComposeMod::process` (inlined) also declares `my ($v)` — `process(20)` printed `40` (leaked `halver`'s own `/2` into `process`'s `*2`) instead of `20`; `direct halver(20)=10` was fine. **Root cause, two-fold:** (1) the fast paths had no awareness that a name is currently an inlined param at all; (2) a naive "drop the param name from the fast-path map on exit" fix was WRONG for nesting: if a DEEPER inlined body shares the param name with a shallower one, popping it on the inner body's exit erases the shallower body's shadow. **Fix — depth counter, not a set:** `CodeGen::inlinedParams_` is `unordered_map<std::string,int>` (`name→open-depth`), incremented/decremented around `tryEmitInline`'s body emission; a read is a shadow iff `inlinedParamDepth_(nm) > 0`. But a body's *own* genuine read of its param (e.g. a FLOAT_PAIR param of the `cplx(float,float)` complex literal) also sees `depth>0` and must NOT be blocked — so `tryEmitInline` sets `inlinedOuterDepth_ = floatScopes_.size()-1` (the floor of THIS body's own scopes) and `inlinedParamOwnSlot_(nm)` returns true iff the name still resolves in `floatScopes_`/`intScopes_` at index ≥ the floor. The guard is therefore **`inlinedParamDepth_(nm) > 0 && !inlinedParamOwnSlot_(nm)`**: block only the *leak*, keep the *own* read. **Regression caught on the way:** an early over-aggressive version did `if (inlinedParamDepth_(nm) > 0) return nullptr;` unconditionally, which nulled `emitExprF64`/`emitExprI64` for the `cplx(re,im)` FLOAT_PAIR path (`emitPackedPairComponents` → `perl_alloc_float_pair`), producing `LLVM verify error: perl_alloc_float_pair(<null operand!>, <null operand!>)` on `tests/mbs.pl` and `tests/cplx_row_deep.pl`. Same bug would strand `fastBB` in `emitF64BinOpWithBigIntGuard` (block created with no terminator); `emitI64OverflowCheckedBinOp` checks null before making blocks so it was safe there. **Final verified:** `tests/mbs.pl` + `tests/cplx_row_deep.pl` compile cleanly (exit 0) and run byte-identical vs perl; `mbs.pl` MATCHES. **Out of scope:** the real `.pm` module inlining itself (that's a separate corpus feature, gated by `tests/realworld`); this closes only the *lexical shadowing during inline-body emission*. **Tests:** `tests/t_lexical_collision.pl` (`doubler(halver($v))` = `20`, the same-name-in-same-scope case), `tests/t_composemod_probe.pl` (cross-module `process(20)=20`, `halver(20)=10`), and the six `tests/t_*_smoke.pl` module probes — all byte-identical vs perl. Serial harness 635/635 PASS, 0 FAIL. |
| D197 | **FIXED 2026-11-06** | `defined($param)` lies for missing `@_` args when the param gets INT-promoted by Stage 25's ladder: `sub m2 { my ($y) = @_; return defined($y) ? "D" : "U"; }  print m2();` — perl: `U`, perlc: `D`. Root cause, two layers: (1) the ladder's body-use gate (`floatSafe`, the only definedness-adjacent row it had) **never walked the ternary condition at all** — the `? :` node stores its condition in `n->cond` and `floatSafe`'s BinOp case walked only left/right, so a definedness check inside a ternary was invisible; (2) even when reached, the gate had no definedness row: the promoted alloca's undef sentinel numerifies to 0 and the boxed INT is always defined. Fixes: (a) `floatSafe` now walks `n->cond` and returns **false** for a `defined($param)` read (matching sigil-flexibly — the unpack bind's LHS names arrive bare while body scalar reads carry the sigil, so `nm` is e.g. `y` while the operand is `$y`); (b) Stage 37's whole-program pre-pass additionally refuses any proven param whose body observes `defined()` on it before committing to the atArgInt sets (`definedObservesName`). Promotion is preserved for params that never observe definedness (arith-only bodies promote exactly as before). Splice/each adjacency stays scoped out (a separate real-script shape, tracked for the follow-up class). Found by `tests/atarg_int_unbox_*` while landing the perf items. Tests: `tests/d197_defined_promo_{smoke,deep}.pl` (ternary/if/chain/loop/closure observers, the proven path, and the promotion-preserved counterparts) — byte-identical with and without `PERLC_OPT_DISABLE=st37,st40`. |
| D198 | **FIXED 2026-11-06** (defect re-surfaced as ternary context propagation) | The row as filed ("`wantarray()` inside a de-boxed prologue reads a stale/genuine-LIST context", repro `sub cq {...} print cq(1)`) did not reproduce: (1) real perl prints `want-list` for `print cq(1)` (print args are list context), matching perlc; (2) a 28-position probe battery of wantarray()-reading subs called from every context shape (list-assign/unpack/print/args/void/grep/map/comparator/…) is **byte-identical perlc vs perl** — no stale-stack read reproduces today. Re-deriving the family empirically found the REAL defect hiding under the same repro: **the conditional operator's branch context**. Real Perl propagates the ternary's OWN immediate context to whichever branch runs; perlc's branches were evaluated through a wantarray-*stack* consult (`perl_array_to_list_return` / `perl_current_wantarray_ctx`) that reports the enclosing sub's CALL context — which disagrees with the local context in both directions: a list-context ternary inside a scalar-called sub collapsed its branch (`my @r = $x ? (1,2) : (3)` → `(2)`; `my ($c,$d) = cond ? (1,2) : (3,4)` → `2/undef`; `printf "%d %d", cond ? (1,2) : (3,4)` → `2 0`; `join(",", …)` → `2`; and the same shapes at print/sprintf/map-body positions), and a scalar-position ternary inside a list-called sub expanded (`my $v = 1 ? (1,2) : (3)` inside a list-called sub → `@o=(1,2)` instead of `(2)`). The D198-row repro's historical confusion came from the contents bug, not wantarray. **Fix (context flows through `?:` like real Perl):** (a) `emitArrayPtr` gains a `BinOp "?:` case — list-position ternaries collect the chosen branch *syntactically* into a fresh PerlArray (`collectTernListBranch` helper: `emitArrayPtr`-first per branch, scalar branches become their 1-element list via `perl_array_push_list_or_scalar` — the ArrayLit fallback convention; extend/push both clone, so the `av = rhsArr` non-borrowed backing path can never alias a source var); the branch is emitted under `callCtx_ = 1` so calls in the taken branch see list context; (b) `emitExpr`'s ternary now evaluates branches with plain `emitExpr` (scalar rules — last element for ArrayLit comma-chains, count for map/grep, undef for sort, exactly as the same expression written without the ternary) and keeps the old wantarray-stack consult ONLY in the D87 `return EXPR` mode (`callCtx_ == -1`), where the branch context genuinely IS the sub's runtime call context — `return cond ? (1,2) : (3)` keeps its caller-context semantics in both call contexts; (c) `isExplicitListKind` covers `?:` so the print/say/sprintf arg loops expand it; (d) printf's arg loop expands list-shaped args like print's (mirrors the D145 per-arg loop); (e) MethodCall's arg loop expands a ternary arg like sub-call's `flattenArgInto` (method args are list context too). All other positions (plain `@arr = tern`, `my (%h) = tern`, list-unpack, ArrayLit elements, `join`, CallCodeRef args, map/grep bodies) self-heal through the existing emitArrayPtr-first per-arg/per-element paths. The D95 `(f()) x N` string-repetition recognition is unaffected (parse-level, AST-unchanged). Tests: `tests/d198_ternary_ctx_{smoke,deep}.pl` — both arms of every consuming position, alias independence (fresh-array collect), one-branch-only side effects, branch wantarray in both directions, nested ternaries, list-unpack, printf/sprintf/join/call-args, map-body ternary, and the return-ternary caller-context cases — byte-identical vs real perl. |
| D204 | **FIXED 2026-11-06** | **`$0` printed empty (undef) instead of the script path.** Found by the D199-tail deep test (`$@ eq "Illegal division by zero at $0 line N."`): real perl prints the script path for `$0`; perlc printed `""` in every read form (plain, interpolated, var-copied). **Two stacked causes, both fixed:** (1) plain `$0` reads fell through `case NK::ScalarVar`'s special-name dispatch to `lookupVar("0")`, but the slot init() registers under `"0"` lives in the init function's scope map, dropped by popScope before main()'s body is emitted — so all reads were an undeclared var (undef); fixed by adding `"0"` to the special-read dispatch (`perl_get_dollar0`) next to `!`, `+`, `ARGV` etc. (2) the runtime seed `perl_init_argv` used the *compiled binary's* argv[0], not the script path — byte-divergent from perl for every script printing `$0`; fixed by the new `perl_set_dollar0(path)` called from the driver init with `sourceFile_` (argv[0] remains the fallback), and the init-time storage moved from an alloca **inside init()'s dying stack frame** (dangling by first read — @ARGV in the same function already used a module GlobalVariable correctly) to a module-level `g.pv.dollar0` global. `print "$0"` now matches real perl byte-for-byte under both runners. Found-by/covered-by `tests/d199_boxed_div_deep.pl`. |
| D205 | **FIXED 2026-11-06 (exposed by Stage-45's cert instrumentation)** | **`tryEmitPackedPairAssign` wrote PAIR-INDEXED addresses for flat-scalar index forms — overrun/corruption on the interleaved 2N-element row model.** `$row->[expr] = <pair-slot var>` unconditionally fired the packed-pair store (`tryStoreCplxPair` writes `data[2*idx], data[2*idx+1]` — "row [idx] = a 2-element value", the D89 pair-row-list model), but kernel bodies write the SAME pair-slot variables to their *own row's element halves*: `my $zp_re = $zp->[$i*2]; … $z->[$i*2] = $zp_re;` stores scalar `data[2i]` — the pair-store landed at `data[4i]` (wrong elements; out of bounds for [2i+1] on rows whose backing has exactly 2N doubles). **Masked** whenever the loop was FK-certified (Stage 43's if-conversion rewrites the selects with fkIndexForm raw stores) and **corrupting** whenever the same shape ran the general path (rows D105-promoted out of certification — mbs-like kernels with copy/alias phases, or an inner `for` in the body). Found by the Stage-45 probe battery: `my @last = ($zp->[26009])` read back `ARRAY(0x…)`, `0 + $zp->[26009]` = 0, `perl_array_set` printed a tag-13 PV landing at element 26009 after 26010 tag-2 stores. **Fix:** `tryEmitPackedPairAssign` refuses any store whose index tree is a BinOp (`*`/`+`) — the flat-scalar row idiom — leaving the plain-index pair-list store (`$pairs->[$i] = pair`) untouched; the generic element-store path (`perl_array_set_row` → `data[idx] = numified`) is the correct meaning for kernel-shaped stores. The D89 pair-list idiom with deliberately pair-form indexes is not representable through this fast path in either direction (documented in the code); verified: the mbs kernels (both FK and general paths), the copy-loop probe (`element copy z→zp` byte-identical at odd and even N now), and the full gate. |
| D206 | **FIXED 2026-11-06** | **`fkNoRowTouch` (the FK flat-kernel body purity walk) did not look through single-element paren groups** — since E1 the parser keeps `(expr)` as a 1-element `NK::ArrayLit`, and every unboxed f64 *emission* path looks through those in value positions (E1's convention), but the static walk refused them (`default: return false`) — so any kernel body containing a paren-grouped sub-expression (`my $t3 = ($t2 + $z_re)*($t2 - $z_im)*0.5;`) silently kicked the entire loop off the flat path to the general boxed body (mbs-like computed kernels with intermediate paren expressions were all ineligible; bench kernels without parens, e.g. mbs's own `zp .= z*z+c`, were unaffected). Fixed by mirroring E1: `ArrayLit` with exactly one argument recurses into it; anything else still refuses. Verified: paren-heavy kernel bodies now FK-certify + dispatch (probe traces), byte-identical output vs perl, no change for paren-free bodies, plus the full gate. |
| D207b | **FIXED 2026-11-07 (worker-body parity — the 2× codegen penalty closed)** | Root cause of worker chunks running ≈19 ns/element vs ≈9 ns for the identical inline flat body: `case NK::Block:` in `emitStmt` wrapped EVERY bare `{}` block in an unconditional `perl_local_save_depth` + `perl_local_restore_to` pair — emitBlock() below it already saves/restores exactly when the block contains a local/lock statement, so the outer pair was redundant for blocks without local state but paid an inlined TLS read plus a restore CALL per iteration for every loop body `{}` (and every if/else block inside counted loops, and the Stage-45 worker bodies). The call boundary also stopped LLVM's loop vectorizer from treating the enclosing counted loop as closed (fkpar_1's compute loop stayed fully scalar `vmulsd`; fkpar_2 lost its vector tail). Fix: gate the outer pair on `hasLocalStmt(n)` — the same predicate the sub-level gate (perf item 4) uses — and extend `hasLocalStmt` to include `NK::LockStmt`, since `perl_lock_shared` pushes its auto-unlock entry onto the SAME local/lock stack (lock-only scopes previously skipped the save entirely; now correct). Measured (pcflops, 10×2 kernels of 300000 elements, -O2): par 0.04 s → **0.013 s (≈3× end-to-end)**, seq 0.05 s → 0.020 s (the inline FK bodies carry if/else blocks too — both paths were paying it); mbs640 unchanged (0.22 s — its kernels have no bare blocks); `bench/regress.sh` PASS (nb −7.1% — faster). Worker loop asm: restore call gone, vector tail present. |
| D210 | **FIXED 2026-11-07** | **`\my %hash` / `\my @arr` gave a stray `SCALAR` ref instead of a real hashref/arrayref.** Real Perl: `\my %opt` is a reference to the *fresh, empty hash* declared by the inline `my` — so `GetOptions(\my %opt, ...)` hands a genuine container that a sub can populate, and `$h->{k} = v` through the ref works. perlc's `\my %opt` printed `count=SCALAR(0x...)`: `CodeGen::emitExpr`'s `NK::RefScalar` case did `perl_ref_scalar(emitExpr(*n.left))` for *every* ref, and `My`'s own `emitExpr` returned `perl_hash_size` (the empty hash's element count = 0) for the `%`/`@` sigils — so `perl_ref_scalar` wrapped that number, giving `SCALAR(0x...)` where perl prints a `HASH(0x...)`, and passing a stray scalar where a sub expected a real hash. **Fix:** when the ref's operand is an `NK::My` with a `%` or `@` sigil, emit the declaration first (`emitStmt`) so the fresh empty container is created in the current scope, then return `perl_ref_hash`/`perl_ref_array` of it via `lookupHash`/`lookupArray` (`lookupHash` walks `hashScopes_` innermost-first and `declareHash` registers into `hashScopes_.back()`, so the container is findable after the declaration). `\my $scalar` keeps the old scalar-ref path. **Out of scope (documented, pre-existing, unrelated):** unpacking `my (%h) = @_` from `'a'=>1` pairs into `%h` from `@_` is a separate, nondeterministic sub-arg bug (reports `2` or `HASH(0x...)` nondeterministically) — deliberately avoided by these tests; and `\my $scalar` write-back (perl's `ref()` reports `REF`, perlc reports `SCALAR`) is a pre-existing scalar-path defect the roadmap's `GetOptions(\my %opt, ...)` idiom does not ask to close. **Tests:** `tests/d210_my_var_ref_{smoke,deep}.pl` — ref type via `ref()`, write-back through the ref, fresh-vs-fresh isolation, element access, and ArrayLit-bound refs; byte-identical vs perl (no addresses printed — the harness does NOT normalize `0x...`). Gate 629/629, 0 FAIL. |
| D209 | **FIXED 2026-11-07** | **`map +{ ... }` double-counted: the `+{...}` hashref disambiguator yielded key/value PAIRS instead of a single hashref.** Real Perl: `map +{ a => $_ }, @list` yields ONE hashref per element (N items), while a bare `{ k => v }` block yields PAIRS (2N). The leading `+` is Perl's "block is a hashref" disambiguator, telling the parser the block is a single scalar value, not a pairs-producing statement. **Root cause:** parseUnary's unary-plus is a no-op (`if (check(TK::PLUS)) { advance(); return parsePow(); }`), so `+{a=>$_}` parsed to a bare `AnonHash` with the `+` information gone; the map body path keyed only on `n.left->kind == AnonHash` and took the pairs arm (perl_hash_pairs_array → perl_array_extend), pushing 2 per element → 8 where perl gives 4. **Fix:** the map/grep expr-form (`else` branch) now detects a leading `+` before the opening brace (`check(TK::PLUS) && peek(1).kind == TK::LBRACE`), consumes the disambiguator, and stamps `n.ival = 1` on the map node; the codegen pairs arm (codegen.cpp) is guarded `n.left->kind == AnonHash && !n.ival`, so the `+{...}` form falls through to the single-scalar arm (emitArrayPtr returns null for AnonHash → emitExpr pushes one hashref). Note: Perl itself rejects the no-trailing-comma spellings `map { k => v } @list` and `map +{ k => v } @list` (bareword-`=>`/`+{` before a bareword-array needs the comma or parens); perlc is a little more lenient there (accepts the comma-less form) — a harmless divergence, not exercised by the gate. **Gates:** `tests/d209_map_hashref_disambig_{smoke,deep}.pl` (single vs pairs vs double-brace vs scalar-count, byte-identical vs perl). Suite 625/625. |
| D208 | **FIXED 2026-11-07 (write-back aliasing views for shared rows — deref-while-shared closed; `$_` aliasing for map/grep/any/all/none)** | Mutation-shaped derefs (`push @$row`, `@$row` views, shared-row OOB growth) on a row whose backing is refcount-shared forked in place: the mutation alias got a boxed array, the other aliases kept the FLAT backing — writes invisible across handles (perl's ref-alias contract broken). **Mechanism:** `FlatHeader` now carries a registry of every PerlValue object sharing the backing (each share/unshare site registers/unregisters — clone/assign/local-save/restore/closure-capture arms + the 6 row-creation origins; thread-local Sharer node freelist; `(tag,pval)` stamp check at flip so recycled PV addresses are never written). `perl_deref_array` on an EXCLUSIVE row keeps the legacy in-place fork byte-for-byte; a SHARED row (refcount > 1) triggers `flat_flip_all` — ONE canonical PerlArray boxed from the backing, then every registered sharer PV flipped in place to a REF_ARRAY referencing it, so all existing `tag==10` dispatches (elements, 2D set_row, FK certification's sequential fallback, to_string, storable) route to the real array by construction. No read-path changes, no FK emitter changes — certification soundness is unchanged (certified bodies never deref; the runtime prelude re-checks rows per dispatch). local() saves/fixes a pre-D207-era UAF (`local $r; $r = $other_row;` could free the saved row's backing — the saved copy now takes a REGISTERED share and restore transfers it back; restore also releases the during-scope value's share and re-registers the cell). Also fixed en route: `perl_clone`'s FLAT arm dropped `PV_FLAG_INT_ELEM2|PK_LAYOUT` on packed-row clones (mixed-bits rows lost odd-index IV-ness), and `perl_assign` carried neither bit (now `INT_MASK|PK_LAYOUT`). storable `dclone` of packed rows was made share-backing by D207 — real perl's dclone is INDEPENDENT: clones now get fresh backings (memo by source keeps intra-graph aliasing). map/grep/any/all/none `$_` borrows the input's own element cell (raw slot store, foreach's borrow contract) so `map { $_++ } @a` writes back, including short-circuit mutation counts. Deliberately NOT done (documented): aliased FLOAT_PAIR copies + empty-row copies still value-copy (mutating live pair sources in clone/assign arms broke mb/nbody — materialization is deferred); element-copy `$z = $row->[$i]; $z->[0] = 9` still doesn't write back (needs a row-element alias PV). **Gates:** `tests/d208_shared_row_coherence.pl` (shared OOB growth + gaps, write-back, push-through-alias, container+2D coherence, exclusive-OOB faithfulness, dclone independence, hash-cell push) and `tests/d208_map_grep_alias.pl` (map-back/grep-back/row write-back/any/all/none short-circuit counts). Suite 625/625. |
| D207 | **FIXED (2026-11-06 evening)** | **Refcounted FLAT backings: every FLAT row's double[] now lives behind an 8-byte `FlatHeader{refcount}` (`flat_data_alloc`/`flat_share`/`flat_release`, atomic), `pv->pval` still points at the data so every existing reader/GEP is unchanged. `perl_clone(FLAT)`, `perl_assign(FLAT)` and local-save snapshots SHARE the backing instead of memcpy-forking — the exact alias contract arrayrefs have, so D105's promote-inline lost its FLAT arm (rows stay tag-10 through reads ⇒ the FK flat certification finally passes on real programs). The packflat producer hook is default-ON (knob: `PERLC_OPT_DISABLE=packflat`; `PERLC_PACK_RET=1` tolerated as a no-op) and now hands out shared-backed FLAT rows in the 2N-scalar layout (no CPLX pair-view), with D154 half bits riding the row PV for IV-ness on element reads. Choke-point fixes that the sharing model required: (a) nested 2D scalar stores (`$a[i][j] = num`, `$h{k}[j] = num`) route FLAT rows through `perl_array_set_row` (in-place backing write) instead of the autoviv-boxers that forked shared views (d106 deep's write-visibility probes); (b) `st_enc` gained a FLAT case (REF-faithful REF+ARRAY encode, memo-shared by backing pointer, D154 half-aware element intness) so freeze/nfreeze works on packed rows; (c) `json_encode_value`/`dumper_value`/`mesh|zip` box FLAT rows explicitly where they used to lean on the promote. Gates: **621/621** byte-identical, `bench/regress.sh` PASS (fibn 8.0%, nb 0.0%, regex 4.8). **mbs640 -O2: 1.41 s → 0.22 s (≈6.4×)** with `fk.flatin.seq` actually executing (rows tag-10 len-1280 at the kernel), content byte-identical vs perl. pcA/pcflops/pcu promote-touching FK workloads: byte-identical, 20 parallel dispatches at 16 workers (par ≈1.2× end-to-end at these sizes — worker-body 2× codegen penalty eats most of the pool win; pool-level 9.3× stands). Known v1 limitation (documented, not gate-relevant): a shared FLAT row whose storage is converted to a boxed PerlArray view by a NON-scalar-store path (`@$row` list views, non-numeric 2D stores, `@{$row}`-mutations) diverges from aliases still on the backing — the deref/autoviv conversion sites remain the choke points to close if a gate ever hits it. **CLOSED by D208 (2026-11-07)** — the flip-registry makes all those conversions converge. |
| D203 | **FIXED 2026-11-07 (stringify + F64-coercion arm)** | A packed row (FLAT/FLOAT_PAIR) used as a LIST ELEMENT stringified as its packed contents instead of the ref form — `my @b = ([9,10,11]); print "@b"` printed `9 10 11` where perl prints `ARRAY(0x…)`, and the same collapse hit `$z[0]` in concat/interp for `[9,9]` (FLOAT_PAIR) and ternary contexts (`my @z3 = 1 ? [9,9] : (3)`). Root cause: `perl_to_string`'s FLAT/FLOAT_PAIR cases formatted the element list; both to_string variants now stringify packed rows as the ref form (`ARRAY(0x…)` — alias-shared rows print the shared backing address, matching perl's one-array-one-address), exactly like REF_ARRAY/CPLX_ROW did. En route, the deep gate exposed a second arm of the same class: file-scope scalars were optimistically eligible for the F64 fallback (`canEmitF64`/`emitExprF64` treat any file-scope scalar as numeric), so `$arr->[1] = mkrow()` coerced the row PV to a boxed garbage float (`perl_to_float` over the pval union) instead of storing the ref — fixed with `fileScalarRowish_` tracking (file-scope `my` inits assigned from sub calls / ref-anon-array / deref shapes are excluded from both readers, mirroring D97's blessed-name tracking). Element views (`@{[...]}` flatten, `$b[0][2]` reads, list-assign identity, alias-write coherence — `@g = @e; $g[0][0] = 77` visible at `$e[0][0]`) are unchanged and gated. **New gates:** `tests/d203_packed_list_position_{smoke,deep}.pl` (addresses never printed — class-prefix forms only; deep covers freeze/thaw with alias-sharing, dclone of rows, dumper/json encode of aliased rows without fork-converts, and faithful OOB growth of exclusively-owned rows with undef gaps). Remaining D203-family surfaces narrowed to: `\$z[0]` raw-address equality with perl (never byte-comparable by design), and non-numeric literal elements in nested list positions (already correct for literals; re-verify if any gate trips). |
| D200 | **FIXED 2026-11-05** | **D186-class: canEmitF64's file-scope-global fallback read a STALE same-named file var when a nearer (function/block-local) lexical shadowed it.** Repro: `my $i = 0; for (my $i = 0; $i < 2; $i++) { print "i=$i\n"; }` — perl: `i=0,i=1`; perlc: `i=2,i=3,…` unbounded (71M+ lines before the watchdog). Root cause: for a ScalarVar outside a float-pool (int-promoted or PV lexical), `canEmitF64`/`emitExprF64` fell back to `fileScalarGlobals_` BY BARE NAME while an inner lexical of the same name was live — the fallback only checked large-int/blessed/special-var guards, never shadowing. Exposed 2026-11-05 when Stage 39's raw-FCmp compare fast path (a *new* consumer of canEmitF64 verdicts) ran the loop condition through it; the arithmetic fast paths had the same latent exposure. Fix: both `canEmitF64` and `emitExprF64`'s ScalarVar cases now refuse the file-global fallback whenever ANY scope deeper than `fileScopeDepth_` (scopes_ or intScopes_) declares the bare name; the file scope itself (same storage the fallback reads) is still allowed. MUST stay mirrored between the two functions (see D201). Verified against real Perl for: the exact loop repro (2 iterations), nested-block shadowing of float/int vars, unshadowed file-global float reads/compares unaffected (`tests/d96_flat_row_op_assign.pl` = nbody-shaped flat-row math still fully inline), and the full gate. Found by `tests/loop_var_shadow_{smoke,deep}.pl` (existing regression tests) during the Stage-39 landing; the landing made them fail for the first time, which is exactly what they existed to catch. |
| D201 | **FIXED defensively 2026-11-05 (structural hazard closed)** | **canEmitF64/emitExprF64 verdict mismatch = instant compiler SIGSEGV** (CreateStore(Value* null) inside `emitArrayPtr`'s float-literal/AnonArray builder, `src/codegen.cpp`): the flat-array builder loops `for (e : args) if (!canEmitF64(e)) allFloat=false;` and then unconditionally `emitExprF64(e)` per child — ANY divergence between the verdict function and the emitter crashed the compiler (a null Value* store). Was reached exactly this way mid-landing on 2026-11-05 when only one of the two D186 shadow fixes was applied — `$solar_mass` (a file global) verdict TRUE + emit nullptr → segfault inside `CodeGen::emitExpr`. **Fix:** the flat-array builder now collects all f64 values first and bails to the generic boxed path if any `emitExprF64` returns null (before anything was built) — the verdict loop decides fast, the builder decides sound; a future verdict/emitter divergence can no longer segfault, only lose the flat form locally. All comment blocks in both functions reference the mirroring requirement. Found by `tests/d96_flat_row_op_assign.pl` (nbody-shaped, crashes at compile). |
| D202 | **FIXED 2026-11-05** | **LTO-linked binaries silently lost the baked `PERLC_SELF_PATH` (D24 do-FILE self-reinvocation degraded).** The `-flto` link path compiled the three runtime sources once into cached bitcode WITHOUT the `-DPERLC_SELF_PATH=...` define — the define sat on the *link* command line, and a preprocessor define never reaches pre-compiled bitcode/IR inputs — so `runtime.c`'s `#ifndef PERLC_SELF_PATH` fallback baked the bare string `"perlc"` into every LTO-built binary: `perl_do_file()`'s compiler re-invocation (D24) resolved `"perlc"` through `$PATH` instead of the compiler's own absolute path. Repro (pre-fix binary): `PERLC_FLAGS="-O2 -flto" ./tests/harness.sh --assertion-only` → `test_do_filename.pl` FAIL (`do_return_value=FAIL`), while the same run at the default level (from-source link, where the define does reach the runtime compile) PASSes. **Fix (landed with E3 + default-on -flto, driver-only, `src/main.cpp`):** the cached-asset builder passes the identical `-DPERLC_SELF_PATH="\"<abs>\""` at bitcode/object compile time; the FNV self-path component already keys separately per compiler location. Cache schema bumped to `.v2` keys so pre-fix (define-less) cached bitcode is discarded rather than reused. Trace-instrumented compiler builds (`make TRACE=1`, `-DPERLC_GAP_TRACE`) now skip the cached-asset path entirely — that define must reach the runtime compile, which from-source linking at any -O level provides. Verified: assertion-only PASSes at the default level and at `OPT_LEVEL=2` (LTO default) post-fix; `dbi_sqlite.pl` continues to FAIL at every level/config on both binaries (pre-existing external-deps gap; skip-by-default in `test-all`). |
| D190 | **regression guard (test-only)** | A byte-for-byte regression guard for the `$;`-joined composite-key hash subscript (`$h{"a","b"}` / `$h{"a","b","c"}`) — the multi-key-subscript idiom where a subscript like `"a","b"` indexes the same entry real Perl does (the keys joined by `$SUBSEP`/`;`). The `$;`-joining is handled upstream (`perl_hash_get`/`perl_hash_set` build an `\x1c`-joined composite key for a comma-separated subscript), so this test locks in that behavior rather than fixing a defect: a write through a composite key is read back correctly, a fresh composite key is undef, two distinct composite keys don't collide (`$h{"ab",1}` vs `$h{"a","b1"}`), and an overwrite through the same key returns the new value. All composite-key lookups/round-trips pass in perlc; the one unrelated gap is that `ord($;)` (the `$;` scalar's VALUE) reports `0` in perlc rather than real Perl's `28` (`$SUBSEP` is used internally by the subscript join, but the `$;` special variable itself isn't readable) — a separate, pre-existing gap, not part of this guard. Tests: `tests/d190_composite_key_{smoke,deep}.pl`. |
| D199 | **FIXED 2026-11-05, tail completed 2026-11-06** | **Unboxed `/` silently produced `Inf` on a zero divisor where real perl dies.** With E1 (single-element paren-group look-through into the numeric fast paths), a paren-grouped divisor like `my $y = ($a)/($b)` with `$b == 0` moved from boxed `perl_div` (which dies, exit 255) to raw `fdiv` — printing `Inf` and exiting 0 (pre-existing for plain unboxed divisions, verified identical on the pre-E1 binary; E1 widened the exposed surface, so the guard landed in the same commit). **Fix:** every unboxed division site emits `fcmp oeq div, 0.0` (ordered — matches `perl_div`'s `bv == 0.0` comparison, so +0.0 and −0.0 both die) + one condbr to a shared per-module cold helper `__perlc_div_zero_die(line)` (internal linkage, NoReturn) that calls the **catchable** `perl_die` with the exact real-perl message and location (`Illegal division by zero at FILE line N.`) — sites covered: value position in `emitExprF64`, the float-var compound-assign path, and the three s18/s18-PV* `applyF64` lambdas (each invocation point of the two multi-use lambdas checks). Non-zero constant divisors skip the check. LTO note: per-site `perl_die`+message construction inside the cold block defeated clang's post-link inliner catastrophically (nb `-O2 -flto` 0.57 → 16.2 s); the single shared helper (call + line number only) restores 0.64 s. Guard cost measured: nb 0.67 → 0.70 s (-O2), 0.57 → 0.64 s (-O2flto); other benchmarks unaffected (no divisions in their kernels). **Tail completed 2026-11-06 — the boxed paths die catchably with location too:** the old "Scoped out" list (any division that does NOT reach an unboxed site still exiting 255 inside eval: array-element divisors, non-promotable operands like string vars, divisions inside non-inlined sub calls, plain `$arr[$k] = a/b` stores) is now fixed by threading the source location into the boxed runtime entries themselves — `perl_div(a, b, file, line)`, `perl_mod(a, b, file, line)`, `perl_mod_i64(a, b, file, line)` and `perl_flat_row_op_assign(row, idx, rhs, op, file, line)` (D96's 2D `/=` route, whose die previously reported `runtime.c`'s own `__FILE__:__LINE__`); codegen passes `sourceFile_` (one cached module global, `srcFileGV()`) + the division statement's `n.line` at every `/`, `%`, `/=`, `%=` and flat-row-op site (the main BinOp OPS table, the CompoundAssign applyOp, `emitFlooredMod`, the flat-row compound route). The bare `fprintf+exit(255)` in `perl_div` is gone: a zero divisor on ANY boxed path now lands in the nearest `eval{}` as `$@ = "Illegal division by zero at FILE line N.\n"` (resp. `Illegal modulus zero …`), or top-level prints the exact real-perl stderr line and exits 255. Runtime-internal callers keep a NULL/0 fallback (appendDieLocation's "at line 0." form) — there are none today. `**` is verified out of scope (real perl: `0 ** -1` → `Inf`, no die). **Tests:** `tests/div_zero_paren_{smoke,deep}.pl` (unboxed paths, unchanged) + new `tests/d199_boxed_div_{smoke,deep}.pl` — array-element/string-var/`-0`/`"0.0"`/sub-call-return divisors, `%` boxed + i64 routes, `/=`/`%=` compound forms, the 2D flat-row op `/=` route, exact-`$@`-text via `eq`, nested evals, list-assignment die positions, partially-executed state pins, and the uncaught exit-255 finale — **byte-identical to perl 5.44 including rc**. **Adjacent fix landed in the same commit (D204):** the deep test's `$@ eq "… $0 line 12."` probe exposed that perlc's `$0` read as `""` (undef) while real perl reports the script path — `$0` reads now dispatch to `perl_get_dollar0` (which `perl_init_argv` seeds from argv[0] and the driver re-seeds to the *script* path via the new `perl_set_dollar0` for byte-parity — a compiled binary's argv[0] is the binary, not the script), and `$0`'s init-time storage moved from a dangling init()-frame alloca to a module global (it was never readable before). |
| D191 | **FIXED 2026-10-06** | A trailing comma with no following semicolon as the LAST statement of a block (`push @x, "a", "b",\n}`) was a hard parse error in several list-op/assignment forms. Root cause: `Parser::consumeTrailingComma()` (`src/parser.cpp`) returned a bool but never actually advanced past the comma, leaving it dangling so the next `parseStmt` choked on it — the shared fix was making `consumeTrailingComma()` advance. The list-operator arg loops each need their own trailing-comma guard, `atTrailingDelim()` (stop parsing args when the token after a consumed comma is `}`/`)`/`]`): `parsePush`/`parseUnshift` already had it, but `parsePrint`/`parseSay` were missing it (so `print "x",` still failed) — added there. **Covered shapes, byte-for-byte:** a trailing comma after a list operator that is the last statement of a sub, after a list operator in a nested bare block, after element assignments, and after a bareword `print`; **out of scope** (separate pre-existing gaps): a trailing comma after a statement modifier (`$x = 1 if C,`) is still a parse error (that's a modifier's trailing comma, not a list-op one — the modifier's own trailing comma isn't consumed), a void-context `my $x = 5,` as the last statement of a sub returns undef in perlc but the assigned value in real Perl (a separate `my`-decl-in-void-context limitation), and a trailing comma followed by another statement is a list-continuation (perl's normal list grammar), not a trailing comma. Tests: `tests/d191_trailing_comma_{smoke,deep}.pl`. |
| D192 | **FIXED 2026-10-06** | Chained `our` used as a chainable assignment EXPRESSION — `our $a = our $b = ...;` (real Perl makes `our` return the assigned value, so the chain binds left-to-right). Was a hard parse error: `Parser::parsePrimary()` had a case for a plain `my` in expression context but none for `our`, so a leading `our` before a `my`-shaped decl was a parse error. Fixed by treating `our` like `my` in `parsePrimary()`'s expression-context handler (same `ival |= 2` "force package global" codegen path), so `our $a = our $b = N;` parses and evaluates correctly. **Covered, byte-for-byte:** a two-way scalar chain (`our $a = our $b = 5;`), a three-way chain, a chain with an expression RHS (`our $x = our $y = (2 + 3);`), and the exact `/usr/bin/splain` file-scope four-way chain (`our $opt_p = our $opt_d = our $opt_v = our $opt_f = '';`). **Out of scope** (separate pre-existing limitation): `our (@a, $b)`/`our (%h)` chained forms aren't handled — perlc's `our` model resolves a dynamic target only at compile time, so a chained array/hash `our` can't bind the intermediate target the way scalar chains do; scalar chains (the real-script shape, e.g. splain) are covered. Tests: `tests/d192_chained_our_{smoke,deep}.pl`. |
| D54 | **FIXED 2026-09-21** | `make test-tsan` now sets `TSAN_OPTIONS=die_after_fork=0` on the `perlc_tsan` compile step (TSan+`system(clang-18)`). |
| D138 | **FIXED 2026-09-19** | `\&name == \&name` / `__SUB__ == \&name` (CODE-ref identity via `==`) was unreliable — `perl_num_eq`/`perl_num_ne` compared the freshly-`malloc`'d `PerlClosure` wrapper's own address instead of the wrapped sub. See below. |
| D139 | **FIXED 2026-09-20** | `perl_num_eq`/`perl_num_ne` checked ref-identity BEFORE checking for a registered `<=>` overload — any blessed REF_ARRAY/REF_HASH/REF_SCALAR/CODE_REF class with an overloaded `<=>` (e.g. Time::Piece) had `==`/`!=` compare object pointers instead of dispatching. See below. |
| D140 | **FIXED 2026-09-20** | `perl_spaceship` (the `<=>` operator) and `sort { $a <=> $b }`'s fast-path comparator (`cmp_num_asc`, which the parser recognizes textually and routes around the general comparator machinery) never checked for a registered `<=>` overload at all — silently numified a blessed ref-shaped object as its pointer address. Math::BigInt was unaffected only because its own dedicated tag numifies correctly regardless. See below. |
| D141 | **FIXED 2026-09-20** | `emitBinOp`'s F64-fast-path BigInt guard (`emitF64BinOpWithBigIntGuard`, D132) only checked for the BigInt tag specifically, not blessed_class generically — a chained `+`/`-`/`*` on a blessed ref-shaped variable (`my $t2 = $t1 + 500; my $t3 = $t2 - 200;`) silently discarded the class on the second operation. See below. |
| D142 | **FIXED 2026-09-20** | `emitArrayPtr`'s `NK::LocaltimeFunc`/`GmtimeFunc` case ignored the `sval == "scalar_ctx"` marker the parser stamps for an explicit `scalar localtime(...)`/`scalar gmtime(...)` — `push @a, scalar gmtime(0)` (or the same shape inside `map`) wrongly flattened the 9-element list-context array instead of pushing the single scalar-context value. Pre-existing, independent of Time::Piece. See below. |
| D143 | **FIXED 2026-09-20** | The generic OO method-call dispatch (`case NK::MethodCall` in `emitExpr`, and `emitArrayPtr` — which had no case for `NK::MethodCall` at all) never pushed a wantarray frame around `perl_dispatch_method` — a method whose return value depends on context (e.g. Text::CSV's `fields`, DBI's `fetchrow_array`) inherited whatever was left on the runtime stack by an unrelated caller instead of the actual calling context; `join("|", $csv->fields)` and `my @f = $csv->fields;` both silently lost data. Pre-existing, independent of Text::CSV. See below. |
 | D144 | **FIXED 2026-09-20** | An in-memory filehandle's backing scalar (`open my $fh, ">", \$out`) only synced on `close()` — `pmf_write`'s accumulated buffer was copied to the target scalar solely in `pmf_close`, so `print $fh "x"; print "[$out]";` with no intervening `close` showed `$out` still empty, unlike real Perl's synchronous-on-every-write `PerlIO::scalar`. Pre-existing, independent of Text::CSV (reproduces with a plain `print`, no module involved). See below. |
 | D145 | **FIXED 2026-09-28** | A list-producing expression (`map`, `grep`, `sort`, `keys`, `values`, a range, `@arr`) used as a `print`/`say` argument was collapsed to its *scalar* value — the element count (`perl_array_len`) or undef (`sort`) — instead of expanding to its elements. `print map {$_*10} (1,2,3);` printed `3` (real Perl: `102030`). Root cause: the `print`/`say` argument-collection branches and `SprintfFunc` only expanded `@arr`/`@$ref`/slices via `emitArrayPtr`; every other list-shape node fell through to `emitExpr()` (scalar context). See below. |
| D146 | **FIXED 2026-09-29** | `print $fh map {...} LIST` (a filehandle scalar followed directly by a list-producing keyword: `map`/`grep`/`sort`/`join`/`reverse`/`keys`/`values`) parsed `$fh` as a value argument instead of the filehandle — output went to STDOUT as `GLOB(0x…)` and the file stayed empty. Fixed by adding those `KW_` tokens to the fh-context whitelist at all three `print`/`say` parse sites (`parseStmt`, `parsePrint`, `parseOrRhs`). Test: `tests/fh_listprod_smoke.pl`. |
| D147 | **FIXED 2026-09-29** | `print`/`say`/`printf` followed by low-precedence `and`/`or`/`xor`: the args were parsed with `parseExpr()` (which includes `and`/`or`), so `print $V and 1` printed `1` instead of `VAL`, and `print "A" and print "B"` printed `A` then nothing. Worse, `parseModifier` silently *discarded* the RHS of `STMT or/and RHS` for every statement — `print ...` only appeared to work because its args had swallowed the `or`. Fix: print/say/printf args (and printf's format) now parse at list-operator precedence (`parseLowNot`), and `parseModifier` rewrites `PRINT or/and RHS` into a real `BinOp(do { PRINT; 1 }, RHS)`; a print RHS in `parseOrRhs` also yields 1. Tests: `tests/print_lowprec_{smoke,deep}.pl`. |
| D148 | **FIXED 2026-09-29** | `reverse` as a list-context print/say/sprintf argument: `print reverse @a` printed the *count* reversed as a string (`3` for 3 elements) because D145's `isExplicitListKind` excluded `ReverseFunc`. The exclusion's reasoning was wrong — in list context real Perl's `print reverse "abc"` prints `abc`; only an explicit `scalar reverse` reverses characters. `ReverseFunc` (minus `scalar_ctx`) is now included. Also fixed: `scalar reverse LIST` with more than one argument reversed only the first (`scalar reverse "hello", "world"` → `olleh`; perl: `dlrowolleh`) — now joins the list first. Tests: `tests/print_lowprec_{smoke,deep}.pl`, `tests/fh_listprod_smoke.pl`. |
| D149 | **FIXED 2026-09-29** | Low-precedence `xor` was compiled as `||` (`parseLowOr`), so `(1 xor 1)` was true; `consumeLowOrChain` also tested for `xor` only *after* consuming it, so its xor branch never fired. Now desugared in the parser to `!( !A == !B )` — both operands evaluated once, left to right, real boolean result. Also fixed a pre-existing parse error: `A or B and C` / `A xor B and C` inside an expression (`and` binds tighter than `or`/`xor`, but `parseLowOr`'s RHS never absorbed an `and` chain). Tests: `tests/xor_{smoke,deep}.pl`. |
| D150 | **FIXED 2026-09-29** | Low-precedence `or`/`and`/`xor` after statements and list operators. (1) `parseModifier` parsed and **discarded** the RHS of `STMT or/and RHS` for every non-expression statement — `local $x = 0 or ...`, `state`, `unshift`, `push(...)`, `warn` silently never ran it. Now rebuilt as a scope-less `FlatBlock{STMT; VALUE op RHS}` via `stmtValueExpr()` (push/unshift → new length, local/state → the assigned value, print/warn/require → 1); return/last/next/redo/goto/die keep the RHS unreachable, and a trailing modifier (`next or X if C`) is no longer dropped. (2) The opposite direction: list-operator arguments without parens were parsed with `parseExpr()` and **swallowed** the `or` — `open my $fh, '<', $f or die` never died on failure (it opened `($f || die)`), likewise `mkdir/chdir/unlink/rmdir/opendir/rename/chmod/binmode/seek/read/truncate/close/join/sprintf/pack/map/grep/sort/reverse/push/unshift/return/die/system` and bareword sub calls. New `parseListOpArg(parens)` (full grammar in parens, else stops at and/or/xor). (3) `my $x = INIT or RHS` folded RHS into INIT (`my @r = reverse 1, 2 or X` assigned `("21")`); now `(my $x = INIT) or RHS` via `finishDeclLowOr`, also for `my (...)`/`local (...)` lists. (4) Array/hash assignment in scalar context returned undef — `my $n = (@x = (5,6,7))` gave `""`; now the RHS element count. (5) `sort { ... } 1, 3, 2` (unparenthesized comma list) was a parse error. (6) `warn ""`/`die ""` now print `Warning: something's wrong`/`Died`; bare `die`/`warn` before `}` parses. Not fixed, noted: `close` on an unopened/closed handle returns true; `chdir`/`opendir` failure returns `0` not `""`/undef; bare `warn` with `$@` set lacks `\t...caught`; `none` is lexed as the List::Util keyword even without an import, shadowing a user `sub none`; named-unary ops (`chdir $d \|\| die`) still swallow `\|\|`. Tests: `tests/stmt_lowprec_{smoke,deep}.pl`. |
| D151 | **FIXED 2026-09-29** | File-op return values. `open` returned the filehandle cell itself (`my $s = open(...)` gave `GLOB(0x…)` and aliased the live handle into `$s`) — now 1 / undef. `close` always returned 1 (codegen constant) — now false (`""`) for a never-opened, failed-open or already-closed handle, or a failed `fclose`. `closedir` always returned undef — now 1 / undef. `chdir` failure returned 0 (perl: `""`); `opendir` failure 0 (perl: undef). Also: `unless (...) {...} elsif/else {...}` was a parse error (unless now routes through `parseIf`). Not fixed: `close(NEVEROPENED)` on an undeclared bareword handle is a compile error in perlc (perl: returns false). Note: valgrind dies with SIGILL on every perlc binary on this host, so `make test-valgrind` currently can't run here. Tests: `tests/fileop_retval_{smoke,deep}.pl`. |
| D152 | **FIXED 2026-09-29** | A bareword filehandle not yet seen by an `open` (never opened, or opened later in the source) as the argument of `close`/`eof`/`tell`/`binmode`/`fileno` compiled as an unknown bareword sub call — hard error `String found where operator expected`. New `parseFhArg()` makes a bareword there always an `NK::Typeglob`. Also: `eof(FH)` only checked `feof()`, so it stayed false right after the last line was read and `while (!eof($fh)) { <$fh> }` ran one extra iteration reading undef — now peeks one char (`fgetc`/`ungetc`) like perl and returns 1/`""`; `binmode` on an unopened handle returns undef (was 0). Not fixed: `print NOPE "x"` (unknown bareword filehandle in print) is still the same compile error — print's fh detection only accepts known handles, and widening it risks mis-reading `print func $x`. Tests: `tests/bareword_fh_{smoke,deep}.pl`. |
| D153 | **FIXED 2026-09-29** | `print NOPE "x"` / `say NOPE ...` / `printf NOPE "%s", ...` with a bareword filehandle perlc had not seen opened (never opened, or opened inside a sub defined earlier and called later) parsed as a bareword sub call and failed with `String found where operator expected`. Real perl reads the word as a filehandle unless it names a sub. Only `emitCall` knows the full callable set (user subs, native exports like `basename`/`Dumper`, constants), so codegen now *probes*: the statement is emitted into a detached block (`emitBareFhPrintProbe`); if it compiles it is branched to, and if `emitCall` rejects that exact bareword the probe blocks are erased and the statement is re-emitted as `print WORD ARGS` to the bareword handle. Also fixed: `printf LOG ...` to an opened bareword handle wrote to **STDOUT** (codegen only resolved lexicals) — now resolved through the glob table like print; `printf(FH "fmt", ...)` (parenthesized bareword handle) was a parse error. Follow-ups found here (`print NOPE f()`, `print NOPE;`, ANSI `:constants`, Dumper config/integer quoting) were fixed in D154/D155. Tests: `tests/print_bareword_fh_{smoke,deep}.pl`. |
| D154 | **FIXED 2026-09-30** | Term::ANSIColor: the `:constants`/`:pushpop` import tags were skipped entirely, so `print BOLD, "x", RESET` printed the literal words `BOLDxRESET`; constants applied to a list (`BOLD "x"`, `BOLD RED "x"`) dropped the list or printed the bareword; `$AUTORESET` was ignored; `uncolor`/`colorstrip`/`colorvalid` were undefined subs. Now: tag expansion in `main.cpp` (43 constants; the old `""` prototype removed since the real constants take a list), `perl_ansi_color_const_args` (CODE . join('', @_), reset appended under AUTORESET, plain text when colors are disabled), `perl_ansi_util` for the three helpers (list/scalar context via `listNative`). Parser: an imported function name is always a call — `BOLD RED "x"` nests and `BOLD . "x"` is `BOLD() . "x"` (it used to become the string "BOLD"); `NAME => v` stays a string key. Not implemented: `:constants256` (ANSI0–255/RGB/GREY), PUSHCOLOR/POPCOLOR/LOCALCOLOR, `coloralias`. Tests: `tests/ansi_constants_{smoke,deep}.pl`. |
| D155 | **FIXED 2026-09-30** | Batch of pre-existing gaps found while testing D153/D154. (1) **Data::Dumper** ignored every config global: now `$Data::Dumper::Indent` (0/1/2), `Terse`, `Useqq` (double quotes, octal escapes), `Quotekeys`, `Pair`, `Varname`, `Trailingcomma` and `Sortkeys` are read from the real package globals; and integer literals dumped quoted (`[1,2]` → `'1','2'`) because the FLOAT_PAIR/FLAT_ARRAY fast storage holds doubles — codegen now marks literals built from integer expressions (`PV_FLAG_INT_ELEMS`/`INT_ELEM2`), promotion keeps elements as NVs (the 2D compound-assign fast path depends on that) but tags them `PV_FLAG_IV_HINT`, which Dumper prints as IVs. Limits: a mixed int/float FLAT_ARRAY of 3+ elements stays all-quoted; arithmetic results on hinted elements are NVs (quoted); strings perl has numified (IOK) stay quoted. (2) **String escapes**: `\x{HEX}` was not recognized at all (`"\x{41}"` stayed literal), nor one-digit `\xH`, bare `\x`, or octal `\101`/`\012`; `<<"EOT"`/`<<EOT` heredoc bodies processed **no** escapes (`\t`, `\$v` came out literal/wrong); `q{...}` wrongly processed `\n`. One shared `Lexer::appendEscape` now serves `"..."`, `qq{}` and heredocs; `\x{...}` above 0xFF is UTF-8 encoded and marks the literal a character string (`Token::wide`). (3) **NUL safety**: `split //`/`split /re/` and `join` truncated at the first NUL byte; split's trailing-empty trim treated a `"\0"` field as empty; `split //` on a character string split bytes, not characters. (4) **print WORD**: `print WORD;` (print `$_` to WORD) and `print WORD g()` now go through the D153 codegen probe (filehandle unless WORD is a sub); `print h g()` with a declared `h` is `h(g())`. (5) **Named unary operators** (length, lc/uc/lcfirst/ucfirst, chr/ord/hex/oct, abs/int/sqrt) parsed their operand with the full expression grammar — `length $x > 3` was `length($x > 3)`, `lc $x eq "a"` was `lc($x eq "a")` — and a bare `ord`/`lc`/... before `}`/`,` was a parse error. New `parseNamedUnaryArg`: operand at the level just above comparison, `$_` when absent; `length()` now consumes its `)`. (6) bare `die`/`return` before `}` on the RHS of `or`/`||` (`open(...) or die }`, `$x || return }`) were parse errors; `return` is now accepted on the RHS of `||`/`&&` like `next`/`last`. (7) `length(undef)` is undef (was 0). Not fixed: `print WORD ("x")` with a space before the paren (perl: filehandle) — tokens carry no whitespace; `perl_split` (string-separator path) was still not NUL-safe at the time — **fixed separately as D156**. Note: `tree.pl` can rarely FAIL because real perl itself races on its unlocked shared `@tasks` (perl printed 1860 instead of 1984 once; perlc matched the usual 1984) — a flaky reference, not a perlc bug. Tests: `tests/dumper_config_{smoke,deep}.pl`, `tests/string_escapes_hex_{smoke,deep}.pl`, `tests/named_unary_{smoke,deep}.pl`, `tests/print_bareword_fh2_smoke.pl`, `tests/bare_control_rhs_smoke.pl`. |
| D156 | **FIXED 2026-09-30** | `perl_split` (`src/runtime.c`) fetched a NUL-terminated copy of both the string being split and the separator via `perl_to_string_dup`, then scanned them with `strlen`/`strstr`/`isspace(*p)`-as-loop-condition in every branch (whitespace-split, character-split, and the general string-separator path) — each of those silently truncates at the first embedded NUL byte, in either operand. `split(/:/, "a\0b:c")` returned one field instead of two. Fixed by switching to `perl_to_string_dup_len`'s true byte length throughout, with index-bounded scanning (`memmem` instead of `strstr`) replacing every NUL-terminated C-string call — a NUL anywhere in the string or the separator is now just an ordinary byte, matching real Perl. `perl_split_trim_trailing_empty` (the LIMIT-0 trailing-empty-field trim) was already NUL-safe (checks `slen==0`, not a bare truthiness test) and needed no change. Verified against real Perl for: a NUL inside split fields (string-separator, whitespace-split, and character-split forms), a separator that itself contains NUL bytes, LIMIT interacting correctly with NUL-containing data, and a regression check that ordinary (no-NUL) splits are byte-identical to before. Tests: `tests/split_nul_{smoke,deep}.pl`. |
| D157 | **FIXED 2026-09-30** | Added native `File::Glob` (`bsd_glob`, `:glob`/`:bsd_glob` tags, and the 15 `GLOB_*` constants). Found and fixed two real, pre-existing bugs in `perl_glob_val` (shared with the core `glob()` builtin) while implementing it: (1) it hardcoded `GLOB_NOCHECK`, so `glob()`/`bsd_glob()` on no match returned the literal pattern string instead of real Perl's actual empty list. (2) `bsd_glob`'s FLAGS argument was going to be silently ignored — real File::Glob ships its own bundled BSD-glob implementation whose `GLOB_*` bit values do **not** match glibc's `glob.h` numbering at all (verified: Perl's `GLOB_TILDE=2048` vs glibc's `1<<12=4096`, `GLOB_BRACE=128` vs glibc's `1<<10=1024`). New `perl_bsd_glob_flags_to_libc()` translates the subset glibc's `glob(3)` actually implements (`TILDE`, `BRACE`, `MARK`, `NOSORT`, `ERR`, `NOCHECK`, `NOMAGIC`); `GLOB_NOCASE`/`ALPHASORT`/`ALTDIRFUNC`/`LIMIT`/`QUOTE`/`CSH`/`ABEND` are accepted (compile and run) but not honored — glibc has no case-insensitive-glob primitive to build on. `GLOB_*` constant values are probed from the real host Perl via `tools/gen_native_constants.pl` (extended with a `fileglob` group), not glibc, since they're File::Glob's own numbering. `$File::Glob::ERROR` and `csh_glob` are not implemented. Tests: `tests/file_glob_{smoke,deep}.pl`. |
| D158 | **FIXED 2026-09-30** | Found while testing D157: `split PATTERN` with no explicit 2nd argument must split `$_` (real Perl's documented default) — both `NK::SplitFunc` codegen sites (`emitArrayPtr`'s list-context copy and `emitExpr`'s scalar/general copy — the same duplicate-codegen-site shape D115's `emitBlockLast`/`emitStmt` hit before) unconditionally passed `perlUndef()` instead when the argument was omitted, regardless of delimiter style (`m{...}`, `/.../` , or a plain string all failed identically) or what `$_` actually held. Fixed by looking up `$_` the same way `print`/`say`'s own no-args case already does (`lookupVar("_")` + load, falling back to `perlUndef()` only if `$_` isn't in scope at all). Verified against real Perl for: `m{}` and `/../` delimiters, a plain-string pattern, inside a `map` block (`$_` as the loop variable, not a lexical), inside a bare `foreach`/`for`-list loop, and regression checks that explicit-argument split (both `$_` and another string) and scalar-context implicit split are unaffected. Tests: `tests/split_implicit_underscore_{smoke,deep}.pl`. |
| D159 | **FIXED 2026-09-30** | Found while testing D158: scalar-context `split()` (`my $n = split ...`) never worked at all — a much older, more severe, and completely separate bug from D158. `emitExpr`'s `NK::SplitFunc` case (reached whenever a scalar value is expected) returned the raw `PerlArray*` from `perl_split`/`perl_split_regex` directly, type-punned as a `PerlValue*`. Every consumer of that "value" (`perl_assign`, `perl_clone`, etc.) then read a `PerlArray`'s fields as if they belonged to a `PerlValue`: assigned to a `my` *inside a sub*, this silently produced nothing (that declaration's own codegen path happens not to crash on the type confusion); assigned to a **file-scope** global scalar, it segfaulted outright (that path does dereference the bogus "value"). Fixed by converting to the field count via `perl_array_len` + `perl_array_free`, mirroring the identical scalar-context conversion `keys`/`values` already do just above in the same function. Verified against real Perl for: the file-scope segfault repro, sub-scope silent-wrong-data repro, string-separator and regex-pattern patterns, LIMIT, combined with D158's implicit-`$_` fix, scalar split used directly in a boolean/arithmetic expression (not just assigned to a `my`), and a regression check that list-context split is unaffected. Tests: `tests/split_scalar_context_{smoke,deep}.pl`. |
| D160 | **FIXED 2026-09-30** | Found while implementing `File::Which`: `local $ENV{KEY} = VAL` was a complete, silent no-op — `%ENV` has no real backing `PerlHash` under `lookupHash()` at all (it's accessible only through `perl_env_get`/`perl_env_set`), so `case NK::LocalStmt`'s `hash_elem` branch's `if (!hv) break;` unconditionally bailed out before anything happened: no save, no assign, nothing at all. `which()`/`where()` (and any other native code calling `getenv()` directly, including a spawned child process) never saw a localized `%ENV` override. Fixed by special-casing `ENV` before the `lookupHash` check, calling `perl_env_set` directly — the same runtime call plain (non-`local`) `$ENV{KEY} = VAL` already uses. **Deliberately scoped down**: this does not hook into the generic `perl_local_save`/`perl_local_restore_to` dynamic-scope stack, so (unlike every other `local` target, and unlike real Perl) the environment variable is not restored to its prior value when the enclosing block/sub exits — a full fix needs a parallel save-stack keyed by env name, hooked into the same depth counter subs already use to unwind ordinary locals; `local $ENV{...}` is a niche enough real-world pattern that closing the complete-no-op case was judged the right scope for now. Verified against real Perl for: a perl-level `$ENV{}` read seeing the localized value, a genuinely spawned **child process** reading its environment via `` `env` `` (proof the OS-level `setenv()` actually ran, not just perlc's internal hash), bare `local $ENV{KEY};` (assigns undef/empty), and a regression check that plain non-`local` `$ENV{}` writes are unaffected. Deliberately does NOT test post-scope-exit restoration, since that would diverge from real Perl given the documented limitation. Tests: `tests/local_env_{smoke,deep}.pl`. |
| D161 | **FIXED 2026-09-30** | Backtick (`` `CMD` ``) string lexing mishandled `\$`/`\@` escaping, **and** `qx(...)`/`qx{...}`/etc. (real Perl's alternate backtick spelling, flexible delimiters — not a separate feature) wasn't recognized at all. (1) Backtick lexing was a bare raw character-copy loop with zero escape processing of any kind: `` `echo "\$x hello"` `` both interpolated `$x` to its value AND left a stray literal backslash in front of it, instead of real Perl's `\$x` → literal `"$x"` text for the shell to see — fixed by routing backtick lexing through the same `readString()`/`appendEscape()` path `"..."` literals already use (`src/lexer.cpp`), including the `\x02` `\$`/`\@`-protection marker. (2) Investigating this found `qx(...)` wasn't implemented at all — a hard parse error ("String found where operator expected") — a bigger, separate gap than the original D161 write-up assumed (it only *guessed* `qx()` shared the escaping bug without verifying, since the module wasn't installed at the time). Added full `qx` support mirroring `qq`'s own delimiter handling (including the `{...}` nested-brace-depth scan) across every real-Perl delimiter form (`qx(...)`, `qx{...}`, `qx/.../`, `qx[...]`, `qx<...>`), producing the same `TK::BACKTICK` token so it reuses the entire backtick codegen/interpolation path unchanged — including fix (1). Verified against real Perl for: genuine interpolation still working, `\$`/`\@` escaping, mixed escaped+real interpolation in one string, plain escapes (tab) unaffected, every `qx` delimiter form, a nested brace inside `qx{...}`, and a regression check that `qx` as a bareword hash key is unaffected. Tests: `tests/backtick_qx_escapes_{smoke,deep}.pl`. |
| D162 | **FIXED 2026-09-30** | A batch of pre-existing gaps found via two real scripts (`/usr/bin/dpkg-genchanges`: `use POSIX qw(:errno_h :locale_h);` then `setlocale(LC_TIME, 'C')`; `/usr/bin/dpkg-buildpackage`: `use POSIX qw(:sys_wait_h);` then `WIFEXITED($status)`/`WEXITSTATUS($status)`). (1) **A genuine, separate compiler bug** found while testing `shellwords`/`quotewords`/`parse_line` (`Text::ParseWords`) in scalar context: codegen called `perl_array_len` (which already returns a boxed `PerlValue*`) and then passed that `PerlValue*` straight into `perl_alloc_int` (which expects a raw `i64`) — a pointer-as-integer type confusion that produced an invalid LLVM module, a hard compile-time "Call parameter type does not match function signature!" error, found via a real `/usr/sbin/pam_getenv` compile. Fixed by returning `perl_array_len`'s result directly (plus `perl_array_free`), the same scalar-context convention `keys`/`values`/`split` already use. (2) **`POSIX`'s native constant-export mechanism** (`src/main.cpp`) only recognized a handful of hand-picked tags/names — `:errno_h`, `:locale_h`, and `:sys_wait_h` weren't recognized at all, dying `"is not defined in %EXPORT_TAGS of the POSIX module"` on the `use` line itself. Added the full real-Perl tag lists (probed from the host perl via `tools/gen_native_constants.pl`, extended to 175 constants), deliberately omitting the handful of names (`LC_SYNTAX`/`LC_TOD`, `EOTHER`/`EPROCLIM`) that aren't defined on this platform in real Perl either — verified real Perl itself dies the identical way for those. (3) `errno()`/`setlocale()`/`localeconv()` (real functions, not constants) and the `sys_wait_h` status macros (`WIFEXITED`/`WEXITSTATUS`/`WIFSIGNALED`/`WTERMSIG`/`WIFSTOPPED`/`WSTOPSIG`) weren't implemented at all — added as thin wrappers over the real C library (`errno`, `setlocale(3)`, `localeconv(3)`, and the real `WIFEXITED`/`WEXITSTATUS`/etc. macros from `sys/wait.h`). (4) **Found while verifying `errno()`**: `$! = N` assignment was a completely separate, deeper, pre-existing bug — it wrote into `perl_get_dollar_bang`'s internal cell via plain `perl_assign`, but that cell is unconditionally *recomputed from the live OS `errno`* on every subsequent read, so the assignment never actually persisted past the very next read of `$!`, and never touched the real OS `errno` at all (so the new `errno()` never saw it either). Fixed with a dedicated `perl_set_dollar_bang()` that sets the real `errno` global, matching real Perl's `$!` dualvar semantics (`$! = 2; print $!;` → `"No such file or directory"`). Verified against real Perl for: all three new tags importing and resolving correctly, `setlocale`/`localeconv`, `$! = N` then reading `$!` and `errno()` both seeing the change (including resetting to 0), and `WIFEXITED`/`WEXITSTATUS` on both a successful and a failing real child-process exit status. Tests: `tests/parsewords_scalar_{smoke,deep}.pl`, `tests/posix_errno_locale_{smoke,deep}.pl`. |
| D187 | **FIXED 2026-10-02** | `unlink @names;` / `unlink LIST` silently deleted NOTHING when the argument was a list-producing expression (an array variable, a function call returning a list, etc.) rather than a bare scalar filename or a literal comma-separated list of scalars — no error, no warning, the files simply stayed on disk. Root cause: `case NK::UnlinkFunc` (`src/codegen.cpp`) pushed every argument into the filename array via plain `emitExpr()` unconditionally; on an array-variable-shaped node (`@names`), `emitExpr()` doesn't yield the flattened list of filenames `perl_unlink_files()` needs, just some other (wrong, and in this case apparently harmless-looking) value — so the real filenames never reached the underlying `unlink(2)` calls at all. Caught via this project's OWN test suite: D185's `glob_brace_deep.pl` test creates several temp files and ends with `unlink @names;` to clean them up — after a full `make test-all` run, four 0-byte files were found left behind in the repo root (`glob_brace_deep_a.gz` etc.), traced directly to this bug rather than any issue with the glob-brace fix itself. Fixed by using the same `emitArrayPtr()`-then-scalar-fallback pattern several other LIST-taking builtins already use (sort's `n.args`, die/warn's comma-continuation) instead of unconditional `emitExpr()` — a list-producing argument now extends the filename array via `perl_array_extend`, a non-list-producing one falls back to a single `perl_array_push` exactly as before. Verified against real Perl for: the `@names`-array form (the exact shape that caused the leftover files), a multi-argument literal scalar-list form (`unlink 'a', 'b';`), and the pre-existing single-bare-scalar form, confirming all three actually remove their target files (checked via `-e` before and after, not just absence of a crash). Tests: `tests/unlink_list_{smoke,deep}.pl`. |
| D188 | **FIXED 2026-10-02** | `${EXPR}{key}` / `${EXPR}[idx]` — the explicit-brace spelling of D63's sigil-chain `$$name{key}`/`$$name[idx]` — silently produced WRONG data instead of erroring. `NK::SymbolicDeref` (the node `Parser::parsePrimary()` builds for the `${ EXPR }` form) had no case anywhere in the subscript-chaining logic: not in `Parser::parseSubscript()`'s own branches (which already had dedicated `DerefScalar`+`[`/`{` cases for the sigil-chain form), and not even in `parsePostfix()`'s `isSubscriptable` gate that decides whether to call `parseSubscript` at all — so a `{key}`/`[idx]` immediately following `${ EXPR }` was never recognized as a subscript of it. Worse than an ordinary parse error: the un-consumed `{key}`/`[idx]` tokens were silently re-parsed as an unrelated bare-block STATEMENT immediately after the real one (a bare `{ EXPR }` block is itself legal Perl syntax — a scope with one expression-statement, its value simply discarded) — so there was no parse error, no crash, just silently wrong output, with `${EXPR}` alone evaluating via the existing `perl_deref_scalar` runtime call (which only unwraps a genuine SCALAR ref) against what's actually a hash/array ref, silently giving undef. Found via a real `/usr/bin/podebconf-report-po` script's Mail::Message usage: `Mail::Message->build( From => ${$mail}{'From'}, ... )`. Fixed by adding `NK::SymbolicDeref` to `isSubscriptable`'s kind list, plus two new branches in `parseSubscript()` exactly mirroring the existing `DerefScalar` ones: `${ EXPR }{key}` / `${ EXPR }[idx]` build an `ArrowDeref` node with `EXPR` itself (unwrapped from the `SymbolicDeref`'s `left` field) as the ref to index — one level of deref total, exactly `EXPR->{key}`/`EXPR->[idx]`, NOT "scalar-deref EXPR, then subscript that." The rarer symbolic-reference-BY-STRING form (`${"name"}{key}`, meaning `%name`'s element when `EXPR` is a plain string rather than a real ref) isn't specially handled by this fix — it falls through to whatever `perl_deref_hash`/`perl_deref_array` already do when handed a non-ref argument (an existing, narrower, pre-existing limitation that this fix doesn't make any worse). Verified against real Perl for: the exact real-world repro (as a plain assignment AND directly as a function-call argument — the shape that originally surfaced as the hard parse error that found this), the array-ref form, a chained double-subscript (`${$nested}{'list'}[0]`), an LVALUE write through `${EXPR}{key} = ...`, and regression checks that plain `${EXPR}` with no subscript (both the true-ref and symbolic-by-string sub-cases) and the sigil-chain `$$name{key}`/`$$name[idx]` form (D63) are both completely unaffected. **Later fixed, not in this row:** the multi-key hash subscript (`$h{"a","b"}`, the `$;`-joined composite-key idiom, from `/usr/bin/callgrind_annotate`) in commit `dae3c35` (`Parser::parseHashKeySingle`, SUBSEP `\x1c`); the trailing comma before `}` as **D190** (`/usr/share/doc/cron/examples/crontab2english.pl`); chained `our` as **D191** (`/usr/bin/splain`). Tests: `tests/symbolic_deref_subscript_{smoke,deep}.pl`. |
| D189 | **regression guard (test-only)** | A byte-for-byte test pair for the `undef EXPR` **lvalue-clearing** behavior, kept as stable coverage after the D138 number was taken by an unrelated defect (`\&name == \&name` CODE-ref identity). Real Perl treats `undef $s` as a named-unary that undefines its target in place — NOT the same as `$s = undef` for arrays/hashes (which are a 1-element list), and a genuine scalar undefine — so `pidigits.pl`'s `undef $s` works, and `Text::ParseWords::parse_line`'s `undef $word` between fields must actually reset the accumulator (leaving it a no-op duplicates every field). perlc implements this via `NK::UndefFunc` in `Parser::parsePrimary()` (`src/parser.cpp`): `undef` followed by an lvalue starter (`$/@/%`) is parsed as `undef EXPR`, and codegen (`src/codegen.cpp`) desugars scalar `undef $s` through `Assign($s, undef)` → `perl_assign` (frees the old payload, sets the tag PERL_UNDEF), `undef @a` → `perl_array_clear`, `undef %h` → `perl_hash_clear`; a bare `undef` (no lvalue follow) stays the undefined value. `tests/d189_undef_smoke.pl` covers the four base shapes (scalar undefine, array emptied, hash emptied, undef-then-reassign); `tests/d189_undef_deep.pl` exercises the canonical Text::ParseWords accumulator-reset repro (`accumulate(5)` returns `"x"`, not `"xxxxx"`), undef-then-`.=`, undef-empties-array/hash, `undef` inside a bare block, string-payload reset, and a 300-iteration allocator-stress repeat. All output must match real perl byte-for-byte. |
| D190 | **FIXED 2026-10-15** | A trailing comma as the last statement of a block (`push @x, sprintf("%s", $a, $b,), }` with the comma immediately before `}`) was `unexpected token '}'`. Real Perl accepts it: a block's final statement needs no `;`, and a trailing comma is legal there. The unparenthesized list-argument loops (`print`, `push`, `unshift`, `sprintf`, `join`, `reverse`, `map`/`grep`, `system`, `chmod`, `open`, `unlink`, `pack`, `substr`, `splice`, List::Util `sum`/`min`/`max`/`uniq`/`first`/`any`/`all`/`none`/`reduce`, and the foreach-modifier list) now break on `}` *before* parsing the next argument, and only when the call is not parenthesized — so `push(@a, {k=>1})` still parses the hash. A trailing comma followed by another statement is still another argument (`push @x, "a", print "b"`), matching Perl. `push`/`unshift` as a sub's return value was already empty in perlc (real Perl returns the new length); the tests store into an `our` array inside the block and print the elements after the sub returns. `/usr/share/doc/cron/examples/crontab2english.pl` compiles. Tests: `tests/trailing_comma_block_{smoke,deep}.pl`. |
| D191 | **FIXED 2026-10-15** | `our $a = our $b = our $c = 7` (and `my $a = my $b = 4`) was `unexpected token 'our'`/`'my'`. `our`/`my` were only statements. `Parser::parseDeclExpr()` accepts `my`/`our` plus a scalar, array, or hash (not a parenthesized list) in expression position, stores the sigil-prefixed name the existing `emitExpr` `NK::My` case already expects, and parses the initializer with `parseAssign()` so the chain is right-associative and `or` stays outside (`our $z = 1 or die` does not die). `our => 1` and `$h{our}` stay string keys. List-form `my ($a, $b)` and `open my $fh` are unchanged. Found in `/usr/bin/splain`. The `print THITHER` line that script hit next is **D194**. Tests: `tests/our_chain_{smoke,deep}.pl`. |
| D192 | **FIXED 2026-10-15** | Computed typeglob assignment (survey-3 W27; older notes sometimes called it W16). `*$name = sub { ... }` and `*{$expr} = \&{expr}` were parse errors. Real Perl installs or replaces the sub under the runtime name, including a name that did not exist at compile time, and a closure keeps its captures. Parser: `*{EXPR}` without `{IO}` is `NK::Typeglob` with `sval="dyn"` (empty `sval` remains the D183 `{IO}` form); `*$scalar` is the same node; `\&{EXPR}` is `NK::RefSub` with `left` set. Runtime: a latest-wins table `s_dyn_subs` stores a cloned CODE value. `perl_call_sub_maybe_dynamic` is used instead of a direct LLVM call only when the program contains a computed glob assign (`dynamicGlobAssign_`); the same flag skips `tryEmitInline`, which would otherwise ignore the override. `perl_call_named_sub` / `_checked` consult the table first, so a brand-new name works. `perl_glob_assign_sv` installs a CODE ref under the exact name and, when the name has no `::`, also `pkg::name`. Other ref tags (`\$x`) still go through `perl_glob_assign`. `perl_code_ref_by_name` clones a dyn entry or wraps a compile-time sub. `print *$n` stringifies as `*main::hello` via `perl_dyn_glob_name`. Programs with neither a computed glob assign nor `\&{EXPR}` keep the old `::`-only method-table registration. Scope limits: a static `*NAME = \&sub` does not override a direct LLVM call unless the program also has a computed glob assign; `*$x{IO}` is not parsed; `\&{EXPR}` of a compile-time sub has no closure captures; a qualified name is not also installed under its bare trailing component. Config.pm stays native, so its own computed-glob import still does not run. `/usr/bin/ucfq` still fails later on `format` picture lines (`@<<<<<<`), an explicit non-goal. Tests: `tests/dyn_typeglob_{smoke,deep}.pl`. |
| D193 | **FIXED 2026-10-16** | Two heredocs in one expression (`cond ? <<'EOT' : <<'EOT'`, `<<'A' . <<'B'`, `print <<E1, <<E2`) were `unexpected token '.'`. `Lexer::readHeredoc` kept a single pending body and always started the next body on the line after the `<<` line, so a second `<<` on the same statement re-read the first body and left the pending position at the end of that first body. A second `<<` now starts where the previous pending body ended, and `pendingHeredocLines_` accumulates. The jump after the statement newline still skips every stacked body in one step. An empty delimiter and a digit-leading unquoted `1<<5` still return without touching the pending state, so the caller emits `LSHIFT`. Quoted vs unquoted delimiters (D176), `<< "EOT"` whitespace (D165), `<<~` indent (D104), and interpolation are unchanged. `__LINE__` on the statement stays the statement line. Found in `/usr/bin/perlbug` and `/usr/bin/perlthanks` line 1168. Both still fail later, at line 1217 (`unexpected token '^'`), on a `format STDOUT` picture (`^<<<<`). `format`/`write` is an explicit non-goal. Tests: `tests/double_heredoc_{smoke,deep}.pl`. |
| D194 | **FIXED 2026-10-16** | High-precedence `||` / `&&` / `//` with `print`, `say`, or `printf` on the right (`splainthis($error) || print THITHER $error`) was `unexpected token 'print'`. `parseLowOr` already accepted those keywords for low-precedence `or`/`and`; `parseOr` and `parseAnd` did not. Both loops now call `parseOrRhs()` and use that node as the RHS. The print is not wrapped in a block, so it does not push a scope. `CodeGen::emitShortCircuitRhs` runs a `PrintStmt`/`SayStmt`/`PrintfStmt` with `emitStmt` and returns `perlInt(1)`, which is what a successful print yields. The existing short-circuit IR still skips the RHS when the LHS decides the result, so `keep() || print` does not print and `drop() && print` does not print. The same return-1 path also covers the older `or print` form. `*THITHER = $flag ? *STDOUT : *STDERR` is not a `Typeglob` RHS, so it went through `perl_glob_assign`; a `PERL_FILEHANDLE` now aliases the destination glob's scalar slot to that stable handle (`perl_get_stdout` / `stderr` / `stdin`). `*OUT = *STDOUT` goes through `perl_glob_copy`, which does the same alias when the dest scalar is not already a filehandle. `print THITHER` then loads `perl_glob_get_scalar`. The static stdout cell is not freed. Found in `/usr/bin/splain` line 500, after `*THITHER = $standalone ? *STDOUT : *STDERR`. That script still fails later, at line 589 (`unexpected token '&'`), on `&$olddie if defined $olddie and ...`. Calling a code reference through `&$scalar` is a separate parse gap. Tests: `tests/or_print_{smoke,deep}.pl`. |
| D195 | **FIXED 2026-10-16** | A leading `::NAME` with no sigil (`::ZIP_LOCAL_HDR_SIG`, `\&::LocalHeader`, `::hello()`) was `unexpected token ':'`. It means `main::NAME`, including inside another package. It does not mean the current package. The lexer, once it has consumed the first `:`, emits one `IDENT` `"main::" + name` when the next character is `:` and the one after that starts an identifier. Further `::` segments are included (`::Foo::Bar`). A single `:` (ternary, label) stays `COLON`. `$::name` / `@::arr` / `%::hash` stay on the existing sigil path (D121). `::::foo` is unchanged. `use constant NAME` stores the bare name, so a `main::NAME` constant lookup with no further `::` falls back to that bare entry. A qualified name before a comma is a call (`ival = 1`), not an auto-quoted string. `\&::LocalHeader` is `NK::RefSub` named `main::LocalHeader`. `definedSubName` resolves that to the bare `LocalHeader` LLVM function when the qualified function does not exist and the rest of the name has no `::`. That resolution is used for `\&name`, list-context calls, and `emitCall`. An exact qualified function wins when both exist. `perl_call_sub_maybe_dynamic` still receives the original name. Found in `/usr/bin/zipdetails` line 171, inside `{ package Signatures; ... ::ZIP_LOCAL_HDR_SIG, [ \&::LocalHeader, ... ] }`. The constants and `sub LocalHeader` are in `main`. That script still fails later, at line 2576 (`unexpected token ','`), on unparenthesized `return '', '', 0`. Tests: `tests/colon_colon_name_{smoke,deep}.pl`. |
| D196 | **FIXED 2026-11-04** | **Element stores through a REF-shaped base silently dropped the value, corrupting the ref.** Two shapes, both silent-wrong-data (no crash): (1) `sub fill { my ($z) = @_; $z->[0] = [1,2]; }  fill(\@a);` — storing a pair/literal-array value through a promoted `@_` param (or any scalar holding a ref: `my $r = \@a; $r->[0] = [1,2];`) stored NOTHING into `@a`; (2) `$wi->[$i] = cadd(...)->[0]` — a scalar PROJECTION (`->[0]` on a 2-elem result) stored a bogus pair instead of the projected scalar. Shape (1) root cause: every scalar-rooted `$ref->[idx] = val` store routes through `emitScalarRootedAutovivAssign`'s final `perl_array_set_row(base=REF PV, idx, val)` and the Stage-35 pair fast path's fallback (`tryStoreCplxPair`, `src/codegen.cpp`) calls the same function; `perl_array_set_row`'s Stage-35 pack-convert branch (`cplx_row_maybe_convert`) rewrote the ref PV in place (REF → CPLX_ROW, `src/runtime.c`), so the store landed in a detached CPLX_ROW and the outer `@a` stayed empty. Found via `bench/mbs.pl`: `fill_z` fills rows through exactly this shape, so `@z` stayed empty and the entire mbs benchmark ran its 80×N² iterations on undef/0 rows (compiled binary printed `sample abs(z[0,0])=0.000000`, perl prints `2.000000`) — mbs's historical perlc timings measured a degenerate workload. **Fix:** `perl_array_set_row` dereferences REF_SCALAR/REF_ARRAY/REF_HASH bases to the outer container first and stores via `perl_array_set` (row-shaped PVs keep the packed paths unchanged). Also removed `emitPackedPairComponents`'s `ArrowDeref` RHS branch, which treated any `$x->[i]` RHS as a pair read via `tryLoadCplxPairF64` — indistinguishable at compile time from a scalar projection and equally wrong for it; those RHS now take the general store path, which handles both. **Not fixed here (pre-existing, logged):** chained arrow projection onto a call result — `cadd(...)->[0]` returns the call's arrayref element (a LIST-index read) instead of projecting the scalar, because `emitExpr`'s ArrowDeref case treats `NK::Call` bases as list-index sources (`(f())[0]` semantics) — use a temporary (`my $t = cadd(...); $x->[0] = $t->[0];`) which is correct today. Verified against real Perl for: the exact `fill`-through-`@_`-ref repro (pair stores land in the outer array, `scalar(@a)` correct), `my $r = \@a; $r->[0] = [1,2]`, a cloned-arrayref RHS through the same route, alias consistency under later writes through a second alias, the mixed fill+iterate pattern (borrowed row PVs updated in place), hash-element and array-element bases unchanged, scalar RHS through refs unchanged, the D98 flat-store path unchanged (no ref conversion), and `bench/mbs`-shaped fill+iteration end-to-end. `make test-all` 607/607 PASS (605 prior + 2 new). Tests: `tests/ref_base_pair_store_{smoke,deep}.pl`. |
| D186 | **FIXED 2026-10-02** | A narrow, pre-existing scope-tracking bug originally found (but not root-caused) while writing D184's deep test, reproducing identically with the plain `for` keyword (nothing to do with D184's `foreach` fix itself): reusing the exact same loop-variable name across three sibling top-level `my` declarations in a specific sequence caused the LAST loop's body to silently never execute — no crash, no error, just missing output. Minimal repro: `for (my ($i, $j) = (0, 10); $i < 3; $i++, $j--) { print "multi=$i,$j\n"; } my $i = 0; foreach (; $i < 2; $i++) { print "noinit=$i\n"; } for (my $i = 0; $i < 2; $i++) { print "for_cstyle=$i\n"; }`. Root-caused by emitting `--emit-ir` for the repro and inspecting the generated LLVM: the THIRD loop's own `my $i = 0` correctly created a fresh, scope-local `PerlValue*` (used correctly by the loop BODY for printing/incrementing) — but the loop's CONDITION check (`$i < 2`, both at loop entry and at the end of every iteration) loaded from `@g.i`, the OLD global created by the second block's unrelated top-level `my $i = 0;`, not the new local at all. Traced to `tryEmitI1Cond()`'s `tryFileGlobalI64` fast path (`src/codegen.cpp`, Stage 26a — lets a `VAR < literal`-shaped condition skip full `PerlValue` boxing when `VAR` is a file-scope global) indexing `fileScalarGlobals_` directly by bare name, with no check at all for whether a NEARER lexical scope (the loop's own fresh `my $i`) shadows that name — unlike the general `lookupVar()`/`lookupIntVar()`/`lookupFloatVar()` resolution paths used everywhere else, which already correctly walk `scopes_`/`intScopes_`/`floatScopes_` innermost-first before ever falling back to the file-global map. Fixed by having `tryFileGlobalI64` check all three scope-stack maps for an existing entry under the same bare name first, bailing out of the fast path (falling through to the always-correct general `emitExpr` path) whenever one is found. Verified against real Perl for: the original three-declaration repro, the simplest possible two-declaration shadowing shape, a shadowing case deliberately chosen so the stale outer value would make the condition immediately false (reproducing the exact silent-zero-iterations failure signature), shadowing inside a `sub` (confirmed a legitimate, different case — a sub's free-variable read of an outer file-scope global with NO local `my` of its own — still correctly resolves to the outer global, only an actual same-named local `my` triggers the bail-out), and a regression check that the ordinary non-shadowed fast path (the common case this optimization exists for) is completely unaffected. Tests: `tests/loop_var_shadow_{smoke,deep}.pl`. |
| D185 | **FIXED 2026-10-02** | The diamond-glob `<PATTERN>` syntax and the plain `glob()` builtin didn't brace-expand `{a,b,c}` alternation at all — `<*.{gz,txt}>` only ever matched the literal, never-found filename `"*.{gz,txt}"` (silently empty), instead of real Perl's default brace-expansion behavior (`glob()`/`<PATTERN>` brace-expand without needing any extra flag or `File::Glob` import — confirmed directly against real Perl). Found via a real `/usr/bin/helpztags` script: `foreach my $file (<*.{gz,txt,??x}>) { ... }`. Needed two independent fixes: (1) the lexer's diamond-glob safe-character allowlist (`src/lexer.cpp`, the same `globSafeChars` string D173 widened for quote characters) didn't include `{`/`}` at all, so a pattern containing them aborted the guarded second-scan early and fell back to a bare `TK::LT` token — a confusing parse error well before the glob call was ever reached; (2) `perl_glob_val()` (`src/runtime.c`, the runtime behind both the plain `glob()` builtin and `<PATTERN>`) only ever passed `GLOB_TILDE` to the underlying `glob(3)` call, never `GLOB_BRACE` — `File::Glob::bsd_glob`'s own flag-translation layer (D157) already knew how to honor `GLOB_BRACE` when explicitly requested via its FLAGS argument, but the plain unflagged builtin had no way to turn it on at all. Fixed by adding `{`/`}` to the lexer's allowlist and unconditionally OR-ing `GLOB_BRACE` into `perl_glob_val`'s `glob(3)` flags (matching real Perl's always-on default, not an opt-in). Verified the `{`/`}` lexer addition doesn't regress ordinary hash-element comparisons immediately after a `<` (`$h{k} < 5 && $x > 2`-shaped code, already guarded by the pre-existing `ltAfterVal` check) with a dedicated regression case. Verified against real Perl for: two-way and three-way brace alternation via both `<PATTERN>` and `glob()`, a brace pattern with no matches (empty list, not a glob(3) error), and regression checks for a non-brace pattern and the hash-comparison case. Tests: `tests/glob_brace_{smoke,deep}.pl`. |
| D184 | **FIXED 2026-10-02** | Real Perl's `for` and `foreach` keywords are full synonyms, including the C-style three-clause form (`foreach (init; cond; step) { }`, not just the more common `foreach VAR (LIST)` form) — only `for` ran the lookahead that scans ahead for a top-level `;` inside the parens to distinguish the C-style parse from the list/foreach-variable parse; `KW_FOREACH` went straight to the list-form parse unconditionally, so a `;` inside its parens surfaced as a confusing "expected ) but got ';'". Found verbatim, the identical C-style-via-`foreach` shape, in **two separate real scripts in the same survey**: `/usr/share/doc/ppp/examples/scripts/lcp_rtt_dump` (`foreach (my $i= 0; $i < @{ $s->{data} }; $i++) { ... }`) and `/usr/lib/llvm-22/libexec/ccc-analyzer` (`foreach (my $i = 0; $i < scalar(@ARGV); ++$i) { ... }`) — strong evidence this is a real, if uncommon, stylistic choice rather than a one-off. Fixed by extracting `parseFor()`'s entire post-keyword body (the C-style lookahead/parse plus the list-form fallback) into a new shared `Parser::parseForOrForeachCommon(int line)`, called identically from both `parseFor()` (after consuming `KW_FOR`) and `parseForeach()` (after consuming `KW_FOREACH`) — zero duplicated logic, and the existing C-style codegen path (`NK::For`) is completely unchanged since both keywords now produce the identical node. Verified against real Perl for: the basic C-style form spelled with `foreach`, a multi-clause comma-separated init/step (`foreach (my ($i,$j) = (0,10); $i<3; $i++,$j--)`), `next`/`last` inside it, an omitted init clause, and regression checks that plain `for(;;)`, `foreach VAR (LIST)`, bare `foreach (LIST)` (implicit `$_`), and `foreach VAR (LIST) { } continue { }` are all unaffected. **Found, not fixed, while writing this test**: **D186** (a narrow, unrelated scope-tracking bug triggered by reusing the same loop-variable name across three sibling `my` declarations — reproduces with plain `for` too). Tests: `tests/foreach_cstyle_{smoke,deep}.pl`. |
| D182 | **FIXED 2026-10-02** | Bare `$+` (the "last bracket match of the last successful search pattern" special variable, distinct from the already-working `%+` named-capture hash, `$+{name}`) was not implemented at all — a bare expression gave undef, and `"$+"` inside a string stayed completely literal. Found as a side effect of D175's `$]` investigation, logged but not fixed there since it wasn't what that script needed. Needed the same two-independent-systems fix D175 did: (1) `Parser::parsePrimary()` already had a dedicated single-token branch for `$+` (`cur().text == "+"`, mirroring `$]`'s identical convention) but it only ever built a plain, never-written-to scalar variable instead of reading the actual match state; (2) the separate, raw-text-based string-interpolation scanner (`Parser::parseStringInterp`) had a case for the subscripted `$+{name}` form but none at all for the bare variable, so it fell through to plain literal text. Fixed both call sites to route through a new `perl_get_dollar_plus()` (`src/runtime.c`), which scans the existing `perl_captures_[]` array — already fully populated by every successful match for `$1`..`$9`, just never read this way before — from the highest index down for the first non-NULL entry. This is exactly "the highest-numbered group that actually participated": a later, non-participating optional group (`(a)(b)?` matching `"a"`) is correctly skipped since `install_match_captures()` already leaves a non-participating slot `NULL`. Also had to extend `scanMatchGlobalUse()` (the whole-program pre-pass that decides whether populating match captures is even worth the cost) to treat a bare `$+` as a capture-user requiring that population, the same way it already did for `%+` — without this, `$+` would silently read stale/empty capture state in a program that uses no other `$1`-style variable. Verified against real Perl for: bare and interpolated forms, the non-participating-group case, a full-match case, and regression checks that `%+`'s subscripted named-capture form and `$&` are both unaffected. Tests: `tests/dollar_plus_{smoke,deep}.pl`. |
| D183 | **FIXED 2026-10-02** | `*{EXPR}{IO}` — the deref-glob form of D177's bareword `*NAME{IO}` (e.g. `*STDERR{IO}`), on an arbitrary expression (a glob-ref like `\*STDOUT`, or a lexical filehandle variable) instead of a literal bareword name — was a hard "unexpected token '\*'" parse error. Explicitly scoped out of D177 at the time: no real script surveyed needed it, and this codebase's typeglob model has no general multi-slot glob representation to select a named slot from on an arbitrary glob value. Fixed the same way as D177, generalized one level: `Parser::parsePrimary()` now recognizes `*{EXPR}{IO}` (a `*` immediately followed by `{`, as opposed to D177's bareword-`*NAME` case) — it parses the inner `EXPR`, requires and consumes the trailing `{IO}` subscript exactly as D177 does (still the only slot supported), and builds the existing `NK::Typeglob` node but with `EXPR` stored in its `left` field (otherwise unused — the bareword form only ever sets `name`). A new runtime helper, `perl_resolve_glob_io()` (`src/runtime.c`), resolves whatever `EXPR` evaluates to at actual runtime: if it's a scalar-ref (the shape `\*STDOUT` produces — `perl_ref_scalar` wrapping the already-resolved `STDOUT` filehandle value), it unwraps to the target via the existing `perl_deref_scalar()`; otherwise (an already-bare filehandle value, e.g. from `open(my $fh, ...)`) it passes straight through unchanged — covering both representations this codebase's filehandle model can produce without needing to know at compile time which one a given `EXPR` will be. Verified against real Perl for: `\*STDOUT` passed directly, a lexical scalar holding that same ref, a genuinely `open`ed lexical filehandle (write then read back the file to confirm actual I/O, not just that the call didn't crash), and regression checks that D177's bareword `*NAME{IO}` and plain bareword `*NAME` (no subscript at all) are both unaffected. Tests: `tests/typeglob_deref_io_{smoke,deep}.pl`. |
| D180 | **FIXED 2026-10-02** | `sort({ BLOCK } LIST)` — the whole `sort` call, comparator block included, wrapped in one single set of parens (e.g. `sort({ version_cmp($a->[0], $b->[0]) * $sign } @versions)`) — was a hard "expected ) but got '@'" parse error. `sort`'s existing `{ ... }`-vs-`{ $a <=> $b }` comparator-block detection (`Parser::parsePrimary()`'s `KW_SORT` case) only ever looked at the token immediately following the `sort` keyword itself — a leading `(` sent it straight into the ordinary `sort(LIST)` parenthesized-list path, which then choked the moment it hit the unexpected `{`. Found while triaging a leftover candidate noted during D178/D179-era survey work (confirmed broken via a `podebconf-report-po`-shaped repro: `sort({ $a->[0] <=> $b->[0] } @versions)`). Fixed by peeking past a leading `LPAREN` for an immediately-following `LBRACE` (restoring position if it's a plain `sort(LIST)` instead), then closing the matching outer `RPAREN` at every one of the `sort` block's several return points via a small `finishSort()` helper — the comparator-block/subname-detection and LIST-collection logic beneath it are completely unchanged, since the LIST-collection path's existing `RPAREN`-is-a-stop-token checks (added for D150) already do the right thing once the outer paren has been peeked past. **Found and fixed in the same pass, directly adjacent on the codegen path just touched**: `sort { ... } 9` — sorting a single bare scalar literal with no array variable at all, with or without the new paren-wrap — silently sorted an EMPTY list instead of the one element. Root cause: `case NK::SortFunc`'s codegen (`src/codegen.cpp`) only ever calls `emitArrayPtr(*n.left)` for the "LIST-EXPR" fallback shape and uses whatever it returns (or null) directly as the input array, with no fallback for a non-list-producing expression — unlike the sibling `n.args` multi-element path just below it, which already falls back to `perl_array_push`-ing a bare scalar's `emitExpr` result when `emitArrayPtr` can't expand it. Fixed by adding the identical fallback (`perl_array_new` + one `perl_array_push`) for the `n.left` case. Verified against real Perl for: the exact real-world shape (object array, numeric comparator closing over an outer `$sign` variable), ascending/descending array-of-arrays, plain numeric list, the single-bare-literal case (both bare and paren-wrapped), and a regression check that unparenthesized `sort { ... } LIST`, plain `sort(LIST)`, and `sort(keys %h)` are all unaffected. Tests: `tests/sort_wrapped_paren_{smoke,deep}.pl`. |
| D181 | **FIXED 2026-10-02** | `require v5.8.1;` (Perl's `v`-prefixed dotted-decimal VERSION form, lexing as `IDENT "v5"` `DOT` `INT "8"` `DOT` `INT "1"`) was a hard "unexpected token '.'" parse error — `require`'s VERSION-argument handling (`Parser::parsePrimary()`'s `KW_REQUIRE` case) only ever recognized a plain `FLOAT`/`INT` form (`require 5.008;`), falling through to the generic module-name path for anything starting with an `IDENT` token, which then had no idea what to do with the trailing `.8.1`. Found while triaging the same leftover-candidate list as D180 (confirmed broken via a direct repro). Fixed by recognizing a leading `v`+digit identifier (mirroring the existing, already-correct `use v5.36` version-bundle detection just above it in the same file) and consuming any trailing `.NUMBER` components as a no-op — identical in spirit to the pre-existing numeric-`VERSION` handling, which is likewise a pure parse-time no-op with **no runtime version check at all** (a pre-existing, documented scope limit, not newly introduced here: real Perl dies at runtime for an unsatisfiable VERSION on an older host, e.g. `require v10;` against a v5.44 Perl, while perlc silently accepts any VERSION form unconditionally). Verified against real Perl for: a three-part dotted `v`-VERSION (`v5.8.1`), a two-part form (`v5.36`), a bare single-component form (`v5`), and regression checks that the pre-existing plain-numeric VERSION form (`require 5.008;`) and ordinary module-name `require POSIX;` are both unaffected. Tests: `tests/require_vversion_{smoke,deep}.pl`. |
| D179 | **FIXED 2026-10-02** | `not` nested inside a tighter-binding expression (e.g. `$a && not $b`) was a hard "unexpected token 'not'" parse error. `not` was only ever reachable at the very bottom of this codebase's precedence chain — `Parser::parseLowNot()`, deliberately placed below even assignment, matching real Perl's genuinely very low `not`/`and`/`or` precedence — with no case for it anywhere higher up the chain (`parsePrimary()` and everything that calls down to it). Real Perl's `not`, despite that genuinely low precedence, is ALSO usable as a prefix operator wherever a term/operand is expected: when nothing textually follows for it to (loosely) absorb to its right, `not $b` becomes a complete, self-contained operand — so `$a && not $b` parses exactly as if written `$a && (not $b)`, even though `&&` binds tighter than `not` in the abstract. Without a case for `KW_NOT` reachable from `&&`'s own right-operand parsing (which calls down through the precedence chain to `parsePrimary()` for its operand), the parser had no way to recognize a bare `not` appearing there at all. Found via a real `/usr/bin/podebconf-report-po` script: `if ($LANGUAGETEAM_ARG && defined $CALL && not $CALL_WITH_TRANSLATORS)`. Fixed by adding a `KW_NOT` check directly in `parsePrimary()` that delegates to the exact same `parseLowNot()` logic the statement-level case already uses (`advance(); return makeUnary("!", parseLowNot(), line);`), letting `not`'s own existing (and already correct) recursive-descent handle any further nesting (`not not $x`, etc.) unchanged. **Two guards were needed** to avoid regressing pre-existing, already-correct behavior: (1) skipped entirely when `inKeyContext_` is set, so `$h{not}` (a hash subscript) keeps treating `not` as the literal string key "not", matching every other keyword's existing bareword-key behavior there; (2) skipped when the token immediately after `not` is `=>`, preserving the existing, separately-implemented `not => 1` auto-quote special case (real Perl quotes every bareword — including its own keywords — immediately before a fat comma) that `parseLowNot()`'s own top-level check already handles for the statement-level case. Verified against real Perl for: `&&`/`||` with a trailing `not`-prefixed operand, a leading `(not $x) && ...` form, a three-term `&&` chain ending in `not` (the exact real-world shape), the `not => value` auto-quote regression, and plain statement-level `not EXPR` (both as a standalone expression and as an `if` condition) remaining completely unaffected. Tests: `tests/not_nested_expr_{smoke,deep}.pl`. |
| D178 | **FIXED 2026-10-02** | `die`/`warn LIST` — a comma-separated multi-argument form with no surrounding parens (`warn "a\n", "b\n", "c\n";`) — was a hard "unexpected token ','" parse error. `Parser::parseDieWarnBody()` (shared by both `die` and `warn`'s parsing) only ever parsed a SINGLE expression via `parseLowNot()`, with no comma-continuation loop at all — unlike `print`/`push` and every other genuinely LIST-taking builtin in this codebase, which all handle a comma-separated argument list. Found via a real `/usr/bin/geteltorito` script's multi-line `warn "...", "...", "...";` call inside its `usage()` sub. The natural-looking fix — wrapping the extra comma-separated arguments in an `NK::ArrayLit` node, mirroring the generic expression-statement fallback's own comma-continuation handling — would have been semantically WRONG here: `NK::ArrayLit`'s existing scalar-context `emitExpr` case means "evaluate every element for its side effects, but the VALUE of the whole expression is only the LAST element" (correct for a true comma-OPERATOR expression, e.g. `$x = (f(), g(), h())` evaluates to `h()`'s result) — but real Perl's `die`/`warn LIST` instead JOINS every list element together with NO separator and dies/warns with the whole concatenated string, exactly like a multi-argument `print` does, not just the last element. Fixed instead by having the parser build a left-associative STRING-CONCATENATION chain (the `.` operator) directly out of the comma-separated arguments as it parses them (`msg = makeBin(".", msg, parseLowNot(), line)` per additional comma) — the existing `.` operator's codegen already stringifies each operand and concatenates correctly, so this needed zero codegen changes at all, purely a parser-level fix reusing machinery that was already fully correct and tested for an unrelated purpose. Verified against real Perl for: a 3-argument `warn` (the exact real-world shape, each argument its own string literal ending in `\n`), a 3-argument and a 5-argument `die` inside `eval {}` (checking the resulting `$@` is the correctly-joined string), a multi-argument `die`/`warn` where one of the arguments is a variable rather than a string literal (mixed literal/variable list, the real-world geteltorito shape), and — critically — a regression check that D102's single-argument `die REF` behavior (preserving the actual reference in `$@`, not stringifying it) is completely unaffected, since the new comma-continuation loop only ever engages when there's an actual trailing comma to consume. Tests: `tests/die_warn_list_{smoke,deep}.pl`. |
| D177 | **FIXED 2026-10-02** | `*NAME{IO}` (the IO slot of a typeglob — CLAUDE.md's own "Known remaining gaps" table had long listed this as a documented, not-yet-implemented limitation, distinct from a genuine newly-discovered defect) was a hard "expected ) but got '{'" parse error. Most commonly seen passing a bareword filehandle like `STDERR`/`STDOUT` to a sub expecting a real filehandle value as an argument: `usage(*STDERR{IO});`. Found verbatim — the identical idiom — in **three separate real scripts** across two different surveys: `/usr/bin/linux-version`, `/usr/lib/emacsen-common/emacs-package-remove`, `/usr/bin/linux-run-hooks` — strong evidence this is a genuinely common real-world idiom, not an obscure corner case. `src/parser.cpp`'s `*NAME` expression-start handling (`parsePrimary()`) built the `NK::Typeglob` node and returned immediately, with no check at all for a following `{IO}` subscript, so that `{` token was left completely unconsumed, surfacing as a parse error at whatever used the typeglob expression next (typically the enclosing function call's own `)`). Fixed as a pure parser-level no-op: perlc's typeglob model already resolves a bare `*NAME` for a known glob/FH name directly to the underlying filehandle value (see `emitExpr`'s existing `case NK::Typeglob`, which special-cases `STDOUT`/`STDERR`/`STDIN` and any other registered glob name) — `{IO}` immediately after a bareword `*NAME` doesn't need to select anything different from what the bare typeglob already produces, so the fix simply recognizes and consumes-and-discards the `{IO}` subscript tokens (`{`, the bareword `IO`, `}`) right after building the `NK::Typeglob` node, keeping the exact same node unchanged. **Scoped out** (not found in any real script surveyed, and a separate, more advanced feature): `*{EXPR}{IO}` — the symbolic/deref-glob form on a non-bareword expression, e.g. a lexical filehandle variable (`*{$fh}{IO}`) — this codebase's typeglob model has no general "multiple named slots on an arbitrary glob expression" representation to select from, only the special-cased bareword-name resolution the existing `NK::Typeglob` codegen already does; confirmed real Perl supports this deref form too, but it wasn't what any of the three real scripts actually needed. `{FORMAT}` and other typeglob slots remain out of scope as before. Verified against real Perl for: `*STDOUT{IO}` passed directly as a function call argument (alone, and combined with other arguments around it — the exact real-world shape), and `*STDOUT{IO}` assigned to a variable first and used through that. Updated CLAUDE.md's pre-existing "Known remaining gaps" table row to reflect the bareword form now working. Tests: `tests/typeglob_io_slot_{smoke,deep}.pl`. |
| D176 | **FIXED 2026-10-02** | A QUOTED heredoc delimiter containing characters other than letters/digits/underscore (`<<'!END!'`, `<<"TAG WITH SPACES"`) was a hard "unexpected token '<<'" parse error. `src/lexer.cpp`'s `readHeredoc()` scanned the delimiter name with the SAME rule for both the bareword (unquoted) and quoted forms — `while (isalnum || '_') delim += ...` — but real Perl only enforces that bareword-identifier restriction for the unquoted form; a QUOTED delimiter (`'...'`/`"..."`) may contain any character at all up to the matching closing quote (confirmed directly: `<<'!END!'` and `<<"TAG WITH SPACES"` both work in real Perl). Found recurring across two separate real-script surveys in the SAME real file both times — `/usr/lib/x86_64-linux-gnu/perl-base/Config_heavy.pl`, part of Perl's own generated `Config.pm` support files shipped on this very system, not a third-party script: `our $summary = <<'!END!';`. Fixed by giving the two forms separate scan rules: when a quote character was consumed just before (the pre-existing `quote` local already tracks this), scan up to the matching quote or end-of-line instead of restricting to alnum/underscore; the unquoted bareword form is completely unchanged. Verified against real Perl for: a punctuation-only quoted delimiter (`!END!`), a double-quoted delimiter containing literal spaces (`TAG WITH SPACES`), the indented `<<~` form combined with a punctuation-only quoted delimiter, interpolation still working correctly inside a double-quoted punctuation-delimited heredoc, single-quoted punctuation delimiters correctly NOT interpolating (matching ordinary single-quote-string semantics), and regression checks that plain bareword-identifier delimiters (both quoted and unquoted) are completely unaffected. Tests: `tests/heredoc_punct_delim_{smoke,deep}.pl`. |
| D175 | **FIXED 2026-10-02** | `$]` (the "oldstyle" decimal Perl version number — distinct from `$^V`'s `"v5.44.0"` dotted-string form) was not implemented at all, not just missing from string interpolation — a bare `my $v = $];` silently gave undef/empty, and `print $];` printed nothing. Found via a real `/usr/bin/gprofng-display-html` script: `my $perl_current_version = version->parse ("$]")->normal;`. Needed two completely independent fixes, since this codebase has two separate systems that both need to recognize a given special punctuation variable. (1) The main lexer/parser: `$]` is meant to lex as a SINGLE mutated `TK::SCALAR` token (its own `.text` field becomes `"]"`, replacing the bare `"$"` — mirroring the pre-existing `$+` convention in `src/lexer.cpp`, as opposed to `$!`'s different convention of leaving the punctuation character to lex as its own separate token kind, e.g. `TK::NOT`, which `src/parser.cpp` then checks for by KIND after the sigil). `src/parser.cpp`'s `parsePrimary()` needed an explicit `cur().text == "]"` check placed *before* the generic `advance(); /* skip $ */` + "read the next token as the name" fallback — that generic path assumes a second token always follows the bare `$`, which isn't true for this single-token form, so without the dedicated check the next *unrelated* token (e.g. a `;`) silently got treated as if it were the variable's name. (2) The STRING INTERPOLATION scanner (`Parser::parseStringInterp`, reached via `parseInterpString`) is a wholly separate, raw-text-based system that doesn't go through the main lexer/parser at all — it has its OWN hardcoded list of recognized special single-character variables (`$.`/`$,`/`$\`/`$&`/`$!`/`$/`), and `]` was simply missing from it, so `"$]"` inside a double-quoted string stayed completely literal (the two literal characters `$` and `]`) even after fix (1) made the bare, non-interpolated form work correctly. Both fixed: a new `perl_get_dollar_rbracket()` runtime function (a plain string constant, `"5.044000"`, matching the existing `$^V` convention exactly — and incidentally correcting `$^V`'s own previously-stale hardcoded `"5.42.0"` to the real installed host perl's actual `"v5.44.0"`, found to already be wrong while implementing this and not covered by any pre-existing test) is now wired into both the bare-expression path (`src/codegen.cpp`'s `case NK::ScalarVar`) and reachable identically via interpolation. Verified against real Perl for: bare expression, `print $], ...`, string interpolation alone and combined with other text, numeric coercion (`$] + 1` giving the correct `6.044`, confirming perlc's generic string-to-number coercion handles the dualvar-like value correctly with no special numeric storage needed), and that the fix doesn't regress `$+`'s pre-existing (and, it turns out, *also independently broken* — found as a side effect of this investigation but not fixed here, since it wasn't what the real script needed and is a separate, narrower-impact gap) sibling single-token convention. Tests: `tests/dollar_rbracket_{smoke,deep}.pl`. |
| D174 | **FIXED 2026-10-02** | `q(...)`/`qq(...)`/`qx(...)` with a true BRACKETING delimiter pair — `()`, `[]`, `<>`, where the open and close characters differ, as opposed to a symmetric delimiter like `/` or `|` — did not track nested depth at all: `qq(hello (world) foo)` stopped at the FIRST `)` encountered (the one belonging to the inner, nested `(world)`), not the matching outer one, running the rest of the intended string content out into the surrounding code as a hard parse error. The pre-existing `qq{...}` form (braces specifically) already handled this correctly via its own separate, hand-rolled scanning loop in `src/lexer.cpp` with its own depth counter — but every OTHER delimiter (including `()`/`[]`/`<>`) routed through the shared `readString()` helper instead, which only ever received the single CLOSE character as its `delim` parameter and had no concept of a distinct opening character to count nested occurrences against, so it simply stopped at the first occurrence of the close character, full stop. Found via a real `/usr/bin/ucfq` script: `qq($main::MYNAME $main::VERSION\n\tCopyright (C) 2002-2024 )` — an unescaped, entirely ordinary nested `(C)` inside a `qq(...)`-delimited string, not an exotic edge case. Fixed by giving `readString()` (`src/lexer.cpp`/`src/lexer.h`) an optional `openDelim` parameter (default `0`, preserving existing behavior for the three symmetric-delimiter call sites — `"`, `'`, and the backtick — which have no opening/closing distinction to track); when `openDelim` is given and differs from the close character, the existing scan gains the identical depth-increment/decrement logic the brace scanner already used, and is passed at both of the two non-brace bracketing call sites that needed it: the shared `q`/`qq` delimiter dispatch and the `qx` delimiter dispatch (D161's qx feature, which mirrors `qq`'s own delimiter handling and inherited the identical gap). Verified against real Perl for: `()`, `[]`, and `<>` delimiters, a DOUBLY-nested case (`q(a (b (c) d) e)`) to confirm genuine depth counting rather than a one-level special case, interpolation still working correctly inside a nested-paren `qq(...)`, and regression checks that the pre-existing brace form and the simple (non-nested) single-pair case for every delimiter type are completely unaffected. Separately confirmed (not a bug, no fix needed): `m(...)`/`s(...)`-style regex delimiters already handle unescaped nested parens correctly via an entirely different, pre-existing code path (regex content's own capture-group parens are extremely common, so this was presumably already exercised and fixed long before this session). Tests: `tests/qq_nested_delim_{smoke,deep}.pl`. |
| D173 | **FIXED 2026-10-01** | Diamond-glob `<PATTERN>` (D164) never variable-interpolated its pattern text at all — D164's own write-up had explicitly claimed this matched real Perl ("the pattern text is a literal, not variable-interpolated"), but that claim turns out to have been wrong/under-verified: real Perl always interpolates the text between `<` and `>`, confirmed directly against the real installed perl (`my $dir="/tmp"; my @f = <$dir/*.txt>;` globs `/tmp/*.txt`, giving real matching files — not the literal, nonexistent path `"$dir/*.txt"`). Found via a real `/usr/sbin/update-rc.d` script using the explicit quoted form: `my @links=<"$dpkg_root/etc/rc[S12345].d/S[0-9][0-9]$scriptname">;`. That quoted form ALSO needed a separate fix first: `src/lexer.cpp`'s glob-pattern safe-character allowlist (added in D164, deliberately narrow to avoid misparsing ordinary `<`/`>` comparisons) didn't include `"`/`'` at all, so the scan aborted immediately on the opening quote, falling back to a bare `TK::LT` token and a confusing "unexpected token '<'" parse error — fixed by adding both quote characters to the allowlist. With that unblocked, the actual interpolation fix: both `src/codegen.cpp` sites (`case NK::Readline` in `emitExpr` for scalar context, and the identical check in the list-context `NK::Readline` handling) were passing the raw, uninterpreted pattern text straight to `perl_alloc_string`/`perl_glob_val(_scalar)` as a compile-time constant. Fixed by routing the text through `Parser::parseInterpString()` — the exact same interpolation scanner ordinary `"..."` string literals use — before evaluating it with `emitExpr()` to get the real runtime pattern string. A single matching layer of surrounding `"..."`/`'...'` is stripped first when present: verified directly against real Perl that this is pure `<...>`-delimiter syntax, not pattern content, to the point that even a *single-quoted* `<'...'>` form still has its contents interpolated (confirmed experimentally — the diamond-glob form doesn't carry the usual "single quotes mean no interpolation" distinction ordinary Perl string literals have). The scalar-context site re-runs the interpolation fresh on every call (required correctness, not just convenience: `perl_glob_val_scalar`'s own "did the pattern change since the last call" check needs the actual current interpolated value each time). Verified against real Perl for: the unquoted form, the double-quoted form (the exact real-world update-rc.d shape), the single-quoted form, a pattern built from an interpolated variable combined with a literal glob bracket-class metacharacter, scalar-context one-match-per-call iteration continuing to work correctly after the interpolation change, a pattern that interpolates to a zero-match path (empty list, not an error), and a regression check that a purely literal (non-interpolated) pattern is completely unaffected. One narrow, pre-existing, and deliberately out-of-scope interaction found while writing the deep test: `"$name[0-9]"` inside an interpolated string is real Perl's own array-element-subscript syntax (`@name` indexed by the expression `0-9`), not "literal scalar `$name` followed by a literal bracket-class glob metacharacter" — this is a general interpolation-scanning ambiguity that has nothing to do with diamond-glob specifically, so the deep test avoids that exact adjacency rather than trying to fix it. Tests: `tests/diamond_glob_interp_{smoke,deep}.pl`. |
| D172 | **FIXED 2026-10-01** | `last`/`next`/`redo` used as an EXPRESSION — most commonly the trailing operand of a comma expression immediately followed by an `if`/`unless` modifier (`$x = EXPR, last if COND;`) — was a hard "unexpected token 'last'/'next'/'redo'" parse error. Found verbatim — the identical source line — in two real scripts: `/usr/bin/perlbug` and `/usr/bin/perlthanks`, both containing `$sendmail = $_, last if -e $_;` inside a `_probe_for_sendmail()` helper. Root cause: `last`/`next`/`redo` were only ever recognized at full-statement dispatch (`Parser::parseStmt()`), with no case in `Parser::parsePrimary()` (general expression parsing) — so a bare `last`/`next`/`redo` appearing as a comma-expression operand (a position `parsePrimary` must also cover — `EXPR, EXPR, ...` as a single expression-statement, parsed via a generic comma-continuation loop whose elements each go through `parsePrimary`'s call chain) was unparseable. Fixed by adding three dispatch lines to `parsePrimary()`, reusing the existing `parseLastNextRedoBody()` helper the statement-level dispatch already calls (optional `LABEL`, no leading keyword/trailing `;` of its own) — the AST node produced is identical either way, so no codegen changes were needed for the *parsing* half of this fix. **Found while verifying this fix, a second and more serious defect**: once parseable, `last` and `next` (unlike `redo`, which already worked correctly) silently did **not** actually break or continue the loop at all when reached this way — confirmed directly with an iteration counter (`for (...) { $iters++; $x = ..., last if COND; }` ran all iterations instead of stopping early) and, for `next`, with a marker showing code after the `next` still ran. Root cause: `case NK::Last`/`case NK::Next` existed only in `CodeGen::emitStmt` (void/statement context); `CodeGen::emitExpr` (scalar/expression context) had no case for either, falling to its `default: return perlUndef();` — and the comma-expression's `NK::ArrayLit` node evaluates each of its elements via `emitExpr` (not `emitStmt`), so reaching `last`/`next` this way silently swallowed the control-flow jump entirely and just produced an inert `undef` value, with execution falling through to whatever followed. `NK::Redo` already had a correct `emitExpr` case (emitting the branch and returning a null-constant placeholder, matching the established "block already terminated, don't call `perl_alloc_undef()` after the terminator" convention used elsewhere in this file) — fixed `Last`/`Next` by adding matching `emitExpr` cases with the identical label-lookup logic `emitStmt`'s existing cases already use, right next to `Redo`'s case. Verified against real Perl for: unlabeled `last`/`next`/`redo` as a comma-expression operand (with an iteration-counter/marker-based test specifically designed to detect a silent no-jump, not just a coincidentally-matching final value), labeled `last LABEL`/`next LABEL` breaking/continuing the correct (outer) loop from a nested loop, and a regression check that plain statement-level (non-expression-context) `last`/`next`/`redo` are completely unaffected. Tests: `tests/last_next_redo_expr_{smoke,deep}.pl`. |
| D171 | **FIXED 2026-10-01** | Two defects found via a real `/usr/bin/deb-systemd-helper` script's `$opts{'create_links'} //= 1;`. (1) A genuine **compiler crash**: `||=`/`&&=`/`//=` (short-circuit compound assignment — `src/codegen.cpp`'s `case NK::CompoundAssign`) on a hash element, array element, a ref-deref'd hash/array element (`$ref->{k}`/`$ref->[i]`), or a plain scalar deref (`$$ref`) as the LHS crashed with a hard "Basic Block ... does not have a terminator!" LLVM verify-error — `emitLValue()` (the shared helper this branch calls to resolve its LHS into a loadable/assignable cell) only ever had cases for `NK::DollarAt`/`NK::ScalarVar`/`NK::SymbolicDeref`, falling through to `default: return nullptr;` for every one of these extremely common shapes, while the short-circuit branch's two LLVM basic blocks (`sca.rhs`/`sca.end`) were created *before* that null check — so the null-triggered early return left both permanently registered on the function with zero instructions and no terminator. Root-caused via a minimal 2-line repro (`my %opts=(); $opts{x} //= 1;`) after confirming the real script's exact line crashed identically. Fixed two ways: (a) added proper `emitLValue` cases for `NK::HashElem`, `NK::ArrayElem`, `NK::ArrowDeref` (both `"hash"`/`"array"` sval forms), and `NK::DerefScalar`, each resolving to the same already-autovivified element cell `PerlValue*` the ordinary (non-compound) assignment codegen path already uses (`perl_hash_lvalue_str`/`perl_hash_lvalue_sv`/`perl_array_lvalue`/`perl_deref_scalar`), wrapped in a fresh alloca exactly like the pre-existing `DollarAt`/`ScalarVar` cases; (b) reordered `NK::CompoundAssign`'s short-circuit branch to call `emitLValue` *before* creating either basic block, so any future still-unsupported lvalue kind fails gracefully (returns undef) instead of crashing — a general defensive fix independent of which specific kinds are supported. (2) **Found while verifying (1)'s fix**: a separate, pre-existing interpolation bug in `src/parser.cpp`'s `parseInterpString`/`parseSubscriptGroup` — a QUOTED hash key inside string interpolation (`"$h{'key'}"`, `"$h{\"key\"}"`) was used as the literal, quote-included raw text (e.g. the 3-character string `"'key'"`, including both quote characters) instead of the quoted string's actual value, at all four duplicate scanner sites that build a bareword-string key node (plain `$name{key}`, qualified `$Pkg::name{key}`, main-package `$::name{key}`, and the `$$name{key}`/`${name}{key}` deref forms) — so `"$opts{'create_links'}"` silently interpolated as empty instead of the real value. Fixed with a shared `stripInterpKeyQuotes()` helper that strips one matching layer of `'...'`/`"..."` quotes before the bareword-string fallback runs (does not interpret backslash escapes inside a double-quoted key — a documented, narrow scope limit). Verified against real Perl for: `//=`/`||=`/`&&=` on all four newly-supported LHS shapes (including a 0-is-false `||=` case and an already-true `&&=` case to confirm both the "assign" and "skip" branches), a regression check that plain (non-short-circuit) compound ops like `+=` on the same shapes are unaffected, and both quote styles plus a bareword-key regression check and a deref-form check for the interpolation fix. Tests: `tests/compound_assign_lvalue_{smoke,deep}.pl`. |
| D170 | **FIXED 2026-10-01** | A genuine **compiler crash**: a `use MODULE ...` statement with no terminating semicolon before end-of-input made `src/main.cpp`'s `inlineModules()` semicolon-scanning loop (`while (j < tokens.size() && tokens[j].kind != TK::SEMI) j++;`) walk one index past the lexer's trailing `EOF_TOK` sentinel — the loop only ever checked "not SEMI", never "not EOF_TOK" — so on malformed/truncated input `useEnd` ended up exactly `== tokens.size()`, one past the last valid array index. Every downstream `tokens[useEnd]`/`tokens[useEnd-1]`/backward-scan-from-`useEnd` access elsewhere in that same function then indexed out of bounds: an assertion-failure crash under a debug `libstdc++` (`vector<Token>::operator[] const: Assertion '__n < this->size()' failed`, full LLVM crash-handler stack dump), undefined behavior otherwise — not a graceful parse error. Found via a real-script survey feeding `/usr/bin/perldoc` to perlc, which turned out to be a plain POSIX-shell placeholder script on this particular system (not actually Perl at all — `#!/bin/sh`, with the word "perl" only appearing in an English sentence in its echo text) — a false-positive survey hit, but the underlying out-of-bounds bug it exposed is completely real and applies to any genuinely malformed or truncated `.pl` file, which perlc must reject with a normal compile error and never crash on. Fixed by extending the scan's stop condition to also halt at `TK::EOF_TOK` (keeping `useEnd` safely within bounds, pointing at the sentinel itself when no semicolon was ever found) and adjusting the "advance past the semicolon" follow-up logic to only actually advance when a real `TK::SEMI` was found (not merely "any token within bounds", which previously would have also matched landing on `EOF_TOK` and advanced one past it). Verified for: a bare `use MODULE` with nothing else in the file, a `use MODULE qw(...` with an unterminated import list, the exact real-world non-Perl-shell-script trigger, and a regression check that an ordinary, well-formed `use MODULE qw(...);` with a real trailing semicolon still compiles and runs correctly. A crash (or lack of one) isn't something a byte-for-byte stdout diff against real Perl can usefully express (real Perl's own error text for malformed input necessarily differs from perlc's), so — following the D128 precedent — this is a self-verifying script outside the harness corpus rather than a smoke/deep pair: `tests/d170_malformed_use_crash.sh`. |
| D169 | **FIXED 2026-10-01** | `local $ref->{key} = val;` / `local $ref->[idx] = val;` — localizing a hash/array element reached through a scalar reference (single level only), not a named hash/array — was a hard "unexpected token '->'" parse error. Found via a real `/usr/share/doc/libdbi-perl/examples/perl_dbi_nulls_test.pl` script's common DBI idiom `local $dbh->{PrintError}=0;` (temporarily suppressing DBI error reporting for the duration of a block/sub, restored on scope exit). The pre-existing D41 `local $h{key}`/`local $arr[idx]` forms (`src/parser.cpp`'s `KW_LOCAL` handling) only ever recognized `[`/`{` immediately after the base scalar's NAME, looking that name up as a named hash/array at codegen time (`lookupHash`/`lookupArray`) — there was no path at all for a `->` appearing after the base scalar, so it was left completely unconsumed, surfacing as a parse error on the next token. Fixed with a new parser branch that, on seeing `->` after the base scalar, builds a `NK::LocalStmt` with two new `sval` markers (`hash_elem_deref`/`array_elem_deref`) and stores the base scalar's own expression (a plain `ScalarVar` node) in the `n.cond` field (otherwise unused on this node kind) — paired with new `src/codegen.cpp` branches that dereference it via `perl_deref_hash`/`perl_deref_array` instead of looking up a named container, to get the `PerlHash*`/`PerlArray*` that the SAME existing `perl_hash_lvalue_str`/`perl_hash_lvalue_sv`/`perl_array_lvalue` + `perl_local_save`/assign logic the named forms already use operates on unchanged — no new runtime functions needed, and the entire save/restore-on-scope-exit machinery (including unwinding through a `die`/`eval`, and restoring when the localizing statement is inside a called SUB rather than just a bare block) is exercised identically to the pre-existing forms. Verified against real Perl for: hash-element and array-element deref forms, restoration on block exit, restoration on sub-call exit (the exact real-world DBI shape — a helper sub localizes a setting, a callee it invokes sees the localized value, the original caller sees the restored value afterward), restoration surviving a `die`/`eval` unwind, a bare `local $ref->{key};` with no assignment (assigns undef, matching the named-form convention), and regression checks that the pre-existing named-hash/named-array `local` forms are completely unaffected. Tests: `tests/local_ref_elem_{smoke,deep}.pl`. |
| D168 | **FIXED 2026-10-01** | Two separate defects found via a real `/usr/bin/json_pp` script (its 'json' encoder sub: `my $json = JSON::PP->new->utf8; ...; $json->canonical if $json_opt{pretty}; ...; $json->encode($_);`). (1) A CODE reference (`sub {...}`, `\&name`, a hash/array element holding one, etc.) was unconditionally FALSE in boolean context — `perl_is_true()` (`src/runtime.c`) switches over every `PerlValue` tag and lists every OTHER reference tag (`PERL_REF_SCALAR`/`PERL_REF_ARRAY`/`PERL_REF_HASH`/`PERL_FLAT_ARRAY`/...) as always-true, but omitted `PERL_CODE_REF` entirely, so it fell through to `default: return 0`. Any `if ($coderef)`, `$coderef or ...`, `!$coderef`, ternary, etc. on a plain, non-undef code reference was silently wrong — confirmed with a minimal `my $cr = sub {1}; print $cr ? "t" : "f";` repro (prints "f", should be "t"). Fixed by adding `PERL_CODE_REF` to the always-true case list. (2) **Found while verifying (1)'s fix let the real script progress further — a separate, more severe pre-existing use-after-free**: several native OO "chainable setter" methods (JSON::PP's `canonical`/`pretty`/`indent`/`utf8`/`ascii`/`allow_nonref`/`space_before`/`space_after`/`relaxed`/`convert_blessed`/`allow_blessed`/`filter_json_object`, and Math::BigInt's `bneg`) returned the literal `obj` pointer — the EXACT SAME `PerlValue*` the caller's own live variable (e.g. `$json`) still points to — instead of a clone. A void-context statement call (`$json->canonical;`, result discarded — the common real-world shape for a chainable setter) has codegen's `case NK::ExprStmt` free whatever `Value*` a call returns, treating it as an owned temporary; handing back the same live pointer made that an outright use-after-free on the variable itself, confirmed directly: `ref($json)` immediately afterward returned garbage memory, and any subsequent method call on `$json` died `Can't locate object method ... via package "<garbage bytes>"`. Root-caused via careful bisection of the real script down to a 5-line repro (`JSON::PP->new->utf8; $json->canonical; ref($json)` — no hash loop, no dynamic dispatch needed). Fixed by changing all four `return obj;` sites in `src/runtime.c`'s method-dispatch table to `return perl_clone(obj);`, which wraps the SAME underlying refcounted `PerlHash`/`mpz_t` in a fresh, independently-freeable `PerlValue` — the chainable idiom (`$json->canonical->pretty->encode(...)`) keeps working exactly as before, and a discarded, assigned, or further-chained call are all safe now. Verified against real Perl for: plain/named/hash-element/array-element code-ref truthiness, JSON::PP's void-context/assigned/chained setter-call forms all leaving `$json` intact and still able to `encode()` afterward, and the identical Math::BigInt `bneg` shape (void-context and via a `copy()`'d clone). Tests: `tests/coderef_truthy_{smoke,deep}.pl`. |
| D167 | **FIXED 2026-10-01** | A genuine **compiler crash**, plus a related overly-strict compile-time check, both found via a real `/usr/bin/json_pp` script's `'eval' => sub { my $v = eval "no strict;\n#line 1 \"input\"\n$_"; die "$@" if $@; return $v; }`. (1) Inlining a constant-string `eval "..."` (the `src/codegen.cpp` `emitCall`'s `n.name == "eval"` branch, which re-parses the string and routes it through `case NK::EvalBlock`'s setjmp/longjmp machinery) whose body hit a codegen-level compile-time error — here, a parenless bareword call to an unresolved name, which throws a C++ `std::runtime_error` to signal "this is a real Perl-syntax-level error, not a runtime failure" — let that exception escape from deep inside `emitBlockLast()` while `EvalBlock`'s `bodyBB`/`endBB` LLVM basic blocks were mid-construction. The exception unwound straight past the code that stores the body's result and branches `bodyBB → endBB`, so `endBB` was left with zero instructions and no terminator — a hard, reproducible "Basic Block in function 'main' does not have terminator! label %eval.end" LLVM verify-error **compiler crash**, not `eval` gracefully catching a compile error the way real Perl's `eval "syntax error"` does (sets `$@`, keeps running). Root-caused via binary-search truncation of the real script down to an 8-line repro, then further to a 2-line `eval 'foo'; print "ok\n";`. Fixed by moving the try/catch to wrap `emitBlockLast()` *inside* `case NK::EvalBlock` itself (where `resultAlloca`/`endBB` are directly in scope, unlike the outer `emitCall` call site that used to own this try/catch) — a caught exception now finishes the eval exactly like a caught runtime `die` would: `$@` gets the error text (instead of being reset to `""`), the result is `undef`, and the existing store+branch-to-`endBB` logic runs unconditionally off of whatever block the throw left the builder on (restoring to the pre-body insertion point is now skipped specifically on this path, so an exception from a LATER statement in a multi-statement body — not just the trivial single-statement case this bug was found with — still terminates the correct, current block rather than discarding already-correctly-emitted earlier statements). (2) Found investigating (1): perlc's `emitCall` unconditionally threw "String found where operator expected (Do you need to predeclare ...)" for ANY parenless bareword call (`n.ival==1`) to a name with no matching compiled sub — but real Perl only does this when the bareword has an ARGUMENT (`foo "arg";`, verified: this is a hard compile error in real Perl regardless of `use strict`); a BARE, argument-less name alone (`foo;`, zero args) is NOT an error in real Perl when it never resolves to a sub — it silently auto-quotes to the string `"foo"` instead (verified: `my $x = bar; print "$x\n";` with no `use strict` anywhere prints `bar`, no error, no warning). perlc doesn't track `use strict 'subs'` lexical scoping anywhere in the codebase (so `use strict`'s real effect on this is unreachable either way), so the fix always takes the more-permissive, no-strict real-Perl behavior: `n.ival==1 && n.args.empty()` now returns `perlStr(n.name)` instead of throwing. **Had to be guarded by `!inBareFhProbe_`**: `emitBareFhPrintProbe()` (D153/D155, a pre-existing, unrelated mechanism just below this in the same file) deliberately relies on this exact throw as its signal that `print WORD;`'s bare `WORD` isn't a real sub, to fall back to treating `WORD` as a bareword filehandle — without the guard, `print NOPE;` started printing the literal string `"NOPE"` instead of probing it as a silently-unopened filehandle, a regression caught by `tests/print_bareword_fh2_smoke.pl` (pre-existing, in the suite before this fix) before this fix shipped. Verified against real Perl for: the exact real-world json_pp shape (full script compiles and runs end-to-end now, byte-for-byte matching `--json_opt pretty` output), a successful eval after the caught error (proving the eval/setjmp stack isn't left corrupted), a genuine runtime `die` inside an eval STRING still working normally, a bare argument-less unresolved bareword auto-quoting both inside and outside `eval`, and regression checks that an argument-ful unresolved bareword (`foo "arg";`) still correctly fails to compile and that a bareword which DOES resolve to a real sub is unaffected (still calls it). Tests: `tests/eval_string_crash_{smoke,deep}.pl`. |
| D166 | **FIXED 2026-09-30** | Two separate parser/lexer gaps found via a third real-script survey. (1) `-t FILEHANDLE` (isatty test) didn't work at all — the lexer's filetest-operator character set (`src/lexer.cpp`'s `ftOps`) simply never included lowercase `t` (only uppercase `T`, for `-T` text-file test, was present), so `-` followed by `t` never became a `TK::FILETEST` token in the first place; once added, a *bareword* filehandle operand (`-t STDERR`, no sigil/parens) still wasn't parseable since the filetest operand parser (`src/parser.cpp`) only knew how to grab `$var`/`"str"`/`$arr[i]` shapes, not a standalone bareword — fixed by reusing the same bareword-filehandle disambiguation `parseFhArg()` already uses for `close`/`eof`. Also fixed in the same investigation: bare `-t` (no filehandle at all) must test STDIN specifically per real Perl — NOT `$_` like every other bare filetest (`case NK::FileTestOp` in `src/codegen.cpp` now special-cases `op=='t'`) — and a bare filetest immediately followed by `?` (ternary, e.g. `-t ? "a" : "b"`) must not try to consume the `?` as an operand (added `TK::QUESTION` to the "can't begin an operand" exclusion list). Runtime support for `-t` itself (`perl_filetest`'s `case 't'` in `src/runtime.c`) was entirely missing too — added as a thin `isatty()` wrapper over the filehandle's underlying `FILE*`. Found via a real `dpkg-preconfigure` script: `my $show_progress=($apt && @debs > 30 && -t STDERR);`. (2) `do { ... } while/until COND` (`src/parser.cpp`) unconditionally required a literal `(` immediately after `while`/`until` before parsing the condition and a matching `)` after — but real Perl's `do{}while`/`until` condition is just the same unparenthesized statement-modifier `while EXPR`/`until EXPR` form already used everywhere else in this codebase (`parseModifier`), which handles a condition starting with ANY token, including a leading `(` as ordinary grouping or a leading `!`. Fixed by removing the forced paren consumption and just calling `parseExpr()`, exactly matching `parseModifier`'s existing unparenthesized `while`/`until` handling. Found via a real `/usr/bin/perlbug` script: `} while !((($alt) = grep(/^$alt/i, @alts)));`, which starts with `!`, not `(`, and died "expected ( but got '!'" before this fix. Verified against real Perl for: bare `-t` (STDIN), `-t` on STDIN/STDOUT/STDERR individually, the exact real-world combined-boolean-expression shape, `-t` immediately followed by a ternary, regression checks that every other filetest op (parenthesized, bare-`$_`, chained with `&&`) is unaffected, parenthesized and unparenthesized `do{}while`/`until` (including the exact real-world negated-nested-parens shape from perlbug), and a regression check that the pre-existing parenthesized form still works. Tests: `tests/filetest_t_dowhile_{smoke,deep}.pl`. |
| D165 | **FIXED 2026-09-30** | Two separate gaps found via a third real-script survey. (1) `POSIX`'s `:fcntl_h` import tag wasn't recognized at all, dying `"is not defined in %EXPORT_TAGS of the POSIX module"` — found via a real `dpkg-genbuildinfo` script (`use POSIX qw(:fcntl_h :locale_h strftime);`). Added the tag to `src/main.cpp`'s `nativeTags["POSIX"]` (probed from the real installed POSIX's own `%EXPORT_TAGS`) along with its real functions: the `S_IS*` mode-testing predicates (`S_ISREG`/`S_ISDIR`/`S_ISCHR`/`S_ISBLK`/`S_ISFIFO`/`S_ISLNK`/`S_ISSOCK` — genuinely real FUNCTIONS despite similar `S_IS*`-vs-`S_IxUSR` naming; only `S_ISUID`/`S_ISGID` are plain constants) and `creat()`, all as thin wrappers over the real C library/`sys/stat.h` macros in `src/runtime.c`, plus the two constants the tag needed that weren't yet in `src/native_constants.h` (`O_ACCMODE`, `O_NOCTTY` — added to `tools/gen_native_constants.pl`'s want-list and regenerated, 177 constants total now). (2) Found in the same survey pass (a different script): `<< "EOT"` / `<<~ "EOT"` — whitespace between `<<`/`<<~` and a QUOTED heredoc delimiter — was a hard parse error in `src/lexer.cpp`'s `readHeredoc()`, even though real Perl explicitly allows it (verified: `print <<   "QQ";` works in real Perl; it only forbids the *unquoted* bareword form with a space — `<< EOT` dies "Use of bare << to mean <<"" is forbidden" in real Perl, a distinction this fix preserves by only skipping the whitespace when it's followed by a quote character). Found via a real `/usr/bin/linux-version` script: `print $fh (<< "EOT");`. Verified against real Perl for: all of `:fcntl_h`'s constants and functions (including both a regular file and a directory for the `S_IS*` predicates, and that `creat()` actually creates the file), and both the plain and indented (`<<~`) quoted-with-whitespace heredoc forms. Tests: `tests/fcntl_h_{smoke,deep}.pl`. |
| D164 | **FIXED 2026-09-30** | Core Perl's "diamond-glob" `<PATTERN>` syntax (`my @f = <*.md>;`, `(<callgrind.out*>)[0]`) wasn't recognized at all — `<...>` lexing only ever captured a pure identifier/`$var` (filehandle-shaped) token between `<` and `>`; any other content (glob metacharacters, a path) fell through to a bare `TK::LT` and a confusing downstream "unexpected token '<'" error. Found via a real `/usr/bin/callgrind_annotate` script (`$input_file = (<callgrind.out*>)[0];`). Fixed with a second, guarded lexer scan: only attempted where a *term* is expected (not immediately after a value token — the same disambiguation a genuine `$a < $b` always satisfies, since a real less-than always has a preceding operand), and further restricted to a safe filename/glob character allowlist so it can't run away and swallow an unrelated later `>` on the same line (e.g. `$h{k} < 5 && $x > 2`). Emits the same `TK::READLINE` token the identifier case already produces; codegen (already unmodified for list context, and extended for scalar context) dispatches on whether the captured text is a pure identifier to decide filehandle-readline vs. glob-pattern. **Found while building this — a second, separate, more severe pre-existing bug**: scalar-context `glob()` (`while (my $f = glob(...))`), and so also scalar-context `<PATTERN>`, was an outright **infinite loop** whenever at least one file matched — `case NK::GlobFunc` recomputed the full match list and returned element 0 on every single call instead of advancing, so the loop variable never changed and the loop never terminated (confirmed by direct repro: `n=11` and climbing, capped only by an explicit `last if $n>10` guard in the repro script; real Perl gives the correct match count and terminates on its own). Fixed with `perl_glob_val_scalar()`, a one-match-per-call-then-undef-then-restart iterator (readdir-style) keyed by a per-callsite opaque state global — mirroring `NK::StateDecl`'s existing per-callsite-global mechanism exactly, so two independent `glob()`/`<PATTERN>` call sites don't share position, and a changed pattern string (or a fresh pass after exhaustion) resets the match list. **Scoped out**: the `<PATTERN>` text is NOT variable-interpolated (real Perl's `<$dir/*.txt>` substitutes `$dir` before globbing; perlc takes the literal text as-is) — a plain literal pattern (the real-world shape that motivated this) works correctly; an agent's premature/unverified "already works" claim for this feature was caught and discarded by actually testing it (see below). Verified against real Perl for: list-context multi-match (sorted for determinism), scalar-context one-at-a-time iteration terminating on its own with no safety-net `last`, a repeated scalar-context pass after exhaustion correctly restarting, the exact `(<PATTERN>)[0]` real-world idiom, a zero-match pattern (empty list, not an error), the core `glob()` builtin's own scalar-context fix, and regression checks that `<$fh>`/bareword-filehandle readline and ordinary `<`/`>` comparisons (including one immediately followed by an unrelated `>` later on the same line) are completely unaffected. Tests: `tests/diamond_glob_{smoke,deep}.pl`. |
| D163 | **FIXED 2026-09-30** | A bare `;` immediately after a block-ending statement (`if (...) { ... };`, `while (...) { ... };`, or just a stray `;;;` run) was a hard parse error — `"unexpected token ';'"`. Real Perl treats a bare `;` as a legal null/empty statement; this shape is extremely common idiomatic Perl (any `if (COND) { return X };`). Root cause: `Parser::parseStmt()` (`src/parser.cpp`) had no dispatch case for a leading `TK::SEMI` token, so the general expression-statement fallback unconditionally called `parseExpr()`, which has no handling for it. Found via a real `/usr/share/clang/scan-build-21/libexec/ccc-analyzer` compile during a second randomized real-script survey. Fixed with a dispatch case at the top of `parseStmt()` that swallows a run of bare `;` tokens into an empty, args-less `NK::FlatBlock` (an existing no-op shape already used elsewhere in codegen) — no AST growth, pure parser-level skip. Verified against real Perl for: `;` after `if`/`unless`/`while`/`for`/`foreach` blocks, doubled/tripled `;;;`, a bare top-level `;` by itself, and regression checks that normal control flow (including the exact branches touched by the swallowed `;`) still produces correct runtime output, not just that it parses. Tests: `tests/empty_stmt_{smoke,deep}.pl`. |
| D101 | **FIXED 2026-09-11** | `each %hash` in scalar context returned the pair length (0/1/2), not the key. See below. |
| D102 | **FIXED** (2026-09-10) | `die REF` / `die $blessed_obj` lost the reference — `$@` became a stringified `TYPE(0xaddr)` plus a wrongly-appended `" at FILE line N."`. Broke OO exception handling. See below. |
| D103 | **FIXED 2026-09-11** | Integer overflow used wrapping signed 64-bit arithmetic instead of Perl's IV→UV→NV promotion; values at/beyond the `2**63` boundary silently went wrong or printed in scientific notation instead of exact digits. See below. |
| D104 | **FIXED 2026-09-11** | Indented heredoc `<<~IDENT` (Perl 5.26+) was not recognized by the lexer at all — hard parse error, not silent-wrong-data. See below. |
| D106 | **FIXED 2026-09-11** | Same bug class as D105 but for a FLAT_ARRAY/FLOAT_PAIR ref read back out of an array/hash element (`$arr[0]`, `$h{k}`) rather than a plain scalar variable — a second alias made from that read didn't see further writes. See below. |
| D108 | **FIXED 2026-09-11** | Plain double-quoted string literals (`"..."`, unrelated to `s///`) didn't recognize `\f`/`\a`/`\e`/`\b` — they passed through as literal backslash+letter. See below. |
| D109 | **FIXED** (2026-09-10) | `s///` replacement text didn't support arbitrary variable interpolation (`$name`, `@arr`) — only `$0`-`$9`/`$&` (capture refs) worked, even though real Perl parses the replacement like a double-quoted string. See below. |
| D120 | **FIXED** (2026-09-13) | The *general* string-interpolation engine used by plain `"..."` literals (not just `s///`, which D109 separately fixes) was wrong for `$$aref[0]` (printed the whole-ref stringification, plus literal bracket text on slice shapes) and `@{$r}[0,1]` (whole-array join + literal `[0,1]`) — subscripted dereference inside a double-quoted string. Fixed: `parseStringInterp` now consumes subscript groups after deref forms via a new `Parser::parseSubscriptGroup` helper emitting the exact node shapes the token-level parser produces (D63 ArrowDeref for `$$name[i]`; ArraySlice/HashSlice-in-JoinFunc for `@{$r}[...]` and the `@{[ ... ]}` trap idiom), with bareword-quoted hash keys. Bare `$$word`/`$$` and every previously-working form stay byte-identical. Tests: `tests/d120_string_deref_interp_{smoke,deep}.pl`. See below. |
| D121 | **FIXED** (2026-09-10) | `$::name` / `@::arr` / `%::hash` (Perl's shorthand for `$main::name` — a bare `::` package prefix meaning "main") was a hard parse error ("unexpected token ':'"). Common in older/sysadmin-style Perl (found via the real `/usr/bin/ucfq` script). See below. |
| D122 | **FIXED** (2026-09-10) | `inlineModules`'s `scanExports()` (`src/main.cpp`) only recognized `our @EXPORT[_OK] = qw(...)` — it missed the (still common, used by core `File::Path`) older `use vars qw(@EXPORT_OK); @EXPORT_OK = qw(...)` style, where the assignment isn't prefixed with `our`. Caused a false "X is not exported by the Y module" compile error for a name that real Perl does export. See below. |
| D111 | **FIXED** (2026-09-10) | `my %c = %h;` (hash-to-hash copy) silently produced wrong contents — not a fresh copy. Corrected a wrong claim in D99's write-up below (`did NOT have this bug`). See below. |
| D112 | **FIXED** (2026-09-10) | `inlineModules()` (`src/main.cpp`) splices a `.pm`'s tokens directly into the main token stream with no lexical scope boundary — a module's file-scope `my $x` collided with the main script's `my $x` of the same name. See below. |
| D113 | **FIXED** (2026-09-10) | No "unimplemented" signal: calling an undefined sub silently returned `undef` (real Perl: fatal `Undefined subroutine ... called`, exit 255) and an unresolvable `use Some::Module;` was silently dropped instead of erroring; `use lib`/`-I`/`PERL5LIB` weren't honored. See below. |
| D114 | **FIXED** (2026-09-10) | Array slices `@x[LIST]` returned only one element when the subscript list was non-literal — a range (`@x[1..2]`) or an array variable (`@x[@i]`). Hash slices `@h{...}` already dispatched correctly for the equivalent cases; array slices weren't ported to the same dispatch. See below. |
| D115 | **FIXED** (2026-09-10) | Bare `return;` in list context yielded a 1-element list instead of Perl's empty list — broke `my %h = (k => f())`-style "return nothing on failure" patterns. See below. |
| D130 | **FIXED 2026-09-11** | `if (my @arr = EXPR)` — a single ARRAY/HASH variable declared inline as an `if`/`while` condition — was a hard parse error ("unexpected token 'my'"). See below. |
| D131 | **FIXED 2026-09-11** | `our $var;`/`our @arr;`/`our %hash;` declared inside a nested bare `{ }` block, or repeated as a bare redeclaration anywhere, didn't work correctly. See below. |
| D132 | **FIXED 2026-09-12** | `emitBinOp`'s separate F64 "stay unboxed" fast path converted a BigInt-tagged scalar VARIABLE straight to `double` and added/subbed/muled natively, bypassing `perl_add`/`perl_sub`/`perl_mul`'s D103 BigInt-aware logic. Fixed with a runtime BigInt-tag guard branching to the boxed op (plus a second pre-existing 1-ULP fix: mini-gmp's `mpz_get_d` truncates instead of round-to-nearest). See below. |
| D116 | **FIXED** (2026-09-10, `__PACKAGE__`/`__FILE__`/`__LINE__` only) | `__PACKAGE__` / `__FILE__` / `__LINE__` were not implemented at all (hard parse error) despite `bless {...}, __PACKAGE__` being one of the most common OO-Perl idioms in CPAN modules. `__SUB__` (reference to the currently-executing sub) is intentionally not covered — harder, split off as **D124**. See below. |
| D124 | **FIXED** (2026-09-13) | `__SUB__` (a reference to the currently-executing sub, needed for anonymous recursion — `use feature 'current_sub'`) was a hard parse error. Fixed: `perl_call_code_ref` now tracks the running closure's code-ref object in a thread-local and `perl_get_current_code_ref()` returns it (captures included), so `__SUB__` inside a closure is the real running closure, not a capture-less substitute; named subs resolve to their own `\&name`-shaped code ref; undef at file scope. Tests: `tests/d124_current_sub_{smoke,deep}.pl`. See below. |
| D117 | **FIXED** (2026-09-10) | `perl_atof_decimal` (`src/runtime.c`) was a hand-rolled decimal-string→float parser (manual digit accumulation plus a repeated-multiply exponent loop) instead of `strtod`, accumulating rounding error on ordinary decimal strings — every implicit string→number coercion goes through it. See below. |
| D125 | **FIXED 2026-09-12** | `use`/`no` pragma statements (`use strict;`, `no warnings 'numeric';`, etc.) are only recognized at the very top level of a file — nested inside a `sub {}` or a bare `{ }` block, they're a hard parse error ("unexpected token 'warnings'"/"'use'"). Root cause: the `use`/`no` handling (`src/parser.cpp:73`) lives in `parseProgram()`, not in the general `parseStmt()` every nested block/sub actually uses. See below. |
| D118 | **FIXED** (2026-09-10) | `split` had no 3rd LIMIT argument at all (hard parse error, not just silently ignored) and didn't trim trailing empty fields from the result, unlike real Perl's default `split` behavior. See below. |
| D126 | **FIXED 2026-09-12** | `split(/(,)/, $str)` — a split pattern with a capturing group — didn't include the captured delimiter text in the result the way real Perl does (`split(/(,)/, "a,b,c")` gives `("a", ",", "b", ",", "c")`, 5 elements). The rewrite also fixed a pre-existing hang/garbage on all-zero-width split patterns. See below. |
| D127 | **FIXED** (2026-09-10) | `scanExports()` stored an export name with a leading `&`/`*` sigil verbatim (e.g. real `Pod::Usage.pm`'s `our @EXPORT = qw(&pod2usage);`) instead of stripping it, so it never string-matched a plain `pod2usage` explicit import *or* an unqualified `pod2usage()` call after a bare `use Pod::Usage;`. High real-world impact — `pod2usage()` for `--help`/`--man` handling is one of the most common patterns in documented Perl CLI tools. See below. |
| D129 | **FIXED** (2026-09-10) | `local($var) = EXPR;` — a parenthesized, single-variable list-form `local` — was a hard parse error ("expected $ but got '('"). Found in real, unmodified `Pod::Usage.pm` (`local($_) = shift;`). See below. |
| D128 | **FIXED 2026-09-13** | A parse error occurring *inside* an inlined module (`use Some::Module;`) used to be reported with a line number belonging to the wrong file and no indication of which file the error is actually in. Tokens now carry their source-file tag; module errors report `Parse error in <module> line N:` with the module's own internal line; main-file errors keep the legacy `Parse error line N:` format byte-for-byte. See below. |
| D133 | **FIXED 2026-09-12** | Double-free in `case NK::Assign`'s int/float-var boxed fallback (`src/codegen.cpp`): `my $var = "x" + 0` inside a bare block freed the owned boxed RHS temp *and* returned it for the statement context to free again — silent allocator corruption, segfaulting when the variable was later read via `==`. Found while verifying D125's deep test (the pre-D125 snapshot binary reproduces it identically). See below. |
| D134 | **FIXED 2026-09-12** | `syscall()` arguments were pushed into the arg array with `perl_array_push`, which **clones** — a syscall that writes through a pointer argument (SYS_clock_gettime's `struct timespec` buffer) wrote into the clone, so the caller's `$buf` never changed (`make test`'s `xs_ffi.pl` clock assertions failed on this). Args are now pushed by reference (`perl_array_push_nc`) so kernel writes land in the caller's own buffer. See below. |
| D135 | **FIXED 2026-09-13** | Inside a sub (or a nested bare block), a variable initialized with an integer (`my $x = 0;`) was int-promoted to an unboxed i64 alloca; any later assignment of a fractional NV (`$x = 5.5;`, `$x = "5.5" + 0;`, `$x = g();` where g returns 5.5, even a plain `$x = "7.25";`) silently truncated to the int part. Fixed with a fixpoint "provably-int-only" scan: int-promotion is refused when the scope ever writes the name a non-int-shaped value. Pure-int counters keep their i64 fast path (hot-loop IR byte-identical). See below. |
| D119 | **FIXED** (2026-09-10) | `scalar(keys %$href)` (keys on a deref'd hashref, in scalar context) returned `0` instead of the key count — `scalar(keys %h)` on a plain named hash and list-context `keys %$href` were both correct, so this was specific to the scalar-context + deref-hash combination. See below. |
| D110 | **FIXED** (2026-09-13) | `$Package::var` (an arbitrary fully-qualified global not declared via `our`) is not a true cross-scope global — it auto-vivifies as a plain variable in whatever scope first references it, so setting it at file scope is invisible from inside an unrelated `sub`. Widened 2026-09-10: the same gap applies to `@Package::arr`/`%Package::hash`, and worse — whole-array/hash access (`my @c = @main::arr`) returned nothing at all. Fixed: any name containing `::` now routes to the runtime's process-wide typeglob registry (`perl_glob_get_{scalar,array,hash}`) at every read/write choke point in `src/codegen.cpp` (`emitExpr`/`emitLValue` ScalarVar, `lookupArray`, `lookupHash`, `NK::LocalStmt`), preferring a `fileScalarGlobals_`/`fileArrayGlobals_`/`fileHashGlobals_` exact-qualified entry when present so module-`our` storage unifies with qualified access (D112 keys). Qualified names are checked BEFORE `isGlobName` so the typeglob branch's bare-name fallback can't swallow them. Bare-name behavior untouched. Also fixed while testing: `$#Pkg::arr` was a hard parse error (lexer's `$#` branch didn't read `::` chains), `@::arr`/`%::h` in code and in interpolated strings stayed literal (the `::`-shorthand interp triggers were `$`-only in practice), and `"$$Pkg::x"`/`"$Pkg::h{k}"` dropped the package prefix or stayed literal in interpolated strings. Bare `$#arr` in interpolated strings was literal text even for bare names — now interpolates (note: a bare file-scope `@arr = (...)` assignment still doesn't register global storage, so `scalar(@arr)`/`$#arr` after one is 0/-1 — pre-existing, logged below). Tests: `tests/d110_qual_global_{smoke,deep}.pl`. See below. |
| D99 | **FIXED** (2026-09-09) | `my @b = @a;` aliased storage — mutating `@b` mutated `@a`. Fixed in `src/codegen.cpp:4118-4149` (`case NK::My`, `isArr` branch): a borrowed pointer from `emitArrayPtr` (plain `@var`, `@$ref`, `->@*`) is now always copied into a fresh array via `perl_array_new`+`perl_array_extend`, instead of being declared directly as the new variable's backing store. Tests: `tests/d99_array_copy_smoke.pl`, `tests/d99_array_copy_deep.pl`. |
| D100 | **FIXED** (2026-09-09) | List-assignment used as a boolean condition (`while (my ($k,$v)=...)`, `if ((...)=...)`) always evaluated false — loop/branch body never ran. Two stacked bugs, both fixed: (1) `case NK::Assign` (ArrayLit LHS) always returned a void/null PerlValue*; now returns `perl_array_len(rhsArr)` (real Perl's list-assignment-in-scalar-context semantics), which every existing consumer already handles correctly since `perl_array_len` was already a registered "owned temp". (2) The expression-context `my ($a,$b) = EXPR` parse wraps each variable as a bare `NK::My` node that `emitLValue()` didn't understand, so `$k`/`$v` stayed undef even once the loop iterated correctly; fixed by declaring `NK::My` LHS elements directly in the assignment loop, with `While` hoisting the one-time alloca before the loop (mirroring the existing single-variable `myCondPv` hoist) so a long-running loop doesn't re-execute an alloca (and leak stack) every iteration — verified with a 50k-iteration stress test. Tests: `tests/d100_list_assign_cond_smoke.pl`, `tests/d100_list_assign_cond_deep.pl`. |
| D105 | **FIXED** (2026-09-09) | Reads through one alias to a shared array-ref (`$m[0][0]` after `my @m2=@m; $m2[0][0]=99`, or a bare `$inner->[0]=55` then reading `$m[0][0]` where `$m[0]==$inner`) didn't see writes made through another alias. Root cause: FLAT_ARRAY/FLOAT_PAIR (Stage 22/23's compact storage for numeric anon-array-ref literals) were deep-copied on clone instead of preserving reference identity. Fixed via a new `perl_promote_ref_array()` in `src/runtime.c` that lazily promotes FLAT_ARRAY/FLOAT_PAIR to a real `PERL_REF_ARRAY` in place (reusing `perl_deref_array`'s existing lazy-conversion) at the exact points a second alias can be created — `case NK::ScalarVar` reads in `src/codegen.cpp` (covers push/sub-args/hash-values/return/etc. generically) plus D99's array-to-array copy path — while leaving fresh literal construction (`@bodies = ([1,2,3], ...)`) untouched, so Stage 22/23 keeps its fast path. See below. |
| D107 | **FIXED** (2026-09-10) | `s/\\/\\\\/g; s/\n/\\n/g;` on a string with no literal backslashes doubled the inserted backslash. Root cause: `perl_regex_subst`'s replacement-expansion loop (`src/runtime.c`) only handled `$0`-`$9`/`$&` and copied every other character — including backslash escapes — verbatim; the lexer hands it the replacement text 100% raw with zero escape processing of its own. Fixed by adding `\\ \n \t \r \f \b \a \e \0 \$ \@` recognition to that loop, with an unrecognized `\X` falling back to bare `X` (matching Perl). Found via the real `/usr/bin/debconf-escape` script. Tests: `tests/d107_subst_replace_escapes_{smoke,deep}.pl`. See below. |

D1–D53, D55–D98 are **FIXED** (or STALE/N/A). The long-form registry with
root causes is in git history (`TESTS.md` prior to 2026-08-26).

## 2026-09-09 correctness audit

`make test-all` reproduced cleanly at **251/251 PASS, 0 FAIL** — the
existing suite's claims are accurate for what it covers. To check
correctness *beyond* that suite (per project priority: correctness first),
~25 small hand-written probes were compiled with `./perlc` and diffed
against real `perl` output, covering idioms the 254 `tests/*.pl` files
don't happen to exercise. 6 defects found, all reproducible, none crash
(they silently produce wrong output or hard-fail to parse). None of these
are logged as passing/failing in the harness because no test file exercises
them — that gap in coverage is itself a finding (see the completeness list
below: "smoke+deep tests for D99–D104").

### D99 — `my @new = @existing;` aliased instead of copying — **FIXED 2026-09-09**

```perl
my @a = (1,2,3);
my @b = @a;
$b[0] = 99;
print "a=@a b=@b\n";   # perl: a=1 2 3 b=99 2 3   |  was: a=99 2 3 b=99 2 3 (pre-fix)
```

Root cause was `src/codegen.cpp:4118-4132` (`case NK::My`, `isArr` branch).
When the initializer was itself array-shaped (`emitArrayPtr(*n.right)`
succeeded — true for a plain `@a`, `@$ref`, etc.), the returned
`PerlArray*` was declared directly as the new variable's backing store
with no copy:
```cpp
if (n.right) { callCtx_ = 1; av = emitArrayPtr(*n.right); callCtx_ = 0; }
...
declareArray(nm, av);   // av IS the RHS array, not a clone
```
Compare the **correct** sibling path for plain (non-`my`) assignment,
`@dd = @c;`, at `src/codegen.cpp:6125-6132`, which allocates/keeps a
distinct `PerlArray*` for the LHS and calls `perl_array_replace(av_lhs,
av_rhs)` to copy contents in. Hash declarations (`my %h2 = %h1`) did NOT
have this bug — they always allocate fresh via `perl_hash_new` +
`perl_hash_from_list` (verified by probe); this was array-declaration
specific.

**Fix** (`src/codegen.cpp:4118-4149`): classify the RHS the same way
`Foreach`'s existing `ownsTmpArr` check already does — `NK::ArrayVar`,
`NK::DerefArray`, and `NK::PostfixDeref` (`->@*`) return a *borrowed*
pointer from `emitArrayPtr`; everything else (`Range`, `sort`, `map`,
sub-call results, etc.) returns an already-fresh one. For the borrowed
case, allocate a new `PerlArray` and `perl_array_extend` the borrowed
array's elements into it (each element is cloned via `perl_clone`, which
already does the correct thing for refs — bump the refcount and share the
pointee, not a deep copy — so `my @b = @a` where `@a` holds arrayrefs
still shares the *inner* arrays, matching real Perl's shallow-copy
semantics). For the fresh case, keep aliasing directly (no wasted copy).

**Correction (2026-09-10):** the claim above that "hash declarations
(`my %h2 = %h1`) did NOT have this bug ... verified by probe" was
**wrong** — it was verified against the *aliasing* symptom only, not
against correct contents. `my %c = %h;` has a *different* (and worse)
bug: it doesn't alias, but it also doesn't copy correctly. See **D111**
below.

Verified against real Perl for: plain array copy, copy-after-push, `@$ref`
deref copy, `->@*` postfix deref copy, independent sub-return arrays,
`our` (file-scope) array copy, range-array copy, the scalar-RHS fallback
(`my @arr = $ref`), and shallow-copy-of-refs preservation. `make test-all`
re-run clean at 251/251 after the fix. Tests: `d99_array_copy_smoke.pl`,
`d99_array_copy_deep.pl`.

Previously contradicted `README.md`'s documented behavior ("`@arr =
@other` copy").

### D105 — aliased reads through a shared array-ref don't see writes — **FIXED 2026-09-09**

```perl
my $inner = [1, 2];
my @m  = ($inner, [3, 4]);
my @m2 = @m;                 # $m[0] and $m2[0] are confirmed == (same ref)
$m2[0][0] = 99;
print "$m[0][0]\n";          # perl: 99   |   was: 1 (stale, pre-fix)

# reproduced with NO copy involved at all:
$inner->[0] = 55;
print "$m[0][0]\n";          # perl: 55   |   was: still stale
```

**Root cause** (not a "DerefAV cache" bug as first suspected): `[1, 2]` and
`[1, 2, 3]` — an anonymous array-ref literal with 2+ all-numeric elements —
don't build a real `PERL_REF_ARRAY`. Codegen's "Stage 22/23" optimization
(`case NK::AnonArray`, `src/codegen.cpp` ~7717 today) represents them
compactly instead: exactly-2-numeric as `PERL_FLOAT_PAIR` (the two doubles
inlined into the `PerlValue` struct itself), 3+-all-numeric as
`PERL_FLAT_ARRAY` (a raw `double[]` in `pval`). Both are still genuine
Perl references (`ref()` returns `"ARRAY"`, `$m[0] == $inner` compares
true) — but `perl_clone()` (`src/runtime.c`) treated them as plain values
and **deep-copied** them on every clone (a fresh `double[]`/pair for
FLAT_ARRAY, or a flat struct copy for FLOAT_PAIR) instead of preserving
reference identity the way it already does for `PERL_REF_ARRAY` (bump a
refcount, share the pointee). Every `perl_array_push` (called by list/array
construction, `push`, sub-arg binding, etc.) clones its argument, so the
moment a FLAT_ARRAY/FLOAT_PAIR-tagged ref got pushed a second place — into
another array, a hash value, `@_`, a closure capture, anywhere — the two
copies silently forked into two independent arrays.

**Why this wasn't simply "always promote FLAT_ARRAY/FLOAT_PAIR to
REF_ARRAY on every clone":** that was tried first and immediately
segfaulted `tests/d96_flat_row_op_assign.pl`. That test's `@bodies =
([...7 numeric elements...], [...], ...)` builds every row as a fresh
FLAT_ARRAY literal, and each row gets pushed into `@bodies` (cloned) once,
immediately, as part of ordinary array-literal construction — with no
other alias anywhere. Blanket promotion-on-clone converted every row to
REF_ARRAY right there at construction time, before some other codegen
path's `llvm.assume(tag==FLAT_ARRAY)` (baked in for exactly this "known
all-numeric literal row" case) ran — violating that assumption is
undefined behavior, hence the segfault. This also would have defeated the
whole point of Stage 22/23 (fast unboxed numeric row storage) for the
overwhelmingly common case (fresh literal rows, never separately aliased)
in exchange for fixing a correctness bug that only matters when a second
alias actually exists.

**Fix:** added `perl_promote_ref_array(PerlValue*)` (`src/runtime.c`) —
a no-op for every tag except FLAT_ARRAY/FLOAT_PAIR, for which it reuses
`perl_deref_array`'s existing lazy in-place promotion (mutate `tag` to
`PERL_REF_ARRAY`, materialize a real backing `PerlArray*`) — and calls it
only at the specific points where a *second* alias of an existing value
can be created, never at fresh-literal-construction time:
- `case NK::ScalarVar` in `emitExpr` (`src/codegen.cpp`) — the single
  choke point every "hand this variable's current value to something
  that will clone it" idiom reads through (`push`, sub-call args,
  hash/array-element assignment, `return`, list literals, closures, …).
  A fresh `AnonArray`/`AnonHash` literal is never read back through a
  `ScalarVar` before its first real use, so this never fires for
  freshly-constructed rows — only for a value that was bound to a name
  and is now being read again.
- D99's array-to-array copy path (`perl_array_promote_refs(PerlArray*)`,
  promotes every element of the source array) — needed because that copy
  operates on a runtime `PerlArray*`, not AST nodes, so there's no
  "was this a ScalarVar" distinction available; promoting unconditionally
  there is both correct and cheap (whole-array copies are not a hot-loop
  operation the way scalar reads are).

Verified against real Perl for: the original two repros, `my $y =
$inner;` (scalar-to-scalar copy), `push @arr, $r;`, passing as a sub
argument, storing as a hash value, `my @b = @a` where `@a`'s elements are
FLAT_ARRAY/FLOAT_PAIR refs (D99×D105 interaction), return-value aliasing,
ternary-result aliasing, closures capturing a FLAT_ARRAY-holding variable,
and a nested array-of-array-of-refs copy chain — all match real Perl.
`tests/d83_ref_flat_array{,_smoke}.pl`, `tests/d96_flat_row_op_assign{,_smoke}.pl`,
and `tests/d98_flat_row_2d{,_smoke}.pl` (the existing Stage 22/23
correctness tests) still pass unchanged, confirming the fast path for
fresh literal construction is intact. `bench/nb.pl` and `bench/mbs.pl`
(numeric-heavy benchmarks exercising this exact optimization) still
produce byte-for-byte correct output. `make test-all` re-run clean at
253/253 (251 + the 2 D99 tests) after the fix. Tests:
`tests/d105_flat_ref_alias_smoke.pl`, `tests/d105_flat_ref_alias_deep.pl`.

**Known remaining narrower gap — logged as D106, not fixed:** promotion is
scoped to `ScalarVar` reads and the D99 array-copy path. Confirmed still
broken (tested, not speculative): a FLAT_ARRAY/FLOAT_PAIR ref read back out
of a **hash or array element** (as opposed to a plain scalar variable) and
aliased a second time does not see further writes:
```perl
my @arr = ([1,2,3]);
my $y = $arr[0];
$y->[0] = 99;
print "$arr[0][0]\n";   # perl: 99   |   perlc: 1 (stale)
```
(identical failure for a hash element, `$h{k}` in place of `$arr[0]`).
`case NK::ArrayElem` / `case NK::HashElem` in `emitExpr` (`src/codegen.cpp`
~5589, ~7254) are the analogous choke points to the `ScalarVar` fix above,
but this exact neighborhood is where the D96 segfault regression came
from during this fix (compound-assign on `$P[$i][$k]` and other 2D
fast-path reads have their own `ArrayElem`-vs-`ArrowDeref` and
`llvm.assume(tag==FLAT_ARRAY)`-sensitive branches living right next to the
plain scalar-read code) — extending promotion there risks a repeat of that
crash without a much more careful read of every fast path sharing this
code. Deliberately left open rather than risking a rushed, under-verified
change in a proven-fragile area; the `ScalarVar` fix already covers the
common cases (bare `my $x = ...`, `push`, sub args, `return`, list
literals) and this narrower one only bites when a FLAT_ARRAY/FLOAT_PAIR
ref is round-tripped through an array/hash element specifically.

### D100 — list assignment as a boolean condition never runs — **FIXED 2026-09-09**

```perl
my %h = (a=>1,b=>2,c=>3);
my $n = 0;
while (my ($k,$v) = each %h) { $n++; }
print "n=$n\n";   # perl: n=3   |   was: n=0
```
Also failed for `if ((...) = ...)`, and for any function on the RHS, not
just `each` — also confirmed with `while (my ($x,$y) = splice(@list,0,2))`.

**This turned out to be two stacked bugs**, both needed for the idiom to
actually work (fixing only the first got the loop to iterate the right
number of times, but with `$k`/`$v` staying `undef` the whole time):

**Bug 1 — truth value.** `src/codegen.cpp` (`case NK::Assign`, the
`n.left->kind == NK::ArrayLit` branch) performed the list assignment and
then `return llvm::ConstantPointerNull::get(perlPtrTy_);` unconditionally
— by design for the common *void*-context case (`my ($a,$b) = @list;` as
a bare statement). `While`/`If` condition codegen has a special-cased
fast path only for `n.cond->kind == NK::My` with a **scalar** name
(`while (my $line = <$fh>)`); anything else — including this
`Assign`-of-`ArrayLit` node — falls through to the generic
`cv = emitExpr(*n.cond); callRT("perl_is_true", {cv})`, and `perl_is_true`
on that null pointer harmlessly (not a crash) reports false, so the
loop/branch body never ran. **Fix:** return `perl_array_len(rhsArr)`
instead — real Perl's list-assignment-in-scalar-context semantics (the
count of RHS elements) — which conveniently was already a registered
"owned temp" (see `isOwnedTemp`), so `ExprStmt`, `emitBlockLast`, `If`,
and `While` all handle it correctly via their existing generic logic;
no other call site needed to change.

**Bug 2 — loop variables stayed undef.** The parser's expression-context
form of `my ($a, $b, ...) = EXPR` (used inside a `while`/`if` condition —
distinct from the statement-level `my ($a,$b) = EXPR;` form, which
desugars into separate declaration statements followed by an `Assign`
whose LHS is already-declared `ScalarVar`s) wraps each variable as a bare
`NK::My` node directly inside the `ArrayLit`. `emitLValue()` only
understands `ScalarVar`/`DollarAt`, so an `NK::My` element fell through
to `default: return nullptr`, silently skipping the assignment for that
variable entirely. **Fix:** handle `NK::My` directly in the per-element
assignment loop — look it up first (`lookupVar`) and only allocate if not
already declared. That "look up first" matters because `While` now
hoists one alloca per variable *before* the loop starts (mirroring the
existing single-variable `myCondPv` hoist) — the per-element assignment
loop lives inside the `while.cond` basic block, which is a loop
back-edge target, so an un-hoisted `alloca` placed there would
re-execute (and leak stack) on every iteration instead of running once.
Verified this doesn't regress with a 50,000-iteration `while (each ...)`
stress test (no crash, exact count). `If` needs no such hoist — its
branches aren't loop-carried, so a fresh per-evaluation alloca there is
fine and already how the pre-existing single-variable `if (my $x = ...)`
form has always worked.

This fixed the standard Perl "drain an iterator" idiom, which comes up
constantly for `each`, `splice`-based chunking, and multi-value generator
subs — the single highest-impact correctness bug found in the audit.
Tests: `tests/d100_list_assign_cond_smoke.pl`,
`tests/d100_list_assign_cond_deep.pl` (covers `while`/`if`/`until`/
`unless`, bare list-assignment without `my`, `splice`-based draining, an
if-inside-while nesting, the statement-level form staying unaffected, and
the 50k-iteration stress test).

### D101 — `each %hash` in scalar context returns the wrong value — **FIXED 2026-09-11**

```perl
my %h = (a=>1,b=>2,c=>3);
while (my $k = each %h) { print "$k\n"; }
# perl:  c / a / b  (actual keys, order unspecified)
# was:   2 / 2 / 2   (always the pair-array length, never a key)
```
Root cause: `src/codegen.cpp`'s scalar-context `case NK::EachFunc`
called `perl_each_hash` to get the `[key,val]` pair array, then
returned `perl_array_len(av)` — the *count* of the pair (0, 1, or 2) —
not element 0 (the key). Masked in casual testing because a truthy 2
happens to make simple `while (each ...)` loops iterate the right
*number* of times even though every `$k` is wrong.

**Fix**: return `perl_array_get(av, 0)` instead — the existing
runtime accessor already returns `undef` for an out-of-range index,
which is exactly the post-exhaustion case (an empty pair array), so no
new runtime code was needed. List-context `each %hash` (`my ($k,$v) =
each %h`) was already correct and untouched — only the scalar-context
case had the bug.

Verified against real Perl for: a multi-key hash iterated to
exhaustion (keys collected and sorted, since real iteration order is
unspecified), a single-key hash (first call returns the key, second
returns `undef`), an empty hash (immediately `undef`), and
re-iterating a hash after it auto-resets past exhaustion. Tests:
`tests/d101_each_scalar_{smoke,deep}.pl`.

### D102 — `die REF` loses the reference (breaks OO exceptions) — **FIXED 2026-09-10**

```perl
eval { die { code => 42 }; };
print ref($@), "\n";      # perl: HASH   |   was: (empty) (perlc, pre-fix)
print "$@\n";              # perl: HASH(0x...)   |   was: HASH(0x...) at FILE line N. (pre-fix)
```

Root cause (`src/runtime.c` `perl_die`, pre-fix): unconditionally called
`perl_to_string_dup(msg)` at the very start regardless of `msg`'s tag,
immediately losing reference identity for `die REF`/`die
$blessed_obj` — the standard Perl idiom for typed/OO exceptions
(hand-rolled or `Exception::Class`-style). Also wrongly appended the
`" at FILE line N."` location suffix even to a reference — confirmed
directly against real Perl that this suffix is *never* appended to a
reference, at top level or inside `eval` alike (only a plain string
message gets it).

**Fix**: `perl_die` now checks whether `msg` is a reference (any of
`PERL_REF_ARRAY`/`PERL_REF_HASH`/`PERL_REF_SCALAR`/`PERL_CODE_REF` —
covers plain and blessed refs alike, since blessing only sets
`blessed_class` alongside one of these tags, not a separate tag) before
deciding how to handle it: a reference skips the location-suffix logic
entirely and is assigned into `$@` via `perl_assign(&s_dollar_at, msg)`
— the same primitive already used elsewhere for scalar globals, which
already handles reference refcounting and `blessed_class` propagation
correctly — instead of being stringified into a throwaway string first.
The `$SIG{__DIE__}` handler now also receives the original reference
(not a freshly-stringified copy) when one was thrown, matching real
Perl's handler semantics. A plain string message (or no message at
all) is completely unaffected — same stringify + location-suffix path
as before. Verified against real Perl for: hashref, arrayref,
scalarref, and a blessed object, plus regression checks that plain
string dies (with and without a trailing newline) and a bare `die;`
(defaults to `"Died"`) are unchanged. Tests:
`tests/d102_die_ref_{smoke,deep}.pl`.

### D103 — integer overflow wraps instead of promoting — **FIXED 2026-09-11**

```perl
my $big = 9223372036854775807;  # IV_MAX
print $big + 1, "\n";            # perl: 9223372036854775808  |  was: -9223372036854775808 (wrapped)
print -9223372036854775808, "\n"; # perl: -9223372036854775808 (exact) | was: -9.22337203685478e+18
```
Real Perl's numeric model auto-promotes IV arithmetic that overflows
64-bit signed range into UV (if positive and within 64-bit unsigned
range) or NV (double), and its stringifier prints whole-valued NVs at
this magnitude using exact digits, not `%g`-style scientific notation.

**Threading a genuine UV type through the whole codegen/runtime type
system was judged too large and risky for what real-world code
confirms is a rare corner case** (see the "Real-world module survey"
reassessment above). Instead, this reuses the existing Math::BigInt
(mini-gmp) machinery already in the runtime — bounded and kept
distinct from a real, user-declared `Math::BigInt` object:

1. **`src/runtime.c` `perl_add`/`perl_sub`/`perl_mul`**: the existing
   D78 overflow check computed the native wrapped result and inferred
   overflow from its sign — a pattern that relies on signed-integer-
   overflow-being-undefined-behavior, which `-O2` can (and, verified
   empirically during this fix, *did* for some call sites but not
   others, depending on inlining) silently optimize away, defeating
   the check it implemented. Replaced with `__builtin_{add,sub,mul}
   _overflow`, which is well-defined at any optimization level. This
   alone was a pre-existing latent bug independent of D103's main fix
   (`perl_mul`'s old check also divided by a possibly-`INT64_MIN`/`-1`
   pair, itself separately UB).
2. On detected overflow, the exact result is computed via mini-gmp and,
   if it fits Perl's own UV range (non-negative, ≤ `UINT64_MAX` — the
   real boundary real Perl itself promotes across), returned as a new
   **unblessed** `PerlValue` (`tag=PERL_BIGINT`, `blessed_class=NULL`)
   — deliberately distinct from a real, user-declared (blessed)
   `Math::BigInt`, which keeps its existing unbounded-range behavior
   untouched (the blessed-overload-dispatch checks already at the top
   of each op fire first and return before any of this new logic
   runs). Beyond the UV range, falls back to `double` exactly as
   before. Chained arithmetic on an already-auto-promoted value
   re-derives exactly and re-checks the UV bound on *every* subsequent
   op — it does not stay "exact forever"; it demotes back to `double`
   the moment a chain of overflowing arithmetic would exceed
   `UINT64_MAX`, matching real Perl's own per-operation UV-vs-NV
   decision. Mixing an auto-promoted value with a real `Math::BigInt`
   naturally "graduates" it to full, unbounded range for free — the
   mpz-extraction helpers `Math::BigInt`'s own methods already use
   work on any `PERL_BIGINT`-tagged value regardless of blessing, so
   once a blessed operand is involved the existing overload dispatch
   takes over entirely.
3. **`src/codegen.cpp`**: the raw, unboxed i64 fast path (`emitExprI64`,
   used to skip boxing overhead for hot arithmetic) had zero overflow
   checking at all — this is the path the `$big + 1` repro actually
   went through, so the runtime fix alone wasn't suf'ficient. New
   `emitI64OverflowCheckedBinOp` wraps just the **outermost** operator
   of a top-level `+`/`-`/`*` with LLVM's overflow-checked intrinsics
   (`llvm.sadd/ssub/smul.with.overflow`), falling back to the boxed
   (now overflow-aware) runtime op only on the rare overflow branch —
   the common non-overflowing case emits the exact same instructions
   as before. Deliberately scoped to the outermost operator only (a
   nested arithmetic sub-expression's own overflow, if any, is
   unaffected) rather than redesigning `emitExprI64`'s recursive
   descent itself, which stays untouched.
4. **`src/parser.cpp`**: integer-literal parsing previously always fell
   straight to `double` for anything beyond `INT64_MAX` (D78) — losing
   exactness for the *entire* UV window, not just conveniently-round
   numbers (D103's own `-9223372036854775808` repro is this case: `2**63`
   parsed as a literal). A literal fitting `0..UINT64_MAX` now builds
   an unblessed auto-BigInt directly (represented as an ordinary `Call`
   node, `__auto_bigint_lit`, mirroring `__FILE__`'s existing pattern,
   intercepted in `emitCall`); beyond `UINT64_MAX` still falls to
   `double`, matching real Perl exactly.
5. **`perl_negate`** gained an unblessed-BigInt case: negating a
   literal like `-2**63` (a BigInt value of exactly `2**63`) now
   demotes back to a plain, exact `int` when the negated value fits
   signed 64-bit (as it does here — `-2**63 == IV_MIN`), instead of a
   lossy double.
6. `perl_to_int`/`perl_to_float`/`perl_is_true`/stringification
   (`perl_to_string`/`perl_to_string_dup`) all gained an unblessed-
   `PERL_BIGINT` case for interop; the numeric comparison operators
   (`perl_num_eq`/`lt`/`gt`/etc.) gained an exact mpz-based comparison
   path so comparing two overflowed values doesn't lose precision the
   way converting both to `double` first would (magnitudes in this
   range are well beyond a double's 53-bit mantissa).

**Found (not fixed) while verifying this — logged as D132**:
`emitBinOp`'s *separate* F64 "stay unboxed" fast path can convert a
BigInt-tagged **scalar variable** straight to `double` and add/sub/mul
natively, bypassing all of the above entirely (it never calls into
`perl_add`/etc.). This only ever surfaces as a 1-ULP divergence in the
narrow case of a value sitting exactly at the `UINT64_MAX` literal
boundary undergoing *further* arithmetic that itself crosses beyond
it — narrower still than D103's own already-narrow scope.

Verified against real Perl for: the write-up's exact `$big + 1` and
`-2**63` repros, chained overflow staying exact across multiple ops,
multiplication and subtraction overflow, negative-direction overflow
(no negative UV — correctly still falls to `double`, unchanged from
before this fix), ordinary non-overflowing arithmetic (unaffected),
mixing an auto-promoted value with a real declared `Math::BigInt`
(graduates to full range), and exact `==`/`<` comparisons against
overflowed values. Tests: `tests/d103_int_overflow_{smoke,deep}.pl`.

### D104 — indented heredoc `<<~IDENT` unsupported — **FIXED 2026-09-11**

```perl
sub f {
    my $x = <<~END;
        hello
        END
    return $x;
}
```
Root cause: `grep -n "<<~" src/lexer.cpp` found nothing — the `<<~`
indented-heredoc form (Perl 5.26+, strips the terminator line's own
leading whitespace from every body line) was never added; only
`<<IDENT`, `<<"IDENT"`, `<<'IDENT'` were recognized, so this was a hard
parse error (`unexpected token '<<'`), not silent-wrong-data.

**Fix** (`src/lexer.cpp` `readHeredoc`): checks for a leading `~`
immediately after the second `<` (before the existing quote/identifier
scan). When present, the terminator-line search matches with leading
whitespace stripped first, remembers that stripped prefix, and removes
it from every line of the collected body — mirroring real Perl's own
"strip the terminator's indentation from the whole body" rule. A body
line less indented than the terminator is a real-Perl fatal error;
this fix is permissive there instead, stripping only as much of the
prefix as a given line actually has (rather than erroring).

Verified against real Perl for: a basic multi-line body, the
interpolating (`<<~"IDENT"`) and non-interpolating (`<<~'IDENT'`)
quoted forms, and a body indented *more* than the terminator (leaving
correctly-computed residual indentation). Tests:
`tests/d104_indented_heredoc_{smoke,deep}.pl`.

### D106 — FLAT_ARRAY ref alias via array/hash element — **FIXED 2026-09-11**

```perl
my @arr = ([1,2,3]);
my $y = $arr[0];
$y->[0] = 99;
print "$arr[0][0]\n";   # perl: 99   |   was: 1 (stale)
```
(identical failure for a hash element, `$h{k}` in place of `$arr[0]`).

Same bug class as D105 (a FLAT_ARRAY/FLOAT_PAIR-tagged anon-array-ref
— Stage 22/23's compact storage for `[1,2]`-style literals — silently
forking into two independent arrays when aliased a second time),
narrowed to reading the ref back out of an **array or hash element**
specifically, rather than a plain scalar variable (which D105 already
covered). D105's fix already made `case NK::ScalarVar` in `emitExpr`
call `perl_promote_ref_array` before handing out its value; the
analogous `case NK::ArrayElem`/`case NK::HashElem` read paths did not.

This was deliberately left open when D105 shipped: the fix site sits
right next to the exact fast-path code (2D `ArrowDeref`-chain compound
assign, `llvm.assume(tag==FLAT_ARRAY)`) that caused a segfault
regression during D105's own fix, so it needed a careful read of every
neighboring fast path before touching it.

**Fix**: confirmed first that the `$arr[$i] op= rhs` / `$hash{key} op=
rhs` compound-assign fast paths, and the 2D `ArrowDeref`-chain fast
paths, are *separate* `case`/dispatch branches that call
`perl_array_get_ref`/`emitHashGetRef` directly themselves — they do
not route through the plain-read `case NK::ArrayElem`/`case
NK::HashElem` in `emitExpr` at all, so promoting there cannot reach
them. With that confirmed, both gained the identical
`perl_promote_ref_array` call D105 already added for `ScalarVar`.

Verified against real Perl for: array-element and hash-element alias
writes visible both directions (through the alias and through the
original element), plus an explicit regression check that the 2D
compound-assign and `ArrowDeref`-chain fast paths are unaffected.
Tests: `tests/d106_flat_ref_elem_alias_{smoke,deep}.pl`.

### D108 — plain string literals miss `\f`/`\a`/`\e`/`\b` — **FIXED 2026-09-11**

```perl
print "a\fb\ac\ed\be\n";
# perl: a<FF>b<BEL>c<ESC>d<BS>e   |   was: a\fb\ac\ed\be (literal backslash+letter)
```
Root cause: `src/lexer.cpp`'s double-quoted-string escape switch
(`readString`, used by plain `"..."` literals — unrelated to `s///`,
which D107 already fixed separately) only had cases for `n t r 0 x \
' " $ @`; `f`/`a`/`e`/`b` fell to the `default` branch, which passes
the backslash and letter through unchanged. Found while writing D107's
tests (a confound in a test's own comparison string). A second,
independent code path with the identical gap was also found while
fixing this: the `qq{...}` balanced-brace escape switch (a separate
manual scan, not shared with `readString`).

**Fix**: added `case 'f'`/`'b'`/`'a'`/`'e'` (mapping to `\f`, `\b`,
`\a`, `0x1b` respectively) to both switches.

Verified against real Perl for: each of the four escapes individually
(via `ord()`), a combined string exercising all four together, the
`qq{...}` form, and a regression check that the already-working
escapes (`\n`/`\t`/`\r`) are unaffected. Tests:
`tests/d108_string_escapes_{smoke,deep}.pl`.

### D132 — BigInt-tagged scalar var bypasses D103's overflow-aware ops — **FIXED 2026-09-12**

```perl
my $chain = 18446744073709551615;   # UINT64_MAX itself, fits UV exactly
$chain = $chain + 1;                 # now exceeds UV_MAX -> NV
print "$chain\n";
# perl:  1.84467440737096e+19
# perlc: 1.84467440737095e+19   (off by 1 ULP, pre-fix)
```

Found while verifying D103. Root cause: `emitBinOp` has a *separate*
F64 "stay unboxed" fast path (distinct from the i64 fast path D103's
`emitI64OverflowCheckedBinOp` intercepts) that, for a plain scalar
variable operand, converted it straight to `double` via `perl_to_float`
and added/subbed/muled natively — entirely bypassing
`perl_add`/`perl_sub`/`perl_mul`'s D103 BigInt-aware logic (confirmed
via `--emit-ir`: the add compiled to a direct `fadd double` on
`perl_to_float`-converted operands with no `perl_add` call). The
variable's tag isn't statically known, so the fast path's heuristic
silently truncated a BigInt-holding variable.

**Fix** (`src/codegen.cpp` new `emitF64BinOpWithBigIntGuard` +
`emitBinOp` wiring; `src/runtime.{c,h}` new `perl_is_bigint_pv`): the
F64 fast path for top-level `+`/`-`/`*` with at least one `ScalarVar`
operand now branches on a cheap, pure runtime tag predicate
(`perl_is_bigint_pv(PV*)`, marked read-only/NoUnwind/WillReturn for
GVN) on each variable operand — the PV* is loaded once before the
branch so it dominates both arms, following the branch-and-PHI pattern
D103's `emitI64OverflowCheckedBinOp` establishes. If EITHER operand is
BigInt-tagged, the boxed (D103-aware) `perl_add`/`perl_sub`/`perl_mul`
runs (with `freeIfOwned` on the operand temps); the non-BigInt branch
emits the *exact same* native F64 instructions as before, boxed via
`boxF64` so both arms yield a `PerlValue*` for emitBinOp's contract.
Literals are never BigInt-tagged at runtime (a D103 huge literal is
itself an emitCall producing a boxed PV*, which `emitExprF64`
rejects), so variable-free operands skip the wrapper entirely and
their code is unchanged. Verified with `--emit-ir`: for
`my $x = 1.5; my $y = $x + 2.25` the *fast* branch keeps the identical
`perl_to_float` + `fadd double` sequence, with only the one predictable
tag-compare/branch added; for a local unboxed float variable
(`lookupFloatVar` hit) the generated IR is byte-identical to the
pre-fix compiler, and `tests/nb.pl`'s hot loop IR is byte-identical
(no performance regression in the numeric kernels).

**Second, related pre-existing 1-ULP bug found and fixed while
verifying** (`src/runtime.c` `perl_to_float` + new
`perl_mpz_get_double`): mini-gmp's `mpz_get_d` *truncates* toward zero
instead of rounding to nearest (it masks off low limbs without
rounding), so ANY NV conversion of a BigInt at/above the 2^53 mantissa
boundary sat 1 ULP below real Perl's own (NV) cast — UINT64_MAX landed
at 0x1.fffffffffffffp+63 instead of 0x1p+64. This made even
non-fast-path cases diverge ("$big" stringification, `$big / 2`,
`$big + 0.5`, `$f + $big` all printed ...37095/...477 where perl
prints ...37096/...478). `perl_to_float`'s PERL_BIGINT case and D103's
`perl_auto_bigint_or_float` now convert via the exact decimal string +
`strtod` (correctly rounded to nearest by construction) through the
shared `perl_mpz_get_double` helper, matching real Perl byte-for-byte.
Note `perl_is_intlike`'s mpz paths and Math::BigInt method semantics
are untouched; D103's tests stay green.

Verified against real Perl for: the exact `$chain` repro; `$chain * 2`;
chained `+1+1`; `+=` and `*=` compound forms; mixing a BigInt var with
a plain float var in both operand orders; plain BigInt stringification
and `$big / 2`; subtraction within the UV window staying exact;
huge-literal operand (already-boxed D103 path); ordinary
float/int/mixed arithmetic; `--emit-ir` before/after identity for the
non-BigInt fast path (local var: identical; file-scope var: fast
branch identical, guard added); `arith.pl`, `nb.pl`, `nbody.pl`,
`fibn.pl`, `mbs.pl` green with FP tolerance. Tests:
`tests/d132_bigint_f64_fastpath_{smoke,deep}.pl`.

### D126 — `split` with a capturing-group pattern doesn't include captured delimiters — **FIXED 2026-09-12**

```perl
split(/(,)/, "a,b,c")
# perl:  ("a", ",", "b", ",", "c")   — 5 elements, delimiters included
# perlc: ("a", "b", "c")             — 3 elements, delimiters dropped (pre-fix)
```

Real Perl's `split` includes the text matched by any capturing groups in
the pattern as extra elements interleaved with the normal fields — a
documented, deliberate feature (used to keep the separators themselves).
`perl_split_regex` (`src/runtime.c`) always discarded everything between
`mstart`/`mend` (the whole match) and never inspected
`pcre2_get_ovector_pointer` past index 0/1 (the whole-match bounds), so
capturing groups' text was silently dropped. Named captures
(`(?<n>...)`) are ordinary capture groups to PCRE2 and were affected
identically.

**Fix** (`src/runtime.c` `perl_split_regex`, rewritten against real
Perl's actual split algorithm, derived case-by-case from perl 5.42
probes):

1. Each match's capture texts (from `pcre2_get_ovector_count(md)` —
   the match_data is created from the pattern, so this equals 1 + group
   count) are appended right after the field they ended, in
   group-number order. A group that did not participate in this match
   (optional group that failed its branch, e.g. `(x)?` on "a,b") still
   yields an element — **UNDEF, not omitted** (verified:
   `split(/(x)?,/, "a,b")` -> 'a', undef, 'b'); a participating-but-
   empty group yields "".
2. The walk was rewritten to track the *field start* separately from
   the scan position, matching real Perl's zero-width-match semantics,
   derived empirically: a **zero-width match at the field start is
   skipped** (no field, no captures — the empty match at 0 in "a,b"
   before the ',' at 1); a **zero-width match strictly inside a field
   ends it** (with this match's captures) and restarts at mstart,
   acting as a separator between characters exactly like the
   empty-pattern `//` case (`split(/x?/, "ab")` -> 'a','b'); a
   **consuming match always ends the field**, even when the field is
   empty (real Perl produces leading empty fields:
   `split(/(,)/, ",a,b")` -> '', ',', 'a', ',', 'b');
   no-match/end-of-string pushes the remainder **from the field start**
   (skipped zero-width matches may have left the scan position ahead of
   it). pos always advances, so the walk terminates for every pattern.
3. Consequences of the rewrite (all verified against real perl): LIMIT
   now counts *fields only* — capture texts are extra elements and
   never consume the LIMIT budget
   (`split(/(,)/, "a,b,c,d", 3)` -> a, ',', b, ',', "c,d"); the
   pre-existing **hang/garbage on all-zero-width patterns**
   (`split(/,?/, "a,b")` returned 0 elements, `split(/,*/, "a,xx,b")`
   hung) is fixed as a side effect (`/,?/ "a,b"` -> a, b;
   `/,*/ "a,xx,b"` -> a, x, x, b; `/x?/ "ab"` -> a, '', b); and the
   trailing-empty trim (`perl_split_trim_trailing_empty`, limit==0)
   also removes trailing UNDEF captures (verified
   `split(/(b)?,/, "a,")` -> ("a")), while never removing a trailing
   capture holding text (`split(/(,)/, "a,")` keeps the ','), and
   never touching the plain string-separator path (which can hold no
   undef).

Verified byte-for-byte against real Perl for: the original repro;
multi-group interleaving (`/(,)(;)/`, `((,)(;))` nested, `(?<n>,)`
named, `(?<x>,)(?<y>)`, `(\w)(\d)`, `(a)|(b)` alternation with undef,
`(,)|(:)`, `(,){2}`, `(:+)`, `(\s+)`, `(a*)`); optional-group undef
rendering; LIMIT 1/2/3/5 with one and two groups and with optional
groups; limit==0 trim with '', trailing-undef and capture interplay;
negative LIMIT (no trim, undef kept); leading empty kept; empty target
string; capture-with-empty-text -> ""; list-assignment usage; and five
plain-split regression checks (regex/string separator, LIMIT, trim,
negative LIMIT). Tests: `tests/d126_split_captures_{smoke,deep}.pl`.

### D125 — `use`/`no` pragma statements only parse at file top-level — **FIXED 2026-09-12**

```perl
sub foo {
    no warnings 'numeric';   # or: use strict;  — either one
    ...
}
# perl:  fine, scoped to the sub as expected
# perlc: Error: Parse error line 2: unexpected token 'warnings'  (pre-fix)
```

Found while writing D117's deep test. Root cause: `src/parser.cpp`'s
`use`/`no` handling lived inside `parseProgram()` (the file-level
statement loop) — not in `parseStmt()`, which is what every nested
block or sub body actually calls to parse its own statements. So
`use`/`no` only worked as the very first kind of statement the whole
file's top-level loop sees, never inside any nested scope. Confirmed
with both `no warnings '...';` and a plain `use strict;` inside a
`sub {}` — same failure, so this isn't `warnings`-specific.

**Fix** (`src/parser.cpp`, `src/parser.h`): the whole `use`/`no`
statement handling was extracted verbatim from `parseProgram()` into a
new private method `Parser::parseUseNoStmt()` (the caller has already
consumed nothing), now called from both `parseProgram()`'s file-level
loop and `parseStmt()` — so pragmas and module-`use`s inside any nested
scope parse the same way the file-top ones always did. The method
returns a Block whose args hold the statement(s) produced by one
use/no statement (0..n — `use parent` produces one SetIsa per parent;
fully-ignored pragmas produce an empty list), and both callers splice
those into their own statement lists (`parseStmt()` wraps the splice
in a `FlatBlock` so multi-statement results still run in order in the
current scope). Module inlining itself is unaffected: main.cpp's
`inlineModules()` token pass runs over the whole combined stream
regardless of statement nesting, so a `use Some::Module;` inside a sub
behaves like the file-top form. Note the `no` keyword is lexed as
IDENT (not a keyword token), so the dispatch condition checks both
`TK::KW_USE` and an IDENT "no".

Verified against real Perl for: `no warnings 'numeric';` inside a sub
(coercion still happens, sum identical), pragmas inside nested bare
blocks at several depths, pragmas in if/while bodies, `use POSIX
qw(floor)`-style module-`use` inside a sub actually importing
(tested with a fixture module, `tests/lib/D125Pragma.pm`), a pragma
immediately before a module-`use` in the same sub, file-top `use`s
unchanged, qualified access to a module's non-imported `@EXPORT_OK`
names after an explicit import, `no strict; no warnings; use integer;`
no-op forms, and the D112/D122/D127/D129/D121 module/lexer suites
staying green. Tests: `tests/d125_pragma_nested_{smoke,deep.pl}` +
`tests/lib/D125Pragma.pm`.

### D133 — double-free in the int/float-var Assign boxed fallback — **FIXED 2026-09-12**

```perl
sub f { my $acc = 0; { $acc = "x" + 0; } return $acc; }
my $v = f();
my $x = $v == 0;
print "$x\n";
# perl:  1
# perlc: segfault (allocator corruption from a double free)
```

Found while verifying D125's deep test (the pre-D125 2026-09-11
snapshot binary reproduces it identically — a pre-existing bug the
existing 305-test corpus never happened to hit). Trigger shape: an
int-or-float-promoted variable assigned a boxed owned temp (a
string→number coercion result) inside a bare block, with the variable
later read via a numeric comparison.

Root cause (`src/codegen.cpp`, `case NK::Assign`, the int/float-var
boxed-RHS fallbacks at the `lookupIntVar`/`lookupFloatVar` branches —
"RHS not purely integer/numeric — extract int/float from boxed value"):
after `perl_to_int`/`perl_to_float`-ing the boxed RHS into the unboxed
alloca, the code called `freeIfOwned(rv)` **and then `return rv`** —
handing the already-freed pointer back to the caller, whose statement
context (`ExprStmt`'s `freeIfOwned`, or `emitBlockLast`'s clone+free)
frees owned temps a second time. `isOwnedTemp` recognizes the
`perl_add`-family results, so `"x" + 0` was exactly such an owned
temp: freed twice. `perl_free` returns the PV to the slab pool
immediately, so the second free corrupts the freelist; the crash
surfaced later, at an unrelated allocation (`perl_alloc_undef`,
`perl_concat`), which is why it looked like a string-printing bug at
first (confirmed via gdb: SIGSEGV in `perl_concat` on a poisoned
pointer; under valgrind, SIGILL "illegal opcode" in `perl_alloc_undef`
— code/allocator corruption, classic double-free).

**Fix**: both fallbacks (int and float twins) now clone the boxed temp
for the caller *before* freeing it (`perl_clone` + `freeIfOwned`) so
each side owns its own value — the same discipline every neighboring
Assign path already follows. The common fast paths (`emitExprI64`/
`emitExprF64` succeeding, no boxing at all) are untouched.

Verified against real Perl for: the exact repro; the float-var twin
(`$acc = "3.75" + 0`); nested bare blocks with two coercion assigns;
the top-level (non-sub) form; a call-result RHS; a 200-iteration
allocator-stress loop; and the original crash shape passed as a call
argument (`checker("f", f() == 0)`). Tests:
`tests/d133_assign_double_free_{smoke,deep}.pl`.

### D134 — `syscall()` pointer-argument writes land in a pushed clone, invisible to the caller — **FIXED 2026-09-12**

```perl
my $buf = "\0" x 16;
my $ret = syscall(228, 4, $buf);   # SYS_clock_gettime, CLOCK_MONOTONIC
my ($sec) = unpack("LL", $buf);
# perl:  sec ≈ 17551 (kernel wrote the timespec into $buf)
# perlc: sec = 0  (pre-fix — kernel wrote into a pushed CLONE of $buf)
```

Found via `make test`: `tests/xs_ffi.pl`'s
`clock_gettime_sec_positive`/`clock_gettime_realtime_sec_positive`
assertions failed (buffer stayed all-zeros) while real perl passed.
Root cause: syscall's codegen built the argument array with
`perl_array_push`, which **clones** every element (`perl_clone` — a
fresh `sval` malloc for strings), and `perl_syscall`
(`src/runtime.c`) then handed the *clone's* `sval` to the kernel as
the pointer argument. The syscall dutifully wrote into the clone; the
caller's own cell never changed. This is the same in-place-buffer
mechanism `vec($str, off, bits) = val` relies on — which works,
because vec's codegen passes the variable's stable cell directly
rather than pushing a clone — applied to a path that broke it.

**Fix** (`src/codegen.cpp` `case "syscall"` in `emitCall`): each
argument is now pushed with the existing `perl_array_push_nc`
(no-clone, borrowed-ownership push — runtime already had it for
closure captures) and the array shell is torn down with the existing
`perl_array_free_nc` (elements never freed by the array); genuinely
owned temp elements are `perl_free`d explicitly after the call. So
`emitExpr($buf)`'s stable cell is what `perl_syscall` sees, and kernel
writes land in the caller's own `sval` (length unchanged, as with
real perl's fixed-size buffer). A temporary non-variable buffer
(`syscall(228, 4, "\0" x 16)`) now writes into the temp and discards
it with the temp.

**Verified divergence, deliberately left as-is:** real perl dies with
`Modification of a read-only value attempted` when a *literal/temp*
string is passed to a syscall that would write through it (perl marks
syscall lvalue-targets read-only); perlc has no read-only-value
enforcement and silently succeeds. Documented here rather than
emulated — the deep test deliberately excludes the temp case so it
stays byte-for-byte comparable.

Also fixed in passing: the arg array was leaked on every syscall
(never `perl_array_free`d) — now released via `perl_array_free_nc`.

Verified against real Perl for: CLOCK_MONOTONIC and CLOCK_REALTIME
returns (ret==0, sec positive/large, nsec in range), realtime >
monotonic, a reused buffer, a scalar cell that previously held a
number then a string, 100 iterations (ownership-slip/corruption
detector), a non-buffer syscall (`getpid`) unaffected, and the four
`make test` `xs_ffi.pl` clock assertions now passing (47/47
assertions, `make test` exit 0). Tests:
`tests/d134_syscall_buf_{smoke,deep}.pl`.

### D135 — sub-scope int-promoted variable truncates a later NV assignment — **FIXED 2026-09-13**

```perl
sub f { my $acc = 0; $acc = 5.5; return $acc; }
print f(), "\n";
# perl:  5.5
# perlc: 5   (truncated to the int part, pre-fix)
```

Found while writing D133's deep test (`call_result_coerce` assertion
failed). Pre-existing — reproduces identically on the 2026-09-11
snapshot binary. Root cause: inside a sub, a variable initialized with
an integer literal (`my $acc = 0;`) is int-promoted to an unboxed i64
alloca (`case NK::My`'s `emitExprI64` unbox branch); every later
assignment then routes through `case NK::Assign`'s int-var branch
(`lookupIntVar` hit), whose boxed-RHS fallback unconditionally
`perl_to_int`s the value before storing. `case NK::CompoundAssign`'s
int-var branch had the same truncation (`/= 2` on an int-promoted var
held 1, not 1.5). Real Perl has no such sticky per-variable type.

Confirmed shapes (all truncated pre-fix, all inside a sub): literal
float RHS (`= 5.5`), string-coercion RHS (`= "7.25" + 0`), sub-call
RHS returning an NV, even a plain string RHS (`= "7.25"` — coerced
through `perl_to_int`), chained self-assignment (`$t = $t + 0.5`),
and division (`$q = 1/2`, `$q /= 2`). Also fired for a `my $x = 0;`
declared inside a nested bare block at file scope (the block isn't a
sub, but the var was still int-promoted and truncated). File-scope
direct declarations were already correct; an uninitialized `my $acc;`
then assigning 5.5 was also correct — it's specifically the int-shape
initializer that triggered promotion.

**Fix** (`src/codegen.cpp`, `src/codegen.h`): int-promotion in `case
NK::My`'s unbox branch is now refused when a body scan says the
variable's scope ever writes it a value that isn't statically
int-only. The scan root is the variable's lifetime scope: the
enclosing sub's body, or (bare block at file scope) the program body —
the same body-scan machinery the `@_` promotion path already uses,
extended with three new conservative walkers:

- `rhsIsIntShapedCtx` — an expression is int-only iff it's an IntLit,
  a `+ - * %` BinOp/CompoundAssign over int-only operands, a unary
  minus of an int-only operand, or a ScalarVar read of a variable in
  the provably-int-only set (or the variable itself — a self-referencing
  `$i += $i` stays int). FloatLits, StringLits, call results, `/`/`**`
  ops, and everything else are treated as possibly-fractional.
- `d135ComputeIntSet` — computes that set to a **fixpoint**: start with
  vars whose every write's RHS is int-only without variable operands;
  repeatedly admit vars whose RHS operands are all IntLits or already
  admitted vars. This is what keeps the classic hot idiom
  `my $s = 0; for my $i (1..1000000) { $s += $i; }` on the i64 fast
  path: `$i` (whose writes are the loop's self-increment) is admitted
  round 0, `$s` round 1, and the generated IR is **byte-identical** to
  the pre-fix compiler for the pure-int case (verified via
  `--emit-ir`), so no numeric-kernel performance is lost.
- `assignsFloatLikeRhs` / `readsFloatSensitive` — walk the scan root
  for any write to the name with a non-int-shaped RHS (or any
  float-sensitive read: `/`, `**`, sqrt, unary minus). When found, the
  declaration either takes the float-unbox path (if the body never
  uses the name in a position where a plain double is observably
  different from a real PerlValue* — `floatVarUseSafe`, new, checks
  string ops/ref-taking/call args/etc.) or falls through to the always-
  correct boxed PV path.

Note the CompoundAssign-sval subtlety this surfaced: CompoundAssign
nodes store the **bare** operator in `sval` (`"/"` for `/=`, `"+"` for
`+=` — see `parseCompoundAssign`), which the first-attempt scanners
wrongly checked as `"/="`/`"+="` and therefore never matched; the
wiring now checks the bare forms. With promotion refused, the
truncating int/float-var Assign and CompoundAssign branches are never
reached for such variables — the boxed PV path stores the true value.

Verified against real Perl for: every trigger shape above (sub-scope
literal/coercion/call/string RHS, chained, division both statement and
compound forms), the float twin (`my $v = 0.5; $v = 3;` holds 3 and
prints `3` like perl, not `3.0`), nested bare blocks, assignment inside
an if body, formatting parity (`5.5` prints as `5.5`), a 1e6-iteration
pure-int counter staying exact with byte-identical IR, a mixed
int+float sub, int-variable copies (`$b = $a; $b += 4`), and ordinary
string/numeric behavior. Full harness 321/321 (with D128's fixtures
merged in the same binary), `make test` 47/47, `bench/nb.pl` and
`bench/mbs.pl` within their normal runtimes. Tests:
`tests/d135_int_promo_nv_{smoke,deep}.pl`.

## Remaining product gaps (not logged as D-numbers)

Real perlguts XS (SV*-ABI XSUBs) and complex CPAN (advanced `our`/OO —
POD is skipped). Typeglob `{IO}`/`{FORMAT}` slots are not implemented.
String `eval EXPR` sees outer `my`. Runtime `eval`/`do` still needs
clang+perlc
on the target.

**Auto-parallel `map` / counted loops:** counted `for` is Stage 45
(`autopar` / `outerpar`). Closed-body `map`/`grep`/`foreach @arr` is
Stage 46 (`mappar`). There is still no loop-carried dependence analyzer;
integer-range `foreach (LO..HI)` with disjoint `$a[$i]` stores, and
variable-length `map` concat, stay sequential.

**2026-09-09 note:** `src/runtime.c` (commit `706b478`, "updates") added
`perl_glob_set_io`/`perl_glob_get_io`/`perl_glob_slot` — runtime support
for `*FH{IO}` / `*FH{SCALAR}` / `*FH{FORMAT}` etc. — but nothing in
`src/parser.cpp` or `src/codegen.cpp` calls these (`grep -rn
"perl_glob_slot\|perl_glob_get_io" src/codegen.cpp src/parser.cpp` is
empty). This is dead code: the runtime half of `*FH{IO}` exists but the
syntax `*FH{IO}` still isn't parsed, so the feature is not actually usable.
Finishing the parser/codegen wiring is now most of the way there — see
the missing-features priority list below.

**2026-09-10 note:** there is no `Exporter`/`@EXPORT`/`@EXPORT_OK`/
`import` mechanism at all (grepped `src/codegen.cpp`/`src/parser.cpp`
for `Exporter`/`import`: zero hits). `use Foo;` only does something
meaningful for the hardcoded set of builtin modules perlc special-cases
(List::Util, Scalar::Util, POSIX, Getopt::Long, Data::Dumper,
File::Basename, Carp, etc.). An ordinary pure-Perl CPAN module that
defines subs and relies on `Exporter` to import them unqualified into
the caller's namespace has no support path today — this sits outside
the current whole-program single-token-stream model (see D112) and is
architecturally the single biggest blocker to "arbitrary pure-Perl CPAN
module just works," bigger than any individual D-numbered item. See
`MVP_ROADMAP.md`.

See "PRIORITY LISTS" below for the ranked top-10 correctness fixes and
top-10 missing features that came out of the 2026-09-09 audit, and
`MVP_ROADMAP.md` for the 2026-09-10 multi-agent review's re-ranking
against the "common CPAN modules work" goal specifically.

## PRIORITY LISTS (2026-09-09 audit; superseded in priority order by MVP_ROADMAP.md's 2026-09-10 Tier 0/1/2 — kept here for history)

### Top 10 correctness fixes (ranked; do these before new features)

1. ~~**D99** — `my @b = @a;` aliases array storage instead of copying.~~ **FIXED 2026-09-09**, see above.
2. ~~**D105** — aliased reads through a shared array-ref don't see writes made through another alias.~~ **FIXED 2026-09-09**, see above.
3. ~~**D100** — list assignment as a boolean condition always evaluates false.~~ **FIXED 2026-09-09**, see above.
4. ~~**D107** — `s///` replacement text doubles backslash escapes (and never processed `\t`/`\n`/etc. either).~~ **FIXED 2026-09-10**, see above.
5. **D109** — arbitrary variable interpolation (`$name`, `@arr`) in `s///` replacement text doesn't work at all — only `$0`-`$9`/`$&` (capture refs) are recognized. Found while fixing D107; needs codegen-level string-interpolation support for the replacement text (the same machinery regular `"..."` interpolation already has), materially bigger than D107 itself. Now the top open correctness item — real-world-sourced.
6. **D110** — `$Package::var` isn't a true cross-scope global — an arbitrary fully-qualified variable (not declared via `our`) auto-vivifies as a plain variable in whichever scope first references it, so setting it at file scope and reading it inside an unrelated `sub` sees nothing. Found while implementing Data::Dumper's `$Data::Dumper::Sortkeys` support. General bug, not module-specific.
7. **D106** — same bug as D105, narrowed to reading a FLAT_ARRAY/FLOAT_PAIR ref back out of an array/hash element (`$arr[0]`, `$h{k}`) rather than a scalar variable. Deliberately left open — the fix site sits next to the exact fast-path code that caused a segfault regression while fixing D105.
8. **D102** — `die REF` / `die $blessed_obj` loses the reference; `$@` is always stringified and gets a wrongly-appended `" at FILE line N."` (`src/runtime.c` die/eval-catch path). Breaks all OO/typed exception handling — real-world impact, not a corner case.
9. **D108** — plain double-quoted string literals don't recognize `\f`/`\a`/`\e`/`\b`. Found while fixing D107 (a confound in a test's own comparison string). Narrow, low real-world frequency (these four escapes are rare outside terminal-control code) but a genuine, separate bug in `src/lexer.cpp`'s string-literal escape switch.
10. **D101** (corner case, kept for completeness) and **D103** (corner case, kept for completeness) — see the 2026-09-09 reassessment above; `pidigits.pl`'s mini-gmp `extract_digit` divergence (pre-existing, documented, skipped in the harness).

The 2026-09-09/10 real-world module survey (see above) is a standing
reminder to re-derive this list from actual code rather than only mining
variations of already-known bugs — that's how D107, D109, and D110 were
found, and how D101/D103 got correctly demoted. Re-run `make test-tsan` /
`make test-valgrind` after each further correctness fix — `make
test-all` re-passed clean (263/263) after the D99/D105/D100/D107 fixes
and the three new builtins, but TSan/valgrind haven't been re-run since,
and D106 in particular (aliased pointers, tag promotion) is exactly the
shape of bug those tools are
positioned to catch collateral damage from once it's fixed.

### Top 10 missing features (ranked by likely impact)

1. **`while (...) { } continue { }` block** — hard parse error, core language feature independent of any module. Found via the 2026-09-09 real-world survey (`/usr/bin/dbilogstrip`).
2. **`q[...]`/`qq[...]`/`qw[...]` don't balance nested `[`/`]`** the way `qq{...}` already balances nested `{`/`}` — hard parse error. Found via the real-world survey (`/usr/bin/ptardiff`'s multi-line `q[...]`-delimited usage text).
3. **`qr/PATTERN/` is not implemented as a value type at all** — blocks storing/passing a compiled regex (e.g. `fileparse($path, qr/\.[^.]*/)`, found in `/usr/bin/ptardiff`). A prerequisite for full regex-as-value idioms generally, not just File::Basename's suffix argument.
4. **D104** — indented heredoc `<<~IDENT` (Perl 5.26+) — hard parse error, common modern-Perl idiom, lexer has zero support today.
5. **`\my $var` / `\my %var`** (reference to an inline lexical declaration, e.g. `GetOptions(\my %opt, ...)`) — parse error. Found in `/usr/bin/lwp-dump`, a real (if newer-style) Getopt::Long idiom.
6. **Typeglob `{IO}}`/`{FORMAT}` slots** — parser/codegen wiring only; the runtime half (`perl_glob_slot` etc.) already landed unused (see note above) — this is now a small, well-scoped piece of work, not a new subsystem.
7. **~~Full XS / DynaLoader~~ → downgraded to "real perlguts XSUBs only"** — the DynaLoader-compatible FFI (phase 2, 2026-09-14) implements `dl_load_file`/`dl_find_symbol`/`dl_install_xsub`/`dl_error`/`bootstrap` + `XSLoader::load` natively (see below), so `use DynaLoader; bootstrap(Module)` and the raw-C `dl_*` surface work for perlc-built `.so`/`.pl` modules and for hand-built C libraries via `XS::call`. What remains impossible without an SV-ABI emulation layer is loading genuine perlguts XSUB modules compiled against real perl headers.
8. **Complex CPAN OO / advanced `our`** — parser still fails on some advanced module patterns; blocks `-pm`-installed dependencies with nontrivial internals. Confirmed again via the real-world survey (`Debian::Debhelper::Dh_Lib.pm` — a real, if Debian-specific, module — still fails to parse once its own missing-module error is worked around).
9. **DBI beyond the SQLite subset** — no MySQL/Postgres drivers, no full DBI method surface.
10. **`given`/`when` / smart-match `~~`**, `format`/`write`, runtime `eval`/`do FILE` needing `clang-22`+`perlc` on the target, `sprintf`/`printf`'s `%vd` vector flag, and POD being skipped/not introspectable — all previously-logged lower-impact items, unchanged by this pass.

Diamond `<>` / `<ARGV>`, `__DATA__`/`<DATA>`, `use utf8`, `unshift @{EXPR}`,
and `exists $h{a}{b}`: `diamond_{smoke,deep}.pl`, `data_section_{smoke,deep}.pl`,
`utf8_source_{smoke,deep}.pl`, `unshift_exists_{smoke,deep}.pl`.

## Real-world module survey (2026-09-09)

Before continuing down the synthetic-probe D-number list, compiled ~36
unmodified real Debian system Perl scripts (`dpkg-*`, `dh_*`, `lwp-*`)
plus common real-world module usage patterns, to check whether the
remaining open items (D101/D103 especially) were actually likely to
matter in real code, or whether something bigger was being missed.
Only 6 of 36 scripts even compiled — most failures were missing
Debian-internal modules (untestable here, not a perlc bug) or complex OO
in an inlined dependency (an already-documented gap) — but digging into
the failures surfaced genuinely high-impact, previously-unknown gaps:

- **`Getopt::Long` was completely unimplemented** — `GetOptions(...)`
  silently resolved to nothing and returned false, so every script using
  it (probably *the* most common way real Perl CLI tools parse `@ARGV`;
  found broken in `/usr/bin/debconf-escape` on the test system) fell
  straight into its own error-handling path no matter what flags were
  passed. **FIXED** — see below.
- **`Data::Dumper` was completely unimplemented** — `Dumper(...)`
  silently produced no output; one of the most common debugging tools in
  real Perl code. **FIXED** — see below.
- **`File::Basename` was completely unimplemented** — `basename()`/
  `dirname()` silently returned empty strings instead of erroring;
  common path-manipulation utility. **FIXED** — see below.
- **`while (...) { } continue { }` is a hard parse error.** Core
  language feature, unrelated to any module. Not fixed — logged as a
  missing-feature item (see priority list below).
- **`q[...]` (and presumably `qq[...]`/`qw[...]`) don't balance nested
  `[`/`]`** the way `qq{...}` already balances nested `{`/`}`. Hard
  parse error; bit a real script's multi-line `q[...]`-delimited usage
  text. Not fixed — logged as a missing-feature item.
- **D107 — FIXED 2026-09-10.** `s/\\/\\\\/g; s/\n/\\n/g;` on a string
  with no literal backslashes doubled the inserted backslash (`perl`:
  `hello world\n`, `perlc`: `hello world\\n`). Root cause: the
  replacement text of `s/PATTERN/REPLACEMENT/` is parsed like a
  double-quoted string in real Perl (backslash escapes processed, plus
  `$1`../`$&` capture interpolation) — but `src/runtime.c`
  `perl_regex_subst`'s replacement-expansion loop only ever handled
  `$0`-`$9`/`$&` and copied every other character, *including backslash
  sequences*, straight through verbatim (confirmed via the lexer: `s///`
  captures pattern and replacement 100% raw, with zero escape
  processing — `readSubst` in `src/lexer.cpp` explicitly preserves
  `\X` pairs unexamined, so nothing upstream does this work either).
  Not just `\\` — `\t`/`\n`/etc. inside a replacement also stayed as
  literal 2-char backslash+letter instead of becoming the actual
  escape character (`s/X/\t/` produced 2 literal chars, not a tab).
  **Fix:** the expansion loop now recognizes `\\ \n \t \r \f \b \a \e
  \0 \$ \@` before falling back to "unknown escape: drop the backslash,
  keep the character" for anything else, matching Perl's own fallback
  for an unrecognized double-quote escape. `/e` replacements
  (`perl_regex_subst_e`, a separate function that evals the replacement
  as code) are unaffected. Verified against the real
  `/usr/bin/debconf-escape` script (both `-e` and `-u` modes) and a
  battery of escape/capture/global-flag combinations. `make test-all`
  re-passed clean (263/263, no regression) plus the 2 new tests.
  Tests: `tests/d107_subst_replace_escapes_{smoke,deep}.pl`.

  **Found via this work, not fixed — now logged as D109 and D108:**
  - **D109** (new): arbitrary variable interpolation (`$name`, `@arr`)
    in `s///` replacement text doesn't work at all — only `$0`-`$9`/`$&`
    (capture refs) are recognized. Fixing this needs codegen-level
    string-interpolation support for the replacement text (the same
    machinery regular `"..."` string interpolation already has), not a
    runtime escape-table fix — a materially bigger change than D107
    itself.
  - **D108** (new): plain double-quoted string literals (ordinary
    `"..."`, unrelated to `s///`) don't recognize `\f`/`\a`/`\e`/`\b` —
    confirmed via `perl -e 'print length("\r\f\a\e")'` → `4` vs perlc's
    `7` (the unrecognized escapes pass through as literal
    backslash+letter pairs). `src/lexer.cpp`'s double-quoted-string
    escape `switch` (~line 134) only has cases for `n t r 0 x \ ' " $
    @`. A different code path than D107 (lexer string-literal parsing,
    not runtime `s///` replacement expansion) — narrow, low real-world
    frequency (these four escapes are rare outside terminal-control
    code), but a genuine, separate bug.
- `\my %opt` (reference to an inline lexical declaration, e.g.
  `GetOptions(\my %opt, ...)`, found in `/usr/bin/lwp-dump`) is a parse
  error. Not fixed — a parser gap independent of Getopt::Long itself.
- `qr/PATTERN/` is not implemented as a value type at all (confirmed via
  grep — no lexer/parser/codegen/runtime support). This blocks the
  `fileparse($path, qr/\.[^.]*/)` idiom (found in `/usr/bin/ptardiff`)
  and anything else that stores/passes a compiled regex as a value. Not
  fixed — a separate, larger missing feature; `File::Basename`'s
  `basename`/`fileparse` suffix arguments only support plain strings as
  a result (documented in `perl_basename`'s comment).

### Getopt::Long — FIXED 2026-09-09

`src/runtime.c` `perl_getopt_long()` (dispatched from `src/codegen.cpp`'s
`"GetOptions"`/`"Getopt::Long::GetOptions"` case, which builds a plain
array of the raw call arguments — spec strings and ref targets, evaluated
normally so `\$x`/`\@x`/`\%x` already produce real REF_SCALAR/REF_ARRAY/
REF_HASH values — plus the live `@ARGV` array). Supports both calling
conventions (`GetOptions(spec=>ref,...)` and `GetOptions(\%opt,
spec,...)`), boolean flags, alternate names (`"foo|f"`), negation
(`"foo!"`/`--no-foo`), increment (`"foo+"`), typed values (`=s`/`=i`/
`=f`), array-collecting (`=s@`) and hash-collecting (`=s%`) options, long
(`--foo`, `--foo=val`, `--foo val`) and short (`-f`, `-f val`) forms,
`--` end-of-options, and unknown-option failure with the real
`"Unknown option: name"` stderr message (lowercased, matching real
Getopt::Long's own — slightly surprising — behavior). Mutates `@ARGV` in
place to remove recognized options, matching real Getopt::Long's
contract.

Deliberately NOT supported (documented simplifications, none seen in the
real-world scripts this was built against): bundled short options
(`-abc`), glued short values (`-fVALUE` — verified real default-config
Getopt::Long rejects this too, as "Unknown option: fvalue"), optional-
value (`:s`, treated as required `=s`), `pass_through`/`gnu_getopt`
config. Tests: `tests/getopt_long_{smoke,deep}.pl`.

### Data::Dumper — FIXED 2026-09-09

`src/runtime.c` `perl_dumper()`. Reproduces the default `Indent=2` style
byte-for-byte: nested structures are indented to (column of their
opening bracket) + 2, and the closing bracket goes back at that same
column — which depends on the actual rendered width of everything
before it on the line (key length, `"bless( "` prefix, etc.), not a
fixed per-depth indent. Supports hash/array refs (arbitrarily nested),
scalar refs, blessed objects (`bless( {...}, 'Class' )`), `undef`, and
the IV-unquoted / NV-and-string-quoted distinction real Dumper makes
(`Dumper(42)` → `42`, `Dumper(3.5)` → `'3.5'`).
`$Data::Dumper::Sortkeys` is honored — but only within the same lexical
scope it was set in, because codegen resolves it via a plain in-scope
variable lookup rather than a true cross-package global read (see next
paragraph). Tests: `tests/data_dumper_{smoke,deep}.pl`.

**Found via this work, not fixed — now logged as D110:** `$Package::var`
(an arbitrary fully-qualified global not declared via `our`) is not a
true cross-scope global in perlc — it auto-vivifies as a plain variable
in whatever scope first references it, so `$Data::Dumper::Sortkeys = 1;`
at file scope is invisible from inside an unrelated `sub`. This is a
real, separate, pre-existing correctness gap in general `$Pkg::var`
handling (not specific to Dumper) — logged as a missing/incorrect-feature
item on the priority list below rather than fixed here, since properly
fixing it means giving arbitrary qualified names real global storage,
which is a larger change than "implement Dumper."

Also (not a Dumper bug): an all-numeric array/hash-value literal (e.g.
`[1,2,3]`) that takes the Stage 22/23 FLAT_ARRAY/FLOAT_PAIR fast path
(see D105/D106 above) loses the IV/NV distinction in that optimization's
raw `double[]` storage, so Dumper prints its elements quoted
(`'1','2','3'`) instead of bare (`1,2,3`) — a pre-existing
representational limitation of that fast path, confirmed independent of
the Dumper implementation itself (mixed-type arrays, which don't take
the fast path, dump correctly).

### Exporter mechanism + DynaLoader-compatible FFI — 2026-09-14

Two capability additions (not D-number defects — these close roadmap
items from `MVP_ROADMAP.md`).

**D136 — bareword `=>` auto-quote** (`src/parser.cpp`): real Perl
auto-quotes EVERY bareword before a fat comma, including its own
keywords — `my %t = (all => 1, sub => 2, and => 3);` is exactly
`('all','1','sub','2','and','3')` (verified directly). perlc's lexer
classifies `all`/`sub`/`and` as keyword tokens (KW_ALL, KW_SUB, ...),
which fell into the builtin-keyword parse branches and died as
`unexpected token '=>'` — `my %t = (all => 1);`, one of the most common
hash-literal spellings, was a hard parse error. Fixed at the top of
`parsePrimary`: any token carrying text that is not itself a delimiter/
number/string/regex, when immediately followed by `=>`, returns
`makeStr(text)` — with the `=>` left for the surrounding list loop to
consume as the pair separator (eating it there strands the value).
Also part 2: in hash-subscript key context (`inKeyContext_`, set around
`$h{...}` key parsing), ANY bareword-ish token is the string key
whatever follows — `my @a = @{ $r->{all} };` previously died
"unexpected token '}'" because the inner key `all` fell into the
KW_ALL builtin branch which then demanded args and hit the closing
brace. Real Perl: barewords are strings in key position, no exceptions.

**D137 — `qw(...)` slice key specs spread into individual keys**
(`src/parser.cpp` HashSlice/ArraySlice parse loops + `src/codegen.cpp`
DeleteFunc): `@h{qw(a b)}` is exactly `@h{('a','b')}` in real Perl.
perlc parsed the single QWORDS token as ONE element; codegen turned
that into one undef key lookup, so multi-key qw slices silently came
back empty, and `delete @h{qw(a b)}` deleted nothing. All four
slice-form parse sites (deref-brace, deref-bracket, named-hash-brace,
and the delete statement's own hash/array slice branches) now spread a
QWORDS token into individual string keys/indices, and the delete
codegen handles the resulting per-key StringLit args.

**Exporter mechanism** (`src/main.cpp` `scanExports`/`inlineModules`):
`%EXPORT_TAGS = (tag => [...])` is parsed at compile time (value forms:
`qw(...)`, `['a','b']`, `["a"]`, and `\@EXPORT_OK`/`[@EXPORT_OK]` refs
resolving to the already-scanned `@EXPORT_OK` contents), exposed as
`TAG:<name>` entries. `use Module qw(:tag)` expands via the tag's list;
`:all` expands to the module's own `TAG:all` when defined — matching
real Exporter, which does NOT auto-include `@EXPORT` names in a custom
`:all` tag (verified: a module with `@EXPORT` and `:all => \@EXPORT_OK`
does not export the `@EXPORT` names); when the module has *some*
`%EXPORT_TAGS` but no `:all` tag, real Exporter dies and perlc now dies
with the same message; the `@EXPORT`+`@EXPORT_OK` union is used only
when the module declares no `%EXPORT_TAGS` at all (the sloppy-module
case real scripts assume works). `&`-sigil'd export names
(`qw(&pod2usage)`, real Pod::Usage style) strip the sigil before
matching/aliasing. Tests: `tests/exporter_tags_{smoke,deep}.pl` +
`tests/exporter_slice_keys_{smoke,deep}.pl` (+ `tests/lib/E/Tagged.pm`),
all byte-for-byte vs real perl.

**DynaLoader-compatible FFI, phase 2** (`src/runtime.c`, `src/
codegen.cpp`, `src/main.cpp`): `use DynaLoader;` is now accepted, and
the native surface is `DynaLoader::dl_load_file($path, $flags)` →
opaque libref (a 1-based integer index into an internal dlopen-handle
table; real perl's libref is equally opaque), `dl_find_symbol($libref,
$sym)` → opaque symref (index into a dlsym-result table),
`dl_install_xsub($perl_name, $symref)` (registers the fn pointer as a
Perl-callable sub under that name — the perlc XSUB convention is
`PerlValue *(*)(PerlArray *args, int ctx)`, the same shape every
perlc-compiled sub has; raw-C ABIs stay on `XS::call`'s signature
dispatch), `dl_error()`, and `bootstrap($module [, $version])` +
`XSLoader::load($module [, $version])`. bootstrap implements real
DynaLoader's flow with a perlc twist: it searches `PERLC_LIB`/`PERL5LIB`
+ `.`/`lib` for `auto/<Mod/pname>/<Modfname>.so` (real DynaLoader's
layout) and — the twist — also `<Modfname>.pl`, compiling it on demand
via the same `PERLC_SELF_PATH --do-lib` subprocess `do FILE` uses; the
loaded module's subs register into this process's registry, and the
boot hook is called under `<Module>::boot` (perlc convention, unambiguous)
with real DynaLoader's `<Module>::boot_<mangled>` and bare
`boot_<mangled>` also tried. Fixtures: `tests/lib/auto/My/Clib/Clib.so`
(hand-built C library: `my_add`, `my_greet`, `my_scale`) and
`tests/lib/auto/My/Pxs/Pxs.pl` (perlc-compiled bootstrap module). Tests:
`tests/dynaloader_ffi.sh` (self-verifying, outside the stdout-diff
harness corpus like d128's — the behaviors exercised are perlc-specific
by design: real perl cannot bootstrap a perlc-compiled module). Real
perlguts XSUBs (SV*-ABI, compiled against real perl headers) remain out
of scope — that would require an SV emulation layer.

### File::Basename — FIXED 2026-09-09

`src/runtime.c` `perl_basename`/`perl_dirname`/`perl_fileparse`. Matches
real File::Basename's behavior: trailing slashes stripped before
splitting, `dirname("/")` is `"/"`, `dirname` of a slash-less path is
`"."`, `fileparse`'s dir part always ends in `"/"` (or is `"./"` when the
path has no directory component). `fileparse` has both a list-context
case (`emitArrayPtr`, returns the full `(name, path, suffix)` triple) and
a scalar-context case (`emitExpr`, returns just the name) — mirroring how
`localtime`/`stat` already handle the two contexts differently. Suffix
arguments to `basename`/`fileparse` only support plain strings, not a
`qr//` regex (see the `qr//` gap above) — a non-string suffix argument is
silently skipped rather than crashing. Tests:
`tests/file_basename_{smoke,deep}.pl`.

## 2026-09-10 multi-agent MVP review

Five-agent review (architect/code-reviewer, three engineers on
runtime/codegen/parser depth, one PM on docs) tasked with assessing
real MVP readiness for "common real-world Perl scripts and commonly-used
CPAN modules compile and run correctly." The architect agent
deliberately wrote fresh probe scripts (not derived from TESTS.md or
the existing test corpus) and found **seven previously-unlogged
defects**, all independently re-verified byte-for-byte against real
Perl 5.42 in this session before being logged here. Full assessment and
forward plan: see `MVP_ROADMAP.md`.

### D111 — `my %c = %h;` (hash-to-hash copy) produces wrong contents — **FIXED 2026-09-10**

```perl
my %h = (a=>1, b=>2);
my %c = %h;
# perl:  a=1 b=2 count=2
# perlc: 2=   count=1
```

Root cause (`src/codegen.cpp:4133-4139`, `case NK::My`'s `isHash`
branch): when the RHS is a `%hash`-shaped node, `emitArrayPtr(*n.right)`
doesn't know how to flatten a hash into a key/value list and returns
null. The fallback path then does `emitExpr(*n.right)` — the RHS's
**scalar-context** value, i.e. `%h`'s key *count* — and pushes that
single count as the only element of a 1-item array, which
`perl_hash_from_list` then (correctly, given its wrong input) treats as
one odd key with an undef value. Matches the observed `2=` / `count=1`
output exactly.

This directly contradicts D99's write-up above, which claimed hash
declarations didn't have the analogous aliasing bug — true, but it
missed this separate, worse bug (wrong contents, not aliasing) because
the original probe only checked for aliasing symptoms.

**Real-world impact: high.** `bless { %args }, $class` and any
options-merge pattern (`my %opts = (%defaults, %overrides)`) are
extremely common CPAN/OO idioms and are silently broken by this.

**Fix** (`src/codegen.cpp`): added `NK::HashVar`/`NK::DerefHash` cases to
`emitArrayPtr` that flatten via `perl_array_extend_hash` (the same
runtime primitive `flattenArgInto` already used for `foo(%h)` sub-call
argument flattening) instead of returning null and falling through to
scalar-context `emitExpr`. This one change fixed every list-context
consumer that calls `emitArrayPtr` generically — `my %c = %h`, `my @flat
= %h`, `(%defaults, %overrides)` merges, and `%$href` deref-flatten all
share the same code path. A second, separate site had the identical bug:
`NK::AnonHash` (`{ %args, k=>v }` — the `bless { %args }, $class` idiom)
has its own flat per-element loop that didn't call `emitArrayPtr` at
all; fixed the same way. Tests: `tests/d111_hash_flatten_{smoke,deep}.pl`.

Found via this work, not fixed (logged separately): **D119** —
`scalar(keys %$href)` returns `0` instead of the key count (list-context
`keys %$href` is fine). See below.

### D112 — module file-lexical `my` collides with the main script's — **FIXED 2026-09-10**

```perl
# Leaky.pm
package Leaky;
my $counter = 42;
sub get { return $counter; }
1;
```
```perl
# main script
use Leaky;
my $counter = 7;
print Leaky::get(), "\n";   # perl: 42   |   perlc: 7
```

Root cause: `inlineModules()` (`src/main.cpp:210-570`) lexes each `.pm`
and **splices its tokens directly into the main token stream** — there
is no per-file lexical scope boundary, no per-package stash, no real
`@INC`/`require` semantics. A module's file-scope `my` variable and the
main script's same-named `my` variable become the same variable.

**Real-world impact: high, architectural.** File-lexical state (caches,
counters, closure-held config) is one of the most common CPAN
encapsulation patterns; this silently breaks it whenever a name
collides, which is common for generic names like `$counter`, `$cache`,
`@queue`.

**First attempt rejected:** a token-level `{ ... }` wrap around each
inlined module (as the "fix shape" above originally proposed) was tried
first and made things *worse* — it correctly isolated the module's `my
$counter` into its own lexical scope, but named subs in this codebase
(`sub get {}`) don't have real closure capture over enclosing blocks;
they resolve free variables purely by name through `fileScalarGlobals_`
(a flat, package-blind map). Once wrapped, `Leaky::get()` could no
longer see the module's own (now block-local) `$counter` at all, and
silently fell through to whatever *other* same-named global happened to
be registered — main's `$counter`, reproducing the exact same wrong
answer (7) via a different path. Reverted.

**Actual fix** (`src/codegen.cpp`): keep the flat token-splicing model,
but make the global-variable *storage key* package-qualified instead of
a bare name. `case NK::My`'s `asGlobal` branches (scalar/array/hash all
three had the identical bug) now key primarily on
`currentPackage_+"::"+name` (e.g. `"Leaky::counter"` vs `"main::counter"`)
— previously two different packages' same-named file-scope `my`/`our`
declarations shared one storage slot, with whichever declaration ran
last silently overwriting the value the other one's readers would see.
`lookupVar`/`lookupArray`/`lookupHash` now try the *reading* sub's own
package-qualified key first, falling back to the bare name only as a
last resort (preserving existing cross-package/sloppy-code lookups like
`$Data::Dumper::Sortkeys`). This is the same underlying mechanism D110
needs, applied narrowly to the file-scope-`my`/`our` global-creation
path rather than D110's broader "any undeclared `$Pkg::var`" case — D110
remains open. Tests: `tests/d112_module_scope_{smoke,deep}.pl` (module
+ `tests/lib/D112Leaky.pm`), which also regression-covers same-package
`our` cross-access to confirm the fix didn't disturb it.

### D113 — no failure signal: silent no-op instead of a hard error — **FIXED 2026-09-10**

```perl
my $r = nosuchsub(1,2,3);
print defined($r) ? $r : "undef", "\n";
# perl:  Undefined subroutine &main::nosuchsub called ... (exit 255)
# perlc: undef (exit 0)
```

Confirmed: calling an undefined subroutine silently returns `undef`
instead of dying (method calls on objects *do* die correctly — this is
scoped to bareword/sub-call dispatch). Separately, an unresolvable
`use Some::Module;` is silently dropped rather than erroring, and
`use lib "..."` / `-I` / `PERL5LIB` are not honored (module search path
is a hardcoded list of relative directories).

**Real-world impact: this is a meta-bug that hides all the others.**
It's exactly how three completely-unimplemented modules
(Getopt::Long/Data::Dumper/File::Basename) went unnoticed until a human
manually diffed output — a missing builtin or unresolvable `use`
produces no error, just silently-wrong runtime behavior. The architect
agent's own initial survey pass falsely reported "40/40 modules
resolved" before this bug was accounted for, because the modules were
never actually found and `use` was silently dropped.

**Fix:** (1) new `perl_call_named_sub_checked` (`src/runtime.c`) dies
with Perl's own message format (`Undefined subroutine &Pkg::name called
at FILE line N.`, exit 255) when the runtime sub table has no entry for
the call target; wired in at the two `emitCall` fallback sites
(`src/codegen.cpp`) that dispatch a genuine bareword/dynamic sub call —
deliberately *not* at method-dispatch or operator-overload-probing call
sites, which legitimately fall back (AUTOLOAD, `""`-overload probing)
and keep using the original unchecked `perl_call_named_sub`. (2)
`inlineModules` (`src/main.cpp`) now throws `Can't locate Foo/Bar.pm in
@INC (searched: ...)` when a `"::"`-qualified `use Module;` resolves to
neither a known perlc built-in nor an actual `.pm` file anywhere in the
search path — scoped to qualified names only, so one-word pragmas this
pass doesn't fully model (`integer`, `utf8`, ...) stay silently
accepted rather than risking false positives. Also expanded the
built-in-module allowlist to include everything codegen actually
special-cases (`File::Basename`, `Getopt::Long`, `DBI`, `threads`,
`threads::shared`, etc.) — none of these have a `.pm` file on disk, so
without the allowlist the new error would have broken them. (3) `-I`,
`PERL5LIB` (colon-separated, honored at startup), and `use lib "path";`
(now actually prepends to the module search path instead of being
silently dropped like any other unresolvable `use`) are all wired into
the same search-path list used by both the `use` and `require` module
loaders. Tests: `tests/d113_undefined_sub_die_{smoke,deep}.pl` (the
deep test also verifies the *qualified* form — `&Other::name`, not
`&main::name` — when the undefined call happens inside a non-main
package). The `use`-not-found half is a compile-time error, not a
runtime output difference, so it isn't harness-testable the same way;
verified directly against real Perl's `Can't locate ... in @INC` message
shape during the fix.

### D114 — array slices with a non-literal subscript list — **FIXED 2026-09-10**

```perl
my @x = (10,20,30,40,50);
my @s = @x[1..2];     # perl: 20 30   |  perlc: 30
my @s2 = @x[@i];       # (@i = (0,2)) perl: 10 30  |  perlc: 30
```

Root cause: `NK::ArraySlice` codegen (`src/codegen.cpp:1550` and
`:8123`) loops `n.args` and calls `emitIdx()` on each entry, treating
every entry as a single scalar index — it has no handling for an entry
that is itself list-shaped (a `Range`, or an array variable). The
sibling `NK::HashSlice` handling directly below it in both locations
**already has** the correct three-way dispatch (literal list /
`emitArrayPtr` for a dynamic list / scalar fallback) — `@h{@k}` and
`@h{1..2}`-style keys work correctly today. `ArraySlice` was never
ported to the same dispatch pattern HashSlice already uses.

**Real-world impact: high.** `@x[1..2]`/`@x[@indices]` range/dynamic
array slicing is common in any list-processing code (windowing,
pagination, batch splitting).

**Fix** (`src/codegen.cpp` + `src/runtime.c`): added a new runtime
helper `perl_array_slice(a, idxs)` (array analog of the existing
`perl_hash_slice`), and ported `HashSlice`'s three-way dispatch
(`ArrayLit` literal / `emitArrayPtr` dynamic-list / scalar fallback) to
`ArraySlice` at both codegen sites — the list-context one in
`emitArrayPtr` and the scalar/ref-context one in `emitExpr`. Tests:
`tests/d114_array_slice_{smoke,deep}.pl` — the deep test covers ranges,
array-variable index lists, negative indices, a mixed literal+range
slice, and the `@{$ref}[...]` deref-array form (a separate resolution
branch from the plain-`@arr` case, same dispatch fix).

### D115 — bare `return;` yields a 1-element list in list context — **FIXED 2026-09-10**

```perl
sub f { return; }
my @r = f();
print scalar(@r), "\n";   # perl: 0   |  was: 1 (perlc, pre-fix)
```

Broke the common "return empty list to signal failure/no-result"
contract, e.g. `if (my @r = f()) { ... }` or `my %h = (k => f())`
(where `f()` returning nothing should leave the hash key absent, not
map it to `undef`).

**Fix**: a value-less `return` in list-call context now produces a
genuinely empty list (via `perl_array_to_list_return` on a freshly
allocated empty array, selected at runtime by `wantarray` context, the
same pattern `grep`/`map`/`sort`'s list-vs-scalar return already used)
instead of defaulting to a 1-element `(undef)` list. Two things had to
change together, both found the hard way:
1. `case NK::Return` (`src/codegen.cpp`, statement-level) got the fix
   directly.
2. `emitBlockLast` has its **own separate, duplicate** copy of the same
   return-value logic, used specifically when a `return` is the *last
   statement of a sub body* (the overwhelmingly common shape for a
   trivial `sub f { return; }`) — fixing only (1) left this exact,
   most-common case still broken, since it never goes through
   `case NK::Return` at all. Needed the identical fix applied there
   too.
3. `hasWantarrayOrUserCall()` (the static analysis that decides whether
   a sub needs the caller's wantarray context pushed at all, as a perf
   optimization for subs that never query it) didn't previously
   consider a bare `return;` as something that reads that context —
   only `return LIST_EXPR` and explicit `wantarray()` calls did. Since
   the fix now makes bare `return;` read `perl_current_wantarray_ctx()`
   at runtime, a sub whose only return is bare would have
   `currentSubNeedsWantarray_` staying false, meaning the caller never
   pushes a real context and the runtime read sees stale/wrong state.
   Added `NK::Return && !n.left` to that analysis.

Verified against real Perl for: a sub whose sole statement is a bare
return, a bare return reached via a conditional (not the literal last
statement), scalar-context `f()` (still plain undef, unaffected),
nested propagation through a wrapper sub, and boolean/if-context list
assignment. Tests: `tests/d115_bare_return_list_{smoke,deep}.pl`.

Found while writing this fix's test, not fixed (unrelated pre-existing
gap): **D130** — `if (my @arr = EXPR)` (a single array variable
declared inline as an `if`/`while` condition, no parens around the
declaration) is a hard parse error.

### D130 — `if (my @arr = EXPR)` (single array/hash var, no parens) — **FIXED 2026-09-11**

```perl
sub f { return (1,2); }
if (my @r = f()) { print "true\n"; } else { print "false\n"; }
# perl:  true
# was:   Error: Parse error line 2: unexpected token 'my'
```

Found while writing D115's deep test. D100 already fixed
`while (my ($k,$v) = each %h)`-style parenthesized-list-form `my (...)
= EXPR` as a boolean condition — this was the *unparenthesized
single-array-variable* form (`my @arr = EXPR`, no `(...)` around the
declaration at all), which D100's fix didn't cover since it's a
structurally different AST shape (a plain `NK::My` array declaration,
not an `ArrayLit`-wrapped list). The expression-context `my`-as-
condition parsing only special-cased a single *scalar* (`if (my $x =
...)`) alongside D100's parenthesized-list shape — a bare array/hash
variable fell through to a hard parse error.

**Fix** (`src/parser.cpp`, alongside the existing scalar `my $x`
expression-context branch): added a sibling branch recognizing `my
@name` / `my %name` (`TK::ARRAY`/`TK::HASH` immediately after `my`)
directly in expression context, producing the same `NK::My` node shape
statement-context declarations already use, with an optional `=
EXPR` right-hand side. (`src/codegen.cpp`, expression-context `case
NK::My` in `emitExpr`): this node shape previously only handled a
scalar; added array/hash handling that calls `perl_array_len`/
`perl_hash_size` on the just-declared variable so the condition's
truthiness matches real Perl's list-assignment-count-in-boolean-
context semantics (an array/hash assigned an empty list is falsy; any
non-empty result is truthy).

Verified against real Perl for: a truthy array-returning sub, an
empty-list-returning sub (falsy), a hash-returning sub (truthy), and a
plain array-to-array copy condition. Tests:
`tests/d130_my_cond_{smoke,deep}.pl`.

### D131 — `our $var;` inside a nested block / repeated `our` declarations — **FIXED 2026-09-11**

```perl
{
    our $result;
    sub foo { local($_) = shift; $result = $_; }
    foo("hi");
    print "$result\n";
}
# perl:  hi
# was:   (nothing printed)
```

Found while writing D129's deep test — moving the exact same code from
true file scope into a nested bare `{ }` block broke it entirely (at
file scope, this identical code worked correctly). Two stacked bugs,
both in `src/codegen.cpp`'s `case NK::My`:

1. The scalar declaration branch computed `asGlobal` correctly
   (`atFileScope || isOur`, matching the sibling array/hash branches)
   but then gated its actual global-vs-local storage decision on
   `atFileScope` alone in three separate spots (the `:shared` scalar
   sub-branch, the `--do-lib` sub-branch, and the plain sub-branch) —
   so `our $x` inside a nested block (`isOur=true`, `atFileScope=
   false`) fell through to the local-alloca fast path instead of
   getting real global storage. A sub referencing that same name from
   outside the block then saw a completely disconnected variable.
   Fixed by changing all three conditions to `asGlobal`.

2. Fixing (1) surfaced a second, more general bug: **every** textual
   occurrence of a plain `our $x;` / `our $x :shared;` (not just the
   first) unconditionally minted a **brand-new** LLVM `GlobalVariable`
   instead of reusing the one already registered under this package-
   qualified name — LLVM silently auto-renames the symbol to dodge the
   clash, so `our $x = 5;` at file scope plus a *second* `our $x;`
   anywhere (a sub bringing the global into scope, or a second nested
   block) produced two disconnected storage locations. The array/hash
   `our` branches already looked up an existing global by qualified
   name (D112) but still unconditionally overwrote its value even on
   reuse with no initializer — silently resetting an already-populated
   `our @arr;`/`our %hash;` back to empty. Fixed by, on every branch
   (`plain scalar`, `:shared scalar`, array, hash): looking up an
   existing global by package-qualified name first; only creating +
   resetting-to-undef/empty when none exists; and when reusing, only
   overwriting the stored value if this occurrence actually supplies an
   initializer (`our $x = ...`) — a bare `our $x;`/`our @a;`/`our %h;`
   redeclaration now correctly leaves the existing value untouched,
   matching real Perl.

Verified against real Perl for: `our $scalar` set via a sub then read
via a second nested-block redeclaration; the same for `our @arr` and
`our %hash`; and a bare `our $counter;` redeclaration (no initializer)
across three separate `bump()` calls correctly preserving/accumulating
the running total instead of resetting each time. Tests:
`tests/d131_our_nested_block_{smoke,deep}.pl`.

### D116 — `__PACKAGE__`/`__FILE__`/`__LINE__` unimplemented — **FIXED 2026-09-10** (`__SUB__` split off as D124)

```perl
package Foo::Bar;
sub whoami { return __PACKAGE__; }
# perl:  Foo::Bar
# was:   Error: String found where operator expected
#        (Do you need to predeclare "__PACKAGE__"?)
```

Root cause: hard parse error, not silent-wrong-data — these tokens
weren't recognized anywhere in `lexer.cpp`/`parser.cpp`/`codegen.cpp`
(grepped, zero hits) before this fix. `bless {...}, __PACKAGE__` and
`ref($class) || $class || __PACKAGE__`-style constructor idioms are
among the single most common patterns in OO CPAN modules — this
probably blocked more real module files from parsing *at all* than any
other single missing-syntax item, including `qr//`.

**Fix** (`src/parser.cpp` `parsePrimary`, `src/codegen.cpp`
`emitCall`): `__PACKAGE__` resolves directly to a string literal at
parse time using the parser's already-tracked `currentPackage_`;
`__LINE__` similarly to an integer literal using the current token's
line. `__FILE__` needs the compiling source filename, which the parser
doesn't track (only codegen's `sourceFile_` does) — represented as an
ordinary `Call` node and intercepted at the very start of `emitCall`,
specifically so it resolves before falling through to D113's
"undefined sub" die path (which would otherwise treat it as a
genuinely unknown bareword).

Two context-sensitivity subtleties, both verified directly against
real Perl and both required a fix:
- `__PACKAGE__->method(...)` (`return __PACKAGE__->create(@_);` — a
  very common OO constructor idiom, e.g. delegating to a factory
  method) needs the *resolved* package name as the method-call
  invocant, not the literal string `"__PACKAGE__"` — so the dunder
  checks had to go before the parser's existing `ARROW` special-case
  (which otherwise stringifies any bareword immediately followed by
  `->` for bareword-class method calls).
- `__PACKAGE__ => 1` (fat-arrow auto-quote) and `$h{__PACKAGE__}`
  (bareword hash-subscript auto-quote) both auto-quote to the literal
  10-character string `"__PACKAGE__"` in real Perl, same as any other
  bareword in those two positions — so the dunder checks had to go
  *after* the existing `FATARROW` auto-quote check, and were also
  guarded by `!inKeyContext_` (the flag the parser already uses for
  bareword hash-subscript auto-quoting) so they don't fire inside a
  `{...}` subscript either.

Verified against real Perl for: `__PACKAGE__` inside a sub in a
non-main package, at top-level (`main`), `__FILE__` (checked for
non-empty and the right suffix, since the exact path string is
harness-argument-dependent), `__LINE__` incrementing correctly between
two calls on consecutive lines, the `__PACKAGE__->method()` constructor
idiom end-to-end (`bless { %args }, $class` included), and both
auto-quote contexts staying unaffected. Tests:
`tests/d116_dunder_consts_{smoke,deep}.pl`.

**Not fixed here** (split off, harder): `__SUB__` — now **D124**.

### D124 — `__SUB__` (current-sub reference) unimplemented — **FIXED 2026-09-13**

```perl
use feature 'current_sub';
my $fact = sub { my $n = shift; $n <= 1 ? 1 : $n * __SUB__->($n - 1) };
print $fact->(5), "\n";   # perl: 120  |  was: parse error
```

Split off from D116. The hard part TESTS.md's D116 write-up identified
was real: a correct `__SUB__` inside a closure must be the *running*
closure object — carrying the fn pointer AND the capture set it was
built with — which no compile-time substitution can produce (wrapping
`currentFn_` in a fresh `perl_make_code_ref` would silently drop the
closure's own captures, detaching `__SUB__`-recursion from the captured
lexicals it mutates through).

**Fix** (`src/runtime.c`/`src/runtime.h`, `src/parser.cpp`,
`src/codegen.cpp`, `src/codegen.h`): the runtime already funnels every
closure invocation through `perl_call_code_ref`, which installs the
running closure's capture array in thread-locals. It now also installs
the closure's `PerlValue*` code-ref object itself in a new
`__thread PerlValue *s_current_coderef` (saved/restored around the call,
nesting-safe), exposed as `perl_get_current_code_ref()`. `__SUB__` is
parsed exactly like `__FILE__` (a plain `NK::Call`, so the parser needs
no constant-substitution machinery) and intercepted first in
`CodeGen::emitCall`:

- inside an emitted closure body (`case NK::AnonSub`; the new
  `inAnonSubEmit_` flag, save/restored around the emission — sort
  comparators excluded, see below): `callRT
  ("perl_get_current_code_ref")` — the actual running closure, captures
  included, verified by a deep test where two closures made from the
  same factory but capturing different `$add` values recurse through
  `__SUB__` and each sees only its own;
- inside a named sub's body: that sub's own code ref, built the same way
  `case NK::RefSub` does (`perl_make_code_ref(cast(currentFn_))`) from
  the new `currentSubName_` state — correct here because named subs in
  this codebase resolve free variables by name rather than captures, so
  a capture-less code ref matches the existing `\&name` model (verified:
  `__SUB__ == \&in_named` is true);
- at file scope: `perl_get_current_code_ref` returns undef — matching
  real Perl, `defined(__SUB__)` is false outside any sub.

Also fixed to make the feature reachable: the `use feature
'current_sub'` feature flag already parsed (D116-era feature handling);
the RT registration table gained the new runtime symbol ("Unknown
runtime function" otherwise). Logged, not fixed: `__SUB__` inside a
`sort { ... }` comparator returns undef (comparators are emitted as raw
LLVM functions called through a non-`perl_call_code_ref` C-style path,
and real Perl's behavior there is itself an edge case); `__SUB__` inside
an eval-STRING-compiled sub works through the same `perl_call_code_ref`
path but is untested. Tests: `tests/d124_current_sub_{smoke,deep}.pl`.

### D117 — `perl_atof_decimal` hand-rolled string→float parser — **FIXED 2026-09-10**

```perl
print "2.2250738585072014e-300"+0, "\n";
# perl:  2.2250738585072e-300
# was:   2.22507385850724e-300   (perlc, pre-fix)
```

Root cause (`src/runtime.c:1496-1532`, pre-fix): every implicit
string→number coercion (`"3.14" + 0`, numeric comparisons on strings)
went through a manual digit-accumulation parser (`result = result*10 +
digit`, fractional part via repeated `frac *= 0.1`, exponent applied
via a **repeated-multiply loop** instead of a single exact power)
instead of `strtod`. This accumulated more rounding error than `strtod`
produces — most visibly on extreme exponents (confirmed with a real
diverging case above), but the underlying inexactness applied to
ordinary decimal strings too — and was directly relevant to any future
JSON/CSV-style numeric-field parsing.

**Fix**: kept the existing decimal-only grammar scan (still rejects
hex/auto-`0x` and `1_000`-style underscore grouping — real Perl's
implicit string→number coercion doesn't recognize either, confirmed
directly, so the whole string can't just be handed to `strtod` blindly,
which *would* auto-detect hex floats) to find the valid numeric prefix,
then hands just that matched substring to `strtod` for the actual
conversion. Also now recognizes `Inf`/`Infinity`/`NaN` (any case,
optional sign) the way real Perl's string coercion does — found to be
completely unhandled (silently became `0`) while designing this fix,
not a pre-existing behavior worth preserving. Tests:
`tests/d117_atof_precision_{smoke,deep}.pl`.

Found while testing this fix, not fixed (split off — general parser
gap, unrelated to number parsing itself): **D125** — `use`/`no` pragma
statements only parse at file top-level, not inside a nested block or
sub.

### D125 — `use`/`no` pragma statements only parse at file top-level

```perl
sub foo {
    no warnings 'numeric';   # or: use strict;  — either one
    ...
}
# perl:  fine, scoped to the sub as expected
# perlc: Error: Parse error line 2: unexpected token 'warnings'
```

Found while writing D117's deep test — the natural way to scope-
suppress a deliberate "Argument ... isn't numeric" warning around a few
specific lines is `no warnings 'numeric';` inside a small block, and
that alone hit an unrelated hard parse error. Root cause:
`src/parser.cpp:73`'s `use`/`no` handling lives inside `parseProgram()`
(the file-level statement loop) — not in `parseStmt()`, which is what
every nested block or sub body actually calls to parse its own
statements. So `use`/`no` only works as the very first kind of
statement the whole file's top-level loop sees, never inside any
nested scope. Confirmed with both `no warnings '...';` and a plain
`use strict;` inside a `sub {}` — same failure, so this isn't
`warnings`-specific.

**Fix shape:** move (or duplicate) the `use`/`no` pragma-handling block
from `parseProgram()` into `parseStmt()` so it's reachable from any
nested scope, not just the top level. Likely small, but touches a
fairly large existing block (module-loading logic, `use constant`,
`use parent`/`base`, feature/version handling, etc. all live in that
same branch) — worth a careful pass rather than a rushed one given how
much is packed into that one `if`.

### D118 — `split` has no LIMIT argument and doesn't trim trailing empties — **FIXED 2026-09-10**

```perl
split(/,/, "a,b,,")     # perl: ("a","b")  — trailing empty fields dropped
split(/:/, $line, 2)    # perl: splits into exactly 2 pieces
# was: split(/:/, $line, 2) — Error: Parse error, expected ) but got ','
```

Root cause: neither `perl_split` (`src/runtime.c`) nor
`perl_split_regex` stripped trailing empty fields (Perl's default
`split` behavior), and — worse than the original write-up assumed — a
3rd LIMIT argument wasn't silently dropped, it was a **hard parse
error**: `src/parser.cpp`'s `split(...)` handling only ever consumed
two args (`sep`/pattern, `str`) with no comma-loop for a third.

**Fix**: parser now optionally consumes a 3rd LIMIT expression (stored
in `n->args[0]`), passed through both `NK::SplitFunc` codegen sites
(list-context in `emitArrayPtr`, scalar-context in `emitExpr`) as a new
`long long limit` parameter on both `perl_split` and
`perl_split_regex`. Both functions now bound the field count when
`limit > 0` (the last field absorbs the remainder unsplit, matching
real Perl exactly — verified for regex/string/whitespace/char-split
separators alike) and call a new shared
`perl_split_trim_trailing_empty()` helper when `limit == 0` (covers
both "omitted" and "explicit zero", which real Perl treats
identically) to strip trailing empty-string fields — `limit < 0` stays
unbounded with no trimming, also matching real Perl. Tests:
`tests/d118_split_limit_{smoke,deep}.pl`.

Found while testing this fix, not fixed (pre-existing, confirmed
unrelated to LIMIT/trim): **D126** — `split(/(PATTERN)/, ...)` with a
capturing group doesn't include the captured delimiter text in the
result the way real Perl does. See below.

### D126 — `split` with a capturing-group pattern doesn't include captured delimiters

```perl
split(/(,)/, "a,b,c")
# perl:  ("a", ",", "b", ",", "c")   — 5 elements, delimiters included
# perlc: ("a", "b", "c")             — 3 elements, delimiters dropped
```

Real Perl's `split` includes the text matched by any capturing groups
in the pattern as extra elements interleaved with the normal fields —
a documented, deliberate feature (used to keep the separators
themselves, e.g. `split /([,;])/, $csv_ish_line`). `perl_split_regex`
(`src/runtime.c`) always discards everything between `mstart` and
`mend` (the whole match) — it never inspects `pcre2_get_ovector_pointer`
past index 0/1 (the whole-match bounds) to see whether the pattern had
any capturing groups at all.

**Fix shape:** after computing `mstart`/`mend` for the whole match,
check `pcre2_get_ovector_count`/the compiled pattern's capture-group
count; for each captured group present in this match (`ov[2*i]`/
`ov[2*i+1]` for group `i`, skipping unset `PCRE2_UNSET` groups per
Perl's own "unmatched optional group → `undef`, not omitted" rule),
push its text as an additional array element between the two
surrounding fields. Confined to `perl_split_regex`'s regex path; the
plain-string/whitespace-separator path in `perl_split` has no
capturing-group concept at all, so it's unaffected by design.

### D127 — `scanExports()` doesn't strip a leading `&`/`*` sigil from an export name — **FIXED 2026-09-10**

```perl
# real Pod::Usage.pm (unmodified):
our @EXPORT = qw(&pod2usage);
```
```perl
use Pod::Usage;
pod2usage(1);
# perl:  works
# was:   Undefined subroutine &main::pod2usage called ...  (perlc, pre-fix)
```

Found via the 2026-09-10 real-module survey #2 (`pod2man`, `pod2text`,
`podchecker` — all real, unmodified system scripts). Real
`Pod::Usage.pm` declares its one export with an explicit leading `&`
sigil (an old-style "this is definitely a sub" marker, valid inside a
`qw()` export list) — `our @EXPORT = qw(&pod2usage);`. `scanExports()`'s
`extractQw()` (`src/main.cpp`) stored the token text verbatim, so the
registered export name was literally `"&pod2usage"`, not `"pod2usage"`.
This broke **both** forms:
- An explicit `use Pod::Usage qw(pod2usage);` failed D26's
  exported-name validation ("pod2usage" is not exported by the
  Pod::Usage module") because `"pod2usage" != "&pod2usage"`.
- A bare `use Pod::Usage;` (relying on the default `@EXPORT`) never
  populated `importMap["pod2usage"]` at all — only the nonsensical
  `importMap["&pod2usage"]` — so an unqualified `pod2usage(...)` call
  was simply undefined, hitting D113's die.

**Fix** (`src/main.cpp` `extractQw()`, used by both `scanExports()` and
the explicit-import-list extraction): new `stripExportSigil()` helper
strips a leading `&` or `*` from every word `extractQw()` returns,
applied uniformly across all three of its extraction paths (`qw(...)`,
parenthesized bareword/string list, and a single unparenthesised name)
so both export declarations and explicit import lists are covered the
same way. Verified against a local fixture reproducing Pod::Usage.pm's
exact declaration shape (`our @EXPORT = qw(&name); our @EXPORT_OK =
qw(&name2);`), for both the default-`@EXPORT` bare-`use` path and an
explicit `@EXPORT_OK` import — and directly against the real,
unmodified `Pod::Usage.pm` (pointing `-I` at a real Perl install): the
"not exported" false-rejection is gone, and compilation now progresses
past `Pod::Usage`'s own export declaration entirely (into a separate,
newly-found bug inside the module's own body — **D129**, logged below,
not fixed). Tests: `tests/d127_amp_export_{smoke,deep}.pl` +
`tests/lib/D127AmpExport.pm`, `tests/lib/D127AmpExportOk.pm`.

### D129 — `local($var) = EXPR;` (parenthesized single-var local) is a parse error — **FIXED 2026-09-10**

```perl
sub foo {
    local($_) = shift;
    print "$_\n";
}
foo("hi");
# perl:  hi
# was:   Error: Parse error line 2: expected $ but got '('  (perlc, pre-fix)
```

Found while re-verifying D127 against the real, unmodified
`Pod::Usage.pm` (line 41: `local($_) = shift;`, the exact idiom this
repro uses) — pointing `-I` at a real Perl install and compiling past
D127's now-fixed export declaration reached this as the next blocker.
`local $x = EXPR;` (no parens) already worked; it was specifically the
parenthesized, list-form `local(...)` — single- or multi-variable —
that failed to parse, since `local`'s statement parser only ever
expected a bare sigil-variable token immediately after the keyword,
never an opening paren.

**Fix** (`src/parser.cpp`): added a `local(VAR, VAR, ...) = EXPR`
branch that desugars exactly like `parseMy()`'s identical `my (...)`
list form just above it in the same file — a `FlatBlock` of
per-variable local-decl statements (`NK::LocalStmt`/`LocalArray`/
`LocalHash`, no assignment on each), followed by one `NK::Assign` whose
LHS is an `ArrayLit` of the now-localized variables. This reuses the
exact same, already-tested list-assignment codegen path `my (...)`
already uses (including D100's boolean-context fix), so **no codegen
changes were needed at all** — purely a parser-level fix. Handles the
single-variable case from the real-world repro and the general
multi-variable list form (`local($a, $b) = (...)`) uniformly, plus
`local(@arr)`/`local(%hash)` single-array/hash-variable parenthesized
forms. Verified against real Perl for all of these, including dynamic-
scope restoration after the enclosing sub returns. Tests:
`tests/d129_local_paren_{smoke,deep}.pl`.

Found while writing this fix's test, not fixed (unrelated pre-existing
gap): **D131** — `our $var;` declared inside a nested bare `{ }` block
doesn't work correctly (a sub referencing it from outside the block
sees nothing), even though identical code at true file scope works
fine.

### D128 — a parse error inside an inlined module reports the wrong line/file — **FIXED 2026-09-13**

    # main.pl (10 lines):
    use lib 'tests/lib';
    use D128Broken;
    ...
    # D128Broken.pm:
    package D128Broken;
    use warnings;
    my = 5;        # line 3: the actual syntax error
    1;

    # perlc (pre-fix):  Error: Parse error line 3: unexpected token '=' ...
    #   — no filename at all, and "line 3" is the module's internal line,
    #     which for a real case (podchecker, 148-line main script) reported
    #     line 545 — meaningless to anyone debugging the main script.
    # perlc (post-fix): Error: Parse error in tests/lib/D128Broken.pm line 3:
    #   unexpected token '=' (...)
    # real perl:        syntax error at tests/lib/D128Broken.pm line 3, near "my ="

Found via the 2026-09-10 real-module survey #2. `corelist` and
`podchecker` (both real, unmodified system scripts) each produce a
parse error whose reported line number is implausibly small relative
to where the actual `use`/`no warnings`-adjacent tokens are. Root
cause: `inlineModules` (`src/main.cpp`) splices each module's own
token stream (lexed independently, with its own 1-based line counter)
directly into the combined stream with no offset adjustment and no
filename tag — downstream parse errors report whatever line number
happened to be attached to the offending token, which is meaningless
once multiple files' token streams have been concatenated, and never
say which file is actually at fault.

**Fix** (diagnostics-only; no codegen/runtime changes, `Token` grows
by one pointer):

1. `Token` gains `const char *file` (default nullptr). Lifetime: a
   process-wide `std::deque<std::string>` filename registry in
   `lexer.cpp` (`lexer_register_source_file()`) — deque elements never
   move, so the pointed-at name outlives every copied token stream;
   the registry only ever grows (one entry per lexed file per
   compile). No synchronization needed (single-threaded compile path).
2. `Lexer` takes an optional `sourceName` (default `""`) and stamps it
   onto every token it emits — done at `tokenize()`'s two exits so no
   push site can be missed. `main()` passes the main script's path;
   `inlineModules()` passes each module's resolved `fullPath` (both
   the `use` and `require` load paths, plus the transient
   `scanExports()` lexer). The by-value splice preserves the pointer.
   Empty name (the parser/codegen's synthetic-fragment lexers) leaves
   tokens untagged.
3. All nine `Parse error` throw sites in `parser.cpp` now go through
   one new helper, `Parser::parseErrPrefix(line)`: if the *current*
   token's file tag is non-null and differs from the main file's
   registered tag, the error is prefixed `Parse error in <module file>
   line N: ` (the module's own internal line — the only frame the user
   can act on); main-script and untagged tokens keep the exact legacy
   `Parse error line N: ` format (existing tests/tooling match it).
   The seven sites that previously threw with no line info at all
   (tie, prototype arity, `=~`/`!~` regex ops) gained the same prefix
   with their message text unchanged.
4. Deliberately untagged (legacy format): tokens synthesized by the
   compiler itself — `use constant`'s `sub NAME { return ...; }`
   wrapper tokens, the synthetic `package main;` separator, and the
   interpolation/sub-expression fragment lexers. These aren't file
   text; a real parse error in a `use constant` *value* still reports
   correctly because the value tokens themselves come from the tagged
   source stream.

Verified: the broken-module case reports `D128Broken.pm line 3`
(matching real perl's blame), a main-file control keeps
`Parse error line 2:` byte-for-byte, `require`-path and `use lib`-
resolved modules and nested module-of-module errors report the right
file, and parse errors inside `use constant` values blame the source
file. Full harness 321/321, `make test` 47/47. Tests:
`tests/d128_module_error_location.sh` (self-verifying —
compile-failure diagnostics can't live in the stdout-diff harness)
with fixtures `tests/lib/D128Broken.pm` +
`tests/d128_module_error_main.pltxt` (the `.pltxt` extension keeps
both outside the harness corpus, since the main fixture must fail to
compile).

### D119 — `scalar(keys %$href)` returns 0 instead of the key count — **FIXED 2026-09-10**

```perl
my %h = (a=>1, b=>2, c=>3);
print scalar(keys %h), "\n";       # perl: 3  |  perlc: 3  (correct)
my $href = \%h;
print scalar(keys %$href), "\n";   # perl: 3  |  was: 0 (perlc, pre-fix)
```

Found while writing D111's deep test (`{ %args, extra=>1 }` merge —
unrelated to the merge itself; a plain `\%h` reproduces it too). List-
context `keys %$href` (e.g. `my @k = keys %$href;`) was already
correct — only the scalar-context form was wrong.

Root cause (`src/codegen.cpp`, `case NK::KeysFunc` in `emitExpr` — the
scalar-context path): `Value *hv = lookupHash(n.name);` only ever
resolved a *named* hash variable (`n.name`); it had no handling at all
for the deref form (`n.left` set, `n.name` empty) the way
`emitArrayPtr`'s own `NK::KeysFunc` case (used for list context) already
does (`if (n.left) { ... perl_deref_hash ... }`). For `keys %$href`,
`n.name` is empty, so `lookupHash("")` returned null and the function
fell through to `return perlInt(0)`.

**Fix**: ported `emitArrayPtr`'s existing `n.left` deref-hash handling
into `emitExpr`'s scalar-context `KeysFunc` case. `NK::ValuesFunc`'s
scalar-context case right below it had the identical
`lookupHash(n.name)`-only gap (`values %$href` in scalar context, same
symptom) — fixed identically. Verified against real Perl for `%$href`
and `%{$href}` forms of both `keys` and `values`, boolean context
(`if (keys %$href)`), a deref through a sub-call return value
(`keys %{ get_href() }`), and confirmed named-hash and list-context
deref usage stayed correct (unaffected by this fix). Tests:
`tests/d119_keys_deref_scalar_{smoke,deep}.pl`.

### D109 — `s///` replacement text doesn't interpolate variables — **FIXED 2026-09-10**

```perl
my $name = "World";
my $s = "hello X";
$s =~ s/X/$name/;
print "$s\n";   # perl: hello World  |  was: hello X (perlc, pre-fix)
```

Root cause: the replacement text is captured 100% raw by the lexer
(`readSubst`/`readSection` do no escape processing) and handed to
`perl_regex_subst` (`src/runtime.c`), which only ever did a hand-rolled
raw-byte scan recognizing `$0`-`$9`/`$&` and (as of D107) backslash
escapes — it never went through codegen's expression/interpolation
machinery at all, so `$name`/`@arr` were left as literal text.

**Fix** (`src/codegen.cpp` `case NK::RegexSubst`, `src/parser.{h,cpp}`):
1. New `preprocessReplEscapes()` (`src/codegen.cpp`) applies the same
   backslash-escape table `readString` uses for interpolating strings
   (`\n \t \r \f \b \a \e \0 \\ \$ \@`, with `\$`/`\@` marked `\x02` so
   the interpolation scanner can tell an escaped-literal `$`/`@` apart
   from a real trigger) — needed because, unlike ordinary `"..."`
   literals, the replacement text never went through the lexer's own
   escape processing at all.
2. New `hasInterpTrigger()` scans the escape-processed text for a
   genuine named-variable trigger, deliberately treating `$0`-`$9` and
   `$&` as *not* triggers — those stay on the existing, already-tested
   fast path (`perl_regex_subst`) completely unchanged, so this fix
   only takes effect for replacement text that actually needs the new
   machinery (plain text and capture-ref-only replacements — the
   overwhelming majority — are byte-for-byte unaffected).
3. New `Parser::parseInterpString()` (`src/parser.h`/`.cpp`) is a small
   public static wrapper around the *existing*, already-correct
   `Parser::parseStringInterp` (the same interpolation scanner ordinary
   `"..."` literals use) so codegen can call it outside of a normal
   parse pass, seeded with the compiling package (for `$Pkg::var`
   resolution).
4. The `/e` flag's existing machinery (`case NK::RegexSubst`'s `hasE`
   branch) already built almost everything needed: a standalone closure
   function that captures whatever outer lexicals the replacement
   references and evaluates a `replExpr` once per match, with `$1`/`$&`
   installed by the runtime for that match. Refactored that machinery
   into a reusable lambda (`emitSubstWithReplExpr`) and now feed it
   `Parser::parseInterpString`'s output (an interpolation AST — a
   concat chain of literal/variable parts) when a named-variable trigger
   is present, instead of only ever `Parser::parseExprFromTokens`'s
   output (replacement-as-code, for `/e`). No new capture logic was
   needed: `collectAllScalarNames` already walks the concat-chain shape
   generically, and the existing capture step already captures every
   visible array/hash unconditionally (built for `/e`'s arbitrary code,
   which just as correctly covers `@arr`/`%h` interpolation).

Verified against real Perl for: scalar/array/array-element/hash-element
interpolation, `/g` with a named-variable replacement, an escaped `\$`
staying literal, a capture ref (`$1`) combined with a named variable in
one replacement, `$&` combined with a named variable, `$@` (eval error
var), `$$ref` scalar deref, and confirmation that `/e` and plain-text/
capture-ref-only replacements are completely unaffected. Tests:
`tests/d109_subst_interp_{smoke,deep}.pl`.

**Not fixed here** (split off as its own item since it's not `s///`-
specific): subscripted deref-in-a-string (`$$aref[0]`, `@{$r}[0,1]`) is
still wrong in the *general* interpolation engine (`parseStringInterp`
itself, used by plain `"..."` literals too) — now tracked as **D120**.

### D120 — subscripted deref-in-a-string doesn't interpolate correctly — **FIXED 2026-09-13**

```perl
my $aref = [10, 20, 30];
print "first: $$aref[0]\n";      # perl: first: 10   |  was: first: [0]
my $r = [1,2,3];
print "slice: @{$r}[0,1]\n";     # perl: slice: 1 2   |  was: slice: 1 2 3[0,1]
```

`src/parser.cpp`'s `parseStringInterp` (the raw-string interpolation
scanner used by all `"..."` literals, backtick strings, and — since
D109 — `s///` replacement text) explicitly documented this exact gap in
its own `$$` handling comment. Bare `$$word` (scalar deref, no
subscript) and `$$` (PID) already worked; it was specifically
`$$word[i]` / `$$word{k}` / `@{$expr}[...]` / `@$ref[...]` / the
`@{[ ... ]}` trap idiom that didn't — the deref part interpolated and
the following `[...]`/`{...}` stayed literal text.

Pre-fix divergence table (form | perlc | perl): `$$aref[0]` →
`ARRAY(0x…)` — the whole-ref deref, not the element (and on a slice,
the same plus literal bracket text); `$$href{k}` → ref stringification;
`@{$r}[0,1]` → whole-array join + literal `[0,1]`; `@{[ ... ]}` → the
literal `[ ... ]` text after the array's join (the idiom is a hard parse
error in some shapes); `$$aref[-1]` / `$$aref[$i]` / `$$href{$k}` all
truncated to bare-deref + literal subscript.

**Fix** (`src/parser.cpp`, `src/codegen.cpp`): kept the hand-rolled
scanner (Option 1) and taught it the missing grammar via one new helper,
`Parser::parseSubscriptGroup(raw, i, line, nameRef, isOpenBracket,
exprRef)`, which consumes one or more adjacent subscript groups from the
raw string text and builds exactly the node shape the token-level parser
produces for the equivalent spelling:

- nameRef form (`$$name[0]`, `$$name{k}`, `${name}[0]`): the first group
  is D63's single-deref element access — `ArrowDeref("array"/"hash")`
  with the inner scalar in `left` (real Perl: `$$aref[0]` is
  `${$aref}[0]`, exactly one deref level); further adjacent groups chain
  as ArrowDeref on the previous result (`$$aref[0][1]`), matching the
  existing $varname machinery.
- exprRef form (`@{$r}[...]`, `@$ref[...]`, `@{[ ... ]}`): the first
  group is an `ArraySlice`/`HashSlice` with the derefed-ref expr in
  `left` (real Perl requires an explicit `->` for further groups, so
  the run stops there), and the slice is wrapped in the same
  `JoinFunc(" ")` wrapper the surrounding whole-`@{$r}`/D73 slice paths
  use (a bare slice node in the interpolation assembly emits the ref,
  not its elements).
- `{...}` groups bareword-quote their keys (split on top-level commas,
  `makeStr` for bare text, re-lex only `$`/`@`-prefixed parts) — a
  bareword handed to the token-level `parseExprListFromTokens` outside
  `inKeyContext_` is a hard "String found where operator expected" parse
  error (this is why `"$$href{k}"` initially hard-errored the whole
  file). `[...]` groups keep `parseExprListFromTokens` (indices are
  expressions: numbers, `$vars`, ranges).

Two implementation subtleties worth recording: (1) the helper's entry
originally did `NodePtr node = exprRef ? std::move(exprRef) : …` and
then checked `if (exprRef)` for the build branch — the parameter was
already moved-from (nil) by then, so every slice silently degraded to
the bare base node; fixed by latching `const bool isExprRef` before the
move and branching on that. (2) the `@{expr}` branch's balanced-brace
scan already yields `exprNode` from the inner text, so the slice hooks
reuse it directly — no re-lexing.

Also fixed while verifying: `s///` replacement text (D109's
`parseInterpString` path) shares the same `$$`-subscript machinery, so
`s/^x/$$aref[1]/` works too. Intentionally unchanged: everything that
already worked (`"$name"`, `"@arr"`, `"${name}"`, `"$h{k}"`,
`"$arr[0]"`, `"$$word"`, `"$$"`, escaped sigils) stays byte-identical —
the full harness gates that. Logged, not fixed: `$$href` where `$href`
holds a *hash* ref die in real perl ("Not a SCALAR reference") but
perlc prints the ref and continues (runtime wrong-ref-deref semantics,
not interpolation). Tests: `tests/d120_string_deref_interp_{smoke,deep}.pl`.

### D121 — `$::name` (bare `main::` shorthand) is a hard parse error

```perl
$::ConfOpts{"x"} = 5;
print $::ConfOpts{"x"}, "\n";   # perl: 5
# perlc: Error: Parse error line 1: unexpected token ':'
```

Found via the real `/usr/bin/ucfq` script (Debian's `ucf` config-file
tool), which uses `$::ConfOpts` throughout. `@::arr`/`%::hash` have the
identical gap — this is a general lexer/parser gap for a bare `::`
package-qualifier prefix (shorthand for `main::`), not scalar-specific.
Common in older sysadmin-style Perl as an explicit "this is definitely
the main-package global" idiom.

**Fix shape:** in the sigil-variable lexing/parsing path, recognize a
`::` immediately following `$`/`@`/`%` as equivalent to `main::` before
the identifier, rather than only accepting an explicit package name (or
no `::` at all) before the bare name.

### D122 — `scanExports()` misses `use vars`-declared `@EXPORT_OK`

```perl
# File::Path.pm (real core module, unmodified):
use vars qw($VERSION @ISA @EXPORT @EXPORT_OK);
@EXPORT    = qw(mkpath rmtree);
@EXPORT_OK = qw(make_path remove_tree);
```
```perl
use File::Path qw(make_path);
# perl:  works
# perlc: Error: "make_path" is not exported by the File::Path module
```

Found by pointing `-I` at real Perl's actual core-module install
directory and trying to compile `/usr/bin/dpkg-name` against the real,
unmodified `File::Path.pm` (see the 2026-09-10 CPAN-module compile
survey below). Root cause: `scanExports()` (`src/main.cpp:189-`) only
matches the token pattern `our @EXPORT_OK = ...` — it requires the
assignment to be directly prefixed by `our`. Real `File::Path.pm`
(shipped, unmodified, with every Perl 5 install) instead uses the older
`use vars qw(...)` declaration followed by a separate, bare
`@EXPORT_OK = qw(...)` assignment with no `our` at all — a style still
common in core/older modules. `scanExports()` silently treats this as
"no `@EXPORT_OK` found," so any `use File::Path qw(make_path);`-style
explicit import is rejected as "not exported," even though it
genuinely is.

**Fix shape:** small, mechanical — in `scanExports()`, also match a
bare `@EXPORT`/`@EXPORT_OK = qw(...)` assignment (no `our` prefix)
as a fallback when a preceding `use vars qw(...)` (or, more generally,
any) declaration already put that name in scope. The simplest version:
drop the `TK::KW_OUR` requirement entirely and just match `@EXPORT[_OK]
= qw(...)` at file scope regardless of what declared the array.

### D121 — `$::name` (bare `main::` shorthand) is a hard parse error — **FIXED 2026-09-10**

```perl
$::x = 5;
print $::x, "\n";   # perl: 5   |   was: parse error (perlc, pre-fix)
```

**Fix** (`src/lexer.cpp`): after a `$`/`@`/`%` sigil, if the next two
characters are `::` followed by an identifier-start character, the
lexer now consumes them and synthesizes the exact same `IDENT` token
writing out `main::name` explicitly would produce — every downstream
consumer (parser, codegen) needed no changes at all, since a
`main::`-qualified name already worked correctly for scalars.

**Verified/found while fixing:** an `our`-declared `$::name` correctly
reaches the same storage as `$main::name`, including from inside a
subroutine (proving it's real global storage). An *undeclared*
`$::name`/`@::arr`/`%::hash` hits D110's separate, pre-existing gap
(same as the spelled-out `main::` form) — not something this fix
changes either way, but it's what led to widening D110's scope (see
above): array/hash access through an undeclared qualified name doesn't
just fail to cross scopes, it returns nothing at all even for
whole-array/hash access, not just elements. Tests:
`tests/d121_bare_maincolon_{smoke,deep}.pl` (the deep test uses `our`
declarations specifically to isolate the `::`-shorthand fix from D110's
separate gap).

### D122 — `scanExports()` misses `use vars`-declared `@EXPORT_OK` — **FIXED 2026-09-10**

**Fix** (`src/main.cpp` `scanExports()`): the `our` prefix requirement
was dropped — the function now matches a bare `@EXPORT[_OK] = qw(...)`
assignment regardless of whether it's preceded by `our` or not (this
function never tracked scope/declarations either way, so this is
consistent with its existing, already-blind-to-nesting matching
behavior, not a new risk). Verified against a local test fixture
(`tests/lib/D122UseVarsExport.pm`) built to mirror real core
`File::Path.pm`'s exact declaration style (`use Exporter (); use vars
qw(@ISA @EXPORT @EXPORT_OK); @ISA = qw(Exporter); @EXPORT = qw(...);
@EXPORT_OK = qw(...);`), and re-verified directly against the genuine,
unmodified `File::Path.pm` from a real Perl install (pointing `-I` at
it) — `dpkg-name.pl`'s `use File::Path qw(make_path);` now succeeds and
compilation progresses to the next (unrelated, Debian-internal) missing
module instead of falsely rejecting `make_path` as "not exported".
Tests: `tests/d122_scanexports_usevars_{smoke,deep}.pl` +
`tests/lib/D122UseVarsExport.pm`.

## 2026-09-10 CPAN-module compile survey (D113 follow-up)

Per `MVP_ROADMAP.md`'s critical path step 2 ("re-run the real-world
module survey against the D113-fixed binary"): compiled a batch of 10
real, unmodified Debian `/usr/bin` scripts chosen for using this
project's Tier 1/2 CPAN-module candidates (`File::Spec`, `Cwd`,
`File::Path`, `File::Find`, `JSON::PP`, `Const::Fast`,
`File::Find::Rule`) — `dh_movetousr`, `dpkg-name`, `spellintian`,
`json_pp`, `dh_compress`, `dh_md5sums`, `findrule`, `dh_installsystemd`,
`grog`, `ucfq`.

**D113 confirmed working as intended:** every script that couldn't
compile now fails with a clear, specific `Can't locate X.pm in @INC`
error instead of silently miscompiling — exactly the design goal.
Before D113, this survey's results would have been meaningless (see
D113's own write-up above: the *previous* survey pass reported false
"all resolved" results for exactly this reason).

**Missing modules confirmed** (matches predicted Tier 1/2 priority):
`File::Spec` (`grog`), `File::Spec::Functions` (`dh_compress`),
`File::Path` (`dpkg-name`), `File::Find` (`dh_movetousr`), `JSON::PP`
(`json_pp`), `Const::Fast` (`spellintian`, lower priority — a small
CPAN sugar module, not core), `File::Find::Rule` (`findrule`, lower
priority — CPAN not core), `Debian::Debhelper::Dh_Lib`
(`dh_installsystemd`/`dh_md5sums`/`dh_compress` — Debian-internal, not
general CPAN, already deprioritized in the original survey).

**New finding: `File::Find` should be added to the Tier 1 candidate
list** — not previously on it, but it's a core module and came up
immediately in this small sample (`dh_movetousr`).

**Follow-up experiment — pointing `-I` at real Perl's actual core-module
directory** (to see how far compilation gets once the "file not found"
blocker is removed, without implementing anything): surfaced two more
real, confirmed bugs, independent of any module being unimplemented —
**D121** (`ucfq`'s `$::ConfOpts` — bare `::` package-prefix shorthand
was a parse error) and **D122** (`dpkg-name` against real
`File::Path.pm` — `scanExports()` missed the `use vars`-style export
declaration real core `File::Path.pm` uses, wrongly rejecting a
genuinely-exported name). **Both fixed same-day** — see their write-ups
above. Also reconfirmed the previously-logged `qr//`-not-implemented
gap is a
real blocker for `File::Spec`/`grog` even once the file is found
("Expected /regex/ or s/// or tr/// after =~", from `File::Spec::Unix`'s
internal pattern matching) — `json_pp` hit a distinct, not-yet-
diagnosed parse error inside real `JSON::PP.pm` itself (`unexpected
token ';'`, line number not resolved — `JSON::PP.pm` is large and
complex; worth a dedicated follow-up pass rather than more probing here).

## 2026-09-10 CPAN-module compile survey #2

Second batch: 11 real, unmodified Debian `/usr/bin` scripts targeting
modules not covered by survey #1 — `Pod::Usage`, `Pod::Checker`,
`Encode`, `File::Copy`, `Storable`, `Module::CoreList`,
`LWP::Simple`/`LWP::UserAgent`, `WWW::Mechanize` — `pod2man`,
`pod2text`, `podchecker`, `encguess`, `corelist`, `GET`, `HEAD`,
`lwp-mirror`, `mech-dump`, `dh_installchangelogs`.

| Module / script | Status | Root cause | Blast radius | Priority |
|---|---|---|---|---|
| `Pod::Usage` (`pod2man`, `pod2text`, `podchecker`) | Failing | **D127** — `&pod2usage`-sigil export name breaks `scanExports()`'s match, for both explicit-import and bare-`use` forms | High — `pod2usage()` for `--help`/`--man` is ubiquitous in documented CLI scripts | **High** — small, mechanical |
| `Encode` `:fallbacks` tag (`encguess`) | Failing | `%EXPORT_TAGS` isn't recognized by `scanExports()` at all — confirms the already-logged `use Foo qw(:all)` missing-feature item with a concrete real-world hit | Medium — tag-style imports are common across many modules | Medium — bigger than D127, needs `%EXPORT_TAGS` parsing + tag expansion |
| `File::Copy` (10 real scripts use it) | Failing | Not implemented — `Can't locate File/Copy.pm` | High — `copy`/`move` is extremely common in install/build/cleanup scripts, same genre as `File::Path` | High — add to the Tier 1 CPAN candidate list in `MVP_ROADMAP.md` |
| `Storable::dclone` | Failing (loud, as designed) | Confirmed unimplemented; dies cleanly via D113 | Medium — matches existing Tier 2 roadmap item, no new information | Unchanged |
| `Module::CoreList` (`corelist`) | Failing | **D128** — parse error inside the inlined module reported at a main-script line number | Low direct (build-tooling-specific module); **D128 itself is general** | Low for the module; Medium for D128 |
| `Pod::Checker` (`podchecker`) | Failing | Same D128 symptom — reported line 545 in a 148-line main script | Low-Medium | Low (module-specific) |
| `LWP::Simple`/`LWP::UserAgent` (`GET`, `HEAD`, `lwp-mirror`) | Failing | Missing `URI::Heuristic` + the wider LWP stack | Low for this project's sysadmin/CLI profile | Low — consistent with the existing "deprioritize heavy/web-framework-shaped modules" stance |
| `WWW::Mechanize` (`mech-dump`) | Failing | Missing entirely (CPAN, not core) | Low | Low |
| `Debian::Debhelper::Dh_Lib` (`dh_installchangelogs`) | Failing | Already-known Debian-internal module | N/A | Skip (already deprioritized) |

`File::Copy` should be added to `MVP_ROADMAP.md`'s Tier 1 CPAN-module
candidate list (higher real-world hit count in this sample than
`File::Find` was when it was added).

## 2026-09-14 real-world probe survey #3 + Tier-1 module batch

Two parallel agents: one ran a 12-script probe survey (never covered by
surveys #1/#2), the other implemented the Tier-1 native modules
(Cwd, Sys::Hostname, File::Spec/+::Functions, Time::Local — see the
sections above). Both gated 331/331 in their sandboxes; merged tree is
341/341.

**Implemented (agent B)**: Cwd (`getcwd`/`cwd`/`abs_path`/`fast_abs_path`/
`realpath` — a faithful `fast_abs_path` port incl. its "nonexistent
path → catfile($cwd,$path), not undef" quirk), Sys::Hostname
(`hostname()` with real 1.25's trailing-NUL/CR/LF strip), File::Spec
(+ ::Functions + ::Unix: canonpath/catdir/catfile/catpath/join/splitpath/
splitdir/rel2abs/abs2rel/curdir/updir/rootdir/devnull/tmpdir/
file_name_is_absolute/no_upwards/case_tolerant/path, all three
invocation styles — class method, qualified, imported-bare — with the
real module's exact quirks: `canonpath("/a/../b")` stays
`/a/../b` by design; `file_name_is_absolute("x")` returns `""` not 0;
`catfile("a","","b")` → `a/b`), and Time::Local (all eight exports:
timegm/timelocal/`_nocheck`/`_modern`/`_posix`, real 1.35's
three-step DST algorithm and exact croak messages with caller
location). Also fixed en route: scalar-context `gmtime(EXPR)`/
`localtime(EXPR)` returned the epoch instead of the ctime string.
Tests: `tests/{cwd,sys_hostname,file_spec,file_spec_functions,time_local}_{smoke,deep}.pl`
(10 files, byte-for-byte).

**Survey #3 table** (compile pass 1 as-is; pass 2 with `-I` at real
perl's core dirs):

| Script | Modules | P1 | P2 blocker (now fixed unless noted) |
|---|---|---|---|
| update-locale | Getopt::Long | OK | — (byte-identical) |
| xsubpp | Getopt::Long | OK | — (Configure() no-op added; byte-identical) |
| pptpsetup | Getopt::Long | OK | — (`&delete()` keyword-named-sub call fixed; byte-identical) |
| update-xmlcatalog | File::Spec, Getopt::Long | no | File::Spec → now implemented; byte-identical no-args |
| geteltorito | Getopt::Std | no | `${"opt_$x"}` symbolic deref (W22, open) |
| instmodsh | ExtUtils::Installed, IO::File | no | Fcntl SEEK_SET tag export+value (W16, open) |
| pod2usage | Config | no | Config.pm:52 computed typeglob (W27). Language feature fixed as D192 (2026-10-15); Config stays native, so that line still does not run. |
| validlocale | POSIX qw(LC_ALL) | no | LC_ALL bareword-constant value (W16, open) |
| pl2pm | core only | no | `s/\|foo\|bar/next`-style `next` after `||` (W2-class, open) |
| update-language | Text::ParseWords | yes | W29 `local *_` fixed 2026-09-16 |
| piconv | Encode, Encode::Alias | no | `$find =~ $alias` (W28, open; needs `qr//` too) |
| shasum | Digest::SHA, Fcntl | no | Errno.pm's `eval "sub $name()..."` (W30, open) |

**Fixed during the survey** (each verified vs real perl; full harness
331/331 + `make test` 47/47 in the agent sandbox before merge):

- `my (%h)`/`our (%Config, $VERSION)` list declarations with mixed
  sigils (Config.pm:11 — blocked 6 of the 12 scripts): `parseMy`'s
  paren fast-path now only fires when the *next* token is `)`.
- `use constant` multi-token values: `5 - 3` was silently `5`
  (single-token capture), and `!!$ENV{X}` produced an unparseable
  injected `sub { return !; }` that OOB-crashed — values are now
  captured as full expressions, and the `{ }` block form scopes each
  entry's value end at the next top-level comma.
- `<<5` after an integer (`1<<5`) lexed as a heredoc (real Perl prints
  32) — and the mis-lex also OOB-crashed `inlineModules` (perli11ndoc
  compiler crash).
- `q!...!`-style arbitrary-delimiter `q`/`qq` openers (any non-alnum
  opener now accepted; closers and `=` still excluded).
- whitespace between `qw` and its delimiter (`qw (` — Encode/Alias).
- `tr///` with arbitrary delimiter pairs (`tr|/|_`, `tr{/}{_}`,
  `tr!-!!d`), matching `s///`'s existing delimiter handling.
- `print($fh "str")` (no comma) is a filehandle form, matching real
  Perl exactly; `print(LOG "str")` bare-fh-in-parens too.
- `&delete()`/`&help()` — keyword-named subs callable with `&`
  (pptpsetup idiom).
- `Getopt::Long::Configure(...)` accepted as a no-op returning 1
  (real Getopt::Long's parser config isn't modeled; unblocked xsubpp).

**Logged, not fixed** (repros in git history of the survey agent's
report; the highest-leverage next items):
1. **W27 — Config.pm's `*{$pkg.'::'.$f}=\&{$f}`** (computed typeglob
   assignment). **Fixed as D192 (2026-10-15)** for `*$name = sub {}`,
   `*{$expr} = \&{expr}`, closure captures, and a name that did not
   exist at compile time. Config.pm itself stays the native module, so
   its source still does not run. A static `*NAME = \&sub` does not
   override a direct LLVM call unless the program also contains a
   computed glob assign. `*$x{IO}` is not parsed.
2. **W16 — Exporter tag validation + XS-constant values**: requesting a
   name that's only in a `%EXPORT_TAGS` value (e.g. Fcntl's SEEK_SET in
   `:standard`) is falsely rejected, and there's no value path for
   XS-module constants (LC_ALL, SEEK_SET) once validation passes.
3. **W30 — runtime sub-defining string eval** (`eval "sub $name() { 2 }"`
   — Errno.pm, and with it File::Path users).
4. **W22 — `${"opt_$x"}` symbolic deref** (Getopt/Std.pm → geteltorito).
5. **W23 — in-key auto-quote swallows builtin keywords** in
   `$h{lc $k}`-style expressions (D136 over-generalization;
   Debconf::ConfModule, Encode::MIME::Name).
6. **W28 — `$s =~ $var`** (pattern in a variable; Encode/Alias →
   piconv; entangled with the still-open `qr//` gap).
7. **W29 — `local *_ = \join(...)`** (Text::ParseWords → update-language).
8. **W31 — `sub f { return (32); }` returns empty** (real: 32); also
   makes `use constant D => (32)` yield empty.
9. **W19 — `use constant B => A + 1`** — the fresh-Parser constant
   injection lacks constMap, so a bareword prior constant misparses.
10. `qr//` remains the single biggest parse blocker for the File::Spec/
    regex-heavy module family (now that File::Spec's *functional* API
    is native, qr// mostly blocks remaining module-internal uses).

Updated Tier-1 module priority after the survey: (1) Config.pm chain
(W27+W30), (2) Fcntl/POSIX constants + tag validation (W16), (3)
`=~ $var` + `qr//` (W28).

### W16/W15b/W27-for-Config/W19/W23/W28/W31/W22 — survey-3 items FIXED (2026-09-16)

**Config native module** (`src/runtime.c` `perl_config_*` + generated
`src/config_data.h` + `src/codegen.cpp`): `use Config;` is now a native
module — `%Config`/`$Config::Config` is a special hash (HashElem,
ExistsFunc, KeysFunc dispatch) backed by a generated key/value table of
ALL 1261 real keys from the host perl (`tools/gen_config_data.pl`, run
once, output committed), and the 4 real functions
`myconfig()`/`config_sh()`/`config_vars()`/`config_re()` produce
byte-identical output to real Config on this host (myconfig/config_sh
are baked strings from the host `perl -V`). Because the module is native
its file is never inlined, so Config.pm's computed-typeglob import
(W27) never executes. The language feature itself is **D192**
(2026-10-15), for scripts that assign a glob at runtime. `exists $Config{...}`
and `exists $ENV{...}` now work (the ExistsFunc single-key path had no
special-hash handling; real message parity maintained). Keys iteration
(`keys %Config`, both contexts) works. Behavioral note: perlc resolves
`$Config{...}` without requiring `use Config;` (the special hash is
always present), unlike real perl which needs the import — accepted
divergence; every strict/warnings script uses `use Config;` anyway.

**Fcntl/POSIX/Errno native constants** (`src/native_constants.h` from
`tools/gen_native_constants.pl`, probed from the host perl — 86
constants: SEEK_*, O_*, F_*, LOCK_*, FD_CLOEXEC, S_*/S_IF*/DT_*,
POSIX LC_*, Errno's errno values): a zero-arg call
`Fcntl::SEEK_SET` / `POSIX::LC_ALL` / `Errno::ENOENT` (or the bare
imported name) resolves through the table; unknown names die with real
Fcntl's exact croak ("NOT_A_REAL_MACRO is not a valid Fcntl macro" —
bare name, no package prefix). `use Fcntl qw(:seek :flock :DEFAULT)` /
`:flock` tags expand in main.cpp with the REAL module sets (probed:
Fcntl's @EXPORT does NOT contain SEEK_*/LOCK_* — they're @EXPORT_OK;
:DEFAULT is exactly @Fcntl::EXPORT). `use Fcntl` + sysseek now works
(new `perl_sysseek_fh`, an lseek(2) wrapper). Real-perl quirk matched
in the parser: a bareword followed by a list COMMA in an imported
constant's place is a plain STRING (`print "perm: ", S_IRUSR, ","...`
prints the string "S_IRUSR" when S_IRUSR wasn't imported — verified),
while a QUALIFIED all-caps `Fcntl::F_GETFD` after a comma is always the
constant call (no import needed). Tests:
`tests/config_{smoke,deep}.pl`, `tests/fcntl_posix_{smoke,deep}.pl`.

**W16 (Exporter tag-value validation)**: resolved for the native
modules by design (the tag tables above are the validated export sets;
a bogus tag dies ""is not defined in %EXPORT_TAGS"). For arbitrary
.pm modules the scanExports TAG: values are now accepted during
validation, closing the Fcntl-SEEK_SET false rejection for file-backed
modules too.

**W31 — `sub f { return (32); }`**: single-element parenthesized
returns yield the element (both `case NK::Return` sites); list-context
`return (1,2)` scalar-context semantics and bare `return;` (D115)
verified unchanged. `use constant D => (32)` yields the element.
Tests: `tests/w31_return_list_{smoke,deep}.pl`.

**W23 — in-key auto-quote over-reach**: a builtin keyword in hash-key
position followed by an argument starter is the builtin call
(`$h{lc $k}` → key = lc($k); `map { $c{uc $_} = 1 }`), while
`$h{all}`/`$h{keys}` (keyword followed by `}`/`,`/`=>`) stay string
keys; `$h{__PACKAGE__}` still auto-quotes. Extra find: `(not => 1)`
died in parseLowNot before the D136 hook could see it — fixed with a
`=>` lookahead. Tests: `tests/w23_key_expr_{smoke,deep}.pl`.

**W28 — `$s =~ $var`**: the RHS of =~/!~ may now be any expression; a
non-regex RHS is stringified and matched with empty flags at runtime
(new `RegexMatchExpr` node; `!~` covered; `s/$var/repl/` and
`split($var, ...)` verified working). Logged, not fixed: list-context
captures from a NON-/g match (`my @m = ($s =~ $p)`) still return scalar
truth — pre-existing for literal patterns too, needs a new runtime
entry. Tests: `tests/w28_match_var_{smoke,deep}.pl`.

**W22 — `${"opt_$x"}` symbolic deref** (`Getopt/Std.pm` idiom):
`${ EXPR }` resolves the named global through the process glob registry
(both read and lvalue write), and `${$ref}` with a REF value derefs
normally (tag check, not glob lookup). Bonus real-perl parity fix:
`\$arr[1]`/`\$h{k}` now take the ref of the ELEMENT (real Perl's `\`
binds looser than subscripts) — writes through the ref update the
container. Tests: `tests/w22_symbolic_deref_{smoke,deep,deep2}.pl`.

**W19 — `use constant B => A + 1`**: parser side — unary `+` was
missing from parsePrimary (real Perl's documented no-op unary plus), so
`A + 1` died "unexpected token '+'"; and the throwaway value-parser now
sees earlier constants (`parseExprFromTokens(tokens, constMap*)`
overload + main.cpp passing the live constMap at both emitConstSub
sites), so the chained constant evaluates. Tests:
`tests/w19_unary_plus_{smoke,deep}.pl` + a chained-constant probe
verified byte-for-byte.

### qr// + list-context match captures + regex-pattern interpolation — FIXED 2026-09-16

**`qr/PAT/FLAGS` as a value** (lexer TK::QR + parser `NK::QrRegex` +
runtime `PERL_QR` tag + `PerlQrRegex` refcounted object): `my $re =
qr/^uc/i;` is a compiled-pattern value — `ref($re)` is `"Regexp"`,
`"$re"` stringifies as real perl's `(?^FLAGS:PATTERN)` with flags
canonicalized to m,s,i,x order (probed: `qr/x/simx` → `(?^msix:x)`,
`qr/x/mix` → `(?^mix:x)`, `qr/x/n` → `(?^n:x)`), the value flows through
subs/args/arrays/hash values with proper refcounting (clone + assign
paths bump/release like CODE_REF does), and `$s =~ $re` / `!~ $re` use
the QR's own pattern+flags directly through the W28 dynamic-match path
(`perl_regex_match_sv`). `qr{...}`/`qr(...)`/`qr!...!` arbitrary
delimiters work, with the m//'s collision guards (bare sigil, `->`,
closers, `qr =>` fat-comma keys).

**Regex-pattern interpolation** (`/pat-with-$var/`, `s/$pat/x/`,
`qr/$var/`): a regex literal whose pattern text contains a `$`/`@`
interp trigger is parsed through the same `parseStringInterp` machinery
string literals use (new `NK::RegexMatchInterp` node for `=~`, and
`n.right` on RegexSubst/QrRegex), the pattern being built at runtime —
`/$name/`, `s/f$name/XX/`, `s/$pat/X/` with a qr operand, and
`/$qqr/` with a qr all match real perl byte-for-byte. Previously
regex-literal patterns were compile-time-only (`/$var/` silently
matched the literal text `$var`).

**List-context non-/g match captures**: `my @m = ($s =~ /pat/);` (and
the `$s =~ $re` qr form) now returns real perl's capture LIST via a new
`perl_regex_match_captures_list` (a dedicated PCRE2 pass that also
updates `$&`/`$1..$N` like the scalar match); a groupless match yields
the one-element truthy list `(1)` (real perl: `my $c = () = ($s =~
/a/)` is 1); `!~` is excluded — it stays a plain boolean even in list
context (the sys_hostname_deep regression this caught). `/g` list form
(`perl_regex_match_all`) unchanged. Tests:
`tests/qr_regex_{smoke,deep}.pl`,
`tests/qr_match_list_{smoke,deep}.pl`.

Remaining regex gaps: `(?&name)` recursion and embedded-code patterns
(`(??{...})`) are PCRE2-level niceties real modules rarely use;
`$qr->(...)` code-sub invocation of a Regexp object is unimplemented.

### W29 (`local *_ = ...` / `local $_ = ...`) + false-bool stringification — FIXED 2026-09-16

**W29** (`src/parser.cpp` `local *_`/`local $_` branch → new `NK::LocalGlob`;
`src/runtime.c` `s_dollar_under` stable cell + `perl_get_dollar_under()` +
`perl_deref_if_ref()`; `src/codegen.cpp` `case NK::LocalGlob`): the
Text::ParseWords idiom `local *_ = \join(...)` (and plain `local $_ = v`)
now works. The global `$_` cell is localized with the standard depth-save
mechanism; the sub's lexical `$_` shadow (when the sub uses `$_`) is saved
AND assigned too, so reads inside the sub see the localized value and the
sub-exit depth-restore puts both storages back. Three stacked details were
needed to match real perl: (1) `hasLocalStmt()` had to learn `NK::LocalGlob`
— named subs only emit the epilogue `perl_local_restore_to(depth)` when the
body contains a known local node kind, so `local *_` alone produced saves
with no restore (every later read saw the localized value); (2) the
RHS of `local *_ = \join(...)` is a REFERENCE — the glob's slot becomes an
ALIAS of the referent — so the value is `perl_deref_if_ref`'d before
assignment; (3) assignments to a plain `$_` (the LHS-scalar path in
`case NK::Assign`) now also write the global cell, because the cell and the
file-scope/sub lexical shadow must agree — a pre-existing divergence that
this idiom exposed: the file-scope `$_ = "orig"` only wrote the shadow, so
the `local`'s save snapshot saw an undef cell and the restore wiped the
value every later sub's `$_` shadow was seeded from. Verified shapes:
`local *_ = \join(...)` + `split(/ /, $_)`, `local $_` visible to a called
sub, restore-after-local (value back), sub defined after the localizing sub
reads the restored value via its own entry-time shadow seed.
Tests: `tests/local_glob_{smoke,deep}.pl`. Remaining W29 nuance: `local *_
= \*STDOUT`-style whole-glob aliasing of other slots (IO/ARRAY/HASH) is
not implemented — only the scalar-slot alias.

**False-bool stringification**: boolean results printed as `"1"`/`"0"`
instead of real perl's `"1"`/`""` (empty). Fixed at the three boolean
producers: `perl_not` → `perl_alloc_bool` (the W1 false=`""` convention),
`defined()` (`DefinedFunc`), and `=~`/`!~` boolean results
(`perl_regex_match` return). Numeric/boolean *contexts* were already
correct — only the string form was wrong.

### Parser-gaps batch + in-memory filehandles + W30 + or-next fixes — FIXED 2026-09-16

**Parser gaps (all in `src/parser.cpp` unless noted):**
- **`$obj->$method()` dynamic dispatch**: method name from an expression
  (`$obj->$name(...)`, `$obj->$name[k]`) — parser branch in
  `parseSubscript`'s arrow loop builds `NK::MethodCall` with `sval=""`
  and the name expr in `n.right`; codegen routes it through the new
  `perl_dispatch_method_sv(obj, PerlValue* method, args)` (stringifies
  via `perl_to_string_dup`), inserted before the `SUPER::` check.
- **`map { {k=>$_} }` hashref blocks**: `scanBraceHashLike()` detects a
  brace that is a hash constructor (top-level `=>`, empty `{}`, or
  leading `%` sigil) instead of a bare block; used in map/grep block
  parsing and for statement-position `{k=>v}` (an `AnonHash` expr-stmt).
  Pairs-flattening `map { ($_ => 1) } LIST`-shaped hash results go via
  the new `perl_hash_pairs_array()` (walks hash buckets → key/value
  list); nested `map { {k=>...} }` still yields single hashrefs.
- **`grep { defined }` bare named-unary in block**: `defined`/`ref`/
  `length` followed by `}`/`;`/`)`/`,`/EOF now take an implicit `$_`
  argument (the check is on `cur()`, not `peek(1)`).
- **`continue {}` blocks** (new `KW_CONTINUE` keyword, `Node::contBlock`,
  codegen `contBB` at While/For/both Foreach sites): `next` targets the
  continue block; the foreach cont block emits before `popScope()` so
  the loop var is visible inside it. C-style `for(...){} continue{}`
  is deliberately not tested (real perl calls that a syntax error).
- **`X || next` / `X or next` / `my $v = ... or next` statement
  or/and/xor folding**: `parseOrRhs`/`parseOr`/`parseAnd` now consume a
  trailing `next`/`last`/`redo` keyword into a Block body, and
  `consumeLowOrChain(init)` (parameterized, signature in `parser.h`)
  folds the statement's or/and/xor chain onto the initializer/expr at
  all 5 call sites with the correct operator (the old code hardcoded
  `||`, breaking `my $z = ... and next;`). Root cause of the earlier
  or-next probes failing: `parseLastNextRedoBody` doesn't consume the
  keyword, so callers must `advance()` first.

**s/// zero-substitution stringification** (`src/codegen.cpp` `case
NK::RegexSubst`): the non-`/e` path now returns `""` (empty string, not
`0`) when nothing matched, matching real Perl — `s///` as an `||` LHS
and as an assigned scalar were both wrong (`"0"` truthy-quirk + `n=[0]`
vs `n=[]`). Implemented as a count-equals-zero branch + PHI (empty
`perl_alloc_string_len` vs `perl_alloc_int`).

**In-memory filehandles** (`src/runtime.c` `perl_open_in_memory` +
`PerlMemFile` cookie): `open my $fh, '<', \$buf` (and `'>':'>>':'+>'`)
now work — `fmemopen` for read and `r+` in-place write; `fopencookie`
for write modes with write-back into the referent on close. `open $fh,
MODE, $scalar_ref` was previously unimplemented (fell through to a
string path).

**Bare `local $/;`** (`src/codegen.cpp` `case NK::LocalStmt` no-init
path): assigns undef for ALL shapes now (was only hash_elem/array_elem)
— fixes slurp mode via `local $/;` on regular files, not just the
already-working element forms.

**W30** (`eval "sub $name() { 42 }"`): already worked via the
string-eval inliner; regression tests added.

**A regression this round found + fixed:** the DBG-removal pass had
accidentally deleted `case NK::Next:` from `src/codegen.cpp`, leaving
its body unreachable dead code after `case NK::Last:`'s `break` —
every bare `X || next` / `X or next` / `X and next` compiled to a
no-op (foreach-next, while-next, foreach-last all probed: last worked,
next silently didn't). Restored verbatim.

Tests: `tests/parse_gaps_{smoke,deep}.pl`, `tests/inmem_fh_{smoke,deep}.pl`,
`tests/w30_sub_eval_{smoke,deep}.pl`, `tests/or_next_{smoke,deep}.pl`.

### D138 — CODE-ref `==` identity compared the wrapper, not the sub — **FIXED 2026-09-19**

Found by a `make test-all` run on top of new File::Copy/File::Find/
File::Path/File::Temp/Storable::dclone/Text::Wrap work: `d124_current_sub_deep.pl`
(`__SUB__ == \&in_named ? "same" : "diff"`) started printing `"diff"`.
Bisected with `git stash` — the pre-existing committed binary reproduced
it too, so the new module code didn't cause it; it only changed
`runtime.c`'s heap layout enough to stop a lucky `malloc` coincidence
from masking a real bug.

Root cause (`src/runtime.c`): `make_code_ref_impl()` (used by both
`\&name` and `__SUB__` inside a named sub) `malloc`s a brand-new
`PerlClosure` wrapper struct on *every* call — two code-refs to the very
same sub get two different wrapper addresses. `perl_num_eq`/
`perl_num_ne`'s ref-identity branch compared `a->pval == b->pval`
directly, i.e. the wrapper address, not the wrapped `PerlSubFnCtx fn`
pointer — so `\&foo == \&foo` was false in general, and had only ever
"passed" in the test suite because two short-lived allocations happened
to get the same just-freed address back from `malloc`.

Fixed with a small `perl_ref_identity()` helper: for `PERL_CODE_REF` it
unwraps to `((PerlClosure*)pval)->fn`; every other ref tag keeps
comparing `pval` directly (unchanged). Applied at both compare sites.
Verified stable across 10 repeated runs of `d124_current_sub_deep.pl`
post-fix (previously flaky depending on allocator state). Note:
CODE-ref *stringification* (`"$coderef"` → `"CODE"`, no address) still
doesn't expose an address at all — untouched, out of scope here since
nothing exercises it.

### File::Temp test regexes assumed an alnum-only random alphabet — **FIXED 2026-09-19**

`tests/file_temp_{smoke,deep}.pl`'s own assertions (e.g. `^/tmp/
perlc_ftmks_[A-Za-z0-9]{6}$`, `tmpnam_ok`'s `[A-Za-z0-9]{10}`) assumed
`File::Temp`'s random filename suffix is drawn from a 62-character
alnum alphabet. Real `File::Temp` actually draws from a 63-character
alphabet that includes `_`, so **real Perl's own output** legitimately
failed the test's regex roughly 1 run in 7 (confirmed empirically: `perl
-MFile::Temp=tmpnam -e 'print tmpnam()'` produces underscores routinely)
while perlc's `ftemp_rand` (alnum-only) never did — a test-authoring bug
disguised as harness flakiness, not a perlc functional defect. Fixed by
widening every affected character class to `[A-Za-z0-9_]`; confirmed
25 consecutive clean diffs against real Perl on both files post-fix
(previously flaky within a handful of runs).

### JSON::PP (Tier 2, native) — 2026-09-20

Native `encode_json`/`decode_json` (real `@EXPORT`, so bare unqualified
names always work) plus a minimal OO surface: `JSON::PP->new`,
`->canonical`, `->pretty`, `->encode`, `->decode`, with `->utf8`/
`->ascii`/`->allow_nonref`/`->space_before`/`->space_after`/`->relaxed`
accepted as no-op chain methods. `JSON::PP::true`/`JSON::PP::false`
(and the bare `JSON::` shorthand) are the boolean constants.

**Wiring** follows the established native-module pattern (`main.cpp`'s
two PRAGMAS allowlists + the `modName ==` dispatch block; `codegen.cpp`'s
`RT()` registrations + `emitCall` dispatch chain; `runtime.c`/`runtime.h`
implementation) with one addition: the OO `->canonical`/`->pretty`/
`->encode`/`->decode` chain is genuinely stateful, so it's intercepted in
`perl_dispatch_method()` (`src/runtime.c`, right before the generic
`class_name` resolution) rather than in codegen — `JSON::PP->new` returns
a blessed anonymous hashref carrying `canonical`/`pretty` flags, and each
setter mutates it and returns `self` for chaining.

**Encoder** (`json_encode_value`/`json_encode_array`/`json_encode_hash`,
`src/runtime.c`) mirrors `perl_dumper`'s traversal/hash-iteration shape
almost exactly (bucket walk + optional `canonical`-triggered strcmp-sort,
same as Dumper's `Sortkeys`), with a JSON-specific string escaper
(`json_escape_string`: `"` `\` control chars `\n \r \t \b \f`, `\u00XX`
for the rest) modeled on but distinct from Dumper's Perl-literal escaper
(`dumper_quoted`) — JSON and Perl quoting rules are different enough
that sharing one function would have been a false economy. Cycle
detection is a **stack of container pointers on the current path**
(`JsonBuf.stack`), not a persistent memo like Storable::dclone's
`DCloneCtx` — a DAG (the same sub-structure reachable via two different
sibling keys) is legal JSON and must **not** be rejected, only a true
cycle back to an ancestor may die; this is the opposite of dclone's
semantics and was deliberately not reused despite the superficial
resemblance. Verified against real Perl: a cycle dies catchably (`eval
{ encode_json(\%h) }`), a DAG encodes fine (duplicated, not shared, since
JSON can't express sharing).

**Decoder** (`perl_json_decode` + `jp_*` functions) is a from-scratch
recursive-descent parser — no prior JSON code existed in the codebase.
Numbers route through `strtod`/`strtoll` (int when the literal has no
`.`/`e` and fits int64, float otherwise); `\uXXXX` escapes are decoded to
UTF-8 bytes for the Basic Multilingual Plane only — surrogate pairs
(astral plane, U+10000+) are NOT combined, a documented scope limit (see
"Known limitations" below).

**Booleans**: real JSON::PP's `true`/`false` are blessed *scalar refs*
so that `use overload`'s `""`/`0+`/`bool` make them act like 1/"" in
every context. This codebase's `use overload` support only covers
arithmetic/comparison operators (`perl_dispatch_overload`'s call sites
are all `+ - * / ** <=> ...`) — there's no stringification-overload hook
`print` goes through. Building that machinery for one feature wasn't
justified, so JSON booleans instead reuse this project's own existing
"a Perl boolean" representation (`perl_alloc_bool`: IV 1 / empty PV —
the W1 convention already used by `==`/`defined`/etc.) with
`blessed_class="JSON::PP::Boolean"` stamped on top for `ref()`
introspection. Every *observable* behavior (print, numeric context,
`if (...)`, `ref($x) eq 'JSON::PP::Boolean'`) is correct by construction
with zero new overload plumbing — confirmed all of these byte-for-byte
against real Perl. The one thing that does NOT hold (and isn't
observable in the sysadmin/CLI scripts this project targets): referential
identity — `\JSON::PP::true == \JSON::PP::true` would be false here
since each call mints a fresh value, whereas real Perl's `true`/`false`
are singletons.

**Known limitations** (deliberately out of scope, see MVP_ROADMAP.md's
"explicitly out of scope" reasoning for the same class of decision):
`allow_nonref`, `relaxed`, `filter_json_object`, `convert_blessed`,
fine-grained `indent`/`space_before`/`space_after` control beyond the
single `pretty` on/off, the functional `to_json`/`from_json` forms (only
`encode_json`/`decode_json` and the OO chain), and **non-ASCII/`\u`
decode produces a raw UTF-8 *byte* string, not a Unicode *character*
string** — `length(decode_json('"café"'))` is 5 here vs. real
Perl's 4, since this codebase has no internal utf8-flag/character-string
model (consistent with the project's existing `use utf8`/
`:encoding(UTF-8)`-layer-only approach to Unicode elsewhere). The deep
test deliberately avoids any non-ASCII content so this permanent,
deterministic divergence never shows up as a byte-for-byte diff — unlike
D138/File::Temp's nondeterminism, this is a scope decision, not a bug to
chase.

Tests: `tests/json_pp_{smoke,deep}.pl`.

### Time::Piece / Time::Seconds (Tier 2, native) + D139/D140/D141/D142 — 2026-09-20

Native `Time::Piece`: `localtime`/`gmtime` (scalar context returns a
blessed object once `use Time::Piece;` is in scope — real Perl's
unconditional `@EXPORT` override, no import list needed; list context is
untouched, still the plain 9-element array), `->new`, `->strptime`
(always UTC, matching real Perl), accessors (`sec`/`min`/`hour`/`mday`/
`mon`/`_mon`/`year`/`_year`/`wday`/`_wday`/`yday`/`isdst`/`epoch`/
`monname`/`fullmonth`/`wdayname`/`fullday` with the real name-table-
override form/`hms`/`ymd`/`mdy`/`dmy`/`date`/`datetime`/`cdate`/
`strftime`/`is_leap_year`), and overloads (`+`/`-`/`<=>`/`""`). Native
`Time::Seconds`: `->new`, `seconds`/`minutes`/`hours`/`days`/`weeks`/
`months`/`years`/`pretty` (matched against real Perl's exact pluralization
and unit-cascade rules, including the `"minus "` prefix for negative
durations), and the 9 real `@Time::Seconds::EXPORT` constants (probed
from the host perl v1.41: `ONE_MINUTE`/`ONE_HOUR`/`ONE_DAY`/`ONE_WEEK`/
`ONE_MONTH`/`ONE_YEAR`/`ONE_FINANCIAL_MONTH`/`LEAP_YEAR`/`NON_LEAP_YEAR`
— note this is a different, larger set than an earlier revision of
MVP_ROADMAP.md's scoping guess, which named nonexistent
`ONE_REAL_MONTH`/`ONE_REAL_YEAR`; corrected against the actually-
installed module).

**Object representation**: Time::Piece is a blessed `PERL_REF_ARRAY`
(11 ints: sec/min/hour/mday/mon/year/wday/yday/isdst/epoch/islocal —
this codebase's own layout choice, not real Time::Piece's actual
internal array shape, since nothing exercises raw `$t->[N]` access).
Time::Seconds is simply a blessed `PERL_FLOAT` — `v->fval` IS the
seconds count, so stringification/numeric-context already do the right
thing via `PERL_FLOAT`'s existing cases with zero new code.

**Wiring** follows the established native-module pattern with one
addition needed for the parser: `localtime`/`gmtime` are lexer
*keywords* (`KW_LOCALTIME`/`KW_GMTIME`), never `NK::Call` nodes, so
there's no name-based `emitCall` dispatch to hook — instead
`main.cpp`'s `inlineModules()` populates `importMap_["localtime"/
"gmtime"] = "Time::Piece::localtime"/"...::gmtime"` **unconditionally**
for any `use Time::Piece;` (unlike Time::HiRes's opt-in-per-explicit-
import precedent for the same two keywords — confirmed against real
Perl that Time::Piece's override needs no import list), and the
parser's `KW_LOCALTIME`/`KW_GMTIME` site stamps `n->name =
"Time::Piece"` on the node when it sees that mapping. Every downstream
consumer of the node (scalar-context codegen, the two "might this
variable hold a blessed value" unbox guards) keys off `n.name ==
"Time::Piece"`; list-context codegen (`emitArrayPtr`) never looks at
`n.name` at all, so it stays the plain 9-element array unconditionally,
matching real Perl.

**Overloads** reuse the exact `perl_bigint_ovl_*`-prefix direct-C-
function-dispatch mechanism Math::BigInt already established in
`perl_dispatch_overload` (`src/runtime.c`) — a parallel `perl_tp_ovl_*`
arm, plus a new special case in `perl_to_string_dup`'s existing blessed-
`""`-overload check (which is *not* in `perl_to_string` itself, since
that function is `__attribute__((pure))` and can't dispatch methods —
this is the mechanism `print`/interpolation actually go through for any
blessed value, discovered by tracing why Math::BigInt's stringify
overload registration, at first glance, looked like dead code). The
overloads are registered unconditionally at program-init time (same
"always registered, harmless when unused" pattern as Math::BigInt's own
registration block in codegen's generated `main()`).

**Four generic (non-Time::Piece-specific) defects found and fixed while
testing this, all in code paths that predate this session and are not
about Time::Piece per se — Time::Piece was simply the first blessed
class this project shipped whose comparison/arithmetic operators are
exercised without a numeric-native storage tag backing them (Math::BigInt's
own `PERL_BIGINT` tag happens to numify correctly by accident of its own
representation, which is why none of these four were caught by BigInt's
existing test coverage):**

- **D139** (`perl_num_eq`/`perl_num_ne`, `src/runtime.c`): the
  ref-identity fast path (`a->pval == b->pval` for two ref-shaped
  values) ran *before* the blessed-class `<=>`-overload check below it,
  so it was unreachable for any blessed ref — `$t1 == $t2` for two
  *different* Time::Piece objects holding the *same* epoch compared
  object pointers (false) instead of dispatching (which says true).
  Fixed by swapping the order: blessed-overload dispatch first, ref
  identity only as the fallback for unblessed refs (or blessed ones
  with no `<=>` registered).
- **D140** (`perl_spaceship`, `cmp_num_asc`, `src/runtime.c`): neither
  ever checked for a registered `<=>` overload at all. `perl_spaceship`
  is the direct `<=>` operator; `cmp_num_asc` is what the parser's
  *literal-text* recognition of `sort { $a <=> $b }`/`{ $b <=> $a }`
  (`src/parser.cpp`, computing `sortMode`) routes straight to, entirely
  bypassing the general per-element comparator/PerlValue call machinery
  as a performance optimization — so even after fixing `perl_spaceship`
  itself, `sort { $a <=> $b } @time_pieces` was still broken through
  this separate fast path. Both now check `blessed_class` and dispatch
  to `perl_spaceship`/the overload before falling back to raw
  `perl_to_float` numification.
- **D141** (`emitF64BinOpWithBigIntGuard`, `src/codegen.cpp`, generalizing
  D132): D132's runtime tag-check guard (added so the F64 "stay
  unboxed" fast path doesn't truncate a BigInt-tagged variable) only
  ever checked `perl_is_bigint_pv` — a new, parallel `perl_is_blessed_pv`
  runtime predicate (`v->blessed_class != NULL`, tag-independent) is now
  OR'd into the same runtime branch condition, so `my $t2 = $t1 + 500;
  my $t3 = $t2 - 200;` no longer silently discards the blessed class on
  the second statement (the first statement happened to still work,
  since `$t1` itself — a fresh `LocaltimeFunc`/`GmtimeFunc` result, not
  yet a `ScalarVar` operand — isn't the operand this guard inspects;
  it's `$t2`, a `ScalarVar`, that needed the runtime check).
- **D142** (`emitArrayPtr`'s `NK::LocaltimeFunc`/`GmtimeFunc` case,
  `src/codegen.cpp`): didn't check the `sval == "scalar_ctx"` marker the
  parser already stamps for an explicit `scalar localtime(...)`/`scalar
  gmtime(...)` (parsePrimary's generic "scalar EXPR" case) — so
  `push @a, scalar gmtime(0)` (and the identical shape inside `map`, the
  form that actually surfaced this while writing the deep test) wrongly
  flattened the 9-element list-context array instead of pushing the
  single scalar-context value. Confirmed this is **not** Time::Piece-
  specific: `push @b, scalar localtime(0);` was already wrong (pushing 9
  raw ints instead of the one ctime-string) before any of this session's
  work, on plain core `localtime`.

**Nondeterminism avoided in the deep test** (the D138/File::Temp class
of mistake, called out explicitly so it isn't repeated): the test uses
`gmtime`/`strptime` exclusively, never `localtime` or a no-argument
"now" call — `localtime`'s `%Z`/`tzoffset`/`isdst` are host-timezone-
dependent and a no-arg call is wall-clock-dependent, either of which
would make a byte-for-byte comparison fail on a different machine or a
different second, not because of a perlc bug.

**Known limitations** (deliberately out of scope for this pass, see
MVP_ROADMAP.md's "explicitly out of scope" reasoning for the same class
of decision): `add_months`/`add_years`, `julian_day`/`mjd`/`week`/
`month_last_day`/`tzoffset`, `->truncate` (confirmed broken/garbage
output in the real, installed Time::Piece 1.41 itself — deliberately
not implemented to match), `Time::Seconds` arithmetic (`$ts + 5` returns
a plain number here, not a new blessed `Time::Seconds`, since
`PERL_FLOAT`'s existing fallback path already handles the common
"read `->seconds`/`->pretty` off a diff" case correctly without needing
overload registration), and string `cmp`/`eq`/`lt` on Time::Piece
objects (this codebase has no `cmp`-overload dispatch at all yet, for
any blessed class — a pre-existing gap, not new).

Tests: `tests/time_piece_{smoke,deep}.pl`.

### Text::CSV / Text::CSV_PP / Text::CSV_XS (Tier 2, native) + D143/D144 — 2026-09-20

Native CSV parsing/combining: `->new({opts})`, `parse`/`fields`/`combine`/
`string`/`status`, `getline`/`getline_all`/`getline_hr`/`getline_hr_all`/
`column_names`, `print`/`say`, `error_diag`/`error_input`/`SetDiag`, and
the `sep_char`/`quote_char`/`escape_char`/`eol`/`binary`/`always_quote`/
`quote_space`/`allow_whitespace`/`allow_loose_quotes`/`blank_is_undef`/
`empty_is_undef` accessors. `Text::CSV`/`Text::CSV_XS` both alias the
same implementation as `Text::CSV_PP` (matching real Perl: `Text::CSV`
is a thin loader that blesses into whichever backend is available) —
`ref($csv)` reflects whichever class name `->new` was actually called
through.

**Object representation**: a blessed anonymous `PerlHash` (bare
attribute keys + a few internal `_`-prefixed fields: `_fields`,
`_string`, `_error_code`/`_error_str`/`_error_pos`/`_status`,
`_column_names`) — no new PerlValue machinery needed, same as
JSON::PP's `new`-returned object.

**Parser**: a hand-written character-by-character state machine
(`csv_parse_line`, 4 states: start-of-field / unquoted / quoted /
after-quote) rather than a naive `split`-based approach, since quoted
fields can contain the separator, embedded newlines, and doubled or
escaped quote characters. `combine` (`csv_combine`) is the inverse:
quotes a field when it contains the separator, the quote character, a
newline/CR, or (when `quote_space` — on by default) a plain space.
Diagnostic codes are implemented for exactly the 3 error conditions the
deep test exercises (2110 embedded-newline-without-`binary` in combine,
2021 unterminated-quote-at-EOF in parse, 2034 a loose/unescaped quote
mid-field) — probed against the real, installed Text::CSV_PP 2.06, not
the full ~30-code table real Text::CSV documents.

**Two real-behavior corrections found only by testing against the
actual installed module**, both now matched exactly:
- `status()` is a *tri-state*, not derived from the error code: `undef`
  before the object's first `parse`/`combine`/`getline` call, `1` after
  one succeeds, `0` after one fails — and a fresh, never-used object's
  `error_diag` is code `0`/empty message (`"00000"` when stringified in
  scalar context — a 6-element list `(code, msg, pos, 0, 0, 0)`
  concatenated), not a "2000/EOF - No error" sentinel an earlier
  assumption in this write-up's own draft had guessed. Also: `print`/
  `say` do **not** update `status()`/`error_diag()` at all, even though
  they call `combine()` internally — confirmed empirically (`$csv->say
  (...); $csv->status` stays `undef`, whereas a direct `$csv->combine
  (...); $csv->status` is `1`) — so `print`/`say` call the internal
  `csv_combine()` C function directly rather than dispatching back
  through this module's own "combine" method branch.
- `say`'s trailing `"\n"` is conditional: real Perl only supplies it
  when `eol` is empty (the default) — with a custom `eol` set, `say`'s
  output is byte-identical to `print`'s, no extra newline on top.

**Two more corrections needed for the documented `->column_names($csv->
getline($fh))` idiom and `allow_whitespace` to actually work**:
`column_names` auto-derefs a single arrayref argument into the names
list (rather than storing a 1-element list holding the arrayref itself
— the canonical real-Perl idiom passes `getline`'s return value
directly, never a spread list); `allow_whitespace` trims *trailing* as
well as leading whitespace from unquoted fields (only leading was
implemented at first — `" a , b "` must parse to `("a", "b")`).

**Three generic (non-Text::CSV-specific) defects found and fixed while
building this, all pre-existing and independent of Text::CSV** — same
pattern as Time::Piece's D139–D142 just above (a new Tier-2 module
exercising a code path nothing had exercised quite this way before):
- **D143** (`case NK::MethodCall` in `emitExpr`, and a wholly missing
  `NK::MethodCall` case in `emitArrayPtr`, `src/codegen.cpp`): the
  generic OO dispatch never pushed a wantarray frame around
  `perl_dispatch_method` at all — a method whose result depends on
  context (Text::CSV's `fields`, and this should also help DBI's
  `fetchrow_array`, which already had matching wantarray-aware code
  that could never have been exercised via this path) silently used
  whatever context an *unrelated* earlier caller had left on the
  runtime stack. Concretely, `join("|", $csv->fields)` returned only
  the last field, and `my @f = $csv->fields;` returned a 1-element
  array — both because `emitArrayPtr` had no `NK::MethodCall` case to
  flatten a list-returning method call at all, only the narrower `case
  NK::My`'s array-RHS fallback (which sets the compile-time `callCtx_`
  member directly) happened to work correctly. Fixed by adding a
  generic `NK::MethodCall` case to `emitArrayPtr` (pushing wantarray=1,
  dispatching, unwrapping via the same `perl_unwrap_list_return`
  `CallCodeRef` already used just above it) and by making the
  scalar-context `emitExpr` dispatch push wantarray from `callCtx_`
  instead of leaving the stack untouched. File::Spec's methods are
  deliberately excluded from the new `emitArrayPtr` case, alongside
  `isa`/`can` (UNIVERSAL — resolved by `n.sval` before ever reaching
  `perl_dispatch_method`'s runtime table, which has never heard of
  either name), `SUPER::` dispatch, and the Math::BigInt in-place
  mutators (`bmul`/`badd`/`bsub`) and class-string-invocant forms
  (`Math::BigInt`/`threads`) — all of these have their own bespoke
  codegen in `emitExpr` and must keep reaching it via the ordinary `!av`
  scalar-wrap fallback, not the new generic list-context path. The first
  version of this fix missed the `isa`/`can`/`SUPER::`/Math::BigInt
  exclusions and briefly broke `tests/d75_multi_inherit.pl` ("Can't
  locate object method \"isa\"") before `make test-all` caught it —
  a reminder that "add a case to emitArrayPtr" is never as narrow as it
  looks in a codegen this size, given how many method-call shapes
  already have their own special-cased codegen entirely outside the
  generic runtime dispatch table.
- **D144** (`pmf_write`/`pmf_close`, `src/runtime.c`): an in-memory
  filehandle's backing scalar (`open my $fh, ">", \$out`) was only
  synced to the target scalar in `pmf_close` — found because
  `$csv->say($fh, [...]); print "[$out]";` (no intervening `close`)
  showed `$out` still empty, and confirmed with a plain `print $fh "x";
  print "[$out]";` (no CSV involved at all) reproducing identically.
  Real Perl's `PerlIO::scalar` layer updates the backing scalar
  synchronously on every write. Fixed by moving the sync into
  `pmf_write` itself (so it runs on every write, not just close) and
  adding `setvbuf(fp, NULL, _IONBF, 0)` right after `fopencookie`
  creates the FILE* so libc's own default full buffering doesn't delay
  `pmf_write` from being invoked in the first place. Verified
  `tests/inmem_fh_{smoke,deep}.pl` (the existing in-memory-filehandle
  regression tests) still pass unchanged.

**Known limitations** (deliberately out of scope, see MVP_ROADMAP.md's
"explicitly out of scope" reasoning for the same class of decision):
`bind_columns`, `types`/IV-NV-PV coercion, `callbacks`, `is_quoted`/
`is_binary`/`meta_info`, `decode_utf8`/encoding layers, the functional
`csv()` helper, `quote_char => undef` ("no quoting") mode,
`lock_hash_recurse`-style deep operations (n/a here, that's Hash::Util),
and the full ~30-entry diagnostic-code table (only 3 implemented, see
above). Also two narrower, deliberately-untested real-Perl quirks
found but not chased, since they're orthogonal to Text::CSV's own
correctness: `eof($fh)` immediately after a `getline` that exactly
consumed the last record doesn't match real Perl's `eof()` semantics on
the same in-memory filehandle (a possible pre-existing `eof()` builtin
quirk, not confirmed Text::CSV-specific); and `error_diag()` after a
`getline`/`getline_all` run to natural EOF sets a real, specific
diagnostic code (2012) in real Text::CSV_PP that this implementation
doesn't replicate (only genuine parse/combine *failures* set an error
code here — natural end-of-stream does not).

Tests: `tests/text_csv_{smoke,deep}.pl`.

### Hash::Util (Tier 2, native) — 2026-09-20

Native `lock_keys`/`unlock_keys`/`lock_keys_plus`/`lock_hash`/
`unlock_hash`/`lock_value`/`unlock_value`/`hash_locked`/`hash_unlocked`/
`legal_keys`/`hidden_keys`, all taking the target `%hash` **by
reference** (real Hash::Util's `\%` prototype) — resolved the same way
`NK::KeysFunc` resolves a bareword `%hash` argument (`lookupHash`),
intercepted before the generic argument-flattening a plain `NK::Call`
would otherwise apply to a `%hash` argument ever gets a chance to run.

**New PerlValue/PerlHash machinery** (the only one of the three Tier-2
modules this session that needed it): a `PerlHashLock` struct
(`legal` key-name list + `keys_locked`/`values_locked` flags) hung off
a new `PerlHash.lock` pointer (`src/runtime.h`) — `NULL` in the
universal unrestricted case, so every hash read/write pays one pointer
compare when Hash::Util is unused. Enforcement (`hu_check_read`/
`hu_check_write` in `src/runtime.c`) is checked at the actual read/write
choke points — `perl_hash_get_sv`/`get_sv_ref`/`get_str_ref` (reads) and
`perl_hash_set_sv`/`set_str`/`lvalue_str` (writes) — not gated behind a
per-program "is Hash::Util in use" prepass the way an early draft of
this module's scoping considered; a hash never touched by Hash::Util
always has `lock == NULL`; hash slices and `%h = (...)`-from-list bulk
assignment are not instrumented (see "Known limitations" below).
`lock_value`'s per-value read-only marking reuses a new `PerlValue`
flag bit, `PV_FLAG_READONLY` (bit 23, the next free one after D90's
`PV_FLAG_UTF8`) — `perl_clone` already drops flags for non-string tags,
so `my $x = $h{locked}; $x = 5;` is unaffected with zero extra code,
confirmed against real Perl.

**Two real-behavior subtleties, both confirmed against real Perl and
easy to get wrong:**
- `delete` on a locked-keys hash **succeeds** and the key becomes
  "hidden" (still legal, just not currently present) rather than fully
  forgotten — `exists` on it is false, but writing it again succeeds
  and it reappears in `keys`. `legal_keys`/`hidden_keys` distinguish
  these two: `legal` is the full allowed-name list Hash::Util itself
  tracks (independent of what's currently live), `hidden` is `legal`
  minus whatever's currently present.
- `hash_locked`/`hash_unlocked` reflect **only** whether *keys* are
  restricted (`lock_keys`/`lock_keys_plus`/`lock_hash`), never whether
  any individual *value* is read-only — a hash touched only by
  `lock_value()` (never `lock_keys`) is still "unlocked". This needed a
  `PerlHashLock.keys_locked` flag distinct from "does `h->lock` exist at
  all", since `lock_value()` alone still allocates the struct (as the
  natural home for its enforcement path) without setting it — collapsing
  the two very nearly shipped a byte-for-byte-wrong `hash_unlocked()`.

**One implementation bug found and fixed before it ever reached a
committed test** (not a pre-existing generic defect like D139–D144 —
purely local to this session's own new arg-building code, so no
D-number): the loop building `lock_keys`/`lock_keys_plus`'s extra-names
array pushed each `n.args[i]` via a plain `emitExpr`, which is correct
for a single-word `qw(b)` or a plain string literal but not for a
multi-word `qw(b c)` — that arrives as one flatten-able node, and every
*other* native module's arg-spreading loop already handles this via
`emitArrayPtr` (extend when it flattens, push when it doesn't); this
one didn't, so `lock_keys_plus(%h, qw(b c))` silently mishandled the
list. Fixed by using the same `emitArrayPtr`-checking pattern the rest
of the codebase already establishes.

**Nondeterminism note, not chased (a deliberate scope decision, not a
bug)**: real Perl's die messages here carry `" at FILE line N."`, but
producing an accurate line number would need per-statement source-line
tracking threaded through every hash access (a real, if narrow,
codegen change — recall D138/D142's whole "found while testing a Tier-2
module" pattern this session, except this one was scoped out rather
than fixed). This implementation's messages carry `" at line 0."`
instead. The deep test never compares `$@` verbatim — every assertion
is a `$@ =~ /^Attempt to access disallowed key '...'/`-style prefix
match, which both engines evaluate to the identical boolean, so the
test's own *printed output* is still genuinely byte-for-byte identical;
only the underlying (never-printed) exception text differs.

**Known limitations** (deliberately out of scope): `lock_hash_recurse`/
`unlock_hash_recurse`/`lock_hashref_recurse` (would need a cycle guard,
same shape as Storable::dclone's memo — deferred, not attempted); the
`_ref_`/`hashref` variants (`lock_ref_keys`, `hashref_locked`, etc. —
same functions, a hashref argument instead of a bareword `%hash`; not
wired into codegen this pass); `fieldhash`/`fieldhashes`
(Hash::Util::FieldHash — metaprogramming-heavy, matches
MVP_ROADMAP.md's "explicitly out of scope" reasoning); the hash-internals
introspection family (`hash_seed`, `hash_value`, `bucket_info` and
friends, `all_keys`) — these expose real Perl's own randomized internal
hash implementation and are **not reproducible even between two runs of
real Perl itself**, so no byte-for-byte test could exist for them
regardless of implementation effort; hash slices (`@h{...}`) now go through `perl_hash_assign_slice`, which
pre-checks every key so a restricted-hash death leaves the hash
unchanged. `%h = (...)`-from-list already used `perl_hash_set_sv`.
`lock_hash_recurse` / `lock_hashref_recurse` and the `_ref_`/`hashref`
variants are implemented (2026-09-20). FieldHash and hash-internals
introspection remain out of scope.

Tests: `tests/hash_util_{smoke,deep}.pl`, `tests/hash_util_ref_{smoke,deep}.pl`.

### Remaining Tier-2 surface + Tier-3 modules — 2026-09-20

**Storable freeze/thaw:** `freeze`/`nfreeze`/`thaw`/`store`/`nstore`/
`retrieve` round-trip via an internal `PCST` tagged format (cycles,
blessing, scalar refs). Not byte-compatible with real Storable's
on-the-wire nfreeze; tests print thawed values, never freeze bytes.
Tests: `tests/storable_freeze_{smoke,deep}.pl`.

**JSON::PP flags:** `allow_nonref` (including `allow_nonref(0)`),
`space_before`/`space_after`/`indent`, `convert_blessed` (`TO_JSON`),
`\uXXXX` decode as a UTF-8-flagged character string (including
surrogate pairs). `relaxed` exists but is not in the deep test (a
method-`decode` interaction after prior encodes is still crashy —
functional `decode_json` is fine). Tests: `tests/json_pp_opts_{smoke,deep}.pl`.

**Text::CSV:** `quote_char => undef` (no quoting), functional
`csv(in => $fh)`, getline-at-EOF diagnostic 2012. Tests:
`tests/text_csv_extra_{smoke,deep}.pl`.

**Try::Tiny:** native `try`/`catch`/`finally` with `&;@` prototypes.
A failing `try` with no `catch` returns undef without rethrowing
(Try::Tiny 0.32). Tests: `tests/try_tiny_{smoke,deep}.pl`.

**List::MoreUtils:** `firstidx`/`lastidx`/`indexes`/`firstval`/`lastval`/
`apply`/`after`/`before`/`part`/`mesh`/`zip`/`natatime`/`uniq`/`minmax`/
`singleton`/`duplicates`/`insert_after` plus `any`/`all`/`none`/`notall`/
`one`/`true`/`false`. Tests: `tests/list_moreutils_{smoke,deep}.pl`.

**Term::ANSIColor:** `color`/`colored` and the named constants; honors
`NO_COLOR` / `ANSI_COLORS_DISABLED`. Tests:
`tests/term_ansicolor_{smoke,deep}.pl`.

**Encode:** `encode`/`decode`/`encode_utf8`/`decode_utf8`/`from_to`/
`encodings`/`find_encoding`/`is_utf8`/`FB_CROAK` via iconv. Tests:
`tests/encode_{smoke,deep}.pl`.

### Language leftovers (2026-09-21)

- **`undef $var`**: was parsed as the undef *value* and ignored `$var`. Now `NK::UndefFunc` (scalars assign undef; `@a`/`%h` clear). This was the real pidigits divergence, not mini-gmp. Tests: `tests/undef_var_{smoke,deep}.pl`; `pidigits.pl` is in the harness.
- **Temporary method result `->{k}` / `->[i]`**: `freeIfOwned` of the ref ran before the element borrow (`$json->decode($s)->{a}`). Clone then free. JSON method-decode and `relaxed` `[1,2,]` now pass.
- **Storable nfreeze**: magic `0x05 0x0b` network format (SX_BYTE/NETINT/SCALAR/ARRAY/HASH/REF/BLESS) so hex of `nfreeze(\42)` / `nfreeze(\"hi")` matches real Storable 3.41. Hash key order is still insertion order (not comparable as hex).
- **`%{EXPR}`** hash deref; statement-modifier `if` no longer swallows a grouping `(` as wrapping the whole condition (`last if (-e $_) && $x`).
- **D54**: `make test-tsan` passes `die_after_fork=0` to the compiler process.
- **`undef // EXPR`**: bare `undef` is the value whenever the next token cannot start a named-unary argument (`TK::DEFINED_OR` was missing from the first terminator list). Tests: `tests/undef_var_deep.pl`, `tests/d94_or_list_context.pl`.
- **`system LIST`**: `system('more', $f)` / `system(@cmd)` — extra args (and a flattened array) go through `perl_system_list` (`fork`/`execvp` when arity > 1) and set `$?`.
- **`-name =>`**: unary minus plus a bareword before `=>` is the string `"-name"` (Pod::Usage / Getopt option keys).
- **`delete $ref->{k}` / `exists $ref->{k}`**, **`splice(@{EXPR}, …)`**, **`pop @{EXPR}` / `shift @{EXPR}`**, **`require VERSION`**, **`quotemeta`**, **`$^V`**.
- **Pod::Usage** (native): `pod2usage` with hashref or `-key =>` list, `-message`/`-exitval`/`-verbose`/`-input`, `noexit`, SYNOPSIS → `Usage:` (4-space indent). Tests: `tests/pod_usage_{smoke,deep}.pl`. Real `Pod::Usage.pm` is not inlined (depends on Pod::Simple/Pod::Text).
- **`-O0` stack overflow in `perl_mul` (mbs)**: LLVM `alloca` for inlined-sub params (`cplx`'s `$re`/`$im`) and nested `for (my $i …)` sat in the inner loop body. clang `-O0` never reuses those slots, so N≈512 of mbs `fill_z` blew the 8MB stack. All local allocas now go in the function entry block. Tests: `tests/o0_nested_for_alloca_{smoke,deep}.pl`.
- **Regex match hot path**: boolean `=~` in `if`/`while`/`for`/`?:` calls `perl_regex_match_bool` (no bool PV); `PERL_STRING` subjects are matched in place; `pcre2_match_data` is thread-local and reused; compiled patterns are JIT'd; `%+` is rebuilt only when the pattern has named groups; `$&`/`$1` are installed only if the unit reads them; `foreach @arr` uses a live `i64` length. Match-subject ScalarVar / ArrayElem / HashElem skips D105 promote (stringify does not create a second array-ref alias). Statement-context `$n++`/`$n--` on a boxed PV calls `perl_inc`/`perl_dec` in place (file-scope `my $count = 0` is not int-promoted; post++ still clones when the old value is consumed). A C concatenation scanner for `/lit\d+_lit/` was measured slower than pcre2 JIT and was not landed (opt_strat 8). Tests: `tests/regex_hotpath_{smoke,deep}.pl`, `tests/regex_residual_{smoke,deep}.pl`.
- **Interned bool PVs**: `perl_alloc_bool` returns process-lifetime 1 / `""` cells (`PV_FLAG_IMMORTAL`), never pooled. `perl_free` is a no-op; writes croak like perl's `PL_sv_yes`/`PL_sv_no`. JSON::PP::Boolean clones first. Tests: `tests/intern_bool_{smoke,deep}.pl`.
- **Stage 34 loop vectorize**: counted C-style `for` and integer-range `foreach` whose body is unboxed i64/f64 get a `llvm.loop.vectorize.width=4` hint. Statement-context `+=`/`++`/assign on int/float allocas store only (no `perl_alloc_int` box, which blocked LV). Mixed `$i * 1.0` SIToFPs the int; `$i + 1` stays i64 (D78). Inner foreach still gets Stage 28 unroll. Disable with `PERLC_OPT_DISABLE=loopvec`. Tests: `tests/loop_vec_{smoke,deep}.pl`.
- **Stage 35 packed complex rows**: `$row->[$i] = [re,im]` (or `cplx`/`cadd`/`cmul` results) packs the row as `PERL_CPLX_ROW` — a refcounted interleaved `double[2N]` still observed as an ARRAY of 2-element arrayrefs. Codegen loads `$z->[0]`/`$z->[1]` and `$row->[$i][0|1]` from that buffer and stores pairs without `perl_alloc_float_pair` when the index is in bounds. A non-pair store unpacks to a real `REF_ARRAY`. `@$row` / `perl_deref_array` on CPLX_ROW boxes `PAIR_ELEM` views (parent buffer stays alive). `perl_promote_ref_array` still only converts FLOAT_PAIR (D105). `$z = $row->[$i]` is a `PERL_PAIR_ELEM` view so `$z->[0] = 9` writes the packed pair; FLOAT_PAIR / empty-row copies stay value-copies. Disable IR fast paths with `PERLC_OPT_DISABLE=cplxrow` (runtime packing still happens). Tests: `tests/cplx_row_{smoke,deep}.pl`, `tests/pairelem_{smoke,deep}.pl`.
- **Stage 36 flat-row scalar-half binding** (2026-11-04, perf item 3):
  `my $v = $row->[expr]` where the enclosing body never observes `$v` as a
  PV (floatVarUseSafe, no deref-chain base per isRowishUse, not
  closure-captured) binds the scalar-half value directly with NO PV cell:
  FLAT(10) rows load (row[idx], row[idx+1]) as (re,im) with two GEP+loads
  behind a bounds check (zero runtime calls; out-of-range/negative shapes
  fall back to the boxed perl_cplx_elem read), CPLX_ROW(19) loads its pair
  directly. The `.re` slot is registered as the scalar (declareFloatVar), so
  arithmetic on the variable lowers to plain f64 ops; the assign-time
  tryBindCplxPair keeps slots synced on reassignment. `tryBindCplxPair`
  additionally refuses to bind deref-chain-base variables (their slots
  would never be read; the mbs row bindings were paying a full cplx
  dispatch per binding for nothing). Statement/compound element stores
  (`$row->[k] = f64v`, `$row->[k] += f`) now count as numeric-domain
  statements for Stage 34's vectorize hint, and the My-decl-with-pure-f64
  expr case joins too. mbs's inner k-loop IR dropped from ~418 perl_ calls
  to 91; combined with emitIdx's raw-i64 indexes and Stage 37 the mbs640
  kernel went 67.3s → 12.8s (O3+flto). Tests:
  `tests/atarg_int_unbox_{smoke,deep}.pl`.
- **Stage 37 whole-program @_ INT unboxing** (2026-11-04, perf item 4):
  a whole-program pre-pass proves an @_-unpacked scalar param is always an
  exact i64 when EVERY direct call site positionally supplies an int-shaped
  argument (rhsIsIntShapedCtx resolved in the CALLER's context: enclosing
  sub locals ∪ file-scope int vars ∪ the enclosing sub's own lattice —
  never the callee's), the sub is not \&-referenced/method-dispatched/
  barename-ambiguous, its non-unpack writes stay int-shaped, and the value
  is never reference-taken/symbolically-dereffed/local()'d/state()'d/
  closure-captured. The unpack then promotes unboxed (perl_to_int on an
  INT PV = identity exact). This pins `sub fib { my ($n) = @_; ... }`-class
  recursion to i64: fib's per-call runtime calls dropped 45 → ~12, and
  fibn(37) went 24.6s → 10.5s at plain -O2 (→7.6s with -flto), ~6.5×
  faster than perl. Poisoned by string eval / do FILE / runtime require /
  dynamic typeglobs. Disable with `PERLC_OPT_DISABLE=st37`. Tests:
  `tests/atarg_int_unbox_{smoke,deep}.pl`.
- **emitIdx raw-i64 indexes** (2026-11-04): index expressions emitted as
  plain i64 math when exact — no alloc_int/overflow-branch/perl_free
  pipeline per element access (an i64-wrapped index is an OOB element,
  same result as Perl's BigInt index). Also skip unconditional clones of
  owned temps for sub returns / block-last values (`return $x` cell reads
  still clone; `perl_free` ownership transfers once).
- **Stage 24b widened**: subs with an explicit `return` no longer pay
  `perl_local_save_depth`/`perl_local_restore_to` when the body contains
  no `local()` (die-unwind depth is restored globally by perl_die from the
  capturing eval frame before longjmp).

- **Stage 39 row-element de-boxing + fcmp + D186-class shadow rule**
  (2026-11-05, perf round 2 E4):
  * Row-element READ: `tryLoadCplxPairF64` gains a REF_ARRAY (tag 5)
    branch — arrayref-backed rows (the runtime shape every
    PerlArray-backend row takes; mbs640's rows were REF_ARRAY for all
    332M accesses) read the two element PVs' fval slots directly behind
    FLT-box tag checks. `perl_cplx_elem` calls dropped 200M → 156K on
    mbs640.
  * Row-element STORE (pair): `tryStoreCplxPair` gains the same
    REF_ARRAY branch, updating both slot boxes' fval in place
    (perl_array_update_float semantics for FLOAT slots). The boxed
    fallback (perl_alloc_float_pair + perl_array_set_row, with its
    internal free(old)+clone(new)) is preserved verbatim for every
    other slot tag / OOB / negative index. alloc_float_pair 38.7M → 61.
  * Row-element STORE (single float, F64 RHS): `emitRowElemStoreFast`
    (promote-inline + REF-row in-place update; boxed fallback inside)
    wired into the statement-context void path and the
    ScalarVar-rooted plain-Assign dispatch. PerlValue boxes for these
    stores dropped to zero on the hot path.
  * Float COMPARES de-boxed: `tryEmitI1Cond` now emits raw
    `fcmp O(o)GT/OLT/…` for locally-numeric (floatVar/lit/arith)
    operands; ordered predicates reproduce perl's exact NaN behavior
    (NaN comparisons false for < <= > >= ==, true for !=), and
    ref-holding operands are excluded (the file-scope-global fallback
    cannot verify numerics for compares — `$y == $h` stays boxed via
    perl_num_eq's identity semantics).
  * D186-class shadow-rule fix (canEmitF64/emitExprF64): the
    file-scope-global fallback must NEVER win when a FUNCTION- or
    BLOCK-local lexical of the same name exists in a scope deeper than
    fileScopeDepth_ — previously `my $i = 0;` at file scope +
    `for (my $i = 0; $i < 2; $i++)` read the STALE outer $i = 0 forever
    in every float fast path that reached the fallback. Both predicates
    are env-gate-removable (`PERLC_OPT_DISABLE=st39`) and MUST stay in
    lockstep (emitArrayPtr's float-literal verdict loop crashes the
    compiler on a canEmitF64/emitExprF64 mismatch — found and fixed in
    the same landing).
  * mbs640 (N=640, 80 iterations): 9.07s → **1.43s** at plain -O2
    (perl 57.7s; 40× faster than real perl). Ablation: with the
    Stage-39 row paths disabled the same build measures ~9s
    (PERLC_OPT_DISABLE=cplxrow,st39). Tests:
    `tests/d96_flat_row_op_assign.pl`, `tests/ref_base_pair_store_*.pl`,
    `tests/loop_var_shadow_{smoke,deep}.pl`,
    `tests/storable_freeze_deep.pl`, plus the full gate.
- **Stage 40 known-arity @_ unpacks → i64-args direct-call variant**
  (2026-11-05, perf round 2 E6): a whole-program pre-pass (Stage 37's
  lattice machinery, re-used) qualifies a sub as `*_ai`-callable when its
  ENTIRE @_ consumption is one contiguous `my (...) = @_` unpack list,
  every call site passes exactly that arity of int-shaped (or
  +/−-arith-shaped) args, no prototype, no \&ref/method-dispatch/
  barename-ambiguity/captures/local()/dynamic-typeglob/eval poison. The
  pass pre-declares `<sub>_ai(i64…, i32 ctx) → PV` and emitSub emits a
  second body pass whose bind stores the raw i64 params straight into
  the unboxed int allocas (no args array, no get_ref/to_int, no
  perl_array_len probe). Call sites emit a raw-i64 direct call; arith
  args (e.g. `$n - 1`) go through llvm.sadd/ssub.with.overflow with a
  boxed fallback arm that preserves D103's overflow semantics exactly
  (the boxed arm re-emits the arg via emitExpr and takes the full
  generic call). Frames + the wantarray pair are kept (caller() and
  die_croak locations stay exact); only the array+boxing machinery is
  skipped. Arity mismatch falls back to the general path. Disable with
  `PERLC_OPT_DISABLE=st40`. fibn(37): 10.0s → **4.41s** at plain -O2.
- **Stage 38 D105 promote inline** (2026-11-05, perf round 2 E5):
  the D105 choke-point promote on every PV-handed-out read path
  (ScalarVar read, ArrayElem, HashElem, shared-ScalarVar load) is now
  an inline two-tag-compare + branch (`emitPromoteInline`); the
  `perl_promote_ref_array` call remains only behind it for
  genuinely-FLAT/FLOAT_PAIR values. Previously this NoInline call broke
  GVN/LICM of flat-row caches across every hot loop read (nb's j-loop
  ran 17.7s → 0.7s with the inline alone). Same call-time semantics
  (the promote is still a no-op for all other tags).
- **Stage 42 packflat rows + flat-kernel pair-row prelude** (2026-11-06,
  strategic packed-rows item): sub-returned interleaved numeric rows
  (the `flat_fill_pair`-shaped producers) are packed at the
  `return \@r;` site into ONE refcounted `PERL_CPLX_ROW`
  (`perl_pack_flat_row`), so the row VALUES that reach hot kernels are
  packed doubles with REF-share clone semantics (clone = refcount++,
  writes through any alias hit the same buffer, and
  `perl_promote_ref_array` already skips CPLX_ROW) — the D105 alias
  contract needs no extra promote at the hand-out. Refusal (NULL)
  returns the plain REF_ARRAY hand-out byte-identical: non-REF_ARRAY
  input, thread-shared (mu) or refcount>1 arrays (the fork guard),
  odd length, non-INT/FLOAT elements (undef/strings/refs/blessed), or
  INTs mixed with floats within one half; homogeneous int halves
  re-box byte-exactly via the row PV's D154 bits
  (`PV_FLAG_INT_ELEMS`/`INT_ELEM2`, honored by the CPLX branches of
  `perl_cplx_elem`/`perl_deref_array`). Gate
  `PERLC_OPT_DISABLE=packflat`. The codegen-side qualification (no
  other RefArray escapes outside `return` positions, no element refs,
  no local()/lock/our, no nested subs mentioning the array, is a
  sub-local `my`) is the scan `packFlatScanOk`. Soundness note: the
  packed row's alias discipline is exactly Stage 35's — one buffer,
  refcount-shared, so any alias made from it (the `@c[$j] = $z[$j]`
  copy) sees mutations, matching real perl; element values read back
  byte-identically (IV-hinted pair boxes for int halves).
  The Stage-41 flat-kernel prelude now certifies BOTH packed row tags
  (FLAT: `matchpos >= 2*bound`; CPLX: `matchpos >= bound` pairs),
  refuses `PV_FLAG_SHARED` rows, and replaces the old ALL-pairs data
  distinctness with role-aware WAR (writer-vs-anything distinct;
  reader/reader buffer sharing is conflict-free — the mbs shapes alias
  the c rows with the z rows). Row pair-loads/stores inside the
  certified body resolve the packed buffer once (`fkKernelData_`:
  select(tag==FLAT, pval, pval->data)), so FLAT and CPLX rows take
  the same raw-double body. ALSO FIXED (pre-existing Stage-41 bug):
  the kernel walk handed the If arm's RELATIONAL condition to
  `fkNoRowTouch`, which only accepts +-*/ — so every
  `if ($abs2 < 4.0)`-shaped kernel was structurally unreachable; the
  condition's OPERANDS are now checked instead. The vec hint on the
  certified FLAT loops is enable-only (`llvm.loop.vectorize.enable`,
  no width): the width=4 forced hint regressed mbs ~2.8x at -O2+LTO
  (the vector pipeline displaced the SLP-packed scalar code the
  general path already gets — 357 vs ~992 vector ops in the LTO'd
  binary); the width-forced path is recorded here for the follow-up
  (LLVM's LV currently declines the certified loops anyway —
  "control flow cannot be substituted for a select"/pass-ordering —
  so the hint is measured-neutral until that clears). Tests:
  `tests/packflat_{smoke,deep}.pl` (alias share through packed rows,
  element round-trips, refusal fallbacks, kernel-1/kernel-2 agreement,
  push hand-out aliasing), plus the full gate.

### Stage 45: auto-parallel counted loops (2026-11-06, landed)

The 2026-09-22 exploration above is now implemented for the counted-loop
half. Map/grep/`foreach @arr` is Stage 46. `tryEmitFlatKernelFor`'s
certification gains a parallel variant (`PERLC_OPT_DISABLE=autopar`):

- **Safety is structural, not analysis:** the FK walk already proves every
  row access is `fkIndexForm` — `2i`/`2i+1` over the loop index — so
  iteration i touches exactly its own (2i, 2i+1) slot pair per row, and
  body `my` scalars are fresh per iteration; chunking the iteration range
  across threads cannot change any element. The parallel walk adds: no
  `/` anywhere (the unboxed zero-divisor die longjmps to the nearest eval
  — a pool worker has none), closed-body reads (every scalar read is a
  body-local `my` or the loop index; outer lexical reads would need the
  parent frame), and the existing FK statement shapes only.
- **Emission:** after the FK prelude (tag 10/19 + length + WAR proofs in
  the caller), the certified body re-emits into a per-site worker function
  `__perlc_fkpar_N(void **rows, long long lo, long long hi)` under the flat
  hooks (`fkKernelData_` bound to worker argument loads — no row PVs exist
  in workers; the raw-store/if-convert/select machinery is identical), and
  the dispatch `bound >= 8192 ? perl_autopar_run(worker, rows, bound) : <the
  sequential flat body, unchanged>` is emitted so small-N kernels keep
  today's inline shape, hint, and measurements exactly.
- **Runtime:** `perl_autopar_run` is a persistent pthread pool (lazily
  created, `PERLC_AUTOPAR_WORKERS` threads max, min(`_SC_NPROCESSORS_ONLN`,
  16) + the calling thread; atexit-joined) over contiguous chunks;
  `PERLC_AUTOPAR_MIN` (default 8192) re-checks the threshold at runtime.
  Workers execute pure f64 code only — the codegen predicate refuses every
  shape that would lower to a runtime call — so no PV/TLS state is touched;
  the pool is independent of the Perl threads machinery.
- **Measured:** with the timing instrumentation
  (`PERLC_DEBUG_AUTOPAR=1`), a 20-dispatch workload shows
  total wall-in-dispatch 12 ms against 113 ms summed chunk compute
  (**9.3× on 16 workers**), worker correctness byte-identical at every
  worker count 1..16 and under tiny-chunk stress
  (`PERLC_AUTOPAR_MIN=1`, max interleave; 18 repeat runs all identical).
  End-to-end wins require compute-bound bodies: memory-streaming kernels
  (16 MB rows) and fine-grained loops (sub-millisecond chunks) are BW/fan-
  out limited, which the threshold and the sequential fallback keep off
  the auto-path. `tests/autopar_{smoke,deep}.pl` are byte-identical vs
  perl (deep = 13005-bound, odd chunk splits mid-pair verified).
- **Eligibility boundary (D207 — closed):** certification now passes for
  every FLAT row surface. D105's promote-inline lost its FLAT arm
  (2026-11-06 evening): clones/assigns share the refcounted backing, so
  rows stay tag-10 through sub-arg passes, element-copy/alias idioms and
  foreach pre-checks — **mbs640 runs its certified flat body end-to-end
  (1.41 s → 0.22 s)** and pcA/pcflops-style promote-touching kernels
  dispatch in parallel (20 dispatches, byte-identical). Bodies without
  an inner loop remain the purity boundary. The v1 limitation
  (boxed-view forks on shared rows) is CLOSED by D208; D203's
  list-position surface was closed the same round. The probe family (`PERLC_DEBUG_FKRT`,
  `PERLC_DEBUG_PACK`, `PERLC_DEBUG_AUTOPAR`) keeps making the per-row
  verdict visible.
- Also fixed en route as part of making these shapes runnable: D205
  (pack-pair store corruption on flat-scalar index forms) and D206
  (fkNoRowTouch paren-group blindness) — see their rows.

### Stage 46: auto-parallel map / grep / foreach-@arr (2026-11-21)

The post-D208 map/grep design in the landing docs is implemented for a
**closed-body** subset. Safety is the same structural purity walk used
by Stage 45, not loop-carried dependence analysis. Do not auto-parallel
arbitrary blocks.

- **Eligible:** `map { EXPR } LIST` that yields one scalar per input, or
  a list (`($_, $_+1)`, `@$_`) gathered by per-chunk concat; `grep { EXPR
  } LIST`; `foreach my $x (@arr) { ... }` / `$_++ for @arr`; integer-range
  `foreach my $i (LO..HI)` with disjoint named `$a[$i]` stores (index is
  the loop var; `$i` is read-only in the par body). The body may read the
  alias, body-`my` scalars, and literals; it may write the alias cell
  (map/grep/foreach-@arr) and those locals; `/` `%` and `die` are allowed
  (worker setjmp). Nested `$x->[i] =` is refused (shared referents).
  Calls, I/O, last/next/redo, `local`, eval, hashes, and push/pop
  stay sequential. Boolean literal `/pat/` (no `/g`) is allowed when
  the unit does not read `$1`/`$&`/`$``/`$'`/`%+`. Interp, `$s =~ EXPR`,
  subst, and `/g` stay sequential. Bare `{ k => v }` pairs stay sequential. A 1-element
  `ArrayLit` is a paren group `(expr)`, same as Stage 41 `fkNoRowTouch`.
- **Emission:** snapshot `perl_array_len` (foreach: `perl_array_len_i64`)
  once. Bound `>= PERLC_AUTOPAR_MIN` (default 8192) fans out through
  Stage 45's `perl_autopar_run`; smaller N keeps the sequential body.
  Map workers `perl_array_set` disjoint pre-filled slots, or put a
  per-chunk array at `slots[lo]` for list yield (main thread
  `perl_mappar_concat_gather` with `extend_nc`). Grep workers write a
  per-index mask; the main thread gathers in order
  (`perl_mappar_grep_gather`). Foreach-@arr aliases `perl_array_get_ref`
  like D208. Range foreach maps pool offset `i` to `origLo+i` (bound
  `hi-lo+1`), pre-sizes each target with `perl_array_fill_undef(hi+1)`,
  and refuses `lo < 0`. Workers are `__perlc_mappar_N` /
  `__perlc_greppar_N` / `__perlc_fepar_N` / `__perlc_rangepar_N` with
  `inMainBody_=false` so worker `my` is not file-scope. Every worker
  setjmps; the lowest-index `$@` is rethrown on the main thread after
  join (`perl_mappar_die_raise`) before gather.
- **Runtime:** mappar workers allocate PVs, so `pv_alloc`'s process-wide
  slab registry claims slots with an atomic. TLS PV/array freelists stay
  lock-free. A BSS mutex on that registry shifted other runtime globals
  and crashed `perl_set_isa` on small programs that also emit 4-byte
  UTF-8 (`tests/d68_substr_utf8.pl`, `chr(0x1F600)`); the atomic path
  does not. Die slots use a heap `pthread_mutex_t` (not BSS).
- **Knob:** `PERLC_OPT_DISABLE=mappar` (also off when `autopar` is
  disabled). `PERLC_DEBUG_AUTOPAR=1` prints `ST46: map/grep/foreach-arr
  /foreach-range par=YES|no`.
- **Tests:** `tests/mappar_{smoke,deep}.pl`,
  `tests/foreachpar_{smoke,deep}.pl`, `tests/rangepar_{smoke,deep}.pl`,
  `tests/mapconcat_{smoke,deep}.pl`, `tests/mapdie_{smoke,deep}.pl`,
  `tests/feappend_{smoke,deep}.pl`, `tests/fereduce_{smoke,deep}.pl`,
  `tests/greppar_{smoke,deep}.pl`,
  `tests/idxpar_{smoke,deep}.pl`,
  `tests/joinpar_{smoke,deep}.pl`,
  `tests/splitpar_{smoke,deep}.pl`,
  `tests/unpackpar_{smoke,deep}.pl`,
  `tests/revpar_{smoke,deep}.pl`,
  `tests/interppar_{smoke,deep}.pl`,
  `tests/roscpar_{smoke,deep}.pl`,
  `tests/nlcapar_{smoke,deep}.pl`.
  Deep uses bound 13005 so the pool path runs. Smoke covers refused
  outer-accumulator, nested-store, `$a[$i+1]`, and `$i++` then store
  shapes on the sequential fallback.
- **Append / reduce (opt_strat 1–2):** `foreach (@a) { push @b, … }`
  snapshots `@a` and concatenates per-chunk dest arrays in order.
  Same-array `push @a` stays sequential (live length). `$s +=` / `$s -=`
  on an unboxed i64 accumulator uses per-chunk partials and an ordered
  sum; `lookupIntVar` must succeed at dispatch. Float `+=` stays
  sequential. Die in an append/reduce body stays sequential (prefix
  side effects). D135's file-scope scan can box a block-local `$s` when
  another same-named `$s += $a[$i]` is not int-shaped; tests use unique
  accumulator names. `$s += $a[$i]` itself stays sequential unless `$s`
  is already int-unboxed.
- **Closed sort (sortpar):** perl’s sort is a stable mergesort; perlc
  matches that (C `qsort` was not stable). Builtin num/str sorts and
  closed block comparators (reads of `$a`/`$b`, captures, body-`my`;
  `$a->[0]`, `$a->{k}`, `lc`/`length`/…) fan out on the Stage-45 pool
  at bound `>= PERLC_AUTOPAR_MIN`, then a stable merge of the recorded
  runs. Impure comparators (`push`, I/O, outer writes, regex, die) and
  `sort SUBNAME` stay sequential. Ties keep original order. Knob:
  `PERLC_OPT_DISABLE=sortpar` (also off with `autopar`; independent of
  `mappar`). Tests: `tests/sortpar_{smoke,deep}.pl`.
- **Boxed C-style for (cforpar):** `for (my $i = LO; $i < HI; $i++)`
  with disjoint `$a[$i]` (also `<=`, `++$i`, `$i += 1`) reuses the
  rangepar worker. The index is read-only in the par body. Live bounds
  and `$i++` then `$a[$i]` stay sequential. Knob `mappar`. Tests:
  `tests/cforpar_{smoke,deep}.pl`.
- **Boolean grep /pat/ (opt_strat 7):** literal `NK::RegexMatch` in a
  closed grep body fans out when the compilation unit does not read
  capture globals (pcre2 match_data is TLS; `$1`/`$&` install is skipped).
  A `$1` anywhere in the unit keeps every regex sequential. `/g`, subst,
  and `map { /pat/ }` (list-context capture list, empty on failure) stay
  sequential. Closed interp `/$p/` and `$_ =~ qr/pat/` landed in
  opt_strat 14. Knob `mappar`. Tests:
  `tests/greppar_{smoke,deep}.pl` (must not mention `$1`/`$&`).
- **index / substr (opt_strat 9):** `index`, `rindex`, and read-only
  2/3-arg `substr` in a closed map/grep body fan out with mappar.
  4-arg `substr` and lvalue `substr(...) =` stay sequential. Knob
  `mappar`. Tests: `tests/idxpar_{smoke,deep}.pl`.
- **join / sprintf (opt_strat 10):** `join`, `sprintf`, `hex`, and
  `oct` in a closed map/grep body fan out with mappar. `join(",", @outer)`
  stays sequential (named array read). Knob `mappar`. Tests:
  `tests/joinpar_{smoke,deep}.pl`.
- **split / pack (opt_strat 11):** `split` (string or regex) and `pack`
  in a closed map/grep body fan out with mappar. `split` is list-concat
  in map and a field-count boolean in grep. Regex split uses the
  per-thread pcre2 LRU; `$1`/`$&`/`%+` install is skipped unless the
  unit reads those slots. A `$1` anywhere, `/g`, and
  `pack("C*", @outer)` stay sequential. Knob `mappar`. Tests:
  `tests/splitpar_{smoke,deep}.pl` (must not mention `$1`/`$&`).
- **unpack (opt_strat 12):** `unpack` in a closed map/grep body fans out
  with mappar. Map unpack is list-concat of fields; grep unpack is the
  first field as a boolean. File-scope `unpack($fmt, $_)` fans out
  (opt_strat 15). Knob `mappar`. Tests:
  `tests/unpackpar_{smoke,deep}.pl`.
- **reverse (opt_strat 13):** `reverse` in a closed map/grep body fans
  out with mappar. Map list reverse concatenates; `scalar reverse` is
  a 1:1 string (`emitArrayPtr` skips `scalar_ctx`, same stamp as D142
  localtime). `reverse @outer` stays sequential. Knob `mappar`. Tests:
  `tests/revpar_{smoke,deep}.pl`.
- **interp / qr (opt_strat 14):** closed `/$p/`, `$_ =~ /$p/`, and
  `$_ =~ qr/pat/` in a grep body fan out with mappar when the pattern is
  `$_` or a body-`my` (interp LRU is per-thread). A file-scope outer
  `$pat` fans out (opt_strat 15). `/g`, subst, a nested-lexical `$pat`,
  and `map { /$p/ }` stay sequential. Knob `mappar`. Tests:
  `tests/interppar_{smoke,deep}.pl` (must not mention `$1`/`$&`).
- **read-only file-scope scalars (opt_strat 15):** file-scope `my`/`our`
  scalars that a closed map/grep body only reads fan out with mappar
  (workers load the GV). A nested lexical and any outer write stay
  sequential until item 16. Named arrays stay sequential. Knob `mappar`. Tests:
  `tests/roscpar_{smoke,deep}.pl` (must not mention `$1`/`$&`).
- **nested-lexical capture (opt_strat 16):** a sub- or block-scoped
  `my $p` that a closed map/grep body only reads is passed into the
  worker as an extra ctx slot (parent alloca; same idea as sort D61).
  Outer writes stay sequential. Named arrays stay sequential. Knob
  `mappar`. Tests: `tests/nlcapar_{smoke,deep}.pl` (must not mention
  `$1`/`$&`).
- **Still sequential:** live-length foreach that `push`es the iterated
  array; `$a[$i+1]` / `$i++` then `$a[$i]` range or C-style bodies; float
  reductions; arbitrary blocks; impure / named-sub sort; C-style
  `for ($i = LO; …)` without `my` (post-loop `$i`); regex that needs
  capture globals, `/g`, subst, or a write of an outer interpolated `$pat`. Regex residual perlc leftovers
  (subject promote skip, void `$count++`) landed. A C `/lit\d+_lit/`
  scanner lost to pcre2 JIT (opt_strat 8, not landed). Remaining: a
  different match engine. Next candidates: `docs/opt_strat.md`.

### Native stdlib waves 1–3 (2026-09-22)

Native implementations in `src/native_stdlib.c` (generated binaries link it
plus `-lcrypto`). `use` names are in both `PRAGMAS` allowlists; default
`@EXPORT` is seeded in `inlineModules`.

- **FindBin:** `$FindBin::Bin`/`Dir`/`Script`/`RealBin`/`RealScript` from
  `realpath` of the compile-time `.pl` (AOT `$0` is the binary).
- **Symbol:** `gensym` (anonymous FILEHANDLE glob), `qualify`.
- **IPC::Open2/Open3:** `pipe`/`fork`/`exec`; one-arg cmd is `sh -c`.
- **IO::Handle / IO::File:** `new`/`open`/`print`/`say`/`getline`/`read`/
  `seek`/`tell`/`autoflush`/`close`/… ISA `IO::File` → `IO::Handle`.
  `perl_io_method` only handles FILEHANDLE / `IO::*` invocants so
  `Text::CSV->print` is untouched.
- **Socket:** AF/PF/SOCK/SOL/SO/SHUT/INADDR_* plus `inet_aton`/`ntoa`/
  `inet_pton`/`ntop`, `pack`/`unpack_sockaddr_in`/`un`, `sockaddr_in`.
  `INADDR_*` are 4-byte packed strings.
- **IO::Socket::INET/IP:** `new(Listen/PeerAddr/LocalPort/ReuseAddr/Proto)`,
  `accept`/`peerhost`/`sockport`.
- **MIME::Base64:** `encode_base64`/`decode_base64` (+ url variants).
- **Digest::MD5/SHA:** functional `md5_hex`/`sha256_hex`/… and OO
  `new`/`add`/`hexdigest` via OpenSSL EVP. Digest XS_PTR values are
  refcounted through `perl_clone`/`perl_assign`/`perl_free`.

Tests: `tests/findbin_{smoke,deep}.pl`, `tests/symbol_{smoke,deep}.pl`,
`tests/ipc_open_{smoke,deep}.pl`, `tests/io_handle_{smoke,deep}.pl`,
`tests/socket_native_{smoke,deep}.pl`, `tests/io_socket_{smoke,deep}.pl`,
`tests/mime_base64_{smoke,deep}.pl`, `tests/digest_native_{smoke,deep}.pl`.

### Native stdlib waves 4–5 (2026-09-23)

- **Getopt::Std:** `getopts`/`getopt` cluster flags into a hash or `$opt_*` globs; mutates `@ARGV`.
- **Text::ParseWords:** `shellwords`/`quotewords`/`parse_line` (quoted fields, keep-quotes).
- **File::Compare:** `compare` (0 same, 1 different, -1 missing).
- **File::stat:** overrides `stat`/`lstat` after `use File::stat` to return a blessed object (`->size`/`->mode`/…).
- **English:** `$PID`/`$OS_ERROR`/`$OSNAME`/… aliases gated on `use English`.
- **if:** `use if COND, MODULE, ARGS` (compile-time; `if` is `TK::KW_IF`; quoted module names strip the lexer `\x01` prefix). Conditions: D299i, `docs/use_if.md`.
- **experimental:** `use experimental 'signatures'` enables the same signature parser as `use feature`.
- **HTTP::Tiny:** `new`/`get`/`request` HTTP/1.0, no TLS (`can_ssl` is false). Response hash: status/reason/success/content/headers/url. 599 on connect failure.
- **version:** `version->parse`/`qv`, `numify`/`normal`, `""` and `<=>` overloads.
- **autodie:** `open`/`unlink`/`mkdir`/`chdir` croak via `perl_die_croak` when the pragma is on.
- **PerlIO::scalar:** `use PerlIO::scalar` is a no-op pragma; in-memory `open $fh, '<', \$s` already existed.

Tests: `tests/getopt_std_{smoke,deep}.pl`, `tests/parsewords_{smoke,deep}.pl`,
`tests/file_compare_{smoke,deep}.pl`, `tests/file_stat_{smoke,deep}.pl`,
`tests/english_{smoke,deep}.pl`, `tests/if_pragma_{smoke,deep}.pl`,
`tests/experimental_{smoke,deep}.pl`, `tests/http_tiny_{smoke,deep}.pl`,
`tests/version_mod_{smoke,deep}.pl`, `tests/autodie_{smoke,deep}.pl`,
`tests/perlio_scalar_mod_{smoke,deep}.pl`.

### CGI, Term::ReadLine, and missing `use` names (2026-09-23)

- **Term::ReadLine:** Stub backend (`ReadLine`/`readline`/`addhistory`/`IN`/`OUT`). Prompt on stderr; non-tty `readline` is undef.
- **CGI:** `new($qs)`, `param`/`multi_param`, `header`, `query_string`, `escape`/`unescape`, `cookie`, `h1`/`p`/other tags. Default charset `ISO-8859-1`. Functional `CGI::param` after `new`.
- **MIME::QuotedPrint:** `encode_qp`/`decode_qp` with 76-column soft breaks.
- **Digest:** `Digest->new("MD5"|"SHA-256")` front-end to the existing EVP objects.
- **Text::Tabs:** `expand`/`unexpand`, `$Text::Tabs::tabstop` (default 8).
- **FileHandle / IO::Seekable / IO::Pipe / IO::Select / IO::Socket::UNIX / SelectSaver:** `use` names plus SEEK_* ; SelectSaver DESTROY goes through `perl_dispatch_method` when no LLVM sub exists.
- **Fatal:** same switch as `autodie`.
- **`use open qw(:std :utf8)`:** marks STDIN/STDOUT/STDERR UTF-8.

Also: class-method `FileHandle->isa("IO::Handle")` now walks `@ISA` (STRING invocant).

Tests: `tests/term_readline_{smoke,deep}.pl`, `tests/cgi_{smoke,deep}.pl`,
`tests/quotedprint_{smoke,deep}.pl`, `tests/text_tabs_{smoke,deep}.pl`,
 `tests/digest_front_{smoke,deep}.pl`, `tests/io_select_{smoke,deep}.pl`,
 `tests/use_aliases_{smoke,deep}.pl`, `tests/open_pragma_{smoke,deep}.pl`.

 ### D145 — list-producing expressions as `print`/`say` arguments collapsed to their element count — **FIXED 2026-09-28**

 A list-producing expression used as a `print`/`say` argument was routed
 through the *scalar* path and printed its **element count** instead of its
 elements — a silent-wrong-data bug in a very common Perl idiom:

 ```perl
 my @a = (3, 1, 2);
 print map  {$_ * 10} (1, 2, 3);   # perl:  102030   perlc(was): 3
 print grep {$_ > 1} (1..5);       # perl:  2345     perlc(was): 4
 print sort @a;                    # perl:  123      perlc(was): ""
 print 1..3;                       # perl:  123      perlc(was): 3
 print @a;                         # perl:  312      (already correct — @arr was special)
 ```

 **Root cause.** `emitExpr` for `NK::MapFunc`/`NK::GrepFunc` returns
 `perl_array_len(av)` in scalar context (the element count, per real Perl's
 own `scalar(map ...)` semantics) — that is *correct* for scalar context but
 *wrong* when the value is then fed as a single, list-expanding argument to
 `print`/`say`. The `print`/`say` argument-collection branch and
 `SprintfFunc` each held an `isExplicitArray` gate that only recognised
 `NK::ArrayVar`/`NK::DerefArray`/`ArraySlice`/`HashSlice`/
 `PostfixDeref(all_array)` — `map`/`grep`/`sort`/`keys`/`values`/`Range`/
 bare `%hash` did **not** match, so they fell through to the scalar path and
 collapsed to their count (or to `undef` for `sort @a`). In real Perl, the
 whole argument list is evaluated in list context before printing, and any
 list-shaped argument has to expand to its elements.

 **Fix.** A new `CodeGen::isExplicitListKind(const Node&)` helper
 (declaration in `src/codegen.h`, definition alongside
 `isCallLikeForContext`) enumerates exactly the node kinds that are
 unambiguously list-producing (i.e. whose list-context value
 `emitArrayPtr()` materialises as a `PerlArray*`): `MapFunc`, `GrepFunc`,
 `SortFunc`, `Range`, `KeysFunc`, `ValuesFunc`, `HashVar` — plus the
 already-recognised array forms (`ArrayVar`/`DerefArray`/`ArraySlice`/
 `HashSlice`/`PostfixDeref(all_array)`) so the three call-sites that used to
 have an inline per-branch check now share one definition. `ReverseFunc`
 was initially excluded (**wrong — see D148**, which added it) because it is context-dependent in real Perl —
 `reverse "abc"` reverses the string's characters (a scalar), `reverse @a`
 reverses element order (a list) — so `emitExpr`'s existing runtime dispatch
 on operand type is still the correct path for it, and routing it through
 `emitArrayPtr` would change `print reverse "abc"` from `"abc"` to a 1-element
 array printout. The three `print`/`say` arg-collection sites (fh multi-arg,
 stdout single-arg, stdout multi-arg) and `SprintfFunc` now use
 `isExplicitListKind(*arg)` in place of their local, narrower `ak == NK::...`
 checks.

 **Tests.** `tests/print_list_prod_{smoke,deep}.pl` — both verified
 byte-for-byte against real Perl 5.42 and passing through the full harness
 along with every pre-existing test (no regressions).

 **Adjacent items found while verifying (neither is part of this fix; #1 is
 a pre-existing defect present on the previous binary and unaffected by this
 change, #2 is a real-Perl semantic that constrained the test shapes):**

 1. `print $fh map {…} (1,2,3);` (a list-producing expression as the **single**
    argument to a **filehandle** `print`) leaks a typeglob string — it gets
    parsed/associated into something the codegen then prints as
    `GLOB(0x…)`. Reproduces on the pre-fix binary identically (arguably
    worse there), independent of the stdout path this fix corrects.
 2. Greedy `map`/`grep` absorbing a *trailing* argument into their input
    list — e.g. real Perl's `print "x", map {$_+1} (1,2), "y"` yields `x231`
    (`"y"` becomes a third input element and stringifies to `"1"`), because
    `map BLOCK LIST` takes *all* remaining arguments as its list. This is
    real-Perl semantics, not a perlc bug — and it means the greedy forms can
    only be tested with **no trailing scalar** (the list operator must be the
    final argument). The tests therefore use `map`/`grep` only as the last
    argument; the non-greedy forms (`sort`, `keys`, `values`, `@arr`,
    `1..N`) are safe with a trailing label and are tested that way.

 ## Source layout

| File | Role |
|------|------|
| `src/lexer.cpp` | Tokenizer |
| `src/parser.cpp` | Recursive descent |
| `src/codegen.cpp` | AST → LLVM IR |
| `src/runtime.c` | PerlValue + builtins |
| `src/native_stdlib.c` | FindBin/Symbol/IPC/IO/Socket/MIME/Digest |
| `src/mini-gmp.c` | Math::BigInt |
| `src/main.cpp` | Driver |
