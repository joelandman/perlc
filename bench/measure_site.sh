#!/usr/bin/env bash
# measure_site.sh — measure perlc vs perl for the site's "How perlc performs"
# benchmark table. Mirrors bench/bench.sh sizing, but additionally measures
# perlc at -O0 / -O2 / -O3 so the table has per opt-level columns like pyc's.
#
# perl is measured once per workload (it has no opt level; it is the slow
# side, e.g. nb ~13 min), perlc is measured RUNS times per level. Speedup is
# perl_ms / perlc_ms. Emits bench/site_bench.csv:
#   workload,opt,perlc_ms,perl_ms,speedup,perlc_s,perl_s
#
#   WORKS="fibn nb regex_heavy mbs"  workloads (defaults to all)
#   RUNS=3                           perlc runs per level
#   BENCH_OPT=""                     extra perlc link flags (e.g. -flto)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
PERLC="$PROJECT_DIR/perlc"
PL="${PERL:-perl}"

if ! "$SCRIPT_DIR/../tools/envcheck.sh" --perl >/dev/null 2>&1; then
    echo "measure aborted: perl environment check failed" >&2
    exit 1
fi

WORKS="${WORKS:-fibn nb regex_heavy mbs}"
OPTS="${OPTS:--O0 -O2 -O3}"
RUNS="${RUNS:-3}"
OUT="$SCRIPT_DIR/site_bench.csv"

declare -A ARGS=(
    [fibn]="38"
    [nb]="50000000"          # ~791 s under perl; the long pole
    [regex_heavy]="3000000 70"
    [mbs]=""                 # N=640 hardcoded in mbs.pl
)

now_ms() {
    local start end
    start=$(date +%s%N)
    "$@" >/dev/null 2>&1
    end=$(date +%s%N)
    echo $(( (end - start) / 1000000 ))
}

# avg_ms <interp> <script|__none__> <args...>  -> average ms of RUNS (perl: 1)
#   - perl side: interp=perl, script=<file>, args=<size flags>
#   - perlc side: interp=<bin>, script=__none__ (the binary *is* the program),
#                 args=<size flags>
avg_ms() {
    local interp="$1" script="$2"
    shift 2
    local n=3
    [[ "$interp" == perl ]] && n=1
    local total=0 ms
    for ((i = 0; i < n; i++)); do
        if [[ "$script" == "__none__" ]]; then
            ms=$(now_ms "$interp" "$@" || echo 0)
        else
            ms=$(now_ms "$interp" "$script" "$@" || echo 0)
        fi
        [[ "$ms" == 0 ]] && continue
        total=$((total + ms))
    done
    (( n > 0 )) && echo $(( total / n )) || echo 0
}

echo "workload,opt,perlc_ms,perl_ms,speedup,perlc_s,perl_s" > "$OUT"

# perl baseline once per workload (shared across every opt level)
declare -A PERL_MS
for w in $WORKS; do
    a="${ARGS[$w]:-}"
    perl_ms=$(avg_ms perl "$SCRIPT_DIR/$w.pl" ${a:-})
    PERL_MS[$w]=$perl_ms
    printf '  perl %-14s %s ms\n' "$w" "$perl_ms"
done
echo "perl baseline done. Now measuring perlc per opt level..."
echo ""

for w in $WORKS; do
    a="${ARGS[$w]:-}"
    for opt in $OPTS; do
        bin="$SCRIPT_DIR/.site_bin_$w"
        "$PERLC" "$SCRIPT_DIR/$w.pl" "$opt" -o "$bin" >/dev/null 2>&1 \
            || { echo "compile FAIL: $w $opt"; continue; }
        perlc_ms=$(avg_ms "$bin" __none__ ${a:-})
        [[ "$perlc_ms" == 0 ]] && continue
        perl_ms="${PERL_MS[$w]}"
        speedup=$(awk "BEGIN { printf \"%.2f\", $perl_ms / $perlc_ms }")
        perlc_s=$(awk "BEGIN { printf \"%.2f\", $perlc_ms/1000 }")
        perl_s=$(awk "BEGIN { printf \"%.2f\", $perl_ms/1000 }")
        echo "${w},${opt},${perlc_ms},${perl_ms},${speedup},${perlc_s},${perl_s}" >> "$OUT"
        printf '  %-14s %-5s perlc=%6sms  perl=%7sms  %sx\n' "$w" "$opt" "$perlc_ms" "$perl_ms" "$speedup"
    done
done

echo ""
echo "wrote $OUT"
column -t -s',' "$OUT" 2>/dev/null || cat "$OUT"
