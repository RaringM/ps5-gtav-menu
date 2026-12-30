"""One curl transfer the way the console tools run it: captured output, the caller's options."""

from __future__ import annotations

import subprocess
from collections.abc import Sequence

QUIET_FAIL = ("-s", "--fail")  # no progress output; an HTTP/FTP error is a nonzero exit


def run(
    args: Sequence[str], *, options: Sequence[str] = QUIET_FAIL, timeout: float | None = None, check: bool = True
) -> subprocess.CompletedProcess[bytes]:
    """`curl OPTIONS ARGS`; raises CalledProcessError on a nonzero exit when CHECK."""
    return subprocess.run(["curl", *options, *args], check=check, capture_output=True, timeout=timeout)
