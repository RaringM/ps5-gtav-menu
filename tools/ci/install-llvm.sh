#!/usr/bin/env bash
# Install clang, lld and llvm-config of the pinned LLVM major from apt.llvm.org's signed repository
# (Debian or Ubuntu), or from the distribution's own where that one does not cover the release (Ubuntu
# 26.04). Sets LLVM_CONFIG and LLVM_BINDIR in $GITHUB_ENV when that file is given.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=common.sh
. "$here/common.sh"
sudo=""
[ "$(id -u)" = 0 ] || sudo=sudo
codename=$(. /etc/os-release && echo "$VERSION_CODENAME")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

apt_install ca-certificates gnupg wget
suite=llvm-toolchain-$codename-$LLVM_MAJOR
if not_published "https://apt.llvm.org/$codename/dists/$suite/InRelease"; then
  echo "apt.llvm.org has no LLVM $LLVM_MAJOR for $codename; using the distribution's"
else
  download https://apt.llvm.org/llvm-snapshot.gpg.key "$work/key.asc"
  # Exactly one key, the pinned one: apt accepts a signature by any key in the file.
  fingerprint=$(gpg --show-keys --with-colons "$work/key.asc" | awk -F: '/^pub:/ { key = 1 } /^fpr:/ && key { print $10; key = 0 }')
  if [ "$fingerprint" != "$LLVM_APT_KEY_FINGERPRINT" ]; then
    echo "apt.llvm.org key fingerprint is $fingerprint, expected $LLVM_APT_KEY_FINGERPRINT" >&2
    exit 1
  fi
  gpg --dearmor --yes -o "$work/apt.llvm.org.gpg" "$work/key.asc"
  $sudo install -m 0644 "$work/apt.llvm.org.gpg" /usr/share/keyrings/apt.llvm.org.gpg
  echo "deb [signed-by=/usr/share/keyrings/apt.llvm.org.gpg] https://apt.llvm.org/$codename/ $suite main" |
    $sudo tee /etc/apt/sources.list.d/apt-llvm.list >/dev/null
fi
apt_install "clang-$LLVM_MAJOR" "lld-$LLVM_MAJOR" "llvm-$LLVM_MAJOR"

bindir=/usr/lib/llvm-$LLVM_MAJOR/bin
for tool in clang ld.lld llvm-config; do
  test -x "$bindir/$tool" || {
    echo "LLVM $LLVM_MAJOR: $bindir/$tool is missing" >&2
    exit 1
  }
done
"$bindir/clang" --version | head -1
if [ -n "${GITHUB_ENV:-}" ]; then
  # An absolute path: the PS5 SDK's wrapper resolves LLVM_CONFIG with readlink -f.
  echo "LLVM_CONFIG=$bindir/llvm-config" >>"$GITHUB_ENV"
  echo "LLVM_BINDIR=$bindir" >>"$GITHUB_ENV"
fi
