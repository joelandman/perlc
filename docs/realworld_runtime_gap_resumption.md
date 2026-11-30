# Resumption memory: real-world RUNTIME correctness (MVP item 4)

_Written 2026-11-08. This is a handoff for whoever resumes the four runtime
byte-for-byte gaps. It records the current state, the exact gaps with their
root causes (the hard-won part that would otherwise have to be re-derived), and
the highest-leverage fix approach. It is NOT a task list to finish now._

## How to read this

perlc must match real Perl **byte-for-byte on combined stdout+stderr**. The
runtime survey is `tests/realworld/run_compare.sh` (compile-only cousin is
`run.sh` / `make test-realworld`, which never executes a binary). The versioned
outcome lives in `tests/realworld/last-compare-report.txt` (regenerated with a
fresh timestamp by the runner) and `tests/realworld/baseline-compare.txt` (the
regression baseline).

## State at handoff

The current open list is TESTS.md, "Open after D276", HEAD `904ba0b`
(2026-11-11). `make test-all` is 754/754, then `D271_OK`, `D276_OK`,
and `D259_OK`. Curated `pod2text`, `pod2man`, and `pod2html` match
perl. Runtime `require` runs the file (D273). Scalar `FETCH`/`STORE`
landed 2026-11-30 (D277). `Encode` and `parent` stay on the pragma skip list.
Do not execute `Encode.pm`.

The paragraphs below this one are the 2026-11-08 snapshot (HEAD
`7df4f3b`) and the root-cause notes from that handoff. D215–D276
landed on top of it. Where those paragraphs still say a gap is open
(`require` does not execute, `pod2html` fails, `delete $$` and
`push =>` are open, `./perlc -g` fails verify), trust TESTS.md.

- 2026-11-08 tree was clean at `7df4f3b` (D214: the runner + gate). The fixes described as reverted in the sections below were the pre-D215 attempts. D217 re-landed symmetric `qw`. The other three (`delete $$`, `push` fat-comma, `Encode->getEncoding`) stayed reverted.
- Gate: **HOLD** (no gate=1 failure, no regression vs baseline).
- Metric (31 entries): pass=3, fail-runtime=4, skip-safe=22, skip-missing=2.
  compile-rate=**100%** (29 non-missing), runtime-correct=**42.9%** (3/7
  runnable), mvp-pass-rate=**10.3%** (3/29).
- gate=1 (must pass, trips the gate if any fail): `json_pp`, `shasum`,
  `debconf-escape` — all **pass**.
- gate=0 (tracked capacity gaps, NOT hard-gated): `piconv`, `pod2text`,
  `pod2man`, `pod2html` — all **fail-runtime**.

## The four runtime gaps and their root causes

Every gap sits behind one or two *foundational* interpreter gaps, not a missing
single feature.

### piconv (was: `Encode->getEncoding` missing)
- **Was fixed then reverted:** the `Encode->getEncoding` method dispatch in
  `src/runtime.c` (`perl_encode_call`, dispatch at the `obj->sval == "Encode"`
  arm) was missing — it now emits `piconv: unknown scheme:` instead of the old
  `Can't locate object method "getEncoding"`. Also added the `enc_is_known`
  helper + the `getEncoding` arm in the dispatch guard. (All reverted; the tree
  is clean.)
- **Current blocker:** `$scheme` comes out empty at the `die "$name: unknown
  scheme: $scheme"` path (line 122). Root cause is the **`do { if/else }`
  block-value codegen gap** below — piconv sets `$scheme` with a `do { if … }`
  block, and perlc returns that block's value as undef/empty.

### pod2text / pod2man / pod2html (Pod trio)
- **D216 fixed the cross-function `my` capture** on the `--do-lib` path.
  A file-scope `my` (`Pod::Text`'s `my ($NBSP, $SHY)`, same shape in
  `Pod::Man`) used from a named sub, including `s{$NBSP}{...}`, verified
  as `Referring to an instruction in another function!` (`%NBSP = load ptr,
  ptr %g.NBSP`) because the do-lib slot was an alloca in `__perlc_do_run`.
  The slot is a module-level global now; the cell is still the D58
  registry value. A normal (inlined) compile already used a global, and
  the simple `sub g { return $X }` case already worked.
