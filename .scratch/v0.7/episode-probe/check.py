"""Black-box checks for ticket 01. No expected markers or paths go to the matcher."""

import argparse
from datetime import datetime
import json
import os
from pathlib import Path
import subprocess
import tempfile

from fixture import MARKS, Site, make_media


ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build" / "v07-episodes"
SELECTED = [1, 2, 4, 5, 6, 7, 8, 9, 10]
CASES = ["linked", "same", "linked-fold", "same-fold", "linked-gate", "same-gate",
         "same-faults", "same-stale", "same-rebuilt", "same-competing"]


def picture(path):
    """Read the eight black/white squares from the actual encoded frame."""
    pixels = subprocess.check_output([
        "ffmpeg", "-v", "error", "-i", path, "-frames:v", "1",
        "-vf", "scale=320:180", "-pix_fmt", "gray", "-f", "rawvideo", "-",
    ], timeout=10)
    assert len(pixels) == 320 * 180, path
    return sum((pixels[20 * 320 + 40 * i + 20] > 128) << i for i in range(8))


def verify_media(media):
    for name, path in media.items():
        if path.suffix == ".m3u8":
            variants = [path.parent / line for line in path.read_text().splitlines()
                        if line and not line.startswith("#")]
            assert len(variants) == 2, name
            assert all(picture(child) == MARKS[name] for child in variants), name
        else:
            assert picture(path) == MARKS[name], name


def check(site, report):
    assert report["observersReady"], "WebView2 observation setup failed"
    assert report.get("starts") == 1, "expected one click on 获取所选"
    assert report["accepted"] == report["before"] == report["after"] == 0
    assert report.get("finished") and report["entries"] == 0, "expected confirmation without submission"
    assert not report["focusWhileHidden"]
    expected_changes = [False] if site.fold else []
    if site.gate:
        expected_changes.append(True)
    assert report["visibilityChanges"] == expected_changes
    if site.gate:
        assert [p["episode"] for p in report.get("pauses", [])] == [4], report.get("pauses")
        pause = report["pauses"][0]
        assert pause["done"] == [1, 2] and pause["prompt"], pause
        assert not pause["controller"] and not pause["shown"] and not pause["focus"], pause
        assert pause["visibility"] == "hidden" and pause["toggleFocus"], pause
        if site.same:
            assert pause["active"] == 2 and pause["titleNumber"] == 4, pause
            assert pause["frame"] == MARKS[2], pause
        assert site.interventions == [4], site.interventions
    else:
        assert report.get("pauses", []) == [], (report.get("pauses"), report["results"])
    assert site.actions == SELECTED, site.actions
    assert site.visits == ([0] if site.same else [0] + SELECTED), site.visits
    assert [row["episode"] for row in report["results"]] == SELECTED, report["results"]

    network = report.pop("events")

    def events(name, until=None, *, variant=False):
        media_id = site.media_id(name, variant=variant)
        return [(event["during"], event["kind"]) for event in network[:until]
                if event["id"] == media_id]

    assert not events(3), events(3)
    late = events("LATE")
    assert site.late == [2, 4], site.late
    # Destroying the previous document may suppress its response callback.
    if site.same or len(late) > 1:
        assert late == [(2, "request"), (4, "response")], ("late response", late)
    else:
        assert late == [(2, "request")], late
    assert (4, "response") in events(5), ("missing prefetch", events(5))
    if site.gate:
        before = events(5, pause.pop("eventCount"))
        assert before == [(4, "request"), (4, "response"), (4, "candidate")], before
        pause["prefetchBeforeTakeover"] = before
        print("  paused", pause)
    for name in ("TRAILER", "AD"):
        assert all((n, "response") in events(name) for n in SELECTED), events(name)
    report.update(actions=site.actions, visits=site.visits, interventions=site.interventions,
                  serverRelease=site.late, late=late, prefetch=events(5))
    print("  late", late, "prefetch", events(5))
    if site.faults:
        assert events(4)[:4] == [(2, "request"), (4, "request"), (4, "response"), (4, "response")], events(4)
        for n, other in ((5, "INTRO"), (6, "INTRO"), (7, "ALTERNATE"), (8, "ALTERNATE")):
            assert all((n, "candidate") in events(key) for key in (other, n)), (n, events(other), events(n))
        report["overlap"] = events(4)
        print("  overlap", events(4))
    for row in report["results"]:
        number = row["episode"]
        hidden = site.fold and number >= 2 and not (site.gate and number >= 4)
        assert row["shown"] == row["controller"] == (not hidden), row
        assert row["visibility"] == ("hidden" if hidden else "visible"), row
        assert row["muted"], row
        if hidden:
            assert not row["focus"] and row["toggleFocus"], row
        if (site.stale or site.rebuilt) and number == 8:
            assert (8, "candidate") in events(8) and row["frame"] == MARKS[7], (row, events(8))
            assert row["sourceChanged"] == site.rebuilt, row
            if site.rebuilt:
                assert (8, "candidate") in events(7), events(7)
            variants = [n for n in (7, 8) if (8, "response") in events(n, variant=True)]
            expected = [7, 8] if site.competing else [7] if site.rebuilt else [8]
            assert variants == expected, variants
            assert row["status"] == "review" and "candidate" not in row, row
            row["loadedVariantsFor"] = variants
            print(f"  {number:2} review old player={row['frame']:02X} variants={variants}")
            continue
        if site.faults and number in (4, 5, 6, 7, 8):
            assert row["status"] == "review" and "candidate" not in row, row
            expected = MARKS["INTRO"] if number in (5, 6) else MARKS[number]
            assert row["frame"] == expected, row
            print(f"  {number:2} review player={row['frame']:02X}")
            continue
        assert row["status"] == "matched", row
        assert (number, "candidate") in events(number), events(number)
        path = site.media_by_id[row.pop("candidate")]
        actual = picture(path)
        expected = MARKS[number]
        row.update(expected=expected, decoded=actual)
        print(f"  {number:2} {row['protocol']} expected={expected:02X} actual={actual:02X} "
              f"player={row['frame']:02X} {row['visibility']} playing={row['playing']} t={row['time']:.2f}")
        assert row["frame"] == actual == expected, (number, path.name, actual, expected)
        assert row["protocol"] == ("HLS" if path.suffix == ".m3u8" else "MP4"), row
        if row["protocol"] == "HLS":
            assert sorted(row["heights"]) == [90, 180], row
            assert row["duration"] == 10, row
            assert (number, "response") in events(number, variant=True)


