#!/usr/bin/env bash
# tests/harness.sh — Correctness harness: compare perlc output vs real perl
#
# Usage:
#   ./tests/harness.sh                       # every tests/*.pl, compare vs perl
#   ./tests/harness.sh tests/nb.pl           # one or more named tests
#   ./tests/harness.sh --smoke-only          # only *_smoke.pl
#   ./tests/harness.sh --assertion-only      # the four contract programs
#   ./tests/harness.sh --help
#   PERLC=../perlc ./tests/harness.sh        # use an existing binary
#   OPT_LEVEL=2 ./tests/harness.sh           # pass -O2 to perlc
#   PERLC_FLAGS='-O0 -g' ./tests/harness.sh  # raw extra perlc arguments
#   TOLERANCE=1e-9 ./tests/harness.sh        # FP tolerance for numeric tests
#   TIMEOUT_SEC=60 ./tests/harness.sh        # per-test perl and binary timeout
#   RUN_IN_PARALLEL=0 ./tests/harness.sh     # one test at a time
#   CORE_DIVISOR=2 ./tests/harness.sh        # worker count is nproc/CORE_DIVISOR
#   PERLC_BWRAP=0 ./tests/harness.sh         # disable per-test bwrap /tmp isolation
#   PERLC_HARNESS_TMP=/path                  # base dir for harness temp files
#
# Exit status: 0 if every compared test matches, nonzero otherwise.
# Prints PASS/FAIL for each, then a summary.
#
# Files named in SKIP_BY_DEFAULT run only when you pass that path yourself
# (or via --assertion-only, which names the DBI and XS programs).

set -u
set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
PERLC_BIN="${PERLC:-$PROJECT_DIR/perlc}"
PERL_CMD="${PERL:-perl}"
TIMEOUT_SEC="${TIMEOUT_SEC:-60}"
TOLERANCE="${TOLERANCE:-1e-9}"
PERLC_FLAGS="${PERLC_FLAGS:-}"   # e.g. "-O0" or "-O2 -g" to drive different opt levels
# If OPT_LEVEL is set (single digit), auto-append -O${OPT_LEVEL} unless already in PERLC_FLAGS
if [[ -n "${OPT_LEVEL:-}" ]]; then
    if [[ ! "$PERLC_FLAGS" =~ -O ]]; then
        PERLC_FLAGS="$PERLC_FLAGS -O${OPT_LEVEL}"
    fi
fi
PERLC_FLAGS=$(echo "$PERLC_FLAGS" | sed -E 's/^[[:space:]]+//; s/[[:space:]]+$//')  # trim

# ---- environment gate: fail loudly on a wrong toolchain ----
# The whole gate is calibrated against a specific environment (perl >= 5.44.0,
# pinned clang/LLVM). A moving machine can otherwise make the oracle silently
# wrong (e.g. /usr/bin/perl is 5.40 here) and turn this into a false FAIL.
# tools/envcheck.sh prints the problem and exits nonzero, which aborts here.
if [ -f "$SCRIPT_DIR/../tools/envcheck.sh" ]; then
    if ! "$SCRIPT_DIR/../tools/envcheck.sh" --perl; then
        echo "harness aborted: environment check failed (see messages above)" >&2
        exit 1
    fi
fi

# Tests that require an argument (N or similar). Value is the default arg.
declare -A ARGV_DEFAULTS=(
    [nb.pl]="1"
    [nbody.pl]="1"
    [fibn.pl]="10"
    [pidigits.pl]="27"
    [tree.pl]=""          # tree.pl may accept optional args; start empty
)

# Tests that receive a fixed string on STDIN. Key: test filename. When a key
# is present (even with an empty value) the harness pipes that string into the
# program's STDIN for BOTH the perl and perlc runs, so stdin-consuming
# behavior — e.g. perl's '-' == STDIN convention — can be tested byte-for-byte.
# Use ANSI-C quoting ($'...') for values containing newlines.
declare -A STDIN_INPUTS=(
    [dash_open_stdin_smoke.pl]="hello world"
    [dash_open_stdin_bare_smoke.pl]="hello world"
    [dash_open_modes_deep.pl]=$'alpha line one\nsecond line here\nthird and final\n'
    [digest_addfile_stdin_smoke.pl]="hello world"
    [dash_open_leading_ws_deep.pl]="hello world"
)