- **D215 fixed the `do { if/else }` block-value gap.**
- **D217–D231 (2026-11-09):** `qw/.../` compiles. `Pod::Simple` is off
  the pragma skip list. `use Pod::Simple; Pod::Simple->new` matches
  perl (`$VERSION` 3.48, `ref` Pod::Simple, `expand_verbatim_tabs` 8,
  no extra stderr). `Pod::Text` and `Pod::Man` stay skipped.
  `delete $$self{key}` and `push`/`unshift` fat-comma are still open,
  and `perl_tie` does not install PRINT magic, so a parse that writes
  through `Pod::Simple::TiedOutFH` is not covered by the constructor
  check.
- The Pod module tree (Pod::Simple + Text + Man + HTML, ~5k lines, closures,
  refs, shared lexicals) is deep; every fix surfaces 2–3 more. Judged out of
  scope for a single session.

## The block-value codegen gap — highest leverage, foundational

**Symptom:** `do { scalar }` returns its value, but `do { if (cond) {…} else
{…} }` (and any block whose last statement is an if/else, e.g. an anon-sub
return) returns **undef/empty** instead of the taken arm's value. Verified
deterministic: `do { if(1){"a"} else {"b"} }` → empty on 30/30 runs.

**Root cause:** `CodeGen::emitBlockLast()` (`src/codegen.cpp`) handles a trailing
`NK::If` by calling `emitStmt`, which emits the if/else via a **merge block with
no value** — it never captures the taken arm's value into the block's result.
`do { }` in expression position routes through `emitBlockLast`, so the value is
lost. (Confirmed this is **pre-existing**: on clean HEAD the isolated test
reproduces empty; my reverted changes never touched `emitBlockLast` or the
if/else merge.)

**Where the fix goes:** `emitBlockLast()` — add an arm for a trailing
`NK::If` that captures each arm's last-expression value into an entry-block
alloca (which dominates the merge block, so it's safe to phi/select) and selects
the taken one at the merge. `createEntryAlloca()` (`src/codegen.cpp`) already
places allocas in the function entry block; a per-call capture flag member on
CodeGen decides whether a trailing-if should capture (null in the common case
where an if is a bare statement and its value is discarded).

**Why this one first:** it is the single highest-leverage move — it unlocks
piconv's remaining gap AND provides the largest wedge into the Pod trio (which
also needs the cross-function `my`-lexical capture, but the block-value fix
clears the `do { }` idiom in parallel). It is a core change with regression
risk, so do it deliberately with the full `make test-all` (must stay 0 FAIL) +
the real-world gate after.

## The four fixes that were made, then reverted (for this clean handoff)

All are reverted; the tree is at clean HEAD. (The stash that once held them was
popped and the tree then `git checkout -- .`-reverted, so they are NOT recoverable
now — the four fixes are described in full in this doc's list so a clean re-fix is
straightforward if wanted.)

