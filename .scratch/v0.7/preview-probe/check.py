"""Run against loopback fixtures only. No application profile or external hosts."""
from contextlib import chdir, ExitStack
import json
import os
import re
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
from urllib.parse import urlsplit
import uuid

if not __debug__:
    sys.exit("Assertions required. Disable Python optimization.")

probe = Path(sys.argv[1]).resolve()
tool = Path(os.environ["LOCALAPPDATA"]) / "OctoGrab/OctoGrab/backends/ffmpeg/ffmpeg.exe"
secret = uuid.uuid4().hex
requests = []
MiB = 1 << 20


def generate(name, color, seconds, extra=()):
    subprocess.run([tool, "-loglevel", "error", "-f", "lavfi", "-i",
                    "testsrc2=size=640x360:rate=24", "-t", str(seconds),
                    "-vf", f"drawbox=0:0:iw:ih/3:{color}:t=fill",
                    "-c:v", "libx264", "-preset", "ultrafast", "-g", "96",
                    "-b:v", "1600k", *extra, name], check=True)


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        url = urlsplit(self.path)
        if not re.fullmatch(r"/[a-z0-9]+\.(mp4|m3u8|ts)", url.path):
            self.send_error(404)
            return
        requests.append((url.path, secret in self.headers.get("Cookie", ""),
                         secret in self.headers.get("Authorization", ""), secret in url.query))
        if url.path == "/expired.mp4":
            self.send_error(403)
            return
        if url.path == "/redirect.mp4":
            self.send_response(302)
            self.send_header("Location", f"http://127.0.0.1:{other.server_port}/main.mp4")
            self.end_headers()
            return
        if url.path == "/large.ts":
            self.send_response(200)
            self.end_headers()
            try:
                for _ in range(512):
                    self.wfile.write(bytes(32768))
                    time.sleep(0.001)
            except OSError:
                disconnected.set()
            return
        if not Path(url.path[1:]).is_file():
            self.send_error(404)
            return
        data = Path(url.path[1:]).read_bytes()
        end = len(data) - 1
        if "Range" in self.headers and url.path != "/ignored.mp4":
            end = min(end, int(self.headers["Range"].split("-")[1]))
            self.send_response(206)
            self.send_header("Content-Range", f"bytes 0-{end}/{len(data)}")
        else:
            self.send_response(200)
        self.send_header("Content-Length", str(end + 1))
        self.end_headers()
        if url.path in ("/slow.mp4", "/ignored.mp4"):
            try:
                self.wfile.write(data[:32768])
                time.sleep(0.4)
                for start in range(32768, end + 1, 32768):
                    self.wfile.write(data[start:start + 32768])
                    time.sleep(0.002)
            except ConnectionError:
                closed.set()
            return
        self.wfile.write(data[:end + 1])


def run(path, **options):
    requests.clear()
    origin = "preview.invalid" if "proxy" in options else f"127.0.0.1:{server.server_port}"
    config = dict(url=f"http://{origin}/{path}?sig={secret}", tool=str(tool), token=secret)
    config.update(options)
    with tempfile.TemporaryDirectory() as work:
        proc = subprocess.run([probe], input=json.dumps(config), capture_output=True,
                              cwd=work, text=True, timeout=15)
        assert secret not in proc.stdout + proc.stderr
        assert not list(Path(work).iterdir())
        assert proc.returncode == 0 and not proc.stderr, proc.stderr
        result = json.loads(proc.stdout)
        print(path, result, flush=True)
        assert result["bytes"] <= 8 * MiB and result["ms"] <= 10000
        return result


def failure(path, reason, **options):
    result = run(path, **options)
    assert result["error"] == reason and not result["frames"]
    return result["bytes"]


def serve(cleanup):
    httpd = cleanup.enter_context(ThreadingHTTPServer(("127.0.0.1", 0), Fixture))
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    cleanup.callback(httpd.shutdown)
    return httpd