# Per-test environment variables applied to BOTH the perl and perlc runs via
# run_sandboxed, as space-separated "VAR=val" pairs (KEYED BY TEST FILENAME).
# Used to normalize host-state-dependent behavior so perl and perlc can be
# compared byte-for-byte in a portable way — e.g. forcing Perl's Term::ReadLine
# onto its Stub backend (matching perlc's native Stub, which does not bundle
# Gnu/Perl/EditLine backends) via the official PERL_RL selector.
declare -A ENV_DEFAULTS=(
    [term_readline_smoke.pl]="PERL_RL=Stub"
    [term_readline_deep.pl]="PERL_RL=Stub"
)

# Numeric-heavy tests where we allow FP tolerance instead of exact match.
NUMERIC_TESTS=(
    nb.pl nbody.pl mbs.pl fibn.pl arith.pl
)

# Heavy benchmarks that need more than the default 60s timeout for real Perl.
# Key: test filename, Value: timeout in seconds.
declare -A LONG_TIMEOUT=(
    [mbs.pl]=300
)

# Tests that are known to need external modules / DBI / XS at runtime.
# We still try to compile+run them if the binary supports it, but we don't fail
# the whole suite if they are skipped or produce different "not loaded" output.
SKIP_BY_DEFAULT=(
    dbi_sqlite.pl xs_dbi_test.pl xs_ffi.pl
    cpanel_json_xs_smoke.pl cpanel_json_xs_deep.pl
)

# Self-checking tests: they already print "xxx=ok/FAIL" or die.
# We still diff their output for completeness.
SELF_CHECKING=(
    test_do_filename.pl test_require_simple.pl dbi_sqlite.pl xs_ffi.pl
    threads.pl threads_atomic.pl destroy.pl regression_bugs.pl
    tier3.pl completeness.pl eval_string.pl
)

log() { printf "%s\n" "$*" >&2; }

normalize() {
    # Trim trailing whitespace on each line, collapse multiple blank lines to one,
    # remove a trailing blank line at EOF. Makes most string diffs stable.
    sed -E '
        s/[[:space:]]+$//;
        $ { /^$/d; }
    ' | awk '
        BEGIN { last_blank=0 }
        /^$/ { if (!last_blank) print; last_blank=1; next }
        { print; last_blank=0 }
    '
}

# Compare two files.
# For numeric tests, use a tolerance-aware compare on lines that look like floats.
compare_outputs() {
    local a="$1" b="$2" testbase="$3"
    local is_numeric=0
    for nt in "${NUMERIC_TESTS[@]}"; do
        if [[ "$testbase" == "$nt" ]]; then is_numeric=1; break; fi
    done

    if [[ $is_numeric -eq 1 ]]; then
        # Use python for tolerant numeric diff when available.
        if command -v python3 >/dev/null 2>&1; then
            python3 - "$a" "$b" "$TOLERANCE" <<'PY'
import sys, re
fa, fb, tol = sys.argv[1], sys.argv[2], float(sys.argv[3])
with open(fa) as f: la = f.readlines()
with open(fb) as f: lb = f.readlines()
if len(la) != len(lb):
    sys.exit(1)
num_re = re.compile(r'[-+]?[0-9]*\.?[0-9]+([eE][-+]?[0-9]+)?')
for i, (xa, xb) in enumerate(zip(la, lb)):
    if xa == xb: continue
    # split on whitespace, compare tokens tolerantly
    ta = xa.split()
    tb = xb.split()
    if len(ta) != len(tb): sys.exit(1)
    for va, vb in zip(ta, tb):
        if va == vb: continue
        ma, mb = num_re.fullmatch(va), num_re.fullmatch(vb)
        if ma and mb:
            try:
                da, db = float(va), float(vb)
                if abs(da - db) > tol * max(1.0, abs(da), abs(db)):
                    sys.exit(1)
            except:
                sys.exit(1)
        else:
            sys.exit(1)
sys.exit(0)
PY
            return $?
        fi
        # Fallback: exact after normalize
    fi

    # Default: exact normalized text diff
    diff -u <(normalize < "$a") <(normalize < "$b") >/dev/null
}

