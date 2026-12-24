"""Capture the shipped GPUI client in demo mode, one PNG per page.

    python scripts/gpui-snapshots.py <nekodrop-gpui.exe> <output folder>

Every run gets an empty LOCALAPPDATA, so no real setting is read or written.
A window that never appears or comes out blank fails the run.
"""
import ctypes as C
import ctypes.wintypes as W
import os
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from concurrent.futures import ThreadPoolExecutor

PAGES = {
    "home": [],
    "home-list": ["--list"],
    "home-grid": ["--grid"],
    "home-one-device": ["--one-peer"],
    "home-empty": ["--empty"],
    "receiving": ["--receiving"],
    "send": ["--send"],
    "history": ["--history"],
    "settings-general": ["--settings"],
    "settings-appearance": ["--settings", "--look"],
    "wifi": ["--wifi"],
}
LOOKS = {"zh-light": ["--locale=zh"], "en-dark": ["--locale=en", "--dark"]}

user, gdi = C.windll.user32, C.windll.gdi32
user.SetProcessDpiAwarenessContext(C.c_void_p(-4))
for f in (user.GetWindowDC, gdi.CreateCompatibleDC, gdi.CreateCompatibleBitmap, gdi.SelectObject):
    f.restype = C.c_void_p


def largest_window(pid):
    found = []

    @C.WINFUNCTYPE(C.c_bool, W.HWND, W.LPARAM)
    def visit(hwnd, _):
        owner, r = W.DWORD(), W.RECT()
        user.GetWindowThreadProcessId(W.HWND(hwnd), C.byref(owner))
        if owner.value == pid and user.IsWindowVisible(W.HWND(hwnd)):
            user.GetWindowRect(W.HWND(hwnd), C.byref(r))
            if r.right - r.left > 150:
                found.append((hwnd, r.right - r.left, r.bottom - r.top))
        return True

    user.EnumWindows(visit, 0)
    return max(found, key=lambda v: v[1] * v[2], default=None)


def pixels(hwnd, w, h):
    screen = C.c_void_p(user.GetWindowDC(W.HWND(hwnd)))
    dc = C.c_void_p(gdi.CreateCompatibleDC(screen))
    bitmap = C.c_void_p(gdi.CreateCompatibleBitmap(screen, w, h))
    previous = C.c_void_p(gdi.SelectObject(dc, bitmap))
    user.PrintWindow(W.HWND(hwnd), dc, 2)  # PW_RENDERFULLCONTENT
    gdi.SelectObject(dc, previous)  # GetDIBits needs the bitmap deselected
    header = (C.c_uint32 * 10)(40, w, C.c_uint32(-h).value, 1 | 32 << 16)
    data = C.create_string_buffer(w * h * 4)
    gdi.GetDIBits(dc, bitmap, 0, h, data, header, 0)
    gdi.DeleteObject(bitmap)
    gdi.DeleteDC(dc)
    user.ReleaseDC(W.HWND(hwnd), screen)
    return data.raw


def png(path, w, h, bgrx):
    rgb = bytearray(w * h * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = bgrx[2::4], bgrx[1::4], bgrx[0::4]
    rows = b"".join(b"\0" + rgb[y * w * 3 : (y + 1) * w * 3] for y in range(h))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def shoot(exe, out, name, args):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as home:
        env = dict(os.environ, LOCALAPPDATA=home)
        app = subprocess.Popen([exe, "--snapshot", *args], env=env, cwd=home,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            colours = 0
            for _ in range(60):
                time.sleep(0.5)
                if app.poll() is not None:
                    return f"{name}: exited with {app.returncode}"
                window = largest_window(app.pid)
                if not window:
                    continue
                data = pixels(*window)
                colours = len({data[i : i + 3] for i in range(0, len(data), 4 * 7)})
                if colours >= 40:
                    # Fonts and icons can arrive one frame after the first paint.
                    time.sleep(0.5)
                    png(os.path.join(out, name + ".png"), *window[1:], pixels(*window))
                    return None
            return f"{name}: blank or missing window ({colours} colours)"
        finally:
            app.kill()
            app.wait()


def main():
    exe, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    os.makedirs(out, exist_ok=True)
    jobs = [(f"{look}-{page}", a + b) for look, a in LOOKS.items() for page, b in PAGES.items()]
    with ThreadPoolExecutor(4) as pool:
        errors = [e for e in pool.map(lambda j: shoot(exe, out, *j), jobs) if e]
    print(f"{len(jobs) - len(errors)} of {len(jobs)} pages captured")
    if errors:
        sys.exit("\n".join(errors))


if __name__ == "__main__":
    main()
