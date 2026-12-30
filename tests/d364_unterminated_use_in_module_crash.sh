#!/usr/bin/env bash
# tests/d364_unterminated_use_in_module_crash.sh — D364: an inlined module
# whose LAST statement is an unterminated `use` (no trailing semicolon,
# nothing after it) made inlineModules() abort with a std::vector
# assertion instead of failing gracefully.
#
# The inlined-module token stream (the recursive inlineModules call) has
# its trailing EOF_TOK sentinel stripped (main.cpp: "strip EOF_TOK so it
# doesn't terminate the combined stream early"). The `use` semicolon-scan
# stops at a depth-0 SEMI or at EOF_TOK (D170); with no sentinel present,
# an unterminated `use` at the very end of the module runs that scan to
# j == tokens.size(), so `useEnd` == tokens.size() — one past the last
# valid index. The backward scans in that function (walking back from
# useEnd to find the module-name token / the `use` keyword) then indexed
# tokens[useEnd] out of bounds: an assertion-failure crash in a debug
# libstdc++ (`vector::operator[]: Assertion '__n < this->size()' failed`),
# not a graceful compile error.
#
# This is the bounds-complement of D170: D170 stopped the semicolon scan
# at the MAIN script's EOF_TOK sentinel, but the inlined-module stream has
# none, so the backward scans needed their own bounds guard. Fix (D364):
# clamp each backward scan's start to tokens.size()-1.
#
# Found via a real-script survey (MVP #11): /usr/bin/cpan aborted this way
# while inlining CPAN::FirstTime's dependency chain.
#
# A crash (or lack of one) isn't something a byte-for-byte stdout diff
# against real Perl can usefully express here (real Perl's own error text
# for malformed input differs from perlc's by design), so this is a
# self-verifying script instead, following the D170/D128 precedent.
# Not part of the harness corpus; run explicitly:
#   bash tests/d364_unterminated_use_in_module_crash.sh
#
# Env: PERLC (default $PROJECT_DIR/perlc)

set -u

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
PERLC_BIN="${PERLC:-$PROJECT_DIR/perlc}"

TMPDIR_D364="$(mktemp -d)"
trap 'rm -rf "$TMPDIR_D364"' EXIT

failures=0
pass() { printf "PASS %s\n" "$1"; }
fail() { printf "FAIL %s\n" "$1"; failures=$((failures+1)); }

# Compile with the given perlc args; fail the check if perlc was
# signal-killed (rc >= 128: SIGABRT from a failed assertion, SIGSEGV,
# etc.) or emitted a crash signature. A graceful compile-error exit is a
# plain small nonzero status (perlc's own `Error: ...` path) or 0.
run_no_crash() {
    local name="$1"; shift
    local out rc
    out=$("$PERLC_BIN" "$@" 2>&1); rc=$?
    if [[ $rc -ge 128 ]]; then
        fail "$name (crashed: exit $rc)"
        return
    fi
    if echo "$out" | grep -qi "assertion\|PLEASE submit a bug report\|Stack dump\|Segmentation fault"; then
        fail "$name (crash signature in output)"
        return
    fi
    pass "$name"
}

mkdir -p "$TMPDIR_D364/lib"
cat > "$TMPDIR_D364/lib/Bar.pm" <<'EOF'
package Bar;
sub b { return "b" }
1;
EOF

# Case 1: the exact trigger — an inlined module (MyMod) whose last
# statement is an unterminated `use Bar`. Before the fix this aborted with
# a vector assertion inside inlineModules' backward scan.
printf 'package MyMod;\nuse Bar\n' > "$TMPDIR_D364/lib/MyMod.pm"
cat > "$TMPDIR_D364/main.pl" <<'EOF'
use strict;
use warnings;
use MyMod;
print "ok\n";
EOF
run_no_crash "unterminated_use_last_stmt_in_module" \
    -I"$TMPDIR_D364/lib" "$TMPDIR_D364/main.pl" -o "$TMPDIR_D364/out1"

# Case 2: a variation — the unterminated `use` is not the module's first
# statement (a well-formed `use` precedes it). Same backward-scan path.
printf 'package MyMod2;\nuse Bar;\nuse Baz\n' > "$TMPDIR_D364/lib/MyMod2.pm"
cat > "$TMPDIR_D364/main2.pl" <<'EOF'
use MyMod2;
print "done\n";
EOF
run_no_crash "unterminated_use_after_wellformed_in_module" \
    -I"$TMPDIR_D364/lib" "$TMPDIR_D364/main2.pl" -o "$TMPDIR_D364/out2"

# Regression: a well-formed inlined module must still compile and run
# correctly — the clamp must not have broken the ordinary case.
cat > "$TMPDIR_D364/lib/Good.pm" <<'EOF'
package Good;
sub g { return 42 }
1;
EOF
cat > "$TMPDIR_D364/main3.pl" <<'EOF'
use Good;
print Good::g(), "\n";
EOF
"$PERLC_BIN" -I"$TMPDIR_D364/lib" "$TMPDIR_D364/main3.pl" -o "$TMPDIR_D364/out3" >/dev/null 2>&1
if [[ -x "$TMPDIR_D364/out3" ]]; then
    out3=$("$TMPDIR_D364/out3")
    if [[ "$out3" == "42" ]]; then
        pass "well_formed_module_regression"
    else
        fail "well_formed_module_regression (unexpected output: $out3)"
    fi
else
    fail "well_formed_module_regression (failed to compile)"
fi

echo ""
if [[ $failures -eq 0 ]]; then
    echo "All D364 checks passed."
    exit 0
else
    echo "$failures D364 check(s) FAILED."
    exit 1
fi