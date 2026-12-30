#!/usr/bin/env bash
# Install the pinned OpenOrbis PS4 toolchain into DIR (default $HOME): DIR/OpenOrbis/PS4Toolchain.
# Sets OO_PS4_TOOLCHAIN in $GITHUB_ENV when that file is given.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
# shellcheck source=common.sh
. "$here/common.sh"
dest=${1:-$HOME}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

download "$OPENORBIS_URL" "$work/openorbis-toolchain.tar.gz"
echo "$OPENORBIS_SHA256  $work/openorbis-toolchain.tar.gz" | sha256sum -c -
mkdir -p "$dest"
tar -xzf "$work/openorbis-toolchain.tar.gz" -C "$dest"
oo=$dest/OpenOrbis/PS4Toolchain
for path in link.x include bin/linux/create-fself; do
  test -e "$oo/$path" || {
    echo "OpenOrbis $OPENORBIS_VERSION: $oo/$path is missing after the extract" >&2
    exit 1
  }
done
if [ -n "${GITHUB_ENV:-}" ]; then
  echo "OO_PS4_TOOLCHAIN=$oo" >>"$GITHUB_ENV"
fi
echo "OpenOrbis $OPENORBIS_VERSION in $oo"
