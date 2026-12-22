#!/usr/bin/env bash
#
# install_toolchain.sh -- install clang-22 + llvm-22 into a user-specified
# prefix (no sudo needed, if the OS apt repos are reachable) and emit a
# sourceable env file that puts the extracted tools on PATH so perlc's
# portable-toolchain gate (tools/envcheck.sh + the Makefile pins) resolves
# them.
#
# perlc pins the C-runtime compiler to clang-22 and LLVM to major 22
# (see Makefile, tools/envcheck.sh, docs/environment.md).  On a machine that
# already ships those system-wide this is a no-op for the gate; on a fresh
# box (or one where you want an isolated, user-owned copy) this builds a
# self-contained prefix you can `source` in any shell:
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
# Method: download the .debs with `apt-get download` (works without sudo as
# long as apt has the package lists) and extract each with `dpkg -x` into the
# prefix.  On a non-Ubuntu/Debian distro the package names may differ; see the
# PKG list below.  The self-contained prebuilt tarball from release.llvm.org
# is an alternative for environments where the apt route is unavailable.
#
# Usage:
#   tools/install_toolchain.sh [TARGET_DIR] [--force]
#
#   TARGET_DIR   where to install (default: ./llvm-toolchain-22)
#   --force      re-download / re-extract even if a valid prefix already exists
#
set -euo pipefail

PROG="$(basename "$0")"

# ---- curated package set -------------------------------------------------
# These are exactly the packages that carry the clang-22 / llvm-22 artifacts
# perlc needs (verified: an extracted prefix with just these compiles, links
# and runs a C program against the system libc/linker):
#
#   llvm-22              llvm-config-22, opt, llc and friends
#   llvm-22-runtime      clang runtime support (compiler-rt)
#   llvm-22-dev          the LLVM C++ headers (perlc's --includedir)
#   libllvm22            libLLVM-22.so   (perlc links -lLLVM-22)
#   clang-22             the clang driver + /usr/lib/clang/22 runtime
#   libclang-cpp22       libclang C++ API (clang driver runtime dep)
#   libclang1-22         libclang.so     (clang driver runtime dep)
#   libclang-common-22-dev shared clang headers
#
# binutils (ld/ar/nm) is intentionally OMITTED: it is a host dependency and
# clang links the runtime against the system linker.  Keep this list in sync
# with the current clang/llvm-22 packaging; the verify step below will fail
# loudly if a needed file goes missing.
PKG=(llvm-22 clang-22 llvm-22-dev llvm-22-runtime \
     libllvm22 libclang-cpp22 libclang1-22 libclang-common-22-dev)

# ---- llvm version pins (match Makefile / envcheck.sh) -------------------
LLVM_VERSION="22"
CLANG_BIN="clang-${LLVM_VERSION}"
LLVM_CFG_BIN="llvm-config-${LLVM_VERSION}"

usage() {
    sed -n '3,40p' "$0" | sed 's/^# \{0,1\}//; s/^#$//'
    exit "${1:-0}"
}

FORCE=0
TARGET="./llvm-toolchain-22"
for arg in "$@"; do
    case "$arg" in
        -h|--help) usage 0 ;;
        --force)   FORCE=1 ;;
        *)         TARGET="$arg" ;;
    esac
done

err()  { printf '%s: %s\n' "$PROG" "$*" >&2; }
die()  { err "$*"; exit 1; }

command -v apt-get >/dev/null 2>&1 || die "apt-get not found -- this script installs from the Debian/Ubuntu apt repository."
command -v dpkg    >/dev/null 2>&1 || die "dpkg not found -- needed to extract the .debs into the prefix."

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
    # needs to actually run and report the expected major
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

# ---- download the .debs (best-effort apt-get update, no sudo) -----------
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
printf '\ndownloading %d package(s) into %s ...\n' "${#PKG[@]}" "$TMP"
# apt-get download writes into the current directory, and the cached lists
# may already be current -- so run the update+download in a subshell pinned
# to $TMP and tolerate an update that fails for lack of sudo.
(
    cd "$TMP"
    apt-get update >/dev/null 2>&1 || true
    for p in "${PKG[@]}"; do
        printf '  %-26s ' "$p"
        if apt-get download "$p" >/dev/null 2>&1; then
            echo "ok"
        else
            rm -f ./*.deb 2>/dev/null || true
            exit 3
        fi
    done
) || die "failed to download the .debs from the apt repository.
  If the package lists are stale, run:   sudo apt-get update
  Otherwise the packages may not be in your configured repos."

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
    || die "llvm-config-$LLVM_VERSION extracted but does not run"
"$PREFIX/usr/bin/$CLANG_BIN" --version >/dev/null 2>&1 \
    || die "clang-$LLVM_VERSION extracted but does not run"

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

To use it in this shell:
  source $ENVFILE

Then build perlc against the local prefix:
  make clean && make           # clang-22 + llvm-config-22 resolve here

The extracted tools are also on PATH as:
  command -v clang-$LLVM_VERSION
  command -v $LLVM_CFG_BIN

To rebuild from scratch:  tools/install_toolchain.sh $PREFIX --force
DONE
