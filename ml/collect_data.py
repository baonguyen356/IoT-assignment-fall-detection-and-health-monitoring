"""Record labelled IMU data from the wearable (build it with -DCOLLECT_MODE).

Usage:  python collect_data.py COM5 fall      (Windows)
        python collect_data.py /dev/ttyACM0 walk
Labels: fall, walk, sit, lie, stairs ... (add your own "near-fall" ones too!)
Each run saves one CSV in data/<label>_<timestamp>.csv. Press Ctrl+C to stop.
"""
import sys, time, serial

port, label = sys.argv[1], sys.argv[2]
out = f"data/{label}_{int(time.time())}.csv"
with serial.Serial(port, 115200, timeout=1) as ser, open(out, "w") as f:
    print(f"Recording '{label}' -> {out}   (Ctrl+C to stop)")
    f.write("ax,ay,az\n")
    try:
        while True:
            line = ser.readline().decode(errors="ignore").strip()
            if line.count(",") == 2 and not line.startswith("ax"):
                f.write(line + "\n")
    except KeyboardInterrupt:
        print("saved.")
