#!/usr/bin/env python3
"""The PC mod converters and pack authoring behind menu-ctl.sh's convert-* and author-* commands.

  convert.py map MOD --id ID --template T.pmap [...]               menu-ctl.sh convert-map
  convert.py replace MOD --id ID [--model NAME] [...]              menu-ctl.sh convert-replace
  convert.py override [MOD] --id ID [--only PATTERN ...] [...]     menu-ctl.sh convert-override
  convert.py clothing MOD --ped PED --slot SLOT --id ID [...]      menu-ctl.sh convert-clothing
  convert.py wheels MOD --id ID [--type TYPE] [--list] [...]       menu-ctl.sh convert-wheels
  convert.py vehicle MOD --id ID --model NAME [--mod-kit] [...]    menu-ctl.sh convert-vehicle
  convert.py bounds MOD... --id ID [--only NAME ...] [...]         menu-ctl.sh convert-bounds
  convert.py mapmod MOD --id ID [--dry-run] [...]                  menu-ctl.sh convert-mapmod
  convert.py weapon MOD --id ID --weapon W --like DONOR [...]      menu-ctl.sh convert-weapon
  convert.py model MOD --id ID [--archetype NAME ...] [...]        menu-ctl.sh convert-model
  convert.py mlo MOD --id ID --mlo NAME[=MAP] ... [...]            menu-ctl.sh convert-mlo
  convert.py ped MOD --id ID --ped NAME --init-data FILE [...]     menu-ctl.sh convert-ped
  convert.py author-pack labels|timecycle|ptfx [FILE] --id ID      menu-ctl.sh author-labels, -timecycle, -ptfx

Each command checks its arguments, copies the mod (untrusted data) and runs the converters in tools/ on that copy
from the checkout root, builds and checks a pack in <build>/custom-assets/<id> and, with --install or --activate,
uploads it as `menu-ctl.sh pack-install` does. <build> is GTAV_HOST_BUILD_DIR (default build/), relative paths are the
caller's, and GTAV_TARGET selects the game version (empty: the engine checks use their strictest baseline).
`convert.py COMMAND --help` prints a command's options.

menu-ctl.sh runs every one of these with MENU_CTL (its own name, for the messages), MENU_CTL_CALLER_DIR and
MENU_CTL_PYTHON (the interpreter it runs the tools with) set, and GTAV_TARGET the explicit target or empty. Its users
get what the shell commands gave: the same output on the same stream, exit status (2: arguments or inputs refused,
1: a step failed) and files. That includes the shell's matching: [[ =~ ]], grep and sed patterns go through the C
library's POSIX regex and find's names through its fnmatch, so ranges and classes follow the user's locale (glibc's
[a-z] takes an é); find walks as GNU find does, and sort -z and globs sort by the locale's collation.
"""

from __future__ import annotations

import contextlib
import ctypes
import fnmatch
import json
import locale
import os
import platform
import re
import secrets
import shutil
import signal
import stat
import string
import subprocess
import sys
import traceback
from collections.abc import Callable, Sequence
from pathlib import Path

_HERE = Path(__file__).resolve().parent
if str(_HERE) not in sys.path:  # `python3 -I` drops the script directory
    sys.path.insert(0, str(_HERE))

from gtavmenu_tools.errors import ToolError, exit_on_tool_error  # noqa: E402
from gtavmenu_tools.target import DEFAULT_MANIFEST_STEM  # noqa: E402

AUTHOR_KINDS = ("labels", "timecycle", "ptfx")
DEFAULT_FTP_PORT = "2121"


class Refusal(ToolError):
    """A command stops: its message (if any) on stderr, then exit status `status` (2 refused, 1 a step failed;
    0 is a command's --help, on stdout)."""

    def __init__(self, message: str | None = None, status: int = 2) -> None:
        super().__init__(message or "")
        self.message = message
        self.status = status


# ---- where and how the commands run ----------------------------------------------------------------------------


class Context:
    """The checkout, the caller and the launcher a command runs for, and the converters' environment."""

    def __init__(self, environ: dict[str, str] | None = None, prog: str = "convert.py") -> None:
        env = dict(os.environ if environ is None else environ)
        self.menu_ctl = env.pop("MENU_CTL", None)
        caller = env.pop("MENU_CTL_CALLER_DIR", None)
        python = env.pop("MENU_CTL_PYTHON", None)
        self.prog = prog
        self.root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
        self.caller = caller if caller is not None else _logical_cwd()
        self.python = python or sys.executable
        # GTAV_TARGET as given: the explicit target, or empty for the engine checks' strictest baseline.
        self.engine_target = env.get("GTAV_TARGET") or ""
        self.target = self.engine_target or DEFAULT_MANIFEST_STEM
        self.host = env.get("PS5_HOST", "")
        self.ftp_port = env.get("PS5_FTP_PORT") or DEFAULT_FTP_PORT
        env["GTAV_TARGET"] = self.target  # menu-ctl.sh exports the default-filled target to every tool
        self.environ = env
        build = env.get("GTAV_HOST_BUILD_DIR") or f"{self.root}/build"
        self.build = build if build.startswith("/") else f"{self.root}/{build}"

    def command(self, name: str) -> str:
        """How the messages name one of these commands: `menu-ctl.sh convert-map`, or `convert.py map`."""
        if self.menu_ctl is not None:
            return f"{self.menu_ctl} {name}"
        if name.startswith("author-"):
            return f"{self.prog} author-pack {name[len('author-'):]}"
        return f"{self.prog} {name[len('convert-'):]}"

    def ctl(self, name: str) -> str:
        """How the messages name another menu-ctl.sh command (fetch-templates, pack-install, ...)."""
        return f"{self.menu_ctl if self.menu_ctl is not None else './menu-ctl.sh'} {name}"

    def run(self, argv: Sequence[str], *, env: dict[str, str] | None = None, stdout=None, stderr=None) -> int:
        """Run a tool from the checkout root, as menu-ctl.sh did; a signal's death reads as 128+N, as bash says."""
        _flush()
        try:
            done = subprocess.run(list(argv), cwd=self.root, env=env or self.environ, stdout=stdout, stderr=stderr)
        except OSError as error:
            err(f"[menu-ctl] {argv[0]}: {error.strerror}")
            return 127
        return _status(done.returncode)

    def capture(
        self, argv: Sequence[str], *, env: dict[str, str] | None = None, merge: bool = False
    ) -> tuple[int, str]:
        """A tool's stdout (with stderr when `merge`) as $(...) gives it: trailing newlines dropped."""
        _flush()
        stderr = subprocess.STDOUT if merge else None
        try:
            done = subprocess.run(
                list(argv), cwd=self.root, env=env or self.environ, stdout=subprocess.PIPE, stderr=stderr
            )
        except OSError as error:
            err(f"[menu-ctl] {argv[0]}: {error.strerror}")
            return 127, ""
        return _status(done.returncode), _text(done.stdout).rstrip("\n")

    def capture_bytes(self, argv: Sequence[str]) -> tuple[int, bytes]:
        """A tool's stdout as it wrote it (menu-ctl.sh sent it to a temporary file)."""
        _flush()
        try:
            done = subprocess.run(list(argv), cwd=self.root, env=self.environ, stdout=subprocess.PIPE)
        except OSError as error:
            err(f"[menu-ctl] {argv[0]}: {error.strerror}")
            return 127, b""
        return _status(done.returncode), done.stdout

    def engine_env(self) -> dict[str, str]:
        """The validator's and uploader's environment: GTAV_TARGET as given (menu-ctl.sh's ENGINE_TARGET)."""
        return {**self.environ, "GTAV_TARGET": self.engine_target}


def _status(code: int) -> int:
    return code if code >= 0 else 128 - code


def _logical_cwd() -> str:
    """The caller's directory as the shell names it ($PWD when it is this directory), else the physical one."""
    pwd = os.environ.get("PWD", "")
    with contextlib.suppress(OSError):
        if pwd.startswith("/") and os.path.samefile(pwd, "."):
            return os.path.normpath(pwd)
    return os.getcwd()


# ---- output ---------------------------------------------------------------------------------------------------


def say(text: str) -> None:
    print(text)


def err(text: str) -> None:
    print(text, file=sys.stderr)


def _flush() -> None:
    sys.stdout.flush()
    sys.stderr.flush()


def write(data: bytes, stream=None) -> None:
    """Raw bytes to stdout (or `stream`), after the text written before them."""
    stream = stream or sys.stdout
    stream.flush()
    getattr(stream, "buffer", stream).write(data)
    getattr(stream, "buffer", stream).flush()


def _text(data: bytes) -> str:
    return data.decode("utf-8", "surrogateescape")


def _bytes(text: str) -> bytes:
    return text.encode("utf-8", "surrogateescape")


# ---- the shell's matching: the C library's POSIX regex and fnmatch ------------------------------------------------


class _Libc:
    """regcomp/regexec and fnmatch from the C library, which bash's [[ =~ ]], grep, sed and find use."""

    REG_EXTENDED = 1
    FNM_CASEFOLD = 1 << 4  # glibc, musl and macOS

    def __init__(self) -> None:
        self.ok = False
        self.compiled: dict[tuple[str, bool], ctypes.Array] = {}
        try:
            libc = ctypes.CDLL(None)
            libc.regcomp.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
            libc.regexec.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_int]
            libc.fnmatch.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int]
        except (OSError, AttributeError):
            return
        self.libc = libc
        # regmatch_t holds two regoff_t: int on glibc, off_t on macOS; elsewhere only yes/no answers come from here.
        self.offset = {"glibc": ctypes.c_int}.get(platform.libc_ver()[0]) or (
            ctypes.c_int64 if sys.platform == "darwin" else None
        )
        self.ok = True

    def _regex(self, pattern: str, extended: bool) -> ctypes.Array:
        key = (pattern, extended)
        if key not in self.compiled:
            buffer = ctypes.create_string_buffer(1024)  # larger than any libc's regex_t
            if self.libc.regcomp(buffer, _bytes(pattern), self.REG_EXTENDED if extended else 0) != 0:
                raise ValueError(f"bad pattern {pattern!r}")
            self.compiled[key] = buffer
        return self.compiled[key]

    def search(self, pattern: str, value: bytes, extended: bool = True) -> bool:
        return self.libc.regexec(self._regex(pattern, extended), value, 0, None, 0) == 0

    def group(self, pattern: str, value: bytes, extended: bool, number: int = 1) -> bytes | None:
        """Group NUMBER (0: the whole match) of `pattern` in `value` (None: no match or no such group)."""
        matches = (self.offset * 4)()
        if self.libc.regexec(self._regex(pattern, extended), value, 2, matches, 0) != 0:
            return None
        start, end = matches[2 * number], matches[2 * number + 1]
        return None if start < 0 else value[start:end]


_LIBC = _Libc()


def _python_pattern(pattern: str, extended: bool) -> str:
    """The Python form of a POSIX pattern of this file (the fallback where the C library is not reachable)."""
    if not extended:
        pattern = pattern.replace(r"\(", "\0").replace(r"\)", "\1").replace("(", r"\(").replace(")", r"\)")
        pattern = pattern.replace("\0", "(").replace("\1", ")")
    pattern = pattern.replace("[[:print:]]", r"[^\x00-\x1f\x7f]").replace("[[:space:]]", r"\s")
    return pattern[:-1] + r"\Z" if pattern.endswith("$") else pattern


def name_matches(pattern: str, name: str, *, casefold: bool = False) -> bool:
    """find's -name PATTERN (-iname with `casefold`): fnmatch, no special leading dot."""
    if _LIBC.ok:
        return _LIBC.libc.fnmatch(_bytes(pattern), _bytes(name), _LIBC.FNM_CASEFOLD if casefold else 0) == 0
    if casefold:
        return fnmatch.fnmatchcase(name.lower(), pattern.lower())
    return fnmatch.fnmatchcase(name, pattern)


def matches(pattern: str, value: str | bytes) -> bool:
    """bash's [[ value =~ pattern ]] (and a grep -E line test): POSIX ERE in the user's locale."""
    data = value if isinstance(value, bytes) else _bytes(value)
    if _LIBC.ok:
        return _LIBC.search(pattern, data)
    return re.search(_python_pattern(pattern, True), _text(data), re.DOTALL) is not None


# ---- shell words ----------------------------------------------------------------------------------------------


def _multibyte() -> bool:
    return (locale.nl_langinfo(locale.CODESET) or "").replace("-", "").upper() == "UTF8"


def shell_len(value: str) -> int:
    """${#value}: characters in a UTF-8 locale, bytes otherwise."""
    return len(value) if _multibyte() else len(_bytes(value))


def shell_prefix(value: str, count: int) -> str:
    """${value:0:count}"""
    return value[:count] if _multibyte() else _text(_bytes(value)[:count])


def short(name: str, count: int) -> str:
    """$(convert_short NAME COUNT): NAME cut to COUNT characters, without trailing '_'."""
    return shell_prefix(name, count).rstrip("_").rstrip("\n")


def lower(value: str) -> str:
    """$(printf '%s' VALUE | tr '[:upper:]' '[:lower:]'): ASCII letters only (tr works on bytes)."""
    return value.translate(_ASCII_LOWER).rstrip("\n")


_ASCII_LOWER = str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "abcdefghijklmnopqrstuvwxyz")


def per_char(value: str, pattern: str, replacement: str) -> str:
    """${value//[CLASS]/R} for a one-character class: per character in a UTF-8 locale, per byte otherwise (bash
    globs take ASCII ranges, globasciiranges being on)."""
    if _multibyte():
        return re.sub(pattern, replacement, value)
    return _text(re.sub(_bytes(pattern), _bytes(replacement), _bytes(value)))


def read_array(value: str) -> list[str]:
    """IFS=, read -r -a WORDS <<< VALUE: the first line split at commas, less one trailing empty word."""
    line = value.split("\n", 1)[0]
    if not line:
        return []
    words = line.split(",")
    return words[:-1] if line.endswith(",") else words


def bash_keys(keys: Sequence[str]) -> list[str]:
    """${!ASSOC[@]} of a bash associative array given these keys in this order: bash's hash order (FNV-1 into 1024
    buckets, each bucket newest first; the table grows 4x past two entries per bucket)."""
    buckets, size, seen, hashes = {}, 1024, set(), {}
    for key in keys:
        if key in seen:
            continue
        if len(seen) >= size * 2:
            grown: dict[int, list[str]] = {}
            for index in range(size):
                for item in buckets.get(index, []):
                    grown.setdefault(hashes[item] & (size * 4 - 1), []).insert(0, item)
            buckets, size = grown, size * 4
        seen.add(key)
        hashes[key] = _bash_hash(key)
        buckets.setdefault(hashes[key] & (size - 1), []).insert(0, key)
    return [key for index in range(size) for key in buckets.get(index, [])]


def _bash_hash(key: str) -> int:
    value = 2166136261
    for byte in _bytes(key):
        value = (value * 16777619) & 0xFFFFFFFF
        value ^= (byte - 256 if byte >= 128 else byte) & 0xFFFFFFFF  # bash hashes signed chars
    return value


def bad_subscript(ctx: Context, expression: str) -> Refusal:
    """bash's own failure for an empty associative-array key: the message (less its script line) and exit 1."""
    return Refusal(f"{ctx.menu_ctl or ctx.prog}: {expression}: bad array subscript", 1)


def read_fields(value: str, count: int) -> list[str]:
    """IFS=, read -r F1 ... FCOUNT <<< VALUE: the first line split at commas, the last field taking the rest (less
    one trailing comma when only one field is left in it)."""
    rest = value.split("\n", 1)[0]
    fields = []
    for _ in range(count - 1):
        field, comma, rest = rest.partition(",")
        fields.append(field)
        if not comma:
            rest = ""
    word, comma, after = rest.partition(",")
    fields.append(word if not after else rest)
    return fields


# ---- files ----------------------------------------------------------------------------------------------------


def rm_rf(*paths: str) -> None:
    """rm -rf -- PATHS: a symbolic link goes, not what it names."""
    for path in paths:
        if os.path.isdir(path) and not os.path.islink(path):
            shutil.rmtree(path)
        else:
            with contextlib.suppress(FileNotFoundError):
                os.unlink(path)


def mkdir_p(*paths: str) -> None:
    for path in paths:
        os.makedirs(path, exist_ok=True)


def truncate(path: str) -> None:
    """: > PATH"""
    with open(path, "wb"):
        pass


def copy(source: str, target: str) -> None:
    """cp -RP -- SOURCE TARGET (TARGET new): links stay links, modes are the source's less the umask (no set-id
    bits), a folder's own mode is set once its entries are in."""
    info = os.lstat(source)
    mode = stat.S_IMODE(info.st_mode) & 0o777
    if stat.S_ISLNK(info.st_mode):
        os.symlink(os.readlink(source), target)
    elif stat.S_ISDIR(info.st_mode):
        os.mkdir(target, mode | 0o700)
        copy_into(source, target)
        os.chmod(target, mode & ~_umask())
    elif stat.S_ISFIFO(info.st_mode):
        os.mkfifo(target, mode)
    elif stat.S_ISREG(info.st_mode):
        with (
            open(source, "rb") as reader,
            open(os.open(target, os.O_WRONLY | os.O_CREAT | os.O_EXCL, mode), "wb") as out,
        ):
            shutil.copyfileobj(reader, out)
    else:
        os.mknod(target, info.st_mode & ~0o7000, info.st_rdev)


def copy_into(source: str, folder: str) -> None:
    """cp -RP -- SOURCE/. FOLDER/: the entries of SOURCE into an existing FOLDER (whose mode stays)."""
    for entry in os.scandir(source):
        copy(f"{source}/{entry.name}", f"{folder}/{entry.name}")


def mktemp_dir(template: str) -> str:
    """mktemp -d TEMPLATE: its trailing X's random letters and digits, a new folder only its owner may enter."""
    stem = template.rstrip("X")
    alphabet = string.ascii_letters + string.digits
    while True:
        path = stem + "".join(secrets.choice(alphabet) for _ in range(len(template) - len(stem)))
        try:
            os.mkdir(path, 0o700)
        except FileExistsError:
            continue
        return path


def _umask() -> int:
    mask = os.umask(0)
    os.umask(mask)
    return mask


def find(
    start: str, *, test: Callable[[str, os.stat_result], bool], maxdepth: int | None = None, quiet: bool = False
) -> list[str]:
    """GNU find START [-maxdepth N] TEST -print: START and what it holds, depth first, each folder in readdir order;
    a START that is a symbolic link is not followed. `test` takes an entry's name and lstat. `quiet`: find's
    complaints (a missing START) go to /dev/null, as 2> /dev/null sent them."""
    try:
        info = os.lstat(start)
    except OSError as error:
        _find_error(start, error, quiet)
        return []
    found = [start] if test(basename(start), info) else []
    if stat.S_ISDIR(info.st_mode) and (maxdepth is None or maxdepth > 0):
        _find_in(start[:-1] if start.endswith("/") else start, 1, test, maxdepth, found, quiet)
    return found


def _find_in(folder: str, depth: int, test, maxdepth: int | None, found: list[str], quiet: bool) -> None:
    try:
        entries = list(os.scandir(folder))
    except OSError as error:
        _find_error(folder, error, quiet)
        return
    for entry in entries:
        path = f"{folder}/{entry.name}"
        try:
            info = entry.stat(follow_symlinks=False)
        except OSError as error:
            _find_error(path, error, quiet)
            continue
        if test(entry.name, info):
            found.append(path)
        if stat.S_ISDIR(info.st_mode) and (maxdepth is None or depth < maxdepth):
            _find_in(path, depth + 1, test, maxdepth, found, quiet)


def _find_error(path: str, error: OSError, quiet: bool) -> None:
    if not quiet:
        quoted = f"\u2018{path}\u2019" if _multibyte() else f"'{path}'"
        err(f"find: {quoted}: {error.strerror}")


