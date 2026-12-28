"""Disposable, loopback-only TV pages. The server owns every route and marker."""

import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
from threading import Event, Thread
from urllib.parse import urljoin


# Markers are deliberately unrelated to the episode numbers or request order.
MARKS = {1: 0xA6, 2: 0x37, 3: 0xB5, 4: 0x49, 5: 0xDC,
         6: 0x63, 7: 0x92, 8: 0xE1, 9: 0x5A, 10: 0x8D,
         "TRAILER": 0x19, "AD": 0xF6, "INTRO": 0x2D, "ALTERNATE": 0xCA}


def make_media(root):
    paths = {}
    font = (Path(os.environ["WINDIR"]) / "Fonts" / "consolab.ttf").as_posix().replace(":", r"\:")
    for name, marker in MARKS.items():
        folder = root / secrets.token_hex(8)
        folder.mkdir()
        label = f"EPISODE {name:02}" if isinstance(name, int) else name
        duration = {"TRAILER": 16, "AD": 4}.get(name, 10)
        filters = [
            f"drawbox=x={40*i}:y=0:w=40:h=40:c={'white' if marker >> i & 1 else 'black'}:t=fill"
            for i in range(8)
        ]
        filters.append(f"drawtext=fontfile='{font}':text='{label}':fontsize=36:"
                       "fontcolor=white:x=(w-text_w)/2:y=86")
        common = ["ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i",
                  f"color=c=0x164669:s=320x180:r=12:d={duration}," + ",".join(filters),
                  "-c:v", "libx264", "-profile:v", "baseline", "-level:v", "3.0",
                  "-g", "24", "-pix_fmt", "yuv420p", "-threads", "2"]
        if name in (2, 5, 7, 8, 10, "ALTERNATE"):
            paths[name] = folder / "index.m3u8"
            output = ["-map", "0:v", "-map", "0:v", "-b:v:0", "180k", "-b:v:1", "80k",
                      "-filter:v:1", "scale=160:90", "-f", "hls", "-hls_playlist_type", "vod",
                      "-hls_time", "2", "-hls_segment_type", "fmp4", "-master_pl_name", "index.m3u8",
                      "-var_stream_map", "v:0 v:1", "%v/list.m3u8"]
        else:
            paths[name] = folder / "index.mp4"
            output = ["-movflags", "+faststart", paths[name]]
        subprocess.run(common + output, cwd=folder, timeout=30, check=True)
    return paths


class Server(ThreadingHTTPServer):
    # Let HTTP/1.0 clients open their next connections while the two held
    # responses and parallel media requests are still in flight.
    request_queue_size = 32


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        if self.path not in ("/selection", "/manual"):
            return self.send_error(404)
        number = int(self.rfile.read(int(self.headers["Content-Length"])))
        site = self.server.site
        (site.actions if self.path == "/selection" else site.interventions).append(number)
        self.send_bytes(b"ok", "text/plain")

    def do_GET(self):
        site = self.server.site
        if self.path in site.pages:
            episode = site.pages.index(self.path)
            site.visits.append(episode)
            if episode:
                site.actions.append(episode)
            return self.send_bytes(site.page(episode), "text/html; charset=utf-8")
        path = site.files.get(self.path)
        if path is None:
            return self.send_error(404)
        if self.path == site.sources["LATE"]["url"]:
            site.late.append(site.actions[-1])
            # The second request from episode 2 cannot complete until episode 4 prefetches 5.
            if not site.prefetched.wait(8):
                return self.send_error(504)
            site.late.append(site.actions[-1])
        if self.path == site.sources[5]["url"]:
            site.prefetched.set()
        if site.faults and self.path == site.sources[4]["url"]:
            if self.headers.get("Range") == "bytes=0-4095":
                if not site.overlap.wait(8):
                    return self.send_error(504)
            else:
                site.overlap.set()
        mime = {".m3u8": "application/vnd.apple.mpegurl", ".m4s": "video/iso.segment",
                ".mp4": "video/mp4"}[path.suffix]
        self.send_bytes(path.read_bytes(), mime)

    def send_bytes(self, data, mime):
        size = len(data)
        span = re.fullmatch(r"bytes=(\d+)-(\d*)", self.headers.get("Range", ""))
        if span:
            first = int(span[1])
            last = min(int(span[2] or size - 1), size - 1)
            if first > last:
                return self.send_error(416)
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {first}-{last}/{size}")
            data = data[first:last+1]
        else:
            self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Cache-Control", "no-store")
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


class Site:
    def __init__(self, media, case):
        self.server = Server(("127.0.0.1", 0), Handler)
        self.server.site = self
        self.thread = Thread(target=self.server.serve_forever, args=(0.05,), daemon=True)
        self.origin = f"http://127.0.0.1:{self.server.server_port}"
        self.pages = ["/" + secrets.token_hex(8) for _ in range(11)]
        self.home = self.origin + self.pages[0]
        self.same = case.startswith("same")
        self.gate = case.endswith("-gate")
        self.fold = self.gate or case.endswith("-fold")
        self.faults = case.endswith("-faults")
        self.stale = case.endswith("-stale")
        self.competing = case.endswith("-competing")
        self.rebuilt = self.competing or case.endswith("-rebuilt")
        self.late = []
        self.overlap = Event()
        self.actions = []
        self.interventions = []
        self.visits = []
        self.files = {}
        self.prefetched = Event()
        self.media_by_id = {}
        self.sources = {}
        for name, path in media.items():
            prefix = "/" + secrets.token_hex(8) + "/"
            url = prefix + "video"
            self.sources[name] = dict(url=url, hls=path.suffix == ".m3u8")
            self.media_by_id[self.media_id(name)] = path
            self.files[url] = path
            for child in path.parent.rglob("*"):
                if child.is_file() and child != path:
                    self.files[prefix + child.relative_to(path.parent).as_posix()] = child
        late = self.sources[2]["url"] + "?v=" + secrets.token_hex(8)
        self.sources["LATE"] = dict(url=late)
        self.files[late] = media[2]

    def media_id(self, name, *, variant=False):
        url = self.origin + self.sources[name]["url"]
        if variant:
            master = self.files[self.sources[name]["url"]].read_text().splitlines()
            url = urljoin(url, next(line for line in master if line and not line.startswith("#")))
        return hashlib.sha256(url.encode()).hexdigest()

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def page(self, episode):
        config = dict(pages=[] if self.same else self.pages, sources=self.sources, current=episode,
                      gate=self.gate, faults=self.faults, stale=self.stale, rebuilt=self.rebuilt,
                      competing=self.competing)
        template = Path(__file__).with_name("show.html").read_text(encoding="utf-8")
        return template.replace("/*CONFIG*/", json.dumps(config)).encode()
