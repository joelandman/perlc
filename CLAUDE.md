# perlc — Perl→LLVM Compiler

AOT compiler for a large Perl 5 subset. C++17 + LLVM 22 (`clang-22` /
`llvm-config-22`). Host Perl is 5.44. All operations lower to a C runtime
(`src/runtime.c`). **No JIT, no REPL.** String `eval EXPR` and
`eval { BLOCK }` both work (outer `my` is visible to eval STRING).

```
.pl → lexer → parser → AST (176 NK) → LLVM IR → clang-22 link → binary
                                           ↑
                                       runtime.c
```

## Open (2026-12-21)

**IMPORTANT deferred item — D349 (block-scope match-variable restore).** Real
perl saves/restores the match state (`$1`..`$n`, `$&`, `%+`, the pre/post
strings) at EVERY block-scope exit; perlc (D348) only at sub/eval boundaries,
so a match inside a block body LEAKS past it where perl restores the outer
state. Confirmed real against perl 5.44. Deferred 2026-12-28 by decision:
invasive (two code paths, ~10 emission sites, special If paths,
expression-context `last`/`next`/`redo`) AND a perf-design sub-problem
(per-block deep-clone `perl_match_save` would regress loops). Full research,
scope map, design sketch, perf mitigations, test plan, and EMBEDDED oracle
probes: `docs/d349_block_scope_match_design.md`; also the first row of
TESTS.md "Open". Pick it up from there.

`make test-all` is 963/963 (and `make test-opt2` 963/963), then `D271_OK`, `D276_OK`, `D259_OK`, and `USE_IF_WARN_OK`
(eval check `SLICE1_EVAL_INLINE_OK` first). The full list is TESTS.md,
"Open". Fixed 2026-12-21: `each %{...}` returned from a sub lost its
iterator to anonymous-hash pointer reuse (D311) — the `while (my @kv =
nx(\%m))` loop reported EMPTY after a prior scalar-context call on a
short-lived `{key}` literal whose address a later named hash reclaimed;
`perl_each_hash` (`src/runtime.c`) now keys the per-hash iterator table
by pointer **and** refcount. Fixed 2026-12-22: portable-toolchain rails —
`tools/envcheck.sh` + `make preflight` abort loudly (build first, before
compiling) if the oracle perl is below 5.44.0 or the clang/LLVM majors drift
from their pins; `$PERL` selects the oracle, LLVM `-I` is derived from
`llvm-config-22`, optional perl modules SKIP instead of FAIL, and
`docs/environment.md` documents the minimum viable environment. Also
confirmed `binary_trees.pl` used to flake under the parallel pool — NOT float
rounding (there are no floats in the check; the old note misdiagnosed the
mechanism). RESOLVED 2026-12-28: the gated `tests/binary_trees.pl` is now a
safe (locked) variant — it wraps the work-pair `shift @tasks, shift @tasks`
grab in `lock(@tasks)` and the `$checks[$depth] += $check` accumulate in
`lock(@checks)`, making both atomic and the output deterministic (byte-identical
perl vs perlc, standalone and under 24-way load). The original was racy by
design: a compound `+=` on `: shared` data is non-atomic in real perl too (a
tight-loop `$acc[0] += 1` micro-test: real perl loses ~2/3 of the updates,
perlc ~half), so its stable output was scheduling luck, not a perlc
threads::shared regression. The racy original is preserved in git history; the
full analysis, the safe/unsafe notes, and the still-deferred runtime atomic-RMW
proposal are in `docs/shared_rmw_atomicity_design.md`. Do not re-add the unsafe
version as a second `tests/*.pl` — the harness globs every `tests/*.pl`, so it
would be gated and re-flake.
 Closed 2026-11-30: scalar `tie` FETCH/STORE (D277), undeclared
