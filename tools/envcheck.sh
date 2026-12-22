#!/usr/bin/env bash
# tools/envcheck.sh — minimum-viable-environment gate for perlc.
#
# perlc's correctness gate (make test-all, the realworld corpus, the #11
# runtime survey, and the perf bench) is calibrated against a specific
# environment. Moving machines has silently broken the gate before: a
# different oracle perl, a clang/LLVM that drifted, or a path that was
# baked in. This script makes the environment an explicit, fail-loudly
# precondition instead of a post-hoc test failure.
#
# It has three modes (combine freely, defaults to --all):
#   --perl        resolve the oracle perl from $PERL and require its version
#                 >= PERLC_PERL_FLOOR (default 5.44.0); exit nonzero loudly
#                 if missing or below the floor.
#   --toolchain   require the pinned clang/LLVM majors and the required link
#                 libraries; exit nonzero loudly on any mismatch.
#   --all         both (default).
#
# On SUCCESS the script is silent unless ENVCHECK_VERBOSE=1 (so it never
# pollutes the harness PASS/FAIL summary). On FAILURE it writes a clear
# message to stderr and exits 1.
#
# Overrides (all optional):
#   PERL            oracle perl executable            (default: perl)
#   PERLC_PERL_FLOOR minimum oracle perl version      (default: 5.44.0)
#   LLVM_CONFIG     llvm-config executable            (default: llvm-config-22)
#   LLVM_EXPECT     pinned LLVM major version         (default: 22)
#   CLANG           clang executable for the runtime  (default: clang-22)
#   CLANG_EXPECT    pinned clang major version        (default: 22)
set -u

# ---- helpers -------------------------------------------------------------
RED=$'\033[31m'; GREEN=$'\033[32m'; DIM=$'\033[2m'; NC=$'\033[0m'
FAILS=0
verbose() { [ "${ENVCHECK_VERBOSE:-0}" = "1" ] && return 0 || return 1; }

# fail MSG ... : print, count, (caller decides whether to exit).
fail() { FAILS=$((FAILS+1)); printf '%s[ENVFAIL]%s %s\n' "$RED" "$NC" "$*" >&2; }

major_of() { printf '%s' "$1" | cut -d. -f1; }