# Per-test /tmp isolation via bubblewrap.
#   run_sandboxed [extra_env...] <command...>
# extra_env is an optional space-separated "VAR=val ..." string (from
# ENV_DEFAULTS) applied to the sandboxed process.
# When bwrap is available (and not disabled via PERLC_BWRAP=0), runs the command
# inside a sandbox with a FRESH, private tmpfs mounted at /tmp, so that tests
# which write to fixed /tmp paths (e.g. fileio.pl, file_copy_smoke.pl) run
# concurrently without colliding on the same host file. Host root is otherwise
# read-only; the project dir is rebound writable so CWD-relative test writes
# (tests/...) still work, and /dev/shm is a fresh tmpfs so threads::shared has
# space. When bwrap is unavailable/disabled we fall back to running the command
# as-is (the pre-bwrap behaviour).
#
# Two things the sandbox does that plain execution would get wrong:
#   * env TMPDIR=/tmp  — the inherited harness TMPDIR points at a path outside
#     /tmp, which bwrap leaves read-only (host-root bind). perlc's runtime
#     do-lib compiler uses TMPDIR for its intermediate files, so a read-only
#     TMPDIR breaks do-lib. Point it at the writable tmpfs /tmp instead.
#   * fresh tmpfs /tmp — a fresh tmpfs (not a bind mount of a host dir) keeps
#     perl and perlc on the same kernel readdir ordering, so order-dependent
#     tests (e.g. File::Find traversal order) match perl, which still runs
#     against the real /tmp.
run_sandboxed() {
    local extra_env="${1:-}"; shift
    if [[ $USE_BWRAP -eq 1 ]]; then
        env TMPDIR=/tmp $extra_env bwrap --ro-bind / / \
              --bind "$PROJECT_DIR" "$PROJECT_DIR" \
              --tmpfs /tmp \
              --tmpfs /dev/shm \
              --dev /dev \
              --proc /proc \
              --chdir "$PROJECT_DIR" \
              "$@"
    else
        "$@"
    fi
}

