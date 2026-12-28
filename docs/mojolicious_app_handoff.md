# Mojolicious app compilation — current state (handoff)

**Target:** `/tmp/mojo_app/app.pl` — a `Mojolicious::Lite` server app.
**Goal:** compile it into a self-contained static binary by recursively
inlining every `.pm` in its dependency tree through `inlineModules()`.
**Status:** app compiles fully AND now **boots and serves** (§12,
2026-12-27). Gates green. The last boot blocker (the wantarray context
stack, D347) is fixed; `bootcheck.sh` passes all four routes including the
nested `render(json => ...)` that exposed D347. The `/q` query-string bug
(match-variable dynamic scoping, D348 — §12.7) is fixed: query params now
survive the `Mojo::URL`/`Mojo::Path` parse. Remaining work is runtime
correctness under load (§12.5), not boot.

---

## 1. Objective & deliverables

The original task (from the conversation checkpoint) has three concrete
requirements. Current status:

| Requirement | Status |
|---|---|
| Recursively read + compile the entire `.pm` dependency tree (no module left in source form) | **Done.** `app.pl` compiles to a 1.97 MB ELF with all `Mojo*` modules inlined. Verified at `-O0`, `-O2`, `-O3` (all exit 0). |
| perlc must gain a `-pm` option to download missing dependencies | **Satisfied.** `-pm` calls `installMissingModules()` (`src/main.cpp:240`), which scans `use`s for modules absent from the include path and installs them via `cpanm --local-lib lib`. No new code added this session; confirmed the mechanism exists. |
| `make test-all` / `make test-opt2` stay green | **Done.** `test-all` 971/971, `test-opt2` 973/973 (the +2 are the two new tests below). Both match real perl byte-for-byte. |

## 2. Compiles today

```
perlc app.pl -o app_bin    -> exit 0   (default -O0)
perlc -O2 app.pl -o ...    -> exit 0
perlc -O3 app.pl -o ...    -> exit 0
```

Only warning is the environmental `overriding the module target triple
with x86_64-pc-linux-gnu [-Woverride-module]`, which is a clang/LLVM
quirk, not a perlc defect. The binary already contains the inlined
`Mojolicious::Lite::import` (confirmed via `strings`), so the module
tree is statically compiled in — no `.pm` left in source form.

## 3. Commits (pushed to main)

- **8f24143** `codegen: defer literal-first-arg bareword calls to runtime`
  — this session's fix. `src/codegen.cpp` + 2 tests.
- **87901f8** `parser/lexer: defined-or after shift/pop/readline, chained
  local, $^X subscript, CORE::open` — the previous session's accumulated
  gaps that were still uncommitted.

Prior work (`D192` computed typeglob, `D194` `||`-`print`, `D195`
leading `::NAME`, etc.) is already on `main`.

## 4. Gaps fixed this effort (and where they live)

| Gap | File | Notes |
|---|---|---|
| Literal-first-arg bareword call (`get '/x' => sub{}`) compile error | `src/codegen.cpp` `emitCall` | Defer to runtime instead of throwing. See §6. |
| `//` after `shift`/`pop`/`<$fh>` lexes as regex | `src/lexer.cpp` `afterValue` | Added `KW_SHIFT`/`KW_POP`/`READLINE`. |
| Chained `local = local = sub` (`Prefork.pm:66`) | `src/parser.cpp` `parseStmtInner` | Parse inner local, read back its value, emit in a `FlatBlock`. |
| `$^X{key}` / `$^X[idx]` control-scalar subscript | `src/parser.cpp` `parsePrimary` | re.pm's `delete $^H{regcomp}` shape. |
| `CORE::open(...)` bareword dispatch | `src/parser.cpp` `parsePrimary` | alongside builtin `open`. |
| `OR2`/`AND2` in lookaheads | `src/parser.cpp` | postfix-ref + named-unary lookahead. |

## 5. Tests added

- `tests/bareword_literal_first_arg_smoke.pl` — string / int / float /
  bare-literal / non-literal first args to a defined bareword sub.
- `tests/bareword_literal_first_arg_deep.pl` — fat-arrow, ternary
  (scalar-context repeats the sub), list context, assignment, and
  package-qualified (`Foo::bar 'q'`) forms.

Both match real perl byte-for-byte under `-O0` **and** `-O2`.

## 6. Research findings

**6.1 Route verbs are runtime-created, not compile-time subs.**
`Mojolicious::Lite::import` builds `get/post/...` via a `monkey_patch`
loop (`Lite.pm:32-34`):
```perl
for my $name (qw(any get options patch post put query websocket)) {
    monkey_patch $caller, $name, sub { $routes->$name(@_) }
}
```
perlc cannot know these exist at parse/compile time — they only appear
when the bootstrap `import()` runs. This is the root cause behind the
literal-first-arg blocker: `get '/pipeline' => sub{}` is a legitimate
bareword call, and perlc must not reject it as an unknown bareword.

**6.2 Two runtime dispatch points.**
- `perl_bareword_or_call()` (`runtime.c:9807`) — returns the string name
  when the sub is undefined, else calls it. Used for *empty-arg* barewords.
- `perl_call_named_sub_checked()` (`runtime.c:9827`) — dies
  `"Undefined subroutine"` if still unresolved, else calls. Used for the
  deferred literal-first-arg path and all qualified/parenthesized calls.

The fix routes the literal-first-arg bareword through the same
`perl_call_named_sub_checked` path the non-literal-first-arg case
already uses (D113 philosophy: undefined checks happen at runtime).

**6.3 Defined-or after a value, not after an operator.**
Real perl treats `//` after a bareword *value* (`shift @ARGV // 0`,
`pop // 0`, `<$fh> // ''`) as defined-or, never as an empty regex bind.
`<*$fh>` lexes as one `TK::READLINE` token; the lexer's `afterValue` set
decides division-vs-regex, and it didn't include those value kinds.

**6.4 Chained `local`.**
Perl evaluates `local A = local B = V` right-to-left: the inner local's
save/restore runs first and yields its assigned value, which the outer
local then stores/restores. Modeled by emitting the inner local as a
preceding statement inside a `FlatBlock` and giving the outer local a
read-back of the inner target.

**6.5 Real-Perl caveat tested against perl: literal-first-arg is only a
compile error when the sub is undefined AND undeclared.** `foo "s"` with
a known `sub foo` compiles fine; `foo "s"` with no `foo` errors. perlc
can't know definedness, so it defers — matching perl for the defined
case and degrading to the runtime `Undefined subroutine` die for the
undefined case (same as a parenthesized call).

## 7. Branches taken / not taken (decisions)

| Decision | Choice | Rationale |
|---|---|---|
| literal-first-arg bareword | **Defer to runtime** | perlc can't know `get` is defined; matches existing non-literal path. |
| Keep the predeclare throw | **Keep ONLY inside `inBareFhProbe_`** | the print-WORD filehandle probe (D153/D155) needs that throw to detect WORD isn't a sub. Everywhere else it was wrongly rejecting valid route verbs. |
| Restore the general compile throw | **Not taken** | would re-break the app; perlc's established policy is runtime deferral for undefined-sub checks. |
| Fat-arrow inside another sub's arg list | **Not used in tests** | real perl trips a fat-arrow-in-arg-list parse rule (`check('x', get '/a' => sub{...})` → "Undefined subroutine"). Tests assign to a var first. Not a perlc bug — a perl parse quirk. |
| `my $a = (local $b = V)` (local in a plain-assignment RHS, not chained) | **Not handled / not exercised** | The chained-local path guards on the declarator following `local`. Watch for this shape if a script hits it. |
| Fully static binary | **Not done** | perlc currently emits a *dynamically linked* ELF. Static libc/perl linking is a build-flag change, unattempted. |
| Runtime server test | **Not done** | Only compile verified. Running the Mojo event loop / routing as a real server was out of scope. |

## 8. Open items / next steps

- **Runtime correctness of the running server.** Compile ≠ execution.
  A follow-up could boot the binary and drive it with HTTP (port
  binding / request handling) to exercise the Mojo event loop — this is
  where MVP blocker #11 ("real scripts that compile often run wrong")
  lives.
- **Static build.** If a truly static binary is required, that is a
  separate `clang -static` / static-Perl linking task.
- **Remaining compile-time warnings** still not covered (per CLAUDE.md):
  `once`, `syntax`, `parenthesis`, `qw`, and compile warnings inside
  `eval STRING`/`do FILE`. Do not start these unless asked — `once`
  would misfire on perlc's native module names.
