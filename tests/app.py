#!/usr/bin/env python3
"""Tests the complete app from the outside: the control socket, the local API, one app at a time, and the end.

The app runs without a window, an icon, the keyboard, and a model, and in a temporary data folder. It does not use the
microphone, the clipboard, or the data of the user.
Usage: app.py [PATH OF cex-app]
"""
import http.client, json, os, pathlib, signal, socket, subprocess, sys, tempfile, time

app = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else "build/Cex.app/Contents/MacOS/cex-app").resolve()
home = pathlib.Path(tempfile.mkdtemp(prefix="cex-app-", dir="/tmp"))
env = dict(os.environ, CEX_HOME=str(home), CEX_CLIPBOARD="local.cex.test", CEX_CONFIG_DIR=str(home / "config"))
home.joinpath("settings.json").write_text(json.dumps(dict(keep_mic_open=False, show_dock_icon=False, hide_menu_bar_icon=True, first_launch_done=True, cleanup_enabled=False)))
quiet = ["--hidden", "--no-model", "--no-hotkey"]
# A history with a new dictation and with one that is 40 days old.
now = int(time.time() * 1000)
home.joinpath("hex").mkdir()
home.joinpath("hex/history.json").write_text(json.dumps(dict(version=1, next_id=3, entries=[
    dict(id=i, timestamp_ms=now - days * 86_400_000, kind="dictation", raw_text=text, final_text=text, application="Mail", audio_ms=900, inference_ms=40, total_ms=90, model="Parakeet")
    for i, days, text in ((1, 40, "an old one"), (2, 0, "a new one"))])))
failed = checks = 0

def check(what, got, want):
    global failed, checks
    checks += 1
    good = want(got) if callable(want) else got == want
    if not good:
        failed += 1
        print(f"FAILED {what}: {got!r}" + ("" if callable(want) else f", expected {want!r}"))

def ask(line, seconds=5):
    with socket.socket(socket.AF_UNIX) as s:
        s.settimeout(seconds)
        s.connect(str(home / "ctl.sock"))
        s.sendall(line.encode() + b"\n")
        return b"".join(iter(lambda: s.recv(65536), b"")).decode().rstrip("\n")

def cex(*words):
    return subprocess.run([app.with_name("cex"), *words], env=env, capture_output=True, text=True, timeout=20)

def api(method, path, body=None, token=None):
    info = json.loads((home / "local-api.json").read_text())
    c = http.client.HTTPConnection("127.0.0.1", info["port"], timeout=5)
    c.request(method, path, body and json.dumps(body), {"Authorization": f"Bearer {token or info['token']}", "Content-Type": "application/json"})
    r = c.getresponse()
    return r.status, json.loads(r.read() or b"null")

