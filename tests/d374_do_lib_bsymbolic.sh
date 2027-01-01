#!/bin/bash
# D374 self-verifying test (see TESTS.md / CLAUDE.md D374).
#
# The --do-lib shared library (runtime `do FILE` / `require`) must be linked
# with -Wl,-Bsymbolic so the .so's internal references to its own subs bind to
# the .so's OWN definitions. Without it those references are R_X86_64_GLOB_DAT
# slots that the dynamic linker resolves through the global scope, where the
# HOST binary's same-named perlsub_* symbols (exported via -rdynamic) win — so
# a do'd/required unit that re-inlines a module the host also has runs the
# HOST's copy of the module's subs. That segfaulted cpan's runtime
# `do LWP/UserAgent.pm` (which re-inlines Encode::Alias via Encode::Locale) in
# Encode::Alias's init_aliases against a NULL %Alias.
#
# A behavioral crash repro is NOT minimally reachable: perlc initializes
# top-level module globals at program start, so the host's module container is
# not NULL by the time a `do` runs (cpan's NULL %Alias needed its specific
# runtime-require-chain init ordering). This test therefore verifies the fix's
# mechanism directly on the emitted .so:
#   1. DF_1_SYMBOLIC is set (the -Bsymbolic marker), and
#   2. there are no GLOB_DAT relocations for the .so's own perlsub_* symbols
#      (the interposable form; -Bsymbolic binds them locally instead).
# The unit below inlines a module and calls one of its subs, so the .so has
# perlsub_* symbols whose addresses are taken (method registration) — exactly
# the references -Bsymbolic must bind locally.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
PERLC=${PERLC:-$ROOT/perlc}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

cat > "$TMP/D374Mod.pm" <<'EOF'
package D374Mod;
our %cache;
sub f { delete $cache{'x'}; return "f-ok"; }
1;
EOF
cat > "$TMP/unit.pl" <<'EOF'
use lib '.';
use D374Mod;
D374Mod::f();
1;
EOF

if ! ( cd "$TMP" && "$PERLC" --do-lib unit.pl -o unit.so ) >/dev/null 2>&1; then
    echo "D374_FAIL: --do-lib compile failed" >&2
    exit 1
fi
[ -f "$TMP/unit.so" ] || { echo "D374_FAIL: --do-lib produced no unit.so" >&2; exit 1; }

# Sanity: the .so must actually carry the module's sub, or check (2) is vacuous.
if ! nm "$TMP/unit.so" 2>/dev/null | grep -q "perlsub_D374Mod"; then
    echo "D374_FAIL: unit.so has no perlsub_D374Mod symbol (test setup issue)" >&2
    exit 1
fi

# (1) DF_1_SYMBOLIC present — the -Bsymbolic marker.
if ! readelf -d "$TMP/unit.so" 2>/dev/null | grep -q "SYMBOLIC"; then
    echo "D374_FAIL: unit.so lacks DF_1_SYMBOLIC (missing -Wl,-Bsymbolic)" >&2
    exit 1
fi

# (2) No interposable GLOB_DAT for the .so's own perlsub_* symbols.
if readelf -r "$TMP/unit.so" 2>/dev/null | grep -qE "GLOB_DAT.*perlsub"; then
    echo "D374_FAIL: unit.so has interposable GLOB_DAT perlsub_ relocs (missing -Bsymbolic binding)" >&2
    exit 1
fi

echo D374_OK