- **Test suite baseline:** `test-all` 971/971, `test-opt2` 973/973.
  Oracle perl 5.44; site_perl holds the Mojolicious `.pm` files. Compile
  errors in the survey are parser gaps, not `Can't locate`.

## 9. Where the details live

- `CLAUDE.md` — project state, build/test gates, decided-not-open notes.
- `TESTS.md` — test policy + open items.
- `docs/mvp_blockers.md` — authoritative MVP blockers (#1–#10).
- `src/runtime.c:9807` (`perl_bareword_or_call`), `src/runtime.c:9827`
  (`perl_call_named_sub_checked`).
- `src/main.cpp:240` (`installMissingModules`, the `-pm` path).

---

## 10. Runtime findings (2026-12-24) — what blocks the app from RUNNING

Compile ≠ operational. The app compiles at `-O0/-O2/-O3` but **fails the
moment it runs**:

```
$ ./app_bin
Undefined subroutine &main::get called at app.pl line 105.
```

### 10.1 Root cause (decisively verified)

**perlc does not execute a module's custom `import()` body for `use Module`.**
It inlines the `.pm` source but skips the `import()` call. Verified with a
minimal module whose `import` dies with a marker:

```perl
# testmod/MyMod.pm
package MyMod;
sub import { die "MARKER: import WAS CALLED\n"; }
1;
# usemod.pl
use MyMod;
print "after use\n";
```
perlc output: `after use` (exit 0) — the marker `die` never fired, so
`import()` was **not** called.

`Mojolicious::Lite::import()` is where the *entire* app bootstrap happens
(`Lite.pm:9-40`): it creates `$app`, sets `$app->routes`, and
`monkey_patch`es every route verb (`get/post/put/...`) into the caller. With
`import()` skipped, none of those subs exist, so the first route verb
(`get '/pipeline'`) dies.

Note the distinction: perlc *has* the machinery to register a
runtime-created sub once it happens — `perl_glob_assign` /
`perl_glob_assign_sv` (`runtime.c:10094`/`10138`) → `dyn_sub_install_one` →
`perl_register_method`, and `monkey_patch`'s `*{"$class::$_"} = set_subname(...)`
shape was verified working in isolation (`/tmp/glob_reg.pl`: both a direct
`*{$name} = $code` and the hash/`set_subname` form register and call). The
missing piece is that **nothing ever calls `import()`** to run that code.

### 10.2 Existing plan this matches

`docs/mojo_metaprogramming_plan.md` (already in-tree) scopes this exact
effort: the HttpArena mojolicious entry compiles the **entire Mojolicious
9.x framework — 112 `.pm` files, 130 distinct modules, 37 native-covered,
93 uncovered**. It lays out Feature 2 (custom-import validation bypass),
3a (`set_subname` — now landed, `native_stdlib.c:624`), and 3b
(`Mojo::Base` import hook). Feature 2's *validation bypass* is what lets the
app COMPILE (`-signatures` etc. accepted); it does **not** call `import()`.

### 10.3 What is needed to make it operational

1. **Execute the module import chain.** Either run a custom `import()` for
   `use Module` at the right point, or special-case the Mojolicious::Lite
   bootstrap. This is the central, currently-missing piece.
2. **The rest of the Mojo runtime must then function.** The app reaches for:
   `Mojo::IOLoop->timer` (async `/delay`), `Mojo::Server::Prefork`
   (preforking manager + fork), `Mojo::JSON` (`decode_json`, JSON render),
   `$c->render` (text/json/data/bin + gzip/format negotiation),
   `$c->req->url->query->pairs` / `->body` / `->method`, `$c->stash`,
   `$c->render_later`, `app->log->level`, and an optional TLS listener.
   Whether these "just work" once bootstrapped (they are inlined `.pm`s) or
   hit further gaps (method dispatch on Mojo objects, event loop, fork, TLS)
   is not yet known — only the first gap (`import()`) has been confirmed.

### 10.4 Assessment

This is a **multi-session framework-port effort**, not a one-line fix. The
compile side is done; the runtime side (import execution + the Mojo stack)
is the remaining work, and it is tracked by `docs/mojo_metaprogramming_plan.md`.

---

## 11. Boot-progress session (2026-12-25) — D312…D319, and the `%` rule

**Status at the end of this session:**

| Check | Result |
|---|---|
| `make test-all` | **981/981 PASS, 0 FAIL** + `D271_OK` `D276_OK` `D259_OK` `USE_IF_WARN_OK` (re-verified on the exact tree being committed) |
| App compile | `perlc app.pl -o bin` → exit 0, 4.85 MB ELF, ~100 s at `-O0` |
| App boot | **Blocked on one thing:** `Illegal modulus zero at .../Mojo/DynamicMethods.pm line 34` — `fieldhash %dyn_methods` (§11.4) |

Everything below is in the commit that accompanies this section (the tree
was clean against `f7d4ae1` before it).

### 11.1 What this session fixed (genuine defects, one at a time)

Compile side (the module chain):

| Fix | Where | What |
|---|---|---|
| `has parent => undef, weak => 1` | `main.cpp` `rewriteMojoHas` | the rewrite took the LAST `=>`; it must take the FIRST top-level one (the attr-name/value separator). |
| **D318** `--do-lib` return value | `parser.cpp:420` | native wrapper SubDefs are now **front-inserted** (`stmts.insert(stmts.begin(), …)`) so the file's trailing `1;` stays the last statement; the 6 previously-failing modules all `do`/`require` to 1. Tests: `tests/d318_*`. |
| **D317** `, =>` separator | `parser.cpp` | token-stream normalization drops a `FATARROW` whose previous kept token is a `COMMA` (Mojo writes `foo(1, => 2)`-style padding in generated code paths). |
| **D314** `delete` as bareword-call arg | `parser.cpp` `bareCallArgStarts` | added `TK::KW_DELETE` — `delete $h{k}` can start a call argument. |
| **D315** `$`-anchor after an interpolated var in a regex | `parser.cpp` `parseStringInterp` | new `regexMode` flag: in a REGEX pattern, `$` before punctuation (an end-anchor after `$var`, incl. inside groups and `\Q..\E`) stays an anchor/literal — it must NOT be read as a `$`-punctuation special (`$)`, `$(`, `$<`, …), which are special only in double-quoted STRINGS. Real vars (`$name`, `$1`, `&$`) still interpolate. Tests: `tests/d315_*`. |
| **D316** escaped sigils in regex | same | regex-mode backslash-run parity: an ODD run of `\` before `$`/`@` makes the sigil literal (the backslashes are kept for PCRE2); an even run interpolates. What `Mojo::Loader::load_class`'s `/^Can't locate … in \@INC/` relies on. Double-quoted strings unaffected (the lexer's D51 `\x02` marker already handles those). Tests: `tests/d316_*`. |
| `0b10000000` binary literal | `lexer.cpp` `readNumber` | Mojo::WebSocket's FIN-bit mask was a hard parse error (`0` alone + bareword `b1000…`). Underscores consumed/stripped like the decimal path. |
| `->not // []` | `lexer.cpp` afterValue | a keyword used as a METHOD NAME (`$obj->not`) is a value, so a following `//` is defined-or, not an empty-regex bind (Mojo::UserAgent::Proxy). A bare `not /re/` is untouched. |
| expression-position `local`, `pos = EXPR`, `delete <expr>->{key}`, known-sub hash-key calls (`$h{fileno($fh) // croak …}`), standalone `not` as a string key | `parser.cpp` | assorted Mojo-shaped parse gaps. |
| short-circuit-RHS `my` hoist (D196 extension) | `parser.cpp`/`codegen.cpp` | `${$self->{part_count} //= \my $count}++` (Mojo::Content::MultiPart) — hoist `my` decls in `&&`/`||`/`//`/compound-assign RHS, named-unary wrappers, RefScalar/SymbolicDeref paths. |
| **D313** chain context | `codegen.cpp` (both `MethodCall` sites) | a method's invocant is a single value: force `callCtx_ = 0` around `emitExpr(*n.left)` when the invocant is call-like, so `$obj->meth->other` doesn't leak list context into `meth`. |
| **D319** deref-operand context | `codegen.cpp` `emitArrayPtr` | a deref's operand is ALWAYS scalar context (real perl): force `callCtx_ = 0` around the operand at the `DerefHash`/`DerefArray`/`PostfixDeref` sites. Fixed the app's `HeaderCondition`/plugin boot error. Verified: deref1/4/5, mapfirst/2, mini1 all IDENTICAL to perl. |

