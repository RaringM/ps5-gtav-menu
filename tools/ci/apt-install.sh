#!/usr/bin/env bash
# Install the named Debian or Ubuntu packages, repeating a failed download.
set -euo pipefail
. "$(cd "$(dirname "$0")" && pwd)/common.sh"
apt_install "$@"
