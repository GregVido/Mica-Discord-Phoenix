"""Preview Mica Discord Phoenix profiles on the verified Windows client."""

import argparse
import colorsys
import ctypes
import hashlib
import json
import os
from pathlib import Path
from queue import Empty, Queue
import re
import shutil
import subprocess
import tempfile
from threading import Event, Thread
import time
from ctypes import wintypes as w
from uuid import UUID


BACKDROPS = {"acrylic": 3, "mica": 2, "mica-alt": 4, "solid": 1}
AREAS = {
    "Window": ("Window base", "#17131B", 28),
    "Title": ("Title bar and header", "#211923", 48),
    "Servers": ("Server rail", "#1D1620", 46),
    "Channels": ("Channel and DM list", "#211923", 48),
    "Chat": ("Main content", "#241B26", 52),
    "Members": ("Members and profile", "#211923", 60),
    "Composer": ("Message composer", "#302435", 80),
    "Account": ("Account and voice controls", "#2C2231", 76),
    "Controls": ("Cards and controls", "#382A3B", 88),
}
PHOENIX_HASH = "fac6bd3e5632a0a7f4cd810a9b1db23590eda81123a78bdd0446c4794746d1bc"
SCRIPT = Path(__file__).with_name("phoenix-composition.wds").resolve()
STYLE_SCRIPT = SCRIPT.with_name("phoenix-style.js")
PROJECT = SCRIPT.parent.parent
PROFILE = PROJECT / "local-profile.json"
HWND_PATTERN = re.compile(r"^GPUI HWND=([0-9a-f]+)", re.IGNORECASE)


class Margins(ctypes.Structure):
    _fields_ = [(name, ctypes.c_int) for name in ("left", "right", "top", "bottom")]


def windows_function(library, name, result, *arguments):
    function = getattr(library, name)
    function.restype = result
    function.argtypes = arguments
    return function


def hdr_is_active(hwnd=None):
    """Query the DXGI output for the Phoenix window or the primary display."""
    dxgi = ctypes.WinDLL("dxgi")
    user32 = ctypes.WinDLL("user32")
    if hwnd:
        monitor_from_window = windows_function(user32, "MonitorFromWindow", w.HANDLE,
                                               w.HWND, w.DWORD)
        monitor = monitor_from_window(hwnd, 2)
    else:
        monitor_from_point = windows_function(user32, "MonitorFromPoint", w.HANDLE,
                                              w.POINT, w.DWORD)
        monitor = monitor_from_point(w.POINT(0, 0), 1)

    class OutputDescription(ctypes.Structure):
        _fields_ = [
            ("name", w.WCHAR * 32), ("rect", w.RECT), ("attached", w.BOOL),
            ("rotation", ctypes.c_uint), ("monitor", w.HANDLE),
            ("bits", ctypes.c_uint), ("color_space", ctypes.c_uint),
            ("primaries_and_luminance", ctypes.c_float * 11),
        ]

    pointer = ctypes.c_void_p

    def guid(value):
        return (ctypes.c_byte * 16).from_buffer_copy(UUID(value).bytes_le)

    def method(obj, index, result, *arguments):
        vtable = ctypes.cast(obj, ctypes.POINTER(ctypes.POINTER(pointer)))[0]
        return ctypes.WINFUNCTYPE(result, pointer, *arguments)(vtable[index])

    def release(obj):
        method(obj, 2, w.ULONG)(obj)

    create_factory = windows_function(dxgi, "CreateDXGIFactory1", w.LONG,
                                      pointer, ctypes.POINTER(pointer))
    factory = pointer()
    if create_factory(guid("770aae78-f26f-4dba-a829-253c83d1b387"), ctypes.byref(factory)) < 0:
        return None
    try:
        for i in range(32):
            adapter = pointer()
            enum_adapter = method(factory, 12, w.LONG, w.UINT, ctypes.POINTER(pointer))
            if enum_adapter(factory, i, ctypes.byref(adapter)) < 0:
                break
            try:
                for j in range(32):
                    output = pointer()
                    enum_output = method(adapter, 7, w.LONG, w.UINT, ctypes.POINTER(pointer))
                    if enum_output(adapter, j, ctypes.byref(output)) < 0:
                        break
                    try:
                        output6 = pointer()
                        query = method(output, 0, w.LONG, pointer, ctypes.POINTER(pointer))
                        if query(output, guid("068346e8-aaec-4b84-add7-137f513f77a1"),
                                 ctypes.byref(output6)) < 0:
                            continue
                        try:
                            desc = OutputDescription()
                            describe = method(output6, 27, w.LONG, ctypes.POINTER(OutputDescription))
                            if describe(output6, ctypes.byref(desc)) >= 0 and desc.monitor == monitor:
                                return desc.color_space == 12
                        finally:
                            release(output6)
                    finally:
                        release(output)
            finally:
                release(adapter)
    finally:
        release(factory)
    return None


