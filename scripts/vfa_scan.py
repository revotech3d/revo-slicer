#!/usr/bin/env python3
"""Measures at which belt speeds the XY motors of a Klipper printer resonate (VFA) and prints the bands for the
slicer's "Motor resonance speeds" printer setting.

Run it on the printer's host, next to Klipper and Moonraker, with an accelerometer on the toolhead configured in
Klipper. It drives the toolhead: stay at the machine, home it first and make sure the travel is clear.

For each motor the toolhead makes constant-speed moves over a range of speeds, Klipper records the accelerometer
during each move, and the vibration at the motor's full-step and electrical-cycle frequencies is measured. On a
CoreXY printer each motor is measured alone by moving along a diagonal, where the other motor stands still.

    python3 vfa_scan.py --corexy --center 175,175 --length 120 --min 20 --max 250 --step 5
"""

import argparse
import csv
import glob
import json
import math
import os
import sys
import time
import urllib.request

import numpy as np


def gcode(url, script):
    req = urllib.request.Request(url + "/printer/gcode/script", data=json.dumps({"script": script}).encode(),
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=600) as r:
        r.read()


def printing(url):
    with urllib.request.urlopen(url + "/printer/objects/query?print_stats", timeout=10) as r:
        return json.load(r)["result"]["status"]["print_stats"]["state"] in ("printing", "paused")


def read_samples(name, timeout=10.0):
    # Klipper writes the record in the background after the measurement stops.
    deadline = time.time() + timeout
    while True:
        files = sorted(glob.glob(f"/tmp/*-{name}.csv"), key=os.path.getmtime)
        if files and time.time() - os.path.getmtime(files[-1]) > 0.3:
            break
        if time.time() > deadline:
            raise RuntimeError(f"no accelerometer data for {name}")
        time.sleep(0.2)
    t, a = [], []
    with open(files[-1]) as f:
        for row in csv.reader(line for line in f if not line.startswith("#")):
            t.append(float(row[0]))
            a.append([float(v) for v in row[1:4]])
    return np.array(t), np.array(a)


def band_power(t, a, freq, rel_width=0.04):
    """Vibration power at `freq` (Hz) in the middle, constant-speed part of the record."""
    n = len(t)
    t, a = t[n // 5: n - n // 5], a[n // 5: n - n // 5]
    if len(t) < 64:
        return float("nan")
    rate = (len(t) - 1) / (t[-1] - t[0])
    if freq * (1 + rel_width) >= rate / 2:
        return float("nan")  # above the Nyquist frequency of the accelerometer
    a = a - a.mean(axis=0)
    win = np.hanning(len(t))[:, None]
    spec = np.abs(np.fft.rfft(a * win, axis=0)) ** 2
    f = np.fft.rfftfreq(len(t), 1.0 / rate)
    sel = (f > freq * (1 - rel_width)) & (f < freq * (1 + rel_width))
    return float(spec[sel].sum() / len(t)) if sel.any() else float("nan")


def bands_from(speeds, power, factor):
    """Speeds whose power stands `factor` times above the median, merged into bands."""
    valid = [p for p in power if not math.isnan(p)]
    if not valid:
        return []
    limit = factor * float(np.median(valid))
    bands, start = [], None
    for v, p in zip(speeds, power):
        bad = not math.isnan(p) and p > limit
        if bad and start is None:
            start = v
        if not bad and start is not None:
            bands.append((start, prev))
            start = None
        prev = v
    if start is not None:
        bands.append((start, prev))
    return bands


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--moonraker", default="http://localhost:7125")
    ap.add_argument("--chip", default="adxl345", help="accelerometer name in Klipper's config")
    ap.add_argument("--corexy", action="store_true")
    ap.add_argument("--center", required=True, help="X,Y of the middle of the test moves")
    ap.add_argument("--length", type=float, default=100.0, help="mm of toolhead travel per move")
    ap.add_argument("--min", type=float, default=20.0, help="lowest belt speed, mm/s")
    ap.add_argument("--max", type=float, default=250.0, help="highest belt speed, mm/s")
    ap.add_argument("--step", type=float, default=5.0)
    ap.add_argument("--rotation-distance", type=float, default=40.0, help="mm of belt per motor turn")
    ap.add_argument("--full-steps", type=int, default=200, help="full steps per motor turn")
    ap.add_argument("--accel", type=float, default=3000.0, help="mm/s² for the test moves")
    ap.add_argument("--factor", type=float, default=4.0, help="how far above the median a band must stand")
    args = ap.parse_args()

    url = args.moonraker
    if printing(url):
        sys.exit("The printer is printing; measure when it is idle.")
    cx, cy = (float(v) for v in args.center.split(","))
    step_mm = args.rotation_distance / args.full_steps

    # Motor directions: each tuple is the toolhead direction that turns one motor alone, and the motor's belt speed
    # per mm/s of toolhead speed.
    if args.corexy:
        motors = {"A": ((1 / math.sqrt(2), 1 / math.sqrt(2)), math.sqrt(2)), "B": ((1 / math.sqrt(2), -1 / math.sqrt(2)), math.sqrt(2))}
    else:
        motors = {"X": ((1.0, 0.0), 1.0), "Y": ((0.0, 1.0), 1.0)}

    speeds = list(np.arange(args.min, args.max + 1e-9, args.step))
    gcode(url, f"SET_VELOCITY_LIMIT ACCEL={args.accel}\nG90")
    all_bands = []
    for name, ((ux, uy), k) in motors.items():
        half = args.length / 2
        p0 = (cx - ux * half, cy - uy * half)
        p1 = (cx + ux * half, cy + uy * half)
        step_power, cycle_power = [], []
        print(f"Motor {name}:")
        for i, belt in enumerate(speeds):
            v = belt / k
            start, end = (p0, p1) if i % 2 == 0 else (p1, p0)
            tag = f"vfa_{name}_{int(round(belt * 10))}"
            gcode(url, f"G1 X{start[0]:.3f} Y{start[1]:.3f} F6000\nM400\n"
                       f"ACCELEROMETER_MEASURE CHIP={args.chip}\n"
                       f"G1 X{end[0]:.3f} Y{end[1]:.3f} F{v * 60:.1f}\nM400\n"
                       f"ACCELEROMETER_MEASURE CHIP={args.chip} NAME={tag}")
            t, a = read_samples(tag)
            step_power.append(band_power(t, a, belt / step_mm))
            cycle_power.append(band_power(t, a, belt / (4 * step_mm)))
            print(f"  {belt:6.1f} mm/s  full step {step_power[-1]:10.3g}  cycle {cycle_power[-1]:10.3g}")
        bands = bands_from(speeds, step_power, args.factor) + bands_from(speeds, cycle_power, args.factor)
        print(f"  bands: {', '.join(f'{lo:g}-{hi:g}' for lo, hi in bands) or 'none'}")
        all_bands += bands

    # Widen each band by half a step, so the edge speeds measured as clean stay outside it, and merge.
    merged = []
    for lo, hi in sorted((lo - args.step / 2, hi + args.step / 2) for lo, hi in all_bands):
        if merged and lo <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], hi))
        else:
            merged.append((lo, hi))
    print("\nMotor resonance speeds for the slicer:")
    print(", ".join(f"{max(lo, 0):g}-{hi:g}" for lo, hi in merged) or "(none found)")


if __name__ == "__main__":
    main()