def files_named(*patterns: str, casefold: bool = True) -> Callable[[str, os.stat_result], bool]:
    """find's -type f \\( -iname P1 -o -iname P2 ... \\) (-name with casefold=False)"""
    return lambda name, info: stat.S_ISREG(info.st_mode) and any(
        name_matches(pattern, name, casefold=casefold) for pattern in patterns
    )


def files_except(pattern: str, *excluded: str) -> Callable[[str, os.stat_result], bool]:
    """find's -type f -iname PATTERN ! -iname EXCLUDED ..."""
    return lambda name, info: (
        stat.S_ISREG(info.st_mode)
        and name_matches(pattern, name, casefold=True)
        and not any(name_matches(other, name, casefold=True) for other in excluded)
    )


def first(paths: list[str]) -> str:
    """$(find ... -print -quit): the first path found, trailing newlines dropped; empty when none."""
    return paths[0].rstrip("\n") if paths else ""


def is_link(_name: str, info: os.stat_result) -> bool:
    """find's -type l"""
    return stat.S_ISLNK(info.st_mode)


def sort_c(paths: list[str]) -> list[str]:
    """LC_ALL=C sort -z: byte order."""
    return sorted(paths, key=_bytes)


def sort_collated(paths: list[str]) -> list[str]:
    """sort -z: the locale's collation."""
    return sorted(paths, key=_collate)


def basename(path: str) -> str:
    """$(basename -- PATH): trailing slashes ignored, trailing newlines dropped."""
    stripped = path.rstrip("/")
    name = "/" if not stripped and path else stripped.rsplit("/", 1)[-1]
    return name.rstrip("\n")


# ---- the steps every converter shares ---------------------------------------------------------------------------


def dirname(path: str) -> str:
    """$(dirname -- PATH): its folder ('.' for a bare name, '/' at the top), trailing newlines dropped."""
    stripped = path.rstrip("/")
    if not stripped:
        return "/" if path else "."
    if "/" not in stripped:
        return "."
    return (stripped[: stripped.rindex("/")].rstrip("/") or "/").rstrip("\n")


def read_lines(path: str) -> list[str]:
    """mapfile -t LINES < PATH"""
    data = _text(read_bytes(path))
    return data.split("\n")[:-1] if data.endswith("\n") else data.split("\n") if data else []


def caller_path(ctx: Context, path: str) -> str:
    """$(convert_abs PATH): PATH from the caller's directory unless absolute (or empty); trailing newlines dropped."""
    full = path if path.startswith("/") or not path else f"{ctx.caller}/{path}"
    return full.rstrip("\n")


def caller_join(ctx: Context, path: str) -> str:
    """case PATH in /*) ;; *) PATH="$CALLER_DIR/PATH" ;; esac"""
    return path if path.startswith("/") else f"{ctx.caller}/{path}"


class Words:
    """menu-ctl.sh's option loop: an option of `values` takes the next word (none left: the usage), one of `flags`
    none; one of --install/--activate at most; any other word starting with '-' is the usage (convert.py's own
    --help prints it); the other words are inputs, yielded as ("", word)."""

    def __init__(self, ctx: Context, argv: Sequence[str], usage: str, values: Sequence[str], flags: Sequence[str] = ()):
        self.ctx, self.argv, self.usage, self.values, self.flags = ctx, list(argv), usage, values, flags
        self.install = ""

    def __iter__(self):
        argv, index = self.argv, 0
        while index < len(argv):
            word = argv[index]
            if word in self.values:
                if index + 1 >= len(argv):
                    raise Refusal(self.usage)
                yield word, argv[index + 1]
                index += 2
                continue
            index += 1
            if word in self.flags:
                yield word, ""
            elif word in ("--install", "--activate"):
                if self.install:
                    raise Refusal(self.usage)
                self.install = word
            elif word.startswith("-"):
                standalone_help = self.ctx.menu_ctl is None and word in ("-h", "--help")
                raise Refusal(self.usage, 0 if standalone_help else 2)
            else:
                yield "", word


class Conversion:
    """One command's pack: its id and directories (menu-ctl.sh's convert_setup and CV_* variables)."""

    def __init__(self, ctx: Context, command: str, pack_id: str) -> None:
        if not matches(r"^[a-z0-9]([a-z0-9-]*[a-z0-9])?$", pack_id) or shell_len(pack_id) > 64:
            example = command.removeprefix("convert-")
            raise Refusal(
                f"[menu-ctl] --id must be lowercase letters, digits and '-' (at most 64), e.g. {example}-mine-v1"
            )
        self.ctx = ctx
        self.command = command
        self.id = pack_id
        self.build = ctx.build
        self.work = f"{self.build}/{command}/{pack_id}"
        self.input = f"{self.work}/input"
        self.packs = f"{self.build}/custom-assets"
        self.pack = f"{self.packs}/{pack_id}"
        self.templates = f"{self.build}/retail-templates"
        self.reference = f"{self.build}/assets"
        # Default member and archive names: the id without a gtavmenu- prefix, '-' -> '_'.
        self.slug = pack_id.removeprefix("gtavmenu-").replace("-", "_")
        self.places: list[str] = []
        if os.path.exists(self.pack) and not os.path.isfile(f"{self.work}/pack-built"):
            raise Refusal(
                f"[menu-ctl] {self.pack} exists and was not made by {command}: pick another --id or remove it"
            )

    def tool(self, name: str, command: str) -> str:
        """convert_tool: tools/NAME.py, or the refusal naming it."""
        path = f"{self.ctx.root}/tools/{name}.py"
        if os.path.isfile(path):
            return path
        raise Refusal(
            f"[menu-ctl] {command} needs the converter tools/{name}.py, which this checkout does not have; nothing was "
            "written"
        )

    def tool_or_none(self, name: str) -> str | None:
        """convert_tool ... 2> /dev/null: tools/NAME.py when this checkout has it."""
        path = f"{self.ctx.root}/tools/{name}.py"
        return path if os.path.isfile(path) else None

    def python_for(self, command: str, packages: str = "numpy") -> list[str]:
        """convert_python: the interpreter command for converters that need the Python PACKAGES (default numpy).
        numpy alone: $PY -I when it imports it (nothing from PYTHONPATH, the user site or the current directory).
        Otherwise $PY -P when it imports them (PYTHONPATH and the user site count), else $PY -P with
        <build>/assets-venv's site-packages. The command is kept (self.py) even when refused, as CV_PY was."""
        ctx, check = self.ctx, "import " + packages.replace(" ", ", ")
        quiet = {"stderr": subprocess.DEVNULL}
        if packages == "numpy" and ctx.run([ctx.python, "-I", "-c", check], **quiet) == 0:
            self.py = [ctx.python, "-I"]
            return self.py
        self.py = [ctx.python, "-P"]
        if ctx.run([ctx.python, "-c", check], **quiet) == 0:
            return self.py
        for site in glob_paths(f"{self.build}/assets-venv/lib", "python3*", "site-packages"):
            env = {**ctx.environ, "PYTHONPATH": site}
            if os.path.isdir(site) and ctx.run([ctx.python, "-c", check], env=env, **quiet) == 0:
                self.py = ["env", f"PYTHONPATH={site}", ctx.python, "-P"]
                return self.py
        if packages == "numpy":
            raise Refusal(
                f"[menu-ctl] {command} needs the Python package numpy: install it for {ctx.python} (python3 -m pip "
                "install numpy), or set PYTHONPATH to its site-packages; nothing was written"
            )
        raise Refusal(
            f"[menu-ctl] {command} needs the Python packages {packages.replace(' ', ' and ')}: install them, or set "
            "PYTHONPATH to their site-packages; nothing was written"
        )

    def template(self, name: str, flag: str, command: str, given: str = "") -> str:
        """convert_template: GIVEN (FLAG's file) or <templates>/NAME, else the refusal naming fetch-templates."""
        file = given or f"{self.templates}/{name}"
        if os.path.isfile(file):
            return file
        if given:
            raise Refusal(f"[menu-ctl] {command}: {flag} names no file: {file}")
        raise Refusal(
            f"[menu-ctl] {command} needs the retail template {name} from your game: run "
            f"{self.ctx.ctl('fetch-templates')} (it fills {self.templates}; or pass --templates DIR)"
            + (f", or give {flag} FILE" if flag else "")
        )

    def verified_template(self, name: str, flag: str, command: str, given: str = "") -> str:
        """convert_verified_template: an omitted retail metadata input is the cached template, checked against the
        target's pins; an explicit file remains a caller-selected donor."""
        file = self.template(name, flag, command, given)
        if given:
            return file
        check = [self.ctx.python, f"{self.ctx.root}/tools/fetch_retail_templates.py", "--cache", self.templates]
        if self.ctx.run([*check, "--only", name, "--check"]) != 0:
            raise Refusal(f"[menu-ctl] {command}: {name} is missing or changed; run export-templates / fetch-templates")
        return file

    def start(self) -> None:
        """convert_start: from here on the pack is this command's to replace; a fresh work directory."""
        rm_rf(self.work, self.pack)
        mkdir_p(self.input, self.packs)
        truncate(f"{self.work}/pack-built")

    def copy(self, source: str, into: str | None = None) -> str:
        """convert_copy: a mod file or folder into the work input (or INTO), under its own name (symbolic links
        refused)."""
        target = f"{into or self.input}/{basename(source)}"
        if os.path.exists(target):
            raise Refusal(f"[menu-ctl] two inputs are named {basename(source)}; rename one")
        copy(source, target)
        if os.path.isdir(source) and find(target, test=is_link)[:1]:
            raise Refusal("[menu-ctl] the mod folder holds symbolic links; copy the real files into a folder first")
        return target

    def place(self, value: str) -> None:
        """convert_place: X,Y,Z[,TEXT] (whole metres) as a --place row (default text: the id)."""
        x, y, z, text = read_fields(value, 4)
        for number in (x, y, z):
            if not matches(r"^-?[0-9]+$", number):
                raise Refusal(f"[menu-ctl] --teleport takes X,Y,Z or X,Y,Z,TEXT in whole metres, not '{value}'")
        self.places += ["--place", f"{x},{y},{z}:{text or short(self.id, 40)}"]

    def carriers(self, command: str, *sets: str, quiet: bool = False) -> list[str]:
        """convert_carriers: --shader-template rows for every cached shader carrier of SETS (cache folders, in this
        order; each folder in byte order), the drawables the converted models take their PS5 shader schemas from."""
        rows = []
        for folder in sets:
            found = find(
                f"{self.templates}/{folder}", test=files_named("*.pdr", casefold=False), maxdepth=1, quiet=True
            )
            rows += [row for file in sort_c(found) for row in ("--shader-template", file)]
        if rows:
            return rows
        raise Refusal(
            None
            if quiet
            else f"[menu-ctl] {command} needs the retail shader carriers ({' '.join(sets)}) from your game: run "
            f"{self.ctx.ctl('fetch-templates')} (it fills {self.templates}; or pass --templates DIR), or give "
            "--shader-template FILE"
        )

    def bound_templates(self, command: str) -> list[str]:
        """convert_bound_templates: --template rows for the cached retail bounds (<templates>/bounds-templates: a
        static .pbn and a prop drawable), which give each converted bound type its PS5 class tag."""
        test = files_named("*.pbn", "*.pdr", casefold=False)
        found = sort_c(find(f"{self.templates}/bounds-templates", test=test, maxdepth=1, quiet=True))
        if found:
            return [row for file in found for row in ("--template", file)]
        raise Refusal(
            f"[menu-ctl] {command} needs the retail bounds templates (bounds-templates/) from your game: run "
            f"{self.ctx.ctl('fetch-templates')} (it fills {self.templates}; or pass --templates DIR); nothing was "
            "written"
        )

    def run(self, log: str, argv: Sequence[str]) -> None:
        """convert_run: one conversion step, its output to LOG; on failure LOG's end, the refusal, exit 1."""
        with open(log, "wb") as out:
            code = self.ctx.run(argv, stdout=out, stderr=subprocess.STDOUT)
        if code != 0:
            write(tail(log, 20), sys.stderr)
            raise Refusal(
                f"[menu-ctl] conversion stopped ({basename(log)}); nothing was installed (the copied mod: {self.input})",
                1,
            )

    def finish(self, command: str, install: str) -> int:
        """convert_finish: validate the pack, print its summary, then install it or print the commands that do."""
        ctx = self.ctx
        if ctx.run([ctx.python, f"{ctx.root}/tools/validate_runtime_pack.py", self.pack], env=ctx.engine_env()) != 0:
            return 1
        say(f"[menu-ctl] {command}: pack {self.id} in {self.pack} (work files and reports: {self.work})")
        for file in glob_entries(f"{self.pack}/resources"):
            say(f"[menu-ctl]   {basename(file)}  {_size(file)} bytes")
        write(sed_lines(read_bytes(f"{self.pack}/resources/pack.cfg"), "[menu-ctl]   pack.cfg: ", first=3))
        if install == "--activate":
            return install_pack(ctx, self.pack, "--activate")
        if install == "--install":
            return install_pack(ctx, self.pack, "")
        host = ctx.host or "<console-ip>"
        say(
            f"[menu-ctl] upload it as the only selected pack: PS5_HOST={host} {ctx.ctl('pack-install')} {self.pack} --activate"
        )
        say(
            f"[menu-ctl] or next to the selected packs:      PS5_HOST={host} {ctx.ctl('pack-install')} {self.pack} "
            "--activate-add"
        )
        return 0


def check_source(path: str, suffixes: str, command: str) -> None:
    """convert_check_source: PATH must be a folder or a regular file ending in one of SUFFIXES (lower case, any
    case in PATH); symbolic links are refused."""
    if os.path.islink(path) or (not os.path.isfile(path) and not os.path.isdir(path)):
        raise Refusal(f"[menu-ctl] not a mod file or folder (symbolic links are refused): {path}")
    if os.path.isdir(path) or lower(path).endswith(tuple(suffixes.split())):
        return
    raise Refusal(f"[menu-ctl] {command} reads {suffixes.replace(' ', ', ')} files or a mod folder, not {path}")


def install_pack(ctx: Context, pack: str, flag: str) -> int:
    """menu-ctl.sh pack-install PACK [FLAG]: validate, upload (verified by readback), then name the in-game step."""
    if not ctx.host or matches(r"^[[:space:]]*$", ctx.host):
        err("[menu-ctl] set PS5_HOST=<console-ip> for console commands")
        return 2
    if not os.path.isfile(f"{pack}/resources/pack.cfg"):
        err(f"[menu-ctl] no pack descriptor: {pack}/resources/pack.cfg")
        return 2
    code, report = ctx.capture([ctx.python, "tools/validate_runtime_pack.py", pack], env=ctx.engine_env())
    if code != 0:
        return 1
    say(report)
    pack_id = first_group(r".* OK pack=\([^ ]*\).*", _bytes(report + "\n"))
    upload = [ctx.python, "tools/upload_runtime_pack.py", pack, *([flag] if flag else [])]
    if ctx.run([*upload, "--host", ctx.host, "--port", ctx.ftp_port], env=ctx.engine_env()) != 0:
        return 1
    if flag:
        say(f"[menu-ctl] installed and selected {pack_id}. In game: Custom Packs -> Load selected packs")
    else:
        say(
            f"[menu-ctl] installed {pack_id}. In game: Custom Packs -> Manage Packs -> select {pack_id}, then Custom "
            "Packs -> Load"
        )
    say("[menu-ctl] a GTA session loads packs once: restart GTA before loading a different selection")
    return 0


# ---- the shell's text tools on files -----------------------------------------------------------------------------


def read_bytes(path: str) -> bytes:
    with open(path, "rb") as source:
        return source.read()


def _lines(data: bytes) -> list[bytes]:
    """The lines of `data` with their newlines; a last line without one stays as it is (as sed and tail keep it)."""
    parts = data.split(b"\n")
    return [part + b"\n" for part in parts[:-1]] + ([parts[-1]] if parts[-1] else [])


def grep(data: bytes, pattern: str, *, name: str, invert: bool = False) -> tuple[list[bytes], bool]:
    """grep -E [-v] PATTERN on DATA (a file, or "(standard input)" as `name`): the lines it prints, each ending in a
    newline, and whether any line was selected (its exit status 0). A binary file prints no line (one holding a NUL
    byte) or none with an encoding error in a UTF-8 locale; grep then says so on stderr, as GNU grep does."""
    binary = b"\0" in data
    utf8 = _multibyte()
    printed, selected, hidden = [], False, False
    for line in data.split(b"\n")[: -1 if data.endswith(b"\n") or not data else None]:
        if matches(pattern, line.replace(b"\0", b"")) == invert:
            continue
        selected = True
        if binary or (utf8 and not _valid_utf8(line)):
            hidden = True
        else:
            printed.append(line + b"\n")
    if hidden:
        err(f"grep: {name}: binary file matches")
    return printed, selected


def matches_any(pattern: str, data: bytes) -> bool:
    """grep -qE PATTERN: some line of DATA matches."""
    return any(matches(pattern, line) for line in data.split(b"\n"))


def _valid_utf8(line: bytes) -> bool:
    try:
        line.decode("utf-8")
    except UnicodeDecodeError:
        return False
    return True


def show(lines: list[bytes], prefix: str, *, strip_spaces: bool = False) -> None:
    """... | sed 's/^ */PREFIX/' (`strip_spaces`) or sed 's/^/PREFIX/': the lines on stdout after PREFIX."""
    write(b"".join(_bytes(prefix) + (line.lstrip(b" ") if strip_spaces else line) for line in lines))


def tail(path: str, count: int) -> bytes:
    """tail -n COUNT PATH"""
    return b"".join(_lines(read_bytes(path))[-count:])


def sed_lines(data: bytes, prefix: str, *, first: int = 1) -> bytes:
    """sed -n 'FIRST,$s/^/PREFIX/p': each line from line FIRST on, after PREFIX."""
    return b"".join(_bytes(prefix) + line for line in _lines(data)[first - 1 :])


def sed_group(pattern: str, line: str) -> str | None:
    """sed -n 's/PATTERN/\\1/p' on one line: group 1 of the basic regex, or None where it does not match."""
    data = _bytes(line)
    if _LIBC.ok and _LIBC.offset is not None:
        found = _LIBC.group(pattern, data, extended=False)
        return None if found is None else _text(found)
    match = re.search(_python_pattern(pattern, False), line, re.DOTALL)
    return None if match is None else match.group(1)


def sed_groups(pattern: str, data: bytes) -> str:
    """$(sed -n 's/PATTERN/\\1/p' <<< DATA): group 1 of every line that matches, one per line."""
    found = [sed_group(pattern, _text(line.removesuffix(b"\n"))) for line in _lines(data)]
    return "\n".join(group for group in found if group is not None).rstrip("\n")


def first_match(pattern: str, data: bytes) -> str:
    """$(grep -oE PATTERN FILE | head -n 1): the first text that matches PATTERN, on the first line that has it."""
    for line in data.split(b"\n"):
        if not matches(pattern, line):
            continue
        if _LIBC.ok and _LIBC.offset is not None:
            return _text(_LIBC.group(pattern, line, extended=True, number=0) or b"")
        return re.search(_python_pattern(pattern, True), _text(line)).group(0)
    return ""


def first_group(pattern: str, data: bytes) -> str:
    """$(sed -n 's/PATTERN/\\1/p' FILE | head -n 1): group 1 on the first line that matches, else empty."""
    for line in _lines(data):
        found = sed_group(pattern, _text(line.removesuffix(b"\n")))
        if found is not None:
            return found.rstrip("\n")
    return ""


def glob_entries(folder: str) -> list[str]:
    """ "$FOLDER"/*: the folder's visible entries in the locale's collation order (the pattern itself if none)."""
    try:
        names = [name for name in os.listdir(folder) if not name.startswith(".")]
    except OSError:
        names = []
    if not names:
        return [f"{folder}/*"]
    return [f"{folder}/{name}" for name in sorted(names, key=_collate)]


