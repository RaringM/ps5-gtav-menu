"""The ps5debug-NG client, the worker status-block decoder and memory read helpers for the live tools.

``Ps5DebugNg`` speaks the ps5debug-NG wire protocol (process list, maps, reads, writes, AOB scans);
``decode_status`` decodes the worker's status block. ``menu_client.py`` and the read-only live tools
build on them. The ``read_u*``/``read_i32`` helpers unpack little-endian values over any client with a
``read(pid, addr, n)`` method.
"""

from __future__ import annotations

import socket
import struct

from .parsing import c_string

PACKET_MAGIC = 4289379276
CMD_SUCCESS_WIRE = 2147483648
CMD_VERSION = 3170893825
CMD_PROC_LIST = 3182034945
CMD_PROC_READ = 3182034946
CMD_PROC_WRITE = 3182034947
CMD_PROC_MAPS = 3182034948
CMD_PROC_INFO = 3182034954
CMD_PROC_SCAN_AOB = 3182036225
CMD_FOREGROUND_APP = 3185377286
GTAV_STATUS_MAGIC = 6071226489578280007
GTAV_STATUS_ABI_VERSION = 1
GTAV_STATUS_EVENT_COUNT = 16
GTAV_STATUS_HEADER_FORMAT = "<QIIIIQIIIIIIIIQQII32s32s64s128sII"
GTAV_STATUS_EVENT_FORMAT = "<QII80s"
GTAV_STATUS_HEADER_SIZE = struct.calcsize(GTAV_STATUS_HEADER_FORMAT)
GTAV_STATUS_EVENT_SIZE = struct.calcsize(GTAV_STATUS_EVENT_FORMAT)
GTAV_STATUS_SIZE = GTAV_STATUS_HEADER_SIZE + GTAV_STATUS_EVENT_SIZE * GTAV_STATUS_EVENT_COUNT
GTAV_STATUS_MAGIC_BYTES = struct.pack("<Q", GTAV_STATUS_MAGIC)
STATE_NAMES = {0: "zero", 1: "starting", 2: "running", 3: "stopping", 4: "stopped", 5: "error"}
HOOK_STATUS_NAMES = {
    0: "unknown",
    1: "disabled",
    2: "validating",
    3: "dry_run_passed",
    4: "installed",
    5: "validation_failed",
    6: "install_failed",
    7: "restored",
}
ERROR_NAMES = {
    0: "none",
    1: "invalid_init",
    2: "hook_missing_expected",
    3: "hook_validation_failed",
    4: "hook_install_failed",
    5: "thread_create_failed",
    6: "live_hook_disabled",
    7: "callback_quiesce_failed",
    8: "shutdown_failed",
}
EVENT_NAMES = {
    0: "none",
    1: "start",
    2: "init",
    3: "log_open",
    4: "notify",
    5: "hook_disabled",
    6: "hook_dry_run_passed",
    7: "hook_installed",
    8: "hook_validation_failed",
    9: "hook_install_failed",
    10: "tick",
    11: "toggle",
    12: "command",
    13: "shutdown",
    14: "thread_failed",
    15: "config_loaded",
    16: "config_default",
    17: "native_bridge",
    18: "native_shell",
}
LEVEL_NAMES = {0: "error", 1: "warn", 2: "info", 3: "debug", 4: "trace"}


def _hex(data: bytes) -> str:
    return data.hex(" ")


def _hex_addr(value: int) -> str:
    return f"0x{value:x}"


