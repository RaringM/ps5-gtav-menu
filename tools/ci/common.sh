# shellcheck shell=bash
# Shared by the scripts in this folder: read the pins and repeat what fails on a bad connection.
# shellcheck source=toolchains.env
. "$(dirname "${BASH_SOURCE[0]}")/toolchains.env"

# retry COMMAND...: up to four attempts, waiting RETRY_DELAY seconds, then twice and three times that.
retry() {
  local attempt
  for attempt in 1 2 3; do
    "$@" && return 0
    echo "attempt $attempt failed: $*" >&2
    sleep $((attempt * ${RETRY_DELAY:-10}))
  done
  "$@"
}

# download URL FILE: a failed attempt never leaves a partial FILE. Callers check the hash.
download() {
  retry wget -nv --tries=1 --timeout=60 "$1" -O "$2" || {
    rm -f "$2"
    echo "cannot download $1" >&2
    return 1
  }
}

# not_published URL: true only when the server answers "404 Not Found". Any other failure is false, so
# the caller goes on to a download that is retried and reported.
not_published() {
  local answer
  answer=$(LC_ALL=C wget -S --spider --tries=1 --timeout=60 "$1" 2>&1) || true
  grep -q '^ *HTTP/[0-9.]* 404' <<<"$answer"
}

# apt_install PACKAGE...: refresh the package lists and install, as root or through sudo. Both are
# repeated together, since apt-get update passes when it could not fetch a list.
apt_install() {
  retry _apt_install "$@"
}
_apt_install() {
  local as_root=()
  [ "$(id -u)" = 0 ] || as_root=(sudo)
  "${as_root[@]}" apt-get -q -o Acquire::Retries=3 update &&
    "${as_root[@]}" apt-get -q -o Acquire::Retries=3 install -y --no-install-recommends "$@"
}
