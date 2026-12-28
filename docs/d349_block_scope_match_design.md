# D349 — block-scope match-variable restore (DESIGN / RESEARCH, DEFERRED)

**Status: DEFERRED — marked IMPORTANT to pick up later.** Researched and
scope-mapped 2026-12-28 after D354 (commit `a1a33c0`). No code written. The
gap is real and confirmed against perl, but the fix is the largest and
riskiest of the current queue and carries a performance-design sub-problem,
so it is deliberately deferred to a focused effort rather than rushed.

---

## 1. The gap

perl saves/restores the regex match state (`$1`..`$n`, `$&`, `` $` ``, `$'`,
`%+`) at **every block-scope exit** — bare, `if`/`unless`/`else`, `while`/
`until`, `foreach`, `do`, and nested blocks. perlc (D348, commit `ca7b41d`)
saves/restores match state only at **sub and eval boundaries**, so a match
made inside a block body LEAKS to the code after the block, where perl
restores the outer state.

D348's machinery (`perl_match_save` / `perl_match_restore_to`,
`instrumentMatchSaveRestore`, gated on `scanMatchGlobalUse`) is sound and
reusable; what is missing is the **block-scope** instrumentation.

### Confirmed perl semantics (oracle probes, perl 5.44)

Probe A (`p_sem_blk.pl`) — every block kind restores, `$&`/`$1`/`%+` included:

```perl
use strict; use warnings;
"abc" =~ /(b)/; my $o=$1;
if (1) { "xyz" =~ /(y)/; }                       print "1 if: $o==$1\n";
{ "xyz" =~ /(y)/; }                               print "1 bare: $o==$1\n";
my $c=0; while ($c<1) { $c++; "xyz" =~ /(y)/; }   print "2 fallthrough: $o==$1\n";
$c=0; while (1) { $c++; "xyz" =~ /(y)/; last if $c>=1; }  print "3 last: $o==$1\n";
foreach my $i ("xyz") { $i =~ /(y)/; }            print "5 foreach: $o==$1\n";
{ { "xyz" =~ /(y)/; } }                           print "6 nested: $o==$1\n";
```
Result: every case prints `$o==$1` (i.e. `$1` restored to `b`).

Probe B (`p_sem_nest.pl`) — the subtle nesting/control-flow rule:

```perl
"OUT" =~ /(O)/; my $outer=$1;
while (1) {
    "AAA" =~ /(A)/;          # match A -> $1=A
    if (1) { "BBB" =~ /(B)/; last; }   # match B -> $1=B, then last
}
print "A last-in-if: $1\n";  # perl: O  (NOT A)
```
Result and rule:
- `last`/`next` made inside a block NESTED in a loop body restore all the way
  to the **innermost enclosing LOOP BODY's entry depth** (case A: `$1=O`, the
  loop-body-entry state — not `A`, the if-entry state). I.e. the control-flow
  jump unwinds every block scope between the jump and the loop body, and
  restores the loop body's snapshot.
- Each `last` in nested loops restores to ITS OWN loop's body depth (case C:
  `$1=O`).
- A match after the loop is unaffected (case D: `$1=Z`).

---

## 2. Existing machinery (D348, reusable)

