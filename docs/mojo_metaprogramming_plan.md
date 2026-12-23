# Plan: enable `use MODULE` with custom `import()` and runtime metaprogramming (for Mojolicious/Mojo)

Owner: (investigation) — see findings below. Two features, user-requested (Option 2 + Option 3).

## Context / root cause

perlc validates `use MODULE ARGS` against a module's `@EXPORT`/`@EXPORT_OK`
(`src/main.cpp`, `inlineModules`, two throw sites at lines 2547 and 2725).
`Mojo::Base`'s `import()` is a *custom method* consuming pragma flags
(`-base`/`-strict`/`-signatures`/a base-class name) that are **not** exports,
so perlc throws `Error: "base" is not exported by the Mojo::Base module`.
The `-base` spelling additionally collides with perlc's own `base` pragma,
routing it through the stricter path (a bare `-foo` on another
custom-import module is accepted).

The HttpArena mojolicious entry compiles the **entire Mojolicious 9.x
framework** — 112 `.pm` files, 130 distinct modules, 37 already native-covered,
**93 uncovered**. Every module with a custom `import()` hits the same
validation cascade.

## What perlc ALREADY has (Feature 3 primitives verified present)

- Glob-to-code-sub registration: `perl_glob_assign` (`src/runtime.c`) calls
  `dyn_sub_install_one` **and** `perl_register_method` for a `PERL_CODE_REF`
  RHS (D228). Verified: `*{"Cat::name"} = sub{...}` makes `$c->name` resolve.
- Method dispatch walks the runtime method table (`perl_find_method` /
  `perl_find_method_dfs`) — finds runtime-registered methods. Verified.
- `perl_glob_assign_sv` handles the symbolic `*{"$class::$_"} = ...` form
  used by `monkey_patch`.
- AUTOLOAD fallback in dispatch (`perl_find_method(...,"AUTOLOAD")`, line
  10732-10735).
- A working `has`/`attr` pattern confirmed byte-identical to perl
  (`has4.pl`: `val=x`, `chain_is_obj=yes`).

## What perlc LACKS

1. **Feature 2** — custom-import validation bypass (`main.cpp`). The concrete,
   well-scoped fix. Not yet implemented.
2. **Feature 3a** — `Sub::Util::set_subname` (needed by `monkey_patch`;
   behaviorally a passthrough that returns the coderef). Not implemented.
3. **Feature 3b** — `Mojo::Base` import semantics: perlc skips import, so the
   consuming package never gets `has` defined (it is normally installed by
   `monkey_patch` inside `Mojo::Base::import`). Needs a compile-time hook that,
   on `use Mojo::Base ...` in package P, defines `has` in P pointing at
   `Mojo::Base::attr`, and wires base-class inheritance into method dispatch.

## Design

### Feature 2 — custom-import bypass
Add `hasCustomImport(toks)` next to `scanExports` (`main.cpp:347`): scan for a
`KW_SUB` immediately followed by an IDENT `import` (covers `sub import`,
`sub import(...)`, `sub import;`). Cache per module name in a
`static std::set<std::string> g_customImports` (checked before the re-tokenize
in the loaded-branch). At BOTH validation throw sites (2547 and 2725), if the
module has a custom `import()`, treat every requested name as accepted
(silent skip, matching real Exporter behavior when a module defines its own
import that ignores names). Do NOT change `importList` population (names that
resolve to real exports still import); only skip the rejection.

Edge cases:
- `sub import` inside a `BEGIN { ... }` block still counts (custom import).
- A module with a custom `import` AND real `@EXPORT` — trust the custom import,
  don't validate (real modules that ship a custom import own their namespace).
- Existing behavior for plain `@EXPORT` modules (Exporter-style) unchanged.

### Feature 3a — set_subname
Add `perl_set_subname` in `native_stdlib.c` / `runtime.c`: returns its second
argument unchanged (debug-name only). Register `Sub::Util::set_subname` in the
native dispatch table so `set_subname($name,$code)` → the coderef.

### Feature 3b — Mojo::Base import (deferred until Feature 2 lands)
When `inlineModules` sees `use Mojo::Base FLAGS` or `use Mojo::Base 'Class'`
and the current package is P (not already native-handled):
- Record that P uses `Mojo::Base` + its base class (if a class-name arg, or
  `-base`/`-role`; default `Mojo::Object`/none).
- Inject `sub has { Mojo::Base::attr(__PACKAGE__, @_) }` into P (so class-body
  `has 'name';` / `has name => 'v';` resolves), mirroring real Perl's
  documented expansion.
- Make `Mojo::Base::attr` reachable as a native/runtime call (it dispatches to
  the already-working `perl_glob_assign` monkey_patch path).
- Base-class inheritance: route through method dispatch (already present).

This is iterative — verify against real `Mojo::Base` and fill gaps.

## Work breakdown (agents)
- **Agent A (Feature 2)**: `main.cpp` only. Self-contained, low risk.
- **Agent B (Feature 3a)**: `native_stdlib.c`/`runtime.c` only. Isolated
  (no `main.cpp`), so parallel-safe with A.
- **Agent C (Feature 3b)**: `main.cpp` Mojo::Base import hook — AFTER A lands
  (avoids `main.cpp` edit conflict). Depends on 3a at runtime.

## Gates
- After each agent: `make clean && make` (must build).
- `make test-all` (461/461 expected vs real perl) — must stay green.
- Per-agent smoke+deep tests for `make test-opt2` parity.