package `@name`/`%name` (D278), the method-call argument leak (D279),
`return @arr` corrupting `@arr` plus the list-context temporaries leak
(D280), call context / sub lookup by name (D281), and a stale
`src/config_data.h` (regenerated on this host). Closed 2026-12-01: `-O2`
losing unboxed locals across a die out of `eval` (D282), and subs named
`m`/`s`/`y`/`q`/`tr`/`qq`/`qw`/`qr`/`qx`, `qq =>`/`qw =>` keys, `qq {..}`,
and `Class->can` (D283), tied arrays and hashes (D284), and `$#a = N`,
subs ending in `splice`/`each`, `scalar keys %$r`, `exists $_[0]->{k}`
(D285), and the memory leaks behind 30 MB-1.2 GB growth per 100k calls
(D286: freed strings leaked their buffer; lexical `my @a`/`my %h` are now
freed at scope exit; dozens of dropped temporaries), and its leftovers
(D287: frees on last/next/redo and die, closures capture only what they
use and free captured containers, bare blocks are run-once loops, `sort
keys` sorted twice), and D288 (refcounted lexical containers: `\@a`,
blessed `\@self`, string-eval closures no longer pin), and D289
(anonymous `sub {}` statements, eval-defined subs over lexicals, forward
declarations), and D290 (DESTROY at global destruction in perl's order,
`exit`/uncaught `die` unwind sub frames, `$|` autoflush, eval
redefinition latest-wins, eval-only closure names), and D291 (atomic
push/pop/shift/unshift/element store on `: shared` arrays), and
D292-D296 (`@_` aliases its arguments, `return @arr` leak, `foreach` over
a slice aliases, container pins scoped and `\@` prototypes pass refs,
`local` restored on last/next, named subs see their block's lexicals),
and D297 (`: shared` hashes and the remaining shared-array operations are
atomic), and D298 (eval-only closure names next to a capturing closure;
`f(eval ...)` result leak), and D299 (2026-12-03: die runs the eval-only
detach, shared-element RMW cannot touch a freed cell, `@_` forwarding /
`%h` / slice arguments and map/grep over slices alias, named subs nested
in a sub body see its lexicals (first instance), `do { return }` returns,
statement-temporary leaks in print/printf/split/substr/index/tr/match/
select, scope exit in reverse order, plus the bugs listed in TESTS.md
D299), and D299b (hash keys with and without the UTF-8 flag are one key
when perl's are; `use utf8` literals and barewords), and D299c (the
survey-only list: slice deletes, Getopt::Long Configure, undeclared
package scalars, Encode aliases), and D299d (run-time warnings under `use
warnings`), and D299e/D299f (more categories, FATAL, compile-time
`void`/`redefine`), and D299g (`$_` through called subs, user subs over
native names, the rest of List::Util), and D299h (format/write, rand,
string ranges, piped opens, Getopt::Long::Parser), and D299i (2026-12-05:
`use if` conditions evaluated at compile time, closing MVP blocker #4;
no MVP blocker is open), and D300-D304 (2026-12-05: `defined &` / `exists &`
for imported and native subs, `defined &{EXPR}` no longer calls,
`\&name->()`, file-scope `@_`, the regex cache key, `split /$pat/`
interpolation and its implicit LIMIT, `undef` in `my (...)`), and D301
(native functions as code values, `return NATIVE(...)` in list context),
and D305 (File::Basename suffixes as patterns). Still open:

- D361 + D362 + D363 FIXED 2026-12-30 (MVP #11 autoscan/ifnames; see TESTS.md):
  D361 — `%{` after a bareword mis-lexed as a modulus operator, now a hash
  sigil (`%$` deliberately left: `$v` is a valid modulo operand). D362 —
  `SUPER::method` from a Perl subclass of a native class (`Autom4te::XFile`
  of `IO::File`) died "Can't locate SUPER method" because the native methods
  aren't in the method table SUPER searches; `perl_dispatch_method_super` now
  falls through to the native dispatch blocks (and re-blesses `SUPER::new`
  into the invocant). D363 — `Autom4te::General`'s computed
  `@EXPORT = (@export_vars, @export_subs, @export_forward_subs)` was not
  imported (`Undefined subroutine &main::shell_quote` at autoscan line 654):
  a `scanExports` pre-pass now captures `my/our @arr = qw(...)` definitions
  and `extractQw` resolves `@arr` refs inside a computed list (only a direct
  `qw(...)` RHS is captured; other forms stay unresolved, as before). The
  autoscan and ifnames survey cases now pass end-to-end.
- D364 FIXED 2026-12-30 (MVP #11, cpan; see TESTS.md): `inlineModules`'
  four backward scans indexed `tokens[useEnd]` out of bounds and aborted
  (std::vector assertion) when an INLINED module's last statement was an
  unterminated `use` — the inlined-module stream has its EOF_TOK sentinel
  stripped, so the semicolon scan ran to `useEnd == tokens.size()`. Each
  scan's start is now clamped to `tokens.size()-1` (the bounds-complement of
  D170). `/usr/bin/cpan` no longer aborts; it now fails gracefully on the
  next separate defect (a parse error at `CPAN/Distribution.pm:1435`, and a
  giant-STRING mis-lex of `CPAN::FirstTime.pm`) — the next item. Self-
  verifying test `tests/d364_unterminated_use_in_module_crash.sh`.
- D365 FIXED 2026-12-30 (MVP #11, cpan; see TESTS.md): `$"` (input field
  separator / list-interpolation separator) was not supported at all — it
  lexed as `$` + a string start, so `CPAN::Distribution`'s `local($") = "/"`
  (line 1435) was a hard parse error. The lexer now fuses `$"` into one SCALAR
  token (like `$|`); the parser/codegen/runtime resolve it on the read, local,
  and write paths; the runtime lazily seeds perl's default `" "` (an explicit
  `$" = undef` stays UNDEF, which perl joins with ""); and the five
  array-join sites in string interpolation now use a runtime `$"` separator
  instead of a hardcoded `" "`, so `local $"` / `$" = ...` affect `"@arr"`.
  `/usr/bin/cpan` now clears `Distribution.pm:1435`; the next cpan failure is
  `Distribution.pm:2664` (a trailing comma after a `map {BLOCK} LIST` inside a
  call) — the next item. Tests: `tests/d365_dollar_quote_{smoke,deep}.pl`.
- D366 FIXED 2026-12-30 (MVP #11, cpan; see TESTS.md): a trailing comma before
  the `)` closing an enclosing call, after a `map`/`grep` block list or a
  `reverse` list, was a hard parse error — the list loop consumed the separator
  comma then parsed the `)` as an element. CPAN::Distribution's
  `join(" ", map {Cls->m($_)} @list, )` (line 2664, via /usr/bin/cpan). Both
  list loops now break on `)` after a separator comma (post-comma only, so a
  list-less `map {B} )` still errors like perl); `sort` and the statement-level
  `;` form were already fine. cpan clears 2664 and compiles much further — the
  next cpan failure is `B.pm:284` (`\%$fullname`). Tests:
  `tests/d366_map_trailing_comma_{smoke,deep}.pl`.
- D367 FIXED 2026-12-31 (MVP #11, cpan; see TESTS.md): symbolic hash refs
  (`\%$scalar`, `\%{EXPR}`) were unsupported — `\%$n` grabbed the `$` sigil as
  the hash name (parse error in call-arg position, silently-empty ref in
  assignment) and `\%{EXPR}` was a parse error. B.pm's
  `walksymtable(\%$fullname, ...)` (line 284, via /usr/bin/cpan). The parser
  now routes `\%$scalar`/`\%{EXPR}` to a RefHash carrying a runtime name expr;
  a new runtime `perl_ref_hash_symbolic` strips the `*` typeglob marker,
  qualifies a bare name in the current package (`::`-names are absolute), and
  resolves through the glob registry — perl's deprecated `no strict 'refs'`
  semantics. `use B` now compiles AND runs; cpan clears 284 (next:
  `Safe.pm:300`). Tests: `tests/d367_symbolic_hashref_{smoke,deep}.pl`.
  Symbolic ARRAY refs (`\@`) were left to D368.
- D368 FIXED 2026-12-31 (MVP #11, cpan; see TESTS.md): completed the symbolic
  ref family — symbolic SCALAR + ARRAY refs. `\${EXPR}` and `\@{EXPR}` were
  parse errors and `\@$scalar` silently empty. Safe.pm's `share_from`
  (lines 300-301, via /usr/bin/cpan). The parser routes `\${EXPR}` to
  RefScalar(SymbolicDeref) (reuses W22; the ref aliases the stable glob cell —
  what Safe.pm's `*slot = \${...}` glob-aliasing needs) and `\@$scalar` /
  `\@{EXPR}` to a RefArray with a runtime name → the new
  `perl_ref_array_symbolic` (mirrors D367's hash helper). `use Safe` now
  COMPILES (`use B` already did via D367) though it still fails at runtime on
  a separate `Opcode::opset_to_ops` gap. cpan's compile now runs past the
  survey's 300s timeout (a deep chain — progress). Tests:
  `tests/d368_symbolic_scalar_arrayref_{smoke,deep}.pl`.
- D369 FIXED 2026-12-31 (MVP #11, cpan; see TESTS.md): comma expressions in
  control-flow conditions (while/if/unless/elsif/until/do-while) were a hard
  parse error — the condition parsers used `parseExpr()` (a single expression)
  and stopped at a top-level comma. LWP/Protocol.pm:167's
  `while ($content = &$collector, length $$content)` (via /usr/bin/cpan). The
  new `Parser::parseCondExpr()` collects the comma elements into an ArrayLit
  (perlc's comma-expression repr: boolean context = LAST element, all elements
  evaluated for side effects) and is used by parseWhile/parseIf(+elsif)/until/
  do-while. `parseExpr` itself is untouched (a non-comma condition is unchanged).
  The LWP:167 pattern is verified; a full cpan compile takes ~414s (past the
  survey's 300s timeout — a survey limitation). Tests:
  `tests/d369_comma_condition_{smoke,deep}.pl`.
- D370 FIXED 2026-12-31 (MVP #11, cpan; see TESTS.md): `goto &$var` (goto
  through a scalar code ref) and `goto` in expression context were
  unsupported — Module/Load.pm:96's `goto &$import` (a frame-replacement tail
  call that is the LAST operand of a comma expression in an `and`-chain,
  reached at runtime via /usr/bin/cpan's `do LWP/UserAgent.pm`). The new
  `Parser::parseGotoBody()` (shared by parseStmtInner + parsePrimary) routes a
  non-bareword `&$var` target to the existing coderedir path
  (`perl_call_code_ref`); a parsePrimary `KW_GOTO` case + an emitExpr
  `NK::Goto` case (mirroring `NK::Return`) make `goto` a valid comma-expression
  operand. `goto &NAME`/`LABEL`/`&{EXPR}` unchanged. Pre-existing note (NOT a
  D370 regression): coderedir with a HASH-DEREF target (`goto &{ $h->{fn} }`)
  segfaults — the braced coderedir path is untouched by D370. Tests:
  `tests/d370_goto_coderef_{smoke,deep}.pl`.
- D371 FIXED 2026-12-31 (MVP #11; see TESTS.md): `goto &{ EXPR }` (coderedir)
  with an OWNED (hash/array-deref) target segfaulted — a use-after-free: emitStmt's
  coderedir case ran `freeIfOwned(ref)` BEFORE perl_call_code_ref, freeing a target
  isOwnedTemp treats as fresh. Now freed AFTER the call via perl_free_unless_returned
  (mirrors NK::CallCodeRef). Found via D370 testing; pre-existing. Tests:
  `tests/d371_goto_coderedir_{smoke,deep}.pl`.
- D372 FIXED 2027-01-01 (MVP #11, cpan; see TESTS.md): `require File::Glob`
  inlined the real XS-dependent `File/Glob.pm` and died at its line 66
  (`$DEFAULT_FLAGS = GLOB_CSH();` — an XS call) — File::Glob was missing from
  `inlineModules`' PRAGMAS set (main.cpp), the one native File::* module
  (alongside File::Spec/Path/Find/Temp) not there. The runtime side was
  already correct (File::Glob is in `perl_native_module`, so
  `perl_runtime_require` short-circuits it); the fix is adding "File::Glob"
  to PRAGMAS, so `require File::Glob` (bare + string) is a native no-op and
  `File::Glob::bsd_glob`/`GLOB_CSH` stay callable; `use File::Glob
  ':bsd_glob'` imports unaffected. Reached via `/usr/bin/cpan`'s runtime
  `do LWP/UserAgent.pm` after D370/D371 cleared Module/Load.pm; pre-existing
  (those runs died earlier). Known narrow divergence left as-is:
  `defined &File::Glob::bsd_glob` after a bare require is false in perlc
  (native stub registers no subs) vs true in perl — a general native-stub
  limitation, not File::Glob-specific. Tests:
  `tests/d372_require_file_glob_{smoke,deep}.pl`.
- D373 FIXED 2027-01-01 (MVP #11, cpan; see TESTS.md):
  `Exporter::export_ok_tags(@tags)` was a hard runtime die — perlc's native
  Exporter has no runtime subs. Real trigger: cpan's
  `IO/Uncompress/RawInflate.pm:25`, after D372 cleared File::Glob. Real
  semantics (Exporter::Heavy `_push_tags((caller)[0], "EXPORT_OK", ...)`,
  the invocant irrelevant): tag args push the CALLER package's
  `%EXPORT_TAGS` members onto its `@EXPORT_OK`; non-keys push literally +
  Carp; no args walks every tag key. Fix: runtime
  `perl_exporter_export_ok_tags(pkg, args)` + a codegen interception of the
  function-call form that bakes in `currentPackage_` (placed after
  compile-time sub resolution so a user-defined sub still wins). Only the
  function-call form is intercepted. Narrow divergences left as-is: the
  non-tag carp is ungated by `$^W` and has no location suffix (cpan uses a
  valid tag, never hits it); the no-arg tag-walk order follows each
  runtime's hash order. Also observed (PRE-EXISTING, unrelated to
  export_ok_tags): real perl resolves a BARE package variable after a
  file-scope `package T; ... package main;` switch to the PREVIOUS
  package's variable — perlc resolves it correctly; not chased. Tests:
  `tests/d373_exporter_export_ok_tags_{smoke,deep}.pl`.
- D374 FIXED 2027-01-01 (MVP #11, cpan; see TESTS.md): `do FILE`/`require` of
  a unit that re-inlines a module the host binary ALSO has ran the HOST's copy
  of the module's subs — the `--do-lib` .so's internal sub references were
  R_X86_64_GLOB_DAT slots the dynamic linker resolves through the global scope,
  where the host's same-named `perlsub_*` symbols (exported via -rdynamic) win.
  Real trigger: cpan's runtime `do LWP/UserAgent.pm` (re-inlines Encode::Alias
  via Encode::Locale) segfaulted in Encode::Alias's init_aliases against a NULL
  %Alias, after D373 cleared export_ok_tags. Fix: -Wl,-Bsymbolic on the
  --do-lib link (must be -Wl,-Bsymbolic — the clang driver does not forward a
  bare -Bsymbolic). A behavioral crash repro is NOT minimally reachable (perlc
  hoists top-level module global init to program start, so the host's container
  is not NULL by `do` time); the test verifies the fix's mechanism on the
  emitted .so instead. Tests: `tests/d374_do_lib_bsymbolic.sh` (self-verifying;
  in make test-all).
- D375 FIXED 2027-01-01 (MVP #11, cpan; see TESTS.md):
  `HTML::Entities::UNICODE_SUPPORT` / `decode_entities` /
  `_decode_entities` were undefined — HTML/Entities.pm does NOT define
  them (its line 159 `require HTML::Parser; # for fast XS implemented
  decode_entities` — HTML::Parser's XS provides them, and perlc does not
  run XS); HeadParser.pm:276's BEGIN-block `unless
  HTML::Entities::UNICODE_SUPPORT` died (reached via /usr/bin/cpan after
  D374). Fix: a native `HTML::Entities` dispatch in `perl_stdlib_method`
  (native_stdlib.c, the Compress::Raw::Zlib precedent), reached via
  `try_named_sub`'s qualified-name functional form (bare imported calls
  resolve to the qualified name). `UNICODE_SUPPORT` -> 1;
  `decode_entities`/`decode` (the Entities.pm:509 alias HeadParser:166
  calls, result discarded — as in real perl) decode each arg (list ctx
  -> list, scalar ctx -> FIRST arg only); `_decode_entities($s, \%tbl[,
  $expand])` decodes IN PLACE (returns undef; dies "2nd argument must be
  hash reference" on a non-ref table). Semantics verified byte-for-byte
  vs real HTML::Entities 3.86: trailing `;` OPTIONAL (consumed on
  success); numeric `&#NNN`/`&#xHH`/`&#XHH` 1..0x10FFFF (surrogates ->
  U+FFFD; 0/out-of-range/overflow verbatim); named = exact
  case-sensitive lookup in the module's OWN 253-entry `%entity2char`
  (glob registry; HTML5-only names verbatim; `&ltX` verbatim even though
  `&lt` is known); `$expand_prefix` falls back to the LONGEST table key
  that is a prefix of the name; failed matches pass through verbatim.
  Encoding rule (the Mojo::Util model): flagged input keeps its flag;
  any output cp > 0xFF promotes the whole result to UTF-8 + flag, else
  single-byte Latin-1. Two implementation notes: `perl_hash_get_str_ref`
  returns the undef SENTINEL for a missing key (check
  `perl_hash_exists_sv` first); codegen's `callAliasesArgs` now treats
  `HTML::Entities::_decode_entities` (bare + qualified) as aliasing so
  its first arg arrives as the caller's own cell (D292
  `perl_array_push_borrow`) — else the in-place effect lands on a copy.
  Known divergences: real perl maps 0x10FFFE/0x10FFFF to U+FFFD (opaque
  rule) vs perlc decodes them (two codepoints, unreachable in real
  HTML); `defined &HTML::Entities::UNICODE_SUPPORT` false in perlc (the
  native-stdlib functional form is not in the `defined &` name set —
  same limitation as D372's `File::Glob::bsd_glob`). Tests:
  `tests/d375_html_entities_{smoke,deep}.pl`.
- D376 FIXED 2027-01-02 (MVP #11, cpan; see TESTS.md): a `require`
  nested in a sub body (or any block) was eagerly inlined + hoisted to
  the FRONT of the module's top-level code (D246: "a require nested in a
  sub stays hoisted so the module body is not pasted into the sub"), so a
  lazily-required module's top-level side effects ran at program start —
  before the code that sets up its dependencies, and before real perl
  would run them at all (a real perl in-sub `require` is lazy and often
  conditional). CPAN's trigger: `FirstTime.pm`'s `sub init { ... unless
  ($CPAN::VERSION) { require CPAN::Nox; } }` hoisted Nox.pm's
  `$CPAN::META->has_inst(...)` warmup calls to the front of the whole
  require chain (CPAN.pm:20 `use HandleConfig` → HandleConfig `sub load`'s
  `require FirstTime` → FirstTime `sub init`'s `require Nox`) — before
  CPAN.pm:650 `$META ||= CPAN->new` — so Nox.pm:14 died on an undef
  `$CPAN::META` (real perl never loads Nox there: the condition is false
  because CPAN.pm is loaded). Fix: inlineModules' require handler now
  skips eager inlining when `depthAt(i) > 0` (require in a block),
  leaving `require X;` as a runtime require — `perl_runtime_require`
  do-lib-compiles (subprocess `perlc --do-lib` + clang) + dlopens the
  module on demand (perl's lazy/conditional semantics; perlc's documented
  design for dynamic requires). File-scope requires (depth 0) run at load
  time like `use` and are still eagerly inlined; a leftover `require X;`
  for an inlined/loaded module is a harmless no-op (`perl_req_lookup`
  state 2). cpan clears the `has_inst` die and advances to the next
  obstacle (`__accessor` / `name` on unblessed — follow-ups). Known
  limitations (pre-existing do-lib behavior this fix surfaces; do NOT
  affect the cpan chain): an `our` package variable declared in a
  do-lib'd module is not visible to the host (a qualified / in-package
  assignment in the same module IS, and the module's own subs see it) —
  root cause not pinned down, follow-up candidate; and lazy requires now
  do-lib-compile at run time instead of compile time (perf trade for
  correctness). Tests: `tests/d376_lazy_require_{smoke,deep}.pl` +
  `tests/lib/D376/{LazyMod,CondMod}.pm`.
- MVP blocker #11 (2026-12-05): real scripts that compile often run
  wrong. `tests/realworld/survey/survey.sh` (perl vs perlc binary, same
  args/stdin/fixtures) passed 20 of 80 cases; 38 differ, 21 fail to compile.
  Categories (native module gaps, two `free()` crashes, Pod::Simple's
  `DEBUG` constant, parse errors, `BEGIN { unshift @INC }`) are in
  `docs/mvp_blockers.md` "#11". `make test-realworld` is compile-only and
  does not see these. D306-D310 (2026-12-06) fixed the crashes, `DEBUG`,
  escapes, Getopt::Long, `BEGIN @INC` and `exec {PROG}`: 28 of 80 pass.
- Not open, a design note (D300): `src/native_subs.h` is perl's own list
  of each native module's subs, default `@EXPORT` and `%EXPORT_TAGS`,
  generated by `tools/gen_native_subs.pl` on the host perl (regenerate it
  with `config_data.h`). `recordNativeUse` (main.cpp) turns each native
  `use` into `M::f` / `Pkg::f` names (`g_nativeDefined`) that `defined &`
  reads at compile time and, in a program with runtime sub names, at run
  time. Imported compiled subs are registered as `Pkg::name` at startup
  (`importAliases_`). D301: a native taken as a code value (literal
  `\&NAME`, literal `->can('NAME')`) gets a parser-defined wrapper sub
  `__PERLC_NATIVE__::M::f` (`appendNativeWrappers`) that codegen points
  `\&M::f` / `\&Pkg::f` at and registers under every name in
  `g_nativeTarget`. A runtime-only name gets no wrapper.

- Warnings not covered, a decision (2026-12-04): compile-time categories
  other than `void` and `redefine` (`once`, `syntax`, `parenthesis`, `qw`,
  ...), and compile warnings inside `eval STRING` / `do FILE`. Covered:
  uninitialized, numeric, misc, untie (D299d), substr, io, printf,
  recursion, FATAL (D299e), void, redefine (D299f). Do not start the
  others unless asked; `once` would misfire on names perlc's native
  modules define.
- Not open, a design note (D299i): `use if COND, M => ARGS` / `no if` is
  decided in `inlineModules` (`src/main.cpp`) by `UseIfFolder`, which
  evaluates COND at compile time (perl's BEGIN timing) and rewrites the
  statement to `use M ARGS;` or removes it, before the parser sees it.
  Exact: `$^O $] $^V`, `$Config{K}`, `use constant` values
  (`g_constTokens`), `defined &sub` (earlier in the file), `eval { require
  M }`. Frozen from the build machine: `$ENV{..}`, file tests. Anything else
  warns and counts as false. The user-facing contract is `docs/use_if.md`;
  keep it in step with the code.
- Not open, a design note (D299h): `format NAME =` compiles to the sub
  `PKG::__PERLC_FORMAT__NAME` (one `formline` call per picture line; the
  lexer passes the raw body as `FORMAT_BODY`). `perl_formline` and
  `perl_write` (runtime) do the rest; per-handle `$~ $^ $% $= $-` live in a
  table keyed by `FILE*`, dropped on close. `rand` is perl's drand48.
- Not open, a design note (D299g): the global `$_` is an alias
  (`perl_get_dollar_under`). A foreach over `$_` whose body calls perl
  code, and a map/grep block that does, point it at the current element
  with `perl_us_alias_enter` (a local-stack entry, so every exit restores
  it); a sub's `$_` is that cell. A builtin's implicit `$_` uses
  `defaultUnderscore()`. A program's own sub wins over a native function
  of the same name (`userShadowsNative`; add new native names there).
- Not open, a design note (D299f): compile-time warnings come from
  `collectCompileWarnings` (an AST pass with its own warnings-state walk),
  printed at the start of `main`. A unit (sub, loop body, map block,
  value-position do/eval) appends its messages when its walk completes.
  END blocks register at program start through `endRegBB_`, at their place
  in that list.
- Not open, a decision (2026-12-04): `sort` stays unwarned. Perl's "in
  sort" count (one per undef element plus one per comparison touching
  undef) follows perl's own merge order (pp_sort.c, GPL/Artistic); matching
  it is significant work for little value. A custom comparator's own
  operators do warn, with perl's text but perlc's comparison count (e.g. 1
  vs 2, 8 vs 7). Sorted results are identical. Do not start this unless
  asked.
- Not open, a design note (D299d): `warn_` is the lexical `use warnings`
  state (scope stack, per source file via WarningsStmt "file" markers,
  per named sub via `subWarn_`). A new operation that perl warns about
  calls `emitWarnArg(value, operandNode, "op name", line, sole, numeric)`
  after evaluating each operand.

- Not open, a design note (D299b): a hash key from a Perl value goes
  through `hash_key_dup` (Latin-1 downgrade, or a "wide" key), which sets
  the thread-local `s_key_wide` that `hash_find` and entry creation read;
  `hash_key_done` clears it. New key paths must use them; C-string keys
  are bytes (s_key_wide 0). `keys` builds key values with `hash_key_pv`.
- Not open, a design note (D299): an element read-modify-write (`++`,
  `op=`, `||=`) goes through `perl_hash_rmw_*` / `perl_array_rmw`; for a
  `: shared` container that is a per-thread proxy cell (the tie element
  proxy) holding a locked copy, whose store writes back under the lock.
- Not open, a design note (D299): a lexical of a named sub's body that a
  nested named sub uses is a block static with a `taken` flag: the first
  execution of the `my` takes the pre-made cell/container (the nested
  sub's share), later ones are fresh. A `do { }` block's wantarray frame
  is counted in `doFrameDepth_`; `return`/`next`/`last` pop those frames.
- Not open, a design note (D297): every operation on a `: shared`
  array/hash takes its recursive mutex (the wrappers around the
  `__nolock` bodies), and borrowed reads return a locked copy from a
  per-thread ring. New runtime array/hash entry points must do the same.
- Not open, a design note (D292): a call to a sub that writes `$_[N]`
  passes the caller's cells (`perl_array_push_borrow`, the array's
  `borrow` set). Runtime code that removes an element from an array must
  go through `borrow_take` (a borrowed cell is handed out as a copy).
- Not open, a design note (D290): program exit runs one handler,
  `__perlc_destruct`: main lexicals (reverse order), END blocks
  (`perl_register_end`), then DESTROY on the registered live objects.
  Do not register END blocks with `atexit` directly.
- Not open, a design note (D288): lexical containers are refcounted. Code
  that wraps a named container in a ref must take a share
  (`perl_ref_array_counted`, or `perl_ref_array_share` for a closure
  capture); a raw `PerlArray*` kept past the scope needs a share too.
- Not open, a design note (D287): a bare block is a run-once loop
  (parser `sval "bare"`). In a program with an eval, scope lexicals and
  call arguments are registered with the runtime cleanup stack so `die`
  frees them; every normal scope exit must truncate it (`truncateCleanup`)
  right after its frees. A closure captures only the containers it names;
  a captured container is refcounted (`perl_ref_array_share` /
  `perl_array_release`).
- Not open, a design note (D286): a codegen value is freed by its consumer
  only if `isOwnedTemp` knows its callee returns a fresh value. A new
  runtime function that returns a fresh `PerlValue*` must be added to that
  list (and a fresh `PerlArray*` to `isFreshArrayValue`), and runtime code
  pushes fresh values with `perl_array_push_nc`, not `perl_array_push`.
  `tools/leakcheck.sh` + `tools/leaksummary.py` find leaks;
  `tools/asan_sweep.sh` finds use-after-free; `tests/leak_*` are the gate.
- Not open, a design note (D284): `PerlArray`/`PerlHash` end with a
  `PerlTie *tie`; keep it last (codegen loads `elems`/`len` at fixed
  offsets). A program that ties a container sets `hasContainerTie_`,
  which remaps `perl_array_get_ref`/`perl_array_len_i64` to `_t` variants
  and disables the inline-`elems` and worker-thread stages. Every
  `flags` bit is taken (scalar tie uses bit 31, `PV_FLAG_TIED`).
- Not open, a design note (D282): an unboxed slot named inside an
  `eval` body is pinned (escaped through an empty asm) before `setjmp`,
  so `-O2` keeps it in memory across a `longjmp`. New unboxed slot kinds
  must be added to that pin list in `case NK::EvalBlock`. A test can
  pin its opt level with `# perlc-flags: -O2` in its first five lines.
- Not open, a design note for new code (D280): a call whose argument is a call
  result defers its argument array to `perl_mortal_defer_args`; every
  statement frees back to its start mark. List results own their array
  (`ownListArray`); `extendFromList`/`pushExprValue` free fresh temps.
- D215 leftovers: closed by D299 (`do { return }` in a value position
  returns; the `unless (my)` leak is gone). Do not regress D215.
- `Encode` and `parent` stay on the pragma skip list. Do not execute
  `Encode.pm`. `find_mime_encoding` is MIME-correct for the native
  encodings (D299); loading Encode's own subs is open.
- Survey-only divergences and the perf follow-ups are listed in
  TESTS.md. Do not start them unless a survey script prints them.

**Decided, not open:** a dynamic `do FILE` / `eval EXPR` / runtime
`require` launches `perlc` + `clang-22` through `/bin/sh` and `dlopen`s
the result. That is the final design (`docs/mvp_blockers.md` #1/#6).

## Current state (2026-11-06)

**The generated-code performance program, stages 34–42 (landed
2026-11-04…11-06, commits through `84f019b`).** A three-round
benchmark+profile+landing effort over four workloads sized so native
perl runs 50–65 s (fibn 37 recursion, nb 4M-iteration N-body, regex
3M×70 corpus-matching, mbs 640 Mandelbrot). Final byte-verified
ratios vs perl 5.44 at the default `-O2` (LTO-on) build: fibn **10.1×**
(4.87 s), nb **88×** (0.72 s), regex **2.9×** (17.1 s, pcre2-bound),
mbs **40×** (1.43 s); `-O3`+LTO: 3.21/0.54/17.04/1.40 s. `-O0`
compiles in 0.2–0.3 s and ships a prebuilt `-O2` runtime (E3), so
`-O0` binaries run at or near `-O2` speeds; `-O2`+ default to a
full-LTO link (`-noflto`/`PERLC_NO_LTO=1` opt out). The machinery:
raw i64/f64 scalar unboxing, flat-row (FLAT_ARRAY) and float-pair
(FLOAT_PAIR) binding, D105 promote-inline, row de-boxing (Stage 39),
known-arity `_ai` direct calls (Stage 40), flat-kernel dual-emit with
loop-certification prelude (Stages 41/42), packed CPLX_ROW producer
rows (`packflat`), per-callsite regex pattern memo, catchable unboxed-division zero-divisor die (D199), opt level
decoupled from IR (E3); Stage 43 (2026-11-06) finishes the LV story —
certified-body raw-store routing + kernel if-conversion (`fkifconv`)
make the certified flat loops genuinely vectorize (and remove the
`-Wpass-failed` stderr noise on FK-listing `-O2` compiles). Every
stage has a `PERLC_OPT_DISABLE=` knob
(`st41`/`st39`/`cplxrow`/`packflat`/`fkifconv`/`autopar`/`outerpar`/`mappar`/`sortpar`/…).
Findings/method/
ablations: `docs/optimization_findings_2026-11-04.md`,
`docs/optimization_findings_2026-11-04_round2.md`,
`docs/optimization_findings_2026-11-05_landing.md` (the landing
record). Correctness gates: `make test-all` **625/625 PASS** vs real
perl plus `make bench-regress` PASS (the perlc-vs-perlc runtime
regression gate). **Closed 2026-11-07 (round 3) — D208 (write-back
aliasing views for shared rows — deref-while-shared closed):** the
FlatHeader now carries a sharer registry; a mutation-shaped deref on a
SHARED packed row flips every registered sharer PV onto ONE canonical
boxed array (exclusive rows keep the legacy fork), closing `push
@$row`/shared OOB/2D-container divergences; local() saves take a
registered share (fixes a pre-D207 saved-row UAF); `perl_clone`/
`perl_assign` keep `INT_ELEM2|PK_LAYOUT` on packed-row copies; storable
`dclone` of packed rows is INDEPENDENT again (D207 had made it
share-backing); map/grep/any/all/none `$_` borrows the input's own
element cell (`map { $_++ } @a` writes back). Gates:
`tests/d208_shared_row_coherence.pl`,
`tests/d208_map_grep_alias.pl` (625 tests total). Deliberately open:
aliased pair/empty-row copies stay value-copies (materialization
broke mb/nbody — reverted with evidence). Element-copy write-back
(`$z = $row->[$i]; $z->[0] = 9`) is `PERL_PAIR_ELEM` (closed 2026-11-22;
`tests/pairelem_{smoke,deep}.pl`).
**Move-3 measurements (2026-11-07):** the Stage-45 floor reads
`PERLC_AUTOPAR_MIN` at COMPILE time (default 8192) — mbs640 with
AUTOPAR_MIN=512 dispatches 103,680 inner-shape kernels ≈ 99 µs
wake+join each against 1.7 µs sequential kernel → par 10.1 s vs seq
0.21 s; pcflops (300k-element kernels, 20 dispatches) par 0.012 s vs
seq 0.020 s. The 8192 floor is empirically sound for direct shapes;
mbs-shaped wins need outer-loop dispatch batching (design in the
landing doc).
**Closed 2026-11-21 — Stage 46 (mappar):** closed-body auto-parallel
`map`/`grep`/`foreach @arr` on the Stage-45 pool (`PERLC_OPT_DISABLE=mappar`,
also off with `autopar`). 1:1 scalar map, grep mask+ordered gather,
foreach-@arr D208 alias write-back. `pv_alloc` slab registry is atomic
(a BSS mutex shifted `perl_set_isa` globals). Tests:
`tests/mappar_{smoke,deep}.pl`, `tests/foreachpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — Stage 46 follow-ups:** integer-range
`foreach (LO..HI)` disjoint `$a[$i]` (loop var read-only in the par
body; arrays pre-sized with `perl_array_fill_undef`); list-yielding map
concat (per-chunk arrays + ordered `extend_nc`); per-chunk die slots
(worker setjmp, lowest-index `$@`, rethrow after join). Tests:
`tests/rangepar_{smoke,deep}.pl`, `tests/mapconcat_{smoke,deep}.pl`,
`tests/mapdie_{smoke,deep}.pl`. **Closed 2026-11-22 — opt_strat 1–2:**
append-only foreach `push @b` (dest ≠ iterated array; live-length
`push @a` stays sequential) and ordered i64 reductions (`$s +=`/`-=`
on an unboxed int; float stays sequential). Tests:
`tests/feappend_{smoke,deep}.pl`, `tests/fereduce_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 4 perlc leftovers:** match-subject
D105 promote skip and void boxed `$count++` (`tests/regex_residual_{smoke,deep}.pl`).
pcre2 match strategy stays open (a C concatenation scanner lost to
JIT; see opt_strat 8).
**Closed 2026-11-22 — opt_strat 5 (sortpar):** stable mergesort (perl
contract; qsort was not stable). Closed `$a`/`$b` comparators and
builtin num/str sorts parallel-merge on the Stage-45 pool; impure
comparators and `sort SUBNAME` stay sequential. Knob
`PERLC_OPT_DISABLE=sortpar` (also off with `autopar`). Tests:
`tests/sortpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 6 (cforpar):** boxed closed C-style
`for (my $i = LO; $i < HI; $i++)` with disjoint `$a[$i]` reuses the
rangepar worker (`PERLC_OPT_DISABLE=mappar`). Tests:
`tests/cforpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 7 (greppar):** boolean literal `/pat/`
in closed grep (no `/g`, no subst, no interp) parallelizes when the
compilation unit does not read `$1`/`$&`. `map { /pat/ }` stays
sequential (list-context capture list). Tests:
`tests/greppar_{smoke,deep}.pl`.
**Measured 2026-11-22 — opt_strat 8:** a C `/lit\d+_lit/` scanner
matched perl but was slower than pcre2 JIT on regex_heavy; not landed.
**Closed 2026-11-22 — opt_strat 9 (idxpar):** `index` / `rindex` /
read-only 2/3-arg `substr` in closed map/grep (`PERLC_OPT_DISABLE=mappar`).
4-arg and lvalue `substr` stay sequential. Tests:
`tests/idxpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 10 (joinpar):** `join` / `sprintf` /
`hex` / `oct` in closed map/grep. Named-array `join(",", @outer)`
stays sequential. Tests: `tests/joinpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 11 (splitpar):** `split` (string or
regex) and `pack` in closed map/grep. Regex split uses the per-thread
pcre2 LRU and skips `$1`/`%+` install unless the unit reads them.
`pack("C*", @outer)` stays sequential. Tests:
`tests/splitpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 12 (unpackpar):** `unpack` in closed
map/grep. Map unpack is list-concat; grep unpack is the first field.
File-scope `unpack($fmt, $_)` fans out (opt_strat 15). Tests:
`tests/unpackpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 13 (revpar):** `reverse` in closed
map/grep. List reverse concatenates; `scalar reverse` is 1:1 string
reverse (`emitArrayPtr` skips `scalar_ctx`). `reverse @outer` stays
sequential. Tests: `tests/revpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 14 (interppar):** closed `/$p/`,
`$_ =~ /$p/`, and `$_ =~ qr/pat/` in map/grep when the pattern is `$_`
or a body-`my`. File-scope outer `$pat` fans out (opt_strat 15). `/g`,
a nested-lexical `$pat`, and `map { /$p/ }` stay sequential.
Tests: `tests/interppar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 15 (roscpar):** read-only file-scope
`my`/`our` scalars in closed map/grep (workers load the GV). Nested
lexicals and outer writes stay sequential. Tests:
`tests/roscpar_{smoke,deep}.pl`.
**Closed 2026-11-22 — opt_strat 16 (nlcapar):** read-only nested
lexicals (`sub { my $p; grep { /$p/ } }`) are passed into mappar
workers via extra ctx slots. Outer writes stay sequential. Tests:
`tests/nlcapar_{smoke,deep}.pl`.
Review list: `docs/opt_strat.md`. Outer-loop batch dispatch for the mbs
shape landed as `outerpar` (2026-11-07). Do not auto-parallel arbitrary
blocks.
**Closed 2026-11-07 (this round):** D207b worker-body parity —
`case NK::Block:`'s unconditional save/restore pair paid a TLS read +
`perl_local_restore_to` call per loop-body block (and blocked the
counted-loop vectorizer); gated on `hasLocalStmt` + `LockStmt` now
pushes the local/lock stack — pcflops par 0.04 s → **0.013 s (≈3×)**,
seq 0.05 s → 0.020 s; AND D203 (packed rows in list position
stringified as their contents) — both `perl_to_string` variants now
show the `ARRAY(0x…)` ref form for FLAT/FLOAT_PAIR rows, plus
`fileScalarRowish_` tracking so `$arr->[1] = mkrow()` stores the ref
instead of a coerced garbage float (the file-scope F64 fallback read a
row PV's fval union field). Tests:
`tests/d203_packed_list_position_{smoke,deep}.pl` added. **Closed 2026-11-06 evening — D207 (refcounted FLAT
backings):** every FLAT row's double[] sits behind an atomic refcount
header; clones/assigns/local-saves SHARE the backing (the arrayref alias
contract), so D105's promote lost its FLAT arm — rows stay tag-10
through reads and the FK flat certification finally runs on real
programs (**mbs640 -O2 1.41 s → 0.22 s, ≈6.4×**, content byte-identical;
`fk.flatin.seq` executing with rows tag-10 at the kernel). The packflat
producer hook is default-ON (knob `packflat`) handing out shared-backed
2N-scalar FLAT rows; nested 2D scalar stores write through the backing
(`perl_array_set_row`, no autoviv fork); storable/json/dumper/mesh box
FLAT rows explicitly; `PV_FLAG_PK_LAYOUT` (bit 26) distinguishes the
2N-interleaved packed hand-out layout from plain N-slot Stage-22 rows so
D154 intness boxes per-half only for packed rows.
**Closed 2026-11-06 (earlier):** D199's boxed-path tail (all boxed
division/modulo paths die catchably with the realPerl location — D204
`$0` fixed adjacent), Stage 45 auto-parallel counted loops (`autopar`
knob, persistent pool, 9.3× pool-level parallel, `tests/autopar_*`) and
D205 (pack-pair store corruption) + D206 (paren-blind FK walk). Tests:
`tests/packflat_{smoke,deep}.pl`,
`tests/div_zero_paren_{smoke,deep}.pl`,
`tests/d197_defined_promo_{smoke,deep}.pl`,
`tests/d198_ternary_ctx_{smoke,deep}.pl`,
`tests/d199_boxed_div_{smoke,deep}.pl`,
`tests/autopar_{smoke,deep}.pl`.

Previous state (2026-10-16):

**D193, D194, D195 (2026-10-16).** Three parser/lexer items from the
compile-only corpus, after D190–D192.
**D193**: two heredocs in one expression
(`cond ? <<'EOT' : <<'EOT'`, `<<'A' . <<'B'`, `print <<E1, <<E2`).
A second `<<` on the same statement starts where the previous pending
body ended. `1 << 5` is still a shift.
**D194**: high-precedence `||` / `&&` / `//` with `print` / `say` /
`printf` on the right (`f() || print FH $msg`). The print runs only
when the short-circuit says so, and its value is 1. The same value
applies to the older `or print` form. `*ALIAS = *STDOUT` and
`*ALIAS = $flag ? *STDOUT : *STDERR` alias the standard handle, so
`print ALIAS` writes there.
**D195**: a leading `::NAME` means `main::NAME`, including inside
another package. `::CONST` finds a `use constant` declared in main,
and `\&::Sub` / `::Sub()` find a sub declared in main. It does not
mean the current package.

D190–D192 (2026-10-15) remain: trailing comma before `}` on an
unparenthesized list-op, expression `our`/`my`, and computed typeglob
`*$name = sub { ... }` / `*{$expr} = \&{expr}`. A program with no
computed glob assign still emits a direct LLVM call and still inlines.
`*$x{IO}` is not parsed. `make test-all` on that commit was
**593/593 PASS, 0 FAIL**. While gating it, `tests/term_readline_deep.pl`
failed under `TERM=dumb`; ornaments are emitted only when `TERM` is
set and is not `dumb`.

`make test-all` is **599/599 PASS, 0 FAIL** (2026-10-16), including
the six D193–D195 tests.

A standing compile-only corpus is `tests/realworld/`
(`make test-realworld`). It classifies each system script as ok,
missing-file, missing-module, parse-error, or other-compile-error,
never executes the binary, and is not part of `make test-all`.
`tests/realworld/baseline.txt` is still the 2026-10-15 snapshot
(30 scripts: 15 ok, 10 missing-module, 5 parse-error, 0 other) and
still quotes the pre-D193 error lines. After D193–D195 those five
still fail later: `perlbug` and `perlthanks` at line 1217
(`unexpected token '^'`, a `format` picture; `format`/`write` is a
non-goal), `splain` at line 589 (`&$olddie`), `zipdetails` at line
2576 (`return '', '', 0`), and `ucfq` on `format` (`@<<<<<<`).
`crontab2english.pl`, `callgrind_annotate`, and `json_pp` compile.

Core language, OOP, regex (PCRE2 including `/x`), threads::shared, overload,
Math::BigInt (mini-gmp), pack/unpack, `do FILE`, string `eval EXPR`,
`syscall()`, and Unix process/IPC/sockets are implemented. Correctness is
gated by `make test-all` (byte-for-byte vs real `perl`).

**Harness (2026-10-02, thirteenth real-script survey + D188 —
581/581 PASS, 0 FAIL):** A ~56-script survey (40 of 56 failures were
missing-module `Can't locate` errors, mostly Debian packaging
tooling's internal modules and unpackaged CPAN examples — not
realistic general-CPAN candidates). **D188**: `${EXPR}{key}` /
`${EXPR}[idx]` — the explicit-brace spelling of D63's sigil-chain
`$$name{key}`/`$$name[idx]` — silently produced WRONG data, not even
a parse error. `NK::SymbolicDeref` (built for the `${ EXPR }` form)
had no case anywhere in the subscript-chain parser (`Parser::
parseSubscript`, nor the `isSubscriptable` gate in `parsePostfix`
that decides whether to call it at all) for a following `{key}`/
`[idx]` — so the subscript was silently left completely unconsumed,
and (worse than a parse error) got silently re-parsed as an unrelated
bare-block STATEMENT immediately following the real one (its value
discarded), while `${EXPR}` alone evaluated via `perl_deref_scalar`
(which only unwraps a SCALAR ref) on what's actually a hash/array
ref, silently giving undef. Found via a real
`/usr/bin/podebconf-report-po` script using Mail::Message:
`Mail::Message->build( From => ${$mail}{'From'}, ... )`. Fixed by
adding `NK::SymbolicDeref` to `isSubscriptable`'s gate, plus two new
branches in `parseSubscript` mirroring the existing `DerefScalar`
ones exactly: a subscript immediately after `${ EXPR }` means `EXPR`
itself is the ref to index (one level of deref total, matching
`EXPR->{key}`/`EXPR->[idx]`), not "scalar-deref `EXPR`, then subscript
that." The rarer symbolic-reference-by-string form
(`${"name"}{key}` meaning `%name`'s element) isn't specially handled
by this fix — falls through to whatever `perl_deref_hash`/
`perl_deref_array` already do with a non-ref argument (an existing,
narrower, pre-existing limitation, not a new regression). Verified
against real Perl for: the exact real-world repro (both as a plain
assignment and directly as a function-call argument), the array-ref
form, a chained double-subscript, an LVALUE write through
`${EXPR}{key}`, and regression checks that plain `${EXPR}` (both the
true-ref and symbolic-by-string cases, no subscript at all) and the
sigil-chain `$$name{key}`/`$$name[idx]` form are both unaffected.
Also found, not fixed in that session, three more parse errors —
later fixed elsewhere: a multi-key hash subscript (`$h{"a","b"}`, the
`$;`-joined composite-key idiom) in commit `dae3c35`
(`parseHashKeySingle`, SUBSEP `\x1c`); a trailing comma with no
semicolon as the LAST statement in a block (`push @x, sprintf "...",
$a, $b,\n}` — legal Perl, since the last statement in a block never
needs a trailing `;`) as **D190**; and `our $a = our $b = ...`
(chained `our` used as a chainable assignment EXPRESSION, not just a
standalone declaration statement) as **D191**. Tests:
`tests/symbolic_deref_subscript_{smoke,deep}.pl`.
Previous session (2026-10-02, D186 — 579/579 PASS, 0 FAIL):** Root-caused and
fixed the scope-tracking bug logged (not fixed) under D186 while
building D184. Root cause: `tryEmitI1Cond()`'s `tryFileGlobalI64`
fast path (Stage 26a, lets a `my VAR CMP literal` loop condition skip
full `PerlValue` boxing when `VAR` is a file-scope global) indexed
`fileScalarGlobals_` directly by bare variable name — bypassing the
lexical-shadowing check the general `lookupVar()`/`lookupIntVar()`/
`lookupFloatVar()` resolution paths already correctly do everywhere
else. So a C-style `for (my $i = 0; $i < N; $i++)` loop whose own
`$i` happened to share a bare name with an EARLIER, unrelated
file-scope `my $i` got its condition evaluated against the STALE
outer value instead of its own freshly-initialized one — a genuinely
silent wrong-condition bug, no crash: the loop would silently run
zero iterations (or the wrong count) whenever the stale outer value
happened to already fail the condition. Fixed by having
`tryFileGlobalI64` check `scopes_`/`intScopes_`/`floatScopes_` for a
nearer declaration of the same bare name first, bailing out of the
fast path (falling through to the always-correct general `emitExpr`/
`lookupVar` resolution) whenever one is found. Verified against real
Perl for: the original D184-era repro, the simplest two-declaration
shadowing shape, a shadowing case specifically chosen so the stale
outer value would make the condition immediately false (the exact
failure signature), shadowing inside a sub (a free-variable read of
an outer file-scope global is a different, legitimate case that must
keep working), and a regression check that the ordinary non-shadowed
fast path is unaffected. Tests:
`tests/loop_var_shadow_{smoke,deep}.pl`.
Previous session (2026-10-02, D184-D187 — 577/577 PASS, 0 FAIL):** **D187**:
found while cleaning up this very test suite — `unlink @names;` /
`unlink LIST` silently deleted NOTHING when the argument was a
list-producing expression (an array variable, not a bare scalar
filename). `case NK::UnlinkFunc`'s codegen pushed every argument via
plain `emitExpr()`, which on an array-variable-shaped node doesn't
yield the flattened filename list `perl_unlink_files()` needs — so
the underlying `unlink(2)` calls never happened, with no error at
all. Caught because D185's own `glob_brace_deep.pl` test (which
creates temp files, then calls `unlink @names;` to clean them up at
the end) left four 0-byte files behind in the repo root after a full
`make test-all` run. Fixed by using the same `emitArrayPtr()`-then-
scalar-fallback pattern already used elsewhere (sort/die/warn's own
LIST-argument handling) instead of unconditional `emitExpr()`.
Verified against real Perl for: the `@names`-array form (the exact
shape that caused the leftover files), a multi-argument scalar-list
form (`unlink 'a', 'b';`), and the single-bare-scalar form, confirming
all three actually remove their files. Tests:
`tests/unlink_list_{smoke,deep}.pl`.
Previous session (2026-10-02, twelfth real-script survey + D184/D185 —
573/573 PASS, 0 FAIL):** A ~31-script survey (small sample this round;
~27 of 31 failures were missing-module `Can't locate` errors, not
compiler defects — mostly Debian packaging tooling's internal
`Debian::Debhelper::Dh_Lib`/`Dpkg::*` modules, not realistic
general-CPAN candidates). **D184**: real Perl's `for` and `foreach`
keywords are full synonyms, including the C-style three-clause form
(`foreach (init; cond; step) { }`) — only `for` ran the lookahead that
detects a top-level `;` inside the parens to pick the C-style parse;
`foreach` went straight to the list/foreach-variable parse, so a `;`
inside its parens was a hard "expected ) but got ';'" parse error.
Found verbatim, the identical shape, in **two separate real scripts**
in this one survey: `/usr/share/doc/ppp/examples/scripts/
lcp_rtt_dump` and `/usr/lib/llvm-22/libexec/ccc-analyzer`. Fixed by
extracting the shared C-style-vs-list lookahead/dispatch logic
(previously only reachable from `parseFor()`) into a new
`parseForOrForeachCommon()`, called from both `parseFor()` and
`parseForeach()`. **D185**: the diamond-glob `<PATTERN>` syntax and
the plain `glob()` builtin didn't brace-expand `{a,b,c}` alternation
at all (`<*.{gz,txt}>` only ever matched the literal, never-found
filename `"*.{gz,txt}"`, silently empty) — real Perl's default
glob brace-expands. Found via a real `/usr/bin/helpztags` script:
`foreach my $file (<*.{gz,txt,??x}>)`. Needed two fixes: the lexer's
diamond-glob safe-character allowlist didn't include `{`/`}` at all
(a hard parse error before even reaching the glob call), and
`perl_glob_val` (the runtime behind both `glob()` and `<PATTERN>`)
never passed `GLOB_BRACE` to the underlying `glob(3)` call. Verified
the `{`/`}` allowlist addition doesn't regress ordinary hash-element
comparisons (`$h{k} < 5 && ...`) — already guarded by the existing
`ltAfterVal` check, confirmed with a dedicated regression test.
Tests: `tests/foreach_cstyle_{smoke,deep}.pl`,
`tests/glob_brace_{smoke,deep}.pl`. **Found, not fixed, while writing
D184's deep test**: a narrow, pre-existing (reproduces identically
with plain `for`, nothing to do with the `foreach` fix itself)
scope-tracking bug — reusing the exact same loop-variable name (e.g.
`$i`) across three sibling top-level `my` declarations in a specific
sequence (a multi-var `my ($i,$j) = (...)` inside one C-style loop's
init, then a plain `my $i = ...;`, then another C-style loop's own
`my $i = ...` init) causes the LAST loop's body to silently never run
— no crash, just missing output. Narrow enough (three same-named
redeclarations in a row) that it's unlikely to bite real code, but
logged here rather than silently worked around; minimal repro kept
nearby for whoever picks it up next. **Also noted, not attempted in that session** (fixed later as
**D192**, 2026-10-15): `*$var = sub { ... }` (assigning to a
*dynamically-named* typeglob — the "computed typeglob" pattern core
`Config.pm` itself uses, and the exact shape hit by a real
`/usr/bin/ucfq` script in this survey). The compile-time
`collectGlobNames()` pre-pass cannot know a dynamic name; D192 adds a
runtime latest-wins table (`s_dyn_subs`) consulted before a direct
LLVM call, and only in programs that contain a computed glob assign.
Closure captures are kept by storing a cloned `PerlClosure`, not a
bare function pointer. `\&{EXPR}` is the matching code-ref form.
Config.pm itself stays a native module, so its own
`*{$pkg.'::'.$f}=\&{$f}` line still does not execute. `/usr/bin/ucfq`
still fails to compile later, on `format`/`write` picture lines
(`@<<<<<<`), which is an explicit non-goal. The historical note
called this W16; the survey-3 id for the computed typeglob is W27
(W16 is Exporter tag validation, fixed 2026-09-16).
Previous session (2026-10-02, D182+D183 — 571/571 PASS, 0 FAIL):** Two small,
previously-logged-but-unfixed gaps, picked up directly rather than via
a fresh survey. **D182**: bare `$+` (the "last bracket match of the
last successful search pattern" special variable — distinct from
`%+`'s already-working named-capture hash, `$+{name}`) was not
implemented at all, in either a bare expression or string
interpolation — found as a side effect of D175's `$]` investigation,
logged but not fixed there since it wasn't what that script needed.
Needed the same two-system fix D175 did: (1) the main parser already
tokenized `$+` correctly (reusing its existing single-token
`cur().text == "+"` branch) but built a plain, never-populated scalar
variable instead of reading the actual last-paren-match value; (2)
the separate string-interpolation scanner had a case for `$+{...}`
but none for bare `$+`. Both now call a new `perl_get_dollar_plus()`,
which scans the existing `perl_captures_[]` array (already populated
by every successful match, just never read this way before) from the
highest index down for the first non-NULL entry — giving exactly "the
highest-numbered group that actually participated," correctly
skipping a later, non-participating optional group (`(a)(b)?`
matching `"a"` must yield group 1, not undef from group 2). Also
needed `scanMatchGlobalUse()` (the whole-program pre-pass that decides
whether match captures are worth populating at all) extended to treat
bare `$+` as a capture-user, the same way it already does for `%+`.
**D183**: `*{EXPR}{IO}` — the deref-glob form of D177's bareword
`*NAME{IO}` (e.g. `*STDERR{IO}`), on an arbitrary expression (a
glob-ref like `\*STDOUT`, or a lexical filehandle variable) instead of
a literal bareword name — was a hard "unexpected token '\*'" parse
error. Explicitly scoped out of D177 at the time (no real script
needed it yet, and this codebase's typeglob model has no general
multi-slot glob representation). Fixed the same way as D177, just one
level more general: the parser now recognizes `*{EXPR}{IO}` (consuming
the whole `{IO}` subscript as before, still the only slot supported),
building the existing `NK::Typeglob` node but with the EXPR stored in
its (otherwise bareword-only) node's `left` field; a new runtime
helper `perl_resolve_glob_io()` resolves whatever EXPR evaluates to at
runtime — unwrapping a scalar-ref (`\*STDOUT`'s shape) to its target,
or passing an already-bare filehandle value (an `open`ed lexical `$fh`)
straight through unchanged — covering both representations without
needing to know which one a given EXPR will produce at compile time.
Tests: `tests/dollar_plus_{smoke,deep}.pl`,
`tests/typeglob_deref_io_{smoke,deep}.pl`.
Previous session (2026-10-02, D180+D181 — 567/567 PASS, 0 FAIL):** Two parse
errors found while triaging leftover candidates from the eleventh
real-script survey. **D180**: `sort({ BLOCK } LIST)` — the whole call,
comparator block included, wrapped in one set of parens (real Perl
allows this; the parenthesized-call-with-block form, e.g.
`sort({ version_cmp($a->[0], $b->[0]) * $sign } @versions)`) — was a
hard "expected ) but got '@'" parse error, since `sort`'s existing
`{ ... }` comparator-block detection ran only on the token
immediately after the `sort` keyword, never looking past a leading
`(`. Fixed by peeking past a leading `LPAREN` for an immediately-
following `LBRACE`, and closing the matching `RPAREN` at every return
point of the `sort` parse via a small `finishSort()` helper. Found,
and fixed in the same pass since it was directly on the codegen path
just touched, a second, narrower, pre-existing bug: `sort { ... } 9`
(sorting a *single bare scalar literal*, no array variable, with or
without the new paren-wrap) silently sorted an empty list — `n.left`
being a plain non-list-producing expression made `emitArrayPtr` return
null with no fallback, unlike the sibling `n.args` multi-element path
which already had one. **D181**: `require v5.8.1;` (a `v`-prefixed
dotted-decimal VERSION, lexing as `IDENT "v5" DOT INT "8" DOT INT
"1"`) was a hard "unexpected token '.'" parse error — `require`'s
VERSION handling only recognized a plain `FLOAT`/`INT` form (`require
5.008;`). Fixed by recognizing a leading `v`+digit identifier (mirroring
the existing `use v5.36` detection) and consuming any trailing
`.NUMBER` components as a no-op, matching the existing numeric-VERSION
no-op behavior — like the pre-existing numeric form, this is a parse-
time no-op with no runtime version check at all (an already-documented
scope limit, not new to this fix): real Perl dies at runtime for an
unsatisfiable VERSION (`require v10;` on a v5.44 host), while perlc
always accepts it. Tests: `tests/sort_wrapped_paren_{smoke,deep}.pl`,
`tests/require_vversion_{smoke,deep}.pl`.
Previous session (2026-10-02, D179 — 563/563 PASS, 0 FAIL):** Continuing
the eleventh real-script survey. `not` nested inside a
tighter-binding expression (e.g. `$a && not $b`) was a hard
"unexpected token 'not'" parse error — `not` was only ever reachable
at the very bottom of the precedence chain (`parseLowNot()`, below
even assignment), but real Perl's `not`, despite genuinely having
lower precedence than `&&`, is also a prefix operator usable
wherever a term is expected; with nothing following for it to
(loosely) absorb, `not $b` becomes a complete, self-contained
operand, exactly as if written `$a && (not $b)`. Found via a real
`/usr/bin/podebconf-report-po` script:
`if ($LANGUAGETEAM_ARG && defined $CALL && not $CALL_WITH_TRANSLATORS)`.
Fixed by adding a `KW_NOT` check to `parsePrimary()` itself (guarded
against breaking the existing `not => 1` bareword-before-`=>`
auto-quote special case, and against hash-key context where `not` is
a literal string key) that delegates to the same `parseLowNot()`
logic the statement-level case already uses. Tests:
`tests/not_nested_expr_{smoke,deep}.pl`.
Previous session (2026-10-02, D178 — 561/561 PASS, 0 FAIL):** An eleventh
real-script survey found `die`/`warn LIST` — a comma-separated
multi-argument form with no parens (`warn "a\n", "b\n", "c\n";`) —
was a hard "unexpected token ','" parse error. `parseDieWarnBody()`
only ever parsed a single expression, with no comma-continuation at
all, unlike `print`/`push` and similar LIST-taking builtins. Found
via a real `/usr/bin/geteltorito` script's multi-line `warn` call.
Fixed by having the parser build a left-associative string-
concatenation chain (`.`) directly out of the comma-separated
arguments, instead of wrapping them in an `NK::ArrayLit` (whose
scalar-context `emitExpr` means "evaluate each, keep only the last"
— wrong semantics for `die`/`warn`'s actual no-separator-join
behavior, identical to a multi-arg `print`) — the existing `.`
operator's codegen already stringifies and joins correctly, so no
codegen changes were needed. Verified this doesn't regress D102's
single-argument `die REF` reference-identity preservation (only
engages when there's an actual trailing comma). Tests:
`tests/die_warn_list_{smoke,deep}.pl`.
Previous session (2026-10-02, D177 — 559/559 PASS, 0 FAIL):** A tenth
real-script survey found `*NAME{IO}` (the IO slot of a typeglob —
CLAUDE.md's own "Known remaining gaps" table had long listed this as
a documented, not-yet-implemented limitation) was a hard "expected )
but got '{'" parse error. Most commonly seen passing a bareword
filehandle like STDERR/STDOUT to a sub expecting a real filehandle
value: `usage(*STDERR{IO});`. Found verbatim — the identical idiom —
in **three separate real scripts** across two surveys:
`/usr/bin/linux-version`, `/usr/lib/emacsen-common/
emacs-package-remove`, `/usr/bin/linux-run-hooks`. Fixed as a pure
parser-level no-op: perlc's typeglob model already resolves a bare
`*NAME` for a known glob/FH name directly to the underlying
filehandle value, so `{IO}` right after a bareword `*NAME` just gets
consumed and discarded, keeping the exact same `NK::Typeglob` node.
Scoped out (not found in any real script, a separate and more
advanced feature): `*{EXPR}{IO}` — the symbolic/deref-glob form on a
non-bareword expression like a lexical filehandle variable. Tests:
`tests/typeglob_io_slot_{smoke,deep}.pl`.
Previous session (2026-10-02, D176 — 557/557 PASS, 0 FAIL):** A ninth
real-script survey found that a QUOTED heredoc delimiter containing
non-alnum/underscore characters (`<<'!END!'`, `<<"TAG WITH SPACES"`)
was a hard "unexpected token '<<'" parse error — the delimiter scan
enforced the stricter bareword-identifier rule even for the quoted
form, when real Perl allows any character up to the closing quote
there. Found recurring across two separate surveys, in a real
`/usr/lib/.../Config_heavy.pl` — part of Perl's own generated
`Config.pm` support files, not an obscure third-party script:
`our $summary = <<'!END!';`. Fixed in `src/lexer.cpp`'s
`readHeredoc()` by giving the quoted and unquoted delimiter forms
separate scan rules (quoted: any char up to the matching quote;
unquoted: unchanged, alnum/underscore only). Tests:
`tests/heredoc_punct_delim_{smoke,deep}.pl`.
Previous session (2026-10-02, D174/D175 — 555/555 PASS, 0 FAIL):** An eighth
real-script survey found two more parse/lexer gaps. **D174**:
`q(...)`/`qq(...)`/`qx(...)` with a true bracketing delimiter pair
(`()`, `[]`, `<>` — where open and close differ, as opposed to a
symmetric delimiter like `/`) didn't track nested depth at all —
`qq(hello (world) foo)` stopped at the FIRST `)`, not the matching
outer one. The pre-existing `qq{...}` brace scanner already did this
correctly (a separate, hand-rolled loop with its own depth counter),
but the shared `src/lexer.cpp` `readString()` helper used for every
other delimiter only ever received the single close character, with
no concept of the opening one to count against. Found via a real
`/usr/bin/ucfq` script's `qq($main::MYNAME $main::VERSION\n\t
Copyright (C) 2002-2024 )` (an unescaped nested `(C)`). Fixed by
giving `readString()` an optional `openDelim` parameter that enables
the same depth-tracking logic the brace scanner already used, passed
at the two non-brace call sites (`q`/`qq` and `qx`). **D175**: `$]`
(the "oldstyle" decimal Perl version number, distinct from `$^V`'s
dotted-string form) was not implemented AT ALL — not just missing
from string interpolation, but completely broken even as a bare
expression. Found via a real `/usr/bin/gprofng-display-html` script's
`version->parse("$]")->normal`. Needed two independent fixes: (1) the
main lexer/parser — `$]` lexes as a single mutated `SCALAR` token
(mirroring the pre-existing `$+` convention) and needed an explicit
`parsePrimary()` check for that text *before* the generic "advance
past `$`, read the next token as the name" path, which has no second
token to read for this single-token form; (2) the STRING
INTERPOLATION scanner (`parseStringInterp`), a wholly separate
raw-text-based system, needed `]` added to its own
`$.`/`$,`/`$\`/`$&`/`$!`/`$/` special-single-char-variable list.
Tests: `tests/qq_nested_delim_{smoke,deep}.pl`,
`tests/dollar_rbracket_{smoke,deep}.pl`.
Previous session (2026-10-01, D173 — 551/551 PASS, 0 FAIL):** A seventh
real-script survey found that diamond-glob `<PATTERN>`'s pattern text
was NOT variable-interpolated at all — D164's own write-up had
claimed this matched real Perl ("the pattern text is a literal, not
variable-interpolated"), but that claim was wrong/under-verified:
real Perl always interpolates it, confirmed directly (`<$dir/*.txt>`
with `$dir="/tmp"` must glob `/tmp/*.txt`, not the literal string
`"$dir/*.txt"`). Found via a real `/usr/sbin/update-rc.d` script
using the quoted form, `<"$dpkg_root/etc/rc[S12345].d/S[0-9][0-9]
$scriptname">`, which also needed the lexer's glob-pattern safe-char
allowlist widened (it previously aborted its scan on the opening
`"`, falling back to a bare `<` token and a parse error). Fixed by
routing the (optionally quote-stripped — real Perl strips a single
surrounding `"..."`/`'...'` as pure delimiter syntax, confirmed even
the single-quoted form still interpolates) pattern text through
`Parser::parseInterpString()`, the same scanner ordinary `"..."`
literals use, in both the list- and scalar-context codegen sites.
Tests: `tests/diamond_glob_interp_{smoke,deep}.pl`.
Previous session (2026-10-01, D172 — 549/549 PASS, 0 FAIL):** Continuing the
sixth real-script survey. `last`/`next`/`redo` used as an EXPRESSION —
most commonly the trailing operand of a comma expression immediately
followed by an `if`/`unless` modifier (`$x = EXPR, last if COND;`) —
was a hard "unexpected token 'last'/'next'/'redo'" parse error; found
verbatim (the identical source line) in two real scripts,
`/usr/bin/perlbug` and `/usr/bin/perlthanks`:
`$sendmail = $_, last if -e $_;`. Fixed the parse error by adding
`last`/`next`/`redo` to `parsePrimary()` (they were previously only
reachable via full-statement dispatch), reusing the existing
`parseLastNextRedoBody()` helper. **Found while verifying this fix**:
once parseable, `last`/`next` (unlike `redo`, which already had a
case) silently did NOT actually break/continue the loop at all when
reached this way — `case NK::Last`/`NK::Next` existed only in
`emitStmt`, so `emitExpr`'s `default: return perlUndef();` fired when
the comma-expression's `NK::ArrayLit` evaluator called `emitExpr` on
them (not `emitStmt`), silently swallowing the control-flow jump
entirely and falling through to whatever code followed — a real,
silent-wrong-behavior bug, not just a parse error. Fixed by adding
matching `emitExpr` cases mirroring `emitStmt`'s identical label-
lookup logic exactly, following the same already-correct pattern
`NK::Redo`'s own `emitExpr` case used. Tests:
`tests/last_next_redo_expr_{smoke,deep}.pl`.
Previous session (2026-10-01, D170/D171 — 547/547 PASS, 0 FAIL):** A sixth
real-script survey found and fixed two genuine **compiler crashes**
plus a related interpolation bug. **D170**: a `use MODULE ...`
statement with no terminating semicolon before end-of-input made
`main.cpp`'s semicolon-scanning loop in `inlineModules()` walk one
index past the lexer's trailing `EOF_TOK` sentinel (it only ever
checked "not SEMI", never "not EOF_TOK"), so `useEnd` ended up ==
`tokens.size()` — one past the last valid index — and every
downstream `tokens[useEnd]`-based access indexed out of bounds: an
assertion-failure crash in a debug `libstdc++`, undefined behavior
otherwise. Found via a non-Perl `/usr/bin/perldoc` (a plain
shell-script placeholder on this system, not actually Perl) fed to
perlc by mistake — but the bounds bug is real and applies to any
genuinely malformed/truncated `.pl` input, which perlc must reject
gracefully, never crash on. Fixed by also stopping the scan at
`EOF_TOK`. Self-verifying test (not part of the byte-for-byte harness
corpus, following the D128 precedent):
`tests/d170_malformed_use_crash.sh`. **D171**: two defects found via
a real `/usr/bin/deb-systemd-helper` script's
`$opts{'create_links'} //= 1;`. (1) Another genuine **compiler
crash** — `||=`/`&&=`/`//=` on a hash element, array element,
deref'd hash/array element (`$ref->{k}`/`$ref->[i]`), or plain scalar
deref (`$$ref`) as the LHS: `emitLValue()` had no case at all for any
of these (only `DollarAt`/`ScalarVar`/`SymbolicDeref` were handled),
so its `default: return nullptr;` fired — and `NK::CompoundAssign`'s
short-circuit branch created its two LLVM basic blocks *before*
checking whether `emitLValue` succeeded, so the null-return early-exit
left both permanently registered with no instructions and no
terminator, an immediate LLVM verify-error crash on any of these
extremely common LHS shapes. Fixed by adding the four missing
`emitLValue` cases (reusing the same `perl_hash_lvalue_str/sv`/
`perl_array_lvalue`/`perl_deref_scalar` runtime calls the non-compound
assignment path already uses) and reordering so lvalue resolution
happens before block creation — a general, defensive fix for any
future unsupported lvalue kind too, not just these four. (2) Found
while verifying (1): a quoted hash key inside string interpolation
(`"$h{'key'}"`, `"$h{\"key\"}"`) was used as the literal,
quote-included text instead of the quoted string's value, at all four
duplicate interpolation-scanner sites that build a bareword-string key
node. Tests: `tests/compound_assign_lvalue_{smoke,deep}.pl`.
Previous session (2026-10-01, D169 + native Test::More — 545/545 PASS,
0 FAIL):** Same fifth real-script survey. Implemented `Test::More`
as a native module — the single most commonly used Perl testing/TAP
framework (found missing via
`/usr/share/doc/libdbi-perl/examples/unicode_test.pl`'s `use
Test::More;`). `ok`/`is`/`isnt`/`like`/`unlike`/`cmp_ok` (all 10
required operators)/`pass`/`fail`/`diag`/`note`/`done_testing`/
`subtest`, with real-Perl-exact TAP output (`ok N - name`/`not ok N -
name`, the `is`/`cmp_ok` got/expected diagnostic formats, `diag` to
stderr vs `note` to stdout with no-separator multi-arg joining and
per-physical-line `# ` prefixing), both the upfront-plan (`use
Test::More tests => N;`, injected as a synthetic BEGIN-time call so
`1..N` prints immediately like real Perl) and deferred-plan
(`done_testing()`) forms, the real exit-code formula
(`min(failed,254)`, or 255 on a plan/actual-count mismatch), and
`subtest`'s nested `# Subtest: NAME` header + 4-space-indented inner
TAP + single outer `ok`/`not ok` line. Scoped out: `Test::More::UTF8`,
`Test::Exception`, `BAIL_OUT`, `can_ok`/`isa_ok`/`new_ok`,
`TODO`/`SKIP`/`$TODO`, `use_ok`/`require_ok`, `cmp_deeply`, and one
narrow, verified divergence — a FAILING multi-line `subtest`'s outer
diagnostic reports the call site's line, not (as real Perl does) the
closure's last-executed line; doesn't affect pass/fail, TAP numbering,
or indentation. Tests: `tests/test_more_{smoke,deep,plan}.pl` (these
match the repo's `test_*.pl` `.gitignore` rule and need `git add -f`,
same as the pre-existing `tests/test_do_filename.pl`/
`tests/test_require_simple.pl`).
Previous session (2026-10-01, D169 — 542/542 PASS, 0 FAIL):** A fifth
real-script survey found and fixed `local $ref->{key} = val;` /
`local $ref->[idx] = val;` (localizing a hash/array element reached
through a scalar reference, single level only) being a hard
"unexpected token '->'" parse error — the pre-existing `local
$h{key}`/`local $arr[idx]` forms only ever handled a NAMED hash/array
by that exact identifier, with no path for a `->` after the base
scalar variable. Found via a real
`/usr/share/doc/libdbi-perl/examples/perl_dbi_nulls_test.pl` script's
common DBI idiom `local $dbh->{PrintError}=0;` (temporarily
suppressing DBI error reporting for the duration of a block/sub).
Fixed with a new parser branch (`src/parser.cpp`) producing two new
`NK::LocalStmt` `sval` markers (`hash_elem_deref`/`array_elem_deref`,
storing the base ref expression in the otherwise-unused `n.cond`
field) and matching `src/codegen.cpp` branches that dereference it
(`perl_deref_hash`/`perl_deref_array`) instead of looking up a named
container — everything downstream (the actual
save/restore/assign-on-scope-exit machinery) is unchanged and shared
with the existing named-hash/array forms. Tests:
`tests/local_ref_elem_{smoke,deep}.pl`.
Previous session (2026-10-01, D167/D168 — 540/540 PASS, 0 FAIL):** A fourth
real-script survey found and fixed two batches, both via a real
`/usr/bin/json_pp` script. **D167**: a genuine **compiler crash** — a
constant-string `eval "..."` whose inlined body hit a codegen-level
compile-time error (here: a parenless bareword call to an unresolved
name) threw a C++ exception while the eval's setjmp/longjmp LLVM basic
blocks were mid-construction, escaping past the code that would
normally terminate them — a hard "Basic Block ... does not have a
terminator!" LLVM verify-error crash, not eval gracefully catching a
compile error the way real Perl does. Fixed by catching the exception
inside `case NK::EvalBlock` itself (where `resultAlloca`/`endBB` are
in scope) and finishing the eval exactly like a caught runtime `die`
would, with `$@` set to the error text. Found in the same investigation:
perlc unconditionally treated ANY parenless bareword call to an
unresolved name as a hard compile error, but real Perl only does that
when the bareword has an argument (`foo "arg";`) — a bare,
argument-less name (`foo;` alone) silently auto-quotes to a string
instead when it never resolves to a sub; perlc doesn't track `use
strict 'subs'` scoping anywhere, so it now always takes the
more-permissive no-strict real-Perl behavior. **D168**: (1) a CODE
reference was unconditionally FALSE in boolean context —
`perl_is_true()`'s tag switch listed every other reference tag as
always-true but omitted `PERL_CODE_REF` entirely; (2) a much more
severe **use-after-free** found while verifying (1)'s fix let the
script progress further — several native OO "chainable setter"
methods (JSON::PP's `canonical`/`pretty`/etc., Math::BigInt's `bneg`)
returned the literal `obj` pointer instead of a clone, so a
void-context call (`$json->canonical;`, the common case for a
chainable setter) had codegen free the exact PerlValue the caller's
own live variable still pointed to — confirmed via `ref($json)`
returning garbage memory immediately after. Fixed by returning
`perl_clone(obj)` at all four such sites. Tests:
`tests/eval_string_crash_{smoke,deep}.pl`,
`tests/coderef_truthy_{smoke,deep}.pl`.
Previous session (2026-09-30, third real-script survey + D165/D166 —
536/536 PASS, 0 FAIL):** A third randomized ~54-script compile survey
found and fixed two batches. **D165**: `POSIX`'s `:fcntl_h` import tag
wasn't recognized (found via a real `dpkg-genbuildinfo` script,
`use POSIX qw(:fcntl_h :locale_h strftime);`) — added the tag plus
its `S_IS*` mode-testing predicates (`S_ISREG`/`S_ISDIR`/etc. — real
functions, not constants, despite similar `S_IS*`-vs-`S_IxUSR`
naming) and `creat()` as thin C-library wrappers, plus the two
missing constants (`O_ACCMODE`, `O_NOCTTY`) the tag needed. In the
same pass, found and fixed a companion lexer gap: `<< "EOT"` /
`<<~ "EOT"` (whitespace between `<<`/`<<~` and a QUOTED heredoc
delimiter) was a hard parse error, even though real Perl allows it
(it only forbids the *unquoted* bareword form with a space,
`<< EOT`) — found via a real `/usr/bin/linux-version` script.
**D166**: two separate parser/lexer gaps. (1) `-t FILEHANDLE` (isatty
test) didn't work at all — lowercase `t` was simply missing from the
lexer's filetest-operator character set entirely (only uppercase `T`,
for `-T` text-file test, was present), and once that was added, a
*bareword* filehandle operand (`-t STDERR`, no sigil) still wasn't
parseable since the filetest operand parser only knew `$var`/`"str"`/
`$arr[i]` shapes — found via a real `dpkg-preconfigure` script
(`-t STDERR` inside a larger boolean expression). Also fixed: bare
`-t` (no filehandle) must test STDIN specifically per real Perl, not
`$_` like every other bare filetest, and a bare filetest immediately
followed by `?` (ternary) must not try to consume the `?` as an
operand. (2) `do { ... } while/until COND` required a literal `(`
immediately after `while`/`until`, even though the condition is
really just the same unparenthesized statement-modifier form used
everywhere else — found via a real `/usr/bin/perlbug` script
(`} while !((($alt) = grep(...)));`, which starts with `!`, not `(`).
Tests: `tests/fcntl_h_{smoke,deep}.pl`,
`tests/filetest_t_dowhile_{smoke,deep}.pl`.
Previous session (2026-09-30, D164 — 532/532 PASS, 0 FAIL):** Continuing the
second real-script survey, implemented core Perl's "diamond-glob"
`<PATTERN>` syntax (`my @f = <*.md>;`, `(<callgrind.out*>)[0]`) —
`<...>` was only ever recognized as filehandle readline (`<$fh>`,
`<STDIN>`, bare `<FH>`); any non-identifier content (glob
metacharacters, paths) fell through to a bare `<` token and a
confusing downstream parse error. Found via a real
`/usr/bin/callgrind_annotate` script. Fixed in the lexer only — a
guarded second scan (only attempted where a *term* is expected, not
right after a value, so `$a < $b > $c`-shaped comparisons are
unaffected; further restricted to a safe filename/glob character
allowlist so it can't swallow an unrelated later `>` on the same
line) emits the same `TK::READLINE` token the identifier case uses;
codegen already dispatches on whether that text is a pure identifier.
Scoped out: the pattern text is a literal, not variable-interpolated
(real Perl's `<$dir/*.txt>` substitutes `$dir`; perlc's `<...>` takes
the text as-is) — document this if hit again. **Found while building
this**: scalar-context `glob()` (`while (my $f = glob(...))`, and so
also scalar-context `<PATTERN>`) was a pre-existing, serious,
**outright infinite loop** whenever at least one file matched — it
recomputed the full match list and returned element 0 on every call
instead of advancing. Fixed with a per-callsite iterator-state global
(mirroring `state $x`'s existing per-callsite-global mechanism) giving
real readdir-style one-match-per-call-then-undef-then-restart
semantics. Tests: `tests/diamond_glob_{smoke,deep}.pl`.
Previous session (2026-09-30, second real-script survey + D163 + URI::Escape —
530/530 PASS, 0 FAIL):** A second randomized ~50-script compile survey
found and fixed **D163**: a bare `;` immediately after a block-ending
statement (`if (...) { ... };`, `while (...) { ... };`, or just a
stray `;;;` run) was a hard parse error — `parseStmt()` had no
dispatch case for a leading `;` token, so the expression-statement
fallback choked on it. This is extremely common, idiomatic Perl (every
`if (...) { return X };` is this shape) — found via a real
`/usr/share/clang/scan-build-21/libexec/ccc-analyzer` compile. Fixed
with a `parseStmt()` dispatch case that swallows a run of bare `;`
tokens into a no-op `FlatBlock`, no AST growth. Also implemented
`URI::Escape` as a native module (`uri_escape`/`uri_escape_utf8`/
`uri_unescape`, default RFC3986 unreserved-set escaping, custom
string character-class patterns, scoped out: `qr//`-object patterns,
`uri_unescape`'s multi-arg list form, the `%escapes` hash export) —
found via the same survey, verified against the real installed
module. Also fixed a smaller gap found in the same pass: `File::Glob`
didn't recognize the `:globally` import tag (a special pragma-style
tag, not a real `%EXPORT_TAGS` entry in real Perl either — now a
recognized no-op, since perlc's core `glob()` already matches
`bsd_glob`'s corrected D157 behavior) — found via real `/usr/bin/
helpztags`. Tests: `tests/empty_stmt_{smoke,deep}.pl`,
`tests/uri_escape_{smoke,deep}.pl`.
Previous session (2026-09-30, fresh real-script survey + D162 —
524/524 PASS, 0 FAIL):** A randomized 100-script compile survey of real system Perl
scripts found and fixed D162, a batch of defects: (1) a genuine
**compiler bug** — `Text::ParseWords`'s scalar-context `shellwords`/
`quotewords`/`parse_line` produced an invalid LLVM module (a boxed
`PerlValue*` from `perl_array_len` passed straight into `perl_alloc_int`,
which expects a raw `i64`) — a hard compile-time "Call parameter type
does not match function signature!" error, found via a real
`/usr/sbin/pam_getenv` compile. (2) `POSIX`'s native constant-export
mechanism only recognized a handful of hand-picked tags — `:errno_h`,
`:locale_h`, `:sys_wait_h` weren't recognized at all (found via real
`dpkg-genchanges`/`dpkg-buildpackage`); added the full real-Perl tag
lists (175 constants total now) plus the real `errno()`/`setlocale()`/
`localeconv()`/`WIFEXITED`/`WEXITSTATUS`/etc. functions as C-library
wrappers. (3) Found while verifying `errno()`: `$! = N` assignment was a
separate, deeper, pre-existing bug — it never actually persisted past
the next read of `$!`, and never touched the real OS `errno` either;
fixed with a dedicated `perl_set_dollar_bang()`. Tests:
`tests/parsewords_scalar_{smoke,deep}.pl`,
`tests/posix_errno_locale_{smoke,deep}.pl`.
Previous session (2026-09-30, File::Glob/File::Which/Cpanel::JSON::XS +
D156-D161 — 522/522 PASS, 0 FAIL, 2 more skipped-by-default):** Native `File::Glob`
(`bsd_glob`, `:glob`/`:bsd_glob` tags, `GLOB_*` constants) and `File::Which`
(`which`/`where`, with real Perl's non-obvious context-sensitivity: `which`
itself returns every match in list context, not just the first; `where` in
*scalar* context returns a match count, not a path — verified against the
real installed modules, not guessed). `Cpanel::JSON::XS` aliases the
existing native JSON::PP implementation (not installed on this dev machine
— verified by cross-checking the identical script's output through the
already-real-Perl-verified JSON::PP path instead; its two smoke/deep tests
are in `tests/harness.sh`'s `SKIP_BY_DEFAULT` list and self-check rather
than diff against a real-Perl run that would itself fail to load the
module). Found and fixed seven real, mostly pre-existing defects while
building these (D156-D161; see TESTS.md for full write-ups) — most
severe: **D159**, scalar-context `split()` (`my $n = split ...`) never
worked at all (silent wrong data everywhere, an outright **segfault** at
file scope) — and **D160**, `local $ENV{KEY} = VAL` was a complete,
silent no-op (`%ENV` has no real backing hash under the codegen's usual
lookup, so the generic local-element save/restore path bailed out before
doing anything). **D161** (backtick `\$`/`\@` escaping) turned out bigger
than its original write-up guessed: investigating it found `qx(...)`
wasn't implemented at all (a hard parse error) — both are now fixed,
`qx` across every real-Perl delimiter form. Tests: `tests/file_glob_{smoke,deep}.pl`,
`tests/file_which_{smoke,deep}.pl`, `tests/cpanel_json_xs_{smoke,deep}.pl`,
`tests/split_nul_{smoke,deep}.pl`, `tests/split_implicit_underscore_
{smoke,deep}.pl`, `tests/split_scalar_context_{smoke,deep}.pl`,
`tests/local_env_{smoke,deep}.pl`,
`tests/backtick_qx_escapes_{smoke,deep}.pl`.
Previous session (2026-09-23, CGI + Term::ReadLine + missing `use` names):
`Term::ReadLine` (Stub), `CGI` (param/header/html tags), `MIME::QuotedPrint`,
`Digest` front-end, `Text::Tabs`, `FileHandle`, `IO::{Seekable,Pipe,Select,UNIX}`,
`SelectSaver`, `Fatal`, `use open qw(:std :utf8)`.
Previous session (2026-09-23, native stdlib waves 4–5 — 461/461 PASS, 0 FAIL): `Getopt::Std`,
`Text::ParseWords`, `File::Compare`, `File::stat`, `English`, `if`,
`experimental`, `HTTP::Tiny`, `version`, `autodie`, `PerlIO::scalar`.
Previous session (2026-09-22, native stdlib waves 1–3 — 439/439 PASS):
`FindBin`, `Symbol`, `IPC::Open2`/`Open3`, `IO::Handle`/`IO::File`, `Socket`,
`IO::Socket::INET`/`IP`, `MIME::Base64`, `Digest::MD5`/`SHA`.
Previous session (2026-09-21, language leftovers — 413/413 PASS, 0 FAIL):
`undef $var` (pidigits was this, not mini-gmp; `undef //` is the value),
JSON `->{k}` UAF on temporaries, Storable nfreeze wire format, `%{EXPR}`,
modifier-`if &&`, `system LIST`, `-name =>` option keys, `delete`/`exists`
on `$ref->{k}`, `splice`/`pop`/`shift @{EXPR}`, `require VERSION`,
`quotemeta`, `$^V`, native `Pod::Usage::pod2usage`, D54 `test-tsan`
`die_after_fork=0`. Previous session: remaining scoped-out surface on
Hash::Util (hashref variants, `lock_hash_recurse`, slice-assign checks),
JSON::PP (`allow_nonref`, `space_before`/`space_after`, `convert_blessed`,
`\u` decode as character strings, surrogate pairs), Text::CSV
(`quote_char => undef`, `csv()`, EOF diag 2012), Storable
(`freeze`/`thaw`/`nfreeze`/`store`/`nstore`/`retrieve` round-trip), plus
Tier-3 native modules `Try::Tiny`, `List::MoreUtils`, `Term::ANSIColor`,
`Encode`. Tests: `tests/hash_util_ref_{smoke,deep}.pl`,
`tests/json_pp_opts_{smoke,deep}.pl`, `tests/storable_freeze_{smoke,deep}.pl`,
`tests/text_csv_extra_{smoke,deep}.pl`, `tests/try_tiny_{smoke,deep}.pl`,
`tests/list_moreutils_{smoke,deep}.pl`, `tests/term_ansicolor_{smoke,deep}.pl`,
`tests/encode_{smoke,deep}.pl`. Previous session: `Text::CSV`/
`Text::CSV_PP`/`Text::CSV_XS` (all three alias one native
implementation) — `->new`, `parse`/`fields`/`combine`/`string`/
`status`, `getline`/`getline_all`/`getline_hr`/`getline_hr_all`/
`column_names`, `print`/`say`, `error_diag`/`error_input`/`SetDiag`,
and the `sep_char`/`quote_char`/`escape_char`/`eol`/`binary`/
`always_quote`/`quote_space`/`allow_whitespace`/`allow_loose_quotes`/
`blank_is_undef`/`empty_is_undef` accessors — `tests/text_csv_
{smoke,deep}.pl`. Also found and fixed **D143/D144** (see TESTS.md):
D143 is a broad, pre-existing codegen gap — OO method calls never
propagated list/scalar context into `perl_dispatch_method`, so any
context-sensitive method (Text::CSV's `fields`, DBI's
`fetchrow_array`) silently misbehaved in list context
(`join("|", $csv->fields)`, `my @f = $csv->fields;`); the fix (a new
`NK::MethodCall` case in `emitArrayPtr`) initially broke
`d75_multi_inherit.pl` by not excluding `isa`/`can`/`SUPER::`/
Math::BigInt/threads' bespoke codegen paths — caught by `make
test-all`, fixed same-day. D144 is in-memory filehandles only syncing
their backing scalar on `close()` instead of on every write (a plain
`print $fh "x"; print "[$out]";` with no close reproduces it, nothing
CSV-specific). Previous session (2026-09-20, Time::Piece/Time::Seconds
— 388/388 PASS): `Time::Piece` (`localtime`/`gmtime` scalar-context override,
`->new`/`->strptime`, accessors, `strftime`, `+`/`-`/`<=>`/`""`
overloads) and `Time::Seconds` (`->new`, `seconds`/`minutes`/`hours`/
`days`/`weeks`/`months`/`years`/`pretty`, the 9 `ONE_*`/`LEAP_YEAR`
constants) as native modules — `tests/time_piece_{smoke,deep}.pl`.
Also found and fixed **D139/D140/D141/D142** (see TESTS.md): four
generic, pre-existing defects in how blessed-object overloads interact
with `==`/`!=` ref-identity, `<=>`/`sort`'s numeric fast path, the
BigInt-guard F64 fast path, and `push`/`map` with `scalar
localtime(...)`/`scalar gmtime(...)` — none specific to Time::Piece,
just never exercised by Math::BigInt (whose own numeric-native tag
happens to sidestep all four). Previous session (2026-09-20, JSON::PP —
386/386 PASS): `JSON::PP` (`encode_json`/`decode_json`, OO
`new`/`canonical`/`pretty`/`encode`/`decode`, `JSON::PP::true`/`false`)
as a native module — `tests/json_pp_{smoke,deep}.pl`. Also fixed a
parser gap found while building it: a bareword constant like
`JSON::PP::true` used as a hash value before a comma (`active =>
JSON::PP::true,`) was silently auto-quoted as the literal string
`"JSON::PP::true"` instead of being called — see TESTS.md's JSON::PP
write-up. Previous session
(2026-09-19, Tier-1 file/data modules + D138 — 384/384 PASS): `File::Copy`
(`copy`/`move`), `File::Find` (`find`), `File::Path`
(`make_path`/`remove_tree`), `File::Temp`
(`tempfile`/`tempdir`/`mkstemp`/`mkdtemp`/`mktemp`/`tmpnam`),
`Storable::dclone`, and `Text::Wrap` (`wrap`/`fill`) as native modules
— `tests/file_copy_{smoke,deep}.pl`, `tests/file_find_{smoke,deep}.pl`,
`tests/file_path_{smoke,deep}.pl`, `tests/file_temp_{smoke,deep}.pl`,
`tests/storable_dclone_{smoke,deep}.pl`,
`tests/text_wrap_{smoke,deep}.pl`. Also found and fixed **D138** (see
below) while running the full harness against this new work, plus a
test-authoring bug in `file_temp_{smoke,deep}.pl`'s own regexes (too
narrow an alphabet for `File::Temp`'s real random suffix — see
TESTS.md). Previous session (2026-09-16):
`d113_undefined_sub_die_{smoke,deep}.pl`,
`d111_hash_flatten_{smoke,deep}.pl`,
`d112_module_scope_{smoke,deep}.pl` (+ `tests/lib/D112Leaky.pm`),
`d114_array_slice_{smoke,deep}.pl`, `d109_subst_interp_{smoke,deep}.pl`,
`d121_bare_maincolon_{smoke,deep}.pl`,
`d122_scanexports_usevars_{smoke,deep}.pl` (+
`tests/lib/D122UseVarsExport.pm`), `d116_dunder_consts_{smoke,deep}.pl`,
`d117_atof_precision_{smoke,deep}.pl`, `d118_split_limit_{smoke,deep}.pl`,
`d119_keys_deref_scalar_{smoke,deep}.pl`, `d127_amp_export_{smoke,deep}.pl`
(+ `tests/lib/D127AmpExport.pm`, `tests/lib/D127AmpExportOk.pm`),
`d129_local_paren_{smoke,deep}.pl`, `d102_die_ref_{smoke,deep}.pl`,
`d115_bare_return_list_{smoke,deep}.pl`, `d130_my_cond_{smoke,deep}.pl`,
`d131_our_nested_block_{smoke,deep}.pl`, `d101_each_scalar_{smoke,deep}.pl`,
`d103_int_overflow_{smoke,deep}.pl`, `d104_indented_heredoc_{smoke,deep}.pl`,
`d106_flat_ref_elem_alias_{smoke,deep}.pl`, `d108_string_escapes_{smoke,deep}.pl`,
`d125_pragma_nested_{smoke,deep}.pl` (+ `tests/lib/D125Pragma.pm`),
`d126_split_captures_{smoke,deep}.pl`,
`d132_bigint_f64_fastpath_{smoke,deep}.pl`,
`d133_assign_double_free_{smoke,deep}.pl`,
`d134_syscall_buf_{smoke,deep}.pl`,
`d135_int_promo_nv_{smoke,deep}.pl`,
`d110_qual_global_{smoke,deep}.pl`,
`d120_string_deref_interp_{smoke,deep}.pl`,
`d124_current_sub_{smoke,deep}.pl`,
`d128_module_error_location.sh` (+ `tests/lib/D128Broken.pm`,
`tests/d128_module_error_main.pltxt` — compile-failure diagnostics
fixtures, outside the harness corpus),
`parse_gaps_{smoke,deep}.pl`, `inmem_fh_{smoke,deep}.pl`,
`w30_sub_eval_{smoke,deep}.pl`, `or_next_{smoke,deep}.pl`,
`exporter_tags_{smoke,deep}.pl` + `exporter_slice_keys_{smoke,deep}.pl`
(+ `tests/lib/E/Tagged.pm` — Exporter mechanism, 2026-09-14),
`dynaloader_ffi.sh` (+ `tests/dynaloader_ffi_{smoke,deep}.pltxt`,
`tests/lib/auto/My/Clib/Clib.so`, `tests/lib/auto/My/Pxs/Pxs.pl` —
DynaLoader-compatible FFI, self-verifying, outside the harness corpus),
`cwd_{smoke,deep}.pl`, `sys_hostname_{smoke,deep}.pl`,
`file_spec{,_functions}_{smoke,deep}.pl`, `time_local_{smoke,deep}.pl`
(Tier-1 native modules, 2026-09-15),
`config_{smoke,deep}.pl`, `fcntl_posix_{smoke,deep}.pl`
(Config + Fcntl/POSIX/Errno native constants, 2026-09-16),
`w31_return_list_{smoke,deep}.pl`, `w23_key_expr_{smoke,deep}.pl`,
`w28_match_var_{smoke,deep}.pl`,
`w22_symbolic_deref_{smoke,deep,deep2}.pl`,
`w19_unary_plus_{smoke,deep}.pl` (survey-3 W-items, 2026-09-16),
`qr_regex_{smoke,deep}.pl`, `qr_match_list_{smoke,deep}.pl`
(qr// + list-context match captures + regex-pattern interpolation,
2026-09-16), `local_glob_{smoke,deep}.pl` (W29 `local *_`/`local $_`),
`false_bool_{smoke,deep}.pl` (booleans stringify as 1/"" like real
perl).
Skipped by default: `dbi_sqlite.pl`, `xs_ffi.pl`.

**D99, D105, D100, D107, D113, D111, D112, D114, D109, D121, D122,
D116, D117, D118, D119, D127, D129, D102, D115, D130, D131, D101,
D103, D104, D106, D108, D125, D126, D132, D133, and D134 are now fixed
(D115/D102/D129/D127/D119/D118/D117/D116/D121/D122/D113/D111/D112/
D114/D109 detailed just below; D99/D105/D100/D107 write-ups follow;
D130/D131/D101/D103/D104/D106/D108/D125/D126/D132/D133/D134/D138 write-ups
are in TESTS.md):**
- D138 (2026-09-19): `\&name == \&name` / `__SUB__ == \&name` (CODE-ref
  identity via `==`) was unreliable — `perl_num_eq`/`perl_num_ne`
  (`src/runtime.c`) compared the address of the freshly-`malloc`'d
  `PerlClosure` wrapper each `\&name`/`__SUB__` evaluation allocates,
  not the wrapped sub itself, so two refs to the same sub were `==`
  only when `malloc` happened to reuse a just-freed wrapper's address.
  Pre-existing (confirmed via `git stash` bisection against the prior
  commit), unmasked — not caused — by this session's new module work
  shifting `runtime.c`'s heap allocation pattern. Fixed with a
  `perl_ref_identity()` helper that unwraps `PERL_CODE_REF` to its
  `PerlClosure->fn` pointer before comparing; every other ref tag is
  unchanged. See TESTS.md for detail, including a companion
  test-authoring bug found the same way (`file_temp_{smoke,deep}.pl`'s
  own regexes assumed an alnum-only random alphabet; real `File::Temp`
  includes `_`, so real Perl's own output legitimately failed the
  test ~1 run in 7).
- D125/D126/D132/D133/D134 (2026-09-12, two-agent parallel session):
  see TESTS.md for full write-ups. Summary: D125 is `use`/`no` pragmas
  now parsing inside any nested scope (the whole handling extracted
  from `parseProgram()` into `Parser::parseUseNoStmt()`, shared with
  `parseStmt()`); D126 is `split` with capturing-group patterns now
  interleaving capture texts (plus a side-effect fix for the
  pre-existing hang/garbage on all-zero-width split patterns; LIMIT
  counts fields only; non-participating groups yield UNDEF, matching
  perl); D132 is `emitBinOp`'s F64 fast path no longer bypassing
  D103's BigInt-aware ops for a BigInt-tagged scalar variable (runtime
  tag-predicate guard, branch-and-PHI, non-BigInt IR byte-identical)
  plus a second 1-ULP fix (mini-gmp `mpz_get_d` truncates → exact
  decimal-string + `strtod` via `perl_mpz_get_double`); D133 is a
  pre-existing double-free in the int/float-var Assign boxed fallback
  (`freeIfOwned(rv)` then `return rv` — freed again by the statement
  context; found via a segfault while verifying D125's deep test,
  reproduces on the pre-fix snapshot); D134 is `syscall()` args now
  pushed by reference so kernel writes through a pointer argument land
  in the caller's buffer (fixes `make test`'s xs_ffi clock assertions;
  `make test` is 47/47). Found, not fixed, while writing D133's deep
- D128/D135 (2026-09-13, two-agent parallel session): see TESTS.md for
  full write-ups. D128 is parse-error diagnostics: tokens now carry
  their source file (process-wide deque filename registry; `Token`
  grows one pointer), so a parse error inside an inlined module
  reports `Parse error in <module> line N:` with the module's own
  internal line, while main-file errors keep the legacy format;
  D135 is sub-scope/bare-block int-promotion no longer pinning a
  variable to i64 storage when the scope later writes it a
  non-int-shaped value (fixpoint "provably-int-only" scan over the
  scope's writes; float-unbox or boxed-PV fallback; pure-int counters
  keep byte-identical IR). Both shipped with their own self-verifying
  test assets (D128's are compile-failure fixtures outside the
  harness corpus).
- D110/D120/D124 (2026-09-13, two-agent parallel session — the last
  three open generated-code defects; see TESTS.md for full write-ups):
  D110 makes any `::`-containing name a true cross-scope global (reads,
  writes, elements, slices, whole-container ops, `local`) via the
  runtime's process-wide glob registry, preferring module-`our` storage
  when present; D120 teaches the general `"..."` interpolation scanner
  subscripted-deref forms (`$$aref[0]`, `$$href{k}`, `@{$r}[0,1]`,
  `@$ref[1..2]`, the `@{[ ... ]}` trap idiom) via a new
  `parseSubscriptGroup` helper emitting the token-level parser's node
  shapes; D124 is `__SUB__` — `perl_call_code_ref` now tracks the
  running closure's code-ref object in a thread-local
  (`perl_get_current_code_ref`) so recursion through `__SUB__` keeps the
  closure's own captures, with named subs resolving to their own
  capture-less `\&name`-shaped ref (matching this codebase's named-sub
  model) and undef at file scope.
- Exporter/D136/D137/DynaLoader-FFI (2026-09-14): see TESTS.md for the
  full write-ups. D136 is bareword-`=>` auto-quote (real Perl quotes
  every bareword before `=>`, including its own keywords — `all => 1`,
  `sub => 2` were hard parse errors) plus bareword hash-subscript keys
  (`my @a = @{ $r->{all} };` used to die); D137 is `qw(...)` slice key
  specs spreading into individual keys/indices (`@h{qw(a b)}`,
  `delete @h{qw(a b)}` — previously one undef key lookup, silently
  empty); the Exporter mechanism makes `%EXPORT_TAGS`/`:tag`/`:all`
  imports, `&`-sigil'd export names, and `$var` exports work at compile
  time with real Exporter semantics; the DynaLoader-compatible FFI
  (phase 2) implements `dl_load_file`/`dl_find_symbol`/
  `dl_install_xsub`/`dl_error`/`bootstrap` + `XSLoader::load` natively —
  perlc-compiled modules load on demand via the `--do-lib` subprocess
  and register their boot hook under `<Module>::boot` (with real
  DynaLoader's `boot_<mangled>` names also tried). Real perlguts XSUBs
  (SV*-based) remain out of scope.
- Survey-3 + Tier-1 modules (2026-09-15, two-agent parallel session):
  see TESTS.md for the full write-up. Agent A's 12-script probe survey
  found and fixed 8 items (mixed-sigil `my (%h)`/`our (%a, $b)` lists;
  `use constant` multi-token values incl. the OOB-crash shape; `1<<5`
  mis-lex as heredoc + its inlineModules crash; arbitrary-delimiter
  `q!`/`qq!`/`tr|/|_`; `qw (` spacing; `print($fh "str")` fh-in-parens;
  `&delete()` keyword-named sub calls; Getopt::Long::Configure no-op)
  and logged 10 open items (W16/W19/W22/W23/W27–W31 — Config.pm's
  computed typeglob, W27, was the top one; the language feature is
  D192, 2026-10-15, and Config itself stays native). Agent B implemented Cwd,
  Sys::Hostname, File::Spec(+::Functions, native, all three invocation
  styles, real quirks matched), Time::Local (all 8 exports, real DST
  semantics), and fixed scalar-context `gmtime(EXPR)`/`localtime(EXPR)`
  returning the epoch.
- W-item batch (2026-09-16, two-agent session): see TESTS.md. Config
  is native (special %Config hash from a generated host-perl table +
  myconfig/config_sh/config_vars/config_re byte-identical; Config.pm's
  computed-typeglob import never runs); Fcntl/POSIX/Errno are native
  constant tables (86 probed values, real croak message, real @EXPORT
  tag sets, sysseek added); W31 single-element `return (32)`;
  W23 in-key builtin-call vs string-key disambiguation + `(not => 1)`;
  W28 `$s =~ $var` dynamic patterns; W22 symbolic deref `${"name"}`/
  `${$ref}` + `\$arr[1]` element-ref fix; W19 unary `+` + constant
  chains; qr// as a compiled-pattern value (lexer/parser/runtime tag,
  ref()=Regexp, (?^msix:...) stringification, QR-aware =~ dispatch),
  list-context non-/g match captures (groupless → (1) like real perl),
  and regex-pattern interpolation (/$name/, s/$pat/.../, qr/$var/);
  !~ stays boolean in list context. Remaining open: qr->() invocation.
- W29 + false-bool (2026-09-16): see TESTS.md. `local *_ =
  \join(...)`/`local $_ = v` work (NK::LocalGlob; global `$_` cell +
  sub-shadow saved/assigned, depth-restored; Assign-to-`$_` now syncs the
  cell), and boolean results stringify as 1/"" like real perl
  (perl_not/defined/=~ via perl_alloc_bool).
- D103/D104/D106/D108: see TESTS.md for full write-ups. Summary: D103
  is integer-overflow auto-promotion (bounded, unblessed auto-BigInt
  reusing the existing Math::BigInt/mini-gmp machinery — see TESTS.md
  for why threading a real UV type was judged too risky, and the
  `__builtin_*_overflow` fix for a related pre-existing UB bug found
  along the way); D104 is `<<~IDENT` indented-heredoc lexer support;
  D106 is D105's identical FLAT_ARRAY-ref-alias fix ported to array/hash
  *element* reads (`$arr[0]`, `$h{k}`), confirmed not to touch the
  fragile 2D compound-assign fast paths that caused D105's own segfault
  regression; D108 is `\f`/`\a`/`\e`/`\b` missing from plain
  double-quoted string literals (two separate lexer code paths had the
  identical gap). Found, not fixed, while verifying D103: **D132**
  (`emitBinOp`'s F64 fast path can bypass D103's BigInt-aware ops for a
  BigInt-tagged scalar variable — narrow, 1-ULP-only divergence).
- D101 (`src/codegen.cpp`, scalar-context `case NK::EachFunc`):
  `each %hash` in scalar context (`while (my $k = each %h)`) returned
  `perl_array_len(av)` — the [key,val] pair-array's *count* (0, 1, or
  2) — instead of the key itself. Masked in casual testing because a
  truthy 2 happens to make the loop iterate the right *number* of
  times even though every `$k` was wrong. Fixed by returning
  `perl_array_get(av, 0)` instead, which already returns `undef` for
  an out-of-range index (the post-exhaustion case) — no new runtime
  code needed. List-context `each` was already correct and untouched.
- D131 (`src/codegen.cpp` `case NK::My`, scalar/`:shared`/array/hash
  declaration branches): `our $var;`/`our @arr;`/`our %hash;` declared
  inside a nested bare `{ }` block, or textually redeclared anywhere
  (e.g. inside a sub, to bring an existing package var into scope) —
  two stacked bugs. (1) The scalar branches gated global-vs-local
  storage on `atFileScope` alone instead of `atFileScope || isOur`, so
  a nested-block `our` fell to a disconnected local alloca. (2) Once
  fixed, every repeated textual `our` occurrence for the same name was
  found to unconditionally mint a brand-new LLVM global instead of
  reusing the one already registered by package-qualified name (the
  array/hash branches already partially did this for D112, but still
  always overwrote the value on reuse even with no initializer,
  silently resetting an already-populated `our @arr;`/`our %hash;`
  back to empty). Fixed by looking up an existing global by qualified
  name first on every branch, and only resetting storage when newly
  created or an initializer is actually given.
- D130 (`src/parser.cpp` expression-context `my`-parsing;
  `src/codegen.cpp` expression-context `case NK::My` in `emitExpr`):
  `if (my @arr = EXPR)` / `if (my %h = EXPR)` — a single array/hash
  variable declared inline as an `if`/`while` condition, no
  surrounding parens — was a hard parse error; the parenthesized
  multi-variable list form (D100) and the single-scalar form already
  worked, but this in-between shape didn't. Fixed with a parser branch
  alongside the existing scalar case, plus array-length/hash-size
  return handling in the expression-context codegen case so the
  condition's truthiness matches real Perl's list-assignment-count
  semantics.
- D115 (`src/codegen.cpp` `case NK::Return` **and** its duplicate in
  `emitBlockLast`): bare `return;` in list context now yields a
  genuinely empty list instead of a 1-element `(undef)` list — needed
  fixing in *two* separate places, since `emitBlockLast` has its own
  copy of this logic for when `return` is a sub's last statement (the
  common case for a trivial `sub f { return; }`), and also needed
  `hasWantarrayOrUserCall()` extended to recognize a bare `return;` as
  something that now reads the wantarray stack (previously only
  `return LIST_EXPR` and explicit `wantarray()` triggered that). Found
  **D130** (`if (my @arr = EXPR)`, single array var with no parens, is
  a parse error) while testing — logged, not fixed.
- D102 (`src/runtime.c` `perl_die`): `die REF` / `die $blessed_obj` no
  longer loses the reference into `$@` — `perl_die` now detects a
  reference argument and assigns it directly via `perl_assign` instead
  of unconditionally stringifying, and no longer wrongly appends the
  `" at FILE line N."` location suffix to a reference (confirmed real
  Perl never does, even at top level). Verified for hashref, arrayref,
  scalarref, and blessed objects; plain-string dies are unaffected.
- D129 (`src/parser.cpp`): `local(VAR, VAR, ...) = EXPR` — parenthesized
  list-form `local`, including the single-variable case found verbatim
  in real `Pod::Usage.pm` (`local($_) = shift;`) — no longer a parse
  error. Desugars exactly like `my (...)`'s identical list form (a
  `FlatBlock` of per-variable local-decls + one list-assignment), reusing
  the existing, already-tested codegen path entirely — no codegen
  changes needed. Found **D131** (`our $var;` inside a nested block
  doesn't work correctly) while testing — logged, not fixed.
- D127 (`src/main.cpp` `extractQw()`): a `qw()`-listed export/import
  name with a leading `&`/`*` sigil (real `Pod::Usage.pm`'s `our
  @EXPORT = qw(&pod2usage);`) is now stripped before being stored or
  compared, so both default-`@EXPORT` bare-`use` and explicit
  `@EXPORT_OK` imports resolve correctly instead of falsely rejecting a
  genuinely-exported name or leaving it unreachable unqualified.
  Verified against a local fixture and the real, unmodified
  `Pod::Usage.pm`; re-verifying against the latter surfaced a new,
  separate bug once past the export issue — **D129** (`local($var) =
  EXPR;`, parenthesized single-variable `local`, is a parse error) —
  logged, not fixed.
- D119 (`src/codegen.cpp` `case NK::KeysFunc`/`ValuesFunc` in
  `emitExpr`): `scalar(keys %$href)` / `scalar(values %$href)` now
  return the correct count instead of `0` — the scalar-context cases
  only ever resolved a *named* hash variable, missing the `n.left`
  deref-hash handling `emitArrayPtr`'s identical list-context cases
  already had. List-context `keys %$href` and named-hash `keys %h` (in
  either context) were already correct and stay unaffected.
- D118 (`src/parser.cpp` split-call parsing, `src/runtime.c`
  `perl_split`/`perl_split_regex`): `split(/:/, $line, 2)`'s 3rd LIMIT
  argument was a hard parse error (only 2 args were ever consumed) —
  now bounds the field count correctly, the last field absorbing the
  remainder unsplit. Both split implementations now also trim trailing
  empty fields when LIMIT is omitted/zero (real Perl's default), via a
  shared `perl_split_trim_trailing_empty()` helper — negative LIMIT
  stays unbounded with no trimming, matching real Perl. Found a
  second, separate, pre-existing bug while testing this: **D126**
  (`split(/(,)/, ...)` — a capturing-group pattern — doesn't include
  the captured delimiter text in the result) — logged, not fixed.
- D117 (`src/runtime.c` `perl_atof_decimal`): implicit string→number
  coercion now scans the same decimal-only prefix as before (still no
  hex/auto-`0x`, matching real Perl) but hands the matched substring to
  `strtod` instead of a hand-rolled digit accumulator with a repeated-
  multiply exponent loop — confirmed diverging from real Perl on
  extreme exponents. Also now recognizes `Inf`/`Infinity`/`NaN` string
  coercion, found to be completely unhandled while designing the fix.
  Split off **D125** (found while testing this — `use`/`no` pragmas
  only parse at file top-level, not inside a nested block/sub).
- D116 (`src/parser.cpp` `parsePrimary`, `src/codegen.cpp` `emitCall`):
  `__PACKAGE__`/`__FILE__`/`__LINE__` now resolve correctly instead of
  a hard parse error — `bless {...}, __PACKAGE__` and
  `__PACKAGE__->method(...)`-style OO constructor idioms (very common
  in CPAN modules) now work. Two auto-quote contexts (`__PACKAGE__ =>
  1` and `$h{__PACKAGE__}`) needed explicit handling to keep matching
  real Perl's literal-bareword behavior there. Split off `__SUB__`
  (current-sub reference — needs real closure-capture support, not
  just a constant substitution) as **D124** — since fixed (2026-09-13).
- D121 (`src/lexer.cpp`): `$::name`/`@::arr`/`%::hash` (Perl's `main::`
  shorthand) no longer a parse error — the lexer now synthesizes the
  same token a spelled-out `main::name` would produce. Found (and
  fixed) via the 2026-09-10 CPAN-module compile survey below
  (`/usr/bin/ucfq`). Widened **D110** while verifying this: an
  undeclared qualified array/hash (not just scalar) doesn't cross
  scopes either, and more severely than scalars — whole-array/hash
  access returns nothing, not just elements.
- D122 (`src/main.cpp` `scanExports()`): now also recognizes the older
  `use vars qw(@EXPORT_OK); @EXPORT_OK = qw(...)` export-declaration
  style (no `our` prefix) that real core `File::Path.pm` itself ships
  with — previously this caused a false "not exported by the module"
  compile error for a genuinely-exported name. Found via the same
  survey, then re-verified directly against the real, unmodified
  `File::Path.pm` from a Perl install.
- D109 (`src/codegen.cpp` `case NK::RegexSubst`, new `Parser::
  parseInterpString` in `src/parser.{h,cpp}`): `s/PATTERN/REPLACEMENT/`'s
  REPLACEMENT text now supports full `$name`/`@arr` variable
  interpolation, not just `$0`-`$9`/`$&` capture refs — reuses the same
  interpolation scanner ordinary `"..."` literals already use, routed
  through the `/e` flag's existing per-match closure/capture machinery
  (refactored into a shared lambda). Only takes the new, more expensive
  path when the replacement text actually has a named-variable trigger;
  plain-text and capture-ref-only replacements (the common case) stay on
  the original fast path, untouched. Split off a narrower, harder,
  *not*-`s///`-specific remainder as **D120** (subscripted deref in any
  interpolated string, e.g. `"$$aref[0]"`) — logged, not fixed.
- D113 (`src/runtime.c` `perl_call_named_sub_checked`, `src/main.cpp`
  `inlineModules`): an undefined sub call now dies with Perl's own
  `Undefined subroutine &Pkg::name called at FILE line N.` (exit 255)
  instead of silently returning `undef`; an unresolvable `use
  Some::Module;` now errors with `Can't locate .../Module.pm in @INC`
  instead of being silently dropped; `-I`, `PERL5LIB`, and `use lib` are
  now honored in the module search path. This was the most important
  single fix in the 2026-09-10 review — it's what let three
  completely-unimplemented modules go unnoticed until a human manually
  diffed output back on 2026-09-09.
- D111 (`src/codegen.cpp` `emitArrayPtr` + `NK::AnonHash`): `my %c = %h`,
  `(%defaults, %overrides)` merges, and `{ %args, k=>v }` anon-hashref
  spreads (the `bless { %args }, $class` idiom) all silently produced
  wrong contents instead of flattening correctly — `emitArrayPtr` had no
  case for a hash-shaped node at all. Found a second, separate bug of
  the same shape while fixing this: **D119** (`scalar(keys %$href)`
  returns 0) — logged, not fixed.
- D112 (`src/codegen.cpp` `case NK::My` + `lookupVar`/`lookupArray`/
  `lookupHash`): a module's file-scope `my $counter` no longer collides
  with the main script's (or another module's) same-named variable —
  file-scope global storage is now keyed by package-qualified name
  (`Leaky::counter` vs `main::counter`) instead of a shared bare name. A
  first-attempt fix (wrapping each inlined module's tokens in a `{ ... }`
  block) was tried and rejected — see the D112 write-up in TESTS.md for
  why; named subs in this codebase resolve free variables by name, not
  via true lexical closure capture over blocks, so the wrap broke
  module-internal sub access to the module's own file-scope variables.
- D114 (`src/codegen.cpp` + new `perl_array_slice` in `src/runtime.c`):
  `@x[1..2]` / `@x[@indices]` array slices now return the full slice
  instead of one element — ported `HashSlice`'s existing dynamic-list
  dispatch to `ArraySlice` at both codegen sites.

**D99, D105, D100, and D107 are now fixed:**
- D99 (`src/codegen.cpp:4118-4149`): `my @b = @a;` no longer aliases
  `@a`'s storage.
- D105 (`src/runtime.c` `perl_promote_ref_array`, `src/codegen.cpp`
  `case NK::ScalarVar`): a FLAT_ARRAY/FLOAT_PAIR-tagged anon-array-ref
  (Stage 22/23's compact storage for `[1,2]`/`[1,2,3]`-style literals) no
  longer silently forks into two independent arrays when aliased a second
  time (via `push`, sub args, hash values, `my $y = $x`, array-to-array
  copy, etc.) — it's promoted to a real `PERL_REF_ARRAY` in place first.
  Fresh literal construction (e.g. `tests/d96_flat_row_op_assign.pl`'s
  numeric matrix rows) is untouched, so the fast path survives.
- D100 (`src/codegen.cpp` `case NK::Assign`'s `ArrayLit`-LHS branch, plus
  `While`'s condition-hoisting logic): `while (my ($k,$v) = each %h)` /
  `if ((...) = ...)` now runs its body the correct number of times *and*
  the loop variables are actually populated (two stacked bugs — see
  `TESTS.md`). Verified with a 50k-iteration stress test for the new
  per-variable alloca hoist (no stack growth from re-executing an alloca
  every loop iteration).
- D107 (`src/runtime.c` `perl_regex_subst`'s replacement-expansion loop):
  `s/PATTERN/REPLACEMENT/`'s replacement text now processes backslash
  escapes (`\\ \n \t \r \f \b \a \e \0 \$ \@`) instead of copying them
  verbatim — `s/\\/\\\\/g` used to double the inserted backslash, and
  `\t`/`\n` etc. in a replacement stayed as literal 2-char sequences
  instead of becoming the actual escape character. Found via the real
  `/usr/bin/debconf-escape` script.

**Open generated-code defects:** the three parse errors logged under
D188 are fixed. Multi-key `$h{"a","b"}` landed in `dae3c35`
(`parseHashKeySingle`). Trailing comma before `}` is **D190**.
Chained `our`/`my` is **D191**. Computed typeglob `*$name = sub {}` /
`*{$expr} = \&{expr}` is **D192** (W27). Double heredoc is **D193**.
High-precedence `|| print` is **D194**. Leading `::NAME` is **D195**.
The compile-only corpus (`make test-realworld`,
`tests/realworld/baseline.txt`) is the standing list of what real
scripts still do. The checked-in baseline is still the 2026-10-15
host run (30 scripts, 15 ok, 10 missing-module, 5 parse-error,
0 other) and still quotes the old error lines. After D193–D195:
`/usr/bin/perlbug` and `/usr/bin/perlthanks` get past the double
heredoc and stop at line 1217 (`unexpected token '^'`, `format`
picture `^<<<<`); `format`/`write` is an explicit non-goal, same
class as `/usr/bin/ucfq`'s `@<<<<<<`. `/usr/bin/splain` gets past
`|| print THITHER` and stops at line 589 (`unexpected token '&'`,
`&$olddie` — a call through a scalar code reference).
`/usr/bin/zipdetails` gets past `::CONST` / `\&::Sub` and stops at
line 2576 (`unexpected token ','`, unparenthesized
`return '', '', 0`). Those later errors are recorded, not fixed
here. Missing-module `Can't locate` results are not compiler defects
and are not harness failures. **D195 FIXED 2026-10-16** (leading
`::NAME` is `main::NAME` — see TESTS.md). **D194 FIXED 2026-10-16**
(`||`/`&&`/`// print` and standard-handle glob alias — see TESTS.md).
**D193 FIXED 2026-10-16** (two heredocs in one expression — see
TESTS.md). **D192 FIXED 2026-10-15** (computed typeglob — see
TESTS.md). **D191 FIXED 2026-10-15** (expression `our`/`my` — see
TESTS.md). **D190 FIXED 2026-10-15** (trailing comma before `}` —
see TESTS.md). **D188 FIXED
2026-10-02** (`${EXPR}{key}`/`${EXPR}[idx]` silently produced wrong
data — see TESTS.md). **D186 FIXED 2026-10-02**
(`tryEmitI1Cond`'s file-scope-global comparison fast path didn't
respect lexical shadowing, silently evaluating a loop condition
against a stale same-named outer variable — see TESTS.md). **D187
FIXED 2026-10-02** (`unlink @names;`/`unlink LIST` silently deleted
nothing for a list-producing argument — see TESTS.md). **D184+D185
FIXED
2026-10-02** (C-style `foreach (init; cond; step)` was a parse error,
and `<PATTERN>`/`glob()` didn't brace-expand `{a,b,c}` — see
TESTS.md). **D182+D183 FIXED 2026-10-02**
(bare `$+` not implemented at all, and `*{EXPR}{IO}` deref-glob form
was a parse error — see TESTS.md). **D180+D181 FIXED 2026-10-02**
(`sort({ BLOCK } LIST)` parenthesized-call form plus a single-bare-
scalar `sort` argument silently sorting empty, and `require v5.8.1;`
dotted-v VERSION form — see TESTS.md). **D179 FIXED 2026-10-02**
(`not` nested inside a tighter-binding expression like `$a && not $b`
— see TESTS.md). **D178 FIXED 2026-10-02**
(`die`/`warn LIST`, comma-separated multi-arg form, was a parse
error — see TESTS.md). **D177 FIXED 2026-10-02**
(`*NAME{IO}` typeglob slot — see TESTS.md). **D176 FIXED 2026-10-02**
(quoted heredoc delimiter with punctuation characters — see
TESTS.md). **D175 FIXED 2026-10-02**
(`$]` not implemented at all — see TESTS.md). **D174 FIXED
2026-10-02** (`q()`/`qq()`/`qx()` nested-bracket-delimiter depth
tracking — see TESTS.md). **D173 FIXED 2026-10-01**
(diamond-glob `<PATTERN>` wasn't variable-interpolated — see
TESTS.md). **D172 FIXED 2026-10-01**
(`last`/`next`/`redo` as a comma-expression operand was a parse
error, and `last`/`next` silently didn't actually jump once
parseable — see TESTS.md). **D171 FIXED 2026-10-01**
(short-circuit compound-assign LLVM verify-crash on hash/array
elements, plus a quoted-interpolation-key bug — see TESTS.md). **D170
FIXED 2026-10-01** (out-of-bounds crash on a malformed/unterminated
`use` statement — see TESTS.md). **D169 FIXED 2026-10-01**
(`local $ref->{key}`/`local $ref->[idx]` was a hard parse error — see
TESTS.md). **D168 FIXED 2026-10-01**
(CODE-ref boolean-context truthiness, plus a use-after-free in
several native OO chainable-setter methods — see TESTS.md). **D167
FIXED 2026-10-01** (constant-string `eval` compile-error LLVM
verify-crash, plus overly strict parenless-bareword handling — see
TESTS.md). **D166 FIXED 2026-09-30**
(`-t FILEHANDLE` not implemented at all, plus `do{}while/until COND`
requiring a literal `(` — see TESTS.md). **D165 FIXED 2026-09-30**
(POSIX `:fcntl_h` tag not recognized, plus `<< "EOT"` heredoc
whitespace — see TESTS.md). **D164 FIXED 2026-09-30**
(diamond-glob `<PATTERN>` syntax not recognized, plus a pre-existing
infinite-loop bug in scalar-context `glob()` — see TESTS.md). **D163
FIXED 2026-09-30**
(bare `;` after a block-ending statement was a hard parse error — see
TESTS.md). **D161 FIXED 2026-09-30**
(backtick `\$`/`\@` escaping, plus `qx(...)`/`qx{...}`/etc. not being
implemented at all — see TESTS.md). D110/D120/D124 were fixed
2026-09-13 (see TESTS.md). **D54** (tooling) **FIXED 2026-09-21**:
`make test-tsan` sets `TSAN_OPTIONS=die_after_fork=0` on the `perlc_tsan`
compile step.

**2026-09-10 real-module survey #2:** 11 more real system scripts,
targeting `Pod::Usage`, `Encode`, `File::Copy`, `Storable`, and others
not covered by survey #1. Found and **fixed D127** (`Pod::Usage`'s
`&pod2usage`-sigil export broke `scanExports()`'s match — likely
blocked more real CLI scripts than anything else found so far, since
`pod2usage()` for `--help`/`--man` is nearly universal). Re-verifying
D127 against the real, unmodified `Pod::Usage.pm` got past the export
issue and hit a new, separate bug — **D129** (`local($var) = EXPR;`,
parenthesized single-variable `local`, is a parse error) — logged, not
fixed. Also found **D128** (a parse error inside an inlined module
reports a misleading line number/no filename — diagnostics issue, not
correctness). Confirmed `File::Copy` (missing entirely, 10 real scripts
hit it) should join the Tier 1 CPAN candidate list in
`MVP_ROADMAP.md`, and reconfirmed `Storable::dclone` and the
`%EXPORT_TAGS`/`:tag`-import gap are real (both already tracked). Full
table: `TESTS.md` → "CPAN-module compile survey #2".

**2026-09-10 five-agent MVP review:** a code-reviewer/architect, three
engineers (runtime/codegen/parser depth), and a PM assessed real-world
readiness for "common CPAN modules work." Found and byte-for-byte-
verified **8 new defects (D111–D118)**; **D111–D114 are now fixed**, and
the pre-existing **D109 is now fixed too** (see above) — as is **D116**
(`__PACKAGE__`/`__FILE__`/`__LINE__`, split from `__SUB__` which is now
**D124**, since fixed 2026-09-13) and **D117** (`perl_atof_decimal` hand-
rolled float parser → `strtod`, plus now-recognized `Inf`/`Infinity`/
`NaN` string coercion — split off **D125**, found while testing D117:
`use`/`no` pragmas only parse at file top-level, not inside a nested
block/sub). The remaining open ones are D118 (`split` missing LIMIT +
trailing-empty-trim), D115 (bare
`return;` in list context), **D119** (found while fixing D111 —
`scalar(keys %$href)` returns 0), and **D120** (split off D109's
widened scope — subscripted deref in an interpolated string, e.g.
`"$$aref[0]"`, still wrong; a harder, general-interpolation-engine fix,
not `s///`-specific). Also found: no `Exporter`/`@EXPORT` mechanism
exists at all — arguably the real ceiling on "arbitrary pure-Perl CPAN
module just works," bigger than any individual defect. Full assessment,
re-ranked priorities,
CPAN-module candidate list, and critical path: **`MVP_ROADMAP.md`**
(status there needs a pass to mark D113/D111/D112/D114 done — next
step).

**Real-world module survey (2026-09-09/10):** before continuing the
synthetic-probe D-number list, compiled ~36 unmodified real Debian
system Perl scripts plus common module-usage patterns to check whether
remaining items were likely to matter in practice. Found **Getopt::Long,
Data::Dumper, and File::Basename were completely unimplemented** (higher
real-world impact than anything left on the D-list) — **all three are
now fixed** (`src/runtime.c` `perl_getopt_long`/`perl_dumper`/
`perl_basename`+`perl_dirname`+`perl_fileparse`). This pass also found
and fixed **D107**, and found (not fixed) **D110** (`$Package::var` is
not a true cross-scope global — found via `$Data::Dumper::Sortkeys`),
**D108** (plain `"..."` string literals don't recognize `\f`/`\a`/`\e`/
`\b`, found while writing D107's tests), **D109** (`s///` replacement
text not supporting arbitrary variable interpolation, found while fixing
D107), and several parser gaps (`continue {}` blocks,
nested-bracket `q[...]`, `\my %var`, `qr//` not implemented at all — see
`TESTS.md`'s missing-features list). D101 and D103 were reassessed and
demoted to lower priority: real-world code almost always uses `each` in
list context (already fixed under D100), and integer overflow at the
`2**63` boundary essentially never comes up outside bigint-specific
code. See `TESTS.md` → "Real-world module survey" for full detail.
**Fix the remaining correctness items before adding more new features.**

**Known remaining gaps (not defects in implemented code):**

| Gap | Impact | Notes |
|-----|--------|-------|
 | `format`/`write` | **Implemented (D299h)** — byte-for-byte with perl on 28 perlform/tutorial programs and `/usr/bin/ucfq`. | Raw body → `PKG::__PERLC_FORMAT__NAME` sub of `formline` calls; runtime `perl_formline` / `perl_write` with per-handle `$~ $^ $% $= $-`, top formats, `$^L`, `$^A`. |
 | `qr//` | **FIXED** — compiled regex as value type works. | Verified: `qr/pattern/` creates a Regexp value, `fileparse($path, qr/.../)` works, and `$s =~ $qrvar` matching works. |
 | `$s =~ $var` (W28) | **FIXED** — pattern in variable works via qr// value type. | Verified: `my $p = qr/hello/; $s =~ $p` correctly matches. Blocks Encode/Alias removed. |
 | Config native module (W27) | **FIXED** — Config.pm native module works. | `use Config; print $Config{osname}` works correctly. Computed-glob import (`*{$pkg::.$f}=&{$f}`) in Config::import works. |
 | Exporter tag validation + XS constants (W16) | **FIXED** — Fcntl/POSIX constants and tag validation work. | Verified: `use Fcntl qw(:seek); print SEEK_SET` works. |
 | `sub f { return (32); }` returns empty (W31) | **FIXED** — smoke tests pass, output matches real Perl. | `return (32)` now correctly yields 32. Verified: scalar, list, and element access all produce correct results. |
 | `use constant B => A + 1` (W19) | **FIXED** — constant expression RHS now correctly resolves bareword constants. | Verified: `use constant A => 1; use constant B => A + 1;` produces `A=1 B=2`. |
 | `${"opt_$x"}` symbolic deref (W22) | **FIXED** — symbolic scalar dereference by computed name works. | Verified: `${$name}` where `$name = "x"` correctly prints the value of `$x`. `${"opt_$first"}` pattern (Getopt::Std) works. |
 | `in-key auto-quote` swallows keywords (W23) | **FIXED** — hash key expressions with builtin keywords work. | Verified: `$h{lc $k}` correctly evaluates the expression as a key. |
 | `local *_ = \join(...)` (W29) | **FIXED** — local typeglob assignment works. | Verified: `local *$_ = \join(...)` correctly localizes and restores `$_`. |
 | `eval "sub $name() { ... }"` (W30) | **FIXED** — runtime sub-defining string eval works. | Verified: `eval "sub MyConst() { 42 }"; MyConst()` returns 42. |
 | `*$x{IO}` not parsed | **FIXED** — `*{EXPR}{IO}` now works. | `perl_resolve_glob_io` updated to use `perl_glob_get_io` which handles STDOUT/STDERR/STDIN specially. `ref()` returns "GLOB" instead of "IO::File" (cosmetic). |
 | Full XS (perlguts XSUBs) | **Low** — DynaLoader FFI works; only real perlguts XSUBs blocked. | DynaLoader-compatible FFI (`dl_load_file`/`dl_find_symbol`/`dl_install_xsub`/`bootstrap`/`XSLoader::load`) implemented. Loading genuine perlguts XSUB modules compiled against real perl headers requires SV-ABI emulation layer. See `docs/xs_ffi_design.md` for details. |
 | Complex CPAN OO / advanced `our` | **FIXED** — basic OO and chained `our` work. | `our ($a, $b)`, `our $x; our $y`, chained `our` expressions all work. Niche patterns (Dh_Lib.pm) untested. |
 | `eval`/`do` at runtime | **Final design** — dynamic `do FILE` / `eval EXPR` / runtime `require` launch `perlc --do-lib`/`--eval-lib` + `clang-22` through `/bin/sh` and `dlopen` the result. | Decided; not open. Constant evals compile in-process (`docs/do-eval-options.md`). A binary that hits a dynamic `do`/`eval` needs perlc + clang-22 + `/bin/sh` + a writable `/tmp` on the target. |
| Auto-parallel `map`/`foreach` | **Landed** — closed-body Stage 45/46 (`autopar`, `mappar`, `sortpar`, …). | `docs/opt_strat.md`. Arbitrary blocks stay sequential by design. |
| Tied arrays / hashes | **Implemented (D284)** — element FETCH/STORE, FETCHSIZE/STORESIZE, PUSH/POP/SHIFT/UNSHIFT/SPLICE, EXISTS/DELETE/CLEAR, FIRSTKEY/NEXTKEY/SCALAR, UNTIE. | DESTROY runs at scope exit for a non-escaping lexical (D286), else on `untie`. |
| `pidigits.pl` vs perl | **PASS** — was `undef $s` not clearing accumulator, not mini-gmp. | No remaining gap. |

## Build & test

`make` and `make all` build `./perlc` and do not run tests
(`.DEFAULT_GOAL` is `all`). `make help` lists every target. Full
workflows, success lines, skips, and `./perlc` flags are in README.md
→ "Build and test" and TESTS.md → "Gate".

```bash
make                 # ./perlc only (g++ 15 + LLVM 22). Default goal.
make test            # 4 assertion programs, exit code only (do/require/DBI/XS)
make test-all        # harness vs real perl — mandatory pre-commit gate
make test-smoke      # harness, *_smoke.pl only
make test-assertion  # the 4 assertion programs, diffed vs perl
make test-realworld  # compile-only system-script corpus; always exit 0; not a gate
make test-tsan       # ./perlc_tsan on threads.pl threads_atomic.pl destroy.pl
make test-tsan-full  # ./perlc_tsan on tests/*.pl except DBI/XS
make test-valgrind   # memcheck; skips DBI/XS; SIGILL on this host is environmental
make test-opt2       # full diff gate at perlc -O2 (digit 0-5)
make test-opt-matrix # full diff gate at -O0, -O2, -O3
make bench           # bench/bench.sh; BENCH_ARGS='-n 3 bench/nb.pl'
make bench-regress   # the perf gate: regress.sh vs bench/baseline.csv (>10% slower = FAIL)
make clean
make preflight       # fail loudly (before compiling) if clang/LLVM majors drift from their pins
```

**Environment gate.** `tools/envcheck.sh` pins the oracle perl (`≥ 5.44.0`,
matched by `$]`) and the clang/LLVM majors, and is called by every test entry
point and as an order-only prereq of the build (`make preflight`) — a wrong
toolchain aborts loudly instead of producing a silent wrong gate. The LLVM
`-I` path is derived from `llvm-config-22 --includedir`, not hardcoded. Perl is
`$PERL` (default `perl`); the toolchain majors are `CLANG`/`CLANG_MAJOR`
(`clang-22`)/`LLVM_EXPECT`/`LLVM_CONFIG` (`llvm-config-22`). Optional perl
modules that are not installed SKIP (never FAIL). See
`docs/environment.md` for the full minimum-viable-environment spec.

A machine that does not ship clang-22 / llvm-22 system-wide can install a
self-contained, user-owned prefix with `tools/install_toolchain.sh <dir>` and
then `source <dir>/llvm22-env.sh` before building (no sudo, no change to apt
config; `--method {auto|apt|pool}` selects apt-download vs. the apt.llvm.org
pool fallback, and Linux Mint's `UBUNTU_BASE` is detected automatically);
`make` then links against that prefix. A system-wide install short-circuits
the installer.

`./*perlc* foo.pl -o out` - no `-O` means level 0, bare `-O` means 1 -
`--emit-ir` · `--emit-bc` · `-g` · `-pm` · `-I` · `-v`

Every fix ships a **smoke + deep** test compared against real Perl.

## Architecture (short)

- **PerlValue** (48 bytes, 16-aligned): tag + flags + union + matchpos +
  blessed_class + slen (NUL-safe strings, D85) + pad. Tags include
  FLAT_ARRAY (10), FLOAT_PAIR (13), BIGINT (17).
- **Stable `PerlValue*`** identity for refs, closures, `local`, shared vars.
- **Unboxing:** i64 / f64 locals, FLAT_ARRAY, FLOAT_PAIR, AST inliner,
  DerefAV cache. Fast paths are the historical source of silent-wrong-data
  bugs — new unbox paths need a byte-for-byte deep test.
- **Optimization stages (34–42):** de-boxing, flat-kernel dual-emit,
  packed rows, staged numeric fast paths — every stage gated by
  `PERLC_OPT_DISABLE=<stage>`; see `docs/optimization_findings_2026-11-05_landing.md`.
- **threads::shared:** acquire/release + lock-free 16-byte CAS on int/float
  RMW. See `THREADS_SHARED_ATOMIC.md`.
- **`do FILE`:** re-invoke `perlc --do-lib`, `dlopen` into the host runtime.
- **string `eval EXPR`:** constant strings without new subs are inlined.
  Dynamic / sub-defining strings compile via `--eval-lib`; the caller dumps
  in-scope `my` cells into an eval pad so the compiled string aliases them.

Source (2026-11-30): `lexer.cpp` (1.5k), `parser.cpp` (7.6k),
`codegen.cpp` (23k), `runtime.c` (22k), `native_stdlib.c` (2.6k),
`main.cpp` (2.6k), `mini-gmp.c`.

## Implemented (summary)

Scalars/arrays/hashes, slices, autoviv, refs, postfix deref; operators
including `and`/`or`/`xor`, bitwise, compounds; subs, closures, `wantarray`;
regex `i/g/s/m/e/x`, `s///`, `tr///`, named captures; `eval { BLOCK }` and
string `eval EXPR` (outer `my` via eval pad); `use v5.xx` / `use feature
'signatures'`; sub signatures (`sub f($x, $y=0, @rest)`); prototypes
(`$ @ % & _ ; ()`), `goto LABEL` / `goto &NAME`; typeglob `*name` stringify,
`*alias = \&sub`, and computed `*$name = sub {}` / `*{$expr} = \&{expr}`
(D192); bare filehandles (`open LOG`, `print LOG`, `<IN>`);
UTF-8 `:utf8`/`:encoding(UTF-8)` open/binmode layers and `use utf8` source
encoding; diamond `<>` / `<ARGV>` / `$ARGV`; `__DATA__`/`__END__` + `<DATA>`;
`unshift @{EXPR}`; `exists $h{a}{b}`; POD skip; OOP (`bless`, `SUPER::`,
`AUTOLOAD`, `DESTROY`, `use overload`); `local`/`state`/`our`; scalar
`tie`/`untie`/`tied` (FETCH/STORE/UNTIE) and tied handles
(PRINT/PRINTF/CLOSE/UNTIE), tied arrays and hashes (D284);
undeclared package `@name`/`%name` (no strict); file I/O, file tests, `stat`/`glob`; List::Util, POSIX
floor/ceil/fmod/strftime, Scalar::Util, Carp, Time::HiRes, `pack`/`unpack`;
Getopt::Long, Data::Dumper, File::Basename (2026-09-09 — see TESTS.md's
"Real-world module survey"); File::Copy, File::Find, File::Path,
File::Temp, Storable::dclone, Text::Wrap (2026-09-19); JSON::PP,
Time::Piece, Time::Seconds, Text::CSV, Text::CSV_PP, Text::CSV_XS,
Hash::Util (2026-09-20); Storable freeze/thaw, Try::Tiny, List::MoreUtils,
Term::ANSIColor, Encode (2026-09-20); Pod::Usage (2026-09-21);
FindBin, Symbol, IPC::Open2/Open3, IO::Handle/IO::File, Socket,
IO::Socket::INET/IP, MIME::Base64, Digest::MD5/SHA (2026-09-22);
Getopt::Std, Text::ParseWords, File::Compare, File::stat, English, if,
experimental, HTTP::Tiny, version, autodie, PerlIO::scalar (2026-09-23);
Term::ReadLine, CGI, MIME::QuotedPrint, Digest, Text::Tabs, FileHandle,
IO::Seekable/Pipe/Select/UNIX, SelectSaver, Fatal, open pragma (2026-09-23);
File::Glob (`bsd_glob`, `GLOB_*` constants; 2026-09-30);
File::Which (`which`/`where`; 2026-09-30);
Cpanel::JSON::XS (aliases the native JSON::PP implementation — real Cpanel::JSON::XS isn't installed on this dev machine, so verified by cross-checking the identical script's output through the already-real-Perl-verified JSON::PP path instead; 2026-09-30);
URI::Escape (`uri_escape`/`uri_escape_utf8`/`uri_unescape`; 2026-09-30);
Test::More (`ok`/`is`/`isnt`/`like`/`unlike`/`cmp_ok`/`pass`/`fail`/`diag`/`note`/`done_testing`/`subtest`; 2026-10-01);
`syscall`; **process/IPC:** `fork` `wait` `waitpid` `kill` `exec` `exit`
`pipe` `getppid` `getpgrp` `setpgrp` `setsid` `umask` `getuid` `getgid`
`geteuid` `getegid`; **sockets:** `socket` `bind` `listen` `accept` `connect`
`send` `recv` `shutdown` `getsockname` `getpeername`; `sysopen` `sysread`
`syswrite` `flock`; `vec`; 4-arg and 1-arg `select`; `fcntl`; `ioctl`;
`POSIX::dup`/`dup2`; live `%SIG` (Unix signals deferred to safe points,
plus `__WARN__`/`__DIE__`); `$?`; Math::BigInt; threads + threads::shared.

`getuid`/`getgid` are provided as bare names (Perl keeps them in POSIX.pm).

## Docs

| File | Role |
|------|------|
| `README.md` | User-facing |
| `CLAUDE.md` | This file — project state + agent workflow |
| `TESTS.md` | Test policy + open items |
| `MVP_ROADMAP.md` | 2026-09-10 multi-agent MVP assessment + CPAN-module plan |
| `THREADS_SHARED_ATOMIC.md` | Shared-scalar atomic memory model (landed) |
| `SHARED_ARRAY_HASH_ATOMIC_DESIGN.md` | Lock-free shared array/hash ops — design draft; correctness landed with mutexes (D297), lock-free is an optimization |
| `docs/mvp_blockers.md` | **Authoritative MVP blockers list (#1–#10)** — the work to complete before MVP. Re-verified against the live tree. |
| `docs/use_if.md` | `use if` / `no if`: what perlc evaluates at compile time, what is frozen from the build machine, and the differences from perl |
| `docs/optimization_findings_2026-11-04.md` | Perf round 1: methodology, O-matrix, profiles, item 1/3/4 landings |
| `docs/optimization_findings_2026-11-04_round2.md` | Perf round 2: root causes E1–E6, measured experiments, landing queue |
| `docs/optimization_findings_2026-11-05_landing.md` | The landing record: stages 38–42, E3/-flto, current headline numbers, open follow-ups |
| `docs/mbs_memory_analysis.md` | Memory analysis behind the mbs (Mandelbrot) workload |
| `docs/llvm_optimization_analysis.md` | LLVM-level optimization analysis |

Historical defect write-ups (D1–D98) live in git, not in-tree.

## Agent workflow

- **Session startup — reconcile with the remote first.** Every session must start from a known-consistent state: `git fetch`, then compare with `git log --oneline origin/main..main` and `git status`.
  - **Local behind remote** (remote has commits you lack): fast-forward `git merge --ff-only origin/main` (or `git reset --hard origin/main` if you have nothing uncommitted), so you build against the real HEAD.
  - **Local ahead / diverged** (you have commits the remote lacks that aren't a fast-forward): **do not** overwrite the remote. Raise a GitHub issue to track the divergence, keep your work local, and only merge/reconcile before pushing.
  - Never start compiler work on a tree that isn't in sync with `origin/main`, and re-read `docs/mvp_blockers.md` + this file against the reconciled state — a stale tree makes the blockers table point at the wrong line numbers.
- Do not commit unless asked.
- Gate: `make test-all` before any commit that touches the compiler.
- `make clean && make` after pulling — object files have been left stale before.
- Do not grow the AST for new builtins: route `Call` → `perl_*` like `syscall`/`fork`.
