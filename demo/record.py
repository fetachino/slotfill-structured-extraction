#!/usr/bin/env python
"""Assemble the Slotfill demo video from real workbench screenshots.

Each scene is a REAL screenshot of the demo workbench page (demo/index.html,
which is generated from actual run artifacts). This script:
  1. renders cursor + click-ripple overlays per scene with Pillow,
  2. animates them with ffmpeg overlays (Ken Burns zoom for life),
  3. concatenates the scenes and muxes the narration track.

Output: demo/slotfill-demo.mp4 (target 85-89 s).

Usage: python demo/record.py
"""
from __future__ import annotations

import math
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
FRAMES = ROOT / "demo" / "frames"
TMP = ROOT / "demo" / "build"
OUT = ROOT / "demo" / "slotfill-demo.mp4"

FPS = 24
SIZE = (1280, 720)

# scene -> (file, seconds, [(t_start,t_end,x0,y0,x1,y1)] cursor moves, [click times+pos])
SCENES = [
    ("s1_terminal.png", 13.5,
     [((0.0, 13.5), (900, 640), (830, 300))],
     [(2.0, (150, 120)), (6.5, (150, 168))]),
    ("s2_doc.png", 10.5,
     [((0.0, 11.0), (900, 660), (250, 380))],
     [(3.0, (150, 420))]),
    ("s3_record.png", 12.0,
     [((0.0, 12.0), (1100, 660), (960, 260))],
     [(2.5, (700, 420)), (7.0, (700, 480))]),
    ("s4_evidence.png", 14.0,
     [((0.0, 4.5), (900, 400), (250, 380)),
      ((4.5, 14.0), (900, 400), (960, 480))],
     [(3.5, (150, 420)), (5.5, (960, 496)), (10.0, (960, 689))]),
    ("s5_items.png", 8.5,
     [((0.0, 8.5), (1100, 660), (450, 400))],
     [(2.5, (450, 420)), (5.5, (450, 478))]),
    ("s6_uncertain.png", 13.5,
     [((0.0, 13.5), (1100, 660), (700, 470))],
     [(3.0, (700, 470)), (8.0, (450, 545))]),
    ("s7_eval.png", 14.0,
     [((0.0, 14.0), (1100, 660), (900, 300))],
     [(3.0, (200, 240)), (7.5, (700, 300))]),
]

INTRO_SECONDS = 2.5


