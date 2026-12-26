"""The real program on Windows, with a pretend mod on a private pipe and its own folder. No mouse, no keyboard: window messages only.

    cargo build --release && cargo build -p s6-core --example fake_mod
    python tests/program.py <target folder> [picture.png]
"""
import ctypes, json, os, pathlib, socket, subprocess, sys, tempfile, time
from ctypes import wintypes as w

TARGET, HERE = pathlib.Path(sys.argv[1]), pathlib.Path(__file__).parent
EXE = TARGET / "release/shuttersix-companion.exe"
PIPE = rf"\\.\pipe\ShutterSix_companion_test_{os.getpid()}"
DATA = pathlib.Path(tempfile.mkdtemp(prefix="s6-companion-"))
u = ctypes.WinDLL("user32", use_last_error=True)
u.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.SetWindowPos.argtypes = [w.HWND, w.HWND, *[ctypes.c_int] * 4, w.UINT]
u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # real pixels, as the program
with socket.socket() as s:
    s.bind(("127.0.0.1", 0)); PORT = s.getsockname()[1]
ENV = dict(os.environ, S6_COMPANION_DATA_DIR=str(DATA), SHUTTERSIX_MCP_PIPE=PIPE, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=f"--remote-debugging-port={PORT}")
ok = True

def step(name, good):
    global ok
    ok &= bool(good)
    print(("PASS " if good else "FAIL ") + name, flush=True)

def windows(pid):
    out = []
    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def each(h, _):
        p = w.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid:
            c, t = ctypes.create_unicode_buffer(128), ctypes.create_unicode_buffer(128)
            u.GetClassNameW(h, c, 128); u.GetWindowTextW(h, t, 128)
            out.append((h, c.value, t.value))
        return True
    u.EnumWindows(each, 0)
    return out

def until(f, seconds=10):
    end = time.time() + seconds
    while time.time() < end:
        if f(): return True
        time.sleep(0.1)
    return False

main = lambda: next((h for h, c, t in windows(app.pid) if t == "ShutterSix Companion" and c != "tray_icon_app"), None)
shown = lambda: bool(main() and u.IsWindowVisible(main()))
def rect():
    r = w.RECT(); u.GetWindowRect(main(), ctypes.byref(r))
    return (r.left, r.top, r.right, r.bottom)

close = lambda: u.PostMessageW(main(), 0x0010, 0, 0)  # WM_CLOSE = the X button
log = lambda: (DATA / "companion.log").read_text(encoding="utf-8") if (DATA / "companion.log").exists() else ""

mod = subprocess.Popen([TARGET / "debug/examples/fake_mod.exe", PIPE], stdout=subprocess.DEVNULL)
app = subprocess.Popen([EXE], env=ENV)
try:
    step("window opens", until(shown, 20))
    step("the mod answers (log)", until(lambda: "link: connected" in log(), 15))
    step("clicks in the page", subprocess.run(["node", HERE / "program.page.mjs", str(PORT), *sys.argv[2:3]], timeout=60).returncode == 0)
    library = json.loads((DATA / "library.json").read_text(encoding="utf-8"))
    step("the favourite is on the disk", "preset:rain" in library["favourites"])
    close(); time.sleep(1)
    step("first close: the window stays and asks", shown() and app.poll() is None)
    close()
    step("second close: hidden, the program lives", until(lambda: not shown()) and app.poll() is None)
    time.sleep(12)
    step("still alive after 12 s hidden", app.poll() is None and not shown())
    tray = next((h for h, c, t in windows(app.pid) if "tray" in c.lower()), None)
    u.PostMessageW(tray, 6002, 0, 0x0202)  # what the taskbar sends for a left click on the icon
    step("click on the tray icon shows it", until(shown))
    close(); until(lambda: not shown())
    second = subprocess.run([EXE], env=ENV, timeout=20)
    step(f"a second start ends ({second.returncode}) and shows the first", until(shown) and app.poll() is None)
    mod.kill(); mod.wait()
    step("the game stops: offline (log)", until(lambda: log().rstrip().splitlines()[-1:] and "link: offline" in log(), 15))
    u.SetWindowPos(main(), None, 140, 90, 1010, 690, 0x0014)  # no focus, same order
    time.sleep(0.5); wanted = rect()
    subprocess.run([EXE, "--quit"], env=ENV, timeout=20)
    until(lambda: app.poll() is not None)
    step(f"--quit ends it cleanly ({app.poll()})", app.poll() == 0)
    app = subprocess.Popen([EXE], env=ENV)
    until(lambda: shown() and rect() == wanted, 20)
    step(f"size and place come back: {rect()}, wanted {wanted}", rect() == wanted)
    subprocess.run([EXE, "--quit"], env=ENV, timeout=20)
    until(lambda: app.poll() is not None)
finally:
    for p in (app, mod):
        if p.poll() is None: p.kill()
print("log:", *log().splitlines(), sep="\n  ")
print("folder:", DATA)
sys.exit(0 if ok else 1)
