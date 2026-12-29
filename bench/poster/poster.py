#!/usr/bin/env python3
"""Makes docs/pictures/numbers.jpg: the numbers of Rust Hex, Blood Hex, and Cex in one table, with the rows of the original post.

The numbers come from bench/results. Each row has the same measurement for all three on the same Mac. The factors say how many
times smaller or faster Cex is. WebKit draws the table on the art. There are two kinds of art:
  painted.jpg    An image model painted it. The picture of art.cpp was its pattern. painted.txt tells how. It has no text and no numbers.
  art.cpp        With --rendered, this path tracer makes the art. --draft is fast and has noise.
Usage: poster.py [--rendered | --draft] [--art FILE] [OUT.jpg]     The PNG stays in build/poster.
"""
import json, pathlib, subprocess, sys
HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parent.parent
BUILD = REPO / "build/poster"

def load(name): return json.loads((REPO / "bench/results" / f"{name}.json").read_text())
size, idle, cold, words = load("size"), load("idle"), load("final")["cases"], load("accuracy")

RENDERED = "--rendered" in sys.argv or "--draft" in sys.argv
# The size of the picture and the places in the art, in pixels. STRIP: between the streams of blood. WINDOW: inside the grail.
W, H, LEFT = 1760, 2208, 72
STRIP, WINDOW = ((766, 1000), (1092, 360, 1684, 1722)) if RENDERED else ((772, 984), (1108, 368, 1654, 1712))
RUST, BLOOD, CEX, VS_RUST, VS_BLOOD = 704, STRIP[1] - 14, WINDOW[0] + 202, WINDOW[0] + 352, WINDOW[2] - 28  # The right edges of the columns.
HEAD, HEAD_IN, TOP, ROW, GAP = 436, 460, 478, 87, 18

def mb(x): return f"{x:.1f} MB"
def ms(x): return f"{x:.1f} ms"
def number(x): return f"{x:.0f}"
def percent(x): return f"{x:.2f} %"
def all_of(find): return [find(i) for i in ("rust", "blood", "cex")]
def time(case): return all_of(lambda i: cold[case][i]["wall_ms"]["median"])
TABLE = [
    [("App bundle", mb, all_of(lambda i: size[i]["bundle_mb"])), ("Executable code", mb, all_of(lambda i: size[i]["code_mb"])), ("DMG", mb, all_of(lambda i: size[i]["dmg_mb"])),
     ("Update ZIP", mb, all_of(lambda i: size[i]["zip_mb"])), ("Linked libraries", number, all_of(lambda i: size[i]["system_libraries"]))],
    [("Idle memory", mb, all_of(lambda i: idle[i]["footprint_mb"])), ("Peak memory at start", mb, all_of(lambda i: idle[i]["peak_mb"])), ("Idle threads", number, all_of(lambda i: idle[i]["threads"]))],
    [("Transcribe 11.8 s", ms, time("transcribe-11.8s")), ("Transcribe 58.8 s", ms, time("transcribe-58.8s"))],
    [("Search, hit", ms, time("history-hit")), ("Search, miss", ms, time("history-miss"))],
    [("Word error rate", percent, all_of(lambda i: words[i]["error_rate"]))],
]

def thin_line(*parts):
    """One thin line with a color for each part, and with nothing between the parts."""
    return "linear-gradient(90deg, " + ", ".join(f"transparent {left}px, {color} {left}px, {color} {right}px, transparent {right}px" for left, right, color in parts) + ")"
UNDER_ROW = thin_line((LEFT, RUST, "rgba(255,255,255,.09)"), (*STRIP, "rgba(255,90,70,.17)"), (WINDOW[0] + 22, WINDOW[2] - 22, "rgba(255,214,130,.13)"))

