# `use if` in perlc

`use if COND, MODULE => ARGS;` loads MODULE (and calls its `import` with
ARGS) only when COND is true. `no if COND, MODULE => ARGS;` calls
`unimport` instead. This page says how perlc decides COND, what it can and
cannot evaluate, and where its answer can differ from perl's.

Closed as MVP blocker #4's last item on 2026-12-05 (`docs/mvp_blockers.md`).

## When the condition is evaluated

In perl, `use` runs at BEGIN time: COND is evaluated while the program is
being compiled, before any of it runs. `if.pm` cannot see run-time values
either. perlc evaluates COND while it compiles the program, which is the
same moment. For a condition about perl or the platform, the answer is
exact.

The difference is *where* compilation happens. perl compiles and runs in
one process on one machine; perlc compiles once and the binary runs later,
possibly elsewhere. A condition that reads the build machine's environment
or files is answered on the build machine and that answer is built into
the binary. perlc does not cross-compile (the target is the build host's
platform and perl), so platform and version conditions cannot go stale.
Environment and file conditions can, and are listed below.

## What perlc evaluates

### Exact (the same answer perl gives on the build host)

| Form | Value in perlc | Example |
|---|---|---|
| `$^O` | `"linux"` | `use if $^O eq 'MSWin32', 'Win32::Console';` |
| `$]` | `5.044000` (number; `"$]"` is the string `5.044000`) | `use if $] < 5.008, 'IO::Scalar';` |
| `$^V` | `v5.44.0`, compared as a version object (as `version.pm` does) against v-strings, `"5.10.0"`, `5.010` | `use if $^V ge v5.10.0, ...;` |
| `$Config{KEY}` | the host perl's `%Config` (`src/config_data.h`); only after `use Config`, as in perl. `$main::Config{KEY}` from another package | `use if $Config{useithreads}, 'threads';` |
| `use constant` names | the constant's value, evaluated by the same rules (a constant defined as `$^O eq 'MSWin32'` works). Constants of the current package and of `main::` | `use constant DEBUG => 0; use if DEBUG, 'Data::Dumper';` |
| `defined &NAME` | true if `sub NAME` appears earlier in the file (perl has compiled it by then; a later one is not defined yet), NAME is a constant, NAME was imported by an earlier `use` (`use POSIX qw(floor); use if defined &floor, ...`), or NAME is a sub of a native module used earlier (`defined &POSIX::floor`). `defined &DynaLoader::boot_DynaLoader` is true | `use if defined &DynaLoader::boot_DynaLoader, Storable => qw(dclone);` |
| `eval { require MODULE; 1 }` | true if perlc has MODULE natively or finds `MODULE.pm` on its search path (`-I`, `PERL5LIB`, `use lib`, the host perl's `@INC`) | `use if !eval { require JSON::XS; 1 }, 'JSON::PP';` |
| literals and operators | numbers (`1_000`, `0x1f`, `0b11`, `017`), strings, v-strings; `!` `not` `&&` `||` `//` `and` `or` `xor` `?:`; `==` `!=` `<=>` `<` `>` `<=` `>=`; `eq` `ne` `cmp` `lt` `gt` `le` `ge`; `+ - * / % **` `.` `x`; bit operators; `=~` / `!~` with a literal pattern (flags `i m s x`); `do { ... }` (pragma statements inside are skipped) | `use if $] >= 5.010 && $^O ne 'MSWin32', ...;` |

A short-circuited operand is not evaluated, just as perl does not run it:
`use if $^O eq 'MSWin32' && $Win32::VERSION >= 0.5, ...` is false on Linux
without perlc needing to know `$Win32::VERSION`.

### Read on the build machine and frozen into the binary

| Form | Read when perlc compiles |
|---|---|
| `$ENV{NAME}`, `exists $ENV{NAME}`, `defined $ENV{NAME}` | the build environment |
| `-e -f -d -l -r -w -x -s -z` on a path | the build machine's file system |

`use if $ENV{AUTHOR_TESTING}, 'Test::Pod';` therefore follows the variable
as it was set when `perlc` ran, not when the binary runs. To change the
choice, rebuild with the variable set. These forms are rare outside test
suites and developer tooling.

### Not evaluated: warning, then false

perlc cannot know these at compile time:

- any other variable: `$Foo::VERSION`, `$x`, `@ARGV`, `$0`;
- `-t` (whether a handle is a terminal has no build-time answer);
- calls to subs or builtins other than the forms above, string `eval`,
  `do FILE`, interpolated strings (other than `"$]"` / `"$^O"`), patterns
  with interpolation.

The condition counts as false (the module is not loaded) and perlc prints,
at compile time:

```text
perlc: warning: the condition of `use if` at FILE line N uses $Foo::VERSION, which perlc cannot evaluate at compile time; treating it as false
```

The program still compiles. If the module is needed, write the condition
with one of the forms above, or `use` the module unconditionally.

## What happens after the decision

perlc rewrites the statement in its token stream before anything else
sees it (`inlineModules`, `src/main.cpp`):

- true: `use if COND, MODULE => ARGS;` becomes `use MODULE ARGS;` (and
  `no if` becomes `no MODULE ARGS;`). Everything a plain `use` does then
  applies: inlining the module, `@EXPORT` / import lists / `:tags`, pragmas
  (`no if $] >= 5.022, warnings => 'redundant'` really turns the category
  off), `use constant`, `use lib`.
- false: the statement is removed. The module is not read, so a module
  that does not exist on this platform is no error, as in perl.

As in perl, `use if COND, MODULE => ()` passes MODULE no arguments, which
is its default import (not `use MODULE ()`).

## Differences from perl

- **Frozen environment and file tests** (above).
- **A condition that is an empty list.** `use` evaluates its arguments
  as a list, so in perl a failed `eval { require X; 1 }` or a failed match
  `$^O =~ /win/i` used directly as COND is no value at all: the arguments
  shift and `if.pm` dies "Too few arguments" (or tests the module name
  and loads the next argument). A successful match with capture groups
  yields the captures. perlc evaluates COND as a scalar, so these are
  just false or true. Write `!!eval { ... }`, `eval { ...; 1 } ? 1 : 0`,
  or `!!($^O =~ /win/i)`, which mean the same in both.
- **`use unless COND, MODULE`** is accepted by perlc as the negation.
  perl has no `unless.pm` and refuses the program.
- **`deprecate`** (`use if $] >= 5.019, 'deprecate';`, common in modules
  that left the core) is a no-op in perlc. In perl it warns only for a
  module loaded from perl's own core library directory.

## Source and tests

- `UseIfFolder` (the evaluator) and the rewrite: `src/main.cpp`
  (`inlineModules`). Constant values are recorded in `g_constTokens` when
  `use constant` is processed.
- `tests/use_if_smoke.pl`, `tests/use_if_deep.pl`: compared byte-for-byte
  with perl by `make test-all` (both at the default level and `-O2`).
- `tests/use_if_warn.sh`: the compile-time warning and the short-circuit
  rule (run by `make test-all`, prints `USE_IF_WARN_OK`).
- `tests/use_if_cond_smoke.pl`, `tests/use_if_noop_smoke.pl`,
  `tests/d219_use_if_block_{smoke,deep}.pl`: earlier cases.