run_one() {
    local testfile="$1"
    local base
    base=$(basename "$testfile")
    # Per-test env overrides (from ENV_DEFAULTS), applied to the sandboxed runs.
    local env_extra=""
    env_extra="${ENV_DEFAULTS[$base]:-}"

    if [[ ! -f "$testfile" ]]; then
        log "SKIP $base (not found)"
        return 0
    fi

    # Determine args
    local args=""
    if [[ -n "${ARGV_DEFAULTS[$base]:-}" ]]; then
        args="${ARGV_DEFAULTS[$base]}"
    fi

    # Determine STDIN input (if any). When a key exists in STDIN_INPUTS (even
    # with an empty value) the harness pipes that exact string into STDIN for
    # both the perl and perlc runs.
    local stdin_src=""
    local stdin_set=0
    if [[ -n "${STDIN_INPUTS[$base]+set}" ]]; then
        stdin_src="${STDIN_INPUTS[$base]}"
        stdin_set=1
    fi

    # Determine timeout — heavy benchmarks get a longer window
    local test_timeout="$TIMEOUT_SEC"
    if [[ -n "${LONG_TIMEOUT[$base]:-}" ]]; then
        test_timeout="${LONG_TIMEOUT[$base]}"
    fi

    # Build temp outputs
    local p_out c_out c_bin
    p_out=$(mktemp)
    c_out=$(mktemp)
    c_bin=$(mktemp)

    # Run under perl. Capture exit status: most tests exit 0, but some are
    # designed to die (caught by eval, they print their verdict and exit 0);
    # a few exit non-zero. We only act on non-zero when perl could not START
    # the program at all — see the perl-start-skip check below. Capture the
    # status directly (capturing it inside an `if ! cmd; then` block would
    # read the negated status and always see 0).
    perl_rc=0
    if [[ $stdin_set -eq 1 ]]; then
        printf '%s' "$stdin_src" | run_sandboxed "$env_extra" timeout "$test_timeout" "$PERL_CMD" "$testfile" $args >"$p_out" 2>&1 || perl_rc=$?
    else
        run_sandboxed "$env_extra" timeout "$test_timeout" "$PERL_CMD" "$testfile" $args >"$p_out" 2>&1 || perl_rc=$?
    fi

    # Compile with perlc (if binary exists)
    if [[ ! -x "$PERLC_BIN" ]]; then
        log "FAIL $base (no perlc binary at $PERLC_BIN)"
        rm -f "$p_out" "$c_out" "$c_bin"
        return 1
    fi

    local compile_log
    compile_log=$(mktemp)
    # Pass PERLC_FLAGS (e.g. -O0 -O2 etc.) so we can drive opt-level matrix
    # shellcheck disable=SC2086
    local effective_flags="$PERLC_FLAGS"
    # A `# perlc-flags: -O2` line in the first 5 lines pins a test to an
    # optimizer-only shape; an explicit -O in PERLC_FLAGS still wins.
    local file_flags
    file_flags=$(head -5 "$testfile" | sed -n 's/^# perlc-flags: *//p' | head -1)
    if [[ -n "$file_flags" && ! "$effective_flags" =~ -O ]]; then
        effective_flags="${effective_flags:+$effective_flags }$file_flags"
    fi
    if ! "$PERLC_BIN" $effective_flags "$testfile" -o "$c_bin" >"$compile_log" 2>&1; then
        echo "=== perlc compile failed for $base (flags: ${effective_flags:-<none>}) ===" >&2
        cat "$compile_log" >&2
        echo "=== perl output was ===" >&2
        cat "$p_out" >&2
        rm -f "$p_out" "$c_out" "$c_bin" "$compile_log"
        return 1
    fi

    if [[ ! -x "$c_bin" ]]; then
        log "FAIL $base (perlc did not produce executable)"
        rm -f "$p_out" "$c_out" "$c_bin" "$compile_log"
        return 1
    fi

    # If perl could not START the program because a module is not installed
    # on this host, there is no reference behavior to compare against. That
    # is an environment limitation, not a perlc bug, so report SKIP. A test
    # source perl rejects (a syntax error, a stray character) is the test's
    # own bug and falls through to the comparison, which fails: a SKIP hid
    # tests/deref_last_index_*.pl that way. perlc's own compile failure is
    # caught by the check above (it returns before here).
    if [[ $perl_rc -ne 0 ]] && grep -qE 'Can.t locate .* in @INC' "$p_out"; then
        printf 'SKIP %s (perl could not start the program — a module it needs is not installed for this perl)\n' "$base"
        rm -f "$p_out" "$c_out" "$c_bin" "$compile_log"
        return 0
    fi

    if [[ $stdin_set -eq 1 ]]; then
        printf '%s' "$stdin_src" | run_sandboxed "$env_extra" timeout "$test_timeout" "$c_bin" $args >"$c_out" 2>&1 || true
    else
        run_sandboxed "$env_extra" timeout "$test_timeout" "$c_bin" $args >"$c_out" 2>&1 || true
    fi

    if compare_outputs "$p_out" "$c_out" "$base"; then
        printf "PASS %s\n" "$base"
        rc=0
    else
        printf "FAIL %s (output differs from perl)\n" "$base"
        echo "=== diff (perl vs perlc) ==="
        diff -u <(normalize < "$p_out") <(normalize < "$c_out") || true
        rc=1
    fi

    rm -f "$p_out" "$c_out" "$c_bin" "$compile_log"
    return $rc
}

CORE_DIVISOR="${CORE_DIVISOR:-2}"   # tests run 1-per-2-cores by default
RUN_IN_PARALLEL="${RUN_IN_PARALLEL:-1}"   # set to 0 to force serial execution

