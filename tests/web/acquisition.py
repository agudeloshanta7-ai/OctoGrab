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


class LinkedSite(Site):
    def page(self, episode):
        html = super().page(episode)
        if episode == 2:
            audio = self.sources[2]["url"].rsplit("/", 1)[0] + "/audio.m3u8"
            html += f"<script>fetch('{audio}')</script>".encode()
        if episode == 4 and self.gate:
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
    for case in ("linked-fold", "linked-gate"):
        with LinkedSite(media, case) as site:
            numbers = [1, 2, 4, 5, 6, 7, 8, 9, 10]
            config = dict(home=site.home, gate=site.gate,
                          urls=[site.origin + site.sources[n]["url"] for n in numbers])
            subprocess.run(["build/msvc-ninja/tst_webselection.exe", "-input", "tests/web/acquisition.qml"],
                           env=dict(os.environ, OCTOGRAB_TEST_SITE=json.dumps(config),
                                    QT_FORCE_STDERR_LOGGING="1"), check=True, timeout=90)
            assert site.actions == numbers, site.actions
            assert site.interventions == ([4] if site.gate else []), site.interventions
            print(case, site.actions, flush=True)