Runtime / native side:

| Fix | Where | What |
|---|---|---|
| **Compress::Raw::Zlib native XS layer** | `native_stdlib.c` (`nst_zlib_dispatch`, ~1k lines) | decision: keep the XS-backed `.pm` inlined and implement ONLY the XS layer natively (dispatch gated on `Compress::Raw::Zlib*` classes, before user-sub lookup). Stream struct mirrors `Zlib.xs`'s `di_stream`; cleanup via the free hook, not UNTIE; output-buffer args borrow the caller's cell (`perl_array_push_borrow`) so write-back lands in the Perl variable. |
| `perl_monkey_patch` | `native_stdlib.c` | `Mojo::Util::monkey_patch` is native and the re-export has no inlined body; registers `"${class}::${name}"` via `perl_glob_assign` (the latest-wins dyn_sub table). |
| `perl_mojo_base_new` | `runtime.c:9134` | Mojo::Base constructor interception, guarded by `!perl_find_method(obj->sval, "new")` so real classes are untouched; honors `ref $class || $class`. |
| **D312** bareword-arrow | `runtime.c` | `name->method` where `name` is a plain-string invocant, the method+AUTOLOAD is missing, and the string names a sub at runtime → call the sub with NO args and dispatch on its result. Re-entrancy guard `s_bareword_fb` (thread-local). |
| `url_escape $pattern` | `native_stdlib.c` (`url_cls_parse`) | the second arg is the BODY of a character class: ranges, negation (`^`), perl truthiness for the default safe set. |
| `class_to_path` | `native_stdlib.c` (`util_class_to_path_pv`) | was missing from the `perl_util_call` dispatch. |

### 11.2 D320: the `%`-sigil heuristic — tried, broke two tests, REVERTED

The app's next blocker after §11.1 was `Mojo/DynamicMethods.pm:34`:

```perl
state $setup = do { fieldhash %dyn_methods; 1 };
```