def verify_window(hwnd, phoenix):
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    window_pid = windows_function(user32, "GetWindowThreadProcessId", w.DWORD,
                                  w.HWND, ctypes.POINTER(w.DWORD))
    open_process = windows_function(kernel32, "OpenProcess", w.HANDLE, w.DWORD,
                                    w.BOOL, w.DWORD)
    query_image = windows_function(kernel32, "QueryFullProcessImageNameW", w.BOOL,
                                   w.HANDLE, w.DWORD, w.LPWSTR, ctypes.POINTER(w.DWORD))
    close_handle = windows_function(kernel32, "CloseHandle", w.BOOL, w.HANDLE)
    pid = w.DWORD()
    if not window_pid(hwnd, ctypes.byref(pid)):
        raise ctypes.WinError(ctypes.get_last_error())
    process = open_process(0x1000, False, pid.value)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not process:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        name = ctypes.create_unicode_buffer(32768)
        length = w.DWORD(len(name))
        if not query_image(process, 0, name, ctypes.byref(length)):
            raise ctypes.WinError(ctypes.get_last_error())
        if Path(name.value).resolve() != phoenix:
            raise RuntimeError("La fenêtre signalée ne correspond pas au binaire Phoenix.")
    finally:
        close_handle(process)


def apply_backdrop(hwnd, phoenix, backdrop, extend_frame=True):
    verify_window(hwnd, phoenix)
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    dwmapi = ctypes.WinDLL("dwmapi")
    extend = windows_function(dwmapi, "DwmExtendFrameIntoClientArea", ctypes.c_long,
                              w.HWND, ctypes.POINTER(Margins))
    set_attribute = windows_function(dwmapi, "DwmSetWindowAttribute", ctypes.c_long,
                                     w.HWND, w.DWORD, ctypes.c_void_p, w.DWORD)
    get_style = windows_function(user32, "GetWindowLongPtrW", ctypes.c_ssize_t,
                                 w.HWND, ctypes.c_int)
    set_style = windows_function(user32, "SetWindowLongPtrW", ctypes.c_ssize_t,
                                 w.HWND, ctypes.c_int, ctypes.c_ssize_t)
    refresh = windows_function(user32, "SetWindowPos", w.BOOL, w.HWND, w.HWND,
                               ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                               w.UINT)

    if extend_frame:
        result = extend(hwnd, ctypes.byref(Margins(-1, -1, -1, -1)))
        if result < 0:
            raise OSError(f"DwmExtendFrameIntoClientArea failed (0x{result & 0xFFFFFFFF:08X}).")

        style = get_style(hwnd, -16)  # GWL_STYLE
        ctypes.set_last_error(0)
        previous_style = set_style(hwnd, -16, style & ~0x00C00000)  # WS_CAPTION
        if not previous_style and ctypes.get_last_error():
            raise ctypes.WinError(ctypes.get_last_error())
        if not refresh(hwnd, None, 0, 0, 0, 0, 0x37):
            raise ctypes.WinError(ctypes.get_last_error())

    for attribute, value in [(20, 1), (38, backdrop)]:
        parameter = ctypes.c_int(value)
        result = set_attribute(hwnd, attribute, ctypes.byref(parameter), ctypes.sizeof(parameter))
        if result < 0:
            raise OSError(f"DwmSetWindowAttribute({attribute}) failed (0x{result & 0xFFFFFFFF:08X}).")


def find_cdb():
    if command := shutil.which("cdb.exe"):
        return Path(command)

    windows_apps = Path(os.environ["ProgramFiles"]) / "WindowsApps"
    known_cdb = (windows_apps / "Microsoft.WinDbg_1.2612.1001.0_x64__8wekyb3d8bbwe"
                 / "amd64" / "cdb.exe")
    if known_cdb.is_file():
        return known_cdb

    packages = subprocess.run(
        ["powershell.exe", "-NoProfile", "-Command",
         "(Get-AppxPackage -Name Microsoft.WinDbg).InstallLocation"],
        capture_output=True, text=True, timeout=15, check=False,
        creationflags=subprocess.CREATE_NO_WINDOW,
    )
    for line in packages.stdout.splitlines():
        package = Path(line.strip())
        if package.is_absolute() and (package / "amd64" / "cdb.exe").is_file():
            return package / "amd64" / "cdb.exe"
    raise FileNotFoundError("cdb.exe est introuvable. Indique son chemin avec --cdb.")