with ExitStack() as cleanup:
    cleanup.enter_context(chdir(cleanup.enter_context(tempfile.TemporaryDirectory())))
    server = serve(cleanup)
    other = serve(cleanup)
    disconnected = threading.Event()
    closed = threading.Event()
    generate("main.mp4", "lime", 64, ["-movflags", "+faststart"])
    print("main", Path("main.mp4").stat().st_size)
    assert Path("main.mp4").stat().st_size > 8 * MiB
    result = run("main.mp4")
    assert result["frames"] == ["green"] and result["seconds"] == 64
    assert 0 < result["bytes"] <= 2 * MiB and result["ms"] <= 10000
    assert requests == [("/main.mp4", True, True, True)]
    generate("trailer.mp4", "red", 16, ["-movflags", "+faststart"])
    subprocess.run([tool, "-loglevel", "error", "-f", "lavfi", "-i", "color=blue:s=640x360",
                    "-frames:v", "1", "poster.png"], check=True)
    assert run("trailer.mp4")["frames"] == ["red"]

    for tier, bitrate in [("high", "2400k"), ("low", "1400k")]:
        generate(tier + ".m3u8", "yellow" if tier == "high" else "cyan", 64,
                 ["-b:v", bitrate, "-hls_time", "4", "-hls_playlist_type", "vod"])
        size = sum(p.stat().st_size for p in Path().glob(tier + "*.ts"))
        print(tier, size)
        assert size > 8 * MiB
    Path("master.m3u8").write_text(
        "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2400000\nhigh.m3u8\n"
        "#EXT-X-STREAM-INF:BANDWIDTH=1400000\nlow.m3u8\n")
    result = run("master.m3u8")
    assert result["frames"] == ["cyan"] and result["seconds"] == 64
    assert requests == [("/master.m3u8", True, True, True),
                        ("/low.m3u8", False, False, False), ("/low0.ts", False, False, False)]
    assert result["bytes"] == sum(Path(r[0][1:]).stat().st_size for r in requests)

    subprocess.run([tool, "-loglevel", "error", "-i", "main.mp4", "-c", "copy",
                    "tail.mp4"], check=True)
    assert failure("tail.mp4", "index") == 2 * MiB
    for name in ("ignored", "slow"):
        os.link("main.mp4", name + ".mp4")
    assert failure("ignored.mp4", "range") == 0 and closed.wait(1)
    closed.clear()
    assert failure("expired.mp4", "expired") == 0
    assert failure("main.mp4", "restricted", restricted=True) == 0 and not requests
    assert failure("main.mp4", "tool", tool="") == 0 and not requests
    assert 0 < failure("slow.mp4", "cancel", cancel="read") <= 32768
    assert closed.wait(1)
    closed.clear()
    assert failure("slow.mp4", "timeout", deadline=150) == 32768 and closed.wait(1)
    assert failure("main.mp4", "cancel", cancel="decode") == 2 * MiB
    assert run("trailer.mp4")["frames"] == ["red"]
    assert failure("redirect.mp4", "redirect") == 0 and len(requests) == 1
    assert run("main.mp4", proxy=server.server_port)["frames"] == ["green"]
    assert requests == [("/main.mp4", True, True, True)]

    low = Path("low.m3u8")
    original = low.read_text()
    low.write_text(original.replace("low0.ts", f"http://127.0.0.1:{other.server_port}/low0.ts"))
    failure("master.m3u8", "origin")
    assert len(requests) == 2
    low.write_text(original.replace("#EXTM3U", '#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI="key"'))
    failure("master.m3u8", "unsupported")
    assert len(requests) == 2
    low.write_text(original.replace("low0.ts", "large.ts"))
    assert failure("master.m3u8", "limit") == 8 * MiB
    assert disconnected.wait(2) and len(requests) == 3

    # Non-IDR segment starting halfway through a four-second GOP.
    subprocess.run([tool, "-loglevel", "error", "-i", "main.mp4", "-c", "copy",
                    "-f", "segment", "-segment_time", "2", "-break_non_keyframes", "1",
                    "split%d.ts"], check=True)
    low.write_text(original.replace("low0.ts", "split1.ts"))
    failure("master.m3u8", "decode")
    assert len(requests) == 3