def glob_paths(folder: str, pattern: str, leaf: str) -> list[str]:
    """ "FOLDER"/PATTERN/LEAF: the folders matching PATTERN in collation order that hold LEAF; the word itself if none."""
    try:
        names = [name for name in os.listdir(folder) if not name.startswith(".") and name_matches(pattern, name)]
    except OSError:
        names = []
    paths = [f"{folder}/{name}/{leaf}" for name in sorted(names, key=_collate) if os.path.isdir(f"{folder}/{name}")]
    paths = [path for path in paths if os.path.lexists(path)]
    return paths or [f"{folder}/{pattern}/{leaf}"]


def _collate(name: str) -> str:
    try:
        return locale.strxfrm(name)
    except ValueError:  # an undecodable name: its code points
        return name


def _size(path: str) -> str:
    """$(wc -c < PATH)"""
    try:
        return str(os.stat(path).st_size)
    except OSError as error:
        err(f"[menu-ctl] {path}: {error.strerror}")
        return ""


# ---- convert-map ----------------------------------------------------------------------------------------------------


def convert_map(ctx: Context, argv: Sequence[str]) -> int:
    """A PC map mod that places stock models to a validated (and optionally installed) pack. The mod is copied into a
    fresh <build>/convert-map/ID/input (symbolic links refused) and read only by tools/convert_ymap.py under
    `python3 -I`; mods with their own models (custom archetypes) are refused before anything is written."""
    usage = f"""usage: {ctx.command("convert-map")} MOD --id PACK_ID --template TEMPLATE.pmap [--teleport X,Y,Z[,TEXT]]
       [--archetype-index FILE] [--install|--activate]
  MOD: the mod's dlc.rpf, a .ymap, a CodeWalker .ymap.xml, or an unpacked mod folder"""
    mod = pack_id = template = index = ""
    places: list[str] = []
    words = Words(ctx, argv, usage, ("--id", "--template", "--archetype-index", "--teleport"))
    for option, value in words:
        if option == "--id":
            pack_id = value
        elif option == "--template":
            template = value
        elif option == "--archetype-index":
            index = value
        elif option == "--teleport":
            x, y, z, text = read_fields(value, 4)
            if not text and ":" in z:
                z, _, text = z.partition(":")
            for number in (x, y, z):
                if not matches(r"^-?[0-9]+(\.[0-9]+)?$", number):
                    raise Refusal(f"[menu-ctl] --teleport takes X,Y,Z or X,Y,Z,TEXT (numbers), not '{value}'")
            places += ["--place", f"{x},{y},{z}" + (f":{text}" if text else "")]
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not mod or not pack_id:
        raise Refusal(usage)
    if not matches(r"^[a-z0-9]([a-z0-9-]*[a-z0-9])?$", pack_id) or shell_len(pack_id) > 64:
        raise Refusal("[menu-ctl] --id must be lowercase letters, digits and '-' (at most 64), e.g. ymap-garage-v1")
    mod = caller_join(ctx, mod)
    template = caller_join(ctx, template) if template else ""
    build = ctx.build
    if index:
        index = caller_join(ctx, index)
        if not os.path.isfile(index):
            raise Refusal(f"[menu-ctl] no archetype index at {index}")
    else:
        index = f"{build}/archetype-index/{ctx.target}.json"  # where index-archetypes writes it
    if not template or not os.path.isfile(template):
        raise Refusal(
            "[menu-ctl] convert-map needs --template: a one-entity .pmap taken from your own game\n"
            "[menu-ctl]   (the map template tools/make_pmap.py writes every converted map from)"
        )
    if os.path.islink(mod) or (not os.path.isfile(mod) and not os.path.isdir(mod)):
        raise Refusal(f"[menu-ctl] not a mod file or folder (symbolic links are refused): {mod}")
    work, packs = f"{build}/convert-map/{pack_id}", f"{build}/custom-assets"
    source, out, pack = f"{work}/input", f"{work}/maps", f"{packs}/{pack_id}"
    # A pack this command built before (its marker is in the work directory) is rebuilt; any other
    # directory of that name is left alone.
    if os.path.exists(pack) and not os.path.isfile(f"{work}/pack-built"):
        raise Refusal(f"[menu-ctl] {pack} exists and was not made by convert-map: pick another --id or remove it")
    rm_rf(work, pack)
    mkdir_p(source, packs)
    if os.path.isdir(mod):
        copy_into(mod, source)
        if find(source, test=is_link)[:1]:
            raise Refusal("[menu-ctl] the mod folder holds symbolic links; copy the real files into a folder first")
    else:
        if not lower(mod).endswith((".rpf", ".ymap", ".ymap.xml")):
            raise Refusal(f"[menu-ctl] convert-map reads a dlc.rpf, .ymap, .ymap.xml or a mod folder: {mod}")
        copy(mod, f"{source}/{basename(mod)}")
    # Maps (.rpf, .ymap, .ymap.xml), plus a folder's loose .ytyp/.ydr/.yft/.ydd: the mod's own models.
    models = ("*.rpf", "*.ymap", "*.ymap.xml", "*.ytyp", "*.ydr", "*.yft", "*.ydd")
    inputs = sort_collated(find(source, test=files_named(*models)))
    if not any(lower(file).endswith((".rpf", ".ymap", ".ymap.xml")) for file in inputs):
        raise Refusal(f"[menu-ctl] no .rpf, .ymap or .ymap.xml in {mod}")
    # Map and archive names come from the id (unique per pack): gmymap_<id>_N.pmap, gmymap_<id>.rpf.
    prefix = shell_prefix("gmymap_" + pack_id.removeprefix("gtavmenu-").replace("-", "_"), 41).rstrip("_")
    convert = ["--out", out, "--prefix", prefix, "--pack-id", pack_id, "--output-root", packs, "--label", pack_id]
    convert += ["--template", template, "--refuse-custom"]
    if os.path.isfile(index):
        say(f"[menu-ctl] archetype index: {index}")
        convert += ["--archetype-index", index]
    else:
        say(
            f"[menu-ctl] no archetype index ({index}): every entity is kept unchecked; "
            f"check the map in game (build the index: {ctx.ctl('index-archetypes')})"
        )
        convert += ["--keep-unresolved"]
    say(f"[menu-ctl] converting {basename(mod)} into {pack}")
    truncate(f"{work}/pack-built")  # from here on the pack is this command's to replace
    if ctx.run([ctx.python, "-I", f"{ctx.root}/tools/convert_ymap.py", *inputs, *convert, *places]) != 0:
        raise Refusal(f"[menu-ctl] conversion stopped; nothing was installed (the copied mod: {source})", 1)
    if ctx.run([ctx.python, f"{ctx.root}/tools/validate_runtime_pack.py", pack], env=ctx.engine_env()) != 0:
        return 1
    say(f"[menu-ctl] pack {pack_id}: {pack} (report: {out}/report.json)")
    if words.install == "--activate":
        return install_pack(ctx, pack, "--activate")
    if words.install:
        return install_pack(ctx, pack, "")
    say(f"[menu-ctl] install it with: {ctx.ctl('pack-install')} {pack} [--activate]")
    return 0


# ---- convert-replace ------------------------------------------------------------------------------------------------


REPAIR = r"^[a-z-]+(=[a-z0-9_]+(,[a-z0-9_]+)*)?$"
ARCHIVE = r"^[a-z0-9_]{1,59}\.rpf$"
MIPS = r"^(0|[1-9][0-9]{0,4})$"


def convert_replace(ctx: Context, argv: Sequence[str]) -> int:
    """A PC "replace" vehicle mod (a car shipped under a STOCK name: <m>.yft, <m>_hi.yft, <m>.ytd, <m>+hi.ytd, often
    handling.meta) to a stock override pack: convert_vehicle_replace.py checks the override gates on the host (stock
    vehicle member, DLC-overlaid names, HD dictionary, residency advice), converts the files with convert_vehicle.py's
    steps and builds one overlay archive with an `override` row per member plus a vehicle spawn row. Its work files go
    to build/assets/convert-<id> (the converters write only there); --game names a local copy of your game
    (read-only), or --stock-cache a verified cache; reviewed stock members only."""
    usage = f"""usage: {ctx.command("convert-replace")} MOD --id PACK_ID [--model NAME] [--name TEXT] [--archive NAME.rpf]
       [--repair NAME[=BONE,...] ...] [--game DIR] [--max-texture-size N] [--no-hd-textures] [--templates DIR]
       [--stock-cache DIR] [--stock-manifest FILE] [--target TARGET] [--install|--activate]
  MOD: a PC replace mod: its folder (<model>.yft, <model>_hi.yft, <model>.ytd, <model>+hi.ytd, handling.meta),
       a dlc.rpf holding those files, or an .oiv package
  --repair: exporter-quirk repairs in order (texture-stride, duplicate-bones, fragment-quirks, ...), as for
            convert-vehicle"""
    values = ("--id", "--model", "--name", "--archive", "--repair", "--game", "--max-texture-size", "--templates")
    values += ("--stock-cache", "--stock-manifest", "--target")
    mod = pack_id = model = name = archive = game = max_texture = templates = ""
    repairs: list[str] = []
    extra: list[str] = []
    words = Words(ctx, argv, usage, values, ("--no-hd-textures",))
    for option, value in words:
        if option == "--id":
            pack_id = value
        elif option == "--model":
            model = value
        elif option == "--name":
            name = value
        elif option == "--archive":
            archive = value
        elif option == "--repair":
            repairs += ["--repair", value]
        elif option == "--game":
            game = caller_path(ctx, value)
        elif option in ("--stock-cache", "--stock-manifest"):
            extra += [option, caller_path(ctx, value)]
        elif option == "--target":
            extra += ["--target", value]
        elif option == "--max-texture-size":
            max_texture = value
        elif option == "--templates":
            templates = caller_path(ctx, value)
        elif option == "--no-hd-textures":
            extra += ["--no-hd-textures"]
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not mod or not pack_id:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-replace", pack_id)
    cv.templates = templates or cv.templates
    if model and not matches(r"^[a-z0-9_]{1,40}$", model):
        raise Refusal("[menu-ctl] --model takes the stock model name ([a-z0-9_], e.g. police3)")
    if shell_len(name) > 40:
        raise Refusal("[menu-ctl] --name is at most 40 characters")
    if archive and not matches(ARCHIVE, archive):
        raise Refusal("[menu-ctl] --archive takes a lowercase NAME.rpf")
    if max_texture and not matches(r"^[1-9][0-9]{0,4}$", max_texture):
        raise Refusal("[menu-ctl] --max-texture-size takes a number")
    for value in repairs:
        if value != "--repair" and not matches(REPAIR, value):
            raise Refusal(
                "[menu-ctl] --repair takes NAME or NAME=BONE,... (e.g. texture-stride, pose-precision=hbgrip_l)"
            )
    if game and not os.path.isdir(game):
        raise Refusal(f"[menu-ctl] --game names no folder: {game}")
    tool = cv.tool("convert_vehicle_replace", "convert-replace")
    py = cv.python_for("convert-replace")
    cv.template("corpus/tornado6.pft", "", "convert-replace")
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf .oiv .zip", "convert-replace")
    # The converters' own work directory (build/assets/convert-ID): rebuilt only when this command made it.
    work = f"{cv.build}/assets/convert-{cv.id}"
    if os.path.exists(work) and not os.path.isfile(f"{cv.work}/pack-built"):
        raise Refusal(f"[menu-ctl] {work} exists and was not made by convert-replace: pick another --id or remove it")
    cv.start()
    rm_rf(work)
    copied = cv.copy(mod)
    for option, value in (("--model", model), ("--name", name), ("--archive", archive), ("--game", game)):
        extra += [option, value] if value else []
    extra += ["--max-texture-size", max_texture] if max_texture else []
    say(f"[menu-ctl] converting the replace mod {basename(mod)} (about a minute)")
    log = f"{cv.work}/convert.log"
    cv.run(
        log,
        [
            *py,
            tool,
            "--source",
            copied,
            "--id",
            cv.id,
            "--templates",
            cv.templates,
            "--output-root",
            cv.packs,
            *repairs,
            *extra,
        ],
    )
    lines, _ = grep(read_bytes(log), r"^(replace |     (note|residency|handling): )", name=log)
    show(lines, "[menu-ctl]   ", strip_spaces=True)
    say(f"[menu-ctl] report: {work}/replace-report.json")
    return cv.finish("convert-replace", words.install)


# ---- convert-override -----------------------------------------------------------------------------------------------


def convert_override(ctx: Context, argv: Sequence[str]) -> int:
    """A PC "replace" mod of any stock asset the override lane takes (textures .ytd, drawables and props .ydr incl.
    _hi, weapons w_*.ydr, ped components .ydd with their .ytd, vehicles .yft) or loose files (--member STOCK=FILE, PC
    or converted PS5 resources) to a stock override pack: convert_override.py finds each file's stock owner (--game:
    the local game copy, read-only; DLC-overlaid names), checks the override gates on the host (stock name, folder,
    shared parents, 16 rows, residency advice by asset class), converts through the existing converters (a stock
    vehicle's .yft goes to convert-replace's converter) and builds one overlay archive with an `override` row per
    member. Work files: build/assets/convert-<id> (override-report.json)."""
    usage = f"""usage: {ctx.command("convert-override")} [MOD] --id PACK_ID [--only PATTERN ...] [--member STOCK=FILE ...]
       [--folder NAME] [--archive NAME.rpf] [--name TEXT] [--spawn KIND:MODEL=TEXT | --no-spawn]
       [--shader-template STOCK.pdr|FILE ...] [--like STOCK.pdd=OTHER.pdd ...] [--max-texture-size N]
       [--game DIR] [--templates DIR] [--reference-dir DIR] [--repair NAME ...]
       [--no-hd-textures] [--dry-run]
       [--stock-cache DIR] [--stock-manifest FILE] [--target TARGET] [--install|--activate]
  MOD: a PC replace mod: its folder (files under stock names: <name>.ytd/.ydr/.ydd/.yft, _hi and +hi
       variants), a dlc.rpf holding them, or an .oiv package; optional with --member
  --only: keep the stock names matching PATTERN (e.g. 'uppr_*'); --folder: the ped folder (player_one)
  --member STOCK=FILE: a loose file for a stock member (e.g. w_pi_stungun.pdr=donor.pdr)"""
    values = ("--id", "--only", "--member", "--folder", "--archive", "--name", "--spawn", "--shader-template")
    values += ("--like", "--max-texture-size", "--game", "--templates", "--reference-dir", "--repair")
    values += ("--stock-cache", "--stock-manifest", "--target")
    mod = pack_id = dry = templates = reference = ""
    extra: list[str] = []
    words = Words(ctx, argv, usage, values, ("--no-spawn", "--no-hd-textures", "--dry-run"))
    for option, value in words:
        if option == "--id":
            pack_id = value
        elif option == "--only":
            if not matches(r"^[a-z0-9_+*?/.]{1,80}$", value):
                raise Refusal("[menu-ctl] --only takes a stock name or pattern ([a-z0-9_+./] and * ?), e.g. 'uppr_*'")
            extra += ["--only", value]
        elif option == "--member":
            if not matches(r"^([a-z0-9_]+/)?[a-z0-9_+]+\.(ptd|pdr|pft|pdd)=.+$", value):
                raise Refusal("[menu-ctl] --member takes STOCK=FILE (STOCK: [folder/]name.ptd|pdr|pft|pdd)")
            stock, _, file = value.partition("=")
            extra += ["--member", f"{stock}={caller_path(ctx, file)}"]
        elif option == "--folder":
            if not matches(r"^[a-z0-9_]{1,63}$", value):
                raise Refusal("[menu-ctl] --folder takes a ped folder name")
            extra += ["--folder", value]
        elif option == "--archive":
            if not matches(ARCHIVE, value):
                raise Refusal("[menu-ctl] --archive takes a lowercase NAME.rpf")
            extra += ["--archive", value]
        elif option == "--name":
            if shell_len(value) > 40:
                raise Refusal("[menu-ctl] --name is at most 40 characters")
            extra += ["--name", value]
        elif option == "--spawn":
            extra += ["--spawn", value]
        elif option == "--shader-template":
            if os.path.isfile(caller_path(ctx, value)):
                extra += ["--shader-template", caller_path(ctx, value)]
            elif matches(r"^[a-z0-9_]+\.(pdr|ydr)$", value):
                extra += ["--shader-template", value]
            else:
                raise Refusal("[menu-ctl] --shader-template takes a stock drawable name (name.pdr) or a file")
        elif option == "--like":
            if not matches(r"^[a-z0-9_/]+\.pdd=[a-z0-9_/]+\.pdd$", value):
                raise Refusal("[menu-ctl] --like takes STOCK.pdd=OTHER.pdd")
            extra += ["--like", value]
        elif option == "--max-texture-size":
            if not matches(MIPS, value):
                raise Refusal("[menu-ctl] --max-texture-size takes a number (0 keeps every mip)")
            extra += ["--max-texture-size", value]
        elif option in ("--stock-cache", "--stock-manifest"):
            extra += [option, caller_path(ctx, value)]
        elif option == "--target":
            extra += ["--target", value]
        elif option == "--game":
            extra += ["--game", game_folder(ctx, value)]
        elif option == "--templates":
            templates = caller_path(ctx, value)
        elif option == "--reference-dir":
            reference = caller_path(ctx, value)
        elif option == "--repair":
            if not matches(REPAIR, value):
                raise Refusal("[menu-ctl] --repair takes NAME or NAME=BONE,... (vehicle replace mods)")
            extra += ["--repair", value]
        elif option in ("--no-spawn", "--no-hd-textures"):
            extra += [option]
        elif option == "--dry-run":
            dry = "1"
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not pack_id or (not mod and " --member " not in f" {' '.join(extra)} "):
        raise Refusal(usage)
    if dry and words.install:
        raise Refusal("[menu-ctl] --dry-run builds nothing to install")
    cv = Conversion(ctx, "convert-override", pack_id)
    cv.templates = templates or cv.templates
    cv.reference = reference or cv.reference
    if mod:
        mod = caller_path(ctx, mod)
        check_source(mod, ".rpf .oiv .zip", "convert-override")
    tool = cv.tool("convert_override", "convert-override")
    py = cv.python_for("convert-override")
    common = ["--id", cv.id, "--templates", cv.templates, "--reference-dir", cv.reference, "--output-root", cv.packs]
    if dry:
        return ctx.run([*py, tool, *(["--source", mod] if mod else []), *common, *extra, "--dry-run"])
    # The converters' own work directory (build/assets/convert-ID): rebuilt only when this command made it.
    work = f"{cv.build}/assets/convert-{cv.id}"
    if os.path.exists(work) and not os.path.isfile(f"{cv.work}/pack-built"):
        raise Refusal(f"[menu-ctl] {work} exists and was not made by convert-override: pick another --id or remove it")
    cv.start()
    rm_rf(work)
    source = ["--source", cv.copy(mod)] if mod else []
    say(f"[menu-ctl] converting the replace mod {basename(mod) + ' ' if mod else ''}(a minute or two)")
    log = f"{cv.work}/convert.log"
    cv.run(log, [*py, tool, *source, *common, *extra])
    lines, _ = grep(read_bytes(log), r"^(override|replace|vehicle) |^     (note|residency|rows|handling): ", name=log)
    show(lines, "[menu-ctl]   ", strip_spaces=True)
    say(f"[menu-ctl] report: {work}/override-report.json")
    return cv.finish("convert-override", words.install)


# ---- convert-clothing -----------------------------------------------------------------------------------------------