CSS = f"""
@font-face {{ font-family: Cinzel; src: url("{(HERE / 'Cinzel.ttf').as_uri()}"); font-weight: 400 900; }}
* {{ margin: 0; box-sizing: border-box; }}
body {{ position: relative; width: {W}px; height: {H}px; overflow: hidden; background: #0a0a0b; color: #f4f4f5; font: 34px/1 -apple-system, "SF Pro Text", sans-serif; font-variant-numeric: tabular-nums; -webkit-font-smoothing: antialiased; }}
img {{ position: absolute; width: {W}px; height: {H}px; }}
.painted .light {{ position: absolute; left: {WINDOW[0]}px; top: {WINDOW[1]}px; width: {WINDOW[2] - WINDOW[0]}px; height: {WINDOW[3] - WINDOW[1]}px; border-radius: 100px; mix-blend-mode: screen; box-shadow: inset 0 0 70px rgba(255,150,40,.22);
          background: radial-gradient(90% 40% at 50% 0, rgba(255,170,60,.2), transparent), radial-gradient(100% 26% at 50% 100%, rgba(255,130,30,.14), transparent), rgba(70,40,8,.22); }}
h1 {{ position: absolute; left: {LEFT - 4}px; top: 176px; font: 700 92px/1 Cinzel; }}
.head span {{ position: absolute; top: {HEAD}px; white-space: nowrap; transform: translateY(-100%); font: 700 40px/1 Cinzel; }}
.head .rust {{ color: #cf9f79; }}
.head .blood {{ color: #ff5247; text-shadow: 0 0 24px rgba(255,20,10,.8); }}
.head .in {{ top: {HEAD_IN}px; font-size: 29px; }}
.head .cex {{ top: {HEAD_IN}px; font-size: 68px; font-weight: 800; color: #ffdf8c; text-shadow: 0 0 34px rgba(255,200,80,.95); }}
.row {{ position: absolute; left: 0; width: 100%; height: {ROW}px; }}
.row::after {{ content: ""; position: absolute; left: 0; width: 100%; bottom: 0; height: 1.5px; background: {UNDER_ROW}; }}
.row span {{ position: absolute; top: 50%; transform: translateY(-50%); white-space: nowrap; text-shadow: 0 2px 4px #000; }}
.row .rust {{ color: #cbbfb3; }}
.row .blood {{ color: #ff7d71; font-weight: 600; }}
.painted .row .blood::before {{ content: ""; position: absolute; inset: -12px -14px; z-index: -1; border-radius: 24px; background: #0c0202; filter: blur(9px); opacity: .92; }}  /* This hides the sparks: a spark near a number looks like a point. */
.row .cex {{ color: #ffe9b0; font-weight: 700; font-size: 38px; text-shadow: 0 0 22px rgba(255,196,80,.75), 0 2px 4px #000; }}
.row .times {{ color: #ffc94f; font-weight: 700; font-size: 38px; }}
"""

def factor(old, new): return f"{old / new:.1f}×"
def cell(style, right, text): return f'<span class="{style}" style="right:{W - right}px">{text}</span>'

def page(art):
    y, out = TOP, []
    for group in TABLE:
        for label, write, (rust, blood, cex) in group:
            out.append(f'<div class="row" style="top:{y}px"><span style="left:{LEFT}px">{label}</span>' + cell("rust", RUST, write(rust)) + cell("blood", BLOOD, write(blood)) + cell("cex", CEX, write(cex))
                       + cell("times", VS_RUST, factor(rust, cex)) + cell("times", VS_BLOOD, factor(blood, cex)) + "</div>")
            y += ROW
        y += GAP
    head = cell("rust", RUST, "Rust") + cell("blood", BLOOD, "Blood") + cell("cex", CEX, "Cex") + cell("rust in", VS_RUST, "vs Rust") + cell("blood in", VS_BLOOD, "vs Blood")
    return f'<!doctype html><meta charset="utf-8"><style>{CSS}</style><body class="{"rendered" if RENDERED else "painted"}"><img src="{art.as_uri()}"><div class="light"></div><h1>All numbers</h1><div class="head">{head}</div>{"".join(out)}'

def run(*words): subprocess.run([str(w) for w in words], check=True, stdout=subprocess.DEVNULL)
def build(name, *flags):
    source, program = next(HERE.glob(f"{name}.*")), BUILD / name
    if not program.exists() or program.stat().st_mtime < source.stat().st_mtime: run("xcrun", "clang++", "-std=c++26", "-O3", "-mcpu=apple-m1", *flags, source, "-o", program)
    return program

if __name__ == "__main__":
    words_ = [a for a in sys.argv[1:] if a not in ("--rendered", "--draft")]
    picture = HERE / "painted.jpg"
    if "--art" in words_: picture = pathlib.Path(words_.pop(words_.index("--art") + 1)).resolve(); words_.remove("--art")
    out, png = pathlib.Path(words_[0]).resolve() if words_ else REPO / "docs/pictures/numbers.jpg", BUILD / "numbers.png"
    BUILD.mkdir(parents=True, exist_ok=True)
    if RENDERED:
        pixels, picture = BUILD / "art.ppm", BUILD / "art.png"
        run(build("art", "-ffast-math", "-fno-finite-math-only"), pixels, *((16, .5) if "--draft" in sys.argv else (100, 1)))
        run("sips", "-s", "format", "png", pixels, "--out", picture)
    (BUILD / "poster.html").write_text(page(picture))
    run(build("snapshot", "-fobjc-arc", "-framework", "AppKit", "-framework", "WebKit"), BUILD / "poster.html", png, W, H)
    run("sips", "-s", "format", "jpeg", "-s", "formatOptions", 93, png, "--out", out)