class Ps5DebugNg:

    def __init__(self, host: str, port: int = 744, timeout: float = 10.0) -> None:
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.sock.settimeout(timeout)

    def close(self) -> None:
        self.sock.close()

    def _read_exact(self, size: int) -> bytes:
        chunks: list[bytes] = []
        remaining = size
        while remaining:
            chunk = self.sock.recv(remaining)
            if not chunk:
                raise ConnectionError("ps5debug-NG connection closed")
            chunks.append(chunk)
            remaining -= len(chunk)
        return b"".join(chunks)

    def _send_header(self, cmd: int, body: bytes = b"") -> None:
        self.sock.sendall(struct.pack("<III", PACKET_MAGIC, cmd, len(body)) + body)

    def _status(self) -> int:
        return struct.unpack("<I", self._read_exact(4))[0]

    def _expect_success(self) -> None:
        status = self._status()
        if status != CMD_SUCCESS_WIRE:
            raise RuntimeError(f"ps5debug-NG command failed: status=0x{status:08x}")

    def _consume_optional_success(self) -> None:
        old_timeout = self.sock.gettimeout()
        self.sock.settimeout(0.05)
        try:
            status = self._status()
        except TimeoutError:
            return
        finally:
            self.sock.settimeout(old_timeout)
        if status != CMD_SUCCESS_WIRE:
            raise RuntimeError(f"ps5debug-NG trailing status failed: status=0x{status:08x}")

    def version(self) -> str:
        self._send_header(CMD_VERSION)
        length = struct.unpack("<I", self._read_exact(4))[0]
        return self._read_exact(length).decode("utf-8", "replace")

    def foreground(self) -> dict[str, object]:
        self._send_header(CMD_FOREGROUND_APP)
        self._expect_success()
        raw = self._read_exact(140)
        pid, title_id, content_id, name, app_ver = struct.unpack("<I16s64s40s16s", raw)
        return {
            "pid": pid,
            "titleId": c_string(title_id),
            "contentId": c_string(content_id),
            "name": c_string(name),
            "appVersion": c_string(app_ver),
        }

    def processes(self) -> list[dict[str, object]]:
        self._send_header(CMD_PROC_LIST)
        self._expect_success()
        count = struct.unpack("<I", self._read_exact(4))[0]
        rows = []
        for _ in range(count):
            raw = self._read_exact(36)
            name, pid = struct.unpack("<32si", raw)
            rows.append({"name": c_string(name), "pid": pid})
        return rows

    def proc_info(self, pid: int) -> dict[str, object]:
        self._send_header(CMD_PROC_INFO, struct.pack("<I", pid))
        self._expect_success()
        raw = self._read_exact(188)
        parsed = struct.unpack("<I40s64s16s64s", raw)
        return {
            "pid": parsed[0],
            "name": c_string(parsed[1]),
            "path": c_string(parsed[2]),
            "titleId": c_string(parsed[3]),
            "contentId": c_string(parsed[4]),
        }

    def maps(self, pid: int) -> list[dict[str, object]]:
        self._send_header(CMD_PROC_MAPS, struct.pack("<I", pid))
        self._expect_success()
        count = struct.unpack("<I", self._read_exact(4))[0]
        maps = []
        for _ in range(count):
            raw = self._read_exact(58)
            name, start, end, offset, prot = struct.unpack("<32sQQQH", raw)
            maps.append({"name": c_string(name), "start": start, "end": end, "offset": offset, "prot": prot})
        return maps

    def read(self, pid: int, address: int, length: int) -> bytes:
        self._send_header(CMD_PROC_READ, struct.pack("<IQI", pid, address, length))
        self._expect_success()
        return self._read_exact(length)

    def write(self, pid: int, address: int, data: bytes) -> None:
        self._send_header(CMD_PROC_WRITE, struct.pack("<IQI", pid, address, len(data)))
        self._expect_success()
        self.sock.sendall(data)
        self._expect_success()

    def scan_aob_nth(
        self,
        pid: int,
        address: int,
        length: int,
        pattern: bytes,
        mask: bytes | None = None,
        match_index: int = 1,
        stop_unique: bool = False,
    ) -> int:
        if not pattern:
            raise ValueError("empty AOB pattern")
        if mask is None:
            mask = b"\x01" * len(pattern)
        if len(mask) != len(pattern):
            raise ValueError("AOB mask length must match pattern length")
        if match_index < 1 or match_index > 255:
            raise ValueError("match_index must fit in uint8_t")
        body = struct.pack("<IQIBBI", pid, address, length, match_index, 1 if stop_unique else 0, len(pattern))
        self._send_header(CMD_PROC_SCAN_AOB, body)
        self._expect_success()
        self.sock.sendall(pattern + mask)
        self._expect_success()
        match = struct.unpack("<Q", self._read_exact(8))[0]
        self._expect_success()
        return match

    def scan_aob(
        self, pid: int, address: int, length: int, pattern: bytes, mask: bytes | None = None, max_matches: int = 32
    ) -> list[int]:
        matches: list[int] = []
        for index in range(1, max_matches + 1):
            match = self.scan_aob_nth(pid, address, length, pattern, mask, index)
            if not match:
                break
            matches.append(match)
        return matches


