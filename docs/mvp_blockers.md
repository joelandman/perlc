# MVP Blockers

Authoritative list of the remaining MVP blockers, as tracked by the user.
This is the working list to complete before perlc can claim MVP. Kept here
(only here) so it survives a session reset — do not also duplicate it
elsewhere; cross-reference this file.

_Source: captured 2026-11-15. Re-verified against the live tree at the
bottom of this file._

**Decision (2026-11-30, final): #1 and #6 are closed as "by design".**
A dynamic `do FILE`, `eval EXPR`, or runtime `require` launches
`perlc --do-lib`/`--eval-lib` and `clang-22` through `/bin/sh`, then
`dlopen`s the result. That is the final word; do not reopen it. Constant
evals and constant eval'd subs already compile in-process (a.1/a.2
below). A binary that reaches a dynamic `do`/`eval` needs perlc,
clang-22, `/bin/sh`, and a writable `/tmp` on the target. The table rows
and the option analysis below are kept as the history of that decision.

| # | Blocker | Category | Impact | Severity | Evidence | Recommended |
|---|---------|----------|--------|----------|----------|-------------|
| 1 | Generated binary is not self-contained (**closed: by design, 2026-11-30**) | Portability | A perlc binary re-invokes the compiler at runtime for `do FILE`, string `eval EXPR`, and dynamic XS: it bakes `PERLC_SELF_PATH` into the linked binary (`main.cpp:1769`) and calls `system("$PERLC --do-lib …")` then `dlopen`s (`runtime.c:909`). Requires perlc + clang-22 + `/bin/sh` + writable `/tmp` on the target. | Critical | Central to "stand alone MVP" — the output is not a standalone native binary. | Decide scope. **Recommended (a): restrict runtime do/eval to compile-time-only** (error if not statically resolvable) — the only low-risk way to ship a self-contained binary (see #1/#6 decision note). (b) bundle a static eval path (embeds a compiler; biggest lift). (c) document "needs toolchain at runtime" + content-addressed `.so` cache — stopgap. Until decided, any do/eval script is not deployable. |
| 2 | Correctness-gate failures (**closed 2026-12-04**) | Defect | `make test-all` is 963/963 and `make test-opt2` 963/963 (2026-12-06), the mandatory pre-commit gate. | — | TESTS.md scoreboard. | Keep green. |
| 3 | Module availability for offline/standalone use | Ecosystem | **Resolved (2026-11-16).** 0/31 real scripts fail on missing modules now — the high-frequency core modules are natively implemented and functional at runtime (see writeup below). Standalone MVP no longer needs host Pod::/Archive::/Encode:: modules present. | High | `tests/realworld/` live survey (compile-only) + dedicated runtime tests (`d227`/`d247`/`d257`/`d258`/`d260`/`d251`). | Native path adds opt-in override via `PERLC_NATIVE_OVERRIDE=0` — a user `.pm` in @INC then beats the built-in stub for `require` (see `docs/do-eval-options.md`). `make test-realworld` (2026-12-05): 28/31 compile, 0 parse errors, 0 missing modules; the other 3 are files not installed on this host. |
| 4 | Exporter / `import()` full semantics (**closed 2026-12-05, D299i**) | Verified | `%EXPORT_TAGS` / `:tag` / `:all` / `:OK`, default `@EXPORT`, `no Module`, caller-namespace imports (also a second package's `use` of a loaded module), unparenthesised import lists, and `use if` / `no if` with conditions evaluated at compile time (perl's BEGIN timing; `docs/use_if.md`). | — | `tests/use_if_{smoke,deep}.pl`, `tests/use_if_warn.sh`, the Exporter fixtures in `tests/lib/E/`. | Done. Remaining divergences are documented in `docs/use_if.md` (build-machine `$ENV`/file tests; empty-list conditions). |
| 5 | `format`/`write` runtime fidelity (**closed 2026-12-04, D299h**) | Verified | Rewritten and checked byte-for-byte against perl: 28 programs from perlform and web tutorials (fields, numeric rules, `~`/`~~`, `...`, pages, `$~ $^ $% $= $- $^L $^A`, handles, packages) plus `/usr/bin/ucfq`'s report. | — | `tests/format_write_{smoke,deep}.pl`. | Done. |
| 6 | Runtime do/eval compiler-spawn cost (**closed: by design, 2026-11-30**) | Perf/Portability | Even once #1 is scoped, every runtime `do`/`eval` currently launches a full perlc+clang compile (seconds each) into `/tmp`. | Med | `runtime.c` `perl_do_file`/`perl_eval_string` use `system()`. | Compile-time resolution / static lib (option (a) above). A content-addressed `.so` cache reduces cold start but still needs the toolchain — keep as a documented stopgap, not the MVP answer. |
| 7 | Full XS/XSUB (SV\* ABI) loading | Non-goal/limitation | DynaLoader-compatible FFI works for perlc's own `.so` and hand-built C libs; genuine perlguts XSUB `.so`s cannot load. Explicit non-goal. | Low | `docs/xs_ffi_design.md`. | Leave as documented non-goal for MVP (sysadmin/CLI scope). |
| 8 | Auto-parallel `map`/`foreach` | **Landed** (perf) | Closed-body Stage 45/46 (`autopar`, `mappar`, `sortpar`, `outerpar`) landed 2026-11-06…11-22. | Low (perf) | `docs/opt_strat.md`. | Done; arbitrary blocks stay sequential by design. |
| 9 | DBI beyond SQLite | Scope | Only the SQLite subset is implemented; non-SQLite drivers out of scope. | Low | README. | Keep SQLite-only for MVP. |
| 10 | valgrind SIGILL on perlc binaries | Env issue | `make test-valgrind` can't run on this host (SIGILL, environmental, noted as D151). | Non-blocker | README/TESTS.md notes. | Track as host-specific, not a code defect. |
| 11 | Real scripts run wrong (**open, found 2026-12-05**) | Defect | Compiling is not running: the 2026-12-05 runtime survey (`tests/realworld/survey/`) ran 80 invocations of 60 host Perl tools under perl and as perlc binaries. 20 match byte for byte, 38 differ, 21 fail to compile (perl compiles all but one). See "#11" below. | Critical | `tests/realworld/survey/survey.sh` | Work the categories below, largest blast radius first: native module gaps, the two crashes, the `DEBUG` constant warning, then the parse errors. |

## Gate (2026-12-05)

`make test-all` = **963 PASS / 0 FAIL** (2026-12-06), then `D271_OK`,
`D276_OK`, `D259_OK`, `USE_IF_WARN_OK`. #1/#6 closed by design (see the
decision at the top). #2 and #5 closed (D299h). #4 closed (D299i: `use if`
conditions, see `docs/use_if.md`). #8 landed. #7, #9, #10 are documented
scope limits. #11 (real scripts run wrong, found by the 2026-12-05
runtime survey) is open.

