#!/usr/bin/env bash
#
# install_toolchain.sh -- install clang-22 + llvm-22 into a user-specified
# prefix (no sudo needed, if the packages are reachable) and emit a
# sourceable env file that puts the extracted tools on PATH so perlc's
# portable-toolchain gate (tools/envcheck.sh + the Makefile pins) resolves
# them.
#
# perlc pins the C-runtime compiler to clang-22 and LLVM to major 22
# (see Makefile, tools/envcheck.sh, docs/environment.md).  Two ways to get
# those packages without touching the system:
#
#   * apt  -- `apt-get download` when the packages are already in your
#            configured repos (e.g. Ubuntu universe on 26.04, or any box
#            where you have already added https://apt.llvm.org).
#   * pool -- download the exact .debs straight from
#            https://apt.llvm.org/<codename>/pool/main/l/llvm-toolchain-22/
#            via curl.  This is the fallback for a stock 24.04 / Linux Mint
#            box, where clang-22 is not in the default repos (noble ships
#            clang-18).  No sudo, no change to your apt configuration.
#
# Self-contained prefix you can `source` in any shell:
#
#     tools/install_toolchain.sh ~/llvm-toolchain-22
#     source ~/llvm-toolchain-22/llvm22-env.sh
#     make            # builds perlc against the local prefix
#
# Layout of the generated prefix (files come from the .debs, so this mirrors
# what the Ubuntu/Debian packages would install under /usr):
#
#   <prefix>/usr/bin/        clang-22  llvm-config-22  opt-22  llc-22 ...
#   <prefix>/usr/lib/llvm-22/include/   perlc reads this via `llvm-config-22 --includedir`
#   <prefix>/usr/lib/llvm-22/lib/       perlc reads this via `llvm-config-22 --ldflags` (-lLLVM-22)
#   <prefix>/usr/lib/<arch>-linux-gnu/ libLLVM-22.so (the -lLLVM-22 that perlc links)
#
# The Makefile derives BOTH -I (via --includedir) and the link line (via
# --ldflags --libs) from llvm-config-22, so once the extracted llvm-config-22
# is first on PATH the whole build follows the local prefix automatically.
#
# Method:
#   --method auto  try apt, fall back to the apt.llvm.org pool   (default)
#   --method apt   apt-get download only (needs the packages in your repos)
#   --method pool  download the .debs from apt.llvm.org pool only
#                  (supports base codenames: focal, jammy, noble)
#   --codename N   force the pool codename (override detection; mainly for
#                  testing or non-standard derivatives)
#
set -euo pipefail

PROG="$(basename "$0")"

# ---- curated package set -------------------------------------------------
# These are exactly the packages that carry the clang-22 / llvm-22 artifacts
# perlc needs. Their runtime .so dependencies (libedit2, libffi8, libxml2,
# libz3-4, libzstd1, zlib1g, libstdc++, libgcc_s, libc) are base-distro libs
# present on any Ubuntu 24.04 / Linux Mint -- verified against the noble .debs
# (binutils is a host dependency; clang links the runtime against the system
# linker, so it is intentionally omitted).
PKG_BASENAMES=(clang-22 llvm-22 llvm-22-dev llvm-22-runtime \
               libllvm22 libclang-cpp22 libclang1-22 libclang-common-22-dev)

# apt.llvm.org keeps a fetchable pool for these base codenames.
SUPPORTED_POOL_CODENAMES=(focal jammy noble)

LLVM_VERSION="22"
CLANG_BIN="clang-${LLVM_VERSION}"
LLVM_CFG_BIN="llvm-config-${LLVM_VERSION}"
POOL_BASE="https://apt.llvm.org"
POOL_REL="pool/main/l/llvm-toolchain-${LLVM_VERSION}"

METHOD="auto"
TARGET="./llvm-toolchain-22"
FORCE=0
CODENAME_OVERRIDE=""

usage() {
    sed -n '3,41p' "$0" | sed 's/^# \{0,1\}//; s/^#$//'
    exit "${1:-0}"
}

while [ $# -gt 0 ]; do
    case "$1" in
        -h|--help)      usage 0 ;;
        --force)        FORCE=1; shift ;;
        --method)       shift; METHOD="${1:?--method needs a value (apt|pool|auto)}"; shift ;;
        --codename)     shift; CODENAME_OVERRIDE="${1:?--codename needs a value}"; shift ;;
        --method=*)     METHOD="${1#*=}"; shift ;;
        --codename=*)   CODENAME_OVERRIDE="${1#*=}"; shift ;;
        *)              TARGET="$1"; shift ;;
    esac
done

err()  { printf '%s: %s\n' "$PROG" "$*" >&2; }
die()  { err "$*"; exit 1; }

command -v apt-get >/dev/null 2>&1 || die "apt-get not found -- need apt to use --method apt."
command -v dpkg    >/dev/null 2>&1 || die "dpkg not found -- needed to extract the .debs into the prefix."

