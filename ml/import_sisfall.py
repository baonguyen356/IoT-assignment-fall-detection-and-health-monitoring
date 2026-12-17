"""Convert raw SisFall .txt files (200 Hz, raw LSB) into 50 Hz CSVs in g for ml/train_model.py."""
import glob
import os
import re
import numpy as np

SISFALL_DIR = "SisFall_dataset"   # folder containing SA01/, SA02/, ..., SE01/
OUT_DIR = "data_sisfall"

# ADXL345 (columns 0, 1, 2): +-16 g at 13-bit resolution -> 32 / 8192 = 0.00390625 g/LSB
ADXL_SCALE = 32.0 / (2 ** 13)
DOWNSAMPLE = 4                    # 200 Hz -> 50 Hz (matches firmware SAMPLE_RATE_HZ)

# Map SisFall activity codes to readable lowercase labels (letters/digits only)
ADL_MAP = {
    "D01": "walk", "D02": "walk", "D03": "jog", "D04": "jog",
    "D05": "stairs", "D06": "stairs",
    "D07": "sit", "D08": "sit", "D09": "sit", "D10": "sit",
    "D11": "lie", "D12": "lie", "D13": "lie", "D14": "lie",
    "D15": "bend", "D16": "bend", "D17": "sit", "D18": "jump", "D19": "jump",
}

os.makedirs(OUT_DIR, exist_ok=True)
count = 0

for path in sorted(glob.glob(os.path.join(SISFALL_DIR, "**", "*.txt"), recursive=True)):
    base = os.path.splitext(os.path.basename(path))[0]  # e.g. F01_SA01_R01
    m = re.match(r"^([DF]\d+)_(S[AE]\d+)_R(\d+)$", base)
    if not m:
        continue

    act, subj, trial = m.groups()
    label = "fall" if act.startswith("F") else ADL_MAP.get(act, "adl")
    subj_clean = subj.lower()  # e.g. sa01

    rows = []
    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            line = line.strip().rstrip(";")
            if not line:
                continue
            parts = line.split(",")
            if len(parts) < 3:
                continue
            try:
                rows.append((float(parts[0]), float(parts[1]), float(parts[2])))
            except ValueError:
                continue

    if len(rows) < 400:  # need at least 2 seconds at 200 Hz
        continue

    # Convert to g, clip to +-8g (matches MPU6050 ACC_FS_SEL), downsample 200 Hz -> 50 Hz
    arr = np.asarray(rows, dtype=np.float32)[::DOWNSAMPLE] * ADXL_SCALE
    arr = np.clip(arr, -8.0, 8.0)

    count += 1
    out_path = os.path.join(OUT_DIR, f"{label}_{subj_clean}_{act.lower()}r{trial}.csv")
    np.savetxt(out_path, arr, delimiter=",", header="ax,ay,az", comments="", fmt="%.4f")

print(f"Converted {count} recordings into {OUT_DIR}/")