## #11 Real scripts run wrong — runtime survey (open, 2026-12-05)

`make test-realworld` only compiles. `tests/realworld/survey/survey.sh`
runs each case under perl and as a perlc binary with the same args, stdin
and fixtures (each in its own temp dir, `PERL5LIB=/usr/share/perl5`,
`LC_ALL=C.UTF-8 TZ=UTC`) and compares stdout+stderr and the exit code.
It is a survey, not a gate.

First run, 2026-12-05 (HEAD `5a8c946`): 80 cases over 60 scripts. 20
pass, 38 differ, 21 fail to compile, 1 script missing. Of the 21, perl
also fails `md5pass` (module not installed); perl compiles the other 20.

Passing: `shasum` (5 cases), `debconf-escape` (2), `piconv` ascii and
utf8→latin1, `ucfq`, `geteltorito`, `podebconf-report-po`, `update-rc.d`
and `deb-systemd-helper` usage paths, `ccc-analyzer --version`, `ts`,
`c_rehash -h`, `grog`, `splitdiff`.

**Progress (2026-12-05, D306-D310, TESTS.md):** 28 of 80 cases pass
(was 20). Fixed: both `free()` crashes (`return %h`, list calls inside
packages, list results pushed as one element), Pod::Simple's `DEBUG`
(BEGIN glob-installed subs), the `/x` comment and `"\("` escapes
(pod2text, pod2man, pod2html now match), Getopt::Long's qw spec lists,
`:config` import, optional values and duplicate warning (json_pp's
default and canonical runs match), `BEGIN { unshift @INC }`, and
`exec`/`system { PROG } LIST`. Also found: `Archive::Tar`, `App::Prove`,
`App::Cpan`, `CPAN::Version`, `ExtUtils::Packlist`, `ExtUtils::Installed`
and `Encode::Alias` are on the PRAGMAS skip list (main.cpp, since
e1ca2a5), so their real source never loads; category A for those
means removing them and compiling the real modules.