def start():
    started = time.monotonic()
    p = subprocess.Popen([app, *quiet], env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    while True:  # Without a pause, so this client comes before the app has its commands. It must wait for them.
        try: first = ask("state"); break
        except OSError:
            if p.poll() is not None or time.monotonic() - started > 10: raise SystemExit(f"the app did not start: {p.stdout.read().decode()}")
    check("the first answer", first, lambda r: r.startswith("mode="))
    print(f"ready after {(time.monotonic() - started) * 1000:.0f} ms")
    return p

p = start()
try:
    # The history. "Off" stops new entries, and the old ones stay.
    check("no history", ask("history"), "count=0")
    check("import", cex("import-hex", home / "hex").returncode, 0)
    check("reload", ask("reload"), lambda r: r.startswith("ok"))
    for keep, count in ("off", 2), ("forever", 2), ("30d", 1), ("off", 1):
        check(f"keep {keep}", ask(f"set history_retention {keep}"), f"ok history_retention={keep}")
        check(f"the history with {keep}", ask("stats"), lambda r: r.startswith(f"dictations={count} "))
    check("clear", ask("clear-history"), lambda r: r.startswith("ok"))

    # State and settings.
    check("state", ask("state"), lambda r: r.startswith("mode=hidden") and "window_open" not in r and "history_open=false" in r)
    check("state --json", json.loads(ask("state --json"))["mode"], "hidden")
    now = json.loads(cex("status", "--json").stdout)
    check("cex status --json", (now["running"], now["pid"], now["dictation"], now["meeting"], len(now["permissions"])), (True, p.pid, "idle", dict(state="idle"), 6))
    check("cex status", cex("status").stdout, lambda r: f"(process {p.pid}, " in r and "\ndictation     idle\n" in r)
    check("start at login", cex("launch-at-login").stdout, lambda r: r in ("launch-at-login=on\n", "launch-at-login=off\n"))  # Only a question.
    check("set", ask("set haptics 0"), "ok haptics=0")
    check("get", ask("get haptics"), "0")
    check("file", json.loads((home / "settings.json").read_text()).get("haptics"), False)
    check("a wrong value", ask("set hud_height 99"), lambda r: r.startswith("err "))
    check("a wrong key", ask("set nothing 1"), lambda r: r.startswith("err "))
    check("scope", ask("scope ember"), "ok scope=hex-ember")
    check("framed", ask("framed get scope"), "ok\nhex-ember")
    check("history", ask("history"), "count=0")
    check("stats", ask("stats"), lambda r: r.startswith("dictations=0 "))
    check("delete", ask("delete 7"), "err not found")
    check("models", ask("models"), lambda r: r)
    check("unknown command", ask("fly"), lambda r: r.startswith("err unknown command"))

    # Parts that need no permission.
    check("capture status", ask("capture status"), lambda r: r.startswith("phase=idle "))
    check("capture list", ask("capture list"), "none")
    check("capture stop", ask("capture stop"), "err not recording")
    check("annotate-status", ask("capture annotate-status"), "phase=idle id= last= err=")
    check("annotate-stop", ask("capture annotate-stop"), "err not annotating")
    check("annotate-cancel", ask("capture annotate-cancel"), "err not annotating")
    check("route-retries", ask("capture route-retries"), "retries=0")
    check("meeting", ask("meeting status --json"), lambda r: json.loads(r) is not None)
    check("meeting list", ask("meeting list --json"), lambda r: json.loads(r) == [] or json.loads(r).get("meetings") == [])
    check("retranscribe", ask("retranscribe 5"), lambda r: r.startswith("err "))
    check("glass", ask("glass smoked"), "ok glass=smoked")
    check("onboarding", ask("onboarding now"), "err usage: onboarding [reset]")
    check("take-48k", ask("take-48k"), lambda r: r.startswith("err "))
    check("update-check", json.loads(ask("update-check"))["status"], "offline")

    # The HUD can take other shaders while the app runs.
    def shaders(path):
        check("reload-shaders", ask(f"reload-shaders {path}"), "ok queued")
        until = time.monotonic() + 10
        while (state := ask("shader-status")).startswith("status=busy") and time.monotonic() < until: time.sleep(0.01)
        return state
    (home / "bad.metal").write_text("fragment float4 color() { return nothing; }")
    check("shader-status", ask("shader-status"), "status=ok gen=1")
    check("shaders with an error", shaders(home / "bad.metal"), lambda r: r.startswith("status=error gen=2 msg=") and "nothing" in r)
    check("shaders", shaders(app.parent.parent / "Resources/hud.metal"), "status=ok gen=3")

    # The local API starts and stops with its setting.
    check("no api", (home / "local-api.json").exists(), False)
    ask("set local_api_enabled 1")
    check("health", api("GET", "/health"), lambda r: r[0] == 200)
    check("a wrong token", api("GET", "/health", token="x" * 43)[0], 401)
    check("dictations", api("GET", "/dictations?limit=5"), lambda r: r[0] == 200)
    check("control", api("POST", "/control", dict(command="settings.set", args=dict(key="haptics", value=True))), lambda r: r[0] == 200)
    check("the api changed it", ask("get haptics"), "1")
    check("check for updates", api("POST", "/control", dict(command="check_for_updates")), lambda r: r[0] == 200)
    ask("set local_api_enabled 0")
    check("the api ended", (home / "local-api.json").exists(), False)

    # A second app does not start.
    second = subprocess.run([app, *quiet, "--version"], env=env, capture_output=True, text=True, timeout=10)
    check("--version", second.stdout, lambda r: r.startswith("cex-app "))

    # The end.
    check("quit", ask("quit"), lambda r: r in ("ok quit", "ok quitting-after-idle"))
    check("exit code", p.wait(10), 0)
    check("no socket", (home / "ctl.sock").exists(), False)

    # `cex quit` waits for the end of the app.
    p = start()
    check("cex quit", (cex("quit").stdout, p.wait(1)), ("Cex quit\n", 0))
    check("cex status without an app", (cex("status").returncode, cex("status", "--json").stdout), (3, '{"running":false}\n'))

    # `kill` also saves the work.
    p = start()
    p.send_signal(signal.SIGTERM)
    check("exit code after SIGTERM", p.wait(10), 0)
    check("no socket after SIGTERM", (home / "ctl.sock").exists(), False)

    # Pictures of all pages, without a window.
    pages = ["general", "appearance", "vocabulary", "history", "meetings", "captures", "modes", "labs", "hud"]
    drawing = [subprocess.Popen([app, "--headless-render", home / f"{page}.png", page], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) for page in pages]
    for page, d in zip(pages, drawing):
        check(f"picture of {page}", d.wait(30), 0)
        check(f"size of the picture of {page}", (home / f"{page}.png").stat().st_size, lambda n: n > 20_000)
    frames = subprocess.run([app, "--headless-record", home / "frames", "--scene", "find", "--frames", "4", "--fps", "2"], stdin=subprocess.DEVNULL, capture_output=True, timeout=30)
    check("pictures of a scene", (frames.returncode, len(list((home / "frames").glob("*.png")))), (0, 4))
finally:
    if p.poll() is None: p.send_signal(signal.SIGKILL)
    output = p.stdout.read().decode()
    if output: print("output of the app:\n" + output[:4000])
    for f in sorted(home.rglob("*"), reverse=True): f.unlink() if f.is_file() or f.is_symlink() or f.is_socket() else f.rmdir()
    home.rmdir()
print(f"{checks} checks, {failed} failed")
sys.exit(failed != 0)