- `src/runtime.c`:
  - `MatchSnap` struct (deep clone of `perl_captures_[1..N]`, the `%+` hash,
    and the `$&`/`` $` ``/`$'` strings).
  - `perl_match_save(void) -> int` — pushes a snapshot, returns its depth
    (`s_match_n` before increment).
  - `perl_match_restore_to(int depth)` — frees every snapshot above `depth`,
    applies the one AT `depth`, sets `s_match_n = depth` (consumes it). LIFO;
    repeated save/restore at the same depth reuses the slot (no leak — the
    applied snapshot's captures become the live ones and are re-cloned on the
    next save).
  - `perl_match_free_all()`.
- `src/codegen.cpp` `instrumentMatchSaveRestore(Function*)` (D348): at sub
  entry allocates a `match.depth` slot + `perl_match_save()`; before every
  `ReturnInst` emits `perl_match_restore_to(depth)`. Gated on
  `matchAmpNeeded_ || matchCapsNeeded_` (set by `scanMatchGlobalUse`).
- `perl_die` unwinds the match stack to the catching eval's depth (D348).

The stack is LIFO, so block-scope save/restore COMPOSES with D348: a block
save sits above the sub save; a sub return restores to the sub depth (unwinding
the block save); a block fall-through restores to the block depth.

---

## 3. Full scope map (why this is large)

Block/control-flow emission is spread across **two code paths**:

- `CodeGen::emitStmtInner` (statement context):
  - `NK::Block` (bare block — emitted as a run-once loop with
    `loopExits_`/`loopContinues_`/`loopRedos_`/`loopLabels_` stacks).
  - `NK::If` — has SPECIAL paths that each need care: `ifValueSlot_`
    (`emitIfAsValue`, value position), `tryEmitFkIfConvert` (flat-kernel
    if-conversion), and the branch-hoisting logic (`hoistedCondPv` etc.).
    Branches live in `n.branches` (cond + body each).
  - `NK::While`, `NK::DoWhile`, `NK::For` (C-style), and `NK::Foreach`
    (find its emitStmt case; `walkBlock` references it).
  - `NK::Last`, `NK::Next` (statement form).
- `CodeGen::emitExpr` (value/expression context — D172 made
  `last`/`next`/`redo` valid as comma-expression operands):
  - `NK::Block` (`do { }` in value position).
  - `NK::Last`, `NK::Next`, `NK::Redo` (expression form).

(Line numbers as of `a1a33c0`: Block 15075/18113, If 16179, While 16353,
DoWhile 16471, For 16513, Last/Next 17258/18919, Redo 18885 — they shift;
use the case labels + enclosing function.)

Missing ANY path makes the fix incomplete (a leak survives on that path).

---

## 4. Design sketch (the intended approach)

State (CodeGen members):
- `std::vector<Value*> matchLoopDepths_` — depth slots (alloca i32) of the
  currently-open instrumented LOOP bodies. `last`/`next`/`redo` restore to
  `matchLoopDepths_.back()` (the innermost enclosing loop body), which
  unwinds any nested block scopes between (matches perl case A/C).

Helpers (centralize the logic to keep the ~10 sites consistent):
- `Value* matchScopeSave(bool isLoop)` — emit `slot = alloca i32; store
  perl_match_save(), slot`; if `isLoop` push `slot` onto `matchLoopDepths_`;
  return `slot`. No-op (returns nullptr) when not gated.
- `void matchScopeRestore(Value* slot)` — emit `perl_match_restore_to(load
  slot)`; no-op when `slot == nullptr`.
- `void matchControlRestore()` — for `last`/`next`/`redo`: if
  `!matchLoopDepths_.empty()` emit `perl_match_restore_to(load
  matchLoopDepths_.back())` BEFORE the jump.

Per block/loop body emission (gated on `matchAmpNeeded_ || matchCapsNeeded_`):
- save at body entry (`matchScopeSave(isLoop)`);
- restore at the body's FALL-THROUGH exit (`matchScopeRestore(slot)`);
- for loops, pop `matchLoopDepths_` at loop exit.

Per `last`/`next`/`redo`: `matchControlRestore()` before the jump.

`return`/`die` inside a block need NO block-specific handling — D348's
sub-return restore and `perl_die`'s eval unwind already pop the block's save
(LIFO stack).

---

## 5. The performance-design sub-problem (the hard part)

`perl_match_save` is a DEEP CLONE (malloc per capture + `%+` hash clone +
3 string copies). `instrumentMatchSaveRestore` runs it once per SUB call —
acceptable. Running it on EVERY BLOCK ENTRY is far more frequent (blocks nest
inside loops/subs) and would be a real regression for match-reading programs
with blocks in hot loops.

The codebase already warns about exactly this: `emitStmtInner`'s `NK::Block`
case (codegen.cpp ~15105-15114) records that wrapping every bare block in an
unconditional `perl_local_save_depth`/`perl_local_restore_to` pair "made every
loop body `{}` … pay an inlined TLS read plus a … CALL on every iteration —
real ns per element and a call boundary that stopped LLVM's loop vectorizer."
Match save/restore is strictly heavier than that.

Mitigations to design (pick one / combine) before implementing:
- **Gate finer than program-level**: only instrument a block scope if it (or
  a construct without its own save/restore) can contain a match — a block with
  no match anywhere inside needs no save/restore. (`scanMatchGlobalUse` is
  program-level; a per-block "contains a match op" scan would narrow it.)
- **Cheaper block-scope save**: the deep clone exists to make the stack robust
  across subs/dies. For block scope a lighter save (e.g. pointer + generation
  tag, clone-on-write) might suffice — but that is a redesign of `MatchSnap`
  and must not break D348's sub/eval/die unwinding.
- **Only instrument loop bodies + if branches that actually match** (combine
  with the above).

Whatever is chosen must keep the D348 sub/eval/die semantics intact and stay
gated so non-match-reading programs emit nothing.

---

## 6. Test plan

- Reuse the two oracle probes above as the semantic spec (embed results; they
  are in `/tmp/opencode/probe/` which is VOLATILE — recreate from this doc).
- New `tests/d349_block_scope_match_{smoke,deep}.pl`: if/bare/while/foreach/
  do/nested restore; `last`/`next`/`redo` inside nested blocks restore to the
  loop-body depth; `$&`/`` $` ``/`$'`/`%+` restored; a match after the loop
  unaffected; expression-context `last` (D172) inside a loop body.
- Regression: D348's `tests/d348_match_scope_{smoke,deep}.pl` must stay green
  (sub/eval boundaries unchanged); `make test-all` + `make test-opt2`.
- Perf: confirm a match-reading program with a block in a counted loop does not
  regress (the §5 mitigation working) — compare against a `PERLC_OPT_DISABLE`
  / pre-fix build if the mitigation is perf-sensitive.

---

## 7. Open questions / risks

- Exact restore depth for `redo` (re-enters the body — restore then re-save, or
  not?) — confirm against perl before implementing.
- `goto`/`LABEL` out of a block (perl unwinds the scope stack) — does the
  restore need to fire on `goto` too? (Likely yes; verify.)
- The flat-kernel if-conversion (`tryEmitFkIfConvert`) and `emitIfAsValue`
  paths bypass the ordinary branch emission — confirm whether a match can occur
  in those converted forms (if so they need the save/restore too).
- Interaction with D287's "frees on last/next/redo and die" scope cleanup —
  the match restore must compose with the existing last/next/redo emission.
- Subtle wrong-data risk: a mis-scoped restore could clobber `$1` for correct
  code; the gates + D348 tests are the safety net, but match-state bugs are
  shape-specific — add the §6 deep test before trusting it.

---

## 8. Why deferred (decision record, 2026-12-28)

After D350-D354 shipped (all gated, pushed), D349 was investigated and found
to be: (a) invasive — 2 code paths, ~10 emission sites, special If paths,
expression-context control flow; (b) high-regression-risk (subtle match state);
(c) carrying a real performance-design sub-problem (§5) — a naive per-block
deep-clone save/restore regresses loops in match-reading programs. The gap is
real but its observable impact is subtle (code must match inside a block AND
rely on the outer match state afterward — uncommon). Decision: defer to a
focused effort with fresh context rather than rush it. Marked IMPORTANT.