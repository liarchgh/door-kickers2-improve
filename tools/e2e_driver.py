#!/usr/bin/env python3
"""Host-side zero-disturbance runner for the Door Kickers 2 in-game E2E harness."""

from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
from dataclasses import dataclass, field
import html
import json
import math
import ntpath
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from typing import Any, Callable, Iterable
import xml.etree.ElementTree as ET


IS_WINDOWS = os.name == "nt"

GAME_EXE_NAME = "DoorKickers2_sandbox.exe"
HARNESS_DLL_NAME = "tps_e2e_harness.dll"
HARNESS_CHANNEL_NAME = "tps_e2e_harness"

DEFAULT_RUN_TIMEOUT_SECONDS = 45.0
DEFAULT_ACK_TIMEOUT_SECONDS = 15.0
ACK_POLL_SECONDS = 0.025
READY_TIMEOUT_SECONDS = 25.0
READY_POLL_SECONDS = 0.025
WINDOW_WATCH_SECONDS = 4.0
WINDOW_WATCH_POLL_SECONDS = 0.015
MIN_MEAN_LUMA = 5.0
MIN_SHOT_WIDTH = 640
MIN_SHOT_HEIGHT = 480

_GWL_EXSTYLE = -20
_WS_EX_TOOLWINDOW = 0x00000080
_WS_EX_NOACTIVATE = 0x08000000
_HWND_BOTTOM = 1
_SWP_NOSIZE = 0x0001
_SWP_NOMOVE = 0x0002
_SWP_NOACTIVATE = 0x0010
_SW_SHOWNOACTIVATE = 4
_SM_XVIRTUALSCREEN = 76
_SM_YVIRTUALSCREEN = 77
_SM_CYVIRTUALSCREEN = 79
_DWMWA_CLOAK = 13

_TPS_LOG_MARKER = "Tactical Planning Suite"
_HARNESS_LOG_MARKER = "TPS E2E Test Harness"


class E2ERunError(RuntimeError):
    """Raised when the harness or one of the E2E assertions fails."""


class OptionsPatchError(E2ERunError):
    """Raised when options.xml cannot be patched while preserving structure."""


# ---------------------------------------------------------------------------
# Host-side window guard (read-only desktop observation plus our window only)


class _POINT(ctypes.Structure):
    _fields_ = [("x", wintypes.LONG), ("y", wintypes.LONG)]


_ENUM_PROC = (
    ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    if IS_WINDOWS
    else None
)
_USER32: Any = None


def _user32() -> Any:
    global _USER32
    if not IS_WINDOWS:
        raise E2ERunError("The in-game E2E driver requires Windows.")
    if _USER32 is None:
        u = ctypes.WinDLL("user32", use_last_error=True)
        u.GetCursorPos.argtypes = [ctypes.POINTER(_POINT)]
        u.GetCursorPos.restype = wintypes.BOOL
        u.GetForegroundWindow.argtypes = []
        u.GetForegroundWindow.restype = wintypes.HWND
        u.GetWindowThreadProcessId.argtypes = [
            wintypes.HWND,
            ctypes.POINTER(wintypes.DWORD),
        ]
        u.GetWindowThreadProcessId.restype = wintypes.DWORD
        u.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
        u.GetWindowTextW.restype = ctypes.c_int
        u.EnumWindows.argtypes = [_ENUM_PROC, wintypes.LPARAM]
        u.EnumWindows.restype = wintypes.BOOL
        get_long = getattr(u, "GetWindowLongPtrW", None) or u.GetWindowLongW
        set_long = getattr(u, "SetWindowLongPtrW", None) or u.SetWindowLongW
        get_long.argtypes = [wintypes.HWND, ctypes.c_int]
        get_long.restype = ctypes.c_ssize_t
        set_long.argtypes = [wintypes.HWND, ctypes.c_int, ctypes.c_ssize_t]
        set_long.restype = ctypes.c_ssize_t
        u.SetWindowLongPtrW = set_long
        u.GetWindowLongPtrW = get_long
        u.SetWindowPos.argtypes = [
            wintypes.HWND,
            wintypes.HWND,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int,
            wintypes.UINT,
        ]
        u.SetWindowPos.restype = wintypes.BOOL
        u.IsWindow.argtypes = [wintypes.HWND]
        u.IsWindow.restype = wintypes.BOOL
        u.GetSystemMetrics.argtypes = [ctypes.c_int]
        u.GetSystemMetrics.restype = ctypes.c_int
        # Only used to hand focus back to the window that owned it before launch.
        u.SetForegroundWindow.argtypes = [wintypes.HWND]
        u.SetForegroundWindow.restype = wintypes.BOOL
        _USER32 = u
    return _USER32


