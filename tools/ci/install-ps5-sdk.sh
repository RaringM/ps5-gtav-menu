#!/usr/bin/env bash
# Build the pinned PS5 payload SDK from source and install it into DIR (default $HOME):
# DIR/ps5-payload-sdk. Run install-llvm.sh first, or set LLVM_CONFIG to the pinned LLVM's llvm-config.
# Sets PS5_PAYLOAD_SDK in $GITHUB_ENV when that file is given.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=common.sh
. "$here/common.sh"
dest=${1:-$HOME}
llvm_config=${LLVM_CONFIG:-/usr/lib/llvm-$LLVM_MAJOR/bin/llvm-config}
llvm_version=$("$llvm_config" --version) || {
  echo "PS5 SDK $PS5_SDK_VERSION needs LLVM $LLVM_MAJOR; set LLVM_CONFIG to its llvm-config" >&2
  exit 1
}
if [ "${llvm_version%%.*}" != "$LLVM_MAJOR" ]; then
  echo "PS5 SDK $PS5_SDK_VERSION needs LLVM $LLVM_MAJOR, but $llvm_config is $llvm_version" >&2
  exit 1
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

download "$PS5_SDK_URL" "$work/sdk.tar.gz"
echo "$PS5_SDK_SHA256  $work/sdk.tar.gz" | sha256sum -c -
mkdir "$work/src"
tar -xzf "$work/sdk.tar.gz" -C "$work/src" --strip-components=1
grep -q "case $PS5_SDK_NEWEST_FIRMWARE:" "$work/src/crt/kernel.c" || {
  echo "PS5 SDK $PS5_SDK_VERSION does not know firmware $PS5_SDK_NEWEST_FIRMWARE" >&2
  exit 1
}
mkdir -p "$dest"
sdk=$(cd "$dest" && pwd)/ps5-payload-sdk
# LC_ALL=C: the order of the objects in libc.a follows the locale's sort order.
LC_ALL=C LLVM_CONFIG="$llvm_config" make -C "$work/src" DESTDIR="$sdk" install >"$work/build.log" 2>&1 || {
  tail -30 "$work/build.log" >&2
  exit 1
}
test -x "$sdk/bin/prospero-clang" || {
  echo "PS5 SDK $PS5_SDK_VERSION: $sdk/bin/prospero-clang is missing" >&2
  exit 1
}
if [ -n "${GITHUB_ENV:-}" ]; then
  echo "PS5_PAYLOAD_SDK=$sdk" >>"$GITHUB_ENV"
fi
echo "PS5 payload SDK $PS5_SDK_VERSION in $sdk"