def convert_clothing(ctx: Context, argv: Sequence[str]) -> int:
    """A PC clothing mod to a pack in one command (convert_pc_clothing.py). Story characters (player_zero/one/two):
    the mod's drawable REPLACES the stock drawable N of the slot (an override pack built by convert_override.py; the
    template whose skeleton fits the mod's rig is picked, a mismatch refused). Freemode (mp_m/mp_f_freemode_01): the
    mod's drawables are ADDED after the retail ones (a SHOP_PED_APPAREL pack: patched retail variation file,
    <ped>_<dlc>/ folder, shop meta). Work files: build/assets/convert-<id>[-clothing]."""
    usage = f"""usage: {ctx.command("convert-clothing")} MOD --ped PED --slot SLOT --id PACK_ID [--drawable N|STEM[:ENTRY] ...]
       [--from N|STEM[:ENTRY]] [--texture-letter X[=Y][,...] ...] [--archive NAME.rpf] [--dlc NAME]
       [--max-texture-size N] [--game DIR] [--templates DIR] [--reference-dir DIR] [--dry-run]
       [--stock-cache DIR] [--stock-manifest FILE] [--target TARGET] [--install|--activate]
  MOD: the clothing mod (folder, dlc.rpf or .oiv) with <comp>_<nnn>_<u|r>.ydd and its
       <comp>_diff_<nnn>_<x>_<race>.ytd files (or a whole-ped .ydd named as --drawable STEM:ENTRY)
  --ped: player_zero|player_one|player_two (Michael, Franklin, Trevor: replaces the stock --drawable N)
         or mp_m_freemode_01|mp_f_freemode_01 (adds the mod's --drawable(s) as new Wardrobe styles)
  --slot: face mask hair torso legs hands shoes neck undershirt armor decals tops (or uppr, lowr, jbib, ...)
  --game DIR: your game copy (read-only), or use a verified --stock-cache DIR; reviewed names only"""
    values = ("--id", "--ped", "--slot", "--drawable", "--from", "--texture-letter", "--archive", "--dlc")
    values += ("--max-texture-size", "--game", "--templates", "--reference-dir", "--stock-cache", "--stock-manifest")
    values += ("--target",)
    checked = {
        "--ped": (
            r"^(player_zero|player_one|player_two|mp_m_freemode_01|mp_f_freemode_01)$",
            "--ped takes player_zero, player_one, player_two, mp_m_freemode_01 or mp_f_freemode_01",
        ),
        "--slot": (r"^[a-z]{3,10}$", "--slot takes a Wardrobe slot name (e.g. torso)"),
        "--texture-letter": (r"^[a-z](=[a-z])?(,[a-z](=[a-z])?)*$", "--texture-letter takes letters, e.g. a,b or c=a"),
        "--archive": (ARCHIVE, "--archive takes a lowercase NAME.rpf"),
        "--dlc": (r"^[a-z0-9_]{1,12}$", "--dlc takes [a-z0-9_], at most 12"),
        "--max-texture-size": (MIPS, "--max-texture-size takes a number (0 keeps every mip)"),
    }
    drawable = r"^([0-9]{1,3}|[A-Za-z0-9_+-]{1,63}(:[a-z0-9_]{1,40})?)$"
    mod = pack_id = dry = templates = reference = ""
    extra: list[str] = []
    words = Words(ctx, argv, usage, values, ("--dry-run",))
    for option, value in words:
        if option == "--id":
            pack_id = value
        elif option in checked:
            pattern, refusal = checked[option]
            if not matches(pattern, value):
                raise Refusal(f"[menu-ctl] {refusal}")
            extra += [option, value]
        elif option in ("--drawable", "--from"):
            if not matches(drawable, value):
                raise Refusal(
                    f"[menu-ctl] {option} takes a drawable number or STEM[:ENTRY] (e.g. 14, or mysuit:head_000_r)"
                )
            extra += [option, value]
        elif option in ("--stock-cache", "--stock-manifest"):
            extra += [option, caller_path(ctx, value)]
        elif option == "--target":
            extra += ["--target", value]
        elif option == "--game":
            extra += ["--game", game_folder(ctx, value)]
        elif option == "--templates":
            templates = caller_path(ctx, value)
        elif option == "--reference-dir":
            reference = caller_path(ctx, value)
        elif option == "--dry-run":
            dry = "1"
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    joined = f" {' '.join(extra)} "
    if not pack_id or not mod or " --ped " not in joined or " --slot " not in joined:
        raise Refusal(usage)
    if dry and words.install:
        raise Refusal("[menu-ctl] --dry-run builds nothing to install")
    cv = Conversion(ctx, "convert-clothing", pack_id)
    cv.templates = templates or cv.templates
    cv.reference = reference or cv.reference
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf .oiv .zip", "convert-clothing")
    tool = cv.tool("convert_pc_clothing", "convert-clothing")
    py = cv.python_for("convert-clothing")
    common = ["--id", cv.id, "--templates", cv.templates, "--reference-dir", cv.reference, "--output-root", cv.packs]
    if dry:
        return ctx.run([*py, tool, "--source", mod, *common, *extra, "--dry-run"])
    # The converters' work directories (build/assets/convert-ID and -clothing): rebuilt only when this command made them.
    work = f"{cv.build}/assets/convert-{cv.id}"
    if (os.path.exists(work) or os.path.exists(f"{work}-clothing")) and not os.path.isfile(f"{cv.work}/pack-built"):
        raise Refusal(f"[menu-ctl] {work} exists and was not made by convert-clothing: pick another --id or remove it")
    cv.start()
    rm_rf(work, f"{work}-clothing")
    copied = cv.copy(mod)
    say(f"[menu-ctl] converting the clothing mod {basename(mod)} (a minute or two)")
    log = f"{cv.work}/convert.log"
    cv.run(log, [*py, tool, "--source", copied, *common, *extra])
    pattern = r"^(clothing|override|variations|in game): |^     (note|residency|rows): |^     [a-z]{4}_[0-9]{3}_u <- "
    show(grep(read_bytes(log), pattern, name=log)[0], "[menu-ctl]   ", strip_spaces=True)
    return cv.finish("convert-clothing", words.install)


# ---- convert-wheels -------------------------------------------------------------------------------------------------


WHEEL_TYPES = ("sport", "muscle", "lowrider", "suv", "offroad", "tuner", "bike", "highend", "bennys-original")
WHEEL_TYPES += ("bennys-bespoke", "open-wheel", "street", "track")
POWER_OF_TWO = r"^(4|8|16|32|64|128|256|512|1024|2048|4096|8192)$"


def convert_wheels(ctx: Context, argv: Sequence[str]) -> int:
    """A PC car mod's own wheel models (the <Wheels> items of its carcols) to a wheel pack: tools/convert_pc_wheel.py
    converts each <wheelName>.ydr into <wheelname>.pdr with its textures embedded (the engine finds a wheel's drawable
    by its name and gives it the vehicle-mod texture chain, so a pack .ptd would not reach it), writes the carcols row
    through tools/prepare_carcols.py --ship-wheel and builds the pack. In game: Vehicle -> LS Customs -> Wheel Type
    (apply the wheels' type first) -> Wheels; the real LS Customs shop lists a fixed set of designs and never shows
    pack wheels."""
    usage = f"""usage: {ctx.command("convert-wheels")} MOD --id PACK_ID [--type TYPE] [--only NAME ...] [--label NAME=TEXT ...]
       [--label-prefix PREFIX] [--archive NAME.rpf] [--description TEXT] [--max-texture-size N] [--templates DIR]
       [--list] [--install|--activate]
  MOD: the car mod as downloaded: its .oiv/.zip package, its dlc.rpf, or the mod folder
  --type: put every wheel in this wheel type (sport, muscle, lowrider, suv, offroad, tuner, bike, highend,
          bennys-original, bennys-bespoke, open-wheel, street, track); default: the type the mod gives it
  --only: convert only these wheels (<wheelName>, repeatable); --list prints the mod's wheels and writes nothing
  --label: the shop name of one wheel (default: the mod's own text, else its label key, e.g. Chiron Classique 01)"""
    values = ("--id", "--type", "--only", "--label", "--label-prefix", "--archive", "--description")
    values += ("--max-texture-size", "--templates")
    mod = pack_id = wheel_type = prefix = archive = description = max_size = templates = listing = ""
    only: list[str] = []
    labels: list[str] = []
    words = Words(ctx, argv, usage, values, ("--list",))
    for option, value in words:
        if option == "--id":
            pack_id = value
        elif option == "--type":
            wheel_type = value
        elif option == "--only":
            if not matches(r"^[A-Za-z0-9_]{1,63}$", value):
                raise Refusal("[menu-ctl] --only takes a wheel name (<wheelName>, [A-Za-z0-9_])")
            only += ["--only", value]
        elif option == "--label":
            if not matches(r"^[A-Za-z0-9_]{1,63}=[[:print:]]{1,63}$", value):
                raise Refusal(
                    '[menu-ctl] --label takes NAME=TEXT (a wheel name and its shop name, e.g. wheel_x_01="Mesh Rim")'
                )
            labels += ["--label", value]
        elif option == "--label-prefix":
            prefix = value
        elif option == "--archive":
            archive = value
        elif option == "--description":
            description = value
        elif option == "--max-texture-size":
            max_size = value
        elif option == "--templates":
            templates = caller_path(ctx, value)
        elif option == "--list":
            listing = "1"
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not mod or not (pack_id or listing):
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-wheels", pack_id or "wheel-list")
    cv.templates = templates or cv.templates
    if wheel_type and wheel_type not in WHEEL_TYPES:
        raise Refusal(
            "[menu-ctl] --type takes a wheel type: sport, muscle, lowrider, suv, offroad, tuner, bike, highend, "
            "bennys-original, bennys-bespoke, open-wheel, street, track"
        )
    if prefix and not matches(r"^[A-Za-z0-9_]{1,40}$", prefix):
        raise Refusal("[menu-ctl] --label-prefix takes [A-Za-z0-9_], at most 40 characters (labels PREFIX_WHEEL_<n>)")
    if archive and not matches(ARCHIVE, archive):
        raise Refusal("[menu-ctl] --archive takes a lowercase NAME.rpf")
    if shell_len(description) > 80:
        raise Refusal("[menu-ctl] --description is at most 80 characters")
    if max_size and not matches(POWER_OF_TWO, max_size):
        raise Refusal("[menu-ctl] --max-texture-size takes a power of two (e.g. 1024)")
    if listing and words.install:
        raise Refusal(f"[menu-ctl] --list builds nothing to install; drop {words.install}")
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf .oiv .zip", "convert-wheels")
    tool = cv.tool("convert_pc_wheel", "convert-wheels")
    py = cv.python_for("convert-wheels")
    opts = ["--templates", cv.templates, "--reference-dir", cv.reference]
    opts += ["--max-texture-size", max_size] if max_size else []
    if listing:
        # The listing reads the mod in place (an .oiv is unpacked into a scratch work directory, removed after).
        scratch = mktemp_dir(f"{ctx.environ.get('TMPDIR') or '/tmp'}/gtavmenu-wheel-list.XXXXXXXX")
        code = ctx.run([*py, tool, "pack", "--source", mod, "--work", scratch, "--list", *opts])
        rm_rf(scratch)
        return code
    cv.template("wheels/wheel_loride_01.pdr", "", "convert-wheels")
    cv.template("corpus/vehshare-a.ptd", "", "convert-wheels")
    for option, value in (("--type", wheel_type), ("--label-prefix", prefix), ("--description", description)):
        opts += [option, value] if value else []
    opts += ["--archive", archive or short(f"gmwhl_{cv.slug}", 59) + ".rpf", *only, *labels]
    cv.start()
    copied = cv.copy(mod)
    log = f"{cv.work}/convert.log"
    say(f"[menu-ctl] converting the wheels of {basename(mod)} into {cv.pack} (progress: {log})")
    cv.run(
        log,
        [
            *py,
            tool,
            "pack",
            "--source",
            copied,
            "--id",
            cv.id,
            "--work",
            f"{cv.work}/work",
            "--output-root",
            cv.packs,
            *opts,
        ],
    )
    show(grep(read_bytes(log), r"^(wheel |note: )", name=log)[0], "[menu-ctl]   ")
    say(
        "[menu-ctl] in game after Load: Vehicle -> LS Customs -> Wheel Type (the wheels' type, Cross applies) -> "
        'Wheels: the pack\'s designs are the last ones ("N/M <name>")'
    )
    return cv.finish("convert-wheels", words.install)


# ---- convert-vehicle ------------------------------------------------------------------------------------------------


VEHICLE_USAGE = """usage: {command} MOD --id PACK_ID --model NAME [--name TEXT] [--mod-kit]
       [--make-label KEY=TEXT | --make NAME] [--kit-id N] [--light-id N] [--siren-id N | --drop-sirens]
       [--siren-preset NAME | --siren-spec FILE] [--siren-lamps KEYS] [--drop-wheels] [--max-texture-size N]
       [--part-texture-size N] [--lower-lods auto|copy|empty]
       [--audio NAME [--audio-unchecked]] [--audio-engine NAME] [--driveby NAME ...]
       [--repair NAME[=BONE,...] ...] [--parts-repair NAME[=BONE,...] ...]
       [--archive NAME.rpf] [--parts-archive NAME.rpf] [--templates DIR] [--retail-layouts FILE]
       [--dry-run] [--install|--activate]
  MOD: the add-on's dlc.rpf, its .oiv/.zip package (one dlc.rpf inside), or a folder holding exactly one dlc.rpf
  --model: the add-on's model name (its <model>.yft); --mod-kit also converts its LSC parts (vehiclemods
  and the parts its kits list)
  repairs: default auto (every repair that needs no bones, detected; none = no repair); a refused step names
  the one to add, e.g. seat-mirror=BONES beside auto (--repair seat-mirror=A,B --repair auto); for the
  --mod-kit parts --parts-repair, e.g. inverse-precision=BONES
  sirens: --siren-preset test-white-slow|classic-wigwag|fast-strobe|rotating-beacon or --siren-spec FILE.json
  (one pattern item, id --siren-id or the lowest free); --siren-lamps 20 keys for siren1..20 ('-' unused;
  default from the car's siren bones)
  audio: default the mod's audioNameHash when it names another car, else a base-game sound of the vehicle class
  (BANSHEE for VC_SPORT, ADDER for VC_SUPER, ...); --audio NAME is checked against your game's base car sounds
  (export-templates; --audio-unchecked for a DLC car's); --audio-engine NAME: own sound = that sound with NAME's
  engine
  --make-label: a key starting with GM, at most 11 characters for the game's own name popup (e.g. GMA80_MAKE);
  the converter gives the car a pack-owned name key too (the mod's gameName may be the game's: TURISMOR)
  --part-texture-size N: largest size of the textures LSC parts carry themselves (livery parts: 2048 each), which
  join the car's .ptd; --lower-lods empty: no medium/low/very-low copies of a heavy model (default auto)"""
VEHICLE_VALUES = ("--id", "--model", "--name", "--make-label", "--make", "--kit-id", "--light-id", "--siren-id")
VEHICLE_VALUES += ("--audio", "--driveby", "--repair", "--parts-repair", "--archive", "--parts-archive", "--templates")
VEHICLE_VALUES += ("--retail-layouts", "--siren-preset", "--siren-spec", "--siren-lamps", "--max-texture-size")
VEHICLE_VALUES += ("--audio-engine", "--part-texture-size", "--lower-lods")
VEHICLE_FLAGS = ("--mod-kit", "--drop-sirens", "--drop-wheels", "--dry-run", "--audio-unchecked")


