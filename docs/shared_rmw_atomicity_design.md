# Shared-RMW atomicity + the binary_trees flake (RESEARCH; flake RESOLVED, runtime change DEFERRED)

**Status (2026-12-28): the FLAKE is RESOLVED; the runtime atomic-RMW change
remains DEFERRED.** Investigated 2026-12-28. Findings: this is NOT a perlc
correctness bug (perlc's shared `+=` is non-atomic exactly like real perl's),
and making the RMW itself atomic is a large, risky change to a core mechanism —
so that runtime change is deferred rather than rushed in. The flake itself was
resolved a simpler way: `tests/binary_trees.pl` is now a **safe (locked)
variant** (see §0), which is deterministic and no longer flakes. The docs
misdiagnosis (CLAUDE.md's "benign float rounding") was corrected; this records
the findings, the resolution, and the still-deferred runtime proposal.

---

## 0. Resolution — the safe (locked) benchmark variant (2026-12-28)

The flake was fixed by making the *test* deterministic rather than changing the
runtime. `tests/binary_trees.pl` (the gated benchmark) now wraps its two racy
shared operations in explicit `lock`:

- the work-pair grab `my ($depth,$iterations) = (shift @tasks, shift @tasks)`
  → `lock(@tasks); ...shift...; ` (the two shifts as one atomic pair, with the
  emptiness check re-done under the lock);
- the accumulate `$checks[$depth] += $check` → `lock(@checks); $checks[$depth] += $check;`.

Why this is enough: perlc (like perl) takes a **recursive** mutex on shared
container ops, so holding `lock` across an RMW nests the RMW's internal
copy/write-back inside the hold — no other thread can interleave. Verified:
the locked variant is byte-identical between real perl and perlc (md5
`df19bae1...`), deterministic over 15 standalone runs and 10 runs each under
24-way CPU load, and passes `./tests/harness.sh tests/binary_trees.pl`. The two
locks are taken in disjoint scopes (never held at once), so no lock-ordering
deadlock is possible. The tree-building (the parallel work) stays unlocked, so
the benchmark still measures parallel throughput.

The racy **original** is preserved in git history (the commit that installs the
safe variant). It is the "unsafe" version referred to below. **When the unsafe
semantics are the intended behaviour:** when you genuinely want to exercise (or
measure) concurrent non-atomic access to `: shared` data — e.g. reproducing a
lost-update race, benchmarking the unlocked path, or testing code that relies
on perl's actual non-atomic `+=` semantics. For a *correctness* gate or any
deterministic output, use the safe (locked) variant. Do **not** add the unsafe
version back as a second `tests/*.pl` file: the harness globs every `tests/*.pl`
(harness.sh `find -maxdepth 1 -name '*.pl'`), so it would be gated and re-flake
the run.

A `#pragma atomic`-style directive to auto-lock was considered and **declined**
(2026-12-28): it would desugar to `lock` (the hard part is already built — see
the verified micro-tests above), but it is a perlc-only extension with a hard
"which containers to lock" detection problem, and the safe test variant removes
the immediate need. Revisit only if real user code needs auto-atomicity.

---

## 1. The flake

`tests/binary_trees.pl` (Computer Language Benchmarks Game "binary trees")
fails `make test-all` / `make test-opt2` intermittently under the parallel pool
(~50% of runs as of 2026-12-28). It passes standalone. Its `check:` numbers
vary run to run — sometimes LOWER than perl's, sometimes HIGHER.

## 2. Root cause — confirmed

The test accumulates with `$checks[$depth] += $check` and grabs work with
`shift @tasks, shift @tasks`, both on `: shared` arrays from ~63 threads.

**A compound `+=` on a shared array is NOT atomic — in real perl either.**
perl's threads::shared locks individual reads/writes, but a read-modify-write
is not one atomic op (perl's own docs say to wrap it in an explicit `lock`).
Confirmed with a micro-test (8 threads × `$acc[0] += 1` × 3000, expected
24000; source in §5):

| | result | lost |
|---|---|---|
| real perl | ~8000 | ~16000 (two-thirds) |
| perlc | ~10000 | ~14000 |

perlc's `perl_array_rmw` uses a per-thread "proxy" cell: it copies the element
under the lock, releases the lock, codegen does `+=` on the proxy, the proxy's
store writes back under the lock — the copy and the write-back are SEPARATE
lock acquisitions, hence lost updates. Same semantics as perl.

So the benchmark's check values are inherently racy. Real perl's binary_trees
prints stable numbers by **scheduling luck**: each thread hits the racy `+=`
only once per coarse task (building many trees), so collisions are rare and
perl's scheduler happens to dodge them. perlc's threads schedule differently,
and under harness load (32 workers × the test's own 63 threads) the race window
gets hit → the numbers wobble.

**A second race (the HIGHER values).** Lost updates only lower a check value.
But the flakes also showed values *higher* than perl's (depth 6: 2540 vs 2032).
That points at `shift @tasks, shift @tasks`: each shift is atomic, but the two
are not atomic AS A PAIR, so under contention a thread can grab one task's
depth with another task's iteration count → wrong work amount → a value too
high or too low. (Less rigorously isolated than the RMW race.)

## 3. Why this is not a perlc bug

perlc's shared `+=` is non-atomic exactly like real perl's — it is matching
perl. The benchmark is racy by design; perl's determinism is a scheduling
accident perlc does not share. CLAUDE.md used to call it "benign float
rounding" — wrong mechanism (there are no floats in the check); corrected
2026-12-28.

## 4. The deferred proposal: make the shared RMW atomic

Making perlc's shared compound-assign atomic would make the benchmark
deterministic and give concurrent `$shared[i] += v` the behaviour its author
intended. But it is a large, risky change:

- **No reusable runtime arithmetic.** perlc has no `perl_add`/`perl_binop`;
  the `+=` arithmetic is inlined into LLVM IR by codegen (`NK::CompoundAssign`).
  An atomic RMW must do read-modify-write inside ONE lock hold, so the
  arithmetic must run under the lock → either reimplement perlc's `+=`
  semantics in C (int/float coercion **plus the D103 BigInt auto-promotion on
  overflow** — mini-gmp), or hold the lock across the inlined codegen.
- **Holding the lock across the RMW** (the alternative) needs the shared
  mutexes made recursive and a lock held across codegen-emitted instructions
  (re-entrancy / contention hazards).
- Either way it is a **core-mechanism** change (every shared compound-assign)
  with real regression risk.
- **It may not even fully fix binary_trees**: the shift-pair race (§2) remains.

If picked up, decide: (a) atomic-RMW runtime call with the arithmetic
reimplemented in C (full correctness incl. BigInt — complex); (b) targeted
numeric-only atomic `+=` (simpler, incomplete — BigInt falls back); (c)
recursive mutex + implicit lock-across-RMW (reuses the arithmetic,
re-entrancy risk); and whether to ALSO make the `shift, shift` work-pair grab
atomic (a combined locked shift, or a different work-distribution scheme).

## 5. Evidence / reproduction

Micro-test (pre-initialised `$acc[0]` to isolate the pure RMW race from any
autoviv race) — `/tmp` is volatile, so the source is embedded here:

```perl
use strict; use warnings;
use threads;
use threads::shared;
my @acc : shared;
$acc[0] = 0;              # pre-initialize: NO autoviv race, pure += RMW
my $T = 8; my $N = 3000;
my @ths;
for (1..$T) { push @ths, threads->create(sub { for (1..$N) { $acc[0] += 1; } }); }
$_->join for @ths;
print "acc[0]=$acc[0] expected=", $T*$N, " lost=", $T*$N - $acc[0], "\n";
```

Result: perl ~8000/24000, perlc ~10000/24000 (both lose; perl loses more).

- binary_trees: deterministic standalone (25/25 and 10/10 runs byte-identical),
  flakes under the parallel pool.
- Code: `perl_array_rmw` / `shared_rmw_proxy` (src/runtime.c ~6004-6056),
  `perl_array_shift` (atomic, ~6212), `NK::CompoundAssign` codegen (no runtime
  arithmetic helper exists).
