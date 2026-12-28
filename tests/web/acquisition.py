"""Run from repo root under devenv with the ticket 01 local VOD fixtures."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / ".scratch/v0.7/episode-probe"))
from fixture import Site, make_media


class EpisodeSite(Site):
    def page(self, episode):
        html = super().page(episode)
        html = html.replace(b"<nav ", b'<nav data-season-id="sea-s1" ')
        html = html.replace(b"nav.append(link);", b'link.dataset.episodeId = "sea-" + n; nav.append(link);')
        if self.review and episode == 7 and self.actions.count(7) == 1:
            html = html.replace(b"faults && n === 7", b"n === 7")
        elif self.review and episode == 7:
            # Chromium 可能复用已解码的 MP4，显式请求当前源以验证本轮候选。
            html = html.replace(b"else player.src = url;", b"""else {
                fetch(url, {cache:"no-store", headers:{Range:"bytes=0-4095"}});
                player.src = url;
            }""")
        if self.current:
            html = html.replace(b"list(0);", b"switchTo(1);")
        if self.fragment:
            html = html.replace(b"play(n);", b"location.hash = String(n); play(n);")
        if self.early:
            # 先取第 8 集子清单，再取主清单。只请求一次子清单，防止第二次响应掩盖丢失的时长。
            variant = next(line for line in self.files[self.sources[8]["url"]].read_text().splitlines()
                           if line and not line.startswith("#"))
            html = html.replace(b"const master = await", b"""
                const early = url === new URL(sources[8].url, location.href).href
                    ? await (await fetch(new URL(%s, url))).text() : "";
                const master = await""" % json.dumps(variant).encode())
            html = html.replace(b"const manifest = await", b"const manifest = early || await")
        if self.same:
            html = html.replace(b"const master = await", b"""
                if (url === new URL(sources[2].url, location.href).href)
                    fetch(new URL('audio.m3u8', url));
                const master = await""")
        if episode == 2:
            audio = self.sources[2]["url"].rsplit("/", 1)[0] + "/audio.m3u8"
            html += f"<script>fetch('{audio}')</script>".encode()
        if self.gate and (episode == 4 or self.same):
            # Simulate the user's play gesture only after the drawer is reopened.
            html += b"""<script>
            document.addEventListener('visibilitychange', () => {
                if (!document.hidden) document.querySelector('main button')?.click()
            })
            </script>"""
        return html


with tempfile.TemporaryDirectory() as folder:
    media = make_media(Path(folder))
    master = media[2]
    subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-f", "lavfi", "-i",
                    "anullsrc=sample_rate=44100", "-t", "10", "-c:a", "aac", "-f", "hls",
                    "-hls_playlist_type", "vod", "audio.m3u8"], cwd=master.parent, check=True, timeout=30)
    playlist = master.read_text().replace("#EXTM3U\n", '#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,'
        'GROUP-ID="sound",NAME="中文",LANGUAGE="zh",URI="audio.m3u8"\n')
    master.write_text(playlist.replace("#EXT-X-STREAM-INF:", '#EXT-X-STREAM-INF:AUDIO="sound",'),
                      encoding="utf-8", newline="\n")
    for case in (sys.argv[1:] or ("same-current", "same-fragment", "same-fold", "same-gate",
                                 "same-early", "same-faults", "same-stale", "same-rebuilt", "same-competing",
                                 "linked-fold", "linked-gate", "linked-review", "linked-submit")):
        samples = media.copy()
        if case in ("linked-review", "linked-submit"):
            # 预览支持前置 moov 的分段读取。保留第 7 集的画面标记，用 free 盒模拟大文件。
            video = media[7].parent / "seven.mp4"
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", str(media[7]),
                            "-map", "0:v:0", "-c", "copy", "-movflags", "faststart", str(video)],
                           check=True, timeout=30)
            with video.open("ab") as output:
                output.write((2**21 + 8).to_bytes(4, "big") + b"free" + bytes(2**21))
            samples[7] = video
        with EpisodeSite(samples, case) as site:
            numbers = [1, 2, 4, 5, 6, 7, 8, 9, 10]
            site.current = case == "same-current"
            site.early = case == "same-early"
            site.review = case in ("linked-review", "linked-submit")
            site.fragment = case == "same-fragment"
            review = [4, 5, 6, 7, 8] if site.faults else [8] if site.stale or site.rebuilt else []
            if site.review:
                review = [7]
            config = dict(home=site.home, gate=site.gate, current=site.current, case=case,
                          seven=site.origin + site.sources[7]["url"] if site.review else "",
                          tool=str(Path(os.environ["LOCALAPPDATA"]) / "OctoGrab/OctoGrab/backends/ffmpeg/ffmpeg.exe"),
                          urls=["" if n in review else site.origin + site.sources[n]["url"] for n in numbers])
            subprocess.run(["build/msvc-ninja/tst_webselection.exe", "-input", "tests/web/acquisition.qml"],
                           env=dict(os.environ, OCTOGRAB_TEST_SITE=json.dumps(config),
                                    QT_FORCE_STDERR_LOGGING="1"), check=True, timeout=90)
            assert site.actions == (numbers[1:] if site.current else numbers + ([7] if site.review else [])), site.actions
            assert site.interventions == ([4] if site.gate else []), site.interventions
            print(case, site.actions, flush=True)
