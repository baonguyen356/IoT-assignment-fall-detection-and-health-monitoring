"""Summarise repeated measurements (latency in ms, RSSI, ...) for Report Section 4.
Usage:  python stats.py measurements.txt        (one number per line, or a CSV: python stats.py file.csv column)
Prints n, mean, std, min, median, p95, max - copy the line into the results table."""
import sys
import numpy as np, pandas as pd

path = sys.argv[1]
if len(sys.argv) > 2:
    v = pd.read_csv(path)[sys.argv[2]].dropna().values.astype(float)
else:
    v = np.loadtxt(path, dtype=float, ndmin=1)
print(f"n={len(v)} mean={v.mean():.1f} std={v.std(ddof=1) if len(v) > 1 else 0:.1f} min={v.min():.1f} "
      f"median={np.median(v):.1f} p95={np.percentile(v, 95):.1f} max={v.max():.1f}")