def decode_status(raw: bytes, address: int | None = None) -> dict[str, object]:
    if len(raw) < GTAV_STATUS_SIZE:
        raise ValueError(f"status blob too small: {len(raw)} < {GTAV_STATUS_SIZE}")
    values = struct.unpack_from(GTAV_STATUS_HEADER_FORMAT, raw, 0)
    (
        magic,
        abi_version,
        struct_size,
        state,
        flags,
        ticks,
        initialized,
        visible,
        stop_requested,
        init_result,
        last_error,
        hook_status,
        log_open_result,
        hook_side_ticks,
        game_base,
        hook_addr,
        hook_length,
        expected_len,
        expected,
        original,
        target_id,
        log_path,
        event_write_index,
        event_count,
    ) = values
    if magic != GTAV_STATUS_MAGIC:
        raise ValueError(f"bad status magic: 0x{magic:016x}")
    if abi_version != GTAV_STATUS_ABI_VERSION:
        raise ValueError(f"unsupported status ABI: {abi_version}")
    if struct_size < GTAV_STATUS_HEADER_SIZE or struct_size > len(raw):
        raise ValueError(f"invalid status struct size: {struct_size}")
    count = min(event_count, GTAV_STATUS_EVENT_COUNT)
    start = event_write_index - count if event_write_index >= count else 0
    events = []
    for logical in range(count):
        index = (start + logical) % GTAV_STATUS_EVENT_COUNT
        offset = GTAV_STATUS_HEADER_SIZE + index * GTAV_STATUS_EVENT_SIZE
        event_tick, code, level, message = struct.unpack_from(GTAV_STATUS_EVENT_FORMAT, raw, offset)
        events.append(
            {
                "slot": index,
                "tick": event_tick,
                "code": code,
                "name": EVENT_NAMES.get(code, f"unknown_{code}"),
                "level": level,
                "levelName": LEVEL_NAMES.get(level, f"unknown_{level}"),
                "message": c_string(message),
            }
        )
    return {
        "address": address,
        "addressHex": _hex_addr(address) if address is not None else None,
        "magic": f"0x{magic:016x}",
        "abiVersion": abi_version,
        "structSize": struct_size,
        "state": state,
        "stateName": STATE_NAMES.get(state, f"unknown_{state}"),
        "flags": flags,
        "flagsHex": f"0x{flags:08x}",
        "ticks": ticks,
        "initialized": bool(initialized),
        "visible": bool(visible),
        "stopRequested": bool(stop_requested),
        "initResult": init_result,
        "lastError": last_error,
        "lastErrorName": ERROR_NAMES.get(last_error, f"unknown_{last_error}"),
        "hookStatus": hook_status,
        "hookStatusName": HOOK_STATUS_NAMES.get(hook_status, f"unknown_{hook_status}"),
        "logOpenResult": log_open_result,
        "reserved0": hook_side_ticks,
        "hookSideTicks": hook_side_ticks,
        "gameBase": game_base,
        "gameBaseHex": _hex_addr(game_base),
        "hookAddr": hook_addr,
        "hookAddrHex": _hex_addr(hook_addr),
        "hookLength": hook_length,
        "expectedLen": expected_len,
        "expected": _hex(expected[: min(expected_len, len(expected))]),
        "original": _hex(original[: min(hook_length, len(original))]),
        "targetId": c_string(target_id),
        "logPath": c_string(log_path),
        "eventWriteIndex": event_write_index,
        "eventCount": event_count,
        "events": events,
    }


def read_u8(client, pid: int, addr: int) -> int:
    return client.read(pid, addr, 1)[0]


def read_u16(client, pid: int, addr: int) -> int:
    return struct.unpack("<H", client.read(pid, addr, 2))[0]


def read_u32(client, pid: int, addr: int) -> int:
    return struct.unpack("<I", client.read(pid, addr, 4))[0]


def read_u64(client, pid: int, addr: int) -> int:
    return struct.unpack("<Q", client.read(pid, addr, 8))[0]


def read_i32(client, pid: int, addr: int) -> int:
    return struct.unpack("<i", client.read(pid, addr, 4))[0]
