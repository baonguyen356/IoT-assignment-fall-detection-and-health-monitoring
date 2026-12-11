"""Generate SYNTHETIC IMU recordings to smoke-test the pipeline before real data exists.

!!! These numbers are NOT evidence. Never put accuracy obtained from synthetic data into the report. !!!
Output goes to data_synth/ (git-ignored), in the same file format as collect_data.py.
Usage: python gen_synthetic_data.py [--outdir data_synth] [--subjects 4] [--seed 0]
"""
import argparse, os
import numpy as np

FS = 50


def noise(rng, n, s):
    return rng.normal(0, s, (n, 3))


def still(rng, n, g_vec, s=0.02):
    return np.asarray(g_vec) + noise(rng, n, s)


def walk(rng, secs, amp):
    n = int(secs * FS); t = np.arange(n) / FS
    f = rng.uniform(1.6, 2.2)
    z = 1.0 + amp * np.sin(2 * np.pi * f * t) + 0.3 * amp * np.sin(4 * np.pi * f * t)
    x = 0.4 * amp * np.sin(2 * np.pi * f * t + 1)
    y = 0.2 * amp * np.sin(np.pi * f * t)
    return np.stack([x, y, z], 1) + noise(rng, n, 0.05)


def stairs(rng, secs, amp):
    return walk(rng, secs, amp * 1.4) + noise(rng, int(secs * FS), 0.05)


def sit(rng, secs):
    n = int(secs * FS)
    a = still(rng, n // 2, [0, 0, 1])
    b = still(rng, n - n // 2, [0.5, 0, 0.85])
    trans = int(0.6 * FS)
    a[-trans:, 2] += np.hanning(trans) * 0.5
    return np.vstack([a, b])


def lie(rng, secs):
    n = int(secs * FS)
    a = still(rng, n // 3, [0, 0, 1])
    b = still(rng, n - n // 3, [1, 0, 0.05])
    trans = int(0.8 * FS)
    a[-trans:, 0] += np.hanning(trans) * 0.8
    return np.vstack([a, b])


def jump(rng, secs):
    """Hard negative: short flight + landing spike, but body stays upright."""
    parts = []
    for _ in range(int(secs / 3)):
        parts.append(still(rng, int(1.2 * FS), [0, 0, 1], 0.05))
        flight = still(rng, rng.integers(6, 11), [0, 0, 0.25], 0.05)
        land = still(rng, 3, [0, 0, rng.uniform(2.3, 3.2)], 0.2)
        settle = still(rng, int(1.0 * FS), [0, 0, 1], 0.1)
        parts += [flight, land, settle]
    return np.vstack(parts)


def nearfall(rng, secs):
    """Stumble: a spike but no free-fall and no posture change."""
    parts = []
    for _ in range(int(secs / 4)):
        parts.append(walk(rng, 1.5, 0.3))
        parts.append(still(rng, 4, [rng.uniform(0.3, 0.8), 0, rng.uniform(1.5, 2.2)], 0.15))
        parts.append(walk(rng, 1.5, 0.3))
    return np.vstack(parts)


def fall(rng, secs):
    """Standing -> free-fall -> impact -> lying still in a different orientation."""
    parts = []
    for _ in range(max(1, int(secs / 8))):
        parts.append(still(rng, int(rng.uniform(1.5, 2.5) * FS), [0, 0, 1], 0.03))
        parts.append(still(rng, rng.integers(5, 14), [0, 0, rng.uniform(0.1, 0.5)], 0.08))   # free-fall / tumble
        parts.append(still(rng, rng.integers(2, 5), [rng.uniform(1.5, 3), 0, rng.uniform(1.5, 3)], 0.4))  # impact
        parts.append(still(rng, int(1.0 * FS), [rng.uniform(0.6, 1.0), 0.2, 0.1], 0.15))      # bounce/settle
        parts.append(still(rng, int(rng.uniform(2.0, 3.0) * FS), [1, 0.1, 0.05], 0.02))     # lying
    return np.vstack(parts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--outdir", default="data_synth")
    ap.add_argument("--subjects", type=int, default=4)
    ap.add_argument("--seed", type=int, default=0)
    a = ap.parse_args()
    rng = np.random.default_rng(a.seed)
    os.makedirs(a.outdir, exist_ok=True)
    k = 0
    for s in range(1, a.subjects + 1):
        amp = rng.uniform(0.25, 0.5)          # each "subject" walks with a different intensity
        recs = {
            "walk": walk(rng, 90, amp), "stairs": stairs(rng, 60, amp), "sit": sit(rng, 60),
            "lie": lie(rng, 60), "jump": jump(rng, 60), "nearfall": nearfall(rng, 60),
            "fall": fall(rng, 160),
        }
        for label, arr in recs.items():
            k += 1
            path = os.path.join(a.outdir, f"{label}_s{s}_{1000000 + k}.csv")
            np.savetxt(path, arr, delimiter=",", header="ax,ay,az", comments="", fmt="%.4f")
    print(f"wrote {k} synthetic files to {a.outdir}/  (SMOKE TEST ONLY - not valid for the report)")


if __name__ == "__main__":
    main()
