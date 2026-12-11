"""Record labelled IMU data from the wearable (build it with -DCOLLECT_MODE).

Usage:  python collect_data.py COM5 fall --subject s1            (Windows)
        python collect_data.py /dev/ttyACM0 walk --subject s2 --seconds 120
Labels (lower-case letters/digits only, no '_' or '-'): fall, walk, sit, lie, stairs, jump, nearfall ...
Each run saves data/<label>_<subject>_<timestamp>.csv. Ctrl+C (or --seconds) stops it.

Why --subject: train_model.py splits train/test by SUBJECT (or by recording), never by random window,
otherwise overlapping windows leak between train and test and the accuracy is fake.
Prints the measured sample rate: it must be close to 50 Hz or the features will not match the firmware.
"""
import argparse, os, re, time
import serial

ap = argparse.ArgumentParser()
ap.add_argument("port")
ap.add_argument("label")
ap.add_argument("--subject", default="s1", help="who wears the device, e.g. s1, s2, s3")
ap.add_argument("--seconds", type=float, default=0, help="stop automatically after N seconds (0 = Ctrl+C)")
ap.add_argument("--outdir", default="data")
args = ap.parse_args()

for name, v in (("label", args.label), ("subject", args.subject)):
    if not re.fullmatch(r"[a-z0-9]+", v):
        raise SystemExit(f"{name} must be lower-case letters/digits only (got '{v}')")

os.makedirs(args.outdir, exist_ok=True)
out = os.path.join(args.outdir, f"{args.label}_{args.subject}_{int(time.time())}.csv")
good = bad = 0
t0 = time.time()
with serial.Serial(args.port, 115200, timeout=1) as ser, open(out, "w") as f:
    print(f"Recording '{args.label}' (subject {args.subject}) -> {out}   (Ctrl+C to stop)")
    f.write("ax,ay,az\n")
    try:
        while args.seconds <= 0 or time.time() - t0 < args.seconds:
            line = ser.readline().decode(errors="ignore").strip()
            parts = line.split(",")
            if line.startswith("ax"):
                continue
            if line.startswith("#"):          # firmware messages (calibration etc.)
                print(line)
                continue
            try:
                vals = [float(p) for p in parts]
                if len(vals) != 3 or any(abs(v) > 16 for v in vals):
                    raise ValueError
            except ValueError:
                bad += 1
                continue
            f.write(line + "\n")
            good += 1
    except KeyboardInterrupt:
        pass
dt = max(time.time() - t0, 1e-6)
print(f"saved {good} samples in {dt:.1f} s = {good / dt:.1f} Hz (expected 50), skipped {bad} bad lines.")
if abs(good / dt - 50) > 5:
    print("WARNING: sample rate is off. Check SAMPLE_RATE_HZ / serial throughput before using this file.")