def defaults():
    return {"backdrop": "acrylic", "hdr": "auto",
            "areas": {area: {"color": color, "opacity": opacity}
                      for area, (_, color, opacity) in AREAS.items()}}


def atomic_json(path, data):
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent,
                                     prefix=".profile-", delete=False) as handle:
        staged = Path(handle.name)
        json.dump(data, handle, separators=(",", ":"))
        handle.write("\n")
    try:
        os.replace(staged, path)
    finally:
        staged.unlink(missing_ok=True)


def normalize(config):
    template = defaults()
    if not isinstance(config, dict):
        return template
    backdrop = config.get("backdrop")
    hdr = config.get("hdr")
    if isinstance(backdrop, str) and backdrop in BACKDROPS:
        template["backdrop"] = backdrop
    if isinstance(hdr, str) and hdr in {"auto", "solid", "experimental"}:
        template["hdr"] = hdr
    settings_areas = config.get("areas")
    if not isinstance(settings_areas, dict):
        return template
    for area, choice in template["areas"].items():
        candidate = settings_areas.get(area)
        if not isinstance(candidate, dict):
            continue
        color = candidate.get("color")
        if isinstance(color, str) and re.fullmatch(r"#[a-fA-F0-9]{6}", color):
            choice["color"] = color.upper()
        opacity = candidate.get("opacity")
        if type(opacity) is int:
            choice["opacity"] = max(0, min(opacity, 100))
    return template


def write_debug_profile(path, config, scale, opaque=False):
    palette = {}
    for area, style in config["areas"].items():
        red, green, blue = bytes.fromhex(style["color"][1:])
        hue, lightness, saturation = colorsys.rgb_to_hls(red / 255, green / 255, blue / 255)
        palette[area] = [hue, saturation, lightness, style["opacity"] / 100]
    atomic_json(path, {"scale": scale, "palette": palette, "opaque": opaque})


def read_debugger_output(stream, events):
    with stream:
        for line in stream:
            if line.startswith(("GPUI HWND=", "BLOCK PHOENIX ROOT:", "PALETTE READY",
                                "PALETTE ERROR", "Unable to load script", "Couldn't resolve error")):
                events.put(line.strip())
    events.put(None)


def wait_for_render(events, stop, opaque=False):
    hwnd = None
    lower_root_hidden = False
    deadline = time.monotonic() + 90
    while (remaining := deadline - time.monotonic()) > 0 and not stop.is_set():
        try:
            event = events.get(timeout=min(remaining, 0.25))
        except Empty:
            continue
        if event is None:
            raise RuntimeError("Phoenix exited before rendering. Close any existing Phoenix instance.")
        if event.startswith(("PALETTE ERROR", "Unable to load script", "Couldn't resolve error")):
            raise RuntimeError(event)
        if window := HWND_PATTERN.match(event):
            hwnd = int(window[1], 16)
            lower_root_hidden = False
        elif event.startswith("BLOCK PHOENIX ROOT:"):
            lower_root_hidden = True
        elif hwnd and (opaque or lower_root_hidden) and event.startswith("PALETTE READY"):
            return hwnd
    if not stop.is_set():
        raise TimeoutError("No compatible dark Phoenix scene appeared within 90 seconds.")
    return None


def resolve_phoenix(path):
    phoenix = path
    if phoenix is None:
        local = Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData" / "Local"))
        discord = local / "Discord"
        builds = []
        for folder in discord.glob("phoenix-*"):
            match = re.fullmatch(r"phoenix-(\d+)\.(\d+)\.(\d+)", folder.name)
            executable = folder / "Discord.exe"
            if match and executable.is_file():
                version = tuple(map(int, match.groups()))
                builds.append((version, executable))
        if not builds:
            raise FileNotFoundError(f"No installed Discord Phoenix build was found in {discord}.")
        _, phoenix = max(builds, key=lambda build: build[0])
    phoenix = phoenix.resolve(strict=True)
    with phoenix.open("rb") as binary:
        if hashlib.file_digest(binary, "sha256").hexdigest() != PHOENIX_HASH:
            raise ValueError(f"Unsupported Phoenix build in {phoenix.parent.name}. "
                             "This launcher supports Phoenix 2.0.101321 x64.")
    return phoenix


