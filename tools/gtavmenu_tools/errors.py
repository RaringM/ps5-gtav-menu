"""The refusal that library code raises instead of SystemExit.

A tool's library functions raise a ToolError subclass for input they refuse. Its main() carries
@exit_on_tool_error, which turns that error into SystemExit(message): the message on stderr and exit
status 1, as `raise SystemExit(message)` gives. Callers that import the library can catch the error.
"""

from __future__ import annotations

import functools
from collections.abc import Callable
from typing import TypeVar

Main = TypeVar("Main", bound=Callable[..., int])


class ToolError(Exception):
    """Input a tool refuses: its main() prints the message and exits 1."""


def exit_on_tool_error(main: Main) -> Main:
    """Wrap a CLI main(): a ToolError leaves it as SystemExit(message), every other outcome is unchanged."""

    @functools.wraps(main)
    def run(*args, **kwargs):
        try:
            return main(*args, **kwargs)
        except ToolError as error:
            raise SystemExit(str(error)) from None

    return run  # type: ignore[return-value]
