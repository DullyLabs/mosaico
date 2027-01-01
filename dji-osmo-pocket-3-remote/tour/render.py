# /// script
# requires-python = ">=3.12"
# dependencies = ["playwright==1.56.0"]
# ///
"""Films chapters without text, every frame of them: render.py FOLDER [light|dark] [CHAPTER...]. Makes 3840x2160 at 60 a second; SCALE=1 in the environment makes 1920x1080."""
import functools, http.server, os, subprocess, sys, threading, time
from pathlib import Path
from playwright.sync_api import sync_playwright

out, theme, only = Path(sys.argv[1]), sys.argv[2] if len(sys.argv) > 2 else "light", sys.argv[3:]
scale = int(os.environ.get("SCALE", 2))
out.mkdir(parents=True, exist_ok=True)
film = None


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args): pass

    def do_POST(self):
        film.stdin.write(self.rfile.read(int(self.headers["Content-Length"])))
        self.send_response(204)
        self.end_headers()


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=Path(__file__).parent / "site"))
threading.Thread(target=server.serve_forever, daemon=True).start()
with sync_playwright() as p:
    browser = p.chromium.launch(channel="chrome", args=["--use-angle=metal", "--enable-gpu"])
    page = browser.new_page(viewport={"width": 1920, "height": 1080})
    page.on("pageerror", lambda e: print("error:", e, flush=True))
    page.goto(f"http://127.0.0.1:{server.server_port}/?still&clean&ratio={scale}&{theme}")
    page.wait_for_function("window.tour")
    page.evaluate("document.fonts.ready")
    for i, name in enumerate(page.evaluate("tour.chapters")):
        if only and name not in only: continue
        path, began = out / f"{i:02d}-{name}.mp4", time.time()
        film = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "image2pipe", "-c:v", "mjpeg", "-framerate", "60", "-i", "-", "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
                                 "-c:v", "hevc_videotoolbox", "-b:v", "60M" if scale == 2 else "20M", "-tag:v", "hvc1", "-color_primaries", "bt709", "-color_trc", "bt709", "-colorspace", "bt709", "-movflags", "+faststart", path], stdin=subprocess.PIPE)
        frames = page.evaluate("""async name => {
            await tour.enter(name)
            const canvas = document.querySelector('canvas')
            let n = 0, ended = false
            for (; !ended && n < 60 * 90; n++) {
                ended = tour.step()
                const blob = await new Promise(done => canvas.toBlob(done, 'image/jpeg', 0.97))
                await fetch('/frame', { method: 'POST', body: blob })
            }
            return n }""", name)
        film.stdin.close()
        if film.wait(): sys.exit(f"{name}: ffmpeg failed")
        print(f"{path.name}: {frames / 60:.1f} s, made in {time.time() - began:.0f} s", flush=True)
    browser.close()
