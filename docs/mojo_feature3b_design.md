# Feature 3b design: Mojo::Base import semantics (depends on Feature 2)

## Confirmed facts (why this is feasible)
- perlc EXECUTES inlined module file-scope code at runtime (verified:
  `$Pkg::g_executed = 1; my $x='ran';` in a module → both visible to inlined
  subs, `filescope=[ran] executed=[1]`). So a class-body `has 'name';` WILL run
  when the consuming module's body runs.
- glob-to-code-sub registration already works (`perl_glob_assign` →
  `dyn_sub_install_one` + `perl_register_method`); method dispatch finds the
  result. The `has`/`attr` accessor pattern is byte-identical to perl.
- perlc has a synthetic-sub injection mechanism (`constToks` / `placeExpanded`,
  main.cpp:1285,1375,2761) that emits `sub NAME { ... }` into the compiled
  program.
- AUTOLOAD fallback exists in dispatch.

## The problem
`use Mojo::Base -base;` in real Perl calls `Mojo::Base::import`, which
(a) enables strict/warnings/utf8/feature, (b) `push @ISA,<base>`, (c) installs
`has` in the consuming package via `monkey_patch` → `*{"P::has"} = set_subname(...)`.
perlc skips import, so the consuming package never gets `has`. And perlc tries
to inline Mojo::Base's full body, which has `use constant ROLES => eval {...}`,
`eval { require Role::Tiny }`, `use Mojo::BaseUtil` etc. — more metaprogramming
that we don't want to inline.

## Design: make Mojo::Base a native module
Add `Mojo::Base` (+ `Mojo::BaseUtil`) to perlc's native handling (like
Exporter/Carp/Time::HiRes), i.e. recognize `use Mojo::Base ...` in
inlineModules BEFORE the file-load path, and skip inlining its body. Then:

1. **Inject `has` into the current package P.** Emit (via a new injectToks /
   placeExpanded path, placed after P's `package` statement, NOT the
   constToks top-prepend which is wrong-package)
   ```
   sub has { Mojo::Base::attr(__PACKAGE__, @_) }
   ```
   This must land in P's scope. The `constToks` prepend goes to absolute top
   (wrong package), so this needs a package-qualified injection: emit
   `package P; sub has { ... };` OR rely on currentPackage_ being P and emit a
   bare `sub has {...}` at a point where currentPackage_ == P. Verify which the
   parser/codegen expects; matching the existing `use constant` in-module
   behavior is the reference.

2. **`Mojo::Base::attr` as a native call.** `attr(class, attrs, value, kv)` must
   run the monkey_patch: for each attr name build the accessor closure (captures
   the name + optional default/weak) and register it via the existing
   `perl_glob_assign_sv(class::name, closure, class)`.
   Two implementation options:
   - (a) Native C `perl_mojo_base_attr` that parses args (string|arrayref of
     names, optional default value, weak flag) and drives glob assignment with
     closure creation. Most faithful; the closure creation reuses perlc's
     existing closure/code-ref machinery.
   - (b) Generate a tiny `has` in P that expands statically-known `has 'name';`
     / `has 'name' => 'v';` at COMPILE time into the accessor directly, and falls
     back to a native `Mojo::Base::attr` only for runtime/dynamic `has`. Simpler
     for the common static case (all the framework's `has 'x'` are static).

   Option (b) covers the mojolicious framework (static `has` everywhere) with
   less risk; (a) is the general solution.

3. **Base-class @ISA.** For `use Mojo::Base 'Class'` or `-base`, record the base
   so method dispatch resolves inherited subs. Route through the already-present
   method-dispatch/ISA walk (perl_find_method_dfs). Verify whether perlc's ISA
   model needs the base registered (it may already resolve via the base class if
   it's a native/known sub).

## Scope decisions / where the framework stops
- `-strict`/`-warnings`/`-utf8`/`-feature ':5.16'`: perlc enables strict by
  default in most cases; adding `use warnings` state + `use utf8` source
  decoding + `feature :5.16` (say/ signatures already handled elsewhere) as part
  of the Mojo::Base recognition is desirable but secondary.
- `-role`, `-async_await`: out of scope for now (need Role::Tiny / Future).
- `has ... weak => 1`: optional; skip unless a test needs it.

## Test
- `tests/mojo_base_class_{smoke,deep}.pl`: a package `use Mojo::Base -base;` with
  several static `has 'x'` / `has 'x' => 'v';` plus inheritance from a base
  class with a method — diff vs real perl (use a local perlc-compatible
  Mojo::Base shim first, then the real one once native-handled).
- Ensure `has` returns the invocant when setting (chainable) — matches the
  framework's fluent-interface expectation.
