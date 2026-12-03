r"""Turns the frames of scripts\record_demo.ps1 -Clip into a 1280x720 MP4
with a title above and the address below, for sharing as a short video.

    python scripts\make_demo_clip.py <frames folder> <out.mp4> <de|en>

Needs ffmpeg: on the PATH, or where the FFMPEG environment variable points.
"""
import os
import subprocess
import sys
import tempfile

FFMPEG = os.environ.get("FFMPEG", "ffmpeg")
FONT = "C\\:/Windows/Fonts/segoeui.ttf"
FONT_BOLD = "C\\:/Windows/Fonts/segoeuib.ttf"

TEXTS = {
    "de": ("Autokorrektur wie am Handy, in jeder Windows-App",
           "tapcorrect.com  \u00b7  kostenlos und Open Source"),
    "en": ("Phone-style autocorrect in every Windows app",
           "tapcorrect.com  \u00b7  free and open source"),
}


def main():
    frames, out, lang = sys.argv[1], sys.argv[2], sys.argv[3]
    title, footer = TEXTS[lang]
    tmp = tempfile.mkdtemp()
    title_file = os.path.join(tmp, "title.txt")
    footer_file = os.path.join(tmp, "footer.txt")
    with open(title_file, "w", encoding="utf-8") as f:
        f.write(title)
    with open(footer_file, "w", encoding="utf-8") as f:
        f.write(footer)

    def esc(path):
        return path.replace("\\", "/").replace(":", "\\:")

    vf = (
        "crop=870:380:8:0,"
        "scale=1160:-2:flags=lanczos,"
        "pad=1280:720:(ow-iw)/2:120:color=0xf3f4f6,"
        f"drawtext=fontfile='{FONT_BOLD}':textfile='{esc(title_file)}':fontsize=40:fontcolor=0x0f2340:x=(w-text_w)/2:y=48,"
        f"drawtext=fontfile='{FONT}':textfile='{esc(footer_file)}':fontsize=30:fontcolor=0x1d78c9:x=(w-text_w)/2:y=h-80,"
        "tpad=stop_mode=clone:stop_duration=2.5,"
        "format=yuv420p"
    )
    cmd = [FFMPEG, "-y", "-loglevel", "error", "-framerate", "10",
           "-i", os.path.join(frames, "frame-%04d.png"),
           "-vf", vf, "-r", "30", "-c:v", "libx264", "-preset", "slow", "-crf", "20",
           "-movflags", "+faststart", out]
    subprocess.run(cmd, check=True)
    print("ok", out)


if __name__ == "__main__":
    main()