main() {
    # $1 is 1 when the user named files (or --assertion-only did).
    # A default or --smoke-only discovery run passes 0, and then
    # SKIP_BY_DEFAULT entries are reported and not compared.
    local user_explicit="$1"
    shift
    local tests=("$@")

    local total=0 pass=0 fail=0

    local t base s skip rfile verdict nworkers running
    local HARNESS_TMP_BASE USE_BWRAP=0

    ncpu=$(nproc)
    nworkers=$(( ncpu / CORE_DIVISOR ))
    [[ $RUN_IN_PARALLEL -eq 1 ]] || nworkers=1
    if [[ $RUN_IN_PARALLEL -eq 1 ]]; then
        [[ $nworkers -lt 1 ]] && nworkers=1
    fi

    # Each test writes its PASS/FAIL line (+ diagnostics) to its own result
    # file; we aggregate them in sorted order below so the summary is stable
    # regardless of completion order. res_dir is global so the EXIT trap can
    # clean it up after main() returns.

    # All harness-owned temp files live under HARNESS_TMP_BASE, which is OUTSIDE
    # the real /tmp. This matters because per-test runs happen inside a bwrap
    # sandbox where the host /tmp is hidden (fresh tmpfs) — a path under the real
    # /tmp would then be invisible there. Keep it visible by keeping it off /tmp.
    mkdir -p "$HOME/.local" 2>/dev/null || true
    HARNESS_TMP_BASE="$(mktemp -d "${PERLC_HARNESS_TMP:-$HOME/.local/perlc_harness.XXXXXX}")"
    export TMPDIR="$HARNESS_TMP_BASE"
    res_dir="$HARNESS_TMP_BASE/results"
    mkdir -p "$res_dir"
    trap 'rm -rf "${HARNESS_TMP_BASE:-}"' EXIT

    # Per-test /tmp isolation via bwrap: on by default when bwrap is present,
    # off when absent or when PERLC_BWRAP=0 is set. run_one/run_sandboxed read
    # this once per harness run.
    if [[ "${PERLC_BWRAP:-}" == "0" ]]; then
        USE_BWRAP=0
    elif command -v bwrap >/dev/null 2>&1; then
        USE_BWRAP=1
    fi

    # 1) Print skip notices up-front (original serial ordering).
    for t in "${tests[@]}"; do
        base=$(basename "$t")
        if [[ "$user_explicit" -eq 0 ]]; then
            for s in "${SKIP_BY_DEFAULT[@]}"; do
                if [[ "$base" == "$s" ]]; then
                    printf 'SKIP %s (skipped by default — run explicitly if desired)\n' "$base"
                fi
            done
        fi
    done

    # 2) Execute (parallel pool of nworkers, or serial when disabled),
    # buffering every verdict so step 3 can aggregate deterministically.
    running=0
    for t in "${tests[@]}"; do
        base=$(basename "$t")

        # Skip heavy/external by default unless explicitly listed
        skip=0
        if [[ "$user_explicit" -eq 0 ]]; then
            for s in "${SKIP_BY_DEFAULT[@]}"; do
                if [[ "$base" == "$s" ]]; then skip=1; fi
            done
        fi
        [[ $skip -eq 1 ]] && continue

        if [[ $RUN_IN_PARALLEL -eq 1 && $nworkers -ge 1 ]]; then
            if (( running >= nworkers )); then wait -n; running=$((running-1)); fi
            # run_one prints its PASS/FAIL (+diag) to its result file
            ( run_one "$t" >"$res_dir/$base" 2>&1 ) &
            running=$((running+1))
        else
            run_one "$t" >"$res_dir/$base" 2>&1
        fi
    done
    [[ $RUN_IN_PARALLEL -eq 1 ]] && wait

    # 3) Aggregate results in deterministic (sorted) order.
    for t in "${tests[@]}"; do
        base=$(basename "$t")

        skip=0
        if [[ "$user_explicit" -eq 0 ]]; then
            for s in "${SKIP_BY_DEFAULT[@]}"; do
                if [[ "$base" == "$s" ]]; then skip=1; fi
            done
        fi
        [[ $skip -eq 1 ]] && continue

        rfile="$res_dir/$base"
        if [[ ! -f "$rfile" ]]; then
            printf 'FAIL %s (no result produced)\n' "$base"
            fail=$((fail+1))
            continue
        fi
        verdict=$(head -n1 "$rfile")
        case "$verdict" in
            PASS*)     cat "$rfile";     total=$((total+1)); pass=$((pass+1));;
            FAIL*)     cat "$rfile";     total=$((total+1)); fail=$((fail+1));;
            SKIP*)     printf '%s\n' "$verdict";;
            *)         cat "$rfile";     total=$((total+1)); fail=$((fail+1));;
        esac
    done

    echo ""
    echo "=== Summary ==="
    echo "Total compared: $total"
    echo "PASS: $pass"
    echo "FAIL: $fail"

    if [[ $fail -gt 0 ]]; then
        echo "Some tests differed from real perl output."
        return 1
    fi
    echo "All compared tests match perl output (within tolerance where applicable)."
    return 0
}