def convert_vehicle(ctx: Context, argv: Sequence[str]) -> int:
    """A PC add-on vehicle (its dlc.rpf) as a pack vehicle (convert_vehicle.py): import, the exporter-quirk repairs
    you name, material reports, the converter's references stage on the frozen constants, LODs, collision octants,
    textures, metas (handling, carcols + mod kit, layouts, vehicles, variations) and the pack. Retail inputs come only
    from the template cache (fetch-templates; the encrypted vehiclelayouts.meta, update.rpf's copy, and the base audio
    data that --audio is checked against, from export-templates); the converter's work files go to
    build/assets/convert-<id> (it writes only there). Kit, light and siren ids default to the lowest ids of the
    reserved ranges that no pack in <build>/custom-assets uses (one per kit and per light item); archive tables are
    plain and keyed on the console. Exporter quirks: --repair auto (and --parts-repair auto) unless repairs are named;
    a refused step ends with one line naming the --repair or --parts-repair to add. --siren-preset/--siren-spec
    replace the mod's sirens by one pattern item (lamps from the skeleton's siren bones unless --siren-lamps); custom
    wheels whose models the mod does not ship are dropped (shipped wheel models refuse unless --drop-wheels)."""
    usage = VEHICLE_USAGE.format(command=ctx.command("convert-vehicle"))
    given = dict.fromkeys(VEHICLE_VALUES + VEHICLE_FLAGS, "")
    mod = ""
    repairs: list[str] = []
    drivebys: list[str] = []
    words = Words(ctx, argv, usage, VEHICLE_VALUES, VEHICLE_FLAGS)
    for option, value in words:
        if option == "--driveby":
            drivebys += ["--driveby", value]
        elif option in ("--repair", "--parts-repair"):
            if not matches(r"^[a-z-]+(=[A-Za-z0-9_]+(,[A-Za-z0-9_]+)*)?$", value):
                raise Refusal(
                    f"[menu-ctl] {option} takes NAME or NAME=BONE,BONE (e.g. seat-mirror=seat_dside_f,seat_pside_f)"
                )
            repairs += [option, value]
        elif option in ("--templates", "--retail-layouts", "--siren-spec"):
            given[option] = caller_path(ctx, value)
        elif option in VEHICLE_FLAGS:
            given[option] = "1"
        elif option:
            given[option] = value
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    pack_id, model, install = given["--id"], given["--model"], words.install
    if not mod or not pack_id or not model:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-vehicle", pack_id)
    cv.templates = given["--templates"] or cv.templates
    if not matches(r"^[a-z0-9_]{1,40}$", model):
        raise Refusal("[menu-ctl] --model takes the add-on's model name in lower case (its <model>.yft, e.g. a80)")
    name = given["--name"] or model
    if not matches(r"^[[:print:]]{1,40}$", name):
        raise Refusal("[menu-ctl] --name is 1-40 printable characters")
    make_label, make = given["--make-label"], given["--make"]
    if make_label and make:
        raise Refusal(
            "[menu-ctl] give --make-label KEY=TEXT (a new make label) or --make NAME (a retail one), not both"
        )
    if make_label and not matches(r"^[A-Za-z0-9_]{1,63}=[[:print:]]{1,63}$", make_label):
        raise Refusal("[menu-ctl] --make-label takes KEY=TEXT, KEY [A-Za-z0-9_] (e.g. GMPRT_MAKE=Grotti)")
    for value in (make, given["--audio"], given["--audio-engine"], *drivebys):
        if value not in ("--driveby", "") and not matches(r"^[A-Za-z0-9_]{1,63}$", value):
            raise Refusal(
                "[menu-ctl] --make, --audio, --audio-engine and --driveby take retail names ([A-Za-z0-9_], e.g. "
                "--audio BANSHEE)"
            )
    for value in (given["--kit-id"], given["--light-id"], given["--siren-id"]):
        if value and not matches(r"^[0-9]{1,5}$", value):
            raise Refusal(
                "[menu-ctl] --kit-id, --light-id and --siren-id take numbers (default: the lowest free reserved id)"
            )
    preset, spec, lamps, drop = (
        given["--siren-preset"],
        given["--siren-spec"],
        given["--siren-lamps"],
        given["--drop-sirens"],
    )
    if given["--siren-id"] and drop:
        raise Refusal("[menu-ctl] give --siren-id N (keep the mod's sirens from id N) or --drop-sirens, not both")
    if preset and spec:
        raise Refusal("[menu-ctl] give --siren-preset NAME or --siren-spec FILE, not both")
    if preset + spec and drop:
        raise Refusal(
            "[menu-ctl] --siren-preset/--siren-spec replace the mod's sirens; --drop-sirens drops them: not both"
        )
    if preset and not matches(r"^[a-z0-9-]{1,40}$", preset):
        raise Refusal(
            "[menu-ctl] --siren-preset takes a preset name (e.g. fast-strobe; tools/prepare_carcols.py "
            "--list-siren-presets)"
        )
    if spec and not os.path.isfile(spec):
        raise Refusal(f"[menu-ctl] --siren-spec names no file: {spec}")
    if lamps:
        if not preset + spec:
            raise Refusal("[menu-ctl] --siren-lamps goes with --siren-preset or --siren-spec")
        if not matches(r"^[A-Za-z0-9-]{20}$", lamps):
            raise Refusal(
                "[menu-ctl] --siren-lamps takes 20 group keys for siren1..siren20, '-' unused (e.g. "
                "LLRR------------LRLR)"
            )
    for value in (given["--max-texture-size"], given["--part-texture-size"]):
        if value and not matches(POWER_OF_TWO, value):
            raise Refusal("[menu-ctl] --max-texture-size and --part-texture-size take a power of two (e.g. 1024)")
    if given["--lower-lods"] and not matches(r"^(auto|copy|empty)$", given["--lower-lods"]):
        raise Refusal("[menu-ctl] --lower-lods takes auto (default), copy or empty")
    dry = given["--dry-run"]
    if dry and install:
        raise Refusal(f"[menu-ctl] --dry-run builds nothing to install; drop {install}")
    archive = given["--archive"] or short(f"gmveh_{cv.slug}", 59) + ".rpf"
    parts_archive = given["--parts-archive"] or short(f"gmvehp_{cv.slug}", 59) + ".rpf"
    for value in (archive, parts_archive):
        if not matches(ARCHIVE, value):
            raise Refusal("[menu-ctl] --archive and --parts-archive take a lowercase NAME.rpf")
    if archive == parts_archive:
        raise Refusal("[menu-ctl] --archive and --parts-archive must differ")
    layouts = given["--retail-layouts"]
    if layouts and not os.path.isfile(layouts):
        raise Refusal(f"[menu-ctl] --retail-layouts names no file: {layouts}")
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf .oiv .zip", "convert-vehicle")
    rpf = mod
    if os.path.isdir(mod):
        hits = sort_c(find(mod, test=files_named("dlc.rpf")))
        if len(hits) != 1:
            lines = [f"[menu-ctl]   {hit}" for hit in hits]
            raise Refusal(
                "\n".join([f"[menu-ctl] the folder must hold exactly one add-on dlc.rpf; it has {len(hits)}: give the "
                           "dlc.rpf itself", *lines])
            )  # fmt: skip
        rpf = hits[0]
    tool = cv.tool("convert_vehicle", "convert-vehicle")
    py = cv.python_for("convert-vehicle")
    cv.template("corpus/tornado6.pft", "", "convert-vehicle")
    # The converter's own work directory (fixtures, reports, partial resources): rebuilt with the pack it belongs to.
    assets_work = f"{cv.build}/assets/convert-{cv.id}"
    if os.path.exists(assets_work) and not os.path.isfile(f"{cv.work}/pack-built") and not dry:
        raise Refusal(
            f"[menu-ctl] {assets_work} exists and was not made by convert-vehicle: pick another --id or remove it"
        )
    opts = ["--model", model, "--id", cv.id, "--name", name, "--templates", cv.templates, "--output-root", cv.packs]
    opts += ["--ids-from", cv.packs, "--archive", archive, "--parts-archive", parts_archive, *repairs, *drivebys]
    opts += ["--mod-kit"] if given["--mod-kit"] else []
    for option in ("--make-label", "--make", "--kit-id", "--light-id", "--siren-id"):
        opts += [option, given[option]] if given[option] else []
    opts += ["--drop-sirens"] if drop else []
    opts += ["--audio", given["--audio"]] if given["--audio"] else []
    opts += ["--audio-unchecked"] if given["--audio-unchecked"] else []
    for option in ("--audio-engine", "--retail-layouts", "--siren-preset", "--siren-spec", "--siren-lamps"):
        opts += [option, given[option]] if given[option] else []
    for option in ("--max-texture-size", "--part-texture-size", "--lower-lods"):
        opts += [option, given[option]] if given[option] else []
    opts += ["--drop-wheels"] if given["--drop-wheels"] else []
    if dry:
        say(f"[menu-ctl] dry run: the converter's steps for {basename(rpf)} (nothing is written)")
        return ctx.run([*py, tool, "--source", rpf, "--dry-run", *opts])
    cv.start()
    rm_rf(assets_work)
    copied = cv.copy(rpf)
    log = f"{cv.work}/convert.log"
    say(f"[menu-ctl] converting {basename(rpf)} ({model}) into {cv.pack}; this takes a few minutes (progress: {log})")
    cv.run(log, [*py, tool, "--source", copied, *opts])
    pattern = (
        r"^     (ids|metas|vehicles\.meta|sirens|wheels|audio|parts|textures|liveries):|^note: --make-label|^done:"
    )
    lines, _ = grep(read_bytes(log), pattern, name=log)
    show(lines, "[menu-ctl]   ", strip_spaces=True)
    say(f"[menu-ctl] in game after Load: Vehicle Browser -> Custom -> {name} (or {ctx.ctl('spawn-model')} {model})")
    return cv.finish("convert-vehicle", install)


# ---- convert-bounds -------------------------------------------------------------------------------------------------


# Include flags of retail world collision; every converted bounds row so far uses them (--include keep: the mod's).
INCLUDE_DEFAULT = "0x07f3bec0"


def convert_bounds(ctx: Context, argv: Sequence[str]) -> int:
    """PC static collision (.ybn) to bounds rows (.pbn). tools/convert_pc_bounds.py re-packs each file the retail way
    (one row per file, or --merge: one row for all), class tags from the cached retail bounds templates; the boxes
    stay where the mod put them unless --translate moves them. A mod's dlc.rpf is read by tools/extract_mod_files.py."""
    usage = f"""usage: {ctx.command("convert-bounds")} MOD... --id PACK_ID [--only NAME ...] [--merge] [--translate DX,DY,DZ]
       [--include MASK|keep] [--name NAME=MEMBER ...] [--archive NAME.rpf] [--teleport X,Y,Z[,TEXT]]
       [--templates DIR] [--install|--activate]
  MOD: a PC collision file (.ybn), the mod's dlc.rpf or a mod folder (their .ybn files)"""
    values = ("--id", "--only", "--translate", "--include", "--name", "--archive", "--teleport", "--templates")
    pack_id = merge = translate = archive = templates = ""
    include = INCLUDE_DEFAULT
    mods: list[str] = []
    only: list[str] = []
    names: list[str] = []
    teleports: list[str] = []
    words = Words(ctx, argv, usage, values, ("--merge",))
    for option, value in words:
        if option == "--templates":
            templates = caller_path(ctx, value)
        elif option == "--id":
            pack_id = value
        elif option == "--only":
            only.append(value)
        elif option == "--translate":
            translate = value
        elif option == "--include":
            include = value
        elif option == "--name":
            names.append(value)
        elif option == "--archive":
            archive = value
        elif option == "--teleport":
            teleports.append(value)
        elif option == "--merge":
            merge = "1"
        else:
            mods.append(value)
    if not mods or not pack_id:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-bounds", pack_id)
    cv.templates = templates or cv.templates
    for value in teleports:
        cv.place(value)
    moves: list[str] = []
    if translate:
        moves = read_array(translate)
        if len(moves) != 3 or not all(matches(r"^-?[0-9]+(\.[0-9]+)?$", move) for move in moves):
            raise Refusal(f"[menu-ctl] --translate takes DX,DY,DZ in metres, not '{translate}'")
    if not matches(r"^(keep|0x[0-9a-fA-F]{1,8})$", include):
        raise Refusal(f"[menu-ctl] --include takes a hex mask (default {INCLUDE_DEFAULT}) or keep, not '{include}'")
    prefix = short(f"gmcol_{cv.slug}", 24)
    archive = archive or f"{prefix}.rpf"
    if not matches(ARCHIVE, archive):
        raise Refusal(f"[menu-ctl] --archive must be a lowercase NAME.rpf ([a-z0-9_]), not '{archive}'")
    rename: dict[str, str] = {}
    for value in names:
        if not matches(r"^[^=]+=[a-z0-9_]{1,59}(\.pbn)?$", value) or merge:
            raise Refusal(
                "[menu-ctl] --name takes NAME=MEMBER (a .ybn base name, a [a-z0-9_] member name; not with --merge)"
            )
        stem = lower(value.partition("=")[0]).removesuffix(".ybn")
        if not stem:
            raise bad_subscript(ctx, 'rename["${mod%.ybn}"]')
        rename[stem] = value.partition("=")[2]
    tool = cv.tool("convert_pc_bounds", "convert-bounds")
    for mod in mods:
        check_source(caller_path(ctx, mod), ".ybn .rpf", "convert-bounds")
    templates_rows = cv.bound_templates("convert-bounds")

    cv.start()
    files: list[str] = []
    extracted = 0
    for mod in mods:
        copied = cv.copy(caller_path(ctx, mod))
        if os.path.isdir(copied):
            hits = sort_c(find(copied, test=files_named("*.ybn")))
        elif lower(copied).endswith(".rpf"):
            extracted += 1
            out = f"{cv.work}/ybn/{extracted}"
            extract = [ctx.python, "-I", f"{ctx.root}/tools/extract_mod_files.py", copied, "--suffix", ".ybn"]
            cv.run(f"{cv.work}/extract-{extracted}.log", [*extract, "--out", out])
            hits = sort_c(find(out, test=files_named("*.ybn", casefold=False)))
        else:
            hits = [copied]
        files += hits
    by_stem: dict[str, str] = {}
    order: list[str] = []
    for file in files:
        stem = lower(basename(file)).removesuffix(".ybn")
        if not stem:
            raise bad_subscript(ctx, "by_stem")
        if stem in by_stem:
            raise Refusal(f"[menu-ctl] two .ybn files are named {stem}")
        by_stem[stem] = file
        order.append(stem)
    if only:
        order = []
        for name in only:
            stem = lower(name).removesuffix(".ybn")
            if not stem:
                raise bad_subscript(ctx, "by_stem")
            if stem not in by_stem:
                raise Refusal(
                    f"[menu-ctl] --only {stem}: no such .ybn in the mod (it has: {' '.join(bash_keys(list(by_stem)))})"
                )
            order.append(stem)
    if not order:
        raise Refusal("[menu-ctl] no .ybn collision file in the mod")
    for stem in bash_keys(list(rename)):
        if f" {stem} " not in f" {' '.join(order)} ":
            raise Refusal(f"[menu-ctl] --name {stem}: not one of the converted files")
    if not merge and len(order) > 8:
        raise Refusal(
            f"[menu-ctl] the mod has {len(order)} collision files and a pack holds at most 8 bounds rows: pick up to 8 "
            f"with --only NAME, or --merge them into one row ({' '.join(order)})"
        )
    conv = ["--translate", *moves] if moves else []
    conv += [] if include == "keep" else ["--include", include]
    mkdir_p(f"{cv.work}/bounds")
    rows: list[str] = []
    bounds = [ctx.python, "-I", tool]
    if merge:
        member = prefix
        out = f"{cv.work}/bounds/{member}"
        merged = [by_stem[stem] for stem in order]
        cv.run(f"{out}.log", [*bounds, "merge", *merged, "--output", f"{out}.pbn", "--report", f"{out}.json",
                              *templates_rows, *conv])  # fmt: skip
        rows += ["--member", f"{member}.pbn={out}.pbn", "--bounds", f"{member}.pbn"]
        say(f"[menu-ctl] {member}.pbn <- {len(merged)} merged file(s): {_size(f'{out}.pbn')} bytes")
    else:
        taken: set[str] = set()
        for stem in order:
            member = rename.get(stem) or short(f"{prefix}_{per_char(stem, '[^a-z0-9_]', '_')}", 59)
            member = member.removesuffix(".pbn")
            if member in taken:
                raise Refusal(f"[menu-ctl] two rows would be named {member}: use --name")
            taken.add(member)
            out = f"{cv.work}/bounds/{member}"
            cv.run(f"{out}.log", [*bounds, "convert", by_stem[stem], "--output", f"{out}.pbn", "--report",
                                  f"{out}.json", *templates_rows, *conv])  # fmt: skip
            rows += ["--member", f"{member}.pbn={out}.pbn", "--bounds", f"{member}.pbn"]
            box = first_group(r"^composite .* box=\(([^)]*)-([^)]*)\).*", read_bytes(f"{out}.log"))
            say(f"[menu-ctl] {member}.pbn <- {stem}.ybn: {_size(f'{out}.pbn')} bytes" + (f", box {box}" if box else ""))
    build = [ctx.python, f"{ctx.root}/tools/build_runtime_pack.py", "--id", cv.id, "--archive", archive]
    cv.run(f"{cv.work}/build.log", [*build, "--output-root", cv.packs, *rows, *cv.places])
    if not cv.places:
        say("[menu-ctl] no --teleport: collision is invisible; add a teleport row above a box listed here to find it")
    return cv.finish("convert-bounds", words.install)


# ---- convert-mapmod -------------------------------------------------------------------------------------------------


def convert_mapmod(ctx: Context, argv: Sequence[str]) -> int:
    """A whole PC map mod (its dlc.rpf or folder: .ymap + .ytyp + own .ydr/.ytd + .ybn + MLO interiors) to one or
    more packs within the pack caps. tools/convert_map_mod.py inventories the copied mod, plans the packs (world: the
    placements, the own models they place and the exterior collision rows; interior: the MLOs, their own models and
    shell collision; collision: the rows past a pack's 8) and runs convert-map/-model/-bounds/-mlo's converters on the
    copy, as those commands do. --dry-run prints the plan and the cap use and writes nothing; --write-plan FILE saves
    the plan, --plan FILE converts an edited one. Every pack it builds is listed in <work>/packs-built (rebuilt on the
    next run with this id); the packs are validated against each other and installed together."""
    usage = f"""usage: {ctx.command("convert-mapmod")} MOD --id PACK_ID [--dry-run] [--write-plan FILE] [--plan FILE] [--name TEXT]
       [--translate DX,DY,DZ] [--bounds rows|merge] [--drawn-collision embedded|all] [--no-interiors]
       [--max-entities N] [--max-texture-size N] [--teleport X,Y,Z[,TEXT] ...] [--map-teleport MAP=X,Y,Z[,TEXT] ...]
       [--archetype-index FILE] [--templates DIR] [--reference-dir DIR] [--install|--activate]
       [--archetypes-from MOD|PACK_DIR [--archetypes-id ID]]
  MOD: the mod's dlc.rpf, or its folder (its one dlc.rpf, or loose .ymap/.ytyp/.ydr/.ytd/.ybn files)
  --archetypes-from: another mod whose props the maps place (e.g. Map Builder's dlc.rpf): the placed models become
       one more pack (--archetypes-id, default ID with -props); or a pack directory built before (its archetypes)"""
    values = ("--id", "--name", "--archetype-index", "--templates", "--reference-dir", "--plan", "--write-plan")
    values += ("--translate", "--bounds", "--drawn-collision", "--max-entities", "--max-texture-size", "--teleport")
    values += ("--map-teleport", "--archetypes-from", "--archetypes-id")
    mod = pack_id = dry = index = templates = reference = name = source = ""
    passed: list[str] = []
    words = Words(ctx, argv, usage, values, ("--dry-run", "--no-interiors"))
    for option, value in words:
        if option == "--id":
            pack_id = value
        elif option == "--name":
            name = value
        elif option == "--archetypes-from":
            source = caller_path(ctx, value)
        elif option == "--archetype-index":
            index = caller_path(ctx, value)
        elif option == "--templates":
            templates = caller_path(ctx, value)
        elif option == "--reference-dir":
            reference = caller_path(ctx, value)
        elif option in ("--plan", "--write-plan"):
            passed += [option, caller_path(ctx, value)]
        elif option == "--dry-run":
            dry = "1"
        elif option == "--no-interiors":
            passed += [option]
        elif option:
            passed += [option, value]
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not mod or not pack_id:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-mapmod", pack_id)
    cv.templates = templates or cv.templates
    cv.reference = reference or cv.reference
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf", "convert-mapmod")
    # --archetypes-from: a pack directory is read in place; a props mod (untrusted) is copied like the mod.
    props = bool(source) and not os.path.isfile(f"{source}/resources/pack.cfg")
    from_args = ["--archetypes-from", source] if source and not props else []
    if props:
        check_source(source, ".rpf", "convert-mapmod")
    if not name:
        name = basename(mod)
        if lower(name) == "dlc.rpf":
            name = basename(dirname(mod))
        name = name[:-4] if lower(name[-4:]) == ".rpf" else name
    tools = ["--templates", cv.templates, "--reference-dir", cv.reference]
    index = index or f"{cv.build}/archetype-index/{ctx.target}.json"  # where index-archetypes writes it
    if os.path.isfile(index):
        tools += ["--archetype-index", index]
    else:
        say(
            f"[menu-ctl] no archetype index ({index}): stock entities are kept unchecked and interiors are left out "
            f"(build the index: {ctx.ctl('index-archetypes')})"
        )
    # The converters (tools/; numpy for the model ones) are optional: without one the plan leaves out the parts that
    # need it and says so.
    if cv.tool_or_none("convert_pc_bounds"):
        tools += ["--bounds-tool", cv.tool_or_none("convert_pc_bounds")]
    try:
        py = cv.python_for("convert-mapmod")
    except Refusal:
        py = None
    if py is not None:
        if py[0] == "env":
            tools += ["--model-pythonpath", py[1].removeprefix("PYTHONPATH=")]
        for name_, option in (("convert_pc_map_models", "--models-tool"), ("drawable_collision", "--collision-tool")):
            if cv.tool_or_none(name_):
                tools += [option, cv.tool_or_none(name_)]
    owned = read_lines(f"{cv.work}/packs-built") if os.path.isfile(f"{cv.work}/packs-built") else []
    convert = [ctx.python, "-I", f"{ctx.root}/tools/convert_map_mod.py"]
    common = ["--id", cv.id, "--packs-root", cv.packs, "--name", name, *tools, *passed]
    if dry:
        # The mod is read from a throw-away copy; nothing is kept (folders this made are removed again).
        made = [folder for folder in (f"{cv.build}/convert-mapmod", cv.build) if not os.path.isdir(folder)]
        mkdir_p(f"{cv.build}/convert-mapmod")
        scratch = mktemp_dir(f"{cv.build}/convert-mapmod/.dry-run-XXXXXX")
        try:
            copied = cv.copy(mod, scratch)
            from_args = archetypes_copy(cv, source, scratch) or from_args
            status = ctx.run([*convert, copied, "--work", scratch, "--dry-run", *common, *from_args])
        except Refusal as refusal:
            if refusal.message is not None:
                err(refusal.message)
            status = refusal.status
        rm_rf(scratch)
        for folder in made:
            with contextlib.suppress(OSError):
                os.rmdir(folder)
        return status
    cv.start()
    copied = cv.copy(mod)
    from_args = archetypes_copy(cv, source, cv.input) or from_args
    say(f"[menu-ctl] converting {basename(mod)} (models can take minutes; logs in {cv.work})")
    run = [*convert, copied, "--work", cv.work, *common, *from_args, *(f"--owned={pack}" for pack in owned)]
    if ctx.run(run) != 0:
        raise Refusal(f"[menu-ctl] conversion stopped; nothing was installed (logs and the copied mod: {cv.work})", 1)
    try:
        ids = read_lines(f"{cv.work}/packs.txt")
    except OSError as error:
        raise Refusal(f"{ctx.menu_ctl or ctx.prog}: {cv.work}/packs.txt: {error.strerror}", 1) from None
    host = ctx.host or "<console-ip>"
    for number, pack in enumerate(ids):
        path = f"{cv.packs}/{pack}"
        if words.install:
            flag = "" if words.install == "--install" else "--activate" if number == 0 else "--activate-add"
            if install_pack(ctx, path, flag) != 0:
                return 1
        elif number == 0:
            say(
                f"[menu-ctl] upload them as the selected set: PS5_HOST={host} {ctx.ctl('pack-install')} {path} --activate"
            )
        else:
            say(
                f"[menu-ctl]                                   PS5_HOST={host} {ctx.ctl('pack-install')} {path} "
                "--activate-add"
            )
    return 0