def run(media, case):
    print(case, flush=True)
    with Site(media, case) as site, tempfile.TemporaryDirectory(dir=BUILD) as temp:
        result = subprocess.run([
            BUILD / "episode_probe.exe", site.home, "1-10", "3",
            *(["--fold"] if site.fold else []),
            *(["--intervene"] if site.gate else []),
        ], stdout=subprocess.PIPE, env=dict(os.environ, TMP=temp, TEMP=temp), timeout=90, check=True)
        report = json.loads(result.stdout)
        check(site, report)
        assert not list(Path(temp).glob("episode_probe-*/EBWebView")), "WebView2 profile still open"
        print(f"PASS {case}  queue {report['before']} -> {report['after']}", flush=True)
        return report


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Run without Python optimization: checks require assertions.")
    parser = argparse.ArgumentParser()
    parser.add_argument("cases", nargs="*", default=CASES, help=" / ".join(CASES))
    args = parser.parse_args()
    if set(args.cases) - set(CASES):
        parser.error("unknown case, choose from " + ", ".join(CASES))
    results = {}
    with tempfile.TemporaryDirectory(dir=BUILD) as temp:
        media = make_media(Path(temp))
        verify_media(media)
        for case in args.cases:
            results[case] = run(media, case)
    if args.cases == CASES:
        summary = dict(completed=datetime.now().astimezone().isoformat(), cases=results)
        (BUILD / "report.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(f"PASS {len(args.cases)} cases")