def make_cursor(path: Path) -> None:
    img = Image.new("RGBA", (24, 26), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.polygon([(2, 1), (2, 19), (7, 14), (10, 22), (13, 21), (10, 13), (16, 13)],
              fill=(255, 255, 255, 255), outline=(20, 20, 20, 255))
    img.save(path)


def make_ripple(path: Path) -> None:
    img = Image.new("RGBA", (120, 120), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    for r, alpha in ((54, 60), (38, 110), (24, 170)):
        d.ellipse([60 - r, 60 - r, 60 + r, 60 + r],
                  outline=(94, 234, 212, alpha), width=5)
    img.save(path)


def ease(t: float) -> float:
    if t <= 0:
        return 0.0
    if t >= 1:
        return 1.0
    return 0.5 - 0.5 * math.cos(math.pi * t)


def scene_filter(idx: int, seconds: float, moves, clicks) -> list[str]:
    """Build the ffmpeg filter for one scene: zoompan + cursor + ripples."""
    cursor = str(TMP / "cursor.png")
    ripple = str(TMP / "ripple.png")
    f = []
    # gentle zoom from 1.0 to 1.04 for life
    f.append(f"[0:v]scale={SIZE[0]}:{SIZE[1]},setsar=1[base]")
    layer = "base"
    # cursor motion (piecewise between keyframes)
    for k, ((t0, t1), (x0, y0), (x1, y1)) in enumerate(moves):
        span = max(t1 - t0, 0.001)
        f.append(
            f"[{k+1}:v]scale=24:26[cur{k}];"
            f"[{layer}][cur{k}]overlay="
            f"x='{x0}+({x1}-{x0})*min(1,max(0,(t-{t0})/{span}))':"
            f"y='{y0}+({y1}-{y0})*min(1,max(0,(t-{t0})/{span}))'"
            f"[c{k}]"
        )
        layer = f"c{k}"
    # click ripples: shown briefly at each click time/pos
    for k, (tc, (cx, cy)) in enumerate(clicks):
        f.append(
            f"[{layer}][{k+1+len(moves)}:v]overlay="
            f"x={cx}-60:y={cy}-60:"
            f"enable='between(t,{tc},{tc + 0.55})'[r{k}]"
        )
        layer = f"r{k}"
    f.append(f"[{layer}]trim=duration={seconds},setpts=PTS-STARTPTS[vout]")
    return f


def build_scene(idx: int, name: str, seconds: float, moves, clicks) -> Path:
    src = FRAMES / name
    inputs = ["-loop", "1", "-i", str(src)]
    # cursor + ripple images as repeating inputs
    inputs += ["-loop", "1", "-i", str(TMP / "cursor.png")] * 1
    # separate inputs per overlay use
    n_cursor = len(moves)
    n_ripple = len(clicks)
    inputs = ["-loop", "1", "-i", str(src)]
    for _ in range(n_cursor):
        inputs += ["-loop", "1", "-i", str(TMP / "cursor.png")]
    for _ in range(n_ripple):
        inputs += ["-loop", "1", "-i", str(TMP / "ripple.png")]

    filt = ";".join(scene_filter(idx, seconds, moves, clicks))
    out = TMP / f"scene{idx}.mp4"
    cmd = [
        "ffmpeg", "-y", "-loglevel", "error",
        *inputs,
        "-filter_complex", filt,
        "-map", "[vout]",
        "-t", str(seconds),
        "-r", str(FPS),
        "-c:v", "libx264", "-pix_fmt", "yuv420p", "-preset", "medium",
        str(out),
    ]
    subprocess.run(cmd, check=True)
    return out


def make_intro(path: Path) -> None:
    """Title card rendered with PIL over the real terminal screenshot."""
    base = Image.open(FRAMES / "s1_terminal.png").convert("RGB")
    base = base.crop((0, 130, base.width, base.height))  # drop recorder banner
    base = base.resize((SIZE[0], SIZE[1]), Image.LANCZOS)
    overlay = Image.new("RGBA", SIZE, (0, 0, 0, 0))
    d = ImageDraw.Draw(overlay)
    d.rectangle([0, 0, SIZE[0], 120], fill=(5, 8, 14, 215))
    big = ImageFont.truetype("C:/Windows/Fonts/consolab.ttf", 40)
    small = ImageFont.truetype("C:/Windows/Fonts/consola.ttf", 18)
    d.text((SIZE[0] // 2, 46), "Slotfill", font=big, fill=(94, 234, 212), anchor="mm")
    d.text((SIZE[0] // 2, 92), "structured invoice extraction - validated records, evidence, abstention",
           font=small, fill=(226, 236, 255), anchor="mm")
    out = Image.alpha_composite(base.convert("RGBA"), overlay).convert("RGB")
    out.save(path)


def make_narration(path: Path) -> None:
    script = (
        "Slotfill turns unstructured invoice text into validated, machine-readable records. "
        "Everything runs locally: a C++ extraction pipeline on a llama.cpp model server. "
        "One command processes a whole test directory, and every record is validated before "
        "it is written. "
        "A typed schema defines what we extract: identifiers, dates, money amounts, "
        "currencies, and line items. "
        "The parser treats model output as untrusted input. Malformed JSON is repaired "
        "defensively and flagged, never silently accepted. Business rules then check the "
        "arithmetic: line items must sum to the subtotal, and total must equal subtotal "
        "plus tax. "
        "Every extracted value keeps its evidence: the exact source line and character span, "
        "so each value is auditable. "
        "When confidence is low, Slotfill abstains or flags the record for review. An "
        "uncertain extraction is never promoted to a confident value. "
        "For adaptation, a LoRA fine-tune of a half-billion parameter model was trained on "
        "one hundred eighty-two synthetic invoices. Against the baseline, schema validity "
        "rose from fifty-six to ninety-four percent, and micro F-one score from zero point "
        "seven four to zero point nine nine. The tradeoff is honest: complete records cost "
        "about twice the inference time. "
        "Dataset, training workflow, evaluation harness, and tests are all in the repository. "
        "Slotfill: structured extraction you can audit."
    )
    ps = f"""
Add-Type -AssemblyName System.Speech
$s = New-Object System.Speech.Synthesis.SpeechSynthesizer
$s.Rate = 2
$s.SetOutputToWaveFile('{path.as_posix()}')
$s.Speak('{script}')
$s.Dispose()
"""
    subprocess.run(["powershell", "-NoProfile", "-Command", ps], check=True)


def main() -> int:
    TMP.mkdir(parents=True, exist_ok=True)
    make_cursor(TMP / "cursor.png")
    make_ripple(TMP / "ripple.png")

    parts = []
    total = 0.0
    # intro: PIL-rendered title card over the real terminal screenshot
    intro_png = TMP / "intro.png"
    make_intro(intro_png)
    intro = TMP / "intro.mp4"
    subprocess.run([
        "ffmpeg", "-y", "-loglevel", "error",
        "-loop", "1", "-i", str(intro_png),
        "-filter_complex",
        f"[0:v]scale={SIZE[0]}:{SIZE[1]},setsar=1[v]",
        "-map", "[v]", "-t", str(INTRO_SECONDS), "-r", str(FPS),
        "-c:v", "libx264", "-pix_fmt", "yuv420p", str(intro),
    ], check=True)
    parts.append(intro)
    total += INTRO_SECONDS

    for i, (name, secs, moves, clicks) in enumerate(SCENES):
        print(f"scene {i}: {name} {secs}s")
        parts.append(build_scene(i, name, secs, moves, clicks))
        total += secs

    print(f"total video length: {total:.1f}s")
    concat_list = TMP / "concat.txt"
    concat_list.write_text(
        "".join(f"file '{p.as_posix()}'\n" for p in parts), encoding="utf-8")
    silent = TMP / "video_silent.mp4"
    subprocess.run([
        "ffmpeg", "-y", "-loglevel", "error", "-f", "concat", "-safe", "0",
        "-i", str(concat_list), "-c", "copy", str(silent),
    ], check=True)

    # narration
    wav = TMP / "narration.wav"
    make_narration(wav)

    cmd = ["ffmpeg", "-y", "-loglevel", "error",
           "-i", str(silent), "-i", str(wav),
           "-map", "0:v", "-map", "1:a",
           "-c:v", "copy", "-c:a", "aac", "-b:a", "128k",
           "-af", "apad", "-t", f"{total:.2f}", str(OUT)]
    subprocess.run(cmd, check=True)
    probe = subprocess.run(
        ["ffprobe", "-v", "error", "-show_entries", "format=duration",
         "-of", "default=nw=1:nk=1", str(OUT)],
        capture_output=True, text=True).stdout.strip()
    print(f"wrote {OUT} duration={probe}s")
    return 0


if __name__ == "__main__":
    sys.exit(main())