`fieldhash %dyn_methods` lexed as `fieldhash % dyn_methods` — the `%` lost
its sigil and the line parsed as string modulo → `Illegal modulus zero` at
boot. **D320** was a lexer heuristic ("`IDENT` + `%` + identifier-start →
HASH sigil"); it fixed `takehash %h` but **broke `tests/d71_modulo_negative.pl`
(line 104, `$arr[$i % scalar(@arr)]` → "expected ] but got '%'") and
`tests/fasta.pl` (line 57, `$n % LINELENGTH` → "expected ) but got '%'")**.
It was reverted; this tree is the clean pre-D320 baseline (d71/fasta compile,
`takehash %h` broken again — expected).

### 11.3 The `%` disambiguation rule — verified against real perl 5.44

**Token-level fact that explains everything:** `$name` lexes as TWO tokens,
`SCALAR("$")` + `IDENT("name")` (`lexer.cpp:1213-1216`). So the `%`-afterValue
switch (`lexer.cpp:1346`) sees an `IDENT` even for `$var %` — which is why
`$a % $b` works today despite `TK::SCALAR` being absent from the switch.

Real-perl behavior, measured this session (`/tmp/hc/pctrule2-6.pl`):

| Shape | Real perl | Notes |
|---|---|---|
| `f %h` and `f % h` (bareword sub + hash var, space or no space) | **call with flattened hash** | `f %h` ≡ `f(%h)` |
| `f % 2` (proto-less sub + int) | **still a call** | deparses to `g(%2)`; `g` receives NO args; the expression's value is `g`'s return. `% 2` is NOT modulo. |
| `gp % 2` (sub with empty prototype `()`) | modulo | prototype changes the parse |
| `f() % 2` (explicit parens) | modulo | |
| `PI % 2`, `CA % CB` (constant % anything) | modulo | constants are inlined at parse time via the symbol table |
| `$n % $L`, `$n % LC`, `7 % 3`, `$arr[$i % scalar(@arr)]` | modulo | |

**Why D320 broke d71/fasta:** its rule keyed only on "`%` followed by
identifier-start" and never checked the left side. In `$i % scalar(…)` and
`$n % LINELENGTH` the IDENT before `%` is the name of a **sigil-prefixed**
scalar (`$i` = SCALAR + IDENT("i")); the rule misfired and turned `%` into a
HASH sigil mid-subscript.

**The fix shape (not yet implemented):** in the IDENT case of the `%`
afterValue switch, first check whether the IDENT is sigil-prefixed — if the
token before it is `SCALAR`/`ARRAY`, `%` is ALWAYS modulo (`$n % X`,
`@a[0] % X`). Only a **standalone** bareword (prev token is `{`, `=`, `;`,
`(`, …) plus `%` plus identifier-start (skipping spaces) becomes a HASH
sigil. That fixes `fieldhash %dyn_methods` / `f %h` / `f % h` while keeping
d71/fasta/`$n % LINELENGTH` intact.

**Known remaining divergence (accept + document, or solve at parser level):**
`CONST % CONST` (bareword constant % bareword constant, e.g. `CA % CB`) —
real perl says modulo (constants inlined via the symbol table); a
lexer-only rule must say HASH. Rare in real code. If it ever matters, the
parser can disambiguate with `use constant` knowledge (`g_constTokens`,
already used by `UseIfFolder`), since the lexer cannot see the symbol table.
Also pre-existing and unchanged: `f % 2` for a proto-less sub — real perl
calls `f` and ignores `% 2`; perlc computes `f() % 2`. Pathological code;
not worth chasing.

### 11.4 The one remaining boot blocker: FieldHash

- Only user in the whole tree: `Mojo/DynamicMethods.pm:34` (`fieldhash`).
- `Hash/Util/FieldHash.pm` is XS-backed (`use builtin qw(reftype)`,
  `XSLoader::load()`, XS `_fieldhash`). perlc has **no `builtin` pragma and
  no native fieldhash** (verified: zero hits in `main.cpp`,
  `native_subs.h`, `codegen.cpp`).
- XS weak-key semantics cannot be replicated; a no-op `fieldhash` that
  returns its hash argument is acceptable for boot (the app never relies on
  weak-key eviction).
- Plan (in order):
  1. Land the §11.3 lexer sigil-check fix so `fieldhash %dyn_methods`
     parses as a call-with-hash (this also fixes the general `f %h` shape).
  2. Add `Hash::Util::FieldHash` (+ `builtin`) to the PRAGMAS skip-lists
     (`main.cpp` ~264 and ~1586) so the XS `.pm` is not inlined, an entry in
     `native_subs.h`, a codegen dispatch, and a runtime `fieldhash` that
     returns its hash arg.
  3. Re-gate (`make test-all` + `make test-opt2`), recompile the app,
     boot-check until it binds `:8080`.

### 11.5 Remaining runtime items (after the app boots)

From earlier sessions, all still open:

- `push @{"${caller}::ISA"}` silent no-op (`Mojolicious/Base.pm:44`,
  `DynamicMethods.pm:27`).
- `Mojo::UserAgent::Server->app` dispatch failure.
- `"${$r}"` interpolated deref.
- WebSocket compressed-path write-back.
- Optional require-probe `croak` false negative (`Mojo::Server::Prefork`/Poll.pm:19).
- Non-POD-after-`=cut` bug (TF3/TF4/TF5 fixtures).
- General trailing-declaration (T3) `emitBlockLast` divergence.

### 11.6 Harness / environment notes for the next session

- Boot-check: `/tmp/bootcheck.sh` (starts `/tmp/app_bin_clean`, checks
  `:8080`, tears down by explicit PID — **never `pkill -f`**; the wrapper
  self-matches `pgrep -f` otherwise). App sources: `/tmp/mojo_app/`.
- `%`-rule repros: `/tmp/hc/pctrule2.pl` … `pctrule6.pl` (run under real
  perl; the outputs are quoted in §11.3).
- `PERL5LIB` is pushed into `g_extraLibDirs` BEFORE `-I` args
  (`main.cpp` ~3372 vs ~3407) — to shadow a module for instrumentation, put
  the patched dir FIRST in `PERL5LIB`.
- Known divergences that are NOT defects (never diff these): perlc links
  system zlib 1.3.1 vs perl's 1.3.2; `state` needs no feature pragma in
  perlc; perlc's `has` rewrite omits `weaken` for weak attrs (leak-only);
  perlc `can('new')` returns false for Mojo classes; perlc require-failure
  `$@` is `Can't locate X.pm in @INC at line 0.\n`; double-quoted test
  strings containing `@INC` interpolate in BOTH perlc and perl.
- `tests/d71_modulo_negative.pl`'s `large_neg`/`large_pos` checks fail under
  **real perl too** (perl's own output contains `UNEXPECTED FAILURES:
  large_neg,large_pos`) — a pre-existing test characteristic, not a
  regression. A harness failure there means a perlc compile error.

---

## 12. Boot session (2026-12-26/27) — the app now BOOTS and SERVES

This session closed the last boot blocker and the app runs. It also fixed
three runtime defects found by driving the compiled binary over real HTTP,
and recorded two newly-found (not-fixed) defects.

### 12.1 The milestone

`/tmp/opencode/mojo_app/app.pl` (a `Mojolicious::Lite` prefork server) now
compiles with the **entire `.pm` dependency tree inlined** and **boots,
binds `:8080`, and serves**. `bootcheck.sh` passes all four routes:

| route | result |
|-------|--------|
| `GET /pipeline` | `ok` |
| `GET /delay/25` | `25` |
| `GET /json/2?m=2` | full nested JSON (the D347 case — see §12.2) |
| `POST /baseline11` | `5` |

**Always run with `MOJO_REACTOR=Mojo::Reactor::Poll`** — EV is not
implemented; IO::Poll is native. Without the env the reactor fails to start.

The earlier sessions' D321–D345 regression tests are all in `tests/`
(`d321_*` … `d345_*`); this session added `d346_*`, `d346b_*`, `d347_*`.

### 12.2 D347 — the wantarray context stack (the last boot blocker)

**Root cause.** `s_wantarray_stack` was a fixed `int[64]`.
`perl_push_wantarray` did `if (depth < 64) stack[depth++] = ctx;` — at depth
64 the push was **silently dropped**, but `perl_pop_wantarray` still
decremented the depth. Any call graph nested deeper than 64 therefore left
the stack **misaligned** (pops removed entries that were never pushed), and
`perl_array_to_list_return` / `perl_wantarray` read `stack[depth-1]` = the
**wrong context**. A list-context sub return (ctx should be 1) read a stale
0 (scalar), so `perl_array_to_list_return` **collapsed the 2-element list to
its last element**.

**Why it broke render.** `Controller::render -> Renderer::render ->
Mojo::JSON::encode_json` nests 80+ frames deep. `render` returns
`(json_string, 'json')`; its list-context push was dropped at the cap, the
return read ctx=0, and the pair collapsed to just `'json'`. The controller
got `('json', undef)` — the response body was the literal string `json`
instead of the encoded JSON. Every nested `render(json => ...)` route did
this; flat routes (shallow enough) were fine, which is why it looked
route-specific.

**Fix.** The stack now **grows on demand** (`realloc`, doubling from 64); a
push is never dropped. `src/runtime.c` `perl_push_wantarray` /
`perl_pop_wantarray` (D347). After the fix the return reads ctx=1 at depth
83 and every nested render route returns correct JSON.

**Regression guard.** `tests/d347_wantarray_stack_{smoke,deep}.pl` saturate
the stack with 70–80 scalar-context frames, then make a list-context call at
the bottom. On the old runtime the list collapses to 1 element
(`inner count=1 vals=b`); on the fixed runtime and real perl it is
`inner count=2 vals=a,b`. The deep test also covers pure list recursion past
the cap, `wantarray()` at depth, void-context calls at depth, and repeated
saturation (no drift).

### 12.3 D346 / D346b — the defects `Mojo::Headers::parse` and `_stash` hit

- **D346 (4-arg substr in place).** `substr($str,off,len,repl)` replaces in
  place and returns the removed text. When the subject is a container
  element — a hashref element via `->`, a named hash element, or an array
  element — the replacement must be written **back into that element**.
  `Mojo::Headers::parse` does `my $line = substr $h->{buffer}, 0, $len, '';`
  and relies on `$h->{buffer}` shrinking. The arrow-deref hash-element
  subject was not resolved as an lvalue, so the buffer never changed. Tests:
  `tests/d346_substr_inplace_{smoke,deep}.pl`.
- **D346 (tr `\xHH`).** `tr///` must expand `\xHH` / `\xH` in its lists;
  only `\n \t \r` were expanded, so `tr/\x0d\x0a//` searched for the literal
  chars `\ x 0 d x 0 a` and deleted nothing. `Mojo::Headers` strips CR/LF
  with a tr over `\x0d\x0a`. Fix is in `tr_expand` (`src/runtime.c`). Tests:
  `tests/d346_tr_hex_{smoke,deep}.pl`.
- **D346b (hash-slice lvalue autoviv).** `@{$obj->{stash}}{keys %v} = values
  %v` over an **undef** base must autovivify the base into a hash ref and
  fill the slice (`Mojo::Util::_stash`'s set path does exactly this over
  `$object->{$name}`). perlc treated it as a no-op. The hash-slice lvalue now
  uses the D299h idiom — `emitLValue(*refNode)` slot +
  `perl_cell_autoviv_hash`, falling back to `perl_deref_hash`. Tests:
  `tests/d346b_slice_autoviv_{smoke,deep}.pl`.

### 12.4 Newly-found defects (NOT fixed — do not bundle, fix one at a time)

1. ~~**`0x02` D51 marker collision (lexer).**~~ — **DONE, D351 (§12.9):**
   a **real** `0x02` byte in a string literal (from `\x02`, `\x{2}`, octal
   `\002`) collided with the D51 escaped-literal marker: `parseStringInterp`
   consumed it as a marker and dropped it (`"\x01\x02\x03"` gave perlc
   `[1,3]` vs perl `[1,2,3]`), and a real `0x02` immediately before an
   interpolation trigger suppressed the trigger (`"\x02\$y"` lost the byte
   *and* read `$y` as a live interpolation). Fixed in the lexer's `putCode`:
   a real `0x02` is encoded as marker + self (`[0x02,0x02]`), which the
   scanner's "emit the next byte literally" rule decodes back to one `0x02`.
   Remaining narrow gap: a **raw** `0x02` source byte (a literal control
   character typed into the source) still collides — deliberately not
   escaped, because the Mojo `has`-default reconstruction (main.cpp) re-lexes
   already-encoded buffers as source and would double-encode. Not a Mojo
   shape (`\x0d\x0a` was never affected), but a genuine correctness bug for
   binary strings.
2. ~~**Read-direction slice autovivification.**~~ — **DONE, D352 (§12.10):**
   `@{$o->{x}}{qw(a b)}` over an undef base now autovivifies `$o->{x}` (a
   later `exists` is true; the slice keys themselves are not), two levels
   deep autovivify both, an array slice autovivifies into an ARRAY, and the
   `foreach`/`map`/`grep` iteration contexts autovivify too. D346b had fixed
   only the one-level **write** direction.
3. ~~**Two-level slice WRITE**~~ — **DONE, D353 (§12.11).** `@{$q->{c}{d}}{qw(k)
   = (1)` over an undef base: real perl autovivifies BOTH `$q->{c}` and
   `$q->{c}{d}` and fills the slice; the D346b idiom (`emitLValue` +
   `perl_cell_autoviv_hash`) autovivified only the FINAL element, so a
   multi-level chain wrote into a throwaway. Fixed by `emitSliceWriteAutoviv`
   (full-chain walk for container roots, cell helper for ScalarVar/DerefScalar
   roots). **Also fixed in D353**: the ARRAY-slice write path (`@{$o->{x}}[0,1]
   = ...`, `@{$p}[0] = ...`) had NO autovivification at all — a plain
   `perl_deref_array(emitExpr(base))` throwaway for undef; it now walks the
   chain too (found while reproducing item 3, same defect class).
4. ~~**Slice string interpolation**~~ — **DONE, D354 (§12.12).** Originally
   (found while fixing D352, confirmed
   pre-existing at HEAD). Inside a double-quoted string, `@{$s->{st}}{qw(m n)}`
   (deref-form hash slice with a `qw` key list) interpolates as EMPTY in
   perlc vs the slice's values in perl (`"[@{$s->{st}}{qw(m n)}]"` → perl
   `[1 2]`, perlc `[]`). The named-hash form `@h{qw(m n)}` works in perlc
   (and perl rejects the bareword-key form `@h{m,n}` inside a string
   outright — "Search pattern not terminated"). This is the interpolation
   scanner's domain, not the slice-base code D352 touched.
5. ~~**Scalar-context anon-array slice**~~ — **SKIPPED by decision
   (2026-12-28); the original note was INACCURATE.** Re-verified:
   `scalar(@{[5,6]}[1])` is NOT a "gives perlc `2`" value bug — it is a hard
   PARSE ERROR ("expected ) but got '['"), and so is the named form
   `scalar(@na[1])`. (The bare list-context slices `@{[5,6]}[1]`,
   `@{[5,6]}[0,1]` and `@name{...}` are correct; only the `scalar(...)`-
   wrapped slice fails to parse.) Root cause: the parser's `scalar` handling
   (parser.cpp, the `KW_SCALAR` case) special-cases `scalar @arr` /
   `scalar(@arr)` / `scalar @{expr}` / `scalar @$ref` but has NO slice arm —
   it consumes `@name` then expects `)`, failing on the `[`. perl's
   `scalar(<slice>)` returns the LAST element of the slice and WARNS it is an
   anti-pattern ("Scalar value @an[1] better written as $an[1]"). Skipped:
   low value (a deprecated-shape anti-pattern) for non-trivial, delicate
   parser work. The "gives perlc 2 vs perl 6" claim did not reproduce
   (2026-12-28). Unrelated to D352's autoviv (anon bases stay on the plain
   read path via `isSliceAutovivRoot`; this is purely the `scalar(...)`-slice
   parse gap).