# ---- detect the Ubuntu base codename (Mint sets UBUNTU_BASE) -------------
detect_base_codename() {
    local base codename
    base="$(sed -n 's/^UBUNTU_BASE=//p' /etc/os-release 2>/dev/null)"
    codename="$(sed -n 's/^VERSION_CODENAME=//p' /etc/os-release 2>/dev/null)"
    printf '%s' "${base:-$codename}"
}

# ---- resolve architecture -> multiarch lib dir --------------------------
case "$(uname -m)" in
    x86_64|amd64)   ARCH_LIB="x86_64-linux-gnu" ;;
    aarch64|arm64)  ARCH_LIB="aarch64-linux-gnu" ;;
    i386|i686)      ARCH_LIB="i386-linux-gnu" ;;
    *)              ARCH_LIB="$(dpkg --print-architecture 2>/dev/null || echo unknown)";;
esac
printf 'arch: %-10s  multiarch lib dir: %s\n' "$(uname -m)" "$ARCH_LIB"

mkdir -p "$TARGET"
PREFIX="$(cd "$TARGET" && pwd)"
printf 'install prefix: %s\n' "$PREFIX"

# ---- skip the whole thing if a working prefix already exists ------------
probe_prefix() {
    local bin="$1"
    [ -x "$bin" ] || return 1
    "$bin" --version >/dev/null 2>&1 || return 1
}
if [ "$FORCE" -eq 0 ] \
   && probe_prefix "$PREFIX/usr/bin/$LLVM_CFG_BIN" \
   && probe_prefix "$PREFIX/usr/bin/$CLANG_BIN" \
   && [ -f "$PREFIX/usr/lib/$ARCH_LIB/libLLVM-${LLVM_VERSION}.so" \
        -o -L "$PREFIX/usr/lib/llvm-${LLVM_VERSION}/lib/libLLVM-${LLVM_VERSION}.so" ]; then
    printf 'valid prefix already present at %s (use --force to rebuild)\n' "$PREFIX"
    exit 0
fi

# ---- fetch the .debs, into $TMP ------------------------------------------
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# install_apt: apt-get download the curated set. Returns 0 if all present.
install_apt() {
    printf '\ndownloading %d package(s) via apt-get (into %s) ...\n' "${#PKG_BASENAMES[@]}" "$TMP"
    (
        cd "$TMP"
        # cached lists may already be current; tolerate an update that fails
        # for lack of sudo.
        apt-get update >/dev/null 2>&1 || true
        local ok=0
        local p
        for p in "${PKG_BASENAMES[@]}"; do
            if apt-get download "$p" >/dev/null 2>&1; then
                printf '  %-26s ok\n' "$p"
            else
                echo "  ${p} NOT AVAILABLE in your configured repos" >&2
                exit 3
            fi
        done
    )
}