usage() {
    cat <<'EOF'
Usage: tests/harness.sh [--smoke-only | --assertion-only] [test.pl ...]

  (no arguments)     Compare every tests/*.pl with real perl.
                     Skips dbi_sqlite.pl, xs_ffi.pl, and
                     cpanel_json_xs_{smoke,deep}.pl unless you name them.
  test.pl ...        Compare only those files. A skipped-by-default
                     file runs when you name it.
  --smoke-only       Keep only *_smoke.pl from the selection.
  --assertion-only   Compare these four contract programs:
                       tests/test_do_filename.pl
                       tests/test_require_simple.pl
                       tests/dbi_sqlite.pl
                       tests/xs_ffi.pl
                     dbi_sqlite.pl needs SQLite. xs_ffi.pl needs the
                     fixture under tests/lib/auto/.
  --help             Show this text.

Environment:
  PERLC            Compiler binary (default: ./perlc next to tests/)
  PERL             Reference interpreter (default: perl)
  OPT_LEVEL        Digit 0-5. Adds -ON unless PERLC_FLAGS already has -O.
  PERLC_FLAGS      Extra arguments passed to perlc before the script.
  TIMEOUT_SEC      Seconds for one perl run and one compiled binary (default 60).
                   mbs.pl uses 300.
  TOLERANCE        Relative float tolerance for nb, nbody, mbs, fibn, arith
                   (default 1e-9).
  RUN_IN_PARALLEL  1 (default) runs a pool; 0 runs one test at a time.
  CORE_DIVISOR     Pool size is nproc divided by this (default 2).

Exit 0 when every compared test matches. A missing selection exits 1.
EOF
}

user_explicit=0
smoke_only=0
assertion_only=0
user_tests=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --smoke-only) smoke_only=1; shift ;;
        --assertion-only) assertion_only=1; shift ;;
        -h|--help) usage; exit 0 ;;
        --) shift; user_tests+=("$@"); break ;;
        -*)
            echo "Unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
        *) user_tests+=("$1"); shift ;;
    esac
done

if [[ "$assertion_only" -eq 1 && "$smoke_only" -eq 1 ]]; then
    echo "--smoke-only and --assertion-only select different sets." >&2
    exit 2
fi

if [[ ${#user_tests[@]} -gt 0 ]]; then
    user_explicit=1
    selected=("${user_tests[@]}")
elif [[ "$assertion_only" -eq 1 ]]; then
    # Naming these files is what lets the default-skip list run them.
    user_explicit=1
    selected=(
        "$SCRIPT_DIR/test_do_filename.pl"
        "$SCRIPT_DIR/test_require_simple.pl"
        "$SCRIPT_DIR/dbi_sqlite.pl"
        "$SCRIPT_DIR/xs_ffi.pl"
    )
else
    user_explicit=0
    mapfile -t selected < <(find "$SCRIPT_DIR" -maxdepth 1 -name '*.pl' | sort)
fi

if [[ "$smoke_only" -eq 1 ]]; then
    filtered=()
    for t in "${selected[@]}"; do
        base=$(basename "$t")
        if [[ "$base" == *_smoke.pl ]]; then
            filtered+=("$t")
        fi
    done
    selected=("${filtered[@]}")
fi

if [[ ${#selected[@]} -eq 0 ]]; then
    echo "No tests selected." >&2
    exit 1
fi

main "$user_explicit" "${selected[@]}"