1. `qw/…/` single-char delimiter nesting — `src/lexer.cpp` (a guard so a
   delimiter-char inside the body didn't abort the nesting scan). This was
   crashing **every** Pod module compile.
2. `delete $$ref{key}` / `$$ref[i]` double-sigil — `src/parser.cpp`
   (`parseDelete`): the second `$` had to be skipped *before* reading the name.
3. `push`/`unshift` bareword `=>` (fat-comma) — `src/parser.cpp`: the
   arg-separator loops accepted only `COMMA`; added `FATARROW` so
   `push(@a, alt => 1)` parses. Fat-comma already worked in hash literals and
   as statements; only list-operator arg lists missed it.
4. `Encode::getEncoding` dispatch + `enc_is_known` helper — `src/runtime.c`.

## Gotchas learned while working here

- **Stale binaries.** The `perlc` binary in the repo can be built from older
  sources; a test that "worked once then broke" is usually a rebuilt binary,
  not nondeterminism. `run_compare.sh` rebuilds perlc itself. To prove a bug is
  pre-existing, `git stash` the working tree, rebuild at clean HEAD, and
  re-run in isolation.
- **The em-dash `—` breaks the `edit` tool** and multi-line Python heredocs. Use
  `python3` with explicit `\n`-joined strings, or match minimal unique anchors.
- **Gate mechanics:** `run_compare.sh` trips the gate on any gate=1 non-pass or
  any regression from `baseline-compare.txt`. `COMPARE_BASELINE_UPDATE=1`
  refreshes the baseline; leave it off unless you intend to lower the bar.

## Recommended next move

**D215 landed (2026-11-08).** `emitBlockLast` now captures a trailing
`if`/`unless` (taken arm, or the last false condition; `unless` yields the
original condition). `make test-all` is 644/644 after D216.

**D216 landed (2026-11-08).** The cross-function file-scope `my` capture
is fixed on the `--do-lib` path (`do`/`require`): the slot is a
module-level global again, and the PerlValue still comes from the D58
registry. The inlined (non-`do`) compile already used a global.

**D217–D257 landed (2026-11-09).** `make test-all` is 718/718. Symmetric `qw`, the Pod::Simple
use-chain, and `Pod::Simple->new` match perl
(`tests/d227_pod_simple.sh`). `Pod::Text` and `Pod::Man` compile and
are inlined. The small NAME-section samples match perl, including
Pod::Man's UTF-8 coding line and Pod::Text `output_string`
(`tests/d257_pod_text_string.sh`). The coding line depends on
`require Encode` being true: Encode.pm is in archlib, which D254 adds
to the runtime search after `-I` and `PERL5LIB`. The require does not
run the file. `Encode::encode` for the ASCII sample is the existing
native function, reached because STDOUT has no UTF-8 PerlIO layer, so
Pod::Man's `ENCODE` flag stays on.

Tied handles call `PRINT` / `PRINTF` / `CLOSE` / `UNTIE`. `$$$name`
is a nested scalar deref, so `TiedOutFH`'s `$$$it .= $x` updates the
caller's scalar. Scalar `FETCH` / `STORE` are still absent.
`$hash{key}++` still does not stick.

**D258 (2026-11-10).** `make test-all` is 720/720. The formatted Pod::Text page matches
perl (`tests/d258_pod_text_fmt.sh`): `L<Widget|Widget>` prints
`Widget`, the width-40 wrap breaks where perl breaks, `=item` text
is indented, and `=back` restores the margin so the following
verbatim block and paragraph match. The pieces are named-unary
`ref`, in-place `s///` on an element lvalue, pattern interpolation
in an expression-level bare `s///`, a one-element `foreach` that
aliases the cell, `(LIST)[i]` as a one-index list slice, scalar
context for `(LIST)->[i]`, and `@$ref = LIST`.

**D260 (2026-11-11).** `Encode->getEncoding` is native. The curated
`piconv -f ascii -t ascii` run (stdin `abc`) matches perl
(`tests/d260_piconv.sh`). An unknown name is undef. `\*STDIN` is
readable through `<>`. `Encode` stays on the pragma skip list.

**D261–D271 (2026-11-11).** The Pod survey scripts match perl.
`Getopt::Long::config` returns 1. Host `@INC` is searched after `-I`.
`"${name}"` interpolation ends at the brace. A constant
`eval "require HTML::Entities; 1"` loads the module in the parent.
`for my $h (@{ $rows }, [0])` flattens in list context, a
still-negative store dies catchably, and a non-float pair-slot read
is numified, so `build_index` nests the second heading.
`\$self->{output}` aliases the element, which is the page body.
`src/config_data.h` was regenerated on this host (`perladmin`
`joe@marvin.(none)`), so the mailto line matches. STDOUT follows
perl's buffering, including under `stdbuf`. `make test-all` is
746/746, then `D271_OK` and `D259_OK`.

**D272–D276 (2026-11-11).** Arrow `++`/`--` mutates the element, and a
numeric string numifies (`"3"++` is 4). A runtime `require` runs the
file once via `--do-lib` and dies when the file is missing or false.
`$obj->VERSION($need)` checks `$VERSION`. The dyn-sub table grows past
256. `./perlc -g` verifies. `make test-all` is 754/754, then
`D271_OK`, `D276_OK`, and `D259_OK`.

**D277/D278 (2026-11-30).** Scalar `FETCH`/`STORE` landed (D277:
`PV_FLAG_TIED`, object in `_pad_reserved`, read refresh +
`perl_assign` STORE). Undeclared package `@name`/`%name` resolve to the
package global (D278). `src/config_data.h` was regenerated on this host.

Still open, and written out in TESTS.md ("Open"): tied arrays/hashes;
the context bugs logged after D280 (`return reverse` in scalar context,
`\&$name` in list context, `scalar(f())` in a list); the D215
`unless (my)` leak and value-position `do { return }`; Encode's own subs
and `find_mime_encoding` (`Encode` stays a pragma; do not execute
`Encode.pm`); `parent` stays skipped. Do not start the logged survey
divergences (hash-slice `delete`, Getopt bundling, unqualified
`$VERSION`, failed-`opendir` `defined`, 3-level `exists`, Stage 36
string pair-bind, `\$a[-1]` on an empty array) unless a survey script
prints them. Perf follow-ups stay in the 2026-11-05 landing doc.

Do not refresh `tests/realworld/baseline-compare.txt` unless
`COMPARE_BASELINE_UPDATE=1`. Do not stage
`tests/realworld/last-compare-report.txt`.
