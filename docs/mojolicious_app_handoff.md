# Mojolicious app compilation — current state (handoff)

**Target:** `/tmp/mojo_app/app.pl` — a `Mojolicious::Lite` server app.
**Goal:** compile it into a self-contained static binary by recursively
inlining every `.pm` in its dependency tree through `inlineModules()`.
**Status:** app compiles fully. Gates green. Two commits pushed to `main`.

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
