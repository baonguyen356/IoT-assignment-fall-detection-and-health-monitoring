"""Single source of truth for windowing + feature extraction (shared by training and tests).

The EXACT same maths is implemented in C++ in ml/cpp/fall_features.h (copy it to
firmware/wearable_node/src/). `train_model.py` writes out/parity_vectors.csv and
`cpp/test_parity.cpp` checks that Python and C++ agree, so M1 does not have to guess.

Conventions (must match the C++ side):
  * float32 arithmetic, magnitude = sqrt(ax^2 + ay^2 + az^2), in g
  * std is the POPULATION std (divide by N, numpy default ddof=0)
  * the window has exactly WINDOW samples (2 s at 50 Hz)
"""
import numpy as np

FS = 50                  # Hz, must match SAMPLE_RATE_HZ in firmware config.h
WINDOW = 100             # samples, must match WINDOW_SIZE in firmware config.h
STEP = 25                # hop between training windows (0.5 s)
TAIL = 25                # "after impact" part of the window (last 0.5 s)
POSTURE_N = 20           # samples averaged at the start / end for the posture-change feature

# Order matters: the "basic" set is simply the first 6 features.
FEATURE_NAMES = [
    "mag_min", "mag_max", "mag_mean", "mag_std", "mag_ptp", "mag_jerk_max",   # basic
    "tail_mean", "tail_std", "posture_change",                               # extended
]
FEATURE_SETS = {"basic": 6, "extended": 9}


def magnitude(w):
    w = np.asarray(w, dtype=np.float32)
    return np.sqrt((w * w).sum(axis=1)).astype(np.float32)


def features(w, n_features=9):
    """w: (WINDOW, 3) array in g -> list of n_features floats."""
    w = np.asarray(w, dtype=np.float32)
    mag = magnitude(w)
    tail = mag[-TAIL:]
    a = w[:POSTURE_N].mean(axis=0)
    b = w[-POSTURE_N:].mean(axis=0)
    denom = float(np.linalg.norm(a) * np.linalg.norm(b))
    posture = 1.0 - float(np.dot(a, b)) / denom if denom > 1e-6 else 0.0   # 0 = same posture, 2 = flipped
    f = [mag.min(), mag.max(), mag.mean(), mag.std(), mag.max() - mag.min(),
         np.abs(np.diff(mag)).max(),
         tail.mean(), tail.std(), posture]
    return [float(v) for v in f[:n_features]]


def threshold_rule_score(w):
    """Python copy of scoreHeuristic() in firmware/wearable_node/src/fall_detector.cpp (the baseline)."""
    freefall = False
    for m in magnitude(w):
        if m < 0.4:
            freefall = True
        if freefall and m > 2.5:
            return 1.0
    return 0.0