def archetypes_copy(cv: Conversion, source: str, into: str) -> list[str]:
    """mapmod_copy_from: a props mod given to --archetypes-from is copied (like the mod) into INTO/archetypes-from;
    the arguments that name the copy. A pack directory (or none): nothing."""
    if not source or os.path.isfile(f"{source}/resources/pack.cfg"):
        return []
    mkdir_p(f"{into}/archetypes-from")
    return ["--archetypes-from", cv.copy(source, f"{into}/archetypes-from")]


# ---- convert-weapon -------------------------------------------------------------------------------------------------


WEAPON_USAGE = """usage: {command} MOD --id PACK_ID --weapon WEAPON_NEW --like WEAPON_DONOR
       [--weapons-meta F --animations-meta F --archetypes-meta F] [--source-model NAME] [--model NAME]
       [--slot SLOT_NAME] [--label KEY] [--orders NAV1,NAV2,BEST] [--text TEXT] [--tint none|RRGGBB]
       [--template F.pdr] [--shader-template F.pdr ...] [--archive NAME.rpf] [--meta-prefix NAME]
       [--attachments [--components-meta F]] [--max-texture-size N] [--templates DIR] [--reference-dir DIR]
       [--no-tints] [--install|--activate]
  MOD: the weapon model's .ydr (its .ytd next to it), or a folder holding them (a PC replace mod's files; w_at_*
       attachment models are not the weapon; a mod that ships only <model>_hi.ydr converts that as the model)
  --attachments: also convert the folder's magazine and attachment models named like the donor's retail
          component models (<model>_mag1, w_at_scope_medium, w_at_ar_supp, ...; onto weapons/<name>.pdr from
          fetch-templates) as pack components on the new weapon: the magazine becomes its default clip, the others
          Custom Packs toggle rows. --components-meta: the decrypted retail weaponcomponents.meta
          (default: <templates>/retail-metas/weaponcomponents.meta)
  --meta-prefix: data file names NAME_weapons.meta etc. (default: the model name, so packs coexist)
  tints: the model's opaque body materials take the retail tint shader (weapon_normal_spec_detail_palette) with a
          tint palette, so Weapon Tint recolours it like a retail gun; its diffuse textures are brightened (the
          palette's Normal row darkens them back). A model without such a material (or a template family without
          the shader) prints one 'tints: none' line. --no-tints keeps the mod's own shaders (no tints).
  --like: the donor; it decides the weapon class (pistol, smg, mg, rifle, shotgun, sniper, heavy, melee,
          throwable): fire type, ammo, stats, animations, attachment points, the wheel icon and, without
          --orders, the slot order (right after the donor's). Refused with the reason: unarmed, gadgets,
          vehicle weapons, particle sprayers, a default component on a bone the model lacks.
  the model: converted onto the retail drawable of its own name (weapons/<model>.pdr), else onto the
             donor's model (the mod's skeleton must equal it)
  the metas: decrypted retail weapons.meta, weaponanimations.meta, weaponarchetypes.meta from your game
             (default: <templates>/retail-metas/<name>)"""
WEAPON_VALUES = ("--id", "--weapon", "--like", "--weapons-meta", "--animations-meta", "--archetypes-meta")
WEAPON_VALUES += ("--source-model", "--model", "--slot", "--label", "--orders", "--text", "--tint", "--template")
WEAPON_VALUES += ("--shader-template", "--archive", "--meta-prefix", "--max-texture-size", "--templates")
WEAPON_VALUES += ("--reference-dir", "--components-meta")
WEAPON_PATHS = ("--weapons-meta", "--animations-meta", "--archetypes-meta", "--template", "--templates")
WEAPON_PATHS += ("--reference-dir", "--components-meta")


def convert_weapon(ctx: Context, argv: Sequence[str]) -> int:
    """A PC weapon model (.ydr + .ytd) as a NEW pack weapon: the model converted onto the retail drawable of the
    weapon it replaces on PC (tools/convert_pc_drawable.py), then cloned as a new model + weapon
    (make_weapon_model_pack.py: the donor weapon's stats, animations and archetype row from the metas you give, a new
    slot and label). The pack builder adds the default weapon-wheel icon row (the donor slot's retail icon)."""
    usage = WEAPON_USAGE.format(command=ctx.command("convert-weapon"))
    given = dict.fromkeys(WEAPON_VALUES, "") | {"--tint": "none", "--max-texture-size": "1024"}
    mod = attachments = ""
    tints = "auto"
    shaders: list[str] = []
    words = Words(ctx, argv, usage, WEAPON_VALUES, ("--attachments", "--no-tints"))
    for option, value in words:
        if option in WEAPON_PATHS:
            given[option] = caller_path(ctx, value)
        elif option == "--source-model":
            given[option] = lower(value)
        elif option == "--shader-template":
            shaders += ["--shader-template", caller_path(ctx, value)]
        elif option == "--attachments":
            attachments = "1"
        elif option == "--no-tints":
            tints = "none"
        elif option:
            given[option] = value
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    weapon, like = given["--weapon"], given["--like"]
    if not mod or not given["--id"] or not weapon or not like:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-weapon", given["--id"])
    cv.templates = given["--templates"] or cv.templates
    cv.reference = given["--reference-dir"] or cv.reference
    if not matches(r"^WEAPON_[A-Z0-9_]{1,40}$", weapon) or not matches(r"^WEAPON_[A-Z0-9_]{1,40}$", like):
        raise Refusal("[menu-ctl] --weapon and --like take WEAPON_* names (upper case), e.g. --weapon WEAPON_GMGLOCK")
    name = weapon.removeprefix("WEAPON_")
    model = given["--model"] or short(f"w_{lower(name)}", 40)
    slot = given["--slot"] or short(f"SLOT_{name}", 63)
    label = given["--label"] or short(f"WT_{name}", 63)
    text = given["--text"] or name
    archive = given["--archive"] or short(f"gmwpn_{cv.slug}", 59) + ".rpf"
    if not matches(ARCHIVE, archive):
        raise Refusal("[menu-ctl] --archive takes a lowercase NAME.rpf")
    prefix = given["--meta-prefix"] or model
    if not matches(r"^[a-z0-9_]{1,40}$", prefix):
        raise Refusal("[menu-ctl] --meta-prefix takes a lowercase NAME")
    max_texture = given["--max-texture-size"]
    if not matches(r"^[1-9][0-9]{0,4}$", max_texture):
        raise Refusal("[menu-ctl] --max-texture-size takes a number")
    if shell_len(text) > 40:
        raise Refusal("[menu-ctl] --text is at most 40 characters")
    drawable_tool = cv.tool("convert_pc_drawable", "convert-weapon")
    # the weapon model with the tint shader + palette (attachments keep their shaders)
    model_tool = cv.tool("weapon_tint_drawable", "convert-weapon") if tints == "auto" else drawable_tool
    pack_tool = cv.tool("make_weapon_model_pack", "convert-weapon")
    wmeta = cv.verified_template(
        "retail-metas/weapons.meta", "--weapons-meta", "convert-weapon", given["--weapons-meta"]
    )
    ameta = cv.verified_template(
        "retail-metas/weaponanimations.meta", "--animations-meta", "convert-weapon", given["--animations-meta"]
    )
    rmeta = cv.verified_template(
        "retail-metas/weaponarchetypes.meta", "--archetypes-meta", "convert-weapon", given["--archetypes-meta"]
    )
    cmeta = given["--components-meta"]
    classify_extra: list[str] = []
    if attachments:
        cmeta = cv.verified_template("retail-metas/weaponcomponents.meta", "--components-meta", "convert-weapon", cmeta)
        classify_extra = ["--components", cmeta]
    classify = [ctx.python, "-I", pack_tool, "--classify", "--weapons", wmeta, "--source", like, *classify_extra]
    code, donor_line = ctx.capture(classify, merge=True)
    if code != 0:
        raise Refusal(f"[menu-ctl] convert-weapon: --like {donor_line.removeprefix('error: ')}")
    donor_model = sed_groups(r".* model=\([a-z0-9_]*\) .*", _bytes(donor_line + "\n"))
    say(f"[menu-ctl] donor: {donor_line}")
    cv.python_for("convert-weapon")
    mod = caller_path(ctx, mod)
    check_source(mod, ".ydr", "convert-weapon")
    source = given["--source-model"]
    ydr = ""
    if os.path.isdir(mod):
        if source:
            ydr = first(find(mod, test=files_named(f"{source}.ydr"), maxdepth=1))
        else:
            hits = find(mod, test=files_except("*.ydr", "*_hi.ydr", "*_mag*.ydr", "w_at_*"), maxdepth=1)
            if not hits:
                # Some replace mods ship only the HD model (<model>_hi.ydr, the Tactical MP5K): it becomes the model.
                hits = find(mod, test=files_except("*_hi.ydr", "w_at_*"), maxdepth=1)
                if len(hits) == 1:
                    say(f"[menu-ctl] the folder has no base model, only {basename(hits[0])}: converting it as the "
                        "weapon's model")  # fmt: skip
            if len(hits) == 1:
                ydr = hits[0]
            if len(hits) > 1:
                raise Refusal("[menu-ctl] the folder holds several weapon models: name one with --source-model NAME")
        if not ydr:
            raise Refusal(f"[menu-ctl] no weapon model (.ydr{' named ' + source if source else ''}) in {mod}")
    else:
        ydr = mod
    if os.path.islink(ydr):
        raise Refusal(f"[menu-ctl] symbolic links are refused: {ydr}")
    source = lower(basename(ydr[: ydr.rindex(".")] if "." in ydr else ydr)).removesuffix("_hi")
    if not matches(r"^[a-z0-9_]{1,40}$", source):
        raise Refusal(f"[menu-ctl] unusable model name {source}")
    ytd = first(find(dirname(ydr), test=files_named(f"{source}.ytd"), maxdepth=1))
    if not ytd or os.path.islink(ytd):
        raise Refusal(f"[menu-ctl] no {source}.ytd next to {basename(ydr)}")
    # --attachments: the folder's models named like the donor's component models, each with its .ytd and a cached
    # retail template of its name.
    parts: list[str] = []
    if attachments:
        wanted = sed_groups(r".* component-models=\([a-z0-9_,]*\).*", _bytes(donor_line + "\n"))
        if os.path.isdir(mod):
            for part in sort_c(find(mod, test=files_except("*.ydr", "*_hi.ydr"), maxdepth=1)):
                stem = lower(basename(part[: part.rindex(".")]))
                if f",{stem}," not in f",{wanted},":
                    continue
                if os.path.islink(part) or not find(mod, test=files_named(f"{stem}.ytd"), maxdepth=1):
                    say(f"[menu-ctl] attachment {stem}: no {stem}.ytd next to it (or a symbolic link): left out")
                elif not os.path.isfile(f"{cv.templates}/weapons/{stem}.pdr"):
                    say(
                        f"[menu-ctl] attachment {stem}: no retail template weapons/{stem}.pdr (run "
                        f"{ctx.ctl('fetch-templates')}): left out"
                    )
                else:
                    parts.append(part)
        if not parts:
            say(
                f"[menu-ctl] --attachments: the mod has no model named like a component of {like} ({wanted}); "
                "converting the weapon alone"
            )
    template = given["--template"]
    weapons = f"{cv.templates}/weapons"
    if (
        not template
        and not os.path.isfile(f"{weapons}/{source}.pdr")
        and donor_model
        and os.path.isfile(f"{weapons}/{donor_model}.pdr")
    ):
        say(
            f"[menu-ctl] no retail drawable named {source}: converting onto the donor's model {donor_model} (the "
            "mod's skeleton must equal that model's)"
        )
        template = f"{weapons}/{donor_model}.pdr"
    try:
        template = cv.template(f"weapons/{source}.pdr", "--template", "convert-weapon", template)
    except Refusal as refusal:
        if not template:
            listed = find(weapons, test=lambda entry, _info: _cache_listing(entry), maxdepth=1, quiet=True)
            cache = "".join(f"{basename(path)} " for path in listed if path != weapons)
            refusal.message += f"\n[menu-ctl] (or the donor's model weapons/{donor_model}.pdr; the cache has: {cache})"
        raise

    cv.start()
    model_in = cv.copy(ydr)
    ytd_in = cv.copy(ytd)
    out = f"{cv.work}/model"
    mkdir_p(out)
    say(f"[menu-ctl] converting {basename(ydr)} onto the retail {basename(template.removesuffix('.pdr'))} drawable")
    weapon_drawable(cv, model_tool, model_in, ytd_in, template, f"{out}/{source}", f"{cv.work}/drawable.log",
                    max_texture, shaders)  # fmt: skip
    extra = ["--orders", given["--orders"] or "auto"]
    if parts:
        mkdir_p(f"{cv.work}/components")
        extra += ["--components", cmeta]
        for part in parts:
            stem = lower(basename(part[: part.rindex(".")]))
            part_in = cv.copy(part)
            part_ytd = cv.copy(first(find(dirname(part), test=files_named(f"{stem}.ytd"), maxdepth=1)))
            say(f"[menu-ctl] converting attachment {stem}.ydr onto the retail {stem} drawable")
            weapon_drawable(cv, drawable_tool, part_in, part_ytd, f"{weapons}/{stem}.pdr",
                            f"{cv.work}/components/{stem}", f"{cv.work}/drawable-{stem}.log", max_texture, [])  # fmt: skip
            extra += ["--attachment", f"{cv.work}/components/{stem}.pdr"]
    log = f"{cv.work}/weapon.log"
    cv.run(log, [
        ctx.python, "-I", pack_tool, "--pdr", f"{out}/{source}.pdr", "--ptd", f"{out}/{source}.ptd", "--weapons", wmeta,
        "--animations", ameta, "--archetypes", rmeta, "--source-model", source, "--source", like, "--model", model,
        "--weapon", weapon, "--slot", slot, "--label", label, *extra, "--tint", given["--tint"], "--tint-palette",
        tints, "--text", text, "--archive", archive, "--meta-prefix", prefix, "--out", f"{cv.work}/src", "--build",
        cv.id, "--output-root", cv.packs,
    ])  # fmt: skip
    kept, _ = grep(read_bytes(log), "^\\+ ", name=log, invert=True)
    lines, _ = grep(b"".join(kept), r"^(class=|component |note:|wrote|recoloured|tints: )", name="(standard input)")
    show(lines, "[menu-ctl]   ")
    say(
        f"[menu-ctl] in game after Load: Weapon Browser -> Custom -> {text} (or {ctx.ctl('give-weapon')} {lower(weapon)})"
    )
    return cv.finish("convert-weapon", words.install)


def _cache_listing(name: str) -> bool:
    """find's -name '*.pdr' ! -name '*_hi.pdr' ! -name '*_mag*'"""
    return name_matches("*.pdr", name) and not name_matches("*_hi.pdr", name) and not name_matches("*_mag*", name)


def weapon_drawable(
    cv: Conversion,
    tool: str,
    ydr: str,
    ytd: str,
    template: str,
    stem: str,
    log: str,
    max_texture: str,
    shaders: list[str],
) -> None:
    """convert_weapon_drawable: STEM.pdr/.ptd. Shader schemas: the given --shader-template rows, else the template's
    own family (<model>_hi, _mag1). When the family lacks a shader the mod uses, or its members disagree on a schema
    (w_pi_pistol and w_mg_minigun carry an older palette shader than their _hi), the retry takes every cached magazine
    drawable instead (normal_spec and spec, one schema each). When those lack a shader too (a mod on `default`, a
    scope lens exported as vehicle glass), the last retry takes each shader from the first cached weapon drawable that
    has it (family, magazines, then the rest in byte order) and retargets the known PC-only ones
    (vehicle_vehglass -> weapon_normal_spec_alpha)."""
    ctx = cv.ctx
    name = basename(template.removesuffix(".pdr"))
    shaders, fallback, everything = list(shaders), [], []
    if not shaders:
        cached = sort_c(
            find(f"{cv.templates}/weapons", test=files_named("*.pdr", casefold=False), maxdepth=1, quiet=True)
        )
        for file in cached:
            if file == template:
                continue
            base = basename(file)
            if base.startswith(f"{name}_") and base.endswith(".pdr") and len(base) >= len(name) + 5:
                shaders += ["--shader-template", file]
            if re.fullmatch(r".*_mag[0-9].*\.pdr", base, re.DOTALL):
                fallback += ["--shader-template", file]
        if fallback:
            everything = [*shaders, *fallback]
            for file in cached:
                if file != template and f" {file} " not in f" {' '.join(everything)} ":
                    everything += ["--shader-template", file]
    drawable = [*cv.py, tool, "--source", ydr, "--template", template]
    outputs = [
        "--output",
        f"{stem}.pdr",
        "--ytd",
        ytd,
        "--ptd-output",
        f"{stem}.ptd",
        "--max-texture-size",
        max_texture,
    ]
    outputs += ["--templates", cv.templates, "--reference-dir", cv.reference]
    missing = r"no retail template carries shader[^;]*|native shader schema differs"
    stopped = f"[menu-ctl] conversion stopped ({basename(log)}); nothing was installed (the copied mod: {cv.input})"

    def attempt(rows: list[str]) -> bool:
        with open(log, "wb") as out:
            return ctx.run([*drawable, *rows, *outputs], stdout=out, stderr=subprocess.STDOUT) == 0

    if not attempt(shaders):
        if not fallback or not matches_any(missing, read_bytes(log)):
            write(tail(log, 20), sys.stderr)
            raise Refusal(stopped, 1)
        say(
            f"[menu-ctl] the {name} family cannot give the mod's shader schemas ({first_match(missing, read_bytes(log))}): "
            "taking them from the cached magazine drawables"
        )
        if not attempt(fallback):
            if not matches_any(missing, read_bytes(log)):
                write(tail(log, 20), sys.stderr)
                raise Refusal(stopped, 1)
            say(
                f"[menu-ctl] the magazines cannot either ({first_match(missing, read_bytes(log))}): taking each shader "
                "from the first cached weapon drawable that has it"
            )
            try:
                cv.run(log, [*drawable, *everything, "--first-carrier", "--shader-substitute", "auto", *outputs])
            except Refusal as refusal:
                refusal.message += (
                    "\n[menu-ctl] give a retail drawable that uses the mod's shader with --shader-template FILE"
                )
                raise
    # (the tint plan and its palette stand-in: make_weapon_model_pack.py reports the tints)
    lines, selected = grep(read_bytes(log), r"^tint: |lacks gm_weapon_tint_pal", name=log, invert=True)
    show(lines, "[menu-ctl]   ")
    if not selected:  # the function's last pipeline was its status: nothing kept is a failure (exit 1)
        raise Refusal(None, 1)


# ---- convert-model --------------------------------------------------------------------------------------------------


MODEL_USAGE = """usage: {command} MOD --id PACK_ID [--archetype NAME ...] [--typ-name NAME] [--archive NAME.rpf]
       [--maps [--template T.pmap] [--archetype-index FILE] [--map-prefix NAME] [--max-entities N]
               [--max-retail-typs N]]
       [--rename-txd OLD=NEW ...] [--no-lights] [--max-texture-size N] [--teleport X,Y,Z[,TEXT]]
       [--drawable-template F.pdr] [--shader-template F.pdr ...] [--typ-template F.ptyp]
       [--templates DIR] [--reference-dir DIR] [--install|--activate]
  MOD: the mod's dlc.rpf, or an unpacked mod folder (its .ytyp, .ydr and .ytd files)"""
MODEL_VALUES = ("--id", "--archetype", "--typ-name", "--archive", "--template", "--archetype-index", "--map-prefix")
MODEL_VALUES += ("--max-entities", "--max-retail-typs", "--rename-txd", "--max-texture-size", "--teleport")
MODEL_VALUES += ("--drawable-template", "--shader-template", "--typ-template", "--templates", "--reference-dir")
MODEL_PATHS = ("--template", "--archetype-index", "--drawable-template", "--typ-template", "--templates")
MODEL_PATHS += ("--reference-dir",)
MAP_INPUTS = ("*.ymap", "*.ymap.xml", "*.ytyp", "*.ydr", "*.yft", "*.ydd")


