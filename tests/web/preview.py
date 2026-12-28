"""Run from the repo root after building tst_webselection."""
from contextlib import chdir
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import tempfile
import threading
import uuid
from urllib.parse import urlsplit

if not __debug__:
    raise RuntimeError("Assertions required")
root = Path.cwd()
tool = Path(os.environ["LOCALAPPDATA"]) / "OctoGrab/OctoGrab/backends/ffmpeg/ffmpeg.exe"
secret = uuid.uuid4().hex
requests = []


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        path = urlsplit(self.path).path
        requests.append((path, secret in self.headers.get("Cookie", ""), secret in self.path))
        if path == "/expired.mp4":
            return self.send_error(403)
        if path == "/slow.mp4":
            self.connection.settimeout(13)
            assert self.connection.recv(1) == b""
            return
        if path == "/big.ts":
            self.send_response(200)
            self.end_headers()
            try:
                for _ in range(512):
                    self.wfile.write(bytes(32768))
            except ConnectionError:
                pass
            return
        data = Path(path[1:]).read_bytes()
        if path.endswith(".mp4"):
            assert self.headers.get("Range") == "bytes=0-2097151"
            self.send_response(206)
            self.send_header("Content-Range", f"bytes 0-2097151/{len(data)}")
            data = data[:2097152]
        else:
            self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


with tempfile.TemporaryDirectory() as folder, chdir(folder), ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
    def generate(name, color, *options):
        subprocess.run([tool, "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=640x360:r=24",
                        "-t", "16", "-vf", f"drawbox=0:0:iw:ih/3:{color}:t=fill",
                        "-c:v", "libx264", "-preset", "ultrafast", "-g", "96", "-b:v", "1600k",
                        *options, name], check=True)
    generate("video.mp4", "lime")
    subprocess.run([tool, "-v", "error", "-i", "video.mp4", "-f", "lavfi", "-t", "0.04", "-i",
                    "color=blue:s=1280x720", "-map", "0:v", "-map", "1:v", "-c:v:0", "copy",
                    "-c:v:1", "mjpeg", "-disposition:v:1", "attached_pic",
                    "-movflags", "+faststart", "main.mp4"], check=True)
    assert Path("main.mp4").stat().st_size > 2097152
    generate("low.m3u8", "cyan", "-hls_time", "4", "-hls_playlist_type", "vod")
    Path("big.m3u8").write_text(Path("low.m3u8").read_text().replace("low0.ts", "big.ts"))
    Path("locked.m3u8").write_text('#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI="key"\n')
    Path("master.m3u8").write_text(
        "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2400000,RESOLUTION=1280x720\nhigh.m3u8\n"
        "#EXT-X-STREAM-INF:RESOLUTION=640x360,BANDWIDTH=1400000\nlow.m3u8\n")
    config = dict(origin=f"http://127.0.0.1:{server.server_port}/", tool=str(tool), secret=secret)
    Path("work").mkdir()
    threading.Thread(target=server.serve_forever, daemon=True).start()
    result = subprocess.run([root / "build/msvc-ninja/tst_webselection.exe", "-input",
                             root / "tests/web/selection.qml", "WebSelection::test_preview"],
                            cwd="work", env=dict(os.environ, OCTOGRAB_TEST_SITE=json.dumps(config),
                            QT_FORCE_STDERR_LOGGING="1"), capture_output=True, timeout=45)
    server.shutdown()
    output = result.stdout + result.stderr
    assert secret.encode() not in output
    print(output.decode("ascii", "ignore"))
    result.check_returncode()
    assert not list(Path("work").iterdir())
    assert requests == [("/main.mp4", True, True), ("/master.m3u8", True, True),
                        ("/low.m3u8", False, False), ("/low0.ts", False, False),
                        ("/expired.mp4", False, False), ("/big.m3u8", False, False),
                        ("/big.ts", False, False), ("/locked.m3u8", False, False),
                        ("/slow.mp4", False, False)], requests