# install_pool: download the exact .debs from apt.llvm.org's pool via curl.
# No sudo, no change to the user's apt configuration. Uses the base
# codename so the .debs are ABI-matched to the host (e.g. noble on 24.04 /
# Linux Mint 22; jammy on 22.04 / Mint 21).
install_pool() {
    local codename="$1"
    [ -n "$codename" ] || codename="$(detect_base_codename)"
    [ -n "$codename" ] || die "could not determine the Ubuntu base codename (need UBUNTU_BASE or VERSION_CODENAME in /etc/os-release)."
    local base="$POOL_BASE/$codename/$POOL_REL"
    # start clean: in auto mode apt may have partially populated $TMP
    rm -f "$TMP"/*.deb 2>/dev/null || true
    printf '\nDownloading %d .deb(s) from %s (via curl) ...\n' "${#PKG_BASENAMES[@]}" "$base"
    curl -fsS --max-time 60 "$base/" -o "$TMP/listing.html" \
        || die "could not read the pool listing at $base/
  The apt.llvm.org pool exists for base codenames: ${SUPPORTED_POOL_CODENAMES[*]}.
  If your codename differs, pass --codename <base> or use --method apt."
    local name fn
    local -a found=()
    for name in "${PKG_BASENAMES[@]}"; do
        fn="$(grep -oE 'href="[^"]+"' "$TMP/listing.html" | sed 's/href="//;s/"$//' \
              | grep -E "^${name}_[^/]*_amd64\.deb$" | tail -1)"
        if [ -z "$fn" ]; then
            die "package '$name' not found in $base/ (codename '$codename' may not have a clang-${LLVM_VERSION} pool)."
        fi
        printf '  %-26s ' "$name"
        if curl -fsS --max-time 300 -o "$TMP/$fn" "$base/$fn"; then
            echo "ok"
        else
            die "failed to download $base/$fn"
        fi
        found+=("$fn")
    done
}

case "$METHOD" in
    apt)   install_apt || die "apt download failed; the clang-${LLVM_VERSION} packages are not in your repos. Try --method pool (downloads from the apt.llvm.org pool) or add https://apt.llvm.org to your apt sources." ;;
    pool)  install_pool "$CODENAME_OVERRIDE" ;;
    auto)
        if install_apt; then
            :
        else
            printf '\napt lacks the clang-%s packages; falling back to the apt.llvm.org pool ...\n' "$LLVM_VERSION"
            install_pool "$CODENAME_OVERRIDE"
        fi
        ;;
    *)     die "unknown --method '$METHOD' (expected apt|pool|auto)" ;;
esac

# ---- extract each .deb into the prefix (files land under /usr/...) ------
printf '\nextracting into %s ...\n' "$PREFIX"
for deb in "$TMP"/*.deb; do
    pkg="$(dpkg-deb -f "$deb" Package 2>/dev/null || basename "$deb")"
    dpkg -x "$deb" "$PREFIX"
    printf '  %-26s extracted\n' "$pkg"
done

# ---- verify the extracted tools actually run ----------------------------
printf '\nverifying the extracted toolchain ...\n'
LIBPATH="$PREFIX/usr/lib/llvm-${LLVM_VERSION}/lib:$PREFIX/usr/lib/$ARCH_LIB"
export LD_LIBRARY_PATH="$LIBPATH:${LD_LIBRARY_PATH:-}"

"$PREFIX/usr/bin/$LLVM_CFG_BIN" --version >/dev/null 2>&1 \
    || die "llvm-config-$LLVM_VERSION extracted but does not run (check LD_LIBRARY_PATH / the host's base libraries)."
"$PREFIX/usr/bin/$CLANG_BIN" --version >/dev/null 2>&1 \
    || die "clang-$LLVM_VERSION extracted but does not run (check LD_LIBRARY_PATH / the host's base libraries)."

INCDIR="$("$PREFIX/usr/bin/$LLVM_CFG_BIN" --includedir)"
LIBDIR="$("$PREFIX/usr/bin/$LLVM_CFG_BIN" --libdir)"
printf '  %s --version   -> ok (%s)\n' "$LLVM_CFG_BIN" "$("$PREFIX/usr/bin/$LLVM_CFG_BIN" --version | head -1)"
printf '  %s --version   -> ok (%s)\n' "$CLANG_BIN"     "$("$PREFIX/usr/bin/$CLANG_BIN" --version | head -1)"
printf '  --includedir   -> %s\n' "$INCDIR"
printf '  --libdir       -> %s\n' "$LIBDIR"

# ---- generate the sourceable env file -----------------------------------
ENVFILE="$PREFIX/llvm22-env.sh"
cat > "$ENVFILE" <<'EOF'
# Managed by tools/install_toolchain.sh -- do not edit by hand.
#
# Puts the local clang-__LLVM_VERSION__ / llvm-__LLVM_VERSION__ install on PATH
# and sets the perlc portable-toolchain pins, so `make` builds against THIS
# prefix instead of whatever is system-wide.  Source it, then build:
#
#     source __PREFIX__/llvm22-env.sh
#     make
#
# The prefix was installed by this script at:
#     __PREFIX__
export LLVM22_PREFIX="__PREFIX__"
# Guard so repeated `source` calls don't grow PATH.
case ":${PATH}:" in
    *":${LLVM22_PREFIX}/usr/bin:"*) : ;;
    *) export PATH="${LLVM22_PREFIX}/usr/bin:${PATH}" ;;
esac
# Runtime libs perlc's extracted llvm-22 needs (libLLVM-22.so, libclang*).
export LD_LIBRARY_PATH="${LLVM22_PREFIX}/usr/lib/llvm-__LLVM_VERSION__/lib:${LLVM22_PREFIX}/usr/lib/__ARCH_LIB__:${LD_LIBRARY_PATH}"
# perlc pins (see Makefile + tools/envcheck.sh). llvm-config-22 / clang-22
# resolve to this prefix via PATH above, so these just make intent explicit.
export LLVM_CONFIG="llvm-config-__LLVM_VERSION__"
export LLVM_EXPECT="__LLVM_VERSION__"
export CLANG="clang-__LLVM_VERSION__"
export CLANG_MAJOR="__LLVM_VERSION__"
EOF
# Fill in the generation-time substitutions (the heredoc above is quoted).
sed -i \
  -e "s#__PREFIX__#${PREFIX}#g" \
  -e "s#__LLVM_VERSION__#${LLVM_VERSION}#g" \
  -e "s#__ARCH_LIB__#${ARCH_LIB}#g" \
  "$ENVFILE"
printf '\nwrote %s\n' "$ENVFILE"

# ---- done ----------------------------------------------------------------
SIZE="$(du -sh "$PREFIX" 2>/dev/null | cut -f1)"
printf 'prefix size: %s\n' "$SIZE"
cat <<DONE

Installed clang-${LLVM_VERSION} / llvm-${LLVM_VERSION} at:
  $PREFIX

Method used: $METHOD
Base codename: $(detect_base_codename)

To use it in this shell:
  source $ENVFILE

Then build perlc against the local prefix:
  make clean && make           # clang-22 + llvm-config-22 resolve here

The extracted tools are also on PATH as:
  command -v clang-$LLVM_VERSION
  command -v $LLVM_CFG_BIN

To rebuild from scratch:  tools/install_toolchain.sh $PREFIX --force
DONE
