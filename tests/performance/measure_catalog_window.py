"""T-071 / T-072 / T-073 / T-092. Run paired cold/warm window trials on an isolated synthetic library."""
import argparse
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_scale import environment

CACHE = Path(__file__).resolve().parents[2] / ".cache"


def stats(samples):
    ordered = sorted(samples)
    if not ordered:
        return None
    return dict(median=statistics.median(ordered), p95=ordered[math.ceil(.95 * len(ordered)) - 1])


def summarize(rows):
    if "details_ms" in rows[0]:
        return {key: stats([r[key] for r in rows]) for key in
                ("first_ms", "details_ms", "files_ms", "thumbnail_ms", "full_ms", "enter_ms", "next_ms")}
    if "variant" in rows[0]:
        values = {key: stats([r[key] for r in rows]) for key in (
            "over_16_fraction", "over_33_fraction", "image_cache_peak_bytes", "end_peak_bytes", "requests")}
        values["page_ms"] = stats([t for r in rows for t in r["page_ms"]])
        return values
    values = {key: stats([r[key] for r in rows]) for key in (
        "first_ms", "end_ms", "sort_ms", "select_all_ms", "to_cards_ms", "to_table_ms", "end_peak_bytes")}
    if "facet_page_ms" in rows[0]:
        for key in ("search_ms", "facet_page_ms", "facet_counts_ms", "tree_page_ms"):
            values[key] = stats([r[key] for r in rows])
    values["page_ms"] = stats([t for r in rows for t in r["page_ms"]])
    for size in ("small", "large"):
        values[size + "_ms"] = stats([r[size]["fill_ms"] for r in rows])
    for threshold in (16, 33):
        values[f"over_{threshold}_fraction"] = stats([r[f"over_{threshold}_fraction"] for r in rows])
    return values


def run(args):
    work = CACHE / ("t073" if args.viewer else "t092" if args.variant else "t072" if args.search else "t071")
    library = args.library.resolve(strict=True)
    if not library.is_relative_to(work.resolve()) or library == work.resolve():
        raise ValueError("Expected a disposable library in the scenario directory")
    thumbs = library / ".am/cache/thumbs"
    if thumbs.exists() or thumbs.is_symlink() or thumbs.resolve() != thumbs:
        raise ValueError("A new library with no existing thumbnail cache is required")
    report = dict(task="T-073" if args.viewer else "T-092" if args.variant else "T-072" if args.search else "T-071", started=datetime.now(timezone.utc).isoformat(),
                  environment=environment(work, args.storage, False), os_cache="uncontrolled",
                  p95_method="nearest_rank", runs=[], summary={})

    def save():
        args.output.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf8")

    if args.probe_show:
        report["probe_show"] = args.probe_show
    for platform in args.platforms:
        for trial in range(args.pairs):
            with tempfile.TemporaryDirectory(dir=work) as tmp:
                env = dict(os.environ, QT_QPA_PLATFORM=platform, TMP=tmp, TEMP=tmp, TMPDIR=tmp, AM_LOG_DIR=tmp)
                try:
                    if args.probe_show:
                        env["AM_MEASURE_SHOW"] = "1"
                        if args.probe_show == "gdi":
                            env["QT_QPA_PLATFORM"] = "windows:fontengine=gdi"
                    for mode in (("cold",) if args.probe_show else ("cold", "warm")):
                        cmd = [args.measure.resolve(), "--measure", args.variant or ("viewer" if args.viewer else "search" if args.search else "catalog"), "--config-dir",
                               Path(tmp) / mode, library]
                        start = time.time_ns()
                        process = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, timeout=1800, cwd=work)
                        row = json.loads(process.stdout)
                        row.update(cache=mode, trial=trial, first_ms=(row.pop("first_epoch_us")*1000-start)/1e6)
                        report["runs"].append(row)
                        save()
                        process.check_returncode()
                        if row["platform"] != platform:
                            raise ValueError("Unexpected platform")
                        if args.viewer:
                            if (row["asset_id"] == row["next_id"] or
                                    not 0 <= row["files_ms"] <= row["details_ms"] <= row["thumbnail_ms"] <= row["full_ms"] or
                                    min(row["enter_ms"], row["next_ms"]) < 0):
                                raise ValueError("Incomplete viewer trace")
                            continue
                        if row["end_rows"] != row["assets"]:
                            raise ValueError("Incomplete scroll result")
                        frames = row["frame_ms"]
                        for threshold in (16, 33):
                            row[f"over_{threshold}_fraction"] = sum(t > threshold for t in frames)/len(frames) if frames else 0
                        save()
                        if args.search and row["facet_page_ms"] > 1000:
                            raise RuntimeError("T-072 review threshold reached, trace saved")
                        if args.variant:
                            if (row.get("variant") != args.variant or len(row["page_ms"]) != 50 or
                                    not frames or not row["requests"] or not row["image_cache_peak_bytes"]):
                                raise ValueError("Incomplete thumbnail comparison")
                        elif row["assets"] >= 225000:
                            if len(row["page_ms"]) != 50 or not frames:
                                raise ValueError("Incomplete scroll trace")
                            # Sh-21 retains the first-page limit as a reported deviation.
                            row["first_over_1000"] = row["first_ms"] > 1000
                            save()
                            if row["over_33_fraction"] > .5:
                                raise RuntimeError("T-071 review threshold reached, trace saved")
                finally:
                    # Only this trial's freshly created directory is moved into
                    # the temporary directory. Never touch existing user caches.
                    if thumbs.is_dir() and thumbs.resolve() == thumbs:
                        thumbs.rename(Path(tmp) / "trial-thumbs")
        if args.probe_show:
            return
        report["summary"][platform] = {
            mode: summarize([r for r in report["runs"] if r["platform"] == platform and r["cache"] == mode])
            for mode in ("cold", "warm")}
        save()
        if args.viewer and report["summary"][platform]["warm"]["details_ms"]["median"] > 300:
            raise RuntimeError("T-073 warm Details median above 300 ms")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    scenario = parser.add_mutually_exclusive_group()
    scenario.add_argument("--viewer", action="store_true")
    scenario.add_argument("--search", action="store_true")
    scenario.add_argument("--variant", choices=("cards", "32", "64", "96"))
    parser.add_argument("--measure", type=Path, required=True)
    parser.add_argument("--library", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--storage", required=True)
    parser.add_argument("--platforms", nargs="+", default=["windows", "offscreen"])
    parser.add_argument("--pairs", type=int, default=3)
    parser.add_argument("--probe-show", choices=("default", "gdi"))
    options = parser.parse_args()
    if options.probe_show:
        options.platforms, options.pairs = ["windows"], 1
    run(options)