**A. Native modules missing subs and methods (most of the diffs).** The
module compiles as a native stub, then the call fails at run time:

| Missing | Hit by |
|---|---|
| `Archive::Tar->new`, `->iter` | ptar, ptargrep, ptardiff |
| `App::Prove->new` | prove |
| `ExtUtils::Installed->new` | instmodsh |
| `Pod::Checker` (`SUPER::new`) | podchecker |
| `Pod::Usage->import` | pod2usage |
| `Text::Diff->import` | ptardiff |
| `CPAN::Version->vlt`, `App::Cpan->run` | cpan |
| `Exporter::export_ok_tags` | streamzip |
| `POSIX::uname`, `POSIX::getcwd` | linux-version, helpztags |
| `Config::local_patches` | perlbug, perlthanks |
| `Encode::Alias::define_alias` | mimetype |
| `Dpkg::Gettext::dgettext` | dpkg-architecture |
| Encode's encoding list (`piconv -l` prints 10 names) | piconv |
| `JSON::PP` error text, `-t dumper` keeps UTF-8 bytes and drops the boolean blessing | json_pp |
| Getopt::Long's `Duplicate specification "V" for option "v"` warning | json_pp |
| enc2xs `-h` (Getopt::Std `Unknown option` path) | enc2xs |

**B. Crashes.** `free(): invalid pointer` (abort) in `corelist strict`
(after a spurious `Odd number of elements in hash assignment` at
`Module/CoreList/Utils.pm` line 2285) and in `pod2html`.

**C. Wrong behaviour in compiled code.**
- Pod::Simple: `DEBUG > 4` with `DEBUG` a constant sub defined in a
  `BEGIN` block warns `Argument "DEBUG" isn't numeric` (bareword taken
  as a string). Every pod2text/pod2man/pod2html case prints it.
- splain: `die` inside a multi-line `or die "..."` reports line 232;
  perl says 231. The perldiag reader prints `Unknown escape: E<gt>` and
  dumps the pod raw.
- pl2pm writes no `.pm` and misses perl's `$1` uninitialized warning.
- ptar: `BEGIN { pop @INC if $INC[-1] eq '.' }` warns uninitialized.
- sha3sum fails on a plain file (`$errmsg` uninitialized, exit 1).
- zipdetails: `No Central Directory records found` on a valid zip
  (binary seek/read).

**D. Parse errors on code perl compiles** (script, then module):
- `$::{"compare_$op"}` stash lookup (combine).
- `local $"=","` (dshbak).
- `grep { length && $_ ne '.' }`, `length` with no argument before `&&`
  (perlivp).
- `[ '1', '', ,'', ... ]`, an empty list element (inxi). ms_print line
  428 and h2xs line 2208 need a look.
- `exec({ $prog[0] } @prog)` (Dpkg/IPC.pm, so all of dpkg-*).
- `defined *{$fh}{SCALAR}` (File/Rename.pm).
- `*$$rval{$k}` (Data/Dump.pm, json_xs).
- `pack "C*" => ...`, a fat comma after a builtin name
  (Archive/Zip/Member.pm), and `} => __PACKAGE__` (Encode/Unicode.pm).
- `walksymtable(\%$fullname, ...)` (B.pm, libnetcfg).
- `delete $^H{regcomp}` (re.pm), and `use re 'eval'` rejected as "not
  exported" (xsubpp).
- `Win32_MODE` "not exported by IPC::Run" (chronic).

**E. `BEGIN { unshift @INC, DIR }` is not seen at compile time.**
aclocal, automake, autoscan, ifnames and texi2any put their own library
directory on `@INC` that way; perlc's module search does not, so
`Can't locate Automake/Config.pm`.

## Resolution and next set (2026-11-16, HEAD `45c3dca`)

Re-verified 2026-11-16: `make test-all` = **755 PASS / 0 FAIL** (755
compared) vs real perl — the mandatory pre-commit gate is green. This
supersedes the earlier a2985bb stamp in the Verification section below.

- **#2 — correctness gate.** Resolved. Was 605/609; now fully green
  (`any`/`can_ssl` fixed, `term_readline` aligned to Stub).
- **#4 Exporter / `import()` — full lifecycle now closed.** Audit + fixes,
  every change byte-for-byte verified against real perl, with regression
  fixtures in `tests/` / `tests/lib/E/`. See the #4 writeup in this section
  below. Gaps (`no Module` un-import, conditional `use if` import lists,
  caller-namespace injection) are all done.