def convert_model(ctx: Context, argv: Sequence[str]) -> int:
    """A PC mod's own models (props, or a map mod's buildings) to a pack typ + .pdr + .ptd members.
    tools/convert_pc_map_models.py converts each archetype's .ydr onto a retail building drawable's root words (shader
    schemas from the cached retail shader carriers), its textures into one .ptd per texture dictionary and the mod's
    .ytyp definitions into one pack typ; the models get no collision (convert-bounds converts the mod's .ybn). Without
    --maps each model is a Custom Packs spawn row (object); with --maps the mod's placements come along
    (tools/convert_ymap.py, as convert-map, with these models as pack archetypes)."""
    usage = MODEL_USAGE.format(command=ctx.command("convert-model"))
    given = dict.fromkeys(MODEL_VALUES, "") | {"--max-entities": "300", "--max-retail-typs": "15"}
    given["--max-texture-size"] = "1024"
    mod = maps = lights = ""
    archetypes: list[str] = []
    renames: list[str] = []
    shaders: list[str] = []
    teleports: list[str] = []
    words = Words(ctx, argv, usage, MODEL_VALUES, ("--maps", "--no-lights"))
    for option, value in words:
        if option == "--archetype":
            archetypes.append(lower(value))
        elif option == "--rename-txd":
            renames += ["--rename-txd", value]
        elif option == "--teleport":
            teleports.append(value)
        elif option == "--shader-template":
            shaders += ["--shader-template", caller_path(ctx, value)]
        elif option in MODEL_PATHS:
            given[option] = caller_path(ctx, value)
        elif option == "--maps":
            maps = "1"
        elif option == "--no-lights":
            lights = "--no-lights"
        elif option:
            given[option] = value
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not mod or not given["--id"]:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-model", given["--id"])
    cv.templates = given["--templates"] or cv.templates
    cv.reference = given["--reference-dir"] or cv.reference
    for value in teleports:
        cv.place(value)
    max_entities, max_typs, max_texture = (
        given[o] for o in ("--max-entities", "--max-retail-typs", "--max-texture-size")
    )
    for value in (max_entities, max_typs, max_texture):
        if not matches(r"^[1-9][0-9]{0,4}$", value):
            raise Refusal(f"[menu-ctl] expected a positive number, not '{value}'")
    if int(max_typs) > 15:
        raise Refusal("[menu-ctl] --max-retail-typs is at most 15 (the pack typ takes one of 16 rows)")
    typ = given["--typ-name"] or short(f"gm_{cv.slug}", 40)
    archive = given["--archive"] or short(f"gmmdl_{cv.slug}", 59) + ".rpf"
    # Map names: <prefix>_N.pmap (unique per pack, as convert-map).
    prefix = given["--map-prefix"] or short(f"gmymap_{cv.slug}", 41)
    if not (matches(r"^[a-z0-9_]{1,59}$", typ) and matches(ARCHIVE, archive) and matches(r"^[a-z0-9_]{1,41}$", prefix)):
        raise Refusal(
            "[menu-ctl] --typ-name, --map-prefix and --archive take lowercase [a-z0-9_] names (NAME, NAME.rpf)"
        )
    for value in archetypes:
        if not matches(r"^[a-z0-9_]{1,63}$", value):
            raise Refusal(f"[menu-ctl] --archetype takes a model name ([a-z0-9_]), not '{value}'")
    index = given["--archetype-index"]
    if index and not os.path.isfile(index):
        raise Refusal(f"[menu-ctl] no archetype index at {index}")
    index = index or f"{cv.build}/archetype-index/{ctx.target}.json"  # where index-archetypes writes it; optional
    models_tool = cv.tool("convert_pc_map_models", "convert-model")
    py = cv.python_for("convert-model")
    pmap = given["--template"]
    if maps:
        pmap = cv.template("map-templates/hei_dt1_02_impexpemproxy_c.pmap", "--template", "convert-model", pmap)
    root_pdr = cv.template(
        "shader-carriers/ch3_03_ss_cb.pdr", "--drawable-template", "convert-model", given["--drawable-template"]
    )
    typ_template = cv.template(
        "typ-templates/v_int_22.ptyp", "--typ-template", "convert-model", given["--typ-template"]
    )
    if not shaders:
        shaders = cv.carriers("convert-model", "shader-carriers", "shader-carriers-interior")
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf", "convert-model")

    cv.start()
    copied = cv.copy(mod)
    models = f"{cv.work}/models"
    # Map inputs for convert_ymap: the archive, or a folder's maps and model files (as convert-map).
    if os.path.isdir(copied):
        inputs = sort_c(find(copied, test=files_named(*MAP_INPUTS)))
        has_maps = bool(find(copied, test=files_named("*.ymap", "*.ymap.xml")))
    else:
        inputs, has_maps = [copied], True
    if maps and not has_maps:
        raise Refusal("[menu-ctl] --maps: the mod folder has no .ymap or .ymap.xml")
    classify = ["--archetype-index", index] if os.path.isfile(index) else []
    ymap = [ctx.python, "-I", f"{ctx.root}/tools/convert_ymap.py"]
    if archetypes:
        select = [row for value in archetypes for row in ("--archetype", value)]
    elif has_maps:
        # The mod's own models its maps place: tools/convert_ymap.py classes them "custom".
        cv.run(
            f"{cv.work}/classify.log", [*ymap, *inputs, *classify, "--out", f"{cv.work}/classify", "--prefix", prefix]
        )
        select = ["--report", f"{cv.work}/classify/report.json"]
    else:
        select = []
        for file in sort_c(find(copied, test=files_named("*.ydr"))):
            select += ["--archetype", lower(basename(file)).removesuffix(".ydr")]
        if not select:
            raise Refusal("[menu-ctl] no .ydr model in the mod folder")
    say(f"[menu-ctl] converting the models of {basename(mod)} (this can take minutes)")
    log = f"{cv.work}/models.log"
    convert = [*py, models_tool, copied, *select, "--template", root_pdr, *shaders, "--typ-template", typ_template]
    convert += ["--typ-name", typ, "--reference-dir", cv.reference, "--templates", cv.templates, "--max-texture-size"]
    convert += [max_texture, *renames, *([lights] if lights else []), "--out", models]
    try:
        cv.run(log, convert)
    except Refusal as refusal:
        if matches_any("no archetype to convert", read_bytes(log)):
            refusal.message += (
                "\n[menu-ctl] the mod's maps place none of its own models: name them with --archetype NAME"
            )
        raise
    show_lines(log, r"^(refused|note):|archetypes converted")
    if maps:
        mapargs = [
            "--pack-archetypes",
            f"{models}/pack-archetypes.json",
            "--template",
            pmap,
            "--out",
            f"{cv.work}/maps",
        ]
        mapargs += ["--prefix", prefix, "--max-entities", max_entities, "--max-retail-typs", max_typs, "--pack-id"]
        mapargs += [cv.id, "--archive", archive, "--output-root", cv.packs]
        if os.path.isfile(index):
            mapargs = ["--archetype-index", index, *mapargs]
        else:
            say(
                f"[menu-ctl] no archetype index ({index}): every stock entity is kept unchecked; check the map in game "
                f"(build the index: {ctx.ctl('index-archetypes')})"
            )
            mapargs += ["--keep-unresolved"]
        if not cv.places:
            mapargs += ["--label", short(cv.id, 40)]
        mapargs += [row for place in cv.places if place != "--place" for row in ("--place", place)]
        cv.run(f"{cv.work}/maps.log", [*ymap, *inputs, *mapargs])
        if not show_lines(f"{cv.work}/maps.log", r"entities converted|archetypes|typ rows"):
            return 1  # as above
    else:
        rows = model_rows(f"{models}/pack-archetypes.json", models, spawns=True)
        if not rows:
            raise Refusal("[menu-ctl] no converted model to pack", 1)
        build = [ctx.python, f"{ctx.root}/tools/build_runtime_pack.py", "--id", cv.id, "--archive", archive]
        cv.run(f"{cv.work}/build.log", [*build, "--output-root", cv.packs, *rows, *cv.places])
        say("[menu-ctl] the models have no collision; spawn them from Custom Packs (Spawn) after Load")
    return cv.finish("convert-model", words.install)


def show_lines(log: str, pattern: str) -> bool:
    """grep -E PATTERN LOG | sed 's/^/[menu-ctl]   /'; whether any line was selected. A log with no such line
    shows nothing and the command goes on (the shell version stopped there with status 1, a bug)."""
    lines, selected = grep(read_bytes(log), pattern, name=log)
    show(lines, "[menu-ctl]   ")
    return selected


def model_rows(path: str, models: str, *, spawns: bool) -> list[str]:
    """The build_runtime_pack.py rows of the converted models (menu-ctl.sh read them with a `python3 -I -c` step):
    a --member per pack member, the --typ, and with `spawns` an object spawn row for the first 24 names. A file it
    cannot read is reported as Python reports it, and gives no rows."""
    try:
        with open(path, encoding="utf-8") as source:
            table = json.load(source)
        out = [
            row
            for member, file in sorted(table["members"].items())
            for row in ("--member", f"{member}={models}/{file}")
        ]
        out += ["--typ", table["typ"] + ".ptyp"]
        if spawns:
            names = sorted(table["names"].values())
            for name in names[:24]:
                out += ["--spawn", f"object:{name}={name[:40]}"]
            if len(names) > 24:
                err(f"[menu-ctl] {len(names) - 24} models have no spawn row (24 per pack)")
        return out
    except Exception as error:  # the step it replaces ended on its traceback the same way
        err("".join(traceback.format_exception_only(error)).rstrip("\n"))
        return []


# ---- convert-mlo ----------------------------------------------------------------------------------------------------


MLO_VALUES = ("--id", "--mlo", "--typ-name", "--archetype-index", "--max-retail-typs", "--rename-txd", "--archive")
MLO_VALUES += ("--teleport", "--map-teleport", "--templates", "--reference-dir")


def convert_mlo(ctx: Context, argv: Sequence[str]) -> int:
    """A PC map mod's own interiors (MLO archetype + its placement) to a pack typ + interior maps. The converter
    (convert_pc_mlo.py: tools/make_mlo_ptyp.py and tools/make_addon_mlo_pmap.py on the mod's .ytyp and .ymap) keeps
    rooms, portals and the stock props the archetype index knows; --models also converts the interior's own models
    (convert-model's converter), --bounds the MLO's own collision (<mlo>.ybn, convert-bounds' converter)."""
    usage = f"""usage: {ctx.command("convert-mlo")} MOD --id PACK_ID --mlo NAME[=MAP] ... [--typ-name NAME] [--archetype-index FILE]
       [--max-retail-typs N] [--models] [--bounds] [--no-entities] [--rename-txd OLD=NEW ...]
       [--archive NAME.rpf] [--teleport X,Y,Z[,TEXT]] [--map-teleport MAP=X,Y,Z[,TEXT] ...]
       [--templates DIR] [--reference-dir DIR] [--install|--activate]
  MOD: the mod's dlc.rpf (its .ytyp defines the MLO, its .ymap places it)"""
    given = dict.fromkeys(MLO_VALUES, "")
    mod = models_on = bounds_on = no_entities = ""
    mlos: list[str] = []
    renames: list[str] = []
    teleports: list[str] = []
    map_teleports: list[str] = []
    words = Words(ctx, argv, usage, MLO_VALUES, ("--models", "--bounds", "--no-entities"))
    for option, value in words:
        if option == "--mlo":
            mlos.append(lower(value))
        elif option == "--rename-txd":
            renames += ["--rename-txd", value]
        elif option == "--teleport":
            teleports.append(value)
        elif option == "--map-teleport":
            map_teleports.append(value)
        elif option in ("--archetype-index", "--templates", "--reference-dir"):
            given[option] = caller_path(ctx, value)
        elif option == "--models":
            models_on = "1"
        elif option == "--bounds":
            bounds_on = "1"
        elif option == "--no-entities":
            no_entities = "--no-entities"
        elif option:
            given[option] = value
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    if not mod or not given["--id"] or not mlos:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-mlo", given["--id"])
    cv.templates = given["--templates"] or cv.templates
    cv.reference = given["--reference-dir"] or cv.reference
    for value in teleports:
        cv.place(value)
    typ = given["--typ-name"] or short(f"gm_{cv.slug}", 40)
    archive = given["--archive"] or short(f"gmmlo_{cv.slug}", 59) + ".rpf"
    if not matches(r"^[a-z0-9_]{1,58}$", typ) or not matches(ARCHIVE, archive):
        raise Refusal("[menu-ctl] --typ-name and --archive take lowercase [a-z0-9_] names (NAME, NAME.rpf)")
    mlo_args: list[str] = []
    mlo_names: list[str] = []
    map_names: list[str] = []
    for value in mlos:
        name, equals, mapped = value.partition("=")
        mapped = (mapped if equals else short(f"gmmlo_{name}", 59)).removesuffix(".pmap")
        if not matches(r"^[a-z0-9_]{1,59}$", name) or not matches(r"^[a-z0-9_]{1,59}$", mapped):
            raise Refusal(f"[menu-ctl] --mlo takes the MLO archetype NAME[=MAP] ([a-z0-9_]), not '{value}'")
        mlo_args += ["--mlo", f"{name}={mapped}"]
        mlo_names.append(name)
        map_names.append(mapped)
    map_places: list[str] = []
    for value in map_teleports:
        mapped = value.partition("=")[0].removesuffix(".pmap")
        x, y, z, text = read_fields(value.partition("=")[2] if "=" in value else value, 4)
        if f" {mapped} " not in f" {' '.join(map_names)} " or not matches(
            r"^-?[0-9]+,-?[0-9]+,-?[0-9]+$", f"{x},{y},{z}"
        ):
            raise Refusal(
                f"[menu-ctl] --map-teleport takes MAP=X,Y,Z[,TEXT] (one of the --mlo maps, whole metres), not '{value}'"
            )
        map_places += ["--map-place", f"{mapped}.pmap={x},{y},{z}:{text or mapped}"]
    max_typs = given["--max-retail-typs"]
    if max_typs:
        if not matches(r"^[0-9]{1,2}$", max_typs) or int(max_typs) > 15:
            raise Refusal(f"[menu-ctl] --max-retail-typs takes 0..15, not '{max_typs}'")
    else:
        max_typs = "14" if models_on else "15"  # the models typ takes a row too
    mlo_tool = cv.tool("convert_pc_mlo", "convert-mlo")
    models_tool = bounds_tool = ""
    if models_on:
        models_tool = cv.tool("convert_pc_map_models", "convert-mlo")
        cv.python_for("convert-mlo")
    bound_rows: list[str] = []
    if bounds_on:
        bounds_tool = cv.tool("convert_pc_bounds", "convert-mlo")
        bound_rows = cv.bound_templates("convert-mlo")
    index = given["--archetype-index"] or f"{cv.build}/archetype-index/{ctx.target}.json"
    if not os.path.isfile(index):
        raise Refusal(
            "[menu-ctl] convert-mlo needs an archetype index of your game's archetypes: --archetype-index FILE "
            f"(default {cv.build}/archetype-index/{ctx.target}.json, which {ctx.ctl('index-archetypes')} writes)"
        )
    typ_template = cv.template("typ-templates/v_int_22.ptyp", "", "convert-mlo")
    milo = cv.template("map-templates/ch3_03_interior_v_gun2_milo_.pmap", "", "convert-mlo")
    root_pdr = ""
    carriers: list[str] = []
    if models_on:
        root_pdr = cv.template("shader-carriers/ch3_03_ss_cb.pdr", "", "convert-mlo")
        carriers = cv.carriers("convert-mlo", "shader-carriers", "shader-carriers-interior")
    mod = caller_path(ctx, mod)
    check_source(mod, ".rpf", "convert-mlo")
    if os.path.isdir(mod):
        raise Refusal(f"[menu-ctl] convert-mlo reads the mod's dlc.rpf, not a folder: {mod}")

    cv.start()
    copied = cv.copy(mod)
    base = [ctx.python, "-I", mlo_tool, copied, "--archetype-index", index, "--typ-template", typ_template]
    base += ["--milo-template", milo, "--typ-name", typ, *mlo_args, "--max-retail-typs", max_typs]
    base += [no_entities] if no_entities else []
    extra: list[str] = []
    mloargs: list[str] = []
    if models_on:
        # Pass 1 lists the own archetypes the MLOs place; the model step converts exactly those.
        cv.run(f"{cv.work}/plan.log", [*base, "--out", f"{cv.work}/plan"])
        select = [
            row for name in _json_rows(f"{cv.work}/plan/report.json", "ownToConvert") for row in ("--archetype", name)
        ]
        if not select:
            say("[menu-ctl] --models: the interiors place none of the mod's own models")
        else:
            say(f"[menu-ctl] converting the interiors' {len(select) // 2} own models (this can take minutes)")
            models = f"{cv.work}/models"
            cv.run(f"{cv.work}/models.log", [
                *cv.py, models_tool, copied, *select, "--template", root_pdr, *carriers, "--typ-template", typ_template,
                "--typ-name", f"{typ}m", "--reference-dir", cv.reference, "--templates", cv.templates,
                "--max-texture-size", "1024", *renames, "--out", models,
            ])  # fmt: skip
            show_lines(f"{cv.work}/models.log", r"^(refused|note):|archetypes converted")
            mloargs = ["--pack-archetypes", f"{models}/pack-archetypes.json"]
            extra = model_rows(f"{models}/pack-archetypes.json", models, spawns=False)
    cv.run(f"{cv.work}/mlo.log", [*base, *mloargs, "--out", f"{cv.work}/mlo"])
    show(_lines(read_bytes(f"{cv.work}/mlo.log")), "[menu-ctl]   ")
    rows = _json_rows(f"{cv.work}/mlo/build_runtime_pack.args.json", None)
    bounds: list[str] = []
    if bounds_on:
        # The interior bounds binder pairs the MLO with a bounds row named like the MLO archetype: <mlo>.pbn,
        # MLO-local coordinates and room ids as the mod has them.
        only = [row for name in mlo_names for row in ("--only", name)]
        extract = [ctx.python, "-I", f"{ctx.root}/tools/extract_mod_files.py", copied, "--suffix", ".ybn", *only]
        cv.run(f"{cv.work}/extract.log", [*extract, "--out", f"{cv.work}/ybn"])
        mkdir_p(f"{cv.work}/bounds")
        for name in mlo_names:
            out = f"{cv.work}/bounds/{name}"
            cv.run(f"{out}.log", [
                ctx.python, "-I", bounds_tool, "convert", f"{cv.work}/ybn/{name}.ybn", "--include", INCLUDE_DEFAULT,
                "--output", f"{out}.pbn", "--report", f"{out}.json", *bound_rows,
            ])  # fmt: skip
            bounds += ["--member", f"{name}.pbn={out}.pbn", "--bounds", f"{name}.pbn"]
            say(f"[menu-ctl] {name}.pbn <- {name}.ybn: {_size(f'{out}.pbn')} bytes")
    build = [ctx.python, f"{ctx.root}/tools/build_runtime_pack.py", *extra, *rows, "--id", cv.id, "--archive", archive]
    cv.run(f"{cv.work}/build.log", [*build, "--output-root", cv.packs, *bounds, *map_places, *cv.places])
    if not map_places:
        try:
            with open(f"{cv.work}/mlo/report.json", encoding="utf-8") as source:
                for mlo in json.load(source)["mlos"]:
                    instance = mlo["instance"]
                    say(
                        f"[menu-ctl] {mlo['map']}.pmap places {mlo['mlo']} at {instance.get('position')}: add "
                        f"--map-teleport {mlo['map']}=X,Y,Z,TEXT on its floor (an INTERIOR row)"
                    )
        except Exception as error:  # the step it replaces ended on its traceback the same way
            err("".join(traceback.format_exception_only(error)).rstrip("\n"))
    return cv.finish("convert-mlo", words.install)