def run_preview(args, settings, stop, status, changes=None):
    phoenix = resolve_phoenix(args.phoenix)
    backdrop = settings["backdrop"]
    hdr_protected = settings["hdr"] == "auto" and hdr_is_active() is not False
    opaque = backdrop == "solid" or settings["hdr"] == "solid" or hdr_protected
    cdb = args.cdb or find_cdb()
    symbols = (Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData" / "Local"))
               / "Mica Discord Phoenix" / "symbols")
    symbol_path = f"srv*{symbols}*https://msdl.microsoft.com/download/symbols"
    status("Starting Phoenix with HDR text protection…" if hdr_protected else
           f"Starting Phoenix with {'an opaque palette' if opaque else backdrop}…")
    with tempfile.TemporaryDirectory(prefix="phoenix-mica-", ignore_cleanup_errors=True) as workdir:
        config = Path(workdir) / "palette.json"
        script = Path(workdir) / "session.wds"
        write_debug_profile(config, settings, 1, opaque)
        script.write_text(
            f'.scriptload "{STYLE_SCRIPT}"\n'
            f'dx @$scriptContents.configure({json.dumps(str(config))})\n'
            f'r @$t19 = {int(opaque)}\n'
            + SCRIPT.read_text(encoding="utf-8"), encoding="utf-8",
        )
        debugger = subprocess.Popen(
            [str(cdb), "-G", "-y", symbol_path, "-cf", str(script), str(phoenix)],
            cwd=phoenix.parent, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, text=True, errors="replace",
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        events = Queue()
        Thread(target=read_debugger_output, args=(debugger.stdout, events), daemon=True).start()
        try:
            hwnd = wait_for_render(events, stop, opaque)
            if not hwnd:
                return 0
            if not opaque and settings["hdr"] == "auto" and hdr_is_active(hwnd) is not False:
                raise RuntimeError("Phoenix opened on an HDR display. Select Solid to use its colors there.")
            dpi = windows_function(ctypes.WinDLL("user32"), "GetDpiForWindow", w.UINT, w.HWND)
            scale = max(dpi(hwnd), 96) / 96
            write_debug_profile(config, settings, scale, opaque)
            if not opaque:
                apply_backdrop(hwnd, phoenix, BACKDROPS[backdrop])
            status("HDR protection active · Colors applied with opaque surfaces." if hdr_protected else
                   "Solid palette active." if opaque else f"{backdrop.title()} active · Palette applied.")
            while not stop.wait(0.10) and debugger.poll() is None:
                if changes is None:
                    continue
                try:
                    updated = changes.get_nowait()
                except Empty:
                    continue
                if ((updated["backdrop"] == "solid") != (backdrop == "solid") or
                        updated["hdr"] != settings["hdr"]):
                    status("Restart Discord to apply the new HDR or Solid setting.")
                    continue
                write_debug_profile(config, updated, scale, opaque)
                if not opaque:
                    apply_backdrop(hwnd, phoenix, BACKDROPS[updated["backdrop"]], extend_frame=False)
                status("HDR protection active · Colors updated." if hdr_protected else
                       "Solid palette updated." if opaque else f'{updated["backdrop"].title()} active · Palette applied.')
            return debugger.returncode or 0
        finally:
            if debugger.poll() is None:
                debugger.terminate()
                debugger.wait(timeout=10)


def load_profile(path):
    if path.exists():
        return normalize(json.loads(path.read_text(encoding="utf-8-sig")))
    return defaults()


def watch_profile(path, settings, stop, changes):
    active = settings
    last_modified = None
    while not stop.wait(0.25):
        try:
            modified = path.stat().st_mtime_ns
            if modified == last_modified:
                continue
            incoming = load_profile(path)
            last_modified = modified
        except (OSError, ValueError):
            continue
        if incoming != active:
            changes.put(incoming)
            active = incoming


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backdrop", choices=BACKDROPS, help="Run without opening the settings panel")
    parser.add_argument("--launch", action="store_true", help="Launch using the saved profile")
    parser.add_argument("--profile", type=Path, default=PROFILE, help="Path to a palette profile")
    parser.add_argument("--watch-profile", action="store_true", help="Apply saved palette changes in a running preview")
    parser.add_argument("--hdr", choices=("auto", "solid", "experimental"))
    parser.add_argument("--cdb", type=Path, help="Path to cdb.exe from WinDbg or the SDK")
    parser.add_argument("--phoenix", type=Path, help="Path to Discord.exe 2.0.101321")
    args = parser.parse_args()
    if args.watch_profile and (not args.launch or args.hdr or args.backdrop):
        parser.error("--watch-profile requires --launch and no overrides")
    settings = load_profile(args.profile)
    if args.hdr:
        settings["hdr"] = args.hdr
    if args.backdrop:
        settings["backdrop"] = args.backdrop
    if args.launch or args.backdrop:
        stop = Event()
        changes = None
        if args.watch_profile:
            changes = Queue()
            Thread(target=watch_profile, args=(args.profile, settings, stop, changes), daemon=True).start()
        try:
            return run_preview(args, settings, stop, lambda message: print(message, flush=True), changes)
        finally:
            stop.set()

    from settings_ui import open_settings
    open_settings(args, settings)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        raise SystemExit(130)
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(str(error))