- **#1 / #6 — runtime do/eval spawns (not closed; scope decision pending).**
  `(a.1)` reclaim (commit `75a0fe9`) cut runtime spawns **19 → 16** (constant
  eval'd-sub strings compile in-process). `do FILE`, dynamic `eval EXPR`, and
  dynamic XS still spawn perlc+clang at runtime → binary not self-contained.
  **Recommended: option (a) compile-time-only for MVP** (see the #1/#6
  decision note below). (b) keeps runtime eval but is the biggest lift;
  (c) documents the toolchain dependency and caches the built `.so` — a
  stopgap only if runtime eval must be preserved.
- **#3 — module availability. Resolved (2026-11-16).** All high-frequency
  core modules are now natively implemented and verified functional at
  runtime (no host Pod::/Archive::/Encode:: needed). The 2026-11-15
  "10/30 fail on missing modules" is closed: the live survey is now
  **0/31 missing** (27/31 compile; the 4 that don't compile fail on
  *parser-exporter fidelity* in a few complex host modules — see below).
  The exporter fixes this session (`Fcntl qw(:mode)`, plus acceptance of
  runtime-invisible tags like IO::Compress `:Status`/`:Parse`) land under
  #4's surface but directly enabled #3's remaining scripts.

### Prioritized next set (by severity × blast radius × can-start-now)
1. **#3 remaining — parser/exporter fidelity in a few complex host
   modules** *(High → Med)*. Module *availability* is resolved (see writeup);
   the 4 realworld failures that remain are now all **parser** errors inside
   deep host modules, not missing modules:
   - `Module/CoreList.pm` line 82 (`expected ) but got '$'`) — `perlbug`,
     `perlthanks`.
   - `Compress/Raw/Bzip2.pm` line 53 (`unexpected token '}'`) — the
     `*{$AUTOLOAD} = sub { $val };` computed-typeglob RHS (known D192 model;
     this exact statement form isn't handled). `streamzip`.
   - `encoding.pm` line 48 (`unexpected token '&'`). `zipdetails`.
   These are a separate surface from #3's availability and #4's exporter tags;
   worth fixing only if low-risk, since each pulls in a sibling module.
2. **#1 / #6 runtime do/eval + spawn cost** *(Critical / Med)* — after (a.1),
   `do FILE`, dynamic `eval EXPR`, and dynamic XS still spawn. Needs the scope
   call: (a) compile-time-only, (b) bundle a static eval path, or (c) document
   "needs toolchain" + a content-addressed `.so` cache.
3. **#4 Exporter / `import()` lifecycle** *(High — largely resolved)* — after
    the `:DEFAULT` + builtin-arity fixes, the remaining `import()` lifecycle
    (`no Module` un-import, conditional `use if`/`use unless` import lists,
    caller-namespace injection) is **now closed** (see writeups below). The
    "arbitrary pure-Perl modules just work" ceiling is largely crossed;
    remaining realworld failures are parser-fidelity on deep host modules
    (see #3), not the import() surface. Pairs with #3 (most modules
    `use Exporter`).
4. **#5 `format`/`write` runtime fidelity** *(Med)* — compiles but corpus is
   compile-only; needs byte-for-byte vs perl to rule out an empty-runtime
   compile-only win.

Non-blockers: #7 (XSUB non-goal), #8 (perf, deferred), #9 (SQLite-only),
#10 (host env).

## #4 Exporter / import() — first two gaps closed (2026-11-16, HEAD `45c3dca`)
Audit of `import()` in `src/main.cpp` (`inlineModules`, the `:tag`
expansion block and `seedProto`). Two concrete defects found and fixed;
both verified byte-for-byte against real perl and covered by new
regression fixtures in `tests/` / `tests/lib/`:

1. **`:DEFAULT` treated as a literal tag.** `use Foo qw(:DEFAULT)` threw
   "not defined in %EXPORT_TAGS". Real Exporter's `:DEFAULT` is a special
   keyword (exact uppercase) that always expands to `@EXPORT`, regardless
   of whether the module declares its own `:DEFAULT` tag. Fixed by
   expanding `:DEFAULT` to `@EXPORT` before the generic tag lookup
   (`src/main.cpp` `inlineModules`, right before the `TAG:` lookup).
   Lowercase `:default` is NOT special in real perl either (literal lookup
   that dies when absent) — perlc matches. Fixtures:
   `tests/lib/E/DefaultTag.pm`, `tests/exporter_default_tag_{smoke,deep}.pl`.
2. **Imported sub sharing a builtin name got the builtin arity.** perlc
   emulates subs like `List::MoreUtils::one` / `Try::Tiny::try` as builtins
   and seeded their arity prototype ("&@", a required list arg) onto ANY
   imported sub with that short name — so `use Foo qw(one)` died "Not
   enough arguments for Foo::one" even when the user sub took zero args.
   Real Perl aliases the user's own sub into the caller, shadowing the
   builtin. Fixed by gating the builtin prototype on the imported sub's
   qualified name actually living in the native module's namespace
   (`Try::Tiny::` for try/catch/finally, else `List::MoreUtils::`)
   (`src/main.cpp` `seedProto`). Fixtures:
   `tests/lib/E/NamedOne.pm`, `tests/import_named_{smoke,deep}.pl`.

`make test-all` green at **757 PASS / 0 FAIL** (was 751; +4 new tests),
including `list_moreutils_*` (builtin arity preserved). `#4` is now a
narrower, well-understood surface: the remaining `import()` lifecycle items
(`no Module` un-import, caller-namespace injection) are now closed — see
the conditional-use and `no Module` writeups below.

### Conditional `use if` / `use unless` fixed (2026-11-17)

`use if COND, Module` / `use unless COND, Module` are compile-time
conditional imports. Verified byte-for-byte against real perl: `use if`
imports when `COND` is true, `use unless` imports when `COND` is false
(the `if`/`unless` pragmas' `work()` differs only in `return unless shift`
vs `return if shift`).

The defect: the conditional handler only recognized `"if"` (no `unless`),
and, more importantly, it resolved the module name by a backwards scan that
compared the raw token text to `modName`. A **quoted** module name — the
normal form, since a `::`-bareword is illegal under `strict subs` — is a
`TK::STRING` whose text keeps the lexer's leading `\x01` interpolating
marker (and for `q{}`/`qq{}` its surrounding quotes). The scan therefore
never matched, `mnIdx` collapsed to 0, `explicitImports` became garbage,
and the module's default `@EXPORT` was silently skipped → the bareword
resolved to `UNDEF`.

Fix (`src/main.cpp` `inlineModules`):
- Route both `KW_IF` and `KW_UNLESS` into the handler (the use-gate at
  ~line 672 and the `isUnless` branch at ~line 718).
- Strip the `\x01` prefix and any surrounding `'`/`"` quotes from the
  resolved module name.
- De-prefix / de-quote the module-name token *before* the import-list
  walk-back compares it to `modName` (the STRING-vs-IDENT mismatch is the
  root cause), and in `extractQw` so a quoted name used as an explicit
  import-list item is also de-quoted.

(Superseded 2026-12-05 by D299i: conditions are evaluated at compile time
by `UseIfFolder`; see `docs/use_if.md`.) Condition was then constant-folded
from literal INT/FLOAT/STRING tokens; a
runtime expression condition (`$^O eq 'linux'`, `do {...}`) is left for the
general `use` handler as before. Fixtures: `tests/lib/E/IfFlag.pm`,
`tests/lib/E/UnlessFlag.pm`, `tests/use_if_cond_smoke.pl` (imports),
`tests/use_if_noop_smoke.pl` (no-op). `make test-all` now **759 PASS / 0
FAIL** (+2 over the previous run).

### `no Module` un-import fixed (2026-11-17)

`no MODULE qw(name ...)` reverses a prior `use`, removing the imported names
from the caller's namespace for the rest of the enclosing block. Verified
byte-for-byte against real perl: a name imported by `use MODULE`, then
un-imported by `no MODULE qw(name)`, resolves unqualified **before** the
`no` and **not** after (the symbol is gone).

Implementation, modelled entirely at **parse time** — perlc never executes a
module's `unimport`:

- The parser walks statements in source order and consults `resolveImport()`
  eagerly while building each node. `import()` is a package-scoped compile-time
  map (`importMap_`, keyed by caller package). So `unimport()` just **erases**
  each `qw` name from the current package's bucket. A name parsed after the
  `no` no longer resolves unqualified (matching Perl's "symbol removed"),
  while earlier calls keep resolving. Bare `no MODULE` (no list) erases
  nothing.
- `src/parser.h` `unimportName(name)` (next to `resolveImport()`): erases the
  name from `importMap_[currentPackage_]` (a no-op if the bucket/entry is
  absent — matching Perl's default-Exporter `unimport`, which warns rather
  than removes).
- `src/parser.cpp` `parseUseNoStmt()`: `no` is now handled as `no MODULE [LIST]`
  — consume the module (or pragma) name, and if a `qw(...)` list follows,
  split it and `unimportName` each word. `no strict`/`no warnings`/`no utf8`
  keep their existing handling; this branch is `no` of anything else.
- The canonical Perl idiom `delete ${"$pkg\::"}{$n}` in a module's
  `unimport` (the only form that actually removes the symbol in perl) needed
  parser support. Added a `delete ${EXPR}{KEY}` branch in
  `src/parser.cpp` (after `consume(TK::SCALAR, "$")`): `EXPR` becomes a
  `SymbolicDeref`, `KEY` the subscript, the node is `NK::DeleteFunc` with
  `sval="glob_del"`. `src/codegen.cpp` stubs it (`return perlUndef()`) since
  the delete is never in perlc's executed path.

**Fidelity note:** perl's default Exporter `unimport` is a **no-op that
warns** ("Attempt to call missing unimport method") — it does not remove the
symbol. Only a *custom* `unimport` removes it, and the canonical symbol-table
`delete` is the only reliably-removing shape perlc can match in output. So the
regression fixtures use a custom-unimport module (`tests/lib/E/NixFoo.pm`,
whose `unimport` uses `delete ${"$pkg\::"}{$n}`), not the default-Exporter
warning form (which perlc can't reproduce in the binary). Fixtures:
`tests/lib/E/NixFoo.pm`, `tests/caller_ns_unimport.pl` (top-level),
`tests/caller_ns_unimport_nested.pl` (inside `package Sub`).
`make test-all` now **763 PASS / 0 FAIL** (+4 over the conditional-use run).

### Prioritized next set for #4
- Conditional `use if COND, Module qw(...)` / `use unless`: **import-list
  resolution behind a literal INT/FLOAT/STRING condition is done** — quoted
  and unquoted module names resolve and honor the condition. Expression
  conditions (`$^O eq 'linux'`, `do {...}`): closed 2026-12-05 (D299i,
  `docs/use_if.md`).
- Caller-namespace injection: done. Imported names land in the *caller's*
  package (package-scoped `importMap_`); `no MODULE` un-imports from that same
  package bucket. Verified by `tests/caller_ns_unimport_nested.pl`.

## #3 Module availability — resolved (2026-11-16, HEAD `45c3dca`)

The blocker's core problem — scripts failing *only* because a needed module
isn't present — is **closed**. `tests/realworld/` (compile-only survey of
real host scripts) went from the 2026-11-15 stamp of **10/30 missing** to
**0/31 missing**. All the previously-failing modules now compile, and the
high-frequency core ones run correctly at runtime:

- **Native implementation of the high-frequency core.** The modules that
  real scripts import most are natively handled (in `src/runtime.c` /
  `native_stdlib.c`), so a standalone perlc binary needs no host Pod::,
  Archive::, or Encode:: trees. Verified byte-for-byte vs real perl by the
  dedicated runtime tests: `d227` (Pod::Simple), `d247`/`d257`/`d258`
  (Pod::Text — parsing + string + format variants), `d260` (Encode::Alias /
  `piconv`), `d251` (`require`/`-I`). All pass.
- **Exporter fixes (this session, also enable #3's remaining scripts).**
  `tests/realworld/` had a `streamzip` exporter failure plus, per the
  2026-11-15 inventory, host modules importing `use IO::Compress::Base::Common
  qw(:Status :Parse)` and `use Fcntl qw(:mode)`. Both were tag-expansion
  failures, fixed in `src/main.cpp` `inlineModules`:
  - `Fcntl qw(:mode)` — the native Fcntl tag table
    (`src/main.cpp` `nativeTags`) was missing the S_IS*/stat-test macros.
    Added the full `:mode` set; regenerated `src/native_constants.h` via
    `tools/gen_native_constants.pl` (extended its Fcntl list with the
    `:mode` names so the committed header stays host-accurate). All resolve
    as native constants now.
  - Runtime-invisible tags (`IO::Compress::Base::Common` `:Parse` is bound
    via `$EXPORT_TAGS{Parse} = …` *after* `%EXPORT_TAGS`; `:Status` appears
    on the module's *second* `use`, hitting the already-loaded path) — the
    re-`use` path (`inlineModules`, already-loaded branch) and the first-load
    tag branch now **accept** a tag the static scan can't resolve rather than
    throwing "not defined in %EXPORT_TAGS". The module's own tag-building is
    authoritative; only a bogus *literal bareword* import is rejected
    (matching real Exporter). No test depends on the bogus-tag error.
- **Superseded 2026-12-05:** all 28 scripts present on the host compile
  (the 3 others are not installed). The 2026-11-16 note follows.
- **Why "missing" is now 0 but realworld isn't 31/31.** The 4 remaining
  failures (`perlbug`/`perlthanks`/`CoreList.pm`, `streamzip`/`Bzip2.pm`,
  `zipdetails`/`encoding.pm`) are **parser** errors on advanced Perl inside
  those deep host modules (see next set), not missing modules. #3's
  availability goal is met; standalone MVP needs these host modules present.

### Remaining realworld failures, 2026-11-16 (all fixed since; history)
| Script | Error | Root cause |
|--------|-------|------------|
| `perlbug`, `perlthanks` | `Module/CoreList.pm:82 expected ) but got '$'` | host-module parse |
| `streamzip` | `Compress/Raw/Bzip2.pm:53 unexpected token '}'` | `*{$AUTOLOAD} = sub {$val}` computed-typeglob RHS (D192 model present, this form not emitted) |
| `zipdetails` | `encoding.pm:48 unexpected token '&'` | host-module parse |

## #1/#6 — do/eval scope decision (history; closed by design 2026-11-30)

**Status: closed by design (2026-11-30).** Option (c) without the cache
was chosen: runtime `do`/`eval` keeps spawning perlc + clang-22 (see the
decision at the top of this file). The analysis below is the record of how
that was decided; its recommendation of (a) was not adopted.

_As written 2026-11-16:_ not resolved by the #3 work this session.
`perl_do_file()` and `perl_eval_string()` (`src/runtime.c:1347`, `:1692`) still
`system()` a perlc `--do-lib`/`--eval-lib` compile at runtime and `dlopen` the
`.so`, so a *dynamic* `do`/`eval` is not self-contained (needs perlc + clang +
`/bin/sh`). Two slices of (a) are now in, both verified by
`make test-all` (757 PASS / 0 FAIL):

- `(a.1)` (commit `75a0fe9`) — constant eval'd-**sub** strings compile
  in-process (`19 → 16` runtime spawns).
- `(a.2)` slice 1 — **constant arithmetic / list / multi-statement /
  conditional / literal / constant-qr string evals** already compile
  in-process as an `EvalBlock` (no `perl_eval_string`, no spawn, no `/tmp`);
  covered by `tests/eval_inline_nospawn.sh` (a *structural* regression check:
  the harness's output compare can't catch a constant eval falling back to a
  runtime spawn).

**The decision to make:** keep runtime `do`/`eval`, or resolve it at compile
time (error if not statically resolvable)? **Recommended: (a)
compile-time-only for MVP.**

| Option | Self-contained? | Keeps runtime do/eval? | Effort |
|--------|-----------------|------------------------|--------|
| (a) compile-time-only | Yes | No (statically resolvable only) | Low |
| (b) static eval path (embed compiler) | Yes | Yes | High / uncertain |
| (c) keep + content-addressed `.so` cache | No (still needs toolchain) | Yes | Low–med |

Why **(a)**: **#1 is Critical and "central to the standalone MVP."** Only
(a)/(b) yield a self-contained binary; (c) only reduces the spawn cost and
still needs the toolchain, so (c) cannot close #1. (a) is low-risk and
consistent with (a.1); (b) embeds a compiler at runtime (biggest, most
uncertain lift) → defer as post-MVP. (c) is a stopgap only if runtime eval is
a hard requirement.

**Is `do`/`eval` worth preserving?** Mostly `do FILE` is a **benign inclusion
idiom** (like `require`/`#include` for config, helper, or library `.pl`
files) — a standard, common Perl pattern, not self-modifying code. The
genuinely "self-modifying" one is **string `eval`** (compile a string at
runtime: codegen, runtime-generated code). `eval { }` **block** form is the
idiomatic try/catch and is compile-time — already handled by perlc, not the
runtime-spawn path. So the runtime-spawn concern is the *dynamic* cases
(non-static `do` paths, runtime `eval` strings); (a) covers the common
(statically resolvable) part and errors cleanly on the rest.

## Verification (2026-11-15)

Re-checked against the live tree at HEAD `a2985bb`. The line numbers in the
table above (e.g. `main.cpp:1769`, `runtime.c:909`) predate later work;
current locations are noted so the blockers stay actionable.

- **#1 / #6 — runtime `do`/`eval` spawns the compiler.** Confirmed present.
  - `perl_do_file()` — `src/runtime.c:1347`.
  - Compile-and-`dlopen` path `perl_exec_compiled_file()` runs
    `system("${PERLC_SELF_PATH} --do-lib \"<file>\" -o <so>")` —
    `src/runtime.c:1374`.
  - String `eval` runs the equivalent `--eval-lib` compile —
    `src/runtime.c:1692`.
  - `--do-lib` / `--eval-lib` parsed in `src/main.cpp:1785-1786`;
    `PERLC_SELF_PATH` baked into the linked bitcode at `src/main.cpp:2029`.
  - Both paths require `perlc` + `clang-22` + `/bin/sh` + a writable `/tmp`
    on the target — the self-contained-binary blocker is real.
- **#2 — correctness gate.** `make test-all` is now **751 PASS / 0 FAIL**
  (751 compared) vs real perl — the mandatory pre-commit gate is green on
  HEAD `a2985bb`. The 4 that failed were exactly:
  `tests/term_readline_smoke.pl`, `tests/term_readline_deep.pl`,
  `tests/list_moreutils_deep.pl`, `tests/http_tiny_deep.pl`. Fixes:
  `any`/`all`/`none`/`notall`/`one` now return numeric `0`/`1`
  (`runtime.c` `perl_list_moreutils`, and codegen's `any`/`one` false
  initial value → `perlInt(0)`); `can_ssl` → `0` (perlc's HTTP::Tiny stub
  has no SSL); Term::ReadLine now reports `Stub`/`Term::ReadLine::Stub`
  with perl's exact xterm-family prompt ornament. All verified byte-for-byte.
- **File::Temp / TMPDIR artifact (does NOT affect the gate).** With
  `PERLC_BWRAP=0` (no bwrap /tmp isolation) the harness leaves `TMPDIR`
  pointing *outside* `/tmp` (line 337 of `tests/harness.sh`). Perl honors
  `TMPDIR`, so its no-arg `tempdir()`/`tmpnam()` return a path under
  `$HOME/.local/...` and fail the test's `/tmp/[A-Za-z0-9_]{10}` shape
  regex (`d2_ok=0`, `tmpnam_ok=0`) while perlc's `File::Temp` stub writes
  to `/tmp` directly (`=1`). This only shows up in `file_temp_smoke.pl`
  / `file_temp_deep.pl` when the gate is run without bwrap. The default
  (and documented) run redirects `TMPDIR=/tmp` inside the bwrap sandbox,
  so perl and perlc both emit `/tmp/...` and these pass. Run the gate with
  bwrap enabled (i.e. `make test-all` / `./tests/harness.sh`), not
  `PERLC_BWRAP=0`, or you'll see 2 spurious failures.
- **#3 — module availability.** Resolved — see the #3 writeup above: 0/31
  scripts missing now (was 10/30), high-frequency core modules native +
  runtime-verified (`d227`/`d247`/`d257`/`d258`/`d260`/`d251`). Live
  `tests/realworld/` survey remains the source of truth; the 4 remaining
  failures are parser-exporter fidelity, not availability.
- **#4** — `:DEFAULT` now expands to `@EXPORT` and same-named imported
  subs no longer inherit builtin arity (both fixed 2026-11-16; fixtures in
  `tests/` / `tests/lib/E/`). The full `import()` lifecycle is now closed —
  `no Module` un-import, conditional `use if`/`use unless` import lists, and
  caller-namespace injection all work (see writeups below).
- **#5** — closed 2026-12-04 (D299h): runtime byte-for-byte check against
  perl on 28 programs plus `/usr/bin/ucfq` (`tests/format_write_*`).
- **#7** — DynaLoader-compatible FFI present; genuine perlguts XSUB is a
  documented non-goal (`docs/xs_ffi_design.md`).

## Notes for whoever picks these up

- **Prefer pre-compilation, but a runtime toolchain is acceptable if
  documented.** (user, 2026-11-15) If #1/#6 fall back to runtime
  compilation at all, add a content-addressed cache for the built `.so`s
  (see the asset-cache discussion) so the cold start isn't a full
  perlc+clang compile every time.
- **New-session policy:** every session starts from a state verified
  in sync with the remote — see `CLAUDE.md` → "Agent workflow".