def _json_rows(path: str, key: str | None) -> list[str]:
    """The words of a converter's JSON report (its list, or the list under KEY), as menu-ctl.sh's `python3 -I -c`
    step read them; a report it cannot read is reported as Python reports it, and gives no words."""
    try:
        with open(path, encoding="utf-8") as source:
            words = json.load(source)
        words = words if key is None else words[key]
        "".join(words)  # the step joined them: anything but text fails as it did
        return list(words)
    except Exception as error:  # the step it replaces ended on its traceback the same way
        err("".join(traceback.format_exception_only(error)).rstrip("\n"))
        return []


# ---- convert-ped ----------------------------------------------------------------------------------------------------


PED_USAGE = """usage: {command} MOD --id PACK_ID --ped NAME --init-data FILE [--like NAME] [--entry NAME]
       [--drawable KEY=FILE[:ENTRY] ...] [--variations mod|retail] [--skip-unsupported] [--placeholders]
       [--strict-variations] [--label TEXT] [--archive NAME.rpf] [--head-only-pmt] [--max-texture-size N]
       [--prop-transform KEY=RX,RY,RZ,DX,DY,DZ|KEY=auto|KEY=none ...] [--keep-prop-colours]
       [--templates DIR] [--reference-dir DIR] [--install|--activate]
  MOD: the ped's .ydd (its .ytd, .ymt and .yft next to it, props in <stem>_p.ydd/.ytd), or a folder holding one
       ped's files
  --init-data: a CPedModelInfo__InitDataList XML holding the donor ped (e.g. from your game's peds.meta)
  --entry: convert only this drawable of the .ydd (default: every one)
  --drawable KEY=FILE[:ENTRY]: KEY (e.g. accs_001_u, p_eyes_000) from another PC .ydd entry (or .ydr)
  --variations retail: the retail template ped's variation layout (s_m_y_cop_01: 3 heads, 2 uppers, ...,
       5 props) with its drawables, textures and props wherever no PC part replaces them
  --prop-transform: place prop KEY in its anchor bone's frame (degrees about X, Y, Z, then metres); a map
       object .ydr as a hat stands on top of the head by default (auto)"""
PED_VALUES = ("--id", "--ped", "--init-data", "--like", "--entry", "--label", "--archive", "--max-texture-size")
PED_VALUES += ("--templates", "--reference-dir", "--drawable", "--variations", "--prop-transform")
PED_FLAGS = ("--head-only-pmt", "--skip-unsupported", "--placeholders", "--strict-variations", "--keep-prop-colours")


def convert_ped(ctx: Context, argv: Sequence[str]) -> int:
    """A whole PC add-on ped (.ydd, .ytd, .ymt, .yft; props in <stem>_p.ydd/.ytd) as a new pack ped
    (tools/convert_pc_ped.py ped): every component drawable of the .ydd converted onto a retail cop entry of its kind
    (a drawable with its own skeleton copy, the head, onto the cop head, which carries the standard 98-bone skeleton
    copy; the others index the mod's .yft skeleton), every prop onto a retail cop prop, the textures into the ped's
    .ptd / <ped>_p.ptd, the .ymt as the .pmt, the cop skeleton (.pft) for the rig; then a round trip of the variation
    layout against the written members. --drawable adds or replaces a component from another PC .ydd (its textures
    renamed for the new slot); --variations retail keeps the cop's variation layout, drawables, textures and props
    (PC parts replace keys of that layout). The InitData (peds.meta) is a donor ped's under the new name
    (tools/make_ped_initdata.py; PropsName = <ped>_p when props are shipped)."""
    usage = PED_USAGE.format(command=ctx.command("convert-ped"))
    given = dict.fromkeys(PED_VALUES, "") | {"--max-texture-size": "1024", "--variations": "mod"}
    mod = head_only = ""
    drawables: list[str] = []
    flags: list[str] = []
    words = Words(ctx, argv, usage, PED_VALUES, PED_FLAGS)
    for option, value in words:
        if option in ("--init-data", "--templates", "--reference-dir"):
            given[option] = caller_path(ctx, value)
        elif option == "--drawable":
            drawables.append(value)
        elif option == "--prop-transform":
            flags += ["--prop-transform", value]
        elif option == "--head-only-pmt":
            head_only = "1"
        elif option in PED_FLAGS:
            flags.append(option)
        elif option:
            given[option] = value
        else:
            if mod:
                raise Refusal(usage)
            mod = value
    ped, entry, variations = given["--ped"], given["--entry"], given["--variations"]
    if not mod or not given["--id"] or not ped:
        raise Refusal(usage)
    cv = Conversion(ctx, "convert-ped", given["--id"])
    cv.templates = given["--templates"] or cv.templates
    cv.reference = given["--reference-dir"] or cv.reference
    if not matches(r"^[a-z0-9_]{1,40}$", ped):
        raise Refusal("[menu-ctl] --ped takes the new model name ([a-z0-9_], e.g. gm_hero_01)")
    if entry and not matches(r"^[a-z]+_[0-9]{3}_[a-z]$", entry):
        raise Refusal("[menu-ctl] --entry takes a component drawable (e.g. head_000_r)")
    if not matches(r"^[1-9][0-9]{0,4}$", given["--max-texture-size"]):
        raise Refusal("[menu-ctl] --max-texture-size takes a number")
    if variations not in ("mod", "retail"):
        raise Refusal("[menu-ctl] --variations takes mod (the mod's .ymt) or retail (the retail ped's layout)")
    if head_only and variations != "mod":
        raise Refusal("[menu-ctl] --head-only-pmt reduces the mod's .ymt; it does not go with --variations retail")
    initdata = given["--init-data"]
    if not initdata or not os.path.isfile(initdata):
        raise Refusal(
            "[menu-ctl] convert-ped needs --init-data FILE: a CPedModelInfo__InitDataList XML holding the donor ped "
            "whose behaviour the new ped copies (e.g. the InitData of your game's peds.meta)"
        )
    # peds_<name>.meta: the ped name without a gm_ prefix and an _01 suffix (gm_goose_01 -> peds_goose.meta,
    # gm_goose_02 -> peds_goose_02.meta); data file names must not repeat across active packs.
    stem = ped.removeprefix("gm_").removesuffix("_01")
    archive = given["--archive"] or short(f"gmped_{cv.slug}", 59) + ".rpf"
    label = given["--label"] or f"{ped} (PC ped)"
    if not matches(ARCHIVE, archive):
        raise Refusal("[menu-ctl] --archive takes a lowercase NAME.rpf")
    if shell_len(label) > 40:
        raise Refusal("[menu-ctl] --label is at most 40 characters")
    ped_tool = cv.tool("convert_pc_ped", "convert-ped")
    py = cv.python_for("convert-ped")
    pft = cv.template("peds/s_m_y_cop_01.pft", "", "convert-ped")
    pdd = cv.template("peds/s_m_y_cop_01.pdd", "", "convert-ped")
    pmt = cv.template("peds/s_m_y_cop_01.pmt", "", "convert-ped")
    carrier = cv.template("peds/u_m_m_juggernaut_03.pdd", "", "convert-ped")
    # Map and interior shader carriers lend schemas a ped dictionary lacks (a prop made from a map object).
    try:
        carriers = cv.carriers("convert-ped", "shader-carriers", "shader-carriers-interior", quiet=True)
    except Refusal:
        carriers = []
    mod = caller_path(ctx, mod)
    check_source(mod, ".ydd", "convert-ped")
    if os.path.isdir(mod):
        hits = find(mod, test=files_except("*.ydd", "*_p.ydd"), maxdepth=1)
        if len(hits) != 1:
            raise Refusal(
                f"[menu-ctl] the folder must hold exactly one ped (.ydd, besides its _p.ydd props); it has {len(hits)}: "
                "give the .ydd itself"
            )
        ydd = hits[0]
    else:
        ydd = mod
    ystem = basename(ydd[: ydd.rindex(".")] if "." in ydd else ydd)
    folder = dirname(ydd)

    def beside(ext: str) -> str:
        return first(find(folder, test=files_named(f"{ystem}.{ext}"), maxdepth=1))

    for ext in ("ytd", "ymt"):
        if ext == "ymt" and variations == "retail":
            continue
        file = beside(ext)
        if not file:
            raise Refusal(f"[menu-ctl] no {ystem}.{ext} next to {basename(ydd)}")
        if os.path.islink(file):
            raise Refusal(f"[menu-ctl] symbolic links are refused: {file}")
    # Check both supported prop locations before replacing a previous conversion's work.
    code, listing = ctx.capture_bytes([*py, ped_tool, "props", "--ydd", ydd, "--null"])
    if code != 0:
        return 2
    props: dict[str, str] = {}
    words_ = listing.split(b"\0")[:-1]  # read -d '' takes only terminated words, two at a time
    for index in range(0, len(words_) - 1, 2):
        kind = _text(words_[index])
        if not kind:
            raise bad_subscript(ctx, "props[$prop_kind]")
        props[kind] = _text(words_[index + 1])
    has_props = bool(props.get("ydd"))
    for row in drawables:
        key, equals, source = row.partition("=")
        source = source.partition(":")[0]
        if not equals or not source:
            raise Refusal(f"[menu-ctl] --drawable takes KEY=FILE[:ENTRY], not '{row}'")
        check_source(caller_path(ctx, source), ".ydd .ydr", "convert-ped")
        if not os.path.isfile(caller_path(ctx, source)):
            raise Refusal(f"[menu-ctl] --drawable names a file, not a folder: {source}")
        has_props = has_props or key.startswith("p_")
    props_pdd = ptd = props_ptd = ""
    if has_props or variations == "retail":
        props_pdd = cv.template("peds/s_m_y_cop_01_p.pdd", "", "convert-ped")
    if variations == "retail":
        ptd = cv.template("peds/s_m_y_cop_01.ptd", "", "convert-ped")
        props_ptd = cv.template("peds/s_m_y_cop_01_p.ptd", "", "convert-ped")

    cv.start()
    # The mod's files (and each --drawable file with its .ytd/.yft) are copied into the work input; the converter
    # reads only the copies.
    copied: dict[str, str] = {}
    taken: dict[str, str] = {}
    for ext in ("ydd", "ytd", "ymt", "yft"):
        file = beside(ext)
        if file and not os.path.islink(file):
            copied[ext] = taken[file] = cv.copy(file)
    for ext in ("ydd", "ytd"):
        file = props.get(ext, "")
        if file:
            copied[f"p{ext}"] = taken[file] = cv.copy(file)
    pedargs: list[str] = []
    for row in drawables:
        key, _, source = row.partition("=")
        entry_part = f":{source.partition(':')[2]}" if ":" in source else ""
        source = caller_path(ctx, source.partition(":")[0])
        base = basename(source[: source.rindex(".")] if "." in source else source)
        siblings = [source]
        for ext in ("ytd", "yft"):
            file = first(find(dirname(source), test=files_named(f"{base}.{ext}"), maxdepth=1))
            siblings += [file] if file else []
        for file in siblings:
            if not os.path.islink(file) and not taken.get(file):
                taken[file] = cv.copy(file)
        pedargs += ["--drawable", f"{key}={taken.get(source, '')}{entry_part}"]
    out = f"{cv.work}/out"
    for key, option in (("ytd", "--ytd"), ("ymt", "--ymt"), ("yft", "--yft"), ("pydd", "--props-ydd")):
        pedargs += [option, copied[key]] if copied.get(key) else []
    pedargs += ["--props-ytd", copied["pytd"]] if copied.get("pytd") else []
    pedargs += ["--props-pdd", props_pdd] if props_pdd else []
    pedargs += ["--ptd", ptd, "--props-ptd", props_ptd] if ptd else []
    pedargs += ["--only", entry] if entry else []
    pedargs += ["--reduce-pmt", entry or "head_000_r"] if head_only else []
    say(f"[menu-ctl] converting {basename(ydd)} onto the retail ped templates (this can take minutes)")
    cv.run(f"{cv.work}/ped.log", [
        *py, ped_tool, "ped", "--ydd", copied.get("ydd", ""), "--name", ped, "--pdd", pdd, "--pft", pft,
        "--retail-pmt", pmt, "--carrier", carrier, *carriers, "--variations", variations, *pedargs, *flags,
        "--max-texture-size", given["--max-texture-size"], "--reference-dir", cv.reference, "--templates",
        cv.templates, "--out", out,
    ])  # fmt: skip
    # the converter writes the rig it converted on (the cop's .pft, or a fetched female rig the mod's .yft matches)
    if os.path.isfile(f"{out}/{ped}.pft"):
        pft = f"{out}/{ped}.pft"
    members = ["--member", f"{ped}.pft={pft}", "--member", f"{ped}.pdd={out}/{ped}.pdd", "--member"]
    members += [f"{ped}.ptd={out}/{ped}.ptd", "--member", f"{ped}.pmt={out}/{ped}.pmt"]
    props_args: list[str] = []
    if os.path.isfile(f"{out}/{ped}_p.pdd"):
        props_args = ["--props", f"{ped}_p"]
        members += ["--member", f"{ped}_p.pdd={out}/{ped}_p.pdd", "--member", f"{ped}_p.ptd={out}/{ped}_p.ptd"]
    like = ["--like", given["--like"]] if given["--like"] else []
    initdata_tool = [ctx.python, "-I", f"{ctx.root}/tools/make_ped_initdata.py", initdata, "--name", ped]
    cv.run(f"{cv.work}/initdata.log", [*initdata_tool, *like, *props_args, "--output", f"{out}/peds_{stem}.meta"])
    lines, _ = grep(read_bytes(f"{cv.work}/ped.log"), "^wrote ", name=f"{cv.work}/ped.log", invert=True)
    show(lines, "[menu-ctl]   ")
    show(_lines(read_bytes(f"{cv.work}/initdata.log")), "[menu-ctl]   ")
    build = [ctx.python, f"{ctx.root}/tools/build_runtime_pack.py", "--output-root", cv.packs, "--id", cv.id]
    build += ["--archive", archive, *members, "--data", f"PED_METADATA_FILE={out}/peds_{stem}.meta"]
    cv.run(f"{cv.work}/build.log", [*build, "--spawn", f"ped:{ped}={label}"])
    say(
        f"[menu-ctl] in game after Load: Custom Packs -> Spawn -> {label} (or {ctx.ctl('spawn-ped')} {ped}); to wear "
        "it and pick"
    )
    say(
        f"[menu-ctl] its drawables: Self -> Appearance -> Skin Changer -> Custom -> {label}, then Self -> Appearance ->"
    )
    say("[menu-ctl] Wardrobe (Slot / Style / Texture; props: Hat, Glasses, ...)")
    return cv.finish("convert-ped", words.install)


def game_folder(ctx: Context, value: str) -> str:
    """--game DIR: the caller's folder, refused when it is not one."""
    folder = caller_path(ctx, value)
    if not os.path.isdir(folder):
        raise Refusal(f"[menu-ctl] --game names no folder: {folder}")
    return folder


# ---- author-pack --------------------------------------------------------------------------------------------------


AUTHOR_VALUES = (
    "--id",
    "--templates",
    "--carrier",
    "--against",
    "--archive",
    "--carrier-name",
    "--meta",
    "--name",
    "--like",
    "--effect",
    "--text",
    "--description",
    "--author",
    "--version",
)


def author_pack(ctx: Context, argv: Sequence[str]) -> int:
    """author-labels/-timecycle/-ptfx: tools/author_runtime_pack.py KIND, which refuses to overwrite a pack."""
    if not argv or argv[0] not in AUTHOR_KINDS:
        usage = f"usage: {ctx.prog} author-pack {'|'.join(AUTHOR_KINDS)} [FILE] --id ID [--install|--activate]"
        if argv and argv[0] in ("-h", "--help"):
            say(usage + "\n  KIND --help: that kind's inputs (tools/author_runtime_pack.py KIND --help)")
            return 0
        raise Refusal(usage)
    kind, rest = argv[0], list(argv[1:])
    command = f"author-{kind}"
    pack_id = install = templates = source = ""
    args: list[str] = []
    while rest:
        option = rest[0]
        if option in ("-h", "--help"):
            return ctx.run([ctx.python, "-I", f"{ctx.root}/tools/author_runtime_pack.py", kind, "--help"])
        if option in ("--install", "--activate"):
            if install:
                raise Refusal("[menu-ctl] choose --install or --activate")
            install = option
            del rest[0]
        elif option in AUTHOR_VALUES:
            if len(rest) < 2:
                raise Refusal(f"[menu-ctl] {option} needs a value")
            value = rest[1]
            if option == "--id":
                pack_id = value
            elif option == "--templates":
                templates = caller_path(ctx, value)
            elif option in ("--carrier", "--against"):
                args += [option, caller_path(ctx, value)]
            else:
                args += [option, value]
            del rest[:2]
        elif option.startswith("-"):
            raise Refusal(f"[menu-ctl] unsupported option {option}; use {ctx.command(command)} --help")
        else:
            if source:
                raise Refusal(f"[menu-ctl] {command} accepts one input file")
            source = caller_path(ctx, option)
            del rest[0]
    if not pack_id:
        raise Refusal(f"[menu-ctl] {command} requires --id ID; use --help for inputs")
    cv = Conversion(ctx, command, pack_id)
    if source:
        args = [source, *args]
    mkdir_p(cv.work)
    log = f"{cv.work}/author.log"
    tool = [ctx.python, "-I", f"{ctx.root}/tools/author_runtime_pack.py", kind, *args, "--id", pack_id]
    cv.run(log, [*tool, "--output-root", cv.packs, "--templates", templates or cv.templates])
    write(read_bytes(log))
    return cv.finish(command, install)


# ---- the command line -----------------------------------------------------------------------------------------------


COMMANDS: dict[str, Callable[[Context, Sequence[str]], int]] = {
    "map": convert_map,
    "replace": convert_replace,
    "override": convert_override,
    "clothing": convert_clothing,
    "wheels": convert_wheels,
    "vehicle": convert_vehicle,
    "bounds": convert_bounds,
    "mapmod": convert_mapmod,
    "weapon": convert_weapon,
    "model": convert_model,
    "mlo": convert_mlo,
    "ped": convert_ped,
    "author-pack": author_pack,
}


def _usage(prog: str) -> str:
    return f"usage: {prog} COMMAND [OPTIONS]  (COMMAND: {', '.join(COMMANDS)}; COMMAND --help for its options)"


@exit_on_tool_error
def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    # A closed output pipe ends the command, as it ended the shell.
    with contextlib.suppress(AttributeError, ValueError):
        signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    for stream in (sys.stdout, sys.stderr):  # file names are bytes: pass them through as the shell did
        with contextlib.suppress(AttributeError, ValueError):
            stream.reconfigure(errors="surrogateescape", line_buffering=True)
    for category in (locale.LC_CTYPE, locale.LC_COLLATE):
        with contextlib.suppress(locale.Error):
            locale.setlocale(category, "")
    ctx = Context(prog=os.path.basename(sys.argv[0]) or "convert.py")
    if not argv or argv[0] not in COMMANDS:
        if argv and argv[0] in ("-h", "--help"):
            say(__doc__.strip() + "\n\n" + _usage(ctx.prog))
            return 0
        err(_usage(ctx.prog))
        return 2
    try:
        return COMMANDS[argv[0]](ctx, argv[1:])
    except Refusal as refusal:
        if refusal.message is not None:
            (say if refusal.status == 0 else err)(refusal.message)
        return refusal.status
    except KeyboardInterrupt:  # die of the signal, as the shell did
        _flush()
        signal.signal(signal.SIGINT, signal.SIG_DFL)
        os.kill(os.getpid(), signal.SIGINT)
        return 130


if __name__ == "__main__":
    raise SystemExit(main())