def _try_dwm_cloak(hwnd: wintypes.HWND) -> bool:
    try:
        dwmapi = ctypes.WinDLL("dwmapi", use_last_error=True)
        fn = dwmapi.DwmSetWindowAttribute
        fn.argtypes = [wintypes.HWND, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
        fn.restype = ctypes.c_long
        val = wintypes.BOOL(1)
        return int(fn(hwnd, _DWMWA_CLOAK, ctypes.byref(val), ctypes.sizeof(val))) == 0
    except OSError:
        return False


def _compute_offscreen_pos(win_w: int = 1280) -> tuple[int, int]:
    u = _user32()
    virt_x = int(u.GetSystemMetrics(_SM_XVIRTUALSCREEN))
    virt_y = int(u.GetSystemMetrics(_SM_YVIRTUALSCREEN))
    virt_h = int(u.GetSystemMetrics(_SM_CYVIRTUALSCREEN))
    off_x = virt_x - win_w - 200
    off_y = 0
    if off_x < -30000:
        off_x = 0
        off_y = max(-30000, min(30000, virt_y + virt_h + 200))
    return off_x, off_y


@dataclass(frozen=True)
class DesktopSnapshot:
    cursor_x: int
    cursor_y: int
    foreground_hwnd: int


@dataclass
class WindowGuardStats:
    hardened_hwnds: list[int] = field(default_factory=list)
    foreground_restore_attempted: bool = False
    foreground_restored: bool = False
    watcher_completed: bool = False
    errors: list[str] = field(default_factory=list)


class HostGuard:
    """Launches the sandbox without activation and never requests physical input."""

    def __init__(self) -> None:
        self.physical_input_calls = 0
        self.initial_desktop: DesktopSnapshot | None = None
        self.final_desktop: DesktopSnapshot | None = None
        self._stats = WindowGuardStats()
        self._stats_lock = threading.Lock()
        self._watcher_stop = threading.Event()
        self._watcher_thread: threading.Thread | None = None

    def capture_initial_desktop(self) -> DesktopSnapshot:
        u = _user32()
        cursor = _POINT()
        if not u.GetCursorPos(ctypes.byref(cursor)):
            raise E2ERunError(
                f"GetCursorPos failed (Win32 error {ctypes.get_last_error()})."
            )
        foreground = int(u.GetForegroundWindow() or 0)
        snapshot = DesktopSnapshot(int(cursor.x), int(cursor.y), foreground)
        self.initial_desktop = snapshot
        return snapshot

    def capture_final_desktop(self) -> DesktopSnapshot | None:
        try:
            u = _user32()
            cursor = _POINT()
            if not u.GetCursorPos(ctypes.byref(cursor)):
                return None
            foreground = int(u.GetForegroundWindow() or 0)
            snapshot = DesktopSnapshot(int(cursor.x), int(cursor.y), foreground)
            self.final_desktop = snapshot
            return snapshot
        except Exception:
            return None

    def launch(self, game_dir: Path) -> subprocess.Popen[bytes]:
        if self.initial_desktop is None:
            self.capture_initial_desktop()
        exe = game_dir / GAME_EXE_NAME
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= getattr(subprocess, "STARTF_USESHOWWINDOW", 0x1)
        startup.wShowWindow = _SW_SHOWNOACTIVATE
        proc = subprocess.Popen(
            [str(exe)],
            cwd=str(game_dir),
            startupinfo=startup,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        snapshot = self.initial_desktop
        self._watcher_stop.clear()
        thread = threading.Thread(
            target=self._watch_process_windows,
            args=(proc.pid, snapshot),
            name="dk2-window-guard",
            daemon=True,
        )
        self._watcher_thread = thread
        thread.start()
        return proc

    def _watcher_error(self, message: str) -> None:
        with self._stats_lock:
            self._stats.errors.append(message)

    def _top_level_windows(self, pid: int) -> list[int]:
        u = _user32()
        found: list[int] = []
        title_buf = ctypes.create_unicode_buffer(256)

        @_ENUM_PROC
        def callback(hwnd: Any, _lparam: Any) -> bool:
            value = int(hwnd or 0)
            if not value:
                return True
            window_pid = wintypes.DWORD(0)
            if u.GetWindowThreadProcessId(hwnd, ctypes.byref(window_pid)):
                if window_pid.value == pid:
                    found.append(value)
                    return True
            if u.GetWindowTextW(hwnd, title_buf, 256) > 0:
                if "Door Kickers 2" in title_buf.value:
                    found.append(value)
            return True

        u.EnumWindows(callback, 0)
        return found

    def _watch_process_windows(self, pid: int, snapshot: DesktopSnapshot) -> None:
        deadline = time.monotonic() + WINDOW_WATCH_SECONDS
        seen: set[int] = set()
        try:
            while not self._watcher_stop.is_set():
                for hwnd in self._top_level_windows(pid):
                    if hwnd in seen:
                        continue
                    seen.add(hwnd)
                    try:
                        self._harden_window(hwnd, snapshot)
                    except Exception as exc:
                        self._watcher_error(f"hwnd {hwnd:#x}: {exc}")
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    break
                self._watcher_stop.wait(min(WINDOW_WATCH_POLL_SECONDS, remaining))
        except Exception as exc:
            self._watcher_error(str(exc))
        finally:
            with self._stats_lock:
                self._stats.watcher_completed = True

    def _harden_window(self, hwnd: int, snapshot: DesktopSnapshot) -> None:
        u = _user32()
        handle = wintypes.HWND(hwnd)
        style = int(u.GetWindowLongPtrW(handle, _GWL_EXSTYLE))
        wanted = style | _WS_EX_TOOLWINDOW | _WS_EX_NOACTIVATE
        if wanted != style:
            ctypes.set_last_error(0)
            previous = int(u.SetWindowLongPtrW(handle, _GWL_EXSTYLE, wanted))
            if previous == 0 and ctypes.get_last_error() != 0:
                self._watcher_error(
                    f"SetWindowLongPtrW failed for hwnd {hwnd:#x} "
                    f"(Win32 error {ctypes.get_last_error()})."
                )
        if _try_dwm_cloak(handle):
            positioned = bool(
                u.SetWindowPos(
                    handle,
                    wintypes.HWND(_HWND_BOTTOM),
                    0,
                    0,
                    0,
                    0,
                    _SWP_NOMOVE | _SWP_NOSIZE | _SWP_NOACTIVATE,
                )
            )
        else:
            off_x, off_y = _compute_offscreen_pos(1280)
            positioned = bool(
                u.SetWindowPos(
                    handle,
                    wintypes.HWND(_HWND_BOTTOM),
                    off_x,
                    off_y,
                    0,
                    0,
                    _SWP_NOSIZE | _SWP_NOACTIVATE,
                )
            )
        if positioned:
            with self._stats_lock:
                self._stats.hardened_hwnds.append(hwnd)
        else:
            self._watcher_error(
                f"SetWindowPos failed for hwnd {hwnd:#x} "
                f"(Win32 error {ctypes.get_last_error()})."
            )
        self._restore_previous_foreground(hwnd, snapshot)

    def _restore_previous_foreground(
        self, game_hwnd: int, snapshot: DesktopSnapshot
    ) -> None:
        previous = snapshot.foreground_hwnd
        if not previous or previous == game_hwnd:
            return
        with self._stats_lock:
            if self._stats.foreground_restore_attempted:
                return
        u = _user32()
        if int(u.GetForegroundWindow() or 0) != game_hwnd:
            return
        previous_handle = wintypes.HWND(previous)
        if not u.IsWindow(previous_handle):
            return
        with self._stats_lock:
            if self._stats.foreground_restore_attempted:
                return
            self._stats.foreground_restore_attempted = True
        restored = bool(u.SetForegroundWindow(previous_handle))
        with self._stats_lock:
            self._stats.foreground_restored = restored

    def stop_watcher(self) -> None:
        self._watcher_stop.set()
        thread = self._watcher_thread
        if (
            thread is not None
            and thread.is_alive()
            and thread is not threading.current_thread()
        ):
            thread.join(timeout=1.0)

    def summary(self) -> dict[str, Any]:
        with self._stats_lock:
            stats = WindowGuardStats(
                hardened_hwnds=list(self._stats.hardened_hwnds),
                foreground_restore_attempted=self._stats.foreground_restore_attempted,
                foreground_restored=self._stats.foreground_restored,
                watcher_completed=self._stats.watcher_completed,
                errors=list(self._stats.errors),
            )
        snapshot = self.initial_desktop
        final = self.final_desktop
        delta = (
            {"dx": final.cursor_x - snapshot.cursor_x, "dy": final.cursor_y - snapshot.cursor_y}
            if (snapshot is not None and final is not None)
            else None
        )
        return {
            "physicalInputCalls": self.physical_input_calls,
            "hardenedWindowCount": len(stats.hardened_hwnds),
            "hardenedWindows": [f"0x{hwnd:x}" for hwnd in stats.hardened_hwnds],
            "foregroundRestoreAttempted": stats.foreground_restore_attempted,
            "foregroundRestored": stats.foreground_restored,
            "watcherCompleted": stats.watcher_completed,
            "watcherErrors": stats.errors,
            "initialCursor": (
                {"x": snapshot.cursor_x, "y": snapshot.cursor_y}
                if snapshot is not None
                else None
            ),
            "finalCursor": (
                {"x": final.cursor_x, "y": final.cursor_y}
                if final is not None
                else None
            ),
            "cursorDelta": delta,
            "initialForegroundHwnd": (
                f"0x{snapshot.foreground_hwnd:x}" if snapshot is not None else None
            ),
        }


# ---------------------------------------------------------------------------
# options.xml transaction: patch in place temporarily, restore exact raw bytes


def _escape_xml_attr(value: str, quote: str) -> str:
    escaped = value.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
    if quote == '"':
        return escaped.replace('"', "&quot;")
    return escaped.replace("'", "&apos;")


def _xml_comment_mask(text: str) -> str:
    return re.sub(
        r"<!--.*?-->", lambda match: " " * len(match.group(0)), text, flags=re.DOTALL
    )


def _tag_spans(masked: str, tag: str) -> list[tuple[int, int]]:
    pattern = re.compile(r"<" + re.escape(tag) + r"\b[^>]*>")
    return [(match.start(), match.end()) for match in pattern.finditer(masked)]


def _rewrite_tag_attrs(tag_text: str, updates: dict[str, str]) -> str:
    pending: list[tuple[str, str]] = []
    for name, value in updates.items():
        attr_re = re.compile(
            r"(?P<lead>\s"
            + re.escape(name)
            + r"""\s*=\s*)(?P<quote>["'])(?P<value>.*?)(?P=quote)""",
            re.DOTALL,
        )
        matches = list(attr_re.finditer(tag_text))
        if len(matches) > 1:
            raise OptionsPatchError(f"Duplicate {name}= attribute in {tag_text[:40]}.")
        if matches:
            match = matches[0]
            quote = match.group("quote")
            replacement = (
                match.group("lead") + quote + _escape_xml_attr(value, quote) + quote
            )
            tag_text = tag_text[: match.start()] + replacement + tag_text[match.end() :]
        else:
            pending.append((name, value))
    if pending:
        tag_text = _append_tag_attrs(tag_text, pending)
    return tag_text


def _append_tag_attrs(tag_text: str, additions: Iterable[tuple[str, str]]) -> str:
    items = list(additions)
    if not items:
        return tag_text
    if tag_text.endswith("/>"):
        closing = "/>"
        body = tag_text[:-2]
    elif tag_text.endswith(">"):
        closing = ">"
        body = tag_text[:-1]
    else:
        raise OptionsPatchError("Malformed XML opening tag.")
    addition_text = "".join(
        f' {name}="{_escape_xml_attr(value, chr(34))}"' for name, value in items
    )
    return body.rstrip() + addition_text + closing


def _normalize_xml_path(raw_value: str) -> str:
    value = html.unescape(raw_value).strip().replace("/", "\\")
    return ntpath.normcase(ntpath.normpath(value))


def _is_tps_mod_path(raw_value: str) -> bool:
    normalized = ntpath.normpath(html.unescape(raw_value).replace("/", "\\"))
    return ntpath.basename(normalized.rstrip("\\")).casefold() == "tactical_planning_suite"


def patch_options_xml(
    raw: bytes,
    harness_mod_dir: str | os.PathLike[str],
    ensure_tps_dir: str | os.PathLike[str] | None = None,
) -> bytes:
    """Return patched options bytes without discarding comments or existing mods."""
    if raw.startswith(b"\xef\xbb\xbf"):
        text, encoding = raw.decode("utf-8-sig"), "utf-8-sig"
    elif raw.startswith((b"\xff\xfe", b"\xfe\xff")):
        text, encoding = raw.decode("utf-16"), "utf-16"
    else:
        text, encoding = raw.decode("utf-8"), "utf-8"

    fixed_updates: dict[str, dict[str, str]] = {
        "Video": {
            "width": "1280",
            "height": "720",
            "mode": "0",
            "skipLogo": "true",
        },
        "Sound": {"muteInBackground": "true"},
        "Game": {"lockCursorInBorderless": "false"},
    }
    missing: list[str] = []
    for tag, updates in fixed_updates.items():
        masked = _xml_comment_mask(text)
        spans = _tag_spans(masked, tag)
        if len(spans) > 1:
            raise OptionsPatchError(f"Expected at most one <{tag}> element.")
        if not spans:
            rendered = " ".join(
                f'{name}="{_escape_xml_attr(value, chr(34))}"'
                for name, value in updates.items()
            )
            missing.append(f"<{tag} {rendered}/>")
            continue
        start, end = spans[0]
        rewritten = _rewrite_tag_attrs(text[start:end], updates)
        text = text[:start] + rewritten + text[end:]

    masked = _xml_comment_mask(text)
    mods_spans = _tag_spans(masked, "Mods")
    if len(mods_spans) > 1:
        raise OptionsPatchError("Expected at most one <Mods> element.")
    if not mods_spans:
        mods_tag = "<Mods/>"
        missing.append(mods_tag)
    else:
        start, end = mods_spans[0]
        mods_tag = text[start:end]

    path_attr_re = re.compile(
        r"""(?P<lead>\s)(?P<name>path(?P<idx>\d+))(?P<eq>\s*=\s*)(?P<quote>["'])(?P<value>.*?)(?P=quote)""",
        re.DOTALL,
    )
    existing: dict[int, str] = {}
    for match in path_attr_re.finditer(mods_tag):
        index = int(match.group("idx"))
        if index in existing:
            raise OptionsPatchError(f"Duplicate Mods path{index} attribute.")
        existing[index] = match.group("value")

    existing_normalized = {
        _normalize_xml_path(value): index for index, value in existing.items()
    }
    harness_path = str(Path(harness_mod_dir).expanduser().resolve())
    harness_normalized = _normalize_xml_path(harness_path)
    next_index = max(existing, default=-1) + 1
    additions: list[tuple[str, str]] = []
    if ensure_tps_dir is not None and not any(
        _is_tps_mod_path(value) for value in existing.values()
    ):
        additions.append(
            (f"path{next_index}", str(Path(ensure_tps_dir).expanduser().resolve()))
        )
        next_index += 1
    if harness_normalized not in existing_normalized:
        additions.append((f"path{next_index}", harness_path))

    if mods_spans:
        rewritten_mods = _append_tag_attrs(mods_tag, additions)
        start, end = mods_spans[0]
        text = text[:start] + rewritten_mods + text[end:]
    else:
        mods_tag = _append_tag_attrs("<Mods/>", additions)
        missing = missing[:-1] + [mods_tag]

    if missing:
        masked = _xml_comment_mask(text)
        closings = list(re.finditer(r"</Options\s*>", masked))
        if not closings:
            raise OptionsPatchError("Missing </Options> closing tag.")
        insert_at = closings[-1].start()
        block = "".join(f"\n    {snippet}" for snippet in missing) + "\n"
        text = text[:insert_at] + block + text[insert_at:]

    try:
        encoded = text.encode(encoding)
        root = ET.fromstring(encoded)
    except (UnicodeEncodeError, ET.ParseError) as exc:
        raise OptionsPatchError(f"Patched options.xml is not well-formed: {exc}") from exc
    if root.tag != "Options":
        raise OptionsPatchError("options.xml root element is not <Options>.")
    return encoded


def _atomic_write_bytes(path: Path, data: bytes) -> None:
    fd, tmp_name = tempfile.mkstemp(
        prefix=f".{path.name}.", suffix=".e2e.tmp", dir=str(path.parent)
    )
    tmp_path = Path(tmp_name)
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(data)
            handle.flush()
            os.fsync(handle.fileno())
        os.replace(tmp_path, path)
    except BaseException:
        try:
            tmp_path.unlink()
        except OSError:
            pass
        raise


@dataclass(frozen=True)
class OptionsFileBackup:
    path: Path
    original: bytes


@dataclass
class OptionsBackup:
    records: list[OptionsFileBackup] = field(default_factory=list)

    @classmethod
    def capture(cls, paths: Iterable[Path]) -> "OptionsBackup":
        backup = cls()
        seen: set[str] = set()
        for path in paths:
            if not path.is_file():
                continue
            key = os.path.normcase(os.path.realpath(os.fspath(path)))
            if key in seen:
                continue
            seen.add(key)
            backup.records.append(OptionsFileBackup(path, path.read_bytes()))
        return backup

    def patch_all(
        self,
        harness_mod_dir: str | os.PathLike[str],
        ensure_tps_dir: str | os.PathLike[str] | None = None,
    ) -> None:
        for record in self.records:
            patched = patch_options_xml(
                record.original, harness_mod_dir, ensure_tps_dir=ensure_tps_dir
            )
            _atomic_write_bytes(record.path, patched)

    def restore(self) -> list[str]:
        errors: list[str] = []
        for record in self.records:
            try:
                self._restore_record(record)
            except Exception as exc:
                errors.append(str(exc))
        return errors

    @staticmethod
    def _restore_record(record: OptionsFileBackup) -> None:
        last_error: Exception | None = None
        for attempt in range(3):
            try:
                _atomic_write_bytes(record.path, record.original)
                if record.path.read_bytes() == record.original:
                    return
                last_error = E2ERunError(
                    f"Restored bytes differ for {record.path.name}."
                )
            except OSError as exc:
                last_error = exc
                try:
                    record.path.write_bytes(record.original)
                    if record.path.read_bytes() == record.original:
                        return
                except OSError as direct_exc:
                    last_error = direct_exc
            if attempt < 2:
                time.sleep(0.1)
        raise E2ERunError(
            f"Could not restore {record.path.name}: {last_error}"
        ) from last_error

    def all_restored(self) -> bool:
        return all(
            record.path.is_file() and record.path.read_bytes() == record.original
            for record in self.records
        )


# ---------------------------------------------------------------------------
# Local game layout, crash baseline and log verification


@dataclass(frozen=True)
class RuntimeLayout:
    host_root: Path
    sandbox_root: Path

    @classmethod
    def from_environment(cls) -> "RuntimeLayout":
        local = os.environ.get("LOCALAPPDATA", "")
        if not local:
            raise E2ERunError("LOCALAPPDATA is not set.")
        base = Path(local)
        host = base / "KillHouseGames" / "DoorKickers2"
        sandbox = (
            base
            / "Packages"
            / "killhousegames.doorkickers2.sandbox"
            / "AC"
            / "KillHouseGames"
            / "DoorKickers2"
        )
        return cls(host_root=host, sandbox_root=sandbox)

    def options_files(self) -> tuple[Path, Path]:
        return (
            self.host_root / "options.xml",
            self.sandbox_root / "options.xml",
        )

    def dk2ml_dirs(self) -> tuple[Path, Path]:
        return (
            self.host_root / "dk2ml",
            self.sandbox_root / "dk2ml",
        )

    def channel_dirs(self) -> tuple[Path, Path]:
        return (
            self.host_root / "dk2ml" / HARNESS_CHANNEL_NAME,
            self.sandbox_root / "dk2ml" / HARNESS_CHANNEL_NAME,
        )

    def log_files(self) -> tuple[Path, Path]:
        return (
            self.host_root / "dk2ml" / "dk2ml.log",
            self.sandbox_root / "dk2ml" / "dk2ml.log",
        )


def _canonical_path(path: Path) -> str:
    return os.path.normcase(os.path.realpath(os.fspath(path)))


@dataclass
class CrashBaseline:
    directories: dict[str, Path]
    existing: dict[str, set[str]]

    @classmethod
    def capture(cls, layout: RuntimeLayout) -> "CrashBaseline":
        directories: dict[str, Path] = {}
        existing: dict[str, set[str]] = {}
        for directory in layout.dk2ml_dirs():
            key = _canonical_path(directory)
            directories[key] = directory
            existing.setdefault(key, set())
        baseline = cls(directories, existing)
        for key, names in baseline._current().items():
            baseline.existing[key] = names
        return baseline

    def _current(self) -> dict[str, set[str]]:
        current: dict[str, set[str]] = {}
        for key, directory in self.directories.items():
            if not directory.is_dir():
                current[key] = set()
                continue
            try:
                names = {
                    entry.name
                    for entry in directory.glob("dk2ml-crash-*.log")
                    if entry.is_file()
                }
            except OSError:
                names = set()
            current[key] = names
        return current

    def new_files(self) -> list[str]:
        names: list[str] = []
        for key, current in self._current().items():
            for name in sorted(current - self.existing.get(key, set())):
                names.append(name)
        return names


def _clean_stale_channel_files(layout: RuntimeLayout) -> None:
    for channel_dir in layout.channel_dirs():
        if not channel_dir.is_dir():
            continue
        candidates: list[Path] = []
        ready = channel_dir / "ready.json"
        if ready.exists():
            candidates.append(ready)
        candidates.extend(channel_dir.glob("cmd_*.txt"))
        candidates.extend(channel_dir.glob("ack_*.json"))
        candidates.extend(channel_dir.glob("*.tmp"))
        candidates.extend(channel_dir.glob("*.bmp"))
        for candidate in candidates:
            try:
                candidate.unlink()
            except FileNotFoundError:
                pass
            except OSError as exc:
                raise E2ERunError(
                    f"Could not remove stale channel file {candidate.name}: {exc}"
                ) from exc


def _verify_dk2ml_log(
    layout: RuntimeLayout, channel_dir: Path | None, deadline: float
) -> None:
    retry_until = min(deadline, time.monotonic() + 2.0)
    last_missing = ["Tactical Planning Suite initialization", _HARNESS_LOG_MARKER]
    primary_log = (channel_dir.parent / "dk2ml.log") if channel_dir is not None else None
    while True:
        found_any = False
        seen: set[str] = set()
        candidates: list[Path] = []
        if primary_log is not None and primary_log.is_file():
            candidates.append(primary_log)
        else:
            if primary_log is not None:
                candidates.append(primary_log)
            candidates.extend(layout.log_files())
        for log_path in candidates:
            if not log_path.is_file():
                continue
            key = _canonical_path(log_path)
            if key in seen:
                continue
            seen.add(key)
            found_any = True
            try:
                text = log_path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            names_ok = False
            harness_ok = False
            for line in text.splitlines():
                folded = line.casefold()
                if (
                    _TPS_LOG_MARKER.casefold() in folded
                    and ("initializ" in folded or "initialis" in folded)
                ):
                    names_ok = True
                if _HARNESS_LOG_MARKER.casefold() in folded:
                    harness_ok = True
            if names_ok and harness_ok:
                return
            last_missing = []
            if not names_ok:
                last_missing.append("Tactical Planning Suite initialization")
            if not harness_ok:
                last_missing.append(_HARNESS_LOG_MARKER)
        if time.monotonic() >= retry_until:
            if not found_any:
                raise E2ERunError("dk2ml.log was not found in either candidate folder.")
            raise E2ERunError(
                "dk2ml.log verification failed; missing: " + ", ".join(last_missing)
            )
        time.sleep(0.05)


# ---------------------------------------------------------------------------
# Door Kickers 2 discovery without baked-in paths


def _steam_roots_from_registry() -> list[Path]:
    roots: list[Path] = []
    if not IS_WINDOWS:
        return roots
    import winreg

    locations = (
        (winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam"),
        (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam"),
    )
    for hive, key_name in locations:
        try:
            with winreg.OpenKey(hive, key_name) as key:
                for value_name in ("SteamPath", "InstallPath"):
                    try:
                        value, _value_type = winreg.QueryValueEx(key, value_name)
                    except OSError:
                        continue
                    if isinstance(value, str) and value.strip():
                        normalized = value.replace("/", "\\").rstrip("\\")
                        candidate = Path(normalized)
                        if candidate not in roots:
                            roots.append(candidate)
        except OSError:
            continue
    return roots


def detect_steam_game_dir() -> Path | None:
    libraries: list[Path] = []
    for root in _steam_roots_from_registry():
        if root not in libraries:
            libraries.append(root)
        vdf = root / "steamapps" / "libraryfolders.vdf"
        try:
            content = vdf.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        for match in re.finditer(r'"path"\s+"([^"]+)"', content):
            value = (
                match.group(1).replace("\\\\", "\\").replace("/", "\\").rstrip("\\")
            )
            if value:
                library = Path(value)
                if library not in libraries:
                    libraries.append(library)
    for library in libraries:
        candidates = (
            library / "steamapps" / "common" / "DoorKickers2",
            library,
        )
        for candidate in candidates:
            if (candidate / GAME_EXE_NAME).is_file():
                return candidate
    return None


def resolve_game_dir(explicit: str | None) -> Path:
    chosen: Path | None = None
    if explicit and explicit.strip():
        chosen = Path(explicit.strip().strip('"')).expanduser()
    elif os.environ.get("DK2_GAME_DIR", "").strip():
        chosen = Path(os.environ["DK2_GAME_DIR"].strip().strip('"')).expanduser()
    else:
        chosen = detect_steam_game_dir()
    if chosen is None:
        raise E2ERunError(
            "Could not locate DoorKickers2_sandbox.exe. "
            "Pass --game-dir or set DK2_GAME_DIR."
        )
    chosen = chosen.resolve()
    if not (chosen / GAME_EXE_NAME).is_file():
        raise E2ERunError(
            "DoorKickers2_sandbox.exe was not found in the supplied game directory."
        )
    return chosen


# ---------------------------------------------------------------------------
# Harness channel protocol


def _payload(ack: dict[str, Any]) -> dict[str, Any]:
    merged = dict(ack)
    for key in ("result", "data", "payload", "response", "state"):
        nested = ack.get(key)
        if isinstance(nested, dict):
            merged.update(nested)
    return merged


def _is_tps_patched(info: dict[str, Any]) -> bool:
    if info.get("tpsPatched") is True:
        return True
    iat = info.get("iatPatched")
    return isinstance(iat, dict) and iat.get("tps") is True


class HarnessClient:
    def __init__(
        self,
        proc: subprocess.Popen[bytes],
        channel_dir: Path,
        overall_deadline: float,
        ack_timeout: float,
    ) -> None:
        self.proc = proc
        self.channel_dir = channel_dir
        self.overall_deadline = overall_deadline
        self.ack_timeout = ack_timeout
        self.sequence = 0

    def command(
        self,
        line: str,
        *,
        timeout: float | None = None,
        allow_exit: bool = False,
        allow_overrun: bool = False,
    ) -> dict[str, Any]:
        if not line or "\n" in line or "\r" in line:
            raise ValueError("Harness commands must be non-empty single lines.")
        self.sequence += 1
        seq = self.sequence
        base_timeout = (
            self.ack_timeout if timeout is None else min(timeout, self.ack_timeout)
        )
        now = time.monotonic()
        if allow_overrun:
            effective_timeout = base_timeout
        else:
            remaining_overall = self.overall_deadline - now
            if remaining_overall <= 0:
                raise E2ERunError("Overall E2E timeout expired.")
            effective_timeout = min(base_timeout, remaining_overall)
        deadline = now + effective_timeout
        verb = line.split()[0]
        tmp = self.channel_dir / f"cmd_{seq}.txt.tmp"
        final = self.channel_dir / f"cmd_{seq}.txt"
        ack = self.channel_dir / f"ack_{seq}.json"
        try:
            tmp.write_bytes(line.encode("utf-8"))
            os.replace(tmp, final)
        except OSError as exc:
            raise E2ERunError(
                f"Could not write harness command {seq} ({verb}): {exc}"
            ) from exc

        last_decode_error: Exception | None = None
        while True:
            if ack.is_file():
                try:
                    raw_ack = ack.read_text(encoding="utf-8-sig")
                    parsed = json.loads(raw_ack)
                except (OSError, ValueError) as exc:
                    last_decode_error = exc
                else:
                    if not isinstance(parsed, dict):
                        raise E2ERunError(
                            f"Harness acknowledgement {seq} is not a JSON object."
                        )
                    try:
                        ack.unlink()
                    except FileNotFoundError:
                        pass
                    except OSError as exc:
                        raise E2ERunError(
                            f"Could not delete acknowledgement {seq}: {exc}"
                        ) from exc
                    if (
                        parsed.get("ok") is False
                        or parsed.get("success") is False
                        or parsed.get("error")
                    ):
                        detail = parsed.get("error") or parsed.get("message") or "unknown error"
                        raise E2ERunError(
                            f"Harness command {seq} ({verb}) failed: {detail}"
                        )
                    return parsed
            return_code = self.proc.poll()
            if return_code is not None:
                if allow_exit and not ack.is_file():
                    return {"ok": True, "processExited": True}
                raise E2ERunError(
                    f"Game exited with code {return_code} before acknowledging "
                    f"command {seq} ({verb})."
                )
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                suffix = f" Last JSON error: {last_decode_error}" if last_decode_error else ""
                raise E2ERunError(
                    f"Timed out after {effective_timeout:.2f}s waiting for ack_{seq}.json "
                    f"after '{verb}'.{suffix}"
                )
            time.sleep(min(ACK_POLL_SECONDS, remaining))


def _read_json_object(path: Path) -> dict[str, Any] | None:
    try:
        parsed = json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, ValueError):
        return None
    return parsed if isinstance(parsed, dict) else None


def _pid_is_alive(pid: int) -> bool:
    if pid <= 0:
        return False
    if not IS_WINDOWS:
        return True
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.GetExitCodeProcess.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
    kernel32.GetExitCodeProcess.restype = wintypes.BOOL
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL
    h = kernel32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not h:
        return False
    try:
        code = wintypes.DWORD(0)
        if kernel32.GetExitCodeProcess(h, ctypes.byref(code)):
            return code.value == 259  # STILL_ACTIVE
        return False
    finally:
        kernel32.CloseHandle(h)


def _terminate_pid(pid: int) -> None:
    if pid <= 0 or not IS_WINDOWS:
        return
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel32.TerminateProcess.restype = wintypes.BOOL
    kernel32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel32.WaitForSingleObject.restype = wintypes.DWORD
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel32.CloseHandle.restype = wintypes.BOOL
    h = kernel32.OpenProcess(0x0001 | 0x00100000, False, pid)  # TERMINATE | SYNCHRONIZE
    if not h:
        return
    try:
        kernel32.TerminateProcess(h, 1)
        kernel32.WaitForSingleObject(h, 3000)
    finally:
        kernel32.CloseHandle(h)


def _wait_for_ready(
    layout: RuntimeLayout,
    proc: subprocess.Popen[bytes],
    deadline: float,
    launch_wall_time: float,
) -> tuple[Path, dict[str, Any]]:
    while True:
        for channel_dir in layout.channel_dirs():
            ready_path = channel_dir / "ready.json"
            if not ready_path.is_file():
                continue
            try:
                if ready_path.stat().st_mtime < launch_wall_time - 2.0:
                    continue
            except OSError:
                continue
            info = _read_json_object(ready_path)
            if info is not None and info.get("ready") is True:
                reported_pid = info.get("pid")
                # DoorKickers2_sandbox.exe spawns the AppContainer child DoorKickers2.exe,
                # so ready.json carries the child PID rather than proc.pid.
                if reported_pid is not None and not _pid_is_alive(int(reported_pid)):
                    continue
                return channel_dir, info
        return_code = proc.poll()
        if return_code is not None:
            raise E2ERunError(
                f"Game exited with code {return_code} before harness ready.json appeared."
            )
        if time.monotonic() >= deadline:
            raise E2ERunError(
                "Harness did not publish ready.json within the startup timeout."
            )
        time.sleep(READY_POLL_SECONDS)


def _wait_for_tps_patched(
    client: HarnessClient,
    startup_deadline: float,
) -> dict[str, Any]:
    while True:
        remaining = startup_deadline - time.monotonic()
        if remaining <= 0:
            raise E2ERunError(
                "Harness did not report tpsPatched=true within the startup timeout."
            )
        state = _payload(client.command("state", timeout=remaining))
        if _is_tps_patched(state):
            return state
        return_code = client.proc.poll()
        if return_code is not None:
            raise E2ERunError(
                f"Game exited with code {return_code} before tpsPatched became true."
            )
        time.sleep(0.05)


# ---------------------------------------------------------------------------
# Screenshot validation and optional BMP -> PNG conversion


def _bmp_dimensions(path: Path) -> tuple[int, int]:
    try:
        with path.open("rb") as handle:
            header = handle.read(26)
    except OSError as exc:
        raise E2ERunError(f"Could not read captured bitmap: {exc}") from exc
    if len(header) < 26 or header[:2] != b"BM":
        raise E2ERunError("Harness capture is not a valid BMP file.")
    width = int.from_bytes(header[18:22], "little", signed=True)
    height = int.from_bytes(header[22:26], "little", signed=True)
    if width <= 0 or height == 0:
        raise E2ERunError("Harness capture has invalid BMP dimensions.")
    return width, abs(height)


def _save_shot(
    channel_dir: Path,
    out_dir: Path,
    basename: str,
    ack: dict[str, Any],
) -> dict[str, Any]:
    if not basename.lower().endswith(".bmp") or Path(basename).name != basename:
        raise ValueError("Screenshot basenames must be plain .bmp names.")
    source = channel_dir / basename
    if not source.is_file():
        reported = ack.get("file")
        if isinstance(reported, str) and reported.strip():
            reported_name = reported.strip()
            if (
                Path(reported_name).name == reported_name
                and reported_name.lower().endswith(".bmp")
            ):
                candidate = (channel_dir / reported_name).resolve()
                if (
                    candidate.parent == channel_dir.resolve()
                    and candidate.is_file()
                ):
                    source = candidate
    if not source.is_file():
        raise E2ERunError(f"Harness did not write the expected capture {basename}.")

    try:
        width = int(ack.get("width"))
        height = int(ack.get("height"))
        mean_luma = float(ack.get("meanLuma"))
    except (TypeError, ValueError) as exc:
        raise E2ERunError(
            f"Harness capture {basename} is missing numeric width/height/meanLuma."
        ) from exc
    if isinstance(ack.get("width"), bool) or isinstance(ack.get("height"), bool):
        raise E2ERunError(f"Harness capture {basename} has invalid dimensions.")
    if isinstance(ack.get("meanLuma"), bool) or not math.isfinite(mean_luma):
        raise E2ERunError(f"Harness capture {basename} has invalid meanLuma.")
    actual_width, actual_height = _bmp_dimensions(source)
    if (actual_width, actual_height) != (width, height):
        raise E2ERunError(
            f"Harness capture {basename} header is {actual_width}x{actual_height}, "
            f"but ack reports {width}x{height}."
        )
    if width < MIN_SHOT_WIDTH or height < MIN_SHOT_HEIGHT:
        raise E2ERunError(
            f"Harness capture {basename} is too small: {width}x{height}."
        )
    if mean_luma <= MIN_MEAN_LUMA:
        raise E2ERunError(
            f"Harness capture {basename} is black or blank "
            f"(meanLuma={mean_luma:.3f}, need > {MIN_MEAN_LUMA})."
        )

    out_dir.mkdir(parents=True, exist_ok=True)
    stem = Path(basename).stem
    saved_path: Path
    converted_to_png = False
    try:
        from PIL import Image  # type: ignore[import-not-found]
    except ImportError:
        Image = None  # type: ignore[assignment]
    if Image is not None:
        saved_path = out_dir / f"{stem}.png"
        try:
            with Image.open(source) as image:
                image.load()
                image.save(saved_path, format="PNG")
            converted_to_png = True
        except Exception as exc:
            try:
                saved_path.unlink()
            except OSError:
                pass
            raise E2ERunError(
                f"Pillow failed to convert {basename} to PNG: {exc}"
            ) from exc
    else:
        saved_path = out_dir / basename
        shutil.copy2(source, saved_path)
    if not saved_path.is_file() or saved_path.stat().st_size == 0:
        raise E2ERunError(f"Screenshot output was not saved for {basename}.")

    return {
        "name": stem,
        "file": str(saved_path.resolve()),
        "format": "png" if converted_to_png else "bmp",
        "width": width,
        "height": height,
        "meanLuma": mean_luma,
        "source": basename,
    }


# ---------------------------------------------------------------------------
# Scenario execution and report generation


def _elapsed_ms(started: float) -> float:
    return round((time.perf_counter() - started) * 1000.0, 2)


def _run_check(
    steps: list[dict[str, Any]],
    name: str,
    action: Callable[[], Any],
) -> Any:
    started = time.perf_counter()
    try:
        result = action()
    except Exception as exc:
        steps.append(
            {
                "name": name,
                "ok": False,
                "error": str(exc),
                "durationMs": _elapsed_ms(started),
            }
        )
        raise
    steps.append({"name": name, "ok": True, "durationMs": _elapsed_ms(started)})
    return result


def _send(
    steps: list[dict[str, Any]],
    client: HarnessClient,
    line: str,
    **kwargs: Any,
) -> dict[str, Any]:
    started = time.perf_counter()
    try:
        ack = client.command(line, **kwargs)
    except Exception as exc:
        steps.append(
            {
                "name": line,
                "ok": False,
                "error": str(exc),
                "durationMs": _elapsed_ms(started),
            }
        )
        raise
    steps.append({"name": line, "ok": True, "durationMs": _elapsed_ms(started)})
    return _payload(ack)


def _send_wait(
    steps: list[dict[str, Any]], client: HarnessClient, count: int
) -> None:
    _send(steps, client, f"wait_frames {count}")


def _capture(
    steps: list[dict[str, Any]],
    client: HarnessClient,
    shots: list[dict[str, Any]],
    out_dir: Path,
    filename: str,
) -> None:
    ack = _send(steps, client, f"shot {filename}")
    shot = _run_check(
        steps,
        f"visual sanity + save {filename}",
        lambda: _save_shot(client.channel_dir, out_dir, filename, ack),
    )
    shots.append(shot)


def _execute_scenario(
    scenario: str,
    steps: list[dict[str, Any]],
    shots: list[dict[str, Any]],
    client: HarnessClient,
    out_dir: Path,
) -> dict[str, Any] | None:
    _send_wait(steps, client, 30)
    _capture(steps, client, shots, out_dir, "01_main_menu.bmp")
    _send(steps, client, "click 0.50 0.59")
    _send_wait(steps, client, 35)
    _capture(steps, client, shots, out_dir, "02_missions.bmp")
    _send(steps, client, "click 0.40 0.45")
    _send_wait(steps, client, 90)
    _capture(steps, client, shots, out_dir, "03_briefing.bmp")

    if scenario == "smoke":
        _send(steps, client, "key 0x78")
        _send_wait(steps, client, 15)
        _capture(steps, client, shots, out_dir, "04_f9_panel.bmp")
        _send(steps, client, "key 0x78")
        return None

    if scenario != "v125":
        raise E2ERunError(f"Unsupported scenario: {scenario}")

    _send(steps, client, "click 0.50 0.955")
    _send_wait(steps, client, 35)
    _capture(steps, client, shots, out_dir, "03_planning.bmp")
    _send(steps, client, "mod_click 0x12 0.71 0.30 left")
    _send(steps, client, "mod_click 0x12 0.76 0.30 left")
    _send_wait(steps, client, 15)
    _send(steps, client, "chord 0x11 0x47")
    _send_wait(steps, client, 10)
    _capture(steps, client, shots, out_dir, "04_ctrl_g_split.bmp")
    _send(steps, client, "drag 0.650 0.448 0.520 0.448 16 left")
    _send_wait(steps, client, 20)
    _send(steps, client, "chord 0x11 0x47")
    _send_wait(steps, client, 10)
    _capture(steps, client, shots, out_dir, "05_ctrl_g_merge.bmp")
    _send(steps, client, "key 0x78")
    _send_wait(steps, client, 15)
    _capture(steps, client, shots, out_dir, "06_f9_panel.bmp")
    final_state = _send(steps, client, "state")
    return final_state


def _validate_final_state(state: dict[str, Any]) -> None:
    frame = state.get("frame")
    if isinstance(frame, bool) or not isinstance(frame, (int, float)) or frame <= 0:
        raise E2ERunError(f"Final harness state has invalid frame: {frame!r}.")
    if not _is_tps_patched(state):
        raise E2ERunError("Final harness state does not report tpsPatched=true.")


def _terminate_process(
    proc: subprocess.Popen[bytes], *, quit_sent: bool = True
) -> dict[str, Any]:
    if proc.poll() is not None:
        return {"method": "already_exited", "exitCode": proc.returncode}
    if quit_sent:
        try:
            proc.wait(timeout=8.0)
            return {"method": "quit", "exitCode": proc.returncode}
        except subprocess.TimeoutExpired:
            pass
    try:
        proc.terminate()
        proc.wait(timeout=3.0)
        return {"method": "terminated", "exitCode": proc.returncode}
    except (subprocess.TimeoutExpired, OSError):
        pass
    try:
        proc.kill()
        proc.wait(timeout=3.0)
        return {"method": "killed", "exitCode": proc.returncode}
    except (subprocess.TimeoutExpired, OSError) as exc:
        return {"method": "failed", "error": str(exc), "exitCode": proc.poll()}


def _write_report(path: Path, report: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    os.replace(tmp, path)


def _log(message: str) -> None:
    print(f"[e2e] {message}", flush=True)


def run_e2e(
    game_dir_arg: str | None,
    harness_mod_dir_arg: str,
    out_dir_arg: str,
    scenario: str,
    timeout: float = DEFAULT_RUN_TIMEOUT_SECONDS,
    ack_timeout: float = DEFAULT_ACK_TIMEOUT_SECONDS,
    assert_cursor_still: bool = False,
) -> int:
    started = time.monotonic()
    deadline = started + timeout
    out_dir = Path(out_dir_arg).expanduser().resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report_path = out_dir / "e2e_report.json"
    steps: list[dict[str, Any]] = []
    shots: list[dict[str, Any]] = []
    report: dict[str, Any] = {
        "passed": False,
        "scenario": scenario,
        "cloakMode": None,
        "shots": shots,
        "newCrashCount": 0,
        "zeroMouseTouch": True,
        "durationSec": 0.0,
        "steps": steps,
    }
    guard = HostGuard()
    backup = OptionsBackup()
    baseline: CrashBaseline | None = None
    layout: RuntimeLayout | None = None
    proc: subprocess.Popen[bytes] | None = None
    client: HarnessClient | None = None
    ready_info: dict[str, Any] = {}
    cleanup_errors: list[str] = []

    try:
        game_dir = resolve_game_dir(game_dir_arg)
        harness_dir = Path(harness_mod_dir_arg).expanduser().resolve()
        if not harness_dir.is_dir():
            raise E2ERunError("The harness mod staging directory does not exist.")
        layout = RuntimeLayout.from_environment()
        report["harnessMod"] = {
            "modXml": (harness_dir / "mod.xml").is_file(),
            "nativeDll": (harness_dir / "native" / HARNESS_DLL_NAME).is_file(),
        }

        guard.capture_initial_desktop()
        baseline = CrashBaseline.capture(layout)
        _clean_stale_channel_files(layout)
        backup = OptionsBackup.capture(layout.options_files())
        report["optionsFilesPatched"] = len(backup.records)
        if not backup.records:
            raise E2ERunError(
                "No Door Kickers 2 options.xml was found to configure the E2E harness."
            )
        ensure_tps = layout.host_root / "mods_upload" / "tactical_planning_suite"
        tps_dir: Path | None = ensure_tps if ensure_tps.is_dir() else None
        backup.patch_all(harness_dir, ensure_tps_dir=tps_dir)
        _log(f"Launching sandbox for scenario '{scenario}'...")
        launch_wall_time = time.time()
        proc = guard.launch(game_dir)
        _log(f"Sandbox launched (pid {proc.pid}); waiting for harness ready.json...")

        startup_deadline = min(
            deadline, time.monotonic() + READY_TIMEOUT_SECONDS
        )
        startup_started = time.perf_counter()
        try:
            channel_dir, ready_info = _wait_for_ready(
                layout, proc, startup_deadline, launch_wall_time
            )
            client = HarnessClient(
                proc, channel_dir, overall_deadline=deadline, ack_timeout=ack_timeout
            )
            startup_state = _wait_for_tps_patched(client, startup_deadline)
        except Exception as exc:
            steps.append(
                {
                    "name": "startup: ready.json + state.tpsPatched",
                    "ok": False,
                    "error": str(exc),
                    "durationMs": _elapsed_ms(startup_started),
                }
            )
            raise
        steps.append(
            {
                "name": "startup: ready.json + state.tpsPatched",
                "ok": True,
                "durationMs": _elapsed_ms(startup_started),
            }
        )
        report["ready"] = {
            "pid": ready_info.get("pid"),
            "width": ready_info.get("width"),
            "height": ready_info.get("height"),
            "cloakMode": ready_info.get("cloakMode"),
            "iatPatched": ready_info.get("iatPatched"),
            "exePatched": ready_info.get("exePatched"),
            "dk2mlPatched": ready_info.get("dk2mlPatched"),
            "tpsPatched": _is_tps_patched(startup_state),
        }
        _run_check(
            steps,
            "verify dk2ml.log init markers",
            lambda: _verify_dk2ml_log(layout, channel_dir, deadline),
        )
        _log(
            f"Harness ready (cloakMode={ready_info.get('cloakMode', 'unknown')}); "
            "running scenario..."
        )

        final_state = _execute_scenario(scenario, steps, shots, client, out_dir)
        if scenario == "v125":
            if final_state is None:
                raise E2ERunError("v125 scenario did not return final harness state.")
            _run_check(
                steps,
                "final state: frame > 0 and tpsPatched == true",
                lambda: _validate_final_state(final_state),
            )

            def check_no_new_crashes() -> None:
                new_files = baseline.new_files() if baseline is not None else []
                if new_files:
                    raise E2ERunError(
                        f"Detected {len(new_files)} new dk2ml-crash-*.log file(s): "
                        + ", ".join(new_files)
                    )

            _run_check(steps, "zero new dk2ml-crash-*.log files", check_no_new_crashes)
        report["cloakMode"] = (
            (final_state or {}).get("cloakMode")
            or ready_info.get("cloakMode")
            or startup_state.get("cloakMode")
            or "unknown"
        )
        report["finalState"] = final_state or startup_state
        report["passed"] = True
    except Exception as exc:
        report["passed"] = False
        report["error"] = str(exc)
    finally:
        quit_sent = False
        if proc is not None:
            if client is not None and proc.poll() is None:
                try:
                    _send(
                        steps,
                        client,
                        "quit",
                        timeout=min(ack_timeout, 3.0),
                        allow_exit=True,
                        allow_overrun=True,
                    )
                    quit_sent = True
                except Exception as exc:
                    report["quitWarning"] = str(exc)
            shutdown = _terminate_process(proc, quit_sent=quit_sent)
            child_pid = ready_info.get("pid")
            if isinstance(child_pid, int) and child_pid != proc.pid and _pid_is_alive(child_pid):
                _terminate_pid(child_pid)
            report["shutdown"] = shutdown
            if shutdown.get("method") == "failed":
                cleanup_errors.append("Could not terminate the sandbox process cleanly.")
        guard.stop_watcher()
        guard.capture_final_desktop()
        guard_summary = guard.summary()
        report["windowGuard"] = guard_summary
        report["initialCursor"] = guard_summary.get("initialCursor")
        report["finalCursor"] = guard_summary.get("finalCursor")
        report["cursorDelta"] = guard_summary.get("cursorDelta")
        if assert_cursor_still:
            delta = guard_summary.get("cursorDelta")
            if not isinstance(delta, dict) or delta.get("dx") != 0 or delta.get("dy") != 0:
                cleanup_errors.append(
                    f"--assert-cursor-still failed: cursorDelta={delta!r}"
                )
        restore_errors = backup.restore()
        if restore_errors:
            cleanup_errors.extend(restore_errors)
        try:
            restored_ok = backup.all_restored()
        except OSError as exc:
            cleanup_errors.append(f"Could not verify options.xml restoration: {exc}")
            restored_ok = False
        report["optionsRestored"] = restored_ok and not restore_errors
        if not report["optionsRestored"] and not restore_errors:
            cleanup_errors.append("options.xml restoration could not be verified.")
        report["zeroMouseTouch"] = guard.physical_input_calls == 0
        report["physicalInputCalls"] = guard.physical_input_calls
        if baseline is not None:
            try:
                new_files = baseline.new_files()
            except OSError as exc:
                new_files = []
                cleanup_errors.append(f"Could not count new crash logs: {exc}")
            report["newCrashCount"] = len(new_files)
            if new_files:
                report["newCrashLogs"] = new_files
                if report["passed"]:
                    cleanup_errors.append(
                        f"Detected {len(new_files)} new dk2ml crash log(s) before exit."
                    )
        if cleanup_errors:
            report["passed"] = False
            existing = report.get("error")
            report["error"] = "; ".join(
                ([existing] if existing else []) + cleanup_errors
            )
        report["durationSec"] = round(time.monotonic() - started, 3)
        try:
            _write_report(report_path, report)
        except OSError as exc:
            print(f"[e2e] Could not write report: {exc}", file=sys.stderr)
            cleanup_errors.append(str(exc))
            report["passed"] = False
        _log(
            f"Finished: passed={report['passed']} durationSec={report['durationSec']} "
            f"optionsRestored={report['optionsRestored']} "
            f"newCrashCount={report['newCrashCount']}"
        )

    if report.get("passed") is True and not cleanup_errors:
        return 0
    if report.get("error"):
        print(f"[e2e] FAILED: {report['error']}", file=sys.stderr)
    return 1


def _build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Zero-disturbance host-side Door Kickers 2 E2E runner."
    )
    parser.add_argument(
        "--game-dir",
        default=None,
        help="Game folder (default: DK2_GAME_DIR, then Steam registry detection).",
    )
    parser.add_argument(
        "--harness-mod-dir",
        required=True,
        help="Staged harness mod folder containing mod.xml and native DLL.",
    )
    parser.add_argument(
        "--out-dir",
        required=True,
        help="Directory for screenshots and e2e_report.json.",
    )
    parser.add_argument(
        "--scenario",
        choices=("smoke", "v125"),
        required=True,
        help="Scenario to execute.",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=DEFAULT_RUN_TIMEOUT_SECONDS,
        help="Overall scenario timeout in seconds (default: 45).",
    )
    parser.add_argument(
        "--ack-timeout",
        type=float,
        default=DEFAULT_ACK_TIMEOUT_SECONDS,
        help="Per-command acknowledgement timeout in seconds (default: 15).",
    )
    parser.add_argument(
        "--assert-cursor-still",
        action="store_true",
        help="Fail if GetCursorPos changed between start and end (for unattended runs).",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = _build_parser()
    args = parser.parse_args(argv)
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("--timeout must be a positive finite number")
    if not math.isfinite(args.ack_timeout) or args.ack_timeout <= 0:
        parser.error("--ack-timeout must be a positive finite number")
    return run_e2e(
        game_dir_arg=args.game_dir,
        harness_mod_dir_arg=args.harness_mod_dir,
        out_dir_arg=args.out_dir,
        scenario=args.scenario,
        timeout=args.timeout,
        ack_timeout=args.ack_timeout,
        assert_cursor_still=args.assert_cursor_still,
    )


if __name__ == "__main__":
    sys.exit(main())