# ---- perl ---------------------------------------------------------------
# Compare perl's $] (packed "5.044000" = major.minor, minor+patch zero-padded
# to 3+3 digits) against the dotted floor "5.44.0" using perl's own parsing,
# so neither the octal pitfall nor perl's packed-integer $] format can corrupt
# the comparison. Exits 0 (pass) when the oracle meets/exceeds the floor.
check_perl() {
    local perl="${PERL:-perl}"
    if ! command -v "$perl" >/dev/null 2>&1; then
        fail "oracle perl not found: '${perl}'. Set PERL=/path/to/perl 5.44+ to point at it."
        return
    fi
    local floor="${PERLC_PERL_FLOOR:-5.44.0}"
    if ! "$perl" -e '
        sub norm {
            my ($maj, $rest) = split /\./, shift, 2;
            $maj = $maj // 0; $rest = $rest // "";
            my @d = split /\./, $rest;
            my $minor = $d[0] // 0; my $patch = 0;
            if ($#d == 0) { $rest =~ /^(\d{1,3})(\d{0,3})$/ and ($minor, $patch) = ($1, $2); }
            elsif ($#d >= 1) { $patch = $d[1]; }
            return ($maj + 0, $minor + 0, $patch + 0);
        }
        my @a = norm($ARGV[0]); my @b = norm($ARGV[1]);
        my $cmp = 0;
        for my $i (0..2) { my ($x, $y) = ($a[$i] + 0, $b[$i] + 0);
            $cmp = ($x > $y) ? 1 : ($x < $y) ? -1 : $cmp; last if $cmp; }
        exit($cmp >= 0 ? 0 : 1);
    ' "$("$perl" -e 'print $]')" "$floor" 2>/dev/null; then
        fail "oracle perl '$perl' is $("$perl" -e 'print $]'), below the floor $floor (perlc runtime hardcodes v5.44.0)."
        fail "Set PERL=/path/to/newer/perl, e.g. PERL=/opt/perl/5.44/bin/perl."
    else
        verbose && printf '%s[ENVOK]%s perl %-22s %s (floor %s)\n' "$GREEN" "$NC" "$perl" "$("$perl" -e 'print $]')" "$floor"
    fi
}

# ---- toolchain ----------------------------------------------------------
check_toolchain() {
    local llvm_cfg="${LLVM_CONFIG:-llvm-config-22}"
    local llvm_expect="${LLVM_EXPECT:-22}" clang_expect="${CLANG_EXPECT:-22}"
    local clang="${CLANG:-clang-22}"

    # LLVM
    if ! command -v "$llvm_cfg" >/dev/null 2>&1; then
        fail "llvm-config not found: '$llvm_cfg'."
        return
    fi
    local llvm_ver
    llvm_ver="$("$llvm_cfg" --version 2>/dev/null | head -1)"
    local llvm_major
    llvm_major="$(major_of "$llvm_ver")"
    verbose && printf '%s[ENVOK]%s %-16s %s\n' "$GREEN" "$NC" "$llvm_cfg" "$llvm_ver"
    if [ "$llvm_major" != "$llvm_expect" ]; then
        fail "LLVM major is $llvm_major (from '$llvm_cfg'), but the build pins $llvm_expect."
        fail "perlc links -lLLVM-${llvm_expect} and includes <llvm/...> from llvm-${llvm_expect}/. Install LLVM $llvm_expect* or set LLVM_EXPECT=."
        return
    fi

    local inc_dir
    inc_dir="$("$llvm_cfg" --includedir 2>/dev/null)"
    local lib_dir
    lib_dir="$("$llvm_cfg" --libdir 2>/dev/null)"
    if [ ! -d "$inc_dir" ]; then
        fail "LLVM include dir missing: $inc_dir (from $llvm_cfg --includedir)."
    fi
    if [ ! -d "$lib_dir" ]; then
        fail "LLVM lib dir missing: $lib_dir (from $llvm_cfg --libdir)."
    fi

    # clang (compiles the C runtime; pinned independently of LLVM)
    if ! command -v "$clang" >/dev/null 2>&1; then
        fail "clang not found: '$clang'. Set CLANG=/path/to/clang."
        return
    fi
    local clang_ver clang_major
    clang_ver="$("$clang" --version 2>/dev/null | head -1)"
    clang_major="$(printf '%s' "$clang_ver" | grep -oE 'version [0-9]+' | grep -oE '[0-9]+' | head -1)"
    if [ -z "$clang_major" ]; then
        fail "could not determine clang major from: $clang_ver"
    elif [ "$clang_major" != "$clang_expect" ]; then
        fail "clang major is $clang_major (from '$clang'), but the runtime build pins $clang_expect."
        fail "The C runtime is compiled with clang $clang_expect; set CLANG_EXPECT=$clang_major and make CC follow it (CLANG=) if you intend to move toolchains, else install clang $clang_expect*."
        return
    fi
    verbose && printf '%s[ENVOK]%s %-14s %s\n' "$GREEN" "$NC" "$clang" "$clang_ver"

    # required link libraries (best-effort existence check)
    local -a libs=(pcre2-8 sqlite3 crypto z atomic)
    local have_ldconfig=0
    command -v ldconfig >/dev/null 2>&1 && have_ldconfig=1
    for lib in "${libs[@]}"; do
        if [ "$have_ldconfig" = 1 ] && ldconfig -p 2>/dev/null | grep -q "lib${lib}\.so"; then
            verbose && printf '%s[ENVOK]%s %-12s lib%s.so present\n' "$GREEN" "$NC" "$lib" "$lib"
        else
            fail "required shared library lib${lib}.so not found (ldconfig -p)."
        fi
    done
    verbose && printf '%s[ENVOK]%s %-12s (glibc: pthread, dl expected present)\n' "$GREEN" "$NC" "pthread/dl"
}

# ---- dispatch -----------------------------------------------------------
mode="${1:-all}"
case "$mode" in
    --perl|-p)   check_perl ;;
    --toolchain|-t) check_toolchain ;;
    --all|-a|all|"") check_perl; check_toolchain ;;
    -h|--help)
        cat <<'EOF'
usage: tools/envcheck.sh [--perl|--toolchain|--all]
  --perl        require oracle perl (from $PERL) >= $PERLC_PERL_FLOOR (5.44.0)
  --toolchain   require pinned clang/LLVM majors and required libs
  --all         both (default)
Silent on success unless ENVCHECK_VERBOSE=1.
EOF
        exit 0 ;;
    *) echo "unknown mode: $mode" >&2; exit 2 ;;
esac

if [ "$FAILS" -eq 0 ]; then
    verbose && printf '%s[ENVOK]%s environment OK\n' "$GREEN" "$NC"
    exit 0
else
    printf '%s[ENVFAIL]%s %d environment problem(s) above\n' "$RED" "$NC" "$FAILS" >&2
    exit 1
fi