6. ~~**Slice read through a DEFINED NON-REF base replaces it**~~ — **DONE,
   fixed alongside D352 (§12.10).** `@{$o{x}}{qw(k)}` when `$o{x}` holds a
   plain scalar: real perl **dies** ("Not a HASH reference"); HEAD's read path
   left the value intact (throwaway deref); D352's first cut REPLACED it with
   `HASH(0x...)` (the write-path autoviv semantics). The shipped fix routes
   every slice base through a new read-only chain walker
   `emitAutovivContainerRO`, which resolves each level's lvalue cell and
   autovivifies it with `perl_cell_autoviv_hash`/`_array` — those autovivify
   an UNDEF cell and hand back a THROWAWAY (never replacing) for any other
   defined non-ref value. So undef bases still autovivify (the D352 item) and
   non-ref bases survive intact. Test: `d352_slice_autoviv_read_deep.pl`
   case 10 (perl dies in the eval, perlc is lenient, both leave the value —
   only the base's survival is observed, since the slice result itself
   diverges under perl's pre-existing leniency). The WRITE path keeps the
   destructive `emitAutovivContainer` (its `$h{a}{b}=val` semantics are
   pre-existing and unchanged).
7. Pre-existing survey gaps (see CLAUDE.md / earlier notes):
   - ~~`socketpair` unimplemented~~ — **DONE, D355 (§12.13).** Added
     `perl_socketpair_fh` (socketpair(2) + fdopen + pv_attach_fh on both ends
     — the same mechanism socket()/pipe() use) + an emitCall dispatch case, so
     `socketpair($a,$b,AF_UNIX(),SOCK_STREAM(),0)` works (with or without
     `use Socket`). Tests: `tests/d355_socketpair_{smoke,deep}.pl`.
   - `/g` over a literal — **characterization refined 2026-12-28:** the common
     shapes WORK (perlc matches perl for `$s =~ /(\d)/g` and for a variable
     holding a literal). The real gap is a *true literal target* in a while
     loop — `while ("a1b2c3" =~ /(\d)/g)`: perl iterates 1,2,3, perlc matches
     `1` forever (pos is per-variable; a constant target has none). Pathological
     code (matching /g against a constant), left unfixed.
   - Still open: `\$_[0]{v}` mis-parsed; a native qualified call with
     `my $var = <constant>` in its arg list inside an inlined module → LLVM
     verify error; the `/nope` 404 path hangs; `Mojo::Util::getopt`
     unimplemented; `\*$fh` glob-ref-to-lexical-fh unsupported; IO::Poll
     default exports.

### 12.5 Next steps (after this commit)

- `/q` query-string parse (`Mojo::Parameters::pairs`) — **DONE, D348
  (§12.7):** `GET /baseline11?a=3&b=4` now returns 7; `param('m')` varies
  with m on `/json/:count`.
- The nondeterministic `free(): invalid size` crash seen under load —
  **DONE, D350 (§12.8):** element `local` (`local $h{k}` / `local $a[i]` /
  `local @h{KEYS}`) cached the raw element cell pointer; an in-scope element
  assignment frees and replaces the cell (`perl_hash_set_str__nolock` /
  `perl_array_set_impl`) or `delete` removes it, so the scope-exit restore
  read/wrote freed memory (ASan: heap-use-after-free in
   `perl_local_restore_to`; under load: `free(): invalid size` abort, which
   the prefork manager masked by restarting the crashed worker). The save
   now remembers the container + key (or resolved index) and re-resolves the
   cell on restore. 4800-request load: 0 aborts, 65/65 workers survive.
- **Block-scope match restore (new finding, 2026-12-27):** real perl also
  saves/restores the match state at **every block scope exit** (bare/`if`/
  `while`/`foreach`/`do`/nested blocks — probe `/tmp/opencode/probe/p_blk.pl`,
  cases t1–t11: a match inside an `if` block does not leak to the code after
  it; `$&`/`` $` ``/`$'`/`%+` included). D348 covers sub/eval boundaries
  only; block-scope restore is a separate, self-consistent gap (no block
  snapshots exist on the stack, so nothing double-restores). **DEFERRED —
  marked IMPORTANT (2026-12-28):** full research, the confirmed perl semantics
  (incl. the `last`/`next`-to-loop-body-depth rule), the complete scope map
  (2 code paths, ~10 emission sites, special If paths, expression-context
  control flow), a design sketch, the performance sub-problem (per-block
  deep-clone `perl_match_save` would regress loops — the codebase's own
  bare-block vectorizer warning applies), and the oracle probes EMBEDDED
  (the `/tmp` probe is volatile) are all in
  `docs/d349_block_scope_match_design.md`. Pick it up from there.
- **Same-sub recursion `$1` leak (accepted divergence, D348):** perl
  propagates the deepest same-sub recursion frame's match outward to the
  outermost same-sub caller (probe `p_sem8.pl` P1–P3: `leaf|after[q1]|
  after[q1]`), because perl's save-stack is per-caller-slot, not per-frame.
  perlc's blanket per-frame snapshot confines each frame's match to itself
  (`after[q2]`). All distinct-sub chains, mutual recursion with a
  non-matching base, and eval/die unwinding match perl exactly. The
  safe-recursion pattern (save `$1` to a lexical before recursing) matches.
- Pre-existing gaps found while verifying D348, **not** part of it:
  bare `` $` `` / `$'` reads are a lexer gap (the backtick starts a
  backtick-command token that swallows the rest of the file — the IR shows
  the assignment silently becoming undef and the following statements
  vanishing; D343's tests avoid these forms for this reason); `%+` reads
  (`%+{name}`, `keys %+`) are broken in every form; `` $` ``/`$'` inside
  double-quoted strings print literally (interpolation gap). D348 snapshots
  and restores all of these correctly — they are just not observable
  through the broken read paths yet.

### 12.6 Diagnostic / environment notes

- **Stale-server hazard:** leftover compiled binaries holding the port give
  false observations. Always `kill -9 $(pgrep -x <name>)`, confirm the port
  is free with `ss -ltn`, then relaunch. Wrap curls in `timeout`; use
  `grep -a` on logs.
- **Compile protocol:** `PERL5LIB=<fulltree> perlc -I<fulltree> probe.pl -o
  bin`. `--debug` traces which `.pm` files are inlined; `--emit-ir` writes
  `<srcbasename>.ll` next to the source (not stdout).
- **Clean module tree:** use `/tmp/opencode/fulltree` (a full copy of
  site_perl) for instrumentation; partial shadow dirs do not boot.
- perlc hash traversal order differs from perl's (keys/values are consistent
  within each impl) — never diff key order across impls.

### 12.7 D348 — match-variable dynamic scoping across sub/eval boundaries

**The `/q` bug (Bug #1), root cause.** `Mojo::URL::parse` matches the
RFC-3986 regex with the query in capture `$7`, then calls
`$self->path($5)` → `Mojo::Path::merge` → `Mojo::Path::parse`, which runs
`s!^/!!` / `s!/$!!` (`Mojo/Path.pm:108-109`) — **no-group matches**. Every
match in perlc runs `install_match_captures`, which clears
`perl_captures_[1..10]` with no save/restore, so those two no-group matches
wiped `$7` before `$self->query($7)` read it: the query string was lost and
`/baseline11?a=3&b=4` returned 0 instead of 7. Real perl's `$1`…/`$&`/`` $` ``/
`$'`/`%+` are **dynamically scoped** — a sub call saves them at entry and
restores them at exit (probes `p_sem.pl`…`p_sem8.pl`, real perl 5.44).

**Fix.** A per-thread match-state snapshot stack, saved at sub entry and
restored to the entry depth before every return:

- `src/runtime.c`: `MatchSnap` (deep clone of `perl_captures_[1..MAX]`,
  `perl_plus_hash`, and the `s_dollar_amp/pre/post` structs with strdup'd
  `sval`s — the raw buffers are `free()`d by the next match, so a shallow
  copy would dangle). `perl_match_save()` / `perl_match_restore_to(depth)` /
  `perl_match_free_all()`. `restore_to` frees every snapshot above `depth`,
  applies the one at `depth` (MOVING ownership into the live slots), and
  consumes it — this keeps the stack disciplined across nesting and makes a
  die's unwinding cheap.
- `src/codegen.cpp`: `instrumentMatchSaveRestore()` — an i32 alloca holding
  the save depth, the `perl_match_save` call after the entry block's leading
  allocas (the `instrumentRecursion` position), and a `perl_match_restore_to`
  before **every** `ReturnInst` (the post-process shape covers explicit
  returns, the implicit last-expr return, and blocks LLVM creates later).
  Wired into all three sub-body emission paths: `emitSub`,
  `emitSubAiVariant` (`_ai`), and the `NK::AnonSub` inline emitter. Named
  subs are called by **direct LLVM call**, so runtime-dispatch hooks would
  not fire — the instrumentation has to live inside each sub function.
- **die:** a die skips every sub frame's restore, so `perl_eval_push`
  records the snapshot depth per eval frame (`s_eval_match_depth`) and
  `perl_die` unwinds to it before `cleanup_unwind_to` — a caught die leaves
  the caller's captures intact, exactly like perl (probes D1–D4: caught die,
  nested eval, deep chain, `$&`). `perl_eval_pop` consumes the snapshot on
  normal exit; `perl_exit_unwind` frees the stack.
- **Gated:** codegen emits the calls only when `scanMatchGlobalUse` found a
  match global (`$1..%+`/`$&`/`` $` ``/`$'`) somewhere in the program, and
  the runtime eval paths gate on the same flags — programs that never read a
  match global emit nothing and pay nothing.

**Verification.** `bootcheck.sh` 4/4; the `/q` route: `?a=3&b=4`→7,
`?x=10`→10, `?z=-2&y=5`→3, POST `-d 5 ?a=1&b=2`→8; `/json/:count`
`param('m')` scales with m (m=2→59.94, m=5→149.85, m=9→269.73). Probe suite
`p_sem5` (the Mojo URL shape) and `p_sem7` (3-level + mutual recursion)
byte-match; die/eval probes match. Gates: `make test-all` and `make
test-opt2` green. Regression tests: `tests/d348_match_scope_{smoke,deep}.pl`
— they exercise the contract the fix guarantees and deliberately EXCLUDE
the two known divergences (§12.5: block-scope restore, same-sub recursion
`$1` leak) and the broken read paths (bare `` $` ``/`$'`, `%+{name}`).

**Leak check (verified, not a D348 issue).** `tools/leakcheck.sh` on the
deep test reports ~970 B in 40 allocs — but a clean HEAD worktree build
reports the SAME 973 B / 40 allocs on the same program (and identical
counts on minimal probes with and without match globals: a no-regex
recursive-sub program leaks 48 B in both builds). The snapshot stack adds
zero allocations-per-program beyond the pre-existing family: `$1` clones
made for string interpolation and unused lexicals holding owned return
values (the D286/D287 lineage). No leak trace through
`perl_match_save`/`perl_match_restore_to`/`match_snap_free` in either
build. Pre-existing, out of scope here — do not bundle; the `tests/leak_*`
gates stay green.

### 12.8 D350 — element `local` save/restore use-after-free (the under-load crash)

**Defect.** `local $h{k}` / `local $a[i]` / `local @h{KEYS}` saved the
element's current value through the plain `perl_local_save` path, which
caches the raw `PerlValue*` cell pointer. But perlc element assignment
frees and replaces the cell (`perl_hash_set_str__nolock` and
`perl_array_set_impl` do `perl_free(e->val); e->val = perl_clone(val)`),
and `delete` removes the entry entirely — so whenever the localized
element was reassigned or deleted inside its own local scope, the
scope-exit restore read/wrote freed memory. Under load this surfaced as
the nondeterministic `free(): invalid size` abort; ASan pinpoints it as
heap-use-after-free in `perl_local_restore_to` (read of the freed cell),
freed by `perl_hash_set_str__nolock` during a slice-assign in
`Mojolicious::Controller::render` — the app localizes `@h{...}` keys and
then slice-assigns the same hash, a very common Mojo idiom. The prefork
manager masked the crash by restarting the killed worker, which is why it
looked like "random dropped requests under load" rather than an obvious
abort.

**Fix** (runtime.c + runtime.h + codegen.cpp). Two new local-stack entry
types, `LOCAL_HASH_ELEM` (10) / `LOCAL_ARRAY_ELEM` (11), saved via new
`perl_local_save_hash_elem` / `perl_local_save_array_elem`: the entry
remembers the CONTAINER and the KEY (an owned clone; const keys route
through `perl_alloc_string` + `perl_hash_lvalue_sv` so save and restore
use the same resolver and `s_key_wide` stays deterministic) — or the
container and the resolved non-negative index for arrays — and the
restore RE-RESOLVES the current cell (`perl_hash_lvalue_sv` /
`perl_array_lvalue`, both autoviv/pad like the save-side resolvers)
instead of trusting a cached pointer. This also makes a deleted localized
element restore the way perl restores it (the element comes back with
its saved value). `local @h{KEYS}` slices now save through the same
element path per key. Refcounted tags keep the owned-clone save mode
(`saved2 != NULL`); everything else uses the snapshot clone
(`local_snapshot_value`, factored out of the old save body; the LOCAL_SCALAR
restore body is factored into `local_restore_snapshot` — pure refactor,
scalar path unchanged).

**Second bug caught while testing the fix.** Storing the array index in
`ptr2` collided with the `LOCAL_SAVED_CLONE` heuristic: `local $a[1]`
(idx 1) makes `ptr2 == (void*)1`, which the restore chain's
`else if (e->ptr2 == LOCAL_SAVED_CLONE)` branch caught BEFORE the type
checks, treating the `PerlArray*` as a `PerlValue*` and corrupting the
array (the array silently went empty — count 0 after the scope). Fixed by
checking the two element TYPES before that ptr2-keyed heuristic; the
heuristic now only sees genuine LOCAL_SCALAR-clone entries.

**Verification.** Probe `p_d350.pl` (10 shapes: hash elem replaced, hash
slice, array elem, array elem + push, closure value, delete-in-scope,
die/eval unwind, nested locals, negative index, ref value) — pre-fix it
aborted `free(): invalid size`; post-fix it byte-matches perl and is
ASan-clean (0 AddressSanitizer errors). Mojo app: `bootcheck.sh` 4/4;
`load.sh 16 300` = 4800 requests, 0 worker failures, 0 abort markers in
the app log, all 65 workers survived, post-load responses correct.
Existing element-local tests (`d41_local_elem*`, `d49_sig_warn`,
`ctr_pin_scope_deep`, `local_loop_exit_deep`) still byte-match. Gates:
`make test-all` 1043/1043 PASS (incl. the two new tests) and
`make test-opt2` green. Regression tests:
`tests/d350_local_elem_{smoke,deep}.pl` — replacement in scope, slice
assign, delete-in-scope restore, closure/refcounted values, nested
scopes, die/eval unwind, negative index, deref forms (`local $ref->{k}` /
`local $ref->[i]`), bare element local, multiple element locals in one
scope, sub boundary, key captured at local time.

### 12.9 D351 — real `0x02` byte collides with the D51 escaped-literal marker

**Defect.** The lexer marks an escaped-literal `\$` / `\@` / `\{` / `\[` /
`\-` / `\:` with a leading `0x02` byte (D51) so `parseStringInterp` can tell
it apart from a real interpolation trigger. A **real** `0x02` byte produced
by an escape (`\x02`, `\x{2}`, octal `\002`) was indistinguishable from the
marker: the scanner consumed it as a marker and dropped it
(`"\x01\x02\x03"` → perlc `[1,3]` vs perl `[1,2,3]`), and a real `0x02`
immediately before an interpolation trigger suppressed the trigger —
`"\x02\$y"` both lost the byte and read `$y` as a live (undef) interpolation.
`\x02` alone or at the buffer end was accidentally kept (the marker rule
needs a following byte). Not a Mojo shape (`\x0d\x0a` never produced a
`0x02`), but a genuine correctness bug for binary strings.

**Fix** (`src/lexer.cpp`, one site). In `appendEscape`'s `putCode` lambda —
the single choke point every string escape funnels through (`\xHH`,
`\x{HEX}`, octal `\NNN`) — a `cp == 0x02` is now encoded as **marker + self**
(`[0x02, 0x02]`). `parseStringInterp`'s existing rule ("emit the next byte
literally, skip both") decodes the pair back to one real `0x02`, and anything
after it is rescanned fresh, so a following trigger interpolates normally.
This covers every buffer that reaches the scanner — dq strings, `qq(...)` /
`qq{...}` / `qq<delim>`, `qx` (both the brace loop and `readString`), and
interpolating heredocs (`processEscapes`) — because every `appendEscape`
caller produces a marker-bound buffer; the non-interpolating forms (single
quotes, `q{...}`, `<<'EOT'`) never call `appendEscape` and are untouched.
The TR lists, regex patterns, and s/// replacement text pass escapes through
verbatim (runtime `tr_expand` / PCRE2 / `preprocessReplEscapes` handle them),
so they never contain lexer-made `0x02` bytes and are unaffected.

**Deliberately NOT fixed here:** a **raw** `0x02` source byte (a literal
control character typed into the source) still collides. Escaping it at the
raw-byte append sites would double-encode the Mojo `has`-default
reconstruction path (main.cpp:1478), which re-lexes already-encoded string
buffers as source text — the pair `[0x02,0x02]` would become four bytes.
The raw-byte case is vanishingly rare (editors do not emit control bytes);
the escape-produced case (the reported one) is what this fixes.

**Verification.** Probes `p_d351` / `p_d351b` byte-match perl 5.44 across
all shapes (repro, alone/doubled/runs, before triggers and escaped sigils,
octal, brace-hex, qq forms, heredoc, qx/backtick, non-interpolating pins,
`${...}`/`@arr` after the byte, concatenation, chr() equality). 21 existing
escape/interp regression tests re-run clean (backtick_qx_escapes, d104
heredoc, d107/d109 subst escapes+interp, d108 string escapes, d120, d244,
d262, d308, d316, bare_q_delimiter). Gates: `make test-all` and
`make test-opt2` green. Regression tests:
`tests/d351_x02_marker_{smoke,deep}.pl` (bytes observed via
`unpack("C*", ...)`, so no control characters land in the harness diff).

### 12.10 D352 — read-direction slice autovivification

**Defect.** `@{$o->{x}}{qw(a b)}` over an undef `$o->{x}`: real perl
autovivifies `$o->{x}` into a HASH ref (a later `exists` is true; the slice
KEYS themselves are not created), two levels deep autovivify both levels, an
array slice autovivifies into an ARRAY, and the `foreach`/`map`/`grep`
iteration contexts autovivify too. perlc resolved a slice's base as a plain
read — `emitExpr(base)` + `perl_deref_hash`/`perl_deref_array`, which hand
back a THROWAWAY container for undef — so the slice read from nothing and
left no trace (`exists $o->{x}` stayed false). D346b had fixed only the
one-level WRITE direction.

**Fix** (`src/codegen.cpp`, five read sites + two helpers, no new runtime
code). Route the slice base through `emitAutovivContainerRO(node, wantHash)` —
a new READ-ONLY, non-destructive mirror of the existing `emitAutovivContainer`
chain walker (the one `$h{a}{b}{c}=val` assignments use). Like it, RO autovivifies
every missing level into the container the NEXT step needs, so a hash slice over
`$o->{x}`, `$o->{x}{y}`, `$o->{x}{y}{z}` creates each undef level as a hash and
an array slice creates it as an array. The difference is the leaf: RO resolves
each level's element lvalue cell (`perl_hash_lvalue_sv` / `perl_array_lvalue`,
which create an undef entry for a missing key) and autovivifies THAT CELL with
`perl_cell_autoviv_hash` / `_array` — non-destructive (see below). A scalar-ref
base stays an ordinary deref (autoviv-from-undef-SCALAR is the documented D50
gap, unchanged). The DerefHash unwrap mirrors the lvalue-slice path. Sites:
`emitArrayPtr`'s HashSlice (list context) and ArraySlice (list context),
`emitExpr`'s HashSlice and ArraySlice (scalar/other context), and
`emitSliceCells` (the D299 `$_`-aliasing path behind `foreach`/`map`/`grep`
over a slice — `wantHash` follows the slice kind). Each keeps the old
`emitExpr` + deref as the fallback when the base is not autovivifiable. The
WRITE path (`$h{a}{b}=val`) keeps the destructive `emitAutovivContainer`
unchanged.

**The gate (`isSliceAutovivRoot`) is load-bearing.** `emitAutovivContainerRO`'s
base case (inherited unchanged from `emitAutovivContainer`) frees its
`emitExpr` base IMMEDIATELY after the deref, but the read
path's plain branch frees `sliceRef` only AFTER the slice copied its elements.
Routing an owned-temporary base (anon-array/hash literal, call, method call)
through the walker therefore freed the base out from under the
slice (`@{[9]}[0]` came back undef, and a later read of the freed value could
hand the LLVM verifier a garbage operand — a compiler crash). So the autoviv
walk runs ONLY for the five slot-root kinds the lvalue-slice write path
accepts (`HashElem`/`ArrayElem`/`ArrowDeref`/`ScalarVar`/`DerefScalar` — the
`isSliceAutovivRoot` helper); every other base keeps the plain
`emitExpr` + deferred-free path, byte-identical to pre-D352. (Anon/temporary
bases have no slot to autovivify into anyway, so skipping them also matches
perl's observable behavior.) The first ungated attempt also read the
`av`/`hv`/`ctr` locals before guaranteed assignment once the gate made the
autoviv call conditional — they are now initialized to `nullptr` at their
declarations. Caught by `arg_forward_deep` / `rmw_ops_deep` (both `@{[...]}[…]`
shapes) before commit; both byte-match after the gate.

**Verification.** Probes byte-match perl 5.44: one/two/three-level chains,
hash and array slices, `foreach`/`map`/`grep` iteration, named-hash and
named-array element bases, scalar context, the `@$r{keys}` sigil-chain form
(base is the variable — no side effect on it), existing-base reads (missing
keys NOT created, same container), and write-into-an-autovivified-base (the
D346b shape, still working). Anon/temporary bases are unchanged from HEAD
(`@{[9]}[0]`, `@{[1,2,3]}[0,1]` correct; the scalar-context anon slice
`scalar(@{[5,6]}[1])` is a SEPARATE pre-existing bug, §12.4 item 5). All 14
existing slice tests re-run clean (d114, d249, d346b, d73, d81,
exporter_slice_keys, foreach_slice_alias), plus `arg_forward_deep` and
`rmw_ops_deep`. Gates: `make test-all` and `make test-opt2` green.
Regression tests: `tests/d352_slice_autoviv_read_{smoke,deep}.pl` — the deep
test's case 10 pins the non-destructive behavior (a slice through a defined
non-ref base leaves the base intact). They deliberately EXCLUDE the other
adjacent still-open divergences found while investigating (§12.4 items 3-5:
the two-level slice WRITE, slice string interpolation, the scalar-context anon
slice) and the D50 undef-scalar-base gap.

**Non-destructive read (the defined-non-ref edge case).** Reading a slice
through a base that holds a DEFINED NON-REF value (`$o{x} = "abc"; @{$o{x}}{k}`)
must not destroy that value. Perl dies ("Not a HASH reference"); HEAD's read
path left it intact via a throwaway deref; D352's first cut REPLACED it with
`HASH(0x...)` (the write-path `perl_hash_autoviv_hash` autoviv semantics). The
shipped fix therefore routes every slice base through a new read-only chain
walker `emitAutovivContainerRO` (a case-for-case mirror of
`emitAutovivContainer`): each level resolves the element's lvalue cell
(`perl_hash_lvalue_sv` / `perl_array_lvalue`, which create an undef entry for a
missing key) and autovivifies THAT CELL with `perl_cell_autoviv_hash` /
`_array` — non-destructive (hash/array ref returned as-is, UNDEF cell gets a
fresh container stored, any other defined value gets a THROWAWAY, never
replaced). Const keys go through `perl_alloc_string` + `perl_hash_lvalue_sv`
(the D350 deterministic `s_key_wide` pattern). So undef bases still autovivify
(the item) and non-ref bases survive intact. The WRITE path keeps the
destructive `emitAutovivContainer` (its `$h{a}{b}=val` semantics are
pre-existing, unchanged). Tied hashes are unaffected (`perl_hash_lvalue` routes
through `tie_hv_fetch_cell`; all tie tests re-run clean). Test:
`d352_slice_autoviv_read_deep.pl` case 10. (Element-assignment writes
`$h{a}{b}=val` keep the destructive `emitAutovivContainer`; SLICE writes
`@{BASE}{k}=...` later got their own full-chain, non-destructive autovivification
in D353 — §12.11.)

### 12.11 D353 — slice-WRITE base autovivification (full chain)

**Defect.** A slice WRITE over an undef base must autovivify the base (and
every intermediate level) into the container it writes into, as perl does:
`@{$q->{c}{d}}{qw(k)} = (1)` creates BOTH `$q->{c}` and `$q->{c}{d}`;
`@{$o->{x}}[0,1] = (1,2)` creates `$o->{x}` as an ARRAY; `@{$p}{k} = (3)` over
an undef scalar `$p` turns `$p` into a HASH. perlc had two gaps: (1) the
HASH-slice write path used the D346b idiom (`emitLValue` +
`perl_cell_autoviv_hash`), which autovivifies only the FINAL level — `emitLValue`
on a multi-level ArrowDeref chain reads its intermediates via `emitExpr`, so an
undef intermediate dereffed to a throwaway and the write was dropped; (2) the
ARRAY-slice write path had NO autovivification at all — a plain
`perl_deref_array(emitExpr(base))` throwaway for undef. (Gap 2 was found while
reproducing gap 1; same defect class, fixed together.)

**Fix** (`src/codegen.cpp/h`, two write sites + one helper). New
`emitSliceWriteAutoviv(refNode, wantHash)`: container roots (HashElem /
ArrayElem / ArrowDeref) go through `emitAutovivContainerRO` — the FULL-chain,
NON-destructive walker from D352 (autovivify undef, return an existing ref,
throwaway a defined non-ref); ScalarVar / DerefScalar roots keep the cell-based
helper (`perl_cell_autoviv_hash` / `_array` on the scalar's own cell), which
autovivifies the SCALAR itself — `emitAutovivContainerRO`'s base case is an
ordinary deref (the documented D50 gap) and would not turn an undef `$p` into a
container, but perl does. Wired into the lvalue HashSlice path
(`@{BASE}{k} = ...`, wantHash=true) and the lvalue ArraySlice path
(`@{BASE}[i] = ...`, wantHash=false); each keeps its previous plain-deref read
as the fallback for root shapes the helper does not autovivify (call / method
results — owned temporaries with no slot). Non-destructive for a defined non-ref
base (perl dies on that shape; perlc stays lenient without clobbering the value,
matching D346b's `perl_cell_autoviv_hash` and the D352 read path).

**Verification.** Probes byte-match perl 5.44: two/three-level hash-slice
writes, mixed hash→array→hash chains, two-level array-slice writes, undef
ScalarVar roots (hash + array), one-level D346b regression, defined-ref bases
filled in place (same container), read-back (slice + individual), write-then-read
across statements (D353 write + D352 read), accumulating + overwriting slice
writes, string/numeric values. All 14 existing slice tests + D346b + D352 +
arg_forward_deep / rmw_ops_deep re-run clean. Gates: `make test-all` and
`make test-opt2` green. Regression tests:
`tests/d353_slice_autoviv_write_{smoke,deep}.pl` — they deliberately EXCLUDE the
defined-non-ref base case (perl dies on it, so it cannot be byte-matched; perlc
is lenient and non-destructive there).

### 12.12 D354 — qw key list in a deref-form hash slice string interpolation

**Defect.** Inside a double-quoted string, a deref-form hash slice with a
`qw(...)` key list interpolated as EMPTY: `"@{$s->{st}}{qw(m n)}"` gave perlc
`[]` vs perl `[1 2]`. The named form `@h{qw(m n)}` worked. Cause: the
interpolation scanner's `parseSubscriptGroup` (which handles `@{EXPR}{keys}` and
`$$name{keys}`) comma-splits the hash-key content and re-lexes only `$`/`@`-
prefixed parts, treating everything else as a literal string key — so `qw(m n)`
became ONE literal key "qw(m n)" and the slice read one nonexistent key (undef →
empty string). The comma-split is deliberate (a bareword handed to
`parseExprListFromTokens` would be a parse error — the token parser has no
in-key bareword-quoting context).

**Fix** (`src/parser.cpp`, one site). In `parseSubscriptGroup`'s hash-key branch:
when the `{...}` content is qw-LEADING (`qw` + a delimiter — a non-alnum,
non-underscore, non-space char), hand the WHOLE content to
`Lexer + parseExprListFromTokens`, exactly like the named `@h{qw(...)}` path
already does, so qw expands to the individual keys (commas inside qw and qw
mixed with `$`/`@` keys included). `$`/`@`/bareword-leading content keeps the
comma-split unchanged (bareword keys are literalized there — perlc's existing
lenient behavior; perl itself rejects bareword keys inside a string slice). A qw
NOT leading (e.g. `{$x, qw(a b)}`) still hits the comma-split and its qw part
stays literal — a rare mix, left as-is. The expansion is gated to the exprRef/slice form: the nameRef `$$name{qw(...)}` form (D120 single-deref) keeps the comma-split, its single-element ArrowDeref not mapping to a qw slice.

**Verification.** Probes + tests byte-match perl 5.44: the item shape, qw with
`[`/`!` delimiters, qw + a `$var` key, a nested deref base (`@{$obj->{a}{b}}{qw(x
y)}`), single-key qw, a slice on a hash ref held in a scalar, two slices in one
string, string values, and the named-form / `@array`-key / `$var`-key /
array-slice regression shapes. 17 interpolation + slice regression tests re-run
clean (d73, d107, d108, d109, d120, d244, d262, d316, D352, D353, d114, d346b).
Gates: `make test-all` and `make test-opt2` green. Regression tests:
`tests/d354_slice_str_interp_{smoke,deep}.pl`. Two shapes are deliberately
EXCLUDED (neither byte-matchable): bareword keys (`{m,n}` — a perl compile
error, "Search pattern not terminated") and comma-separated qw (`{qw(m,n)}` —
perl warns "Possible attempt to separate words with commas" + "Use of
uninitialized value in join" and yields `[]`; perlc emits neither warning, a
pre-existing warning-coverage gap).

### 12.13 D355 — socketpair (item 7 survey gap)

**Defect.** `socketpair` was unimplemented: `use Socket; socketpair($a,$b,
AF_UNIX(),SOCK_STREAM(),0)` died "Undefined subroutine &main::socketpair" at
run time. perlc had socket(), bind(), listen(), accept(), connect(), send(),
recv(), shutdown() as emitCall builtins dispatched by name, but no socketpair.

**Fix** (runtime.c + runtime.h + codegen.cpp). New `perl_socketpair_fh(a, b,
domain, type, proto)`: calls socketpair(2), fdopen()s both ends, sets them
unbuffered, and attaches each IN PLACE via `pv_attach_fh` — the same mechanism
socket()/pipe() use (the D330 `fhLValue` path resolves the two handle args, so
element/hash-cell targets attach correctly). Returns 1 on success, undef on
failure (bad domain/type, or an fdopen failure — which closes both fds). RT
declaration + an `if (n.name == "socketpair")` emitCall case added right after
socket. Works with or without `use Socket` (name dispatch, like socket).

**Verification.** Tests byte-match perl 5.44: creation + tie (r=1, both ends
defined), syswrite/sysread round-trip, bidirectional stream, SOCK_DGRAM,
bad-domain → undef, multiple sequential transfers, a 1024-byte transfer with
partial-read accumulation, two independent pairs (no cross-talk), handle
lifetime across a sub return, and a bare call (no `use Socket`). NOTE: the
tests use syswrite/sysread — perl's `print $fh` to a socket BUFFERS by default
and would deadlock a print-then-read test (a test-design trap hit while
probing, not a perlc issue). Gates: `make test-all` + `make test-opt2`. Tests:
`tests/d355_socketpair_{smoke,deep}.pl`.
