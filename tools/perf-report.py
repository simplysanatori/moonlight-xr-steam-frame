#!/usr/bin/env python3
"""Reads Moonlight XR's perf-<stamp>.csv files and writes a Markdown note.

    tools/perf-report.py [-o note.md] perf-a.csv [perf-b.csv ...]

One table row for each file and configuration in it (size, display rate, 3D, glow),
with the averages, 1 % low, missed frames, peak heat, time at 92 C or over, and the
benchmark's verdict. Older CSVs lack the newer columns: their cells read "-", and a
run that needs one of them to pass is "not judged".
"""
import argparse
import csv
import os
import sys

BENCH_WIDTH, BENCH_HEIGHT, BENCH_HZ = 3440, 1440, 144
NEW_FRAME_SHARE = 0.99
LOW1_FPS = 120.0
HOT_C = 92.0
ROW_S = 5.0


def num(row, name):
    try:
        return float(row.get(name) or "")
    except ValueError:
        return None


def mean(pairs):
    """Time weighted mean of (value, seconds), over the values there are."""
    have = [(v, s) for v, s in pairs if v is not None]
    total = sum(s for _, s in have)
    return sum(v * s for v, s in have) / total if total else None


def peak(values):
    have = [v for v in values if v is not None]
    return max(have) if have else None


def config_of(row):
    stereo = num(row, "stereo")
    source = row.get("source_3d") or ""
    if not source:
        source = "off" if stereo == 0 else "on"
    glow = num(row, "glow")
    return (int(num(row, "width") or 0), int(num(row, "height") or 0), round(num(row, "display_hz") or 0),
            source, None if glow is None else bool(glow))


def read_runs(path):
    """{configuration: [(row, seconds it covers)]} in the order first seen."""
    runs = {}
    before = None
    with open(path, newline="", encoding="utf-8", errors="replace") as f:
        for row in csv.DictReader(f):
            t = num(row, "t_s")
            if t is None or num(row, "width") is None:
                continue
            secs = t - before if before is not None else ROW_S
            if not 0 < secs <= 2 * ROW_S:
                secs = ROW_S
            before = t
            runs.setdefault(config_of(row), []).append((row, secs))
    return runs


def figures(rows):
    out = {"secs": sum(s for _, s in rows)}
    for name in ("video_fps", "low1_fps", "cpu_pct", "gpu_pct", "watts", "latency_ms"):
        out[name] = mean((num(r, name), s) for r, s in rows)
    out["low1_worst"] = min((v for v in (num(r, "low1_fps") for r, _ in rows) if v is not None), default=None)
    out["cpu_c"] = peak(num(r, "cpu_c") for r, _ in rows)
    out["gpu_c"] = peak(num(r, "gpu_c") for r, _ in rows)
    heat = [(peak((num(r, "cpu_c"), num(r, "gpu_c"))), s) for r, s in rows]
    out["hot_secs"] = sum(s for c, s in heat if c is not None and c >= HOT_C) if any(
        c is not None for c, _ in heat) else None
    counted = [(num(r, "missed"), num(r, "display_hz"), s) for r, s in rows]
    counted = [(m, hz * s) for m, hz, s in counted if m is not None and hz]
    out["missed"] = sum(m for m, _ in counted) if counted else None
    refreshes = sum(n for _, n in counted)
    out["new_share"] = max(0.0, 1.0 - out["missed"] / refreshes) if refreshes else None
    return out


def verdict(config, f):
    """("pass" | "fail" | "not judged" | "-", why)"""
    width, height, hz, source, glow = config
    if (width, height, hz) != (BENCH_WIDTH, BENCH_HEIGHT, BENCH_HZ) or source != "off" or glow:
        return "-", ""
    bad, unknown = [], []
    if f["video_fps"] is None:
        unknown.append("stream fps")
    elif f["video_fps"] < NEW_FRAME_SHARE * BENCH_HZ:
        bad.append("stream %.1f fps" % f["video_fps"])
    if f["new_share"] is None:
        unknown.append("missed frames")
    elif f["new_share"] < NEW_FRAME_SHARE:
        bad.append("%.1f %% of refreshes new" % (100 * f["new_share"]))
    if f["low1_fps"] is None:
        unknown.append("1 % low")
    elif f["low1_fps"] < LOW1_FPS:
        bad.append("1 %% low %.0f" % f["low1_fps"])
    if f["cpu_c"] is None and f["gpu_c"] is None:
        unknown.append("heat")
    elif peak((f["cpu_c"], f["gpu_c"])) >= HOT_C:
        bad.append("reached %.0f C" % peak((f["cpu_c"], f["gpu_c"])))
    if glow is None:
        unknown.append("glow")
    if bad:
        return "fail", ", ".join(bad)
    if unknown:
        return "not judged", "no " + ", ".join(unknown)
    return "pass", ""


def cell(value, form="%.0f"):
    return "-" if value is None else form % value


def clock(secs):
    return "%d:%02d" % divmod(int(round(secs)), 60)


def report(paths):
    table, verdicts = [], {"pass": 0, "fail": 0, "not judged": 0, "-": 0}
    empty = []
    for path in paths:
        name = os.path.basename(path)
        runs = read_runs(path)
        if not runs:
            empty.append(name)
        for config, rows in runs.items():
            f = figures(rows)
            result, why = verdict(config, f)
            verdicts[result] += 1
            width, height, hz, source, glow = config
            setup = "%dx%d at %d, 3D %s, glow %s" % (width, height, hz, source,
                                                    "-" if glow is None else "on" if glow else "off")
            table.append("| " + " | ".join((
                name, setup, clock(f["secs"]), cell(f["video_fps"], "%.1f"), cell(f["low1_fps"]),
                cell(f["low1_worst"]), cell(f["missed"]), cell(f["cpu_pct"]), cell(f["gpu_pct"]),
                cell(f["watts"], "%.1f"), cell(f["latency_ms"], "%.1f"), cell(f["cpu_c"]), cell(f["gpu_c"]),
                "-" if f["hot_secs"] is None else clock(f["hot_secs"]),
                result + (": " + why if why else ""))) + " |")
    lines = [
        "# Performance report", "",
        "Benchmark: %dx%d at %d Hz, 3D off (side by side off), glow off. Pass: at least %d %% of refreshes with a "
        "new frame (none missed by the app, and the stream at that rate too), 1 %% low %.0f or better, and never "
        "%.0f C." % (BENCH_WIDTH, BENCH_HEIGHT, BENCH_HZ, round(100 * NEW_FRAME_SHARE), LOW1_FPS, HOT_C), "",
        "Averages are weighted by time. 1 % low is the mean of the rows' figures, each over about 5 s; worst is "
        "the lowest row. CPU, GPU and W are one second in every five. Heat is the peak in C.", "",
        "Passed %d, failed %d, not judged %d, other configurations %d." % (
            verdicts["pass"], verdicts["fail"], verdicts["not judged"], verdicts["-"]), "",
        "| File | Configuration | Time | fps | 1 % low | Worst | Missed | CPU % | GPU % | W | Latency ms | CPU C | "
        "GPU C | At 92 C+ | Benchmark |",
        "|" + "---|" * 15,
    ] + table
    if empty:
        lines += ["", "No rows: " + ", ".join(empty)]
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("csv", nargs="+")
    ap.add_argument("-o", "--out", help="the note to write (default: standard output)")
    args = ap.parse_args()
    text = report(args.csv)
    if args.out:
        with open(args.out, "w", encoding="utf-8") as f:
            f.write(text)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
