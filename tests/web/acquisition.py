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
